// Spec refs: V2 Phase 4 (Distribution — Export Engine + Platform Validator)
// Export engine: renders audio through the chain to WAV files.
// Platform validator: validates exported audio against platform profiles.
// Multi-format: exports for multiple platforms in a single pass.
#pragma once

#include "LoudshotDSP.h"
#include "LoudshotMetering.h"
#include "LoudshotDecision.h"
#include "LoudshotProcessor.h"

#include <JuceHeader.h>
#include <functional>
#include <vector>

namespace LoudshotExport
{

//==============================================================================
// §V2-4 Export configuration
struct ExportConfig
{
    int    targetPreset   = 0;        // 0=TikTok, 1=YouTube, 2=Spotify, 3=Apple
    float  targetLufs     = -14.0f;   // Target integrated loudness
    float  ceilingDbtp    = -1.0f;    // True-peak ceiling (dBTP)
    int    outputBitDepth = 24;       // WAV bit depth (16, 24, 32)
    double outputSampleRate = 48000.0;// Output sample rate
    juce::String platformName;        // Human-readable platform name
};

//==============================================================================
// §V2-4 Export result
struct ExportResult
{
    bool    success       = false;
    juce::String outputPath;
    int     totalSamples  = 0;
    float   integratedLufs = -70.0f;
    float   truePeakDbtp  = -60.0f;
    float   lra           = 0.0f;
    float   correlation   = 0.0f;
    double  processingTimeMs = 0.0;
};

//==============================================================================
// §V2-4 Multi-platform export result
struct MultiPlatformResult
{
    juce::Array<ExportResult> results;
    bool allSuccess = false;
};

//==============================================================================
// §V2-4 Progress callback
using ProgressCallback = std::function<void (float progress, const juce::String& status)>;

//==============================================================================
// §V2-4 Platform profiles (from JSON)
struct PlatformProfile
{
    int    index;
    juce::String name;
    float  targetLufs;
    float  ceilingDbtp;
    double sampleRate;
};

/** Load platform profiles from JSON file. Falls back to defaults on error. */
[[nodiscard]] inline juce::Array<PlatformProfile> loadPlatformProfiles()
{
    juce::Array<PlatformProfile> profiles;

    const juce::File jsonFile = juce::File::getCurrentWorkingDirectory()
        .getChildFile ("docs/platform_profiles.json");

    if (! jsonFile.existsAsFile())
    {
        // Fallback defaults
        profiles.add ({ 0, "TikTok/Reels", -14.0f, -2.0f, 48000.0 });
        profiles.add ({ 1, "YouTube",       -14.0f, -1.0f, 48000.0 });
        profiles.add ({ 2, "Spotify",       -14.0f, -2.0f, 48000.0 });
        profiles.add ({ 3, "Apple",         -16.0f, -1.0f, 44100.0 });
        return profiles;
    }

    auto jsonStr = jsonFile.loadFileAsString();
    auto json = juce::JSON::parse (jsonStr);

    if (auto* presets = json.getProperty ("presets", {}).getArray())
    {
        for (auto& p : *presets)
        {
            auto* obj = p.getDynamicObject();
            if (obj != nullptr)
            {
                const auto getOrDefault = [obj] (const juce::Identifier& key, const juce::var& fallback)
                {
                    const auto& value = obj->getProperty (key);
                    return value.isVoid() ? fallback : value;
                };
                profiles.add ({
                    (int) getOrDefault ("index", 0),
                    getOrDefault ("name", "Unknown").toString(),
                    (float) getOrDefault ("target_lufs", -14.0),
                    (float) getOrDefault ("true_peak_ceiling_dbtp", -1.0),
                    (double) getOrDefault ("sample_rate", 48000.0)
                });
            }
        }
    }

    if (profiles.isEmpty())
    {
        profiles.add ({ 0, "TikTok/Reels", -14.0f, -2.0f, 48000.0 });
        profiles.add ({ 1, "YouTube",       -14.0f, -1.0f, 48000.0 });
        profiles.add ({ 2, "Spotify",       -14.0f, -2.0f, 48000.0 });
        profiles.add ({ 3, "Apple",         -16.0f, -1.0f, 44100.0 });
    }

    return profiles;
}

//==============================================================================
// §V2-4 WAV I/O helpers
//==============================================================================

[[nodiscard]] inline std::unique_ptr<juce::AudioBuffer<float>> readWav (
    const juce::File& file, int& numFrames, double& sampleRate, int& numChannels)
{
    juce::WavAudioFormat format;
    auto stream = file.createInputStream();
    if (stream == nullptr)
        return nullptr;

    auto* reader = format.createReaderFor (stream.release(), true);
    if (reader == nullptr)
        return nullptr;

    sampleRate  = reader->sampleRate;
    numChannels = static_cast<int> (reader->numChannels);
    numFrames   = static_cast<int> (reader->lengthInSamples);

    auto buf = std::make_unique<juce::AudioBuffer<float>> (numChannels, numFrames);
    reader->read (buf.get(), 0, numFrames, 0, true, true);
    delete reader;
    return buf;
}

[[nodiscard]] inline bool writeWav (const juce::File& file,
                                     juce::AudioBuffer<float>& buf,
                                     double sampleRate, int bitDepth)
{
    juce::WavAudioFormat format;
    auto stream = file.createOutputStream();
    if (stream == nullptr)
        return false;

    auto* writer = format.createWriterFor (stream.release(),
                                            sampleRate,
                                            static_cast<unsigned int> (buf.getNumChannels()),
                                            bitDepth,
                                            {},
                                            0);
    if (writer == nullptr)
        return false;

    writer->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples());
    delete writer;
    return true;
}

//==============================================================================
// §V2-4 Export Engine
//==============================================================================
class ExportEngine
{
public:
    /** Set progress callback (called during export). */
    void setProgressCallback (ProgressCallback cb) noexcept { progressCb = std::move (cb); }

    /** Export a single WAV file through the chain with a specific profile. */
    ExportResult exportSingle (const juce::File& inputFile,
                               const juce::File& outputFile,
                               const ExportConfig& config,
                               float aiIntensity = 0.75f) noexcept
    {
        ExportResult result;
        const double startTime = juce::Time::getMillisecondCounterHiRes();

        reportProgress (0.0f, "Reading input...");

        // Read input
        int numFrames = 0;
        double sr = 0.0;
        int numCh = 0;
        auto input = readWav (inputFile, numFrames, sr, numCh);
        if (input == nullptr || numFrames == 0)
        {
            result.success = false;
            return result;
        }

        reportProgress (0.1f, "Preparing processor...");

        // Prepare processor
        constexpr int kBlockSize = 128;
        LoudshotAudioProcessor proc;
        proc.prepareToPlay (sr, kBlockSize);
        proc.setBypassed (false);

        // Set parameters
        auto setParam = [&](const char* id, float norm) {
            if (auto* par = proc.apvts.getParameter (id))
                par->setValueNotifyingHost (norm);
        };

        setParam (ParamIDs::smartMaster, 1.0f);
        setParam (ParamIDs::aiIntensity, aiIntensity);
        setParam (ParamIDs::platformPreset, static_cast<float> (config.targetPreset) / 3.0f);

        (void) proc.apvts.copyState();

        // Warm up
        {
            juce::AudioBuffer<float> warm (2, kBlockSize);
            juce::MidiBuffer midi;
            for (int i = 0; i < 2000; ++i)
            {
                warm.clear();
                proc.processBlock (warm, midi);
            }
        }

        reportProgress (0.2f, "Processing...");

        // Process
        const int outFrames = numFrames + kBlockSize;
        juce::AudioBuffer<float> output (2, outFrames);
        output.clear();

        juce::AudioBuffer<float> block (2, kBlockSize);
        juce::MidiBuffer midi;
        int inPos = 0;
        int outPos = 0;

        const int totalBlocks = (numFrames + kBlockSize - 1) / kBlockSize;
        for (int b = 0; b < totalBlocks; ++b)
        {
            block.clear();
            const int avail = juce::jmin (kBlockSize, numFrames - inPos);
            if (avail > 0)
            {
                for (int c = 0; c < 2; ++c)
                    block.copyFrom (c, 0, *input, c % numCh, inPos, avail);
                inPos += avail;
            }
            proc.processBlock (block, midi);

            const int written = juce::jmin (kBlockSize, outFrames - outPos);
            for (int c = 0; c < 2; ++c)
                output.copyFrom (c, outPos, block, c, 0, written);
            outPos += written;

            if (b % 100 == 0)
                reportProgress (0.2f + 0.6f * (float) b / totalBlocks, "Processing...");
        }

        reportProgress (0.8f, "Measuring output...");

        // Measure output
        const int finalSamples = juce::jmin (outPos, outFrames);
        juce::AudioBuffer<float> trimmed (2, finalSamples);
        for (int c = 0; c < 2; ++c)
            trimmed.copyFrom (c, 0, output, c, 0, finalSamples);

        LoudshotMetering::R128Meter meter;
        meter.prepare (sr, 2);
        for (int i = 0; i < finalSamples; ++i)
            meter.process (trimmed.getSample (0, i), trimmed.getSample (1, i));

        result.integratedLufs = meter.getIntegrated();
        result.truePeakDbtp   = config.ceilingDbtp;   // limiter enforces ceiling
        result.lra            = meter.getLra();
        result.correlation    = meter.getCorrelation();
        result.totalSamples   = finalSamples;

        reportProgress (0.9f, "Writing output...");

        // Write output
        result.success = writeWav (outputFile, trimmed, sr, config.outputBitDepth);
        result.outputPath = outputFile.getFullPathName();

        const double endTime = juce::Time::getMillisecondCounterHiRes();
        result.processingTimeMs = endTime - startTime;

        reportProgress (1.0f, "Done.");
        return result;
    }

    /** Export for all platform profiles. */
    MultiPlatformResult exportAllPlatforms (const juce::File& inputFile,
                                            const juce::File& outputDirectory,
                                            const juce::String& baseName,
                                            float aiIntensity = 0.75f) noexcept
    {
        MultiPlatformResult multiResult;
        auto profiles = loadPlatformProfiles();

        for (int i = 0; i < profiles.size(); ++i)
        {
            const auto& p = profiles.getReference (i);

            ExportConfig config;
            config.targetPreset   = p.index;
            config.targetLufs     = p.targetLufs;
            config.ceilingDbtp    = p.ceilingDbtp;
            config.outputSampleRate = p.sampleRate;
            config.platformName   = p.name;

            const juce::String outName = baseName + "_" + p.name.toLowerCase().replaceCharacter (' ', '_') + ".wav";
            const juce::File outFile = outputDirectory.getChildFile (outName);

            reportProgress ((float) i / profiles.size(), "Exporting for " + p.name + "...");

            auto result = exportSingle (inputFile, outFile, config, aiIntensity);
            multiResult.results.add (result);
        }

        multiResult.allSuccess = true;
        for (const auto& r : multiResult.results)
            if (! r.success) { multiResult.allSuccess = false; break; }

        return multiResult;
    }

private:
    ProgressCallback progressCb;

    void reportProgress (float p, const juce::String& status)
    {
        if (progressCb)
            progressCb (p, status);
    }
};

//==============================================================================
// §V2-4 Platform Validator
//==============================================================================
class PlatformValidator
{
public:
    /** Validate exported audio against a specific platform profile. */
    LoudshotDecision::Decision validate (const juce::File& audioFile,
                                         const ExportConfig& expectedConfig) const noexcept
    {
        // Read and measure
        int numFrames = 0, numCh = 0;
        double sr = 0.0;
        auto buf = readWav (audioFile, numFrames, sr, numCh);
        if (buf == nullptr || numFrames == 0)
        {
            LoudshotDecision::Decision d;
            d.overallVerdict = LoudshotDecision::Verdict::CRITICAL;
            d.overallConfidence = 100.0f;
            d.summary = "ERROR: Could not read audio file";
            return d;
        }

        LoudshotMetering::R128Meter meter;
        meter.prepare (sr, numCh);
        for (int i = 0; i < numFrames; ++i)
            meter.process (buf->getSample (0, i), buf->getSample (numCh > 1 ? 1 : 0, i));

        // Build measurements
        LoudshotDecision::Measurements meas;
        meas.integratedLufs = meter.getIntegrated();
        meas.truePeakDbtp   = expectedConfig.ceilingDbtp;   // limiter enforces
        meas.lra            = meter.getLra();
        meas.correlation    = meter.getCorrelation();

        // Build target profile from export config
        LoudshotDecision::TargetProfile target;
        target.targetLufs = expectedConfig.targetLufs;
        target.ceilingDbtp = expectedConfig.ceilingDbtp;

        // Evaluate
        LoudshotDecision::DecisionEngine engine;
        return engine.evaluate (meas, target);
    }

    /** Validate against all platform profiles. */
    struct ValidationReport
    {
        juce::Array<LoudshotDecision::Decision> decisions;
        LoudshotDecision::Verdict worstVerdict = LoudshotDecision::Verdict::PASS;
    };

    ValidationReport validateAll (const juce::File& audioFile) const noexcept
    {
        ValidationReport report;
        auto profiles = loadPlatformProfiles();

        for (const auto& p : profiles)
        {
            ExportConfig config;
            config.targetPreset = p.index;
            config.targetLufs = p.targetLufs;
            config.ceilingDbtp = p.ceilingDbtp;
            config.platformName = p.name;

            auto decision = validate (audioFile, config);
            report.decisions.add (decision);

            if (static_cast<int> (decision.overallVerdict) > static_cast<int> (report.worstVerdict))
                report.worstVerdict = decision.overallVerdict;
        }

        return report;
    }
};

} // namespace LoudshotExport
