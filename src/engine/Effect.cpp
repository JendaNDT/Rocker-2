#include "Creative.h"
#include <juce_audio_processors_headless/juce_audio_processors_headless.h>

namespace rocker {
using namespace juce;
// Only the explicitly selected module is opened. No directory scanning or automatic project loads.
Effect loadEffect(const File& module, int rate) {
    if (!module.hasFileExtension("vst3") || !module.exists())
        return {};
    VST3PluginFormatHeadless format;
    OwnedArray<PluginDescription> descriptions;
    format.findAllTypesForFile(descriptions, module.getFullPathName());
    constexpr int block = 512;
    for (auto* description : descriptions) {
        if (description->isInstrument)
            continue;
        auto instance = format.createInstanceFromDescription(*description, rate, block);
        if (!instance || instance->getTotalNumInputChannels() != 2 ||
            instance->getTotalNumOutputChannels() != 2)
            continue;
        instance->setNonRealtime(true);
        instance->prepareToPlay(rate, block);
        auto plugin = std::shared_ptr<AudioPluginInstance>(instance.release(), [](AudioPluginInstance* p) {
            MessageManager::callAsync(
                [owner = std::shared_ptr<AudioPluginInstance>(p)] { owner->releaseResources(); });
        });
        return [plugin, rate](Buffer& buffer) {
            const int latency = plugin->getLatencySamples();
            if (latency < 0 || latency > rate * 5)
                return false;
            const int n = buffer.getNumSamples();
            Buffer temp(2, block);
            MidiBuffer midi;
            for (int start = 0; start < n + latency; start += block) {
                temp.clear();
                midi.clear();
                if (start < n)
                    for (int c = 0; c < 2; ++c)
                        temp.copyFrom(c, 0, buffer, c, start, std::min(n - start, int(block)));
                plugin->processBlock(temp, midi);
                int from = std::max(0, latency - start);
                int count = std::min(int(block), n + latency - start) - from;
                if (count > 0)
                    for (int c = 0; c < 2; ++c)
                        buffer.copyFrom(c, start + from - latency, temp, c, from, count);
            }
            return true;
        };
    }
    return {};
}
} // namespace rocker
