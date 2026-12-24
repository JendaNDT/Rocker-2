#include "Studio.h"
#include "Strings.h"

namespace rocker {
using namespace juce;
namespace s = style;

void Studio::navigation(Rect bounds) {
    navigationBounds = bounds;
    auto rail = bounds.reduced(s::grid, s::gap);
    text(cs::monogram, rail.removeFromTop(s::railLogoHeight).withTrimmedLeft(s::inset),
         s::workspaceTitle, s::chalk, false, true);
    auto item = [&](String title, String label, Icon icon, bool active, Handler action,
                    bool enabled = true, String key = {}, int height = s::railItemHeight) {
        auto spot = rail.removeFromTop(height);
        rail.removeFromTop(s::grid);
        auto* control = button(title, spot, std::move(action), active ? railCurrent : railIdle,
                               std::move(key), icon, std::move(label));
        control->setEnabled(enabled);
        if (active)
            control->setToggleState(true, dontSendNotification);
    };
    const bool workspace = page == Page::project;
    const bool capturing = (performance && performance->recording) || bool(ideaRecording);
    const bool canLeave = !capturing && !busy() && !delivery.valid();
    auto help = [this, &item] {
        item(String(u8"Nápověda"), String(u8"Nápověda"), Icon::help, false,
             [this] { openGuide(); }, true, "F1");
    };
    if (focusedRecording()) {
        help();
        rail = rail.withTop(rail.getBottom() - 4 * (s::railItemHeight + s::grid));
        appearanceSelector.setBounds(rail.removeFromTop(s::railItemHeight));
        return;
    }
    item(cs::home, cs::navHome, Icon::home,
         page == Page::home, [this] {
             if (page >= Page::device && page <= Page::inputs) {
                 finish();
                 return;
             }
             if (page == Page::project)
                 finishProject();
             show(Page::home);
         }, canLeave);
    item(cs::ideas, cs::ideas, Icon::ideas, page == Page::ideas,
         [this] { show(Page::ideas); }, canLeave);
    if (!workspace) {
        auto label = rail.removeFromTop(s::caption + 2 * s::grid);
        text(cs::capitals(cs::navSong), label.withTrimmedLeft(s::grid), s::railLabel, s::navigationInk,
             false, true);
        const bool hasSong = projectDir != File{} && !song.title.isEmpty();
        auto mode = [this, hasSong](int next) {
            if (!hasSong) {
                show(Page::live);
                return;
            }
            show(Page::project);
            if (next == 3)
                mixMode(false);
            else
                editMode(next == 2);
        };
        item(cs::playMode, cs::livePage, Icon::playMode,
             page == Page::live || page == Page::amp,
             [mode] { mode(1); }, canLeave, "1", s::railModeHeight);
        item(cs::editMode, cs::navEdit, Icon::editMode, false,
             [mode] { mode(2); }, (hasSong && canLeave), "2", s::railModeHeight);
        item(cs::mixMode, cs::navMix, Icon::mixMode, false,
             [mode] { mode(3); }, (hasSong && canLeave), "3", s::railModeHeight);
    }
    item(String(u8"Nástroje"), String(u8"Nástroje"), Icon::tools, page == Page::tools,
         [this] { show(Page::tools); }, canLeave);
    help();
    rail = rail.withTop(rail.getBottom() - 4 * (s::railItemHeight + s::grid));
    appearanceSelector.setBounds(rail.removeFromTop(s::railItemHeight));
    rail.removeFromTop(s::grid);
    item(cs::navMetro, cs::navMetro, Icon::metronome, page == Page::metronome,
         [this] { if (page != Page::metronome) openMetronome(); }, canLeave);
    item(cs::tuner, cs::tuner, Icon::tuner, page == Page::tuner || page == Page::customTuning,
         [this] { toggleTuner(); }, canLeave, "T");
    item(cs::setup, cs::navSetup, Icon::device,
         (page >= Page::device && page <= Page::inputs) || page == Page::midi || page == Page::drums,
         [this] { show(Page::device); }, canLeave);
}

bool Studio::focusedRecording() const {
    return page == Page::project && performance && performance->recording &&
           settings.focusRecording && !view.mixing && !view.editing && !view.distant;
}

void Studio::scaleSelector(Rect bounds) {
    StringArray choices;
    for (const int percent : Settings::scales)
        choices.add(percent ? String(percent) + " %" : String("Auto"));
    combo(String(u8"Měřítko"), bounds.withSizeKeepingCentre(bounds.getWidth(), s::button),
          choices, settings.interfaceScale, [this](int index) {
              if (!isPositiveAndBelow(index, int(std::size(Settings::scales))))
                  return;
              settings.interfaceScale = index;
              if (!settings.save(settingsFile))
                  status(cs::failed);
              MessageManager::callAsync([owner = Component::SafePointer<Studio>(this)] {
                  if (owner && owner->scaleChanged)
                      owner->scaleChanged();
              });
          });
}

void Studio::workspaceModes(Rect top) {
    auto band = top.reduced(s::inset, 0);
    auto modes = band.withSizeKeepingCentre(3 * 140, s::button + s::grid);
    auto title = band.withRight(modes.getX() - s::gap);
    text(limit(skin.font(s::workspaceTitle, false, true), song.title, title.getWidth()),
         title, s::workspaceTitle, s::chalk, false, true);
    if (focusedRecording()) {
        text(String(u8"Nahrávám") + cs::divider + cs::attemptLabel + " " + String(view.savedTakes + 1),
             modes, s::workspaceTitle, s::armedInk, false, true);
        if (isPositiveAndBelow(view.selected, int(song.tracks.size())) &&
            !song.tracks[view.selected].inputs.isEmpty() && performance->captures(song.tracks[view.selected].id))
            signalBounds = band.removeFromRight(s::inspectorWidth)
                               .withSizeKeepingCentre(s::inspectorWidth, s::button);
        return;
    }
    auto tab = [&](const String& name, Icon icon, bool current, Handler action) {
        auto* b = button(name, modes.removeFromLeft(140).reduced(s::grid, 0), std::move(action),
                         current ? selected : plain, {}, icon);
        b->setToggleState(current, dontSendNotification);
    };
    tab(cs::playMode, Icon::playMode, !view.editing && !view.mixing, [this] { editMode(false); });
    tab(cs::editMode, Icon::editMode, view.editing, [this] { editMode(true); });
    tab(cs::mixMode, Icon::mixMode, view.mixing, [this] { mixMode(false); });
    scaleSelector(band.removeFromRight(190));
    band.removeFromRight(s::gap);
    auto* detail = button(String(u8"Pokročilé"), band.removeFromRight(148).withHeight(s::button)
                          .translated(0, (top.getHeight() - s::button) / 2), [this] {
        settings.advanced = !settings.advanced;
        if (!settings.save(settingsFile))
            status(cs::failed);
        triggerAsyncUpdate();
    }, settings.advanced ? pillOn : pillOff);
    detail->setToggleState(settings.advanced, dontSendNotification);
    detail->setTooltip(String(u8"Zobrazit podrobné ovládání aparátu a skrýt tipy"));
}

void Studio::deviceStatus(Rect bounds) {
    const auto endpoint = link.current.output.isEmpty() ? link.current.input : link.current.output;
    const auto label = link.online ? cs::drivers[(int)link.current.driver] + cs::divider + endpoint +
                                   cs::divider + cs::frequency(link.current.rate) + cs::divider +
                                   cs::bufferSize(link.current.buffer)
                                 : String(cs::disconnected);
    text(limit(skin.font(s::caption), label, bounds.getWidth()), bounds, s::caption,
         link.online ? s::muted : s::warning, false, false, true);
}

void Studio::paintWorkspace(Graphics& g) {
    if (!navigationBounds.isEmpty()) {
        g.setColour(skin.colour(s::rail));
        g.fillRect(navigationBounds);
        g.setColour(skin.colour(s::line));
        g.fillRect(navigationBounds.withLeft(navigationBounds.getRight() - s::hairline));
    }
    for (auto band : {workspaceHeading, transportBounds, inspectorBounds}) {
        if (band.isEmpty())
            continue;
        g.setColour(skin.colour(band == inspectorBounds ? s::panel : s::headerSurface));
        g.fillRect(band);
        g.setColour(skin.colour(s::line));
        g.fillRect(band.withHeight(s::hairline));
    }
    if (inspectorBounds.getWidth() > 0) {
        g.setColour(skin.colour(s::line));
        g.fillRect(inspectorBounds.withWidth(s::hairline));
    }
}

void Studio::openTempoSettings() {
    if (performance)
        return;
    editingTempo = true;
    draftTitle = song.title;
    draftTempo = String(song.grid.bpm, 1);
    draftBeats = song.grid.beats;
    draftUnit = song.grid.unit;
    show(Page::newProject);
}

void Studio::toggleSongClick() {
    view.click = !view.click;
    if (performance)
        performance->setClickEnabled(view.click);
    saveView();
    triggerAsyncUpdate();
}

void Studio::projectTransport(Rect bounds) {
    transportBounds = bounds;
    auto row = bounds.reduced(s::inset, 0);
    auto left = row.removeFromLeft(s::transportSide);
    transportPosition = left.removeFromLeft(s::transportTimeWidth).reduced(0, s::gap);
    const String bpm = String(song.grid.bpm, 1).replaceCharacter('.', ',') + " BPM";
    auto* meterButton = button(cs::tempo, left.withSizeKeepingCentre(left.getWidth() - s::gap, s::button),
                               [this] { openMetronome(); }, plain, {}, Icon::none,
                               bpm + cs::divider + String(song.grid.beats) + "/" + String(song.grid.unit));
    meterButton->setEnabled(!performance);
    meterButton->getProperties().set("number", true);
    auto right = row.removeFromRight(s::transportSide);
    constexpr int actionWidth = 128;
    const int controlsWidth = s::transport + 2 * actionWidth + 3 * s::gap;
    row = row.withLeft(row.getCentreX() - controlsWidth / 2);
    auto* start = button(cs::atStart, row.removeFromLeft(s::transport + s::gap)
                                         .withSizeKeepingCentre(s::transport, s::transport),
                         [this] {
                             view.cursor = 0;
                             saveView();
                             repaint();
                         }, roundIdle, {}, Icon::start);
    start->setEnabled(!performance);
    const bool recordingNow = performance && performance->recording;
    const bool playingNow = performance && !recordingNow;
    auto control = [&] {
        return row.removeFromLeft(actionWidth + s::gap)
            .withSizeKeepingCentre(actionWidth, s::recordButton - s::grid);
    };
    auto* play = button(playingNow ? cs::stopSong : cs::playSong, control(), [this] {
        if (performance)
            stopFromTransport();
        else
            startProject(false);
    }, transportPlay, {}, playingNow ? Icon::stop : Icon::play);
    play->setEnabled(!recordingNow);
    auto* record = button(recordingNow ? cs::stopSong : cs::recordSong, control(), [this] {
        if (performance)
            stopFromTransport();
        else
            startProject(true);
    }, transportRecord, {}, recordingNow ? Icon::stop : Icon::none,
       recordingNow ? cs::stopSong : cs::recordShort);
    record->setEnabled(!playingNow);
    transportInfo = row.reduced(s::grid, s::gap);

    auto pill = [&](String name, int width, bool on, Handler action) {
        auto bounds = right.removeFromRight(width + s::grid)
                          .withSizeKeepingCentre(width, s::transportPill);
        auto* b = button(name, bounds, std::move(action), on ? pillOn : pillOff);
        b->setToggleState(on, dontSendNotification);
        return b;
    };
    auto* loop = pill(cs::playLoop, s::levelWidth - s::gutter, view.playLoop && selection().valid(), [this] {
        view.playLoop = !view.playLoop;
        saveView();
        triggerAsyncUpdate();
    });
    loop->setEnabled(!performance && selection().valid());
    loop->setTooltip(cs::playLoopHelp);
    pill(cs::countIn, s::levelWidth - s::gutter, view.countIn, [this] {
        view.countIn = !view.countIn;
        saveView();
        triggerAsyncUpdate();
    })->setEnabled(!performance);
    auto guide = !view.click ? cs::guideOff : view.rhythm ? cs::guideRhythm : cs::songClick;
    pill(guide, s::levelWidth - s::gutter, view.click, [this] { toggleSongClick(); });
}

void Studio::paintTransport(Graphics& g) {
    if (transportBounds.isEmpty())
        return;
    const auto pos = std::max<Frame>(0, playPosition());
    const auto beat = song.grid.beatAt(pos);
    const bool recordingNow = performance && performance->recording;
    const bool counting = recordingNow && playPosition() < performance->start;
    const auto state = counting ? cs::countIn : recordingNow ? cs::stateRecord
                                                     : performance ? cs::statePlay : cs::stateStop;
    const auto clock = counting ? String(std::max<Frame>(1, -song.grid.beatAt(playPosition() - performance->start)))
                                : String(beat / song.grid.beats + 1) + "." + String(beat % song.grid.beats + 1);
    auto position = transportPosition;
    auto time = position.removeFromTop(s::workspaceFooter / 2);
    auto bars = time.removeFromLeft(time.getWidth() * 2 / 3);
    g.setColour(skin.colour(s::chalk));
    g.setFont(skin.font(s::counter, true));
    g.drawText(limit(skin.font(s::counter, true), clock, bars.getWidth()), bars,
               Justification::centredLeft);
    const auto seconds = pos / song.grid.rate;
    g.setFont(skin.font(s::section, true));
    g.drawText(String(seconds / 60) + ":" + String(seconds % 60).paddedLeft('0', 2), time,
               Justification::centredRight);
    g.setColour(skin.colour(counting ? s::warning : recordingNow ? s::armedInk : s::muted));
    g.setFont(skin.font(s::caption, false, true));
    g.drawText(state, position, Justification::centredLeft);
    auto info = transportInfo;
    StringArray destinations;
    bool inputMissing = false;
    for (const auto& track : song.tracks)
        if (recordingNow ? performance->captures(track.id) : track.armed) {
            destinations.add(track.name);
            inputMissing |= !recordingNow && (track.isMidi() ? midiPort(track).isEmpty()
                                                : track.inputs.isEmpty() || missingPorts(track).isNotEmpty());
        }
    if (!destinations.isEmpty()) {
        auto action = info.removeFromTop(s::caption + s::grid);
        if (inputMissing)
            g.setColour(skin.colour(s::warning));
        g.drawText(recordingNow ? cs::recordingInto : inputMissing ? cs::inputUnavailable : cs::readyToRecord, action,
                   Justification::centredLeft);
    }
    auto value = destinations.isEmpty() ? cs::noneArmed : destinations.joinIntoString(", ");
    g.setColour(skin.colour(s::chalk));
    if (destinations.isEmpty())
        g.drawFittedText(value, info.removeFromTop(s::button), Justification::centredLeft, 2, 1.f);
    else {
        auto names = info.removeFromTop(s::workspaceTitle);
        g.drawText(limit(skin.font(s::caption, false, true), value, names.getWidth()), names,
                   Justification::centredLeft);
    }
    if (auto it = song.cues.find(int(beat / song.grid.beats)); it != song.cues.end()) {
        g.setColour(skin.colour(s::guitar));
        g.setFont(skin.font(s::body, false, true));
        g.drawFittedText(it->second.chord + "  " + it->second.lyric, cueBounds,
                         Justification::centred, 2);
    }
    if (recordingNow)
        if (auto loop = performance->loopSpan()) {
            const auto pass = 1 + std::max<Frame>(0, performance->cursor.load() - loop->from) / loop->length();
            g.setColour(skin.colour(s::armedInk));
            g.drawText(performance->loopStopping() ? cs::postRoll
                                                   : cs::attemptLabel + " " + String(pass),
                       info, Justification::centredLeft);
        }
}

void Studio::selectProjectTrack(int i) {
    if (performance && performance->recording)
        return;
    view.selected = i;
    monitorHelpOpen = false;
    view.selectedClip.clear();
    defaultMonitor();
    configureSongMonitor();
    saveView();
    triggerAsyncUpdate();
}

Icon Studio::trackIcon(int i) const {
    const auto& t = song.tracks[i];
    if (t.kind == "keys")
        return Icon::keyboard;
    if (t.kind == "midi" || t.kind == "bici")
        return Icon::drum;
    if (t.kind == "podklad")
        return Icon::waveform;
    if (t.voice.preset == 2 || t.name.startsWithIgnoreCase("Bas"))
        return Icon::bass;
    if (t.kind == "kytara")
        return Icon::guitar;
    if (t.voice.preset == 1 || t.name.startsWithIgnoreCase(String(u8"Zpěv")))
        return Icon::microphone;
    return Icon::waveform;
}

s::Ink Studio::trackInk(int i) const {
    switch (trackIcon(i)) {
        case Icon::keyboard: return s::guitar2;
        case Icon::drum: return s::drums;
        case Icon::bass: return s::bass;
        case Icon::microphone: return s::voice;
        case Icon::guitar:
            return std::count_if(song.tracks.begin(), song.tracks.begin() + i,
                [](const Track& t) { return t.kind == "kytara"; }) % 2 ? s::guitar2 : s::guitar;
        default: return song.tracks[i].kind == "podklad" ? s::backing : s::other;
    }
}

Reading Studio::trackSignal(const Track& track) const {
    Reading result{};
    for (const auto& input : track.inputs) {
        const int channel = link.caps.inputs.indexOf(input);
        if (channel < 0)
            continue;
        const auto level = link.audio.read(channel);
        result.peak = std::max(result.peak, level.peak);
        result.held = std::max(result.held, level.held);
        result.clipped |= level.clipped;
    }
    return result;
}

void Studio::paintSignal(Graphics& g) {
    if (signalBounds.isEmpty() || !isPositiveAndBelow(view.selected, int(song.tracks.size())))
        return;
    auto area = signalBounds;
    const auto level = trackSignal(song.tracks[view.selected]);
    const auto db = decibels(level.peak);
    const auto ink = level.clipped ? s::clipping : db > -6 ? s::warning : db > -60 ? s::ready : s::muted;
    const String state = level.clipped ? u8"Přebuzení • ztiš vstup a klikni"
                       : db > -6 ? u8"Silný signál" : db > -60 ? u8"Signál v pořádku" : u8"Čekám na signál";
    auto line = area.removeFromTop(s::workspaceTitle);
    g.setColour(skin.colour(ink));
    g.setFont(skin.font(s::caption, false, true));
    g.drawText(state, line, Justification::centredLeft);
    g.setFont(skin.font(s::caption, true));
    g.drawText(db > -60 ? String(db, 1) + cs::db : cs::silence, line, Justification::centredRight);
    constexpr int segments = 30;
    for (int i = 0; i < segments; ++i) {
        const int x = area.getX() + i * area.getWidth() / segments;
        const float threshold = -60.f + 2 * i;
        const auto colour = threshold >= -2 ? s::clipping : threshold >= -6 ? s::warning : s::ready;
        g.setColour(skin.colour(db > threshold ? colour : s::line));
        g.fillRect(x, area.getY() + 2, area.getWidth() / segments - 1, 8);
    }
}

void Studio::projectTrack(int i, Rect bounds) {
    const auto& t = song.tracks[i];
    auto head = bounds.reduced(s::gap, s::grid);
    auto nameArea = head.removeFromTop(s::inspectorRow).withTrimmedLeft(s::icon + s::grid)
                        .withTrimmedRight(s::inset);
    const auto caption = t.kind == "keys" ? String(u8"Klávesy • MIDI") :
                         t.kind == "midi" ? cs::midiModule : t.inputs.joinIntoString(" + ");
    auto* track = button(limit(skin.font(s::body, false, true), t.name,
                               nameArea.getWidth() - 2 * s::grid), nameArea,
                         [this, i] { selectProjectTrack(i); }, trackTitle);
    track->setTooltip(t.name);
    track->setEnabled(!performance || !performance->recording);
    auto toggles = head.removeFromTop(s::inspectorRow).reduced(0, s::stroke);
    auto qualified = [&](const String& title) { return i == view.selected ? title : title + cs::divider + t.name; };
    const auto lost = missingPorts(t);
    const auto armLabel = t.armed ? cs::disarm : cs::arm;
    auto armArea = toggles.removeFromLeft(s::armWidth);
    if (focusedRecording()) {
        const auto label = performance->captures(t.id) ? cs::stateRecord : caption;
        text(limit(skin.font(s::section, false, true), label, armArea.getWidth()), armArea, s::section,
             performance->captures(t.id) ? s::armedInk : s::muted, false, true);
    } else if (lost.isNotEmpty()) {
        auto* route = button(qualified(cs::chooseInput), armArea, [this, i] {
            beginRemap(i);
        }, plain, {}, Icon::none, cs::chooseInput);
        route->setEnabled(!performance);
        route->setTooltip(lost);
    } else {
        auto* arm = button(qualified(armLabel), armArea, [this, i] {
            auto& track = song.tracks[i];
            const bool enable = !track.armed;
            for (auto& member : song.tracks)
                if (song.linkedTrack(member.id, track.id))
                    member.armed = enable;
            saveSong();
            triggerAsyncUpdate();
        }, t.armed ? armActive : plain, {}, Icon::none, armLabel);
        arm->setToggleState(t.armed, dontSendNotification);
        arm->setEnabled(!performance);
    }
    auto toggle = [&](const String& description, const String& label, bool solo, int style) {
        toggles.removeFromLeft(s::grid);
        const bool enabled = solo ? t.solo : t.mute;
        auto* control = button(qualified(description), toggles.removeFromLeft(s::trackToggle),
                               [this, i, solo] {
                                   auto& track = song.tracks[i];
                                   auto& flag = solo ? track.solo : track.mute;
                                   flag = !flag;
                                   if (performance)
                                       performance->playback.updateMix(song);
                                   if (track.kind == "keys" && i == view.selected)
                                       configureSongMonitor();
                                   saveSong();
                                   triggerAsyncUpdate();
                               }, enabled ? style : plain, {}, Icon::none, label);
        control->setTooltip(description + cs::divider + t.name);
        control->setToggleState(enabled, dontSendNotification);
    };
    toggle(cs::mute, cs::muteShort, false, muteActive);
    toggle(cs::solo, cs::soloShort, true, soloActive);
    if (focusedRecording())
        return;
    head.removeFromBottom(s::traceHeight);
    if (lost.isNotEmpty())
        text(limit(skin.font(s::caption), lost, head.getWidth()), head, s::caption, s::warning);
    else if (t.kind == "kytara") {
        auto name = t.amp.enabled ? t.amp.name + (t.amp.modified ? "*" : "") : cs::bypass;
        auto* badge = button(limit(skin.font(s::caption), name, head.getWidth() - 2 * s::grid),
                             head, [this, i] { openTrackSound(i); }, soundLink);
        badge->setTooltip(cs::advancedSound);
        badge->setEnabled(!performance || !performance->recording || i == view.selected);
        if (i == view.selected)
            soundBadge = badge;
    } else if (head.getHeight() >= skin.font(s::caption).getHeight())
        text(limit(skin.font(s::caption, true), caption, head.getWidth()), head, s::caption,
             s::muted, true);
}

void Studio::playInspector(Rect area) {
    const int gap = settings.advanced && area.getHeight() < 510 ? s::grid : s::inspectorGap;
    auto row = [&](int height = s::inspectorRow) {
        auto part = area.removeFromTop(height);
        area.removeFromTop(gap);
        return part;
    };
    if (!isPositiveAndBelow(view.selected, (int)song.tracks.size())) {
        text(cs::audioTracks, row(), s::workspaceTitle, s::chalk, false, true);
        return;
    }
    auto& t = song.tracks[view.selected];
    if (t.kind == "keys") {
        keyboardInspector(area);
        return;
    }
    const auto lost = missingPorts(t);
    const auto input = lost.isNotEmpty() ? lost : t.kind == "midi" ? cs::midiModule : t.inputs.joinIntoString(" + ");
    auto title = row();
    text(limit(skin.font(s::workspaceTitle, false, true), t.name, title.getWidth()), title,
         s::workspaceTitle, trackInk(view.selected), false, true);
    if (!t.inputs.isEmpty() && lost.isEmpty() && link.online)
        signalBounds = row(s::button);
    auto connection = row(t.kind == "kytara" ? s::inspectorRow : s::caption + s::grid);
    if (t.kind == "kytara" && lost.isEmpty() && !t.inputs.isEmpty())
        button(cs::monitorHelp, connection.removeFromRight(190), [this] {
            monitorHelpOpen = !monitorHelpOpen;
            triggerAsyncUpdate();
        });
    const bool missing = lost.isNotEmpty() || (t.kind == "midi" ? activeMidi.isEmpty()
                                                    : t.inputs.isEmpty() && t.kind != "podklad");
    text(limit(skin.font(s::caption, true), missing ? cs::inputUnavailable : input,
               connection.getWidth()), connection, s::caption, missing ? s::warning : s::muted, true);
    if (!monitorHelpOpen && (t.kind == "kytara" || t.kind == "jine")) {
        auto soundTitle = row(s::caption + s::grid);
        text(cs::capitals(cs::voicePanel), soundTitle, s::section, s::navigationInk, false, true);
        if (t.kind == "kytara" && !t.amp.enabled)
            text(cs::bypass, soundTitle, s::caption, s::muted, false, false, true);
        if (t.kind == "kytara") {
            for (int r = 0; r < 2; ++r) {
                auto presetsRow = row(s::button);
                const int width = (presetsRow.getWidth() - s::grid) / 2;
                for (int i = r * 2; i < r * 2 + 2; ++i) {
                    button(cs::preset + cs::divider + cs::presetNames[i], presetsRow.removeFromLeft(width), [this, i] {
                        song.tracks[view.selected].amp = {cs::presetNames[i], presets[i], true, false};
                        applyTrackSound(true);
                        triggerAsyncUpdate();
                    }, t.amp.enabled && t.amp.name == cs::presetNames[i] ? 1 : 0, {}, Icon::none,
                       cs::presetNames[i]);
                    presetsRow.removeFromLeft(s::grid);
                }
            }
            auto sound = [this, &t, &row](const String& name, std::uint8_t AmpParameters::* member) {
                fader(name, row(), 0, 100, t.amp.values.*member, cs::percentUnit, [this, member](int v) {
                    auto& amp = song.tracks[view.selected].amp;
                    amp.values.*member = static_cast<std::uint8_t>(v);
                    amp.modified = true;
                    applyTrackSound(false);
                });
            };
            if (t.amp.enabled) {
                sound(cs::drive, &AmpParameters::drive);
                if (settings.advanced && (performance || area.getHeight() >= 7 * (s::inspectorRow + gap) + s::caption + s::grid)) {
                    sound(cs::bass, &AmpParameters::bass);
                    sound(cs::middle, &AmpParameters::mid);
                    sound(cs::treble, &AmpParameters::treble);
                }
            }
        }
        button(t.kind == "kytara" ? cs::ampPage : cs::voicePanel, row(), [this] {
            openTrackSound(view.selected);
        }, plain, {}, Icon::none, cs::advancedSound);
    }
    if (!performance) {
        StringArray names;
        for (const auto& track : song.tracks)
            names.add(track.name);
        combo(cs::audioTracks, row(), names, view.selected, [this](int i) { selectProjectTrack(i); });
        button(cs::trackEdit, row(), [this] { editTrack(false); });
        auto monitors = cs::monitors;
        if (laptop || t.kind != "kytara")
            monitors.remove(2);
        combo(cs::listen, row(), monitors, std::min(projectMonitor, monitors.size() - 1), [this](int i) {
            projectMonitor = i;
            configureSongMonitor();
            triggerAsyncUpdate();
        });
        auto delay = row(s::caption + s::grid);
        const bool slow = projectMonitor && listeningDelaySamples() > .015 * link.current.rate;
        text(limit(skin.font(s::caption), latencyLabel(), delay.getWidth()), delay,
             s::caption, slow ? s::warning : s::muted);
        if (t.group.isNotEmpty())
            for (const auto& member : song.tracks) {
                if (member.group != t.group || member.kind != "midi")
                    continue;
                const bool toMidi = member.mute;
                button(toMidi ? cs::midiListen : cs::moduleListen, row(s::button),
                       [this, id = t.group, toMidi] {
                           for (int n = 0; n < (int)song.tracks.size(); ++n) {
                               auto& track = song.tracks[n];
                               if (track.group == id) {
                                   track.mute = (track.kind == "midi") != toMidi;
                                   if (!track.mute)
                                       view.selected = n;
                               }
                           }
                           defaultMonitor();
                           configureSongMonitor();
                           saveSong();
                           saveView();
                           triggerAsyncUpdate();
                       });
                break;
            }
    }
}
} // namespace rocker
