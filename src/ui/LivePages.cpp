#include "Studio.h"
#include "Strings.h"
#include <cmath>

namespace rocker {
using namespace juce;
namespace s = style;
namespace {
using Rect = Rectangle<int>;
Rect row(Rect& area, int height = s::button) {
    auto r = area.removeFromTop(height);
    area.removeFromTop(s::gap);
    return r;
}
String decimal(double n, int places = 1) { return String(n, places).replaceCharacter('.', ','); }
String ms(int n, int rate) { return decimal(1000. * n / rate) + cs::latencyUnit; }
bool wireless(const String& endpoint) {
    return endpoint.containsIgnoreCase("bluetooth") || endpoint.containsIgnoreCase("airpods") ||
           endpoint.containsIgnoreCase("hands-free") || endpoint.containsIgnoreCase("a2dp");
}
class Fader final : public Slider {
  public:
    Fader(Theme& t, const String& title, String suffix) : skin(t), unit(std::move(suffix)) {
        setName(title);
        setSliderStyle(LinearHorizontal);
        setTextBoxStyle(NoTextBox, false, 0, 0);
        setWantsKeyboardFocus(true);
    }
    String readoutText(double value) const {
        return textFromValueFunction ? textFromValueFunction(value) : String(int(value)) + unit;
    }
    void reserveReadout(std::initializer_list<double> values) {
        const auto font = skin.font(s::body, true);
        for (auto value : values)
            readout = std::max(readout, int(std::ceil(GlyphArrangement::getStringWidth(font, readoutText(value)))));
    }
    int readoutWidth() const { return readout + (compact ? s::gap - s::grid : s::gap); }
    int margin() const { return compact ? s::grid : s::gap; }
    bool fits() const {
        return track().getWidth() >= (compact ? s::faderTravel : s::gap) &&
               getHeight() >= skin.font(s::body, true).getHeight();
    }
    // The mixer needs every pixel for the travel, a neutral position and finer keyboard steps.
    void useMixerScale(double step, double fineStep) {
        compact = true;
        neutral = 0.;
        nudge = step;
        fineNudge = fineStep;
        setDoubleClickReturnValue(true, 0.);
        setTooltip(cs::faderHint);
    }
    void paint(Graphics& g) override {
        auto area = getLocalBounds().reduced(margin(), 0);
        auto value = area.removeFromRight(readoutWidth());
        g.setColour(skin.colour(s::chalk));
        g.setFont(skin.font(s::body, true));
        g.drawText(readoutText(getValue()), value, Justification::centredRight, false);
        const auto bar = track();
        g.setColour(skin.colour(s::line));
        g.fillRect(bar);
        const int x = bar.getX() + roundToInt(bar.getWidth() * valueToProportionOfLength(getValue()));
        g.setColour(skin.colour(s::accent));
        g.fillRect(bar.withRight(x));
        auto thumb = Rectangle<int>(s::gap, s::gap).withCentre({x, bar.getCentreY()});
        if (skin.isDark())
            g.fillEllipse(thumb.toFloat());
        else
            g.fillRoundedRectangle(thumb.expanded(-s::stroke, s::stroke).toFloat(), s::stroke);
        if (hasKeyboardFocus(true)) {
            g.setColour(skin.colour(s::selection));
            g.drawRect(getLocalBounds(), s::hairline);
        }
    }
    void mouseDown(const MouseEvent& e) override {
        grabKeyboardFocus();
        const auto bar = track();
        held = valueToProportionOfLength(getValue());
        lastX = e.x;
        // Grabbing the handle keeps the value, a click beside it moves the handle there.
        if (std::abs(e.x - (bar.getX() + roundToInt(bar.getWidth() * held))) <= s::gap - s::grid)
            return;
        held = double(e.x - bar.getX()) / std::max(1, bar.getWidth());
        setFromHandle(false);
    }
    void mouseDrag(const MouseEvent& e) override {
        const bool fine = e.mods.isShiftDown();
        held += (fine ? .1 : 1.) * (e.x - lastX) / std::max(1, track().getWidth());
        lastX = e.x;
        setFromHandle(fine);
    }
    bool keyPressed(const KeyPress& k) override {
        const auto mods = k.getModifiers();
        const bool left = k.getKeyCode() == KeyPress::leftKey;
        if ((left || k.getKeyCode() == KeyPress::rightKey) && !mods.isCommandDown() && !mods.isCtrlDown() &&
            !mods.isAltDown()) {
            const auto step = mods.isShiftDown() ? fineNudge : nudge;
            setValue(getValue() + (left ? -step : step), sendNotificationSync);
            return true;
        }
        return Slider::keyPressed(k);
    }

  private:
    Theme& skin;
    String unit;
    int readout = 0, lastX = 0;
    bool compact = false;
    double held = 0, nudge = 1, fineNudge = 1;
    std::optional<double> neutral;
    Rectangle<int> track() const {
        auto area = getLocalBounds().reduced(margin(), 0).withTrimmedRight(readoutWidth());
        return area.withSizeKeepingCentre(area.getWidth() - (compact ? s::gap : s::inset), s::grid);
    }
    void setFromHandle(bool fine) {
        const auto place = jlimit(0., 1., held);
        auto value = proportionOfLengthToValue(place);
        if (neutral && !fine &&
            std::abs(place - valueToProportionOfLength(*neutral)) * track().getWidth() < 1.)
            value = *neutral;
        setValue(value, sendNotificationSync);
    }
};
} // namespace
void Studio::appendFaderLayoutErrors(StringArray& errors) const {
    for (auto* control : controls)
        if (auto* fader = dynamic_cast<Fader*>(control))
            if (!fader->fits() || !getLocalBounds().contains(fader->getBounds()))
                errors.add(fader->getName());
}
void Studio::resetRoute() {
    measurementInput = 0;
    guitarSource = 0;
    primaryInput = 0;
    secondaryInput = 1;
    hearSecond = false;
    for (int i = 0; i < link.caps.inputs.size(); ++i) {
        auto it = settings.aliases.find(Settings::inputKey(link.current, i));
        if (it != settings.aliases.end() && it->second.equalsIgnoreCase(cs::guitar)) {
            primaryInput = i;
            break;
        }
    }
    secondaryInput = primaryInput == 0 ? 1 : 0;
    link.audio.ideaPort = primaryInput;
    link.audio.setInsurance(settings.insurance);
    link.audio.live.selectInput(primaryInput);
    link.audio.live.setAmp(sound);
}
int Studio::heardInput() const {
    return guitarSource == 3 && hearSecond ? secondaryInput : primaryInput;
}
StringArray Studio::inputNames() const {
    StringArray result;
    for (int i = 0; i < link.caps.inputs.size(); ++i) {
        auto name = cs::channel(i);
        auto it = settings.aliases.find(Settings::inputKey(link.current, i));
        if (it != settings.aliases.end() && it->second.isNotEmpty())
            name += "  /  " + it->second;
        result.add(name);
    }
    return result;
}
void Studio::changeMonitor(int mode) {
    const bool ampAllowed = (guitarSource == 0 || (guitarSource == 3 && !hearSecond)) && !laptop;
    if (mode == (int)Monitor::amp && !ampAllowed)
        mode = (int)Monitor::off;
    link.audio.live.selectInput(heardInput());
    link.audio.live.monitor = static_cast<Monitor>(mode);
    triggerAsyncUpdate();
}
void Studio::toggleTuner() { show(page == Page::tuner ? tunerReturn : Page::tuner); }
void Studio::resetTuning() {
    confirmed.assign(tunings[tuningIndex].notes.size(), false);
    nearestString = 0;
    stableString = -1;
    stableTime = 0;
    lastVoiced = 0;
    readingHz = cents = 0;
    if (targetString >= (int)confirmed.size())
        targetString = -1;
}
int Studio::listeningDelaySamples() const {
    if (!link.online)
        return -1;
    const auto saved = settings.latency.find(Settings::calibrationKey(link.current));
    int delay = link.caps.inputLatency + link.caps.outputLatency;
    if (saved != settings.latency.end())
        delay = saved->second.samples;
    else if (delay <= 0)
        return -1;
    return delay + (link.audio.live.monitor == Monitor::amp ? link.audio.live.ampDelay() : 0);
}
String Studio::latencyLabel() const {
    const int samples = listeningDelaySamples();
    if (samples < 0)
        return cs::unknown;
    const bool measured = settings.latency.contains(Settings::calibrationKey(link.current));
    return (measured ? cs::measured : cs::estimated) + "  " + ms(samples, link.current.rate) + "  /  " +
           cs::latencyRating(1000. * samples / link.current.rate) +
           (link.audio.live.monitor == Monitor::amp ? "  (" + cs::ampDelay + ")" : "");
}
void Studio::dynamicText(Readout id, String value, Rect r, int size, bool mono) {
    dynamicLines[id] = textLines.size();
    text(value, r, size, s::chalk, mono);
}
void Studio::setReadout(Readout id, const String& value) {
    auto it = dynamicLines.find(id);
    if (it == dynamicLines.end())
        return;
    auto& item = textLines[it->second];
    if (item.value != value) {
        item.value = value;
        repaint(item.bounds);
    }
}
void Studio::pollLive() {
    auto& live = link.audio.live;
    if (auto limit = live.takeThreshold();
        limit && (page == Page::amp || (page == Page::project && soundDeckOpen))) {
        if (page == Page::project) {
            if (song.tracks[view.selected].kind != "kytara")
                return;
            auto& a = song.tracks[view.selected].amp;
            a.values.gate = static_cast<std::uint8_t>(*limit);
            a.modified = true;
            applyTrackSound(false);
        } else {
            sound.gate = static_cast<std::uint8_t>(*limit);
            live.setAmp(sound, false);
        }
        status(cs::gateSet);
    }
    if (page == Page::diagnostics) {
        if (auto result = live.takeMeasurement()) {
            if (result->samples < 0)
                status(cs::noReturn);
            else {
                settings.latency[Settings::calibrationKey(link.current)] = {
                    result->samples, link.caps.inputLatency + link.caps.outputLatency};
                status(cs::cableGain);
                persist();
            }
        }
        setReadout(Readout::cpu, decimal(live.cpuPercent.load()) + cs::percentUnit);
    }
    if (page == Page::live) {
        auto in = link.audio.read(heardInput());
        setReadout(Readout::inputLevel,
                   in.clipped ? cs::clip
                              : (in.peak > 0 ? decimal(decibels(in.peak)) + cs::dbUnit : cs::silence));
        repaint(inputBar);
        repaint(outputBar);
        float peak = live.outputPeak.load();
        setReadout(Readout::level, peak > 0 ? decimal(decibels(peak)) + cs::dbUnit : cs::silence);
    }
    if (page != Page::tuner)
        return;
    auto pitch = live.takePitch();
    const double now = Time::getMillisecondCounterHiRes();
    if (pitch && *pitch > 0) {
        nearestString = targetString >= 0 ? targetString : tunings[tuningIndex].nearest(*pitch);
        const int note = tunings[tuningIndex].notes[nearestString];
        cents = Pitch::cents(*pitch, note);
        needleCents =
            (readingHz == 0 || now - lastVoiced > 600) ? cents : 0.45 * needleCents + 0.55 * cents;
        readingHz = *pitch;
        lastVoiced = now;
        if (std::abs(cents) <= 5) {
            if (stableString != nearestString)
                stableTime = 0;
            stableString = nearestString;
            stableTime += live.pitchFrameSeconds();
            if (stableTime >= 0.4 && !confirmed[nearestString]) {
                confirmed[nearestString] = true;
                live.cue(880, true);
            }
        } else {
            stableString = -1;
            stableTime = 0;
        }
        repaint(tunerArea);
    } else {
        if (pitch) {
            stableString = -1;
            stableTime = 0;
        }
        if (now - lastVoiced > 600 && readingHz > 0) {
            readingHz = 0;
            repaint(tunerArea);
        }
    }
}
void Studio::livePages(Rect area) {
    auto footer = area.removeFromBottom(s::footer).reduced(0, (s::footer - s::button) / 2);
    button(cs::ampPage, footer.removeFromLeft(s::nameWidth), [this] { show(Page::amp); },
           page == Page::amp ? primary : plain);
    footer.removeFromLeft(s::gap);
    button(cs::diagnostics, footer.removeFromLeft(s::nameWidth), [this] { show(Page::diagnostics); },
           page == Page::diagnostics ? primary : plain);
    if (projectDir != File{} && song.title.isNotEmpty())
        button(cs::useProject, area.removeFromBottom(s::button).withWidth(s::nameWidth),
               [this] { show(Page::project); });
    area.reduce(0, s::gutter);
    const String title = page == Page::live           ? cs::hear
                         : page == Page::amp          ? cs::ampPage
                         : page == Page::tuner        ? cs::tuner
                         : page == Page::customTuning ? cs::custom
                                                      : cs::rig;
    text(title, row(area, s::recordButton), s::title, s::chalk, false, true);
    auto notice = area.removeFromBottom(s::transport);
    text(message, notice, s::body, s::warning);
    panels.push_back(area);
    area.reduce(s::gutter, s::inset);
    switch (page) {
    case Page::live:
        playPanel(area);
        break;
    case Page::amp:
        ampPanel(area);
        break;
    case Page::customTuning:
        customPanel(area);
        break;
    case Page::diagnostics:
        diagnosticPanel(area);
        break;
    default:
        break;
    }
}
void Studio::playPanel(Rect area) {
    auto left = area.removeFromLeft((area.getWidth() - s::gutter) / 2);
    area.removeFromLeft(s::gutter);
    auto names = inputNames();
    if (!names.isEmpty()) {
        auto sources = cs::sources;
        if (names.size() < 2)
            sources.remove(3);
        combo(cs::source, row(left), sources, guitarSource, [this](int i) {
            guitarSource = i;
            hearSecond = false;
            changeMonitor(0);
        });
        combo(cs::directIn, row(left), names, primaryInput, [this](int i) {
            if (i == secondaryInput)
                secondaryInput = primaryInput;
            primaryInput = i;
            changeMonitor(0);
        });
        if (guitarSource == 3) {
            auto available = names;
            available.remove(primaryInput);
            combo(cs::ampIn, row(left), available, secondaryInput - (secondaryInput > primaryInput),
                  [this](int i) {
                      secondaryInput = i + (i >= primaryInput);
                      changeMonitor(0);
                  });
            combo(cs::listeningTo, row(left), {cs::directIn, cs::ampIn}, hearSecond ? 1 : 0,
                  [this](int i) {
                      hearSecond = i != 0;
                      changeMonitor(0);
                  });
        }
    }
    if (link.caps.outputChannels > 0 && !names.isEmpty()) {
        auto modes = cs::monitors;
        if (laptop || guitarSource == 1 || guitarSource == 2 || hearSecond)
            modes.remove(2);
        combo(cs::listen, row(left), modes, (int)link.audio.live.monitor.load(),
              [this](int i) { changeMonitor(i); });
    } else
        text(cs::needIO, row(left), s::body, s::warning);
    text(cs::capitals(cs::headphones), row(area), s::section, s::muted, false, true);
    auto mode = link.audio.live.monitor.load();
    text(mode == Monitor::off
             ? cs::monitorOff
             : (mode == Monitor::clean ? cs::drySignal
                                       : cs::wetSignal + "  /  " + cs::presetNames[presetIndex] +
                                             (sound == presets[presetIndex] ? "" : "*")),
         row(area), s::heading);
    auto meter = [&](Readout id, String name, Rect& bar) {
        auto r = row(area);
        text(name, r.removeFromLeft(s::levelWidth), s::caption, s::muted);
        auto digits = r.removeFromRight(s::levelWidth);
        bar = r.reduced(s::gap, 0);
        dynamicText(id, cs::silence, digits, s::body, true);
    };
    meter(Readout::inputLevel, cs::channel(heardInput()), inputBar);
    meter(Readout::level, cs::outputLevel, outputBar);
    text(cs::delay, row(area), s::caption, s::muted);
    text(latencyLabel(), row(area), s::body);
    // Full-width routing advice below the two columns.
    auto advice = Rect(left.getX(), std::max(left.getY(), area.getY()) + s::gap,
                       area.getRight() - left.getX(), s::button);
    routeSymbol = advice.removeFromLeft(guitarSource == 3 ? 2 * s::icon + s::gap : s::icon)
                      .withWidth(s::icon)
                      .withSizeKeepingCentre(s::icon, s::icon);
    advice.removeFromLeft(s::gap);
    text(laptop ? cs::fallback : (guitarSource == 0 ? cs::directHelp : cs::comboHelp), advice, s::body,
         s::muted);
    if (wireless(link.current.output))
        text(cs::bluetooth, advice.translated(0, s::transport), s::body, s::warning);
    else if (listeningDelaySamples() > link.current.rate * 0.015)
        text(cs::directOption, advice.translated(0, s::transport), s::body, s::warning);
}
void Studio::fader(const String& title, Rect area, int low, int high, int initial, const String& unit,
                   std::function<void(int)> apply) {
    const int labelWidth = int(std::ceil(GlyphArrangement::getStringWidth(skin.font(s::body), title))) + s::gap;
    text(title, area.removeFromLeft(std::min(area.getWidth() / 2,
                                            std::max(labelWidth, std::min(s::levelWidth, area.getWidth() / 3)))),
         s::body, s::muted);
    auto* slider = new Fader(skin, title, unit);
    controls.add(slider);
    addAndMakeVisible(slider);
    slider->setBounds(area);
    slider->setRange(low, high, 1);
    slider->reserveReadout({double(low), double(high)});
    slider->setValue(initial, dontSendNotification);
    slider->onValueChange = [this, slider, apply] {
        apply(roundToInt(slider->getValue()));
        if (page == Page::amp)
            link.audio.live.setAmp(sound, false);
    };
}
void Studio::mixSlider(const String& title, Rect bounds, float initial, bool pan,
                       std::function<void(float)> set) {
    auto* slider = new Fader(skin, title, {});
    controls.add(slider);
    addAndMakeVisible(slider);
    slider->setBounds(bounds);
    slider->setRange(pan ? -1. : -96., pan ? 1. : 6., pan ? .01 : .1);
    if (!pan)
        slider->setSkewFactorFromMidPoint(-12.);
    slider->useMixerScale(pan ? .05 : 1., pan ? .01 : .1);
    slider->setValue(initial, dontSendNotification);
    slider->textFromValueFunction = [pan](double v) {
        if (pan)
            return std::abs(v) < .005
                       ? cs::centre
                       : (v < 0 ? cs::leftShort : cs::rightShort) + " " +
                             String(roundToInt(std::abs(v) * 100));
        return v <= -96 ? cs::silentGain : decimal(v) + cs::gainUnit;
    };
    if (pan)
        slider->reserveReadout({-1., 0., 1.});
    else
        slider->reserveReadout({-96., -95.9, 6.});
    slider->onValueChange = [this, slider, set] {
        set(float(slider->getValue()));
        if (isPositiveAndBelow(view.selected, int(song.tracks.size()))) {
            const auto& t = song.tracks[view.selected];
            if (t.kind == "keys")
                link.audio.keys.setMix(t.gainDb, t.pan);
        }
        if (performance)
            performance->playback.updateMix(song);
        pendingSoundSave = Time::getMillisecondCounterHiRes() + 400;
        repaint();
    };
}
void Studio::ampPanel(Rect area) {
    auto top = row(area);
    combo(cs::preset, top.removeFromLeft(top.getWidth() / 2), cs::presetNames, presetIndex,
          [this](int i) {
              presetIndex = i;
              sound = presets[i];
              link.audio.live.setAmp(sound);
              triggerAsyncUpdate();
          });
    top.removeFromLeft(s::gutter);
    const bool sourceAllowsAmp = guitarSource == 0 || (guitarSource == 3 && !hearSecond);
    const bool allowed =
        !laptop && sourceAllowsAmp && !link.caps.inputs.isEmpty() && link.caps.outputChannels > 0;
    if (allowed)
        button(link.audio.live.monitor == Monitor::amp ? cs::soundOff : cs::soundOn,
               top.removeFromLeft(s::nameWidth),
               [this] { changeMonitor(link.audio.live.monitor == Monitor::amp ? 0 : 2); });
    else
        text(laptop ? cs::fallback : cs::comboHelp, top, s::caption, s::muted);
    area.removeFromTop(s::inset);
    auto left = area.removeFromLeft((area.getWidth() - s::gutter) / 2);
    area.removeFromLeft(s::gutter);
    fader(cs::gate, row(left), -84, -24, -sound.gate, cs::dbUnit, [this](int v) { sound.gate = -v; });
    if (!link.caps.inputs.isEmpty())
        button(cs::noise, row(left).withWidth(s::nameWidth), [this] {
            link.audio.live.learnNoise();
            status(cs::quiet);
        });
    combo(cs::shape, row(left), cs::shapes, sound.shape, [this](int v) {
        sound.shape = v;
        link.audio.live.setAmp(sound, false);
    });
    fader(cs::drive, row(left), 0, 100, sound.drive, cs::percentUnit,
          [this](int v) { sound.drive = v; });
    fader(cs::echo, row(left), 0, 100, sound.echo, cs::percentUnit, [this](int v) { sound.echo = v; });
    fader(cs::room, row(area), 0, 100, sound.room, cs::percentUnit, [this](int v) { sound.room = v; });
    text(cs::cabinet, row(left), s::caption, s::muted);
    fader(cs::bass, row(area), 0, 100, sound.bass, cs::percentUnit, [this](int v) { sound.bass = v; });
    fader(cs::middle, row(area), 0, 100, sound.mid, cs::percentUnit, [this](int v) { sound.mid = v; });
    fader(cs::treble, row(area), 0, 100, sound.treble, cs::percentUnit,
          [this](int v) { sound.treble = v; });
    fader(cs::presence, row(area), 0, 100, sound.presence, cs::percentUnit,
          [this](int v) { sound.presence = v; });
    fader(cs::volume, row(area), 0, 100, sound.volume, cs::percentUnit,
          [this](int v) { sound.volume = v; });
}
void Studio::openTrackSound(int index) {
    if (index != view.selected) {
        projectMonitor = 0;
        view.selected = index;
        configureSongMonitor();
        saveView();
    }
    soundDeckOpen = true;
    namingPreset = false;
    triggerAsyncUpdate();
}

void Studio::applyTrackSound(bool recall) {
    auto& amp = song.tracks[view.selected].amp;
    if (performance)
        performance->playback.setSound(view.selected, amp, recall);
    link.audio.live.setAmp(amp.values, recall);
    if (projectMonitor == 2)
        link.audio.live.monitor = amp.enabled ? Monitor::amp : Monitor::clean;
    if (soundBadge != nullptr) {
        auto label = amp.enabled ? amp.name : cs::bypass;
        auto font = skin.font(s::body, false, true);
        while (label.isNotEmpty() && GlyphArrangement::getStringWidth(font, label + "*") >
                                         soundBadge->getWidth() - 2 * s::inset)
            label = label.dropLastCharacters(1);
        soundBadge->setName(label + (amp.enabled && amp.modified ? "*" : ""));
        soundBadge->repaint();
    }
    if (recall)
        saveSong();
    else
        pendingSoundSave = Time::getMillisecondCounterHiRes() + 1200;
}

void Studio::voiceSoundDeck(Rect area) {
    auto header = row(area);
    text(cs::voicePanel, header.removeFromLeft(s::labelWidth), s::heading);
    button(cs::useProject, header.removeFromRight(s::clipWidth), [this] {
        soundDeckOpen = false;
        triggerAsyncUpdate();
    });
    auto& voice = song.tracks[view.selected].voice;
    combo(cs::presetTitle, header, cs::voicePresets, voice.preset, [this](int index) {
        auto& chosen = song.tracks[view.selected].voice;
        chosen = {voicePresets[size_t(index)], index};
        if (performance)
            performance->playback.setVoice(view.selected, chosen, true);
        saveSong();
        triggerAsyncUpdate();
    });
    if (voice.preset == 0)
        return;
    auto left = area.removeFromLeft((area.getWidth() - s::gutter) / 2);
    area.removeFromLeft(s::gutter);
    auto slider = [&](const String& title, Rect r, auto member, int high, int centre, const String& unit) {
        fader(title, r, -centre, high - centre, voice.values.*member - centre, unit,
              [this, member, centre](int value) {
                  auto& chosen = song.tracks[view.selected].voice;
                  chosen.values.*member = std::uint8_t(value + centre);
                  if (performance)
                      performance->playback.setVoice(view.selected, chosen, false);
                  pendingSoundSave = Time::getMillisecondCounterHiRes() + 1200;
              });
    };
    slider(cs::bass, row(left), &VoiceParameters::low, 24, 12, cs::gainUnit);
    slider(cs::middle, row(left), &VoiceParameters::mid, 24, 12, cs::gainUnit);
    slider(cs::treble, row(left), &VoiceParameters::high, 24, 12, cs::gainUnit);
    slider(cs::voiceCompression, row(area), &VoiceParameters::compression, 100, 0, cs::percentUnit);
    slider(cs::voiceDecay, row(area), &VoiceParameters::room, 100, 0, cs::percentUnit);
}

void Studio::trackSoundDeck(Rect area) {
    if (song.tracks[view.selected].kind == "jine") {
        voiceSoundDeck(area);
        return;
    }
    auto& track = song.tracks[view.selected];
    auto& amp = track.amp;
    auto header = row(area);
    StringArray names = cs::presetNames;
    for (const auto& preset : settings.guitarPresets)
        names.add(preset.name);
    if (namingPreset) {
        button(cs::back, header.removeFromRight(s::levelWidth), [this] {
            namingPreset = false;
            triggerAsyncUpdate();
        });
        header.removeFromRight(s::gap);
        button(cs::storePreset, header.removeFromRight(s::nameWidth), [this, names] {
            auto title = presetDraft.trim();
            if (title.isEmpty() || names.contains(title, true)) {
                status(cs::nameTaken);
                return;
            }
            auto preset = song.tracks[view.selected].amp;
            preset.name = title;
            preset.enabled = true;
            preset.modified = false;
            settings.guitarPresets.push_back(preset);
            if (!settings.save(settingsFile)) {
                settings.guitarPresets.pop_back();
                status(cs::settingsError);
                return;
            }
            song.tracks[view.selected].amp = preset;
            namingPreset = false;
            applyTrackSound(true);
            triggerAsyncUpdate();
        });
        field(cs::presetTitle, header, presetDraft);
    } else {
        text(cs::ampPage, header.removeFromLeft(s::clipWidth), s::heading);
        button(cs::useProject, header.removeFromRight(s::clipWidth), [this] {
            soundDeckOpen = false;
            triggerAsyncUpdate();
        });
        header.removeFromRight(s::gap);
        button(cs::savePreset, header.removeFromRight(s::nameWidth), [this] {
            namingPreset = true;
            presetDraft = {};
            triggerAsyncUpdate();
        });
        // An embedded copy can survive removal of its source from the preset library.
        names.addIfNotAlreadyThere(amp.name);
        combo(cs::preset, header.removeFromLeft(s::clipWidth * 2), names, names.indexOf(amp.name),
              [this](int i) {
                  auto& stored = song.tracks[view.selected].amp;
                  if (i < (int)presets.size())
                      stored = {cs::presetNames[i], presets[i], true, false};
                  else if (i - presets.size() < settings.guitarPresets.size())
                      stored = settings.guitarPresets[i - presets.size()];
                  stored.enabled = true;
                  applyTrackSound(true);
                  triggerAsyncUpdate();
              });
        header.removeFromLeft(s::gap);
        button(amp.enabled ? cs::bypass : cs::useAmp, header.withWidth(s::clipWidth), [this] {
            auto& a = song.tracks[view.selected].amp;
            a.enabled = !a.enabled;
            applyTrackSound(true);
            triggerAsyncUpdate();
        });
    }
    const int width = (area.getWidth() - 3 * s::gap) / 4;
    auto column = [&] {
        auto part = area.removeFromLeft(width);
        area.removeFromLeft(s::gap);
        return part;
    };
    auto input = column(), eq = column(), cab = column();
    auto control = [this, &amp](Rect& col, const String& name, std::uint8_t AmpParameters::* member) {
        const bool gate = member == &AmpParameters::gate;
        fader(name, row(col), gate ? -84 : 0, gate ? -24 : 100, (gate ? -1 : 1) * (amp.values.*member),
              gate ? cs::dbUnit : cs::percentUnit, [this, member, gate](int value) {
                  auto& a = song.tracks[view.selected].amp;
                  a.values.*member = static_cast<std::uint8_t>(gate ? -value : value);
                  a.modified = true;
                  applyTrackSound(false);
              });
    };
    control(input, cs::gate, &AmpParameters::gate);
    if (link.caps.inputs.contains(track.inputs[0]))
        button(cs::noise, row(input), [this] {
            link.audio.live.learnNoise();
            status(cs::quiet);
        });
    combo(cs::shape, row(input), cs::shapes, amp.values.shape, [this](int value) {
        auto& a = song.tracks[view.selected].amp;
        a.values.shape = value;
        a.modified = true;
        applyTrackSound(false);
    });
    control(input, cs::drive, &AmpParameters::drive);
    control(eq, cs::bass, &AmpParameters::bass);
    control(eq, cs::middle, &AmpParameters::mid);
    control(eq, cs::treble, &AmpParameters::treble);
    control(eq, cs::presence, &AmpParameters::presence);
    text(cs::speaker, row(cab), s::section, s::muted);
    text(cs::builtInCab, row(cab));
    control(cab, cs::echo, &AmpParameters::echo);
    control(area, cs::room, &AmpParameters::room);
    control(area, cs::volume, &AmpParameters::volume);
    if (!laptop && link.caps.inputs.contains(track.inputs[0]) && link.caps.outputChannels > 0)
        button(projectMonitor == 2 ? cs::soundOff : cs::soundOn, row(area), [this] {
            projectMonitor = projectMonitor == 2 ? 0 : 2;
            configureSongMonitor();
            triggerAsyncUpdate();
        });
}

void Studio::tunerPanel(Rect area) {
    workspaceHeading = area.removeFromTop(s::workspaceHeader);
    auto header = workspaceHeading.reduced(s::inset, 0);
    text(cs::tuner, header.removeFromLeft(s::nameWidth), s::workspaceTitle, s::chalk, false, true);
    deviceStatus(header);
    inspectorBounds = area.removeFromRight(s::inspectorWidth);
    auto panel = inspectorBounds.reduced(s::inset);
    const auto& notes = tunings[tuningIndex].notes;
    tunerArea = area.reduced(s::inset);
    auto main = tunerArea;
    main.removeFromTop(s::gutter);
    tunerNote = main.removeFromTop(s::meterClock + s::gutter);
    needleArea = main.removeFromTop(s::workspaceRuler)
                     .withSizeKeepingCentre(std::min(main.getWidth(), s::fieldWidth + s::transportSide),
                                            s::workspaceRuler);
    tunerHint = row(main, s::workspaceHeader);
    for (int i = 0; i < (int)notes.size();) {
        const int take = std::min(6, int(notes.size()) - i);
        auto strings = row(main, s::workspaceHeader)
                           .withSizeKeepingCentre(take * (s::transportPill + s::inset + s::grid) * 3 / 2,
                                                  s::workspaceHeader);
        const int width = strings.getWidth() / take;
        for (int n = 0; n < take; ++n, ++i) {
            const auto label = String(int(notes.size()) - i) + " · " + Tuning::noteName(notes[i]);
            auto tile = strings.removeFromLeft(width).reduced(s::grid, 0);
            button(label, tile.removeFromTop(s::button), [this, i] {
                targetString = targetString == i ? -1 : i;
                stableString = -1;
                stableTime = 0;
                readingHz = 0;
                link.audio.live.setTuner(true);
                triggerAsyncUpdate();
            }, targetString == i ? primary : plain);
            tunerTiles.push_back(tile);
        }
    }
    auto help = row(main);
    text(cs::tunerAdvice, help, s::caption, s::muted);
    auto info = main.removeFromBottom(s::button);
    text(limit(skin.font(s::caption), message, info.getWidth()), info, s::caption, s::warning);

    text(cs::capitals(cs::tuning), row(panel), s::section, s::navigationInk, false, true);
    StringArray names;
    for (const auto& tuning : tunings)
        names.add(tuning.name);
    combo(cs::tuning, row(panel), names, tuningIndex, [this](int i) {
        tuningIndex = i;
        targetString = -1;
        settings.tuningName = tunings[i].name;
        if (tunerReturn == Page::project) {
            song.tuning = settings.tuningName;
            saveSong();
        }
        persist();
        resetTuning();
        link.audio.live.setTuner(true);
        triggerAsyncUpdate();
    });
    button(cs::custom, row(panel), [this] { show(Page::customTuning); });
    button(cs::automatic, row(panel), [this] {
        targetString = -1;
        resetTuning();
        link.audio.live.setTuner(true);
        triggerAsyncUpdate();
    }, targetString < 0 ? primary : plain);
    if (!link.caps.inputs.isEmpty())
        combo(cs::input, row(panel), inputNames(), link.audio.live.input.load(), [this](int i) {
            link.audio.live.selectInput(i);
            resetTuning();
            triggerAsyncUpdate();
        });
    if (link.caps.outputChannels > 0) {
        auto* reference = button(cs::ref, row(panel), [] {});
        reference->onStateChange = [this, reference, playing = false]() mutable {
            if (reference->isDown() == playing)
                return;
            playing = reference->isDown();
            if (playing) {
                int i = targetString >= 0 ? targetString : nearestString;
                link.audio.live.cue(Pitch::frequency(tunings[tuningIndex].notes[i]));
            } else
                link.audio.live.endCue();
        };
    }
    button(cs::back, row(panel), [this] { show(tunerReturn); });
    text(cs::tunerBackHint, row(panel), s::caption, s::muted);
}

void Studio::paintTuner(Graphics& g) {
    if (needleArea.isEmpty())
        return;
    const bool present = readingHz > 0;
    const bool inTune = present && std::abs(cents) <= 5;
    const auto ink = inTune ? s::ready : present ? s::warning : s::muted;
    const auto note = !present ? cs::emptyDash
                              : Tuning::noteName(tunings[tuningIndex].notes[nearestString]);
    g.setColour(skin.colour(ink));
    g.setFont(skin.font(s::meterClock, true));
    g.drawText(note, tunerNote, Justification::centred);
    if (present) {
        auto numbers = tunerNote.withLeft(tunerNote.getCentreX() + s::meterClock);
        auto value = numbers.withSizeKeepingCentre(numbers.getWidth(), s::workspaceRuler);
        g.setFont(skin.font(s::heading, true));
        g.drawText(decimal(readingHz) + " Hz", value.removeFromTop(s::workspaceRuler / 2),
                   Justification::centredLeft);
        g.setFont(skin.font(s::body, true));
        const auto offset = std::abs(cents) < .05 ? String(u8"±0,0")
                           : (cents > 0 ? "+" : "") + decimal(cents);
        g.drawText(offset + cs::centUnit, value, Justification::centredLeft);
    }
    auto ticks = needleArea.reduced(s::inset, 0);
    auto labels = ticks.removeFromBottom(s::caption + s::grid);
    auto centre = ticks.getCentreY();
    auto scale = ticks.withSizeKeepingCentre(ticks.getWidth(), s::grid);
    g.setColour(skin.colour(s::line));
    g.fillRect(scale);
    auto x = [&](double c) {
        return ticks.getX() + roundToInt((std::clamp(c, -50., 50.) + 50.) / 100. * ticks.getWidth());
    };
    g.setColour(skin.colour(s::ready).withAlpha(s::armedOpacity));
    g.fillRect(x(-5), ticks.getY(), x(5) - x(-5), ticks.getHeight());
    g.setFont(skin.font(s::caption, true));
    for (int i = -50; i <= 50; i += 5) {
        g.setColour(skin.colour(i == 0 ? s::ready : s::barGrid));
        const auto height = i % 25 == 0 ? s::gap : s::grid;
        g.drawVerticalLine(x(i), float(centre - height), float(centre + height));
        if (i % 25 == 0) {
            g.setColour(skin.colour(s::muted));
            g.drawText(String(i), labels.withX(x(i) - s::levelWidth / 2).withWidth(s::levelWidth),
                       Justification::centred);
        }
    }
    if (present) {
        g.setColour(skin.colour(ink));
        g.fillEllipse(Rect(x(needleCents) - s::inset / 2, centre - s::inset / 2, s::inset, s::inset).toFloat());
    }
    const auto hint = !present ? (link.caps.inputs.isEmpty() ? cs::noInputs : cs::waiting)
                               : inTune ? cs::inTune : cents < 0 ? cs::flat : cs::sharp;
    g.setColour(skin.colour(ink));
    g.setFont(skin.font(s::heading, false, true));
    g.drawText(hint, tunerHint, Justification::centred);
    if (present) {
        const auto width = GlyphArrangement::getStringWidth(skin.font(s::heading, false, true), hint);
        auto spot = tunerHint.withRight(tunerHint.getCentreX() - roundToInt(width / 2) - s::gap);
        spot = spot.withLeft(spot.getRight() - s::icon).withSizeKeepingCentre(s::icon, s::icon);
        paintIcon(g, inTune ? Icon::ok : cents < 0 ? Icon::up : Icon::down, skin.colour(ink), spot.toFloat());
    }
    g.setFont(skin.font(s::caption));
    for (size_t i = 0; i < tunerTiles.size(); ++i) {
        if (confirmed[i]) {
            g.setColour(skin.colour(s::ready));
            g.drawText(cs::inTune, tunerTiles[i], Justification::centred);
        } else if (int(i) == targetString) {
            g.setColour(skin.colour(s::muted));
            g.drawText(cs::tuningTarget, tunerTiles[i], Justification::centred);
        }
    }
}
void Studio::customPanel(Rect area) {
    auto field = [&](const String& label, String& value) {
        auto r = row(area);
        text(label, r.removeFromLeft(s::labelWidth), s::body, s::muted);
        auto* editor = new ThemedEditor;
        controls.add(editor);
        addAndMakeVisible(editor);
        editor->setBounds(r.withWidth(s::fieldWidth));
        editor->setName(label);
        editor->setFont(skin.font(s::body));
        editor->setInputRestrictions(64);
        editor->setText(value, false);
        editor->onTextChange = [editor, &value] { value = editor->getText(); };
    };
    field(cs::tuningName, customName);
    field(cs::userNotes, customNotes);
    text(cs::notesHint, row(area), s::body, s::muted);
    button(
        cs::saveTuning, row(area).withWidth(s::nameWidth),
        [this] {
            auto name = customName.trim().substring(0, 48);
            auto notes = Tuning::parse(customNotes);
            if (name.isEmpty() || notes.empty() || cs::tuningNames.contains(name, true)) {
                status(cs::badTuning);
                return;
            }
            auto found = std::find_if(settings.tunings.begin(), settings.tunings.end(),
                                      [&](const auto& t) { return t.name.equalsIgnoreCase(name); });
            Tuning tuning{name, notes};
            if (found == settings.tunings.end())
                settings.tunings.push_back(tuning);
            else
                *found = tuning;
            tunings = Tuning::factory();
            tunings.insert(tunings.end(), settings.tunings.begin(), settings.tunings.end());
            for (int i = 0; i < (int)tunings.size(); ++i)
                if (tunings[i].name == name)
                    tuningIndex = i;
            settings.tuningName = name;
            if (tunerReturn == Page::project) {
                song.tuning = settings.tuningName;
                saveSong();
            }
            targetString = -1;
            show(Page::tuner);
            message = cs::customSaved;
            persist();
        },
        1);
}
void Studio::diagnosticPanel(Rect area) {
    auto files = row(area);
    button(cs::report, files.removeFromRight(s::nameWidth), [this] { saveReport(); });
    button(cs::libraryFolder, files.removeFromRight(s::nameWidth), [this] { chooseLibrary(); });
    if (activeMidi.isNotEmpty() && !link.caps.inputs.isEmpty())
        button(cs::midiCompare, files.removeFromRight(s::nameWidth), [this] { compareMidi(); });
    button(cs::checkClick, files.removeFromRight(s::nameWidth), [this] {
        findClick();
    })->setEnabled(!clickCheck.valid());
    auto advice = area.removeFromBottom(s::button * 2);
    text(cs::cableHelp, advice.removeFromTop(s::button), s::caption, s::muted);
    text(wireless(link.current.output) ? cs::bluetooth : cs::cableGain, advice, s::caption, s::warning);
    auto left = area.removeFromLeft((area.getWidth() - s::gutter) / 2);
    area.removeFromLeft(s::gutter);
    auto driver = row(left);
    text(cs::driver, driver.removeFromLeft(s::levelWidth), s::section, s::muted, false, true);
    text(link.online ? cs::drivers[(int)link.current.driver] : cs::disconnected, driver, s::body);
    text(cs::io + "   " + String(link.caps.inputs.size()) + " / " + String(link.caps.outputChannels),
         row(left));
    text(link.online ? cs::frequency(link.current.rate) + "   /   " + cs::bufferSize(link.current.buffer)
                     : cs::emptyDash,
         row(left), s::body, s::muted, true);
    text(SystemStats::getCpuModel().substring(0, 48) + "   /   " + String(SystemStats::getNumCpus()),
         row(left));
    auto cpu = row(left);
    text(cs::load, cpu.removeFromLeft(s::labelWidth), s::caption, s::muted);
    dynamicText(Readout::cpu, {}, cpu, s::body, true);
    const int reported = link.caps.inputLatency + link.caps.outputLatency;
    text(cs::estimated, row(area), s::section, s::muted, false, true);
    text(reported > 0 ? ms(reported, link.current.rate) + "   /   " + String(reported) + cs::samples
                      : cs::unknown,
         row(area), s::heading);
    const auto saved = settings.latency.find(Settings::calibrationKey(link.current));
    text(cs::measured +
             (saved != settings.latency.end() && saved->second.reported > 0
                  ? "    /    " + cs::delta + " " + String(saved->second.correction()) + cs::samples
                  : String{}),
         row(area), s::body, s::muted, false, true);
    text(saved != settings.latency.end() ? ms(saved->second.samples, link.current.rate) + "   /   " +
                                               String(saved->second.samples) + cs::samples
                                         : cs::notMeasured,
         row(area), s::body);

    if (testingLoad || diagnosing) {
        button(cs::stopSong, row(area).withWidth(s::nameWidth), [this] { stopProject(); });
        return;
    }
    if (link.online && link.caps.outputChannels > 0 &&
        link.audio.live.measurement() == Measurement::idle) {
        auto perf = row(left);
        StringArray counts;
        for (int n = 1; n <= 8; ++n)
            counts.add(String(n));
        button(cs::loadTrial, perf.removeFromRight(s::nameWidth), [this] { startLoadTrial(); });
        combo(cs::ampCount, perf, counts, trialAmps - 1, [this](int i) { trialAmps = i + 1; });
    }
    if (link.online && link.caps.outputChannels > 0 && !link.caps.inputs.isEmpty() &&
        link.audio.live.measurement() == Measurement::idle) {
        combo(cs::input, row(area), inputNames(), measurementInput, [this](int i) {
            measurementInput = i;
            link.audio.live.selectInput(i);
        });
        auto actions = row(area);
        button(cs::syncTitle, actions.removeFromRight(s::nameWidth), [this] { syncTest(); });
        button(cs::measure, actions.withWidth(s::nameWidth), [this] {
            if (link.audio.live.startMeasurement())
                status(cs::measuring);
        });
    }
}
} // namespace rocker
