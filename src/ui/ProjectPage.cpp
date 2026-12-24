#include "Studio.h"
#include "storage/ProjectFiles.h"
#include "engine/LoadTrial.h"
#include "Strings.h"
#include <numeric>
#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif JUCE_MAC
#include <IOKit/pwr_mgt/IOPMLib.h>
#endif
namespace rocker {
using namespace juce;
namespace s = style;
namespace {
using Rect = juce::Rectangle<int>;
Rect row(Rect& r, int h = s::button) {
    auto line = r.removeFromTop(h);
    r.removeFromTop(s::gap);
    return line;
}
Rect cell(Rect& r, int width) {
    auto part = r.removeFromLeft(width);
    r.removeFromLeft(s::gap);
    return part;
}
const std::array<String, 3> kinds{"bici", "kytara", "jine"};
void preventSleep(bool active) {
#if JUCE_WINDOWS
    SetThreadExecutionState(active ? ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED
                                   : ES_CONTINUOUS);
#elif JUCE_MAC
    static IOPMAssertionID assertion = kIOPMNullAssertionID;
    if (active && assertion == kIOPMNullAssertionID)
        IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleSystemSleep, kIOPMAssertionLevelOn,
                                    CFSTR("Rocker 2"), &assertion);
    if (!active && assertion != kIOPMNullAssertionID) {
        IOPMAssertionRelease(assertion);
        assertion = kIOPMNullAssertionID;
    }
#endif
#if JUCE_WINDOWS || JUCE_MAC
    Desktop::setScreenSaverEnabled(!active);
#endif
}
} // namespace
String Studio::limit(const Font& f, String value, int width) {
    if (GlyphArrangement::getStringWidth(f, value) <= width)
        return value;
    while (value.isNotEmpty() && GlyphArrangement::getStringWidth(f, value + String(u8"…")) > width)
        value = value.dropLastCharacters(1);
    return value + String(u8"…");
}
void Studio::newProject() {
    editingTempo = false;
    draftTitle = cs::untitled;
    draftTempo = "112";
    draftBeats = 4;
    draftUnit = 4;
    lastTap = 0;
    show(Page::newProject);
}
void Studio::saveSong(String action) {
    writeSong(song, action);
}
bool Studio::writeSong(const Song& next, const String& action) {
    pendingSoundSave = 0;
    if (projectDir == File{})
        return false;
    if (!next.save(projectDir)) {
        status(cs::songSaveError);
        return false;
    }
    if (next.title.isNotEmpty())
        history.remember(next, action.isEmpty() ? cs::edited : action);
    return true;
}
void Studio::finishProject() {
    if (pendingSoundSave)
        saveSong();
    soundDeckOpen = namingPreset = false;
    if (performance)
        stopProject();
    if (projectDir != File{} && song.title.isNotEmpty()) {
        if (!saveView() || !song.archive(projectDir))
            status(cs::songSaveError);
    }
}
void Studio::openProject(File dir) {
    if (dir == File{} || !dir.isDirectory()) {
        status(cs::noSong);
        return;
    }
    if (busy())
        return;
    finishProject();
    savedTake.reset();
    monitorHelpOpen = false;
    exporting = false;
    delivered = {};
    lastMeter = {};
    lastLoudness.reset();
    selectedOccurrence = -1;
    askingRepair = false;
    const bool sameProject = projectDir == dir;
    projectDir = dir;
    comparing = false;
    preview = -1;
    previewGroup.clear();
    browsingVersions = false;
    drag = Drag::none;
    if (!sameProject) {
        clipboard = {};
        tools = {};
        nextBackup = 0;
    }

    // Rendered keyboard sounds stay valid. The library drops those the opened song does not use.
    std::erase_if(library.data, [](const auto& entry) { return !entry.first.contains("#keys/"); });
    bool damaged = false;
    auto loaded = Song::load(dir, damaged);
    if (!loaded) {
        song = {};
        show(Page::rescue);
        return;
    }
    song = *loaded;
    // The next save would drop the unreadable part for good. Keep the original document first.
    const auto original = damaged ? keepOriginalSong(dir) : File{};
    if (!sameProject || !history.matches(song))
        history.reset(song);
    for (int i = 0; i < (int)tunings.size(); ++i)
        if (tunings[i].name == song.tuning) {
            tuningIndex = i;
            break;
        }
    const bool complete = loadAudio(library, song);
    view = ViewState::load(dir);
    for (int i = 0; i < (int)song.tracks.size(); ++i)
        if (song.tracks[i].id == view.trackId)
            view.selected = i;
    initializeInputs();
    view.selected = jlimit(0, std::max(0, (int)song.tracks.size() - 1), view.selected);
    view.cursor = std::min(view.cursor, song.end());
    normalizeSelection();
    defaultMonitor();
    settings.lastSong = dir.getFullPathName();
    persist();
    lastArchive = Time::getMillisecondCounterHiRes();
    if (!dir.getChildFile("Zachrana").findChildFiles(File::findFiles, false, "*.json").isEmpty()) {
        show(Page::rescue);
        return;
    }
    show(Page::project);
    if (link.online && std::any_of(song.tracks.begin(), song.tracks.end(), [this](auto& t) {
            for (auto& port : t.inputs)
                if (!link.caps.inputs.contains(port))
                    return true;
            return false;
        }))
        beginRemap();
    if (syncedFolder(projectDir))
        status(cs::syncPath);
    if (damaged)
        status(original == File{} ? cs::originalFailed : cs::originalKept + original.getFileName());
    else if (!complete)
        status(cs::partialProject);
    else if (link.online && link.current.rate != song.grid.rate)
        status(cs::rateMismatch(song.grid.rate, link.current.rate));
}
void Studio::field(const String& label, Rect r, String& value) {
    text(label, r.removeFromLeft(std::min(s::labelWidth, r.getWidth() * 2 / 5)), s::body, s::muted);
    auto* edit = new ThemedEditor;
    controls.add(edit);
    addAndMakeVisible(edit);
    edit->setName(label);
    edit->setBounds(r.withWidth(std::min(r.getWidth(), s::fieldWidth)));
    edit->setFont(skin.font(s::body));
    edit->setInputRestrictions(64);
    edit->setText(value, false);
    edit->onTextChange = [edit, &value] { value = edit->getText(); };
    edit->onReturnKey = [this] {
        if (page == Page::newProject || page == Page::trackSettings || namingPreset)
            for (auto* c : controls)
                if (auto* b = dynamic_cast<Button*>(c);
                    b && (b->getName() == cs::apply || b->getName() == cs::createSong ||
                          b->getName() == cs::storePreset)) {
                    b->onClick();
                    break;
                }
    };
}
void Studio::configureSongMonitor() {
    auto& live = link.audio.live;
    live.monitor = Monitor::off;
    link.audio.drums.monitor = false;
    link.audio.keys.silence();
    if (view.selected < 0 || view.selected >= (int)song.tracks.size())
        return;
    auto& t = song.tracks[view.selected];
    if (t.kind == "keys") {
        soundDeckOpen = namingPreset = false;
        if (!t.mute && projectMonitor && keyboardMidi.isNotEmpty())
            link.audio.keys.listen(t.keys, t.midiChannel, t.gainDb, t.pan);
        return;
    }
    if (t.kind == "midi") {
        link.audio.drums.kit = t.kit;
        link.audio.drums.monitor = !t.mute && activeMidi.isNotEmpty() && projectMonitor == 1;
    }
    if (t.kind != "kytara") {
        soundDeckOpen = soundDeckOpen && t.kind == "jine";
        namingPreset = false;
    }
    if (missingPorts(t).isNotEmpty())
        return;
    int port = link.caps.inputs.indexOf(t.inputs[0]);
    if (port < 0)
        return;
    live.selectInput(port);
    if (t.kind == "bici" && t.inputs.size() == 2)
        live.stereoRight = link.caps.inputs.indexOf(t.inputs[1]);
    live.setAmp(t.amp.values);
    if (projectMonitor == 2 && (laptop || t.kind != "kytara"))
        projectMonitor = 0;
    if (performance && performance->recording && performance->isPunch()) {
        performance->playback.setPunchMonitor(projectMonitor);
        return;
    }
    live.monitor =
        projectMonitor == 2 && !t.amp.enabled ? Monitor::clean : static_cast<Monitor>(projectMonitor);
}
Frame Studio::playPosition() const {
    return performance ? performance->position(performance->cursor.load()) : view.cursor;
}
void Studio::toggleDistant() {
    if (auto* window = findParentComponentOfClass<ResizableWindow>()) {
        if (!view.distant)
            wasFullscreen = window->isFullScreen();
        window->setFullScreen(!view.distant || wasFullscreen);
    }
    offerDistant = false;
    view.distant = !view.distant;
    saveView();
    triggerAsyncUpdate();
}
void Studio::editTrack(bool fresh) {
    if (performance)
        return;
    if (fresh) {
        draftTrack = cs::trackKinds[2];
        draftKind = 2;
        draftPort = 0;
        draftChannels = 1;
        view.selected = (int)song.tracks.size();
    } else {
        auto& t = song.tracks.at(view.selected);
        draftTrack = t.name;
        draftKind = (int)(std::find(kinds.begin(), kinds.end(), t.kind) - kinds.begin());
        draftKind = t.kind == "midi" ? t.kit : std::min(2, draftKind);
        draftPort = std::max(0, link.caps.inputs.indexOf(t.inputs[0]));
        draftChannels = std::max(1, t.inputs.size());
    }
    show(Page::trackSettings);
}
void Studio::trackOrderActions(Rect& area) {
    area.removeFromTop(s::inset);
    auto actions = row(area);
    button(cs::trackUp, cell(actions, s::clipWidth), [this] { moveSelectedTrack(-1); })
        ->setEnabled(view.selected > 0);
    button(cs::trackDown, cell(actions, s::clipWidth), [this] { moveSelectedTrack(1); })
        ->setEnabled(view.selected + 1 < (int)song.tracks.size());
    if (confirmTrackRemoval) {
        button(cs::removeTrackConfirm, cell(actions, s::nameWidth), [this] { removeSelectedTrack(); }, primary);
        button(cs::sectionCancel, cell(actions, s::levelWidth), [this] {
            confirmTrackRemoval = false;
            triggerAsyncUpdate();
        });
        text(cs::trackRemovalHint, row(area), s::body, s::muted);
    } else
        button(cs::removeTrack, cell(actions, s::clipWidth), [this] {
            confirmTrackRemoval = true;
            triggerAsyncUpdate();
        });
}
void Studio::moveSelectedTrack(int step) {
    auto next = song;
    if (performance || !next.moveTrack(view.selected, view.selected + step) || !writeSong(next, cs::trackMoved))
        return;
    song = std::move(next);
    view.selected += step;
    confirmTrackRemoval = false;
    status(saveView() ? String{} : cs::songSaveError);
}
void Studio::removeSelectedTrack() {
    auto next = song;
    if (performance || !next.removeTrack(selectedTrack()) || !writeSong(next, cs::removeTrack))
        return;
    song = std::move(next);
    savedTake.reset();
    lanes.clear();
    pick({});
    view.selected = jlimit(0, std::max(0, (int)song.tracks.size() - 1), view.selected);
    show(Page::project);
    status(saveView() ? cs::trackRemoved : cs::songSaveError);
}
void Studio::startProject(bool record, bool repair, TakeGroup* auditionGroup, bool looping, TakeAction action) {
    if (performance)
        return;
    if (action != TakeAction::normal && !savedTakeAvailable())
        return;
    const bool listening = action == TakeAction::listen, repeatingTake = action == TakeAction::repeat;
    if (repeatingTake && savedTake->selection.valid()) {
        repair = true;
        looping = savedTake->loop;
        pick(savedTake->selection);
        for (int i = 0; i < (int)song.tracks.size(); ++i)
            if (song.tracks[i].id == savedTake->track)
                view.selected = i;
        configureSongMonitor();
    }
    if (!link.online) {
        status(cs::noDeviceSong);
        return;
    }
    if (record && link.caps.separateClocks &&
        settings.clockOverride != Settings::calibrationKey(link.current)) {
        status(cs::clockConflict);
        return;
    }
    if (link.current.rate != song.grid.rate) {
        status(cs::rateMismatch(song.grid.rate, link.current.rate));
        return;
    }
    if (!library.load(song, projectDir)) {
        const bool unavailable = std::any_of(song.tracks.begin(), song.tracks.end(), [](const auto& t) {
            return t.kind == "keys" && !instrumentApproved(t.keys);
        });
        status(unavailable ? String(u8"V režimu Hraj vyber znovu nástroj VST3i nebo vestavěný zvuk.") :
                             cs::partialProject);
        return;
    }
    if (!listening && !record && !auditionGroup && view.cursor >= song.end())
        view.cursor = 0;
    Frame start = view.cursor;

    const auto span = selection();
    const bool repeating = !listening && !record && !auditionGroup && view.playLoop && span.valid();
    if (listening)
        start = savedTake->audio.from;
    else if (repeatingTake)
        start = savedTake->start;
    else if (repair)
        start = std::max<Frame>(0, span.from - song.grid.beat(view.leadBars * song.grid.beats));
    else if (repeating)
        start = span.from;
    const auto tail = looping ? song.grid.beat(view.tailBars * song.grid.beats) : 0;
    const auto loop = looping || repeating ? std::optional<LoopSpan>{{span.from, span.to, tail}}
                                          : std::nullopt;
    auto p = std::make_unique<Performance>(song, library, start, record, view.click,
                                           record && view.countIn ? song.grid.beats : 0, view.rhythm, loop);
    p->configureClick(settings.clickVolume, settings.clickSound);
    if (repair) {
        p->punchFrom = selection().from;
        p->punchTo = selection().to;
        p->monitorPunch = projectMonitor != 0;
        p->cleanPunch = projectMonitor == 1;
    }
    if (listening) {
        p->end = savedTake->audio.to;
        for (const auto& group : song.groups) {
            auto chosen = savedTake->attempts.find(group.id);
            if (chosen == savedTake->attempts.end())
                continue;
            for (size_t i = 0; i < group.attempts.size(); ++i)
                if (group.attempts[i].id == chosen->second)
                    p->playback.selectAttempt(group.id, int(i + 1));
        }
    }
    if (auditionGroup) {
        p->end = auditionGroup->to + song.grid.beat(song.grid.beats);
        selectKitAttempt(p->playback, *auditionGroup,
                         previewGroup == auditionGroup->id && preview >= 0 ? preview
                                                                           : auditionGroup->active);
    }
    if (record) {
        Song capture = song;
        if (repeatingTake) {
            for (size_t i = 0; i < capture.tracks.size(); ++i) {
                auto& t = capture.tracks[i];
                t.armed = savedTake->tracks.contains(t.id);
                if (t.armed && !repair)
                    p->playback.setPunch(i, start, std::numeric_limits<Frame>::max(), -1, -1);
            }
            if (!repair) {
                p->retakeFamily = savedTake->family;
                p->previousTakeEnd = savedTake->previousEnd;
            }
        } else if (repair)
            for (auto& t : capture.tracks)
                t.armed = song.linkedTrack(t.id, selectedTrack());
        else
            // The new pass replaces older material on its track, so the player no longer hears it.
            for (size_t i = 0; i < capture.tracks.size(); ++i)
                if (capture.tracks[i].armed &&
                    song.occupied(capture.tracks[i].id, start, std::numeric_limits<Frame>::max()))
                    p->playback.setPunch(i, start, std::numeric_limits<Frame>::max(), -1, -1);
        int latency = link.caps.inputLatency + link.caps.outputLatency;
        auto saved = settings.latency.find(Settings::calibrationKey(link.current));
        if (saved != settings.latency.end())
            latency = saved->second.samples;
        if (std::none_of(capture.tracks.begin(), capture.tracks.end(), [](auto& t) { return t.armed; })) {
            status(cs::noneArmed);
            return;
        }
        for (auto& t : capture.tracks)
            if (t.armed && (t.isMidi()
                                ? midiPort(t).isEmpty()
                                : t.inputs.isEmpty() || missingPorts(t).isNotEmpty())) {
                status(cs::missingInputs);
                return;
            }
        const bool keyboard = std::any_of(capture.tracks.begin(), capture.tracks.end(),
                                          [](const auto& t) { return t.armed && t.kind == "keys"; });
        const auto correctionKey = Settings::calibrationKey(link.current) +
                                   (keyboard ? keyboardMidi : activeMidi);
        if (!p->arm(capture, projectDir, link.caps.inputs, latency, true,
                    link.caps.outputLatency + settings.midiCorrections[correctionKey])) {
            status(p->diskStop ? cs::diskFull : cs::armError);
            return;
        }
        if (repair) {
            if (!looping)
                p->end = p->punchTo + song.grid.beat(view.tailBars * song.grid.beats) + p->compensation;
            link.audio.live.monitor = Monitor::off;
        }
        savedTake.reset();
        offerDistant =
            !view.distant && std::any_of(capture.tracks.begin(), capture.tracks.end(), [](auto& t) {
                return t.armed && (t.kind == "bici" || t.kind == "midi");
            });
    }
    preventSleep(true);
    liveWaves.clear();
    performance = std::move(p);
    link.audio.timeline.attach(*performance);
    if (looping) {
        status(cs::loopRecording + cs::divider + cs::attemptLabel + " 1");
    } else if (repair) {
        auto* group = song.groupAt(selectedTrack(), selection().from, selection().to);
        status(cs::repairState + " · " + cs::bars + " " +
               String(song.grid.beatAt(selection().from) / song.grid.beats + 1) + " · " +
               cs::attemptLabel + " " + String(group ? (int)group->attempts.size() + 2 : 2));
    } else
        status({});
}
void Studio::stopFromTransport() {
    if (performance && performance->requestLoopStop()) {
        status(cs::postRoll);
        return;
    }
    stopProject();
}
void Studio::stopProject(bool automatic) {
    if (!performance)
        return;
    link.audio.timeline.detach();
    comparing = false;
    preview = -1;
    previewGroup.clear();
    auto p = std::move(performance);
    if (!testingLoad && !diagnosing)
        lastMeter = p->playback.meter();
    p->finishDisk();
    preventSleep(false);
    if (testingLoad) {
        finishLoadTrial(*p);
        p.reset();
        diagnosticDir.deleteRecursively();
        return;
    }
    if (diagnosing) {
        finishSync(*p);
        return;
    }
    view.cursor = std::max(p->start, p->position(p->cursor.load()));
    if (p->drop >= 0)
        song.dropouts.push_back(p->position(p->drop.load()));
    bool complete = false;
    offerDistant = false;
    if (p->recording) {
        const auto before = song.assets.size();
        p->storeInputMarks(song);
        if (!recoverTake(song, projectDir, p->journal) || !loadAudio(library, song) ||
            p->failed.load())
            status(p->journal.existsAsFile() ? cs::takeNeedsRecovery : cs::takeSaveError);
        else {
            if (p->drop < 0 && !p->diskStop && song.assets.size() > before) {
                rememberTake(*p, before);
                if (savedTake)
                    ++view.savedTakes;
            }
            complete = p->finished && !p->failed && !p->diskStop && p->drop < 0;
            const Frame sec = view.cursor / song.grid.rate;
            status(p->diskStop
                       ? cs::diskStop + " " + String(sec / 60) + ":" + String(sec % 60).paddedLeft('0', 2)
                   : p->drop >= 0 ? cs::dropout
                                  : savedTake ? message : song.assets.size() > before ? cs::savedPartial : cs::noTake);
        }
    }
    if (p->recording)
        history.remember(song, cs::newTake);
    if (p->isPunch()) {
        configureSongMonitor();
        if (auto* g = song.groupAt(selectedTrack(), p->punchFrom, p->punchTo);
            g && automatic && complete && !p->loopSpan() && !preparingKeys.valid()) {
            preview = g->active;
            previewGroup = g->id;
            audition(*g);
        }
    }
    if (!saveView())
        status(cs::songSaveError);
    triggerAsyncUpdate();
}
void Studio::projectTick() {
    pollExport();
    pollFiles();
    pollKeys();
    if (performance && performance->diskWarning && !performance->diskStop && message != cs::diskLow)
        status(cs::diskLow);
    if (performance && performance->finished.load()) {
        stopProject(true);
        return;
    }
    if (performance && performance->recording && !diagnosing && !view.distant) {
        if (auto loop = performance->loopSpan(); loop && !performance->diskWarning && !performance->loopStopping()) {
            const auto pass = 1 + std::max<Frame>(0, performance->cursor.load() - loop->from) / loop->length();
            const auto text = cs::loopRecording + cs::divider + cs::attemptLabel + " " + String(pass);
            if (message != text)
                status(text);
        }
        auto frame = playPosition();
        if (frame >= performance->start)
            for (const auto& t : song.tracks)
                if (performance->captures(t.id) &&
                    !t.inputs.isEmpty()) {
                    auto& peaks = liveWaves[t.id];
                    if (!peaks.empty() && peaks.back().first > frame)
                        peaks.clear();
                    if (peaks.empty() || peaks.back().first != frame) {
                        peaks.emplace_back(frame,
                                           link.audio.read(link.caps.inputs.indexOf(t.inputs[0])).peak);
                        while (!peaks.empty() &&
                               peaks.front().first < frame - song.grid.beat(view.zoom * song.grid.beats))
                            peaks.pop_front();
                    }
                }
    }
    if (page == Page::project && !performance && !view.mixing) {
        repaint(timelineArea.withWidth(s::trackHead));
        repaint(signalBounds);
    }
    if (performance && (page == Page::project || diagnosing))
        repaint();
    auto now = Time::getMillisecondCounterHiRes();
    if (pendingSoundSave && now >= pendingSoundSave)
        saveSong();
    if (page == Page::project && now - lastArchive > 300000) {
        if (!song.archive(projectDir))
            status(cs::songSaveError);
        lastArchive = now;
    }
}
void Studio::projectPage(Rect area) {
    if (page != Page::project || view.distant)
        area.reduce(0, s::inset);
    if (page == Page::rescue) {
        text(cs::rescueTitle, row(area, s::header), s::title);
        bool version = song.title.isEmpty();
        text(version ? cs::rescueVersion : cs::rescueTake, row(area));
        button(
            cs::restore, row(area).withWidth(s::nameWidth),
            [this, version] {
                if (version) {
                    auto file = Song::latestVersion(projectDir);
                    bool damaged = false;
                    auto previous = Song::parse(JSON::parse(file), damaged);
                    if (!previous || !previous->save(projectDir)) {
                        status(cs::badProject);
                        return;
                    }
                } else
                    for (auto& f : projectDir.getChildFile("Zachrana")
                                       .findChildFiles(File::findFiles, false, "*.json"))
                        if (!recoverTake(song, projectDir, f)) {
                            status(cs::takeNeedsRecovery);
                            return;
                        }
                openProject(projectDir);
            },
            1);
        button(cs::home, row(area).withWidth(s::nameWidth), [this] { show(Page::home); });
        text(message, row(area), s::body, s::warning);
        return;
    }
    if (page == Page::newProject || page == Page::trackSettings) {
        const bool project = page == Page::newProject;
        text(project ? (editingTempo ? cs::projectSetup : cs::song) : cs::trackEdit,
             row(area, s::header), s::title);
        field(project ? cs::titleSong : cs::trackName, row(area), project ? draftTitle : draftTrack);
        if (project) {
            field(cs::tempo, row(area), draftTempo);
            button(cs::tap, row(area).withWidth(s::nameWidth), [this] {
                double now = Time::getMillisecondCounterHiRes();
                double gap = now - lastTap;
                lastTap = now;
                if (gap >= 200 && gap <= 2000) {
                    draftTempo = String(60000 / gap, 1);
                    triggerAsyncUpdate();
                }
            });
            const auto& meters = cs::meterNames;
            combo(cs::meter, row(area), meters,
                  meters.indexOf(String(draftBeats) + "/" + String(draftUnit)), [this, meters](int i) {
                      draftBeats = meters[i].upToFirstOccurrenceOf("/", false, false).getIntValue();
                      draftUnit = meters[i].fromFirstOccurrenceOf("/", false, false).getIntValue();
                  });
            if (!editingTempo)
                combo(String(u8"Šablona"), row(area), {String(u8"Výchozí"), "Kapela", String(u8"Kytara a zpěv")}, songTemplate,
                      [this](int i) { songTemplate = i; });
            if (editingTempo && !song.clips.empty())
                text(cs::editTempoWarning, row(area), s::body, s::warning);
        } else if (view.selected < (int)song.tracks.size() && song.tracks[view.selected].kind == "podklad") {
            text(cs::backingFixed, row(area));
        } else if (view.selected < (int)song.tracks.size() && song.tracks[view.selected].kind == "keys") {
            text(String(u8"Zvuk a MIDI vstup vybereš v režimu Hraj."), row(area));
        } else if (view.selected < (int)song.tracks.size() && song.tracks[view.selected].kind == "midi") {
            auto& track = song.tracks[view.selected];
            combo(cs::kitPreset, row(area), cs::drumSounds, track.kit, [this](int i) { draftKind = i; });
        } else {
            if (view.selected == (int)song.tracks.size())
                button(String(u8"Klávesy (MIDI)"), row(area).withWidth(s::labelWidth),
                       [this] { addKeyboard(); }, primary);
            if (view.selected == (int)song.tracks.size() && !drumTracks().empty())
                button(cs::insertKit, row(area).withWidth(s::labelWidth), [this] {
                    auto tracks = drumTracks();
                    if (tracks.empty())
                        return;
                    for (const auto& track : tracks)
                        bindInput(track);
                    song.tracks.insert(song.tracks.end(), tracks.begin(), tracks.end());
                    defaultMonitor();
                    saveSong();
                    saveView();
                    show(Page::project);
                });
            combo(cs::trackKind, row(area), cs::trackKinds, draftKind, [this](int i) { draftKind = i; });
            if (!link.caps.inputs.isEmpty()) {
                combo(cs::input, row(area), inputNames(), draftPort, [this](int i) {
                    draftPort = i;
                    draftChannels = 1;
                    triggerAsyncUpdate();
                });
                StringArray modes{cs::inputMono};
                if (draftPort + 1 < link.caps.inputs.size())
                    modes.add(cs::inputPair);
                combo(cs::channels, row(area), modes, std::min(draftChannels, modes.size()) - 1,
                      [this](int i) { draftChannels = i + 1; });
            }
        }
        auto actions = row(area);
        button(
            project && !editingTempo ? cs::createSong : cs::apply, cell(actions, s::nameWidth),
            [this, project] {
                if (project) {
                    auto bpm = draftTempo.replaceCharacter(',', '.').getDoubleValue();
                    if (!std::isfinite(bpm) || bpm < 30 || bpm > 300 || draftTitle.trim().isEmpty()) {
                        status(cs::badTempo);
                        return;
                    }
                    if (!editingTempo) {
                        auto name =
                            File::createLegalFileName(draftTitle.trim()).removeCharacters(".").trim();
                        if (name.isEmpty()) {
                            status(cs::badTempo);
                            return;
                        }
                        auto folder = libraryRoot.getNonexistentChildFile(name, "", false);
                        Song fresh;
                        fresh.title = draftTitle.trim();
                        fresh.grid = {link.online ? link.current.rate : 48000, draftBeats, draftUnit,
                                      bpm};
                        fresh.tuning = tunings[tuningIndex].name;
                        for (int i = 0; i < 2; ++i) {
                            if (i == 0) {
                                auto tracks = drumTracks();
                                if (!tracks.empty()) {
                                    fresh.tracks = std::move(tracks);
                                    continue;
                                }
                            }
                            Track t{Uuid().toString(), cs::trackKinds[i], kinds[i]};
                            t.amp.enabled =
                                t.kind == "kytara" && (guitarSource == 0 || guitarSource == 3);
                            for (int c = 0; c < link.caps.inputs.size(); ++c) {
                                auto alias = settings.aliases.find(Settings::inputKey(link.current, c));
                                if (alias != settings.aliases.end() &&
                                    alias->second.equalsIgnoreCase(t.name)) {
                                    t.inputs.add(link.caps.inputs[c]);
                                    break;
                                }
                            }
                            if (t.inputs.isEmpty() && link.caps.inputs.size() == 1)
                                t.inputs.add(link.caps.inputs[0]);
                            fresh.tracks.push_back(t);
                        }
                        if (songTemplate) {
                            auto guitar = fresh.tracks.back();
                            if (songTemplate == 1) {
                                fresh.tracks.back().name = "Kytara L";
                                fresh.tracks.back().pan = -0.8f;
                                guitar.id = Uuid().toString();
                                guitar.name = "Kytara P";
                                guitar.pan = 0.8f;
                                fresh.tracks.push_back(guitar);
                                fresh.tracks.push_back({Uuid().toString(), "Basa", "jine", guitar.inputs});
                            } else {
                                fresh.tracks = {guitar};
                            }
                            fresh.tracks.push_back({Uuid().toString(), String(u8"Zpěv"), "jine", guitar.inputs});
                        }
                        if (!fresh.save(folder) || !fresh.archive(folder)) {
                            status(cs::songSaveError);
                            return;
                        }
                        openProject(folder);
                        return;
                    }
                    savedTake.reset();
                    song.title = draftTitle.trim();
                    song.grid.bpm = bpm;
                    song.grid.beats = draftBeats;
                    song.grid.unit = draftUnit;
                    song.projectOrder();
                } else {
                    if (draftTrack.trim().isEmpty())
                        return;
                    if (isPositiveAndBelow(view.selected, (int)song.tracks.size()) &&
                        (song.tracks[view.selected].isMidi() || song.tracks[view.selected].kind == "podklad")) {
                        auto& t = song.tracks[view.selected];
                        t.name = draftTrack.trim();
                        if (t.kind == "midi")
                            t.kit = std::clamp(draftKind, 0, 1);
                        if (!library.load(song, projectDir)) {
                            status(cs::partialProject);
                            return;
                        }
                        saveSong();
                        show(Page::project);
                        return;
                    }
                    if (view.selected == (int)song.tracks.size())
                        song.tracks.push_back({Uuid().toString()});
                    auto& t = song.tracks[view.selected];
                    t.name = draftTrack.trim();
                    if (t.kind != kinds[draftKind])
                        t.amp.enabled =
                            kinds[draftKind] == "kytara" && (guitarSource == 0 || guitarSource == 3);
                    t.kind = kinds[draftKind];
                    t.inputs.clear();
                    for (int i = 0; i < draftChannels && draftPort + i < link.caps.inputs.size(); ++i)
                        t.inputs.add(link.caps.inputs[draftPort + i]);
                    bindInput(t);
                }
                show(Page::project);
                saveSong();
                saveView();
            },
            1);
        button(cs::back, cell(actions, s::nameWidth), [this, project] {
            view.selected = jlimit(0, std::max(0, (int)song.tracks.size() - 1), view.selected);
            show(project && !editingTempo ? Page::home : Page::project);
        });
        if (!project && isPositiveAndBelow(view.selected, (int)song.tracks.size()))
            trackOrderActions(area);
        text(message, row(area), s::body, s::warning);
        return;
    }
    if (view.distant) {
        auto footer = area.removeFromBottom(s::footer);
        if (!performance && savedTakeAvailable()) {
            auto actions = area.removeFromBottom(s::button);
            takeActions(actions);
        }
        button(String(u8"Nápověda"), footer.removeFromRight(s::helpWidth + s::grid).withSizeKeepingCentre(s::helpWidth, s::button),
               [this] { openGuide(); }, plain, "F1", Icon::help);
        button(cs::normal, cell(footer, s::nameWidth), [this] { toggleDistant(); });
        button(performance ? cs::stopSong : cs::recordSong, cell(footer, s::nameWidth), [this] {
            if (performance)
                stopFromTransport();
            else
                startProject(true);
        });
        if (!performance) {
            const int targets[]{0, 4, 8, 16, 32};
            int selected = 0;
            for (int i = 0; i < 5; ++i)
                if (view.targetBars == targets[i])
                    selected = i;
            combo(cs::farTarget, cell(footer, s::fieldWidth), {cs::farFree, "4", "8", "16", "32"},
                  selected, [this](int i) {
                      const int bars[]{0, 4, 8, 16, 32};
                      view.targetBars = bars[i];
                      saveView();
                      repaint();
                  });
        }
        text(message, footer, s::body, s::warning);
        return;
    }
    workspaceHeading = area.removeFromTop(s::workspaceHeader + s::button + 2 * s::grid);
    projectTransport(area.removeFromBottom(s::workspaceFooter));
    auto header = workspaceHeading;
    workspaceModes(header.removeFromTop(s::workspaceHeader));
    auto heading = header.reduced(s::inset, 0);
    auto control = [&](int width) {
        return cell(heading, width).withSizeKeepingCentre(width, s::button);
    };
    button(cs::distantView, control(s::compactButton), [this] { toggleDistant(); },
           plain, {}, Icon::distant);
    if (offerDistant)
        button(cs::farOffer, control(s::nameWidth), [this] { toggleDistant(); }, primary,
               {}, Icon::none, cs::farRecordDrums);
    if (!view.mixing && !performance)
        button(cs::fileMenu, control(s::compactButton), [this] { showVersions(); });
    if (!view.editing && !view.mixing && !performance)
        button(cs::projectSetup, control(s::clipWidth), [this] { openTempoSettings(); });
    if (view.mixing && !exporting) {
        button(mixInspectorCollapsed ? cs::openInspector : cs::closeInspector, control(s::button),
               [this] {
                   mixInspectorCollapsed = !mixInspectorCollapsed;
                   triggerAsyncUpdate();
               }, plain, {}, mixInspectorCollapsed ? Icon::showInspector : Icon::hideInspector, " ");
        if (mixInspectorCollapsed)
            button(cs::sendMix, control(s::clipWidth), [this] { mixMode(true); });
    }
    if (view.editing) {
        button(cs::beforeBars, control(s::clipWidth), [this] {
            view.firstBar = std::max<Frame>(0, view.firstBar - visibleBars());
            saveView();
            repaint();
        });
        button(cs::afterBars, control(s::clipWidth), [this] {
            view.firstBar = std::min<Frame>(999999, view.firstBar + visibleBars());
            saveView();
            repaint();
        });
        button(cs::zoomIn, control(s::button), [this] { editKey(KeyPress('+')); }, plain, {}, Icon::plus, " ");
        button(cs::zoomOut, control(s::button), [this] { editKey(KeyPress('-')); }, plain, {}, Icon::minus, " ");
    }
    if (!view.editing && !view.mixing) {
        auto* focus = button(String(u8"Soustředění"), control(s::clipWidth), [this] {
            settings.focusRecording = !settings.focusRecording;
            if (!settings.save(settingsFile))
                status(cs::failed);
            triggerAsyncUpdate();
        }, settings.focusRecording ? pillOn : pillOff);
        focus->setToggleState(settings.focusRecording, dontSendNotification);
        focus->setTooltip(String(u8"Při nahrávání skrýt postranní ovládání"));
    }
    if ((focusedRecording() || view.editing || view.mixing || soundDeckOpen) &&
        isPositiveAndBelow(view.selected, int(song.tracks.size())) && song.tracks[view.selected].kind == "kytara")
        button(cs::monitorHelp, control(s::nameWidth), [this] {
            monitorHelpOpen = !monitorHelpOpen;
            triggerAsyncUpdate();
        });
    cueBounds = heading;
    if (!performance && song.cues.empty()) {
        if (settings.advanced || !link.online)
            deviceStatus(heading);
        else {
            const bool armed = std::any_of(song.tracks.begin(), song.tracks.end(),
                                           [](const Track& t) { return t.armed; });
            const auto* current = isPositiveAndBelow(view.selected, int(song.tracks.size()))
                                      ? &song.tracks[view.selected] : nullptr;
            const String tip = view.editing ? u8"Přetáhni klip nebo díl. S Ctrl nebo ⌘ vytvoříš kopii."
                            : view.mixing ? u8"Kliknutím na časovou osu vyber začátek poslechu."
                            : song.tracks.empty() ? u8"Začni přidáním stopy nebo podkladu."
                            : current && missingPorts(*current).isNotEmpty()
                                ? u8"Vstup je odpojený. U stopy klikni na Vybrat vstup."
                            : current && current->kind == "keys" && keyboardMidi.isEmpty()
                                ? u8"Připoj klávesy nebo otevři Piano Roll a vlož noty myší."
                            : current && current->kind == "keys"
                                ? u8"Dvojklik na klip otevře Piano Roll."
                            : current && current->kind == "midi" && activeMidi.isEmpty()
                                ? u8"V Zapojení vyber MIDI zařízení pro bicí."
                            : current && (current->kind == "kytara" || current->kind == "jine") &&
                              current->inputs.isEmpty()
                                ? u8"Klikni na Nastavit stopu a vyber vstup."
                            : armed ? u8"R  Nahrát     •     Mezerník  Přehrát / zastavit"
                                    : u8"U stopy, do které chceš nahrávat, klikni na Připravit.";
            text(limit(skin.font(s::caption), tip, heading.getWidth()), heading, s::caption,
                 s::muted, false, false, true);
        }
    }
    const bool mismatched = link.online && link.current.rate != song.grid.rate;
    if (mismatched && !performance) {
        auto rateRow = row(area);
        if (link.caps.rates.contains(double(song.grid.rate))) {
            button(cs::switchRate(song.grid.rate), rateRow.removeFromRight(s::fieldWidth), [this] {
                const auto previous = link.current;
                auto choice = previous;
                choice.rate = song.grid.rate;
                choose(choice, true);
                if (!link.online) {
                    choose(previous);
                    status(cs::failed);
                    return;
                }
                if (link.current.rate != choice.rate) {
                    status(cs::rateMismatch(choice.rate, link.current.rate));
                    return;
                }
                configureSongMonitor();
            });
        } else {
            text(cs::rateUnavailable(song.grid.rate), rateRow.removeFromRight(s::fieldWidth), s::body,
                 s::warning);
        }
        text(cs::rateMismatch(song.grid.rate, link.current.rate), rateRow, s::body, s::warning);
    }
    area.removeFromTop(s::grid);
    if (monitorHelpOpen)
        monitorHelp(area);
    if (view.mixing) {
        if (exporting)
            exportPage(area);
        else
            mixPage(area);
        return;
    }
    auto notice = area.removeFromBottom(s::button).reduced(s::inset, 0);
    auto disk = notice.removeFromRight(s::nameWidth);
    notice.removeFromRight(s::gap);
    takeActions(notice);
    if ((browsingVersions || soundDeckOpen) && !focusedRecording()) {
        auto foot = area.removeFromBottom(soundDeckOpen ? s::soundDeck : s::songDeck);
        panels.push_back(foot);
        foot.reduce(s::inset, s::gap);
        if (browsingVersions)
            versionsDeck(foot);
        else
            trackSoundDeck(foot);
    } else if (!focusedRecording()) {
        inspectorBounds = area.removeFromRight(s::inspectorWidth);
        if (view.editing)
            editDeck(inspectorBounds.reduced(s::inset));
        else
            playInspector(inspectorBounds.reduced(s::inset));
    }
    const int channels = std::max(
        1, std::accumulate(song.tracks.begin(), song.tracks.end(), 0, [](int n, const Track& t) {
            return n + (t.armed ? std::max(1, t.inputs.size()) : 0);
        }));
    text(cs::availableSpace + "  " +
             String(projectDir.getBytesFreeOnVolume() / (3600. * 4 * channels * song.grid.rate), 1) +
             " h",
         disk, s::caption, s::muted, true, false, true);
    if (!mismatched || message != cs::rateMismatch(song.grid.rate, link.current.rate)) {
        const bool confirmed = savedTake && (message == savedTake->confirmation ||
                                             (message.isEmpty() && !performance));
        auto label = confirmed ? savedTake->confirmation : message;
        text(limit(skin.font(s::caption), label, notice.getWidth()), notice, s::caption,
             confirmed ? s::ready : s::warning);
    }
    sectionStrip = area.removeFromTop(s::workspaceRuler / 2);
    text(cs::sections, sectionStrip.withWidth(s::trackHead).withTrimmedLeft(s::inset),
         s::caption, s::navigationInk, false, true);
    ruler = area.removeFromTop(s::workspaceRuler / 2);
    if (pendingModeReveal) {
        reveal(playPosition());
        pendingModeReveal = false;
        saveView();
    }
    text(cs::bars, ruler.withWidth(s::trackHead).withTrimmedLeft(s::inset), s::caption,
         s::chalk, false, true);
    auto trackCommands = area.removeFromBottom(s::button);
    const int laneHeight = jlimit(s::workspaceLane, 112,
        area.getHeight() / std::max(1, int(song.tracks.size())));
    timelineArea = area;
    lanes.clear();
    const int visible = std::max(1, timelineArea.getHeight() / laneHeight);
    firstTrack = jlimit(0, std::max(0, (int)song.tracks.size() - visible), firstTrack);
    if (view.selected < firstTrack || view.selected >= firstTrack + visible)
        firstTrack = jlimit(0, std::max(0, (int)song.tracks.size() - visible), view.selected - visible + 1);
    for (int i = firstTrack; i < (int)song.tracks.size() && (int)lanes.size() < visible; ++i) {
        auto lane = area.removeFromTop(laneHeight);
        lanes.push_back(lane);
        projectTrack(i, lane.removeFromLeft(s::trackHead));
    }
    if (!performance) {
        button(cs::newTrack, cell(trackCommands, s::clipWidth), [this] { editTrack(true); });
        button(cs::addBacking, cell(trackCommands, 176), [this] {
            chooseImport();
        })->setEnabled(!importing.valid());
        button(importAtCursor ? cs::atCursor : cs::atBeginning, cell(trackCommands, 192), [this] {
            importAtCursor = !importAtCursor;
            triggerAsyncUpdate();
        });
        if (firstTrack > 0)
            button(cs::prevTracks, cell(trackCommands, s::clipWidth), [this] {
                selectProjectTrack(std::max(0, firstTrack - 1));
            });
        if (firstTrack + visible < (int)song.tracks.size())
            button(cs::nextTracks, cell(trackCommands, s::clipWidth), [this, visible] {
                selectProjectTrack(firstTrack + visible);
            });
    }

}

void Studio::paintProject(Graphics& g) {
    const auto pos = playPosition();
    const auto beat = song.grid.beatAt(std::max<Frame>(pos, 0));
    const bool counting = performance && pos < performance->start;
    const bool rec = performance && performance->recording && !counting;
    const String state = performance && performance->isPunch() && !counting ? cs::repairState
                         : counting                                         ? cs::countIn
                         : rec                                              ? cs::stateRecord
                         : performance                                      ? cs::statePlay
                                                                            : cs::stateStop;
    const String clock =
        counting ? String(std::max<Frame>(1, -song.grid.beatAt(pos - performance->start)))
                 : String(beat / song.grid.beats + 1) + "." + String(beat % song.grid.beats + 1);
    if (view.distant) {
        auto r = getLocalBounds().withTrimmedBottom(s::footer + s::inset);
        const bool saved = !performance && savedTake && message.endsWith(cs::savedTakeLabel);
        g.setColour(skin.colour(counting ? s::warning : rec ? s::recording : saved ? s::ready : s::panel));
        g.fillRect(r);
        g.setColour(skin.colour(counting || saved || rec ? s::background : s::chalk));
        g.setFont(skin.font(s::distantRecord, false, true));
        String label = performance ? state : saved ? cs::farSaved : cs::farReady;
        auto top = r.removeFromTop(r.getHeight() / 3);
        g.drawText(label, top, Justification::centred);
        auto line = r.removeFromBottom(s::header + s::gutter).reduced(s::margin, s::inset);
        auto note = r.removeFromBottom(s::header);
        g.setFont(skin.font(s::counter, true));
        String track = isPositiveAndBelow(view.selected, (int)song.tracks.size())
                           ? song.tracks[view.selected].name
                           : String{};
        auto captureLabel = saved ? savedTake->confirmation
                                  : track + cs::divider + cs::attemptLabel + " " + String(view.savedTakes + 1);
        g.drawText(captureLabel,
                   note, Justification::centred);
        g.setFont(skin.font(s::distantBar, true));
        String bar = counting ? clock : String(beat / song.grid.beats + 1);
        if (!counting && view.targetBars > 0)
            bar += " / " + String(view.targetBars);
        g.drawText(bar, r, Justification::centred);
        auto seconds = std::max<Frame>(0, pos) / song.grid.rate;
        g.setFont(skin.font(s::counter, true));
        g.drawText(String(seconds / 60) + ":" + String(seconds % 60).paddedLeft('0', 2) + cs::divider +
                       String(song.grid.bpm, 0) + " BPM",
                   line.removeFromRight(s::fieldWidth), Justification::centredRight);
        const int size = std::min(s::button, line.getWidth() / std::max(1, song.grid.beats) - s::grid);
        auto step = counting ? song.grid.beatAt(pos - performance->start) : beat;
        int pulse = (int)((step % song.grid.beats + song.grid.beats) % song.grid.beats);
        for (int i = 0; i < song.grid.beats; ++i) {
            auto square = line.removeFromLeft(size + s::grid).withSizeKeepingCentre(size, size);
            if (performance && i <= pulse)
                g.fillRect(square);
            else
                g.drawRect(square, s::stroke);
        }
        return;
    }
    paintTransport(g);
    paintSignal(g);
    if (view.mixing && exporting)
        return;
    if (view.mixing)
        paintMix(g);
    if (rec) {
        g.setColour(skin.colour(s::record));
        g.fillRect(transportBounds.withHeight(s::stroke));
    }
    drawSections(g);
    const Frame first = firstBar();
    const int bars = visibleBars();
    auto axis = ruler.withTrimmedLeft(s::trackHead);
    Frame begin = song.grid.beat(first * song.grid.beats),
          last = song.grid.beat((first + bars) * song.grid.beats);
    auto x = [&](Frame f) {
        return axis.getX() + roundToInt((double)(f - begin) / (last - begin) * axis.getWidth());
    };
    for (int i = 0; i < bars; ++i) {
        int left = x(song.grid.beat((first + i) * song.grid.beats));
        g.setColour(skin.colour(s::barGrid));
        g.drawVerticalLine(left, (float)axis.getY(), (float)timelineArea.getBottom());
        auto next = x(song.grid.beat((first + i + 1) * song.grid.beats));
        const auto label = String(first + i + 1);
        const auto font = skin.font(s::caption, true);
        if (GlyphArrangement::getStringWidth(font, label) <= next - left - s::stroke) {
            g.setFont(font);
            g.setColour(skin.colour(s::chalk));
            g.drawText(label, left + s::stroke, axis.getY(), next - left - s::stroke, axis.getHeight(),
                       Justification::centredLeft);
        }
    }
    const bool hasSolo = std::any_of(song.tracks.begin(), song.tracks.end(),
                                     [](const Track& t) { return t.solo; });
    for (size_t i = 0; i < lanes.size(); ++i) {
        const auto trackIndex = firstTrack + i;
        const auto& t = song.tracks[trackIndex];
        auto lane = lanes[i].withTrimmedLeft(s::trackHead);
        g.setColour(skin.colour(s::line));
        g.drawHorizontalLine(lane.getBottom() - 1, (float)lane.getX(), (float)lane.getRight());
        const auto ink = trackInk(int(trackIndex));
        const bool quiet = t.mute || (!t.solo && hasSolo);
        if (!view.mixing) {
            auto head = lanes[i].withWidth(s::trackHead);
            g.setColour(skin.colour(s::panel).interpolatedWith(skin.colour(ink),
                        view.selected == int(trackIndex) ? .13f : 0.f));
            g.fillRect(head);
            g.setColour(skin.colour(ink));
            g.fillRect(head.removeFromLeft(s::grid));
            auto glyph = head.reduced(s::gap - s::grid, s::grid).removeFromTop(s::inspectorRow)
                             .removeFromLeft(s::icon);
            paintIcon(g, trackIcon(int(trackIndex)), skin.colour(ink), glyph.toFloat());

            if (!t.inputs.isEmpty() && missingPorts(t).isEmpty()) {
                const auto signal = trackSignal(t);
                const auto peak = signal.peak;
                if (signal.clipped) {
                    auto warning = glyph.withX(head.getRight() - s::gap - s::inset)
                                       .withSizeKeepingCentre(s::inset, s::inset);
                    g.setColour(skin.colour(s::clipping));
                    g.fillEllipse(warning.toFloat());
                    g.setColour(skin.colour(s::background));
                    g.setFont(skin.font(s::caption, false, true));
                    g.drawText("!", warning, Justification::centred);
                }
                auto meter = head.reduced(s::gap, s::grid).removeFromBottom(s::traceHeight);
                g.setColour(skin.colour(s::raised));
                g.fillRect(meter);
                g.setColour(skin.colour(signal.clipped ? s::clipping : s::ready));
                g.fillRect(meter.withWidth(roundToInt(meter.getWidth() *
                    std::clamp((decibels(peak) + 60.f) / 60.f, 0.f, 1.f))));
            }
        }
        auto drawClip = [&](const Clip& c, Frame firstFrame, Frame lastFrame, bool cover) {
            if (c.track == t.id && lastFrame > begin && firstFrame < last && lastFrame > firstFrame) {
                auto cache = library.waveFor(t, c.asset);
                if (cache == library.data.end())
                    return;
                auto bounds = lane.withLeft(x(std::max(firstFrame, begin)))
                                  .withRight(x(std::min(lastFrame, last)))
                                  .reduced(0, s::grid);
                if (cover) {
                    g.setColour(skin.colour(s::panel));
                    g.fillRect(bounds);
                }
                const auto trackColour = skin.colour(ink);
                const auto clipInk = quiet ? trackColour.withAlpha(s::disabledOpacity) : trackColour;
                g.setColour(clipInk.withMultipliedAlpha(s::clipFillOpacity));
                g.fillRoundedRectangle(bounds.toFloat(), s::radius);
                if (bounds.getWidth() > 2 * s::radius) {
                    g.setColour(clipInk.withMultipliedAlpha(.7f));
                    g.drawRoundedRectangle(bounds.toFloat().reduced(.5f), s::radius, 1.f);
                }
                g.setColour(clipInk);
                if (t.kind == "keys") {
                    Graphics::ScopedSaveState save(g);
                    g.reduceClipRegion(bounds);
                    for (const auto& note : cache->second->notes) {
                        auto from = std::max(firstFrame, c.position - c.offset + note.start);
                        auto to = std::min(lastFrame, c.position - c.offset + note.end);
                        if (from >= to || to < begin || from >= last)
                            continue;
                        const int y = bounds.getCentreY() - (jlimit(36, 84, note.pitch) - 60) *
                                      (bounds.getHeight() - 10) / 48;
                        g.fillRect(x(from), y - 1, std::max(2, x(to) - x(from) - 1), 3);
                    }
                    return;
                }
                for (int px = bounds.getX(); px < bounds.getRight(); ++px) {
                    auto source = c.offset + begin - c.position +
                                  (Frame)((double)(px - axis.getX()) * (last - begin) / axis.getWidth());
                    source = std::clamp(source, c.offset, c.offset + c.length - 1);
                    int width = std::min<Frame>(c.offset + c.length - source,
                                                std::max<Frame>(1, (last - begin) / axis.getWidth()));
                    float peak = cache->second->peak(source, width);
                    float height = std::max(1.f, std::sqrt(jlimit(0.f, 1.f, peak)) * (bounds.getHeight() / 2 - s::grid));
                    g.drawVerticalLine(px, bounds.getCentreY() - height, bounds.getCentreY() + height);
                }
            }
        };
        for (const auto& clip : song.clips)
            drawClip(clip, clip.position, clip.position + clip.length, false);
        for (const auto& group : song.groups) {
            int index = previewGroup == group.id && preview >= 0 ? preview : group.active;
            if (group.track == t.id && index > 0 && index <= (int)group.attempts.size()) {
                if (group.retakeFamily.isNotEmpty() && group.to > begin && group.from < last) {
                    auto bounds = lane.withLeft(x(std::max(group.from, begin)))
                                      .withRight(x(std::min(group.to, last))).reduced(0, s::grid);
                    g.setColour(skin.colour(s::panel));
                    g.fillRect(bounds);
                }
                for (const auto& pass : group.attempts[index - 1].clips)
                    drawClip(pass, std::max(pass.position, group.from),
                             std::min(pass.position + pass.length, group.to), true);
            }
        }
        if (rec && performance->captures(t.id) &&
            pos > begin) {
            auto recorded = lane.withLeft(x(std::max(begin, performance->start)))
                                .withRight(x(std::min(pos, last)))
                                .reduced(0, s::grid);
            g.setColour(skin.colour(s::record).withAlpha(s::selectionOpacity));
            g.fillRect(recorded);
            g.setColour(skin.colour(ink));
            if (auto it = liveWaves.find(t.id); it != liveWaves.end())
                for (const auto& [frame, peak] : it->second) {
                    if (frame < begin || frame >= last)
                        continue;
                    const float height = std::max(1.f, std::min(1.f, peak) * recorded.getHeight() / 2);
                    g.drawVerticalLine(x(frame), recorded.getCentreY() - height,
                                       recorded.getCentreY() + height);
                }
        }
    }
    if (view.editing)
        paintEditOverlay(g);
    for (auto mark : song.dropouts)
        if (mark >= begin && mark < last) {
            g.setColour(skin.colour(s::warning));
            g.fillRect(x(mark), ruler.getY(), s::stroke, timelineArea.getBottom() - ruler.getY());
        }
    if (pos >= begin && pos <= last) {
        g.setColour(skin.colour(s::playhead));
        const float px = float(x(pos)), y = float(ruler.getY());
        Path marker;
        marker.addTriangle(px - 6, y, px + 8, y, px + 1, y + 9);
        g.fillPath(marker);
        g.fillRect(x(pos), ruler.getY(), s::stroke, timelineArea.getBottom() - ruler.getY());
    }
}
void Studio::mouseDown(const MouseEvent& event) {
    if (busy())
        return;
    if (roll) {
        rollDown(event);
        return;
    }
    if (page == Page::project && !performance && !view.distant && !view.mixing &&
        event.getNumberOfClicks() >= 2) {
        for (size_t i = 0; i < lanes.size(); ++i)
            if (lanes[i].withTrimmedLeft(s::trackHead).contains(event.getPosition()) &&
                song.tracks[firstTrack + i].kind == "keys") {
                selectProjectTrack(firstTrack + int(i));
                view.cursor = frameAt(event.x);
                openRoll(keyClipAt(view.cursor));
                return;
            }
    }
    if (page == Page::project && signalBounds.contains(event.getPosition()) &&
        isPositiveAndBelow(view.selected, int(song.tracks.size()))) {
        for (auto& input : song.tracks[view.selected].inputs)
            if (const int port = link.caps.inputs.indexOf(input); port >= 0)
                link.audio.clearClip(port);
        return;
    }
    if (page != Page::project || performance || view.distant)
        return;
    if (view.mixing && exporting)
        return;
    if (view.mixing && (sectionStrip.withTrimmedLeft(s::trackHead).contains(event.getPosition()) ||
                        timelineArea.withTrimmedLeft(s::trackHead).contains(event.getPosition()))) {
        seekMix(frameAt(event.x));
        return;
    }
    if (sectionStrip.withTrimmedLeft(s::trackHead).contains(event.getPosition())) {
        if (!view.editing)
            editMode(true);
        sectionDown(event);
        return;
    }
    if (view.editing) {
        selectedOccurrence = -1;
        askingRepair = false;
        editMouseDown(event);
        return;
    }
    auto axis = ruler.withTrimmedLeft(s::trackHead);
    if (event.x < axis.getX() || event.x >= axis.getRight() || event.y < axis.getY() ||
        event.y >= timelineArea.getBottom())
        return;
    Frame bar = song.grid.beatAt(view.cursor) / song.grid.beats;
    Frame first = bar / view.zoom * view.zoom;
    Frame begin = song.grid.beat(first * song.grid.beats),
          last = song.grid.beat((first + view.zoom) * song.grid.beats);
    view.cursor = begin + (Frame)((double)(event.x - axis.getX()) * (last - begin) / axis.getWidth());
    if (!selectedTrack().isEmpty() && song.tracks[view.selected].kind == "keys")
        triggerAsyncUpdate();
    saveView();
    repaint();
}
void Studio::startLoadTrial() {
    if (performance || !link.online || link.caps.outputChannels == 0)
        return;
    diagnosticDir =
        File::getSpecialLocation(File::tempDirectory).getNonexistentChildFile("Rocker2-load", "", false);
    AudioLibrary sources;
    if (!makeLoadTrial(diagnosticSong, diagnosticDir, link.current.rate, trialAmps) ||
        !sources.load(diagnosticSong, diagnosticDir)) {
        sources.data.clear();
        diagnosticDir.deleteRecursively();
        status(cs::diagnosticError);
        return;
    }
    link.audio.live.silence();
    performance = std::make_unique<Performance>(diagnosticSong, sources, 0, false, false, 0);
    performance->end = Frame(link.current.rate) * 600;
    initialXruns = devices.xruns();
    link.audio.peakLoad = 0;
    link.audio.measuringLoad = testingLoad = true;
    preventSleep(true);
    link.audio.timeline.attach(*performance);
    status(cs::trialRunning);
}
void Studio::finishLoadTrial(Performance& p) {
    link.audio.measuringLoad = testingLoad = false;
    preventSleep(false);
    const int current = devices.xruns();
    const String lost =
        initialXruns >= 0 && current >= initialXruns ? String(current - initialXruns) : cs::unreported;
    status((p.finished ? cs::trialFinished : cs::trialStopped) + "  " + cs::maxLoad + " " +
           String(link.audio.peakLoad.load(), 1).replaceCharacter('.', ',') + cs::percentUnit + "  /  " +
           cs::xruns + " " + lost);
}
void Studio::syncTest() {
    if (performance || !link.online || link.caps.inputs.isEmpty() || link.caps.outputChannels == 0)
        return;
    link.audio.live.silence();
    link.audio.stopTone();
    diagnosticDir =
        File::getSpecialLocation(File::tempDirectory).getNonexistentChildFile("Rocker2-sync", "", false);
    diagnosticSong = {};
    diagnosticSong.grid.rate = link.current.rate;
    diagnosticSong.grid.bpm = 120;
    diagnosticSong.tracks.push_back(
        {"return", "Return", "jine", {link.caps.inputs[measurementInput]}, true});
    auto p = std::make_unique<Performance>(diagnosticSong, AudioLibrary{}, 0, true, false, 0);
    int delay = std::max(0, listeningDelaySamples());
    if (!p->arm(diagnosticSong, diagnosticDir, link.caps.inputs, delay)) {
        status(cs::diagnosticError);
        diagnosticDir.deleteRecursively();
        return;
    }
    p->syncPulse = true;
    p->end = Frame(link.current.rate) * 600 + delay;
    performance = std::move(p);
    diagnosing = true;
    preventSleep(true);
    link.audio.timeline.attach(*performance);
    status(cs::syncRunning);
}
void Studio::finishSync(Performance& p) {
    diagnosing = false;
    String result = cs::stopSong;
    if (p.finished && !p.failed && p.drop < 0 && recoverTake(diagnosticSong, diagnosticDir, p.journal) &&
        !diagnosticSong.assets.empty()) {
        auto reader = waveReader(diagnosticDir.getChildFile(diagnosticSong.assets.front().path));
        auto offsets = reader ? syncOffsets(*reader, diagnosticSong.grid, p.compensation) : std::nullopt;
        if (offsets) {
            auto [a, b] = *offsets;
            double scale = 1000. / diagnosticSong.grid.rate;
            result = cs::syncFirst + " " + String(a * scale, 2) + " ms  /  " + cs::syncLast + " " +
                     String(b * scale, 2) + " ms   " +
                     (std::max(std::abs(a), std::abs(b)) * scale <= 1 && std::abs(a - b) * scale <= 0.1
                          ? cs::syncPass
                          : cs::syncFail);
        } else
            result = cs::syncBad;
    } else if (p.finished)
        result = cs::syncBad;
    diagnosticDir.deleteRecursively();
    status(result);
}
} // namespace rocker
