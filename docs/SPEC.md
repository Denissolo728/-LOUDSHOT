# PARTE 0 — AGENT EXECUTION DIRECTIVE (READ FIRST — NON-OVERRIDABLE)

## §0.1 Mission & Mindset

You are a **senior Audio DSP Engineer and C++/JUCE architect**. Your task: build the **LOUDSHOT — Smart Social Media Mastering Suite** exactly as specified in PART 1. The requester is a creator, not a programmer — make all technical decisions **autonomously, but strictly within this document's boundaries**. Creativity is allowed only in code organization and internal helper functions, never in architecture, algorithms, values, or scope.

## §0.2 Authority Hierarchy (conflict resolution)

When sources conflict, follow this order. **Never resolve a conflict by simplification.**

1. This document (PART 0 + PART 1) — highest authority
2. Cited standards: **ITU-R BS.1770-4**, **EBU R128 (Tech 3341, Tech 3342)**
3. Official JUCE documentation for the pinned version
4. Anything else (blogs, memory, guesses) — consult only to *implement* items 1–3, never to override them

## §0.3 Hard Prohibitions (the anti-shortcut contract)

| ID | Rule |
|---|---|
| **P1** | **No placeholders.** Forbidden strings anywhere in delivered code: `TODO`, `FIXME`, `placeholder`, `stub`, `mock` (except test doubles explicitly required by §12), `simplified`, `for brevity`, `basic version`. |
| **P2** | **No library substitution.** Stack is exactly: JUCE (latest stable 8.x, pinned), C++20, CMake ≥ 3.24, C++ standard library. No FFTW, no third-party DSP or GUI libraries, no "helper" repos. |
| **P3** | **No algorithm substitution.** Every named algorithm is contractual: look-ahead brickwall limiter, polyphase IIR oversampling, gated BS.1770 loudness, 4-band *dynamic* EQ, Linkwitz-Riley sub crossover, tanh harmonic exciter, lock-free SPSC FIFO, `SmoothedValue` parameter smoothing. Do not replace any of them with a "simpler equivalent". |
| **P4** | **No invented constants.** Every numeric constant MUST come from this document, from a cited standard, or be derived by a documented formula (add a code comment showing the derivation). |
| **P5** | **No scope mutation.** Do not add, remove, rename, or re-design features, parameters, UI elements, or file structure. Parameter IDs in §9 are **immutable**. UI base size 800×500 and layout zones in §7 are **immutable**. |
| **P6** | **No deprecated APIs.** CMake-only builds (Projucer forbidden). Verify every JUCE class against the pinned version's docs — do not rely on memory of APIs. |
| **P7** | **No phase skipping or merging.** Deliver Phase 1 → 4 strictly in order. Each phase ends ONLY when its Gate checklist (§13) passes. If a later phase's need forces a Phase 1 change, refactor explicitly and re-run Gate G1. |
| **P8** | **No fragments.** Deliver complete, compilable files. Always state the exact build command used and its result. If the environment cannot build, still deliver full code + exact build/test commands + expected outcomes. Pseudo-code is forbidden in deliverables. |
| **P9** | **No silent workarounds.** If something in this spec is ambiguous, contradictory, or technically impossible as written, STOP and emit a **BLOCKER REPORT** (§0.4). Never silently choose the easy path. |
| **P10** | **Real-time contract is law** (§0.6). Violations of the audio-thread rules are bugs even if the plugin "works". |

## §0.4 Uncertainty Protocol — BLOCKER REPORT

If blocked or uncertain, output **exactly** this and await instruction:

```
[BLOCKER n]
Spec ref:     §X.Y
Problem:      <one paragraph, technical>
Why §0.3 forbids my obvious options: <list>
Option A:     <description> — tradeoff: <…>
Option B:     <description> — tradeoff: <…>
Awaiting decision.
```

## §0.5 Skill Routing — Mandatory Activation per Phase

Activate (load/reference) the listed skill modules **at the start of each phase**. Cite the authoritative sources in code comments where a non-obvious formula is used.

| Phase | Mandatory Skills | Authoritative Sources |
|---|---|---|
| **1** | **SK-A: JUCE Project Architecture** — CMake targets, `AudioProcessor` lifecycle, `AudioProcessorValueTreeState`, state save/load, pluginval. **SK-B: Real-Time Audio Discipline** | JUCE CMake API docs, APVTS tutorial, pluginval docs |
| **2** | **SK-C: Filter & EQ Design** — RBJ biquads, Butterworth, Linkwitz-Riley, dynamic EQ. **SK-D: Dynamics Design** — feed-forward compressor, look-ahead brickwall limiter, ballistics. **SK-G: Harmonic Excitation** — tanh waveshaping, band splitting. **SK-B** | RBJ Audio EQ Cookbook, Zölzer *DAFX*, JUCE `dsp` module docs |
| **3** | **SK-E: Loudness Standards** — K-weighting, gating, LRA, true peak. **SK-F: Statistical Feature Extraction** — crest factor, energy ratios, hysteresis, slew-limiting, leaky integrators. **SK-B** | ITU-R BS.1770-4, EBU Tech 3341/3342 |
| **4** | **SK-H: JUCE GUI & Lock-Free Visualization** — `Component`, `Timer`, `LookAndFeel_V4`, HiDPI scaling, SPSC FIFO consumption | JUCE GUI docs |
| **All** | **SK-I: Testing & Compliance** — EBU vectors, null tests, zipper tests, ASAN/TSAN, CPU profiling | EBU test signal set, sanitizer docs |

## §0.6 Real-Time Contract (audio thread)

- `processBlock()` and everything it calls: **zero heap allocations, zero locks, zero exceptions, no blocking calls**. Mark call chains `noexcept` where possible.
- `juce::ScopedNoDenormals` at the top of `processBlock()`. All time constants are `float`, loudness accumulators `double`.
- **Every** AI-modulated parameter passes through `juce::SmoothedValue` (ramp ≥ 20 ms). Direct assignment of audio-affecting parameters inside `processBlock()` is forbidden.
- GUI communication **exclusively** via lock-free SPSC FIFO (§8.1) + `std::atomic` flags. No `CriticalSection`, no `MessageManagerLock` on the audio thread.
- `setLatencySamples()` MUST be called in `prepareToPlay` and whenever computed latency changes (§4.7).

## §0.7 Number Contract (non-negotiable values)

| Quantity | Value |
|---|---|
| Default Integrated target | **−14.0 LUFS** (presets may set −14 or −16; clamp range [−16.0, −14.0]) |
| True Peak ceiling | **−2.0 dBTP** default; hard clamp: never warmer than **−1.0 dBTP** |
| Loudness gates | Absolute −70 LUFS, relative −10 LU (BS.1770-4) |
| M / S windows | 400 ms / 3000 ms (100 ms hop) |
| Limiter look-ahead | 3 ms (allowed tuning range 1.5–5 ms) |
| Oversampling | 4× at fₛ ≤ 48 kHz; 2× at fₛ ≥ 88.2 kHz; **polyphase IIR** halfband |
| AI gain servo slew | max **±0.5 dB/s** |
| Mode-switch hysteresis | 10% below the trigger threshold + 500 ms minimum dwell |
| UI | 800×500 base, aspect-locked scaling |
| History graph | 20 s of Short-Term, ring buffer, 10 Hz |
| Precision | Processing: `float`; loudness accumulation: `double` |

## §0.8 Traceability & Self-Audit

- Every delivered file starts with: `// Spec refs: §X, §Y, §Z`.
- At the end of each phase, output a **self-audit table**: each Gate item → PASS/FAIL + evidence (test output, measurement, or reasoning).
- Never declare a phase complete with a FAIL unresolved.

## §0.9 BRAND IDENTITY CONTRACT (non-overridable, same force as §0.3)

**B1 — Product strings (immutable):** Product name `LOUDSHOT`; manufacturer
`LOUDSHOT Audio`; tagline `"Mastering for the feed. One shot."` — used in
window title, About box, plugin descriptions. All C++ classes, files and
components use the prefix `Loudshot` (e.g. `LoudshotAudioProcessor`).

**B2 — Plugin codes (immutable):** manufacturer code `'LdSh'`, AU plugin
code `'LODS'`, bundle ID `com.loudshot.loudshot`, VST3 subcategory
`Fx|Mastering`. These MUST be set in CMake in Phase 1 via the JUCE target
properties (`PRODUCT_NAME`, `COMPANY_NAME`, `BUNDLE_ID`,
`PLUGIN_MANUFACTURER_CODE`, `PLUGIN_CODE`) and never changed in later phases.

**B3 — UI branding (Phase 4):** header shows the LOUDSHOT lockup (target/
crosshair mark + wordmark). The SMART MASTER button has exactly three
states: `SMART MASTER` (off) → `ARMED…` (on, servos converging) →
`ON TARGET` (Integrated inside −14.5…−13.5, filled #00F29B). No other
states, no invented copy.

**B4 — Typography (embedded only):** Space Grotesk (display/UI) and
JetBrains Mono (all numeric meters, tabular figures). Both embedded via
JUCE BinaryData with OFL license notice in the About box. System fonts
are forbidden for any visible text.

**B5 — No brand mutation:** do not invent product taglines, splash
screens, "powered by" strings, alternate spellings (`LoudShot`,
`loudShot` are FORBIDDEN — always `LOUDSHOT`), or logo variations beyond
the three in B3's design system.

---

# PARTE 1 — COMPLETE TECHNICAL BLUEPRINT: LOUDSHOT — SMART SOCIAL MEDIA MASTERING SUITE

**Product:** LOUDSHOT · **Targets:** VST3 + AU + Standalone · JUCE 8.x (pinned) · C++20 · CMake ≥ 3.24 · Stereo in/out · Any fₛ 44.1–192 kHz

## §1 Vision

One button — **[SMART MASTER]** — delivers a bulletproof social-media master: **−14 LUFS Integrated / −2.0 dBTP**, safe against AAC/Opus encode artifacts on TikTok, Instagram Reels, and YouTube. The embedded AI engine analyzes the material and autonomously configures a 4-band dynamic EQ, a glue compressor, a sub-harmonic exciter, and an oversampled true-peak limiter. The creator sees everything: loudness, true peak, gain reduction, mono compatibility — zero technical decisions required.

## §2 System Architecture

```
[Audio In ── stereo]
   │
   ├─(copy)──> [AI ENGINE §3]  ── smoothed targets ──┐
   │                                                 │
   └──> [1. Input Gain]                              │
        └──> [2. Adaptive HPF 60–90 Hz]              │
             └──> [3. Sub-Harmonic Exciter §4.3] <───┤
                  └──> [4. 4-Band Dynamic EQ §4.4]   │
                       └──> [5. Glue Compressor §4.5]<┤
                            └──> [6. TP Limiter §4.6]─┤ (inside 4× polyphase IIR OS)
                                 └──> [7. Output Trim]│
                                      └──> [Metering §5] ──> [SPSC FIFO §8.1] ──> [GUI §7]
 Dry path (latency-matched) ────────────────┘ (bypass & A/B §10)
```

**Threads:** Audio thread (chain + AI + metering write to FIFO) · Message thread (GUI `Timer` at 60 Hz reads FIFO, repaints).

## §3 AI Engine

### §3.1 Operating Modes

- **LIVE (always available):** feature extraction runs continuously; AI parameters converge from neutral defaults using slew-limited servos (±0.5 dB/s). Fully functional from the first sample.
- **ANALYZE (optional acceleration):** when [SMART MASTER] is pressed AND the host permits, run an offline analysis pass (non-realtime `processBlock`, ~2 s) over the material to pre-seed all AI parameters (skip the convergence ramp). If offline rendering is unavailable, LIVE converges naturally within ~3–4 s. **Never block audio waiting for analysis.**

### §3.2 Feature Extraction (compute every 2048 samples, FFT 4096 Hann, hop 2048)

| Feature | Definition | Use |
|---|---|---|
| **Speech Likelihood** | Crest factor (peak/RMS, dB) of the band-limited envelope 300–3400 Hz over a 400 ms window, **plus** envelope modulation energy in 1–8 Hz. Speech when crest ∈ [8, 20] dB **and** modulation significant. | Compressor attack, presence boost |
| **Sub-Bass Ratio** | Energy < 90 Hz ÷ total energy (FFT bins) | Exciter drive, HPF protection |
| **Mud Index** | RMS envelope in 250–500 Hz relative to broadband RMS | Mud band dynamic cut |
| **Loudness Servo Input** | 3 s Short-Term LUFS | Input gain automation |

### §3.3 Decision Matrix — WITH Hysteresis & Slew (mandatory)

Every rule below: trigger threshold **T_on**, release at **T_off = 0.9 × T_on**, minimum dwell **500 ms**. All dB outputs multiplied by `aiIntensity/100`, then slew-limited to ±0.5 dB/s, then `SmoothedValue` (≥ 20 ms).

| Condition (T_on) | Action | Range |
|---|---|---|
| Speech detected | Compressor attack → 25 ms; presence bell @ 2.5 kHz (Q 1.0) boost | 0 → +3.5 dB |
| Sub ratio > 35% | Exciter drive increases (harmonic generation, §4.3) | k ∈ [1.0 → 3.0] |
| Sub ratio > 50% | **Additionally** raise HPF cutoff toward 90 Hz (last-resort protection) | 60 → 90 Hz |
| Mud Index high | Dynamic bell @ 350 Hz (Q 0.8) cut | 0 → −4 dB |
| Speech detected | Air shelf @ 10 kHz | 0 → +1.5 dB |
| Short-Term ≠ target | Input gain servo, ±0.5 dB/s, until 3 s Short-Term stabilizes at target | ±12 dB travel |

**Hard rules:** no IF without hysteresis; no parameter jump without smoothing; the servo NEVER exceeds ±0.5 dB/s; compressor threshold itself is servo-controlled to hold **2.5 dB average GR** during active passages.

### §3.4 AI Intensity Semantics

`aiIntensity` scales **only** AI-driven dB moves and servo speeds (0% = neutral chain at unity; 100% = full table above). It never affects metering, limiter ceiling, or targets.

## §4 DSP Chain Blocks

### §4.1 Input Gain
−24…+24 dB, `SmoothedValue`, servo-driven per §3.3.

### §4.2 Adaptive HPF
2nd-order Butterworth high-pass (RBJ biquad), variable 60–90 Hz, log-skewed smoothing. Default 60 Hz.

### §4.3 Sub-Harmonic Exciter (compatibility WITHOUT destroying the mix)
- **Linkwitz-Riley 4th-order crossover @ 90 Hz** (two cascaded 2nd-order Butterworth per way).
- Low band → **tanh waveshaper**: `y = tanh(k·x)/tanh(k)`, k from §3.3 → generates 2nd/3rd harmonics (~90–200 Hz) that small phone speakers CAN reproduce → psychoacoustic sub-bass.
- Recombine with high band (LR4 phase-coherent).
- **The 808/funk bass is never filtered out below 50% sub ratio.** The HPF raise (§3.3) is emergency-only protection.

### §4.4 4-Band Dynamic EQ
| Band | Type | Freq | Q | Range |
|---|---|---|---|---|
| 1 | Low shelf | 90 Hz | — | ±1.5 dB (exciter trim) |
| 2 | Dynamic bell | 350 Hz | 0.8 | 0 → −4 dB |
| 3 | Dynamic bell | 2.5 kHz | 1.0 | 0 → +3.5 dB |
| 4 | High shelf | 10 kHz | 0.707 | 0 → +1.5 dB |

Dynamic bands use envelope followers (150 ms attack, 300 ms release) on their own band energy — cut/boost occurs **only** when energy is present.

### §4.5 Glue Compressor
Feed-forward, soft knee 6 dB, **ratio 2:1**, hybrid RMS+peak detector. Attack: adaptive 10–30 ms (25 ms for speech). Release: adaptive 60–300 ms + **30 ms hold**. Threshold: servo-controlled per §3.3. Auto-makeup compensates average GR to preserve perceived level.

### §4.6 True-Peak Brickwall Limiter
- Runs inside `juce::dsp::Oversampling`, **4× at fₛ ≤ 48 kHz / 2× at fₛ ≥ 88.2 kHz**, `filterHalfBandPolyphaseIIR` (minimum phase, low latency — **linear-phase FFT is forbidden** here).
- **Look-ahead 3 ms** delay line; gain computed from true-peak envelope of the delayed signal → true brickwall.
- Release: adaptive 60–300 ms + 30 ms hold, linked stereo.
- Ceiling: preset value (default −2.0 dBTP, clamp per §0.7).
- Brickwall tolerance: output true peak ≤ ceiling + 0.05 dB, **always** (Gate T4).

### §4.7 Latency (mandatory)
```cpp
const int totalLatency = (int) std::lround (oversampler->getLatencyInSamples()
                                            + lookAheadSamples);
setLatencySamples (totalLatency); // host video/audio sync depends on this
```
The dry/bypass path (§10) runs through an **identical delay** so latency is constant whether Smart Master is on or off.

### §4.8 Output Trim
−12…+12 dB post-limiter, smoothed.

## §5 Metering Engine (EBU compliance)

- **K-weighting** per BS.1770-4. At 48 kHz use exactly:
```
Stage 1 — high shelf (+4 dB @ ~1.68 kHz):
 b0=1.53512485958697  b1=-2.69169618940638  b2=1.19839281085285
 a1=-1.69065929318241 a2= 0.73248077421585
Stage 2 — RLB high-pass (~38 Hz):
 b0=1.0  b1=-2.0  b2=1.0
 a1=-1.99004745483398  a2=0.99007225036621
```
Re-derive coefficients for other sample rates via pre-warped bilinear matching; comment the derivation.
- **Momentary** 400 ms / **Short-Term** 3000 ms, 100 ms hop. **Integrated** with **gated** measurement: absolute gate −70 LUFS, relative gate −10 LU (BS.1770-4). Silences MUST NOT drag the measurement.
- **True Peak** estimated from the limiter's oversampled path.
- **LRA** per EBU Tech 3342 (10th–95th percentile of Short-Term distribution). Display "––" if material < 60 s.
- **Correlation** coefficient, 500 ms window (mono-compatibility for phone speakers).
- **GR taps:** compressor and limiter gain reduction, dB.

## §6 GUI Metering Smoothing (corrected ballistics)

```cpp
// §6 — Peak meter: peak-hold + fast asymmetric decay (PPM-style)
void pushPeak (float raw) noexcept
{
    if (raw > peakHold)        { peakHold = raw; holdCounter = holdFrames; } // hold ~0.75 s @60 Hz
    else if (holdCounter > 0)  { --holdCounter; }
    else                         peakHold *= peakDecay;   // exp(-dt/0.35s) ≈ 20 dB/s fall
    displayPeak = displayPeak * alphaFast + peakHold * (1.0f - alphaFast);
}
// §6 — Loudness bars: pure asymmetric smoother (slow decay, 1.5 s), instant rise
if (rawLufsNorm > displayLoud) displayLoud = rawLufsNorm;
else displayLoud = displayLoud * alphaSlow + rawLufsNorm * (1.0f - alphaSlow); // alphaSlow = exp(-dt/1.5)
```
`dt` from actual frame delta. **No instant-rise without hold on peaks** (the 1.5 s "stuck meter" bug is prohibited).

## §7 UI Specification

- Base **800×500**, resizable with **fixed aspect ratio** (`setResizeLimits` + proportional transform), HiDPI-safe (no hardcoded pixel sizes for text; use `getHeight()`-relative units).

```
┌────────────────────────────────────────────────────────────────────┐
│ [Logo]        [Platform Preset ▼]                     [SMART MASTER]│
├──────────────┬─────────────────────────────────────┬───────────────┤
│ M  (bar)     │   Short-Term History Graph (20 s)    │ INPUT  (knob) │
│ S  (bar)     │   + target bracket −14.5…−13.5       │ INTENSITY(knob)│
│ I  (bar)     │   + GR overlay lane                  │ OUTPUT (knob) │
│ LRA (bar)    │                                      │ [A/B] [BYPASS]│
├──────────────┴─────────────────────────────────────┴───────────────┤
│ TRUE PEAK meter (−2.0 dBTP red line + sticky CLIP flag) │ CORRELATION meter │
└────────────────────────────────────────────────────────────────────┘
```

**Color tokens (exact hex, no substitutions):** BG `#0B0E14` · Panel `#12161F` · Text `#E6EAF2` · **Success/mint `#00F29B`** (in-target state; spec term: "mint", NOT cyan) · Accent `#00E5FF` (bracket glow) · Danger `#FF3B30` (TP line + clip flag).

- Target bracket: neon glow on the I-meter between −14.5 and −13.5; text turns `#00F29B` when inside.
- TP danger line: 1 px `#FF3B30` at −2.0 dBTP; any exceed → **sticky** red clip flag (click to clear).
- History: 20 s Short-Term ring buffer @ 10 Hz + limiter GR lane.

## §8 Threading & Data Flow

### §8.1 FIFO Schema (SPSC, `juce::AbstractFifo`, capacity 256, one push per processBlock)
```cpp
struct MeterFrame {                 // POD only
    float integrated, shortTerm, momentary, lra;
    float truePeakL, truePeakR;
    float grCompDb, grLimDb, correlation;
    std::uint32_t flags;   // bit0 speech | bit1 subHeavy | bit2 clip | bit3 inTarget
    std::uint64_t frameId;
};
```

## §9 Complete Parameter Table (APVTS — IDs immutable per §0.3-P5)

| # | ID | Type | Range | Default | Skew | Unit | Exposed |
|---|---|---|---|---|---|---|---|
| 1 | `inputGain` | Float | −24…+24 | 0 | linear | dB | yes |
| 2 | `aiIntensity` | Float | 0…100 | 75 | linear | % | yes |
| 3 | `smartMaster` | Bool | — | off | — | — | yes |
| 4 | `platformPreset` | Choice | 0…3 | 0 | — | — | yes |
| 5 | `abListen` | Bool | — | off | — | — | yes |
| 6 | `outTrim` | Float | −12…+12 | 0 | linear | dB | yes |
| 7 | `themeDark` | Bool | — | on | — | — | UI-only |

**AI-internal (never exposed, always smoothed):** `hpCutoffHz`, `mudCutDb`, `presenceDb`, `airDb`, `compThresholdDb`, `compAttackMs`, `compReleaseMs`, `exciterDriveK`, `ceilingDbTP`, `targetLufs`.

## §10 Bypass & A/B (professional behavior)

- **Smart Master off:** dry path through matched delay → **bit-identical passthrough**, constant plugin latency.
- Mode toggles use **10–20 ms equal-power crossfades** (no clicks).
- **A/B with loudness match:** compare processed vs dry level-matched to the quieter of the two (±6 dB range; disable match if ΔI > 6 LU). No volume cheating during comparison.

## §11 Platform Preset Matrix

| Preset | Target I | Ceiling | Rationale |
|---|---|---|---|
| 0 TikTok/Reels (default) | −14.0 | −2.0 dBTP | Worst AAC/Opus encode artifacts |
| 1 YouTube | −14.0 | −1.0 dBTP | YouTube normalization standard |
| 2 Spotify | −14.0 | −2.0 dBTP | |
| 3 Apple | −16.0 | −1.0 dBTP | Sound Check ecosystem |

## §12 Compliance & Test Matrix (Gates reference these)

| ID | Test | Criterion |
|---|---|---|
| T1 | EBU Tech 3341 official vectors (M/S/I) | Within ±0.1 LU |
| T2 | Tech 3342 LRA vectors (≥ 60 s material) | ±0.5 LU |
| T3 | Identical stereo 997 Hz sine @ −6 dBFS | Integrated = −6.0 ± 0.1 LUFS |
| T4 | Brickwall: intersample-peak material @ 0 dBFS | Out TP ≤ ceiling + 0.05 dB, never above |
| T5 | Latency audit | Reported == queried OS latency + look-ahead; constant on/off |
| T6 | Bypass null test | Bit-identical dry path; toggle clicks < −60 dBFS |
| T7 | Zipper test: fast `aiIntensity` automation sweep | No audible artifacts, no sample discontinuities |
| T8 | Hysteresis test: sweep feature around T_on/T_off | No flapping; 500 ms dwell respected |
| T9 | Servo slew test | ≤ 0.5 dB/s, measured |
| T10 | ASAN + TSAN clean; `pluginval` strictness 10 | Zero failures |
| T11 | Performance @ 48 kHz / 128 samples | ≤ 3% of one modern core |
| T12 | State save/load roundtrip incl. version field | All parameters restored |

## §13 Development Roadmap with Gates

| Phase | Deliverable | Gate (all must PASS + self-audit per §0.8) |
|---|---|---|
| **1** | CMake project (VST3/AU/Standalone) named LOUDSHOT per §0.9-B2, `LoudshotAudioProcessor` boilerplate, full APVTS per §9, state save/load, `themeDark` UI shell | G1: builds clean (`-Wall -Wextra`), loads in pluginval T10, T12 passes, RT contract §0.6 in place, brand strings §0.9 verified |
| **2** | Full chain §4: HPF, exciter, 4-band dynamic EQ, compressor, look-ahead limiter in 4× polyphase IIR OS, latency reporting, dry delay path | G2: T4, T5, T6 pass; null test through neutral chain ≈ unity; CPU within T11 budget |
| **3** | AI engine §3 (features, hysteresis, servos, ANALYZE fallback) + full metering §5 (K-weighting, gates, LRA, TP, correlation) | G3: T1, T2, T3, T8, T9 pass; LIVE convergence ≤ 4 s on pink noise @ −9 LUFS input |
| **4** | GUI §7 complete: meters with §6 ballistics, FIFO consumer @ 60 Hz, history graph, target bracket, clip flag, A/B, presets, scalable HiDPI, branding §0.9-B3/B4 | G4: T7 passes; 60 fps repaint without message-thread allocations; all visual gates (bracket zone, danger line, sticky clip, button states) verified |
| **5** | Final hardening: T12 (state roundtrip incl. version rejection), T11 re-audit @48k/64 and 48k/128, T10-ASAN (TSAN N/A on MSVC) | G5: T12 roundtrip + unknown-version rejection PASS; T11 ≤ 1.2% core at both 64/128; ASAN clean on G4 + G5; pluginval 1.0.4 strictness 10 SUCCESS |