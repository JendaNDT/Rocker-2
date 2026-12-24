#include "ProjectFiles.h"
#include "AtomicFile.h"
#include <juce_cryptography/juce_cryptography.h>
#define MINIZ_NO_ZLIB_COMPATIBLE_NAMES
#include <miniz.h>

namespace rocker {
using namespace juce;
namespace {
size_t readZip(void* source, mz_uint64 pos, void* data, size_t bytes) {
    auto& in = *static_cast<InputStream*>(source);
    if (pos > mz_uint64(std::numeric_limits<int64>::max()) || !in.setPosition((int64)pos))
        return 0;
    return size_t(
        std::max(0, in.read(data, int(std::min<size_t>(bytes, std::numeric_limits<int>::max())))));
}
size_t writeZip(void* dest, mz_uint64 pos, const void* data, size_t bytes) {
    auto& out = *static_cast<OutputStream*>(dest);
    if (pos > mz_uint64(std::numeric_limits<int64>::max()) ||
        (out.getPosition() != (int64)pos && !out.setPosition((int64)pos)))
        return 0;
    return out.write(data, bytes) ? bytes : 0;
}
struct Archive {
    mz_zip_archive zip{};
    ~Archive() { mz_zip_end(&zip); }
};
bool validName(const String& name) {
    if (name == "skladba.json" || name == "zobrazeni.json" || name == "soucty.json")
        return true;
    auto folder = name.upToFirstOccurrenceOf("/", false, false);
    auto leaf = name.fromFirstOccurrenceOf("/", false, false);
    if (leaf.isEmpty() || leaf.containsAnyOf("/\\:*?\"<>|") || leaf.startsWithChar('.') ||
        leaf.endsWithChar('.') || leaf.endsWithChar(' ') || File::createLegalFileName(leaf) != leaf)
        return false;
    const auto base = leaf.upToFirstOccurrenceOf(".", false, false).toUpperCase();
    static const StringArray reserved{"CON",  "PRN",  "AUX",  "NUL",  "COM1", "COM2", "COM3", "COM4",
                                      "COM5", "COM6", "COM7", "COM8", "COM9", "LPT1", "LPT2", "LPT3",
                                      "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    if (reserved.contains(base))
        return false;
    if (folder == "Zvuk")
        return leaf.endsWithIgnoreCase(".wav") || leaf.endsWithIgnoreCase(".mid");
    if (folder == "Verze")
        return leaf.endsWithIgnoreCase(".json");
    return folder == "Nahledy";
}
struct Scratch {
    File dir;
    ~Scratch() {
        if (dir.isDirectory())
            dir.deleteRecursively();
    }
};
bool desktopMetadata(const String& name) {
    return name.equalsIgnoreCase(".DS_Store") || name.equalsIgnoreCase("desktop.ini") ||
           name.equalsIgnoreCase("Thumbs.db");
}
// A scheduled backup can overlap an atomic save. Keep the exact project documents
// that passed validation and hash each media file through its open stream.
using Documents = std::map<String, MemoryBlock>;
bool validated(const File& dir, const StringArray& entries, PackageIssue* issue,
               Documents* snapshot = nullptr) {
    // Validate the actual package inventory, including media used only by an older version.
    std::set<String> media;
    for (const auto& name : entries)
        if (name.startsWith("Zvuk/"))
            media.insert(name.toLowerCase());
    if (!entries.contains("skladba.json"))
        return false;
    for (const auto& name : entries) {
        if (name != "skladba.json" && !name.startsWith("Verze/"))
            continue;
        bool damaged = false;
        auto file = dir.getChildFile(name);
        var data;
        if (snapshot) {
            auto& document = (*snapshot)[name];
            if (!file.loadFileAsData(document))
                return false;
            MemoryInputStream stream(document, false);
            data = JSON::parse(stream);
        } else {
            data = JSON::parse(file);
        }
        auto song = Song::parse(data, damaged);
        if (!song || damaged) {
            if (issue)
                issue->document = name;
            return false;
        }
        for (const auto& asset : song->assets) {
            if (media.contains(asset.path.toLowerCase()) && dir.getChildFile(asset.path).existsAsFile())
                continue;
            if (issue)
                *issue = {name, asset.path};
            return false;
        }
    }
    return true;
}
} // namespace
bool packSong(const File& project, const File& target, PackageIssue* issue) {
    if (issue)
        *issue = {};
    if (target.isDirectory())
        return false;
    StringArray entries{"skladba.json"};
    if (project.getChildFile("zobrazeni.json").existsAsFile())
        entries.add("zobrazeni.json");
    for (auto folder : {"Zvuk", "Verze", "Nahledy"}) {
        auto dir = project.getChildFile(folder);
        if (dir.isSymbolicLink())
            return false;
        for (const auto& file : dir.findChildFiles(File::findFiles, false))
            if (!desktopMetadata(file.getFileName()))
                entries.add(file.getRelativePathFrom(project).replaceCharacter('\\', '/'));
    }
    std::set<String> seen;
    for (const auto& name : entries) {
        auto file = project.getChildFile(name);
        if (!validName(name) || file.isSymbolicLink() || file == target ||
            !seen.insert(name.toLowerCase()).second)
            return false;
    }
    Documents snapshot;
    if (!validated(project, entries, issue, &snapshot))
        return false;
    TemporaryFile temp(target);
    auto output = temp.getFile().createOutputStream();
    if (!output)
        return false;
    Archive archive;
    archive.zip.m_pWrite = writeZip;
    archive.zip.m_pIO_opaque = static_cast<OutputStream*>(output.get());
    if (!mz_zip_writer_init_v2(&archive.zip, 0, MZ_ZIP_FLAG_WRITE_ZIP64))
        return false;
    auto* hashes = new DynamicObject;
    var manifest(hashes);

    for (const auto& name : entries) {
        if (auto frozen = snapshot.find(name); frozen != snapshot.end()) {
            const auto& document = frozen->second;
            hashes->setProperty(name, SHA256(document).toHexString());
            if (!mz_zip_writer_add_mem(&archive.zip, name.toRawUTF8(), document.getData(),
                                       document.getSize(), 6))
                return false;
            continue;
        }
        FileInputStream stream(project.getChildFile(name));
        if (!stream.openedOk())
            return false;
        hashes->setProperty(name, SHA256(stream).toHexString());
        if (!mz_zip_writer_add_read_buf_callback(
                &archive.zip, name.toRawUTF8(), readZip, static_cast<InputStream*>(&stream),
                mz_uint64(stream.getTotalLength()), nullptr, nullptr, 0, 0, nullptr, 0, nullptr, 0))
            return false;
    }
    auto json = JSON::toString(manifest);
    if (!mz_zip_writer_add_mem(&archive.zip, "soucty.json", json.toRawUTF8(), json.getNumBytesAsUTF8(),
                               6) ||
        !mz_zip_writer_finalize_archive(&archive.zip))
        return false;
    output->flush();
    if (output->getStatus().failed())
        return false;
    output.reset();
    return commitTemporary(temp);
}
std::optional<File> unpackSong(const File& package, const File& library, PackageIssue* issue) {
    if (issue)
        *issue = {};
    FileInputStream source(package);
    if (!source.openedOk() || library.createDirectory().failed())
        return {};
    Archive archive;
    archive.zip.m_pRead = readZip;
    archive.zip.m_pIO_opaque = static_cast<InputStream*>(&source);
    if (!mz_zip_reader_init(&archive.zip, mz_uint64(source.getTotalLength()), 0))
        return {};
    auto count = mz_zip_reader_get_num_files(&archive.zip);
    if (count < 2)
        return {};
    StringArray entries;
    Scratch temp{library.getChildFile(".rozbaleni-" + Uuid().toString())};
    if (temp.dir.createDirectory().failed())
        return {};
    std::set<String> seen;
    int64 remaining = library.getBytesFreeOnVolume();
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat info{};
        auto length = mz_zip_reader_get_filename(&archive.zip, i, nullptr, 0);
        if (length < 2 || length > 65536 || !mz_zip_reader_file_stat(&archive.zip, i, &info) ||
            info.m_is_directory || info.m_is_encrypted ||
            (info.m_external_attr >> 16 & 0170000) == 0120000 || !info.m_is_supported)
            return {};
        std::vector<char> raw(length);
        if (mz_zip_reader_get_filename(&archive.zip, i, raw.data(), length) != length)
            return {};
        auto name = String::fromUTF8(raw.data(), int(length) - 1);
        if (name.getNumBytesAsUTF8() + 1 != length || !validName(name) ||
            !seen.insert(name.toLowerCase()).second ||
            (remaining >= 0 && info.m_uncomp_size > mz_uint64(remaining)))
            return {};
        if (remaining >= 0)
            remaining -= int64(info.m_uncomp_size);
        entries.add(name);
        auto file = temp.dir.getChildFile(name);
        if (!file.isAChildOf(temp.dir) || file.getParentDirectory().createDirectory().failed())
            return {};
        FileOutputStream out(file);
        if (!out.openedOk() ||
            !mz_zip_reader_extract_to_callback(&archive.zip, i, writeZip,
                                               static_cast<OutputStream*>(&out), 0) ||
            mz_uint64(out.getPosition()) != info.m_uncomp_size)
            return {};
        out.flush();
        if (out.getStatus().failed())
            return {};
    }
    auto sums = temp.dir.getChildFile("soucty.json");
    if (sums.getSize() > 16 * 1024 * 1024)
        return {};
    auto json = JSON::parse(sums);
    auto* hashes = json.getDynamicObject();
    if (!hashes || hashes->getProperties().size() != count - 1)
        return {};
    for (auto& name : entries) {
        if (name == "soucty.json")
            continue;
        if (hashes->getProperty(name).toString() != SHA256(temp.dir.getChildFile(name)).toHexString())
            return {};
    }
    if (!validated(temp.dir, entries, issue) || !sums.deleteFile())
        return {};
    auto title = JSON::parse(temp.dir.getChildFile("skladba.json")).getProperty("nazev", {}).toString();
    auto leaf = File::createLegalFileName(title).removeCharacters(".").trim();
    if (leaf.isEmpty())
        leaf = Uuid().toString();
    for (;;) {
        auto dest = library.getNonexistentChildFile(leaf, {}, false);
        if (moveNewDirectory(temp.dir, dest))
            return dest;
        if (!dest.exists())
            return {};
    }
}
namespace {
const String originalPrefix = "skladba-puvodni-", stamp = "%Y%m%d-%H%M%S";
bool holdsCurrentSong(const File& package, const File& project) {
    FileInputStream source(package);
    if (!source.openedOk())
        return false;
    Archive archive;
    archive.zip.m_pRead = readZip;
    archive.zip.m_pIO_opaque = static_cast<InputStream*>(&source);
    mz_zip_archive_file_stat info{};
    if (!mz_zip_reader_init(&archive.zip, mz_uint64(source.getTotalLength()), 0))
        return false;
    const int index = mz_zip_reader_locate_file(&archive.zip, "soucty.json", nullptr, 0);
    if (index < 0 || !mz_zip_reader_file_stat(&archive.zip, mz_uint(index), &info) ||
        info.m_uncomp_size > 16 * 1024 * 1024)
        return false;
    MemoryBlock text(size_t(info.m_uncomp_size));
    if (!mz_zip_reader_extract_to_mem(&archive.zip, mz_uint(index), text.getData(), text.getSize(), 0))
        return false;
    const auto saved = JSON::parse(text.toString()).getProperty("skladba.json", {}).toString();
    return saved.isNotEmpty() && saved == SHA256(project.getChildFile("skladba.json")).toHexString();
}
} // namespace
BackupResult backupSong(const File& project, const File& folder, bool automatic, Time now, int keep) {
    // The path keeps two songs with the same folder name apart. Manual copies never match this prefix.
    const auto prefix = project.getFileName() + "-auto-" +
                        String::toHexString(project.getFullPathName().hashCode()) + "-";
    auto ours = [&] {
        Array<File> copies;
        for (const auto& file : folder.findChildFiles(File::findFiles, false, "*.rocker2")) {
            const auto time = file.getFileNameWithoutExtension().fromFirstOccurrenceOf(prefix, false, false);
            if (file.getFileName().startsWith(prefix) && time.length() == 15 && time[8] == '-' &&
                time.containsOnly("0123456789-"))
                copies.add(file);
        }
        copies.sort();
        return copies;
    };
    if (automatic)
        if (const auto copies = ours(); !copies.isEmpty() && holdsCurrentSong(copies.getLast(), project))
            return BackupResult::unchanged;
    const auto name = (automatic ? prefix : project.getFileName() + "-") + now.formatted(stamp);
    const auto target = folder.getNonexistentChildFile(name, ".rocker2", false);
    if (!packSong(project, target))
        return BackupResult::failed;
    if (automatic) {
        const auto copies = ours();
        for (int i = 0; i < copies.size() - std::max(1, keep); ++i)
            if (copies[i] != target)
                copies[i].deleteFile();
    }
    return BackupResult::saved;
}
File keepOriginalSong(const File& project) {
    const auto source = project.getChildFile("skladba.json");
    for (const auto& copy : project.findChildFiles(File::findFiles, false, originalPrefix + "*.json"))
        if (copy.hasIdenticalContentTo(source))
            return copy;
    const auto target = project.getNonexistentChildFile(
        originalPrefix + Time::getCurrentTime().formatted(stamp), ".json", false);
    TemporaryFile temp(target);
    return source.copyFileTo(temp.getFile()) && commitTemporary(temp) ? target : File{};
}
bool syncedFolder(const File& dir) {
    for (auto key : {"OneDrive", "OneDriveConsumer", "OneDriveCommercial"}) {
        auto raw = SystemStats::getEnvironmentVariable(key, {});
        if (raw.isNotEmpty() && File::isAbsolutePath(raw) &&
            (dir == File(raw) || dir.isAChildOf(File(raw))))
            return true;
    }
    auto parts = StringArray::fromTokens(dir.getFullPathName(), "/\\", {});
    for (auto& part : parts)
        if (part.equalsIgnoreCase("OneDrive") || part.startsWithIgnoreCase("OneDrive - "))
            return true;
    return false;
}
std::set<String> usedAudio(const Song& song) {
    std::set<String> ids, paths;
    auto gather = [&](auto& clips, auto& groups) {
        for (auto& c : clips)
            ids.insert(c.asset);
        for (auto& group : groups)
            for (auto& take : group.attempts)
                for (auto& c : take.clips)
                    ids.insert(c.asset);
    };
    gather(song.clips, song.groups);
    for (auto& [key, section] : song.sections)
        gather(section.clips, section.groups);
    for (auto& a : song.assets)
        if (ids.contains(a.id))
            paths.insert(a.path);
    return paths;
}
Array<File> unusedAudio(const Song& song, const File& dir, const EditHistory& history) {
    Array<File> result;
    if (!dir.getChildFile("Zachrana").findChildFiles(File::findFiles, false).isEmpty())
        return result;
    // A case-only rename must never make a live recording eligible for the trash.
    std::set<String> keep;
    auto protect = [&](const Song& snapshot) {
        for (const auto& path : usedAudio(snapshot))
            keep.insert(path.toLowerCase());
    };
    protect(song);
    history.visit(protect);
    for (auto& file : dir.getChildFile("Verze").findChildFiles(File::findFiles, false, "*.json")) {
        bool damaged = false;
        auto snapshot = Song::parse(JSON::parse(file), damaged);
        if (!snapshot || damaged)
            return {};
        protect(*snapshot);
    }
    // The kept original can still refer to recordings which the repaired song no longer uses.
    for (const auto& file : dir.findChildFiles(File::findFiles, false, originalPrefix + "*.json")) {
        const auto catalog = JSON::parse(file).getProperty("zvuky", {});
        if (!catalog.isArray())
            return {};
        for (const auto& row : *catalog.getArray())
            keep.insert(row.getProperty("soubor", {}).toString().toLowerCase());
    }
    auto audio = dir.getChildFile("Zvuk");
    if (audio.isSymbolicLink())
        return {};
    for (auto& file : audio.findChildFiles(File::findFiles, false)) {
        auto name = "Zvuk/" + file.getFileName();
        if (validName(name) && !file.isSymbolicLink() && !keep.contains(name.toLowerCase()))
            result.add(file);
    }
    return result;
}
int trashAudio(Song& song, const File& dir, EditHistory& history,
               const std::function<bool(const File&)>& trash) {
    const auto candidates = unusedAudio(song, dir, history);
    if (candidates.isEmpty())
        return 0;
    std::set<String> removed;
    for (const auto& file : candidates)
        removed.insert(("Zvuk/" + file.getFileName()).toLowerCase());
    auto unused = [&](const Asset& a) { return removed.contains(a.path.toLowerCase()); };
    auto next = song;
    std::erase_if(next.assets, unused);
    // Prune unused catalog rows before moving media. Interrupted cleanup leaves recoverable files on
    // disk.
    for (auto& version : dir.getChildFile("Verze").findChildFiles(File::findFiles, false, "*.json")) {
        auto raw = JSON::parse(version);
        auto catalog = raw.getProperty("zvuky", {});
        if (!raw.isObject() || !catalog.isArray())
            return -1;
        auto originalSize = catalog.size();
        auto timestamp = version.getLastModificationTime();
        for (int i = catalog.size(); i-- > 0;) {
            auto path = catalog[i].getProperty("soubor", {}).toString();
            if (removed.contains(path.toLowerCase()))
                catalog.getArray()->remove(i);
        }
        if (catalog.size() != originalSize) {
            raw.getDynamicObject()->setProperty("zvuky", catalog);
            if (!atomicJson(version, raw))
                return -1;
            version.setLastModificationTime(timestamp);
        }
    }
    if (!next.save(dir))
        return -1;
    history.forgetUnusedAssets(unused);
    song = std::move(next);
    int count = 0;
    for (auto& file : candidates)
        if (trash(file))
            ++count;
    return count == candidates.size() ? count : -1;
}
} // namespace rocker
