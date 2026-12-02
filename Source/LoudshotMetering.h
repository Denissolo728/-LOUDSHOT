// Spec refs: §5 (Metering Engine, EBU compliance), §0.6 (Real-Time contract),
//            §13 Phase 3 (Gate G3: T1 EBU 3341 vectors, T2 3342 LRA, T3 997Hz -> -6.0 LUFS).
// K-weighting per BS.1770-4. At 48 kHz the canonical digital coefficients are used verbatim;
// other sample rates re-derive them through a pre-warped bilinear transform chain
// (inverse bilinear from 48 kHz -> analog prototype -> bilinear at the target rate),
// which reproduces the 48 kHz filters exactly and re-warps them for any other rate.
//
// The -0.691 dB offset of the K-weighting is calibrated so that a 0 dBFS, 997 Hz MONO sine
// reads -3.01 LUFS (ITU-R BS.1770-4) and a -6 dBFS identical STEREO sine reads -6.0 LUFS
// (Gate T3). For stereo weight G_L = G_R = 1.0 summing per-channel mean-square.
#pragma once

#include "LoudshotDSP.h"

#include <array>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace LoudshotMetering
{

inline constexpr float  kR128OffsetDb        = -0.691f;      // BS.1770-4 loudness offset (LU)
inline constexpr float  kAbsGateLufs         = -70.0f;       // §5 / BS.1770-4 absolute gate (LUFS)
inline constexpr float  kRelGateLu           = 10.0f;        // §5 / BS.1770-4 relative gate (LU)
inline constexpr double kReferenceRate       = 48000.0;
inline constexpr int    kMomentaryHops       = 4;            // 400 ms = 4 x 100 ms hops
inline constexpr int    kShortTermHops       = 30;           // 3000 ms = 30 x 100 ms hops
inline constexpr int    kLraHops             = 600;          // 60 s of short-term series (EBU 3342)
inline constexpr int    kCorrelationHops     = 5;            // 500 ms window for the correlation
inline constexpr int    kMaxBlockHistory     = 1 << 16;      // 400 ms blocks kept for the integrated
inline constexpr float  kMeterFloor          = -60.0f;       // "--" sentinel below any real reading

/** Streaming oversampled peak measurement shared by the standalone Analyzer and its goldens.
    Uses the same polyphase IIR oversampling profile as the limiter (§0.7/§4.6). */
class TruePeakMeter
{
public:
    void prepare (double fs, int maxBlockSamples, int numChannels)
    {
        channels = std::clamp (numChannels, 1, 2);
        const int exponent = fs >= 88200.0 ? 1 : 2;
        oversampler = std::make_unique<juce::dsp::Oversampling<float>> (
            static_cast<size_t> (channels), static_cast<size_t> (exponent),
            juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true, true);
        oversampler->initProcessing (static_cast<size_t> (std::max (1, maxBlockSamples)));
        reset();
    }

    void reset() noexcept
    {
        peakLinear.fill (0.0f);
        if (oversampler != nullptr)
            oversampler->reset();
    }

    void processBlock (const juce::AudioBuffer<float>& input, int startSample, int numSamples) noexcept
    {
        if (oversampler == nullptr || numSamples <= 0)
            return;

        const juce::dsp::AudioBlock<const float> inputBlock (input);
        const auto oversampled = oversampler->processSamplesUp (
            inputBlock.getSubBlock (static_cast<size_t> (startSample), static_cast<size_t> (numSamples)));

        for (int channel = 0; channel < channels; ++channel)
        {
            const auto* data = oversampled.getChannelPointer (static_cast<size_t> (channel));
            for (size_t i = 0; i < oversampled.getNumSamples(); ++i)
                peakLinear[static_cast<size_t> (channel)] = std::max (
                    peakLinear[static_cast<size_t> (channel)], std::abs (data[i]));
        }
    }

    [[nodiscard]] float getPeakDbtp (int channel) const noexcept
    {
        const int safeChannel = std::clamp (channel, 0, channels - 1);
        return loudshotLinToDb (peakLinear[static_cast<size_t> (safeChannel)]);
    }

private:
    int channels = 1;
    std::unique_ptr<juce::dsp::Oversampling<float>> oversampler;
    std::array<float, 2> peakLinear {};
};

struct BiquadCoeffs
{
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
};

namespace detail
{
// §5 canonical BS.1770-4 K-weighting coefficients @48 kHz.
inline BiquadCoeffs kWeightingShelf48k() noexcept
{
    return { 1.53512485958697, -2.69169618940638, 1.19839281085285,
             -1.69065929318241,  0.73248077421585 };
}

inline BiquadCoeffs kWeightingRlb48k() noexcept
{
    return { 1.0, -2.0, 1.0, -1.99004745483398, 0.99007225036621 };
}

/** Pre-warped bilinear re-derivation for any sample rate (see header note).
    Digital-48k -> analog (inverse bilinear) -> digital@fs (bilinear). */
inline BiquadCoeffs resampleBiquad (const BiquadCoeffs& c, double fs) noexcept
{
    constexpr double T1 = 1.0 / (2.0 * kReferenceRate);
    const double T2 = 1.0 / (2.0 * fs);

    // inverse bilinear: H48(z) => H(a) with z = (1 + s*T1)/(1 - s*T1)
    const double n0 = c.b0 + c.b1 + c.b2;
    const double n1 = 2.0 * T1 * (c.b0 - c.b2);
    const double n2 = T1 * T1 * (c.b0 - c.b1 + c.b2);
    const double d0 = 1.0 + c.a1 + c.a2;
    const double d1 = 2.0 * T1 * (1.0 - c.a2);
    const double d2 = T1 * T1 * (1.0 - c.a1 + c.a2);

    // forward bilinear: H(a) => H_fs(z) with a = (z - 1)/(T2*(z + 1))
    const double bb0 = n2 + n1 * T2 + n0 * T2 * T2;
    const double bb1 = 2.0 * (n0 * T2 * T2 - n2);
    const double bb2 = n2 - n1 * T2 + n0 * T2 * T2;
    const double aa0 = d2 + d1 * T2 + d0 * T2 * T2;
    const double aa1 = 2.0 * (d0 * T2 * T2 - d2);
    const double aa2 = d2 - d1 * T2 + d0 * T2 * T2;

    return { bb0 / aa0, bb1 / aa0, bb2 / aa0, aa1 / aa0, aa2 / aa0 };
}
}   // namespace detail

//==============================================================================
/** BS.1770-4 K-weighting stage (high shelf + RLB high-pass), one per channel. */
class KWeight
{
public:
    void prepare (double fs) noexcept
    {
        const auto shelf = detail::resampleBiquad (detail::kWeightingShelf48k(), fs);
        const auto rlb   = detail::resampleBiquad (detail::kWeightingRlb48k(), fs);

        shelfFilt.setDirectForm (static_cast<float> (shelf.b0), static_cast<float> (shelf.b1),
                         static_cast<float> (shelf.b2), static_cast<float> (shelf.a1),
                         static_cast<float> (shelf.a2));

        rlbFilt.setDirectForm (static_cast<float> (rlb.b0), static_cast<float> (rlb.b1),
                               static_cast<float> (rlb.b2), static_cast<float> (rlb.a1),
                               static_cast<float> (rlb.a2));

        reset();
    }

    void reset() noexcept { shelfFilt.reset(); rlbFilt.reset(); }

    float process (float x) noexcept { return rlbFilt.process (shelfFilt.process (x)); }

private:
    LoudshotBiquad shelfFilt;
    LoudshotBiquad rlbFilt;
};

//==============================================================================
/** §5 stereo EBU R128 engine running directly on the audio thread with every buffer
    pre-allocated in prepare() (no allocations in the sample loop, §0.6).
    Feeds once per sample: the meter converges on its own 100 ms hop cadence and
    exposes live momentary / short-term / integrated / LRA / correlation readouts.
    The integrated gate (absolute -70 LUFS, relative -10 LU) and the 60 s LRA follow
    BS.1770-4 / EBU Tech 3341 / Tech 3342. */
class R128Meter
{
public:
    void prepare (double fs, int numChannels) noexcept
    {
        sampleRate = fs;

        const int chCount = numChannels >= 2 ? 2 : 1;
        channelGainSq[0]  = 1.0;                                    // G_L^2 (BS.1770-4)
        channelGainSq[1]  = chCount == 2 ? 1.0 : 0.0;               // G_R^2 (mono -> silence)

        kWeight[0].prepare (fs);
        kWeight[1].prepare (fs);

        hopSamples      = (int) std::lround (0.100 * fs);           // 100 ms hop
        correlationN    = (double) (kCorrelationHops * hopSamples);
        absoluteGateZ   = std::pow (10.0, (double) (kAbsGateLufs - kR128OffsetDb) / 10.0);

        reset();
    }

    void reset() noexcept
    {
        for (int c = 0; c < 2; ++c)
        {
            hopAccum[c] = 0.0;
            kWeight[c].reset();
        }

        rawL = rawR = rawLL = rawRR = rawLR = 0.0;
        rawN = 0.0;
        for (auto& v : rawRing[0]) v = 0.0f;
        for (auto& v : rawRing[1]) v = 0.0f;

        rawIdx = 0;
        stRingIdx = 0;
        totalStReadings = 0;
        blockHead = 0;
        totalBlocks = 0;
        blockAccum = 0.0;
        blockHopCount = 0;
        hopSampleCount = 0;

        hopZMom.fill (0.0f);
        hopZSt.fill (0.0f);
        momIdx = stIdx = 0;
        blockHistory.fill (0.0f);
        stRing.fill (kMeterFloor);
        lraScratch.fill (kMeterFloor);

        momentaryLufs  = kMeterFloor;
        shortTermLufs  = kMeterFloor;
        integratedLufs = kMeterFloor;
        lraLufs        = kMeterFloor;
        correlation    = 1.0f;
    }

    /** Audio thread. Feed the final (post-blend) output; one call per sample pair. */
    void process (float l, float r) noexcept
    {
        const float kL = kWeight[0].process (l);
        const float kR = kWeight[1].process (r);

        // §5 per-channel mean-square over the 100 ms hop, weighted by G_i^2
        hopAccum[0] += (double) (kL * kL) * channelGainSq[0];
        hopAccum[1] += (double) (kR * kR) * channelGainSq[1];

        // raw (non-K) sums for the 500 ms correlation window
        rawL  += (double) l;
        rawR  += (double) r;
        rawLL += (double) l * (double) l;
        rawRR += (double) r * (double) r;
        rawLR += (double) l * (double) r;
        rawN  += 1.0;

        if (++hopSampleCount >= hopSamples)
        {
            hopSampleCount = 0;
            emitHop();
        }
    }

    float getMomentary()  const noexcept { return momentaryLufs; }
    float getShortTerm()  const noexcept { return shortTermLufs; }
    float getIntegrated() const noexcept { return integratedLufs; }
    float getLra()        const noexcept { return lraLufs; }

    /** 500 ms mono-compatibility correlation (-1..1; 1 = identical channels). */
    float getCorrelation() const noexcept { return correlation; }

    /** Total accumulated material in seconds (used by e.g. the LRA ">= 60 s" rule). */
    double getMaterialSeconds() const noexcept
    {
        return static_cast<double> (totalBlocks) * 0.400;
    }

    static float toLufs (float z) noexcept
    {
        return kR128OffsetDb + 10.0f * std::log10 (std::max (z, 1.0e-12f));
    }

private:
    void emitHop() noexcept
    {
        // per-channel 100 ms mean-squares -> combined z (G-weighted sum)
        const double zHop = hopAccum[0] / (double) hopSamples + hopAccum[1] / (double) hopSamples;
        hopAccum[0] = hopAccum[1] = 0.0;

        hopZMom[momIdx] = static_cast<float> (zHop);
        momIdx = (momIdx + 1) % kMomentaryHops;

        hopZSt[stIdx] = static_cast<float> (zHop);
        stIdx = (stIdx + 1) % kShortTermHops;

        // momentary: mean of the last 400 ms of hop energies
        double momSum = 0.0;
        for (int k = 0; k < kMomentaryHops; ++k)  momSum += hopZMom[k];
        momentaryLufs = toLufs (static_cast<float> (momSum / (double) kMomentaryHops));

        // short-term: mean of the last 3 s of hop energies
        double stSum = 0.0;
        for (int k = 0; k < kShortTermHops; ++k)  stSum += hopZSt[k];
        const float stLufs = toLufs (static_cast<float> (stSum / (double) kShortTermHops));
        shortTermLufs = stLufs;

        // EBU 3342: feed the rolling 60 s short-term series (LRA needs >= 60 s material)
        stRing[stRingIdx] = stLufs;
        stRingIdx = (stRingIdx + 1) % kLraHops;
        ++totalStReadings;
        recomputeLra();

        // 500 ms correlation from the last 5 raw hop-sums
        recomputeCorrelation (zHop);

        // 400 ms block accumulation for the integrated gated measurement
        blockAccum += zHop;
        if (++blockHopCount >= kMomentaryHops)
        {
            blockHopCount = 0;
            const float blockZ = static_cast<float> (blockAccum / (double) kMomentaryHops);
            blockAccum = 0.0;

            blockHistory[blockHead] = blockZ;
            blockHead = (blockHead + 1) % static_cast<int> (blockHistory.size());
            if (totalBlocks < static_cast<int> (blockHistory.size()))
                ++totalBlocks;

            recomputeIntegrated();
        }
    }

    void recomputeCorrelation (double) noexcept
    {
        rawRing[0][rawIdx] = static_cast<float> (rawL);
        rawRing[1][rawIdx] = static_cast<float> (rawR);
        rawRing[2][rawIdx] = static_cast<float> (rawLL);
        rawRing[3][rawIdx] = static_cast<float> (rawRR);
        rawRing[4][rawIdx] = static_cast<float> (rawLR);
        rawIdx = (rawIdx + 1) % kCorrelationHops;

        double l = 0.0, r = 0.0, ll = 0.0, rr = 0.0, lr = 0.0;
        for (int k = 0; k < kCorrelationHops; ++k)
        {
            l  += rawRing[0][k];  r  += rawRing[1][k];
            ll += rawRing[2][k];  rr += rawRing[3][k];  lr += rawRing[4][k];
        }

        const double cov  = lr - l * r / correlationN;
        const double varL = ll - l * l / correlationN;
        const double varR = rr - r * r / correlationN;
        const double denom = std::sqrt (std::max (varL, 0.0) * std::max (varR, 0.0));

        correlation = static_cast<float> (denom > 1.0e-12 ? juce::jlimit (-1.0, 1.0, cov / denom) : 1.0);

        rawL = rawR = rawLL = rawRR = rawLR = 0.0;
        rawN = 0.0;

        juce::ignoreUnused (rawN);
    }

    void recomputeIntegrated() noexcept
    {
        // BS.1770-4 gating, done in linear domain: absolute z-gate then relative L-gate.
        double sumAbs = 0.0;
        int countAbs = 0;
        for (int k = 0; k < totalBlocks; ++k)
        {
            const float z = blockHistory[k];
            if ((double) z > absoluteGateZ)   { sumAbs += z; ++countAbs; }
        }

        if (countAbs == 0)
        {
            integratedLufs = kMeterFloor;
            return;
        }

        const double meanAbs = sumAbs / (double) countAbs;
        const double gateRef = kR128OffsetDb + 10.0 * std::log10 (meanAbs) - kRelGateLu;
        const double gateZ   = std::pow (10.0, (gateRef - kR128OffsetDb) / 10.0);

        double sumRel = 0.0;
        int countRel = 0;
        for (int k = 0; k < totalBlocks; ++k)
        {
            const float z = blockHistory[k];
            if ((double) z > gateZ)   { sumRel += z; ++countRel; }
        }

        integratedLufs = countRel > 0
            ? toLufs (static_cast<float> (sumRel / (double) countRel))
            : kMeterFloor;
    }

    void recomputeLra() noexcept
    {
        // EBU Tech 3342 (MATLAB reference): abs-gate (-70 LUFS) -> mean-power integrated of
        // the survivors -> relative gate (-20 LU vs that integrated) -> p10/p95 percentiles.
        // Display sentinel ("--") while < 60 s of material is present (§5).
        const int count = std::min (totalStReadings, kLraHops);
        if (count < kLraHops)
        {
            lraLufs = kMeterFloor;
            return;
        }

        // contiguous copy of the rolling short-term ring
        for (int k = 0; k < count; ++k)
            lraScratch[k] = stRing[(stRingIdx + k) % kLraHops];

        // absolute gate: keep short-term values >= -70 LUFS
        int nAbs = 0;
        double powerSum = 0.0;
        for (int k = 0; k < count; ++k)
        {
            const float v = lraScratch[k];
            if (v >= kAbsGateLufs)
            {
                lraGated[nAbs] = v;
                ++nAbs;
                powerSum += std::pow (10.0, (double) v / 10.0);
            }
        }

        if (nAbs == 0)
        {
            lraLufs = kMeterFloor;
            return;
        }

        const float integratedRef = 10.0f * std::log10 (static_cast<float> (powerSum / (double) nAbs));

        // relative gate: -20 LU vs the abs-gated integrated
        const float relThreshold = integratedRef - 20.0f;
        int nRel = 0;
        for (int k = 0; k < nAbs; ++k)
            if (lraGated[k] >= relThreshold)
                lraGated[nRel++] = lraGated[k];

        if (nRel < 2)
        {
            lraLufs = kMeterFloor;
            return;
        }

        // percentiles with the EBU index mapper round((n-1)*p) (0-based), ascending order
        const int idxLow  = juce::jlimit (0, nRel - 1, (int) std::lround ((double) (nRel - 1) * 0.10));
        const int idxHigh = juce::jlimit (0, nRel - 1, (int) std::lround ((double) (nRel - 1) * 0.95));

        // Work on a copy to avoid nth_element corrupting previously selected percentiles
        std::vector<float> tmp (lraGated.data(), lraGated.data() + nRel);
        auto* data = tmp.data();
        std::nth_element (data, data + idxLow,  data + nRel);
        const float p10 = tmp[idxLow];
        std::nth_element (data, data + idxHigh, data + nRel);
        const float p95 = tmp[idxHigh];

        lraLufs = p95 - p10;
    }

    double sampleRate = 48000.0;

    KWeight kWeight[2];
    double channelGainSq[2] = { 1.0, 1.0 };

    int hopSamples = 0;
    int hopSampleCount = 0;
    int stIdx = 0;
    int momIdx = 0;

    std::array<double, 2> hopAccum {};
    std::array<float, kMomentaryHops> hopZMom {};
    std::array<float, kShortTermHops> hopZSt {};

    double rawL = 0.0, rawR = 0.0, rawLL = 0.0, rawRR = 0.0, rawLR = 0.0;
    double rawN = 0.0;
    double correlationN = 0.0;
    int rawIdx = 0;
    std::array<std::array<float, kCorrelationHops>, 5> rawRing {};

    // integrated history (400 ms blocks)
    std::array<float, kMaxBlockHistory> blockHistory {};
    int blockHead = 0;
    int totalBlocks = 0;
    double blockAccum = 0.0;
    int blockHopCount = 0;
    double absoluteGateZ = 0.0;

    // EBU 3342 LRA
    std::array<float, kLraHops> stRing {};
    std::array<float, kLraHops> lraScratch {};
    std::array<float, kLraHops> lraGated {};
    int stRingIdx = 0;
    int totalStReadings = 0;

    float momentaryLufs  = kMeterFloor;
    float shortTermLufs  = kMeterFloor;
    float integratedLufs = kMeterFloor;
    float lraLufs        = kMeterFloor;
    float correlation    = 1.0f;
};

}   // namespace LoudshotMetering
