#include "Studio.h"
#include "Guide.h"
#include "Strings.h"

namespace rocker {
using namespace juce;
namespace s = style;
namespace {
const StringArray sounds{String(u8"Klavír"), String(u8"Elektrické piano"), String("Varhany"),
                         String(u8"Syntezátor"), String(u8"Smyčce"), String("Basa"), String("Pad")};
const String keysName(u8"Klávesy");
const String pianoName("Piano Roll");

const Clip* atTime(const Song& song, const String& track, Frame at) {
    auto contains = [&](const Clip& c) {
        return c.track == track && at >= c.position && at < c.position + c.length;
    };
    for (const auto& g : song.groups)
        if (g.track == track && g.from <= at && g.to > at &&
            isPositiveAndBelow(g.active - 1, int(g.attempts.size()))) {
            for (const auto& c : g.attempts[g.active - 1].clips)
                if (contains(c))
                    return &c;
            if (g.retakeFamily.isNotEmpty())
                return nullptr;
        }
    for (auto it = song.clips.rbegin(); it != song.clips.rend(); ++it)
        if (contains(*it))
            return &*it;
    return nullptr;
}
std::optional<PianoPart> readClip(const Song& song, const File& dir, const Clip& c) {
    for (const auto& asset : song.assets)
        if (asset.id == c.asset && asset.keyboard)
            if (auto part = readKeys(dir.getChildFile(asset.path), song.grid.rate))
                return part->slice(c.offset, c.length);
    return {};
}
String pitchName(int note) {
    return MidiMessage::getMidiNoteName(note, true, true, 4);
}
} // namespace

void Studio::addKeyboard() {
    if (performance)
        return;
    auto next = song;
    const auto name = draftTrack.trim().isNotEmpty() && draftTrack != cs::trackKinds[2]
                          ? draftTrack.trim() : keysName;
    const bool ready = std::none_of(next.tracks.begin(), next.tracks.end(),
                                    [](const auto& t) { return t.armed; });
    next.tracks.push_back({Uuid().toString(), name, "keys", {}, ready});
    if (applyTool(std::move(next), String(u8"Přidat klávesy"))) {
        defaultMonitor();
        view.mixing = view.editing = false;
        saveView();
        show(Page::project);
    }
}

bool Studio::setKeySound(KeySound patch) {
    if (performance || selectedTrack().isEmpty() || song.tracks[view.selected].kind != "keys")
        return false;
    Song next = song;
    next.tracks[view.selected].keys = patch;
    if (!applyTool(std::move(next), String(u8"Zvuk kláves")))
        return false;
    configureSongMonitor();
    return true;
}

void Studio::keyboardInspector(Rect area) {
    const auto& t = song.tracks[view.selected];
    auto row = [&] {
        auto r = area.removeFromTop(s::inspectorRow);
        area.removeFromTop(s::grid);
        return r;
    };
    auto title = row();
    text(limit(skin.font(s::workspaceTitle, false, true), t.name, title.getWidth()), title,
         s::workspaceTitle, s::guitar2, false, true);
    auto panic = [&] {
        button(String(u8"Umlčet tóny"), row(), [this] { link.audio.keys.panic = true; });
    };
    if (performance) {
        text(t.keys.module.isEmpty() ? sounds[t.keys.preset] : "VST3i", row(), s::body);
        panic();
        return;
    }
    StringArray ports{String(u8"Automaticky")};
    int current = 0;
    for (const auto& port : midiPorts) {
        ports.add(port.name);
        if (port.identifier == settings.keyboardDevice)
            current = ports.size() - 1;
    }
    if (settings.keyboardDevice.isNotEmpty() && !current) {
        ports.add(String(u8"Odpojeno"));
        current = ports.size() - 1;
    }
    combo(String(u8"MIDI vstup"), row(), ports, current, [this](int index) {
        if (index < 0 || index > midiPorts.size())
            return;
        settings.keyboardDevice = index ? midiPorts[index - 1].identifier : String{};
        refreshMidi();
        persist();
        triggerAsyncUpdate();
    });
    StringArray channels{String(u8"Všechny")};
    for (int i = 1; i <= 16; ++i)
        channels.add(String(i));
    combo(String(u8"Kanál"), row(), channels, t.midiChannel, [this](int i) {
        song.tracks[view.selected].midiChannel = jlimit(0, 16, i);
        configureSongMonitor();
        saveSong();
    });
    String portName;
    for (const auto& port : midiPorts)
        if (port.identifier == keyboardMidi)
            portName = port.name;
    auto state = row();
    if (keyboardMidi.isNotEmpty())
        dynamicText(Readout::keyPitch, {}, state.removeFromRight(50), s::body, true);
    const auto label = keyboardMidi.isEmpty() ? String(u8"Připoj klávesy nebo vlož noty myší.") : portName;
    text(limit(skin.font(s::caption), label, state.getWidth()), state, s::caption,
         keyboardMidi.isEmpty() ? s::warning : s::ready);
    auto presets = sounds;
    const bool plugin = t.keys.module.isNotEmpty();
    if (plugin)
        presets.add("VST3i " + t.keys.module.fromLastOccurrenceOf(File::getSeparatorString(), false, false));
    combo("Zvuk", row(), presets, plugin ? sounds.size() : t.keys.preset, [this](int i) {
        if (isPositiveAndBelow(i, sounds.size()))
            setKeySound(KeySound{i, {}, {}});
    });
    auto actions = row();
    button(plugin ? String(u8"Vybrat VST3i") : String(u8"Načíst VST3i"), actions.removeFromLeft(136),
           [this] { chooseKeyFile(KeyFile::instrument); });
    button(cs::listen, actions.withTrimmedLeft(s::grid), [this] {
        projectMonitor = projectMonitor ? 0 : 1;
        configureSongMonitor();
        triggerAsyncUpdate();
    }, projectMonitor ? pillOn : pillOff);
    if (plugin && !instrumentApproved(t.keys))
        text(String(u8"Vyber znovu důvěryhodný modul VST3i."), row(), s::caption, s::warning);
    else if (plugin && keyParameterTrack == t.id && !keyParameters.empty()) {
        StringArray labels;
        for (auto& p : keyParameters)
            labels.add(p.label.isEmpty() ? String(p.index + 1) : p.label);
        combo("Parametr", row(), labels, keyParameter, [this](int i) {
            if (isPositiveAndBelow(i, int(keyParameters.size()))) {
                keyParameter = i;
                parameterValue = roundToInt(keyParameters[i].value * 100);
                triggerAsyncUpdate();
            }
        });
        fader("Hodnota", row(), 0, 100, parameterValue, cs::percentUnit,
              [this](int v) { parameterValue = v; });
        button(String(u8"Použít nastavení VST3i"), row(), [this] {
            auto patch = song.tracks[view.selected].keys;
            auto module = makeInstrument(patch, song.grid.rate, false);
            if (!module || !module->store(patch, keyParameters[keyParameter].index, parameterValue / 100.f)
                || !setKeySound(patch))
                status(String(u8"Nastavení nástroje se nepodařilo uložit."));
            else
                keyParameters = module->parameters();
        });
    }
    panic();
    area.removeFromTop(s::grid);
    button(pianoName, row(), [this] { openRoll(keyClipAt(view.cursor)); }, primary);
    button(String(u8"Importovat MIDI"), row(), [this] { chooseKeyFile(KeyFile::load); });
    auto output = row();
    button(String(u8"Klip do MIDI"), output.removeFromLeft(126), [this] { chooseKeyFile(KeyFile::save); })
        ->setEnabled(keyClipAt(view.cursor).isNotEmpty());
    button(String(u8"Stopa do MIDI"), output.withTrimmedLeft(s::grid),
           [this] { chooseKeyFile(KeyFile::track); });
    button(cs::trackEdit, row(), [this] { editTrack(false); });
    if (area.getHeight() >= s::caption)
        text(String(u8"MIDI klip vybereš kliknutím na časovou osu."), row(), s::caption, s::muted);
}

String Studio::keyClipAt(Frame frame) const {
    auto* clip = atTime(song, selectedTrack(), frame);
    return clip ? clip->id : String{};
}
void Studio::chooseKeyFile(KeyFile kind) {
    const bool plugin = kind == KeyFile::instrument;
    const bool save = kind == KeyFile::save || kind == KeyFile::track;
    const String title = plugin ? String(u8"Vyber důvěryhodný nástroj VST3i")
                        : kind == KeyFile::track ? String(u8"Uložit MIDI stopu")
                        : save ? String(u8"Uložit MIDI klip") : String(u8"Importovat MIDI na ukazatel");
    fileChooser = std::make_unique<FileChooser>(title, File{}, plugin ? "*.vst3" : "*.mid;*.midi");
    const int flags = save ? FileBrowserComponent::saveMode | FileBrowserComponent::warnAboutOverwriting
                           : FileBrowserComponent::openMode;
    fileChooser->launchAsync(flags | FileBrowserComponent::canSelectFiles |
                              (plugin ? FileBrowserComponent::canSelectDirectories : 0),
        [self = Component::SafePointer<Studio>(this), kind, track = selectedTrack(), dir = projectDir,
         at = view.cursor](const FileChooser& chooser) {
            auto file = chooser.getResult();
            if (!self || file == File{} || self->performance || self->page != Page::project ||
                self->selectedTrack() != track || dir != self->projectDir || self->roll)
                return;
            auto& studio = *self;
            auto& song = studio.song;
            if (kind == KeyFile::instrument) {
                auto sound = song.tracks[studio.view.selected].keys;
                if (!approveInstrument(file, sound, song.grid.rate)) {
                    studio.status(String(u8"Nástroj musí přijímat MIDI a mít mono nebo stereo výstup."));
                    return;
                }
                auto module = makeInstrument(sound, song.grid.rate, false);
                if (module && studio.setKeySound(sound)) {
                    studio.keyParameters = module->parameters();
                    studio.keyParameterTrack = track;
                    studio.keyParameter = 0;
                    if (!studio.keyParameters.empty())
                        studio.parameterValue = roundToInt(studio.keyParameters.front().value * 100);
                }
            } else if (kind == KeyFile::load) {
                auto part = readKeys(file, song.grid.rate);
                if (part && !part->notes.empty() && part->length > 0)
                    studio.storePart(*part, at, {});
                else
                    studio.status(String(u8"Soubor MIDI nelze přečíst nebo neobsahuje noty."));
            } else {
                if (!file.hasFileExtension("mid;midi")) {
                    file = file.withFileExtension("mid");
                    if (file.exists()) {
                        studio.status(String(u8"Zvol jiný název souboru."));
                        return;
                    }
                }
                if (file.isAChildOf(dir)) {
                    studio.status(String(u8"Zvol soubor mimo složku skladby."));
                    return;
                }
                bool ok = false;
                if (kind == KeyFile::track)
                    ok = exportKeyboard(song, track, dir, file);
                else if (const auto* c = atTime(song, track, at)) {
                    auto part = readClip(song, dir, *c);
                    ok = part && saveKeys(file, song.grid.rate, part->length, part->events(), &song.grid);
                }
                studio.status(ok ? String(u8"MIDI soubor uložen.") :
                                   String(u8"Zkontroluj noty a cílový soubor."));
            }
        });
}

bool Studio::storePart(const PianoPart& part, Frame position, String id) {
    if (performance || selectedTrack().isEmpty() || song.tracks[view.selected].kind != "keys" ||
        part.length <= 0 || position < 0)
        return false;
    Song next = song;
    Asset asset{Uuid().toString(), {}, part.length, 2, true};
    asset.path = "Zvuk/" + asset.id + ".mid";
    const auto track = selectedTrack();
    if (id.isEmpty()) {
        for (const auto& c : next.clips)
            if (c.track == track && c.position < position + part.length && c.position + c.length > position) {
                status(String(u8"Na tomto místě už je klip. Posuň ukazatel na volné místo."));
                return false;
            }
        for (const auto& group : next.groups)
            if (group.track == track && group.from < position + part.length && group.to > position) {
                status(String(u8"Vyber místo mimo nahrané pokusy."));
                return false;
            }
        next.clips.push_back({Uuid().toString(), track, asset.id, position, 0, part.length});
        next.bars = std::max(next.bars, int(next.grid.beatAt(position + part.length - 1) / next.grid.beats + 1));
        next.commitClips();
    } else {
        bool updated = false;
        auto replace = [&](Clip& c) {
            if (c.track == track && c.id == id && c.position == position) {
                c.asset = asset.id;
                c.offset = 0;
                c.length = part.length;
                updated = true;
            }
        };
        for (auto& c : next.clips)
            replace(c);
        if (updated)
            next.commitClips();
        else {
            for (auto& group : next.groups) {
                if (group.track != track || !isPositiveAndBelow(group.active - 1, int(group.attempts.size())))
                    continue;
                for (auto& c : group.attempts[group.active - 1].clips)
                    replace(c);
                if (updated) {
                    auto change = group;
                    next.commitGroup(change);
                    break;
                }
            }
        }
        if (!updated)
            return false;
    }
    const auto file = projectDir.getChildFile(asset.path);
    if (!saveKeys(file, song.grid.rate, part.length, part.events())) {
        status(cs::songSaveError);
        return false;
    }
    next.assets.push_back(asset);
    if (!applyTool(std::move(next), pianoName)) {
        file.deleteFile();
        return false;
    }
    view.cursor = position;
    view.selectedClip.clear();
    saveView();
    return true;
}

void Studio::Roll::remember() {
    if (previous.size() >= 24)
        previous.pop_front();
    previous.push_back(part);
}
void Studio::requestClose(Handler quit) {
    if (!roll || !roll->changed()) {
        quit();
        return;
    }
    if (guide && guide->isVisible())
        guide->close();
    pendingClose = std::move(quit);
    triggerAsyncUpdate();
}
void Studio::finishClose() {
    stopAudition();
    roll.reset();
    if (auto quit = std::exchange(pendingClose, {}))
        quit();
}
void Studio::rollUndo() {
    if (!roll || roll->previous.empty())
        return;
    roll->part = std::move(roll->previous.back());
    roll->previous.pop_back();
    roll->selected = -1;
    stopAudition();
    triggerAsyncUpdate();
}
void Studio::rollDelete() {
    if (!roll || !isPositiveAndBelow(roll->selected, int(roll->part.notes.size())))
        return;
    roll->remember();
    roll->part.notes.erase(roll->part.notes.begin() + roll->selected);
    roll->selected = -1;
    stopAudition();
    triggerAsyncUpdate();
}
void Studio::openRoll(String id) {
    if (performance || selectedTrack().isEmpty() || song.tracks[view.selected].kind != "keys")
        return;
    Roll next;
    next.clip = id;
    next.origin = view.cursor;
    next.part.length = song.barFrame(4);
    if (id.isNotEmpty()) {
        auto* clip = atTime(song, selectedTrack(), view.cursor);
        if (!clip || clip->id != id)
            return;
        auto part = readClip(song, projectDir, *clip);
        if (!part) {
            status(cs::partialProject);
            return;
        }
        next.origin = clip->position;
        next.part = std::move(*part);
        if (!next.part.notes.empty()) {
            next.low = jlimit(0, 104, next.part.notes.front().pitch - 8);
            next.selected = 0;
        }
        next.pageStart = (view.cursor - next.origin) / song.barFrame(4) * song.barFrame(4);
    } else {
        for (auto& c : song.clips)
            if (c.track == selectedTrack() && c.position > next.origin)
                next.part.length = std::min(next.part.length, c.position - next.origin);
    }
    message.clear();
    next.saved = next.part;
    pendingClose = {};
    roll = std::move(next);
    drag = Drag::none;
    dragged = false;
    triggerAsyncUpdate();
}
Frame Studio::rollUnit() const {
    return std::max<Frame>(1, song.grid.beat(1) * song.grid.unit / roll->division);
}
Frame Studio::rollSpan() const {
    return std::min(roll->part.length - roll->pageStart, song.barFrame(4));
}
Studio::Rect Studio::noteBounds(const KeyNote& n) const {
    const auto& r = *roll;
    const auto x = [&](Frame f) {
        return r.grid.getX() + roundToInt(double(jlimit<Frame>(0, rollSpan(), f - r.pageStart)) *
                                          r.grid.getWidth() / rollSpan());
    };
    if (n.end <= r.pageStart || n.start >= r.pageStart + rollSpan() ||
        n.pitch < r.low || n.pitch >= r.low + 24)
        return {};
    const int height = r.grid.getHeight() / 24;
    return {x(n.start), r.grid.getBottom() - (1 + n.pitch - r.low) * height + 1,
            std::max(3, x(n.end) - x(n.start) - 1), height - 2};
}
void Studio::rollPage(Rect area) {
    auto& r = *roll;
    const auto& track = song.tracks[view.selected];
    area.reduce(s::inset, s::gap);
    auto top = area.removeFromTop(s::recordButton);
    auto cell = [&](Rect& line, int width) {
        auto bounds = line.removeFromLeft(width).withSizeKeepingCentre(width, s::button);
        line.removeFromLeft(s::gap);
        return bounds;
    };
    text(pianoName, cell(top, 152), s::heading, s::chalk, false, true);
    button(String(u8"Nápověda"), cell(top, s::helpWidth), [this] { openGuide(); }, plain, "F1", Icon::help);
    auto title = cell(top, 230);
    text(limit(skin.font(s::body), track.name + cs::divider +
               String(int(r.part.notes.size())) + " not", title.getWidth()), title, s::body, s::guitar2);
    button(listening ? cs::stopSong : String(u8"Poslechnout"), cell(top, 164), [this] {
        if (listening) {
            stopAudition();
            triggerAsyncUpdate();
            return;
        }
        auto player = makeInstrument(song.tracks[view.selected].keys, song.grid.rate, true);
        if (!player || !link.online || link.current.rate != song.grid.rate) {
            status(String(u8"Ověř nástroj a vzorkovací frekvenci zvukovky."));
            return;
        }
        const int length = int(rollSpan());
        const auto events = roll->part.slice(roll->pageStart, length).events();
        auto preview = std::make_unique<Audition>();
        const int delay = player->latency();
        preview->a.setSize(2, length + delay);
        size_t next = 0;
        for (int i = 0; i < length + delay; i += 512) {
            const int n = std::min(512, length + delay - i);
            const auto first = next;
            while (next < events.size() && events[next].frame < i + n)
                ++next;
            float* output[]{preview->a.getWritePointer(0, i), preview->a.getWritePointer(1, i)};
            player->render(output, 2, n, i, std::span<const Hit>(events).subspan(first, next - first));
        }
        if (delay) {
            for (int c = 0; c < 2; ++c)
                std::memmove(preview->a.getWritePointer(c), preview->a.getReadPointer(c, delay),
                             sizeof(float) * length);
            preview->a.setSize(2, length, true);
        }
        listening = std::move(preview);
        link.audio.audition(listening.get());
        triggerAsyncUpdate();
    });
    button(cs::undo, cell(top, 106), [this] { rollUndo(); })->setEnabled(!r.previous.empty());
    button(String(u8"Zahodit změny"), cell(top, 174), [this] {
        stopAudition();
        roll.reset();
        status({});
    });
    button(String(u8"Uložit klip"), cell(top, 167), [this] {
        stopAudition();
        if (storePart(roll->part, roll->origin, roll->clip))
            roll.reset();
        triggerAsyncUpdate();
    }, primary)->setEnabled(!r.part.notes.empty() || r.clip.isNotEmpty());
    area.removeFromTop(s::inset);
    auto bar = area.removeFromTop(s::button);
    combo(String(u8"Mřížka"), cell(bar, 198), {"1/4", "1/8", "1/16", "1/32"},
          r.division == 4 ? 0 : r.division == 8 ? 1 : r.division == 16 ? 2 : 3, [this](int i) {
        roll->division = 4 << jlimit(0, 3, i);
        repaint();
    });
    button(String(u8"Zarovnat noty"), cell(bar, 161), [this] {
        stopAudition();
        roll->remember();
        roll->part.quantize(rollUnit());
        triggerAsyncUpdate();
    });
    for (int shift : {-1, 1})
        button(shift < 0 ? String(u8"− půltón") : String(u8"+ půltón"), cell(bar, 109), [this, shift] {
            stopAudition();
            roll->remember();
            roll->part.transpose(shift);
            triggerAsyncUpdate();
        });
    for (int delta : {-12, 12})
        button(delta < 0 ? String(u8"Nižší oktáva") : String(u8"Vyšší oktáva"),
               cell(bar, 142), [this, delta] {
            roll->low = jlimit(0, 104, roll->low + delta);
            triggerAsyncUpdate();
        })->setEnabled(delta < 0 ? r.low > 0 : r.low < 104);
    for (int d : {-1, 1})
        button(d < 0 ? String(u8"Předchozí") : String(u8"Další"), cell(bar, 125), [this, d] {
            stopAudition();
            roll->pageStart += d * song.barFrame(4);
            triggerAsyncUpdate();
        })->setEnabled(d < 0 ? r.pageStart > 0 : r.pageStart + rollSpan() < r.part.length);

    auto bottom = area.removeFromBottom(s::footer);
    auto controlsRow = bottom.removeFromTop(s::button);
    if (pendingClose) {
        button(cs::rollSaveClose, cell(controlsRow, s::nameWidth), [this] {
            stopAudition();
            if (storePart(roll->part, roll->origin, roll->clip))
                finishClose();
            else
                pendingClose = {};
            triggerAsyncUpdate();
        }, primary);
        button(cs::rollDiscardClose, cell(controlsRow, s::nameWidth), [this] { finishClose(); });
        button(cs::rollStay, cell(controlsRow, s::nameWidth), [this] {
            pendingClose = {};
            triggerAsyncUpdate();
        });
        text(cs::rollUnsaved, controlsRow, s::body, s::warning);
    } else if (isPositiveAndBelow(r.selected, int(r.part.notes.size()))) {
        auto& note = r.part.notes[r.selected];
        text(pitchName(note.pitch), cell(controlsRow, 76), s::workspaceTitle, s::guitar2, true, true);
        fader(String(u8"Síla úhozu"), cell(controlsRow, 370), 1, 127, note.velocity, {}, [this](int v) {
            if (!roll || !isPositiveAndBelow(roll->selected, int(roll->part.notes.size())))
                return;
            stopAudition();
            roll->remember();
            roll->part.notes[roll->selected].velocity = v;
            repaint();
        });
        button(String(u8"Smazat notu"), cell(controlsRow, 160), [this] { rollDelete(); });
    }
    const String help = String(u8"Klikni pro vložení. Přetažením notu přesuň, za pravý okraj změň délku. Alt vypne přichycení k mřížce.");
    auto hint = message.isEmpty() ? help : message;
    text(limit(skin.font(s::body), hint, bottom.getWidth()), bottom, s::body,
         message.isEmpty() ? s::muted : s::warning);
    area.removeFromTop(s::button + s::gap);
    area.removeFromLeft(s::header);
    area.removeFromBottom(s::gap);
    r.grid = area.withHeight(area.getHeight() / 24 * 24);
}

void Studio::paintRoll(Graphics& g) {
    auto& r = *roll;
    auto bounds = r.grid;
    if (bounds.isEmpty())
        return;
    const int h = bounds.getHeight() / 24;
    g.setFont(skin.font(s::caption, true));
    for (int i = 0; i < 24; ++i) {
        const int pitch = r.low + i, y = bounds.getBottom() - h * (i + 1);
        const bool black = MidiMessage::isMidiNoteBlack(pitch);
        auto key = Rect(bounds.getX() - s::header, y, s::header - s::grid, h - 1);
        g.setColour(skin.colour(black ? s::background : s::panel));
        g.fillRect(bounds.withY(y).withHeight(h - 1));
        // A piano keeps its black and white keys in both appearances.
        g.setColour(black ? s::pianoBlack.get(skin.isDark()) : s::pianoWhite.get(skin.isDark()));
        g.fillRect(key);
        g.setColour(black ? s::pianoWhite.get(skin.isDark()) : s::pianoBlack.get(skin.isDark()));
        g.drawText(pitchName(pitch), key, Justification::centred);
        g.setColour(skin.colour(pitch % 12 == 0 ? s::line : s::beatGrid));
        g.drawHorizontalLine(y + h - 1, float(bounds.getX()), float(bounds.getRight()));
    }
    auto x = [&](Frame f) { return bounds.getX() + roundToInt(double(f) * bounds.getWidth() / rollSpan()); };
    g.setColour(skin.colour(s::beatGrid));
    for (Frame f = 0; f < rollSpan(); f += rollUnit())
        g.drawVerticalLine(x(f), float(bounds.getY()), float(bounds.getBottom()));
    for (int i = 0; song.grid.beat(i) < rollSpan(); ++i) {
        const auto at = x(song.grid.beat(i));
        const bool bar = (i % song.grid.beats == 0);
        g.setColour(skin.colour(bar ? s::muted : s::line));
        g.drawVerticalLine(at, float(bounds.getY() - (bar ? 12 : 4)), float(bounds.getBottom()));
        if (bar) {
            const Frame first = song.grid.beatAt(r.origin + r.pageStart) / song.grid.beats;
            g.drawText(String(first + i / song.grid.beats + 1), at + 3, bounds.getY() - 24, 50, 20,
                       Justification::centredLeft);
        }
    }
    for (size_t i = 0; i < r.part.notes.size(); ++i) {
        const auto& n = r.part.notes[i];
        const auto rect = noteBounds(n);
        if (rect.isEmpty())
            continue;
        g.setColour(skin.colour(int(i) == r.selected ? s::accent : s::guitar2)
                        .withAlpha(.45f + n.velocity * .55f / 127.f));
        g.fillRoundedRectangle(rect.toFloat(), 3.f);
        if (rect.getWidth() > 38) {
            g.setColour(skin.colour(int(i) == r.selected ? s::onAccent : s::background));
            g.drawText(pitchName(n.pitch), rect.reduced(4, 0), Justification::centredLeft);
            g.fillRect(rect.withLeft(rect.getRight() - 5).reduced(1, 3));
        }
    }
}
void Studio::rollDown(const MouseEvent& e) {
    auto& r = *roll;
    if (!r.grid.contains(e.getPosition()))
        return;
    stopAudition();
    r.down = e.getPosition();
    r.selected = -1;
    for (int i = int(r.part.notes.size()) - 1; i >= 0; --i) {
        auto bounds = noteBounds(r.part.notes[i]);
        if (bounds.contains(r.down)) {
            r.selected = i;
            r.original = r.part.notes[i];
            r.resizing = e.x >= bounds.getRight() - std::min(8, bounds.getWidth() / 2);
            if (e.mods.isPopupMenu())
                rollDelete();
            triggerAsyncUpdate();
            return;
        }
    }
    if (e.mods.isPopupMenu())
        return;
    r.remember();
    const auto unit = rollUnit();
    auto at = Frame(double(e.x - r.grid.getX()) * rollSpan() / r.grid.getWidth());
    at = r.pageStart + (e.mods.isAltDown() ? at : at / unit * unit);
    r.original = {at, std::min(r.part.length, at + unit),
                  r.low + 23 - (e.y - r.grid.getY()) / (r.grid.getHeight() / 24), 96,
                  std::max(1, song.tracks[view.selected].midiChannel)};
    r.selected = int(r.part.notes.size());
    r.part.notes.push_back(r.original);
    r.resizing = true;
    triggerAsyncUpdate();
}
void Studio::rollDrag(const MouseEvent& e) {
    auto& r = *roll;
    if (!isPositiveAndBelow(r.selected, int(r.part.notes.size())) || !r.grid.contains(r.down))
        return;
    auto& n = r.part.notes[r.selected];
    if (n == r.original)
        r.remember();
    auto change = Frame(std::llround(double(e.x - r.down.x) * rollSpan() / r.grid.getWidth()));
    if (!e.mods.isAltDown())
        change = std::llround(double(change) / rollUnit()) * rollUnit();
    if (r.resizing)
        n.end = jlimit(n.start + 1, r.part.length, r.original.end + change);
    else {
        const auto duration = r.original.end - r.original.start;
        n.start = jlimit<Frame>(0, r.part.length - duration, r.original.start + change);
        n.end = n.start + duration;
        n.pitch = jlimit(0, 127, r.original.pitch - roundToInt(24.f * (e.y - r.down.y) / r.grid.getHeight()));
    }
    triggerAsyncUpdate();
}
} // namespace rocker
