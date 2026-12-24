#pragma once
#include "Studio.h"

namespace rocker {
// Keep timeline coordinates, hit testing and fonts in the same logical units.
class ScaledStudio final : public juce::Component {
  public:
    ScaledStudio(DeviceSystem& devices, juce::File settings, juce::File library)
        : studio(devices, settings, library) {
        viewport.setViewedComponent(&studio, false);
        viewport.setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::never);
        addAndMakeVisible(viewport);
        studio.scaleChanged = [this] { resized(); };
        setSize(style::minWidth, style::minHeight);
    }

    void resized() override {
        if (getWidth() <= 0 || getHeight() <= 0)
            return;
        viewport.setBounds(getLocalBounds());
        const int percent = studio.scalePercent();
        const float factor = percent ? percent / 100.f :
            std::min({1.f, getWidth() / float(style::minWidth), getHeight() / float(style::minHeight)});
        const int bar = viewport.getScrollBarThickness();
        bool horizontal = juce::roundToInt(style::minWidth * factor) > getWidth();
        bool vertical = juce::roundToInt(style::minHeight * factor) > getHeight() - (horizontal ? bar : 0);
        horizontal |= juce::roundToInt(style::minWidth * factor) > getWidth() - (vertical ? bar : 0);
        studio.setTransform(juce::AffineTransform::scale(factor));
        studio.setSize(std::max(style::minWidth, int((getWidth() - (vertical ? bar : 0)) / factor)),
                       std::max(style::minHeight, int((getHeight() - (horizontal ? bar : 0)) / factor)));
    }

    Studio studio;

  private:
    juce::Viewport viewport;
};
} // namespace rocker
