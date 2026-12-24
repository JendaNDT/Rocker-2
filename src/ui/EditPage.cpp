#include "Studio.h"
#include "Strings.h"
#include <cmath>

namespace rocker {
using namespace juce;
namespace s = style;
String Studio::selectedTrack() const {
    return isPositiveAndBelow(view.selected, (int)song.tracks.size()) ? song.tracks[view.selected].id
                                                                      : String{};
}
int Studio::visibleBars() const {
    return view.editing
               ? jlimit(1, view.zoom, std::max(1, (ruler.getWidth() - s::trackHead) / s::timelineBarMin))
               : view.zoom;
}
Frame Studio::firstBar() const {
    if (view.editing)
        return view.firstBar;
    auto bar = song.grid.beatAt(std::max<Frame>(0, playPosition())) / song.grid.beats;
    return std::clamp(view.firstBar, std::max<Frame>(0, bar - visibleBars() + 1), bar);
}
Frame Studio::frameAt(int x) const {
    auto axis = ruler.withTrimmedLeft(s::trackHead);
    auto begin = song.grid.beat(firstBar() * song.grid.beats),
         end = song.grid.beat((firstBar() + visibleBars()) * song.grid.beats);
    return begin + std::llround(double(jlimit(0, axis.getWidth(), x - axis.getX())) * (end - begin) /
                                std::max(1, axis.getWidth()));
}
int Studio::pixelAt(Frame pos) const {
    auto axis = ruler.withTrimmedLeft(s::trackHead);
    auto from = frameAt(axis.getX()), to = frameAt(axis.getRight());
    return axis.getX() +
           roundToInt(std::clamp(double(pos - from) / std::max<Frame>(1, to - from), -2., 3.) *
                      axis.getWidth());
}
void Studio::pick(Span span, String id) {
    preview = -1;
    previewGroup.clear();
    view.selectionStart = span.from;
    view.selectionEnd = span.to;
    view.selectedClip = std::move(id);
}
void Studio::normalizeSelection() {
    view.selected = jlimit(0, std::max(0, (int)song.tracks.size() - 1), view.selected);
    if (!view.selectedClip.isEmpty()) {
        for (const auto& c : song.clips)
            if (c.id == view.selectedClip && c.track == selectedTrack()) {
                pick({c.position, c.position + c.length}, c.id);
                return;
            }
        pick({});
    }
    if (!selection().valid() || view.selectionEnd > song.grid.beat(Frame(1000000) * song.grid.beats))
        pick({});
    anchorBar = song.grid.beatAt(view.selectionStart) / song.grid.beats;
}
void Studio::reveal(Frame pos) {
    auto bar = song.grid.beatAt(std::max<Frame>(0, pos)) / song.grid.beats;
    view.firstBar = std::clamp(view.firstBar, std::max<Frame>(0, bar - visibleBars() + 1), bar);
}
void Studio::editMode(bool edit) {
    if (view.editing == edit && !view.mixing && !browsingVersions)
        return;
    view.firstBar = firstBar();
    selectedOccurrence = -1;
    askingRepair = false;
    exporting = view.mixing = false;
    view.editing = edit;
    browsingVersions = soundDeckOpen = namingPreset = false;
    drag = Drag::none;
    pendingModeReveal = true;
    saveView();
    triggerAsyncUpdate();
}
void Studio::selectBar(Frame bar, bool extend) {
    if (!extend)
        anchorBar = bar;
    auto first = std::min(anchorBar, bar), last = std::max(anchorBar, bar) + 1;
    pick({song.grid.beat(first * song.grid.beats), song.grid.beat(last * song.grid.beats)});
    view.cursor = view.selectionStart;
}
void Studio::editOp(EditOp op) {
    if (performance || selectedTrack().isEmpty())
        return;
    if (pendingSoundSave)
        history.remember(song, cs::edited);
    const auto track = selectedTrack();
    const auto span = selection();
    auto id = view.selectedClip;
    bool changed = false;
    String label;
    switch (op) {
    case EditOp::copy: {
        auto part = copySpan(song, track, span, id);
        if (part.clips.empty()) {
            status(cs::noAudio);
            return;
        }
        clipboard = std::move(part);
        status(cs::copied);
        return;
    }
    case EditOp::paste:
    case EditOp::repeat: {
        auto part = op == EditOp::paste ? clipboard : copySpan(song, track, span, id);
        Frame pos = op == EditOp::paste ? view.cursor : span.to;
        label = op == EditOp::paste ? cs::paste : cs::repeat;
        changed = pasteAt(song, track, pos, part);
        if (changed) {
            pick({pos, pos + part.length});
            view.cursor = pos;
        }
        break;
    }
    case EditOp::erase:
        label = cs::erase;
        changed = eraseSpan(song, track, span, id);
        if (changed)
            pick({});
        break;
    case EditOp::split:
        label = cs::split;
        changed = splitAt(song, track, view.cursor, id);
        if (changed)
            pick({});
        break;
    case EditOp::move:
        if (!canDropClip()) {
            status(String(u8"Vyber volné místo na kompatibilní stopě."));
            return;
        }
        label = copyClip ? cs::copy : cs::move;
        if (!copyClip && dropTrack == view.selected)
            changed = moveSpan(song, track, span, dragTarget, id);
        else {
            auto part = copySpan(song, track, span, id);
            Song result = song;
            if ((copyClip || eraseSpan(result, track, span, id)) &&
                pasteAt(result, song.tracks[dropTrack].id, dragTarget, part)) {
                song = std::move(result);
                changed = true;
            }
        }
        if (changed) {
            if (view.selected != dropTrack) {
                view.selected = dropTrack;
                projectMonitor = 0;
                configureSongMonitor();
            }
            pick({dragTarget, dragTarget + span.length()});
            view.cursor = dragTarget;
        }
        break;
    case EditOp::trimLeft:
    case EditOp::trimRight:
        label = cs::trim;
        if (auto part = trimEdge(song, id, op == EditOp::trimLeft, dragTarget)) {
            changed = true;
            pick(*part, id);
            view.cursor = op == EditOp::trimLeft ? part->from : part->to;
        }
        break;
    }
    if (changed)
        savedTake.reset();
    if (!changed) {
        status(cs::noAudio);
        return;
    }
    song.commitClips();
    const bool ready = song.tracks[view.selected].kind != "keys" || library.load(song, projectDir);
    history.remember(song, label);
    pendingSoundSave = Time::getMillisecondCounterHiRes() + 1200;
    reveal(view.cursor);
    saveView();
    status(ready ? label : cs::partialProject);
}
void Studio::undo(bool forward) {
    if (performance)
        return;
    if (pendingSoundSave)
        saveSong();
    auto action = history.step(song, forward);
    if (action.isEmpty())
        return;
    lanes.clear(); // The restored song can have fewer tracks than the last layout.
    savedTake.reset();
    preview = -1;
    previewGroup.clear();
    selectedOccurrence = -1;
    askingRepair = false;
    normalizeSelection();
    view.cursor = std::min(view.cursor, song.end());
    soundDeckOpen = namingPreset = false;
    projectMonitor = 0;
    configureSongMonitor();
    const bool complete = loadAudio(library, song);
    saveView();
    status(complete ? (forward ? cs::redo : cs::undo) + " · " + action : cs::partialProject);
    saveSong();
}
void Studio::showVersions() {
    if (performance)
        return;
    versions = projectDir.getChildFile("Verze").findChildFiles(File::findFiles, false, "*.json");
    confirmClean = false;
    versions.sort();
    std::reverse(versions.begin(), versions.end());
    versionIndex = 0;
    browsingVersions = true;
    soundDeckOpen = namingPreset = false;
    triggerAsyncUpdate();
}
void Studio::restoreVersion() {
    if (!isPositiveAndBelow(versionIndex, versions.size()) || performance)
        return;
    bool bad = false;
    auto restored = Song::parse(JSON::parse(versions[versionIndex]), bad);
    AudioLibrary checked;
    for (const auto& [key, wave] : library.data)
        if (key.contains("#keys/"))
            checked.data[key] = wave;
    if (!restored || bad || !loadAudio(checked, *restored)) {
        status(cs::versionError);
        return;
    }
    if (pendingSoundSave)
        saveSong();
    if (!song.archive(projectDir) || !restored->save(projectDir)) {
        status(cs::songSaveError);
        return;
    }
    savedTake.reset();
    song = std::move(*restored);
    library = std::move(checked);
    history.remember(song, cs::versionRestored);
    selectedOccurrence = -1;
    askingRepair = false;
    normalizeSelection();
    view.cursor = std::min(view.cursor, song.end());
    reveal(view.cursor);
    saveView();
    projectMonitor = 0;
    configureSongMonitor();
    browsingVersions = false;
    status(cs::versionRestored);
}
void Studio::versionsDeck(Rect area) {
    auto top = area.removeFromTop(s::button);
    fileOptions(top);
    text(cs::versions, top, s::heading);
    area.removeFromTop(s::gap);
    auto row = area.removeFromTop(s::button);
    button(cs::back, row.removeFromRight(s::levelWidth), [this] {
        browsingVersions = false;
        triggerAsyncUpdate();
    });
    if (versions.isEmpty()) {
        text(cs::noVersions, row);
        return;
    }
    row.removeFromRight(s::gap);
    button(cs::applyVersion, row.removeFromRight(s::nameWidth), [this] { restoreVersion(); });
    StringArray names;
    for (auto& file : versions)
        names.add(file.getLastModificationTime().formatted("%d.%m.%Y   %H:%M:%S"));
    combo(cs::versionTime, row, names, versionIndex, [this](int i) { versionIndex = i; });
}
void Studio::startRepair(bool looping) {
    if (comparing)
        stopProject();
    if (performance)
        return;
    if (!selection().valid() || selectedTrack().isEmpty()) {
        status(cs::pickRepair);
        return;
    }
    askingLoop = looping;
    for (int i = 0; i < (int)song.order.size(); ++i) {
        int start = song.startBar(i);
        if (selection().from < song.barFrame(start + song.order[i].length) &&
            selection().to > song.barFrame(start) && song.linked(i)) {
            askingRepair = true;
            triggerAsyncUpdate();
            return;
        }
    }
    startProject(true, true, nullptr, looping);
    askingLoop = false;
}
void Studio::selectKitAttempt(Playback& playback, const TakeGroup& group, int index) {
    for (auto& g : song.groups) {
        if (g.sameSession(group))
            playback.selectAttempt(g.id, g.correspondingAttempt(group, index));
        else if (g.from == group.from && g.to == group.to && song.linkedTrack(g.track, group.track) &&
                 (g.id == group.id || g.track != group.track) &&
                 g.attempts.size() == group.attempts.size())
            playback.selectAttempt(g.id, index);
    }
}
void Studio::audition(TakeGroup& group) {
    view.cursor = std::max<Frame>(0, group.from - song.grid.beat(song.grid.beats));
    startProject(false, false, &group);
    comparing = performance != nullptr;
}
bool Studio::saveAttempt(const TakeGroup& choice, const String& action) {
    auto next = song;
    next.commitGroup(choice);
    if (!writeSong(next, action))
        return false;
    song = std::move(next);
    preview = choice.active;
    previewGroup = choice.id;
    if (performance)
        selectKitAttempt(performance->playback, choice, preview);
    return true;
}
void Studio::chooseAttempt(bool keep) {
    auto* g = song.groupAt(selectedTrack(), selection().from, selection().to);
    if (!g || (performance && performance->recording))
        return;
    if (previewGroup != g->id || preview < 0 || preview > (int)g->attempts.size()) {
        preview = g->active;
        previewGroup = g->id;
    }
    if (keep) {
        auto choice = *g;
        choice.active = preview;
        if (saveAttempt(choice, cs::keepAttempt))
            status(cs::savedAttempt);
        return;
    }
    do {
        preview = (preview + 1) % (1 + (int)g->attempts.size());
    } while (preview && g->attempts[preview - 1].discarded);
    if (performance)
        selectKitAttempt(performance->playback, *g, preview);
    else
        audition(*g);
    triggerAsyncUpdate();
}
void Studio::discardAttempt() {
    auto* g = song.groupAt(selectedTrack(), selection().from, selection().to);
    if (!g || (performance && performance->recording))
        return;
    int index = previewGroup == g->id && preview >= 0 ? preview : g->active;
    if (!index || index > (int)g->attempts.size())
        return;
    auto choice = *g;
    choice.active = index;
    choice.discard();
    if (saveAttempt(choice, cs::discardAttempt))
        status(cs::discardedAttempt);
}
void Studio::attemptDeck(TakeGroup& g, Rect area) {
    const int index =
        previewGroup == g.id && preview >= 0 && preview <= (int)g.attempts.size() ? preview : g.active;
    auto row = [&] {
        auto part = area.removeFromTop(s::inspectorRow);
        area.removeFromTop(s::inspectorGap);
        return part;
    };
    text(cs::takeGroup, row(), s::workspaceTitle, s::chalk, false, true);
    text(cs::attemptKeys, row(), s::caption, s::muted);
    std::vector<int> attempts{0};
    for (int i = 0; i < (int)g.attempts.size(); ++i)
        if (!g.attempts[i].discarded)
            attempts.push_back(i + 1);
    const int active = int(std::find(attempts.begin(), attempts.end(), index) - attempts.begin());
    const int first = std::clamp(active - 1, 0, std::max(0, (int)attempts.size() - 4));
    for (int n = first; n < std::min(first + 4, (int)attempts.size()); ++n) {
        const int pass = attempts[n];
        const auto name = pass == 0 && g.retakeFamily.isEmpty() ? cs::originalTake
            : cs::attemptLabel + " " + String(pass + (g.retakeFamily.isNotEmpty() ? 1 : 0));
        button(name, row(), [this, pass] {
            auto* group = song.groupAt(selectedTrack(), selection().from, selection().to);
            if (!group || (performance && performance->recording))
                return;
            previewGroup = group->id;
            preview = pass;
            if (performance)
                selectKitAttempt(performance->playback, *group, pass);
            else
                audition(*group);
            triggerAsyncUpdate();
        }, index == pass ? 1 : 0)->setEnabled(!performance || !performance->recording);
    }
    auto add = [&](const String& label, Handler action) {
        return button(label, row(), std::move(action));
    };
    add(cs::repair, [this] { startRepair(); })->setEnabled(!performance || comparing);
    add(cs::recordLoop, [this] { startRepair(true); })->setEnabled(!performance || comparing);
    add(cs::nextAttempt, [this] { chooseAttempt(false); })->setEnabled(!performance || !performance->recording);
    add(cs::keepAttempt, [this] { chooseAttempt(true); })->setEnabled(!performance || !performance->recording);
    add(cs::discardAttempt, [this] { discardAttempt(); })->setEnabled(index != 0 && (!performance || !performance->recording));
    if (std::any_of(g.attempts.begin(), g.attempts.end(), [](auto& a) { return a.discarded; }))
        add(cs::restoredTake, [this] {
            auto* active = song.groupAt(selectedTrack(), selection().from, selection().to);
            if (!active || performance)
                return;
            for (size_t i = active->attempts.size(); i > 0; --i) {
                if (!active->attempts[i - 1].discarded)
                    continue;
                auto choice = *active;
                choice.attempts[i - 1].discarded = false;
                choice.active = (int)i;
                if (saveAttempt(choice, cs::restoredTake))
                    status(cs::restoredTake);
                break;
            }
        });
}
void Studio::editDeck(Rect area) {
    if (askingRepair || selectedOccurrence >= 0) {
        sectionDeck(area);
        return;
    }
    auto span = selection();
    if (auto* group = song.groupAt(selectedTrack(), span.from, span.to)) {
        attemptDeck(*group, area);
        return;
    }
    auto row = [&] {
        auto part = area.removeFromTop(s::inspectorRow);
        area.removeFromTop(s::inspectorGap);
        return part;
    };
    text(cs::capitals(cs::selectionTitle), row(), s::section, s::navigationInk, false, true);
    if (span.valid() && !selectedTrack().isEmpty()) {
        const auto first = song.grid.beatAt(span.from) / song.grid.beats + 1;
        const auto last = song.grid.beatAt(span.to - 1) / song.grid.beats + 1;
        text(cs::bars + " " + String(first) + (last == first ? String{} : cs::rangeDash + String(last)),
             row(), s::workspaceTitle, s::chalk, false, true);
        auto details = row();
        auto caption = song.tracks[view.selected].name + cs::divider +
                       String(double(span.length()) / song.grid.rate, 2).replaceCharacter('.', ',') + " s";
        text(limit(skin.font(s::caption), caption, details.getWidth()), details, s::caption, s::muted);
    } else {
        auto hint = row();
        text(limit(skin.font(s::caption), cs::rangeHint, hint.getWidth()), hint, s::caption, s::muted);
    }
    const bool selected = span.valid();
    auto action = [&](const String& name, Handler run, bool enabled) {
        button(name, row(), std::move(run))->setEnabled(enabled && !performance);
    };
    action(cs::repair, [this] { startRepair(); }, selected);
    action(cs::recordLoop, [this] { startRepair(true); }, selected);
    action(cs::split, [this] { editOp(EditOp::split); }, true);
    action(cs::repeat, [this] { editOp(EditOp::repeat); }, selected);
    action(cs::copy, [this] { editOp(EditOp::copy); }, selected);
    action(cs::paste, [this] { editOp(EditOp::paste); }, !clipboard.clips.empty());
    action(cs::erase, [this] { editOp(EditOp::erase); }, selected);
    auto historyRow = row();
    auto left = historyRow.removeFromLeft((historyRow.getWidth() - s::grid) / 2);
    historyRow.removeFromLeft(s::grid);
    button(cs::undo, left, [this] { undo(false); })->setEnabled(history.canStep(false) && !performance);
    button(cs::redo, historyRow, [this] { undo(true); })->setEnabled(history.canStep(true) && !performance);
    StringArray lengths;
    for (int i = 0; i <= 8; ++i)
        lengths.add(String(i));
    combo(cs::preRoll, row(), lengths, view.leadBars, [this](int n) {
        view.leadBars = n;
        saveView();
    });
    combo(cs::postRoll, row(), lengths, view.tailBars, [this](int n) {
        view.tailBars = n;
        saveView();
    });
}
bool Studio::editKey(const KeyPress& key) {
    auto code = key.getKeyCode();
    auto mods = key.getModifiers();
    if (mods.isCtrlDown() || mods.isCommandDown()) {
        if (code == 'E') {
            mixMode(true);
            return true;
        }
        if (code == 'Z' || code == 'Y') {
            undo(code == 'Y' || mods.isShiftDown());
            return true;
        }
        if (code == 'S') {
            saveSong();
            return true;
        }
        if (!view.editing)
            return false;
        if (code == 'C' || code == 'V') {
            editOp(code == 'C' ? EditOp::copy : EditOp::paste);
            return true;
        }
        return false;
    }
    if (view.distant)
        return false;
    if (code == '3') {
        mixMode(false);
        return true;
    }
    if (view.mixing && (code == 'S' || code == 'M')) {
        toggleMix(view.selected, code == 'S');
        return true;
    }
    if (exporting && code == KeyPress::escapeKey) {
        mixMode(false);
        return true;
    }
    if (code == '1' || code == '2') {
        editMode(code == '2');
        return true;
    }
    if (!performance && !view.editing && !view.mixing &&
        isPositiveAndBelow(view.selected, (int)song.tracks.size()) &&
        song.tracks[view.selected].kind == "podklad" &&
        (code == KeyPress::leftKey || code == KeyPress::rightKey)) {
        auto id = selectedTrack();
        Frame step = std::llround(song.grid.rate * (mods.isShiftDown() ? .010 : .001)) *
                     (code == KeyPress::leftKey ? -1 : 1);
        Frame earliest = std::numeric_limits<Frame>::max(), last = 0;
        for (auto& c : song.clips)
            if (c.track == id) {
                earliest = std::min(earliest, c.position);
                last = std::max(last, c.position + c.length);
            }
        if (last > 0) {
            step = std::max(step, -earliest);
            song.extendOrder(last + step);
            for (auto& c : song.clips)
                if (c.track == id)
                    c.position += step;
            song.commitClips();
            saveSong(cs::backing);
            repaint();
        }
        return true;
    }
    if (!view.editing)
        return false;
    if (selectedOccurrence >= 0 && code == 'D') {
        tapeAction(TapeAction::repeat, selectedOccurrence + 1);
        return true;
    }
    if (selectedOccurrence >= 0 && code == 'X') {
        tapeAction(TapeAction::split);
        return true;
    }
    if (code == KeyPress::tabKey || code == KeyPress::returnKey) {
        if (!song.groupAt(selectedTrack(), selection().from, selection().to))
            return false;
        chooseAttempt(code == KeyPress::returnKey);
        return true;
    }
    switch (code) {
    case 'P':
        startRepair();
        return true;
    case 'X':
        editOp(EditOp::split);
        return true;
    case 'D':
        editOp(EditOp::repeat);
        return true;
    default:
        break;
    }
    if (key == KeyPress::deleteKey || key == KeyPress::backspaceKey) {
        editOp(EditOp::erase);
        return true;
    }
    if (code == '+' || code == '-' || key.getTextCharacter() == '+' || key.getTextCharacter() == '-') {
        view.zoom = (code == '+' || key.getTextCharacter() == '+') ? std::max(1, visibleBars() / 2)
                                                                   : std::min(64, visibleBars() * 2);
        reveal(view.cursor);
        saveView();
        triggerAsyncUpdate();
        return true;
    }
    if (!performance && (key == KeyPress::homeKey || key == KeyPress::endKey ||
                         key == KeyPress::leftKey || key == KeyPress::rightKey)) {
        auto bar = song.grid.beatAt(view.cursor) / song.grid.beats;
        view.cursor =
            key == KeyPress::homeKey ? 0
            : key == KeyPress::endKey
                ? song.end()
                : song.grid.beat(std::max<Frame>(0, bar + (key == KeyPress::leftKey ? -1 : 1)) *
                                 song.grid.beats);
        reveal(view.cursor);
        saveView();
        repaint();
        return true;
    }
    return false;
}
void Studio::editMouseDown(const MouseEvent& e) {
    const auto axis = ruler.withTrimmedLeft(s::trackHead);
    pointer = e.getPosition();
    dragged = false;
    dropTrack = -1;
    copyClip = e.mods.isCtrlDown() || e.mods.isCommandDown();
    drag = Drag::none;
    if (!axis.withBottom(timelineArea.getBottom()).contains(pointer))
        return;
    auto pos = frameAt(e.x);
    if (axis.contains(pointer)) {
        auto bar = firstBar();
        while (bar + 1 < firstBar() + visibleBars() &&
               pixelAt(song.grid.beat((bar + 1) * song.grid.beats)) <= e.x)
            ++bar;
        selectBar(bar, e.mods.isShiftDown());
        drag = Drag::bars;
    } else {
        for (size_t i = 0; i < lanes.size(); ++i)
            if (lanes[i].contains(pointer)) {
                int index = firstTrack + int(i);
                if (index != view.selected) {
                    view.selected = index;
                    view.selectedClip.clear();
                    projectMonitor = 0;
                    configureSongMonitor();
                }
                auto track = selectedTrack();
                std::vector<TakeGroup> badges;
                for (auto group = song.groups.rbegin(); group != song.groups.rend(); ++group)
                    if (track == group->track && e.x >= pixelAt(group->from) - s::grid &&
                        e.x <= pixelAt(group->to) + s::grid && pointer.y < lanes[i].getY() + s::button)
                        badges.push_back(*group);
                // The newest recording is on top. Clicking its badge again reaches the one below.
                auto shown = std::find_if(badges.begin(), badges.end(), [&](const TakeGroup& g) {
                    return g.from == view.selectionStart && g.to == view.selectionEnd;
                });
                if (shown != badges.end() && !e.mods.isPopupMenu()) {
                    const bool edge = std::abs(e.x - pixelAt(shown->from)) <= s::grid ||
                                      std::abs(e.x - pixelAt(shown->to)) <= s::grid;
                    std::rotate(badges.begin(), edge ? shown : shown + 1, badges.end());
                }
                if (!badges.empty()) {
                    const auto& group = badges.front();
                    pick({group.from, group.to});
                    if (e.mods.isPopupMenu()) {
                        PopupMenu menu;
                        menu.addItem(1, cs::discardAttempt, group.active != 0);
                        Component::SafePointer<Studio> safe(this);
                        menu.showMenuAsync(PopupMenu::Options{}.withTargetComponent(this),
                                           [safe, id = group.id](int chosen) {
                                               if (!safe || chosen != 1)
                                                   return;
                                               auto* current = safe->song.groupAt(safe->selectedTrack(),
                                                                                  safe->selection().from,
                                                                                  safe->selection().to);
                                               if (current && current->id == id)
                                                   safe->discardAttempt();
                                           });
                    } else if (std::abs(e.x - pixelAt(group.from)) <= s::grid)
                        drag = Drag::takeLeft;
                    else if (std::abs(e.x - pixelAt(group.to)) <= s::grid)
                        drag = Drag::takeRight;
                    saveView();
                    triggerAsyncUpdate();
                    return;
                }
                auto it = std::find_if(song.clips.rbegin(), song.clips.rend(), [&](const Clip& c) {
                    if (c.track != track)
                        return false;
                    const int first = pixelAt(c.position), last = pixelAt(c.position + c.length);
                    return e.x >= first - s::grid && e.x <= last + s::grid;
                });
                bool inside =
                    selection().valid() && pos >= view.selectionStart && pos < view.selectionEnd;
                if (it != song.clips.rend()) {
                    const auto& c = *it;
                    const int lx = pixelAt(c.position), rx = pixelAt(c.position + c.length);
                    if (std::abs(e.x - lx) <= s::grid || std::abs(e.x - rx) <= s::grid) {
                        drag = std::abs(e.x - lx) <= std::abs(e.x - rx) ? Drag::left : Drag::right;
                        pick({c.position, c.position + c.length}, c.id);
                    } else if (!inside || view.selectedClip.isNotEmpty())
                        pick({c.position, c.position + c.length}, c.id);
                    if (drag == Drag::none)
                        drag = Drag::move;
                } else if (inside)
                    drag = Drag::move;
                else
                    pick({});
                view.cursor = pos;
                grabOffset = pos - view.selectionStart;
                break;
            }
    }
    saveView();
    triggerAsyncUpdate();
}
bool Studio::canDropClip() const {
    if (!isPositiveAndBelow(dropTrack, int(song.tracks.size())) ||
        !isPositiveAndBelow(view.selected, int(song.tracks.size())) || !selection().valid())
        return false;
    if (dropTrack == view.selected && !copyClip)
        return true;
    const auto& from = song.tracks[view.selected];
    const auto& to = song.tracks[dropTrack];
    if (from.isMidi() != to.isMidi() || (from.isMidi() && from.kind != to.kind) ||
        (dropTrack != view.selected && (from.group.isNotEmpty() || to.group.isNotEmpty())))
        return false;
    const auto end = dragTarget + selection().length();
    for (const auto& clip : song.clips)
        if (song.linkedTrack(clip.track, to.id) && clip.position < end &&
            clip.position + clip.length > dragTarget)
            return false;
    for (const auto& group : song.groups)
        if (song.linkedTrack(group.track, to.id) && group.from < end && group.to > dragTarget)
            return false;
    return true;
}

void Studio::mouseDrag(const MouseEvent& e) {
    if (roll) {
        rollDrag(e);
        return;
    }
    if (drag == Drag::none || page != Page::project || !view.editing || performance ||
        !e.mouseWasDraggedSinceMouseDown())
        return;
    dragged = true;
    pointer = e.getPosition();
    if (drag == Drag::move) {
        dropTrack = -1;
        for (size_t i = 0; i < lanes.size(); ++i)
            if (lanes[i].withTrimmedLeft(s::trackHead).contains(pointer))
                dropTrack = firstTrack + int(i);
    }
    auto axis = ruler.withTrimmedLeft(s::trackHead);
    double now = Time::getMillisecondCounterHiRes();
    if (now - lastPan > 240 && (e.x < axis.getX() || e.x >= axis.getRight())) {
        view.firstBar = jlimit<Frame>(0, 999999, view.firstBar + (e.x < axis.getX() ? -1 : 1));
        lastPan = now;
    }
    Frame at = frameAt(e.x);
    if (drag == Drag::tapeEdge || drag == Drag::tapeMove) {
        targetBar = (int)std::llround((double)at / song.grid.beat(1) / song.grid.beats);
        repaint();
        return;
    }
    if (drag == Drag::bars)
        selectBar(song.grid.beatAt(at) / song.grid.beats, true);
    else {
        at = std::max<Frame>(0, at - (drag == Drag::move ? grabOffset : 0));
        dragTarget = e.mods.isAltDown() ? at : snapBeat(song.grid, at);
        if (drag != Drag::move)
            for (const auto& c : song.clips)
                if (c.id == view.selectedClip) {
                    if (drag == Drag::left)
                        dragTarget = jlimit(std::max<Frame>(0, c.position - c.offset),
                                            c.position + c.length - 1, dragTarget);
                    else
                        for (auto& a : song.assets)
                            if (a.id == c.asset)
                                dragTarget =
                                    jlimit(c.position + 1, c.position + a.length - c.offset, dragTarget);
                    break;
                }
    }
    repaint();
}
int Studio::sectionInsertion() const {
    if (song.order.empty())
        return targetBar >= song.bars * .5 ? 1 : 0;
    int insertion = 0;
    while (insertion < int(song.order.size()) &&
           targetBar >= song.startBar(insertion) + song.order[insertion].length * .5)
        ++insertion;
    return insertion;
}

void Studio::mouseUp(const MouseEvent&) {
    if (roll)
        return;
    if (!view.editing || drag == Drag::none)
        return;
    if (dragged && drag == Drag::tapeEdge)
        tapeAction(TapeAction::resize, targetBar - song.startBar(selectedOccurrence));
    else if (dragged && drag == Drag::tapeMove) {
        tapeAction(copyingSection ? TapeAction::repeat : TapeAction::move, sectionInsertion());
    } else if (dragged && (drag == Drag::takeLeft || drag == Drag::takeRight)) {
        if (auto* group = song.groupAt(selectedTrack(), selection().from, selection().to)) {
            const auto previousFrom = group->from, previousTo = group->to;
            Frame first = 0, last = std::numeric_limits<Frame>::max();
            for (const auto& attempt : group->attempts) {
                Frame begin = std::numeric_limits<Frame>::max(), end = 0;
                for (const auto& pass : attempt.clips) {
                    begin = std::min(begin, pass.position);
                    end = std::max(end, pass.position + pass.length);
                }
                first = std::max(first, begin);
                last = std::min(last, end);
            }
            if (drag == Drag::takeLeft && first < group->to)
                group->from = jlimit(first, group->to - 1, dragTarget);
            if (drag == Drag::takeRight && last > group->from)
                group->to = jlimit(group->from + 1, last, dragTarget);
            pick({group->from, group->to});
            song.commitGroup(*group, previousFrom, previousTo);
            history.remember(song, cs::trim);
            saveSong();
        }
    } else if (dragged && drag != Drag::bars)
        editOp(drag == Drag::move   ? EditOp::move
               : drag == Drag::left ? EditOp::trimLeft
                                    : EditOp::trimRight);
    drag = Drag::none;
    dragged = false;
    saveView();
    triggerAsyncUpdate();
}
void Studio::paintEditOverlay(Graphics& g) {
    auto axis = ruler.withTrimmedLeft(s::trackHead).withBottom(timelineArea.getBottom());
    Graphics::ScopedSaveState save(g);
    g.reduceClipRegion(axis);
    g.setColour(skin.colour(s::beatGrid));
    for (int i = 0; i < visibleBars(); ++i)
        for (int b = 1; b < song.grid.beats; ++b) {
            int x = pixelAt(song.grid.beat((firstBar() + i) * song.grid.beats + b));
            g.drawVerticalLine(x, axis.getY() + s::button, axis.getBottom());
        }
    for (size_t i = 0; i < lanes.size(); ++i)
        for (const auto& group : song.groups) {
            if (group.track != song.tracks[firstTrack + i].id)
                continue;
            auto badge =
                lanes[i].withLeft(pixelAt(group.from)).withRight(pixelAt(group.to)).withHeight(s::button);
            g.setColour(skin.colour(s::raised));
            g.fillRect(badge);
            g.setColour(skin.colour(s::chalk));
            g.setFont(skin.font(s::caption));
            StringArray numbers{"1"};
            for (size_t n = 0; n < group.attempts.size(); ++n)
                if (!group.attempts[n].discarded)
                    numbers.add(String((int)n + 2));
            g.drawFittedText(cs::takeGroup + " " + numbers.joinIntoString(" | "), badge,
                             Justification::centred, 1);
        }
    Span span = selection();
    if (dragged && drag == Drag::move)
        span = {dragTarget, dragTarget + span.length()};
    if (dragged && drag == Drag::takeLeft)
        span.from = std::min(dragTarget, span.to - 1);
    if (dragged && drag == Drag::takeRight)
        span.to = std::max(dragTarget, span.from + 1);
    if (span.valid()) {
        auto bounds = axis.withLeft(pixelAt(span.from)).withRight(pixelAt(span.to));
        auto ink = s::selection;
        if (dragged && drag == Drag::move) {
            const int lane = dropTrack - firstTrack;
            if (!isPositiveAndBelow(lane, int(lanes.size())))
                return;
            bounds = bounds.getIntersection(lanes[lane]).reduced(0, s::grid);
            const bool valid = canDropClip();
            ink = valid ? s::ready : s::record;
            const String label = valid ? (copyClip ? cs::copy : cs::move) + cs::divider +
                                         song.tracks[dropTrack].name : String(u8"Sem nelze vložit");
            auto target = axis.withHeight(s::button).withY(bounds.getY());
            g.setColour(skin.colour(s::panel));
            g.fillRect(target);
            g.setColour(skin.colour(ink));
            g.setFont(skin.font(s::body, false, true));
            g.drawText(label, target, Justification::centred);
        }
        g.setColour(skin.colour(ink).withAlpha(s::selectionOpacity));
        g.fillRect(bounds);
        g.setColour(skin.colour(ink));
        g.drawRect(bounds, s::stroke);
    }
}
void Studio::paintOverChildren(Graphics& g) {
    if (!dragged || (drag != Drag::left && drag != Drag::right) || page != Page::project)
        return;
    auto box = Rect(0, 0, s::fieldWidth, s::footer + s::button)
                   .withCentre(pointer.translated(0, -s::footer))
                   .constrainedWithin(getLocalBounds());
    Graphics::ScopedSaveState save(g);
    g.reduceClipRegion(box);
    g.setColour(skin.colour(s::raised));
    g.fillRect(box);
    g.setColour(skin.colour(s::chalk));
    g.setFont(skin.font(s::body, true));
    auto title = box.removeFromTop(s::button);
    auto beat = song.grid.beatAt(dragTarget);
    g.drawText(cs::magnifier + "   " + String(beat / song.grid.beats + 1) + "." +
                   String(beat % song.grid.beats + 1),
               title, Justification::centred);
    double perPixel = double(frameAt(ruler.getRight()) - frameAt(ruler.getX() + s::trackHead)) /
                      std::max(1, ruler.getWidth() - s::trackHead) / 4.;
    Frame begin = dragTarget - std::llround(box.getWidth() * 0.5 * perPixel);
    for (Frame b = song.grid.beatAt(begin); song.grid.beat(b) < begin + box.getWidth() * perPixel; ++b) {
        int x = box.getX() + roundToInt((song.grid.beat(b) - begin) / perPixel);
        g.setColour(skin.colour(b % song.grid.beats == 0 ? s::barGrid : s::beatGrid));
        g.drawVerticalLine(x, box.getY(), box.getBottom());
    }
    for (auto& c : song.clips)
        if (c.id == view.selectedClip) {
            auto track = std::find_if(song.tracks.begin(), song.tracks.end(),
                                      [&](auto& t) { return t.id == c.track; });
            if (track == song.tracks.end())
                break;
            auto wave = library.waveFor(*track, c.asset);
            if (wave == library.data.end())
                break;
            for (int i = 0; i < box.getWidth(); ++i) {
                Frame at = begin + std::llround(i * perPixel), source = c.offset + at - c.position;
                if (source < 0 || source >= wave->second->reader->lengthInSamples)
                    continue;
                float h = std::min(1.f, wave->second->peak(source, std::max(1, roundToInt(perPixel)))) *
                          box.getHeight() / 2;
                bool active = drag == Drag::left ? at >= dragTarget && at < c.position + c.length
                                                 : at >= c.position && at < dragTarget;
                g.setColour(skin.colour(active ? s::chalk : s::faint));
                g.drawVerticalLine(box.getX() + i, box.getCentreY() - h,
                                   box.getCentreY() + h + s::hairline);
            }
            break;
        }
    g.setColour(skin.colour(s::selection));
    g.fillRect(box.getCentreX(), box.getY(), s::stroke, box.getHeight());
}
} // namespace rocker
