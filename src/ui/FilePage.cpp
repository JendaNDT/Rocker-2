#include "Studio.h"
#include "Strings.h"
#include "storage/AtomicFile.h"

namespace rocker {
using namespace juce;
namespace s = style;
void Studio::fileOptions(Rect& row) {
    if (confirmClean) {
        button(cs::moveTrash, row.removeFromRight(s::nameWidth), [this] { cleanProject(); }, 1);
        button(cs::back, row.removeFromRight(s::levelWidth), [this] {
            confirmClean = false;
            triggerAsyncUpdate();
        });
        return;
    }
    button(cs::cleanSong, row.removeFromRight(s::clipWidth), [this] {
        const auto count = unusedAudio(song, projectDir, history).size();
        confirmClean = count > 0;
        status(count ? cs::trashPreview + " · " + String(count) : cs::nothingToClean);
    });
    button(cs::remap, row.removeFromRight(s::clipWidth), [this] { beginRemap(); });
    button(cs::openPackage, row.removeFromRight(s::clipWidth), [this] { choosePack(true); });
    button(cs::packageSong, row.removeFromRight(s::clipWidth), [this] { choosePack(false); }, 1);
}
void Studio::cleanProject() {
    confirmClean = false;
    // Release memory maps before moving unused files on Windows. Rendered keyboards live elsewhere.
    std::erase_if(library.data, [](const auto& entry) { return !entry.first.contains("#keys/"); });
    const int result =
        trashAudio(song, projectDir, history, [](const File& f) { return f.moveToTrash(); });
    bool loaded = library.load(song, projectDir);
    status(result < 0 || !loaded ? cs::cleanupError : cs::moveTrash + " · " + String(result));
}
void Studio::choosePack(bool open) {
    if (busy() || performance || importing.valid() || delivery.valid())
        return;
    auto dest = open ? libraryRoot
                     : projectDir.getSiblingFile(File::createLegalFileName(song.title) + ".rocker2");
    fileChooser =
        std::make_unique<FileChooser>(open ? cs::openPackage : cs::packageSong, dest, "*.rocker2");
    auto mode = open ? FileBrowserComponent::openMode
                     : FileBrowserComponent::saveMode | FileBrowserComponent::warnAboutOverwriting;
    fileChooser->launchAsync(mode | FileBrowserComponent::canSelectFiles,
                             [self = Component::SafePointer<Studio>(this), open](const FileChooser& f) {
                                 if (!self || f.getResult() == File{})
                                     return;
                                 self->startPackage(open, f.getResult());
                             });
}
void Studio::startPackage(bool open, File file) {
    if (busy() || performance || importing.valid() || delivery.valid())
        return;
    if (!open) {
        if (!song.save(projectDir) || !saveView()) {
            status(cs::songSaveError);
            return;
        }
    }
    fileTask = std::async(std::launch::async, [open, file, project = projectDir, root = libraryRoot] {
        FileResult result;
        if (open) {
            auto dir = unpackSong(file, root, &result.issue);
            result.song = dir.value_or(File{});
            result.ok = dir.has_value();
        } else
            result.ok = packSong(project, file.withFileExtension(".rocker2"), &result.issue);
        return result;
    });
    triggerAsyncUpdate();
}
bool Studio::loadAudio(AudioLibrary& audio, const Song& next) {
    auto job = pendingKeys(next, audio);
    Frame length = 0;
    for (const auto& asset : job.assets)
        length += asset.length;
    const bool later = !busy() && length >= Frame(20) * next.grid.rate;
    if (later) {
        preparingKeys = std::async(std::launch::async, [job = std::move(job), dir = projectDir] {
            AudioLibrary ready;
            ready.load(job, dir);
            return ready;
        });
        triggerAsyncUpdate();
    }
    return audio.load(next, projectDir, !later);
}
void Studio::pollKeys() {
    if (!preparingKeys.valid() || preparingKeys.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    try {
        for (auto& [key, wave] : preparingKeys.get().data)
            if (key.contains("#keys/"))
                library.data[key] = wave;
    } catch (const std::exception&) {
        // The load below tries again and reports what is missing.
    }
    if (projectDir != File{} && !library.load(song, projectDir))
        status(cs::partialProject);
    triggerAsyncUpdate();
}
void Studio::pollFiles() {
    if (!fileTask.valid() || fileTask.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        return;
    auto loaded = fileTask.get();
    if (loaded.ok && loaded.song != File{})
        openProject(loaded.song);
    else if (loaded.issue.missingAsset.isNotEmpty())
        status(cs::missingAsset + loaded.issue.missingAsset + cs::divider + loaded.issue.document);
    else if (loaded.issue.document.isNotEmpty())
        status(cs::invalidDocument + loaded.issue.document);
    else
        status(loaded.ok ? cs::transferDone : cs::transferFailed);
}
void Studio::chooseLibrary() {
    fileChooser = std::make_unique<FileChooser>(cs::libraryFolder, libraryRoot);
    fileChooser->launchAsync(FileBrowserComponent::openMode | FileBrowserComponent::canSelectDirectories,
                             [self = Component::SafePointer<Studio>(this)](const FileChooser& f) {
                                 if (!self || !f.getResult().isDirectory())
                                     return;
                                 if (!self->settings.saveLibraryFolder(self->settingsFile, f.getResult())) {
                                     self->status(cs::settingsError);
                                     return;
                                 }
                                 self->libraryRoot = f.getResult();
                                 self->status(syncedFolder(self->libraryRoot) ? cs::syncPath : cs::librarySaved);
                             });
}
void Studio::beginRemap(int onlyTrack) {
    singleRemap = onlyTrack;
    remapped.clear();
    for (auto& t : song.tracks) {
        auto ports = t.inputs;
        for (int i = 0; i < ports.size(); ++i)
            if (!link.caps.inputs.contains(ports[i]))
                ports.set(i, {});
        auto binding = view.inputDevices.find(t.id);
        if (binding != view.inputDevices.end() && binding->second != endpoint(link.current))
            for (int i = 0; i < ports.size(); ++i)
                ports.set(i, {});
        remapped.push_back(ports);
    }
    remapIndex = std::max(0, singleRemap);
    show(Page::remap);
}
void Studio::remapPage(Rect area) {
    auto line = [&](int height = s::button) {
        auto r = area.removeFromTop(height);
        area.removeFromTop(s::gap);
        return r;
    };
    text(cs::remap, line(s::header), s::title);
    StringArray names;
    for (auto& t : song.tracks)
        names.add(t.name);
    if (!names.isEmpty()) {
        if (singleRemap >= 0)
            text(names[remapIndex], line(), s::body);
        else
            combo(cs::trackLabel, line(), names, remapIndex, [this](int i) {
                remapIndex = i;
                triggerAsyncUpdate();
            });
        auto& track = song.tracks[remapIndex];
        auto& routes = remapped[(size_t)remapIndex];
        text(cs::oldInput + " · " +
                 (track.isMidi() ? midiPort(track) : track.inputs.joinIntoString(" + ")),
             line());
        if (!track.isMidi()) {
            StringArray options{cs::noneAssigned};
            options.addArray(link.caps.inputs);
            for (int c = 0; c < std::max(1, routes.size()); ++c) {
                combo(cs::newInput + " " + String(c + 1), line(), options,
                      std::max(0, options.indexOf(routes[c])), [this, c](int i) {
                          auto& ports = remapped[(size_t)remapIndex];
                          while (ports.size() <= c)
                              ports.add({});
                          ports.set(c, i > 0 ? link.caps.inputs[i - 1] : String{});
                      });
            }
        }
    }
    if (singleRemap >= 0) {
        text(link.online ? link.current.input : cs::connectInput, line());
        if (laptop)
            text(cs::fallback, line(), s::body, s::warning);
    }
    if (singleRemap >= 0 && remapped[remapIndex].size() == 2 && !link.caps.inputs.isEmpty())
        button(cs::useMono, line().withWidth(s::nameWidth), [this] {
            auto& pair = remapped[remapIndex];
            auto port = pair[0].isEmpty() ? pair[1] : pair[0];
            pair = StringArray{port.isEmpty() ? link.caps.inputs[0] : port};
            triggerAsyncUpdate();
        });
    auto actions = line();
    auto* apply = button(
        cs::apply, actions.removeFromLeft(s::clipWidth),
        [this] {
            auto next = song;
            for (size_t i = 0; i < next.tracks.size(); ++i) {
                if (singleRemap >= 0 && i != size_t(singleRemap))
                    continue;
                auto ports = remapped[i];
                if ((ports.size() > 1 && ports[0].isNotEmpty() && ports[0] == ports[1]) ||
                    (singleRemap >= 0 && (ports.isEmpty() || ports.contains(String{})))) {
                    status(cs::missingInputs);
                    return;
                }
                ports.removeEmptyStrings();
                next.tracks[i].inputs = ports;
            }
            if (!writeSong(next, cs::remap))
                return;
            song = std::move(next);
            for (size_t i = 0; i < song.tracks.size(); ++i)
                if (singleRemap < 0 || i == size_t(singleRemap))
                    bindInput(song.tracks[i]);
            if (!saveView()) {
                status(cs::remapViewSaveError);
                return;
            }
            singleRemap = -1;
            show(Page::project);
        },
        1);
    apply->setEnabled(singleRemap < 0 || (link.online && !link.caps.inputs.isEmpty()));
    button(cs::remapLater, actions.removeFromLeft(s::nameWidth), [this] {
        singleRemap = -1;
        show(Page::project);
    });
    text(message, line(), s::body, s::warning);
}
String Studio::rigReport() const {
    StringArray lines{
        cs::app + " · " + cs::checkRig,
        Time::getCurrentTime().toISO8601(true),
        SystemStats::getOperatingSystemName(),
        cs::reportCPU + " · " + SystemStats::getCpuModel() + " / " + String(SystemStats::getNumCpus()),
        cs::driver + " · " +
            (link.online ? String(cs::drivers[(int)link.current.driver]) : cs::disconnected),
        cs::reportPorts + " · " + link.current.input + " / " + link.caps.inputs.joinIntoString(", "),
        cs::reportOutput + " · " + link.current.output,
        cs::frequency(link.current.rate) + " / " + cs::bufferSize(link.current.buffer),
        cs::delay + " · " + latencyLabel(),
        cs::xruns + " · " + (devices.xruns() < 0 ? cs::unreported : String(devices.xruns()))};
    StringArray midi;
    for (auto& p : midiPorts)
        midi.add(p.name);
    lines.add(cs::reportMidi + " · " + (midi.isEmpty() ? cs::noPort : midi.joinIntoString(", ")));
    if (link.caps.separateClocks)
        lines.add(cs::clockConflict);
    const auto calibration = settings.latency.find(Settings::calibrationKey(link.current));
    lines.add(cs::measured + " · " +
              (calibration == settings.latency.end()
                   ? cs::notMeasured
                   : String(calibration->second.samples) + cs::samples));
    lines.add(cs::reportObserved + " · " + cs::manualPending);
    if (syncedFolder(libraryRoot))
        lines.add(cs::syncPath);
    return lines.joinIntoString("\r\n");
}
void Studio::saveReport() {
    fileChooser = std::make_unique<FileChooser>(
        cs::report, libraryRoot.getSiblingFile("Rocker-2-zprava.txt"), "*.txt");
    fileChooser->launchAsync(FileBrowserComponent::saveMode | FileBrowserComponent::canSelectFiles |
                                 FileBrowserComponent::warnAboutOverwriting,
                             [self = Component::SafePointer<Studio>(this)](const FileChooser& chooser) {
                                 if (!self || chooser.getResult() == File{})
                                     return;
                                 auto path = chooser.getResult().withFileExtension(".txt");
                                 TemporaryFile tmp(path);
                                 bool ok = tmp.getFile().replaceWithText(self->rigReport()) &&
                                           commitTemporary(tmp);
                                 self->status(ok ? cs::reportSaved : cs::reportFailed);
                             });
}
} // namespace rocker
