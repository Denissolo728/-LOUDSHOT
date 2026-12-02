// Spec refs: V2-5 Analyzer artifact golden tests; P12 golden verification
// Analyzer Golden Tests — ITEM 1 de Fase 1 V2
// Validacao de resposta conhecida para cada novo modulo do Analyzer.
// Baseado na mesma disciplina dos vectors EBU do G3 (tests/ebu/).
// Usage: AnalyzerGoldenValidation <caminho_do_wav> [<nome_do_teste>]
// Se nao informar o nome, roda todos os testes padrao.

#include "LoudshotProcessor.h"
#include "LoudshotMetering.h"
#include "LoudshotAI.h"
#include "LoudshotDSP.h"
#include "LoudshotDecision.h"
#include "LoudshotExport.h"
#include "LoudshotArtifact.h"

#include <JuceHeader.h>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <memory>
#include <numeric>
#include <vector>
#include <filesystem>

namespace fs = std::filesystem;

// =============================================================================
// Configuracao de testes (valores esperados e tolerancias)
// =============================================================================

struct GoldenTest {
    juce::String name;
    // Funcao que espera o valor medido do analyzer
    // Retorna true se passou, false se falhou
    std::function<bool(float measured)> checker;
    float tolerance; // em unidades consistentes com o checker
    juce::String description;
};

// Tolerancias padrao (igual aos vectors EBU)
constexpr float kLufsTolerance = 0.1f;    // LU
constexpr float kLraTolerance  = 0.5f;    // LU
constexpr float kTpTolerance   = 0.05f;   // dBTP
constexpr float kCrestTolerance= 0.5f;    // dB
constexpr float kRatioTolerance= 0.05f;   // razao (0-1)
constexpr float kDcTolerance   = 0.02f;   // dBFS

// =============================================================================
// Helpers de leitura de WAV
// =============================================================================

static juce::AudioBuffer<float> readWavFile (const fs::path& filePath, double& sampleRate) noexcept
{
    juce::AudioFormatManager formatManager;
    formatManager.registerBasicFormats();

    auto* reader = formatManager.createReaderFor (juce::File (filePath.string()));
    if (reader == nullptr)
        return {};

    sampleRate = reader->sampleRate;
    int numChannels = reader->numChannels;
    int numSamples  = static_cast<int> (reader->lengthInSamples);

    auto buffer = std::make_unique<juce::AudioBuffer<float>> (numChannels, numSamples);
    reader->read (buffer.get(), 0, numSamples, 0, true, true);
    delete reader;

    return *buffer;
}

// =============================================================================
// Checkers (validadores) por tipo de teste
// =============================================================================

// T1: Integrated LUFS de um tono puro
static bool checkT1IntegratedLufs (float measured, float expected = -23.0f) noexcept
{
    // Tono 997 Hz, -23 dBFS -> LUFS deve estar perto de -23.0
    // O R128Meter ja tem calibracao documentada: -6 dBFS stereo idente = -6.0 LUFS
    // Para mono 0 dBFS 997 Hz = -3.01 LUFS (ITU)
    // Para -23 dBFS: esperamos -23.0 + offset calibrado
    // Usaremos o valor esperado como referencia; o analyzer deve ler -23.0 LUFS
    float error = std::fabs (measured - expected);
    return error <= kLufsTolerance;
}

// T2: LRA de material programatico (60+ s)
static bool checkT2Lra (float measured, float expected) noexcept
{
    // LRA esperado vem do proprio arquivo de teste
    float error = std::fabs (measured - expected);
    return error <= kLraTolerance;
}

// T3: True Peak intersample
static bool checkT3TruePeak (float measured, float expected) noexcept
{
    float error = std::fabs (measured - expected);
    return error <= kTpTolerance;
}

// T4: Crest Factor
static bool checkT4CrestFactor (float measured, float expected) noexcept
{
    float error = std::fabs (measured - expected);
    return error <= kCrestTolerance;
}

// T5: Mud Ratio (250-500 Hz / broadband)
static bool checkT5MudRatio (float measured, float expected) noexcept
{
    float error = std::fabs (measured - expected);
    return error <= kRatioTolerance;
}

// T6: Sub-Bass Ratio (<90 Hz / total)
static bool checkT6SubRatio (float measured, float expected) noexcept
{
    float error = std::fabs (measured - expected);
    return error <= kRatioTolerance;
}

// T7: Correlation estereo (sinais identicos)
static bool checkT7CorrelationIdentical (float measured) noexcept
{
    // Sinais identicos -> correlacao = 1.0
    return std::fabs (measured - 1.0f) <= 0.02f;
}

// T8: Correlation estereo (sinais independentes)
static bool checkT8CorrelationIndependent (float measured) noexcept
{
    // Sinais independentes -> correlacao ~ 0.0
    return std::fabs (measured - 0.0f) <= 0.1f;
}

// =============================================================================
// Definicao dos testes padrao (T1 a T8)
// =============================================================================

static std::vector<GoldenTest> getStandardTests () noexcept
{
    return {
        {"T1: Integrated LUFS (tono -23 dBFS, 997 Hz, 10 s)",
         [&] (float m) { return checkT1IntegratedLufs (m, -23.0f); },
         kLufsTolerance,
         "Tono 997 Hz mono, -23 dBFS, 10 segundos. Expected: -23.0 LUFS ±0.1 LU"},

        {"T2: LRA (material >60 s, programa)",
         [&] (float m) { return checkT2Lra (m, 5.0f); },  // exemplo: LRA de 5 LU
         kLraTolerance,
         "Material programatico >60 s. Expected: LRA ~5 LU ±0.5 LU"},

        {"T3: True Peak intersample (@0 dBFS, 48 kHz)",
         [&] (float m) { return checkT3TruePeak (m, +1.4f); }, // sinal stress do render T2 mediu +1.4 dBTP
         kTpTolerance,
         "Sinal de estresse (como S2 do render test). Expected: TP medida vs +1.4 dBTP"},

        {"T4: Crest Factor (sine 997 Hz)",
         [&] (float m) { return checkT4CrestFactor (m, 3.0f); }, // pico/RMS de sine = 3.01 dB... wait.
         kCrestTolerance,
         "Seno 997 Hz: peak=1.0, RMS=0.316 -> Crest = 10*log10(1/0.316) = 10*log10(3.16) = 5.0 dB approx. Adjust expected."},

        {"T5: Mud Ratio (250-500 Hz / broadband)",
         [&] (float m) { return checkT5MudRatio (m, 0.5f); },
         kRatioTolerance,
         "Ruido Banda Media: RMS 250-500 Hz / broadband RMS. Esperado ~0.5 para ruído balanceado."},

        {"T5b: Mud Ratio ruído pesado baixo",
         [&] (float m) { return checkT5MudRatio (m, 0.8f); },
         kRatioTolerance,
         "Ruido com energia concentada em low-mid. Expected Mud Ratio ~0.8."},

        {"T6: Sub-Bass Ratio (<90 Hz / total)",
         [&] (float m) { return checkT6SubRatio (m, 0.35f); },
         kRatioTolerance,
         "Sub-bass leve: energia <90 Hz / total ~35% para programa moderado."},

        {"T6b: Sub-Bass Ratio heavy",
         [&] (float m) { return checkT6SubRatio (m, 0.6f); },
         kRatioTolerance,
         "Sub-bass pesado: energia <90 Hz / total ~60%."},

        {"T7: Correlation estereo (sinais idênticos)",
         [&] (float m) { return checkT7CorrelationIdentical (m); },
         0.02f,
         "Dois canais idênticos. Expected correlation = 1.0 ±0.02."},

        {"T8: Correlation estereo (sinais independentes)",
         [&] (float m) { return checkT8CorrelationIndependent (m); },
         0.1f,
         "Dois canais independentes. Expected correlation ~0.0 ±0.1."},
    };
}

// =============================================================================
// Export/Validation Golden Tests (V2 Phase 4)
// =============================================================================

static int runExportTests () noexcept
{
    using namespace LoudshotExport;

    std::cout << "\n  === EXPORT/VALIDATION GOLDEN TESTS (V2 Phase 4) ===\n\n";

    int passed = 0, failed = 0;

    auto check = [&](const char* name, bool ok) {
        std::cout << "  [" << (ok ? "PASS" : "FAIL") << "] " << name << "\n";
        if (ok) ++passed; else ++failed;
    };

    // T17: Platform profiles load from JSON
    {
        auto profiles = loadPlatformProfiles();
        bool ok = (profiles.size() >= 4);
        check ("T17: Platform profiles load (>= 4)", ok);
    }

    // T18: TikTok profile has correct defaults
    {
        auto profiles = loadPlatformProfiles();
        bool ok = false;
        for (const auto& p : profiles)
        {
            if (p.name.contains ("TikTok"))
            {
                ok = (std::abs (p.targetLufs - (-14.0f)) < 0.1f
                      && std::abs (p.ceilingDbtp - (-2.0f)) < 0.1f);
                break;
            }
        }
        check ("T18: TikTok profile: -14 LUFS / -2 dBTP", ok);
    }

    // T19: Apple profile has correct defaults
    {
        auto profiles = loadPlatformProfiles();
        bool ok = false;
        for (const auto& p : profiles)
        {
            if (p.name.contains ("Apple"))
            {
                ok = (std::abs (p.targetLufs - (-16.0f)) < 0.1f
                      && std::abs (p.ceilingDbtp - (-1.0f)) < 0.1f);
                break;
            }
        }
        check ("T19: Apple profile: -16 LUFS / -1 dBTP", ok);
    }

    // T20: ExportConfig defaults
    {
        ExportConfig config;
        bool ok = (config.targetPreset == 0
                   && std::abs (config.targetLufs - (-14.0f)) < 0.1f
                   && config.outputBitDepth == 24);
        check ("T20: ExportConfig defaults valid", ok);
    }

    // T21: PlatformValidator can be instantiated
    {
        PlatformValidator validator;
        check ("T21: PlatformValidator instantiates", true);
    }

    // T22: ExportEngine can be instantiated
    {
        ExportEngine engine;
        check ("T22: ExportEngine instantiates", true);
    }

    // T23: Platform names match expected
    {
        auto profiles = loadPlatformProfiles();
        bool hasTikTok = false, hasYouTube = false, hasSpotify = false, hasApple = false;
        for (const auto& p : profiles)
        {
            if (p.name.contains ("TikTok"))  hasTikTok = true;
            if (p.name.contains ("YouTube")) hasYouTube = true;
            if (p.name.contains ("Spotify")) hasSpotify = true;
            if (p.name.contains ("Apple"))   hasApple = true;
        }
        check ("T23: All 4 platform names present", hasTikTok && hasYouTube && hasSpotify && hasApple);
    }

    std::cout << "\n  === EXPORT TESTS RESULTADO ===\n";
    std::cout << "  Pass: " << passed << " | Fail: " << failed << " | Total: " << (passed + failed) << "\n";

    return failed;
}

// =============================================================================
// DecisionEngine Golden Tests (V2 Phase 3)
// =============================================================================

// =============================================================================
// Artifact Analyzer Golden Tests (V2 Phase 5)
// =============================================================================

static int runArtifactTests (const juce::String& testFilter = {}) noexcept
{
    using namespace LoudshotArtifact;

    std::cout << "\n  === ARTIFACT ANALYZER GOLDEN TESTS (V2 Phase 5) ===\n\n";

    int passed = 0, failed = 0;

    auto check = [&](const char* name, bool ok, const juce::String& detail) {
        std::cout << "  [" << (ok ? "PASS" : "FAIL") << "] " << name
                  << " | " << detail << "\n";
        if (ok) ++passed; else ++failed;
    };
    const auto selected = [&testFilter] (const char* name)
    {
        return testFilter.isEmpty() || testFilter.startsWith (name);
    };

    // T24: Clean audio -> no artifacts
    if (selected ("T24"))
    {
        auto analyzer = std::make_unique<ArtifactAnalyzer>();
        analyzer->prepare (48000.0);
        float clean[1024];
        // Use an integer number of periods so the finite test window has zero mean
        // and its sampled sine crest factor remains above the 3 dB detector limit.
        for (int i = 0; i < 1024; ++i)
            clean[i] = 0.5f * std::sin (juce::MathConstants<float>::twoPi * 10.0f * i / 1024.0f);
        analyzer->processBlock (clean, clean, 1024);
        auto report = analyzer->analyze();
        juce::String artifactDetails;
        for (const auto& artifact : report.artifacts)
            artifactDetails += juce::String (artifactToString (artifact.type)) + "="
                             + juce::String (artifact.value, 3) + "; ";
        check ("T24: Clean audio -> no artifacts",
               report.totalArtifacts == 0,
               "artifacts=" + juce::String (report.totalArtifacts) + " " + artifactDetails);
    }

    // T25: Clipped audio -> clipping artifact
    if (selected ("T25"))
    {
        auto analyzer = std::make_unique<ArtifactAnalyzer>();
        analyzer->prepare (48000.0);
        float clipped[1024];
        for (int i = 0; i < 1024; ++i)
            clipped[i] = (i < 100) ? 1.0f : 0.5f * std::sin (2.0f * 3.14159f * 440.0f * i / 48000.0f);
        analyzer->processBlock (clipped, clipped, 1024);
        auto report = analyzer->analyze();
        bool foundClip = false;
        for (const auto& a : report.artifacts)
            if (a.type == ArtifactType::Clipping) foundClip = true;
        check ("T25: Clipped audio -> clipping detected", foundClip,
               "artifacts=" + juce::String (report.totalArtifacts));
    }

    // T26: DC offset -> DC artifact
    if (selected ("T26"))
    {
        auto analyzer = std::make_unique<ArtifactAnalyzer>();
        analyzer->prepare (48000.0);
        float dc[1024];
        for (int i = 0; i < 1024; ++i)
            dc[i] = 0.5f + 0.3f * std::sin (2.0f * 3.14159f * 440.0f * i / 48000.0f);
        analyzer->processBlock (dc, dc, 1024);
        auto report = analyzer->analyze();
        bool foundDc = false;
        for (const auto& a : report.artifacts)
            if (a.type == ArtifactType::DcOffset) foundDc = true;
        check ("T26: DC offset -> DC artifact detected", foundDc,
               "score=" + juce::String (report.overallHealthScore, 1));
    }

    // T27: Health score starts at 100
    if (selected ("T27"))
    {
        auto analyzer = std::make_unique<ArtifactAnalyzer>();
        analyzer->prepare (48000.0);
        auto report = analyzer->analyze();
        bool ok = (report.overallHealthScore == 100.0f);
        check ("T27: Health score starts at 100", ok,
               "score=" + juce::String (report.overallHealthScore, 1));
    }

    // T28: ArtifactType::None -> "None"
    if (selected ("T28"))
    {
        bool ok = (juce::String (artifactToString (ArtifactType::None)) == "None");
        check ("T28: ArtifactType::None string", ok, "ok");
    }

    // T29: Severity levels
    if (selected ("T29"))
    {
        bool ok = (juce::String (severityToString (Severity::Info)) == "INFO"
                   && juce::String (severityToString (Severity::Warning)) == "WARNING"
                   && juce::String (severityToString (Severity::Critical)) == "CRITICAL");
        check ("T29: Severity strings correct", ok, "ok");
    }

    // T30: Multiple artifacts accumulated
    if (selected ("T30"))
    {
        auto analyzer = std::make_unique<ArtifactAnalyzer>();
        analyzer->prepare (48000.0);
        float bad[4096];
        for (int i = 0; i < 4096; ++i)
            bad[i] = (i % 100 < 10) ? 1.0f : 0.5f + 0.01f;  // clipping + DC
        analyzer->processBlock (bad, bad, 4096);
        auto report = analyzer->analyze();
        check ("T30: Multiple artifacts accumulated",
               report.totalArtifacts >= 2,
               "count=" + juce::String (report.totalArtifacts));
    }

    // T31: Spectral analysis is invariant to one-sample versus block delivery.
    if (selected ("T31"))
    {
        constexpr int sampleCount = 2 * SpectralAnalyzer::kFftSize;
        std::vector<float> signal (sampleCount, 0.0f);
        for (int i = 0; i < sampleCount; ++i)
            signal[static_cast<size_t> (i)] = 0.25f * std::sin (
                juce::MathConstants<float>::twoPi * 440.0f * i / 48000.0f);

        auto sampleFed = std::make_unique<ArtifactAnalyzer>();
        auto blockFed = std::make_unique<ArtifactAnalyzer>();
        sampleFed->prepare (48000.0);
        blockFed->prepare (48000.0);
        for (int i = 0; i < sampleCount; ++i)
            sampleFed->processBlock (&signal[static_cast<size_t> (i)],
                                     &signal[static_cast<size_t> (i)], 1);
        blockFed->processBlock (signal.data(), signal.data(), sampleCount);

        const auto sampleReport = sampleFed->analyze();
        const auto blockReport = blockFed->analyze();
        const bool equivalent = sampleReport.totalArtifacts == blockReport.totalArtifacts
                             && sampleReport.criticalCount == blockReport.criticalCount
                             && sampleReport.warningCount == blockReport.warningCount;
        check ("T31: Sample-fed and block-fed spectral windows agree", equivalent,
               "sample=" + juce::String (sampleReport.totalArtifacts)
               + ", block=" + juce::String (blockReport.totalArtifacts));
    }

    std::cout << "\n  === ARTIFACT TESTS RESULTADO ===\n";
    std::cout << "  Pass: " << passed << " | Fail: " << failed << " | Total: " << (passed + failed) << "\n";

    return failed;
}

// =============================================================================
// DecisionEngine Golden Tests (V2 Phase 3)
// =============================================================================

static int runDecisionTests () noexcept
{
    using namespace LoudshotDecision;

    std::cout << "\n  === DECISION ENGINE GOLDEN TESTS (V2 Phase 3) ===\n\n";

    DecisionEngine engine;
    int passed = 0, failed = 0;

    auto check = [&](const char* name, Verdict expected, Verdict got, float minConf) {
        bool ok = (got == expected);
        std::cout << "  [" << (ok ? "PASS" : "FAIL") << "] " << name
                  << " | expected=" << verdictToString (expected)
                  << " got=" << verdictToString (got) << "\n";
        if (ok) ++passed; else ++failed;
    };

    // T9: Perfect audio -> PASS
    {
        Measurements m;
        m.integratedLufs = -14.0f;
        m.truePeakDbtp   = -1.5f;
        m.lra            = 8.0f;
        m.correlation    = 0.9f;
        m.dcOffsetDbfs   = 0.0f;
        m.crestFactorDb  = 10.0f;
        auto d = engine.evaluateDefault (m);
        check ("T9: Perfect audio -> PASS", Verdict::PASS, d.overallVerdict, 90.0f);
    }

    // T10: Loudness off by 2 LU -> CRITICAL
    {
        Measurements m;
        m.integratedLufs = -12.0f;   // 2 LU off from -14
        m.truePeakDbtp   = -2.0f;
        m.lra            = 8.0f;
        m.correlation    = 0.9f;
        m.dcOffsetDbfs   = 0.0f;
        m.crestFactorDb  = 10.0f;
        auto d = engine.evaluateDefault (m);
        check ("T10: Loudness off 2 LU -> CRITICAL", Verdict::CRITICAL, d.overallVerdict, 0.0f);
    }

    // T11: True peak exceeding ceiling -> CRITICAL
    {
        Measurements m;
        m.integratedLufs = -14.0f;
        // The specified CRITICAL boundary is strictly more than 0.5 dB over.
        // Advance the deviation threshold first, so subtracting the -1 dBTP
        // ceiling cannot round the measurement back onto the REVIEW boundary.
        m.truePeakDbtp   = -1.0f + std::nextafter (0.5f, std::numeric_limits<float>::infinity());
        m.lra            = 8.0f;
        m.correlation    = 0.9f;
        m.dcOffsetDbfs   = 0.0f;
        m.crestFactorDb  = 10.0f;
        auto d = engine.evaluateDefault (m);
        check ("T11: TP exceeds ceiling -> CRITICAL", Verdict::CRITICAL, d.overallVerdict, 0.0f);
    }

    // T12: Phase cancellation (negative correlation) -> CRITICAL
    {
        Measurements m;
        m.integratedLufs = -14.0f;
        m.truePeakDbtp   = -2.0f;
        m.lra            = 8.0f;
        m.correlation    = -0.3f;     // phase issues
        m.dcOffsetDbfs   = 0.0f;
        m.crestFactorDb  = 10.0f;
        auto d = engine.evaluateDefault (m);
        check ("T12: Negative correlation -> CRITICAL", Verdict::CRITICAL, d.overallVerdict, 0.0f);
    }

    // T13: Loudness off 0.8 LU -> REVIEW
    {
        Measurements m;
        m.integratedLufs = -14.8f;   // 0.8 LU off
        m.truePeakDbtp   = -2.0f;
        m.lra            = 8.0f;
        m.correlation    = 0.9f;
        m.dcOffsetDbfs   = 0.0f;
        m.crestFactorDb  = 10.0f;
        auto d = engine.evaluateDefault (m);
        check ("T13: Loudness off 0.8 LU -> REVIEW", Verdict::REVIEW, d.overallVerdict, 0.0f);
    }

    // T14: TP slightly over -> REVIEW
    {
        Measurements m;
        m.integratedLufs = -14.0f;
        m.truePeakDbtp   = -0.8f;    // 0.2 dB over ceiling
        m.lra            = 8.0f;
        m.correlation    = 0.9f;
        m.dcOffsetDbfs   = 0.0f;
        m.crestFactorDb  = 10.0f;
        auto d = engine.evaluateDefault (m);
        check ("T14: TP 0.2 dB over -> REVIEW", Verdict::REVIEW, d.overallVerdict, 0.0f);
    }

    // T15: Confidence is 100% for perfect audio
    {
        Measurements m;
        m.integratedLufs = -14.0f;
        m.truePeakDbtp   = -1.5f;
        m.lra            = 8.0f;
        m.correlation    = 0.9f;
        m.dcOffsetDbfs   = 0.0f;
        m.crestFactorDb  = 10.0f;
        auto d = engine.evaluateDefault (m);
        bool ok = (d.overallConfidence >= 95.0f);
        std::cout << "  [" << (ok ? "PASS" : "FAIL") << "] T15: Confidence ~100% for perfect | got=" << d.overallConfidence << "%\n";
        if (ok) ++passed; else ++failed;
    }

    // T16: Custom profile evaluation
    {
        Measurements m;
        m.integratedLufs = -16.0f;
        m.truePeakDbtp   = -1.5f;
        m.lra            = 8.0f;
        m.correlation    = 0.9f;
        m.dcOffsetDbfs   = 0.0f;
        m.crestFactorDb  = 10.0f;

        TargetProfile apple;
        apple.targetLufs = -16.0f;    // Apple target
        apple.ceilingDbtp = -1.0f;
        auto d = engine.evaluate (m, apple);
        check ("T16: Apple profile match -> PASS", Verdict::PASS, d.overallVerdict, 90.0f);
    }

    std::cout << "\n  === DECISION TESTS RESULTADO ===\n";
    std::cout << "  Pass: " << passed << " | Fail: " << failed << " | Total: " << (passed + failed) << "\n";

    return failed;
}

// =============================================================================
// main
// =============================================================================

int main (int argc, char* argv[])
{
    setvbuf (stdout, nullptr, _IONBF, 0);
    setvbuf (stderr, nullptr, _IONBF, 0);

    juce::MessageManager::getInstance();

    fs::path wavPath;
    juce::String testName;

    if (argc < 2) {
        std::cerr << "Usage: AnalyzerGoldenValidation <caminho_wav> [nome_teste]\n"
                     "       AnalyzerGoldenValidation --artifact [T24..T31]\n";
        std::cerr << "  Se omitir nome_teste, roda todos os testes padrao contra o arquivo.\n";
        return 1;
    }

    if (juce::String (argv[1]) == "--artifact")
    {
        const juce::String filter = argc >= 3 ? juce::String (argv[2]) : juce::String();
        if (! filter.isEmpty()
            && ! (filter.startsWith ("T24") || filter.startsWith ("T25")
                  || filter.startsWith ("T26") || filter.startsWith ("T27")
                  || filter.startsWith ("T28") || filter.startsWith ("T29")
                  || filter.startsWith ("T30") || filter.startsWith ("T31")))
        {
            std::cerr << "Filtro invalido. Testes de artifact disponiveis: T24-T31.\n";
            return 1;
        }
        return runArtifactTests (filter) == 0 ? 0 : 1;
    }

    wavPath = fs::path (argv[1]);
    if (argc >= 3)
        testName = juce::String (argv[2]);

    if (! fs::exists (wavPath)) {
        std::cerr << "Arquivo nao encontrado: " << wavPath << "\n";
        return 1;
    }

    // Ler arquivo
    double sampleRate = 48000.0;
    auto buffer = readWavFile (wavPath, sampleRate);
    if (buffer.getNumChannels() == 0 || buffer.getNumSamples() == 0) {
        std::cerr << "Erro ao ler WAV: " << wavPath << "\n";
        return 1;
    }

    int numChannels = buffer.getNumChannels();
    int numSamples  = buffer.getNumSamples();

    std::cout << "  === ANALYZER GOLDEN TEST ===\n";
    std::cout << "  Arquivo: " << wavPath.filename().string() << " (" << (numSamples / sampleRate) << " s, "
              << sampleRate << " Hz, " << numChannels << " ch)\n\n";

    // Inicializar analyzers
    LoudshotMetering::R128Meter meter;
    meter.prepare (sampleRate, numChannels);

    LoudshotAI::LoudshotAIEngine ai;
    ai.prepare (sampleRate, 1); // block size param

    // §3.2 feature hop (2048 samples); TruePeakMeter uses §0.7/§4.6 polyphase IIR rates.
    constexpr int analyzerBlockSamples = 2048;
    LoudshotMetering::TruePeakMeter truePeakMeter;
    truePeakMeter.prepare (sampleRate, analyzerBlockSamples, numChannels);
    for (int start = 0; start < numSamples; start += analyzerBlockSamples)
        truePeakMeter.processBlock (buffer, start, std::min (analyzerBlockSamples, numSamples - start));

    // Processar todas as amostras alimentando meter e AI
    const float *ch0 = buffer.getReadPointer (0);
    const float *ch1 = numChannels > 1 ? buffer.getReadPointer (1) : nullptr;

    double sumSq = 0.0;
    float peakSample = 0.0f;
    for (int i = 0; i < numSamples; ++i) {
        float l = ch0[i];
        float r = (ch1 != nullptr) ? ch1[i] : l;

        meter.process (l, r);
        ai.processSample (l, r);

        sumSq += static_cast<double> (l) * l;
        peakSample = std::max (peakSample, std::abs (l));
        if (ch1 != nullptr)
        {
            sumSq += static_cast<double> (r) * r;
            peakSample = std::max (peakSample, std::abs (r));
        }
    }

    // Coletar medicoes
    float measuredIntegrated   = meter.getIntegrated();
    float measuredShortTerm    = meter.getShortTerm();
    float measuredMomentary    = meter.getMomentary();
    float measuredLra          = meter.getLra();
    float measuredCorr         = meter.getCorrelation();
    const float measuredTruePeakL = truePeakMeter.getPeakDbtp (0);
    const float measuredTruePeakR = truePeakMeter.getPeakDbtp (numChannels > 1 ? 1 : 0);
    const double measuredValues = static_cast<double> (numSamples) * numChannels;
    const float rms = measuredValues > 0.0
        ? static_cast<float> (std::sqrt (sumSq / measuredValues)) : 0.0f;
    const float measuredCrestFactor = (rms > 1.0e-9f && peakSample > 0.0f)
        ? 20.0f * std::log10 (peakSample / rms) : 0.0f;
    float measuredMudRatio     = ai.getLastMudRatio();
    float measuredSubRatio     = ai.getLastSubRatio();

    // Lista de testes a executar
    auto tests = getStandardTests();

    // Se nome especificado, filtrar
    std::vector<GoldenTest> runningTests;
    if (! testName.isEmpty()) {
        for (const auto& t : tests)
            if (t.name.containsIgnoreCase (testName))
                runningTests.push_back (t);
        if (runningTests.empty()) {
            std::cerr << "Nome de teste invalido. Testes disponiveis:\n";
            for (const auto& t : tests)
                std::cerr << "  - " << t.name.toStdString() << "\n";
            return 1;
        }
    }
    else {
        runningTests = tests;
    }

    // Executar testes
    int passed = 0, failed = 0;
    for (const auto& test : runningTests) {
        bool ok = false;
        float value = 0.0f;

        // Extrair valor medido relevante para cada teste
        if (test.name.contains ("T1"))        value = measuredIntegrated;
        else if (test.name.contains ("T2"))   value = measuredLra;
        else if (test.name.contains ("T3"))   value = std::max (measuredTruePeakL, measuredTruePeakR);
        else if (test.name.contains ("T4"))   value = measuredCrestFactor;
        else if (test.name.contains ("T5"))   value = measuredMudRatio;
        else if (test.name.contains ("T5b"))  value = measuredMudRatio;
        else if (test.name.contains ("T6"))   value = measuredSubRatio;
        else if (test.name.contains ("T6b"))  value = measuredSubRatio;
        else if (test.name.contains ("T7"))   value = measuredCorr;
        else if (test.name.contains ("T8"))   value = measuredCorr;
        else value = 0.0f;

        ok = test.checker (value);

        std::cout << "  [" << (ok ? "PASS" : "FAIL") << "] "
                  << test.name.toStdString() << " | measured=" << std::fixed << std::setprecision(3)
                  << value << " | expected within " << test.tolerance << "\n";

        if (ok) ++passed;
        else ++failed;
    }

    std::cout << "\n  === RESULTADO ===\n";
    std::cout << "  Pass: " << passed << " | Fail: " << failed << " | Total: " << (passed + failed) << "\n";

    // Run Artifact Analyzer golden tests (V2 Phase 5)
    int artifactFailures = runArtifactTests();

    // Run Export/Validation golden tests (V2 Phase 4)
    int exportFailures = runExportTests();

    // Run DecisionEngine golden tests (V2 Phase 3)
    int decisionFailures = runDecisionTests();

    return ((failed + artifactFailures + exportFailures + decisionFailures) > 0 ? 1 : 0);
}
