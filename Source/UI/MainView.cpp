#include "MainView.h"

#include "NBridgeAssets.h"
#include "UserSettings.h"
#if JUCE_WINDOWS
#include "Audio/ProcessLoopback.h"
#endif
#include "Windows/ApplicationEnumerator.h"
#include "Windows/AudioDeviceManager.h"

#include <algorithm>
#include <cmath>

#ifndef NBRIDGE_VERSION
 #define NBRIDGE_VERSION "1.1.0"
#endif

namespace nbridge
{
namespace
{
#if JUCE_MAC
 #define NBRIDGE_AUDIO_TEXT(win, mac) mac
#else
 #define NBRIDGE_AUDIO_TEXT(win, mac) win
#endif
constexpr int signalHoldMs = 1500;
constexpr float signalThreshold = 1.0e-4f; // about -80 dBFS

// JUCE's String(const char*) treats input as ASCII, so non-ASCII glyphs in
// narrow literals must be created from code points to survive any compiler
// source-charset setting.
juce::String dot()    { return juce::String::charToString ((juce::juce_wchar) 0x00B7); }
juce::String emDash() { return juce::String::charToString ((juce::juce_wchar) 0x2014); }

juce::Colour stateColour (CaptureState state)
{
    switch (state)
    {
        case CaptureState::Capturing:    return theme::green;
        case CaptureState::Starting:     return theme::amber;
        case CaptureState::Reconnecting: return theme::amber;
        case CaptureState::Error:        return theme::red;
        case CaptureState::Unsupported:  return theme::red;
        case CaptureState::Idle:         break;
    }

    return theme::mutedText;
}

void drawSectionLabel (juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& text)
{
    g.setColour (theme::text);
    g.setFont (theme::font (15.0f));
    g.drawText (text, bounds, juce::Justification::centredLeft, false);
}

void drawChevron (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour colour)
{
    juce::Path path;
    path.startNewSubPath (area.getX(), area.getY());
    path.lineTo (area.getCentreX(), area.getBottom());
    path.lineTo (area.getRight(), area.getY());

    g.setColour (colour);
    g.strokePath (path, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved,
                                              juce::PathStrokeType::rounded));
}

void drawDisplayIcon (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour colour)
{
    const auto screen = area.withTrimmedBottom (area.getHeight() * 0.22f);
    g.setColour (colour);
    g.drawRoundedRectangle (screen, 2.5f, 1.4f);
    g.fillRect (screen.getCentreX() - 3.0f, screen.getBottom(), 6.0f, 3.0f);
    g.fillRoundedRectangle (screen.getCentreX() - 7.0f, screen.getBottom() + 3.0f,
                            14.0f, 1.8f, 0.9f);
}

void drawWindowIcon (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour colour)
{
    g.setColour (colour);
    g.drawRoundedRectangle (area, 2.5f, 1.4f);
    g.fillRoundedRectangle (area.getX() + 1.2f, area.getY() + 1.2f,
                            area.getWidth() - 2.4f, area.getHeight() * 0.26f, 1.2f);
    g.fillEllipse (area.getX() + 4.0f, area.getY() + 4.0f, 1.8f, 1.8f);
    g.fillEllipse (area.getX() + 7.5f, area.getY() + 4.0f, 1.8f, 1.8f);
}

void drawGearIcon (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour colour,
                   juce::Colour holeColour)
{
    const auto centre = area.getCentre();
    const auto outer = area.getWidth() * 0.5f;
    const auto inner = outer * 0.62f;
    constexpr int teeth = 8;

    juce::Path gear;
    for (int i = 0; i < teeth * 2; ++i)
    {
        const auto angle = -juce::MathConstants<float>::halfPi
                         + static_cast<float> (i) * juce::MathConstants<float>::pi
                             / static_cast<float> (teeth);
        const auto radius = (i % 2 == 0) ? outer : inner;
        const auto x = centre.x + std::cos (angle) * radius;
        const auto y = centre.y + std::sin (angle) * radius;

        if (i == 0)
            gear.startNewSubPath (x, y);
        else
            gear.lineTo (x, y);
    }
    gear.closeSubPath();

    g.setColour (colour);
    g.fillPath (gear);

    g.setColour (holeColour);
    g.fillEllipse (centre.x - outer * 0.26f, centre.y - outer * 0.26f,
                   outer * 0.52f, outer * 0.52f);
}

juce::String formatFrames (uint64_t frames)
{
    if (frames >= 1000000)
        return juce::String (static_cast<double> (frames) / 1000000.0, 2) + "M";

    if (frames >= 1000)
        return juce::String (static_cast<double> (frames) / 1000.0, 1) + "k";

    return juce::String (static_cast<int64_t> (frames));
}
} // namespace

//==============================================================================
SourceTabs::SourceTabs()
{
    setWantsKeyboardFocus (true);
    setTooltip (NBRIDGE_AUDIO_TEXT("Choose what nBridge captures: all Windows playback or one application", "Capture system audio or one application"));
}

void SourceTabs::setSource (CaptureSource source, juce::NotificationType notification)
{
    if (selected == source)
        return;

    selected = source;
    repaint();

    if (notification != juce::dontSendNotification && onSourceChanged != nullptr)
        onSourceChanged (source);
}

void SourceTabs::choose (CaptureSource source)
{
    setSource (source, juce::sendNotificationSync);
}

void SourceTabs::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (theme::panel);
    g.fillRoundedRectangle (bounds, 3.0f);

    const auto inner = bounds.reduced (3.0f);
    const auto half = inner.getWidth() * 0.5f;

    for (int index = 0; index < 2; ++index)
    {
        auto segment = index == 0
            ? inner.withWidth (half)
            : inner.withTrimmedLeft (half);

        const auto isSelected = (index == 0 && selected == CaptureSource::SystemAudio)
                             || (index == 1 && selected == CaptureSource::Application);

        if (isSelected)
        {
            g.setColour (theme::activeTab);
            g.fillRoundedRectangle (segment, 3.0f);
        }
        else if (hoverIndex == index)
        {
            g.setColour (theme::text.withAlpha (0.05f));
            g.fillRoundedRectangle (segment, 3.0f);
        }

        g.setColour (hoverIndex == index ? juce::Colours::white : isSelected ? theme::accentBright : theme::text);
        g.setFont (theme::font (14.5f));
        g.drawText (index == 0 ? "System Audio" : "Application",
                    segment, juce::Justification::centred, false);
    }
}

void SourceTabs::mouseDown (const juce::MouseEvent& event)
{
    grabKeyboardFocus();
    choose (event.x < getWidth() / 2 ? CaptureSource::SystemAudio : CaptureSource::Application);
}

void SourceTabs::mouseMove (const juce::MouseEvent& event)
{
    const auto index = event.x < getWidth() / 2 ? 0 : 1;
    if (index != hoverIndex)
    {
        hoverIndex = index;
        repaint();
    }
}

void SourceTabs::mouseExit (const juce::MouseEvent&)
{
    if (hoverIndex >= 0)
    {
        hoverIndex = -1;
        repaint();
    }
}

bool SourceTabs::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::leftKey)
    {
        choose (CaptureSource::SystemAudio);
        return true;
    }

    if (key == juce::KeyPress::rightKey)
    {
        choose (CaptureSource::Application);
        return true;
    }

    if (key == juce::KeyPress::spaceKey || key == juce::KeyPress::returnKey)
    {
        choose (selected == CaptureSource::SystemAudio
                    ? CaptureSource::Application
                    : CaptureSource::SystemAudio);
        return true;
    }

    return false;
}

//==============================================================================
SourceSelector::SourceSelector()
{
    setTooltip ("Select the playback device or the application to capture");
}

void SourceSelector::setMode (CaptureSource source)
{
    if (mode == source)
        return;

    mode = source;
    displayName = source == CaptureSource::SystemAudio
        ? NBRIDGE_AUDIO_TEXT("Default Windows output", "System audio")
        : "Select an application";
    displayDetail = source == CaptureSource::SystemAudio
        ? NBRIDGE_AUDIO_TEXT("Follows the Windows default device", "Excludes this host")
        : "Choose an app with active audio";
    displayIcon = {};
    repaint();
}

void SourceSelector::setDevices (const std::vector<AudioDeviceInfo>& items,
                                 const juce::String& selectedId,
                                 const juce::String& fallbackName)
{
    devices = items;
    mode = CaptureSource::SystemAudio;

    if (selectedId.isEmpty())
    {
        displayName = NBRIDGE_AUDIO_TEXT("Default Windows output", "System audio");
        displayDetail = NBRIDGE_AUDIO_TEXT("Follows the Windows default device", "Excludes this host");
    }
    else
    {
        const auto found = std::find_if (devices.begin(), devices.end(),
                                         [&selectedId] (const auto& device)
                                         {
                                             return device.id == selectedId;
                                         });

        if (found != devices.end())
        {
            displayName = found->name;
            displayDetail = found->detail;
            if (found->isDefault)
                displayDetail = NBRIDGE_AUDIO_TEXT("Windows default ", "Default ") + dot() + " " + displayDetail;
        }
        else
        {
            displayName = fallbackName.isNotEmpty() ? fallbackName : "Unavailable device";
            displayDetail = "The selected device is not available " + emDash() + " choose another";
        }
    }

    displayIcon = {};
    repaint();
}

void SourceSelector::setApplications (const std::vector<ApplicationInfo>& items,
                                      uint32_t selectedPid,
                                      const juce::String& selectedPath,
                                      const juce::String& fallbackName)
{
    applications = items;
    mode = CaptureSource::Application;

    const auto found = std::find_if (applications.begin(), applications.end(),
                                     [selectedPid, &selectedPath] (const auto& app)
                                     {
                                         if (selectedPid != 0 && app.pid == selectedPid)
                                             return true;

                                         return selectedPath.isNotEmpty()
                                             && app.executablePath.equalsIgnoreCase (selectedPath);
                                     });

    if (found != applications.end())
    {
        displayName = found->name;
        displayDetail = (found->hasActiveAudio ? "Playing audio " + dot() + " " : juce::String())
                      + juce::File (found->executablePath).getFileName();
        displayIcon = found->icon;
    }
    else
    {
        displayName = fallbackName.isNotEmpty() ? fallbackName : "Select an application";
        displayDetail = fallbackName.isNotEmpty()
            ? "Not running " + emDash() + " capture resumes when it starts"
            : "Choose an app with active audio";
        displayIcon = {};
    }

    repaint();
}

void SourceSelector::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (theme::panel);
    g.fillRoundedRectangle (bounds, 3.0f);
    g.setColour (hovering ? theme::accentBright : theme::panel);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 3.0f, 1.0f);

    const auto iconArea = juce::Rectangle<float> (bounds.getX() + 10.0f,
                                                  bounds.getCentreY() - 15.0f,
                                                  30.0f, 30.0f);
    g.setColour (theme::activeTab);
    g.fillRoundedRectangle (iconArea, 3.0f);

    if (mode == CaptureSource::Application && displayIcon.isValid())
    {
        g.drawImage (displayIcon, iconArea.reduced (7.0f),
                     juce::RectanglePlacement::centred, false);
    }
    else if (mode == CaptureSource::Application)
    {
        drawWindowIcon (g, iconArea.reduced (9.0f), theme::accentBright);
    }
    else
    {
        drawDisplayIcon (g, iconArea.reduced (9.0f), theme::accentBright);
    }

    const auto textLeft = iconArea.getRight() + 7.0f;
    const auto textWidth = bounds.getRight() - textLeft - 18.0f;

    g.setColour (theme::text);
    g.setFont (theme::font (14.8f));
    g.drawText (displayName,
                juce::Rectangle<float> (textLeft, bounds.getCentreY() - 17.0f, textWidth, 17.0f),
                juce::Justification::centredLeft, true);

    g.setColour (theme::mutedText);
    g.setFont (theme::font (12.5f));
    g.drawFittedText (displayDetail,
                juce::Rectangle<float> (textLeft, bounds.getCentreY() + 1.0f, textWidth, 15.0f).toNearestInt(),
                juce::Justification::centredLeft, 1, 0.88f);

    drawChevron (g, { bounds.getRight() - 13.0f, bounds.getCentreY() - 1.0f, 6.0f, 3.0f },
                 hovering ? juce::Colours::white : theme::accentBright);
}

void SourceSelector::mouseDown (const juce::MouseEvent&)
{
    if (onBeforeOpen != nullptr)
        onBeforeOpen();

    if (onOpenPicker != nullptr)
        onOpenPicker();
}

void SourceSelector::mouseEnter (const juce::MouseEvent&)
{
    hovering = true;
    repaint();
}

void SourceSelector::mouseExit (const juce::MouseEvent&)
{
    hovering = false;
    repaint();
}

//==============================================================================
GainSlider::GainSlider()
{
    setRepaintsOnMouseActivity (true);
}

bool GainSlider::isOverThumb (juce::Point<float> position)
{
    // The glow belongs to the round thumb only: same geometry the look and
    // feel draws (thumb centre on the track, radius 7 px plus a 1.5 px margin).
    const auto track = getLookAndFeel().getSliderLayout (*this).sliderBounds.toFloat();
    const auto thumbX = juce::jlimit (track.getX() + 5.0f, track.getRight() - 5.0f,
                                      static_cast<float> (getPositionOfValue (getValue())));
    constexpr float radius = 8.5f;
    return position.getDistanceFrom ({ thumbX, track.getCentreY() }) <= radius;
}

void GainSlider::mouseEnter (const juce::MouseEvent& event)
{
    juce::Slider::mouseEnter (event);
    if (! isTimerRunning()) startTimerHz (30);
}

void GainSlider::mouseMove (const juce::MouseEvent& event)
{
    juce::Slider::mouseMove (event);
    if (! isTimerRunning()) startTimerHz (30);
}

void GainSlider::mouseExit (const juce::MouseEvent& event)
{
    juce::Slider::mouseExit (event);
    if (! isTimerRunning()) startTimerHz (30);
}

void GainSlider::mouseDown (const juce::MouseEvent& event)
{
    juce::Slider::mouseDown (event);
    if (! isTimerRunning()) startTimerHz (30);
}

void GainSlider::mouseUp (const juce::MouseEvent& event)
{
    juce::Slider::mouseUp (event);
    if (! isTimerRunning()) startTimerHz (30);
}

void GainSlider::timerCallback()
{
    // Only the pointer over the slider itself (not its text box) lights the
    // thumb, and dragging fades the glow out so it cannot be confused with
    // the drag interaction.
    target = isMouseOver (false) && ! isMouseButtonDown()
                 && isOverThumb (getMouseXYRelative().toFloat()) ? 1.0f : 0.0f;

    if (target > glow)
        glow = juce::jmin (target, glow + 0.14f);
    else
        glow = juce::jmax (target, glow - 0.16f);

    repaint();

    if (glow == target)
        stopTimer();
}

//==============================================================================
SourcePickerPanel::SourcePickerPanel()
{
    setComponentID ("nbridge.sourcePicker");
    setWantsKeyboardFocus (true);

    subtitleLabel.setFont (theme::font (12.5f));
    subtitleLabel.setColour (juce::Label::textColourId, theme::mutedText);
    subtitleLabel.setJustificationType (juce::Justification::topLeft);
    subtitleLabel.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (subtitleLabel);

    statusLabel.setFont (theme::font (11.0f));
    statusLabel.setColour (juce::Label::textColourId, theme::mutedText);
    statusLabel.setJustificationType (juce::Justification::centred);
    statusLabel.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (statusLabel);

    list.setModel (this);
    list.addMouseListener (this, true);
    list.setRowHeight (46);
    list.setMultipleSelectionEnabled (false);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    list.setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
    list.setColour (juce::ListBox::textColourId, theme::text);
    list.setComponentID ("nbridge.sourcePicker.list");
    if (auto* viewport = list.getViewport())
    {
        viewport->setScrollBarThickness (6);
        viewport->setColour (juce::ScrollBar::thumbColourId, theme::accent);
        viewport->setColour (juce::ScrollBar::backgroundColourId, juce::Colours::transparentBlack);
    }
    addAndMakeVisible (list);

    refreshButton.setColour (juce::TextButton::buttonColourId, theme::panel);
    refreshButton.setColour (juce::TextButton::textColourOffId, theme::text);
    refreshButton.setComponentID ("nbridge.sourcePicker.refresh");
    refreshButton.onClick = [this]
    {
        if (onRefresh != nullptr)
            onRefresh();
    };
    addAndMakeVisible (refreshButton);

    closeButton.setColour (juce::TextButton::buttonColourId, theme::panel);
    closeButton.setColour (juce::TextButton::textColourOffId, theme::mutedText);
    closeButton.setComponentID ("nbridge.sourcePicker.close");
    closeButton.onClick = [this]
    {
        if (onClose != nullptr)
            onClose();
    };
    addAndMakeVisible (closeButton);

    updateState();
}

void SourcePickerPanel::setContent (CaptureSource newMode,
                                    const std::vector<AudioDeviceInfo>& newDevices,
                                    const juce::String& selectedDeviceIdToUse,
                                    const std::vector<ApplicationInfo>& newApplications,
                                    uint32_t selectedApplicationPid,
                                    const juce::String& selectedApplicationPath,
                                    const juce::String& applicationFallbackName)
{
    mode = newMode;
    devices = newDevices;
    applications = newApplications;
    selectedDeviceId = selectedDeviceIdToUse;
    selectedPid = selectedApplicationPid;
    selectedPath = selectedApplicationPath;
    fallbackName = applicationFallbackName;
    error.clear();

    selectedRow = -1;
    hoverRow = -1;
    list.repaint();
    if (mode == CaptureSource::SystemAudio)
    {
        selectedRow = selectedDeviceId.isEmpty() ? 0 : -1;
        for (size_t i = 0; i < devices.size(); ++i)
            if (devices[i].id == selectedDeviceId)
                selectedRow = static_cast<int> (i) + 1;
    }
    else
    {
        for (size_t i = 0; i < applications.size(); ++i)
        {
            const auto& app = applications[i];
            if ((selectedPid != 0 && app.pid == selectedPid)
                || (selectedPath.isNotEmpty() && app.executablePath.equalsIgnoreCase (selectedPath)))
            {
                selectedRow = static_cast<int> (i);
                break;
            }
        }
    }

    subtitleLabel.setText (mode == CaptureSource::SystemAudio
                               ? NBRIDGE_AUDIO_TEXT("Playback device used for Windows system audio. ", "System mix, excluding this host. ")
                                 NBRIDGE_AUDIO_TEXT("Default follows the current Windows output.", "Follows the current output.")
                               : NBRIDGE_AUDIO_TEXT("Apps that created a Windows audio session appear here. ", "Running applications appear here. ")
                                 "Start playback, then refresh to rescan.",
                           juce::dontSendNotification);

    list.updateContent();
    if (selectedRow >= 0)
        list.selectRow (selectedRow, true);
    updateState();
    repaint();
}

void SourcePickerPanel::setLoading (bool isLoading)
{
    loading = isLoading;
    updateState();
}

void SourcePickerPanel::setError (const juce::String& message)
{
    error = message;
    updateState();
    repaint();
}

int SourcePickerPanel::getNumRows()
{
    return mode == CaptureSource::SystemAudio
        ? static_cast<int> (devices.size()) + 1
        : static_cast<int> (applications.size());
}

void SourcePickerPanel::paintListBoxItem (int rowNumber, juce::Graphics& g,
                                          int width, int height, bool rowIsSelected)
{
    if (rowNumber < 0 || width <= 0 || height <= 0)
        return;

    const juce::Rectangle<float> row (0.0f, 1.0f, static_cast<float> (width),
                                      static_cast<float> (height - 2));
    const auto rowHovered = rowNumber == hoverRow;
    if (rowHovered && ! rowIsSelected)
    {
        // A faint accent tint: visible, but clearly weaker than selection.
        g.setColour (theme::accent.withAlpha (0.13f));
        g.fillRoundedRectangle (row, 3.0f);
        g.setColour (theme::accent.withAlpha (0.28f));
        g.drawRoundedRectangle (row.reduced (0.5f), 3.0f, 1.0f);
    }

    if (rowIsSelected)
    {
        g.setColour (theme::panel);
        g.fillRoundedRectangle (row, 3.0f);
        g.setColour (theme::accent.withAlpha (0.5f));
        g.drawRoundedRectangle (row.reduced (0.5f), 3.0f, 1.0f);
    }

    juce::String name;
    juce::String detail;
    juce::Image icon;
    bool activeAudio = false;

    if (mode == CaptureSource::SystemAudio)
    {
        if (rowNumber == 0)
        {
            name = NBRIDGE_AUDIO_TEXT("Default Windows output", "System audio");
            detail = NBRIDGE_AUDIO_TEXT("Follows the Windows default playback device", "Excludes this host");
        }
        else
        {
            const auto& device = devices[static_cast<size_t> (rowNumber - 1)];
            name = device.name;
            detail = device.detail;
            if (device.isDefault)
                detail = NBRIDGE_AUDIO_TEXT("Windows default ", "Default ") + dot() + " " + detail;
        }
    }
    else
    {
        const auto& app = applications[static_cast<size_t> (rowNumber)];
        name = app.name;
        detail = app.hasActiveAudio ? "Playing audio" : "Open " + emDash() + " no active audio";
        if (app.executablePath.isNotEmpty())
            detail += " " + dot() + " " + juce::File (app.executablePath).getFileName();
        icon = app.icon;
        activeAudio = app.hasActiveAudio;
    }

    auto area = row.reduced (4.0f, 0.0f);
    const auto iconArea = juce::Rectangle<float> (area.getX() + 2.0f,
                                                  area.getCentreY() - 13.0f, 26.0f, 26.0f);
    g.setColour (rowHovered && ! rowIsSelected ? theme::activeTab.brighter (0.18f)
                                              : theme::activeTab);
    g.fillRoundedRectangle (iconArea, 3.0f);

    if (icon.isValid())
        g.drawImage (icon, iconArea.reduced (5.0f), juce::RectanglePlacement::centred, false);
    else if (mode == CaptureSource::Application)
        drawWindowIcon (g, iconArea.reduced (7.0f), theme::accentBright);
    else
        drawDisplayIcon (g, iconArea.reduced (7.0f), theme::accentBright);

    const auto textLeft = iconArea.getRight() + 9.0f;
    const auto textWidth = area.getRight() - textLeft - 18.0f;

    g.setColour (rowIsSelected ? theme::text
                               : rowHovered ? theme::text.withAlpha (0.92f)
                                            : theme::mutedText.brighter (0.25f));
    g.setFont (theme::font (14.5f));
    g.drawText (name, juce::Rectangle<float> (textLeft, area.getCentreY() - 16.0f,
                                              textWidth, 16.0f),
                juce::Justification::centredLeft, true);

    g.setColour (activeAudio ? theme::accentBright : theme::faintText);
    g.setFont (theme::font (12.5f));
    g.drawText (detail, juce::Rectangle<float> (textLeft, area.getCentreY() + 1.0f,
                                                textWidth, 14.0f),
                juce::Justification::centredLeft, true);

    if (rowIsSelected)
    {
        g.setColour (theme::accent);
        g.fillEllipse (area.getRight() - 10.0f, area.getCentreY() - 3.0f, 6.0f, 6.0f);
    }
}

void SourcePickerPanel::listBoxItemClicked (int row, const juce::MouseEvent&)
{
    chooseRow (row);
}

void SourcePickerPanel::listBoxItemDoubleClicked (int row, const juce::MouseEvent&)
{
    chooseRow (row);
}

void SourcePickerPanel::chooseRow (int row)
{
    if (row < 0)
        return;

    if (mode == CaptureSource::SystemAudio)
    {
        if (row == 0)
        {
            if (onDeviceSelected != nullptr)
                onDeviceSelected ({});
        }
        else if (static_cast<size_t> (row - 1) < devices.size()
                 && onDeviceSelected != nullptr)
        {
            onDeviceSelected (devices[static_cast<size_t> (row - 1)]);
        }
    }
    else if (static_cast<size_t> (row) < applications.size()
             && onApplicationSelected != nullptr)
    {
        onApplicationSelected (applications[static_cast<size_t> (row)]);
    }

    if (onClose != nullptr)
        onClose();
}

void SourcePickerPanel::updateState()
{
    const auto hasRows = getNumRows() > 0;

    list.setVisible (hasRows);
    statusLabel.setVisible (! hasRows);

    if (loading)
    {
        statusLabel.setText (NBRIDGE_AUDIO_TEXT("Scanning Windows audio sessions", "Scanning applications") + juce::String ("..."),
                             juce::dontSendNotification);
        statusLabel.setColour (juce::Label::textColourId, theme::amber);
    }
    else if (error.isNotEmpty())
    {
        statusLabel.setText (error, juce::dontSendNotification);
        statusLabel.setColour (juce::Label::textColourId, theme::red);
    }
    else if (! hasRows)
    {
        statusLabel.setText (mode == CaptureSource::SystemAudio
                                 ? "No active playback devices found"
                                 : "No applications have an audio session yet. "
                                   "Start playback in an app, then press Refresh.",
                             juce::dontSendNotification);
        statusLabel.setColour (juce::Label::textColourId, theme::mutedText);
    }

    refreshButton.setButtonText (loading ? "Scanning..." : "Refresh");
    refreshButton.setEnabled (! loading);
    resized();
}

void SourcePickerPanel::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black.withAlpha (0.62f));

    if (card.isEmpty())
        return;

    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.fillRoundedRectangle (card.toFloat().translated (0.0f, 2.0f), 4.0f);

    g.setColour (theme::background);
    g.fillRoundedRectangle (card.toFloat(), 4.0f);
    g.setColour (theme::accent.withAlpha (0.32f));
    g.drawRoundedRectangle (card.toFloat().reduced (0.5f), 4.0f, 1.0f);

    auto titleArea = card.reduced (18, 14).removeFromTop (26);
    g.setColour (theme::text);
    g.setFont (theme::font (18.0f).boldened());
    g.drawText ("Choose audio source", titleArea.withTrimmedRight (64), juce::Justification::centredLeft, true);

    g.setColour (theme::mutedText);
    g.setFont (theme::font (12.5f));
    g.drawText (mode == CaptureSource::SystemAudio ? "System" : "Application",
                titleArea, juce::Justification::centredRight, true);

    g.setColour (theme::divider);
    g.fillRect (card.getX() + 18, subtitleLabel.getBottom() + 3, card.getWidth() - 36, 1);
}

void SourcePickerPanel::resized()
{
    const auto width = juce::jmin (420, juce::jmax (240, getWidth() - 24));
    const auto rows = juce::jmax (0, getNumRows());
    const auto statusHeight = statusLabel.isVisible() ? 38 : 0;
    const auto contentHeight = 28 + 28 + 32 + 4 + statusHeight + rows * 46 + 10 + 34;
    const auto height = juce::jlimit (200, juce::jlimit (200, 560, getHeight() - 24), contentHeight);
    card = juce::Rectangle<int> (width, height).withCentre (getLocalBounds().getCentre());

    auto area = card.reduced (18, 14);
    area.removeFromTop (28); // title

    subtitleLabel.setBounds (area.removeFromTop (32));
    area.removeFromTop (4);

    if (statusLabel.isVisible())
    {
        statusLabel.setBounds (area.removeFromTop (34));
        area.removeFromTop (4);
    }
    else
    {
        statusLabel.setBounds ({});
    }

    auto footer = area.removeFromBottom (34);
    refreshButton.setBounds (footer.removeFromLeft (juce::jmin (110, footer.getWidth() / 2)));
    footer.removeFromLeft (8);
    closeButton.setBounds (footer.removeFromRight (juce::jmin (86, footer.getWidth())));
    area.removeFromBottom (10);

    list.setBounds (area);
}

void SourcePickerPanel::mouseMove (const juce::MouseEvent& event)
{
    const auto local = event.getEventRelativeTo (&list);
    int row = -1;
    if (local.x >= 0 && local.y >= 0
        && local.x < list.getWidth() && local.y < list.getHeight())
        row = list.getRowContainingPosition (local.x, local.y);

    if (row != hoverRow)
    {
        hoverRow = row;
        list.repaint();
    }
}

void SourcePickerPanel::mouseExit (const juce::MouseEvent&)
{
    if (hoverRow >= 0)
    {
        hoverRow = -1;
        list.repaint();
    }
}

void SourcePickerPanel::mouseDown (const juce::MouseEvent& event)
{
    if (! card.contains (event.getPosition()) && onClose != nullptr)
        onClose();
}

bool SourcePickerPanel::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (onClose != nullptr)
            onClose();
        return true;
    }

    return false;
}

//==============================================================================
RefreshButton::RefreshButton()
{
    setTooltip ("Refresh the device or application list");
}

void RefreshButton::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (theme::panel);
    g.fillRoundedRectangle (bounds, 3.0f);
    g.setColour (hovering ? theme::accent : theme::stroke);
    g.drawRoundedRectangle (bounds.reduced (0.5f), 3.0f, 1.0f);

    const auto area = bounds.reduced (15.0f);
    const auto centre = area.getCentre();
    const auto radius = area.getWidth() * 0.5f;

    juce::Path arc;
    arc.addCentredArc (centre.x, centre.y, radius, radius, 0.0f,
                       0.42f * juce::MathConstants<float>::pi,
                       1.78f * juce::MathConstants<float>::pi, true);
    g.setColour (hovering ? juce::Colours::white : theme::accentBright);
    g.strokePath (arc, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved,
                                             juce::PathStrokeType::rounded));

    const auto angle = 1.78f * juce::MathConstants<float>::pi;
    const auto endX = centre.x + std::cos (angle) * radius;
    const auto endY = centre.y + std::sin (angle) * radius;

    juce::Path head;
    head.startNewSubPath (endX - 4.5f, endY - 0.5f);
    head.lineTo (endX, endY);
    head.lineTo (endX - 0.5f, endY - 4.5f);
    g.strokePath (head, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved,
                                              juce::PathStrokeType::rounded));
}

void RefreshButton::mouseDown (const juce::MouseEvent&)
{
    if (onClick != nullptr)
        onClick();
}

void RefreshButton::mouseEnter (const juce::MouseEvent&)
{
    hovering = true;
    repaint();
}

void RefreshButton::mouseExit (const juce::MouseEvent&)
{
    hovering = false;
    repaint();
}

//==============================================================================
SettingsLink::SettingsLink()
{
    setTooltip ("Capture rate, buffering, automatic recovery and diagnostics");
}

void SettingsLink::paint (juce::Graphics& g)
{
    const auto colour = hovering ? juce::Colours::white : theme::accentBright;
    drawGearIcon (g, juce::Rectangle<float> (2.0f, 5.0f, 16.0f, 16.0f), colour, theme::background);

    g.setColour (colour);
    g.setFont (theme::font (14.0f));
    g.drawText ("Settings", getLocalBounds().withTrimmedLeft (26),
                juce::Justification::centredLeft, false);
}

void SettingsLink::mouseDown (const juce::MouseEvent&)
{
    if (onClick != nullptr)
        onClick();
}

void SettingsLink::mouseEnter (const juce::MouseEvent&)
{
    hovering = true;
    repaint();
}

void SettingsLink::mouseExit (const juce::MouseEvent&)
{
    hovering = false;
    repaint();
}

//==============================================================================
void SwitchToggle::paintButton (juce::Graphics& g, bool highlighted, bool)
{
    const auto bounds = getLocalBounds().toFloat();
    const auto switchArea = juce::Rectangle<float> (
        bounds.getRight() - static_cast<float> (switchWidth),
        bounds.getCentreY() - static_cast<float> (switchHeight) * 0.5f,
        static_cast<float> (switchWidth), static_cast<float> (switchHeight));

    const auto over = highlighted && isEnabled() && ! outlineHiddenUntilExit;
    const auto led = switchArea.withSizeKeepingCentre (10.0f, 10.0f);
    g.setColour (getToggleState() ? theme::accent : theme::panel);
    g.fillRoundedRectangle (led, 2.0f);
    if (over)
    {
        g.setColour (isMouseButtonDown() ? juce::Colours::white : theme::accentBright);
        g.drawRoundedRectangle (led.expanded (1.0f), 2.0f, 1.0f);
    }

    g.setColour (theme::text);
    g.setFont (theme::font (15.0f));
    g.drawText (getButtonText(),
                bounds.withTrimmedRight (static_cast<float> (switchWidth) + 12.0f),
                juce::Justification::centredLeft, true);
}

void SwitchToggle::mouseEnter (const juce::MouseEvent& event)
{
    juce::ToggleButton::mouseEnter (event);
    outlineHiddenUntilExit = false;
    repaint();
}

void SwitchToggle::mouseExit (const juce::MouseEvent& event)
{
    juce::ToggleButton::mouseExit (event);
    outlineHiddenUntilExit = false;
    repaint();
}

void SwitchToggle::mouseUp (const juce::MouseEvent& event)
{
    juce::ToggleButton::mouseUp (event);
    outlineHiddenUntilExit = true;
    repaint();
}

SettingsPanel::SettingsPanel (NBridgeAudioProcessor& owner)
    : processor (owner)
{
    setWantsKeyboardFocus (true);

    sampleRateBox.addItem ("Auto (follow project)", 1);
    sampleRateBox.addItem ("44.1 kHz", 2);
    sampleRateBox.addItem ("48 kHz", 3);
    sampleRateBox.addItem ("88.2 kHz", 4);
    sampleRateBox.addItem ("96 kHz", 5);
    sampleRateBox.setTooltip ("Preferred WASAPI capture rate. Auto uses the project rate.");
    sampleRateBox.onChange = [this]
    {
        if (updating)
            return;

        static constexpr int rates[] { 0, 44100, 48000, 88200, 96000 };
        const auto id = juce::jlimit (1, 5, sampleRateBox.getSelectedId());
        processor.setRequestedCaptureSampleRate (rates[id - 1]);
    };

    bufferBox.addItem ("40 ms", 1);
    bufferBox.addItem ("60 ms", 2);
    bufferBox.addItem ("100 ms", 3);
    bufferBox.addItem ("150 ms", 4);
    bufferBox.addItem ("200 ms", 5);
    bufferBox.setTooltip ("Audio held in the bridge FIFO before output. Higher values survive longer host stalls.");
    bufferBox.onChange = [this]
    {
        if (updating)
            return;

        static constexpr int sizes[] { 40, 60, 100, 150, 200 };
        const auto id = juce::jlimit (1, 5, bufferBox.getSelectedId());
        processor.setBufferMilliseconds (sizes[id - 1]);
    };

    autoReconnect.setButtonText ("Reconnect automatically");
    autoReconnect.setTooltip ("Resume capture after a device change, application restart or audio engine reset.");
    autoReconnect.onClick = [this]
    {
        if (! updating)
            processor.setAutoReconnect (autoReconnect.getToggleState());
    };

    closeButton.setButtonText ("DONE");
    closeButton.setColour (juce::TextButton::buttonColourId, theme::accent);
    closeButton.setColour (juce::TextButton::textColourOffId, theme::text);
    closeButton.onClick = [this]
    {
        if (onClose != nullptr)
            onClose();
    };

    diagnostics.setFont (theme::font (12.5f));
    diagnostics.setColour (juce::Label::textColourId, theme::mutedText);
    diagnostics.setJustificationType (juce::Justification::topLeft);
    diagnostics.setMinimumHorizontalScale (1.0f);
    diagnostics.setInterceptsMouseClicks (false, false);

    sampleRateBox.setComponentID ("nbridge.settings.sampleRate");
    bufferBox.setComponentID ("nbridge.settings.buffer");
    autoReconnect.setComponentID ("nbridge.settings.reconnect");

    addAndMakeVisible (sampleRateBox);
    addAndMakeVisible (bufferBox);
    addAndMakeVisible (autoReconnect);
    addAndMakeVisible (closeButton);
    addAndMakeVisible (diagnostics);

    // Repaint the combo boxes when the pointer enters/leaves so their hover
    // state (drawn by the LookAndFeel) stays live.
    sampleRateBox.addMouseListener (this, true);
    bufferBox.addMouseListener (this, true);
}

SettingsPanel::~SettingsPanel()
{
    dismissPopups();
}

void SettingsPanel::dismissPopups()
{
    sampleRateBox.hidePopup();
    bufferBox.hidePopup();
}

void SettingsPanel::visibilityChanged()
{
    if (! isVisible())
        dismissPopups();
}

void SettingsPanel::mouseEnter (const juce::MouseEvent&)
{
    repaint();
}

void SettingsPanel::mouseExit (const juce::MouseEvent&)
{
    repaint();
}

void SettingsPanel::refresh()
{
    updating = true;

    const auto rate = processor.getRequestedCaptureSampleRate();
    int rateId = 1;
    if (rate == 44100)      rateId = 2;
    else if (rate == 48000) rateId = 3;
    else if (rate == 88200) rateId = 4;
    else if (rate == 96000) rateId = 5;
    sampleRateBox.setSelectedId (rateId, juce::dontSendNotification);

    const auto buffer = processor.getBufferMilliseconds();
    int bufferId = 2;
    if (buffer <= 50)       bufferId = 1;
    else if (buffer <= 80)  bufferId = 2;
    else if (buffer <= 120) bufferId = 3;
    else if (buffer <= 180) bufferId = 4;
    else                    bufferId = 5;
    bufferBox.setSelectedId (bufferId, juce::dontSendNotification);

    autoReconnect.setToggleState (processor.getAutoReconnect(), juce::dontSendNotification);

    const auto stats = processor.getCaptureStatistics();
    const auto status = processor.getCaptureStatus();
#if JUCE_WINDOWS
    const juce::String supportText = ProcessLoopback::isDocumentedSupported() ? "supported"
        : ProcessLoopback::isSupported() ? "attempted (build below 20348, not documented)"
                                         : "unsupported";

#endif
    juce::String text;
    text << "Status: " << status.message << "\n";
    text << "Source: " << (processor.getSourceMode() == CaptureSource::SystemAudio
                              ? "System audio" : "Application audio") << "\n";
    text << "Capture format: " << (stats.captureFormat.isNotEmpty() ? stats.captureFormat : "not open") << "\n";
    text << "Rates: " << (stats.captureSampleRate > 0 ? sampleRateToString (stats.captureSampleRate) : emDash())
         << "  >  " << (stats.outputSampleRate > 0 ? sampleRateToString (stats.outputSampleRate) : emDash()) << "\n";
    text << "FIFO: " << formatFrames (stats.fifoFrames) << " frames  " << dot() << "  Buffer: "
         << processor.getBufferMilliseconds() << " ms\n";
    text << "Underruns: " << formatFrames (stats.underruns)
         << "  " << dot() << "  Overruns: " << formatFrames (stats.overruns)
         << "  " << dot() << "  Dropped: " << formatFrames (stats.droppedFrames) << "\n";
#if JUCE_WINDOWS
    text << "Windows build: " << ProcessLoopback::getWindowsBuildNumber()
         << "  " << dot() << "  Application capture: " << supportText;

#else
    text << "macOS audio capture: ScreenCaptureKit";
#endif
    diagnostics.setText (text, juce::dontSendNotification);

    updating = false;
}

void SettingsPanel::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colours::black.withAlpha (0.62f));

    const auto card = cardBounds;
    g.setColour (theme::panelRaised);
    g.fillRoundedRectangle (card, 4.0f);
    g.setColour (theme::stroke);
    g.drawRoundedRectangle (card.reduced (0.5f), 4.0f, 1.0f);

    const auto x = card.getX() + 20.0f;
    const auto w = card.getWidth() - 40.0f;
    const auto y = card.getY();

    g.setColour (theme::text);
    g.setFont (theme::font (18.0f).boldened());
    g.drawText ("Settings", juce::Rectangle<float> (x, y + 16.0f, w, 22.0f),
                juce::Justification::centredLeft, false);

    g.setColour (theme::mutedText);
    g.setFont (theme::font (12.5f));
    g.drawText ("Capture, recovery and diagnostics",
                juce::Rectangle<float> (x, y + 38.0f, w, 14.0f),
                juce::Justification::centredLeft, false);

    g.setColour (theme::divider);
    g.fillRect (x, y + 62.0f, w, 1.0f);

    g.setFont (theme::font (14.5f));
    g.setColour (theme::text);
    g.drawText ("Capture sample rate", juce::Rectangle<float> (x, y + 70.0f, w, 16.0f),
                juce::Justification::centredLeft, false);
    g.drawText ("Buffer size", juce::Rectangle<float> (x, y + 124.0f, w, 16.0f),
                juce::Justification::centredLeft, false);

    g.setColour (theme::divider);
    g.fillRect (x, y + 218.0f, w, 1.0f);

    drawSectionLabel (g,
                      juce::Rectangle<int> (static_cast<int> (x), static_cast<int> (y + 228.0f),
                                            static_cast<int> (w), 12),
                      "Diagnostics");
}

void SettingsPanel::resized()
{
    const auto width = juce::jmin (440.0f, static_cast<float> (getWidth()) - 24.0f);
    const auto height = juce::jmin (470.0f, static_cast<float> (getHeight()) - 24.0f);
    cardBounds = juce::Rectangle<float> (juce::jmax (0.0f, width), juce::jmax (0.0f, height))
                     .withCentre (getLocalBounds().toFloat().getCentre());

    const auto card = cardBounds.toNearestInt();
    const auto x = card.getX() + 20;
    const auto w = card.getWidth() - 40;
    const auto y = card.getY();

    sampleRateBox.setBounds (x, y + 88, w, 28);
    bufferBox.setBounds (x, y + 142, w, 28);
    autoReconnect.setBounds (x, y + 180, w, 28);
    diagnostics.setBounds (x, y + 246, w, juce::jmax (40, card.getHeight() - 246 - 54));
    closeButton.setBounds (card.getRight() - 20 - 96, card.getBottom() - 16 - 32, 96, 32);
}

void SettingsPanel::mouseDown (const juce::MouseEvent& event)
{
    // Only clicks that land on the dimmed backdrop itself close the panel.
    // (Events from child controls carry child-relative coordinates and must
    // never be interpreted as "outside the card".)
    if (event.eventComponent != this || event.originalComponent != this)
        return;

    if (! cardBounds.contains (event.position) && onClose != nullptr)
        onClose();
}

bool SettingsPanel::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey || key == juce::KeyPress::returnKey)
    {
        if (onClose != nullptr)
            onClose();
        return true;
    }

    return false;
}

//==============================================================================
SocialButton::SocialButton (Kind buttonKind, juce::String targetURL)
    : kind (buttonKind), url (std::move (targetURL))
{
    switch (kind)
    {
        case Kind::Telegram:   setTooltip ("Telegram"); break;
        case Kind::YouTube:    setTooltip ("YouTube"); break;
        case Kind::SoundCloud: setTooltip ("SoundCloud"); break;
        case Kind::GitHub:     setTooltip ("GitHub"); break;
    }
}

void SocialButton::activate()
{
    if (onOpen != nullptr)
        onOpen (url);
    else
        juce::URL (url).launchInDefaultBrowser();
}

void SocialButton::mouseEnter (const juce::MouseEvent&) { hovering = true; repaint(); }
void SocialButton::mouseExit (const juce::MouseEvent&)  { hovering = false; repaint(); }

void SocialButton::paint (juce::Graphics& g)
{
    // 24x24 outline icons (Lucide-style geometry; SoundCloud is custom).
    static const char* const telegramPaths[]   { "m22 2-7 20-4-9-9-4Z", "M22 2 11 13" };
    static const char* const youtubePaths[]    { "M2.5 17a24.12 24.12 0 0 1 0-10 2 2 0 0 1 1.4-1.4 49.56 49.56 0 0 1 16.2 0A2 2 0 0 1 21.5 7a24.12 24.12 0 0 1 0 10 2 2 0 0 1-1.4 1.4 49.55 49.55 0 0 1-16.2 0A2 2 0 0 1 2.5 17",
                                                  "m10 15 5-3-5-3z" };
    static const char* const soundcloudPaths[] { "M3 15v-3", "M6 17v-7", "M9 18V8",
                                                  "M12 18h6.5a3.5 3.5 0 0 0 .5-6.96A5.5 5.5 0 0 0 12 9.5Z" };
    static const char* const githubPaths[]     { "M15 22v-4a4.8 4.8 0 0 0-1-3.5c3 0 6-2 6-5.5.08-1.25-.27-2.48-1-3.5.28-1.15.28-2.35 0-3.5 0 0-1 0-3 1.5-2.64-.5-5.36-.5-8 0C6 2 5 2 5 2c-.3 1.15-.3 2.35 0 3.5A5.403 5.403 0 0 0 4 9c0 3.5 3 5.5 6 5.5-.39.49-.68 1.05-.85 1.65-.17.6-.22 1.23-.15 1.85v4",
                                                  "M9 18c-4.51 2-5-2-7-2" };

    const char* const* paths = nullptr;
    int count = 0;
    switch (kind)
    {
        case Kind::Telegram:   paths = telegramPaths;   count = 2; break;
        case Kind::YouTube:    paths = youtubePaths;    count = 2; break;
        case Kind::SoundCloud: paths = soundcloudPaths; count = 4; break;
        case Kind::GitHub:     paths = githubPaths;     count = 2; break;
    }

    const auto area = getLocalBounds().toFloat().reduced (5.0f);
    const auto transform = juce::AffineTransform::scale (area.getWidth() / 24.0f)
                               .translated (area.getX(), area.getY());

    g.setColour (hovering ? juce::Colours::white : theme::accentBright);
    for (int i = 0; i < count; ++i)
    {
        auto path = juce::Drawable::parseSVGPath (paths[i]);
        path.applyTransform (transform);
        g.strokePath (path, juce::PathStrokeType (1.7f, juce::PathStrokeType::curved,
                                                  juce::PathStrokeType::rounded));
    }
}

//==============================================================================
BrandPanel::BrandPanel()
{
    logoImage = juce::ImageCache::getFromMemory (NBridgeAssets::logo_png, NBridgeAssets::logo_pngSize);
    setWantsKeyboardFocus (true);
    setComponentID ("nbridge.brandPanel");
    telegram.setComponentID ("nbridge.social.telegram");
    youtube.setComponentID ("nbridge.social.youtube");
    soundcloud.setComponentID ("nbridge.social.soundcloud");
    github.setComponentID ("nbridge.social.github");
    addAndMakeVisible (telegram);
    addAndMakeVisible (youtube);
    addAndMakeVisible (soundcloud);
    addAndMakeVisible (github);
}

void BrandPanel::paint (juce::Graphics& g)
{
    // No dimming layer and no inner cards: one compact dark popover.
    juce::Path card;
    card.addRoundedRectangle (cardBounds, 4.0f);
    juce::DropShadow (juce::Colours::black.withAlpha (0.5f), 16, { 0, 6 }).drawForPath (g, card);
    g.setColour (theme::panelRaised);
    g.fillPath (card);

    if (logoImage.isValid())
    {
        juce::Path clip;
        clip.addRoundedRectangle (logoBounds.toFloat(), 3.0f);
        g.saveState();
        g.reduceClipRegion (clip);
        g.drawImage (logoImage, logoBounds.toFloat(), juce::RectanglePlacement::centred, false);
        g.restoreState();
    }

    g.setColour (theme::credit);
    g.setFont (theme::font (15.0f));
    g.drawText ("by ny1u", captionBounds, juce::Justification::centred, false);
}

void BrandPanel::resized()
{
    constexpr int cardWidth = 188;
    constexpr int cardHeight = 184;
    cardBounds = juce::Rectangle<float> (16.0f, 56.0f, static_cast<float> (cardWidth),
                                         static_cast<float> (cardHeight));

    const auto card = cardBounds.toNearestInt();
    logoBounds = juce::Rectangle<int> (72, 72).withCentre ({ card.getCentreX(), card.getY() + 16 + 36 });
    captionBounds = { card.getX(), logoBounds.getBottom() + 8, card.getWidth(), 20 };

    constexpr int buttonSize = 32;
    constexpr int spacing = 8;
    const auto rowWidth = buttonSize * 4 + spacing * 3;
    const auto startX = card.getCentreX() - rowWidth / 2;
    const auto y = captionBounds.getBottom() + 10;
    telegram.setBounds (startX, y, buttonSize, buttonSize);
    youtube.setBounds (startX + (buttonSize + spacing), y, buttonSize, buttonSize);
    soundcloud.setBounds (startX + (buttonSize + spacing) * 2, y, buttonSize, buttonSize);
    github.setBounds (startX + (buttonSize + spacing) * 3, y, buttonSize, buttonSize);
}

void BrandPanel::mouseDown (const juce::MouseEvent& event)
{
    // Any click outside the popover (including the brand name) closes it.
    if (! cardBounds.contains (event.position) && onClose != nullptr)
        onClose();
}

bool BrandPanel::keyPressed (const juce::KeyPress& key)
{
    if (key != juce::KeyPress::escapeKey)
        return false;
    if (onClose != nullptr)
        onClose();
    return true;
}

//==============================================================================
PageTabs::PageTabs()
{
    setComponentID ("nbridge.pageTabs");
}

void PageTabs::setPage (int page, juce::NotificationType notification)
{
    page = juce::jlimit (0, 1, page);
    if (page == selected)
        return;

    selected = page;
    repaint();

    if (notification != juce::dontSendNotification && onPageChanged != nullptr)
        onPageChanged (page);
}

void PageTabs::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const auto half = bounds.getWidth() * 0.5f;
    const char* names[] { "Capture", "Media Tools" };

    for (int i = 0; i < 2; ++i)
    {
        const auto segment = i == 0 ? bounds.withWidth (half) : bounds.withTrimmedLeft (half);
        const auto isSelected = i == selected;

        g.setColour (hoverIndex == i ? juce::Colours::white : isSelected ? theme::accentBright : theme::text);
        g.setFont (theme::font (15.0f));
        g.drawText (names[i], segment.withTrimmedBottom (3.0f), juce::Justification::centred, false);

        if (isSelected)
        {
            g.setColour (theme::accent);
            g.fillRoundedRectangle (segment.getCentreX() - 20.0f, bounds.getBottom() - 2.0f, 40.0f, 2.0f, 1.0f);
        }
    }
}

void PageTabs::mouseDown (const juce::MouseEvent& event)
{
    setPage (event.x < getWidth() / 2 ? 0 : 1, juce::sendNotificationSync);
}

void PageTabs::mouseMove (const juce::MouseEvent& event)
{
    const auto index = event.x < getWidth() / 2 ? 0 : 1;
    if (index != hoverIndex)
    {
        hoverIndex = index;
        repaint();
    }
}

void PageTabs::mouseExit (const juce::MouseEvent&)
{
    hoverIndex = -1;
    repaint();
}

//==============================================================================
MainView::MainView (NBridgeAudioProcessor& owner)
    : processor (owner),
      settingsPanel (owner),
      mediaTools (owner.apvts.state, owner.getMediaJobs())
{
    setOpaque (true);
    theme::loadFonts();

    addAndMakeVisible (sourceTabs);
    addAndMakeVisible (sourceSelector);
    addAndMakeVisible (refreshButton);
    addAndMakeVisible (audioMeter);
    addAndMakeVisible (gainSlider);
    addAndMakeVisible (pageTabs);
    addChildComponent (mediaTools);
    addAndMakeVisible (captureButton);
    addAndMakeVisible (settingsLink);
    addAndMakeVisible (noticeLabel);
    addChildComponent (settingsPanel);
    addChildComponent (brandPanel);
    addChildComponent (sourcePicker);

    // Stable component identifiers are useful for accessibility tools and for
    // the automated VST3 load test.
    sourceTabs.setComponentID ("nbridge.sourceTabs");
    sourceSelector.setComponentID ("nbridge.sourceSelector");
    refreshButton.setComponentID ("nbridge.refresh");
    audioMeter.setComponentID ("nbridge.meter");
    gainSlider.setComponentID ("nbridge.gain");
    mediaTools.setComponentID ("nbridge.mediaTools");
    captureButton.setComponentID ("nbridge.capture");
    settingsLink.setComponentID ("nbridge.settings");
    settingsPanel.setComponentID ("nbridge.settingsPanel");

    noticeLabel.setFont (theme::font (12.5f));
    noticeLabel.setColour (juce::Label::textColourId, theme::faintText);
    noticeLabel.setJustificationType (juce::Justification::topLeft);
    noticeLabel.setMinimumHorizontalScale (0.9f);
    noticeLabel.setBorderSize ({ 0, 0, 0, 0 });
    noticeLabel.setInterceptsMouseClicks (false, false);

    gainSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    gainSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 62, 22);
    gainSlider.setNumDecimalPlacesToDisplay (1);
    gainSlider.setDoubleClickReturnValue (true, 0.0);
    gainSlider.setColour (juce::Slider::textBoxTextColourId, theme::accentBright);
    gainSlider.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    gainSlider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    gainSlider.setTooltip ("Input gain applied to captured audio (default 0 dB)");

    captureButton.setColour (juce::TextButton::buttonColourId, theme::accent);
    captureButton.setColour (juce::TextButton::textColourOffId, theme::text);
    captureButton.setTooltip ("Start or stop capture. Capture is independent of the DAW transport.");

    gainAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
        processor.apvts, "gain", gainSlider);

    pageTabs.onPageChanged = [this] (int newPage)
    {
        showPage (newPage);
    };

    sourceTabs.onSourceChanged = [this] (CaptureSource source)
    {
        changeSource (source);
    };

    sourceSelector.onBeforeOpen = [this]
    {
        refreshActiveSource();
    };

    sourceSelector.onOpenPicker = [this]
    {
        openSourcePicker();
    };

    sourcePicker.onClose = [this]
    {
        sourcePicker.setVisible (false);
        grabKeyboardFocus();
    };

    sourcePicker.onRefresh = [this]
    {
        refreshActiveSource();
        updateSourcePicker();
    };

    sourcePicker.onDeviceSelected = [this] (const AudioDeviceInfo& device)
    {
        applySelectionChange ([this, device]
        {
            processor.setSystemDevice (device.id, device.name);
        });
        refreshDevices();
        updateSourcePicker();
    };

    sourcePicker.onApplicationSelected = [this] (const ApplicationInfo& application)
    {
        applySelectionChange ([this, application]
        {
            processor.setApplication (application);
        });
        updateSourcePicker();
        refreshApplications();
    };

    sourceSelector.onDeviceSelected = [this] (const AudioDeviceInfo& device)
    {
        applySelectionChange ([this, device]
        {
            processor.setSystemDevice (device.id, device.name);
        });
        refreshDevices();
    };

    sourceSelector.onApplicationSelected = [this] (const ApplicationInfo& application)
    {
        applySelectionChange ([this, application]
        {
            processor.setApplication (application);
        });
        refreshApplications();
    };

    refreshButton.onClick = [this]
    {
        refreshActiveSource();
    };

    settingsLink.onClick = [this]
    {
        settingsPanel.refresh();
        settingsPanel.setVisible (true);
        settingsPanel.toFront (true);
        settingsPanel.grabKeyboardFocus();
    };

    settingsPanel.onClose = [this]
    {
        settingsPanel.setVisible (false);
        grabKeyboardFocus();
    };

    brandPanel.onClose = [this]
    {
        brandPanel.setVisible (false);
        grabKeyboardFocus();
    };

    captureButton.onClick = [this]
    {
        toggleCapture();
    };

    sourceTabs.setSource (processor.getSourceMode(), juce::dontSendNotification);
    sourceSelector.setMode (processor.getSourceMode());
    settingsPanel.setVisible (false);
    brandPanel.setVisible (false);
    showPage (juce::jlimit (0, 1, user_settings::getInt ("page", 0)));

    refreshActiveSource();
    updateInterface();
    startTimerHz (30);
}

MainView::~MainView()
{
    stopTimer();
    applicationRefreshPool.removeAllJobs (true, 2000);
    gainAttachment.reset();
}

MainView::Layout MainView::computeLayout() const
{
    Layout l;
    const auto w = getWidth();
    const auto h = getHeight();
    constexpr int m = 10;
    const auto cw = juce::jmax (0, w - 2 * m);

    l.title = { m, 0, 64, 32 };
    l.status = { l.title.getRight(), 0, w - m - l.title.getRight(), 28 };
    l.pages = { m, 32, cw, 26 };
    l.headerDivider = { m, 58, cw, 1 };

    constexpr int top = 66;

    // Capture page
    l.tabs = { m, top, cw, 28 };
    l.selector = { m, top + 34, juce::jmax (0, cw - 44 - 8), 44 };
    l.refresh = { w - m - 44, top + 34, 44, 44 };
    l.notice = { m, top + 82, cw, 42 };

    // Footer
    l.version = { m, h - 10 - 22, cw, 22 };
    l.settings = { m, h - 10 - 22, juce::jmin (110, cw), 22 };
    l.capture = { m, l.version.getY() - 8 - 42, cw, 42 };

    // Audio monitor and Input Gain form one compact group, centred in the
    // free space above the capture button.
    constexpr int monitorHeight = 18;
    constexpr int meterHeight = 48;
    constexpr int gainLabelHeight = 18;
    constexpr int gainSliderHeight = 28;
    constexpr int groupHeight = monitorHeight + 4 + meterHeight + 14 + 1 + 6
                              + gainLabelHeight + 4 + gainSliderHeight;

    const auto groupMinY = l.notice.getBottom() + 8;
    const auto groupMaxY = l.capture.getY() - 10;
    const auto freeHeight = juce::jmax (0, groupMaxY - groupMinY - groupHeight);
    auto groupY = groupMinY + freeHeight / 2 - juce::jmin (14, freeHeight / 4);
    groupY = juce::jlimit (groupMinY, juce::jmax (groupMinY, groupMaxY - groupHeight), groupY);

    l.monitorLabel = { m, groupY, cw, monitorHeight };
    l.meter = { m, l.monitorLabel.getBottom() + 4, cw, meterHeight };
    l.gainDivider = { m, l.meter.getBottom() + 14, cw, 1 };
    l.gainLabel = { m, l.gainDivider.getBottom() + 6, cw, gainLabelHeight };
    l.gainSlider = { m, l.gainLabel.getBottom() + 4, cw, gainSliderHeight };

    // Media Tools page fills the space between the tabs and the footer.
    l.mediaTools = { m, top - 2, cw, juce::jmax (0, l.version.getY() - 6 - (top - 2)) };
    return l;
}

bool MainView::hasRecentSignal() const noexcept
{
    return juce::Time::currentTimeMillis() - lastSignalTime < signalHoldMs;
}

void MainView::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);
    const auto l = computeLayout();

    // Header ---------------------------------------------------------------
    g.setColour (juce::Colours::white);
    g.setFont (theme::font (18.0f).boldened());
    g.drawText ("nBridge", l.title.withHeight (28), juce::Justification::centredLeft, false);
    // Compact status: dot + label, no outline or card.
    const auto state = processor.getCaptureState();
    const auto colour = stateColour (state);
    const auto statusText = captureStateName (state).toUpperCase();
    auto statusArea = l.status.toFloat();
    g.setFont (theme::font (11.5f));
    g.setColour (colour.brighter (0.2f));
    g.drawText (statusText, statusArea.withTrimmedLeft (16.0f), juce::Justification::centredRight, false);
    const auto textWidth = juce::GlyphArrangement::getStringWidth (theme::font (11.5f), statusText);
    const auto dotX = statusArea.getRight() - textWidth - 14.0f;
    g.setColour (colour);
    g.fillEllipse (dotX, statusArea.getCentreY() - 3.0f, 6.0f, 6.0f);

    g.setColour (theme::divider);
    g.fillRect (l.headerDivider);

    if (page != 0)
        return;

    // Audio monitor: label + signal state, no frame.
    drawSectionLabel (g, l.monitorLabel, "Audio Monitor");

    juce::String monitorText;
    juce::Colour monitorColour = theme::faintText;
    switch (state)
    {
        case CaptureState::Capturing:
            if (hasRecentSignal())
            {
                monitorText = "SIGNAL";
                monitorColour = theme::accentBright;
            }
            else
            {
                monitorText = "NO SIGNAL";
                monitorColour = theme::amber;
            }
            break;
        case CaptureState::Starting:
            monitorText = "STARTING";
            monitorColour = theme::amber;
            break;
        case CaptureState::Reconnecting:
            monitorText = "RECONNECTING";
            monitorColour = theme::amber;
            break;
        case CaptureState::Error:
        case CaptureState::Unsupported:
            monitorText = "NO SIGNAL";
            monitorColour = theme::red;
            break;
        case CaptureState::Idle:
            monitorText = "NO SIGNAL";
            monitorColour = theme::faintText;
            break;
    }

    g.setColour (monitorColour);
    g.setFont (theme::font (12.5f));
    g.drawText (monitorText, l.monitorLabel, juce::Justification::centredRight, false);

    // Input gain + monitor mute rows
    g.setColour (theme::divider);
    g.fillRect (l.gainDivider);
    drawSectionLabel (g, l.gainLabel, "Input Gain");

}

void MainView::resized()
{
    const auto l = computeLayout();
    sourceTabs.setBounds (l.tabs);
    sourceSelector.setBounds (l.selector);
    refreshButton.setBounds (l.refresh);
    noticeLabel.setBounds (l.notice);
    audioMeter.setBounds (l.meter);
    gainSlider.setBounds (l.gainSlider);
    pageTabs.setBounds (l.pages);
    mediaTools.setBounds (l.mediaTools);
    captureButton.setBounds (l.capture);
    settingsLink.setBounds (l.settings);

    settingsPanel.setBounds (getLocalBounds());
    settingsPanel.toFront (false);
    brandPanel.setBounds (getLocalBounds());
    sourcePicker.setBounds (getLocalBounds());
}

void MainView::mouseMove (const juce::MouseEvent& event)
{
    const auto l = computeLayout();
    const auto over = l.title.contains (event.getPosition());
    if (brandHover != over)
    {
        brandHover = over;
        setMouseCursor (over ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }
}

void MainView::mouseExit (const juce::MouseEvent&)
{
    brandHover = false;
    setMouseCursor (juce::MouseCursor::NormalCursor);
}

void MainView::mouseDown (const juce::MouseEvent& event)
{
    if (settingsPanel.isVisible() || brandPanel.isVisible())
        return;

    mediaTools.dismissUrlFocus();

    const auto l = computeLayout();
    if (l.title.contains (event.getPosition()))
    {
        brandPanel.setVisible (true);
        brandPanel.toFront (true);
        brandPanel.grabKeyboardFocus();
    }
}

void MainView::showPage (int newPage)
{
    const auto target = juce::jlimit (0, 1, newPage);
    const auto changed = target != page;

    page = target;

    if (changed)
        user_settings::setInt ("page", page);

    pageTabs.setPage (page, juce::dontSendNotification);
    sourcePicker.setVisible (false);

    // Leaving the page must not leave Settings (or its drop-downs) on screen.
    if (settingsPanel.isVisible())
        settingsPanel.setVisible (false);

    const auto capturePage = page == 0;
    sourceTabs.setVisible (capturePage);
    sourceSelector.setVisible (capturePage);
    refreshButton.setVisible (capturePage);
    noticeLabel.setVisible (capturePage);
    audioMeter.setVisible (capturePage);
    gainSlider.setVisible (capturePage);
    captureButton.setVisible (capturePage);
    mediaTools.setVisible (! capturePage);

    if (capturePage)
        refreshActiveSource();

    repaint();
}

void MainView::timerCallback()
{
    updateInterface();

    const auto now = juce::Time::currentTimeMillis();

    if (page != 0)
    {
        // Media Tools page: no device/application polling needed.
    }
    else if (processor.getSourceMode() == CaptureSource::SystemAudio)
    {
        if (now - lastDeviceRefresh >= 2500)
            refreshDevices();
    }
    else
    {
        if (now - lastApplicationRefresh >= 2500)
            refreshApplications();
    }

    if (settingsPanel.isVisible() && ++settingsRefreshCounter >= 15)
    {
        settingsRefreshCounter = 0;
        settingsPanel.refresh();
    }
}

void MainView::updateInterface()
{
    const auto source = processor.getSourceMode();
    if (source != shownSource)
    {
        shownSource = source;
        sourceTabs.setSource (source, juce::dontSendNotification);
        sourceSelector.setMode (source);
        refreshActiveSource();
        repaint();
    }

    const auto deviceId = processor.getDeviceId();
    const auto applicationPid = processor.getApplicationPid();
    if (deviceId != shownDeviceId || applicationPid != shownApplicationPid)
    {
        shownDeviceId = deviceId;
        shownApplicationPid = applicationPid;
        refreshActiveSource();
    }

    const auto state = processor.getCaptureState();
    const auto active = processor.isCaptureActive();
    const auto expectedText = active ? juce::String ("STOP CAPTURE") : juce::String ("START CAPTURE");
    if (captureButton.getButtonText() != expectedText)
    {
        captureButton.setButtonText (expectedText);
        captureButton.setName (expectedText);
    }

    if (active != shownCaptureActive)
    {
        shownCaptureActive = active;
        captureButton.setColour (juce::TextButton::buttonColourId,
                                 active ? theme::red.darker (0.35f) : theme::accent);
    }

    if (state == CaptureState::Capturing)
    {
        const auto peak = juce::jmax (processor.getMeterLeft(), processor.getMeterRight());
        if (peak > signalThreshold)
            lastSignalTime = juce::Time::currentTimeMillis();

        audioMeter.setLevels (processor.getMeterLeft(), processor.getMeterRight());
        audioMeter.repaint();
        meterWasActive = true;
    }
    else if (meterWasActive)
    {
        audioMeter.reset();
        audioMeter.repaint();
        meterWasActive = false;
    }

    updateNotice();

    const auto signal = state == CaptureState::Capturing && hasRecentSignal();
    const auto signalChanged = signal != shownSignal;
    shownSignal = signal;

    const auto status = processor.getCaptureStatus();
    if (signalChanged || status.message != shownStatus || state != shownState)
    {
        shownStatus = status.message;
        shownState = state;
        repaint();
    }
}

void MainView::refreshActiveSource()
{
    if (processor.getSourceMode() == CaptureSource::SystemAudio)
        refreshDevices();
    else
        refreshApplications();
}

void MainView::refreshDevices()
{
    if (processor.getSourceMode() != CaptureSource::SystemAudio)
        return;

    devices = AudioDeviceManager::enumeratePlaybackDevices();
    const auto fallbackName = processor.getDeviceName().isNotEmpty()
        ? processor.getDeviceName() : juce::String ("Unavailable device");
    sourceSelector.setDevices (devices, processor.getDeviceId(), fallbackName);
    lastDeviceRefresh = juce::Time::currentTimeMillis();
    updateSourcePicker();
}

void MainView::refreshApplications()
{
    if (applicationRefreshInFlight)
        return;

    applicationRefreshInFlight = true;
    updateSourcePicker();

    const juce::Component::SafePointer<MainView> safeThis (this);
    applicationRefreshPool.addJob ([safeThis]
    {
        auto found = ApplicationEnumerator::enumerateAudioApplications();

        juce::MessageManager::callAsync ([safeThis, found = std::move (found)] () mutable
        {
            auto* view = safeThis.getComponent();
            if (view == nullptr)
                return;

            view->applicationRefreshInFlight = false;
            view->applications = std::move (found);
            view->lastApplicationRefresh = juce::Time::currentTimeMillis();

            if (view->processor.getSourceMode() == CaptureSource::Application)
            {
                view->sourceSelector.setApplications (view->applications,
                                                      view->processor.getApplicationPid(),
                                                      view->processor.getApplicationPath(),
                                                      view->processor.getApplicationName());
            }

            view->updateSourcePicker();
        });
    });
}

void MainView::openSourcePicker()
{
    sourcePicker.setContent (processor.getSourceMode(),
                             devices,
                             processor.getDeviceId(),
                             applications,
                             processor.getApplicationPid(),
                             processor.getApplicationPath(),
                             processor.getApplicationName());
    sourcePicker.setVisible (true);
    sourcePicker.toFront (true);
    sourcePicker.grabKeyboardFocus();

    if (processor.getSourceMode() == CaptureSource::Application)
        refreshApplications();
    else
        refreshDevices();

    updateSourcePicker();
}

void MainView::updateSourcePicker()
{
    if (! sourcePicker.isVisible())
        return;

    const auto source = processor.getSourceMode();
    sourcePicker.setContent (source,
                             devices,
                             processor.getDeviceId(),
                             applications,
                             processor.getApplicationPid(),
                             processor.getApplicationPath(),
                             processor.getApplicationName());
    sourcePicker.setLoading (source == CaptureSource::Application
                             && applicationRefreshInFlight);
}

void MainView::changeSource (CaptureSource source)
{
    if (source == processor.getSourceMode())
        return;

    applySelectionChange ([this, source]
    {
        processor.setSourceMode (source);
    });

    sourceTabs.setSource (source, juce::dontSendNotification);
    sourceSelector.setMode (source);
    refreshActiveSource();
    updateInterface();
}

void MainView::toggleCapture()
{
    if (processor.isCaptureActive())
        processor.stopCapture();
    else
        processor.startCapture();

    updateInterface();
}

void MainView::applySelectionChange (const std::function<void()>& apply)
{
    const auto wasActive = processor.isCaptureActive();

    if (wasActive)
        processor.stopCapture();

    apply();

    if (wasActive)
        processor.startCapture();

    updateInterface();
}

void MainView::updateNotice()
{
    const auto source = processor.getSourceMode();
    const auto status = processor.getCaptureStatus();
    const auto stats = processor.getCaptureStatistics();

    juce::String text;
    juce::Colour colour = theme::faintText;

#if JUCE_WINDOWS
    if (source == CaptureSource::Application
        && ! AudioCaptureManager::isApplicationCaptureSupported())
    {
        text = ProcessLoopback::getUnsupportedMessage() + " System Audio works on this PC.";
        colour = theme::amber;
    }
    else
#endif
    {
        switch (status.state)
        {
            case CaptureState::Error:
                text = status.detail.isNotEmpty() ? status.detail : status.message;
                colour = theme::red;
                break;

            case CaptureState::Unsupported:
                text = status.detail.isNotEmpty() ? status.detail : status.message;
                colour = theme::red;
                break;

            case CaptureState::Reconnecting:
                text = status.message;
                if (status.detail.isNotEmpty())
                    text += " " + emDash() + " " + status.detail;
                colour = theme::amber;
                break;

            case CaptureState::Starting:
                text = status.detail.isNotEmpty() ? status.detail : NBRIDGE_AUDIO_TEXT("Opening the Windows audio source", "Opening macOS audio");
                colour = theme::mutedText;
                break;

            case CaptureState::Capturing:
                if (! hasRecentSignal())
                {
                    text = source == CaptureSource::Application
                        ? "No audio from the selected application right now."
                        : "No audio is playing on the selected output.";
                    colour = theme::amber;
                }
                else
                {
                    text = stats.captureFormat.isNotEmpty()
                        ? "Capture format: " + stats.captureFormat
                        : "Capturing audio";
                    colour = theme::faintText;
                }
                break;

            case CaptureState::Idle:
#if JUCE_WINDOWS
                text = source == CaptureSource::Application && ProcessLoopback::getSupportMessage().isNotEmpty()
                    ? ProcessLoopback::getSupportMessage()
                    : juce::String ("Capture runs independently of the DAW transport.");
                colour = source == CaptureSource::Application && ! ProcessLoopback::isDocumentedSupported()
                    ? theme::amber : theme::faintText;
#else
                text = "Capture runs independently of the DAW transport.";
#endif
                break;
        }
    }

    noticeLabel.setColour (juce::Label::textColourId, colour);

    if (text != shownNotice)
    {
        shownNotice = text;
        noticeLabel.setText (text, juce::dontSendNotification);
    }
}
} // namespace nbridge
