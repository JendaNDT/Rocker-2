#include "storage/ProjectFiles.h"
#include "engine/Devices.h"
#include <juce_cryptography/juce_cryptography.h>
#include <catch2/catch_test_macros.hpp>
#include <future>
namespace {
using namespace rocker;
using namespace juce;
struct Temp {
    File dir = File::getSpecialLocation(File::tempDirectory).getChildFile("rocker-" + Uuid().toString());
    Temp() { REQUIRE(dir.createDirectory().wasOk()); }
    ~Temp() { dir.deleteRecursively(); }
};
TEST_CASE("A-10 A-11 Czech long paths and all song files survive a ZIP64 package") {
    Temp temp;
    File root = temp.dir;
    for (int n = 0; n < 5; ++n)
        root = root.getChildFile(String(u8"Příliš žluťoučký kůň ") + String(n) +
                                 String::repeatedString("ab", 9));
    auto dir = root.getChildFile(String(u8"Noční riff – ř ů ě"));
    Song s;
    s.title = dir.getFileName();
    s.tracks = {{"g", "Guitar", "kytara", {"In 1"}}, {"m", "Kit", "midi"}};
    const int length = 8000;
    s.assets = {{"w", "Zvuk/a.wav", length, 1}, {"m", "Zvuk/b.mid", length, 1}};
    s.clips = {{"c", "g", "w", 0, 0, length}, {"d", "m", "m", 0, 0, length}};
    REQUIRE(dir.getChildFile("Zvuk").createDirectory().wasOk());
    auto writer = waveWriter(dir.getChildFile(s.assets[0].path), 48000, 1);
    REQUIRE(writer);
    AudioBuffer<float> samples(1, length);
    samples.clear();
    samples.setSample(0, 25, .5);
    REQUIRE(writer->writeFromAudioSampleBuffer(samples, 0, length));
    writer.reset();
    std::vector<Hit> hits{{123, 38, 96}};
    REQUIRE(saveMidi(dir.getChildFile(s.assets[1].path), 48000, length, hits));
    REQUIRE(s.save(dir));
    REQUIRE(s.archive(dir));
    ViewState v;
    v.cursor = 471;
    REQUIRE(v.save(dir));
    auto pack = temp.dir.getChildFile("song.rocker2");
    REQUIRE(packSong(dir, pack));
    auto dest = unpackSong(pack, temp.dir.getChildFile("second"));
    REQUIRE(dest);
    CHECK(dest->getFileName() == s.title);
    for (auto& f : dir.findChildFiles(File::findFiles, true)) {
        auto copy = dest->getChildFile(f.getRelativePathFrom(dir));
        CHECK(copy.existsAsFile());
        CHECK(copy.hasIdenticalContentTo(f));
    }
    bool bad = false;
    auto restored = Song::load(*dest, bad);
    REQUIRE(restored);
    CHECK_FALSE(bad);
    CHECK(*restored == s);
    CHECK(ViewState::load(*dest).cursor == 471);
    AudioLibrary lib;
    REQUIRE(lib.load(*restored, *dest));
    Playback music(*restored, lib);
    float l[256]{}, r[256]{};
    float* out[]{l, r};
    music.mix(out, 2, 256, 0);
    CHECK(l[25] > 0);
    auto simultaneous =
        std::async(std::launch::async, [&] { return unpackSong(pack, temp.dir.getChildFile("second")); });
    auto another = unpackSong(pack, temp.dir.getChildFile("second"));
    auto third = simultaneous.get();
    REQUIRE(third);
    CHECK(third != another);
    CHECK(third != dest);
    REQUIRE(another);
    CHECK(*another != *dest);
    auto broken = temp.dir.getChildFile("broken.rocker2");
    REQUIRE(broken.replaceWithText("broken"));
    CHECK_FALSE(unpackSong(broken, temp.dir.getChildFile("second")));
    CHECK(temp.dir.getChildFile("second").findChildFiles(File::findDirectories, false).size() == 3);
}
TEST_CASE("Packages ignore desktop metadata but reject unknown files in the audio folder", "[files]") {
    Temp temp;
    auto dir = temp.dir.getChildFile("Song");
    Song song;
    song.title = "Riff";
    REQUIRE(song.save(dir));
    REQUIRE(song.archive(dir));
    const StringArray extra{"Zvuk/.DS_Store", "Zvuk/desktop.ini", "Verze/Thumbs.db",
                            "Nahledy/DESKTOP.INI"};
    for (const auto& name : extra) {
        auto file = dir.getChildFile(name);
        REQUIRE(file.getParentDirectory().createDirectory().wasOk());
        REQUIRE(file.replaceWithText("metadata"));
    }
    auto package = temp.dir.getChildFile("transfer.rocker2");
    REQUIRE(packSong(dir, package));
    auto copy = unpackSong(package, temp.dir.getChildFile("library"));
    REQUIRE(copy);
    CHECK(Song::latestVersion(*copy).existsAsFile());
    for (const auto& name : extra) {
        CHECK(dir.getChildFile(name).existsAsFile());
        CHECK_FALSE(copy->getChildFile(name).exists());
    }
    REQUIRE(dir.getChildFile("Zvuk/unknown.txt").replaceWithText("unknown"));
    CHECK_FALSE(packSong(dir, package));
}
TEST_CASE("Packages require every saved version and its media in both directions", "[files]") {
    Temp temp;
    auto dir = temp.dir.getChildFile("song");
    auto package = temp.dir.getChildFile("transfer.rocker2");
    auto library = temp.dir.getChildFile("library");
    Song song;
    song.title = "Riff";
    song.tracks = {{"t", "Track", "jine"}};
    REQUIRE(song.save(dir));
    song.assets = {{"a", "Zvuk/old.wav", 100, 1}};
    song.clips = {{"c", "t", "a", 0, 0, 100}};
    REQUIRE(song.archive(dir));
    const auto version = Song::latestVersion(dir);
    REQUIRE(version.existsAsFile());
    const auto name = "Verze/" + version.getFileName();
    const auto audio = dir.getChildFile("Zvuk/old.wav");
    REQUIRE(audio.getParentDirectory().createDirectory().wasOk());
    {
        auto writer = waveWriter(audio, song.grid.rate, 1);
        REQUIRE(writer);
        AudioBuffer<float> samples(1, 100);
        samples.clear();
        REQUIRE(writer->writeFromAudioSampleBuffer(samples, 0, 100));
    }
    REQUIRE(packSong(dir, package));
    const auto original = SHA256(package).toHexString();
    PackageIssue issue;
    SECTION("Media used only by the archive is missing") {
        REQUIRE(audio.deleteFile());
        CHECK_FALSE(packSong(dir, package, &issue));
        CHECK(issue.document == name);
        CHECK(issue.missingAsset == "Zvuk/old.wav");

        // A legacy package can have correct checksums for every included file and still lack a WAV.
        auto legacy = temp.dir.getChildFile("legacy.rocker2");
        auto current = dir.getChildFile("skladba.json");
        auto sums = temp.dir.getChildFile("soucty.json");
        auto manifest = object({{"skladba.json", SHA256(current).toHexString()},
                                {name, SHA256(version).toHexString()}});
        REQUIRE(sums.replaceWithText(JSON::toString(manifest)));
        ZipFile::Builder zip;
        zip.addFile(current, 0, "skladba.json");
        zip.addFile(version, 0, name);
        zip.addFile(sums, 0, "soucty.json");
        {
            FileOutputStream out(legacy);
            REQUIRE(zip.writeToStream(out, nullptr));
        }
        PackageIssue imported;
        CHECK_FALSE(unpackSong(legacy, library, &imported));
        CHECK(imported.document == name);
        CHECK(imported.missingAsset == "Zvuk/old.wav");
        CHECK(library.findChildFiles(File::findFilesAndDirectories, false).isEmpty());
    }
    SECTION("The version JSON is damaged") {
        REQUIRE(version.replaceWithText("{"));
        CHECK_FALSE(packSong(dir, package, &issue));
        CHECK(issue.document == name);
        CHECK(issue.missingAsset.isEmpty());
    }
    CHECK(SHA256(package).toHexString() == original);
    auto copy = unpackSong(package, library, &issue);
    REQUIRE(copy);
    CHECK(issue.document.isEmpty());
    CHECK(issue.missingAsset.isEmpty());
    bool damaged = false;
    auto archived = Song::parse(JSON::parse(Song::latestVersion(*copy)), damaged);
    REQUIRE(archived);
    CHECK_FALSE(damaged);
    AudioLibrary restored;
    CHECK(restored.load(*archived, *copy));
}
TEST_CASE("Case-only renames cannot move live audio, undo or archived takes to trash", "[files]") {
    Temp temp;
    const auto dir = temp.dir;
    REQUIRE(dir.getChildFile("Zvuk").createDirectory().wasOk());
    Song song;
    song.title = "Riff";
    song.tracks = {{"t", "Track", "jine"}};
    for (const String id : {"live", "undo", "version", "unused"}) {
        auto path = "Zvuk/" + id + ".wav";
        song.assets.push_back({id, path, 100, 1});
        REQUIRE(dir.getChildFile("Zvuk/" + id.toUpperCase() + ".WAV").replaceWithText("fixture"));
    }
    song.clips = {{"c", "t", "version", 0, 0, 100}};
    REQUIRE(song.archive(dir));
    song.clips.front().asset = "undo";
    EditHistory history;
    history.reset(song);
    song.clips.front().asset = "live";
    REQUIRE(song.save(dir));
    auto candidates = unusedAudio(song, dir, history);
    REQUIRE(candidates.size() == 1);
    CHECK(candidates[0].getFileName() == "UNUSED.WAV");
    CHECK(trashAudio(song, dir, history, [&](const File& f) {
        return f.getFileName() == "UNUSED.WAV" && f.moveFileTo(dir.getChildFile("bin.wav"));
    }) == 1);
    CHECK(song.assets.size() == 3);
    history.visit([](const Song& undo) { CHECK(undo.assets.size() == 3); });
    bool damaged = false;
    auto stored = Song::parse(JSON::parse(Song::latestVersion(dir)), damaged);
    REQUIRE(stored);
    CHECK_FALSE(damaged);
    CHECK(stored->assets.size() == 3);
    CHECK(unusedAudio(song, dir, history).isEmpty());
}
TEST_CASE("Explicit cleanup protects current clips, undo, archives and recovery") {
    Temp temp;
    auto& dir = temp.dir;
    Song s;
    s.title = "Cleanup";
    s.tracks = {{"t", "Tape", "jine"}};
    auto audio = dir.getChildFile("Zvuk");
    REQUIRE(audio.createDirectory().wasOk());
    for (auto name : {"used", "undo", "orphan"}) {
        auto a = Asset{String(name), "Zvuk/" + String(name) + ".wav", 100, 1};
        s.assets.push_back(a);
        REQUIRE(dir.getChildFile(a.path).replaceWithText("fixture"));
    }
    s.clips = {{"c", "t", "used", 0, 0, 100}, {"u", "t", "undo", 100, 0, 100}};
    EditHistory h;
    h.reset(s);
    s.clips.pop_back();
    h.remember(s, "edit");
    auto files = unusedAudio(s, dir, h);
    REQUIRE(files.size() == 1);
    CHECK(files[0].getFileName() == "orphan.wav");
    auto rescue = dir.getChildFile("Zachrana");
    REQUIRE(rescue.createDirectory().wasOk());
    auto log = rescue.getChildFile("take.json");
    REQUIRE(log.replaceWithText("{}"));
    CHECK(unusedAudio(s, dir, h).isEmpty());
    REQUIRE(log.deleteFile());
    REQUIRE(s.archive(dir));
    const auto firstVersion = Song::latestVersion(dir);
    CHECK(trashAudio(s, dir, h,
                     [&](const File& f) { return f.moveFileTo(temp.dir.getChildFile("bin.wav")); }) == 1);
    CHECK(audio.getChildFile("used.wav").existsAsFile());
    CHECK(audio.getChildFile("undo.wav").existsAsFile());
    CHECK(s.assets.size() == 2);
    REQUIRE(s.archive(dir));
    CHECK(Song::latestVersion(dir) == firstVersion);
    s.grid.bpm += 1;
    REQUIRE(s.archive(dir));
    CHECK(Song::latestVersion(dir) != firstVersion);
    CHECK(firstVersion.existsAsFile());
}
TEST_CASE("A-13 free space warning and a controlled stop preserve every sample already accepted") {
    Temp temp;
    Song s;
    s.title = "Space";
    s.tracks = {{"t", "Input", "bici", {"port"}, true}};
    Frame free = 4LL * 3600 * s.grid.rate * 4;
    // Four channels' worth of disk bandwidth crosses the 30-minute warning before the reserve.
    for (int i = 1; i < 4; ++i)
        s.tracks.push_back({String(i), "Input", "bici", {"port"}, true});
    Performance p(s, {}, 0, true, false, 0);
    p.diskSpace = [&](auto&) { return free; };
    REQUIRE(p.arm(s, temp.dir, {"port"}, 0, false));
    CHECK_FALSE(p.diskWarning);
    free = 800000000;
    std::array<float, 1024> data{};
    const float* in[]{data.data()};
    Frame frame = 0;
    auto feed = [&](int blocks) {
        for (int i = 0; i < blocks; ++i) {
            for (size_t j = 0; j < data.size(); ++j)
                data[j] = float((frame + Frame(j)) % 8192) / 8192.f;
            p.process(in, 1, nullptr, 0, (int)data.size());
            frame += data.size();
            REQUIRE(p.drain());
        }
    };
    feed(100);
    REQUIRE(p.diskWarning);
    CHECK_FALSE(p.finished);
    free = 490000000;
    while (!p.finished && frame < 4LL * s.grid.rate + 8096)
        feed(1);
    REQUIRE(p.diskStop);
    REQUIRE(p.finished);
    auto end = p.cursor.load();
    p.process(in, 1, nullptr, 0, 1024);
    CHECK(p.cursor.load() == end);
    p.finishDisk();
    REQUIRE(recoverTake(s, temp.dir, p.journal));
    REQUIRE(s.assets.size() == 4);
    for (auto& a : s.assets) {
        auto reader = waveReader(temp.dir.getChildFile(a.path));
        REQUIRE(reader);
        REQUIRE(reader->lengthInSamples == end);
        AudioBuffer<float> captured(1, 2048);
        int mismatches = 0;
        for (Frame at = 0; at < end; at += 2048) {
            auto n = int(std::min<Frame>(2048, end - at));
            REQUIRE(reader->read(&captured, 0, n, at, true, false));
            for (int i = 0; i < n; ++i)
                mismatches += captured.getSample(0, i) != float((at + i) % 8192) / 8192.f;
        }
        CHECK(mismatches == 0);
    }
}
TEST_CASE("OneDrive and unrelated Windows clocks are recognized without affecting CoreAudio or ASIO") {
    Temp temp;
    CHECK(syncedFolder(temp.dir.getChildFile("OneDrive - Kapela").getChildFile("Skladby")));
    CHECK_FALSE(syncedFolder(temp.dir.getChildFile("Rocker 2").getChildFile("Skladby")));
    DeviceChoice d{Driver::shared, "Internal microphone", "USB output"};
    CHECK(separateWindowsClocks(d));
    d.driver = Driver::core;
    CHECK_FALSE(separateWindowsClocks(d));
    d.driver = Driver::asio;
    CHECK_FALSE(separateWindowsClocks(d));
}
} // namespace
