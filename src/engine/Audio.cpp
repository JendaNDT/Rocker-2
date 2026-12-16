#include "Audio.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <limits>
#include <chrono>
#include <juce_audio_basics/juce_audio_basics.h>

namespace rocker {
static_assert(std::atomic<float>::is_always_lock_free && std::atomic<int>::is_always_lock_free &&
              std::atomic<bool>::is_always_lock_free && std::atomic<std::uint32_t>::is_always_lock_free);
float decibels(float value) noexcept {
    return value > 0 ? 20.0f * std::log10(value) : -std::numeric_limits<float>::infinity();
}
void Audition::play(float* const* out, int channels, int frames) noexcept {
    const bool paired = b.getNumSamples() == a.getNumSamples();
    const float target = paired && useB.load() ? 1.f : 0.f;
    for (int i = 0; i < frames; ++i) {
        blend += std::clamp(target - blend, -1.f / 128, 1.f / 128);
        for (int c = 0; c < std::min(2, channels); ++c)
            if (out[c]) {
                const auto x = a.getSample(c, cursor);
                out[c][i] += paired ? x + blend * (b.getSample(c, cursor) - x) : x;
            }
        if (++cursor == a.getNumSamples())
            cursor = 0;
    }
}
void Audio::audition(Audition* next) {
    preview.store(nullptr);
    while (readingPreview.load())
        std::this_thread::yield();
    preview.store(next);
}
void Audio::prepare(int inputs, int sampleRate) {
    count = inputs;
    rate = sampleRate;
    live.prepare(rate);
    drums.prepare(rate);
    keys.prepare(rate);
    ideaInput = inputs > 0 ? std::make_shared<IdeaInput>(rate, insuranceEnabled) : nullptr;
    rolling.store(ideaInput.get());
    position = -1;
    command = 0;
    meters = std::make_unique<Meter[]>(count);
}
void Audio::setInsurance(bool enabled) {
    if (enabled == insuranceEnabled)
        return;
    insuranceEnabled = enabled;
    auto next = count > 0 ? std::make_shared<IdeaInput>(rate, enabled) : nullptr;
    rolling.store(nullptr);
    while (writingIdea.load())
        std::this_thread::yield();
    ideaInput = std::move(next);
    rolling.store(ideaInput.get());
}
Reading Audio::read(int channel) const noexcept {
    if (channel < 0 || channel >= count)
        return {};
    const auto& m = meters[channel];
    return {m.peak.load(), m.held.load(), m.clipped.load(), m.activity.load(std::memory_order_relaxed)};
}
float Audio::hitPeak(int channel) const noexcept {
    if (channel < 0 || channel >= count ||
        meters[channel].measuredGeneration.load() != hitGeneration.load())
        return 0;
    return meters[channel].strongest.load();
}
void Audio::clearClip(int channel) noexcept {
    if (channel >= 0 && channel < count)
        meters[channel].clipped = false;
}
void Audio::process(const float* const* inputs, int inputCount, float* const* outputs, int outputCount,
                    int frames) noexcept {
    juce::ScopedNoDenormals denormals;
    const auto start = std::chrono::steady_clock::now();
    auto hits = drums.block(frames, juce::Time::getMillisecondCounterHiRes() * .001);
    const auto generation = hitGeneration.load();
    for (int c = 0; c < count; ++c) {
        auto& m = meters[c];
        const float* samples = c < inputCount ? inputs[c] : nullptr;
        float peak = 0;
        for (int i = 0; i < frames; ++i) {
            const float sample = samples ? std::abs(samples[i]) : 0;
            peak = std::max(peak, sample);
            if (sample >= m.hold || --m.remaining <= 0) {
                m.hold = sample;
                m.remaining = (3 * rate + 1) / 2;
            }
        }
        // Keep short plucks visible to input identification between UI polls (-36 dBFS).
        if (peak >= 0.015848932f)
            m.activity.fetch_add(1, std::memory_order_relaxed);
        if (m.measuredGeneration.load() != generation) {
            m.strongest.store(peak);
            m.measuredGeneration.store(generation);
        } else if (peak > m.strongest.load()) {
            m.strongest.store(peak);
        }
        m.peak.store(peak);
        m.held.store(m.hold);
        if (peak >= 0.9885530947f)
            m.clipped.store(true); // 10^(-0.1/20)
    }
    int port = ideaPort.load();
    writingIdea.store(true);
    if (auto* buffer = rolling.load(); buffer && port >= 0 && port < inputCount)
        buffer->push(inputs[port], frames);
    writingIdea.store(false);
    const auto action = command.exchange(0);
    if (action != 0)
        position = action > 0 ? 0 : -1;
    for (int c = 0; c < outputCount; ++c)
        if (outputs[c])
            std::fill_n(outputs[c], frames, 0.0f);
    for (int i = 0; i < frames && position >= 0; ++i) {
        const float value = static_cast<float>(
            0.125892541179 * std::sin(2.0 * std::numbers::pi * 440.0 * position / rate));
        if (outputCount > 0 && outputs[0] &&
            (outputCount == 1 || position < rate || position >= 2 * rate))
            outputs[0][i] = value;
        if (outputCount > 1 && outputs[1] && position >= rate)
            outputs[1][i] = value;
        if (++position == 3 * rate)
            position = -1;
    }
    live.render(inputs, inputCount, outputs, outputCount, frames);
    auto events = keys.process(outputs, outputCount, frames, drums.position, hits);
    timeline.process(inputs, inputCount, outputs, outputCount, frames, events, drums.position,
                     drums.overflow.exchange(false) | keys.overflow.exchange(false));
    readingPreview.store(true);
    if (auto* p = preview.load())
        p->play(outputs, outputCount, frames);
    readingPreview.store(false);
    drums.render(outputs, outputCount, frames, hits);
    if (frames > 0) {
        const auto elapsed =
            std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
        float load = 0.95f * live.cpuPercent.load() + 0.05f * elapsed * 100 * rate / frames;
        live.cpuPercent.store(load);
        if (measuringLoad.load(std::memory_order_relaxed) &&
            load > peakLoad.load(std::memory_order_relaxed))
            peakLoad.store(load, std::memory_order_relaxed);
    }
}
} // namespace rocker
