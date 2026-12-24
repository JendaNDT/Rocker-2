#include "Keyboard.h"
#include <juce_audio_processors_headless/juce_audio_processors_headless.h>
#include <set>
#include <mutex>

namespace rocker {
using namespace juce;
namespace {
struct Tone {
    float attack, decay, release, detune;
    std::array<float, 10> partials;
};
// Times in seconds. A separate transient table gives the struck sounds a brighter attack.
constexpr Tone tones[]{
    {.003f, 2.4f, .075f, .0011f, {1, .52f, .28f, .16f, .09f, .042f, .021f}},
    {.005f, 1.8f, .105f, .0005f, {1, .055f, .19f, .015f, .045f}},
    {.006f, 0, .018f, 0, {1, .8f, .46f, .5f, 0, .22f, 0, .1f}},
    {.012f, 0, .12f, .004f, {1, .44f, .33f, .25f, .2f, .16f, .14f, .12f, .11f, .1f}},
    {.12f, 0, .22f, .006f, {1, .54f, .31f, .24f, .15f, .16f, .09f, .09f, .07f}},
    {.004f, 1.25f, .048f, 0, {1, .32f, .17f, .064f, .03f}},
    {.32f, 0, .52f, .003f, {1, .12f, .21f, .24f, .08f, .025f}}
};
class Synth final : public KeyInstrument {
    struct Voice {
        int note = -1, channel = 0;
        bool held = false, release = false;
        float phase = 0, second = 0, increment = 0, level = 0, attack = 0, onset = 0;
    };
    struct Channel {
        bool pedal = false;
        float bend = 1, modulation = 0, volume = 1, expression = 1;
    };
    std::array<Voice, 64> voices{};
    std::array<Channel, 16> channels{};
    static constexpr int size = 2048;
    using Table = std::array<float, size + 1>;
    Table sine{};
    std::array<Table, 11> waves{};
    Tone tone;
    float rate, attack, decay, release, onsetDecay, lfo = 0;
    static float value(const Table& table, float phase) noexcept {
        const int base = int(phase);
        return table[base] + (phase - base) * (table[base + 1] - table[base]);
    }
    static void advance(float& phase, float step) noexcept {
        phase += step;
        if (phase >= size)
            phase -= size * std::floor(phase / size);
    }
    void event(Hit h) noexcept {
        const int c = h.status & 15, type = h.status & 0xf0;
        auto& ch = channels[c];
        if (type == 0x90 && h.velocity) {
            Voice* target = nullptr;
            for (auto& v : voices) {
                if (v.note == h.note && v.channel == c)
                    v.release = true;
                if (!target || v.note < 0 || (target->note >= 0 && v.level < target->level))
                    target = &v;
            }
            auto& v = *target;
            v = {};
            v.note = h.note;
            v.channel = c;
            v.held = true;
            v.increment = 440.f * size / rate * std::exp2((h.note - 69) / 12.f);
            v.level = .13f * std::pow(h.velocity / 127.f, 1.35f);
            v.onset = tone.decay ? h.velocity / 340.f : 0;
        } else if (type == 0x80 || type == 0x90) {
            for (auto& v : voices)
                if (v.channel == c && v.note == h.note) {
                    v.held = false;
                    if (!ch.pedal)
                        v.release = true;
                }
        } else if (type == 0xe0)
            ch.bend = std::exp2((h.note + h.velocity * 128 - 8192) / (8192.f * 6.f));
        else if (type == 0xb0) {
            switch (h.note) {
                case 1: ch.modulation = h.velocity * .00009f; break;
                case 7: ch.volume = h.velocity / 127.f; break;
                case 11: ch.expression = h.velocity / 127.f; break;
                case 64: ch.pedal = h.velocity >= 64; break;
                case 121: ch = {}; break;
                default: break;
            }
            for (auto& v : voices)
                if (v.channel == c) {
                    if (h.note == 120)
                        v.note = -1;
                    if (h.note == 123 || (!ch.pedal && !v.held))
                        v.release = true;
                }
        }
    }

  public:
    Synth(int preset, int hz) : tone(tones[jlimit(0, 6, preset)]), rate(float(hz)) {
        attack = 1 / (tone.attack * rate);
        decay = tone.decay ? std::exp(-1 / (tone.decay * rate)) : 1;
        release = std::exp(-1 / (tone.release * rate));
        onsetDecay = std::exp(-1 / (.07f * rate));
        for (int i = 0; i <= size; ++i) {
            sine[i] = std::sin(i * MathConstants<float>::twoPi / size);
            for (int j = 1; j <= 10; ++j)
                waves[j][i] = waves[j - 1][i] + tone.partials[j - 1] *
                              std::sin(i * j * MathConstants<float>::twoPi / size);
        }
    }
    void reset() noexcept override {
        voices = {};
        channels = {};
        lfo = 0;
    }
    void render(float* const* out, int, int frames, Frame start, std::span<const Hit> events) noexcept override {
        size_t next = 0;
        for (int from = 0; from < frames;) {
            while (next < events.size() && events[next].frame <= start + from)
                event(events[next++]);
            const auto until = next < events.size() ? std::min<Frame>(frames, events[next].frame - start) : frames;
            const int count = int(std::min<Frame>(until - from, chunk));
            mix(out[0] + from, out[1] + from, count);
            from += count;
        }
    }

  private:
    static constexpr int chunk = 256;
    // Between two events a voice keeps its settings, so each one runs through the whole chunk at once.
    void mix(float* left, float* right, int count) noexcept {
        float l[chunk]{}, r[chunk]{}, wave[chunk];
        for (int i = 0; i < count; ++i) {
            wave[i] = value(sine, lfo);
            advance(lfo, 5.3f * size / rate);
        }
        for (auto& v : voices) {
            if (v.note < 0)
                continue;
            const auto& ch = channels[v.channel];
            const float base = v.increment * ch.bend, fall = v.release ? release : decay;
            const bool steady = ch.modulation == 0;
            float step = base;
            const Table* table = &waves[jlimit(0, 10, int(.48f * size / step))];
            auto voice = v;
            for (int i = 0; i < count; ++i) {
                if (!steady) {
                    step = base * (1 + ch.modulation * wave[i]);
                    table = &waves[jlimit(0, 10, int(.48f * size / step))];
                }
                voice.attack = std::min(1.f, voice.attack + attack);
                const float gain = voice.level * voice.attack * ch.volume * ch.expression;
                const float transient = step < size * .11f ? voice.onset * sine[int(voice.phase * 4) % size] : 0;
                const float a = value(*table, voice.phase), b = value(*table, voice.second);
                l[i] += gain * (.72f * a + .28f * b + transient);
                r[i] += gain * (.4f * a + .6f * b + transient);
                advance(voice.phase, step);
                advance(voice.second, step * (1 + tone.detune));
                voice.onset *= onsetDecay;
                voice.level *= fall;
                if (voice.level < .00001f) {
                    voice.note = -1;
                    break;
                }
            }
            v = voice;
        }
        for (int i = 0; i < count; ++i) {
            left[i] = std::tanh(l[i]);
            right[i] = std::tanh(r[i]);
        }
    }
};

std::mutex approvedMutex;
std::set<String> approved;
class Plugin final : public KeyInstrument {
    std::unique_ptr<AudioPluginInstance> instance;
    AudioBuffer<float> block;
    MidiBuffer midi;
    bool flush = false;

  public:
    Plugin(std::unique_ptr<AudioPluginInstance> plugin, int rate, bool offline)
        : instance(std::move(plugin)), block(instance->getTotalNumOutputChannels(), 512) {
        midi.ensureSize(16384);
        instance->setNonRealtime(offline);
        instance->prepareToPlay(rate, 512);
    }
    ~Plugin() override { instance->releaseResources(); }
    int latency() const override { return instance->getLatencySamples(); }
    void reset() noexcept override { flush = true; }
    void render(float* const* out, int, int frames, Frame start, std::span<const Hit> events) noexcept override {
        block.setSize(block.getNumChannels(), frames, false, false, true);
        block.clear();
        midi.clear();
        if (flush) {
            for (int ch = 1; ch <= 16; ++ch) {
                midi.addEvent(MidiMessage::allSoundOff(ch), 0);
                midi.addEvent(MidiMessage::allNotesOff(ch), 0);
                midi.addEvent(MidiMessage::controllerEvent(ch, 64, 0), 0);
            }
            flush = false;
        }
        for (auto h : events) {
            const uint8 bytes[]{uint8(h.status), uint8(h.note), uint8(h.velocity)};
            midi.addEvent(bytes, MidiMessage::getMessageLengthFromFirstByte(bytes[0]),
                          jlimit(0, frames - 1, int(h.frame - start)));
        }
        instance->processBlock(block, midi);
        for (int c = 0; c < 2; ++c) {
            auto* channel = block.getReadPointer(std::min(c, block.getNumChannels() - 1));
            for (int i = 0; i < frames; ++i)
                out[c][i] = std::isfinite(channel[i]) ? jlimit(-2.f, 2.f, channel[i]) : 0;
        }
    }
    std::vector<InstrumentParameter> parameters() const override {
        std::vector<InstrumentParameter> result;
        for (auto* p : instance->getParameters())
            if (p && !p->isMetaParameter())
                result.push_back({p->getName(64), p->getValue(), p->getParameterIndex()});
        return result;
    }
    bool store(KeySound& sound, int index, float value) override {
        if (isPositiveAndBelow(index, instance->getParameters().size()))
            instance->getParameters()[index]->setValueNotifyingHost(value);
        MemoryBlock data;
        instance->getStateInformation(data);
        if (data.getSize() > 2 * 1024 * 1024)
            return false;
        sound.state = data.getSize() ? data.toBase64Encoding() : String{};
        return true;
    }
};
std::unique_ptr<KeyInstrument> loadPlugin(const KeySound& sound, int rate, bool offline) {
    VST3PluginFormatHeadless format;
    OwnedArray<PluginDescription> types;
    format.findAllTypesForFile(types, sound.module);
    for (auto* type : types) {
        if (!type->isInstrument)
            continue;
        String error;
        auto plugin = format.createInstanceFromDescription(*type, rate, 512, error);
        if (!plugin || !plugin->acceptsMidi() || plugin->getTotalNumOutputChannels() < 1 ||
            plugin->getTotalNumOutputChannels() > 2 ||
            plugin->getTotalNumInputChannels() > plugin->getTotalNumOutputChannels())
            continue;
        if (sound.state.isNotEmpty()) {
            MemoryBlock data;
            const auto size = sound.state.upToFirstOccurrenceOf(".", false, false);
            if (sound.state.length() > 3000000 || size.isEmpty() || size.length() > 7 ||
                !size.containsOnly("0123456789") || size.getIntValue() > 2097152 ||
                !data.fromBase64Encoding(sound.state) || data.toBase64Encoding() != sound.state)
                return {};
            plugin->setStateInformation(data.getData(), int(data.getSize()));
        }
        auto result = std::make_unique<Plugin>(std::move(plugin), rate, offline);
        if (result->latency() < 0 || result->latency() > rate * 5)
            return {};
        return result;
    }
    return {};
}
} // namespace

bool instrumentApproved(const KeySound& patch) {
    if (patch.module.isEmpty())
        return true;
    std::lock_guard lock(approvedMutex);
    return approved.contains(patch.module);
}
bool approveInstrument(const File& file, KeySound& patch, int rate) {
    if (!file.exists() || !file.hasFileExtension("vst3"))
        return false;
    KeySound next = patch;
    if (next.module != file.getFullPathName())
        next.state.clear();
    next.module = file.getFullPathName();
    auto plugin = loadPlugin(next, rate, false);
    if (!plugin || !plugin->store(next, -1, 0))
        return false;
    std::lock_guard lock(approvedMutex);
    approved.insert(next.module);
    patch = std::move(next);
    return true;
}
std::unique_ptr<KeyInstrument> makeInstrument(const KeySound& patch, int rate, bool offline) {
    if (rate < 1)
        return {};
    if (patch.module.isEmpty())
        return std::make_unique<Synth>(patch.preset, rate);
    return instrumentApproved(patch) ? loadPlugin(patch, rate, offline) : nullptr;
}
} // namespace rocker
