#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace nbridge::theme
{
// Scalars sliders can implement to add a hover glow without changing their
// look-and-feel globally (used by the Input Gain thumb).
struct SliderHoverSource
{
    virtual ~SliderHoverSource() = default;
    virtual float getHoverGlow() const noexcept = 0;
};

// Shared nCorpus / nErosion palette. The canvas is lighter than the controls.
inline const juce::Colour background   { 0xff372f36 };
inline const juce::Colour panel        { 0xff1c171b };
inline const juce::Colour panelRaised  = background;
inline const juce::Colour stroke       { 0xff493944 };
inline const juce::Colour divider      = panel.withAlpha (0.65f);
inline const juce::Colour text         { 0xffe6dae2 };
inline const juce::Colour mutedText    = text.withAlpha (0.78f);
inline const juce::Colour faintText    { 0xff898087 };
inline const juce::Colour accent       { 0xffc43b87 };
inline const juce::Colour accentBright { 0xfff47ab8 };
inline const juce::Colour accentDark   { 0xff855b72 };
inline const juce::Colour credit       { 0xffefb8d7 };
inline const juce::Colour activeTab    = background;
inline const juce::Colour green        { 0xff49c98a };
inline const juce::Colour amber        { 0xffe8a33d };
inline const juce::Colour red          { 0xffe5534b };
inline const juce::Colour meterTrack   = panel;
inline const juce::Colour controlTrack = panel;

// Loads Google Sans Flex from the embedded resources (once). Falls back to the
// system sans-serif font if no font file was embedded at build time.
void loadFonts();
bool hasEmbeddedFont();
juce::Font font (float height, bool bold = false);

class NBridgeLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    NBridgeLookAndFeel();

    juce::Font getAlertWindowTitleFont() override { return font (18.0f).boldened(); }
    juce::Font getAlertWindowMessageFont() override { return font (14.5f); }
    juce::Font getAlertWindowFont() override { return font (15.0f); }

    void drawButtonBackground (juce::Graphics&,
                               juce::Button&,
                               const juce::Colour& backgroundColour,
                               bool shouldDrawButtonAsHighlighted,
                               bool shouldDrawButtonAsDown) override;

    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;

    juce::Label* createSliderTextBox (juce::Slider&) override;

    void drawLinearSlider (juce::Graphics&,
                           int x, int y, int width, int height,
                           float sliderPos,
                           float minSliderPos,
                           float maxSliderPos,
                           juce::Slider::SliderStyle,
                           juce::Slider&) override;

    void drawComboBox (juce::Graphics&,
                       int width, int height,
                       bool isButtonDown,
                       int buttonX, int buttonY, int buttonW, int buttonH,
                       juce::ComboBox&) override;

    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;

    void drawToggleButton (juce::Graphics&,
                           juce::ToggleButton&,
                           bool shouldDrawButtonAsHighlighted,
                           bool shouldDrawButtonAsDown) override;

    void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;
    void drawPopupMenuItem (juce::Graphics&,
                            const juce::Rectangle<int>& area,
                            bool isSeparator,
                            bool isActive,
                            bool isHighlighted,
                            bool isTicked,
                            bool hasSubMenu,
                            const juce::String& text,
                            const juce::String& shortcutKeyText,
                            const juce::Drawable* icon,
                            const juce::Colour* textColour) override;
    juce::Font getPopupMenuFont() override;

    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;

    void drawResizableFrame (juce::Graphics&, int, int, const juce::BorderSize<int>&) override {}
    void drawCornerResizer (juce::Graphics&, int w, int h, bool isMouseOver, bool isMouseDragging) override;
};
} // namespace nbridge::theme
