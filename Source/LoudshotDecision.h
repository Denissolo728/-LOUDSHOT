// Spec refs: §3.3 (decision matrix), V2 Phase 3 (Decision Engine + Anchored A/B Seed)
// Decision engine: classifies audio as PASS/REVIEW/CRITICAL with confidence scores.
// Anchored A/B: extends A/B comparison to reference-based anchored listening.
#pragma once

#include <JuceHeader.h>
#include <cmath>
#include <algorithm>

namespace LoudshotDecision
{

//==============================================================================
// §3.3 Verdict types
enum class Verdict : int
{
    PASS     = 0,   // All criteria met for target platform
    REVIEW   = 1,   // Minor issues — manual review recommended
    CRITICAL = 2    // Major issues — must fix before distribution
};

[[nodiscard]] inline const char* verdictToString (Verdict v) noexcept
{
    switch (v)
    {
        case Verdict::PASS:     return "PASS";
        case Verdict::REVIEW:   return "REVIEW";
        case Verdict::CRITICAL: return "CRITICAL";
    }
    return "UNKNOWN";
}

//==============================================================================
// §3.3 Measurement input (from analyzer)
struct Measurements
{
    float integratedLufs   = -70.0f;   // EBU R128 integrated loudness
    float shortTermLufs    = -70.0f;   // EBU R128 short-term (latest 3 s)
    float truePeakDbtp     = -60.0f;   // True peak (oversampled)
    float samplePeakDbfs   = -60.0f;   // Sample peak
    float lra              = 0.0f;     // Loudness range (LU)
    float correlation      = 1.0f;     // Stereo correlation (−1..+1)
    float dcOffsetDbfs     = 0.0f;     // DC offset (dBFS)
    float crestFactorDb    = 0.0f;     // Crest factor (dB)
    float mudRatio         = 0.0f;     // Mud index (0–1)
    float subRatio         = 0.0f;     // Sub-bass ratio (0–1)
    float speechLikelihood = 0.0f;     // Speech probability (0–1)
};

//==============================================================================
// §3.3 Target profile (from platform_profiles.json)
struct TargetProfile
{
    float targetLufs       = -14.0f;   // Target integrated loudness
    float ceilingDbtp      = -1.0f;    // True-peak ceiling (dBTP)
    float lraMin           = 3.0f;     // Minimum acceptable LRA (LU)
    float lraMax           = 15.0f;    // Maximum acceptable LRA (LU)
    float correlationMin   = 0.5f;     // Minimum acceptable correlation
    float dcMaxDbfs        = 0.05f;    // Maximum DC offset
    float crestMinDb       = 3.0f;     // Minimum crest factor (over-compressed)
    float crestMaxDb       = 20.0f;    // Maximum crest factor (too dynamic)
};

//==============================================================================
// §3.3 Rule result (individual check)
struct RuleResult
{
    Verdict verdict         = Verdict::PASS;
    float   confidence      = 100.0f;  // 0–100%
    float   deviation       = 0.0f;    // How far from ideal (units vary)
    const char* description = "";
};

//==============================================================================
// §3.3 Decision output
struct Decision
{
    Verdict overallVerdict  = Verdict::PASS;
    float   overallConfidence = 100.0f;
    juce::String summary;
    juce::Array<RuleResult> ruleResults;
};

//==============================================================================
// §3.3 Individual quality rules
//==============================================================================

/** Check integrated LUFS deviation from target. */
[[nodiscard]] inline RuleResult checkIntegratedLufs (float measured, float target) noexcept
{
    RuleResult r;
    r.description = "Integrated LUFS vs target";
    r.deviation = std::abs (measured - target);

    if (r.deviation <= 0.5f)
    {
        r.verdict = Verdict::PASS;
        r.confidence = 100.0f - r.deviation * 20.0f;   // 0.5 LU -> 90%, 0 -> 100%
    }
    else if (r.deviation <= 1.0f)
    {
        r.verdict = Verdict::REVIEW;
        r.confidence = 100.0f - r.deviation * 30.0f;   // 1.0 LU -> 70%
    }
    else
    {
        r.verdict = Verdict::CRITICAL;
        r.confidence = std::max (0.0f, 100.0f - r.deviation * 20.0f);
    }
    return r;
}

/** Check true peak against ceiling. */
[[nodiscard]] inline RuleResult checkTruePeak (float truePeakDbtp, float ceilingDbtp) noexcept
{
    RuleResult r;
    r.description = "True peak vs ceiling";
    r.deviation = truePeakDbtp - ceilingDbtp;   // positive = exceeding

    if (r.deviation <= 0.0f)
    {
        r.verdict = Verdict::PASS;
        r.confidence = 100.0f;
    }
    else if (r.deviation <= 0.5f)
    {
        r.verdict = Verdict::REVIEW;
        r.confidence = 100.0f - r.deviation * 100.0f;  // 0.5 dB over -> 50%
    }
    else
    {
        r.verdict = Verdict::CRITICAL;
        r.confidence = std::max (0.0f, 100.0f - r.deviation * 50.0f);
    }
    return r;
}

/** Check loudness range (LRA). */
[[nodiscard]] inline RuleResult checkLra (float lra, float lraMin, float lraMax) noexcept
{
    RuleResult r;
    r.description = "Loudness range (LRA)";

    if (lra < lraMin)
    {
        r.verdict = Verdict::REVIEW;
        r.deviation = lraMin - lra;
        r.confidence = std::max (0.0f, 100.0f - r.deviation * 30.0f);
    }
    else if (lra > lraMax)
    {
        r.verdict = Verdict::REVIEW;
        r.deviation = lra - lraMax;
        r.confidence = std::max (0.0f, 100.0f - r.deviation * 10.0f);
    }
    else
    {
        r.verdict = Verdict::PASS;
        r.confidence = 100.0f;
    }
    return r;
}

/** Check stereo correlation (mono compatibility). */
[[nodiscard]] inline RuleResult checkCorrelation (float correlation, float min) noexcept
{
    RuleResult r;
    r.description = "Stereo correlation (mono compat)";

    if (correlation >= min)
    {
        r.verdict = Verdict::PASS;
        r.confidence = 100.0f;
    }
    else if (correlation >= 0.0f)
    {
        r.verdict = Verdict::REVIEW;
        r.deviation = min - correlation;
        r.confidence = std::max (0.0f, 100.0f - r.deviation * 200.0f);
    }
    else
    {
        r.verdict = Verdict::CRITICAL;
        r.deviation = -correlation;
        r.confidence = std::max (0.0f, 100.0f - r.deviation * 300.0f);
    }
    return r;
}

/** Check DC offset. */
[[nodiscard]] inline RuleResult checkDcOffset (float dcDbfs, float maxDbfs) noexcept
{
    RuleResult r;
    r.description = "DC offset";
    r.deviation = std::abs (dcDbfs);

    if (r.deviation <= maxDbfs)
    {
        r.verdict = Verdict::PASS;
        r.confidence = 100.0f;
    }
    else
    {
        r.verdict = Verdict::REVIEW;
        r.confidence = std::max (0.0f, 100.0f - (r.deviation - maxDbfs) * 500.0f);
    }
    return r;
}

/** Check crest factor (over-compression / too dynamic). */
[[nodiscard]] inline RuleResult checkCrestFactor (float crestDb, float minDb, float maxDb) noexcept
{
    RuleResult r;
    r.description = "Crest factor";

    if (crestDb >= minDb && crestDb <= maxDb)
    {
        r.verdict = Verdict::PASS;
        r.confidence = 100.0f;
    }
    else if (crestDb < minDb)
    {
        r.verdict = Verdict::REVIEW;
        r.deviation = minDb - crestDb;
        r.confidence = std::max (0.0f, 100.0f - r.deviation * 20.0f);
    }
    else
    {
        r.verdict = Verdict::REVIEW;
        r.deviation = crestDb - maxDb;
        r.confidence = std::max (0.0f, 100.0f - r.deviation * 10.0f);
    }
    return r;
}

//==============================================================================
// §3.3 Main decision engine
//==============================================================================
class DecisionEngine
{
public:
    /** Evaluate audio quality against a target profile. */
    Decision evaluate (const Measurements& m, const TargetProfile& t) const noexcept
    {
        Decision d;

        // Run all rules
        d.ruleResults.add (checkIntegratedLufs (m.integratedLufs, t.targetLufs));
        d.ruleResults.add (checkTruePeak (m.truePeakDbtp, t.ceilingDbtp));
        d.ruleResults.add (checkLra (m.lra, t.lraMin, t.lraMax));
        d.ruleResults.add (checkCorrelation (m.correlation, t.correlationMin));
        d.ruleResults.add (checkDcOffset (m.dcOffsetDbfs, t.dcMaxDbfs));
        d.ruleResults.add (checkCrestFactor (m.crestFactorDb, t.crestMinDb, t.crestMaxDb));

        // Overall verdict: worst rule wins
        d.overallVerdict = Verdict::PASS;
        float confSum = 0.0f;
        int confCount = 0;

        for (const auto& rule : d.ruleResults)
        {
            if (static_cast<int> (rule.verdict) > static_cast<int> (d.overallVerdict))
                d.overallVerdict = rule.verdict;

            confSum += rule.confidence;
            ++confCount;
        }

        d.overallConfidence = confCount > 0 ? confSum / static_cast<float> (confCount) : 100.0f;

        // Build summary string
        d.summary = juce::String (verdictToString (d.overallVerdict))
                    + " (confidence: " + juce::String (d.overallConfidence, 1) + "%)";

        return d;
    }

    /** Convenience: evaluate against default master_for_all profile. */
    Decision evaluateDefault (const Measurements& m) const noexcept
    {
        TargetProfile t;
        t.targetLufs = -14.0f;
        t.ceilingDbtp = -1.0f;
        return evaluate (m, t);
    }
};

//==============================================================================
// §10 Anchored A/B Seed — reference-based comparison
//==============================================================================
/** Anchored A/B extends the existing A/B comparison (dry vs processed) with
    a third reference anchor: the target platform profile. This lets the user
    hear how their audio compares to the target, not just to the dry signal.

    Modes:
    - DRY vs PROCESSED (classic A/B, existing)
    - ANCHORED: target reference vs processed (new V2)

    The "seed" is the initial state configuration for the anchored comparison:
    which profile to anchor against, and the reference loudness/TP values. */
class AnchoredABSeed
{
public:
    struct AnchoredConfig
    {
        float targetLufs     = -14.0f;   // Anchor loudness
        float targetTpDbtp   = -1.0f;    // Anchor true peak
        float anchorGainDb   = 0.0f;     // Gain to match anchor level (computed)
        bool  useAnchor      = false;    // true = anchored mode active
    };

    void prepare (double fs) noexcept
    {
        sampleRate = fs;
        config = {};
        anchorMatchSmooth.reset (fs, 0.05f);   // 50 ms smoothing
        anchorMatchSmooth.setCurrentAndTargetValue (0.0f);
    }

    /** Set the anchor profile. Computes the gain needed to match the anchor level. */
    void setAnchor (float targetLufs, float targetTpDbtp, float currentLufs) noexcept
    {
        config.targetLufs = targetLufs;
        config.targetTpDbtp = targetTpDbtp;
        config.anchorGainDb = targetLufs - currentLufs;   // gain to reach target
        config.useAnchor = true;

        anchorMatchSmooth.setTargetValue (config.anchorGainDb);
    }

    void clearAnchor() noexcept
    {
        config.useAnchor = false;
        anchorMatchSmooth.setTargetValue (0.0f);
    }

    bool isAnchored() const noexcept { return config.useAnchor; }
    float getAnchorGainDb() const noexcept { return config.anchorGainDb; }
    const AnchoredConfig& getConfig() const noexcept { return config; }

    /** Get the smoothed anchor gain for the current sample. */
    float getNextAnchorGain() noexcept
    {
        return anchorMatchSmooth.getNextValue();
    }

    /** Get the smoothed anchor gain for the current block (last value). */
    float getBlockAnchorGain() const noexcept
    {
        return anchorMatchSmooth.getCurrentValue();
    }

private:
    double sampleRate = 48000.0;
    AnchoredConfig config;
    juce::SmoothedValue<float> anchorMatchSmooth;
};

} // namespace LoudshotDecision
