#pragma once

#include "Audio/AudioCaptureManager.h"
#include "Audio/CaptureTypes.h"
#include "AudioMeter.h"
#include "MediaToolsView.h"
#include "PluginProcessor.h"
#include "Theme.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <vector>

namespace nbridge
{
class SourceTabs final : public juce::Component,
                         public juce::SettableTooltipClient
{
public:
    SourceTabs();

    void setSource (CaptureSource source, juce::NotificationType notification);
    CaptureSource getSource() const noexcept { return selected; }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;

    std::function<void (CaptureSource)> onSourceChanged;

private:
    void choose (CaptureSource source);
    CaptureSource selected = CaptureSource::SystemAudio;
    int hoverIndex = -1;
};

class SourceSelector final : public juce::Component,
                             public juce::SettableTooltipClient
{
public:
    SourceSelector();

    void setMode (CaptureSource source);
    void setDevices (const std::vector<AudioDeviceInfo>& items,
                     const juce::String& selectedId,
                     const juce::String& fallbackName);
    void setApplications (const std::vector<ApplicationInfo>& items,
                          uint32_t selectedPid,
                          const juce::String& selectedPath,
                          const juce::String& fallbackName);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

    std::function<void()> onBeforeOpen;
    std::function<void()> onOpenPicker;
    std::function<void (const AudioDeviceInfo&)> onDeviceSelected;
    std::function<void (const ApplicationInfo&)> onApplicationSelected;

private:
    CaptureSource mode = CaptureSource::SystemAudio;
    std::vector<AudioDeviceInfo> devices;
    std::vector<ApplicationInfo> applications;
    juce::String displayName;
    juce::String displayDetail;
    juce::Image displayIcon;
    bool hovering = false;
};

class SourcePickerPanel final : public juce::Component,
                                private juce::ListBoxModel
{
public:
    SourcePickerPanel();

    void setContent (CaptureSource newMode,
                     const std::vector<AudioDeviceInfo>& newDevices,
                     const juce::String& selectedDeviceId,
                     const std::vector<ApplicationInfo>& newApplications,
                     uint32_t selectedApplicationPid,
                     const juce::String& selectedApplicationPath,
                     const juce::String& applicationFallbackName);
    void setLoading (bool isLoading);
    void setError (const juce::String& message);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;

    std::function<void()> onClose;
    std::function<void()> onRefresh;
    std::function<void (const AudioDeviceInfo&)> onDeviceSelected;
    std::function<void (const ApplicationInfo&)> onApplicationSelected;

private:
    int getNumRows() override;
    void paintListBoxItem (int rowNumber, juce::Graphics&, int width, int height,
                           bool rowIsSelected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    void chooseRow (int row);
    void updateState();

    CaptureSource mode = CaptureSource::SystemAudio;
    std::vector<AudioDeviceInfo> devices;
    std::vector<ApplicationInfo> applications;
    juce::String selectedDeviceId;
    uint32_t selectedPid = 0;
    juce::String selectedPath;
    juce::String fallbackName;
    bool loading = false;
    juce::String error;
    int selectedRow = -1;
    int hoverRow = -1;

    juce::Label subtitleLabel;
    juce::Label statusLabel;
    juce::ListBox list;
    juce::TextButton refreshButton { "Refresh" };
    juce::TextButton closeButton { "Close" };
    juce::Rectangle<int> card;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SourcePickerPanel)
};

class RefreshButton final : public juce::Component,
                            public juce::SettableTooltipClient
{
public:
    RefreshButton();

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

    std::function<void()> onClick;

private:
    bool hovering = false;
};

class SettingsLink final : public juce::Component,
                           public juce::SettableTooltipClient
{
public:
    SettingsLink();

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

    std::function<void()> onClick;

private:
    bool hovering = false;
};

// Toggle whose interactive (and highlighted) area is only the switch itself;
// the setting name beside it is plain text.
class SwitchToggle final : public juce::ToggleButton
{
public:
    static constexpr int switchWidth = 40;
    static constexpr int switchHeight = 22;

    juce::Rectangle<int> getSwitchBounds() const noexcept
    {
        return { getWidth() - switchWidth, (getHeight() - switchHeight) / 2, switchWidth, switchHeight };
    }

    bool hitTest (int x, int y) override { return getSwitchBounds().contains (x, y); }
    void mouseMove (const juce::MouseEvent& event) override { juce::ToggleButton::mouseMove (event); repaint(); }

private:
    void paintButton (juce::Graphics&, bool highlighted, bool down) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

    // A click or a state change must never leave the hover outline behind:
    // it is hidden until the pointer leaves the switch and enters it again.
    bool outlineHiddenUntilExit = false;
};

class SettingsPanel final : public juce::Component
{
public:
    explicit SettingsPanel (NBridgeAudioProcessor& processor);
    ~SettingsPanel() override;

    void refresh();
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void visibilityChanged() override;
    bool keyPressed (const juce::KeyPress&) override;

    // Closes any open drop-down list so none can outlive the panel.
    void dismissPopups();

    std::function<void()> onClose;

private:
    NBridgeAudioProcessor& processor;
    juce::Rectangle<float> cardBounds;
    juce::ComboBox sampleRateBox;
    juce::ComboBox bufferBox;
    SwitchToggle autoReconnect;
    juce::TextButton closeButton;
    juce::Label diagnostics;
    bool updating = false;

    // ComboBox does not repaint itself on hover, so the panel listens to its
    // own children and repaints them when the pointer enters or leaves.
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
};

class SocialButton final : public juce::Component,
                           public juce::SettableTooltipClient
{
public:
    enum class Kind { Telegram, YouTube, SoundCloud, GitHub };

    SocialButton (Kind kind, juce::String url);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override { activate(); }
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

    void activate();
    const juce::String& getURL() const noexcept { return url; }

    std::function<void (const juce::String&)> onOpen;

private:
    Kind kind;
    juce::String url;
    bool hovering = false;
};

class PageTabs final : public juce::Component
{
public:
    PageTabs();

    void setPage (int page, juce::NotificationType notification);
    int getPage() const noexcept { return selected; }

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

    std::function<void (int)> onPageChanged;

private:
    int selected = 0;
    int hoverIndex = -1;
};

class BrandPanel final : public juce::Component
{
public:
    BrandPanel();

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    bool keyPressed (const juce::KeyPress&) override;

    std::function<void()> onClose;

private:
    juce::Image logoImage;
    juce::Rectangle<float> cardBounds;
    juce::Rectangle<int> logoBounds;
    juce::Rectangle<int> captionBounds;
    SocialButton telegram { SocialButton::Kind::Telegram, "https://t.me/ny1u2007" };
    SocialButton youtube { SocialButton::Kind::YouTube, "https://youtube.com/@ny1u" };
    SocialButton soundcloud { SocialButton::Kind::SoundCloud, "https://soundcloud.com/ny1u" };
    SocialButton github { SocialButton::Kind::GitHub, "https://github.com/ny1u" };
};

class GainSlider final : public juce::Slider,
                         private juce::Timer,
                         public theme::SliderHoverSource
{
public:
    GainSlider();

    float getHoverGlow() const noexcept override { return glow; }

private:
    bool isOverThumb (juce::Point<float> position);

    void mouseEnter (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void timerCallback() override;

    float glow = 0.0f;
    float target = 0.0f;
};

class MainView final : public juce::Component,
                       private juce::Timer
{
public:
    explicit MainView (NBridgeAudioProcessor& processor);
    ~MainView() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;

private:
    void timerCallback() override;
    void updateInterface();
    void refreshDevices();
    void refreshApplications();
    void refreshActiveSource();
    void openSourcePicker();
    void updateSourcePicker();
    void changeSource (CaptureSource source);
    void toggleCapture();
    void applySelectionChange (const std::function<void()>& apply);
    void updateNotice();
    void showPage (int newPage);

    struct Layout
    {
        juce::Rectangle<int> title, status, pages, headerDivider;
        juce::Rectangle<int> tabs, selector, refresh, notice;
        juce::Rectangle<int> monitorLabel, meter;
        juce::Rectangle<int> gainDivider, gainLabel, gainSlider;
        juce::Rectangle<int> capture, settings, version, mediaTools;
    };

    Layout computeLayout() const;
    bool hasRecentSignal() const noexcept;

    NBridgeAudioProcessor& processor;

    SourceTabs sourceTabs;
    SourceSelector sourceSelector;
    SourcePickerPanel sourcePicker;
    RefreshButton refreshButton;
    AudioMeter audioMeter;
    GainSlider gainSlider;
    juce::TextButton captureButton;
    SettingsLink settingsLink;
    SettingsPanel settingsPanel;
    PageTabs pageTabs;
    MediaToolsView mediaTools;
    BrandPanel brandPanel;
    juce::Label noticeLabel;

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> gainAttachment;

    std::vector<AudioDeviceInfo> devices;
    std::vector<ApplicationInfo> applications;
    juce::ThreadPool applicationRefreshPool { 1 };
    bool applicationRefreshInFlight = false;

    bool brandHover = false;
    int64_t lastSignalTime = 0;
    bool shownSignal = false;
    int page = 0;

    juce::String shownNotice;
    juce::String shownStatus;
    CaptureState shownState = CaptureState::Idle;
    CaptureSource shownSource = CaptureSource::SystemAudio;
    juce::String shownDeviceId;
    uint32_t shownApplicationPid = 0;
    int64_t lastDeviceRefresh = 0;
    int64_t lastApplicationRefresh = 0;
    int settingsRefreshCounter = 0;
    bool meterWasActive = false;
    bool shownCaptureActive = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainView)
};
} // namespace nbridge
