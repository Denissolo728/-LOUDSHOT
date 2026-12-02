// Spec refs: §0.2 (visual language), §2 (threads), §5 (metering), §7 (UI zones + color tokens),
//            §8.1 (FIFO consumer), §10 (A/B/BYPASS), §11 (preset combo), §13 Phase 1 (themeDark shell)
#include "LoudshotEditor.h"
#include "LoudshotFonts.h"
#include "LoudshotProcessor.h"

#include <cmath>

namespace
{
constexpr float kMeterFloorDb    = -60.0f;   // §5 display domain floor (-60..+3 dB)
constexpr float kMeterCeilingDb  = 3.0f;
constexpr float kDangerLineDb    = -2.0f;    // §0.7 default true-peak ceiling / §7 danger line
constexpr float kCorrelationGood = 0.5f;     // mono-compat threshold for phone speakers (§5)

// §0.9-B4 typography: UI copy in Space Grotesk, all numeric metering in JetBrains Mono.
inline juce::Font uiFontFor (int heightPx)
{
    return LoudshotFonts::ui (juce::jmax (9.0f, (float) heightPx * 0.16f));
}
inline juce::Font monoFontFor (int heightPx)
{
    return LoudshotFonts::mono (juce::jmax (9.0f, (float) heightPx * 0.16f));
}

// §0.9-B4: About content must show the OFL notices for the embedded fonts.
juce::String oflNoticeText()
{
    return juce::String ("LOUDSHOT v1.0.0-beta1  \u2022  Smart Social Media Mastering\n\n"
                         "Typography embedded in this build (SIL Open Font License 1.1):\n\n"
                         "Space Grotesk \u00A9 2016\u20132020 Florian Karsten, "
                         "released under the SIL Open Font License 1.1.\n"
                         "JetBrains Mono \u00A9 2020 The JetBrains Mono Project Authors, "
                         "released under the SIL Open Font License 1.1.\n\n"
                         "Both fonts are licensed, you are free to use them per the OFL terms. "
                         "Source and full license text included with the embedded binary data.");
}
}

ColorTokens::ColorTokens (bool dark)
{
    if (dark)
    {
        bg    = juce::Colour (0xFF0B0E14);   // §7
        panel = juce::Colour (0xFF12161F);   // §7
        text  = juce::Colour (0xFFE6EAF2);   // §7
    }
    else
    {
        // P4: light variant derived by documented linear blend toward #FFFFFF for surfaces
        // and toward #0B0E14 for text, keeping the §7 accent tokens intact.
        bg    = hybrid (juce::Colour (0xFF0B0E14), juce::Colour (0xFFFFFFFF), 0.85f);
        panel = hybrid (juce::Colour (0xFF12161F), juce::Colour (0xFFFFFFFF), 0.70f);
        text  = hybrid (juce::Colour (0xFFE6EAF2), juce::Colour (0xFF0B0E14), 0.84f);
    }
}

//==============================================================================
void AppLookAndFeel::drawToggleButton (juce::Graphics& g, juce::ToggleButton& button,
                                       bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown)
{
    auto bounds = button.getLocalBounds().reduced (2, 2);
    const float corner = juce::jmin (8.0f, bounds.getHeight() * 0.4f);

    juce::Colour base = button.getToggleState() ? palette.accent : palette.panel.darker (0.25f);

    if (shouldDrawButtonAsDown)
        base = base.darker (0.4f);
    else if (shouldDrawButtonAsHighlighted)
        base = base.brighter (0.3f);

    g.setColour (base);
    g.fillRoundedRectangle (bounds.toFloat(), corner);

    if (! button.getToggleState())
    {
        g.setColour (palette.withAlpha (palette.text, 0.35f));
        g.drawRoundedRectangle (bounds.toFloat(), corner, 1.0f);
    }

    g.setColour (button.getToggleState() ? juce::Colours::black.withAlpha (0.55f) : palette.text);
    g.setFont (uiFontFor (button.getHeight()));
    g.drawText (button.getButtonText(), bounds, juce::Justification::centred, true);
}

juce::Font AppLookAndFeel::getTextButtonFont (juce::TextButton&, int buttonHeight)
{
    return uiFontFor (buttonHeight);
}

void AppLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& button,
                                           const juce::Colour&, bool, bool)
{
    g.setColour (button.isMouseOver() ? palette.accent.darker (0.4f) : palette.panel.darker (0.3f));
    const auto bounds = button.getLocalBounds().reduced (1, 1).toFloat();
    g.fillRoundedRectangle (bounds, juce::jmin (6.0f, bounds.getHeight() * 0.3f));
}

juce::Font AppLookAndFeel::getComboBoxFont (juce::ComboBox&)
{
    return uiFontFor (22);
}

void AppLookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool, int, int, int, int,
                                   juce::ComboBox&)
{
    const auto bounds = juce::Rectangle<int> (width, height).toFloat();
    g.setColour (palette.panel.brighter (0.06f));
    g.fillRoundedRectangle (bounds, 6.0f);
    g.setColour (palette.withAlpha (palette.text, 0.4f));
    g.drawRoundedRectangle (bounds, 6.0f, 1.0f);

    const auto arrow = juce::Rectangle<int> (width - 18, height / 2 - 3, 8, 8);
    juce::Path p;
    p.addTriangle ((float) arrow.getX(), (float) arrow.getY() + 1,
                   (float) arrow.getRight(), (float) arrow.getY() + 1,
                   (float) arrow.getCentreX(), (float) arrow.getBottom());
    g.setColour (palette.text);
    g.fillPath (p);
}

void AppLookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& labelToPosition)
{
    labelToPosition.setBounds (box.getLocalBounds().reduced (8, 0).withTrimmedRight (18));
    labelToPosition.setJustificationType (juce::Justification::centredLeft);
    labelToPosition.setFont (getComboBoxFont (box));
}

//==============================================================================
void SmartMasterButton::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().reduced (2, 2).toFloat();
    const float corner = juce::jmin (bounds.getHeight() * 0.5f, 8.0f);

    if (onTarget)
    {
        g.setColour (palette.mint);
        g.fillRoundedRectangle (bounds, corner);
    }
    else if (engaged)
    {
        g.setColour (palette.accent.darker (0.28f));
        g.fillRoundedRectangle (bounds, corner);
        g.setColour (palette.withAlpha (palette.accent, 0.55f));
        g.drawRoundedRectangle (bounds, corner, 1.5f);
    }
    else
    {
        g.setColour (palette.panel.darker (0.3f));
        g.fillRoundedRectangle (bounds, corner);
        g.setColour (palette.withAlpha (palette.text, 0.35f));
        g.drawRoundedRectangle (bounds, corner, 1.5f);
    }

    const juce::String label = juce::String::fromUTF8 (engaged ? (onTarget ? "ON TARGET" : "ARMED\xE2\x80\xA6")
                                                               : "SMART MASTER");   // §0.9-B3: exactly 3 states
    g.setColour (onTarget ? juce::Colour (0xFF06251A) : (engaged ? palette.accent.brighter (0.25f) : palette.text));
    g.setFont (uiFontFor ((int) bounds.getHeight()));
    g.drawText (label, bounds, juce::Justification::centred, true);
}

//==============================================================================
Knob::Knob (const juce::String& nameText, const ColorTokens& palette_)
    : Slider (juce::Slider::RotaryVerticalDrag, juce::Slider::NoTextBox),
      palette (palette_),
      title (nameText)
{
    setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
}

void Knob::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().reduced (getWidth() / 8).toFloat();
    const auto centre = bounds.getCentre();
    const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f - 2.0f;

    const float startAngle  = juce::MathConstants<float>::pi * 1.25f;
    const float endAngle    = juce::MathConstants<float>::pi * 1.75f;
    const float range       = endAngle - startAngle;

    const float norm = (float) getNormalisableRange().convertTo0to1 ((double) getValue());
    const float valueAngle = startAngle + range * norm;

    g.setColour (palette.withAlpha (palette.text, 0.18f));
    g.drawEllipse (juce::Rectangle<float> (centre.x - radius, centre.y - radius, radius * 2, radius * 2),
                   2.0f);

    const float lineW = juce::jmax (2.0f, radius * 0.22f);
    juce::Path arc;
    arc.addArc (centre.x - radius, centre.y - radius, radius * 2, radius * 2,
                startAngle, valueAngle, true);
    g.setColour (juce::Colours::black.withAlpha (0.55f));
    g.strokePath (arc, juce::PathStrokeType (lineW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    g.setColour (palette.accent);
    g.strokePath (arc, juce::PathStrokeType (lineW, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float pointerRad = radius - lineW * 0.5f - 3.0f;
    g.setColour (palette.text);
    g.drawLine ((float) centre.x, (float) centre.y,
                (float) centre.x + pointerRad * (float) std::cos ((double) valueAngle),
                (float) centre.y + pointerRad * (float) std::sin ((double) valueAngle), 2.0f);

    g.setColour (palette.text);
    g.setFont (LoudshotFonts::ui (juce::jmax (9.0f, getHeight() * 0.13f)));
    g.drawText (title, bounds.reduced (4, 0).withTrimmedBottom (getHeight() * 0.62f),
                juce::Justification::centredBottom, true);

    g.setColour (palette.withAlpha (palette.text, 0.85f));
    g.setFont (LoudshotFonts::mono (juce::jmax (9.0f, getHeight() * 0.13f)));
    g.drawText (juce::String (getValue(), 1), bounds.reduced (4, 0).withTrimmedTop (getHeight() * 0.55f),
                juce::Justification::centredTop, true);
}

//==============================================================================
VBarMeter::VBarMeter (const juce::String& nameText, const ColorTokens& palette_, bool hasTargetBracket)
    : palette (palette_), name (nameText), hasBracket (hasTargetBracket)
{
}

float VBarMeter::dBToY (float dB) const noexcept
{
    const float clamped = juce::jlimit (kMeterFloorDb, kMeterCeilingDb, dB);
    const float norm    = (clamped - kMeterFloorDb) / (kMeterCeilingDb - kMeterFloorDb);
    return getHeight() * (1.0f - norm);
}

void VBarMeter::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (palette.panel.brighter (0.05f));
    g.fillRoundedRectangle (bounds, 4.0f);

    const float yValue = dBToY (value);

    if (hasBracket)
    {
        const float yTop    = dBToY (-13.5f);
        const float yBottom = dBToY (-14.5f);
        g.setColour (palette.withAlpha (palette.accent, inTarget ? 0.55f : 0.22f));
        g.fillRect (5.0f, yBottom, bounds.getWidth() - 10.0f, yTop - yBottom);
        g.setColour (palette.withAlpha (palette.accent, 0.5f));
        g.drawHorizontalLine ((int) yTop, 5.0f, bounds.getRight() - 5.0f);
        g.drawHorizontalLine ((int) yBottom, 5.0f, bounds.getRight() - 5.0f);
    }

    const bool noData = value <= kMeterFloorDb + 0.5f;
    if (! noData)
    {
        juce::ColourGradient grad (palette.mint.withAlpha (0.9f),
                                   (float) bounds.getCentreX(), yValue,
                                   palette.mint.darker (0.75f),
                                   (float) bounds.getCentreX(), bounds.getBottom(),
                                   false);
        g.setGradientFill (grad);
        g.fillRect (5.0f, yValue, bounds.getWidth() - 10.0f, bounds.getBottom() - yValue);

        g.setColour (palette.mint);
        g.drawHorizontalLine ((int) yValue, 5.0f, bounds.getRight() - 5.0f);
    }

    g.setColour (palette.withAlpha (palette.text, 0.6f));
    g.setFont (uiFontFor (getHeight()));
    g.drawText (name, bounds.reduced (2, 0).withTrimmedBottom (getHeight() * 0.55f),
                juce::Justification::centred, true);

    if (noData)
    {
        g.setColour (palette.withAlpha (palette.text, 0.4f));
        g.setFont (monoFontFor (getHeight()));
        g.drawText ("--", bounds.reduced (2, 0).withTrimmedTop (getHeight() * 0.4f),
                    juce::Justification::centred, true);
    }
}

//==============================================================================
PeakMeterBar::PeakMeterBar (const ColorTokens& palette_, float ceilingDb_, float)
    : palette (palette_), ceilingDb (ceilingDb_)
{
}

void PeakMeterBar::mouseDown (const juce::MouseEvent&)
{
    clipSticky = false;    // §7: sticky clip flag cleared on click
    repaint();
}

void PeakMeterBar::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (palette.panel.brighter (0.05f));
    g.fillRoundedRectangle (bounds, 5.0f);

    const float left  = bounds.getX() + 6.0f;
    const float right = bounds.getRight() - 6.0f;
    const float floorY = bounds.getCentreY();

    const auto xForDb = [&] (float db)
    {
        const float clamped = juce::jlimit (kMeterFloorDb, kMeterCeilingDb, db);
        return left + (right - left) * ((clamped - kMeterFloorDb) / (kMeterCeilingDb - kMeterFloorDb));
    };

    for (int lane = 0; lane < 2; ++lane)
    {
        const float y  = lane == 0 ? floorY - 10.0f : floorY + 2.0f;
        const float h  = bounds.getHeight() * 0.24f;
        const float db = lane == 0 ? valueL : valueR;
        const float xv = xForDb (db);

        g.setColour (db > ceilingDb ? palette.danger : palette.mint);
        g.fillRect (left, y, juce::jmax (xv - left, 0.0f), h);

        g.setColour (palette.withAlpha (palette.text, 0.55f));
        g.setFont (monoFontFor ((int) bounds.getHeight()));
        g.drawText (juce::String (lane == 0 ? "L " : "R ") + juce::String (db, 1) + " dB",
                    juce::Rectangle<int> (4, (int) y - 1, 56, (int) (h + 2)),
                    juce::Justification::centredLeft, true);
    }

    const float xDanger = xForDb (ceilingDb);
    g.setColour (palette.danger);
    g.drawLine (xDanger, bounds.getY() + 2, xDanger, bounds.getBottom() - 2, 1.0f);

    if (clipSticky)
    {
        g.setColour (palette.danger);
        g.fillRoundedRectangle (bounds.getRight() - 52.0f, bounds.getY() + 4, 46.0f, bounds.getHeight() - 8, 3.0f);
        g.setColour (juce::Colours::white);
        g.setFont (monoFontFor ((int) bounds.getHeight()).boldened());
        g.drawText ("CLIP", juce::Rectangle<int> ((int) (bounds.getRight() - 52), (int) (bounds.getY() + 4),
                                                  46, (int) bounds.getHeight() - 8),
                    juce::Justification::centred, true);
    }
}

//==============================================================================
CorrelationMeter::CorrelationMeter (const ColorTokens& palette_) : palette (palette_)
{
}

void CorrelationMeter::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (palette.panel.brighter (0.05f));
    g.fillRoundedRectangle (bounds, 5.0f);

    const float cy = bounds.getCentreY();
    const float barHalfH = bounds.getHeight() * 0.2f;
    const float left = bounds.getX() + 8.0f;
    const float right = bounds.getRight() - 8.0f;
    const auto xFor = [&] (float v) { return left + (right - left) * 0.5f * (1.0f + v); };

    g.setColour (palette.withAlpha (palette.text, 0.25f));
    g.drawLine (xFor (-1.0f), bounds.getY() + 4, xFor (-1.0f), bounds.getBottom() - 4, 1.0f);
    g.drawLine (xFor (0.0f), bounds.getY() + 4, xFor (0.0f), bounds.getBottom() - 4, 1.0f);
    g.drawLine (xFor (1.0f), bounds.getY() + 4, xFor (1.0f), bounds.getBottom() - 4, 1.0f);

    const float xGood = xFor (kCorrelationGood);
    const float xHi = xFor (1.0f);
    g.setColour (palette.withAlpha (palette.mint, 0.14f));
    g.fillRect (xGood, bounds.getY() + 4, std::max (0.0f, xHi - xGood), bounds.getHeight() - 8);

    const float xValue = xFor (correlation);
    const juce::Colour valueColour = correlation >= kCorrelationGood ? palette.mint : palette.danger;
    g.setColour (valueColour);
    g.fillRect (xValue - 1.5f, cy - barHalfH, 3.0f, barHalfH * 2.0f);

    g.setColour (palette.withAlpha (palette.text, 0.6f));
    g.setFont (monoFontFor (getHeight()));
    g.drawText (juce::String ("CORR ") + juce::String (correlation, 2),
                juce::Rectangle<int> (8, getHeight() - getHeight() / 3, getWidth() - 16, getHeight() / 3),
                juce::Justification::centred, true);
}

//==============================================================================
HistoryGraph::HistoryGraph (const ColorTokens& palette_) : palette (palette_)
{
}

void HistoryGraph::addSample (float shortTermLufs, float limiterGrDb) noexcept
{
    shortTerm[static_cast<std::size_t> (writeIndex)] = shortTermLufs;
    gr[static_cast<std::size_t> (writeIndex)] = limiterGrDb;
    writeIndex = (writeIndex + 1) % kHistorySlots;
    sampleCount = juce::jmin (sampleCount + 1, kHistorySlots);
}

void HistoryGraph::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (palette.panel.brighter (0.05f));
    g.fillRoundedRectangle (bounds, 5.0f);

    g.setColour (palette.withAlpha (palette.text, 0.22f));
    for (int i = 0; i <= 4; ++i)
        g.drawHorizontalLine ((int) (bounds.getY() + bounds.getHeight() * (i / 4.0f)),
                              bounds.getX() + 4, bounds.getRight() - 4);

    g.setColour (palette.withAlpha (palette.text, 0.35f));
    g.setFont (uiFontFor ((int) bounds.getHeight()));
    g.drawText ("SHORT-TERM 20s", juce::Rectangle<int> (10, 6, getWidth() - 20, 18),
                juce::Justification::topLeft, true);
    g.drawText ("LIMITER GR", juce::Rectangle<int> (10, getHeight() - 24, getWidth() - 20, 18),
                juce::Justification::bottomRight, true);

    const auto yLufs = [&] (float lufs)
    {
        const float norm = juce::jlimit (0.0f, 1.0f, (lufs - kMeterFloorDb) / (kMeterCeilingDb - kMeterFloorDb));
        return bounds.getBottom() - norm * (bounds.getHeight() * 0.72f);
    };

    const float yTop = yLufs (-13.5f);
    const float yBot = yLufs (-14.5f);
    g.setColour (palette.withAlpha (palette.accent, 0.14f));
    g.fillRect (bounds.getX() + 4, yBot, bounds.getWidth() - 8, yTop - yBot);

    const int span = juce::jmin (sampleCount, kHistorySlots);
    const auto xForSlot = [&] (int slotIndex)
    {
        return bounds.getX() + 4 + (float) slotIndex / (float) kHistorySlots * (bounds.getWidth() - 8.0f);
    };

    juce::Path st;
    for (int i = 0; i < span; ++i)
    {
        const int idx = (writeIndex - span + i + kHistorySlots) % kHistorySlots;
        const float x = xForSlot (i);
        const float y = yLufs (shortTerm[static_cast<std::size_t> (idx)]);
        if (i == 0) st.startNewSubPath (x, y);
        else        st.lineTo (x, y);
    }
    if (span > 0)
    {
        g.setColour (palette.mint);
        g.strokePath (st, juce::PathStrokeType (1.2f));
    }

    juce::Path grp;
    const float grBaseY = bounds.getBottom() - 6.0f;
    for (int i = 0; i < span; ++i)
    {
        const int idx = (writeIndex - span + i + kHistorySlots) % kHistorySlots;
        const float x = xForSlot (i);
        const float grValue = juce::jlimit (-30.0f, 0.0f, gr[static_cast<std::size_t> (idx)]);
        const float y = grBaseY + grValue * 0.5f;
        if (i == 0) grp.startNewSubPath (x, y);
        else        grp.lineTo (x, y);
    }
    if (span > 0)
    {
        g.setColour (palette.accent);
        g.strokePath (grp, juce::PathStrokeType (1.0f));
    }
}

//==============================================================================
class AboutDialog final : public juce::Component
{
public:
    explicit AboutDialog (const ColorTokens& colors)
        : colors (colors), buttons (std::make_unique<AppLookAndFeel> (colors))
    {
        setSize (560, 340);
        okButton = std::make_unique<juce::TextButton> ("OK");
        okButton->setLookAndFeel (buttons.get());
        addAndMakeVisible (okButton.get());
        okButton->onClick = [this]
        {
            if (auto* dw = findParentComponentOfClass<juce::DialogWindow>())
                dw->exitModalState (0);
        };
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colors.bg);

        g.setColour (colors.text);
        g.setFont (LoudshotFonts::ui (22.0f, true));
        g.drawText ("LOUDSHOT v1.0.0-beta1", juce::Rectangle<int> (24, 18, getWidth() - 48, 30),
                    juce::Justification::centredLeft, true);
        g.setFont (LoudshotFonts::ui (11.0f));
        g.setColour (colors.withAlpha (colors.accent, 0.85f));
        g.drawText ("Smart Social Media Mastering", juce::Rectangle<int> (24, 46, getWidth() - 48, 20),
                    juce::Justification::centredLeft, true);

        g.setColour (colors.withAlpha (colors.text, 0.92f));
        g.setFont (LoudshotFonts::ui (12.0f));
        juce::TextLayout layout;
        layout.createLayoutWithBalancedLineLengths (juce::AttributedString (oflNoticeText()),
                                                    (float) (getWidth() - 48));
        layout.draw (g, juce::Rectangle<float> (24.0f, 86.0f, (float) (getWidth() - 48), 210.0f));

        okButton->setBounds (getWidth() - 100, getHeight() - 40, 76, 26);
    }

private:
    ColorTokens colors;
    std::unique_ptr<AppLookAndFeel> buttons;
    std::unique_ptr<juce::TextButton> okButton;
};

void LoudshotAudioProcessorEditor::showAboutDialog()
{
    juce::DialogWindow::LaunchOptions opts;
    opts.content.setOwned (new AboutDialog (lookAndFeel->getPalette()));
    opts.content->setLookAndFeel (lookAndFeel.get());
    opts.dialogTitle                   = "About";
    opts.dialogBackgroundColour        = lookAndFeel->getPalette().bg;
    opts.escapeKeyTriggersCloseButton  = true;
    opts.resizable                     = false;
    opts.useNativeTitleBar             = false;
    if (auto* dw = opts.launchAsync())
        dw->centreWithSize (560, 340);
}

//==============================================================================
LoudshotAudioProcessorEditor::LoudshotAudioProcessorEditor (LoudshotAudioProcessor& processor)
    : AudioProcessorEditor (processor),
      processorRef (processor),
      apvts (processor.apvts),
      lookAndFeel (std::make_unique<AppLookAndFeel> (ColorTokens::dark())),
      titleLabel (std::make_unique<juce::Label>()),
      platformCombo (std::make_unique<juce::ComboBox>()),
      smartMasterButton (std::make_unique<SmartMasterButton> (ColorTokens::dark())),
      themeToggle (std::make_unique<juce::ToggleButton> ("DARK")),
      aboutButton (std::make_unique<juce::TextButton> ("i")),
      inputKnob (std::make_unique<Knob> ("INPUT", ColorTokens::dark())),
      intensityKnob (std::make_unique<Knob> ("INTENSITY", ColorTokens::dark())),
      outputKnob (std::make_unique<Knob> ("OUTPUT", ColorTokens::dark())),
      abButton (std::make_unique<juce::ToggleButton> ("A/B")),
      bypassButton (std::make_unique<juce::ToggleButton> ("BYPASS")),
      meterM (std::make_unique<VBarMeter> ("M",  ColorTokens::dark(), false)),
      meterS (std::make_unique<VBarMeter> ("S",  ColorTokens::dark(), false)),
      meterI (std::make_unique<VBarMeter> ("I",  ColorTokens::dark(), true)),
      meterLra (std::make_unique<VBarMeter> ("LRA", ColorTokens::dark(), false)),
      peakBar (std::make_unique<PeakMeterBar> (ColorTokens::dark(), kDangerLineDb, kDangerLineDb)),
      correlationMeter (std::make_unique<CorrelationMeter> (ColorTokens::dark())),
      historyGraph (std::make_unique<HistoryGraph> (ColorTokens::dark())),
      inputGainAttachment (apvts, ParamIDs::inputGain, *inputKnob),
      aiIntensityAttachment (apvts, ParamIDs::aiIntensity, *intensityKnob),
      outTrimAttachment (apvts, ParamIDs::outTrim, *outputKnob),
      platformAttachment (apvts, ParamIDs::platformPreset, *platformCombo),
      smartMasterAttachment (apvts, ParamIDs::smartMaster, *smartMasterButton),
      abAttachment (apvts, ParamIDs::abListen, *abButton)
{
    // ---- scaled canvas: children live in base 800x500 coordinates (§7) ----
    panel = std::make_unique<juce::Component>();
    panel->setSize (kBaseWidth, kBaseHeight);
    addAndMakeVisible (panel.get());

    panel->addAndMakeVisible (titleLabel.get());
    panel->addAndMakeVisible (platformCombo.get());
    panel->addAndMakeVisible (smartMasterButton.get());
    panel->addAndMakeVisible (themeToggle.get());
    panel->addAndMakeVisible (aboutButton.get());
    panel->addAndMakeVisible (inputKnob.get());
    panel->addAndMakeVisible (intensityKnob.get());
    panel->addAndMakeVisible (outputKnob.get());
    panel->addAndMakeVisible (abButton.get());
    panel->addAndMakeVisible (bypassButton.get());
    panel->addAndMakeVisible (meterM.get());
    panel->addAndMakeVisible (meterS.get());
    panel->addAndMakeVisible (meterI.get());
    panel->addAndMakeVisible (meterLra.get());
    panel->addAndMakeVisible (peakBar.get());
    panel->addAndMakeVisible (correlationMeter.get());
    panel->addAndMakeVisible (historyGraph.get());

    setLookAndFeel (lookAndFeel.get());
    smartMasterButton->setLookAndFeel (lookAndFeel.get());
    abButton->setLookAndFeel (lookAndFeel.get());
    bypassButton->setLookAndFeel (lookAndFeel.get());
    themeToggle->setLookAndFeel (lookAndFeel.get());
    aboutButton->setLookAndFeel (lookAndFeel.get());

    setSize (kBaseWidth, kBaseHeight);
    setResizeLimits (kBaseWidth, kBaseHeight, kBaseWidth * 5, kBaseHeight * 5);

    // ---- layout (base coordinate space, §7) ----
    titleLabel->setBounds (16, 8, 210, 32);
    titleLabel->setText ("LOUDSHOT", juce::dontSendNotification);
    titleLabel->setFont (LoudshotFonts::ui (20.0f, true));
    titleLabel->setJustificationType (juce::Justification::centredLeft);

    themeToggle->setBounds (706, 12, 78, 26);
    themeToggle->onClick = [this]
    {
        auto* p = apvts.getParameter (ParamIDs::themeDark);
        if (p != nullptr)
            p->setValueNotifyingHost (themeToggle->getToggleState() ? 1.0f : 0.0f);
        updatePalette();
    };

    aboutButton->setBounds (664, 12, 36, 26);
    aboutButton->setButtonText ("i");
    aboutButton->setTooltip ("About \u2022 fonts license (OFL)");
    aboutButton->onClick = [this] { showAboutDialog(); };

    platformCombo->setBounds (240, 12, 150, 26);
    platformCombo->addItem ("TikTok/Reels", 1);   // §11 index 0
    platformCombo->addItem ("YouTube",      2);   // §11 index 1
    platformCombo->addItem ("Spotify",      3);   // §11 index 2
    platformCombo->addItem ("Apple",        4);   // §11 index 3
    platformCombo->setColour (juce::ComboBox::textColourId, ColorTokens::dark().text);
    platformCombo->setColour (juce::ComboBox::outlineColourId, ColorTokens::dark().panel);
    platformCombo->setColour (juce::PopupMenu::backgroundColourId, ColorTokens::dark().panel);
    platformCombo->setColour (juce::PopupMenu::textColourId, ColorTokens::dark().text);

    smartMasterButton->setBounds (410, 6, 190, 38);

    inputKnob->setBounds (508, 56, 84, 130);
    intensityKnob->setBounds (600, 56, 84, 130);
    outputKnob->setBounds (692, 56, 84, 130);

    abButton->setBounds (508, 210, 84, 30);
    abButton->setButtonText ("A/B");
    bypassButton->setBounds (600, 210, 84, 30);
    bypassButton->setToggleState (processorRef.isBypassed(), juce::dontSendNotification);
    bypassButton->onClick = [this]
    {
        processorRef.setBypassed (bypassButton->getToggleState());
    };

    meterM->setBounds (16, 56, 120, 92);
    meterS->setBounds (16, 156, 120, 92);
    meterI->setBounds (16, 256, 120, 92);
    meterLra->setBounds (16, 356, 120, 92);

    historyGraph->setBounds (152, 56, 330, 392);

    peakBar->setBounds (16, 452, 490, 36);
    correlationMeter->setBounds (522, 452, 262, 36);

    updatePalette();
    startTimerHz (60);
}

LoudshotAudioProcessorEditor::~LoudshotAudioProcessorEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void LoudshotAudioProcessorEditor::updatePalette()
{
    const bool dark = apvts.getRawParameterValue (ParamIDs::themeDark) != nullptr
                      && *apvts.getRawParameterValue (ParamIDs::themeDark) >= 0.5f;
    const auto& colors = dark ? ColorTokens::dark() : ColorTokens::light();

    lookAndFeel->setPalette (colors);
    inputKnob->setPalette (colors);
    intensityKnob->setPalette (colors);
    outputKnob->setPalette (colors);
    smartMasterButton->setPalette (colors);
    meterM->setPalette (colors);
    meterS->setPalette (colors);
    meterI->setPalette (colors);
    meterLra->setPalette (colors);
    peakBar->setPalette (colors);
    correlationMeter->setPalette (colors);
    historyGraph->setPalette (colors);

    titleLabel->setColour (juce::Label::textColourId, colors.text);
    platformCombo->setColour (juce::ComboBox::textColourId, colors.text);
    platformCombo->setColour (juce::PopupMenu::backgroundColourId, colors.panel);
    platformCombo->setColour (juce::PopupMenu::textColourId, colors.text);

    themeToggle->setButtonText (dark ? "DARK" : "LIGHT");
    themeToggle->setToggleState (dark, juce::dontSendNotification);

    repaint();
}

void LoudshotAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (lookAndFeel->getPalette().bg);
}

void LoudshotAudioProcessorEditor::resized()
{
    const float scale = juce::jmin ((float) getWidth() / (float) kBaseWidth,
                                    (float) getHeight() / (float) kBaseHeight);
    const int offX = juce::roundToInt (((float) getWidth()  - (float) kBaseWidth  * scale) * 0.5f);
    const int offY = juce::roundToInt (((float) getHeight() - (float) kBaseHeight * scale) * 0.5f);

    panel->setBounds (offX, offY, kBaseWidth, kBaseHeight);
    panel->setTransform (juce::AffineTransform::scale (scale));
}

void LoudshotAudioProcessorEditor::consumeFifo (MeterFrame& destination, bool& received)
{
    MeterFrame frame;
    received = false;
    while (processorRef.meterFifo.pop (frame))
    {
        destination = frame;
        received = true;
    }
}

void LoudshotAudioProcessorEditor::timerCallback()
{
    bool received = false;
    consumeFifo (latestFrame, received);
    if (received)
        hasFrames = true;

    const float dt = (float) getTimerInterval() / 1000.0f;

    // §6 display ballistics: loudness = instant rise / 1.5 s decay; TP = 0.75 s peak
    // hold + ~20 dB/s fall + fast alpha. No allocations here (plain POD state).
    if (hasFrames)
    {
        meterM->setValue  (ballLoudM.loudness (latestFrame.momentary, dt));
        meterS->setValue  (ballLoudS.loudness (latestFrame.shortTerm, dt));
        meterI->setValue  (ballLoudI.loudness (latestFrame.integrated, dt));
        meterI->setInTarget (latestFrame.integrated >= -14.5f && latestFrame.integrated <= -13.5f);
        meterLra->setValue (ballLoudLra.loudness (latestFrame.lra, dt));
        peakBar->setValueL (ballPeakL.peak (latestFrame.truePeakL, dt));
        peakBar->setValueR (ballPeakR.peak (latestFrame.truePeakR, dt));

        if (latestFrame.truePeakL >= kDangerLineDb || latestFrame.truePeakR >= kDangerLineDb)
            clipSticky = true;

        peakBar->setClip (clipSticky || (latestFrame.flags & MeterFlagBits::clip) != 0u);
    }

    correlationMeter->setValue (latestFrame.correlation);

    // §0.9-B3: SMART MASTER button has exactly three states, driven by the DSP's own
    // target lock flag so "ARMED\u2026"/"ON TARGET" can never drift from the audio truth.
    const bool engaged = apvts.getRawParameterValue (ParamIDs::smartMaster) != nullptr
                          && *apvts.getRawParameterValue (ParamIDs::smartMaster) >= 0.5f;
    smartMasterButton->setToggleState (engaged, juce::dontSendNotification);
    smartMasterButton->setState (engaged, (latestFrame.flags & MeterFlagBits::inTarget) != 0u);

    ++fifoTicks;
    if (fifoTicks >= 6)   // 60 Hz -> 10 Hz (§0.7)
    {
        fifoTicks = 0;
        historyGraph->addSample (latestFrame.shortTerm, latestFrame.grLimDb);
    }

    repaint();
}