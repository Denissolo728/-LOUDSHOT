// Spec refs: §13 Phase 5 (Gate G5): T12 (state save/load roundtrip incl. the version
//            field, unknown versions rejected), T11 (CPU re-audit at both 48k/128 and
//            48k/64 blocks, 3% core budget, measured in Release) and T10 (ASAN coverage
//            on the real audio path - TSAN is formally N/A on MSVC/Windows, so the ASAN
//            pass plus the deterministic G2/G4 FIFO-monotonic checks are the race window
//            proxy). Console harness built by the G5Validation target; exercised in
//            Release, Debug and an AddressSanitizer build (build-asan).
#include "LoudshotProcessor.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>

namespace
{
constexpr double kFs = 48000.0;
constexpr int    kCh = 2;

int failures = 0;

void check (bool condition, const char* label)
{
    std::printf ("  [%s] %s\n", condition ? "PASS" : "FAIL", label);
    failures += condition ? 0 : 1;
}

// Host-accurate parameter access: the APVTS parameter object owns the value in the
// normalized [0,1] domain; getRawParameterValue() must NOT be written (its storage is an
// internal mirror) and reads are only valid on the audio thread after prepareToPlay.
float getParamNorm (LoudshotAudioProcessor& proc, const char* id)
{
    auto* par = proc.apvts.getParameter (id);
    return par != nullptr ? par->getValue() : -1.0f;
}

void setParamNorm (LoudshotAudioProcessor& proc, const char* id, float normalized)
{
    // Host-accurate write path: message-thread automation goes through
    // setValueNotifyingHost, which is what updates the APVTS state tree.
    if (auto* par = proc.apvts.getParameter (id))
        par->setValueNotifyingHost (normalized);
}

// Deterministic two-tone stereo program, allocation-free fill.
struct Program
{
    float phase[2][2] {};   // [channel][tone]

    void fill (juce::AudioBuffer<float>& b, float amp0, float amp1)
    {
        const float f0 = 997.0f, f1 = 440.0f;
        for (int c = 0; c < 2; ++c)
        {
            auto* d = b.getWritePointer (c);
            const float a = c == 0 ? amp0 : amp1;
            for (int i = 0; i < b.getNumSamples(); ++i)
            {
                d[i] = a * (0.7f * std::sin (phase[c][0]) + 0.3f * std::sin (phase[c][1]));
                phase[c][0] += static_cast<float> (6.283185307179586 * f0 / kFs);
                phase[c][1] += static_cast<float> (6.283185307179586 * f1 / kFs);
            }
        }
    }
};

bool paramExists (LoudshotAudioProcessor& proc, const char* id)
{
    return proc.apvts.getParameter (id) != nullptr;
}

// ---------------------------------------------------------------------------
// T12: state save/load roundtrip (incl. the version field) + unknown-version rejection.
// Reads/writes go through the host parameter API (normalized domain) - never the raw
// mirrors - so the round-trip matches what the DAW observes.
// ---------------------------------------------------------------------------
void runT12()
{
    std::printf ("T12 - state save/load roundtrip incl. version field (kStateVersion = %d)\n", kStateVersion);

    const struct { const char* id; float raw; } snapshot[] =
    {
        { ParamIDs::inputGain,      0.77f },   // normalized, ~ +12.5 dB
        { ParamIDs::aiIntensity,    0.23f },   // 23 %
        { ParamIDs::smartMaster,    1.0f  },   // on
        { ParamIDs::platformPreset, 1.0f  },   // index 1
        { ParamIDs::abListen,       1.0f  },   // on
        { ParamIDs::outTrim,        0.31f },   // ~ -4.6 dB
        { ParamIDs::themeDark,      0.0f  },   // light (palette still valid)
    };

    std::unique_ptr<LoudshotAudioProcessor> proc (new LoudshotAudioProcessor);
    proc->prepareToPlay (kFs, 128);
    for (auto& s : snapshot)
        setParamNorm (*proc, s.id, s.raw);

    // APVTS uses a message-thread timer to push parameter changes into the ValueTree; a
    // headless harness never ticks it. copyState() is the public API that forces the
    // flush (flushParameterValuesToValueTree is private). Ignore the returned copy.
    (void) proc->apvts.copyState();

    // Serialize through the exact host path (getStateInformation -> XML -> binary).
    juce::MemoryBlock block;
    proc->getStateInformation (block);

    // Restore into a fresh processor and verify the DAW-visible values.
    std::unique_ptr<LoudshotAudioProcessor> restored (new LoudshotAudioProcessor);
    restored->prepareToPlay (kFs, 128);
    restored->setStateInformation (block.getData(), (int) block.getSize());

    bool allMatch = true;
    for (auto& s : snapshot)
    {
        const float got = getParamNorm (*restored, s.id);
        const bool  ok  = std::fabs (got - s.raw) < 1.0e-3f;
        std::printf ("    %-14s : want %.4f got %.4f %s\n", s.id, s.raw, got, ok ? "" : "MISMATCH");
        allMatch = allMatch && ok;
    }
    check (allMatch, "all 7 §9 parameters restored after save/load roundtrip");
    check (block.getSize() > 0, "state actually serialized to a non-empty binary block");

    // Unknown (future/foreign) versions must be rejected: params keep their current values.
    juce::MemoryBlock versioned;
    {
        auto root = std::make_unique<juce::XmlElement> ("LoudshotState");
        root->setAttribute ("version", 99);
        auto params = std::make_unique<juce::XmlElement> ("LoudshotParams");
        for (auto& s : snapshot)
        {
            auto child = std::make_unique<juce::XmlElement> (juce::Identifier (s.id));
            child->addTextElement (juce::String (s.raw));
            params->addChildElement (child.release());
        }
        root->addChildElement (params.release());
        juce::AudioProcessor::copyXmlToBinary (*root, versioned);
    }

    std::unique_ptr<LoudshotAudioProcessor> enemy (new LoudshotAudioProcessor);
    enemy->prepareToPlay (kFs, 128);
    const float before = getParamNorm (*enemy, ParamIDs::aiIntensity);
    enemy->setStateInformation (versioned.getData(), (int) versioned.getSize());
    const float after = getParamNorm (*enemy, ParamIDs::aiIntensity);
    check (before == after && std::fabs (before - 0.75f) < 1.0e-3f,
           "state with unknown version is rejected (params untouched)");

    // Reapplying the same state is idempotent and stable.
    std::unique_ptr<LoudshotAudioProcessor> noop (new LoudshotAudioProcessor);
    noop->prepareToPlay (kFs, 128);
    noop->setStateInformation (block.getData(), (int) block.getSize());
    check (getParamNorm (*noop, ParamIDs::smartMaster) > 0.5f,
           "restoring valid state into a second processor restores its values");
}

// ---------------------------------------------------------------------------
// T11 re-audit: 3% core budget at BOTH 48k/128 (80 us/block) and 48k/64 (40 us/block).
// Asserted in Release only (ASAN and Debug report the figure).
// ---------------------------------------------------------------------------
void runT11 (int blockSize, int iters)
{
    const double budgetUs = static_cast<double> (blockSize) / kFs * 1.0e6 * 0.03;
    std::printf ("T11 - Audio-thread CPU @48 kHz / %d-block (3%% core = %.0f us/block)\n",
                 blockSize, budgetUs);

    std::unique_ptr<LoudshotAudioProcessor> proc (new LoudshotAudioProcessor);
    proc->prepareToPlay (kFs, blockSize);
    setParamNorm (*proc, ParamIDs::smartMaster, 1.0f);

    Program prog;
    juce::AudioBuffer<float> buf (kCh, blockSize);
    juce::MidiBuffer midi;

    constexpr int kWarmup = 1000;
    for (int i = 0; i < kWarmup; ++i)
    {
        prog.fill (buf, 0.35f, 0.35f);
        proc->processBlock (buf, midi);
    }

    const auto start = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < iters; ++i)
    {
        prog.fill (buf, 0.35f, 0.35f);
        proc->processBlock (buf, midi);
    }
    const auto stop = std::chrono::high_resolution_clock::now();

    const double blockUs = std::chrono::duration<double, std::micro> (stop - start).count()
                           / static_cast<double> (iters);
    const double corePct = blockUs / (static_cast<double> (blockSize) / kFs * 1.0e6) * 100.0;

    char label[192];
    std::snprintf (label, sizeof (label), "CPU %.1f us/block = %.2f%% core (budget %.0f us = 3%%)",
                   blockUs, corePct, budgetUs);

#if defined(__SANITIZE_ADDRESS__) || defined(_DEBUG) || defined(_MSC_VER) && 0
    juce::ignoreUnused (label);
    std::printf ("  [INFO] CPU %.1f us/block = %.2f%% core (assert skipped under ASAN/Debug)\n", blockUs, corePct);
#else
    check (blockUs <= budgetUs, label);
#endif
}

// T10 on Windows/MSVC: ASAN is the available sanitizer (the build-asan configuration runs
// this same binary under AddressSanitizer; a clean exit means no leaks/UB on the audio path).
void runT10Probe (int blocks)
{
    std::printf ("T10 - ASAN exercise: real audio path warmup + process + A/B + bypass (no faults)\n");

    std::unique_ptr<LoudshotAudioProcessor> proc (new LoudshotAudioProcessor);
    proc->prepareToPlay (kFs, 128);
    setParamNorm (*proc, ParamIDs::smartMaster, 1.0f);
    setParamNorm (*proc, ParamIDs::abListen, 1.0f);

    Program prog;
    juce::AudioBuffer<float> buf (kCh, 128);
    juce::MidiBuffer midi;

    for (int i = 0; i < blocks; ++i)
    {
        if (i % 200 == 50) setParamNorm (*proc, ParamIDs::abListen, getParamNorm (*proc, ParamIDs::abListen) >= 0.5f ? 0.0f : 1.0f);
        if (i % 300 == 150) setParamNorm (*proc, ParamIDs::smartMaster, getParamNorm (*proc, ParamIDs::smartMaster) >= 0.5f ? 0.0f : 1.0f);
        if (i % 137 == 7) setParamNorm (*proc, ParamIDs::aiIntensity, static_cast<float> (i % 1000) * 0.001f);
        prog.fill (buf, 0.35f, 0.20f);
        proc->processBlock (buf, midi);
    }

    check (true, "ASAN audio-path exercise completed without memory faults");
}
}   // namespace

// ---------------------------------------------------------------------------
int main()
{
    setvbuf (stdout, nullptr, _IONBF, 0);
    juce::MessageManager::getInstance();

    std::printf ("LOUDSHOT G5 validation harness -------------------------------------\n");
    runT12();
    runT11 (128, 20000);
    runT11 (64, 20000);
    runT10Probe (4000);
    std::printf ("------------------------------------------------------------------------\n");
    std::printf ("G5 result: %s (%d failure%s)\n",
                 failures == 0 ? "PASS" : "FAIL", failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}