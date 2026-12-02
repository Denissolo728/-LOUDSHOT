// Spec refs: V2 Phase 5 (AI Artifact Analysis — spectral anomaly detection)
// Artifact analyzer: detects clipping, distortion, encoding artifacts, phase issues.
// Uses JUCE FFT spectral analysis to identify anomalies in the audio signal.
#pragma once

#include "LoudshotDSP.h"
#include "LoudshotMetering.h"

#include <JuceHeader.h>
#include <algorithm>
#include <array>
#include <cmath>

namespace LoudshotArtifact
{

//==============================================================================
// §V2-5 Artifact types
enum class ArtifactType : int
{
    None              = 0,
    Clipping          = 1,    // Samples at/near 0 dBFS
    InterSampleClip   = 2,    // True peak > 0 dBFS
    DcOffset          = 3,    // Significant DC bias
    PhaseIssue        = 4,    // Low stereo correlation
    SpectralHole      = 5,    // Unnatural frequency gap
    SpectralSpike     = 6,    // Unnatural frequency peak
    EncodingArtifact  = 7,    // Codec-like spectral signature
    OverCompressed    = 8,    // Dynamic range too low
    Resonance         = 9     // Narrow-band resonance
};

[[nodiscard]] inline const char* artifactToString (ArtifactType t) noexcept
{
    switch (t)
    {
        case ArtifactType::None:             return "None";
        case ArtifactType::Clipping:         return "Clipping";
        case ArtifactType::InterSampleClip:  return "Inter-Sample Clip";
        case ArtifactType::DcOffset:         return "DC Offset";
        case ArtifactType::PhaseIssue:       return "Phase Issue";
        case ArtifactType::SpectralHole:     return "Spectral Hole";
        case ArtifactType::SpectralSpike:    return "Spectral Spike";
        case ArtifactType::EncodingArtifact: return "Encoding Artifact";
        case ArtifactType::OverCompressed:   return "Over-Compressed";
        case ArtifactType::Resonance:        return "Resonance";
    }
    return "Unknown";
}

//==============================================================================
// §V2-5 Severity levels
enum class Severity : int
{
    Info     = 0,   // Notable but acceptable
    Warning  = 1,   // May need attention
    Critical = 2    // Must fix before distribution
};

[[nodiscard]] inline const char* severityToString (Severity s) noexcept
{
    switch (s)
    {
        case Severity::Info:     return "INFO";
        case Severity::Warning:  return "WARNING";
        case Severity::Critical: return "CRITICAL";
    }
    return "UNKNOWN";
}

//==============================================================================
// §V2-5 Single artifact detection
struct Artifact
{
    ArtifactType type       = ArtifactType::None;
    Severity     severity   = Severity::Info;
    float        confidence = 0.0f;     // 0–100%
    float        value      = 0.0f;     // Measured value (units vary)
    float        threshold  = 0.0f;     // Threshold that was exceeded
    int          frameIndex = -1;       // Sample/frame where detected (-1 = global)
    juce::String description;
};

//==============================================================================
// §V2-5 Full analysis report
struct ArtifactReport
{
    juce::Array<Artifact> artifacts;
    int totalArtifacts   = 0;
    int criticalCount    = 0;
    int warningCount     = 0;
    Severity worstSeverity = Severity::Info;
    float overallHealthScore = 100.0f;   // 0–100, lower = more issues
};

//==============================================================================
// §V2-5 FFT helper (Hann window, magnitude spectrum)
class SpectralAnalyzer
{
public:
    static constexpr int kFftSize = 4096;
    static constexpr int kSpectrumBins = kFftSize / 2;

    SpectralAnalyzer() : fft (12) {} // 2^12 = §V2-5's 4096-point spectral window

    void prepare (double fs) noexcept
    {
        sampleRate = fs;
        for (int i = 0; i < kFftSize; ++i)
            window[i] = static_cast<float> (0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi
                                                                   * (double) i / (double) (kFftSize - 1)));
    }

    /** Compute magnitude spectrum (dB) from interleaved L/R buffer. */
    void computeMagnitude (const float* dataL, const float* dataR, int numSamples) noexcept
    {
        // Fill the first half with windowed mono input; JUCE requires a 2N real-FFT buffer.
        const int avail = std::min (numSamples, kFftSize);
        for (int i = 0; i < kFftSize; ++i)
        {
            float sample = 0.0f;
            if (i < avail)
                sample = (dataL[i] + (dataR != nullptr ? dataR[i] : dataL[i])) * 0.5f;
            fftBuffer[i] = sample * window[i];
        }
        std::fill (fftBuffer.begin() + kFftSize, fftBuffer.end(), 0.0f);

        fft.performFrequencyOnlyForwardTransform (fftBuffer.data(), true);
        for (int bin = 0; bin < kSpectrumBins; ++bin)
        {
            const float mag = fftBuffer[bin] / static_cast<float> (kFftSize);
            magnitude[bin] = 20.0f * std::log10 (std::max (mag, 1.0e-9f));
        }
    }

    /** Get magnitude in dB for a frequency range. */
    [[nodiscard]] float getMagnitudeInRange (float freqLow, float freqHigh) const noexcept
    {
        const int binLow = freqToBin (freqLow);
        const int binHigh = freqToBin (freqHigh);
        float sum = 0.0f;
        int count = 0;
        for (int b = binLow; b <= binHigh && b < kSpectrumBins; ++b)
        {
            sum += magnitude[b];
            ++count;
        }
        return count > 0 ? sum / count : -90.0f;
    }

    /** Get peak magnitude in a frequency range. */
    [[nodiscard]] float getPeakInRange (float freqLow, float freqHigh) const noexcept
    {
        const int binLow = freqToBin (freqLow);
        const int binHigh = freqToBin (freqHigh);
        float peak = -90.0f;
        for (int b = binLow; b <= binHigh && b < kSpectrumBins; ++b)
            peak = std::max (peak, magnitude[b]);
        return peak;
    }

    /** Get the full magnitude array. */
    [[nodiscard]] const std::array<float, kSpectrumBins>& getMagnitude() const noexcept { return magnitude; }

    /** Get frequency for a given bin. */
    [[nodiscard]] float binToFreq (int bin) const noexcept
    {
        return static_cast<float> (bin * sampleRate / kFftSize);
    }

    /** Get bin for a given frequency. */
    [[nodiscard]] int freqToBin (float freq) const noexcept
    {
        return std::max (0, std::min (kSpectrumBins - 1,
            static_cast<int> (freq * kFftSize / sampleRate)));
    }

private:
    double sampleRate = 48000.0;
    std::array<float, kFftSize> window {};
    juce::dsp::FFT fft;
    std::array<float, 2 * kFftSize> fftBuffer {};
    std::array<float, kSpectrumBins> magnitude {};
};

//==============================================================================
// §V2-5 Artifact Analyzer
//==============================================================================
class ArtifactAnalyzer
{
public:
    void prepare (double fs) noexcept
    {
        sampleRate = fs;
        spectral.prepare (fs);
        reset();
    }

    void reset() noexcept
    {
        clipCount = 0;
        totalSamples = 0;
        dcSum = 0.0;
        sumSq = 0.0;
        peakSample = 0.0f;
        spectralWindowCount = 0;
        spectralFramePosition = 0;
    }

    /** Feed a block of samples for analysis. */
    void processBlock (const float* dataL, const float* dataR, int numSamples) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
        {
            const float l = dataL[i];
            const float r = dataR != nullptr ? dataR[i] : l;
            const float absMax = std::max (std::abs (l), std::abs (r));

            // Clipping detection
            if (absMax >= 0.99f)
                ++clipCount;

            // DC offset accumulation
            dcSum += l + r;
            sumSq += l * l + r * r;

            // Peak tracking
            if (absMax > peakSample)
                peakSample = absMax;

            spectralFrameL[spectralFramePosition] = l;
            spectralFrameR[spectralFramePosition] = r;
            ++spectralFramePosition;
            if (spectralFramePosition == SpectralAnalyzer::kFftSize)
            {
                spectral.computeMagnitude (spectralFrameL.data(), spectralFrameR.data(),
                                           SpectralAnalyzer::kFftSize);
                ++spectralWindowCount;
                spectralFramePosition = 0;
            }

            ++totalSamples;
        }
    }

    /** Generate the full artifact report. */
    ArtifactReport analyze() noexcept
    {
        ArtifactReport report;

        // T1: Clipping detection
        if (totalSamples > 0)
        {
            const float clipRatio = static_cast<float> (clipCount) / totalSamples;
            if (clipRatio > 0.0f)
            {
                Artifact a;
                a.type = ArtifactType::Clipping;
                a.value = clipRatio;
                a.threshold = 0.0f;
                a.confidence = std::min (100.0f, clipRatio * 10000.0f);

                if (clipRatio > 0.001f)
                {
                    a.severity = Severity::Critical;
                    a.description = juce::String ("Severe clipping: ") + juce::String (clipRatio * 100.0f, 2)
                                    + "% of samples clipped";
                }
                else
                {
                    a.severity = Severity::Warning;
                    a.description = juce::String ("Minor clipping: ") + juce::String (clipRatio * 100.0f, 3)
                                    + "% of samples clipped";
                }
                report.artifacts.add (a);
            }
        }

        // T2: DC offset
        if (totalSamples > 0)
        {
            const float dcMean = static_cast<float> (dcSum / (totalSamples * 2.0));
            const float dcDbfs = 20.0f * std::log10 (std::max (std::abs (dcMean), 1.0e-9f));
            if (dcDbfs > -40.0f)   // significant DC
            {
                Artifact a;
                a.type = ArtifactType::DcOffset;
                a.severity = dcDbfs > -20.0f ? Severity::Critical : Severity::Warning;
                a.confidence = std::min (100.0f, 100.0f + dcDbfs);
                a.value = dcDbfs;
                a.threshold = -40.0f;
                a.description = juce::String ("DC offset: ") + juce::String (dcDbfs, 1) + " dBFS";
                report.artifacts.add (a);
            }
        }

        // T3: Crest factor (over-compression)
        if (totalSamples > 0)
        {
            // processBlock accumulates L and R energy for every frame, including
            // duplicated mono. Divide by both channels and frames to get mean
            // per-channel power before taking the square root.
            const float rms = std::sqrt (static_cast<float> (sumSq / (totalSamples * 2.0)));
            const float crestFactor = (rms > 1e-6f) ? (peakSample / rms) : 0.0f;
            const float crestDb = 20.0f * std::log10 (std::max (crestFactor, 1.0e-9f));

            if (crestDb < 3.0f && crestDb > 0.0f)
            {
                Artifact a;
                a.type = ArtifactType::OverCompressed;
                a.severity = Severity::Warning;
                a.confidence = std::min (100.0f, (3.0f - crestDb) * 50.0f);
                a.value = crestDb;
                a.threshold = 3.0f;
                a.description = juce::String ("Over-compressed: crest factor ") + juce::String (crestDb, 1)
                                + " dB (minimum 3 dB)";
                report.artifacts.add (a);
            }
        }

        // T4: Spectral anomalies
        if (spectralWindowCount > 0)
        {
            const auto& mag = spectral.getMagnitude();

            // Check for spectral holes (sudden drops > 30 dB between adjacent bins)
            int holeCount = 0;
            for (int b = 1; b < SpectralAnalyzer::kSpectrumBins; ++b)
            {
                if (mag[b] - mag[b - 1] < -30.0f)
                    ++holeCount;
            }
            if (holeCount > 5)
            {
                Artifact a;
                a.type = ArtifactType::SpectralHole;
                a.severity = Severity::Warning;
                a.confidence = std::min (100.0f, holeCount * 10.0f);
                a.value = static_cast<float> (holeCount);
                a.threshold = 5.0f;
                a.description = juce::String (holeCount) + " spectral holes detected (>30 dB drop)";
                report.artifacts.add (a);
            }

            // Check for narrow-band resonance (single bin > 20 dB above neighbors)
            int resonanceCount = 0;
            for (int b = 2; b < SpectralAnalyzer::kSpectrumBins - 2; ++b)
            {
                const float neighbors = (mag[b - 2] + mag[b - 1] + mag[b + 1] + mag[b + 2]) / 4.0f;
                if (mag[b] - neighbors > 20.0f)
                    ++resonanceCount;
            }
            if (resonanceCount > 0)
            {
                Artifact a;
                a.type = ArtifactType::Resonance;
                a.severity = Severity::Warning;
                a.confidence = std::min (100.0f, resonanceCount * 25.0f);
                a.value = static_cast<float> (resonanceCount);
                a.threshold = 0.0f;
                a.description = juce::String (resonanceCount) + " narrow-band resonances detected";
                report.artifacts.add (a);
            }

            // Check for encoding artifact signature (unnatural rolloff > 16 kHz)
            const float hfLevel = spectral.getMagnitudeInRange (16000.0f, 20000.0f);
            const float mfLevel = spectral.getMagnitudeInRange (2000.0f, 8000.0f);
            if (mfLevel - hfLevel > 30.0f && mfLevel > -40.0f)
            {
                Artifact a;
                a.type = ArtifactType::EncodingArtifact;
                a.severity = Severity::Info;
                a.confidence = std::min (100.0f, (mfLevel - hfLevel - 30.0f) * 5.0f);
                a.value = mfLevel - hfLevel;
                a.threshold = 30.0f;
                a.description = "Possible encoding artifact: steep HF rolloff (>"
                                + juce::String (mfLevel - hfLevel, 0) + " dB drop)";
                report.artifacts.add (a);
            }
        }

        // Build summary
        report.totalArtifacts = report.artifacts.size();
        report.worstSeverity = Severity::Info;
        report.overallHealthScore = 100.0f;

        for (const auto& a : report.artifacts)
        {
            if (static_cast<int> (a.severity) > static_cast<int> (report.worstSeverity))
                report.worstSeverity = a.severity;

            if (a.severity == Severity::Critical)
            {
                ++report.criticalCount;
                report.overallHealthScore -= 25.0f;
            }
            else if (a.severity == Severity::Warning)
            {
                ++report.warningCount;
                report.overallHealthScore -= 10.0f;
            }
        }

        report.overallHealthScore = std::max (0.0f, report.overallHealthScore);
        return report;
    }

private:
    double sampleRate = 48000.0;
    SpectralAnalyzer spectral;

    int64_t clipCount = 0;
    int64_t totalSamples = 0;
    double dcSum = 0.0;
    double sumSq = 0.0;
    float peakSample = 0.0f;
    int spectralWindowCount = 0;
    int spectralFramePosition = 0;
    std::array<float, SpectralAnalyzer::kFftSize> spectralFrameL {};
    std::array<float, SpectralAnalyzer::kFftSize> spectralFrameR {};
};

} // namespace LoudshotArtifact
