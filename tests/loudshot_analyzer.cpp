// Spec refs: V2-3 Analysis Only Analyzer; section 5 metering; V2-5 artifacts
// Loudshot Analyzer — Analysis-Only Console Application
// Reads a WAV file, measures audio quality metrics, outputs report.
// Philosophy: ANALYZE → COMPREhend → DECIDE → PROCESS (minimal) → VALIDATE.
// Never overwrites the original audio file.
//
// Usage: LoudshotAnalyzer <input_wav>
//        LoudshotAnalyzer (uses default test file if no argument)

#include "LoudshotProcessor.h"
#include "LoudshotMetering.h"
#include "LoudshotAI.h"
#include "LoudshotDSP.h"
#include "LoudshotDecision.h"
#include "LoudshotArtifact.h"

#include <JuceHeader.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <numeric>
#include <vector>

// =============================================================================
// Command-line handling
// =============================================================================

static bool gAnalysisSuccess = false;

struct CmdLine {
    juce::String inputFile;
    bool help = false;
};

CmdLine parseCmdLine (int argc, char** argv) {
    CmdLine cmd;
    for (int i = 1; i < argc; ++i) {
        juce::String arg = juce::String (argv[i]);
        if (arg == "-h" || arg == "--help" || arg == "-?" ) {
            cmd.help = true;
        }
        else if (cmd.inputFile.isEmpty()) {
            cmd.inputFile = arg;
        }
    }
    return cmd;
}

// =============================================================================
// Report: human-readable text
// =============================================================================

static void printHumanReport (const juce::String& title,
                              float integratedLufs, float shortTermLufs,
                              float momentaryLufs, float lraLufs, float correlation,
                              float truePeakLdBTP, float truePeakRdBTP,
                              float dcOffset, float silenceStartSec, float silenceEndSec,
                              float crestFactor, float mudRatio, float subRatio,
                              bool speechActive, bool subHeavy,
                              float peakL, float peakR) noexcept
{
    using namespace juce;
    std::cout << "\n=================================================================\n";
    std::cout << "  " << title << "\n";
    std::cout << "=================================================================\n\n";

    std::cout << std::fixed << std::setprecision(3);

    std::cout << "  LOUDNESS\n";
    std::cout << "    Integrated:       " << integratedLufs << " LUFS\n";
    std::cout << "    Short-Term:       " << shortTermLufs    << " LUFS\n";
    std::cout << "    Momentary:        " << momentaryLufs    << " LUFS\n";
    std::cout << "    LRA:              " << lraLufs          << " LU  (" << (lraLufs > -100.f ? "valid" : "-- sentinel < 60 s") << ")\n";
    std::cout << "    Correlation (M/S):" << correlation    << "  (-1...+1; +1=identical channels)\n\n";

    std::cout << "  TRUE PEAK\n";
    std::cout <<    "    Sample Peak (L/R): " << peakL << " / " << peakR << " dBFS\n";
    std::cout <<    "    True Peak (L/R):   " << truePeakLdBTP << " / " << truePeakRdBTP << " dBTP\n\n";

    std::cout << "  DYNAMICS / DC\n";
    std::cout <<    "    DC Offset:        " << dcOffset << " dBFS  (mean sample amplitude)\n";
    std::cout <<    "    Crest Factor:     " << crestFactor      << "  (peak/RMS; >11 suggests over-limiting)\n";
    std::cout <<    "    Silence (start):  " << silenceStartSec  << " s\n";
    std::cout <<    "    Silence (end):    " << silenceEndSec    << " s\n\n";

    std::cout << "  AI FEATURES\n";
    std::cout <<    "    Mud Index:        " << mudRatio         << "  (250-500 Hz RMS / broadband RMS)\n";
    std::cout <<    "    Sub-Bass Ratio:   " << subRatio         << "  (<90 Hz energy / total energy)\n";
    std::cout <<    "    Speech Active:    " << (speechActive ? "yes" : "no")    << "\n";
    std::cout <<    "    Sub-Heavy:        " << (subHeavy ? "yes" : "no")    << "\n\n";

    std::cout << "  CLIPPING\n";
    std::cout <<    "    Sample Peak exceed:" << (truePeakLdBTP > -1.0f || truePeakRdBTP > -1.0f ? "YES - CRITICAL" : "no") << "\n";
    std::cout <<    "    inter-sample peaks: measured inside true-peak path\n\n";
}

static void printDecisionReport (const LoudshotDecision::Decision& decision) noexcept
{
    std::cout << "  DECISION (V2 Phase 3 — Default master_for_all profile)\n";
    std::cout << "    Verdict:    " << LoudshotDecision::verdictToString (decision.overallVerdict) << "\n";
    std::cout << "    Confidence: " << std::fixed << std::setprecision(1) << decision.overallConfidence << "%\n";
    std::cout << "    Rules:\n";
    for (const auto& rule : decision.ruleResults)
    {
        std::cout << "      [" << LoudshotDecision::verdictToString (rule.verdict) << "] "
                  << rule.description
                  << " (deviation: " << std::setprecision(3) << rule.deviation
                  << ", confidence: " << std::setprecision(1) << rule.confidence << "%)\n";
    }
    std::cout << "\n=================================================================\n";
    std::cout << "  (Original file preserved — this is Analysis Only)\n";
    std::cout << "=================================================================\n\n";
}

// =============================================================================
// Report: JSON machine-readable
// =============================================================================

static void printJsonReport (std::ofstream& jsonFile,
                             float integratedLufs, float shortTermLufs,
                             float momentaryLufs, float lraLufs, float correlation,
                             float truePeakLdBTP, float truePeakRdBTP,
                             float dcOffset, float silenceStartSec, float silenceEndSec,
                             float crestFactor, float mudRatio, float subRatio,
                             bool speechActive, bool subHeavy,
                             float peakL, float peakR,
                             const LoudshotDecision::Decision& decision,
                             const LoudshotArtifact::ArtifactReport& artifactReport) noexcept
{
    jsonFile << "{\n";
    jsonFile << "  \"integrated_lufs\": " << std::fixed << std::setprecision(3) << integratedLufs << ",\n";
    jsonFile << "  \"short_term_lufs\": " << shortTermLufs << ",\n";
    jsonFile << "  \"momentary_lufs\": " << momentaryLufs << ",\n";
    jsonFile << "  \"lra_lufs\": " << lraLufs << ",\n";
    jsonFile << "  \"correlation\": " << correlation << ",\n";
    jsonFile << "  \"true_peak_l_dbtp\": " << truePeakLdBTP << ",\n";
    jsonFile << "  \"true_peak_r_dbtp\": " << truePeakRdBTP << ",\n";
    jsonFile << "  \"dc_offset_dbfs\": " << dcOffset << ",\n";
    jsonFile << "  \"silence_start_s\": " << silenceStartSec << ",\n";
    jsonFile << "  \"silence_end_s\": " << silenceEndSec << ",\n";
    jsonFile << "  \"crest_factor\": " << crestFactor << ",\n";
    jsonFile << "  \"mud_ratio\": " << mudRatio << ",\n";
    jsonFile << "  \"sub_bass_ratio\": " << subRatio << ",\n";
    jsonFile << "  \"speech_active\": " << (speechActive ? "true" : "false") << ",\n";
    jsonFile << "  \"sub_heavy\": " << (subHeavy ? "true" : "false") << ",\n";
    jsonFile << "  \"decision\": {\n";
    jsonFile << "    \"verdict\": \"" << LoudshotDecision::verdictToString (decision.overallVerdict) << "\",\n";
    jsonFile << "    \"confidence\": " << std::setprecision(1) << decision.overallConfidence << "\n";
    jsonFile << "  },\n";
    jsonFile << "  \"artifacts\": {\n";
    jsonFile << "    \"health_score\": " << std::setprecision(1) << artifactReport.overallHealthScore << ",\n";
    jsonFile << "    \"total_count\": " << artifactReport.totalArtifacts << ",\n";
    jsonFile << "    \"critical_count\": " << artifactReport.criticalCount << ",\n";
    jsonFile << "    \"warning_count\": " << artifactReport.warningCount << ",\n";
    jsonFile << "    \"items\": [\n";
    for (int i = 0; i < artifactReport.artifacts.size(); ++i)
    {
        const auto& a = artifactReport.artifacts.getReference (i);
        jsonFile << "      {\n";
        jsonFile << "        \"type\": \"" << LoudshotArtifact::artifactToString (a.type) << "\",\n";
        jsonFile << "        \"severity\": \"" << LoudshotArtifact::severityToString (a.severity) << "\",\n";
        jsonFile << "        \"confidence\": " << a.confidence << ",\n";
        jsonFile << "        \"description\": \"" << a.description.toStdString() << "\"\n";
        jsonFile << "      }" << (i < artifactReport.artifacts.size() - 1 ? "," : "") << "\n";
    }
    jsonFile << "    ]\n";
    jsonFile << "  }\n";
    jsonFile << "}\n";
}

// =============================================================================
// Main analysis function
// =============================================================================

static void runAnalysis (const juce::File& inputWavFile) noexcept
{
    using namespace juce;

    // --- Read WAV ---
    std::cout << "  Loading: " << inputWavFile.getFullPathName() << "\n";

    AudioFormatManager formatManager;
    formatManager.registerBasicFormats();

    auto* reader = formatManager.createReaderFor (inputWavFile);
    if (reader == nullptr) {
        std::cerr << "  ERROR: cannot open WAV file: " << inputWavFile.getFullPathName() << "\n";
        return;
    }

    double sampleRate = reader->sampleRate;
    int numChannels   = reader->numChannels;
    int numSamples    = static_cast<int> (reader->lengthInSamples);

    if (numChannels < 1 || numChannels > 2)
    {
        std::cerr << "  ERROR: Analyzer accepts mono or stereo WAV files.\n";
        delete reader;
        return;
    }

    std::cout << "  Format: " << numSamples << " samples, " << sampleRate << " Hz, " << numChannels << " ch\n";

    // Allocate sample buffer (interleaved or per-channel)
    auto inputBuffer = std::make_unique<AudioBuffer<float>> (numChannels, numSamples);
    reader->read (inputBuffer.get(), 0, numSamples, 0, true, true);
    delete reader;

    // §3.2 feature hop (2048 samples); TruePeakMeter uses §0.7/§4.6 polyphase IIR rates.
    constexpr int analyzerBlockSamples = 2048;
    LoudshotMetering::TruePeakMeter truePeakMeter;
    truePeakMeter.prepare (sampleRate, analyzerBlockSamples, numChannels);
    for (int start = 0; start < numSamples; start += analyzerBlockSamples)
        truePeakMeter.processBlock (*inputBuffer, start,
                                    std::min (analyzerBlockSamples, numSamples - start));
    const float truePeakLdBTP = truePeakMeter.getPeakDbtp (0);
    const float truePeakRdBTP = truePeakMeter.getPeakDbtp (numChannels > 1 ? 1 : 0);

    // --- Initialize analysis modules ---

    // R128 Meter
    LoudshotMetering::R128Meter meter;
    meter.prepare (sampleRate, jmax (1, numChannels));

    // AI Engine
    LoudshotAI::LoudshotAIEngine ai;
    ai.prepare (sampleRate, 1);  // block size parameter (1 = sample-by-sample mode)

    // Artifact Analyzer (V2 Phase 5)
    LoudshotArtifact::ArtifactAnalyzer artifactAnalyzer;
    artifactAnalyzer.prepare (sampleRate);

    // --- Per-sample tracking variables ---

    double dcSum = 0.0;
    int   silenceCountStart = 0;   // consecutive silent samples at start
    int   silenceCountEnd   = 0;   // consecutive silent samples at end
    int   totalSampleCount = 0;
    float maxSample = 0.0f;
    double sumSq = 0.0;            // for RMS, accumulated in double precision

    // Silence threshold: -60 dBFS = 10^(-60/20) = 0.001 (linear amplitude)
    const float silenceThreshold = 0.001f;

    // --- Process all samples ---

    // Determine if stereo or mono for processing
    const bool isStereo = (numChannels == 2);

    // For silence detection at start/end, we need to know the duration
    // We'll do two passes: one for start silence, one for end silence,
    // or we can track consecutive silent frames.

    // Let's track start silence: count consecutive silent frames from sample 0
    // and end silence from the last sample backwards.

    // First, identify start silence
    {
        int silentFrames = 0;
        for (int i = 0; i < numSamples && silentFrames < numSamples * 0.1f; ++i) {  // up to 10% of file
            float sampleVal = 0.0f;
            if (isStereo) {
                sampleVal = std::max (std::fabs (inputBuffer->getReadPointer (0)[i]),
                                      std::fabs (inputBuffer->getReadPointer (1)[i]));
            }
            else {
                sampleVal = std::fabs (inputBuffer->getReadPointer (0)[i]);
            }
            // -60 dBFS = 10^(-60/20) = 0.001
            if (sampleVal < silenceThreshold) {
                ++silentFrames;
            }
            else {
                break;
            }
        }
        silenceCountStart = silentFrames;
    }

    // End silence: count from the last sample backwards
    {
        int silentFrames = 0;
        for (int i = numSamples - 1; i >= 0 && silentFrames < numSamples * 0.1f; --i) {
            float sampleVal = 0.0f;
            if (isStereo) {
                sampleVal = std::max (std::fabs (inputBuffer->getReadPointer (0)[i]),
                                      std::fabs (inputBuffer->getReadPointer (1)[i]));
            }
            else {
                sampleVal = std::fabs (inputBuffer->getReadPointer (0)[i]);
            }
            if (sampleVal < silenceThreshold) {
                ++silentFrames;
            }
            else {
                break;
            }
        }
        silenceCountEnd = silentFrames;
    }

    // --- Main processing loop ---
    // We'll process samples in a way that feeds both the meter and AI engine.
    // The R128Meter expects stereo (l,r) even for mono; for mono we duplicate.
    // The AI engine also expects stereo.

    int processedSamples = 0;

    // We'll process block-by-block for efficiency, but the meter/AI work per-sample.
    // Let's use the block size from the meter's hop: 100 ms.
    // R128Meter processes per-sample internally; no block hop needed here.
    // Actually, the meter has hopSamples = 4 * 100ms at 48k = 1920 samples? Wait, let me check.
    // From LoudshotMetering.h: kMomentaryHops = 4, and hopSamples computed in prepare as (int)lround(0.100 * fs).
    // So at 48k: hopSamples = lround(0.1 * 48000) = 4800. But kMomentaryHops = 4, and momentary is mean of 4 hops = 400 ms.
    // Actually, re-reading: the meter process() is called per sample, and internally it accumulates hopAccum and emits a hop every hopSamples (100 ms).
    // So I should call meter.process() for every sample.

    // For the AI engine, processSample() is also per sample.

    // Let's process all samples, calling both meters per sample.
    // For efficiency with large files, we'll process in small blocks, but the per-sample calls are fine.

    // Actually, let me just loop sample by sample. For typical audio lengths (< 10 min at 48k), this is fine.
    // 10 min * 48000 * 2 = 5.76M samples, loop is fast.

    // But the meter's internal state needs the hop cadence to be consistent.
    // I'll call meter.process() and ai.processSample() for each sample.

    // For DC, crest, silence: I'll compute in the same loop.

    // Determine a per-sample "loudness" for silence detection.
    // I'll use the absolute maximum sample value.

    // --- Loop ---
    const float *ch0 = inputBuffer->getReadPointer (0);
    const float *ch1 = (numChannels > 1) ? inputBuffer->getReadPointer (1) : nullptr;

    // Warm-up: process first few samples to let meters settle (though they're sample-accurate from start)
    // The meter and AI engine need to accumulate their internal state.

    // Process all samples
    for (int i = 0; i < numSamples; ++i) {
        float l = ch0[i];
        float r = (ch1 != nullptr) ? ch1[i] : l;

        // --- R128 Meter ---
        meter.process (l, r);

        // --- AI Engine ---
        ai.processSample (l, r);

        // --- Artifact Analyzer (V2 Phase 5) ---
        artifactAnalyzer.processBlock (&l, &r, 1);

        // --- DC offset / peak tracking ---
        dcSum += l;
        sumSq += static_cast<double> (l) * l;
        if (ch1 != nullptr)
        {
            dcSum += r;
            sumSq += static_cast<double> (r) * r;
        }
        maxSample = jmax (maxSample, (float) std::max (std::fabs (l), std::fabs (r)));

        // --- Silence detection ---
        // A frame is "silent" if both channels are below threshold
        bool frameSilent = (std::max (std::fabs (l), std::fabs (r)) < silenceThreshold);
        // We'll track start/end separately (already done above)

        ++totalSampleCount;
        ++processedSamples;
    }

    // --- Post-processing: read measurements ---

    // R128Meter measurements
    float integratedLufs  = meter.getIntegrated();
    float shortTermLufs   = meter.getShortTerm();
    float momentaryLufs   = meter.getMomentary();
    float lraLufs         = meter.getLra();
    float correlation     = meter.getCorrelation();

    // AI Engine state
    const LoudshotAI::LoudshotAIEngine::State& aiState = ai.getState();
    float mudRatio        = aiState.mudCutDb;  // already a ratio-ish value (dB), but we'll treat as index-like
    // Actually mudCutDb is in dB range 0 to -4. Let me convert to a ratio approximation.
    // The mud index in the doc is "250-500 Hz RMS / broadband RMS". The AI mudCutDb is the dynamic cut in dB.
    // For the analyzer, I'll report the AI mudCutDb value and also compute a rough ratio.
    // Let me use the AI's subRatioLast or mudRatioLast if available.
    // From AI.h: getLastMudRatio() returns mudRatioLast.
    float mudRatioVal     = ai.getLastMudRatio();  // 0.0 to 1.0 roughly

    float subRatioVal     = ai.getLastSubRatio();  // <90 Hz / total energy
    bool  speechActive    = aiState.speechActive;
    bool  subHeavy        = aiState.subHeavy;

    // Crest factor: peak / RMS
    const double measuredValues = static_cast<double> (totalSampleCount) * numChannels;
    const float rms = measuredValues > 0.0
        ? static_cast<float> (std::sqrt (sumSq / measuredValues)) : 0.0f;
    const float crestFactorDb = rms > 1.0e-9f && maxSample > 0.0f
        ? 20.0f * std::log10 (maxSample / rms) : 0.0f;

    // DC offset: mean amplitude in dBFS
    const float dcOffsetDb = measuredValues > 0.0
        ? 20.0f * std::log10 (std::max (1.0e-12, std::abs (dcSum / measuredValues))) : 0.0f;

    // --- Generate reports ---

    // Collect measurements for DecisionEngine
    LoudshotDecision::Measurements meas;
    meas.integratedLufs   = integratedLufs;
    meas.shortTermLufs    = shortTermLufs;
    meas.truePeakDbtp     = std::max (truePeakLdBTP, truePeakRdBTP);
    meas.samplePeakDbfs   = 20.0f * std::log10 (std::max (1.0e-9f, maxSample));
    meas.lra              = lraLufs;
    meas.correlation      = correlation;
    meas.dcOffsetDbfs     = dcOffsetDb;
    meas.crestFactorDb    = crestFactorDb;
    meas.mudRatio         = mudRatioVal;
    meas.subRatio         = subRatioVal;
    meas.speechLikelihood = speechActive ? 1.0f : 0.0f;

    // Run DecisionEngine (default master_for_all profile)
    LoudshotDecision::DecisionEngine engine;
    auto decision = engine.evaluateDefault (meas);

    // Human-readable report
    printHumanReport (
        "LOUDSHOT / MIP ANALYSIS REPORT",
        integratedLufs, shortTermLufs, momentaryLufs, lraLufs, correlation,
        truePeakLdBTP, truePeakRdBTP,
        dcOffsetDb, 
        silenceCountStart / (sampleRate > 0 ? sampleRate : 1),
        silenceCountEnd / (sampleRate > 0 ? sampleRate : 1),
        crestFactorDb,
        mudRatioVal,
        subRatioVal,
        speechActive, subHeavy,
        maxSample, maxSample
    );

    // Decision report
    printDecisionReport (decision);

    // Artifact report (V2 Phase 5)
    auto artifactReport = artifactAnalyzer.analyze();
    std::cout << "  ARTIFACT ANALYSIS (V2 Phase 5)\n";
    std::cout << "    Health Score: " << std::fixed << std::setprecision(1)
              << artifactReport.overallHealthScore << "/100\n";
    std::cout << "    Verdict: " << LoudshotDecision::verdictToString (
        artifactReport.worstSeverity == LoudshotArtifact::Severity::Critical
            ? LoudshotDecision::Verdict::CRITICAL
            : (artifactReport.worstSeverity == LoudshotArtifact::Severity::Warning
                ? LoudshotDecision::Verdict::REVIEW
                : LoudshotDecision::Verdict::PASS)) << "\n";

    if (artifactReport.totalArtifacts > 0)
    {
        std::cout << "    Artifacts found: " << artifactReport.totalArtifacts << "\n";
        for (const auto& a : artifactReport.artifacts)
        {
            std::cout << "      [" << LoudshotArtifact::severityToString (a.severity) << "] "
                      << LoudshotArtifact::artifactToString (a.type)
                      << " — " << a.description.toStdString() << "\n";
        }
    }
    else
    {
        std::cout << "    No artifacts detected.\n";
    }
    std::cout << "\n";

    // JSON report (write to a file next to the input, or stdout)
    juce::File outputJsonFile = inputWavFile.getParentDirectory()
        .getChildFile (inputWavFile.getFileNameWithoutExtension() + "_loudshot_analysis.json");

    std::ofstream jsonOut (outputJsonFile.getFullPathName().toStdString());
    if (jsonOut.is_open()) {
        printJsonReport (jsonOut,
            integratedLufs, shortTermLufs, momentaryLufs, lraLufs, correlation,
            truePeakLdBTP, truePeakRdBTP,
            dcOffsetDb,
            silenceCountStart / (sampleRate > 0 ? sampleRate : 1),
            silenceCountEnd / (sampleRate > 0 ? sampleRate : 1),
            crestFactorDb,
            mudRatioVal,
            subRatioVal,
            speechActive, subHeavy,
            maxSample, maxSample,
            decision,
            artifactReport);
        jsonOut.close();
        std::cout << "  JSON report written to: " << outputJsonFile.getFullPathName() << "\n";
    }
    else {
        std::cerr << "  WARNING: could not write JSON report file\n";
    }

    gAnalysisSuccess = true;
}

// =============================================================================
// main
// =============================================================================

int main (int argc, char* argv[])
{
    // Setvbuf to unbuffered stdout/stderr
    setvbuf (stdout, nullptr, _IONBF, 0);
    setvbuf (stderr, nullptr, _IONBF, 0);

    juce::MessageManager::getInstance();

    // Parse command line
    CmdLine cmd = parseCmdLine (argc, argv);

    if (cmd.help || argc < 2) {
        std::cout << "Usage: LoudshotAnalyzer <input_wav>\n";
        std::cout << "  Analyzes a stereo/mono WAV file and outputs a measurement report.\n";
        std::cout << "  Generates two outputs:\n";
        std::cout << "    1) Human-readable report (stdout)\n";
        std::cout << "    2) JSON report file: <input>_loudshot_analysis.json\n";
        std::cout << "  Never modifies or overwrites the original audio file.\n";
        std::cout << "  (C) LOUDSHOT — Smart Social Media Mastering Suite\n";
        return 0;
    }

    // Determine input file
    juce::File inputFile;
    if (! cmd.inputFile.isEmpty()) {
        inputFile = juce::File (cmd.inputFile);
    }
    else {
        // Use a default test file from the project's tests/ebu directory or print warning
        std::cerr << "  ERROR: no input file specified. Use: LoudshotAnalyzer <path_to_wav>\n";
        return 1;
    }

    if (! inputFile.existsAsFile()) {
        std::cerr << "  ERROR: file not found: " << inputFile.getFullPathName() << "\n";
        return 1;
    }

    // Run analysis
    std::cout << "\n  === LOUDSHOT ANALYSIS START ===\n\n";
    runAnalysis (inputFile);
    std::cout << "\n  === LOUDSHOT ANALYSIS END ===\n\n";

    return (gAnalysisSuccess ? 0 : 1);
}
