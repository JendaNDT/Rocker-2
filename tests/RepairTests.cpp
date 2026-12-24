#include "FakeDevice.h"
#include "storage/ProjectFiles.h"
#include "ui/ScaledStudio.h"
#include "ui/Strings.h"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <cmath>
#include <set>
using namespace rocker;
using namespace juce;
using Catch::Matchers::WithinAbs;

namespace {
struct Temp {
    File dir =
        File::getSpecialLocation(File::tempDirectory).getChildFile("rocker-repair-" + Uuid().toString());
    File file = dir.getChildFile("nastaveni.json");
    ~Temp() { dir.deleteRecursively(); }
};
template <class T> T* find(Component& root, const String& name) {
    for (auto* c : root.getChildren()) {
        if (c->getName() == name)
            if (auto* result = dynamic_cast<T*>(c))
                return result;
        if (auto* result = find<T>(*c, name))
            return result;
    }
    return nullptr;
}
void click(Studio& view, const String& name) {
    auto* b = find<Button>(view, name);
    INFO(name.toStdString());
    REQUIRE(b);
    REQUIRE(b->isEnabled());
    b->onClick();
    view.resized();
}
void fits(const Studio& view) {
    auto errors = view.layoutErrors();
    INFO(errors.joinIntoString(" / ").toStdString());
    REQUIRE(errors.isEmpty());
}
void snapshot(Studio& view, const char* name) {
    auto dest = SystemStats::getEnvironmentVariable("ROCKER_SNAPSHOTS", {});
    if (dest.isEmpty())
        return;
    auto image = view.createComponentSnapshot(view.getLocalBounds(), true, 1.f);
    auto file = File(dest).getChildFile(String(name) + "-1280.png");
    REQUIRE(File(dest).createDirectory().wasOk());
    file.deleteFile();
    FileOutputStream stream(file);
    REQUIRE(PNGImageFormat().writeImageToStream(image, stream));
}
MouseEvent mouse(Component& c, float x, float y, int mods = 0, int clicks = 1) {
    return MouseEvent(Desktop::getInstance().getMainMouseSource(), {x, y}, ModifierKeys(mods), 0, 0, 0, 0, 0,
                      &c, &c, Time::getCurrentTime(), {x, y}, Time::getCurrentTime(), clicks, false);
}
Asset sound(const File& dir, Frame length, float level) {
    Asset a{Uuid().toString(), {}, length, 1};
    a.path = "Zvuk/" + a.id + ".wav";
    REQUIRE(dir.getChildFile("Zvuk").createDirectory().wasOk());
    auto writer = waveWriter(dir.getChildFile(a.path), 48000, 1);
    REQUIRE(writer);
    AudioBuffer<float> block(1, int(length));
    FloatVectorOperations::fill(block.getWritePointer(0), level, int(length));
    REQUIRE(writer->writeFromAudioSampleBuffer(block, 0, int(length)));
    return a;
}
void open(Temp& temp, const File& dir) {
    Settings config;
    config.visited = true;
    config.lastSong = dir.getFullPathName();
    REQUIRE(config.save(temp.file));
}
Song stored(const File& dir) {
    bool damaged = false;
    auto song = Song::load(dir, damaged);
    REQUIRE(song);
    REQUIRE_FALSE(damaged);
    return *song;
}
// One second per bar keeps the positions readable.
Song seconds(int bars) {
    Song song;
    song.title = "Riff";
    song.grid.bpm = 240;
    song.bars = bars;
    song.tracks = {{"g", "Kytara", "jine", {"In 1"}, true}};
    return song;
}
String record(Song& song, Frame at, Frame length, const String& track = "g", String id = {}) {
    const auto before = song;
    if (id.isEmpty())
        id = Uuid().toString();
    const auto asset = id + track;
    song.assets.push_back({asset, "Zvuk/" + asset + ".wav", length});
    REQUIRE(song.addRecording({asset, track, asset, at, 0, length}, at, 1, id, before));
    return asset;
}
String heardAt(const Song& song, Frame at, const String& track = "g") {
    StringArray found;
    for (const auto& clip : song.heard(track, at, at + 1))
        found.add(clip.asset + "@" + String(clip.offset));
    return found.joinIntoString("+");
}
constexpr Frame second = 48000;
} // namespace

TEST_CASE("Recording the same place again keeps one audible take and a list of attempts", "[takes]") {
    ScopedJuceInitialiser_GUI gui;
    Temp temp;
    test::FakeDevice fake;
    const auto dir = temp.dir.getChildFile("song");
    auto song = seconds(4);
    REQUIRE(song.save(dir));
    ViewState view;
    view.click = view.countIn = false;
    REQUIRE(view.save(dir));
    open(temp, dir);
    Studio studio(fake, temp.file);
    click(studio, cs::resume);
    auto process = [&](float level, int frames) {
        return fake.process({std::vector<float>(size_t(frames), level)}, frames);
    };
    auto take = [&](float level, int frames, const String& action) {
        if (action == cs::recordSong)
            click(studio, cs::atStart);
        click(studio, action);
        // The older take on this track stays silent while the new one is recorded.
        process(0, 2048);
        CHECK(std::abs(process(level, frames)[0][size_t(frames / 2)]) < 1e-6f);
        click(studio, cs::stopSong);
    };
    auto level = [&] {
        click(studio, cs::atStart);
        click(studio, cs::playSong);
        const auto out = process(0, 24000)[0][20000] * std::sqrt(2.f);
        click(studio, cs::stopSong);
        return out;
    };
    take(.25f, 48000, cs::recordSong);
    CHECK_THAT(level(), WithinAbs(.25, 1e-5));
    CHECK(stored(dir).groups.empty());
    take(.10f, 48000, cs::recordSong);
    CHECK_THAT(level(), WithinAbs(.10, 1e-5));
    take(.05f, 60000, cs::recordSong);
    CHECK_THAT(level(), WithinAbs(.05, 1e-5));
    take(.02f, 48000, cs::repeatTake);
    CHECK_THAT(level(), WithinAbs(.02, 1e-5));
    CHECK(studio.statusText().isEmpty());
    const auto saved = stored(dir);
    REQUIRE(saved.clips.size() == 1);
    REQUIRE(saved.groups.size() == 1);
    REQUIRE(saved.groups[0].attempts.size() == 3);
    click(studio, cs::editMode);
    for (auto [name, expected] : std::initializer_list<std::pair<String, double>>{
             {"Pokus 1", .25}, {"Pokus 2", .10}, {"Pokus 3", .05}, {"Pokus 4", .02}}) {
        click(studio, name);
        click(studio, cs::keepAttempt);
        click(studio, cs::stopSong);
        CHECK_THAT(level(), WithinAbs(expected, 1e-5));
    }
    fits(studio);
}

TEST_CASE("A repeated chorus plays one pass of a recording across the song", "[takes]") {
    auto song = seconds(2);
    REQUIRE(song.splitSection(1));
    REQUIRE(song.repeatSection(1, 2));
    REQUIRE(song.repeatSection(1, 3)); // One verse and three linked choruses.
    const auto asset = record(song, 0, 4 * second + 700);
    CHECK(heardAt(song, second / 2) == asset + "@24000");
    for (int bar : {1, 2, 3})
        CHECK(heardAt(song, bar * second + 100) == asset + "@48100");
    CHECK(heardAt(song, 4 * second + 100) == asset + "@192100");
    // The later passes are kept and one choice applies to every linked chorus.
    auto chorus = std::find_if(song.groups.begin(), song.groups.end(),
                               [](const TakeGroup& g) { return g.from == 2 * second; });
    REQUIRE(chorus != song.groups.end());
    REQUIRE(chorus->attempts.size() == 2);
    CHECK(chorus->active == 0);
    auto choice = *chorus;
    choice.active = 2;
    song.commitGroup(choice);
    for (int bar : {1, 2, 3})
        CHECK(heardAt(song, bar * second + 100) == asset + "@144100");
    bool damaged = false;
    const auto parsed = Song::parse(JSON::parse(JSON::toString(song.json())), damaged);
    REQUIRE(parsed);
    CHECK_FALSE(damaged);
    CHECK(heardAt(*parsed, second + 100) == asset + "@144100");
}

TEST_CASE("Recording again over an arranged song replaces what it covers in every section", "[takes]") {
    auto song = seconds(6);
    REQUIRE(song.splitSection(3));
    const auto first = record(song, 0, 6 * second);
    const auto again = record(song, 0, 6 * second);
    CHECK(heardAt(song, second) == again + "@48000");
    CHECK(heardAt(song, 5 * second) == again + "@240000");
    const auto shorter = record(song, 0, 4 * second);
    CHECK(heardAt(song, second) == shorter + "@48000");
    CHECK(heardAt(song, 3 * second + 9) == shorter + "@144009");
    CHECK(heardAt(song, 5 * second) == again + "@240000");
    REQUIRE(song.groups.size() == 2);
    auto choice = song.groups[0];
    REQUIRE(choice.attempts.size() == 2);
    choice.active = 0;
    song.commitGroup(choice);
    CHECK(heardAt(song, second) == first + "@48000");
    CHECK(heardAt(song, 5 * second) == first + "@240000");
    choice.active = 1;
    song.commitGroup(choice);
    CHECK(heardAt(song, second) == again + "@48000");
    CHECK(heardAt(song, 5 * second) == again + "@240000");
}

TEST_CASE("Phrase edges are trimmed and distant phrases stay ordinary clips", "[takes]") {
    auto song = seconds(12);
    const auto a = record(song, 0, 4 * second);
    const auto b = record(song, 8 * second, 4 * second);
    CHECK(song.groups.empty());
    // Starts under the ringing end of the first phrase and stops a moment too late.
    const auto middle = record(song, 4 * second - 9000, 4 * second + 20000);
    CHECK(song.groups.empty());
    REQUIRE(song.clips.size() == 3);
    CHECK(heardAt(song, 4 * second - 9001) == a + "@" + String(4 * second - 9001));
    CHECK(heardAt(song, 4 * second - 9000) == middle + "@0");
    CHECK(heardAt(song, 8 * second - 1) == middle + "@" + String(4 * second + 8999));
    CHECK(heardAt(song, 8 * second) == b + "@0");
    // A real replacement in the middle keeps the material around it.
    const auto patch = record(song, 9 * second, second);
    CHECK(heardAt(song, 9 * second - 1) == b + "@47999");
    CHECK(heardAt(song, 9 * second) == patch + "@0");
    CHECK(heardAt(song, 10 * second) == b + "@96000");
}

TEST_CASE("A new recording is heard above an older repair, and a later repair above both", "[takes]") {
    auto song = seconds(4);
    record(song, 0, 4 * second);
    auto repair = [&] {
        const auto id = Uuid().toString();
        song.assets.push_back({id, "Zvuk/" + id + ".wav", second});
        REQUIRE(song.addAttempt({id, "g", id, second, 0, second}, second, 2 * second, 1));
        return id;
    };
    const auto older = repair();
    CHECK(heardAt(song, second) == older + "@0");
    const auto whole = record(song, 0, 4 * second);
    CHECK(heardAt(song, second) == whole + "@48000");
    const auto newer = repair();
    CHECK(heardAt(song, second) == newer + "@0");
    CHECK(song.groupAt("g", second, 2 * second)->attempts.back().clips[0].asset == newer);
    const auto last = repair();
    CHECK(song.groupAt("g", second, 2 * second)->attempts.size() == 2);
    CHECK(heardAt(song, second) == last + "@0");
}

TEST_CASE("Microphones of one kit keep a shared choice after a second recording", "[takes]") {
    auto song = seconds(4);
    song.tracks = {{"k", "Kopak", "bici", {"In 1"}, true}, {"s", "Virbl", "bici", {"In 2"}, true}};
    song.tracks[0].group = song.tracks[1].group = "kit";
    auto both = [&](Frame length) {
        const auto before = song;
        const auto id = Uuid().toString();
        for (String track : {"k", "s"}) {
            song.assets.push_back({id + track, "Zvuk/" + id + track + ".wav", length});
            REQUIRE(song.addRecording({id + track, track, id + track, 0, 0, length}, 0, 1, id, before));
        }
        return id;
    };
    const auto first = both(2 * second), next = both(2 * second), third = both(3 * second);
    REQUIRE(song.groups.size() == 2);
    CHECK(heardAt(song, 5, "s") == third + "s@5");
    for (int active : {0, 1, 2}) {
        auto choice = song.groups[0];
        choice.active = active;
        song.commitGroup(choice);
        const auto expected = active == 0 ? first : active == 1 ? next : third;
        CHECK(heardAt(song, 5, "k") == expected + "k@5");
        CHECK(heardAt(song, 5, "s") == expected + "s@5");
    }
}

TEST_CASE("Three hundred random recordings never play together and never change what they miss", "[takes]") {
    Random random(20261224);
    for (int round = 0; round < 20; ++round) {
        auto song = seconds(16);
        for (int pass = 0; pass < 15; ++pass) {
            const auto before = song;
            const Frame at = random.nextInt(3) ? random.nextInt(12) * second : random.nextInt(12 * int(second));
            const Frame length = 2000 + random.nextInt(4 * int(second));
            const auto asset = record(song, at, length);
            INFO("round " << round << " pass " << pass << " at " << at << " length " << length);
            const auto now = song.heard("g", 0, 20 * second);
            for (size_t i = 1; i < now.size(); ++i)
                REQUIRE(now[i - 1].position + now[i - 1].length <= now[i].position);
            Frame heard = 0;
            for (const auto& clip : now)
                if (clip.asset == asset) {
                    REQUIRE(clip.position - clip.offset == at);
                    heard += clip.length;
                }
            REQUIRE(heard >= length - std::min(second, length / 2) * 2);
            for (int probe = 0; probe < 24; ++probe) {
                const Frame place = random.nextInt(20 * int(second));
                if (place < at || place >= at + length)
                    REQUIRE(heardAt(song, place) == heardAt(before, place));
            }
        }
        bool damaged = false;
        const auto parsed = Song::parse(JSON::parse(JSON::toString(song.json())), damaged);
        REQUIRE(parsed);
        REQUIRE_FALSE(damaged);
        REQUIRE(parsed->heard("g", 0, 20 * second) == song.heard("g", 0, 20 * second));
    }
}

TEST_CASE("A replaced phrase blends into the older recording without a click", "[takes]") {
    Temp temp;
    const auto dir = temp.dir.getChildFile("song");
    auto song = seconds(4);
    song.assets = {sound(dir, 4 * second, .5f)};
    song.clips = {{"old", "g", song.assets[0].id, 0, 0, 4 * second}};
    const auto before = song;
    song.assets.push_back(sound(dir, second, 0.f));
    REQUIRE(song.addRecording({"new", "g", song.assets[1].id, second, 0, second}, second, 1, "r", before));
    AudioLibrary library;
    REQUIRE(library.load(song, dir));
    Playback playback(song, library);
    AudioBuffer<float> out(2, int(3 * second));
    out.clear();
    playback.mix(out.getArrayOfWritePointers(), 2, out.getNumSamples(), 0);
    float jump = 0;
    for (int i = 1; i < out.getNumSamples() - 1000; ++i)
        jump = std::max(jump, std::abs(out.getSample(0, i) - out.getSample(0, i - 1)));
    CHECK(jump < .5f / 300);
    CHECK(out.getSample(0, int(second + second / 2)) == 0.f);
    CHECK_THAT(out.getSample(0, int(second / 2)), WithinAbs(.5 * std::sqrt(.5), 1e-5));
    CHECK_THAT(out.getSample(0, int(2 * second + second / 2)), WithinAbs(.5 * std::sqrt(.5), 1e-5));
}

TEST_CASE("Mixer faders reach fine values with the mouse and the keyboard", "[mixer]") {
    ScopedJuceInitialiser_GUI gui;
    Temp temp;
    test::FakeDevice fake;
    const auto dir = temp.dir.getChildFile("song");
    auto song = seconds(4);
    song.tracks = {{"g", "Kytara", "kytara", {"In 1"}}, {"b", "Baskytara", "jine", {"In 2"}},
                   {"x", String(u8"Odpojená"), "jine", {"In 9"}}};
    song.tracks[1].inputOver = 3 * second;
    REQUIRE(song.save(dir));
    open(temp, dir);
    Studio studio(fake, temp.file);
    click(studio, cs::resume);
    click(studio, cs::remapLater);
    click(studio, cs::mixMode);
    fits(studio);
    snapshot(studio, "57-mix-jezdce");
    auto* gain = find<Slider>(studio, cs::gainLabel + " Kytara");
    auto* pan = find<Slider>(studio, cs::panLabel + " Kytara");
    REQUIRE(gain);
    REQUIRE(pan);
    Component &fader = *gain, &panner = *pan;
    const float y = float(gain->getHeight() / 2);
    std::set<double> values;
    fader.mouseDown(mouse(fader, 0, y));
    for (int x = 0; x < gain->getWidth(); ++x) {
        fader.mouseDrag(mouse(fader, float(x), y));
        values.insert(gain->getValue());
    }
    CHECK(values.size() >= 80);
    // Fused arithmetic on some processors leaves the snapped value a few bits off.
    CHECK(std::any_of(values.begin(), values.end(), [](double v) { return std::abs(v) < 1e-9; }));
    double widest = 0;
    for (auto it = std::next(values.lower_bound(-12.)); it != values.end(); ++it)
        widest = std::max(widest, *it - *std::prev(it));
    CHECK(widest < 1.);

    // Taking the handle keeps the value. Shift divides the movement by ten.
    gain->setValue(-6., sendNotificationSync);
    float handle = 0;
    for (int x = 0; x < gain->getWidth() && handle == 0; ++x) {
        fader.mouseDown(mouse(fader, float(x), y));
        if (gain->getValue() >= -6. - 1e-9)
            handle = float(x);
        gain->setValue(-6., sendNotificationSync);
    }
    fader.mouseDown(mouse(fader, handle, y));
    CHECK_THAT(gain->getValue(), WithinAbs(-6., 1e-9));
    fader.mouseDrag(mouse(fader, handle + 5, y, ModifierKeys::shiftModifier));
    CHECK(gain->getValue() > -5.95);
    CHECK(gain->getValue() < -5.5);
    fader.mouseDoubleClick(mouse(fader, handle, y, 0, 2));
    CHECK_THAT(gain->getValue(), WithinAbs(0., 1e-9));
    REQUIRE(fader.keyPressed(KeyPress(KeyPress::leftKey)));
    CHECK_THAT(gain->getValue(), WithinAbs(-1., 1e-9));
    REQUIRE(fader.keyPressed(KeyPress(KeyPress::rightKey, ModifierKeys::shiftModifier, 0)));
    CHECK_THAT(gain->getValue(), WithinAbs(-.9, 1e-9));
    REQUIRE(panner.keyPressed(KeyPress(KeyPress::leftKey)));
    CHECK_THAT(pan->getValue(), WithinAbs(-.05, 1e-9));
    click(studio, cs::inputOver + cs::divider + cs::bar + " 4");
}

TEST_CASE("Tracks can be moved and removed, and undo brings them back", "[tracks]") {
    ScopedJuceInitialiser_GUI gui;
    Temp temp;
    test::FakeDevice fake;
    const auto dir = temp.dir.getChildFile("song");
    auto song = seconds(4);
    song.tracks = {{"g", "Kytara", "kytara", {"In 1"}}, {"b", "Basa", "jine", {"In 2"}}, {"p", "Jam", "podklad"}};
    for (String track : {"g", "b", "p"}) {
        const auto asset = sound(dir, 2 * second, .1f);
        song.assets.push_back(asset);
        song.clips.push_back({asset.id, track, asset.id, 0, 0, asset.length});
    }
    REQUIRE(song.splitSection(1));
    REQUIRE(song.addAttempt({"t", "b", song.assets[1].id, 0, 0, second}, 0, second, 1));
    REQUIRE(song.save(dir));
    open(temp, dir);
    Studio studio(fake, temp.file);
    click(studio, cs::resume);
    click(studio, "Basa");
    click(studio, cs::trackEdit);
    fits(studio);
    click(studio, cs::trackUp);
    CHECK(stored(dir).tracks[0].id == "b");
    CHECK_FALSE(find<Button>(studio, cs::trackUp)->isEnabled());
    click(studio, cs::trackDown);
    click(studio, cs::trackDown);
    CHECK(stored(dir).tracks[2].id == "b");
    click(studio, cs::removeTrack);
    fits(studio);
    snapshot(studio, "58-smazat-stopu");
    click(studio, cs::sectionCancel);
    CHECK(stored(dir).tracks.size() == 3);
    click(studio, cs::removeTrack);
    click(studio, cs::removeTrackConfirm);
    CHECK(studio.currentPage() == Page::project);
    CHECK(studio.statusText() == cs::trackRemoved);
    auto now = stored(dir);
    REQUIRE(now.tracks.size() == 2);
    CHECK(now.groups.empty());
    CHECK(now.heard("b", 0, 9 * second).empty());
    CHECK_FALSE(now.heard("g", 0, second).empty());
    CHECK(dir.getChildFile(song.assets[1].path).existsAsFile());
    REQUIRE(studio.keyPressed(KeyPress('Z', ModifierKeys::ctrlModifier, 0)));
    studio.resized();
    now = stored(dir);
    REQUIRE(now.tracks.size() == 3);
    CHECK(now.groups.size() == 1);
    // The last track can go as well. An empty song stays usable.
    for (String name : {"Kytara", "Jam", "Basa"}) {
        click(studio, name);
        click(studio, cs::trackEdit);
        click(studio, cs::removeTrack);
        click(studio, cs::removeTrackConfirm);
    }
    CHECK(stored(dir).tracks.empty());
    for (const auto& mode : {cs::editMode, cs::mixMode, cs::playMode})
        click(studio, mode);
    fits(studio);
}

TEST_CASE("Renaming a backing track keeps it a backing track", "[tracks]") {
    ScopedJuceInitialiser_GUI gui;
    Temp temp;
    test::FakeDevice fake;
    const auto dir = temp.dir.getChildFile("song");
    auto song = seconds(4);
    song.tracks = {{"p", "Podklad", "podklad"}};
    REQUIRE(song.save(dir));
    open(temp, dir);
    Studio studio(fake, temp.file);
    click(studio, cs::resume);
    click(studio, cs::trackEdit);
    fits(studio);
    CHECK_FALSE(find<ComboBox>(studio, cs::trackKind));
    auto* name = find<TextEditor>(studio, cs::trackName);
    REQUIRE(name);
    name->setText("Jam", false);
    name->onTextChange();
    click(studio, cs::apply);
    const auto now = stored(dir);
    CHECK(now.tracks[0].name == "Jam");
    CHECK(now.tracks[0].kind == "podklad");
    CHECK(now.tracks[0].inputs.isEmpty());
}

TEST_CASE("Automatic backups skip an unchanged song and keep only the newest copies", "[files]") {
    Temp temp;
    const auto dir = temp.dir.getChildFile("Riff"), copies = temp.dir.getChildFile("copies");
    REQUIRE(copies.createDirectory().wasOk());
    auto song = seconds(4);
    REQUIRE(song.save(dir));
    const auto start = Time(2026, 11, 24, 10, 0);
    auto at = [&](int minutes) { return start + RelativeTime::minutes(minutes); };
    auto count = [&](const String& pattern) {
        return copies.getNumberOfChildFiles(File::findFiles, pattern);
    };
    REQUIRE(backupSong(dir, copies, true, at(0), 3) == BackupResult::saved);
    CHECK(backupSong(dir, copies, true, at(5), 3) == BackupResult::unchanged);
    CHECK(count("*") == 1);
    // A copy requested by hand is always made and never counted or removed.
    CHECK(backupSong(dir, copies, false, at(6), 3) == BackupResult::saved);
    CHECK(backupSong(dir, copies, false, at(7), 3) == BackupResult::saved);
    const auto foreign = copies.getChildFile("Riff-auto-poznamky.rocker2");
    REQUIRE(foreign.replaceWithText("x"));
    const auto twin = temp.dir.getChildFile("jinde").getChildFile("Riff");
    REQUIRE(song.save(twin));
    REQUIRE(backupSong(twin, copies, true, at(1), 3) == BackupResult::saved);
    for (int i = 0; i < 6; ++i) {
        song.masterDb = -float(i + 1);
        REQUIRE(song.save(dir));
        REQUIRE(backupSong(dir, copies, true, at(10 + 5 * i), 3) == BackupResult::saved);
    }
    CHECK(count("*") == 3 + 2 + 1 + 1);
    CHECK(foreign.existsAsFile());
    auto newest = copies.findChildFiles(File::findFiles, false, "Riff-auto-*-103500.rocker2");
    REQUIRE(newest.size() == 1);
    const auto restored = unpackSong(newest[0], temp.dir.getChildFile("restored"));
    REQUIRE(restored);
    CHECK(stored(*restored).masterDb == -6.f);
    CHECK(backupSong(dir, temp.dir.getChildFile("chybi"), true, at(60), 3) == BackupResult::failed);
}

TEST_CASE("Closing the window offers to keep unsaved notes", "[keys]") {
    ScopedJuceInitialiser_GUI gui;
    Temp temp;
    test::FakeDevice fake;
    const auto dir = temp.dir.getChildFile("song");
    auto song = seconds(4);
    song.tracks = {{"k", "Klavesy", "keys"}};
    REQUIRE(song.save(dir));
    open(temp, dir);
    Studio studio(fake, temp.file);
    int closed = 0;
    auto close = [&] {
        studio.requestClose([&] { ++closed; });
        studio.resized();
    };
    close();
    CHECK(closed == 1);
    click(studio, cs::resume);
    click(studio, "Piano Roll");
    fits(studio);
    close(); // Nothing has changed yet.
    CHECK(closed == 2);
    studio.mouseDown(mouse(studio, 400, 400));
    studio.mouseUp(mouse(studio, 400, 400));
    studio.resized();
    close();
    CHECK(closed == 2);
    fits(studio);
    snapshot(studio, "59-neulozene-noty");
    click(studio, cs::rollStay);
    CHECK_FALSE(find<Button>(studio, cs::rollSaveClose));
    close();
    click(studio, cs::rollSaveClose);
    CHECK(closed == 3);
    CHECK(stored(dir).clips.size() == 1);
    click(studio, "Piano Roll");
    studio.mouseDown(mouse(studio, 700, 300));
    studio.mouseUp(mouse(studio, 700, 300));
    studio.resized();
    close();
    click(studio, cs::rollDiscardClose);
    CHECK(closed == 4);
    CHECK(stored(dir).assets.size() == 1);
}

TEST_CASE("Long keyboard parts are prepared without blocking the window", "[keys]") {
    ScopedJuceInitialiser_GUI gui;
    Temp temp;
    test::FakeDevice fake;
    const auto dir = temp.dir.getChildFile("song");
    auto song = seconds(30);
    song.tracks = {{"k", "Klavesy", "keys"}};
    PianoPart part;
    part.length = 30 * second;
    for (int i = 0; i < 29; ++i)
        part.notes.push_back({i * second, i * second + 30000, 60, 100, 1});
    Asset asset{Uuid().toString(), {}, part.length, 2, true};
    asset.path = "Zvuk/" + asset.id + ".mid";
    REQUIRE(saveKeys(dir.getChildFile(asset.path), 48000, part.length, part.events()));
    song.assets = {asset};
    song.clips = {{"c", "k", asset.id, 0, 0, part.length}};
    REQUIRE(song.save(dir));
    open(temp, dir);
    AudioLibrary direct;
    REQUIRE(direct.load(song, dir));
    CHECK(pendingKeys(song, direct).assets.empty());
    CHECK(pendingKeys(song, {}).assets.size() == 1);

    Studio studio(fake, temp.file);
    auto wait = [&] {
        REQUIRE_FALSE(find<Button>(studio, cs::playSong));
        for (int i = 0; i < 400 && !find<Button>(studio, cs::playSong); ++i) {
            Thread::sleep(20);
            Timer::callPendingTimersSynchronously();
            studio.resized();
        }
        REQUIRE(find<Button>(studio, cs::playSong));
    };
    click(studio, cs::resume);
    fits(studio);
    CHECK(studio.keyPressed(KeyPress(KeyPress::spaceKey)));
    wait();
    auto play = [&] {
        click(studio, cs::atStart);
        click(studio, cs::playSong);
        auto out = fake.process({}, 4096);
        click(studio, cs::stopSong);
        return out[0];
    };
    ViewState view = ViewState::load(dir);
    const auto piano = play();
    CHECK(*std::max_element(piano.begin(), piano.end()) > .001f);
    auto* sounds = find<ComboBox>(studio, "Zvuk");
    REQUIRE(sounds);
    sounds->setSelectedItemIndex(2, sendNotificationSync);
    studio.resized();
    wait();
    CHECK(stored(dir).tracks[0].keys.preset == 2);
    CHECK(play() != piano);
    REQUIRE(studio.keyPressed(KeyPress('Z', ModifierKeys::ctrlModifier, 0)));
    studio.resized();
    wait();
    CHECK(play() == piano);
}

TEST_CASE("A partly unreadable song keeps its original document and recordings", "[files]") {
    ScopedJuceInitialiser_GUI gui;
    Temp temp;
    test::FakeDevice fake;
    const auto dir = temp.dir.getChildFile("song");
    auto song = seconds(4);
    song.assets = {sound(dir, second, .1f), sound(dir, second, .2f)};
    song.clips = {{"ok", "g", song.assets[0].id, 0, 0, second},
                  {"bad", "g", song.assets[1].id, 2 * second, 0, second + 1}};
    REQUIRE(song.save(dir));
    const auto original = dir.getChildFile("skladba.json").loadFileAsString();
    open(temp, dir);
    auto copies = [&] { return dir.findChildFiles(File::findFiles, false, "skladba-puvodni-*.json"); };
    for (int i = 0; i < 2; ++i) {
        Studio studio(fake, temp.file);
        click(studio, cs::resume);
        REQUIRE(copies().size() == 1);
        CHECK(studio.statusText() == cs::originalKept + copies()[0].getFileName());
        fits(studio);
    }
    Studio studio(fake, temp.file);
    click(studio, cs::resume);
    click(studio, cs::mute);
    CHECK(dir.getChildFile("skladba.json").loadFileAsString() != original);
    REQUIRE(copies().size() == 1);
    CHECK(copies()[0].loadFileAsString() == original);
    const auto now = stored(dir);
    CHECK(now.clips.size() == 1);
    CHECK(unusedAudio(now, dir, {}).isEmpty());
    CHECK(packSong(dir, temp.dir.getChildFile("zaloha.rocker2")));
}

TEST_CASE("Czech headings use capitals on every system", "[layout]") {
    CHECK(cs::capitals(cs::resume) == String(u8"POKRAČOVAT"));
    CHECK(cs::capitals(cs::ideas) == String(u8"NÁPADY"));
    CHECK(cs::capitals(cs::selectionTitle) == String(u8"VÝBĚR"));
    CHECK(cs::capitals(String(u8"příliš žluťoučký kůň úpěl ďábelské ódy")) ==
          String(u8"PŘÍLIŠ ŽLUŤOUČKÝ KŮŇ ÚPĚL ĎÁBELSKÉ ÓDY"));
}
