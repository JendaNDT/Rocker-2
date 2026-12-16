#pragma once
#include "Studio.h"

namespace rocker {
// A sibling of the page controls. Rebuilding the transport or moving between
// pages must not discard the instructions being followed in the small view.
class Guide final : public juce::Component {
  public:
    explicit Guide(const Theme&);
    void open(const juce::String& id, bool small);
    void close();
    void place();
    bool coversStudio() const { return !compact; }
    bool keyPressed(const juce::KeyPress&) override;
    void resized() override;
    void paint(juce::Graphics&) override;
    void lookAndFeelChanged() override;

  private:
    struct Chapter {
        juce::String section, title, id, index;
        juce::StringArray paragraphs;
    };
    struct Link final : juce::Button {
        Link(const Theme&, juce::String, bool topic = false);
        void paintButton(juce::Graphics&, bool, bool) override;
        const Theme& theme;
        bool inList;
    };
    struct Article final : juce::Component {
        explicit Article(const Theme& theme) : skin(theme) {}
        void layout(const Chapter&, int width, int size);
        void paint(juce::Graphics&) override;
        struct Block {
            juce::TextLayout text;
            juce::Rectangle<int> area;
            int number = 0;
            bool tip = false;
        };
        const Theme& skin;
        std::vector<Block> blocks;
    };
    void filter();
    void select(int chapter);
    void paginate(int direction);
    void typeset();
    const Theme& skin;
    std::vector<Chapter> chapters;
    std::vector<int> matches;
    int current = 0;
    bool compact = false, large = false, left = false;
    juce::Component::SafePointer<juce::Component> returnFocus;
    ThemedEditor search;
    Link clear, resizeText, resizePanel, movePanel, dismiss, previous, next;
    juce::OwnedArray<Link> topics;
    juce::OwnedArray<juce::Label> groups;
    juce::Component contents;
    Article article;
    juce::Viewport menu, reader;
};
} // namespace rocker
