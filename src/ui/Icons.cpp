#include "Icons.h"
#include <RockerIconsData.h>
#include <map>

namespace rocker {
void paintIcon(juce::Graphics& g, Icon icon, juce::Colour ink, juce::Rectangle<float> bounds) {
    if (icon == Icon::none)
        return;
    if (icon >= Icon::drum && icon <= Icon::keyboard) {
        juce::Graphics::ScopedSaveState save(g);
        const float side = std::min(bounds.getWidth(), bounds.getHeight());
        g.addTransform(juce::AffineTransform::scale(side / 24.f)
                           .translated(bounds.getCentreX() - side / 2, bounds.getCentreY() - side / 2));
        g.setColour(ink);
        auto line = [&](float x, float y, float endX, float endY) {
            g.drawLine(x, y, endX, endY, 1.8f);
        };
        if (icon == Icon::keyboard) {
            g.drawRoundedRectangle(2.f, 4.f, 20.f, 16.f, 2.f, 1.6f);
            for (float x : {7.f, 12.f, 17.f}) {
                line(x, 5, x, 20);
                if (x != 12)
                    g.fillRect(x - 1.5f, 4.f, 3.f, 9.f);
            }
        } else if (icon == Icon::drum) {
            g.drawEllipse(3.f, 7.f, 18.f, 6.f, 1.7f);
            line(3, 10, 3, 18);
            line(21, 10, 21, 18);
            line(3, 18, 12, 21);
            line(21, 18, 12, 21);
            line(8, 13, 8, 19);
            line(16, 13, 16, 19);
            line(4, 2, 11, 9);
            line(20, 2, 14, 8);
        } else if (icon == Icon::microphone) {
            g.drawRoundedRectangle(8.f, 2.f, 8.f, 13.f, 4.f, 1.8f);
            juce::Path arc;
            arc.addCentredArc(12, 11, 8, 7, 0, juce::MathConstants<float>::halfPi,
                              3 * juce::MathConstants<float>::halfPi, true);
            g.strokePath(arc, juce::PathStrokeType(1.8f));
            line(12, 18, 12, 22);
            line(8, 22, 16, 22);
        } else if (icon == Icon::guitar) {
            juce::Path body;
            body.startNewSubPath(3, 14);
            body.cubicTo(5, 11, 7, 13, 8, 10);
            body.cubicTo(10, 5, 19, 14, 14, 16);
            body.cubicTo(11, 17, 13, 19, 10, 21);
            body.cubicTo(5, 24, 0, 19, 3, 14);
            g.strokePath(body, juce::PathStrokeType(1.8f));
            line(12, 12, 21, 3);
            g.fillEllipse(18.f, 1.f, 5.f, 5.f);
            g.fillEllipse(7.f, 13.f, 4.f, 4.f);
        } else if (icon == Icon::bass) {
            line(8, 18, 8, 6);
            line(8, 6, 20, 3);
            line(20, 3, 20, 15);
            g.fillEllipse(2.f, 16.f, 7.f, 5.f);
            g.fillEllipse(14.f, 13.f, 7.f, 5.f);
        } else {
            for (int i = 0; i < 5; ++i) {
                const float h = i == 2 ? 10.f : i % 2 ? 6.f : 3.f;
                line(4 + 4 * i, 12 - h, 4 + 4 * i, 12 + h);
            }
        }
        return;
    }
    if (icon == Icon::help) {
        juce::Graphics::ScopedSaveState save(g);
        const float side = std::min(bounds.getWidth(), bounds.getHeight());
        g.addTransform(juce::AffineTransform::scale(side / 24.f)
                           .translated(bounds.getCentreX() - side / 2, bounds.getCentreY() - side / 2));
        g.setColour(ink);
        g.drawEllipse(2, 2, 20, 20, 2);
        juce::Path hook;
        hook.startNewSubPath(9, 9);
        hook.cubicTo(9, 5, 15, 5, 15, 9);
        hook.cubicTo(15, 11.5f, 12, 11, 12, 14);
        g.strokePath(hook, juce::PathStrokeType(2));
        g.fillEllipse(10.8f, 16, 2.4f, 2.4f);
        return;
    }
    if (icon == Icon::tools) {
        g.setColour(ink);
        const float side = std::min(bounds.getWidth(), bounds.getHeight());
        const float cell = side * .38f;
        for (int i = 0; i < 4; ++i) {
            const float x = bounds.getCentreX() + (i % 2 ? .27f : -.27f) * side;
            const float y = bounds.getCentreY() + (i / 2 ? .27f : -.27f) * side;
            g.drawRoundedRectangle(x - cell / 2, y - cell / 2, cell, cell, side * .08f, side * .075f);
        }
        return;
    }
    using namespace RockerIconsData;
    static constexpr const char* names[]{
        "", "house_svg", "lightbulb_svg", "circledot_svg", "scissors_svg", "slidershorizontal_svg",
        "timer_svg", "gauge_svg", "cable_svg", "play_svg", "square_svg", "skipback_svg",
        "maximize_svg", "panelrightclose_svg", "panelrightopen_svg", "minus_svg", "plus_svg",
        "circlecheck_svg", "arrowup_svg", "arrowdown_svg", "send_svg"
    };
    static std::map<std::pair<Icon, juce::uint32>, std::unique_ptr<juce::Drawable>> cache;
    auto [entry, fresh] = cache.try_emplace({icon, ink.getARGB()});
    if (fresh) {
        int bytes = 0;
        const char* data = getNamedResource(names[static_cast<size_t>(icon)], bytes);
        if (data != nullptr) {
            auto svg = juce::String::fromUTF8(data, bytes).replace("currentColor", "#000000");
            entry->second = juce::Drawable::createFromSVGString(svg);
            if (entry->second)
                entry->second->replaceColour(juce::Colours::black, ink);
        }
    }
    if (entry->second)
        entry->second->drawWithin(g, bounds, juce::RectanglePlacement::centred, 1.f);
}
} // namespace rocker
