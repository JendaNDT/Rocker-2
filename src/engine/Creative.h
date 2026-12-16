#pragma once
#include "Audio.h"
#include "song/Edit.h"
#include "storage/Ideas.h"
#include <functional>

namespace rocker {
enum class Render { compare, reamp, bass, effect, comp, practice, mixes };
// Keep the five practice passes and the paired mixes within a bounded RAM budget.
constexpr int renderLimit(Render mode) {
    return mode == Render::practice ? 3000000 : mode == Render::mixes ? 24000000 : 12000000;
}
using Buffer = juce::AudioBuffer<float>;
using Effect = std::function<bool(Buffer&)>;
Effect loadEffect(const juce::File&, int rate);
struct RenderPlan {
    Render mode;
    Span range;
    int track = 0, group = 0, first = 0, second = 1, cut = 50;
    GuitarSound a, b;
    float sag = 0, bias = 0;
    juce::File cabinet;
    Effect effect;
    float wet = 1;
    std::optional<Song> alternate;
    std::map<int, int> joins;
};
std::unique_ptr<Audition> renderAudio(const Song&, const AudioLibrary&, const RenderPlan&);
Buffer stretchAudio(const Buffer&, int rate, double speed, float semitones);
void appendLayer(Song&, const Clip&);
bool doubleGuitar(Song&, int group, int first, int second, float width, const GuitarSound&,
                  const GuitarSound&);
std::vector<Hit> pattern(const Song&, int genre, int intensity, int human);
std::optional<TappedTempo> detectTempo(juce::AudioFormatReader&);
} // namespace rocker
