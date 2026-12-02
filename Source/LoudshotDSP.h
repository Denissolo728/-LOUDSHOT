// Spec refs: §0.6 (Real-Time contract), §0.7 (number contract), §2 (chain), §3 (AI targets),
//            §4.1-§4.8 (DSP chain blocks), §4.6 (polyphase IIR OS + look-ahead brickwall),
//            §4.7 (latency), §11 (presets -> ceiling), §13 Phase 2 (Gate G2)
// Authoritative sources (P4): RBJ Audio EQ Cookbook (biquad/shelf/bell coefficient formulas),
//                             Zölzer DAFX (envelope followers, brickwall limiter design),
//                             JUCE dsp module docs (Oversampling).
#pragma once

#include <JuceHeader.h>

#include <array>
#include <cmath>
#include <cstdint>

//==============================================================================
// §0.7 helpers --------------------------------------------------------------
// P4 derivations are commented inline at each constant.

/** dB to linear amplitude. */
[[nodiscard]] inline float loudshotDbToLin (float db) noexcept
{
    return std::pow (10.0f, db * 0.05f);
}

/** Linear amplitude to dBFS/dBTP. */
[[nodiscard]] inline float loudshotLinToDb (float lin) noexcept
{
    return 20.0f * std::log10 (std::max (lin, 1.0e-9f));
}

//==============================================================================
/** Direct Form 1 biquad (RBJ Audio EQ Cookbook coefficient formulas, P3/P4).
    Five state slots; zero allocation; audio-rate safe. */
struct LoudshotBiquad
{
    void setIdentity() noexcept { b0 = 1.0f; b1 = 0.0f; b2 = 0.0f; a1 = 0.0f; a2 = 0.0f; }

    /** Direct-form coefficients for externally derived designs (e.g. the BS.1770-4
        K-weighting re-derived for non-48 kHz rates). Inputs are normalized (a0 = 1). */
    void setDirectForm (float newB0, float newB1, float newB2,
                        float newA1, float newA2) noexcept
    {
        b0 = newB0; b1 = newB1; b2 = newB2; a1 = newA1; a2 = newA2;
    }

    /** RBJ peaking bell @ Hz, Q, gainDb. */
    void setPeaking (double freq, double q, double gainDb, double fs) noexcept
    {
        const double a  = std::pow (10.0, gainDb * 0.025);
        const double w0 = 2.0 * juce::MathConstants<double>::pi * freq / fs;
        const double cs = std::cos (w0);
        const double alpha = std::sin (w0) / (2.0 * q);

        const double b0n = 1.0 + alpha * a;
        const double b1n = -2.0 * cs;
        const double b2n = 1.0 - alpha * a;
        const double a0  = 1.0 + alpha / a;
        const double a1n = -2.0 * cs;
        const double a2n = 1.0 - alpha / a;

        normalize (b0n, b1n, b2n, a0, a1n, a2n);
    }

    /** RBJ low shelf @ Hz, Q, gainDb (Q form of the shelf; P4 derivation in header comment). */
    void setLowShelf (double freq, double q, double gainDb, double fs) noexcept
    {
        const double a  = std::pow (10.0, gainDb * 0.05);
        const double w0 = 2.0 * juce::MathConstants<double>::pi * freq / fs;
        const double cs = std::cos (w0);
        const double rootA = std::sqrt (a);
        const double alpha = std::sin (w0) / (2.0 * q);

        const double b0n = a * ((a + 1.0) - (a - 1.0) * cs + 2.0 * rootA * alpha);
        const double b1n = 2.0 * a * ((a - 1.0) - (a + 1.0) * cs);
        const double b2n = a * ((a + 1.0) - (a - 1.0) * cs - 2.0 * rootA * alpha);
        const double a0  = (a + 1.0) + (a - 1.0) * cs + 2.0 * rootA * alpha;
        const double a1n = -2.0 * ((a - 1.0) + (a + 1.0) * cs);
        const double a2n = (a + 1.0) + (a - 1.0) * cs - 2.0 * rootA * alpha;

        normalize (b0n, b1n, b2n, a0, a1n, a2n);
    }

    /** RBJ high shelf @ Hz, Q, gainDb (Q form of the shelf; P4 derivation in header comment). */
    void setHighShelf (double freq, double q, double gainDb, double fs) noexcept
    {
        const double a  = std::pow (10.0, gainDb * 0.05);
        const double w0 = 2.0 * juce::MathConstants<double>::pi * freq / fs;
        const double cs = std::cos (w0);
        const double rootA = std::sqrt (a);
        const double alpha = std::sin (w0) / (2.0 * q);

        const double b0n = a * ((a + 1.0) + (a - 1.0) * cs + 2.0 * rootA * alpha);
        const double b1n = -2.0 * a * ((a - 1.0) + (a + 1.0) * cs);
        const double b2n = a * ((a + 1.0) + (a - 1.0) * cs - 2.0 * rootA * alpha);
        const double a0  = (a + 1.0) - (a - 1.0) * cs + 2.0 * rootA * alpha;
        const double a1n = 2.0 * ((a - 1.0) - (a + 1.0) * cs);
        const double a2n = (a + 1.0) - (a - 1.0) * cs - 2.0 * rootA * alpha;

        normalize (b0n, b1n, b2n, a0, a1n, a2n);
    }

    /** 2nd-order Butterworth high-pass @ Hz (Q = 0.7071 = 1/sqrt(2)). Used by §4.2. */
    void setButterworthHighPass (double freq, double fs) noexcept
    {
        setButterworth (freq, fs, true);
    }

    /** 2nd-order Butterworth low-pass @ Hz. Used by the LR4 crossover sections (§4.3). */
    void setButterworthLowPass (double freq, double fs) noexcept
    {
        setButterworth (freq, fs, false);
    }

    float process (float x) noexcept
    {
        const float y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1;
        x1 = x;
        y2 = y1;
        y1 = y;
        return y;
    }

    void reset() noexcept { x1 = x2 = y1 = y2 = 0.0f; }

private:
    void setButterworth (double freq, double fs, bool highPass) noexcept
    {
        // 2nd-order Butterworth = RBJ LP/HP with Q = 0.7071 (cookbook).
        const double w0 = 2.0 * juce::MathConstants<double>::pi * freq / fs;
        const double cs = std::cos (w0);
        const double alpha = std::sin (w0) / (2.0 * 0.70710678118654752440);

        const double b0n = highPass ? (1.0 + cs) * 0.5 : (1.0 - cs) * 0.5;
        const double b1n = highPass ? -(1.0 + cs) : (1.0 - cs);
        const double b2n = b0n;
        const double a0  = 1.0 + alpha;
        const double a1n = -2.0 * cs;
        const double a2n = 1.0 - alpha;

        normalize (b0n, b1n, b2n, a0, a1n, a2n);
    }

    void normalize (double b0n, double b1n, double b2n, double a0, double a1n, double a2n) noexcept
    {
        const double ia0 = 1.0 / a0;
        b0 = static_cast<float> (b0n * ia0);
        b1 = static_cast<float> (b1n * ia0);
        b2 = static_cast<float> (b2n * ia0);
        a1 = static_cast<float> (a1n * ia0);
        a2 = static_cast<float> (a2n * ia0);
    }

    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
    float x1 = 0.0f, x2 = 0.0f, y1 = 0.0f, y2 = 0.0f;
};

//==============================================================================
/** Asymmetric attack/release envelope follower (Zölzer DAFX, one-pole ballistics).
    attackMs/releaseMs are time constants; coefficients = exp(-1/(fs*T)). */
class LoudshotEnvelopeFollower
{
public:
    void prepare (double fs, float attackMs, float releaseMs) noexcept
    {
        attCoef = timeConstantCoeff (fs, attackMs);
        relCoef = timeConstantCoeff (fs, releaseMs);
        env = 0.0f;
    }

    void setTimes (float attackMs, float releaseMs, double fs) noexcept
    {
        attCoef = timeConstantCoeff (fs, attackMs);
        relCoef = timeConstantCoeff (fs, releaseMs);
    }

    float process (float x) noexcept
    {
        const float ax = std::abs (x);
        const float coef = ax > env ? attCoef : relCoef;
        env = env + coef * (ax - env);
        return env;
    }

    void reset() noexcept { env = 0.0f; }
    float getEnv() const noexcept { return env; }

private:
    static float timeConstantCoeff (double fs, float ms) noexcept
    {
        const double seconds = std::max (0.0001, (double) ms * 0.001);
        return static_cast<float> (1.0 - std::exp (-1.0 / (fs * seconds)));
    }

    float attCoef = 0.0f, relCoef = 0.0f, env = 0.0f;
};

//==============================================================================
// §3.3 neutral targets (Phase 2 = AI at neutral; the chain's controls are all
// SmoothedValue-ramped so Phase 3 servos plug in without touching this code).
struct LoudshotChainSettings
{
    float inputGainDb       = 0.0f;    // §4.1  (-24..+24, smoothed)
    float outTrimDb         = 0.0f;    // §4.8  (-12..+12, smoothed)
    float hpCutoffHz        = 60.0f;   // §4.2  (60..90, log-smoothed)
    float exciterDriveK     = 1.0f;    // §4.3  (1.0..3.0, smoothed)
    float shelfLowTrimDb    = 0.0f;    // §4.4 band 1 (0..+0.75 dB exciter trim)
    float mudCutDb          = 0.0f;    // §4.4 band 2 (0..-4 dB dynamic bell @350 Hz Q0.8)
    float presenceDb        = 0.0f;    // §4.4 band 3 (0..+3.5 dB dynamic bell @2.5 kHz Q1.0)
    float airDb             = 0.0f;    // §4.4 band 4 (0..+1.5 dB high shelf @10 kHz Q0.707)
    float compThresholdDb   = 6.0f;    // §4.5 neutral: 0 GR until the Phase 3 servo pulls it down
    float compAttackMs      = 25.0f;   // §4.5 (10..30; 25 ms for speech)
    float compReleaseMs     = 150.0f;  // §4.5 (60..300 + 30 ms hold is internal to the block)
    float limiterCeilingDbTP = -2.0f;  // §0.7 / §11 (hard clamp: never warmer than -1.0 dBTP)
    float limiterReleaseMs  = 300.0f;  // §4.6 (60..300 + 30 ms hold internal)
};

struct LoudshotChainReport
{
    float grCompDb   = 0.0f;   // signed: negative = reduction (§5 GR tap)
    float grLimDb    = 0.0f;   // signed: negative = reduction (§5 GR tap)
    float truePeakLdBTP = -60.0f;   // true-peak estimate from the oversampled path (§4.6)
    float truePeakRdBTP = -60.0f;
};

//==============================================================================
// §4.2 Adaptive HPF ----------------------------------------------------------
/** 2nd-order Butterworth high-pass, cutoff log-smoothed by the owning chain. */
class LoudshotAdaptiveHPF
{
public:
    void prepare (double fs) noexcept { sampleRate = fs; reset(); }

    void updateCoeffs (float cutoffHz) noexcept
    {
        if (std::fabs (cutoffHz - currentHz) > 1.0e-3f)
        {
            currentHz = cutoffHz;
            filter.setButterworthHighPass (currentHz, sampleRate);
        }
    }

    float process (float x) noexcept { return filter.process (x); }
    void reset() noexcept { filter.reset(); currentHz = 0.0f; }

private:
    double sampleRate = 48000.0;
    LoudshotBiquad filter;
    float currentHz = 0.0f;
};

//==============================================================================
// §4.3 Sub-Harmonic Exciter ---------------------------------------------------
/** Linkwitz-Riley 4th-order crossover @90 Hz (two cascaded 2nd-order Butterworth per
    way, P3) + tanh waveshaper y = tanh(k*x)/tanh(k) on the low band. */
class LoudshotExciter
{
public:
    void prepare (double fs) noexcept
    {
        sampleRate = fs;
        reset();
    }

    void updateCoeffs (float freq, float driveK) noexcept
    {
        if (std::fabs (freq - currentFreq) > 1.0e-3f)
        {
            currentFreq = freq;
            lpA.setButterworthLowPass (currentFreq, sampleRate);
            lpB.setButterworthLowPass (currentFreq, sampleRate);
            hpA.setButterworthHighPass (currentFreq, sampleRate);
            hpB.setButterworthHighPass (currentFreq, sampleRate);
        }

        const float currentK = std::max (0.001f, driveK);
        if (std::fabs (currentK - currentDrive) > 1.0e-4f)
        {
            currentDrive = currentK;
            invTanhK = 1.0f / std::tanh (currentK);
        }
    }

    float process (float x) noexcept
    {
        const float low  = lpB.process (lpA.process (x));  // LR4 low-pass way
        const float high = hpB.process (hpA.process (x));  // LR4 high-pass way
        const float shaped = std::tanh (currentDrive * low) * invTanhK;   // §4.3 formula
        return shaped + high;                             // phase-coherent LR4 recombination
    }

    void reset() noexcept
    {
        lpA.reset(); lpB.reset(); hpA.reset(); hpB.reset();
        currentFreq = 0.0f;
        currentDrive = 1.0f;
        invTanhK = 1.0f / std::tanh (1.0f);
    }

private:
    double sampleRate = 48000.0;
    LoudshotBiquad lpA, lpB, hpA, hpB;
    float currentFreq = 0.0f;
    float currentDrive = 1.0f;
    float invTanhK = 1.0f / std::tanh (1.0f);
};

//==============================================================================
// §4.4 4-Band Dynamic EQ -------------------------------------------------------
/** Band 1 low shelf @90 Hz; band 2 dynamic bell @350 Hz Q0.8 (0..-4 dB);
    band 3 dynamic bell @2.5 kHz Q1.0 (0..+3.5 dB); band 4 high shelf @10 kHz Q0.707.
    Dynamic bands (2,3) modulate a unity-referenced bell by an envelope follower on
    their own band energy (150 ms attack / 300 ms release), so cut/boost occurs only
    while the band is energized (§4.4). */
class LoudshotDynamicEQ
{
public:
    // Configuração de uma banda EQ (freq, Q, tipo, ganho range).
    // Defaults correspondem aos valores atuais de kBand1Freq etc., garantindo
    // compatibilidade total com o código existente.
    struct BandConfig {
        double freq      = 0.0;      // Frequência central (Hz)
        double q         = 1.0;      // Quality factor
        double gainDb    = 0.0f;     // Ganho alvo em dB (0 = unity)
        bool   isShelfLow   = false; // true = low shelf, false = peaking/dynamic bell
        bool   isShelfHigh  = false; // true = high shelf
        bool   isDynamic   = false;  // true = dynamic (energy‑followed), false = static
    };

    // Configuração completa de todas as bandas (ordem: LowShel, MudBell, PresenceBell, HighShel).
    // Os valores padrão são idênticos aos static constexpr atuais, assegurando
    // que o binário existente funcione sem alterações visíveis.
    struct PresetConfig {
        BandConfig band1; // low shelf @ ~90 Hz (exciter trim)
        BandConfig band2; // dynamic bell @ ~350 Hz Q0.8 (mud cut)
        BandConfig band3; // dynamic bell @ ~2.5 kHz Q1.0 (presence)
        BandConfig band4; // high shelf @ ~10 kHz Q0.707 (air)
    };

    explicit LoudshotDynamicEQ (double fs = 48000.0) noexcept { sampleRate = fs; }

    /** Apply band configuration. Frequencies/Q from cfg override the defaults;
        freq == 0 means "use the static default" for that band (§4.4). */
    void setBands (const PresetConfig& cfg) noexcept
    {
        cfg1_ = cfg.band1;
        cfg2_ = cfg.band2;
        cfg3_ = cfg.band3;
        cfg4_ = cfg.band4;
    }

    void prepare (double fs) noexcept
    {
        sampleRate = fs;

        applyPreset();

        envelopeMud.setTimes (150.0f, 300.0f, fs);        // §4.4 follower constants
        envelopePresence.setTimes (150.0f, 300.0f, fs);

        currentMudDb = 0.0f;
        currentPresenceDb = 0.0f;
        currentShelfLowDb = 0.0f;
        currentAirDb = 0.0f;

        reset();
    }

    /** Apply gain parameters (already smoothed by the chain). Called once per block. */
    void updateCoeffs (float shelfLowDb, float mudDb, float presenceDb, float airDb) noexcept
    {
        currentShelfLowDb = shelfLowDb;
        currentAirDb      = airDb;

        const double f1 = cfg1_.freq > 0.0 ? cfg1_.freq : kBand1FreqDefault;
        const double q1 = cfg1_.q > 0.0 ? cfg1_.q : kBand1QDefault;
        const double f2 = cfg2_.freq > 0.0 ? cfg2_.freq : kBand2FreqDefault;
        const double q2 = cfg2_.q > 0.0 ? cfg2_.q : kBand2QDefault;
        const double f3 = cfg3_.freq > 0.0 ? cfg3_.freq : kBand3FreqDefault;
        const double q3 = cfg3_.q > 0.0 ? cfg3_.q : kBand3QDefault;
        const double f4 = cfg4_.freq > 0.0 ? cfg4_.freq : kBand4FreqDefault;
        const double q4 = cfg4_.q > 0.0 ? cfg4_.q : kBand4QDefault;

        if (std::fabs (mudDb - currentMudTargetDb) > 1.0e-4f) {
            currentMudTargetDb = mudDb;
            bellMud.setPeaking (f2, q2, mudDb, sampleRate);
        }
        if (std::fabs (presenceDb - currentPresenceTargetDb) > 1.0e-4f) {
            currentPresenceTargetDb = presenceDb;
            bellPresence.setPeaking (f3, q3, presenceDb, sampleRate);
        }
        if (std::fabs (shelfLowDb - currentShelfLowTargetDb) > 1.0e-4f) {
            currentShelfLowTargetDb = shelfLowDb;
            shelfLow.setLowShelf (f1, q1, shelfLowDb, sampleRate);
        }
        if (std::fabs (airDb - currentAirTargetDb) > 1.0e-4f) {
            currentAirTargetDb = airDb;
            shelfHigh.setHighShelf (f4, q4, airDb, sampleRate);
        }

        currentMudDb = mudDb;
        currentPresenceDb = presenceDb;
    }

    /** Per-sample processing for one channel. */
    float process (float x) noexcept
    {
        const float eMud = envelopeMud.process (tapMud.process (x));
        const float ePresence = envelopePresence.process (tapPresence.process (x));

        const float gMud = loudshotDbToLin (currentMudDb) * energyScale (eMud);
        const float gPresence = loudshotDbToLin (currentPresenceDb) * energyScale (ePresence);

        // unity-referenced dynamic bells: y = x + g * (bell(x) - x); g==0 -> unity (§4.4)
        const float outMud = x + gMud * (bellMud.process (x) - x);
        const float shelf1 = shelfLow.process (outMud);        // band 1 low shelf (fixed per block)
        const float outPresence = shelf1 + gPresence * (bellPresence.process (shelf1) - shelf1);
        return shelfHigh.process (outPresence);                // band 4 high shelf (fixed per block)
    }

    void reset() noexcept
    {
        shelfLow.reset(); shelfHigh.reset();
        bellMud.reset(); bellPresence.reset();
        tapMud.reset(); tapPresence.reset();
        envelopeMud.reset(); envelopePresence.reset();
    }

    // ---------- helpers internos ----------

    /** Convert envelope follower output to a gain scaling factor [0..1].
        Higher band energy = more cut/boost applied (§4.4 dynamic modulation).
        Uses soft-knee curve for natural response. */
    static float energyScale (float envelope) noexcept
    {
        // Smooth knee: cubic easing 0..1 over envelope range 0..0.1
        const float x = juce::jlimit (0.0f, 0.1f, envelope) / 0.1f;
        return x * x * (3.0f - 2.0f * x);  // smoothstep
    }

    void applyPreset() noexcept
    {
        // freq == 0 means "use the static default" for that band
        const double f1 = cfg1_.freq > 0.0 ? cfg1_.freq : kBand1FreqDefault;
        const double q1 = cfg1_.q > 0.0 ? cfg1_.q : kBand1QDefault;
        const double f2 = cfg2_.freq > 0.0 ? cfg2_.freq : kBand2FreqDefault;
        const double q2 = cfg2_.q > 0.0 ? cfg2_.q : kBand2QDefault;
        const double f3 = cfg3_.freq > 0.0 ? cfg3_.freq : kBand3FreqDefault;
        const double q3 = cfg3_.q > 0.0 ? cfg3_.q : kBand3QDefault;
        const double f4 = cfg4_.freq > 0.0 ? cfg4_.freq : kBand4FreqDefault;
        const double q4 = cfg4_.q > 0.0 ? cfg4_.q : kBand4QDefault;

        // Energy analysis taps (bands 2 and 3)
        tapMud.setPeaking      (f2, q2, 0.0, sampleRate);
        tapPresence.setPeaking (f3, q3, 0.0, sampleRate);
    }

    // ---------- frequências e Q defaults (iguais aos static constexpr antigos) ----------

    // Low shelf (band 1): 90 Hz, Q 0.707
    static constexpr double kBand1FreqDefault = 90.0;
    static constexpr double kBand1QDefault    = 0.707;

    // Dynamic bell Mud (band 2): 350 Hz, Q 0.8
    static constexpr double kBand2FreqDefault = 350.0;
    static constexpr double kBand2QDefault    = 0.8;

    // Dynamic bell Presence (band 3): 2.5 kHz, Q 1.0
    static constexpr double kBand3FreqDefault = 2500.0;
    static constexpr double kBand3QDefault    = 1.0;

    // High shelf (band 4): 10 kHz, Q 0.707
    static constexpr double kBand4FreqDefault = 10000.0;
    static constexpr double kBand4QDefault    = 0.707;

    // ---------- membros de estado ----------

    BandConfig cfg1_, cfg2_, cfg3_, cfg4_;

    // Biquads (mantidos como antes; os filtros são reconfigurados por preset/updateCoeffs)
    LoudshotBiquad shelfLow;    // band 1: low shelf
    LoudshotBiquad shelfHigh;   // band 4: high shelf
    LoudshotBiquad bellMud;     // band 2: dynamic bell @350 Hz Q0.8
    LoudshotBiquad bellPresence;// band 3: dynamic bell @2.5 kHz Q1.0
    LoudshotBiquad tapMud, tapPresence; // taps de análise de energia

    LoudshotEnvelopeFollower envelopeMud;
    LoudshotEnvelopeFollower envelopePresence;

    // Valores correntes (alvo + medido)
    float currentShelfLowDb = 0.0f, currentAirDb = 0.0f;
    float currentMudDb = 0.0f, currentPresenceDb = 0.0f;
    float currentShelfLowTargetDb = 0.0f, currentAirTargetDb = 0.0f, currentMudTargetDb = 0.0f, currentPresenceTargetDb = 0.0f;

    double sampleRate = 48000.0;
};

//==============================================================================
// §4.5 Glue Compressor --------------------------------------------------------
/** Feed-forward, soft knee 6 dB, ratio 2:1, hybrid RMS+peak detector, stereo-linked,
    30 ms hold on the envelope, auto-makeup tracking average GR (§4.5). */
class LoudshotCompressor
{
public:
    void prepare (double fs) noexcept
    {
        sampleRate = fs;
        reset();
    }

    void beginBlock (float thresholdDb, float attackMs, float releaseMs) noexcept
    {
        const double fs = sampleRate;

        // hybrid RMS+peak detector ballistics (§4.5): RMS leg and fast peak leg share
        // the user release; the peak leg attacks in 0.5 ms so transients are caught.
        const float attCoef  = onePoleCoeff (fs, std::max (0.5f, attackMs));
        const float relCoef  = onePoleCoeff (fs, std::max (2.0f, releaseMs));

        rmsAttack = attCoef; rmsRelease = relCoef;
        peakRelease = relCoef;

        // soft knee 6 dB around threshold (§4.5)
        thrDb = thresholdDb;
        kneeDb = 6.0f;
        kneeStartDb = thresholdDb - 0.5f * kneeDb;   // level at which gain starts to drop
        kneeEndDb   = thresholdDb + 0.5f * kneeDb;
        ratioInv = 1.0f / 2.0f;                      // ratio 2:1 (§4.5)

        // 30 ms hold (§4.5): freeze the detector while (and briefly after) a peak.
        holdSamples = (int) std::lround (0.030 * fs);
    }

    /** Stereo (or mono) sample-major loop. Shared gain maintains the stereo link.
        returns gain reduction in dB for the block (< 0 = reduction, §5 tap). */
    float processBlock (juce::AudioBuffer<float>& buffer) noexcept
    {
        const int n      = buffer.getNumSamples();
        const float* lIn = n > 0 ? buffer.getReadPointer (0) : nullptr;
        const float* rIn = buffer.getNumChannels() > 1 ? buffer.getReadPointer (1) : nullptr;

        float grSumDb = 0.0f;

        for (int i = 0; i < n; ++i)
        {
            const float xl = lIn != nullptr ? lIn[i] : 0.0f;
            const float xr = rIn != nullptr ? rIn[i] : xl;

            const float detL = detector (xl, 0);
            const float detR = buffer.getNumChannels() > 1 ? detector (xr, 1) : detL;
            const float det  = std::max (detL, detR);     // stereo-linked (§4.5)

            const float grLin = computeGain (det);
            grSumDb += loudshotLinToDb (grLin);           // <= 0 dB

            const float makeupLin = loudshotDbToLin (makeupDb);

            if (lIn != nullptr)
                buffer.getWritePointer (0)[i] = xl * grLin * makeupLin;

            if (rIn != nullptr)
                buffer.getWritePointer (1)[i] = xr * grLin * makeupLin;
        }

        // auto-makeup: long-term (1 s) average of gain reduction restores perceived level (§4.5)
        const float grAvgDb = grSumDb / static_cast<float> (n);
        makeupDb += (std::abs (grAvgDb) - makeupDb) * makeupCoeff;

        return grAvgDb;    // signed negative = reduction (report dB)
    }

    void reset() noexcept
    {
        rmsEnvL = rmsEnvR = peakEnvL = peakEnvR = 0.0f;
        holdL = holdR = 0;
        makeupDb = 0.0f;
    }

private:
    static float onePoleCoeff (double fs, float ms) noexcept
    {
        const double seconds = std::max (0.0001, (double) ms * 0.001);
        return static_cast<float> (1.0 - std::exp (-1.0 / (fs * seconds)));
    }

    float detector (float x, int channel) noexcept
    {
        const float ax = std::abs (x);
        const float pw = ax * ax;

        float& rmsEnv  = channel == 0 ? rmsEnvL : rmsEnvR;
        float& peakEnv = channel == 0 ? peakEnvL : peakEnvR;
        int& hold      = channel == 0 ? holdL : holdR;

        // hybrid: RMS leg (power-domain smoothing, then sqrt)
        rmsEnv += (pw - rmsEnv) * (pw > rmsEnv ? rmsAttack : rmsRelease);
        const float rms = std::sqrt (std::max (rmsEnv, 1.0e-12f));

        // peak leg with fast attack + 30 ms hold
        if (ax > peakEnv) { peakEnv = ax; hold = holdSamples; }
        else if (hold > 0) { --hold; }
        else { peakEnv *= (1.0f - peakRelease); }

        return std::max (rms, peakEnv);
    }

    float computeGain (float det) noexcept
    {
        const float levelDb = loudshotLinToDb (det);

        if (levelDb <= kneeStartDb)
            return 1.0f;

        if (levelDb >= kneeEndDb)
        {
            const float over = levelDb - thrDb;
            return loudshotDbToLin (-over * (1.0f - ratioInv));
        }

        // soft knee: quadratic blend over the 6 dB knee span (RBJ/DAFX standard soft-knee)
        const float kneeIn = levelDb - kneeStartDb;
        const float attDb = kneeIn * kneeIn / (2.0f * kneeDb) * (1.0f - ratioInv);
        return loudshotDbToLin (-attDb);
    }

    double sampleRate = 48000.0;

    float rmsAttack = 0.0f, rmsRelease = 0.0f;
    float peakRelease = 0.0f;

    float thrDb = 6.0f, kneeDb = 6.0f, kneeStartDb = 0.0f, kneeEndDb = 0.0f;
    float ratioInv = 0.5f;

    int holdSamples = 0;
    int holdL = 0, holdR = 0;
    float rmsEnvL = 0.0f, rmsEnvR = 0.0f, peakEnvL = 0.0f, peakEnvR = 0.0f;
    float makeupDb = 0.0f;
    const float makeupCoeff = 0.01f;   // 1 s averaging at 100 Hz control lookahead (derived: 1 - e^(-1/100))
};

//==============================================================================
// §4.6 True-Peak Brickwall Limiter --------------------------------------------
/** Runs inside juce::dsp::Oversampling: 4x at fs <= 48 kHz, 2x at fs >= 88.2 kHz,
    filterHalfBandPolyphaseIIR (minimum phase; linear-phase FFT forbidden, §4.6).
    3 ms look-ahead delay line; gain computed from the true-peak envelope of the
    DELAYED signal (§4.6 literal); linked stereo; adaptive release 60-300 ms + 30 ms hold. */
class LoudshotLimiter
{
public:
    LoudshotLimiter() = default;

    /** factorExponent: 2 -> 4x, 1 -> 2x (§0.7/§4.6). */
    void prepare (double fs, int maxBlockSamples, int numChannels, int factorExponent)
    {
        sampleRate = fs;
        channels = numChannels;
        osFactor = factorExponent;
        oversampledRate = fs * (1 << factorExponent);

        oversampler = std::make_unique<juce::dsp::Oversampling<float>> (
            static_cast<size_t> (numChannels),
            static_cast<size_t> (factorExponent),
            juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR,
            true, true);

        oversampler->initProcessing (static_cast<size_t> (std::max (16, maxBlockSamples)));

        // look-ahead 3 ms (§0.7; allowed tuning 1.5-5 ms) expressed in OS-domain samples
        lookAheadSamplesOs = (int) std::lround (0.003 * oversampledRate);

        for (auto& delay : lookBuffer)
            delay.assign (static_cast<std::size_t> (lookAheadSamplesOs + 1), 0.0f);
        lookWrite.fill (0);

        setCeilingDb (-2.0f);
        setReleaseMs (300.0f);
        reset();
    }

    int getLatencyInSamples() const noexcept
    {
        // §4.7 total latency = OS filter latency + look-ahead (base-rate domain).
        if (oversampler == nullptr)
            return 0;
        return (int) std::lround ((double) oversampler->getLatencyInSamples()
                                  + 0.003 * sampleRate);
    }

    void setCeilingDb (float ceilingDbTP) noexcept
    {
        targetCeilingDb = juce::jmin (ceilingDbTP, -1.0f);   // §0.7 hard clamp: never warmer than -1.0 dBTP
    }

    void setReleaseMs (float releaseMs) noexcept
    {
        targetReleaseMs = juce::jlimit (60.0f, 300.0f, releaseMs);   // §4.6 adaptive range
    }

    void syncControls() noexcept
    {
        if (std::fabs (targetCeilingDb - currentCeilingDb) > 1.0e-5f)
        {
            currentCeilingDb = targetCeilingDb;
            ceilingLin = loudshotDbToLin (currentCeilingDb);
        }

        if (std::fabs (targetReleaseMs - currentReleaseMs) > 1.0e-3f)
        {
            currentReleaseMs = targetReleaseMs;
            const double seconds = std::max (0.0001, (double) currentReleaseMs * 0.001);
            releaseCoeff = static_cast<float> (1.0 - std::exp (-1.0 / (oversampledRate
                                                                       * std::max (0.0001, seconds))));
        }

        holdSamples = (int) std::lround (0.030 * oversampledRate);    // 30 ms hold (§4.6)
    }

    /** Access to the internal tack-sharp polyphase IIR oversampler, used by the chain
        to run processSamplesUp/Down around the brickwall stage (§4.6). */
    juce::dsp::Oversampling<float>& getOversampler() noexcept { return *oversampler; }

    void reset() noexcept
    {
        if (oversampler != nullptr)
            oversampler->reset();
        for (auto& delay : lookBuffer)
            std::fill (delay.begin(), delay.end(), 0.0f);
        lookWrite.fill (0);
        env = 0.0f;
        holdCounter = 0;
    }

    /** Process one block at OS rate (block IS the oversampled-input AudioBlock).
        Returns average gain reduction in dB (< 0 = reduction). */
    float processBlock (juce::dsp::AudioBlock<float>& block, float& truePeakL, float& truePeakR) noexcept
    {
        const int n  = (int) block.getNumSamples();
        const int nc = juce::jmin (channels, (int) block.getNumChannels());

        syncControls();

        float grSum = 0.0f;
        float maxL = 0.0f, maxR = 0.0f;

        for (int i = 0; i < n; ++i)
        {
            float delayed[2] = { 0.0f, 0.0f };
            float envIn = 0.0f;

            for (int c = 0; c < nc; ++c)
            {
                auto* data = block.getChannelPointer (static_cast<size_t> (c));
                const float x = data[i];

                // look-ahead delay (write-then-read with readIndex = write - lookAhead)
                auto& buf = lookBuffer[static_cast<std::size_t> (c)];
                auto& w = lookWrite[static_cast<std::size_t> (c)];
                const int cap = static_cast<int> (buf.size());
                const int readIdx = (w - lookAheadSamplesOs + cap) % cap;

                delayed[c] = buf[static_cast<std::size_t> (readIdx)];
                buf[static_cast<std::size_t> (w)] = x;
                w = (w + 1) % cap;

                envIn = std::max (envIn, std::abs (delayed[c]));
            }

            // true-peak envelope of the DELAYED signal (§4.6): instant rise + hold, exp release
            if (envIn > env)
            {
                env = envIn;
                holdCounter = holdSamples;
            }
            else if (holdCounter > 0)
            {
                --holdCounter;
            }
            else
            {
                env *= (1.0f - releaseCoeff);
            }

            const float gain = juce::jmin (1.0f, ceilingLin / std::max (env, 1.0e-9f));
            grSum += loudshotLinToDb (gain);       // dB, <= 0

            for (int c = 0; c < nc; ++c)
            {
                auto* data = block.getChannelPointer (static_cast<size_t> (c));
                const float y = delayed[c] * gain;

                if (c == 0)       maxL = std::max (maxL, std::abs (y));
                else if (c == 1)  maxR = std::max (maxR, std::abs (y));

                data[i] = y;
            }
        }

        truePeakL = loudshotLinToDb (maxL);
        truePeakR = loudshotLinToDb (nc > 1 ? maxR : maxL);

        return grSum / static_cast<float> (n);     // signed negative = reduction (report dB)
    }

private:
    double sampleRate = 48000.0;
    double oversampledRate = 48000.0;
    int osFactor = 2;
    int channels = 2;
    int lookAheadSamplesOs = 0;
    int holdSamples = 0;

    std::unique_ptr<juce::dsp::Oversampling<float>> oversampler;
    std::array<std::vector<float>, 2> lookBuffer {};
    std::array<int, 2> lookWrite {};

    float targetCeilingDb = -2.0f;
    float currentCeilingDb = -2.0f;
    float ceilingLin = loudshotDbToLin (-2.0f);

    float targetReleaseMs = 300.0f;
    float currentReleaseMs = 300.0f;
    float releaseCoeff = 0.0f;

    float env = 0.0f;
    int holdCounter = 0;
};

//==============================================================================
// Full chain ---------------------------------------------------------------- */
/** Bundles §4.1 -> §4.8. All AI-modulated/audio controls route through juce::SmoothedValue
    (ramp >= 50 ms here, satisfying the >= 20 ms mandate of §0.6/§3.3). */
class LoudshotChain final
{
public:
    LoudshotChain() = default;

    void prepare (double newSampleRate, int maxBlockSamples)
    {
        this->sampleRate = newSampleRate;
        channels = 2;

        // §0.6: every parameter ramps through a SmoothedValue; 50 ms >= the 20 ms floor.
        constexpr float kRampSeconds = 0.05f;

        inputGainSmooth.reset (newSampleRate, kRampSeconds);
        outTrimSmooth.reset (newSampleRate, kRampSeconds);
        hpLogSmooth.reset (newSampleRate, kRampSeconds);
        exciterKSmooth.reset (newSampleRate, kRampSeconds);
        shelfTrimSmooth.reset (newSampleRate, kRampSeconds);
        mudSmooth.reset (newSampleRate, kRampSeconds);
        presenceSmooth.reset (newSampleRate, kRampSeconds);
        airSmooth.reset (newSampleRate, kRampSeconds);
        compThrSmooth.reset (newSampleRate, kRampSeconds);
        compAttSmooth.reset (newSampleRate, kRampSeconds);
        compRelSmooth.reset (newSampleRate, kRampSeconds);
        limRelSmooth.reset (newSampleRate, kRampSeconds);
        ceilingSmooth.reset (newSampleRate, kRampSeconds);

        const LoudshotChainSettings neutral;
        setCurrentAndTarget (neutral);

        hpf[0].prepare (newSampleRate); hpf[1].prepare (newSampleRate);
        exciter[0].prepare (newSampleRate); exciter[1].prepare (newSampleRate);
        eq[0].prepare (newSampleRate); eq[1].prepare (newSampleRate);
        comp.prepare (newSampleRate);

        limiter.prepare (newSampleRate, maxBlockSamples, channels, oversamplingExponentFor (newSampleRate));

        blockCeiling = neutral.limiterCeilingDbTP;
    }

    void reset()
    {
        hpf[0].reset(); hpf[1].reset();
        exciter[0].reset(); exciter[1].reset();
        eq[0].reset(); eq[1].reset();
        comp.reset();
        limiter.reset();
    }

    /** Called once per processBlock with the current §9/AI-internal targets. */
    void applySettings (const LoudshotChainSettings& s) noexcept
    {
        inputGainSmooth.setTargetValue (s.inputGainDb);
        outTrimSmooth.setTargetValue (s.outTrimDb);
        hpLogSmooth.setTargetValue (std::log (std::max (20.0f, s.hpCutoffHz)));   // log-domain smoothing (§4.2)
        exciterKSmooth.setTargetValue (juce::jlimit (1.0f, 3.0f, s.exciterDriveK));   // §3.3 range
        shelfTrimSmooth.setTargetValue (s.shelfLowTrimDb);
        mudSmooth.setTargetValue (s.mudCutDb);
        presenceSmooth.setTargetValue (s.presenceDb);
        airSmooth.setTargetValue (s.airDb);
        compThrSmooth.setTargetValue (s.compThresholdDb);
        compAttSmooth.setTargetValue (juce::jlimit (10.0f, 30.0f, s.compAttackMs));   // §4.5 range
        compRelSmooth.setTargetValue (juce::jlimit (60.0f, 300.0f, s.compReleaseMs)); // §4.5 range
        limRelSmooth.setTargetValue (juce::jlimit (60.0f, 300.0f, s.limiterReleaseMs)); // §4.6 range
        ceilingSmooth.setTargetValue (juce::jmin (s.limiterCeilingDbTP, -1.0f));       // §0.7 clamp
    }

    int getLatencyInSamples() const noexcept
    {
        return limiter.getLatencyInSamples();
    }

    void process (juce::AudioBuffer<float>& buffer, LoudshotChainReport& report) noexcept
    {
        const int n  = buffer.getNumSamples();
        const int nc = juce::jmin (channels, (int) buffer.getNumChannels());
        if (n <= 0 || nc <= 0)
        {
            report.grCompDb = 0.0f;
            report.grLimDb  = 0.0f;
            report.truePeakLdBTP = -60.0f;
            report.truePeakRdBTP = -60.0f;
            return;
        }

        advanceControlRamps (n);
        updateBlockCoefficients();

        // §4.1 input gain (per-sample SmoothedValue; pre-detector placement per §2 topology)
        for (int i = 0; i < n; ++i)
        {
            const float inputGain = inputGainSmooth.getNextValue();
            const float gain = loudshotDbToLin (inputGain);
            for (int c = 0; c < nc; ++c)
                buffer.getWritePointer (c)[i] *= gain;
        }

        // base-rate stages (§2: HPF -> exciter -> dynamic EQ)
        for (int c = 0; c < nc; ++c)
        {
            auto* data = buffer.getWritePointer (c);
            auto& hpF = hpf[c];
            auto& ex = exciter[c];
            auto& eqF = eq[c];

            for (int i = 0; i < n; ++i)
                data[i] = hpF.process (data[i]);

            for (int i = 0; i < n; ++i)
                data[i] = ex.process (data[i]);

            for (int i = 0; i < n; ++i)
                data[i] = eqF.process (data[i]);
        }

        // §4.5 glue compressor (stereo-linked, single instance; the shared gain is the link)
        comp.beginBlock (blockThr, blockAttack, blockRelease);
        report.grCompDb = comp.processBlock (buffer);

        // §4.6 true-peak brickwall limiter (polyphase IIR oversampling + 3 ms look-ahead)
        juce::dsp::AudioBlock<float> block (buffer);
        auto& os = limiter.getOversampler();
        auto oversampledBlock = os.processSamplesUp (block);
        report.grLimDb = limiter.processBlock (oversampledBlock, report.truePeakLdBTP, report.truePeakRdBTP);
        os.processSamplesDown (block);

        // §4.8 final output trim (post-limiter, §2 topology)
        const float outTrimLin = loudshotDbToLin (blockOutTrim);
        for (int c = 0; c < nc; ++c)
        {
            auto* data = buffer.getWritePointer (c);
            for (int i = 0; i < n; ++i)
                data[i] *= outTrimLin;
        }
    }

private:
    static int oversamplingExponentFor (double fs) noexcept
    {
        // §0.7/§4.6: 4x (2^2) at fs <= 48 kHz, 2x (2^1) at fs >= 88.2 kHz.
        // The unspecified gap 48.1-88.1 kHz keeps 4x so true-peak headroom is never reduced
        // below the spec's low-rate behavior (P4: documented conservative derivation).
        return fs >= 88200.0 ? 1 : 2;
    }

    void setCurrentAndTarget (const LoudshotChainSettings& s) noexcept
    {
        inputGainSmooth.setCurrentAndTargetValue (s.inputGainDb);
        outTrimSmooth.setCurrentAndTargetValue (s.outTrimDb);
        hpLogSmooth.setCurrentAndTargetValue (std::log (std::max (20.0f, s.hpCutoffHz)));
        exciterKSmooth.setCurrentAndTargetValue (s.exciterDriveK);
        shelfTrimSmooth.setCurrentAndTargetValue (s.shelfLowTrimDb);
        mudSmooth.setCurrentAndTargetValue (s.mudCutDb);
        presenceSmooth.setCurrentAndTargetValue (s.presenceDb);
        airSmooth.setCurrentAndTargetValue (s.airDb);
        compThrSmooth.setCurrentAndTargetValue (s.compThresholdDb);
        compAttSmooth.setCurrentAndTargetValue (s.compAttackMs);
        compRelSmooth.setCurrentAndTargetValue (s.compReleaseMs);
        limRelSmooth.setCurrentAndTargetValue (s.limiterReleaseMs);
        ceilingSmooth.setCurrentAndTargetValue (s.limiterCeilingDbTP);
    }

    void advanceControlRamps (int numSamples) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
        {
            outTrimSmooth.getNextValue();
            hpLogSmooth.getNextValue();
            exciterKSmooth.getNextValue();
            shelfTrimSmooth.getNextValue();
            mudSmooth.getNextValue();
            presenceSmooth.getNextValue();
            airSmooth.getNextValue();
            compThrSmooth.getNextValue();
            compAttSmooth.getNextValue();
            compRelSmooth.getNextValue();
            limRelSmooth.getNextValue();
            ceilingSmooth.getNextValue();
        }
    }

    void updateBlockCoefficients() noexcept
    {
        blockHp   = std::exp (hpLogSmooth.getCurrentValue());
        blockK    = exciterKSmooth.getCurrentValue();
        blockMud  = mudSmooth.getCurrentValue();
        blockPres = presenceSmooth.getCurrentValue();
        blockTrim = shelfTrimSmooth.getCurrentValue();
        blockAir  = airSmooth.getCurrentValue();
        blockThr  = compThrSmooth.getCurrentValue();
        blockAttack = compAttSmooth.getCurrentValue();
        blockRelease = compRelSmooth.getCurrentValue();
        blockCeiling = jmin (ceilingSmooth.getCurrentValue(), -1.0f);
        blockLimRelease = limRelSmooth.getCurrentValue();
        blockOutTrim = outTrimSmooth.getCurrentValue();

        hpf[0].updateCoeffs (blockHp);
        hpf[1].updateCoeffs (blockHp);
        exciter[0].updateCoeffs (90.0f, blockK);     // LR4 crossover fixed @90 Hz (§4.3)
        exciter[1].updateCoeffs (90.0f, blockK);
        eq[0].updateCoeffs (blockTrim, blockMud, blockPres, blockAir);
        eq[1].updateCoeffs (blockTrim, blockMud, blockPres, blockAir);

        limiter.setCeilingDb (blockCeiling);
        limiter.setReleaseMs (blockLimRelease);
    }

    double sampleRate = 48000.0;
    int channels = 2;

    // smoothed controls (§0.6)
    juce::SmoothedValue<float> inputGainSmooth, outTrimSmooth;
    juce::SmoothedValue<float> hpLogSmooth, exciterKSmooth;
    juce::SmoothedValue<float> shelfTrimSmooth, mudSmooth, presenceSmooth, airSmooth;
    juce::SmoothedValue<float> compThrSmooth, compAttSmooth, compRelSmooth;
    juce::SmoothedValue<float> limRelSmooth, ceilingSmooth;

    LoudshotAdaptiveHPF hpf[2];
    LoudshotExciter exciter[2];
    LoudshotDynamicEQ eq[2];
    LoudshotCompressor comp;
    LoudshotLimiter limiter;

    float blockHp = 60.0f, blockK = 1.0f;
    float blockTrim = 0.0f, blockMud = 0.0f, blockPres = 0.0f, blockAir = 0.0f;
    float blockThr = 6.0f, blockAttack = 25.0f, blockRelease = 150.0f;
    float blockLimRelease = 300.0f, blockCeiling = -2.0f;
    float blockOutTrim = 0.0f;
};