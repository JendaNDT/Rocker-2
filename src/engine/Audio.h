#pragma once
#include "Live.h"
#include "Keyboard.h"
#include "Timeline.h"
#include "IdeaInput.h"
#include <atomic>
#include <cstdint>
#include <memory>

namespace rocker {
struct Reading {
    float peak, held;
    bool clipped;
    std::uint32_t activity;
};
float decibels(float amplitude) noexcept;

struct Audition {
    juce::AudioBuffer<float> a, b;
    std::atomic<bool> useB{false};
    int cursor = 0;
    float blend = 0;
    void play(float* const*, int channels, int frames) noexcept;
};

class Audio {
  public:
    // The device must be stopped before changing the channel layout.
    std::atomic<bool> measuringLoad{false};
    std::atomic<float> peakLoad{0};
    Live live;
    DrumInput drums;
    KeyboardInput keys;
    std::shared_ptr<IdeaInput> ideaInput;
    std::atomic<int> ideaPort{0};
    Timeline timeline;
    void audition(Audition*); // Detach before destroying the buffers.
    void prepare(int inputs, int sampleRate);
    void setInsurance(bool);
    void beginHitTest() noexcept { ++hitGeneration; }
    float hitPeak(int channel) const noexcept;
    void playTone() noexcept { command.store(1); }
    void stopTone() noexcept { command.store(-1); }
    Reading read(int channel) const noexcept;
    void clearClip(int channel) noexcept;
    void process(const float* const* inputs, int inputCount, float* const* outputs, int outputCount,
                 int frames) noexcept;

  private:
    std::atomic<Audition*> preview{nullptr};
    std::atomic<bool> readingPreview{false};
    std::atomic<IdeaInput*> rolling{nullptr};
    std::atomic<bool> writingIdea{false};
    bool insuranceEnabled = true;
    struct Meter {
        std::atomic<unsigned> measuredGeneration{0};
        std::atomic<float> strongest{0};
        float hold = 0;
        int remaining = 0;
        std::atomic<float> peak{0}, held{0};
        std::atomic<bool> clipped{false};
        std::atomic<std::uint32_t> activity{0};
    };
    std::unique_ptr<Meter[]> meters;
    std::atomic<unsigned> hitGeneration{1};
    int count = 0, rate = 48000, position = -1;
    std::atomic<int> command{0};
};
} // namespace rocker
