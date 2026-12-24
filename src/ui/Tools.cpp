#include "Studio.h"
#include "Strings.h"

namespace rocker {
using namespace juce;
namespace s = style;
namespace {
using Rect = Rectangle<int>;
Rect row(Rect& area) {
    auto line = area.removeFromTop(s::button);
    area.removeFromTop(10);
    return line;
}
Rect half(Rect& area) {
    auto part = area.removeFromLeft((area.getWidth() - s::gap) / 2);
    area.removeFromLeft(s::gap);
    return part;
}
GuitarSound tone(int index, const Settings& settings) {
    if (index >= int(presets.size())) {
        auto custom = settings.guitarPresets.at(index - presets.size());
        custom.enabled = true;
        return custom;
    }
    return {cs::presetNames[index], presets[index], true};
}
Array<File> archives(const File& dir) {
    auto files = dir.getChildFile("Verze").findChildFiles(File::findFiles, false, "*.json");
    files.sort();
    return files;
}
bool ready(auto& future) {
    return future.valid() && future.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}
} // namespace

void Studio::stopAudition() {
    acceptRender = false;
    link.audio.audition(nullptr);
    listening.reset();
}
void Studio::backup(bool automatic) {
    if (backingUp.valid() || projectDir == File{} || settings.backupFolder.isEmpty())
        return;
    auto folder = File(settings.backupFolder);
    nextBackup = Time::getMillisecondCounterHiRes() + settings.backupMinutes * 60000.;
    if (!folder.isDirectory() || folder == projectDir || folder.isAChildOf(projectDir)) {
        backupState = String(u8"Záložní složka není dostupná nebo leží ve skladbě.");
        status(backupState);
        return;
    }
    backingUp = std::async(std::launch::async, [dir = projectDir, folder, automatic] {
        return backupSong(dir, folder, automatic);
    });
    backupState = String(u8"Ukládám zálohu…");
    if (page == Page::tools)
        triggerAsyncUpdate();
}
void Studio::toolTick() {
    if (ready(backingUp)) {
        auto result = BackupResult::failed;
        try {
            result = backingUp.get();
        } catch (const std::exception&) {
        }
        const bool ok = result != BackupResult::failed;
        backupState = result == BackupResult::unchanged ? cs::backupSame
                      : ok ? String(u8"Záloha hotová • ") + Time::getCurrentTime().formatted("%H:%M")
                           : String(u8"Záloha se nezdařila. Zkontroluj disk a zkus to znovu.");
        if (!ok)
            status(backupState);
        else if (page == Page::tools)
            triggerAsyncUpdate();
    }
    if (settings.backupMinutes && settings.backupFolder.isNotEmpty() && projectDir != File{} &&
        (page == Page::project || page == Page::tools) && !performance && !busy() &&
        !delivery.valid() && !importing.valid() && !backingUp.valid() && !rendering.valid()) {
        auto now = Time::getMillisecondCounterHiRes();
        if (!nextBackup)
            nextBackup = now + settings.backupMinutes * 60000.;
        if (now >= nextBackup)
            backup(true);
    }
    if (!ready(rendering))
        return;
    std::unique_ptr<Audition> result;
    try {
        result = rendering.get();
    } catch (const std::exception&) {
    }
    if (!acceptRender || page != Page::tools) {
        if (page == Page::tools)
            triggerAsyncUpdate();
        return;
    }
    acceptRender = false;
    if (!result)
        status(String(u8"Chybí signál nebo se zvuk nepodařilo zpracovat. Zkontroluj výběr a soubory."));
    else if (renderedName.isNotEmpty())
        addRender(result->a);
    else {
        listening = std::move(result);
        link.audio.audition(listening.get());
        status(listening->b.getNumSamples() ? String(u8"Poslech A/B • hlasitost vyrovnána podle RMS")
                                            : String(u8"Trénink • 60 → 70 → 80 → 90 → 100 %"));
    }
}
void Studio::chooseToolFile(int kind) {
    const bool folder = kind == 0;
    fileChooser = std::make_unique<FileChooser>(folder      ? String(u8"Složka pro zálohy")
                                                : kind == 1 ? "Impuls reproboxu"
                                                            : String(u8"Důvěryhodný efekt VST3"),
                                                File{},
                                                folder      ? "*"
                                                : kind == 1 ? "*.wav"
                                                            : "*.vst3");
    int flags = FileBrowserComponent::openMode;
    fileChooser->launchAsync(flags | (kind != 1 ? FileBrowserComponent::canSelectDirectories : 0) |
                                 (!folder ? FileBrowserComponent::canSelectFiles : 0),
                             [self = Component::SafePointer<Studio>(this), kind](const FileChooser& chooser) {
                                 auto path = chooser.getResult();
                                 if (!self || path == File{})
                                     return;
                                 if (kind == 0) {
                                     if (path == self->projectDir || path.isAChildOf(self->projectDir)) {
                                         self->status(
                                             String(u8"Zvol složku mimo projekt, ideálně na jiném disku."));
                                         return;
                                     }
                                     self->settings.backupFolder = path.getFullPathName();
                                     self->nextBackup = 0;
                                     self->backupState.clear();
                                     self->persist();
                                 } else if (kind == 1)
                                     self->tools.cabinet = path;
                                 else if (path.hasFileExtension("vst3"))
                                     self->tools.effect = path;
                                 self->triggerAsyncUpdate();
                             });
}
void Studio::loadCue(int bar) {
    tools.bar = String(bar + 1);
    auto it = song.cues.find(bar);
    auto cue = it == song.cues.end() ? Cue{} : it->second;
    tools.chord = cue.chord;
    tools.lyric = cue.lyric;
}
bool Studio::applyTool(Song next, String action) {
    auto audio = library;
    if (!loadAudio(audio, next)) {
        status(cs::partialProject);
        return false;
    }
    if (!writeSong(next, action))
        return false;
    stopAudition();
    savedTake.reset();
    if (next.tracks.size() > song.tracks.size()) {
        view.selected = int(next.tracks.size()) - 1;
        view.selectedClip.clear();
        tools.group = tools.midiClip = tools.hit = 0;
        tools.joins.clear();
    }
    song = std::move(next);
    library = std::move(audio);
    status(saveView() ? action : cs::songSaveError);
    return true;
}
void Studio::addRender(const Buffer& buffer) {
    Asset asset{Uuid().toString(), {}, buffer.getNumSamples(), 2};
    asset.path = "Zvuk/" + asset.id + ".wav";
    auto file = projectDir.getChildFile(asset.path);
    auto writer = waveWriter(file, song.grid.rate, 2);
    bool ok =
        writer && writer->writeFromAudioSampleBuffer(buffer, 0, buffer.getNumSamples()) && writer->flush();
    writer.reset();
    auto next = song;
    Track track{Uuid().toString(), renderedName, "podklad"};
    next.tracks.push_back(track);
    next.assets.push_back(asset);
    appendLayer(next, {Uuid().toString(), track.id, asset.id, renderedAt, 0, asset.length});
    next.commitClips();
    if (!ok || !applyTool(std::move(next), String(u8"Přidána stopa • ") + renderedName)) {
        file.deleteFile();
        status(cs::songSaveError);
    }
}
void Studio::renderTool(Render mode) {
    if (rendering.valid())
        return;
    stopAudition();
    RenderPlan plan{mode, selection().valid() ? selection() : Span{0, song.end()}};
    plan.track = view.selected;
    plan.group = tools.group;
    plan.first = tools.first;
    plan.second = tools.second;
    plan.cut = tools.cut;
    plan.joins = tools.joins;
    plan.a = tone(tools.ampA, settings);
    plan.b = tone(tools.ampB, settings);
    plan.sag = tools.sag / 100.f;
    plan.bias = tools.bias / 200.f;
    plan.wet = tools.wet / 100.f;
    plan.cabinet = tools.cabinet;
    renderedName.clear();
    auto audio = library;
    if (mode == Render::comp) {
        const auto& group = song.groups.at(plan.group);
        plan.range = {group.from, group.to};
        renderedName = String(u8"Výběr pokusů");
    } else if (mode == Render::mixes) {
        auto files = archives(projectDir);
        bool bad = false;
        if (isPositiveAndBelow(tools.mixVersion, files.size()))
            plan.alternate = Song::parse(JSON::parse(files[files.size() - 1 - tools.mixVersion]), bad);
        if (!plan.alternate || bad || !audio.load(*plan.alternate, projectDir)) {
            status(cs::partialProject);
            return;
        }
    } else if (mode == Render::bass)
        renderedName = String(u8"Virtuální basa");
    else if (mode == Render::reamp)
        renderedName = String(u8"Aparát • ") + plan.a.name;
    else if (mode == Render::effect)
        renderedName = tools.effect.getFileNameWithoutExtension();
    if (!plan.range.valid() || plan.range.length() > renderLimit(mode) ||
        plan.range.length() < song.grid.rate / 10) {
        status(String(u8"Ve Střihu vyber úsek od 0,1 do ") + String(renderLimit(mode) / song.grid.rate) +
               " sekund.");
        return;
    }
    if (renderedName.isEmpty() &&
        (!link.online || link.caps.outputChannels < 1 || link.current.rate != song.grid.rate)) {
        status(String(u8"Pro poslech připoj výstup na ") + String(song.grid.rate) + " Hz.");
        return;
    }
    if (mode == Render::effect) {
        plan.effect = loadEffect(tools.effect, song.grid.rate);
        if (!plan.effect) {
            status(String(u8"Nelze načíst stereo efekt VST3."));
            return;
        }
    }
    renderedAt = plan.range.from;
    acceptRender = true;
    rendering = std::async(std::launch::async, [source = song, audio = std::move(audio), plan] {
        return renderAudio(source, audio, plan);
    });
    status(String(u8"Připravuji zvuk…"));
}

void Studio::toolsPage(Rect area) {
    workspaceHeading = area.removeFromTop(s::workspaceHeader);
    auto header = workspaceHeading.reduced(s::inset, 0);
    text(String(u8"Nástroje"), header.removeFromLeft(s::nameWidth), s::workspaceTitle, s::chalk, false, true);
    deviceStatus(header);
    area.reduce(s::safeGutter, s::inset);
    area = area.withSizeKeepingCentre(std::min(area.getWidth(), s::maxWidth), area.getHeight());
    const bool project = projectDir != File{} && song.title.isNotEmpty();
    const StringArray tabs{String(u8"Příprava"),      "Pokusy",
                           String(u8"Bicí a MIDI"),   "Zvuk",
                           String(u8"Trénink a mix"), String(u8"Text a značky")};
    auto nav = row(area);
    const int width = (nav.getWidth() + s::gap) / tabs.size();
    for (int i = 0; i < tabs.size(); ++i)
        button(
            tabs[i], nav.removeFromLeft(width).withWidth(width - s::gap),
            [this, i] {
                stopAudition();
                learnMarker = false;
                tools.tab = i;
                status({});
            },
            tools.tab == i ? selected : plain)
            ->setEnabled((!i || project) && !rendering.valid());
    auto line = row(area);
    auto left = half(line);
    if (project && !song.tracks.empty()) {
        StringArray tracks;
        for (auto& track : song.tracks)
            tracks.add(track.name);
        combo("Stopa", left, tracks, view.selected, [this](int i) {
            stopAudition();
            view.selected = i;
            view.selectedClip.clear();
            tools.midiClip = tools.group = tools.hit = 0;
            tools.joins.clear();
            saveView();
            status({});
        });
        text(selection().valid()
                 ? String(u8"Výběr ze Střihu • ") + String(selection().length() / double(song.grid.rate), 2) +
                       " s"
                 : String(u8"Celá skladba • ") + String(song.end() / double(song.grid.rate), 2) + " s",
             line, s::body, s::muted, true, false, true);
    } else
        text(String(u8"Pro práci se stopami otevři skladbu."), left);
    auto bottom = area.removeFromBottom(52);
    auto transport = bottom.removeFromRight(372).withSizeKeepingCentre(372, s::button);
    text(limit(skin.font(s::body), message, bottom.getWidth() - s::gap), bottom, s::body, s::warning);
    if (listening) {
        if (listening->b.getNumSamples())
            for (int i = 0; i < 2; ++i)
                button(
                    i ? "B" : "A", transport.removeFromLeft(100).withWidth(92),
                    [this, i] {
                        if (listening)
                            listening->useB = bool(i);
                        triggerAsyncUpdate();
                    },
                    int(listening->useB.load()) == i ? selected : plain);
        button("Zastavit poslech", transport, [this] {
            stopAudition();
            status({});
        });
    }
    if (rendering.valid()) {
        text(String(u8"Zpracovávám zvuk…"), row(area), s::heading);
        button(String(u8"Zrušit výsledek"), row(area).withWidth(s::nameWidth), [this] {
            acceptRender = false;
            status(String(u8"Výsledek se zahodí."));
        });
        return;
    }
    auto a = half(area), b = area;
    panels.push_back(a);
    panels.push_back(b);
    a.reduce(s::inset, s::inset);
    b.reduce(s::inset, s::inset);
    auto title = [this](Rect& r, String value) { text(value, row(r), s::heading, s::chalk, false, true); };
    auto hint = [this](Rect& r, String value) {
        text(limit(skin.font(s::body), value, r.getWidth()), row(r), s::body, s::muted);
    };
    auto slider = [this](Rect& r, String label, int& value, int lo = 0, int hi = 100) {
        fader(label, row(r), lo, hi, value, hi == 100 ? "%" : "", [&value](int i) { value = i; });
    };
    auto choice = [this](Rect& r, String label, const StringArray& names, int& value) {
        combo(label, row(r), names, value, [&value](int i) { value = i; });
    };
    StringArray ampNames = cs::presetNames;
    for (auto& preset : settings.guitarPresets)
        ampNames.add(preset.name);
    tools.ampA = std::clamp(tools.ampA, 0, ampNames.size() - 1);
    tools.ampB = std::clamp(tools.ampB, 0, ampNames.size() - 1);
    if (!project || tools.tab == 0) {
        title(a, String(u8"Kontrola před nahráváním"));
        hint(a, link.online ? String(u8"Zvuková karta • ") + String(link.current.rate) + " Hz"
                            : String(u8"Zařízení odpojeno"));
        auto port = link.audio.ideaPort.load();
        if (project && selectedTrack().isNotEmpty())
            port = link.caps.inputs.indexOf(song.tracks[view.selected].inputs[0]);
        bool midi = project && selectedTrack().isNotEmpty() && song.tracks[view.selected].isMidi();
        if (midi)
            hint(a, midiPort(song.tracks[view.selected]).isEmpty() ? String(u8"MIDI vstup chybí")
                 : String(u8"MIDI • ") + midiPort(song.tracks[view.selected]));
        else {
            hint(a, port < 0 || !link.online ? String(u8"Chybí přiřazený vstup")
                                             : String(u8"Vstup • ") + link.caps.inputs[port]);
            auto level = link.audio.read(port);
            hint(a, level.clipped        ? String(u8"Přebuzení • sniž vstupní úroveň")
                    : level.held < .001f ? String(u8"Bez signálu • zahraj a obnov kontrolu")
                                         : String(u8"Špička • ") + String(decibels(level.held), 1) + " dBFS");
        }
        auto dir = project ? projectDir : libraryRoot;
        auto free = dir.getBytesFreeOnVolume();
        hint(a, (free < 1024LL * 1024 * 1024 ? String(u8"Málo místa • ") : String(u8"Volno • ")) +
                    File::descriptionOfSizeInBytes(free));
        hint(a, String(u8"Odposlech ve skladbě • ") + cs::monitors[projectMonitor]);
        if (project) {
            StringArray missing;
            int armed = 0;
            for (const auto& track : song.tracks)
                if (track.armed) {
                    ++armed;
                    if (track.isMidi() ? midiPort(track).isEmpty()
                                             : track.inputs.isEmpty() || missingPorts(track).isNotEmpty())
                        missing.add(track.name);
                }
            hint(a, missing.isEmpty() ? String(u8"Počet stop pro záznam • ") + String(armed)
                                      : String(u8"Chybí vstup • ") + missing.joinIntoString(", "));
        }
        if (project && link.online && song.grid.rate != link.current.rate)
            hint(a, String(u8"Pozor, skladba má jinou vzorkovací frekvenci."));
        auto checks = row(a);
        button("Obnovit kontrolu", half(checks), [this] { triggerAsyncUpdate(); });
        button(String(u8"Smazat špičku"), checks, [this, port] {
            if (port >= 0)
                link.audio.clearClip(port);
            triggerAsyncUpdate();
        });
        button(String(u8"Čekat na hraní v Nápadech"), row(a), [this] { show(Page::ideas); });
        title(b, String(u8"Automatické zálohy"));
        hint(b, String(u8"Zvol složku na jiném disku. Každá záloha má vlastní soubor."));
        button(String(u8"Vybrat složku"), row(b), [this] { chooseToolFile(0); });
        hint(b, settings.backupFolder.isEmpty() ? String(u8"Složka není nastavená") : settings.backupFolder);
        const StringArray times{"Vypnuto", "5 minut", "15 minut", "30 minut", "60 minut"};
        const std::array<int, 5> minutes{0, 5, 15, 30, 60};
        combo("Interval", row(b), times,
              int(std::find(minutes.begin(), minutes.end(), settings.backupMinutes) - minutes.begin()),
              [this, minutes](int i) {
                  settings.backupMinutes = minutes[i];
                  nextBackup = 0;
                  persist();
              });
        button(
            String(u8"Zálohovat teď"), row(b), [this] { backup(); }, primary)
            ->setEnabled(project && !backingUp.valid() && settings.backupFolder.isNotEmpty());
        hint(b, backupState);
        hint(b, cs::backupsKept);
        hint(b, String(u8"Při nahrávání se záloha odloží do zastavení."));
        return;
    }
    if (tools.tab == 1) {
        title(a, String(u8"Dva různé pokusy"));
        StringArray groups;
        std::vector<int> indices;
        for (int i = 0; i < int(song.groups.size()); ++i) {
            const auto& group = song.groups[i];
            if (group.track == selectedTrack()) {
                indices.push_back(i);
                groups.add("Takt " + String(song.grid.beatAt(group.from) / song.grid.beats + 1) +
                           String(u8" • ") + String(group.from / double(song.grid.rate), 2) + " s");
            }
        }
        if (indices.empty()) {
            hint(a, String(u8"Na vybrané stopě nahraj více pokusů ve smyčce."));
            return;
        }
        auto it = std::find(indices.begin(), indices.end(), tools.group);
        if (it == indices.end())
            it = indices.begin();
        tools.group = *it;
        combo(String(u8"Úsek"), row(a), groups, int(it - indices.begin()), [this, indices](int i) {
            tools.group = indices[i];
            tools.joins.clear();
            tools.first = 0;
            tools.second = 1;
            triggerAsyncUpdate();
        });
        const auto& group = song.groups[tools.group];
        StringArray takes;
        std::vector<int> available;
        for (int i = 0; i < int(group.attempts.size()); ++i)
            if (!group.attempts[i].discarded && !group.attempts[i].clips.empty()) {
                takes.add("Pokus " + String(i + 1));
                available.push_back(i);
            }
        if (available.size() < 2) {
            hint(a, String(u8"V úseku potřebuješ aspoň dva zachované pokusy."));
            return;
        }
        auto chooseTake = [&](String label, int& value, int fallback) {
            auto pos = std::find(available.begin(), available.end(), value);
            if (pos == available.end())
                pos = available.begin() + fallback;
            value = *pos;
            combo(label, row(a), takes, int(pos - available.begin()), [this, &value, available](int i) {
                value = available[i];
                triggerAsyncUpdate();
            });
        };
        chooseTake(String(u8"Začátek / levá"), tools.first, 0);
        chooseTake(String(u8"Konec / pravá"), tools.second, 1);
        fader(String(u8"Místo střihu"), row(a), 1, 99, tools.cut, "%",
              [this](int value) { tools.cut = value; });
        auto edits = row(a);
        button(String(u8"Přidat střih"), half(edits), [this] {
            tools.joins[tools.cut] = tools.second;
            triggerAsyncUpdate();
        })->setEnabled(tools.joins.size() < 12);
        button(String(u8"Vymazat střihy"), edits, [this] {
            tools.joins.clear();
            triggerAsyncUpdate();
        })->setEnabled(!tools.joins.empty());
        StringArray sequence;
        for (auto [position, take] : tools.joins)
            sequence.add(String(position) + String(u8"% → ") + String(take + 1));
        hint(a, sequence.isEmpty() ? String(u8"Jeden střih podle posuvníku • prolnutí až 10 ms")
                                   : sequence.joinIntoString("   "));
        hint(a, String(u8"Pro více střihů vyber vždy další pokus a stiskni Přidat střih."));
        button(
            String(u8"Složit na novou stopu"), row(a), [this] { renderTool(Render::comp); }, primary)
            ->setEnabled(!tools.joins.empty() || tools.first != tools.second);
        title(b, String(u8"Dvojitá kytara"));
        choice(b, String(u8"Levý aparát"), ampNames, tools.ampA);
        choice(b, String(u8"Pravý aparát"), ampNames, tools.ampB);
        slider(b, String(u8"Šířka sterea"), tools.width);
        hint(b, String(u8"Původní stopa se ztlumí. Oba pokusy zůstanou dostupné."));
        button(
            String(u8"Vytvořit dvojitou kytaru"), row(b),
            [this] {
                auto next = song;
                if (doubleGuitar(next, tools.group, tools.first, tools.second, tools.width / 100.f,
                                 tone(tools.ampA, settings), tone(tools.ampB, settings)))
                    applyTool(std::move(next), String(u8"Přidána dvojitá kytara"));
                else
                    status(String(u8"Vyber dva různé pokusy na kytarové stopě."));
            },
            primary)
            ->setEnabled(tools.first != tools.second && song.tracks[view.selected].kind == "kytara");
        return;
    }
    if (tools.tab == 2) {
        title(a, String(u8"Doprovod podle částí skladby"));
        choice(a, "Styl", {"Rock", "Hard rock", "Metal", "Punk", "Blues", "Balada"}, tools.genre);
        slider(a, "Intenzita", tools.intensity, 1, 100);
        slider(a, "Lidskost", tools.human);
        hint(a, String(u8"Refrén otevře činely, most zpomalí rytmus."));
        hint(a, String(u8"Před další částí zazní přechod."));
        button(
            String(u8"Vytvořit MIDI stopu"), row(a),
            [this] {
                auto hits = pattern(song, tools.genre, tools.intensity, tools.human);
                if (hits.empty())
                    return status(String(u8"Doprovod lze vytvořit do 30 minut a 4096 taktů."));
                Asset asset{Uuid().toString(), {}, song.barFrame(song.bars), 1};
                asset.path = "Zvuk/" + asset.id + ".mid";
                auto file = projectDir.getChildFile(asset.path);
                if (!saveMidi(file, song.grid.rate, asset.length, hits))
                    return status(cs::songSaveError);
                Song next = song;
                Track track{Uuid().toString(), "Doprovod", "midi"};
                next.tracks.push_back(track);
                next.assets.push_back(asset);
                appendLayer(next, {Uuid().toString(), track.id, asset.id, 0, 0, asset.length});
                next.commitClips();
                if (!applyTool(std::move(next), String(u8"Přidány bicí")))
                    file.deleteFile();
            },
            primary);
        hint(a, String(u8"Pro vlastní nahrávku doprovod ztlum v Mixu."));
        title(b, String(u8"Editor úderů MIDI"));
        std::vector<Clip> clips;
        StringArray labels;
        for (const auto& clip : song.clips)
            if (clip.track == selectedTrack() && song.tracks[view.selected].kind == "midi") {
                clips.push_back(clip);
                labels.add("Takt " + String(1 + song.grid.beatAt(clip.position) / song.grid.beats));
            }
        if (clips.empty()) {
            hint(b, !selectedTrack().isEmpty() && song.tracks[view.selected].kind == "keys"
                        ? String(u8"Pro klávesy otevři Hraj → Piano Roll.")
                        : String(u8"Vyber MIDI stopu s klipem nebo vytvoř doprovod."));
            return;
        }
        tools.midiClip = std::clamp(tools.midiClip, 0, int(clips.size()) - 1);
        combo("Klip", row(b), labels, tools.midiClip, [this](int i) {
            tools.midiClip = i;
            tools.hit = 0;
            tools.joins.clear();
            triggerAsyncUpdate();
        });
        auto clip = clips[tools.midiClip];
        auto asset =
            std::find_if(song.assets.begin(), song.assets.end(), [&](auto& c) { return c.id == clip.asset; });
        if (asset == song.assets.end())
            return;
        auto raw = readMidi(projectDir.getChildFile(asset->path), song.grid.rate);
        if (!raw)
            return hint(b, String(u8"MIDI nelze načíst."));
        const StringArray pads{String(u8"Kopák"), "Virbl", "Hi-hat", String(u8"Otevřená hi-hat"),
                               "Tom 1",           "Tom 2", "Crash",  "Ride"};
        std::vector<Hit> hits;
        for (auto hit : *raw)
            if (hit.frame >= clip.offset && hit.frame < clip.offset + clip.length) {
                hit.frame -= clip.offset;
                hits.push_back(hit);
            }
        auto padIndex = [](int note) {
            const auto& notes = DrumPlayer::pads;
            return int(std::find(notes.begin(), notes.end(), note) - notes.begin());
        };
        auto current = row(b);
        tools.hit = std::clamp(tools.hit, 0, std::max(0, int(hits.size()) - 1));
        auto select = [this, &hits, padIndex](int i) {
            tools.hit = i;
            tools.pad = padIndex(hits[i].note);
            tools.tick = String(hits[i].frame * 1000. / song.grid.rate, 2);
            tools.velocity = hits[i].velocity;
        };
        if (!hits.empty()) {
            select(tools.hit);
            StringArray names;
            const int start = std::max(0, tools.hit - 100);
            for (int i = start; i < std::min(int(hits.size()), start + 201); ++i)
                names.add(String(i + 1) + String(u8" • ") + pads[padIndex(hits[i].note)] + String(u8" • ") +
                          String(hits[i].frame * 1000 / song.grid.rate) + " ms");
            combo(String(u8"Úder"), current, names, tools.hit - start, [this, start](int i) {
                tools.hit = start + i;
                triggerAsyncUpdate();
            });
        }
        choice(b, String(u8"Nástroj"), pads, tools.pad);
        field(String(u8"Od začátku klipu (ms)"), row(b), tools.tick);
        slider(b, String(u8"Síla"), tools.velocity, 1, 127);
        auto change = [this, clip, hits](int op) mutable {
            if (op != 2) {
                auto ms = tools.tick.replaceCharacter(',', '.');
                if (!ms.containsOnly("0123456789.") || ms.isEmpty() || ms.getDoubleValue() >= 86400000 ||
                    !isPositiveAndBelow(tools.pad, int(DrumPlayer::pads.size())))
                    return status(String(u8"Zkontroluj čas a nástroj."));
                auto frame = std::llround(ms.getDoubleValue() * song.grid.rate / 1000);
                if (frame >= clip.length)
                    return status(String(u8"Úder musí být uvnitř klipu."));
                Hit hit{frame, DrumPlayer::pads[tools.pad], tools.velocity};
                if (op == 0)
                    hits[tools.hit] = hit;
                else
                    hits.push_back(hit);
                std::stable_sort(hits.begin(), hits.end(), [](auto x, auto y) { return x.frame < y.frame; });
                tools.hit = int(std::find(hits.begin(), hits.end(), hit) - hits.begin());
            } else
                hits.erase(hits.begin() + tools.hit);
            auto next = song;
            Asset edited{Uuid().toString(), {}, clip.length, 1};
            edited.path = "Zvuk/" + edited.id + ".mid";
            auto file = projectDir.getChildFile(edited.path);
            if (!saveMidi(file, song.grid.rate, clip.length, hits))
                return status(cs::songSaveError);
            next.assets.push_back(edited);
            for (auto& c : next.clips)
                if (c.id == clip.id) {
                    c.asset = edited.id;
                    c.offset = 0;
                }
            next.commitClips();
            if (!applyTool(std::move(next), "MIDI upraveno"))
                file.deleteFile();
        };
        auto actions = row(b);
        button(
            String(u8"Upravit úder"), half(actions), [change]() mutable { change(0); }, primary)
            ->setEnabled(!hits.empty());
        button(String(u8"Přidat úder"), actions, [change]() mutable { change(1); });
        button(String(u8"Smazat úder"), row(b), [change]() mutable { change(2); })->setEnabled(!hits.empty());
        return;
    }
    if (tools.tab == 3) {
        title(a, String(u8"Aparáty A/B"));
        choice(a, String(u8"Aparát A"), ampNames, tools.ampA);
        choice(a, String(u8"Aparát B"), ampNames, tools.ampB);
        slider(a, String(u8"Pokles napětí"), tools.sag);
        slider(a, "Asymetrie", tools.bias);
        auto ir = row(a);
        button("Impuls reproboxu WAV", half(ir), [this] { chooseToolFile(1); });
        button(String(u8"Vestavěný reprobox"), ir, [this] {
            tools.cabinet = File{};
            triggerAsyncUpdate();
        });
        hint(a, tools.cabinet == File{} ? String(u8"Vestavěný reprobox") : tools.cabinet.getFileName());
        button(String(u8"Porovnat aparáty"), row(a), [this] { renderTool(Render::compare); }, primary);
        button(String(u8"Uložit aparát A na novou stopu"), row(a), [this] { renderTool(Render::reamp); });
        title(b, String(u8"Virtuální basa"));
        hint(b, "Zahraj jednoduchou melodii na kytaru.");
        button(String(u8"Přidat basu o oktávu níž"), row(b), [this] { renderTool(Render::bass); });
        title(b, "Stereo efekt VST3");
        hint(b, String(u8"Používej jen důvěryhodné pluginy. Spustí se v aplikaci."));
        hint(b, String(u8"Efekt použije výchozí nastavení a vytvoří novou stopu."));
        button("Vybrat VST3", row(b), [this] { chooseToolFile(2); });
        hint(b, tools.effect.getFileName());
        slider(b, String(u8"Podíl efektu"), tools.wet);
        button(
            String(u8"Použít efekt"), row(b), [this] { renderTool(Render::effect); }, primary)
            ->setEnabled(tools.effect != File{});
        return;
    }
    if (tools.tab == 4) {
        title(a, String(u8"Trénink riffu"));
        hint(a, String(u8"Ve Střihu vyber riff. V Mixu můžeš zapnout sólo."));
        hint(a, String(u8"Smyčka zrychlí po 10 % ze 60 na 100 % a začne znovu."));
        hint(a, String(u8"Výška tónu zůstane stejná."));
        button(String(u8"Spustit trénink"), row(a), [this] { renderTool(Render::practice); }, primary);
        button(String(u8"Metronom s tichými takty"), row(a), [this] { openMetronome(); });
        title(b, "Porovnat mixy");
        hint(b, String(u8"A je aktuální mix. Pro B vyber uloženou verzi skladby."));
        button(String(u8"Uložit verzi mixu"), row(b), [this] {
            tools.mixVersion = 0;
            status(song.archive(projectDir) ? String(u8"Verze mixu uložena") : cs::songSaveError);
        });
        auto files = archives(projectDir);
        StringArray dates;
        for (int i = files.size(); --i >= 0;)
            dates.add(Time(files[i].getFileName().getLargeIntValue()).formatted("%d.%m.%Y %H:%M:%S"));
        tools.mixVersion = std::clamp(tools.mixVersion, 0, std::max(0, dates.size() - 1));
        choice(b, "Verze B", dates, tools.mixVersion);
        button(
            "Porovnat mixy A/B", row(b), [this] { renderTool(Render::mixes); }, primary)
            ->setEnabled(!dates.isEmpty());
        return;
    }
    title(a, String(u8"Akordy a text podle taktů"));
    auto step = row(a);
    button(String(u8"Předchozí takt"), half(step), [this] {
        loadCue(std::max(0, tools.bar.getIntValue() - 2));
        triggerAsyncUpdate();
    });
    button(String(u8"Další takt"), step, [this] {
        loadCue(std::clamp(tools.bar.getIntValue(), 0, song.bars - 1));
        triggerAsyncUpdate();
    });
    if (!song.order.empty()) {
        StringArray sections;
        for (int i = 0; i < int(song.order.size()); ++i)
            sections.add(String(song.startBar(i) + 1) + "  " + song.sections.at(song.order[i].section).name);
        combo(String(u8"Část skladby"), row(a), sections, song.occurrenceAt(tools.bar.getIntValue() - 1),
              [this](int i) {
                  loadCue(song.startBar(i));
                  triggerAsyncUpdate();
              });
    }
    field("Takt", row(a), tools.bar);
    button(String(u8"Načíst takt"), row(a), [this] {
        loadCue(std::clamp(tools.bar.getIntValue(), 1, song.bars) - 1);
        triggerAsyncUpdate();
    });
    field("Akordy", row(a), tools.chord);
    field("Text", row(a), tools.lyric);
    button(
        String(u8"Uložit do skladby"), row(a),
        [this] {
            int bar = tools.bar.getIntValue();
            if (bar < 1 || bar > song.bars)
                return status(String(u8"Zadej číslo taktu ve skladbě."));
            auto next = song;
            if (tools.chord.trim().isEmpty() && tools.lyric.trim().isEmpty())
                next.cues.erase(bar - 1);
            else
                next.cues[bar - 1] = {tools.chord.trim(), tools.lyric.trim()};
            applyTool(std::move(next), String(u8"Takty • text uložen"));
        },
        primary);
    hint(a, String(u8"Při přehrávání uvidíš řádek v záhlaví skladby."));
    hint(a, String(u8"Prázdný řádek vymaže text i akordy."));
    title(b, String(u8"Označit chybu při nahrávání"));
    hint(b, String(u8"Stiskni F8 nebo přiřaď klávesu pedálu. Esc přiřazení zruší."));
    button(learnMarker          ? String(u8"Stiskni klávesu…")
           : settings.markerKey ? String(u8"Pedál • ") + KeyPress(settings.markerKey).getTextDescription()
                                : String(u8"Přiřadit pedál"),
           row(b), [this] {
               learnMarker = true;
               grabKeyboardFocus();
               triggerAsyncUpdate();
           });
    StringArray marks;
    for (auto frame : song.mistakes)
        marks.add("Takt " + String(1 + song.grid.beatAt(frame) / song.grid.beats) + String(u8" • ") +
                  String(frame / double(song.grid.rate), 2) + " s");
    if (marks.isEmpty())
        return hint(b, String(u8"Zatím žádné značky."));
    tools.mistake = std::clamp(tools.mistake, 0, marks.size() - 1);
    choice(b, String(u8"Značka"), marks, tools.mistake);
    button(
        String(u8"Přejít takt před chybu"), row(b),
        [this] {
            view.cursor = std::max<Frame>(0, song.mistakes.at(tools.mistake) - song.barFrame(1));
            reveal(view.cursor);
            saveView();
            show(Page::project);
        },
        primary);
    button(String(u8"Smazat značku"), row(b), [this] {
        auto next = song;
        next.mistakes.erase(next.mistakes.begin() + tools.mistake);
        applyTool(std::move(next), String(u8"Značka smazána"));
    });
}
} // namespace rocker
