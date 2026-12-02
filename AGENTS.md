# LOUDSHOT — Agent Session Protocol (non-overridable)

## §0 Core Protocol (mandatory, unchanged)

1. At EVERY session start: read docs/SPEC.md fully BEFORE any code work.
   If SPEC.md is missing or truncated → emit BLOCKER REPORT and stop.
2. docs/SPEC.md is the single source of truth. §0.3 prohibitions and
   §0.9 brand contract apply to every session, always.
3. Read docs/PROGRESS.md to know the current phase, gate status and
   past decisions. Never redo or "fix" work from previous phases
   without an explicit order.
4. Work ONLY on the current phase. Gates are mandatory and sequential.
   No phase skipping, no merging.
5. On ambiguity, conflict or missing spec detail: emit BLOCKER REPORT
   (§0.4) and STOP. Never improvise contractual content.
6. At the end of every work session: update docs/PROGRESS.md with
   (a) current phase, (b) gate items PASS/FAIL with evidence,
   (c) decisions taken (including resolved BLOCKER REPORTS),
   (d) exact next step for the next session.
7. If anything in this protocol conflicts with session memory,
   docs/SPEC.md wins. Always.

## §V2 Structural Changes (effective V2 and later)

### V2-1: `loudshot_core` Static Library
- The algorithmic core (DSP, AI, metering) is compiled into a static library
  `loudshot_core`, shared by the VST3 plugin, standalone player, and all
  test harnesses (G2–G5 + RenderTest + LoudshotAnalyzer).
- No duplication of source code between targets; each links against
  `loudshot_core` rather than compiling the sources directly.
- The library contains: `LoudshotDSP.h`, `LoudshotAI.h`, `LoudshotMetering.h`,
  `LoudshotAudioFifo.h` — the pure algorithm modules independent of the
  AudioProcessor host glue.

### V2-2: Platform Profiles as Versionable JSON
- Preset profiles (target LUFS, true-peak ceiling) are no longer hard-coded
  in `LoudshotProcessor.cpp` switch statements.
- Profiles live in `docs/platform_profiles.json` and are read at plugin
  initialization. The JSON is versioned (`"version": 1`) and can be updated
  without recompilation: change the JSON, restart the plugin, new values take
  effect.
- Fallback to classic defaults (TikTok −2 dBTP / −14 LUFS, YouTube −1 dBTP,
  Spotify −2 dBTP, Apple −16 LUFS / −1 dBTP) is provided if the JSON is
  absent or unparseable.
- The `"master_for_all"` profile delivers a single high-quality master;
  platform-specific profiles are applied as adaptations when necessary.

### V2-3: `LOUDSHOT Analyzer` Standalone Prototype
- New console target `LoudshotAnalyzer` (links `loudshot_core`) that:
  - Reads a WAV file (any sample rate, stereo/mono)
  - Measures: Integrated/Short-Term/Momentary LUFS, LRA, correlation
  - True Peak / Sample Peak, DC Offset, Crest Factor
  - Silence detection at start/end, AI features (mud index, sub-bass ratio,
    speech likelihood)
  - Outputs a human-readable report (stdout) and a JSON machine-readable
    report written to `<input>_loudshot_analysis.json`
  - **Never modifies or overwrites the original audio file** — Analysis Only
  - Serves as the "Analysis Only" mode mandated by the V2 roadmap (Phase 0)
  - Reuses the existing `R128Meter` (EBU-validated) and `LoudshotAIEngine`
    with no code duplication.

### V2-4: CMake Reorganization
- `loudshot_core` STATIC library target added to `CMakeLists.txt`
- Plugin target `LOUDSHOT` links against `loudshot_core` (sources removed
  from `target_sources`, previously: `LoudshotProcessor.cpp`,
  `LoudshotEditor.cpp`, `LoudshotFonts.h`)
- Test harnesses (G2Validation, G3Validation, G4Validation, G5Validation,
  RenderTest) link against `loudshot_core` instead of compiling the sources
  directly. Each harness keeps its own `tests/*.cpp` and the
  `LOUDSHOT_TEST_HOOKS=1` define for test API access.
- The `LoudshotAnalyzer` target is new: links `loudshot_core`, includes
  `tests/loudshot_analyzer.cpp`.

### V2-5: Gate Progression & Golden Tests
- V2 introduces a gate culture inspired by the original G1–G5, adapted for
  the new module structure:
  - Phase 0: Audit & foundation (loudshot_core, platform JSON, Analyzer)
  - Phase 1: Analyzer golden tests (per-metric KW verifiable results)
  - Phase 2: DSP refactoring (parametric EQ, spectral bands)
  - Phase 3: Decision engine (PASS/REVIEW/CRITICAL with confidence scores)
  - Phase 4: Distribution (platform profiles, export, validation)
  - Phase 5: AI artifact analysis (spectral anomaly detection)
- Each phase has a gate checklist with PASS/FAIL and evidence (measurement
  values, file:line references, or "—" for inapplicable).
- No phase may be declared complete with a FAIL unresolved.
- The original G1–G5 gate culture from the beta is preserved as a legacy
  reference; new V2 gates follow the same discipline (§0.8 traceability).

## §0.3 Hard Prohibitions (augmented for V2)
- P1: No placeholders (TODO/FIXME/stub/mock beyond test doubles)
- P2: No library substitution (stack: JUCE 8.x, C++20, CMake ≥ 3.24, std lib)
- P3: No algorithm substitution (preserve named algorithms per spec)
- P4: No invented constants (every numeric from doc, standard, or documented formula)
- P5: No scope mutation (parameter IDs, UI base size, gate sequence are immutable)
- P6: No deprecated APIs (verify every JUCE class against pinned version)
- P7: No phase skipping or merging (deliver Phase 0 → 5 in order)
- P8: No fragments (complete, compilable files only)
- P9: No silent workarounds (if ambiguous → BLOCKER REPORT)
- P10: Real-time contract is law (§0.6 audio-thread rules)
- P11: No JSON hard-coding for platform profiles (must live in `docs/platform_profiles.json`)
- P12: No analyzer feature without golden-test verification

## §0.4 Uncertainty Protocol — BLOCKER REPORT
Output exactly:
```
[BLOCKER n]
Spec ref:     §X.Y
Problem:      <one paragraph, technical>
Why §0.3 forbids my obvious options: <list>
Option A:     <description> — tradeoff: <…>
Option B:     <description> — tradeoff: <…>
Awaiting decision.
```

## §0.9 Brand Identity Contract (non-overridable, same force as §0.3)
- B1–B5 unchanged (product strings, codes, UI typography, no brand mutation)
- V2-additional: The LOUDSHOT Analyzer uses the same brand tokens (prefix `Loudshot`,
  tagline `"Mastering for the feed. One shot."`) in its output text and JSON.

---

*This protocol is the authoritative session guide. At each session start, verify
the current phase in docs/PROGRESS.md and the gate status before writing code.*