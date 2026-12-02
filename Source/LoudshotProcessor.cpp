// Spec refs: §0.6 (Real-Time contract), §0.9-B2 (LOUDSHOT branding), §2 (chain topology),
//            §3.1 (LIVE/ANALYZE staging), §4.1-§4.8 (DSP chain), §4.7 (latency), §8.1 (FIFO),
//            §9 (immutable parameter IDs), §10 (bypass/A-B), §11 (platform presets),
//            §13 Phase 1 (Gate G1) / Phase 2 (Gate G2)
#include "LoudshotProcessor.h"
#include "LoudshotEditor.h"

#include <cmath>

namespace
{
// §11 platform presets: 0 TikTok/Reels, 1 YouTube, 2 Spotify, 3 Apple
constexpr std::array<const char*, 4> kPlatformPresetNames = { "TikTok/Reels", "YouTube", "Spotify", "Apple" };

using Param       = juce::AudioProcessorValueTreeState::Parameter;
using Attributes  = juce::AudioProcessorValueTreeStateParameterAttributes;

juce::String presetNameForIndex (float v)
{
    const auto idx = juce::jlimit (0, static_cast<int> (kPlatformPresetNames.size()) - 1, (int) std::lround (v));
    return juce::String (kPlatformPresetNames[static_cast<std::size_t> (idx)]);
}

float presetIndexForName (const juce::String& text)
{
    for (std::size_t i = 0; i < kPlatformPresetNames.size(); ++i)
        if (text.trim() == juce::String (kPlatformPresetNames[i]))
            return static_cast<float> (i);

    return 0.0f;
}

// Load platform profiles from docs/platform_profiles.json.
// Returns a vector of {index, target_lufs, ceiling_dbtp} tuples.
// Falls back to the classic hard-coded values when the file cannot be read.
static std::vector<std::tuple<int, float, float>> loadPlatformProfiles () noexcept
{
    juce::File jfile (juce::File::getCurrentWorkingDirectory().getChildFile ("docs/platform_profiles.json"));
    if (! jfile.existsAsFile()) {
        return {
            {0, -14.0f, -2.0f}, // TikTok/Reels
            {1, -14.0f, -1.0f}, // YouTube
            {2, -14.0f, -2.0f}, // Spotify
            {3, -16.0f, -1.0f}  // Apple
        };
    }

    juce::FileInputStream jis (jfile);
    if (jis.failedToOpen()) {
        return {
            {0, -14.0f, -2.0f},
            {1, -14.0f, -1.0f},
            {2, -14.0f, -2.0f},
            {3, -16.0f, -1.0f}
        };
    }

    juce::String content = jis.readEntireStreamAsString();
    if (content.isEmpty()) {
        return {
            {0, -14.0f, -2.0f},
            {1, -14.0f, -1.0f},
            {2, -14.0f, -2.0f},
            {3, -16.0f, -1.0f}
        };
    }

    // Extract target_lufs values (4 of them, in order of appearance)
    std::vector<float> targetLufsValues;
    {
        int count = 0;
        int pos = 0;
        juce::String key = "\"target_lufs\":";
        while (count < 4) {
            int idx = content.indexOf (pos, key);
            if (idx < 0) break;
            pos = idx + key.length();
            while (pos < (int)content.length() && (content[pos] == ' ' || content[pos] == '\t' || content[pos] == '\n'))
                ++pos;
            int numStart = pos;
            while (pos < (int)content.length() && content[pos] != ',' && content[pos] != '}' && content[pos] != ']')
                ++pos;
            if (pos > numStart) {
                juce::String v = content.substring (numStart, pos);
                targetLufsValues.push_back (v.getFloatValue());
                ++count;
            }
        }
    }

    // Extract true_peak_ceiling_dbtp values (4 of them, in order of appearance)
    std::vector<float> ceilingDbValues;
    {
        int count = 0;
        int pos = 0;
        juce::String key = "\"true_peak_ceiling_dbtp\":";
        while (count < 4) {
            int idx = content.indexOf (pos, key);
            if (idx < 0) break;
            pos = idx + key.length();
            while (pos < (int)content.length() && (content[pos] == ' ' || content[pos] == '\t' || content[pos] == '\n'))
                ++pos;
            int numStart = pos;
            while (pos < (int)content.length() && content[pos] != ',' && content[pos] != '}' && content[pos] != ']')
                ++pos;
            if (pos > numStart) {
                juce::String v = content.substring (numStart, pos);
                ceilingDbValues.push_back (v.getFloatValue());
                ++count;
            }
        }
    }

    // Build the profiles vector
    std::vector<std::tuple<int, float, float>> profiles;
    for (int i = 0; i < 4 && i < (int)targetLufsValues.size() && i < (int)ceilingDbValues.size(); ++i) {
        profiles.push_back ({i, targetLufsValues[i], ceilingDbValues[i]});
    }

    // Fill remaining with defaults
    while ((int)profiles.size() < 4) {
        int i = (int)profiles.size();
        profiles.push_back ({
            i,
            (i == 0) ? -14.0f : (profiles.empty() ? -14.0f : std::get<1>(profiles.back())),
            (i == 0) ? -2.0f : (profiles.empty() ? -2.0f : std::get<2>(profiles.back()))
        });
    }

    return profiles;
}

/** §11 per-preset true-peak ceiling, loaded from platform_profiles.json
    (fallback to hard-coded defaults when the JSON is unavailable). */
float ceilingDbForPreset (int index) noexcept
{
    static const auto profiles = loadPlatformProfiles();
    if (index >= 0 && index < (int)profiles.size())
        return std::get<2>(profiles[index]);  // ceiling_dbtp
    return -2.0f;  // fallback: TikTok/Reels default
}

/** §11 per-preset integrated-loudness target, loaded from platform_profiles.json
    (fallback to hard-coded defaults when the JSON is unavailable). */
float targetLufsForPreset (int index) noexcept
{
    static const auto profiles = loadPlatformProfiles();
    if (index >= 0 && index < (int)profiles.size())
        return std::get<1>(profiles[index]);  // target_lufs
    return -14.0f;  // fallback: TikTok/Reels, YouTube, Spotify default
}

float targetCeilingForPreset (int index) noexcept
{
    static const auto profiles = loadPlatformProfiles();
    if (index >= 0 && index < (int)profiles.size())
        return std::get<2>(profiles[index]);  // true_peak_ceiling_dbtp
    return -2.0f;  // fallback: TikTok/Reels default
}
}

LoudshotAudioProcessor::LoudshotAudioProcessor()
    : AudioProcessor (BusesProperties().withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "LoudshotParams", createParameterLayout())
{
    for (auto& channelBuffer : dryDelay)
        channelBuffer.assign (static_cast<std::size_t> (kMaxLookAheadSamples), 0.0f);
}

LoudshotAudioProcessor::~LoudshotAudioProcessor()
{
}

juce::AudioProcessorValueTreeState::ParameterLayout LoudshotAudioProcessor::createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    // §9 #1 inputGain: float -24..+24 dB, linear, default 0
    layout.add (std::make_unique<Param> (juce::ParameterID { ParamIDs::inputGain, 1 },
                                         "Input Gain",
                                         juce::NormalisableRange<float> (-24.0f, 24.0f),
                                         0.0f,
                                         Attributes().withLabel ("dB")));

    // §9 #2 aiIntensity: float 0..100 %, linear, default 75
    layout.add (std::make_unique<Param> (juce::ParameterID { ParamIDs::aiIntensity, 1 },
                                         "AI Intensity",
                                         juce::NormalisableRange<float> (0.0f, 100.0f),
                                         75.0f,
                                         Attributes().withLabel ("%")));

    // §9 #3 smartMaster: bool, default off
    layout.add (std::make_unique<Param> (juce::ParameterID { ParamIDs::smartMaster, 1 },
                                         "Smart Master",
                                         juce::NormalisableRange<float> (0.0f, 1.0f, 1.0f),
                                         0.0f,
                                         Attributes().withBoolean (true)));

    // §9 #4 platformPreset: choice 0..3, default 0 (§11 names)
    layout.add (std::make_unique<Param> (juce::ParameterID { ParamIDs::platformPreset, 1 },
                                         "Platform Preset",
                                         juce::NormalisableRange<float> (0.0f,
                                                                         static_cast<float> (kPlatformPresetNames.size()) - 1.0f,
                                                                         1.0f),
                                         0.0f,
                                         Attributes().withDiscrete (true)
                                                     .withStringFromValueFunction ([] (float v, int) { return presetNameForIndex (v); })
                                                     .withValueFromStringFunction (presetIndexForName)));

    // §9 #5 abListen: bool, default off
    layout.add (std::make_unique<Param> (juce::ParameterID { ParamIDs::abListen, 1 },
                                         "A/B Listen",
                                         juce::NormalisableRange<float> (0.0f, 1.0f, 1.0f),
                                         0.0f,
                                         Attributes().withBoolean (true)));

    // §9 #6 outTrim: float -12..+12 dB, linear, default 0
    layout.add (std::make_unique<Param> (juce::ParameterID { ParamIDs::outTrim, 1 },
                                         "Output Trim",
                                         juce::NormalisableRange<float> (-12.0f, 12.0f),
                                         0.0f,
                                         Attributes().withLabel ("dB")));

    // §9 #7 themeDark: bool, default on, UI-only (not host-automatable)
    layout.add (std::make_unique<Param> (juce::ParameterID { ParamIDs::themeDark, 1 },
                                         "Dark Theme",
                                         juce::NormalisableRange<float> (0.0f, 1.0f, 1.0f),
                                         1.0f,
                                         Attributes().withAutomatable (false).withBoolean (true)));

    return layout;
}

const juce::String LoudshotAudioProcessor::getName() const
{
    return JucePlugin_Name;
}

bool LoudshotAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::mono()
        && layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;

    if (layouts.getMainOutputChannelSet() != layouts.getMainInputChannelSet())
        return false;

    return true;
}

void LoudshotAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;

    processedScratch.setSize (kMaxChannels, juce::jmax (1, samplesPerBlock));
    processedScratch.clear();

    // §4 chain: prepare stages and the polyphase IIR oversamplers; must precede updateLatency,
    // which reads the measured OS + look-ahead latency (§4.7 literal).
    chain.prepare (sampleRate, samplesPerBlock);
    chain.reset();

    // §5 / §3 Phase 3: metering (EBU R128) and the AI engine ride the same block cadence.
    const int meterChannels = juce::jmax (1, getTotalNumInputChannels());
    meter.prepare (sampleRate, meterChannels);
    ai.prepare (sampleRate, samplesPerBlock);

    // §10 (P4): A/B comparison meters (dry vs processed path).
    meterDry.prepare (sampleRate, 2);
    meterProc.prepare (sampleRate, 2);
    abMatchDb = 0.0f;
    abDeltaDb = 0.0f;

    updateLatency();

    // §10: begin with the crossfade fully settled in the current state.
    processPathActive   = ! isBypassed();
    crossfadePosition   = processPathActive ? 1.0f : 0.0f;
    crossfadeRunning    = false;
    fadeTarget          = crossfadePosition;
    crossfadeAdvance    = 0.0f;

    for (auto& writeIdx : dryDelayWrite)
        writeIdx = 0;

    for (auto& d : dryDelay)
        std::fill (d.begin(), d.end(), 0.0f);

    blockCounter = 0;
}

void LoudshotAudioProcessor::releaseResources()
{
}

void LoudshotAudioProcessor::updateLatency() noexcept
{
    // §4.7 literal: totalLatency = oversampler latency + look-ahead (both base-rate samples).
    // The dry/bypass path routes through a matching delay so latency is constant on/off.
    const int totalLatency = chain.getLatencyInSamples();

    dryDelayLength   = juce::jmin (totalLatency, kMaxLookAheadSamples);

    setLatencySamples (totalLatency);
    currentLatencySamples = totalLatency;
}

void LoudshotAudioProcessor::setBypassed (bool shouldBypass) noexcept
{
    bypassState.store (shouldBypass, std::memory_order_release);

    const float target = shouldBypass ? 0.0f : 1.0f;
    if (std::fabs (target - fadeTarget) > 1.0e-4f)
        startCrossfade (! shouldBypass);
}

void LoudshotAudioProcessor::startCrossfade (bool toProcessed) noexcept
{
    // §10: equal-power crossfade (10-20 ms). sin^2 + cos^2 = 1 keeps perceived level constant.
    // Chain engagement ("processPathActive") is owned by processBlock; this only moves the blend.
    crossfadeRunning     = true;
    fadeTarget           = toProcessed ? 1.0f : 0.0f;
    crossfadeAdvance     = static_cast<float> (1.0 / std::max (1.0, kCrossfadeSeconds * currentSampleRate));
}

void LoudshotAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    juce::ignoreUnused (midiMessages);

    if (! juce::isPositiveAndBelow (currentSampleRate, 1.0))
        currentSampleRate = 48000.0;

    const int numSamples  = buffer.getNumSamples();
    const int numChannels = buffer.getNumChannels();

    if (numSamples == 0 || numChannels == 0)
        return;

    const auto* inputGainRaw   = apvts.getRawParameterValue (ParamIDs::inputGain);
    const auto* outTrimRaw     = apvts.getRawParameterValue (ParamIDs::outTrim);
    const auto* presetRaw      = apvts.getRawParameterValue (ParamIDs::platformPreset);
    const auto* masterRaw      = apvts.getRawParameterValue (ParamIDs::smartMaster);
    const auto* intensityRaw   = apvts.getRawParameterValue (ParamIDs::aiIntensity);
    const auto* abRaw          = apvts.getRawParameterValue (ParamIDs::abListen);

    const bool bypassed      = isBypassed();
    const bool masterEngaged = masterRaw != nullptr && *masterRaw >= 0.5f;
    const bool abOn          = abRaw   != nullptr && *abRaw   >= 0.5f;

    // §10: two orthogonal notions - the CHAIN engagement (BYPASS + SMART MASTER) and the
    // AUDIBLE SIDE (A/B overlays a listen to the dry leg without stopping the chain, so the
    // comparison stays real-time and the crossfade back is sample-accurate).
    const bool chainDesired = ! bypassed && masterEngaged;
    const bool wantDry      = ! chainDesired || abOn;   // A/B listens to the dry path
    const float sideTarget  = wantDry ? 0.0f : 1.0f;

    if (chainDesired != processPathActive)
    {
        processPathActive = chainDesired;
        startCrossfade (sideTarget >= 0.5f);
    }
    else if (! crossfadeRunning && std::fabs (sideTarget - fadeTarget) > 0.5f)
    {
        startCrossfade (sideTarget >= 0.5f);
    }

    abListenActive = abOn;

    // Use the limiter's oversampled peak only when the whole block is settled on the
    // processed leg. BYPASS, A/B dry listening, and crossfade blocks report the audible
    // post-blend sample peaks instead.
    const bool meterProcessedTruePeak = chainDesired && ! abListenActive && ! crossfadeRunning;

    // §10/T7: the chain NEVER stops (host BYPASS and SMART MASTER off only switch the audible
    // side to dry). Cold-restarting from a frozen state would resume mid-release and pop the
    // listeners; keeping the processed leg live makes every fade - A/B, bypass, SM on/off -
    // sample-accurate and zipper-free. An always-live mastering chain costs a few % CPU.
    constexpr bool runChain = true;
    const bool abComparing = abListenActive && chainDesired && runChain;

    // §10 loudness match scale from the previous block's measurement (0 while A/B off).
    const float matchScale = std::pow (10.0f, abMatchDb * 0.05f);

    const int usableChannels = juce::jmin (numChannels, kMaxChannels);

    // §3 Phase 3: advance the AI servos from the previous block's metering, then build the
    // chain settings from the AI state (intensity-scaled + slew-limited inside the engine).
    const float dt = static_cast<float> (numSamples) / static_cast<float> (currentSampleRate);
    const int presetIndex = presetRaw != nullptr ? (int) std::lround (*presetRaw) : 0;
    const float intensity = intensityRaw != nullptr ? intensityRaw->load (std::memory_order_relaxed) : 75.0f;

    ai.updateControls (dt, meter.getShortTerm(),
                       runChain ? lastReport.grCompDb : 0.0f,
                       targetLufsForPreset (presetIndex), intensity);

    LoudshotChainSettings settings;
    const float manualIn  = inputGainRaw != nullptr ? inputGainRaw->load (std::memory_order_relaxed) : 0.0f;
    const float manualOut = outTrimRaw   != nullptr ? outTrimRaw->load   (std::memory_order_relaxed) : 0.0f;

    // §4.1: the loudness servo offset sums with the manual input gain, keeping the §9 range.
    settings.inputGainDb    = juce::jlimit (-24.0f, 24.0f, manualIn + ai.getState().inputGainDb);
    settings.outTrimDb      = manualOut;
    settings.hpCutoffHz     = ai.getState().hpfCutoffHz;
    settings.exciterDriveK  = ai.getState().exciterK;
    settings.shelfLowTrimDb = ai.getState().shelfTrimDb;
    settings.mudCutDb       = ai.getState().mudCutDb;
    settings.presenceDb     = ai.getState().presenceDb;
    settings.airDb          = ai.getState().airDb;
    settings.compThresholdDb = ai.getState().compThresholdDb;
    settings.compAttackMs   = ai.getState().compAttackMs;
    settings.compReleaseMs  = ai.getState().compReleaseMs;
    settings.compThresholdDb = ai.getState().compThresholdDb;
    settings.limiterCeilingDbTP = targetCeilingForPreset (presetIndex);
    settings.limiterReleaseMs   = ai.getState().limiterReleaseMs;

    LoudshotChainReport report {};
    if (runChain)
    {
        chain.applySettings (settings);

        for (int c = 0; c < usableChannels; ++c)
            processedScratch.copyFrom (c, 0, buffer, c, 0, numSamples);

        chain.process (processedScratch, report);
        lastReport = report;
    }

    const float eqHalfPi = 0.5f * juce::MathConstants<float>::pi;

    float peakL = 0.0f, peakR = 0.0f;
    float dryL = 0.0f, dryR = 0.0f, procL = 0.0f, procR = 0.0f;

    auto* chan0 = usableChannels > 0 ? buffer.getWritePointer (0) : nullptr;
    auto* chan1 = usableChannels > 1 ? buffer.getWritePointer (1) : nullptr;

    // sample-major loop: crossfade blend advances once per sample (§10), the dry-path delay
    // (latency-matched, §4.7) shares the pass, AI features read the PRE-blend input and the
    // EBU meter reads the POST-blend output (what is actually heard, §5).
    for (int i = 0; i < numSamples; ++i)
    {
        if (crossfadeRunning)
        {
            // §10: move toward fadeTarget only; terminate exactly at the endpoint.
            crossfadePosition += (fadeTarget >= crossfadePosition) ? crossfadeAdvance : -crossfadeAdvance;

            if ((fadeTarget >= 0.5f && crossfadePosition >= 1.0f)
                || (fadeTarget <  0.5f && crossfadePosition <= 0.0f))
            {
                crossfadePosition = fadeTarget;
                crossfadeRunning  = false;
            }
        }

        // §10 equal-power gains from the settled blend position (sin^2 + cos^2 = 1).
        // The linear position is eased (smoothstep, slope 0 at both ends) so the
        // crossfade begins/ends with zero gain motion -> no edge clicking (§0.6).
        const float p = crossfadePosition;
        const float q = p * p * (3.0f - 2.0f * p);
        const float gDry  = std::cos (eqHalfPi * q);
        const float gProc = std::sin (eqHalfPi * q);

        // §3.2 feature input: the raw (pre-gain) stereo signal, so decisions are not skewed
        // by the mastering chain itself.
        const float aiL = chan0 != nullptr ? chan0[i] : 0.0f;
        const float aiR = chan1 != nullptr ? chan1[i] : aiL;
        ai.processSample (aiL, aiR);

        for (int channel = 0; channel < usableChannels; ++channel)
        {
            auto* channelData    = buffer.getWritePointer (channel);
            const float x        = channelData[i];
            auto& delay          = dryDelay[static_cast<std::size_t> (channel)];
            auto& w              = dryDelayWrite[channel];
            const int delayLen   = dryDelayLength;

            float dryOut = x;
            if (delayLen > 0)
            {
                dryOut = delay[static_cast<std::size_t> (w)];
                delay[static_cast<std::size_t> (w)] = x;
                w = (w + 1) % delayLen;
            }

            // §2 processed path (full chain output from the pre-computed scratch): both the
            // dry and processed legs carry the same §4.7 latency, so the blend is sample-aligned.
            const float proc = processedScratch.getReadPointer (channel)[i];

            if (channel == 0) { dryL = dryOut;  procL = proc; }
            else              { dryR = dryOut;  procR = proc; }

            // §10 A/B loudness match: attenuate whatever side is audible down to the quieter
            // one (see abMatchDb update below). matchScale == 1 unless A/B is comparing.
            const float y = (dryOut * gDry + proc * gProc) * matchScale;
            channelData[i] = y;

            if (channel == 1)
            {
                if (y > peakR)        peakR = y;
                else if (y < -peakR)  peakR = -y;
            }
            else
            {
                if (y > peakL)        peakL = y;
                else if (y < -peakL)  peakL = -y;
            }
        }

        // §10: while comparing, feed the two A/B meters from the UN-matched legs (the
        // integrated Δ drives the match). Dry/proc legs are always available while runChain.
        if (abComparing)
        {
            meterDry.process (dryL, dryR);
            meterProc.process (procL, procR);
        }

        // §5: meter the blended output (dry in bypass, processed when engaged).
        if (chan0 != nullptr)
            meter.process (chan0[i], chan1 != nullptr ? chan1[i] : 0.0f);
    }

    // §10: level-match to the quieter of the two paths, windowed to +-6 LU I.; the one-pole
    // ~50 ms trim keeps the handoff A/B -> A click-free when released.
    if (abComparing)
    {
        const float iDry  = meterDry.getIntegrated();
        const float iProc = meterProc.getIntegrated();
        const bool  valid = iDry > -60.0f && iProc > -60.0f;
        const float delta = valid ? (iProc - iDry) : 0.0f;
        abDeltaDb = delta;

        float targetDb = 0.0f;
        if (valid && std::fabs (delta) <= 6.0f)
            targetDb = (crossfadePosition >= 0.5f) ? -std::max (delta, 0.0f)
                                                   :  std::min (delta, 0.0f);

        const float a = 1.0f - std::exp (-dt / 0.05f);
        abMatchDb += (targetDb - abMatchDb) * a;
    }
    else
    {
        const float a = 1.0f - std::exp (-dt / 0.05f);
        abMatchDb -= abMatchDb * a;   // return to unity (matchScale 1) smoothly
    }

    const float peakLdB = 20.0f * std::log10 (std::max (1.0e-9f, peakL));
    const float peakRdB = 20.0f * std::log10 (std::max (1.0e-9f, peakR));

    pushMeterFrame (peakLdB, peakRdB, report, meterProcessedTruePeak);
    ++blockCounter;
}

void LoudshotAudioProcessor::pushMeterFrame (float peakLdB, float peakRdB,
                                             const LoudshotChainReport& report, bool useChainTruePeak) noexcept
{
    // §8.1 schema. A settled processed block uses the oversampled limiter peak (§4.6);
    // dry/BYPASS, A/B, and crossfade blocks use the post-blend sample peak. Loudness
    // (M/S/I/LRA) is the §5 EBU measurement of the post-blend output.
    const auto* presetRaw = apvts.getRawParameterValue (ParamIDs::platformPreset);
    const int presetIndex = presetRaw != nullptr ? (int) std::lround (*presetRaw) : 0;
    const float target  = targetLufsForPreset (presetIndex);
    const float ceiling = ceilingDbForPreset (presetIndex);
    const auto& aiState = ai.getState();

    MeterFrame frame {};
    frame.integrated   = meter.getIntegrated();
    frame.shortTerm    = meter.getShortTerm();
    frame.momentary    = meter.getMomentary();
    frame.lra          = meter.getLra();
    frame.truePeakL    = useChainTruePeak ? report.truePeakLdBTP : peakLdB;
    frame.truePeakR    = useChainTruePeak ? report.truePeakRdBTP : peakRdB;
    frame.grCompDb     = report.grCompDb;
    frame.grLimDb      = report.grLimDb;
    frame.correlation  = meter.getCorrelation();

    frame.flags = 0u;
    if (aiState.speechActive)                                  frame.flags |= MeterFlagBits::speech;
    if (aiState.subHeavy)                                      frame.flags |= MeterFlagBits::subHeavy;
    if (frame.truePeakL > ceiling + 0.05f || frame.truePeakR > ceiling + 0.05f)
        frame.flags |= MeterFlagBits::clip;
    if (meter.getIntegrated() > -60.0f && std::fabs (meter.getIntegrated() - target) < 0.5f)
        frame.flags |= MeterFlagBits::inTarget;

    frame.frameId = frameCounter++;
    meterFifo.push (frame);
}

int LoudshotAudioProcessor::getNumPrograms()
{
    return 1;
}

int LoudshotAudioProcessor::getCurrentProgram()
{
    return 0;
}

void LoudshotAudioProcessor::setCurrentProgram (int index)
{
    juce::ignoreUnused (index);
}

const juce::String LoudshotAudioProcessor::getProgramName (int index)
{
    juce::ignoreUnused (index);
    return "Master";
}

void LoudshotAudioProcessor::changeProgramName (int index, const juce::String& newName)
{
    juce::ignoreUnused (index, newName);
}

void LoudshotAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    // §13 Phase 1 / T12: state round-trip MUST preserve the version field.
    std::unique_ptr<juce::XmlElement> params (apvts.state.createXml());
    auto root = std::make_unique<juce::XmlElement> ("LoudshotState");
    root->setAttribute ("version", kStateVersion);
    root->setAttribute ("latencySamples", currentLatencySamples);

    if (params != nullptr)
        root->addChildElement (params.release());

    AudioProcessor::copyXmlToBinary (*root, destData);
}

void LoudshotAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> root (AudioProcessor::getXmlFromBinary (data, sizeInBytes));

    if (root == nullptr || ! root->hasTagName ("LoudshotState"))
        return;

    const int storedVersion = root->getIntAttribute ("version", 0);

    // T12/version field: reject unknown (future/foreign) versions instead of corrupting state.
    if (storedVersion != kStateVersion)
        return;

    if (auto* params = root->getChildByName ("LoudshotParams");
        params != nullptr && apvts.state.getType() == juce::Identifier (params->getTagName()))
        apvts.replaceState (juce::ValueTree::fromXml (*params));
}

juce::AudioProcessorEditor* LoudshotAudioProcessor::createEditor()
{
    return new LoudshotAudioProcessorEditor (*this);
}

bool LoudshotAudioProcessor::hasEditor() const
{
    return true;
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new LoudshotAudioProcessor();
}
