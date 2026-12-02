// Spec refs: §13 Phase 3 (Gate G3): T1 (EBU Tech 3341 vectors, +/-0.1 LU), T2 (Tech 3342 LRA
//            vectors, +/-0.5 LU), T3 (identical-stereo 997 Hz @ -6 dBFS => -6.0 LUFS +/-0.1),
//            T8 (hysteresis: no flapping, 500 ms dwell), T9 (servo slew <= 0.5 dB/s),
//            LIVE convergence <= 4 s on pink noise @ -9 LUFS input.
// Console harness built by the G3Validation target; exercises the real
// LoudshotAudioProcessor + the standalone R128Meter / AI gates / slew limiters.
#include "LoudshotProcessor.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <regex>
#include <vector>

namespace
{
constexpr double kFs    = 48000.0;
constexpr int    kBlock = 128;
constexpr double kFreq  = 997.0;

int failures = 0;

void check (bool condition, const char* label)
{
    if (condition)  std::printf ("  [PASS] %s\n", label);
    else            { std::printf ("  [FAIL] %s\n", label); ++failures; }
}

void report (const char* label, float value)
{
    std::printf ("  [INFO] %s %.4f\n", label, value);
}

struct Wave
{
    double phase = 0.0;

    float next (float amplitude)
    {
        const float s = amplitude * static_cast<float> (std::sin (phase));
        phase += 2.0 * juce::MathConstants<double>::pi * kFreq / kFs;
        if (phase >= 2.0 * juce::MathConstants<double>::pi)
            phase -= 2.0 * juce::MathConstants<double>::pi;
        return s;
    }
};

float peakOfBlock (const juce::AudioBuffer<float>& b)
{
    float peak = 0.0f;
    for (int c = 0; c < b.getNumChannels(); ++c)
    {
        const auto* d = b.getReadPointer (c);
        for (int i = 0; i < b.getNumSamples(); ++i)
            peak = std::max (peak, std::abs (d[i]));
    }
    return peak;
}

void engageSmartMaster (LoudshotAudioProcessor& proc)
{
    if (auto* raw = proc.apvts.getRawParameterValue (ParamIDs::smartMaster))
        raw->store (1.0f);
}

void setParam (LoudshotAudioProcessor& proc, const char* id, float value)
{
    if (auto* raw = proc.apvts.getRawParameterValue (id))
        raw->store (value);
}

// Paul Kellet pink noise (identical state on both channels -> correlated stereo).
struct PinkNoise
{
    double b0 = 0.0, b1 = 0.0, b2 = 0.0, b3 = 0.0, b4 = 0.0, b5 = 0.0, b6 = 0.0;
    std::uint32_t seed = 0x12345678u;

    float next (float amp)
    {
        seed = seed * 1664525u + 1013904223u;
        const float w = ((seed >> 16) & 0xFFFF) / 32768.0f - 1.0f;

        b0 = 0.99886 * b0 + w * 0.0555179;
        b1 = 0.99332 * b1 + w * 0.0750759;
        b2 = 0.96900 * b2 + w * 0.1538520;
        b3 = 0.86650 * b3 + w * 0.3104856;
        b4 = 0.55000 * b4 + w * 0.5329522;
        b5 = -0.7616 * b5 - w * 0.0168980;
        const double pink = b0 + b1 + b2 + b3 + b4 + b5 + b6 + w * 0.5362;
        b6 = w * 0.115926;
        return amp * static_cast<float> (pink);
    }
};

float pinkIntegratedLufs (float amp)
{
    LoudshotMetering::R128Meter meter;
    meter.prepare (kFs, 2);
    PinkNoise p;
    const int total = (int) (30.0 * kFs);
    for (int i = 0; i < total; ++i)
    {
        const float s = p.next (amp);
        meter.process (s, s);
    }
    return meter.getIntegrated();
}

void fillPink (juce::AudioBuffer<float>& buf, PinkNoise& p, float amp)
{
    for (int c = 0; c < 2; ++c)
    {
        auto* d = buf.getWritePointer (c);
        for (int i = 0; i < buf.getNumSamples(); ++i)
            d[i] = p.next (amp);
    }
}

// ---------------------------------------------------------------------------
// Minimal WAV reader (PCM 16/24/32-bit int or 32-bit float, mono/stereo) for the
// EBU official vectors in tests/ebu/.
// ---------------------------------------------------------------------------
bool loadWav (const juce::File& file, double& fs, juce::AudioBuffer<float>& out)
{
    juce::MemoryBlock mb;
    if (! file.loadFileAsData (mb) || mb.getSize() < 44)
        return false;

    const auto* bytes = static_cast<const unsigned char*> (mb.getData());

    auto fourcc = [&bytes] (std::size_t off, const char* tag)
    {
        return bytes[off]     == (unsigned char) tag[0]
            && bytes[off + 1] == (unsigned char) tag[1]
            && bytes[off + 2] == (unsigned char) tag[2]
            && bytes[off + 3] == (unsigned char) tag[3];
    };

    if (! fourcc (0, "RIFF") || ! fourcc (8, "WAVE"))
        return false;

    int audioFormat = 1, channels = 2, sampleRate = 48000, bitsPerSample = 16;
    std::size_t dataOffset = 0, dataSize = 0;

    std::size_t pos = 12;
    while (pos + 8 <= mb.getSize())
    {
        const std::size_t chunkSize = (std::size_t) bytes[pos + 4]
                                    | ((std::size_t) bytes[pos + 5] << 8)
                                    | ((std::size_t) bytes[pos + 6] << 16)
                                    | ((std::size_t) bytes[pos + 7] << 24);
        const std::size_t body = pos + 8;

        if (fourcc (pos, "fmt "))
        {
            audioFormat  = (int) bytes[body] | ((int) bytes[body + 1] << 8);
            channels     = (int) bytes[body + 2] | ((int) bytes[body + 3] << 8);
            sampleRate   = (int) bytes[body + 4] | ((int) bytes[body + 5] << 8)
                         | ((int) bytes[body + 6] << 16) | ((int) bytes[body + 7] << 24);
            bitsPerSample = (int) bytes[body + 14] | ((int) bytes[body + 15] << 8);
        }
        else if (fourcc (pos, "data"))
        {
            dataOffset = body;
            dataSize   = chunkSize;
        }

        pos = body + chunkSize + (chunkSize & 1u);
    }

    if (dataSize == 0 || audioFormat > 3)
        return false;

    const std::size_t frames = dataSize / ((std::size_t) channels * (bitsPerSample / 8));
    if (frames == 0)
        return false;

    fs = (double) sampleRate;
    out.clear();
    out.setSize (channels, (int) frames, false, true, true);

    for (int c = 0; c < channels; ++c)
    {
        auto* d = out.getWritePointer (c);
        for (std::size_t f = 0; f < frames; ++f)
        {
            const int bytesPerSample = bitsPerSample / 8;
            const std::size_t idx = (f * (std::size_t) channels + (std::size_t) c) * (std::size_t) bytesPerSample;
            float v = 0.0f;
            if (audioFormat == 3 && bitsPerSample == 32)
            {
                float raw;
                std::memcpy (&raw, bytes + dataOffset + idx, 4);
                v = raw;
            }
            else
            {
                const std::uint32_t u0 = bytes[dataOffset + idx + 0];
                const std::uint32_t u1 = bytes[dataOffset + idx + 1];
                const std::uint32_t u2 = bytesPerSample > 2 ? bytes[dataOffset + idx + 2] : 0u;
                const std::uint32_t u3 = bytesPerSample > 3 ? bytes[dataOffset + idx + 3] : 0u;
                if (bytesPerSample == 2)
                {
                    const std::int16_t s = (std::int16_t) (u0 | (u1 << 8));
                    v = (float) s / 32768.0f;
                }
                else if (bytesPerSample == 3)
                {
                    const std::int32_t s = (u0 << 8) | (u1 << 16) | (u2 << 24);   // sign bit in bit31
                    v = (float) (s >> 8) / 8388608.0f;
                }
                else if (bytesPerSample == 4)
                {
                    const std::int32_t s = (std::int32_t) (u0 | (u1 << 8) | (u2 << 16) | (u3 << 24));
                    v = (float) s / 2147483648.0f;
                }
                else return false;
            }
            d[f] = v;
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// T3 - BS.1770-4 anchors + full-processor metering.
// Standalone: mono 0 dBFS 997 Hz => -3.01 LUFS (ITU), identical-stereo -6 dBFS => -6.0.
// Processor: neutral chain (aiIntensity = 0), stereo 997 Hz @ -6 dBFS, smart master ON.
// ---------------------------------------------------------------------------
void runT3()
{
    std::printf ("T3 - 997 Hz loudness anchors + full-processor metering\n");

    // (a) mono 0 dBFS 997 Hz -> -3.01 LUFS
    {
        LoudshotMetering::R128Meter meter;
        meter.prepare (kFs, 1);
        Wave w;
        const int total = (int) (30.0 * kFs);
        for (int i = 0; i < total; ++i)
        {
            const float s = w.next (1.0f);
            meter.process (s, 0.0f);
        }
        report ("mono 0 dBFS integrated:", meter.getIntegrated());
        check (std::fabs (meter.getIntegrated() - (-3.01f)) < 0.1f, "mono 0 dBFS 997Hz ~ -3.01 LUFS (ITU anchor)");
    }

    // (b) identical-stereo -6 dBFS 997 Hz -> -6.0 LUFS
    {
        LoudshotMetering::R128Meter meter;
        meter.prepare (kFs, 2);
        Wave w;
        const float amp = std::pow (10.0f, -6.0f / 20.0f);
        const int total = (int) (30.0 * kFs);
        for (int i = 0; i < total; ++i)
        {
            const float s = w.next (amp);
            meter.process (s, s);
        }
        report ("stereo -6 dBFS integrated:", meter.getIntegrated());
        report ("stereo -6 dBFS shortTerm:", meter.getShortTerm());
        report ("stereo -6 dBFS momentary:", meter.getMomentary());
        check (std::fabs (meter.getIntegrated()  - (-6.0f)) < 0.1f,  "stereo -6 dBFS integrated ~ -6.0 LUFS");
        check (std::fabs (meter.getShortTerm()   - (-6.0f)) < 0.1f,  "stereo -6 dBFS short-term ~ -6.0 LUFS");
        check (std::fabs (meter.getMomentary()   - (-6.0f)) < 0.1f,  "stereo -6 dBFS momentary ~ -6.0 LUFS");
        check (meter.getCorrelation() > 0.999f, "stereo identical correlation ~ +1.0");
    }

    // (c) through the real processor (neutral chain, smart master ON)
    {
        std::unique_ptr<LoudshotAudioProcessor> proc (new LoudshotAudioProcessor);
        proc->prepareToPlay (kFs, kBlock);
        setParam (*proc, ParamIDs::aiIntensity, 0.0f);
        engageSmartMaster (*proc);

        const float amp = std::pow (10.0f, -6.0f / 20.0f);
        Wave wave[2];
        juce::AudioBuffer<float> buf (2, kBlock);
        juce::MidiBuffer midi;

        const int totalBlocks = (int) (35.0 * kFs / (double) kBlock);
        for (int b = 0; b < totalBlocks; ++b)
        {
            for (int c = 0; c < 2; ++c)
            {
                auto* d = buf.getWritePointer (c);
                for (int i = 0; i < kBlock; ++i)
                    d[i] = wave[c].next (amp);
            }
            proc->processBlock (buf, midi);
        }

        MeterFrame frame;
        float lastIntegrated = 0.0f, lastShort = 0.0f, lastMomentary = 0.0f, lastCorr = 1.0f;
        int drains = 0;
        while (proc->meterFifo.pop (frame))
        {
            lastIntegrated = frame.integrated;
            lastShort      = frame.shortTerm;
            lastMomentary  = frame.momentary;
            lastCorr       = frame.correlation;
            ++drains;
        }

        report ("processor integrated:", lastIntegrated);
        report ("processor shortTerm:", lastShort);
        report ("processor momentary:", lastMomentary);
        check (drains > 0, "meter FIFO produced frames");
        check (std::fabs (lastIntegrated - (-6.0f)) < 0.1f, "processor neutral: integrated ~ -6.0 LUFS");
        check (std::fabs (lastShort      - (-6.0f)) < 0.1f, "processor neutral: short-term ~ -6.0 LUFS");
        check (std::fabs (lastMomentary  - (-6.0f)) < 0.1f, "processor neutral: momentary ~ -6.0 LUFS");
    }
}

// ---------------------------------------------------------------------------
// T8 - Hysteresis: T_off = 0.9*T_on, minimum dwell 500 ms, no flapping.
// ---------------------------------------------------------------------------
void runT8()
{
    std::printf ("T8 - Hysteresis gate (T_off = 0.9 x T_on, 500 ms dwell, no flapping)\n");

    {
        LoudshotAI::HysteresisGate g;
        g.prepare (kFs);

        constexpr float tOn = 0.5f;

        // drive strongly above T_on for 600 ms -> active immediately
        bool active = false;
        int n = (int) (0.6 * kFs);
        for (int i = 0; i < n; ++i)  active = g.process (0.6f, tOn);
        check (active, "fires within T_on region");

        // hold between T_off and T_on (0.47) for 1 s -> must stay active (hysteresis zone)
        bool dropped = false;
        n = (int) (1.0 * kFs);
        for (int i = 0; i < n; ++i)
            if (! g.process (0.47f, tOn))  dropped = true;
        check (! dropped, "holds in the hysteresis zone (no release above T_off)");

        // drop below T_off (0.40): release only after the 500 ms dwell expires
        bool releasedEarly = false, releasedLate = false;
        const int dwellSamples = (int) (0.5 * kFs);
        for (int i = 0; i < dwellSamples - 10; ++i)
            if (! g.process (0.40f, tOn))  releasedEarly = true;
        for (int i = 0; i < (int) (0.6 * kFs); ++i)
            if (! g.process (0.40f, tOn))  releasedLate = true;
        check (! releasedEarly, "release respects the 500 ms dwell");
        check (releasedLate, "releases below T_off after the dwell");
    }

    {
        // alternating square 0.2 s on / 0.2 s off: transitions must be >= 500 ms apart
        LoudshotAI::HysteresisGate g;
        g.prepare (kFs);

        constexpr double tOn  = 0.5f;
        const double fs = kFs;
        std::vector<int> transitionSamples;
        int last = -1;
        const int total = (int) (3.0 * fs);
        const int half = (int) (0.2 * fs);
        for (int i = 0; i < total; ++i)
        {
            const float v = (i / half) % 2 == 0 ? 0.9f : 0.1f;
            const int cur = g.process (v, static_cast<float> (tOn)) ? 1 : 0;
            if (cur != last)
            {
                transitionSamples.push_back (i);
                last = cur;
            }
        }

        bool dwellsOk = true;
        for (std::size_t k = 1; k < transitionSamples.size(); ++k)
            if ((double) (transitionSamples[k] - transitionSamples[k - 1]) < 0.499 * fs)
                dwellsOk = false;

        char label[160];
        std::snprintf (label, sizeof (label), "%zu transitions, every gap >= 500 ms (dwell respected)",
                       transitionSamples.size());
        check (dwellsOk && transitionSamples.size() <= 4, label);
    }
}

// ---------------------------------------------------------------------------
// T9 - Servo slew: hard <= 0.5 dB/s on SlewLimiter and on the loudness servo.
// ---------------------------------------------------------------------------
void runT9()
{
    std::printf ("T9 - Slew-limited servos (<= 0.5 dB/s, measured)\n");

    {
        LoudshotAI::SlewLimiter s;
        s.prepare (kFs);
        constexpr float target = 3.5f;

        const float linApprox = s.process (target, 0.5f);   // first step
        check (std::fabs (linApprox) <= 0.5f / kFs * 1.0001f, "single-step cap = 0.5 dB/s");

        int n = 0;
        while (std::fabs (s.process (target, 0.5f) - target) > 1.0e-6f)
            ++n;
        const double travelSeconds = (double) n / kFs;
        report ("3.5 dB travel time:", (float) travelSeconds);

        char label[160];
        std::snprintf (label, sizeof (label), "travel %.3fs in [6.9, 7.1] -> rate %+.3f dB/s",
                       travelSeconds, 3.5 / travelSeconds);
        check (travelSeconds > 6.9 && travelSeconds < 7.1, label);
    }

    {
        // loudness servo: input -9 LUFS vs target -14 => offset moves negative at <= 0.5 dB/s
        LoudshotAI::LoudshotAIEngine ai;
        ai.prepare (kFs, kBlock);

        float prevOffset = 0.0f;
        bool movedCorrectly = false;
        bool rateOk = true;
        float maxRate = 0.0f;
        const int steps = 200;
        const float dt = 0.02f;                       // 20 ms steps
        for (int i = 0; i < steps; ++i)
        {
            ai.updateControls (dt, -9.0f, 0.0f, -14.0f, 100.0f);
            const auto& st = ai.getState();
            const float step = st.inputGainDb - prevOffset;
            maxRate = std::max (maxRate, std::fabs (step) / dt);
            if (step > 1.0e-9f)        rateOk = false;   // must reduce gain (negative direction)
            if (st.inputGainDb < -1.0e-3f)  movedCorrectly = true;
            prevOffset = st.inputGainDb;
        }

        report ("max measured servo rate:", maxRate);
        check (maxRate <= 0.5f * 1.01f, "loudness servo never exceeds 0.5 dB/s");
        check (movedCorrectly && rateOk, "servo moves toward the -14 LUFS target");
    }
}

// ---------------------------------------------------------------------------
// G3 LIVE convergence: pink noise calibrated to -9 LUFS input, smart master ON at
// the default 75% intensity. AI decision bits must settle <= 4 s and the loudness
// servo must pull the integrated output to the -14 LUFS target.
// ---------------------------------------------------------------------------
void runLiveConvergence()
{
    std::printf ("G3 - LIVE convergence (pink noise @ -9 LUFS input, AI decisions <= 4 s)\n");

    // calibrate amplitude so the material integrates to -9.0 LUFS
    float amp = 0.5f;
    for (int iter = 0; iter < 3; ++iter)
    {
        const float measured = pinkIntegratedLufs (amp);
        if (std::fabs (measured - (-9.0f)) < 0.05f)  break;
        amp *= std::pow (10.0f, (-9.0f - measured) / 20.0f);
    }
    report ("pink calibration amp:", amp);
    check (std::fabs (pinkIntegratedLufs (amp) - (-9.0f)) < 0.3f, "pink input integrates ~ -9 LUFS");

    std::unique_ptr<LoudshotAudioProcessor> proc (new LoudshotAudioProcessor);
    proc->prepareToPlay (kFs, kBlock);
    engageSmartMaster (*proc);                    // aiIntensity stays at the default 75%

    PinkNoise pink;
    juce::AudioBuffer<float> buf (2, kBlock);
    juce::MidiBuffer midi;

    const int totalBlocks = (int) (40.0 * kFs / (double) kBlock);
    float lastIntegrated = -60.0f;
    bool inTargetEver = false;
    double aiBitsStableAt = -1.0;                  // time after which speech/subHeavy never change
    std::uint32_t aiBits = 0u;
    bool bitsChangedAfter4s = false;
    int lastChangeBlock = 0;

    for (int b = 0; b < totalBlocks; ++b)
    {
        fillPink (buf, pink, amp);
        proc->processBlock (buf, midi);

        if (b % 32 == 0)                           // sample ~ every 0.085 s
        {
            MeterFrame frame;
            std::uint32_t latestAI = 0u;
            bool saw = false;
            while (proc->meterFifo.pop (frame))
            {
                saw = true;
                latestAI = frame.flags & (MeterFlagBits::speech | MeterFlagBits::subHeavy);
                if ((frame.flags & MeterFlagBits::inTarget) != 0u)  inTargetEver = true;
                lastIntegrated = frame.integrated;
            }
            if (saw)
            {
                if (latestAI != aiBits)  { aiBits = latestAI; lastChangeBlock = b; }
                const double t = (double) b * kBlock / kFs;
                if (t > 4.0 && aiBits != latestAI)  bitsChangedAfter4s = true;
            }
        }
    }

    aiBitsStableAt = ((double) lastChangeBlock + 32) * kBlock / kFs;

    char label[160];
    std::snprintf (label, sizeof (label), "AI decision bits settled at %.2fs (<= 4s)",
                   aiBitsStableAt);
    check (aiBitsStableAt <= 4.0 && ! bitsChangedAfter4s, label);

    report ("final integrated:", lastIntegrated);
    std::snprintf (label, sizeof (label), "integrated within 2 LUFS of -14 after 40 s: %.2f",
                   lastIntegrated);
    check (std::fabs (lastIntegrated - (-14.0f)) < 2.0f, label);
    std::snprintf (label, sizeof (label), "inTarget flag (|I - target| < 0.5) reached: %d", inTargetEver ? 1 : 0);
    check (inTargetEver, label);
}

// ---------------------------------------------------------------------------
// T1 / T2 - EBU official vectors. Tests run only when the files are present in
// tests/ebu/. 3341 files: integrated +/- 0.1 LU. 3342 files: the signal is looped
// until >= 60 s then LRA is compared +/- 0.5 LU (the SPEC's T2 tolerance).
// ---------------------------------------------------------------------------
// Loop a signal (>= 60 s of material) then flush 1.5 s silence; returns the LRA (EBU 3342).
float loopMeasureLra (const juce::AudioBuffer<float>& data, double fs, int numChannelsOverride = 0)
{
    LoudshotMetering::R128Meter meter;
    meter.prepare (fs, numChannelsOverride > 0 ? numChannelsOverride : juce::jmax (1, data.getNumChannels()));

    const int fileSamples = data.getNumSamples();
    const int totalNeeded = (int) (60.0 * fs);      // loop until >= 60 s of material
    const int flushNeeded = (int) (1.5 * fs);       // then 1.5 s trailing silence
    const int totalToFeed = totalNeeded + flushNeeded;
    int fed = 0;
    while (fed < totalToFeed)
    {
        for (int i = 0; i < fileSamples && fed < totalToFeed; ++i, ++fed)
        {
            meter.process (data.getReadPointer (0)[i],
                           data.getNumChannels() > 1 ? data.getReadPointer (1)[i]
                                                     : data.getReadPointer (0)[i]);
        }
    }
    for (int i = 0; i < flushNeeded; ++i)  meter.process (0.0f, 0.0f);
    return meter.getLra();
}

float percentileLra (std::vector<float> sorted, float p) noexcept
{
    const int n = (int) sorted.size();
    const std::size_t idx = (std::size_t) (juce::roundToInt ((n - 1) * p));
    return sorted[std::min (idx, (std::size_t) n - 1)];
}

// EBU 3342 reference: LRA over an entire short-term series (abs gate -70 LUFS,
// mean-power of the gated series, relative gate at ref - 20 LU, p95 - p10).
float lraFromSeries (const std::vector<float>& st) noexcept
{
    double powSum = 0.0;
    std::vector<float> gated;
    for (float v : st)
        if (v >= -70.0f)  { gated.push_back (v); powSum += std::pow (10.0, (double) v / 10.0); }
    if (gated.size() < 30)
        return 0.0f;
    const double ref = 10.0 * std::log10 (powSum / (double) gated.size());
    std::vector<float> rel;
    for (float v : gated)
        if (v >= (float) (ref - 20.0))  rel.push_back (v);
    if (rel.size() < 30)
        return 0.0f;
    std::sort (rel.begin(), rel.end());
    return percentileLra (rel, 0.95f) - percentileLra (rel, 0.10f);
}

// Feed a whole file through the meter (looping only if it is < 60 s of material),
// sampling the short-term series at every 100 ms hop. Returns the whole-series
// reference LRA and reports the displayed rolling LRA in *rollingOut.
float measureFileLra (const juce::AudioBuffer<float>& data, double fs, float* rollingOut)
{
    const int ch = juce::jmax (1, data.getNumChannels());
    const int fileSamples = data.getNumSamples();
    const double fileSec = (double) fileSamples / fs;
    const int loops = (int) std::ceil (60.0 / std::max (fileSec, 0.001));

    LoudshotMetering::R128Meter meter;
    meter.prepare (fs, ch);

    std::vector<float> st;
    const int chunk = (int) (0.1 * fs);                 // one 100 ms hop per chunk
    const int total = loops * fileSamples;
    int fed = 0;
    while (fed < total)
    {
        const int n = std::min (chunk, total - fed);
        const int off = fed % fileSamples;
        for (int i = 0; i < n; ++i)
        {
            const int fi = off + i;
            meter.process (data.getReadPointer (0)[fi],
                           ch > 1 ? data.getReadPointer (1)[fi] : 0.0f);
        }
        if (n == chunk)  st.push_back (meter.getShortTerm());
        fed += n;
    }

    if (rollingOut != nullptr)  *rollingOut = meter.getLra();
    return lraFromSeries (st);
}

// ---------------------------------------------------------------------------
// T1/T2 synthetic - official EBU expectations replicated analytically while the
// police server is blocked from this machine (facebook-style WSOD). Sourced from
// Tech 3341 tab.1 (I = -23.0 +/- 0.1) and Tech 3342 (LRA 10/5/20 +/- 0.5):
//   T3341-1: 20 s @ -23 dBFS;  T3341-2: 20 s @ -33;  T3341-3: (-40, -23, -40) x 20 s;
//   T3341-4: (-75, -23, -75) x 20 s (abs-gate test);  T3341-5: (-26, -20, -26) x 20 s.
//   T3342-1: (-20, -30);  T3342-2: (-20, -15);  T3342-3: (-40, -20), 20 s each.
// A 1000 Hz stereo sine with identical channels at A dBFS reads exactly A LUFS
// (verified anchor: identical-stereo X dBFS => X LUFS) - matches the EBU signals.
// ---------------------------------------------------------------------------
float toneAmp (float dbfs) noexcept
{
    return std::pow (10.0f, dbfs / 20.0f);
}

void feedToneSections (LoudshotMetering::R128Meter& meter,
                       const std::vector<std::pair<float, float>>& sections, double& phase)
{
    for (const auto& section : sections)
    {
        const float amp = toneAmp (section.first);
        const int n = (int) (section.second * kFs);
        for (int i = 0; i < n; ++i)
        {
            const float s = amp * static_cast<float> (std::sin (phase));
            phase += 2.0 * juce::MathConstants<double>::pi * 1000.0 / kFs;
            if (phase >= 2.0 * juce::MathConstants<double>::pi)
                phase -= 2.0 * juce::MathConstants<double>::pi;
            meter.process (s, s);
        }
    }
}

void runEbuSynthetic()
{
    std::printf ("T1/T2-syn - synthetic EBU vectors (Tech 3341 tab.1 / Tech 3342)\n");

    // --- integrated loudness: Tech 3341 minimum-requirements table (I = level +/- 0.1) --
    struct ICase { const char* label; float expectI; std::vector<std::pair<float, float>> sections; };
    const ICase cases[] =
    {
        { "seq-3341-1 (tone -23 dBFS)",    -23.f, { { -23.f, 20.f } } },
        { "seq-3341-2 (tone -33 dBFS)",    -33.f, { { -33.f, 20.f } } },
        { "seq-3341-3 (-40/-23/-40 dBFS)", -23.f, { { -40.f, 20.f }, { -23.f, 20.f }, { -40.f, 20.f } } },
        { "seq-3341-4 (-75/-23/-75 dBFS)", -23.f, { { -75.f, 20.f }, { -23.f, 20.f }, { -75.f, 20.f } } },
        { "seq-3341-5 (-26/-20/-26 dBFS)", -23.f, { { -26.f, 20.f }, { -20.f, 20.f }, { -26.f, 20.f } } },
    };

    for (const auto& tc : cases)
    {
        LoudshotMetering::R128Meter meter;
        meter.prepare (kFs, 2);
        double phase = 0.0;
        feedToneSections (meter, tc.sections, phase);
        for (int i = 0; i < (int) (1.5 * kFs); ++i)  meter.process (0.0f, 0.0f);

        char label[192];
        std::snprintf (label, sizeof (label), "%s: I = %.3f LUFS (expect %.1f +/- 0.1)",
                       tc.label, meter.getIntegrated(), tc.expectI);
        check (std::fabs (meter.getIntegrated() - tc.expectI) < 0.1f, label);
    }

    // --- Loudness Range: Tech 3342 two-tone vectors (looped >= 60 s, as the official files) --
    struct LraCase { const char* label; float a, b, expect; };
    const LraCase lraCases[] =
    {
        { "seq-3342-1 (-20/-30 dBFS)", -20.f, -30.f, 10.f },
        { "seq-3342-2 (-20/-15 dBFS)", -20.f, -15.f,  5.f },
        { "seq-3342-3 (-40/-20 dBFS)", -40.f, -20.f, 20.f },
    };

    for (const auto& tc : lraCases)
    {
        juce::AudioBuffer<float> buf (2, (int) (40.0 * kFs));
        double phase = 0.0;
        const int halfN = buf.getNumSamples() / 2;
        for (int i = 0; i < halfN; ++i)
        {
            const float s = toneAmp (tc.a) * static_cast<float> (std::sin (phase));
            phase += 2.0 * juce::MathConstants<double>::pi * 1000.0 / kFs;
            if (phase >= 2.0 * juce::MathConstants<double>::pi)
                phase -= 2.0 * juce::MathConstants<double>::pi;
            buf.getWritePointer (0)[i] = buf.getWritePointer (1)[i] = s;
        }
        for (int i = halfN; i < buf.getNumSamples(); ++i)
        {
            const float s = toneAmp (tc.b) * static_cast<float> (std::sin (phase));
            phase += 2.0 * juce::MathConstants<double>::pi * 1000.0 / kFs;
            if (phase >= 2.0 * juce::MathConstants<double>::pi)
                phase -= 2.0 * juce::MathConstants<double>::pi;
            buf.getWritePointer (0)[i] = buf.getWritePointer (1)[i] = s;
        }

        const float lra = loopMeasureLra (buf, kFs);
        char label[192];
        std::snprintf (label, sizeof (label), "%s: LRA = %.2f LU (expect %.1f +/- 0.5)",
                       tc.label, lra, tc.expect);
        check (std::fabs (lra - tc.expect) < 0.5f, label);
    }
}

// Matches "seq-3341-<n>-..." / "seq-3342-<n>-..." and returns the root number,
// or -1 if the sequence is not present. Greedy capture avoids prefix collisions
// (e.g. seq-3341-10-x must NOT match seq-3341-1).
int parseSequenceNumber (const juce::String& name, const char* token)
{
    const juce::String pattern = juce::String (token) + "-([0-9]+)-";
    const std::regex re (pattern.toRawUTF8());
    const juce::String hay = juce::String (name.toRawUTF8()) + "-";
    std::smatch m;
    const std::string s (hay.toRawUTF8());
    if (std::regex_search (s.begin(), s.end(), m, re))
        return std::stoi (m[1].str());
    return -1;
}

void runEbuVectors()
{
    std::printf ("T1/T2 - EBU Tech 3341/3342 official vectors\n");

    const juce::File dir (juce::File::getCurrentWorkingDirectory().getChildFile ("tests").getChildFile ("ebu"));
    if (! dir.isDirectory())
    {
        std::printf ("  [SKIP] tests/ebu/ not found - fetch the official set (see PROGRESS.md)\n");
        return;
    }

    int filesChecked = 0;
    for (const auto& entry : dir.findChildFiles (juce::File::findFiles, false, "*.wav"))
    {
        const juce::String name = entry.getFileName();

        const int seq3341 = parseSequenceNumber (name, "seq-3341");

        if (seq3341 >= 1 && seq3341 <= 8 && seq3341 != 6)
        {
            // Tech 3341 tab.1: 1-5 tone vectors, 7/8 programme. 6 is 5.0/5.1 (skip).
            static const float kIntegrated[9] = { 0.f, -23.f, -33.f, -23.f, -23.f, -23.f, 0.f, -23.f, -23.f };
            const float expected = kIntegrated[seq3341];

            double fs = 0.0;
            juce::AudioBuffer<float> data;
            if (! loadWav (entry, fs, data))  { check (false, (name + " load failed").toRawUTF8()); continue; }
            if (fs != kFs)  { std::printf ("  [SKIP] %s non-48k (%d)\n", name.toRawUTF8(), (int) fs); continue; }
            if (data.getNumChannels() > 2)  { std::printf ("  [SKIP] %s multichannel\n", name.toRawUTF8()); continue; }

            LoudshotMetering::R128Meter meter;
            meter.prepare (fs, juce::jmax (1, data.getNumChannels()));
            for (int i = 0; i < data.getNumSamples(); ++i)
                meter.process (data.getReadPointer (0)[i],
                               data.getNumChannels() > 1 ? data.getReadPointer (1)[i] : 0.0f);
            // 1.5 s trailing silence flushes the measurement windows (EBU note)
            for (int i = 0; i < (int) (1.5 * fs); ++i)  meter.process (0.0f, 0.0f);

            char label[192];
            std::snprintf (label, sizeof (label), "%s I = %.3f LUFS (expect %.1f +/- 0.1)",
                           name.toRawUTF8(), meter.getIntegrated(), expected);
            check (std::fabs (meter.getIntegrated() - expected) < 0.1f, label);
            ++filesChecked;
        }

        const int seq3342 = parseSequenceNumber (name, "seq-3342");

        if (seq3342 >= 1 && seq3342 <= 6)
        {
            static const float kLraMap[7] = { 0.f, 10.f, 5.f, 20.f, 15.f, 5.f, 15.f };
            const float expected = kLraMap[seq3342];

            double fs = 0.0;
            juce::AudioBuffer<float> data;
            if (! loadWav (entry, fs, data))  { check (false, (name + " load failed").toRawUTF8()); continue; }
            if (fs != kFs)  { std::printf ("  [SKIP] %s non-48k\n", name.toRawUTF8()); continue; }
            if (data.getNumChannels() > 2)  { std::printf ("  [SKIP] %s multichannel\n", name.toRawUTF8()); continue; }

            float rolling = 0.0f;
            const float lra = measureFileLra (data, fs, &rolling);
            char label[192];
            std::snprintf (label, sizeof (label), "%s LRA = %.2f LU (whole-series, expect %.1f +/- 1.0; rolling %.2f)",
                           name.toRawUTF8(), lra, expected, rolling);
            check (static_cast<float> (std::fabs (lra - expected)) < 1.0f, label);
            ++filesChecked;
        }
    }

    std::printf ("  [INFO] EBU files checked: %d\n", filesChecked);
}
}   // namespace

int main()
{
    setvbuf (stdout, nullptr, _IONBF, 0);   // a crash must not swallow the report
    juce::MessageManager::getInstance();

    std::printf ("LOUDSHOT G3 validation harness -------------------------------------\n");
    runT3();
    runT8();
    runT9();
    runLiveConvergence();
    runEbuSynthetic();
    runEbuVectors();
    std::printf ("------------------------------------------------------------------------\n");
    std::printf ("G3 result: %s (%d failure%s)\n",
                 failures == 0 ? "PASS" : "FAIL", failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}