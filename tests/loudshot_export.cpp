// Loudshot Export Tool — V2 Phase 4 (Distribution)
// Exports audio through the chain for one or all platform profiles.
// Usage:
//   LoudshotExport <input.wav> <output_dir> [--all | --platform <name>]
//   LoudshotExport input.wav ./output --all
//   LoudshotExport input.wav ./output --platform TikTok
//   LoudshotExport input.wav ./output (default: TikTok)

#include "LoudshotExport.h"
#include "LoudshotDecision.h"

#include <JuceHeader.h>
#include <cstdio>
#include <cstdlib>

namespace
{

struct CmdLine {
    juce::String inputFile;
    juce::String outputDir;
    bool         exportAll = false;
    juce::String platformName;
    bool         help = false;
    bool         validate = false;
};

CmdLine parseCmdLine (int argc, char** argv)
{
    CmdLine cmd;
    for (int i = 1; i < argc; ++i)
    {
        juce::String arg = juce::String (argv[i]);
        if (arg == "-h" || arg == "--help")
        {
            cmd.help = true;
        }
        else if (arg == "--all")
        {
            cmd.exportAll = true;
        }
        else if (arg == "--platform" && i + 1 < argc)
        {
            cmd.platformName = juce::String (argv[++i]);
        }
        else if (arg == "--validate")
        {
            cmd.validate = true;
        }
        else if (cmd.inputFile.isEmpty())
        {
            cmd.inputFile = arg;
        }
        else if (cmd.outputDir.isEmpty())
        {
            cmd.outputDir = arg;
        }
    }
    return cmd;
}

void printProgress (float progress, const juce::String& status)
{
    std::fprintf (stdout, "\r  [%3.0f%%] %s", progress * 100.0f, status.toRawUTF8());
    if (progress >= 1.0f)
        std::fprintf (stdout, "\n");
}

} // namespace

int main (int argc, char* argv[])
{
    setvbuf (stdout, nullptr, _IONBF, 0);
    setvbuf (stderr, nullptr, _IONBF, 0);

    juce::MessageManager::getInstance();

    CmdLine cmd = parseCmdLine (argc, argv);

    if (cmd.help || argc < 3)
    {
        std::fprintf (stdout,
            "LOUDSHOT Export Tool — V2 Phase 4 (Distribution)\n\n"
            "Usage:\n"
            "  LoudshotExport <input.wav> <output_dir> [options]\n\n"
            "Options:\n"
            "  --all                    Export for all platform profiles\n"
            "  --platform <name>        Export for specific platform (TikTok, YouTube, Spotify, Apple)\n"
            "  --validate               Validate output after export\n"
            "  -h, --help               Show this help\n\n"
            "Examples:\n"
            "  LoudshotExport song.wav ./output --all\n"
            "  LoudshotExport song.wav ./output --platform TikTok --validate\n"
            "  LoudshotExport song.wav ./output (default: TikTok)\n\n"
            "Output files: <output_dir>/<basename>_<platform>.wav\n"
        );
        return 0;
    }

    const juce::File inputFile (cmd.inputFile);
    if (! inputFile.existsAsFile())
    {
        std::fprintf (stderr, "ERROR: input file not found: %s\n", cmd.inputFile.toRawUTF8());
        return 1;
    }

    const juce::File outputDir (cmd.outputDir);
    if (! outputDir.isDirectory() && ! outputDir.createDirectory())
    {
        std::fprintf (stderr, "ERROR: cannot create output directory: %s\n", cmd.outputDir.toRawUTF8());
        return 1;
    }

    const juce::String baseName = inputFile.getFileNameWithoutExtension();

    // Set up export engine with progress callback
    LoudshotExport::ExportEngine engine;
    engine.setProgressCallback (printProgress);

    std::fprintf (stdout, "\n  === LOUDSHOT EXPORT (V2 Phase 4) ===\n\n");
    std::fprintf (stdout, "  Input: %s\n", inputFile.getFullPathName().toRawUTF8());
    std::fprintf (stdout, "  Output: %s\n\n", outputDir.getFullPathName().toRawUTF8());

    if (cmd.exportAll)
    {
        // Export for all platforms
        std::fprintf (stdout, "  Mode: ALL PLATFORMS\n\n");
        auto multiResult = engine.exportAllPlatforms (inputFile, outputDir, baseName);

        int idx = 0;
        for (const auto& r : multiResult.results)
        {
            auto profiles = LoudshotExport::loadPlatformProfiles();
            juce::String platformName = (idx < profiles.size()) ? profiles.getReference (idx).name : "Unknown";

            std::fprintf (stdout, "  [%s] %s\n", r.success ? "OK" : "FAIL", platformName.toRawUTF8());
            if (r.success)
            {
                std::fprintf (stdout, "    LUFS: %.2f | TP: %.2f dBTP | LRA: %.1f LU | Corr: %.3f\n",
                              r.integratedLufs, r.truePeakDbtp, r.lra, r.correlation);
                std::fprintf (stdout, "    File: %s (%.0f ms)\n", r.outputPath.toRawUTF8(), r.processingTimeMs);
            }
            ++idx;
        }

        std::fprintf (stdout, "\n  Result: %s (%d/%d succeeded)\n",
                      multiResult.allSuccess ? "ALL PASS" : "SOME FAILED",
                      multiResult.results.size(),
                      multiResult.results.size());
    }
    else
    {
        // Single platform export
        juce::String platform = cmd.platformName.isEmpty() ? "TikTok" : cmd.platformName;
        auto profiles = LoudshotExport::loadPlatformProfiles();

        int profileIdx = 0;
        for (int i = 0; i < profiles.size(); ++i)
        {
            if (profiles.getReference (i).name.toLowerCase().contains (platform.toLowerCase()))
            {
                profileIdx = i;
                break;
            }
        }

        const auto& profile = profiles.getReference (profileIdx);
        std::fprintf (stdout, "  Mode: SINGLE PLATFORM (%s)\n\n", profile.name.toRawUTF8());

        LoudshotExport::ExportConfig config;
        config.targetPreset   = profile.index;
        config.targetLufs     = profile.targetLufs;
        config.ceilingDbtp    = profile.ceilingDbtp;
        config.outputSampleRate = profile.sampleRate;
        config.platformName   = profile.name;

        const juce::String outName = baseName + "_" + profile.name.toLowerCase().replaceCharacter (' ', '_') + ".wav";
        const juce::File outFile = outputDir.getChildFile (outName);

        auto result = engine.exportSingle (inputFile, outFile, config);

        std::fprintf (stdout, "\n  [%s] %s\n", result.success ? "OK" : "FAIL", profile.name.toRawUTF8());
        if (result.success)
        {
            std::fprintf (stdout, "    LUFS: %.2f | TP: %.2f dBTP | LRA: %.1f LU | Corr: %.3f\n",
                          result.integratedLufs, result.truePeakDbtp, result.lra, result.correlation);
            std::fprintf (stdout, "    File: %s (%.0f ms)\n", result.outputPath.toRawUTF8(), result.processingTimeMs);
        }

        // Validate if requested
        if (cmd.validate && result.success)
        {
            std::fprintf (stdout, "\n  --- VALIDATION ---\n");
            LoudshotExport::PlatformValidator validator;
            auto decision = validator.validate (outFile, config);

            std::fprintf (stdout, "  Verdict:    %s\n", LoudshotDecision::verdictToString (decision.overallVerdict));
            std::fprintf (stdout, "  Confidence: %.1f%%\n", decision.overallConfidence);

            for (const auto& rule : decision.ruleResults)
            {
                std::fprintf (stdout, "    [%s] %s (dev: %.3f, conf: %.1f%%)\n",
                              LoudshotDecision::verdictToString (rule.verdict),
                              rule.description,
                              rule.deviation,
                              rule.confidence);
            }
        }
    }

    std::fprintf (stdout, "\n  === EXPORT COMPLETE ===\n\n");
    return 0;
}
