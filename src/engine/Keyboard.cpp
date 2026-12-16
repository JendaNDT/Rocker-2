#include "Keyboard.h"
#include "storage/AtomicFile.h"
#include <thread>

namespace rocker {
using namespace juce;
bool validKeyEvent(const Hit& h) noexcept {
    const int kind = h.status & 0xf0;
    return h.status <= 255 && h.status >= 128 && (kind == 0x80 || kind == 0x90 ||
           kind == 0xb0 || kind == 0xe0 || kind == 0xa0 || kind == 0xd0 || kind == 0xc0) &&
           isPositiveAndBelow(h.note, 128) && isPositiveAndBelow(h.velocity, 128);
}

bool saveKeys(const File& file, int rate, Frame length, std::span<const Hit> hits, const BeatGrid* grid) {
    if (rate <= 0 || length < 1 || file.getParentDirectory().createDirectory().failed())
        return false;
    int micros = 500000;
    while (std::llround(double(rate) * micros / 1e6) > 32767)
        micros /= 2;
    const int ppq = grid ? 960 : std::max(1, roundToInt(double(rate) * micros / 1e6));
    if (grid)
        micros = jlimit(1, 0xffffff, roundToInt(60000000. / grid->bpm * grid->unit / 4.));
    MidiFile fileData;
    fileData.setTicksPerQuarterNote(ppq);
    MidiMessageSequence seq;
    seq.addEvent(MidiMessage::tempoMetaEvent(micros));
    if (grid)
        seq.addEvent(MidiMessage::timeSignatureMetaEvent(grid->beats, grid->unit));
    auto tick = [&](Frame f) { return double(std::llround(f * (1e6 * ppq / micros) / rate)); };
    for (const auto& h : hits) {
        if (h.frame < 0 || h.frame > length || !validKeyEvent(h))
            continue;
        const uint8 bytes[]{uint8(h.status), uint8(h.note), uint8(h.velocity)};
        seq.addEvent(MidiMessage(bytes, MidiMessage::getMessageLengthFromFirstByte(bytes[0]), tick(h.frame)));
    }
    seq.addEvent(MidiMessage::endOfTrack(), tick(length));
    fileData.addTrack(seq);
    TemporaryFile tmp(file);
    {
        FileOutputStream stream(tmp.getFile());
        if (!stream.openedOk() || !fileData.writeTo(stream, 0))
            return false;
        stream.flush();
        if (stream.getStatus().failed())
            return false;
    }
    return commitTemporary(tmp);
}

std::optional<PianoPart> readKeys(const File& path, int rate) {
    MidiFile midi;
    FileInputStream stream(path);
    if (rate <= 0 || !stream.openedOk() || path.getSize() > 32 * 1024 * 1024 ||
        !midi.readFrom(stream, false) || !midi.getTimeFormat())
        return {};
    midi.convertTimestampTicksToSeconds();
    PianoPart part;
    std::vector<Hit> events;
    for (int i = 0; i < midi.getNumTracks(); ++i)
        for (auto* e : *midi.getTrack(i)) {
            const auto& msg = e->message;
            const auto time = msg.getTimeStamp();
            if (!std::isfinite(time) || time < 0 || time > 86400 || events.size() > 1000000)
                return {};
            const Frame at = std::llround(rate * time);
            part.length = std::max(part.length, at);
            if (!msg.getChannel() || msg.getRawDataSize() < 2)
                continue;
            const auto* data = msg.getRawData();
            Hit h{at, data[1], msg.getRawDataSize() > 2 ? data[2] : 0, data[0]};
            if (validKeyEvent(h))
                events.push_back(h);
        }
    std::stable_sort(events.begin(), events.end(), [](auto a, auto b) { return a.frame < b.frame; });
    int active[16][128]{};
    for (auto h : events) {
        const int ch = h.status & 15, kind = h.status & 0xf0;
        if (kind != 0x90 && kind != 0x80) {
            part.controls.push_back(h);
            continue;
        }
        auto& current = active[ch][h.note];
        if (current) {
            auto& note = part.notes[size_t(current - 1)];
            note.end = std::max(note.start + 1, h.frame);
            current = 0;
        }
        if (kind == 0x90 && h.velocity) {
            part.notes.push_back({h.frame, std::max(part.length, h.frame + 1), h.note, h.velocity, ch + 1});
            current = int(part.notes.size());
        }
    }
    return part;
}
std::vector<Hit> PianoPart::events() const {
    auto result = controls;
    for (const auto& n : notes) {
        result.push_back({n.start, n.pitch, n.velocity, 0x90 + n.channel - 1});
        result.push_back({n.end, n.pitch, 0, 0x80 + n.channel - 1});
    }
    std::stable_sort(result.begin(), result.end(), [](Hit a, Hit b) {
        if (a.frame != b.frame)
            return a.frame < b.frame;
        return (a.status & 0xf0) == 0x80 && (b.status & 0xf0) != 0x80;
    });
    return result;
}
PianoPart PianoPart::slice(Frame offset, Frame count) const {
    PianoPart result;
    result.length = count;
    for (auto n : notes)
        if (n.start < offset + count && n.end > offset) {
            n.start = std::max<Frame>(0, n.start - offset);
            n.end = std::min(count, n.end - offset);
            result.notes.push_back(n);
        }
    for (auto c : controls)
        if (c.frame < offset + count) {
            c.frame = std::max<Frame>(0, c.frame - offset);
            result.controls.push_back(c);
        }
    return result;
}
void PianoPart::quantize(Frame unit) {
    if (unit <= 0 || length <= 0)
        return;
    for (auto& n : notes) {
        auto at = std::min(length - 1, (n.start + unit / 2) / unit * unit);
        n.end = std::min(length, at + n.end - n.start);
        n.start = at;
    }
}
void PianoPart::transpose(int shift) {
    for (auto& n : notes)
        n.pitch = jlimit(0, 127, n.pitch + shift);
}

bool exportKeyboard(const Song& song, const String& track, const File& dir, const File& file) {
    // Replace punched ranges with the active pass, just as in the audio mix.
    std::vector<Clip> timeline;
    for (const auto& clip : song.clips)
        if (clip.track == track)
            timeline.push_back(clip);
    for (const auto& group : song.groups) {
        if (group.track != track || !isPositiveAndBelow(group.active - 1, int(group.attempts.size())))
            continue;
        std::vector<Clip> kept;
        for (auto c : timeline) {
            const Frame end = c.position + c.length;
            if (end <= group.from || c.position >= group.to) {
                kept.push_back(c);
                continue;
            }
            if (c.position < group.from) {
                c.length = group.from - c.position;
                kept.push_back(c);
            }
            if (end > group.to) {
                c.offset += group.to - c.position;
                c.position = group.to;
                c.length = end - group.to;
                kept.push_back(c);
            }
        }
        for (auto c : group.attempts[group.active - 1].clips) {
            const auto begin = std::max(c.position, group.from);
            const auto end = std::min(c.position + c.length, group.to);
            if (end > begin) {
                c.offset += begin - c.position;
                c.position = begin;
                c.length = end - begin;
                kept.push_back(c);
            }
        }
        timeline = std::move(kept);
    }
    std::stable_sort(timeline.begin(), timeline.end(), [](const auto& a, const auto& b) {
        return a.position < b.position;
    });
    std::map<String, PianoPart> sources;
    std::vector<Hit> events;
    for (auto& clip : timeline) {
        if (!sources.contains(clip.asset)) {
            auto a = std::find_if(song.assets.begin(), song.assets.end(),
                                  [&](const Asset& asset) { return asset.id == clip.asset; });
            if (a == song.assets.end() || !a->keyboard)
                return false;
            auto part = readKeys(dir.getChildFile(a->path), song.grid.rate);
            if (!part)
                return false;
            sources.emplace(clip.asset, std::move(*part));
        }
        const auto part = sources.at(clip.asset).slice(clip.offset, clip.length);
        for (auto h : part.events()) {
            h.frame += clip.position;
            events.push_back(h);
        }
    }
    return !events.empty() && saveKeys(file, song.grid.rate, song.end(), events, &song.grid);
}

String keyboardWaveKey(const String& id, const KeySound& sound) {
    return id + "#keys/" + String(sound.preset) + "/" + String(sound.module.hashCode64()) +
           "/" + String(sound.state.hashCode64());
}
bool renderKeys(const File& midi, const File& dest, const KeySound& patch, int rate, Frame length,
                std::vector<KeyNote>* preview) {
    if (length <= 0 || length > Frame(rate) * 86400)
        return false;
    auto part = readKeys(midi, rate);
    if (!part)
        return false;
    auto player = makeInstrument(patch, rate, true);
    if (!player)
        return false;
    auto writer = waveWriter(dest, rate, 2);
    if (!writer)
        return false;
    const auto events = part->events();
    const int delay = player->latency();
    AudioBuffer<float> block(2, 512);
    size_t index = 0;
    for (Frame start = 0; start < length + delay; start += 512) {
        const int count = int(std::min<Frame>(512, length + delay - start));
        const auto first = index;
        while (index < events.size() && events[index].frame < start + count)
            ++index;
        block.clear();
        player->render(block.getArrayOfWritePointers(), 2, count, start,
                       std::span<const Hit>(events).subspan(first, index - first));
        const int skip = int(jlimit<Frame>(0, count, delay - start));
        if (skip < count && !writer->writeFromAudioSampleBuffer(block, skip, count - skip))
            return false;
    }
    if (preview)
        *preview = std::move(part->notes);
    return writer->flush();
}

void KeyboardInput::prepare(int sampleRate) {
    silence();
    rate = sampleRate;
    Hit h;
    while (queue.peek(h))
        queue.pop();
    lastNote = -1;
    overflow = false;
}
bool KeyboardInput::native(const MidiMessage& msg) noexcept {
    const auto* bytes = msg.getRawData();
    if (msg.getRawDataSize() < 2 || !msg.getChannel())
        return false;
    return push({-1 - std::llround(msg.getTimeStamp() * 1e6), bytes[1],
                 msg.getRawDataSize() > 2 ? bytes[2] : 0, bytes[0]});
}
bool KeyboardInput::push(Hit h) noexcept {
    if (!validKeyEvent(h))
        return false;
    if ((h.status & 0xf0) == 0x90 && h.velocity > 0)
        lastNote = h.note;
    if (queue.push(h))
        return true;
    overflow = panic = true;
    return false;
}
void KeyboardInput::silence() noexcept {
    enabled = false;
    while (reading.load())
        std::this_thread::yield();
    panic = true;
}
bool KeyboardInput::listen(const KeySound& sound, int inputChannel, float gain, float pan) {
    silence();
    if (!instrument || patch != sound || rate != preparedRate) {
        instrument = makeInstrument(sound, rate, false);
        if (!instrument)
            return false;
        patch = sound;
        preparedRate = rate;
    }
    channel = inputChannel;
    setMix(gain, pan);
    enabled = true;
    return true;
}
void KeyboardInput::setMix(float gain, float pan) noexcept {
    gains[0] = Decibels::decibelsToGain(gain) * std::min(1.f, 1.f - pan);
    gains[1] = Decibels::decibelsToGain(gain) * std::min(1.f, 1.f + pan);
}
std::span<const Hit> KeyboardInput::process(float* const* out, int outputs, int frames, Frame position,
                                            std::span<const Hit> drums) noexcept {
    size_t count = 0;
    Hit h;
    const auto now = Time::getMillisecondCounterHiRes() * .001;
    while (queue.peek(h)) {
        if (h.frame < 0)
            h.frame = position + std::llround((double(-h.frame - 1) / 1e6 - now) * rate);
        if (h.frame >= position + frames)
            break;
        queue.pop();
        h.frame = std::max(position, h.frame);
        if (count < monitored.size())
            events[count++] = h;
        else
            overflow = panic = true;
    }
    reading = true;
    if (enabled.load()) {
        if (panic.exchange(false))
            instrument->reset();
        size_t used = 0;
        for (size_t i = 0; i < count; ++i)
            if (!channel || (events[i].status & 15) + 1 == channel)
                monitored[used++] = events[i];
        float left[512], right[512];
        float* stereo[]{left, right};
        size_t next = 0;
        for (int i = 0; i < frames; i += 512) {
            const int n = std::min(512, frames - i);
            const auto first = next;
            while (next < used && monitored[next].frame < position + i + n)
                ++next;
            instrument->render(stereo, 2, n, position + i, {monitored.data() + first, next - first});
            for (int c = 0; c < std::min(2, outputs); ++c)
                if (out[c]) {
                    const auto gain = gains[c].load();
                    for (int j = 0; j < n; ++j)
                        out[c][i + j] += stereo[c][j] * gain;
                }
        }
    }
    reading = false;
    for (auto d : drums)
        if (count < events.size())
            events[count++] = d;
    return {events.data(), count};
}
} // namespace rocker
