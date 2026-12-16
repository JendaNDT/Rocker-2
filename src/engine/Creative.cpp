#include "Creative.h"
#include "song/SectionLabels.h"
#include <signalsmith-stretch/signalsmith-stretch.h>
#include <random>

namespace rocker {
using namespace juce;
std::optional<TappedTempo> detectTempo(AudioFormatReader& reader) {
    // Positive changes in 5 ms RMS windows. Score periodic onsets, not waveform pitch.
    const int hop = std::max(1, roundToInt(reader.sampleRate / 200));
    const int count = int(std::min<Frame>(12000, reader.lengthInSamples / hop));
    if (count < 400)
        return {};
    Buffer block(1, hop);
    std::vector<float> envelope(count);
    float previous = 0;
    for (int i = 0; i < count; ++i) {
        if (!reader.read(&block, 0, hop, Frame(i) * hop, true, false))
            return {};
        const auto level = block.getRMSLevel(0, 0, hop);
        envelope[i] = std::max(0.f, level - previous);
        previous = level;
    }
    const auto peak = *std::max_element(envelope.begin(), envelope.end());
    if (peak < .001f)
        return {};
    std::vector<int> attacks;
    for (int i = 0; i < count; ++i)
        if (envelope[i] >= peak * .16f && (attacks.empty() || i - attacks.back() > 14))
            attacks.push_back(i);
    if (attacks.size() < 4)
        return {};
    const double minute = reader.sampleRate * 60 / hop;
    double best = 0, tempo = 0;
    for (int bpm = 60; bpm <= 200; ++bpm) {
        const double period = minute / bpm;
        double score = 0;
        for (auto attack : attacks) {
            for (int k = 1; k <= 4; ++k) {
                double target = attack + k * period;
                auto it = std::lower_bound(attacks.begin(), attacks.end(), target - 3);
                if (it != attacks.end() && std::abs(*it - target) < 3)
                    score += (1 - std::abs(*it - target) / 3) / k;
            }
        }
        if (score > best) {
            best = score;
            tempo = bpm;
        }
    }
    if (best < attacks.size() * .55)
        return {};
    return TappedTempo{tempo, Frame(attacks.front()) * hop};
}

std::vector<Hit> pattern(const Song& song, int genre, int intensity, int human) {
    std::vector<Hit> hits;
    auto& grid = song.grid;
    if (song.bars > 4096 || song.barFrame(song.bars) > Frame(grid.rate) * 1800)
        return hits;
    std::minstd_rand random(137);
    const int steps = genre == 4 ? 3 : 4;
    for (int bar = 0; bar < song.bars; ++bar) {
        const int section = song.occurrenceAt(bar);
        String name;
        if (section >= 0)
            name = song.sections.at(song.order[section].section).name;
        const bool chorus = name.startsWithIgnoreCase(cs::chorusName);
        const bool bridge = name.startsWithIgnoreCase(cs::sectionNames[3]);
        const bool fill = bar + 1 < song.bars && song.occurrenceAt(bar + 1) != section;
        for (int beat = 0; beat < grid.beats; ++beat) {
            const Frame at = Frame(bar) * grid.beats + beat;
            const auto start = grid.beat(at), duration = grid.beat(at + 1) - start;
            for (int sub = 0; sub < steps; ++sub) {
                auto strike = [&](int note, int accent) {
                    const auto jitter = int(random() % 201) - 100;
                    auto frame = start + duration * sub / steps + Frame(jitter) * grid.rate * human / 500000;
                    auto velocity =
                        intensity + accent + (chorus ? 8 : 0) + (int(random() % 31) - 15) * human / 100;
                    hits.push_back({std::clamp(frame, start == song.barFrame(bar) && !sub ? start : Frame(0),
                                               song.barFrame(bar + 1) - 1),
                                    note, std::clamp(velocity, 1, 127)});
                };
                if (fill && beat == grid.beats - 1) {
                    strike(sub ? (sub == 1 ? 48 : 45) : 38, 5 + sub * 4);
                    continue;
                }
                if (!sub && !beat && section >= 0 && song.startBar(section) == bar)
                    strike(49, 16);
                else if (!sub || (sub == 2 && genre != 5 && !bridge) || genre == 3)
                    strike(chorus ? 46 : bridge || genre == 4 ? 51 : 42, sub ? -28 : -12);
                const bool backbeat = bridge || genre == 5 ? beat == grid.beats / 2 : beat % 2;
                if (!sub)
                    strike(backbeat ? 38 : 36, backbeat ? 10 : 4);
                else if ((genre == 2 && !bridge) ||
                         (sub == 2 && (genre == 3 || chorus || (genre == 1 && beat % 2 == 0) ||
                                       (genre == 4 && beat == 0))))
                    strike(36, -4);
            }
        }
    }
    std::stable_sort(hits.begin(), hits.end(), [](Hit a, Hit b) { return a.frame < b.frame; });
    return hits;
}

// A linked section has one shared set of clips. Add each local interval once,
// even when the new layer spans several occurrences of the same chorus.
void appendLayer(Song& song, const Clip& layer) {
    song.extendOrder(layer.position + layer.length);
    if (song.order.empty()) {
        song.clips.push_back(layer);
        return;
    }
    int bar = 0;
    std::map<String, SparseSet<Frame>> covered;
    for (auto& occurrence : song.order) {
        const int startBar = bar;
        auto start = song.barFrame(bar);
        bar += occurrence.length;
        auto first = std::max(start, layer.position);
        auto last = std::min(song.barFrame(bar), layer.position + layer.length);
        if (last <= first)
            continue;
        auto& existing = covered[occurrence.section];
        SparseSet<Frame> missing;
        // Consecutive bars can differ by one sample at fractional beat lengths.
        // Translate both ends on the beat grid before subtracting shared material.
        Range<Frame> local{song.translate(first, startBar, occurrence.crop),
                           song.translate(last, startBar, occurrence.crop)};
        missing.addRange(local);
        for (auto range : existing.getRanges())
            missing.removeRange(range);
        for (auto range : missing.getRanges()) {
            auto pos = std::max(first, song.translate(range.getStart(), occurrence.crop, startBar));
            auto end = std::min(last, song.translate(range.getEnd(), occurrence.crop, startBar));
            if (end > pos)
                song.clips.push_back({Uuid().toString(), layer.track, layer.asset, pos,
                                      layer.offset + pos - layer.position, end - pos});
        }
        existing.addRange(local);
    }
}
bool doubleGuitar(Song& song, int group, int first, int second, float width, const GuitarSound& a,
                  const GuitarSound& b) {
    if (!isPositiveAndBelow(group, int(song.groups.size())) || first == second)
        return false;
    const auto& g = song.groups[group];
    auto source = std::find_if(song.tracks.begin(), song.tracks.end(),
                               [&](auto& t) { return t.id == g.track && t.kind == "kytara"; });
    if (source == song.tracks.end())
        return false;
    for (int i : {first, second})
        if (!isPositiveAndBelow(i, int(g.attempts.size())) || g.attempts[i].discarded ||
            g.attempts[i].clips.empty())
            return false;
    const auto original = *source;
    source->mute = true;
    source->solo = false;
    for (int i : {first, second}) {
        auto track = original;
        track.id = Uuid().toString();
        track.armed = track.mute = false;
        track.group.clear();
        track.name += i == first ? " L" : " P";
        track.pan = std::clamp(i == first ? -width : width, -1.f, 1.f);
        track.amp = i == first ? a : b;
        song.tracks.push_back(track);
        for (auto clip : g.attempts[i].clips) {
            const auto start = std::max(clip.position, g.from);
            const auto end = std::min(clip.position + clip.length, g.to);
            if (start < end)
                appendLayer(song, {Uuid().toString(), track.id, clip.asset, start,
                                   clip.offset + start - clip.position, end - start});
        }
    }
    song.commitClips();
    return true;
}

Buffer stretchAudio(const Buffer& input, int rate, double speed, float semitones) {
    signalsmith::stretch::SignalsmithStretch<float> dsp;
    dsp.presetDefault(2, rate);
    dsp.setTransposeSemitones(semitones);
    int in = input.getNumSamples(), out = roundToInt(in / speed);
    int lead = dsp.inputLatency(), tail = dsp.outputLatency();
    Buffer padded(input);
    padded.setSize(2, in + lead, true, true);
    Buffer temp(2, out + tail), result(2, out);
    dsp.seek(padded.getArrayOfReadPointers(), lead, speed);
    const float* read[]{padded.getReadPointer(0, lead), padded.getReadPointer(1, lead)};
    dsp.process(read, in, temp.getArrayOfWritePointers(), out);
    float* flush[]{temp.getWritePointer(0, out), temp.getWritePointer(1, out)};
    dsp.flush(flush, tail);
    for (int c = 0; c < 2; ++c)
        result.copyFrom(c, 0, temp, c, tail, out);
    return result;
}
namespace {
Buffer bounce(const Song& song, const AudioLibrary& library, Span span) {
    Playback playback(song, library);
    Buffer buffer(2, int(span.length()));
    buffer.clear();
    playback.mix(buffer.getArrayOfWritePointers(), 2, buffer.getNumSamples(), span.from);
    return buffer;
}

std::vector<float> impulse(const File& file, int rate) {
    auto ir = waveReader(file);
    if (!ir || ir->sampleRate < 8000 || ir->sampleRate > 384000 || ir->lengthInSamples < 1)
        return {};
    int count = int(std::min<Frame>(ir->lengthInSamples, 8192));
    Buffer source(1, count);
    if (!ir->read(&source, 0, count, 0, true, false))
        return {};
    std::vector<float> taps;
    float power = 0;
    for (int i = 0; i < 2048; ++i) {
        double index = i * ir->sampleRate / rate;
        if (index >= count)
            break;
        auto a = source.getSample(0, int(index));
        auto b = source.getSample(0, std::min(int(index) + 1, count - 1));
        float value = a + float(index - int(index)) * (b - a);
        taps.push_back(value);
        power += value * value;
    }
    if (!std::isfinite(power) || power < 1.e-10f)
        return {};
    for (auto& tap : taps)
        tap *= .5f / std::sqrt(power);
    return taps;
}
void amplify(Buffer& buffer, int rate, const GuitarSound& sound, const RenderPlan& plan,
             const std::vector<float>& taps) {
    for (int c = 0; c < 2; ++c) {
        Amp amp;
        amp.prepare(rate);
        amp.configure(sound.values);
        amp.model(plan.sag, plan.bias, taps);
        int n = buffer.getNumSamples(), delay = amp.delaySamples();
        auto* data = buffer.getWritePointer(c);
        for (int i = 0; i < n + delay; ++i) {
            float sample = amp.process(i < n ? data[i] : 0);
            if (i >= delay)
                data[i - delay] = sample;
        }
    }
}
float rms(const Buffer& buffer) {
    int length = buffer.getNumSamples();
    return std::hypot(buffer.getRMSLevel(0, 0, length), buffer.getRMSLevel(1, 0, length));
}
bool protect(Buffer& buffer) {
    auto count = buffer.getNumSamples();
    float peak = buffer.getMagnitude(0, count);
    if (!std::isfinite(peak) || !std::isfinite(rms(buffer)) || peak < 1.e-7f)
        return false;
    if (peak > .98f)
        buffer.applyGain(.98f / peak);
    return true;
}
Buffer practice(const Buffer& source, int rate) {
    int total = 0;
    for (int speed = 60; speed <= 100; speed += 10)
        total += roundToInt(source.getNumSamples() * 100. / speed);
    Buffer result(2, total);
    int position = 0;
    for (int speed = 60; speed <= 100; speed += 10) {
        auto part = speed == 100 ? source : stretchAudio(source, rate, speed / 100., 0);
        const auto n = part.getNumSamples(), fade = std::min(rate / 200, n / 2);
        part.applyGainRamp(0, fade, 0, 1);
        part.applyGainRamp(n - fade, fade, 1, 0);
        for (int c = 0; c < 2; ++c)
            result.copyFrom(c, position, part, c, 0, n);
        position += n;
    }
    return result;
}
} // namespace

std::unique_ptr<Audition> renderAudio(const Song& source, const AudioLibrary& library,
                                      const RenderPlan& plan) {
    const auto rate = source.grid.rate;
    if (!plan.range.valid() || plan.range.length() > renderLimit(plan.mode) ||
        plan.range.length() < rate / 10)
        return {};
    auto result = std::make_unique<Audition>();
    auto& a = result->a;
    auto& b = result->b;
    auto song = source;
    if (plan.mode != Render::mixes && plan.mode != Render::practice) {
        if (!isPositiveAndBelow(plan.track, int(song.tracks.size())))
            return {};
        auto track = song.tracks[plan.track];
        track.mute = track.solo = false;
        if (plan.mode == Render::bass || plan.mode == Render::reamp || plan.mode == Render::compare)
            track.amp.enabled = false;
        song.tracks = {track};
        song.masterDb = 0;
    }
    if (plan.mode == Render::comp) {
        if (!isPositiveAndBelow(plan.group, int(song.groups.size())))
            return {};
        auto& group = song.groups[plan.group];
        auto joins = plan.joins;
        if (joins.empty())
            joins[plan.cut] = plan.second;
        joins[0] = plan.first;
        int previous = -1;
        for (auto [percent, take] : joins) {
            if (!isPositiveAndBelow(take, int(group.attempts.size())) || group.attempts[take].discarded ||
                !isPositiveAndBelow(percent, 100))
                return {};
            if (previous == take)
                continue;
            previous = take;
            group.active = take + 1;
            auto fragment = bounce(song, library, plan.range);
            if (!percent) {
                a = std::move(fragment);
                continue;
            }
            const int fade = std::min(rate / 100, int(plan.range.length() / 100));
            int join = int(plan.range.length() * percent / 100);
            for (int i = join - fade / 2; i < a.getNumSamples(); ++i) {
                float weight = std::clamp(.5f + float(i - join) / fade, 0.f, 1.f);
                for (int c = 0; c < 2; ++c)
                    a.addSample(c, i, weight * (fragment.getSample(c, i) - a.getSample(c, i)));
            }
        }
    } else {
        a = bounce(song, library, plan.range);
        if (!protect(a))
            return {};
        if (plan.mode == Render::practice)
            a = practice(a, rate);
        if (plan.mode == Render::bass)
            a = stretchAudio(a, rate, 1, -12);
        if (plan.mode == Render::effect) {
            Buffer dry;
            if (plan.wet < 1)
                dry.makeCopyOf(a);
            if (!plan.effect || !plan.effect(a))
                return {};
            if (plan.wet < 1) {
                a.applyGain(plan.wet);
                for (int c = 0; c < 2; ++c)
                    a.addFrom(c, 0, dry, c, 0, a.getNumSamples(), 1 - plan.wet);
            }
        }
        if (plan.mode == Render::mixes) {
            if (!plan.alternate || plan.alternate->grid.rate != rate)
                return {};
            b = bounce(*plan.alternate, library, plan.range);
        }
        if (plan.mode == Render::compare || plan.mode == Render::reamp) {
            auto taps = impulse(plan.cabinet, rate);
            if (plan.cabinet != File{} && taps.empty())
                return {};
            if (plan.mode == Render::compare) {
                b.makeCopyOf(a);
                amplify(b, rate, plan.b, plan, taps);
            }
            amplify(a, rate, plan.a, plan, taps);
        }
    }
    if (!protect(a))
        return {};
    if (b.getNumSamples()) {
        if (!protect(b))
            return {};
        const auto level = std::min(rms(a), rms(b));
        a.applyGain(level / rms(a));
        b.applyGain(level / rms(b));
    }
    return result;
}
} // namespace rocker
