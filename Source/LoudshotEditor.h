// Spec refs: §0.2 (visual language), §2 (threads), §5 (metering), §6 (ballistics staging),
//            §7 (UI 800x500, zones, color tokens), §8.1 (FIFO consumer 60 Hz), §10 (A/B/BYPASS),
//            §13 Phase 1 (themeDark UI shell) / Phase 4 (full GUI)
#pragma once

#include <JuceHeader.h>

#include "LoudshotAudioFifo.h"

#include <cmath>

class LoudshotAudioProcessor;

/** §7 exact color tokens plus a documented light-mode derivation (P4).
    Light variant = linear blend toward #FFFFFF for surfaces and inverse blend toward
    #0B0E14 for text, keeping the §7 accents (mint/accent/danger) intact. */
struct ColorTokens
{
    explicit ColorTokens (bool dark);
    explicit ColorTokens (const juce::Colour& bg_, const juce::Colour& panel_, const juce::Colour& text_)
        : bg (bg_), panel (panel_), text (text_)
    {
    }

    static juce::Colour hybrid (juce::Colour a, juce::Colour b, float t)
    {
        const auto r = (uint8_t) juce::roundToInt (a.getRed()   * (1.0f - t) + b.getRed()   * t);
        const auto g = (uint8_t) juce::roundToInt (a.getGreen() * (1.0f - t) + b.getGreen() * t);
        const auto bl = (uint8_t) juce::roundToInt (a.getBlue()  * (1.0f - t) + b.getBlue()  * t);
        return juce::Colour (r, g, bl);
    }

    static juce::Colour withAlpha (juce::Colour c, float a) { return c.withAlpha (a); }

    juce::Colour bg;                                       // §7 #0B0E14
    juce::Colour panel;                                    // §7 #12161F
    juce::Colour text;                                     // §7 #E6EAF2
    juce::Colour mint    { 0xFF00F29B };                   // §7 #00F29B "mint" (in-target)
    juce::Colour accent  { 0xFF00E5FF };                   // §7 #00E5FF (bracket glow)
    juce::Colour danger  { 0xFFFF3B30 };                   // §7 #FF3B30 (TP line + clip flag)

    static const ColorTokens& dark()   { static const ColorTokens d (true);  return d; }
    static const ColorTokens& light()  { static const ColorTokens d (false); return d; }
};

class AppLookAndFeel final : public juce::LookAndFeel_V4
{
public:
    explicit AppLookAndFeel (const ColorTokens& palette_) : palette (palette_) {}

    void setPalette (const ColorTokens& p) noexcept { palette = p; }
    const ColorTokens& getPalette() const noexcept  { return palette; }

    ColorTokens palette;

    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool shouldDrawButtonAsHighlighted,
                           bool shouldDrawButtonAsDown) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override;
    juce::Font getTextButtonFont (juce::TextButton&, int buttonHeight) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    void drawComboBox (juce::Graphics&, int, int, bool, int, int, int, int, juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;
};

class Knob final : public juce::Slider
{
public:
    Knob (const juce::String& nameText, const ColorTokens& palette_);

    void setPalette (const ColorTokens& p) noexcept { palette = p; }

    void paint (juce::Graphics& g) override;

private:
    ColorTokens palette;
    juce::String title;
};

/** §6 GUI display ballistics (message thread, allocation-free).
    Loudness bars: instant rise, exponential 1.5 s decay (asymmetric, no "stuck meter").
    Peak/TP: 0.75 s peak-hold then ~20 dB/s (+fast alpha) fall. dt = real frame delta. */
class MeterBallistics
{
public:
    void reset() noexcept { loud = -60.0f; peakHoldLin = peakDisplayLin = 0.0f; holdFrames = 0; }

    float loudness (float raw, float dt) noexcept
    {
        if (dt <= 0.0f)            return loud;
        if (raw > loud)            loud = raw;                                   // §6 instant rise
        else                       loud += (raw - loud) * (1.0f - std::exp (-dt / kLoudTau));
        return loud;
    }

    float peak (float rawDb, float dt) noexcept
    {
        if (dt <= 0.0f)            return toDb (peakDisplayLin);
        const float rawLin = std::pow (10.0f, rawDb * 0.05f);

        if (rawLin > peakHoldLin)        { peakHoldLin = rawLin; holdFrames = (int) (kHoldSeconds / dt); }
        else if (holdFrames > 0)         { --holdFrames; }
        else                               peakHoldLin *= std::exp (-dt / kPeakFallTau);   // ~20 dB/s fall

        peakDisplayLin += (peakHoldLin - peakDisplayLin) * (1.0f - std::exp (-dt / kPeakFastTau));
        return toDb (peakDisplayLin);
    }

private:
    float loud = -60.0f;
    float peakHoldLin = 0.0f;
    float peakDisplayLin = 0.0f;
    int holdFrames = 0;
    static constexpr float kLoudTau    = 1.5f;    // §6 loudness decay time constant
    static constexpr float kHoldSeconds = 0.75f;  // §6 peak hold
    static constexpr float kPeakFallTau = 0.35f;  // §6 exp(-dt/0.35s) ~ 20 dB/s (linear domain)
    static constexpr float kPeakFastTau = 0.35f;  // §6 fast display smoothing

    static float toDb (float lin) noexcept
    {
        return 20.0f * std::log10 (std::max (lin, 1.0e-6f));
    }
};

/** §0.9-B3 SMART MASTER button: exactly three states.
    "" -> SMART MASTER (off, outline) / on+converging -> ARMED… / Integrated in
    -14.5..-13.5 -> ON TARGET (filled #00F29B). No other states, no invented copy. */
class SmartMasterButton final : public juce::ToggleButton
{
public:
    explicit SmartMasterButton (const ColorTokens& palette_)
        : palette (palette_)
    {
        setButtonText ("SMART MASTER");
    }

    void setPalette (const ColorTokens& p) noexcept  { palette = p; repaint(); }
    void setState (bool engagedState, bool onTargetState) noexcept
    {
        if (engagedState != engaged || onTargetState != onTarget)
        {
            engaged  = engagedState;
            onTarget = onTargetState;
            setButtonText (juce::String::fromUTF8 (engaged ? (onTarget ? "ON TARGET" : "ARMED\xE2\x80\xA6") : "SMART MASTER"));
            repaint();
        }
    }

    void paint (juce::Graphics& g) override;

private:
    ColorTokens palette;
    bool engaged  = false;
    bool onTarget = false;
};

class VBarMeter final : public juce::Component
{
public:
    VBarMeter (const juce::String& nameText, const ColorTokens& palette_, bool hasTargetBracket);

    void setPalette (const ColorTokens& p) noexcept { palette = p; }
    void setValue (float dB) noexcept            { value = dB; }
    void setInTarget (bool in) noexcept          { inTarget = in; }
    float getValue() const noexcept              { return value; }

    void paint (juce::Graphics& g) override;

private:
    ColorTokens palette;
    juce::String name;
    bool hasBracket = false;
    bool inTarget = false;
    float value = -60.0f;
    float dBToY (float dB) const noexcept;   // -60..+3 dB domain mapped to the bar height
};

class PeakMeterBar final : public juce::Component
{
public:
    PeakMeterBar (const ColorTokens& palette_, float ceilingDb, float dangerDb);

    void setPalette (const ColorTokens& p) noexcept { palette = p; }
    void setValueL (float db) noexcept { valueL = db; }
    void setValueR (float db) noexcept { valueR = db; }
    void setClip (bool clipped) noexcept { clipSticky = clipped; }
    bool getClip() const noexcept { return clipSticky; }

    void mouseDown (const juce::MouseEvent&) override;   // click clears the sticky clip flag (§7)

    void paint (juce::Graphics& g) override;

private:
    ColorTokens palette;
    float ceilingDb = 0.0f;   // §0.7 / §7 danger line position
    float valueL = -60.0f, valueR = -60.0f;
    bool clipSticky = false;
};

class CorrelationMeter final : public juce::Component
{
public:
    CorrelationMeter (const ColorTokens& palette_);

    void setPalette (const ColorTokens& p) noexcept { palette = p; }
    void setValue (float v) noexcept { correlation = v; }

    void paint (juce::Graphics& g) override;

private:
    ColorTokens palette;
    float correlation = 1.0f;
};

class HistoryGraph final : public juce::Component
{
public:
    static constexpr int kHistorySeconds = 20;   // §0.7
    static constexpr int kHistoryHz       = 10;  // §0.7
    static constexpr int kHistorySlots    = kHistorySeconds * kHistoryHz;  // 200

    explicit HistoryGraph (const ColorTokens& palette_);

    void setPalette (const ColorTokens& p) noexcept { palette = p; }
    void addSample (float shortTermLufs, float limiterGrDb) noexcept;   // called at 10 Hz (§0.7)
    void paint (juce::Graphics& g) override;

private:
    ColorTokens palette;
    std::array<float, kHistorySlots> shortTerm {};
    std::array<float, kHistorySlots> gr {};
    int writeIndex = 0;
    int sampleCount = 0;
};

class LoudshotAudioProcessorEditor final : public juce::AudioProcessorEditor,
                                           private juce::Timer
{
public:
    explicit LoudshotAudioProcessorEditor (LoudshotAudioProcessor&);
    ~LoudshotAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void consumeFifo (MeterFrame& destination, bool& received);
    void showAboutDialog();
    void updatePalette();

    LoudshotAudioProcessor& processorRef;
    juce::AudioProcessorValueTreeState& apvts;

    static constexpr int kBaseWidth  = 800;   // §7
    static constexpr int kBaseHeight = 500;   // §7

    std::unique_ptr<juce::Component> panel;
    std::unique_ptr<AppLookAndFeel> lookAndFeel;

    std::unique_ptr<juce::Label> titleLabel;
    std::unique_ptr<juce::ComboBox> platformCombo;
    std::unique_ptr<SmartMasterButton> smartMasterButton;
    std::unique_ptr<juce::ToggleButton> themeToggle;
    std::unique_ptr<juce::TextButton> aboutButton;

    std::unique_ptr<Knob> inputKnob;
    std::unique_ptr<Knob> intensityKnob;
    std::unique_ptr<Knob> outputKnob;
    std::unique_ptr<juce::ToggleButton> abButton;
    std::unique_ptr<juce::ToggleButton> bypassButton;

    std::unique_ptr<VBarMeter> meterM, meterS, meterI, meterLra;
    std::unique_ptr<PeakMeterBar> peakBar;
    std::unique_ptr<CorrelationMeter> correlationMeter;
    std::unique_ptr<HistoryGraph> historyGraph;

    juce::AudioProcessorValueTreeState::SliderAttachment  inputGainAttachment;
    juce::AudioProcessorValueTreeState::SliderAttachment  aiIntensityAttachment;
    juce::AudioProcessorValueTreeState::SliderAttachment  outTrimAttachment;
    juce::AudioProcessorValueTreeState::ComboBoxAttachment platformAttachment;
    juce::AudioProcessorValueTreeState::ButtonAttachment smartMasterAttachment;
    juce::AudioProcessorValueTreeState::ButtonAttachment abAttachment;

    MeterFrame latestFrame {};
    bool clipSticky = false;
    bool hasFrames = false;      // no FIFO frame yet -> meters stay at the "--" floor
    int fifoTicks = 0;

    // §6 display ballistics (allocation-free POD state, one per displayed meter).
    MeterBallistics ballLoudM, ballLoudS, ballLoudI, ballLoudLra;
    MeterBallistics ballPeakL, ballPeakR;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LoudshotAudioProcessorEditor)
};
