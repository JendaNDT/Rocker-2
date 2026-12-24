#include "Studio.h"
#include "Strings.h"

namespace rocker {
using namespace juce;
namespace s = style;
namespace {
const StringArray colours{"uvod", "sloka", "refren", "most", "solo", "zaver"};
int palette(const String& key) {
    return std::max(0, colours.indexOf(key));
}
s::Ink sectionInk(int index) {
    const s::Ink inks[]{s::intro, s::verse, s::chorus, s::bridge, s::solo, s::ending};
    return inks[index];
}
} // namespace
void Studio::selectOccurrence(int index) {
    if (index < 0 || (song.order.empty() ? index != 0 : index >= (int)song.order.size()))
        return;
    selectedOccurrence = index;
    askingRepair = soundDeckOpen = browsingVersions = false;
    int start = song.startBar(index), length = song.order.empty() ? song.bars : song.order[index].length;
    sectionDraft = song.order.empty() ? cs::verse : song.sections.at(song.order[index].section).name;
    pick({song.barFrame(start), song.barFrame(start + length)});
    view.cursor = view.selectionStart;
    triggerAsyncUpdate();
}
void Studio::tapeAction(TapeAction action, int value) {
    if (performance || selectedOccurrence < 0)
        return;
    int index = selectedOccurrence;
    song.initOrder();
    if (index >= (int)song.order.size())
        return;
    auto& o = song.order[index];
    auto& section = song.sections.at(o.section);
    String label;
    switch (action) {
    case TapeAction::split:
        if (!song.splitSection(cutBar))
            return;
        index = song.occurrenceAt(cutBar);
        label = cs::sectionSplit;
        break;
    case TapeAction::repeat:
        if (!song.repeatSection(index, value))
            return;
        index = value;
        label = cs::sectionRepeat;
        break;
    case TapeAction::detach:
        if (!song.detachSection(index))
            return;
        label = cs::sectionDetach;
        break;
    case TapeAction::restore:
    case TapeAction::resize:
        if (!song.resizeOccurrence(index, action == TapeAction::restore
                                              ? section.bars - o.crop
                                              : jlimit(1, section.bars - o.crop, value)))
            return;
        label = cs::sectionResize;
        break;
    case TapeAction::name:
        if (sectionDraft.trim().isEmpty())
            return;
        section.name = sectionDraft.trim();
        label = cs::sectionName;
        break;
    case TapeAction::colour:
        section.colour = colours[value];
        label = cs::sectionColour;
        break;
    case TapeAction::move: {
        int destination = value > index ? value - 1 : value;
        if (destination == index || !isPositiveAndBelow(destination, (int)song.order.size()))
            return;
        auto item = o;
        song.order.erase(song.order.begin() + index);
        song.order.insert(song.order.begin() + destination, item);
        song.projectOrder();
        index = destination;
        label = cs::sectionMove;
        break;
    }
    }
    selectOccurrence(index);
    reveal(view.cursor);
    savedTake.reset();
    saveSong(label);
    saveView();
    status(label);
}
void Studio::confirmRepair(bool independent) {
    askingRepair = false;
    if (independent) {
        for (int i = 0; i < (int)song.order.size(); ++i) {
            int start = song.startBar(i);
            if (selection().from < song.barFrame(start + song.order[i].length) &&
                selection().to > song.barFrame(start))
                song.detachSection(i);
        }
        saveSong(cs::sectionDetach);
    }
    selectedOccurrence = -1;
    startProject(true, true, nullptr, std::exchange(askingLoop, false));
}
void Studio::sectionDeck(Rect area) {
    auto row = [&] {
        auto part = area.removeFromTop(s::inspectorRow);
        area.removeFromTop(s::inspectorGap);
        return part;
    };
    auto add = [&](String name, Handler fn, bool enabled = true) {
        button(name, row(), std::move(fn))->setEnabled(enabled && !performance);
    };
    text(cs::sections, row(), s::workspaceTitle, s::chalk, false, true);
    if (askingRepair) {
        String name;
        int count = 0;
        for (int i = 0; i < (int)song.order.size(); ++i) {
            auto& o = song.order[i];
            int start = song.startBar(i);
            if (selection().from < song.barFrame(start + o.length) &&
                selection().to > song.barFrame(start) && song.linked(i)) {
                name = song.sections.at(o.section).name;
                count = (int)std::count_if(song.order.begin(), song.order.end(),
                                           [&](auto& v) { return v.section == o.section; });
                break;
            }
        }
        auto heading = row();
        auto summary = name + " " + cs::repeatsAt + " " + String(count) + String(u8"×");
        text(limit(skin.font(s::body), summary, heading.getWidth()), heading, s::body);
        text(cs::repairScopeHint, row(), s::caption, s::warning);
        add(count == 2 ? cs::sharedRepair : cs::repairAll, [this] { confirmRepair(false); });
        add(cs::ownRepair, [this] { confirmRepair(true); });
        add(cs::sectionCancel, [this] {
            askingRepair = askingLoop = false;
            triggerAsyncUpdate();
        });
        return;
    }
    if (selectedOccurrence < 0 || (!song.order.empty() && selectedOccurrence >= (int)song.order.size()))
        return;
    int index = selectedOccurrence, start = song.startBar(index);
    int length = song.order.empty() ? song.bars : song.order[index].length;
    int full = song.order.empty()
                   ? length
                   : song.sections.at(song.order[index].section).bars - song.order[index].crop;
    field(cs::sectionName, row(), sectionDraft);
    add(cs::sectionRename, [this] { tapeAction(TapeAction::name); });
    combo(cs::sectionColour, row(), cs::sectionNames,
          song.order.empty() ? 1 : palette(song.sections.at(song.order[index].section).colour),
          [this](int i) { tapeAction(TapeAction::colour, i); });
    add(
        cs::sectionSplit, [this] { tapeAction(TapeAction::split); },
        cutBar > start && cutBar < start + length);
    add(cs::sectionRepeat, [this, index] { tapeAction(TapeAction::repeat, index + 1); });
    add(cs::sectionDetach, [this] { tapeAction(TapeAction::detach); }, song.linked(index));
    add(cs::sectionRestore, [this] { tapeAction(TapeAction::restore); }, length < full);
    text(String(length) + cs::outOf + String(full) + " " + cs::totalBars, row(), s::body);
}
void Studio::drawSections(Graphics& g) {
    auto axis = sectionStrip.withTrimmedLeft(s::trackHead);
    Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(axis);
    auto draw = [&](int i, int bar, int length, int full, const String& name, const String& colour,
                    bool linked) {
        int a = pixelAt(song.barFrame(bar)), b = pixelAt(song.barFrame(bar + length));
        auto box = axis.withLeft(std::max(axis.getX(), a))
                       .withRight(std::min(axis.getRight(), b))
                       .reduced(s::hairline);
        if (box.isEmpty())
            return;
        auto ink = sectionInk(palette(colour));
        g.setColour(skin.colour(ink).withAlpha(selectedOccurrence == i ? .28f : .14f));
        g.fillRect(box);
        g.setColour(skin.colour(ink));
        g.fillRect(box.withWidth(s::stroke));
        if (selectedOccurrence == i)
            g.drawRect(box, s::stroke);
        g.setFont(skin.font(s::body, false, true));
        if (linked && box.getWidth() > s::icon + s::gap) {
            auto badge = box.removeFromRight(s::icon + s::grid)
                             .withSizeKeepingCentre(s::icon, s::icon)
                             .reduced(s::grid);
            g.drawRect(badge.translated(-s::grid / 2, -s::grid / 2), s::stroke);
            g.setColour(skin.colour(s::background));
            g.fillRect(badge.translated(s::grid / 2, s::grid / 2));
            g.setColour(skin.colour(ink));
            g.drawRect(badge.translated(s::grid / 2, s::grid / 2), s::stroke);
        }
        String duration = String(length) + (length < full ? cs::outOf + String(full) : String{});
        g.drawFittedText(name + "   " + duration, box.reduced(s::grid, 0), Justification::centredLeft, 1);
    };
    int bar = 0;
    if (song.order.empty())
        draw(0, 0, song.bars, song.bars, cs::verse, "sloka", false);
    for (int i = 0; i < (int)song.order.size(); ++i) {
        const auto& o = song.order[i];
        const auto& sec = song.sections.at(o.section);
        bool repeated = std::any_of(song.order.begin(), song.order.begin() + i,
                                    [&](auto& prior) { return prior.section == o.section; });
        draw(i, bar, o.length, sec.bars - o.crop, sec.name, sec.colour, repeated);
        bar += o.length;
    }
    bar = 0;
    for (auto& o : song.order) {
        bar += o.length;
        int hidden = song.sections.at(o.section).bars - o.crop - o.length;
        if (!hidden)
            continue;
        auto stripe =
            axis.withLeft(pixelAt(song.barFrame(bar))).withRight(pixelAt(song.barFrame(bar + hidden)));
        stripe = stripe.removeFromBottom(s::grid * 2).getIntersection(axis);
        Graphics::ScopedSaveState clip(g);
        g.reduceClipRegion(stripe);
        g.setColour(skin.colour(s::panel));
        g.fillRect(stripe);
        g.setColour(skin.colour(sectionInk(palette(song.sections.at(o.section).colour))));
        for (int x = stripe.getX() - stripe.getHeight(); x < stripe.getRight(); x += s::grid)
            g.drawLine((float)x, (float)stripe.getBottom(), (float)(x + stripe.getHeight()),
                       (float)stripe.getY(), s::hairline);
    }
    if (dragged && (drag == Drag::tapeEdge || drag == Drag::tapeMove)) {
        int bar = targetBar;
        if (drag == Drag::tapeMove) {
            const int at = sectionInsertion();
            bar = at == 0 ? 0 : at >= int(song.order.size()) ? song.bars : song.startBar(at);
        }
        const int x = pixelAt(song.barFrame(bar));
        g.setColour(skin.colour(copyingSection ? s::ready : s::chalk));
        g.fillRect(x - 1, axis.getY(), s::stroke, axis.getHeight());
        Path marker;
        const float y = float(axis.getY());
        marker.addTriangle(float(x - 6), y, float(x + 6), y, float(x), y + 8);
        g.fillPath(marker);
    }
}
void Studio::sectionDown(const MouseEvent& e) {
    Frame at = frameAt(e.x);
    int bar = (int)(song.grid.beatAt(at) / song.grid.beats);
    cutBar = bar + (at - song.barFrame(bar) >= song.barFrame(bar + 1) - at);
    int index = song.order.empty() ? 0 : song.occurrenceAt(bar);
    int prior = cutBar > 0 ? song.occurrenceAt(cutBar - 1) : -1;
    bool edge = std::abs(e.x - pixelAt(song.barFrame(cutBar))) <= s::grid && prior >= 0 &&
                song.startBar(prior) + song.order[prior].length == cutBar;
    if (edge)
        index = prior;
    if (index < 0 || bar > song.bars)
        return;
    selectOccurrence(index);
    dragged = false;
    copyingSection = e.mods.isCtrlDown() || e.mods.isCommandDown();
    drag = edge && !copyingSection ? Drag::tapeEdge : Drag::tapeMove;
    targetBar = cutBar;
    if (e.mods.isPopupMenu()) {
        drag = Drag::none;
        PopupMenu menu;
        menu.addItem(1, cs::sectionRestore);
        menu.addItem(2, cs::sectionDetach, song.linked(index));
        Component::SafePointer<Studio> safe(this);
        menu.showMenuAsync(PopupMenu::Options{}.withTargetComponent(this), [safe, index](int action) {
            if (safe && safe->selectedOccurrence == index && action)
                safe->tapeAction(action == 1 ? TapeAction::restore : TapeAction::detach);
        });
    }
}
} // namespace rocker
