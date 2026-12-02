// Spec refs: §0.6 (Real-Time contract), §0.9-B2 (LOUDSHOT branding), §2 (chain topology),
//            §3.1 (LIVE/ANALYZE staging), §4.7 (latency), §8.1 (FIFO), §9 (immutable parameter
//            IDs), §10 (bypass/A-B), §13 Phase 1 (Gate G1) / Phase 2 (Gate G2)
#pragma once

#include <JuceHeader.h>

#include "LoudshotAudioFifo.h"
#include "LoudshotDSP.h"
#include "LoudshotAI.h"
#include "LoudshotMetering.h"

#include <atomic>
#include <array>
#include <vector>

namespace ParamIDs
{
inline constexpr char inputGain[]       = "inputGain";      // §9 #1
inline constexpr char aiIntensity[]     = "aiIntensity";    // §9 #2
inline constexpr char smartMaster[]     = "smartMaster";    // §9 #3
inline constexpr char platformPreset[]  = "platformPreset"; // §9 #4
inline constexpr char abListen[]        = "abListen";       // §9 #5
inline constexpr char outTrim[]         = "outTrim";        // §9 #6
inline constexpr char themeDark[]       = "themeDark";      // §9 #7
}

// §13 Phase 1: state format marker for T12 (round-trip incl. version field).
inline constexpr int kStateVersion = 1;

/** Time allowed for parameter ramps; §0.6 mandates >= 20 ms. */
inline constexpr double kParamRampSeconds = 0.02;

/** §10: mode toggles use 10-20 ms equal-power crossfades; 15 ms sits inside the bound. */
inline constexpr double kCrossfadeSeconds = 0.015;

/** §4.7: dry path must run through an identical delay so latency is constant on/off.
    Capacity derived (P4): max look-ahead 5 ms (§0.7 tuning upper bound) * highest supported
    rate 192000 Hz (§1) = 5 * 192000 / 1000 = 960 samples per channel, plus headroom for the
    polyphase IIR oversampler latency (~tens of base-rate samples). */
inline constexpr int kMaxLookAheadSamples = 5 * 192000 / 1000 + 64;  // = 1024

class LoudshotAudioProcessor final : public juce::AudioProcessor
{
public:
    LoudshotAudioProcessor();
    ~LoudshotAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    const juce::String getName() const override;

    bool acceptsMidi() const override         { return false; }
    bool producesMidi() const override        { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    juce::AudioProcessorValueTreeState apvts;

    MeterFifo meterFifo;                 // §8.1 (producer: audio thread)

    /** Current processed-chain latency in sample frames (§4.7, constant on/off). */
    int getLatencySamples() const noexcept { return currentLatencySamples; }

    /** True while the suite is disengaged (§10: dry bit-identical passthrough). */
    bool isBypassed() const noexcept { return bypassState.load (std::memory_order_relaxed); }

    /** A/B loudness-match instrumentation (§10, used by the T7 harness). */
#if (defined (LOUDSHOT_TEST_HOOKS) && LOUDSHOT_TEST_HOOKS)
    float getAbMatchDb() const noexcept { return abMatchDb; }
    float getAbDeltaDb() const noexcept { return abDeltaDb; }

    /** Latest mastering-chain report (GR taps, true peak) - test instrumentation. */
    const LoudshotChainReport& getLastReport() const noexcept { return lastReport; }
#endif

    /** Set by the editor when the user toggles BYPASS / SMART MASTER (§10). */
    void setBypassed (bool shouldBypass) noexcept;

private:
    void startCrossfade (bool processPathActive) noexcept;
    void updateLatency() noexcept;
    void pushMeterFrame (float peakLdB, float peakRdB,
                         const LoudshotChainReport& report, bool useChainTruePeak) noexcept;

    static constexpr int kMaxChannels = 2;

    std::array<std::vector<float>, kMaxChannels> dryDelay;
    std::array<int, kMaxChannels> dryDelayWrite = {};
    int dryDelayLength = 0;

    juce::AudioBuffer<float> processedScratch;   // §2 processed path runs into this scratch
    LoudshotChain chain;                         // §4.1 -> §4.8 mastering chain
    LoudshotChainReport lastReport {};           // latest chain report (GR taps, true peak)

    // §5 Phase 3: EBU R128 metering (post-blend output) + §3 AI engine (pre-blend input)
    LoudshotMetering::R128Meter meter;
    LoudshotAI::LoudshotAIEngine ai;

    // §10 (P4): A/B loudness match - while A/B listen is on, one low-cost EBU meter runs on
    // the dry leg and one on the processed leg; the output is level-matched to the quieter of
    // the two (disabled beyond a +-6 LU integrated difference, §10).
    LoudshotMetering::R128Meter meterDry, meterProc;
    float abMatchDb  = 0.0f;   // smoothed match trim (0 when A/B off) -> applied next block
    float abDeltaDb  = 0.0f;   // I(proc) - I(dry), for T7/debug
    bool  abListenActive = false;

    // §10 equal-power crossfade between dry and processed path
    bool processPathActive = false;      // chain engaged (!bypass && SMART MASTER on)
    bool crossfadeRunning = false;
    float crossfadePosition = 0.0f;          // 0 = fully dry, 1 = fully processed
    float crossfadeAdvance = 0.0f;           // 1 / fadeSamples
    float fadeTarget = 0.0f;                 // desired blend side (A/B overlay included)

    std::atomic<bool> bypassState { false };

    int currentLatencySamples = 0;
    double currentSampleRate = 48000.0;
    int blockCounter = 0;

    std::uint64_t frameCounter = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LoudshotAudioProcessor)
};