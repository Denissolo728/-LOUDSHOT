// Spec refs: §3 (AI Engine), §3.2 (feature extraction every 2048 samples, FFT 4096 Hann hop 2048),
//            §3.3 (decision matrix with hysteresis + slew - hard rules), §3.4 (AI intensity),
//            §0.6 (Real-Time contract), §13 Phase 3 (Gate G3: T8 hysteresis/dwell, T9 servo slew).
//
// Design decisions (documented per §0.4/§0.8):
//   * dB outputs are pre-scaled by aiIntensity/100 and moved through a slew limiter with a
//     hard ±0.5 dB/s cap (Gate T9, directly measurable). k (exciter drive) and the HPF cutoff
//     are non-dB controllers, so they slew at 0.5 /s and 5 Hz/s respectively.
//   * Every rule rides a HysteresisGate: T_off = 0.9 x T_on, minimum dwell 500 ms (Gate T8).
//   * The input-gain loudness servo commands a proportional step capped by the intensity-
//     scaled 0.5 dB/s slew; at 0% intensity every servo target defaults to neutral (unity).
//   * ANALYZE (§3.1) is not wired (host offline rendering); LIVE convergence is the fallback
//     path the gate measures.
#pragma once

#include "LoudshotMetering.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace LoudshotAI
{

// §3.3 constants
inline constexpr float kMinDwellSeconds   = 0.5f;
inline constexpr float kHysteresisRatio   = 0.9f;
inline constexpr float kDBSlewPerSecond   = 0.5f;
inline constexpr float kServiceSlewMax    = 0.5f;     // conservative cap for the servos also
inline constexpr float kMaxServoTravelDb   = 12.0f;
inline constexpr float kCompGrTargetDb     = 2.5f;
inline constexpr float kCompThresholdMin   = -40.0f;
inline constexpr float kCompThresholdNeutral = 6.0f;
inline constexpr float kShelfTrimMaxDb     = 1.5f;     // §4.4 band 1 range (exciter trim)

// §3.2 feature constants
inline constexpr int   kFeatureHop         = 2048;
inline constexpr int   kFftSize            = 4096;
inline constexpr int   kSpeechWindowHops   = 10;       // ~400 ms at 2048/48k hops (42.7 ms)
inline constexpr float kSpeechCrestMinDb   = 8.0f;
inline constexpr float kSpeechCrestMaxDb   = 20.0f;
inline constexpr float kSpeechModRatio     = 0.30f;    // 1-8 Hz modulation significance
inline constexpr float kSubRatioLight      = 0.35f;    // §3.3 exciter trigger
inline constexpr float kSubRatioHeavy      = 0.50f;    // §3.3 HPF trigger
inline constexpr float kMudRatioLight      = 0.50f;    // mud index trigger
inline constexpr float kSpeechPresenceDb   = 3.5f;
inline constexpr float kSpeechAirDb        = 1.5f;
inline constexpr float kMudMaxCutDb        = -4.0f;
inline constexpr float kExciterKMax        = 3.0f;
inline constexpr float kHPFMax             = 90.0f;
inline constexpr float kHPFMin             = 60.0f;
inline constexpr float kSpeechAttackMs     = 25.0f;    // §4.5 adaptive attack
inline constexpr float kDefaultAttackMs    = 12.0f;

//==============================================================================
/** §3.3 hysteresis gate: fires above tOn, releases below 0.9*tOn, and every transition
    is pending for the minimum 500 ms dwell: the signal must STAY in the triggering region
    for a full dwell, otherwise the transition is cancelled (no flapping - Gate T8). */
class HysteresisGate
{
public:
    void prepare (double fs) noexcept
    {
        sampleRate = fs;
        reset();
    }

    void reset() noexcept { active = false; pendingActivate = 0.0; pendingRelease = 0.0; }

    bool process (float value, float tOn) noexcept
    {
        const float tOff = tOn * kHysteresisRatio;
        const float dt   = static_cast<float> (1.0 / sampleRate);

        if (active)
        {
            if (value < tOff)
            {
                if (pendingRelease <= 0.0)
                    pendingRelease = kMinDwellSeconds;
                else
                    pendingRelease -= dt;

                if (pendingRelease <= 0.0)
                {
                    active         = false;
                    pendingRelease = 0.0;
                }
            }
            else
            {
                pendingRelease = 0.0;   // signal recovered during dwell -> keep active
            }
        }
        else
        {
            if (value >= tOn)
            {
                if (pendingActivate <= 0.0)
                    pendingActivate = kMinDwellSeconds;
                else
                    pendingActivate -= dt;

                if (pendingActivate <= 0.0)
                {
                    active           = true;
                    pendingActivate  = 0.0;
                }
            }
            else
            {
                pendingActivate = 0.0;   // trigger lapsed during dwell -> stay inactive
            }
        }

        return active;
    }

    bool isActive() const noexcept { return active; }

private:
    double sampleRate = 48000.0;
    bool active = false;
    double pendingActivate = 0.0;
    double pendingRelease  = 0.0;
};

//==============================================================================
/** §3.3 slew limiter: moves `current` toward `target` at most `maxRatePerSecond` per
    second (hard cap, Gate T9). RT-safe: one multiply + clamp per sample. */
class SlewLimiter
{
public:
    void prepare (double fs) noexcept { sampleRate = fs; }

    void snap (float value) noexcept { current = value; }

    float get() const noexcept { return current; }

    float process (float target, float maxRatePerSecond) noexcept
    {
        const float maxStep = maxRatePerSecond / static_cast<float> (sampleRate);
        const float diff    = target - current;
        current            += juce::jlimit (-maxStep, maxStep, diff);
        return current;
    }

private:
    double sampleRate = 48000.0;
    float current = 0.0f;
};

//==============================================================================
/** §3 engine: feature extraction (speech band, sub-bass ratio, mud index) at the 2048-sample
    hop + FFT 4096 Hann, decision matrix with hysteresis, slew-limited outputs and the loudness /
    compressor servos. Purely feedforward and allocation-free inside the audio thread. */
class LoudshotAIEngine
{
public:
    struct Desired
    {
        float presenceDb   = 0.0f;
        float airDb        = 0.0f;
        float mudCutDb     = 0.0f;
        float exciterK     = 1.0f;
        float hpfCutoffHz  = kHPFMin;
        float shelfTrimDb  = 0.0f;      // derived: +0.75 dB per exciter k step
        float compAttackMs = kDefaultAttackMs;
        float compReleaseMs = 150.0f;
        float limiterReleaseMs = 300.0f;
        bool speechActive  = false;
        bool subHeavy      = false;
    };

    struct State
    {
        float presenceDb      = 0.0f;
        float airDb           = 0.0f;
        float mudCutDb        = 0.0f;
        float exciterK        = 1.0f;
        float hpfCutoffHz     = kHPFMin;
        float shelfTrimDb     = 0.0f;
        float compAttackMs    = kDefaultAttackMs;
        float compReleaseMs   = 150.0f;
        float limiterReleaseMs = 300.0f;
        float compThresholdDb = kCompThresholdNeutral;
        float inputGainDb     = 0.0f;   // loudness-servo offset (summed with manual gain)
        bool speechActive     = false;
        bool subHeavy         = false;
    };

    void prepare (double fs, int) noexcept
    {
        sampleRate = fs;

        speechHP.setButterworthHighPass (300.0, fs);
        speechLP.setButterworthLowPass  (3400.0, fs);
        mudHP.setButterworthHighPass (250.0, fs);
        mudLP.setButterworthLowPass  (500.0, fs);

        speechEnv.prepare (fs, 10.0f, 300.0f);
        mudEnv.prepare (fs, 150.0f, 300.0f);
        broadEnv.prepare (fs, 150.0f, 300.0f);
        envLowCoef = static_cast<float> (1.0 - std::exp (-2.0 * juce::MathConstants<double>::pi * 1.5 / fs));

        gSpeech.prepare (fs);
        gExciter.prepare (fs);
        gSubHeavy.prepare (fs);
        gMud.prepare (fs);

        for (SlewLimiter* s : slewTable)  s->prepare (fs);

        for (int i = 0; i < kFftSize; ++i)
            window[i] = static_cast<float> (0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi
                                                                  * (double) i / (double) (kFftSize - 1)));

        reset();
    }

    void reset() noexcept
    {
        speechHP.reset(); speechLP.reset();
        mudHP.reset();  mudLP.reset();
        speechEnv.reset(); mudEnv.reset(); broadEnv.reset();

        gSpeech.reset(); gExciter.reset(); gSubHeavy.reset(); gMud.reset();
        for (SlewLimiter* s : slewTable)  s->snap (0.0f);

        envLowState = 0.0f;
        grAvg = 0.0f;

        fftWrite = 0;
        fftRing.fill (0.0f);
        fftBuf.fill (0.0f);

        featureSamples = 0;
        hopPeak = 0.0f;
        hopEnvSq = 0.0f;
        hopModSq = 0.0f;
        hopMudEnv = 0.0f;
        hopBroadEnv = 0.0f;

        spIdx = 0;
        speechPeak.fill (0.0f);
        speechMs.fill (0.0f);
        speechModMs.fill (0.0f);

        subRatioLast = 0.0f;
        mudRatioLast = 0.0f;
        crestDbLast  = 0.0f;

        desired = {};
        state = {};
        state.compThresholdDb = kCompThresholdNeutral;
    }

    /** Audio thread. Feed the stereo input (pre-blend); features accumulate internally. */
    void processSample (float l, float r) noexcept
    {
        const float mid = 0.5f * (l + r);

        // speech band envelope (300-3400 Hz)
        const float band = speechLP.process (speechHP.process (mid));
        const float env  = speechEnv.process (band);
        envLowState     += envLowCoef * (env - envLowState);
        const float mod  = env - envLowState;

        // mud band (250-500 Hz) and broadband envelope followers (RMS-style, §4.4 ballistics)
        const float mudEnvV   = mudEnv.process (mudLP.process (mudHP.process (mid)));
        const float broadEnvV = broadEnv.process (mid);

        if (env > hopPeak)   hopPeak = env;
        hopEnvSq   += env * env;
        hopModSq   += mod * mod;
        hopMudEnv  += mudEnvV;
        hopBroadEnv += broadEnvV;
        ++featureSamples;

        // mid ring for the 4096-pt FFT (hop 2048)
        fftRing[fftWrite] = mid;
        fftWrite = (fftWrite + 1) % kFftSize;

        if (featureSamples >= kFeatureHop)
            runFeatures();
    }

    /** Audio-thread tail of each processBlock: advances servos / slews. */
    void updateControls (float dt, float shortTermLufs, float avgCompGrDb,
                         float targetLufs, float aiIntensity) noexcept
    {
        const float I = juce::jlimit (0.0f, 1.0f, aiIntensity * 0.01f);
        const float safeDt = juce::jlimit (1.0f / 192000.0f, 0.5f, dt);

        // smoothed compressor gain reduction (~1 s time constant)
        const float grCoef = static_cast<float> (1.0 - std::exp (-std::max (0.0, (double) safeDt)));
        grAvg += grCoef * (avgCompGrDb - grAvg);

        // §3.4: AI dB moves are scaled by intensity, then slew-limited (target pre-slew)
        const float presenceTarget = desired.presenceDb * I;
        const float airTarget      = desired.airDb * I;
        const float mudTarget      = desired.mudCutDb * I;
        const float kTarget        = 1.0f + (desired.exciterK - 1.0f) * I;
        const float hpTarget       = kHPFMin + (desired.hpfCutoffHz - kHPFMin) * I;
        const float trimTarget     = desired.shelfTrimDb * I;

        state.presenceDb  = sPresence.process (presenceTarget, kDBSlewPerSecond);
        state.airDb       = sAir.process (airTarget, kDBSlewPerSecond);
        state.mudCutDb    = sMud.process (mudTarget, kDBSlewPerSecond);
        state.shelfTrimDb = sShelfTrim.process (trimTarget, kDBSlewPerSecond);
        state.exciterK    = sK.process (kTarget, kServiceSlewMax);
        state.hpfCutoffHz = sHpf.process (hpTarget, 5.0f);
        state.compAttackMs = desired.compAttackMs;
        state.compReleaseMs = desired.compReleaseMs;
        state.limiterReleaseMs = desired.limiterReleaseMs;

        // loudness servo: input-gain offset toward the §11 target (proportional step,
        // slew-capped; at 0% intensity the offset decays back to unity).
        float offset = state.inputGainDb;
        if (I > 0.0f)
        {
            const float err     = targetLufs - shortTermLufs;
            const float stepCap = kDBSlewPerSecond * I * safeDt;
            offset += juce::jlimit (-stepCap, stepCap, err * 0.20f);
            offset  = juce::jlimit (-kMaxServoTravelDb, kMaxServoTravelDb, offset);
        }
        else
        {
            const float step = kDBSlewPerSecond * safeDt;
            offset += juce::jlimit (-step, step, -offset);
        }
        state.inputGainDb = offset;

        // compressor threshold servo: holds ~2.5 dB average GR during active passages.
        float thr = state.compThresholdDb;
        if (I > 0.0f)
        {
            const float need    = -kCompGrTargetDb - grAvg;     // grAvg is negative
            const float stepCap = kServiceSlewMax * safeDt;
            thr += juce::jlimit (-stepCap, stepCap, need * 0.15f);
            thr  = juce::jlimit (kCompThresholdMin, kCompThresholdNeutral, thr);
        }
        else
        {
            thr = juce::jlimit (kCompThresholdMin, kCompThresholdNeutral, thr);
        }
        state.compThresholdDb = thr;

        state.speechActive = desired.speechActive;
        state.subHeavy     = desired.subHeavy;
    }

    const State& getState() const noexcept { return state; }

    float getLastSubRatio() const noexcept { return subRatioLast; }
    float getLastMudRatio() const noexcept { return mudRatioLast; }
    float getCrestDb() const noexcept { return crestDbLast; }
    float getGrAvg() const noexcept { return grAvg; }

private:
    void runFeatures() noexcept
    {
        const float hopN = static_cast<float> (featureSamples);
        const float hopMs    = hopEnvSq  / hopN;
        const float hopModMs = hopModSq  / hopN;
        const float mudEnvV  = hopMudEnv / hopN;
        const float broadEnvV = hopBroadEnv / hopN;

        // ~400 ms speech-band window (crest + 1-8 Hz modulation)
        speechPeak[spIdx]  = hopPeak;
        speechMs[spIdx]    = hopMs;
        speechModMs[spIdx] = hopModMs;
        spIdx = (spIdx + 1) % kSpeechWindowHops;

        float peak = 0.0f, msSum = 0.0f, modSum = 0.0f;
        for (int k = 0; k < kSpeechWindowHops; ++k)
        {
            peak   = std::max (peak, speechPeak[k]);
            msSum += speechMs[k];
            modSum += speechModMs[k];
        }

        const float rms = std::sqrt (msSum / (float) kSpeechWindowHops);
        const float modRms = std::sqrt (modSum / (float) kSpeechWindowHops);

        crestDbLast = 0.0f;
        if (rms > 1.0e-5f)
            crestDbLast = 20.0f * std::log10 (peak / rms);

        const bool crestOk  = crestDbLast >= kSpeechCrestMinDb && crestDbLast <= kSpeechCrestMaxDb;
        const bool modOk    = rms > 1.0e-4f && modRms > kSpeechModRatio * rms;
        desired.speechActive = gSpeech.process (crestOk && modOk ? 1.0f : 0.0f, 0.5f);
        desired.presenceDb   = desired.speechActive ? kSpeechPresenceDb : 0.0f;
        desired.airDb        = desired.speechActive ? kSpeechAirDb : 0.0f;
        desired.compAttackMs = desired.speechActive ? kSpeechAttackMs : kDefaultAttackMs;
        desired.compReleaseMs = desired.speechActive ? 100.0f : 150.0f;
        desired.limiterReleaseMs = desired.speechActive ? 200.0f : 300.0f;

        runFftSubRatio();

        const bool subLight = gExciter.process (subRatioLast, kSubRatioLight);
        desired.exciterK = subLight
            ? 1.0f + (kExciterKMax - 1.0f) * juce::jlimit (0.0f, 1.0f,
                                      (subRatioLast - kSubRatioLight) / (kSubRatioHeavy - kSubRatioLight))
            : 1.0f;
        desired.shelfTrimDb = (desired.exciterK - 1.0f) * kShelfTrimMaxDb * 0.5f;   // +0.75 dB at k=2

        desired.subHeavy = gSubHeavy.process (subRatioLast, kSubRatioHeavy);
        desired.hpfCutoffHz = desired.subHeavy ? kHPFMax : kHPFMin;

        mudRatioLast = broadEnvV > 1.0e-6f ? mudEnvV / broadEnvV : 0.0f;
        const bool mudOn = gMud.process (mudRatioLast, kMudRatioLight);
        desired.mudCutDb = mudOn
            ? kMudMaxCutDb * juce::jlimit (0.0f, 1.0f, (mudRatioLast - kMudRatioLight) / 0.35f)
            : 0.0f;

        featureSamples = 0;
        hopPeak = 0.0f;
        hopEnvSq = 0.0f;
        hopModSq = 0.0f;
        hopMudEnv = 0.0f;
        hopBroadEnv = 0.0f;
    }

    // copy the contiguous Hann-windowed mid block into the first half; the JUCE real FFT
    // contract requires a 2 * getSize() buffer (second half is calculation scratch).
    void runFftSubRatio() noexcept
    {
        for (int i = 0; i < kFftSize; ++i)
            fftBuf[i] = fftRing[(fftWrite + i) % kFftSize] * window[i];

        fft.performRealOnlyForwardTransform (fftBuf.data());

        const double binHz = sampleRate / (double) kFftSize;
        const int subMaxBin = (int) std::floor (90.0 / binHz);

        double sub = 0.0, total = 0.0;
        for (int k = 1; k < kFftSize / 2; ++k)     // exclude DC (bin 0); Nyquist is negligible
        {
            const double re = fftBuf[2 * k];
            const double im = fftBuf[2 * k + 1];
            const double mag2 = re * re + im * im;
            total += mag2;
            if (k <= subMaxBin)
                sub += mag2;
        }

        subRatioLast = total > 1.0e-18 ? static_cast<float> (sub / total) : 0.0f;
    }

    double sampleRate = 48000.0;

    LoudshotBiquad speechHP, speechLP;
    LoudshotBiquad mudHP, mudLP;
    LoudshotEnvelopeFollower speechEnv, mudEnv, broadEnv;
    float envLowCoef = 0.0f;
    float envLowState = 0.0f;

    juce::dsp::FFT fft { 12 };                       // 4096-pt
    std::array<float, kFftSize> fftRing {};
    std::array<float, kFftSize> window {};
    std::array<float, kFftSize * 2> fftBuf {};   // 2N: JUCE real-FFT scratch contract
    int fftWrite = 0;

    int featureSamples = 0;
    float hopPeak = 0.0f;
    float hopEnvSq = 0.0f;
    float hopModSq = 0.0f;
    float hopMudEnv = 0.0f;
    float hopBroadEnv = 0.0f;

    std::array<float, kSpeechWindowHops> speechPeak {};
    std::array<float, kSpeechWindowHops> speechMs {};
    std::array<float, kSpeechWindowHops> speechModMs {};
    int spIdx = 0;

    HysteresisGate gSpeech, gExciter, gSubHeavy, gMud;

    SlewLimiter sPresence, sAir, sMud, sShelfTrim, sK, sHpf;
    SlewLimiter* slewTable[6] = { &sPresence, &sAir, &sMud, &sShelfTrim, &sK, &sHpf };

    float subRatioLast = 0.0f;
    float mudRatioLast = 0.0f;
    float crestDbLast  = 0.0f;
    float grAvg = 0.0f;

    Desired desired {};
    State state {};
};

}   // namespace LoudshotAI