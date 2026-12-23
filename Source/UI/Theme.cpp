#include "Theme.h"

#include "NBridgeAssets.h"

namespace nbridge::theme
{
namespace
{
struct FontSet
{
    juce::Typeface::Ptr regular, medium, bold;
};

FontSet loadFontSet()
{
    FontSet set;

    for (int i = 0; i < NBridgeAssets::namedResourceListSize; ++i)
    {
        const juce::String file (NBridgeAssets::originalFilenames[i]);
        const auto lower = file.toLowerCase();
        if (! (lower.endsWith (".ttf") || lower.endsWith (".otf")))
            continue;

        int size = 0;
        const auto* data = NBridgeAssets::getNamedResource (NBridgeAssets::namedResourceList[i], size);
        if (data == nullptr || size <= 0)
            continue;

        auto typeface = juce::Typeface::createSystemTypefaceFor (data, static_cast<size_t> (size));
        if (typeface == nullptr)
            continue;

        if (lower.contains ("bold") && ! lower.contains ("semi"))
            set.bold = typeface;
        else if (lower.contains ("medium") || lower.contains ("semibold"))
            set.medium = typeface;
        else if (lower == "interface.ttf" || set.regular == nullptr)
            set.regular = typeface;
    }

    if (set.regular == nullptr)
        set.regular = set.medium != nullptr ? set.medium : set.bold;

    return set;
}

const FontSet& fontSet()
{
    static const FontSet set = loadFontSet();
    return set;
}
} // namespace

void loadFonts() { (void) fontSet(); }

bool hasEmbeddedFont() { return fontSet().regular != nullptr; }

juce::Font font (float height, bool bold)
{
    const auto& set = fontSet();

    if (set.regular == nullptr)
        return juce::Font (juce::FontOptions (height, bold ? juce::Font::bold : juce::Font::plain));

    if (bold)
    {
        if (set.bold != nullptr)
            return juce::Font (juce::FontOptions (set.bold).withHeight (height));

        if (set.medium != nullptr)
            return juce::Font (juce::FontOptions (set.medium).withHeight (height));

        return juce::Font (juce::FontOptions (set.regular).withHeight (height)).boldened();
    }

    return juce::Font (juce::FontOptions (set.regular).withHeight (height));
}

void NBridgeLookAndFeel::drawCornerResizer (juce::Graphics& g, int w, int h,
                                            bool isMouseOver, bool isMouseDragging)
{
    const auto colour = (isMouseOver || isMouseDragging) ? accentBright : text;
    g.setColour (colour);
    for (int i = 0; i < 3; ++i)
    {
        const auto offset = static_cast<float> (4 + i * 4);
        g.drawLine (static_cast<float> (w) - offset, static_cast<float> (h) - 2.0f,
                    static_cast<float> (w) - 2.0f, static_cast<float> (h) - offset, 1.2f);
    }
}

NBridgeLookAndFeel::NBridgeLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, background);
    setColour (juce::PopupMenu::backgroundColourId, panel);
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, accent);
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
    setColour (juce::ComboBox::backgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::ComboBox::outlineColourId, stroke);
    setColour (juce::ComboBox::arrowColourId, mutedText);
    setColour (juce::Label::textColourId, text);
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, text);
    setColour (juce::Slider::thumbColourId, accentBright);
    setColour (juce::ScrollBar::thumbColourId, accent);
    setColour (juce::ScrollBar::backgroundColourId, panel);
    setColour (juce::AlertWindow::backgroundColourId, background);
    setColour (juce::AlertWindow::outlineColourId, panel);
    setColour (juce::AlertWindow::textColourId, text);
    setColour (juce::TextButton::buttonColourId, panel);
    setColour (juce::ResizableWindow::backgroundColourId, background);
    setColour (juce::Slider::trackColourId, accent);
    setColour (juce::Slider::backgroundColourId, controlTrack);
    setColour (juce::TooltipWindow::backgroundColourId, panelRaised);
    setColour (juce::TooltipWindow::textColourId, text);
    setColour (juce::TooltipWindow::outlineColourId, stroke);
}

void NBridgeLookAndFeel::drawButtonBackground (juce::Graphics& g,
                                                juce::Button& button,
                                                const juce::Colour& backgroundColour,
                                                bool highlighted,
                                                bool down)
{
    auto colour = backgroundColour;
    if (! button.isEnabled())
        colour = colour.withAlpha (0.35f);
    else if (down)
        colour = colour == accent ? accentDark : colour.darker (0.12f);
    else if (highlighted)
        colour = colour == accent ? accentBright : colour.brighter (0.08f);

    const auto bounds = button.getLocalBounds().toFloat().reduced (0.5f);
    const auto radius = 3.0f;
    g.setColour (colour);
    g.fillRoundedRectangle (bounds, radius);

    if (button.getToggleState())
    {
        g.setColour (text.withAlpha (0.16f));
        g.drawRoundedRectangle (bounds.reduced (0.5f), radius, 1.0f);
    }
}

juce::Font NBridgeLookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
{
    return font (buttonHeight < 28 ? 14.0f : 15.0f);
}

juce::Label* NBridgeLookAndFeel::createSliderTextBox (juce::Slider& slider)
{
    auto* label = LookAndFeel_V4::createSliderTextBox (slider);
    label->setFont (font (14.0f));
    return label;
}

void NBridgeLookAndFeel::drawLinearSlider (juce::Graphics& g,
                                           int x, int y, int width, int height,
                                           float sliderPos,
                                           float, float,
                                           juce::Slider::SliderStyle style,
                                           juce::Slider& slider)
{
    if (style != juce::Slider::LinearHorizontal)
    {
        LookAndFeel_V4::drawLinearSlider (g, x, y, width, height, sliderPos,
                                          sliderPos, sliderPos, style, slider);
        return;
    }

    const auto centreY = static_cast<float> (y) + static_cast<float> (height) * 0.5f;
    const juce::Rectangle<float> track (static_cast<float> (x) + 5.0f,
                                        centreY - 5.0f,
                                        static_cast<float> (width) - 10.0f,
                                        10.0f);

    g.setColour (controlTrack);
    g.fillRoundedRectangle (track, 4.0f);

    const auto fillWidth = juce::jlimit (0.0f, track.getWidth(),
                                         sliderPos - track.getX());
    if (fillWidth > 0.0f)
    {
        g.setColour (accent);
        g.fillRoundedRectangle (track.withWidth (fillWidth).reduced (0.0f, 1.0f), 2.0f);
    }

    const auto thumbX = juce::jlimit (track.getX(), track.getRight(), sliderPos);
    float glow = 0.0f;
    if (auto* hover = dynamic_cast<SliderHoverSource*> (&slider))
        glow = juce::jlimit (0.0f, 1.0f, hover->getHoverGlow());

    g.setColour (accentBright.interpolatedWith (juce::Colours::white, glow));
    g.fillRoundedRectangle (thumbX - 1.5f, centreY - 9.0f, 3.0f, 18.0f, 1.5f);
}

void NBridgeLookAndFeel::drawComboBox (juce::Graphics& g,
                                       int width, int height,
                                       bool,
                                       int, int, int, int,
                                       juce::ComboBox& box)
{
    const auto bounds = juce::Rectangle<float> (0.0f, 0.0f,
                                                static_cast<float> (width),
                                                static_cast<float> (height)).reduced (0.5f);

    const auto over = box.isMouseOver (true) && box.isEnabled();
    const auto open = box.isPopupActive();
    g.setColour (panel);
    g.fillRoundedRectangle (bounds, 3.0f);
    if (open || box.hasKeyboardFocus (false))
    {
        g.setColour (accent);
        g.drawRoundedRectangle (bounds, 3.0f, 1.0f);
    }
    const auto x = bounds.getRight() - 10.0f;
    const auto y = bounds.getCentreY();
    g.setColour (open || over ? juce::Colours::white : accentBright);
    g.drawLine (x - 3, y - 1, x, y + 2, 1.3f);
    g.drawLine (x, y + 2, x + 3, y - 1, 1.3f);
}

void NBridgeLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (7, 0, box.getWidth() - 25, box.getHeight());
    label.setFont (font (14.8f));
    label.setColour (juce::Label::textColourId, text);
}

juce::Font NBridgeLookAndFeel::getComboBoxFont (juce::ComboBox&)
{
    return font (14.8f);
}

void NBridgeLookAndFeel::drawToggleButton (juce::Graphics& g,
                                           juce::ToggleButton& button,
                                           bool highlighted,
                                           bool)
{
    const auto bounds = button.getLocalBounds().toFloat();
    const auto switchWidth = 40.0f;
    const auto switchHeight = 22.0f;
    const auto switchArea = juce::Rectangle<float> (bounds.getRight() - switchWidth,
                                                    bounds.getCentreY() - switchHeight * 0.5f,
                                                    switchWidth, switchHeight);

    // Hover / pressed / focus apply to the switch only, never to the label.
    const auto on = button.getToggleState();
    const auto overSwitch = highlighted && button.isEnabled();
    const auto pressed = overSwitch && button.isMouseButtonDown();

    g.setColour (on ? (pressed ? accentDark : accent)
                    : pressed ? controlTrack.interpolatedWith (accent, 0.5f)
                              : overSwitch ? controlTrack.interpolatedWith (accent, 0.32f)
                                           : controlTrack);
    g.fillRoundedRectangle (switchArea, switchHeight * 0.5f);

    if (overSwitch && ! pressed)
    {
        // Faint accent affordance, clearly weaker than the solid "on" fill.
        g.setColour ((on ? accentBright : accent).withAlpha (on ? 0.55f : 0.42f));
        g.drawRoundedRectangle (switchArea.reduced (0.5f), switchHeight * 0.5f, 1.0f);
    }

    if (button.hasKeyboardFocus (false))
    {
        g.setColour (accentBright.withAlpha (0.9f));
        g.drawRoundedRectangle (switchArea.expanded (2.0f), switchHeight * 0.5f + 2.0f, 1.2f);
    }

    const auto knob = switchHeight - 6.0f;
    const auto knobX = button.getToggleState()
        ? switchArea.getRight() - knob - 3.0f
        : switchArea.getX() + 3.0f;
    g.setColour (text);
    g.fillEllipse (knobX, switchArea.getY() + 3.0f, knob, knob);

    g.setColour (text);
    g.setFont (font (14.8f));
    g.drawText (button.getButtonText(),
                bounds.withTrimmedRight (switchWidth + 12.0f),
                juce::Justification::centredLeft, true);
}

void NBridgeLookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int width, int height)
{
    const auto bounds = juce::Rectangle<float> (0.0f, 0.0f,
                                                static_cast<float> (width),
                                                static_cast<float> (height)).reduced (0.5f);
    g.setColour (panel);
    g.fillRoundedRectangle (bounds, 3.0f);
    g.setColour (stroke);
    g.drawRoundedRectangle (bounds, 3.0f, 1.0f);
}

void NBridgeLookAndFeel::drawPopupMenuItem (juce::Graphics& g,
                                            const juce::Rectangle<int>& area,
                                            bool isSeparator,
                                            bool isActive,
                                            bool isHighlighted,
                                            bool isTicked,
                                            bool hasSubMenu,
                                            const juce::String& itemText,
                                            const juce::String& shortcutKeyText,
                                            const juce::Drawable* icon,
                                            const juce::Colour* textColour)
{
    if (isSeparator)
    {
        g.setColour (stroke);
        g.fillRect (area.reduced (10, 0).removeFromTop (1).translated (0, area.getHeight() / 2));
        return;
    }

    auto row = area.reduced (4, 1);
    if (isHighlighted && isActive)
    {
        g.setColour (accent);
        g.fillRoundedRectangle (row.toFloat(), 3.0f);
    }

    auto colour = textColour != nullptr ? *textColour : theme::text;
    if (! isActive)
        colour = faintText;

    g.setColour (isHighlighted && isActive ? juce::Colours::white : colour);
    g.setFont (getPopupMenuFont());
    g.drawFittedText (itemText, row.withTrimmedLeft (10).withTrimmedRight (30),
                      juce::Justification::centredLeft, 1);

    if (isTicked)
    {
        g.setColour (isHighlighted ? juce::Colours::white : accentBright);
        g.fillEllipse (static_cast<float> (row.getRight() - 18),
                       static_cast<float> (row.getCentreY() - 3), 6.0f, 6.0f);
    }

    if (shortcutKeyText.isNotEmpty())
    {
        g.setColour (mutedText);
        g.setFont (font (11.0f));
        g.drawText (shortcutKeyText, row.removeFromRight (50),
                    juce::Justification::centredRight);
    }

    if (hasSubMenu)
    {
        juce::Path arrow;
        arrow.startNewSubPath (row.getRight() - 12.0f, static_cast<float> (row.getCentreY()) - 4.0f);
        arrow.lineTo (row.getRight() - 7.0f, static_cast<float> (row.getCentreY()));
        arrow.lineTo (row.getRight() - 12.0f, static_cast<float> (row.getCentreY()) + 4.0f);
        g.strokePath (arrow, juce::PathStrokeType (1.3f));
    }

    juce::ignoreUnused (icon);
}

juce::Font NBridgeLookAndFeel::getPopupMenuFont()
{
    return font (16.0f);
}

void NBridgeLookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& tooltipText,
                                      int width, int height)
{
    const auto bounds = juce::Rectangle<float> (0.0f, 0.0f,
                                                static_cast<float> (width),
                                                static_cast<float> (height)).reduced (0.5f);
    g.setColour (panel);
    g.fillRoundedRectangle (bounds, 3.0f);
    g.setColour (stroke);
    g.drawRoundedRectangle (bounds, 3.0f, 1.0f);
    g.setColour (theme::text);
    g.setFont (font (12.0f));
    g.drawFittedText (tooltipText, bounds.toNearestInt().reduced (8, 5),
                      juce::Justification::centredLeft, 3);
}
} // namespace nbridge::theme
