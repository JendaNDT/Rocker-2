#include "Guide.h"
#include <RockerGuideData.h>

namespace rocker {
using namespace juce;
namespace s = style;
namespace {
constexpr int sidebar = 344, header = 72, footer = 68;
String normalise(const String& text) {
    return text.toLowerCase().replaceCharacters(String(u8"áčďéěíňóřšťúůýžÁČĎÉĚÍŇÓŘŠŤÚŮÝŽ"),
                                                "acdeeinorstuuyzacdeeinorstuuyz");
}
String heading(const String& text) {
    return text.toUpperCase().replaceCharacters(String(u8"áčďéěíňóřšťúůýž"), String(u8"ÁČĎÉĚÍŇÓŘŠŤÚŮÝŽ"));
}
} // namespace

String Studio::guideTopic() const {
    switch (page) {
    case Page::device:
    case Page::tone:
    case Page::inputs:
        return "setup";
    case Page::live:
        return "live";
    case Page::amp:
        return "amp";
    case Page::tuner:
    case Page::customTuning:
        return "tune";
    case Page::diagnostics:
        return "diagnostics";
    case Page::metronome:
        return "metro";
    case Page::ideas:
        return "ideas";
    case Page::drums:
        return "drums";
    case Page::midi:
        return "midi";
    case Page::newProject:
        return "new";
    case Page::trackSettings:
        return "tracks";
    case Page::rescue:
        return "rescue";
    case Page::remap:
        return "transfer";
    case Page::tools: {
        const char* ids[]{"prep", "comp", "patterns", "effects", "practice", "lyrics"};
        return projectDir == File{} ? "prep" : ids[tools.tab];
    }
    case Page::project:
        if (roll)
            return "roll";
        if (view.distant)
            return "far";
        if (exporting)
            return "export";
        if (view.mixing)
            return "mix";
        if (browsingVersions)
            return "versions";
        if (view.editing)
            return selectedOccurrence >= 0 ? "sections" : "edit";
        if (isPositiveAndBelow(view.selected, int(song.tracks.size()))) {
            const auto& kind = song.tracks[view.selected].kind;
            if (kind == "keys")
                return "keys";
            if (kind == "midi")
                return "midi";
            if (soundDeckOpen)
                return kind == "kytara" ? "amp" : "voice";
        }
        return "record";
    case Page::home:
        return "start";
    }
    return "start";
}
void Studio::openGuide(bool firstSteps) {
    if (!guide) {
        guide = std::make_unique<Guide>(skin);
        addChildComponent(*guide);
        guide->setAlwaysOnTop(true);
    }
    guide->open(firstSteps ? String("start") : guideTopic(),
                (performance && performance->recording) || bool(ideaRecording) || bool(waiting));
}

Guide::Link::Link(const Theme& themeIn, String label, bool topic)
    : Button(label), theme(themeIn), inList(topic) {
    setWantsKeyboardFocus(true);
}
void Guide::Link::paintButton(Graphics& g, bool hover, bool down) {
    auto bounds = getLocalBounds();
    auto active = getToggleState();
    if (!isEnabled())
        g.setOpacity(0.52f);
    g.setColour(theme.colour(active          ? s::accent
                             : hover || down ? s::accentSurface
                             : inList        ? s::rail
                                             : s::raised));
    g.fillRoundedRectangle(bounds.toFloat(), 7);
    if (hasKeyboardFocus(false) || !inList) {
        g.setColour(theme.colour(hasKeyboardFocus(false) ? s::accent : s::line));
        g.drawRoundedRectangle(bounds.toFloat().reduced(1), 6, hasKeyboardFocus(false) ? 2 : 1);
    }
    g.setColour(theme.colour(active ? s::onAccent : isEnabled() ? s::chalk : s::muted));
    g.setFont(theme.font(inList ? 15 : 14, false, active || !inList));
    g.drawText(getButtonText(), bounds.reduced(inList ? 12 : 4, 0),
               inList ? Justification::centredLeft : Justification::centred);
}
Guide::Guide(const Theme& theme)
    : skin(theme), clear(theme, String(u8"Vyčistit")), resizeText(theme, String(u8"Větší text")),
      resizePanel(theme, String(u8"Zmenšit")), movePanel(theme, String(u8"Doleva")),
      dismiss(theme, String(u8"Zavřít návod")), previous(theme, String(u8"Předchozí")),
      next(theme, String(u8"Další")), article(theme) {
    setName(String(u8"Nápověda Rocker 2"));
    setOpaque(true);
    setFocusContainerType(FocusContainerType::keyboardFocusContainer);
    setWantsKeyboardFocus(true);
    for (auto* b : {&clear, &resizeText, &resizePanel, &movePanel, &dismiss, &previous, &next})
        addAndMakeVisible(b);
    addAndMakeVisible(search);
    addAndMakeVisible(menu);
    addAndMakeVisible(reader);
    menu.setViewedComponent(&contents, false);
    reader.setViewedComponent(&article, false);
    for (auto* v : {&menu, &reader}) {
        v->setScrollBarsShown(true, false);
        v->setScrollBarThickness(14);
    }
    search.setName(String(u8"Hledat v návodu"));
    search.setFont(skin.font(15));
    search.setTextToShowWhenEmpty(String(u8"Hledat, třeba neslyším"), skin.colour(s::muted));
    search.onTextChange = [this] { filter(); };
    search.onEscapeKey = [this] { close(); };
    search.onReturnKey = [this] { grabKeyboardFocus(); };
    clear.onClick = [this] {
        search.setText({}, false);
        filter();
        if (search.isShowing())
            search.grabKeyboardFocus();
    };
    dismiss.onClick = [this] { close(); };
    resizeText.onClick = [this] {
        large = !large;
        resizeText.setButtonText(large ? String(u8"Menší text") : String(u8"Větší text"));
        resizeText.setName(resizeText.getButtonText());
        typeset();
    };
    resizePanel.onClick = [this] {
        compact = !compact;
        place();
    };
    movePanel.onClick = [this] {
        left = !left;
        place();
    };
    previous.onClick = [this] { paginate(-1); };
    next.onClick = [this] { paginate(1); };

    // The same Markdown file is readable on GitHub and embedded in the executable.
    String section;
    const auto source = String::fromUTF8(RockerGuideData::Navod_md, RockerGuideData::Navod_mdSize);
    for (auto line : StringArray::fromLines(source)) {
        line = line.trim();
        if (line.startsWith("# ")) {
            section = line.substring(2);
        } else if (line.startsWith("## ")) {
            chapters.push_back({section, line.substring(3), {}, {}, {}});
        } else if (!line.isEmpty() && !chapters.empty()) {
            auto& ch = chapters.back();
            if (line.startsWith("<!-- "))
                ch.id = line.substring(5).upToFirstOccurrenceOf(" ", false, false);
            else
                ch.paragraphs.add(line);
            ch.index += " " + normalise(line);
        }
    }
    for (int i = 0; i < int(chapters.size()); ++i) {
        auto& ch = chapters[i];
        ch.index += " " + normalise(ch.section + " " + ch.title);
        auto* button = topics.add(new Link(skin, ch.title, true));
        button->setName(String(u8"Kapitola ") + ch.title);
        button->onClick = [this, i] { select(i); };
        contents.addChildComponent(button);
        auto* label = groups.add(new Label({}, heading(ch.section)));
        label->setFont(skin.font(12, false, true));
        contents.addChildComponent(label);
    }
}
void Guide::open(const String& id, bool small) {
    if (!isVisible())
        returnFocus = getCurrentlyFocusedComponent();
    compact = small;
    search.setText({}, false);
    current = 0;
    for (int i = 0; i < int(chapters.size()); ++i)
        if (chapters[i].id == id)
            current = i;
    jassert(!chapters.empty() && chapters[current].id == id);
    place();
    filter();
    setVisible(true);
    toFront(true);
    if (isShowing())
        grabKeyboardFocus();
}
void Guide::close() {
    setVisible(false);
    if (returnFocus && returnFocus->isShowing())
        returnFocus->grabKeyboardFocus();
    else if (getParentComponent()->isShowing())
        getParentComponent()->grabKeyboardFocus();
    returnFocus = nullptr;
}
void Guide::place() {
    auto bounds = getParentComponent()->getLocalBounds();
    if (compact) {
        bounds = bounds.reduced(12);
        bounds = (left ? bounds.removeFromLeft(480) : bounds.removeFromRight(480))
                     .withHeight(std::min(630, getParentHeight() - 150));
    }
    movePanel.setButtonText(left ? "Doprava" : "Doleva");
    resizePanel.setButtonText(compact ? String(u8"Obsah") : String(u8"Zmenšit"));
    resizePanel.setName(resizePanel.getButtonText());
    movePanel.setName(movePanel.getButtonText());
    setBounds(bounds);
}
void Guide::filter() {
    const auto query = normalise(search.getText().trim());
    const auto words = StringArray::fromTokens(query, " ", "");
    int bestTitle = -1;
    matches.clear();
    int y = 0;
    String last;
    const int width = sidebar - 44;
    for (int i = 0; i < int(chapters.size()); ++i) {
        auto& ch = chapters[i];
        bool match = std::all_of(words.begin(), words.end(), [&](const String& word) {
            return word.isEmpty() || ch.index.contains(word);
        });
        auto group = match && ch.section != last;
        groups[i]->setVisible(group);
        topics[i]->setVisible(match);
        if (!match)
            continue;
        if (group) {
            last = ch.section;
            groups[i]->setBounds(6, y + 8, width - 6, 28);
            y += 38;
        }
        if (bestTitle < 0 && query.isNotEmpty() && normalise(ch.title).contains(query))
            bestTitle = i;
        matches.push_back(i);
        topics[i]->setBounds(0, y, width, 40);
        y += 42;
    }
    contents.setSize(width, y + 10);
    clear.setEnabled(search.getText().isNotEmpty());
    menu.setViewPosition(0, 0);
    if (query.isEmpty() && current >= 0)
        select(current);
    else if (bestTitle >= 0)
        select(bestTitle);
    else
        select(matches.empty() ? -1 : matches.front());
}
void Guide::select(int chapter) {
    current = chapter;
    auto it = std::find(matches.begin(), matches.end(), current);
    resizePanel.setEnabled(current >= 0);
    previous.setEnabled(it != matches.end() && it != matches.begin());
    next.setEnabled(it != matches.end() && it + 1 != matches.end());
    for (int i = 0; i < topics.size(); ++i)
        topics[i]->setToggleState(i == current, dontSendNotification);
    if (current >= 0) {
        auto bounds = topics[current]->getBounds();
        auto top = menu.getViewPositionY();
        if (bounds.getY() < top || bounds.getBottom() > top + menu.getHeight())
            menu.setViewPosition(0, std::max(0, bounds.getY() - 42));
    }
    reader.setViewPosition(0, 0);
    typeset();
    repaint();
}
void Guide::paginate(int direction) {
    auto it = std::find(matches.begin(), matches.end(), current);
    if (it != matches.end() && isPositiveAndBelow(int(it - matches.begin()) + direction, int(matches.size())))
        select(*(it + direction));
}
void Guide::resized() {
    auto bounds = getLocalBounds();
    for (Component* c : std::initializer_list<Component*>{&menu, &search, &clear})
        c->setVisible(!compact);
    movePanel.setVisible(compact);
    if (!compact) {
        auto side = bounds.removeFromLeft(sidebar).reduced(14, 0);
        side.removeFromTop(header);
        auto field = side.removeFromTop(40);
        clear.setBounds(field.removeFromRight(76));
        search.setBounds(field.withTrimmedRight(6));
        menu.setBounds(side.withTrimmedTop(8));
    }
    const int pad = compact ? 12 : 32;
    bounds.reduce(pad, 0);
    if (bounds.getWidth() > 1080)
        bounds = bounds.withSizeKeepingCentre(1080, bounds.getHeight());
    auto top = bounds.removeFromTop(header).reduced(0, 15);
    dismiss.setBounds(top.removeFromRight(compact ? 126 : 158));
    top.removeFromRight(8);
    resizePanel.setBounds(top.removeFromRight(compact ? 94 : 126));
    top.removeFromRight(8);
    resizeText.setBounds(top.removeFromRight(compact ? 112 : 126));
    movePanel.setBounds(top.withTrimmedRight(8));
    auto bar = bounds.removeFromBottom(footer).reduced(0, 12);
    previous.setBounds(bar.removeFromLeft(136));
    next.setBounds(bar.removeFromRight(136));
    reader.setBounds(bounds);
    typeset();
}
void Guide::lookAndFeelChanged() {
    for (auto* label : groups)
        label->setColour(Label::textColourId, skin.colour(s::muted));
    typeset();
}
void Guide::typeset() {
    article.setVisible(current >= 0);
    if (isPositiveAndBelow(current, int(chapters.size())) && reader.getWidth() > 40)
        article.layout(chapters[current], reader.getWidth() - 20, large ? 21 : 16);
}
void Guide::paint(Graphics& g) {
    auto bounds = getLocalBounds();
    g.fillAll(skin.colour(s::panel));
    if (!compact) {
        auto side = bounds.removeFromLeft(sidebar);
        g.setColour(skin.colour(s::rail));
        g.fillRect(side);
        paintIcon(g, Icon::help, skin.colour(s::accent), {24, 21, 30, 30});
        g.setColour(skin.colour(s::chalk));
        g.setFont(skin.font(22, false, true));
        g.drawText(String(u8"Nápověda"), 66, 0, 230, header, Justification::centredLeft);
        g.setFont(skin.font(14));
        g.setColour(skin.colour(s::muted));
        g.drawText(String(u8"Rocker 2   /   Návod k použití"), reader.getX(), 0, 300, header,
                   Justification::centredLeft);
    } else {
        g.setColour(skin.colour(s::accent));
        g.drawRect(bounds, 2);
    }
    g.setColour(skin.colour(s::line));
    g.drawHorizontalLine(header - 1, bounds.getX(), bounds.getRight());
    g.drawHorizontalLine(getHeight() - footer, bounds.getX(), bounds.getRight());
    g.setColour(skin.colour(s::muted));
    g.setFont(skin.font(15, false, true));
    if (current < 0) {
        g.drawFittedText(
            String(u8"Nenašel jsem žádnou kapitolu.\nZkus kratší slovo nebo klikni na Vyčistit."),
            reader.getBounds().reduced(20), Justification::centred, 4);
    } else {
        const auto pos = std::find(matches.begin(), matches.end(), current) - matches.begin();
        g.drawText(String(int(pos + 1)) + " / " + String(int(matches.size())),
                   bounds.removeFromBottom(footer), Justification::centred);
    }
}
bool Guide::keyPressed(const KeyPress& key) {
    const auto code = key.getKeyCode();
    if (code == KeyPress::escapeKey || code == KeyPress::F1Key)
        close();
    else if (code == KeyPress::rightKey || code == KeyPress::leftKey)
        paginate(code == KeyPress::rightKey ? 1 : -1);
    else if (code == KeyPress::pageDownKey || code == KeyPress::pageUpKey || code == KeyPress::downKey ||
             code == KeyPress::upKey || code == KeyPress::homeKey || code == KeyPress::endKey)
        reader.keyPressed(key);
    else if (key.getModifiers().isCommandDown() && code == 'F') {
        if (compact) {
            compact = false;
            place();
        }
        if (search.isShowing())
            search.grabKeyboardFocus();
        search.selectAll();
    }
    return true;
}

void Guide::Article::layout(const Chapter& chapter, int width, int size) {
    blocks.clear();
    int y = 22;
    auto add = [&](String line, int points, s::Ink ink, bool bold, int number = 0, bool tip = false) {
        const int x = number ? 48 : tip ? 16 : 0;
        const int w = width - x - (tip ? 16 : 0);
        AttributedString span;
        span.setWordWrap(AttributedString::byWord);
        span.setLineSpacing(4);
        span.append(line, skin.font(points, false, bold), skin.colour(ink));
        auto& block = blocks.emplace_back();
        block.text.createLayout(span, float(w));
        block.number = number;
        block.tip = tip;
        if (tip)
            y += 14;
        int height = std::max(int(std::ceil(block.text.getHeight())), number ? 32 : 0);
        block.area = {x, y, w, height};
        y += height + (tip ? 32 : 16);
    };
    add(heading(chapter.section), 13, s::accent, true);
    add(chapter.title, size + 10, s::chalk, true);
    String accessible = chapter.title;
    for (auto line : chapter.paragraphs) {
        accessible += "\n" + line;
        if (line.startsWith("> "))
            add(line.substring(2), size, s::chalk, false, 0, true);
        else if (line.getIntValue() > 0 && line.contains(". "))
            add(line.fromFirstOccurrenceOf(". ", false, false), size, s::chalk, false, line.getIntValue());
        else
            add(line, size, s::muted, false);
    }
    setTitle(chapter.title);
    setDescription(accessible);
    setSize(width, y);
    repaint();
}
void Guide::Article::paint(Graphics& g) {
    for (const auto& block : blocks) {
        if (block.number) {
            Rectangle<int> circle(0, block.area.getY(), 32, 32);
            g.setColour(skin.colour(s::accentSurface));
            g.fillEllipse(circle.toFloat());
            g.setColour(skin.colour(s::accent));
            g.setFont(skin.font(16, false, true));
            g.drawText(String(block.number), circle, Justification::centred);
        }
        if (block.tip) {
            g.setColour(skin.colour(s::accentSurface));
            g.fillRoundedRectangle(block.area.expanded(16, 12).toFloat(), 8);
        }
        block.text.draw(g, block.area.toFloat());
    }
}
} // namespace rocker
