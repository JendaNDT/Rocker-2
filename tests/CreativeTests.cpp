#include <juce_events/juce_events.h>
#include "engine/Creative.h"
#include <catch2/catch_test_macros.hpp>
#include <cmath>

namespace {
using namespace rocker;
using namespace juce;
TEST_CASE("Bar notes and error locations survive project round trips", "[creative]") {
    Song song;
    song.title = "Cue";
    song.cues[3] = {"Dm G", u8"Návrat"};
    song.mistakes = {5, 80000};
    bool bad = false;
    auto read = Song::parse(JSON::parse(JSON::toString(song.json())), bad);
    REQUIRE(read);
    CHECK_FALSE(bad);
    CHECK(read->cues == song.cues);
    CHECK(read->mistakes == song.mistakes);
}
TEST_CASE("Detection finds regular transients and ignores silence", "[creative]") {
    TemporaryFile file(".wav");
    Buffer clicks(1, 6 * 48000);
    clicks.clear();
    auto detect = [&]() {
        auto writer = waveWriter(file.getFile(), 48000, 1);
        REQUIRE(writer);
        REQUIRE(writer->writeFromAudioSampleBuffer(clicks, 0, clicks.getNumSamples()));
        writer.reset();
        auto reader = waveReader(file.getFile());
        REQUIRE(reader);
        return detectTempo(*reader);
    };
    CHECK_FALSE(detect());
    REQUIRE(file.getFile().deleteFile());
    for (int i = 1200; i < clicks.getNumSamples(); i += 24000)
        clicks.setSample(0, i, 1);
    auto result = detect();
    REQUIRE(result);
    CHECK(result->bpm == 120);
    CHECK(result->firstBeat == 1200);
}
TEST_CASE("Practice holds pitch and bass drops by one octave", "[creative]") {
    Buffer source(2, 48000);
    for (int c = 0; c < 2; ++c)
        for (int i = 0; i < 48000; ++i)
            source.setSample(c, i, .3f * std::sin(i * MathConstants<double>::twoPi * 440 / 48000));
    auto frequency = [](const Buffer& buffer) {
        auto* x = buffer.getReadPointer(0);
        int count = 0;
        for (int i = 12000; i < 36000; ++i)
            count += x[i - 1] < 0 && x[i] >= 0;
        return count * 2;
    };
    auto slow = stretchAudio(source, 48000, .6, 0);
    auto bass = stretchAudio(source, 48000, 1, -12);
    CHECK(slow.getNumSamples() == 80000);
    CHECK(bass.getNumSamples() == 48000);
    CHECK(std::abs(frequency(slow) - 440) <= 4);
    CHECK(std::abs(frequency(bass) - 220) <= 4);
}
TEST_CASE("Six MIDI patterns respect section boundaries, meter and velocity", "[creative]") {
    Song song;
    song.bars = 4;
    song.grid = {44100, 3, 4, 117};
    song.initOrder();
    REQUIRE(song.splitSection(2));
    song.sections.at(song.order.back().section).name = u8"Refrén";
    std::vector<std::vector<Hit>> styles;
    for (int i = 0; i < 6; ++i) {
        auto hits = pattern(song, i, 90, 0);
        CHECK(std::find(styles.begin(), styles.end(), hits) == styles.end());
        styles.push_back(hits);
        CHECK(std::any_of(hits.begin(), hits.end(),
                          [&](Hit h) { return h.note == 45 && h.frame < song.barFrame(2); }));
        CHECK(std::any_of(hits.begin(), hits.end(),
                          [&](Hit h) { return h.note == 46 && h.frame > song.barFrame(2); }));
        auto loose = pattern(song, i, 127, 100);
        CHECK(loose != hits);
        for (auto hit : loose) {
            REQUIRE(hit.frame >= 0);
            REQUIRE(hit.frame < song.end());
            REQUIRE(hit.velocity <= 127);
            REQUIRE(hit.velocity > 0);
        }
    }
}
TEST_CASE("A new layer across linked sections plays only once per occurrence", "[creative]") {
    Song song;
    song.bars = 2;
    song.initOrder();
    REQUIRE(song.repeatSection(0, 1));
    appendLayer(song, {"c", "g", "asset", 0, 0, song.end()});
    song.commitClips();
    REQUIRE(song.clips.size() == 2);
    CHECK(song.clips[0].position == 0);
    CHECK(song.clips[1].position == song.barFrame(2));
    CHECK(song.clips[1].offset == 0);
}
TEST_CASE("Silent click skips two bars and returns in phase", "[creative]") {
    Song song;
    song.grid = {48000, 4, 4, 120};
    Performance metronome(song, {}, 0, false, true, 0);
    metronome.gapClick = true;
    Buffer bar(2, int(song.barFrame(1)));
    for (int i = 0; i < 7; ++i) {
        bar.clear();
        metronome.process(nullptr, 0, bar.getArrayOfWritePointers(), 2, bar.getNumSamples());
        CHECK((bar.getMagnitude(0, bar.getNumSamples()) > .001f) == (i % 6 < 4));
    }
}
TEST_CASE("Distinct takes support stereo, crossfades, custom IRs and matched audition", "[creative]") {
    TemporaryFile temp;
    auto dir = temp.getFile();
    REQUIRE(dir.getChildFile("Zvuk").createDirectory().wasOk());
    Song song;
    song.title = "Tests";
    song.tracks = {{"g", "Guitar", "kytara"}};
    TakeGroup group{"take", "g", 0, 48000};
    for (int i = 0; i < 2; ++i) {
        String id(i);
        Buffer buffer(1, 48000);
        FloatVectorOperations::fill(buffer.getWritePointer(0), i ? -.25f : .25f, 48000);
        song.assets.push_back({id, "Zvuk/" + id + ".wav", 48000, 1});
        auto writer = waveWriter(dir.getChildFile(song.assets.back().path), 48000, 1);
        REQUIRE(writer);
        REQUIRE(writer->writeFromAudioSampleBuffer(buffer, 0, 48000));
        group.attempts.push_back({id, 1, false, {{id, "g", id, 0, 0, 48000}}});
    }
    group.active = 1;
    song.groups.push_back(group);
    AudioLibrary audio;
    REQUIRE(audio.load(song, dir));
    RenderPlan plan{Render::comp, {0, 48000}};
    auto comp = renderAudio(song, audio, plan);
    REQUIRE(comp);
    CHECK(comp->a.getSample(0, 23000) > .1f);
    CHECK(std::abs(comp->a.getSample(0, 24000)) < .001f);
    CHECK(comp->a.getSample(0, 25000) < -.1f);
    plan.joins = {{25, 1}, {75, 0}};
    auto multi = renderAudio(song, audio, plan);
    REQUIRE(multi);
    CHECK(multi->a.getSample(0, 5000) > .1f);
    CHECK(multi->a.getSample(0, 23000) < -.1f);
    CHECK(multi->a.getSample(0, 44000) > .1f);
    plan.mode = Render::mixes;
    plan.alternate = song;
    plan.alternate->masterDb = -6;
    auto mixes = renderAudio(song, audio, plan);
    REQUIRE(mixes);
    CHECK(std::abs(mixes->a.getSample(0, 12000) - mixes->b.getSample(0, 12000)) < .00001f);
    plan.mode = Render::effect;
    plan.effect = [](Buffer& input) {
        input.applyGain(.5f);
        return true;
    };
    plan.wet = .5f;
    auto fx = renderAudio(song, audio, plan);
    REQUIRE(fx);
    CHECK(std::abs(fx->a.getSample(0, 12000) - .75f * comp->a.getSample(0, 12000)) < .00001f);
    plan.mode = Render::compare;
    plan.a = {"Clean", presets[0], true};
    plan.b = {"Lead", presets[2], true};
    plan.sag = .6f;
    plan.bias = .1f;
    TemporaryFile ir(".wav");
    Buffer impulse(1, 100);
    impulse.clear();
    impulse.setSample(0, 0, 1);
    auto writer = waveWriter(ir.getFile(), 44100, 1);
    REQUIRE(writer->writeFromAudioSampleBuffer(impulse, 0, 100));
    writer.reset();
    plan.cabinet = ir.getFile();
    auto ab = renderAudio(song, audio, plan);
    REQUIRE(ab);
    CHECK(std::abs(ab->a.getRMSLevel(0, 0, 48000) - ab->b.getRMSLevel(0, 0, 48000)) < .00001f);
    Buffer dest(2, 512);
    dest.clear();
    ab->useB = true;
    ab->play(dest.getArrayOfWritePointers(), 2, 512);
    CHECK(std::abs(dest.getSample(0, 511) - ab->b.getSample(0, 511)) < .00001f);
    CHECK_FALSE(doubleGuitar(song, 0, 1, 1, .8f, plan.a, plan.b));
    REQUIRE(doubleGuitar(song, 0, 0, 1, .8f, plan.a, plan.b));
    CHECK(song.tracks[0].mute);
    CHECK(song.tracks[1].pan == -.8f);
    CHECK(song.tracks[2].pan == .8f);
    CHECK(song.groups.front() == group);
    CHECK(song.clips[0].asset != song.clips[1].asset);
    audio.data.clear();
    REQUIRE(dir.deleteRecursively());
}
} // namespace

TEST_CASE("Only explicitly selected stereo VST3 effects are rendered", "[creative]") {
    using namespace juce;
    using namespace rocker;
    CHECK_FALSE(loadEffect(File{}, 48000));
    auto module = SystemStats::getEnvironmentVariable("ROCKER_GAIN_VST3", {});
    if (module.isEmpty())
        return;
    ScopedJuceInitialiser_GUI gui;
    auto effect = loadEffect(File(module), 48000);
    REQUIRE(effect);
    Buffer input(2, 1234);
    for (int c = 0; c < 2; ++c)
        FloatVectorOperations::fill(input.getWritePointer(c), .2f, input.getNumSamples());
    REQUIRE(effect(input));
    for (int c = 0; c < 2; ++c)
        for (auto index : {0, 511, 512, 1233})
            CHECK(std::abs(input.getSample(c, index) - .1f) < .001f);
}
