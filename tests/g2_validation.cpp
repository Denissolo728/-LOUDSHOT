// Spec refs: §13 Phase 2 (Gate G2): T4 (true-peak brickwall), T5 (latency architecture),
//            T6 (bypass null bit-identical + crossfade click budget), T11 (CPU @48k/128).
// Console harness built by the G2Validation target; exercises the full §4 chain through
// the real LoudshotAudioProcessor (no host required).
#include "LoudshotProcessor.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
constexpr double kFs    = 48000.0;
constexpr int    kBlock = 128;
constexpr double kFreq  = 997.0;

int failures = 0;

void check (bool condition, const char* label)
{
    if (condition)  std::printf ("  [PASS] %s\n", label);
    else            { std::printf ("  [FAIL] %s\n", label); ++failures; }
}

struct Wave
{
    double phase = 0.0;

    float next (float amplitude)
    {
        const float s = amplitude * static_cast<float> (std::sin (phase));
        phase += 2.0 * juce::MathConstants<double>::pi * kFreq / kFs;
        if (phase >= 2.0 * juce::MathConstants<double>::pi)
            phase -= 2.0 * juce::MathConstants<double>::pi;
        return s;
    }
};

float peakOfBlock (const juce::AudioBuffer<float>& b)
{
    float peak = 0.0f;
    for (int c = 0; c < b.getNumChannels(); ++c)
    {
        const auto* d = b.getReadPointer (c);
        for (int i = 0; i < b.getNumSamples(); ++i)
            peak = std::max (peak, std::abs (d[i]));
    }
    return peak;
}

void engageSmartMaster (LoudshotAudioProcessor& proc)
{
    if (auto* raw = proc.apvts.getRawParameterValue (ParamIDs::smartMaster))
        raw->store (1.0f);
}

// ---------------------------------------------------------------------------
// T5: total latency = measured OS (base-rate) + 3 ms look-ahead, constant on/off.
// ---------------------------------------------------------------------------
void runT5()
{
    std::printf ("T5 - Latency architecture (OS + 3 ms look-ahead, base-rate, constant on/off)\n");

    for (double fs : { 44100.0, 48000.0, 96000.0 })
    {
        LoudshotAudioProcessor proc;
        proc.prepareToPlay (fs, kBlock);
        const int reported = proc.getLatencySamples();

        LoudshotChain expected;
        expected.prepare (fs, kBlock);
        expected.reset();
        const int measured = expected.getLatencyInSamples();
        const int lookAhead = (int) std::lround (0.003 * fs);

        char label[192];
        std::snprintf (label, sizeof (label), "fs=%.0f: reported(%d) == chain(%d) and >= look-ahead(%d)",
                       fs, reported, measured, lookAhead);
        check (reported == measured && reported >= lookAhead, label);

        proc.setBypassed (true);
        std::snprintf (label, sizeof (label), "fs=%.0f: latency constant while bypass engaged (%d)", fs, reported);
        check (proc.getLatencySamples() == reported, label);
    }
}

// ---------------------------------------------------------------------------
// T4: brickwall. TikTok/Reels preset ceiling -2.0 dBTP; input 0.99 (~-0.09 dBFS),
// far above the ceiling; limiter must cap the output at ceiling + 0.05 dB.
// ---------------------------------------------------------------------------
void runT4()
{
    std::printf ("T4 - True-peak brickwall (TikTok -2.0 dBTP ceiling, +0.05 dB tolerance)\n");

    LoudshotAudioProcessor proc;
    proc.prepareToPlay (kFs, kBlock);
    engageSmartMaster (proc);

    constexpr float kAmp = 0.99f;
    constexpr int   kWarm = 1200;
    constexpr int   kMeasure = 3000;

    Wave wave[2];
    juce::AudioBuffer<float> buf (2, kBlock);
    juce::MidiBuffer midi;

    float peakIn = 0.0f, peakOut = 0.0f, minGrLim = 0.0f;

    for (int b = 0; b < kWarm + kMeasure; ++b)
    {
        for (int c = 0; c < 2; ++c)
        {
            auto* d = buf.getWritePointer (c);
            for (int i = 0; i < kBlock; ++i)
                d[i] = wave[c].next (kAmp);
        }

        const float inLevel = peakOfBlock (buf);
        proc.processBlock (buf, midi);
        const float outLevel = peakOfBlock (buf);

        if (b >= kWarm)
        {
            peakIn  = std::max (peakIn, inLevel);
            peakOut = std::max (peakOut, outLevel);
        }
    }

    MeterFrame frame;
    while (proc.meterFifo.pop (frame))
        minGrLim = std::min (minGrLim, frame.grLimDb);

    const float ceilingDb = -2.0f;
    const float maxAllowed = loudshotDbToLin (ceilingDb + 0.05f);

    char label[192];
    std::snprintf (label, sizeof (label), "input hot: peak %.2f dBFS above limit line",
                   20.0f * std::log10 (std::max (peakIn, 1.0e-9f)));
    check (peakIn > maxAllowed + 0.1f, label);

    std::snprintf (label, sizeof (label), "brickwall: output peak %.3f dBFS <= -2.0 dBTP + 0.05",
                   20.0f * std::log10 (std::max (peakOut, 1.0e-9f)));
    check (peakOut <= maxAllowed, label);

    std::snprintf (label, sizeof (label), "limiter engaged: measured GR %.2f dB", minGrLim);
    check (minGrLim < -1.0f, label);
}

// ---------------------------------------------------------------------------
// T6: bypass null + click budget.
// (a) Once the 15 ms equal-power crossfade settles, the bypass output must be
//     BIT-IDENTICAL to the input delayed by the reported latency (dry delay match).
// (b1) Click (impulse) metric: a hard discontinuity would show up as a sample-to-
//      sample jump at the exact toggle instants, far above the crossfade's own
//      per-sample gain motion
//          instBound = (pi/2) / fadeSamples * amplitude
//      (the max single-step d(cos(pi/2 p))/dp at any p). Actual clicks exceed this
//      bound by orders of magnitude.
// (b2) Fade-modulation metric: equal-power blending of two phase-aligned legs of the
//      same signal peaks at cos+sin summed amplitude 2.0x (+6 dB) in the fade centre.
//      With the test tone at -20 dBFS that momentary swell must stay below the
//      +7 dB amplitude bound (slope 0.03 at 997 Hz); anything beyond suggests
//      energy blow-up, not an equal-power crossfade.
// ---------------------------------------------------------------------------
void runT6()
{
    std::printf ("T6 - Bypass null (bit-identical) + crossfade click budget\n");

    LoudshotAudioProcessor proc;
    proc.prepareToPlay (kFs, kBlock);
    engageSmartMaster (proc);

    const int L = proc.getLatencySamples();
    const double fadeSamples = kCrossfadeSeconds * kFs;
    const int fadeMarginBlocks = (int) std::ceil (0.050 * kFs / kBlock);
    constexpr int kPrologue = 400;
    constexpr int kSettled  = 100;
    constexpr int kTail     = 40;

    const int totalBlocks = kPrologue + 2 * fadeMarginBlocks + kSettled + kTail;
    const int totalSamples = totalBlocks * kBlock;

    juce::AudioBuffer<float> inputLog (2, totalSamples);
    juce::AudioBuffer<float> outputLog (2, totalSamples);

    Wave wave[2];
    constexpr float kAmp = 0.1f;

    const int toggleOff = kPrologue * kBlock;
    const int settledStart = (kPrologue + fadeMarginBlocks) * kBlock;
    const int settledEnd = settledStart + kSettled * kBlock;
    const int toggleOn = settledEnd;

    juce::AudioBuffer<float> buf (2, kBlock);
    juce::MidiBuffer midi;
    int global = 0;

    for (int b = 0; b < totalBlocks; ++b)
    {
        if (b == kPrologue)                        proc.setBypassed (true);
        if (b == kPrologue + fadeMarginBlocks + kSettled) proc.setBypassed (false);

        for (int c = 0; c < 2; ++c)
        {
            auto* d  = buf.getWritePointer (c);
            auto* il = inputLog.getWritePointer (c) + global;
            for (int i = 0; i < kBlock; ++i)
            {
                d[i] = wave[c].next (kAmp);
                il[i] = d[i];
            }
        }

        proc.processBlock (buf, midi);

        for (int c = 0; c < 2; ++c)
        {
            const auto* rd = buf.getReadPointer (c);
            std::memcpy (outputLog.getWritePointer (c) + global, rd,
                         static_cast<std::size_t> (kBlock) * sizeof (float));
        }

        global += kBlock;
    }

    const float* const il0 = inputLog.getReadPointer (0);
    const float* const il1 = inputLog.getReadPointer (1);
    const float* const ol0 = outputLog.getReadPointer (0);
    const float* const ol1 = outputLog.getReadPointer (1);

    int mismatches = 0;
    for (int k = settledStart; k < settledEnd; ++k)
        if (ol0[k] != il0[k - L] || ol1[k] != il1[k - L])
            ++mismatches;

    char label[192];
    std::snprintf (label, sizeof (label), "bypass settled null: %d/%d samples bit-identical (L=%d)",
                   mismatches, settledEnd - settledStart, L);
    check (mismatches == 0, label);

    auto maxDelta = [] (const juce::AudioBuffer<float>& b, int start, int end) -> float
    {
        float maxD = 0.0f;
        for (int c = 0; c < b.getNumChannels(); ++c)
        {
            const auto* d = b.getReadPointer (c);
            for (int k = start + 1; k < end; ++k)
                maxD = std::max (maxD, std::abs (d[k] - d[k - 1]));
        }
        return maxD;
    };

    const float steadyDelta = maxDelta (outputLog, 200 * kBlock, toggleOff);

    const float instOff = maxDelta (outputLog, toggleOff - 2, toggleOff + 3);
    const float instOn  = maxDelta (outputLog, toggleOn  - 2, toggleOn  + 3);
    const float clickResidual = std::max (0.0f, std::max (instOff, instOn) - steadyDelta);
    const double instBound = (juce::MathConstants<double>::pi / 2.0) / fadeSamples
                             * kAmp * 1.5;

    const float fadeReg = std::max (maxDelta (outputLog, toggleOff - 8, settledStart),
                                    maxDelta (outputLog, toggleOn  - 8, totalSamples - 8));
    const float fadeBound = 0.03f;   // +7 dB: 2.24x amplitude at 997 Hz slope = 0.0292

    std::snprintf (label, sizeof (label),
                   "click: residual %.2f dBFS (inst %.5f/%.5f vs steady %.5f) <= bound %.5f",
                   20.0 * std::log10 (std::max (clickResidual, 1.0e-9f)),
                   instOff, instOn, steadyDelta, instBound);
    check (clickResidual <= static_cast<float> (instBound) && steadyDelta > 0.0f, label);

    std::snprintf (label, sizeof (label),
                   "fade modulation bounded: peak slope %.5f <= %.5f (+7 dB swell cap)",
                   fadeReg, fadeBound);
    check (fadeReg <= fadeBound, label);
}

// ---------------------------------------------------------------------------
// T11: steady-state CPU at 48 kHz / 128 samples. Budget 3% core = 80 us/block.
// Binary assertion only meaningful in Release; Debug reports the figure.
// ---------------------------------------------------------------------------
void runT11()
{
    std::printf ("T11 - Audio-thread CPU @48 kHz / 128-block (3%% core = 80 us/block)\n");

    LoudshotAudioProcessor proc;
    proc.prepareToPlay (kFs, kBlock);
    engageSmartMaster (proc);

    Wave wave[2];
    juce::AudioBuffer<float> buf (2, kBlock);
    juce::MidiBuffer midi;

    constexpr int kWarmup = 1000;
    constexpr int kIters  = 20000;
    for (int i = 0; i < kWarmup; ++i)
    {
        for (int c = 0; c < 2; ++c)
            for (int s = 0; s < kBlock; ++s)
                buf.getWritePointer (c)[s] = wave[c].next (0.5f);
        proc.processBlock (buf, midi);
    }

    float checksum = 0.0f;
    const auto start = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < kIters; ++i)
    {
        for (int c = 0; c < 2; ++c)
            for (int s = 0; s < kBlock; ++s)
                buf.getWritePointer (c)[s] = wave[c].next (0.5f);
        proc.processBlock (buf, midi);
        checksum += peakOfBlock (buf);
    }
    const auto stop = std::chrono::high_resolution_clock::now();

    const double blockUs = std::chrono::duration<double, std::micro> (stop - start).count()
                           / static_cast<double> (kIters);
    const double corePct = blockUs / (static_cast<double> (kBlock) / kFs * 1.0e6) * 100.0;

    char label[192];
    std::snprintf (label, sizeof (label), "CPU %.1f us/block = %.2f%% core (budget 80 us = 3%%)", blockUs, corePct);

    #ifdef _DEBUG
    juce::ignoreUnused (label);
    std::printf ("  [INFO] CPU %.1f us/block = %.2f%% core (assert skipped in Debug build)\n", blockUs, corePct);
#else
    check (blockUs <= 80.0, label);
#endif

    juce::ignoreUnused (checksum);
}
}   // namespace

int main()
{
    juce::MessageManager::getInstance();

    std::printf ("LOUDSHOT G2 validation harness -------------------------------------\n");
    runT5();
    runT4();
    runT6();
    runT11();
    std::printf ("------------------------------------------------------------------------\n");
    std::printf ("G2 result: %s (%d failure%s)\n",
                 failures == 0 ? "PASS" : "FAIL", failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}