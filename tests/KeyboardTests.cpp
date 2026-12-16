#include <juce_events/juce_events.h>
#include "engine/Audio.h"
#include "song/Edit.h"
#include <catch2/catch_test_macros.hpp>
using namespace rocker;
using namespace juce;
namespace {
struct Folder {
    File dir = File::getSpecialLocation(File::tempDirectory).getChildFile(Uuid().toString());
    Folder() { REQUIRE(dir.createDirectory().wasOk()); }
    ~Folder() { dir.deleteRecursively(); }
};
const std::vector<Hit> keys{{100, 60, 110, 0x92}, {100, 64, 101, 0x92}, {100, 67, 94, 0x92},
                            {440, 64, 127, 0xb2}, {1200, 1, 80, 0xb2}, {1900, 0, 100, 0xe2},
                            {2400, 60, 0, 0x82}, {2800, 64, 0, 0x92}, {3500, 67, 0, 0x82},
                            {11000, 64, 0, 0xb2}};
} // namespace

TEST_CASE("Keyboard files preserve chords, controls and note lengths at project speed", "[keys]") {
    Folder folder;
    auto file = folder.dir.getChildFile("keys.mid");
    for (int rate : {44100, 48000, 96000}) {
        REQUIRE(saveKeys(file, rate, 24000, keys));
        auto part = readKeys(file, rate);
        REQUIRE(part);
        REQUIRE(part->notes.size() == 3);
        CHECK(part->notes[0] == KeyNote{100, 2400, 60, 110, 3});
        CHECK(part->notes[1].end == 2800);
        CHECK(part->controls == std::vector<Hit>{keys[3], keys[4], keys[5], keys[9]});
        CHECK(part->length == 24000);
        auto cut = part->slice(300, 2400);
        CHECK(cut.notes[0].start == 0);
        CHECK(cut.notes[0].end == 2100);
        part->quantize(240);
        CHECK(part->notes[0].start == 0);
        CHECK(part->notes[0].end == 2300);
        part->transpose(12);
        CHECK(part->notes[0].pitch == 72);
        BeatGrid grid;
        grid.rate = rate;
        grid.bpm = 117;
        REQUIRE(saveKeys(file, rate, part->length, part->events(), &grid));
        auto midi = readKeys(file, rate);
        REQUIRE(midi);
        REQUIRE(midi->notes.size() == 3);
        CHECK(std::abs(midi->notes[0].end - 2300) < rate / 1000);
        CHECK(midi->notes[0].velocity == 110);
    }
}

TEST_CASE("Keyboard and drum takes stay separate, survive recovery and render into the mix", "[keys]") {
    Folder folder;
    Song song;
    song.title = "Trio";
    song.tracks = {{"k", "Keys", "keys", {}, true}, {"d", "Drums", "midi", {}, true}};
    song.tracks[0].midiChannel = 3;
    song.tracks[0].keys.preset = 2;
    AudioLibrary library;
    Performance p(song, library, 0, true, false, 0);
    REQUIRE(p.arm(song, folder.dir, {}, 0, false));
    auto all = keys;
    all.push_back({5000, 52, 127, 0x91});
    all.push_back({0, 36, 90});
    p.process(nullptr, 0, nullptr, 0, 24000, all);
    p.finishDisk();
    REQUIRE(recoverTake(song, folder.dir, p.journal));
    REQUIRE(song.clips.size() == 2);
    REQUIRE(song.assets.size() == 2);
    REQUIRE(song.assets[0].keyboard);
    auto part = readKeys(folder.dir.getChildFile(song.assets[0].path), song.grid.rate);
    REQUIRE(part);
    REQUIRE(part->notes.size() == 3);
    CHECK(part->controls.size() == 4);
    auto drum = readMidi(folder.dir.getChildFile(song.assets[1].path), song.grid.rate);
    REQUIRE(drum);
    REQUIRE(drum->size() == 1);
    CHECK(drum->front().note == 36);
    REQUIRE(song.save(folder.dir));
    bool damaged = false;
    auto loaded = Song::load(folder.dir, damaged);
    REQUIRE(loaded);
    CHECK_FALSE(damaged);
    REQUIRE(loaded->tracks[0].keys.preset == 2);
    CHECK(loaded->tracks[0].midiChannel == 3);
    REQUIRE(loaded->assets[0].keyboard);
    auto copied = copySpan(*loaded, "k", {0, 12000});
    CHECK_FALSE(pasteAt(*loaded, "d", 0, copied));
    REQUIRE(library.load(*loaded, folder.dir));
    const auto exported = folder.dir.getChildFile("export.mid");
    REQUIRE(exportKeyboard(*loaded, "k", folder.dir, exported));
    auto exportedNotes = readKeys(exported, song.grid.rate);
    REQUIRE(exportedNotes);
    CHECK(exportedNotes->notes.size() == 3);
    CHECK(exportedNotes->controls.size() == 4);
    loaded->tracks[1].mute = true;
    auto output = folder.dir.getChildFile("mix.wav");
    REQUIRE(renderSong(*loaded, library, output, 0, 24000));
    auto reader = waveReader(output);
    REQUIRE(reader);
    AudioBuffer<float> wave(2, 24000);
    REQUIRE(reader->read(&wave, 0, 24000, 0, true, true));
    CHECK(wave.getMagnitude(5000, 5000) > .02f);
    CHECK(wave.getMagnitude(22000, 1900) < .001f);
    auto old = library.waveFor(loaded->tracks[0], loaded->assets[0].id)->second;
    loaded->tracks[0].keys.preset = 5;
    REQUIRE(library.load(*loaded, folder.dir));
    CHECK(library.waveFor(loaded->tracks[0], loaded->assets[0].id)->second != old);
}

TEST_CASE("Keyboard monitor handles all voices, mute, channel filter and panic", "[keys]") {
    KeyboardInput input;
    input.prepare(48000);
    AudioBuffer<float> audio(2, 1024);
    for (int i = 0; i < 7; ++i) {
        REQUIRE(input.listen(KeySound{i}, 3, 0, 0));
        audio.clear();
        REQUIRE(input.push({0, 60, 110, 0x91}));
        input.process(audio.getArrayOfWritePointers(), 2, 1024, 0, {});
        CHECK(audio.getMagnitude(0, 1024) == 0);
        REQUIRE(input.push({1024, 60, 110, 0x92}));
        input.process(audio.getArrayOfWritePointers(), 2, 1024, 1024, {});
        CHECK(audio.getMagnitude(0, 1024) > .001f);
        input.panic = true;
        audio.clear();
        input.process(audio.getArrayOfWritePointers(), 2, 1024, 2048, {});
        CHECK(audio.getMagnitude(0, 1024) == 0);
    }
    input.silence();
    REQUIRE(input.native(MidiMessage::noteOn(3, 64, uint8(100))));
    REQUIRE(input.native(MidiMessage::noteOff(3, 64)));
    auto events = input.process(audio.getArrayOfWritePointers(), 2, 512, 0, {});
    REQUIRE(events.size() == 2);
    CHECK(events[1].status == 0x82);
    CHECK(audio.getMagnitude(0, 512) == 0);
}

TEST_CASE("VST3i requires approval and preserves its parameters", "[keys]") {
    ScopedJuceInitialiser_GUI gui;
    KeySound sound;
    sound.module = "/not/automatically/loaded.vst3";
    CHECK_FALSE(makeInstrument(sound, 48000, false));
    const auto path = SystemStats::getEnvironmentVariable("ROCKER_KEYS_VST3", {});
    if (path.isEmpty())
        return;
    REQUIRE(approveInstrument(File(path), sound, 48000));
    auto plugin = makeInstrument(sound, 48000, false);
    REQUIRE(plugin);
    auto parameters = plugin->parameters();
    REQUIRE(!parameters.empty());
    REQUIRE(plugin->store(sound, parameters.front().index, .75f));
    REQUIRE(sound.state.isNotEmpty());
    Song project;
    project.title = "Plugin";
    project.tracks.push_back({"k", "Keys", "keys"});
    project.tracks.front().keys = sound;
    bool damaged = false;
    auto reopened = Song::parse(project.json(), damaged);
    REQUIRE(reopened);
    CHECK_FALSE(damaged);
    REQUIRE(reopened->tracks.front().keys == sound);
    auto restored = makeInstrument(sound, 48000, true);
    REQUIRE(restored);
    CHECK(std::abs(restored->parameters().front().value - .75f) < .01f);
    AudioBuffer<float> block(2, 512);
    const std::vector<Hit> notes{{10, 60, 120, 0x90}, {120, 60, 0, 0x80}};
    restored->render(block.getArrayOfWritePointers(), 2, 512, 0, notes);
    CHECK(block.getMagnitude(0, 10) == 0);
    CHECK(block.getMagnitude(10, 110) > .7f);
    CHECK(block.getMagnitude(120, 392) == 0);
}

TEST_CASE("Keyboard loop keeps all passes and MIDI export follows the chosen one", "[keys]") {
    Folder folder;
    Song song;
    song.title = "Loop";
    song.bars = 1;
    song.tracks.push_back({"k", "Keys", "keys", {}, true});
    REQUIRE(song.save(folder.dir));
    constexpr int pass = 4800;
    Performance take(song, {}, 0, true, false, 0, false, LoopSpan{0, pass});
    REQUIRE(take.arm(song, folder.dir, {}, 128, false, 60));
    for (int i = 0; i < 3; ++i) {
        const Frame start = i * pass;
        const std::array<Hit, 2> events{{{start + 300, 60 + i, 90, 0x90},
                                         {start + 2400, 60 + i, 0, 0x80}}};
        take.process(nullptr, 0, nullptr, 0, pass, events, start);
        REQUIRE(take.drain());
    }
    REQUIRE(take.requestLoopStop());
    take.process(nullptr, 0, nullptr, 0, 512, {}, pass * 3);
    take.finishDisk();
    REQUIRE(recoverTake(song, folder.dir, take.journal));
    REQUIRE(song.groups.size() == 1);
    REQUIRE(song.groups[0].attempts.size() == 3);
    const auto midi = folder.dir.getChildFile("pass.mid");
    for (int i = 1; i <= 3; ++i) {
        song.groups[0].active = i;
        REQUIRE(exportKeyboard(song, "k", folder.dir, midi));
        auto part = readKeys(midi, 48000);
        REQUIRE(part);
        REQUIRE(part->notes.size() == 1);
        CHECK(part->notes[0].pitch == 59 + i);
        CHECK(std::abs(part->notes[0].start - 240) < 30);
    }
}
