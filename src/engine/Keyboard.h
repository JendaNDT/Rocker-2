#pragma once
#include "MidiDrums.h"

namespace rocker {
struct KeyNote {
    Frame start = 0, end = 0;
    int pitch = 60, velocity = 100, channel = 1;
    bool operator==(const KeyNote&) const = default;
};
struct PianoPart {
    std::vector<KeyNote> notes;
    std::vector<Hit> controls;
    Frame length = 0;
    std::vector<Hit> events() const;
    PianoPart slice(Frame offset, Frame count) const;
    void quantize(Frame unit);
    void transpose(int semitones);
};
std::optional<PianoPart> readKeys(const juce::File&, int rate);
bool saveKeys(const juce::File&, int rate, Frame length, std::span<const Hit>, const BeatGrid* = nullptr);
bool validKeyEvent(const Hit&) noexcept;
juce::String keyboardWaveKey(const juce::String&, const KeySound&);
bool renderKeys(const juce::File&, const juce::File&, const KeySound&, int rate, Frame length,
                std::vector<KeyNote>* preview = nullptr);
bool exportKeyboard(const Song&, const juce::String& track, const juce::File& dir, const juce::File& file);

// Plug-ins are activated explicitly by the local musician, never by a path in a song.
bool approveInstrument(const juce::File&, KeySound&, int rate);
bool instrumentApproved(const KeySound&);
struct InstrumentParameter {
    juce::String label;
    float value = 0;
    int index = 0;
};
class KeyInstrument {
  public:
    virtual ~KeyInstrument() = default;
    virtual void render(float* const*, int, int, Frame, std::span<const Hit>) noexcept = 0;
    virtual void reset() noexcept = 0;
    virtual int latency() const { return 0; }
    virtual std::vector<InstrumentParameter> parameters() const { return {}; }
    virtual bool store(KeySound&, int, float) { return false; }
};
std::unique_ptr<KeyInstrument> makeInstrument(const KeySound&, int rate, bool offline);

class KeyboardInput {
  public:
    void prepare(int sampleRate);
    bool native(const juce::MidiMessage&) noexcept;
    bool push(Hit) noexcept;
    void silence() noexcept;
    void setMix(float gainDb, float pan) noexcept;
    bool listen(const KeySound&, int channel, float gain, float pan);
    std::span<const Hit> process(float* const*, int, int, Frame, std::span<const Hit>) noexcept;
    std::atomic<bool> overflow{false};
    std::atomic<int> lastNote{-1};
    std::atomic<bool> panic{false};
    int latency() const { return instrument ? instrument->latency() : 0; }

  private:
    HitQueue queue;
    std::array<Hit, 1024> events{};
    std::array<Hit, 512> monitored{};
    std::unique_ptr<KeyInstrument> instrument;
    KeySound patch;
    int rate = 48000, preparedRate = 0, channel = 0;
    std::atomic<float> gains[2]{{1.f}, {1.f}};
    std::atomic<bool> enabled{false}, reading{false};
};
} // namespace rocker
