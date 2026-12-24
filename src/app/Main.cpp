#include "ui/ScaledStudio.h"
#include "ui/Strings.h"

namespace rocker {
class Window final : public juce::DocumentWindow {
  public:
    Window(DeviceSystem& devices)
        : DocumentWindow(cs::app, style::background.get(juce::Desktop::getInstance().isDarkModeActive()),
                         allButtons) {
        setUsingNativeTitleBar(true);
        setResizable(true, false);
        setResizeLimits(960, 540, style::maxWindow, style::maxWindow);
        auto library = juce::File::getSpecialLocation(juce::File::userHomeDirectory)
                           .getChildFile("Rocker 2").getChildFile("Skladby");
        content = new ScaledStudio(devices, Settings::location(), library);
        setContentOwned(content, true);
        centreWithSize(getWidth(), getHeight());
        setVisible(true);
        content->studio.grabKeyboardFocus();
    }
    void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    void close(std::function<void()> quit) {
        toFront(true);
        content->studio.requestClose(std::move(quit));
    }

  private:
    ScaledStudio* content = nullptr;
};
class Application final : public juce::JUCEApplication {
  public:
    const juce::String getApplicationName() override { return cs::app; }
    const juce::String getApplicationVersion() override { return ROCKER_VERSION; }
    bool moreThanOneInstanceAllowed() override { return false; }
    void initialise(const juce::String&) override {
        devices = nativeDevices();
        window = std::make_unique<Window>(*devices);
    }
    void systemRequestedQuit() override {
        if (window)
            window->close([] { quit(); });
        else
            quit();
    }
    void shutdown() override {
        window.reset();
        devices.reset();
    }

  private:
    std::unique_ptr<DeviceSystem> devices;
    std::unique_ptr<Window> window;
};
} // namespace rocker
START_JUCE_APPLICATION(rocker::Application)
