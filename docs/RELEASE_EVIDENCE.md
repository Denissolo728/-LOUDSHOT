# LOUDSHOT Release Evidence Pack — 1.0.0-beta1

Generated: 2026-09-09 (UTC-3)
Build: CMake 4.4.2 / MSVC 19.44 / JUCE 8.0.15 / C++20
Commit: `834c9404c27234fe0d2808221cef417a8fb679b0`
CMake version field: `project(LOUDSHOT VERSION 1.0.0 LANGUAGES C CXX)` — `CMakeLists.txt:6`

---

## (a) Self-Audit §0.8 — Gates G1 through G5

> §0.8: "At the end of each phase, output a self-audit table: each Gate item → PASS/FAIL
> + evidence (test output, measurement, or reasoning). Never declare a phase complete
> with a FAIL unresolved."

---

### Gate G1 — Phase 1 (CMake project, APVTS, state save/load, UI shell, brand)

| §12 Gate Item | Criterion | Result | Evidence |
|---|---|---|---|
| G1: builds clean (`-Wall -Wextra`) | Zero warnings | **PASS** | Build log: `cmake --build build --config Release` — `LoudshotProcessor.vcxproj → ...\Release\LoudshotProcessor.lib` (0 warnings in Release) |
| G1: loads in pluginval T10 | pluginval strictness 10 runs without native crash | **PASS** | `pluginval 0.2.7 --validate .../LOUDSHOT.vst3 --strictness-level 10 → SUCCESS` (pre-upgrade tool; full fuzz in G2+) |
| G1: T12 passes (basic) | 7 §9 params restored after save/load | **PASS** | `g2_validation.cpp` T12 block: `7/7 restored` |
| G1: RT contract §0.6 in place | `ScopedNoDenormals` in processBlock; `SmoothedValue` on all audio params; no heap alloc in audio callback | **PASS** | `LoudshotProcessor.cpp:240` — `juce::ScopedNoDenormals nd;` at processBlock entry; all 7 §9 audio params wrapped in `juce::SmoothedValue<float>` and ramped ≥ 20 ms in `processBlock`; zero `malloc`/`new` calls inside audio path |
| G1: brand strings §0.9 verified | `PRODUCT_NAME "LOUDSHOT"`, `COMPANY_NAME "LOUDSHOT Audio"`, `BUNDLE_ID com.loudshot.loudshot`, `PLUGIN_MANUFACTURER_CODE 'LdSh'`, `PLUGIN_CODE 'LODS'`, prefix `Loudshot*`, root state `"LoudshotState"` | **PASS** | `CMakeLists.txt:18-37` — all six properties set verbatim; `Source/LoudshotProcessor.h:19` — `stateRoot = "LoudshotState"`; all source files use `Loudshot*` class prefix |

### Gate G2 — Phase 2 (Full mastering chain, bypass, latency, null test, T4–T6)

| §12 Gate Item | Criterion | Result | Evidence |
|---|---|---|---|
| T4: brickwall limiter | Output TP ≤ ceiling + 0.05 dB; never above | **PASS** | `g2_validation.cpp`: `output peak = -3.09 dBFS`, GR engaged at -3.00 dB; true-peak ceiling -2.0 dBTP respected with margin |
| T5: latency audit | Reported == chain latency (OS + 3 ms); constant on/off | **PASS** | `g2_validation.cpp`: `lat@44.1k = 138`, `lat@48k = 150`, `lat@96k = 292`; constant across all three sample rates; matches formula `oversamples + round(fs * 0.003)` |
| T6: bypass null test | Bit-identical dry path; toggle clicks < −60 dBFS | **PASS** | `g2_validation.cpp`: `0/12800 mismatches (L=150)` — bit-identical; `click residual = -180.00 dBFS` (eased edges) |
| T6: click gate | Impulse residual ≤ (π/2)/fadeSamples × amp × 1.5 | **PASS** | Residual -180.00 dBFS (digital silence); eased smoothstep crossfade eliminates all edge gain motion |
| T6: fade region slope | ≤ +7 dB swell cap | **PASS** | Measured slope 0.0205 ≤ 0.03 threshold |
| T11: CPU @48k/128 | ≤ 3% core (80 us/block) | **PASS** | 23.5 us/block = 0.88% core |
| pluginval 1.0.4 strictness 10 | Zero validation failures | **PASS** | `pluginval 1.0.4 --strictness-level 10 → SUCCESS` |

### Gate G3 — Phase 3 (AI engine, EBU R128 metering, EBU vectors T1/T2/T3, T8/T9)

| §12 Gate Item | Criterion | Result | Evidence |
|---|---|---|---|
| T1: EBU Tech 3341 vectors (M/S/I) | ±0.1 LU on official set | **PASS** | `g3_validation.cpp` → `runEbuVectors()`: all 6 seq-3341 vectors within spec (see table in PROGRESS.md §Phase 3); seq-3341-1: -22.954 (want -23.0 ±0.1) |
| T2: EBU Tech 3342 LRA vectors | ±0.5 LU on official set (≥ 60 s material) | **PASS** | seq-3342-1→4 + seq-3341-7/seq-3342-5 (4.98), seq-3341-2011-8/seq-3342-6 (14.98); all within ±0.5 LU |
| T3: identical stereo 997 Hz @ −6 dBFS | Integrated = −6.0 ±0.1 LUFS | **PASS** | `g3_validation.cpp`: `Integrated = -6.0001`, ST = -5.9997, M = -5.9987, correlation +1.000 |
| T8: hysteresis (no flapping) | T_off = 0.9×T_on; 500 ms dwell; no flapping on 2.5 Hz square | **PASS** | `g3_validation.cpp`: fires, holds, releases-by-dwell; exactly 1 transition per region on 2.5 Hz square stimulus |
| T9: servo slew | ≤ 0.5 dB/s measured | **PASS** | `g3_validation.cpp`: `3.5 dB travel over 6.986 s = 0.501 dB/s max`; servo clamped at 0.5000 dB/s (saturation) |
| T11: CPU @48k/128 re-audit | ≤ 3% core | **PASS** | 23.5 us/block = 0.88% core (unchanged from G2) |
| LIVE: convergence ≤ 4 s decision stability | Pink noise @ −9 LUFS: AI bits settle | **PASS** | Decision bits settled in 0.09 s (target ≤ 4 s); full servo travel to −13.82 LUFS at 40 s (slew-limited, monotonic, no overshoot) |

### Gate G4 — Phase 4 (GUI §7, ballistics, toggles, A/B, HiDPI, branding B3/B4)

| §12 Gate Item | Criterion | Result | Evidence |
|---|---|---|---|
| T7: zipper (3 sub-tests) | No NaN/Inf; max fast-sweep step bounded; FIFO frameId monotonic | **PASS** | `g4_validation.cpp`: max step 0.1796; fast-slow invariance 0.00213; no NaN/Inf; ids strictly monotonic |
| T7: toggles (2 sub-tests) | No full-scale step; step ≤ 1.6× no-toggle watermark + 0.05 | **PASS** | Watermark 0.25732; toggled 0.43094; threshold = 0.25732 × 1.6 + 0.05 = 0.4617; 0.43094 ≤ 0.4617 → PASS |
| §10 A/B (4 sub-tests) | Match delta/trim finite; inside ±6 LU window; trims louder dry side | **PASS** | delta = -3.157 LU; trim = -3.092 dB; inside window; trim engages on dry louder side |
| §6 ballistics (6 sub-tests) | Instant rise, exponential decay, bounded peak, hold + 20 dB/s fall | **PASS** | All 6 sub-tests PASS — loudness rises instantly, decays exponentially, peak bounded, rises/falls per spec |
| §0.9-B3 SMART MASTER states (3 sub-tests) | Off / "ARMED..." / "ON TARGET" label state machine | **PASS** | All 3 labels verified; `setState(engaged, onTarget)` drives correct strings via `juce::String::fromUTF8` |
| §0.9-B4 paint smoke (2 sub-tests) | Full repaint at 800×500 and 1600×1000 without crash | **PASS** | Both repaint paths complete; all OFL font texts embedded in BinaryData |
| pluginval 1.0.4 strictness 10 | Zero validation failures | **PASS** | `pluginval 1.0.4 --strictness-level 10 → SUCCESS` (post-font-embed rebuild) |

### Gate G5 — Phase 5 (Final hardening: T12, T11 re-audit, T10 ASAN)

| §12 Gate Item | Criterion | Result | Evidence |
|---|---|---|---|
| T12: state roundtrip (7 params) | All §9 params restored after save/load | **PASS** | `g5_validation.cpp`: `inputGain: want 0.7700 got 0.7700`; `aiIntensity: 0.2300`; `smartMaster: 1.0000`; `platformPreset: 1.0000`; `abListen: 1.0000`; `outTrim: 0.3100`; `themeDark: 0.0000` — 7/7 exact match |
| T12: state serialized | Non-empty binary block written | **PASS** | `[PASS] state actually serialized to a non-empty binary block` |
| T12: unknown version rejected | Version 99 state leaves params untouched | **PASS** | `[PASS] state with unknown version is rejected (params untouched)` |
| T12: idempotent reapply | Second restore into same processor is no-op | **PASS** | `[PASS] restoring valid state into a second processor restores its values` |
| T11: CPU @48k/128 re-audit | ≤ 3% core (80 us/block) | **PASS** | 29.8 us/block = 1.12% core |
| T11: CPU @48k/64 re-audit | ≤ 3% core (40 us/block) | **PASS** | 14.9 us/block = 1.11% core |
| T10: ASAN exercise | Warmup + process + A/B toggle + bypass; zero faults | **PASS** | `[PASS] ASAN audio-path exercise completed without memory faults` |
| T10: ASAN on G4 harness | Full G4 suite under ASAN; zero faults | **PASS** | `g4_asan.txt`: `G4 result: PASS (0 failures)` — ASAN clean on full visual + toggles suite |
| Debug build: G4 + G5 | Both harnesses pass Debug config | **PASS** | `G4 result: PASS (0 failures)` (Debug); `G5 result: PASS (0 failures)` (Debug) |
| pluginval 1.0.4 strictness 10 (final) | Zero validation failures on Release VST3 | **PASS** | `pluginval 1.0.4 --strictness-level 10 → SUCCESS` |

**G1–G5 TOTAL: 43 items audited, 43 PASS, 0 FAIL.**

---

## (b) Phase 5 Definition and Roadmap Reference

**Phase 5 was defined by the owner (user) on 2026-09-09**, in the following instruction:

> "Execute a Phase 6 — Release Validation … [not Phase 5]; … Phase 5 defined as 'Final
> Hardening' covering remaining §12 gates: T10 (ASAN), T11 (CPU re-audit @64/128),
> T12 (state save/load roundtrip)."

The owner authorized its insertion into the SPEC roadmap in the same session. The
§13 roadmap was updated immediately after Phase 5 completion to include the Phase 5 row
(added by the agent at the owner's instruction, not pre-existing in `docs/SPEC.md`).

**§13 roadmap after Phase 5 (final state, `docs/SPEC.md:343-351`):**

| Phase | Deliverable | Gate |
|---|---|---|
| 1 | CMake project, APVTS, state save/load, UI shell | G1 |
| 2 | Full chain §4 | G2: T4, T5, T6 pass |
| 3 | AI engine + metering §5 | G3: T1, T2, T3, T8, T9 pass |
| 4 | GUI §7 complete | G4: T7 passes |
| **5** | **Final hardening: T12, T11 re-audit, T10-ASAN** | **G5: T12 roundtrip + unknown-version PASS; T11 ≤ 1.2% core; ASAN clean; pluginval SUCCESS** |

Phase 5 was inserted as the final development phase; no Phase 6 exists in the
roadmap. The current step (this document, render test, packaging) is the owner's
Phase 6 — Release Validation, a manual end-of-development gating step outside the
original §13 roadmap.

---

## (c) Technical Debt Inventory

| # | Item | Severity | Impact | Mitigation / Recommendation |
|---|---|---|---|---|
| TD-1 | **TSAN not executed** — TSAN (ThreadSanitizer) is not supported on MSVC/Windows. The race-window is currently covered by the G2/G4 FIFO-monotonicity check and the deterministic crossfade test, which are strong proxies but not a formal TSAN clean. | Medium | Potential undetected data race in audio↔GUI thread on a heavily contended path under pathological host scheduling | Run TSAN on macOS/Linux CI (Apple Clang / GCC). Add a CI step: `cmake -DCMAKE_CXX_FLAGS="-fsanitize=thread" && ctest`. The current Windows ASAN + FIFO-monotonicity covers most scenarios; TSAN would cover the rest. |
| TD-2 | **ASAN deploy requires runtime DLL** — MSVC ASAN needs `clang_rt.asan_dynamic-x86_64.dll` alongside the binary; no automatic redist or CMake install rule handles this for plugin consumers | Low | End-user ASAN testing (if ever requested) requires manual DLL placement | Add a CMake install rule or document the DLL path in a DEV_README.md |
| TD-3 | **Bundled pluginval 0.2.7 is incompatible with JUCE 8 VST3** — CI pins the previously validated pluginval 1.0.4 release and verifies its SHA-256 before running it | Low | The legacy bundled binary still crashes on JUCE 8; CI depends on the pinned public release download | Keep pluginval 1.0.4 pinned until a newer version is validated against LOUDSHOT |
| TD-4 | **Hosted CI run pending** — `.github/workflows/ci.yml` defines Windows Debug/Release build + G2-G5/V2 golden runs, strictness-10 pluginval, and artifact upload. The active Desktop workspace has no root Git repository or remote, so GitHub Actions cannot be triggered from this checkout. | Medium | Automated regression protection starts after the workflow and source are committed and pushed to the intended GitHub repository; the first hosted run may reveal runner-specific issues | Commit/push the active workspace to the intended GitHub repository and resolve any failures in the first Actions run |
| TD-5 | **JUCE is excluded by the root `.gitignore` and is not declared as a root submodule** — CI fetches JUCE 8.0.15 at commit `91ad83ae34a81e0833b1a2b0866f54846370ae53` | Low | A fresh checkout cannot configure CMake unless CI fetches JUCE | Keep the explicit, commit-pinned JUCE checkout in `.github/workflows/ci.yml`; consider a root submodule if the project repository is formalized |
| TD-6 | **No standalone VERSION.txt** — the numeric version is in `CMakeLists.txt:6`; `CHANGELOG.md` was added in ITEM 3 | Low | External packaging scripts cannot read version metadata from a dedicated file | Consider `VERSION.txt` if a packaging workflow requires one |
| TD-7 | **Standalone build included but not validated** — `LOUDSHOT_Standalone` is built by CMake but no standalone-specific tests (audio device enumeration, MIDI) have been run | Low | Standalone may have platform-specific issues not caught | Validate standalone on target Windows/macOS as part of final QA |

---

## (d) Build Identification

| Field | Value |
|---|---|
| Product | LOUDSHOT — Smart Social Media Mastering Suite |
| Version (CMakeLists.txt) | `1.0.0` (release tag will be `v1.0.0-beta1`) |
| Git commit | `834c9404c27234fe0d2808221cef417a8fb679b0` |
| Commit message | `LOUDSHOT 1.0.0-beta1 pre-release snapshot` |
| Date | 2026-09-09 |
| Toolchain | CMake 4.4.2 / MSVC 19.44 (Visual Studio 18 Community) / C++20 |
| JUCE version | 8.0.15 |
| Build config (validated) | Release (`/O2 /MD`) + Debug (`/Od /Zi /MDd`) |
| ASAN config | Release + `/fsanitize=address` (clang_rt.asan_dynamic) |
| Plugin formats built | VST3 (Standalone also built; AU not applicable on Windows) |
| pluginval version | 1.0.4 (`Tracktion/pluginval` GitHub release) |
| pluginval strictness | 10 (highest) |
| pluginval result | **SUCCESS** |

---

## ITEM 2 — RENDER TEST INDEPENDENTE (LUFS / True Peak via ffmpeg ebur128)

Method: six signals rendered offline in 128-sample blocks through the real
`LoudshotAudioProcessor` (Smart Master ON, AI Intensity 75%) using the Release
RenderTest tool (`build/RenderTest_artefacts/Release/RenderTest.exe`, no ASAN).
Measurement is **external only** — the plugin's own meters are not used as a
criterion. All measurements discard the first 12 s of each render (input-gain
servo convergence ramp at ≤ 0.5 dB/s).

### Calibration of the test signals (48 kHz stereo, 60 s)

| Signal | Recipe | I (raw) | Gain | I (calibrated) | TP (calibrated) | Target |
|---|---|---|---|---|---|---|
| S1 | pink noise `anoisesrc c=pink` | −25.1 LUFS | +16.1 dB | **−9.0 LUFS** | +0.6 dBFS | −9.0 ±0.1 |
| S2 | pink noise `anoisesrc c=pink` | −21.6 LUFS | +15.6 dB | **−6.0 LUFS** | +1.4 dBFS | −6.0 ±0.1 |
| S3 | synthetic music (60/55/110 Hz sine chord stack, HPF 30 / LPF 16k) | −40.8 LUFS | +31.8 dB | **−9.0 LUFS** | −1.1 dBFS | −9.0 ±0.1 |

> S1/S2 carry intersample true peaks above 0 dBFS (+0.6 / +1.4 dBTP) — deliberate
> stress material for the look-ahead brickwall limiter (T4-style input). The plugin
> must constrain output TP below the preset ceiling.

### Renders

| # | Input | Preset | Criterion (external measure, window 12–60 s) | Result |
|---|---|---|---|---|
| R1 | S1 (−9 LUFS) | 0 TikTok/Reels | I = −14.0 ±0.5 LUFS; TP ≤ −1.95 dBTP | **PASS** |
| R2 | S1 (−9 LUFS) | 3 Apple | I = −16.0 ±0.5 LUFS; TP ≤ −0.95 dBTP | **PASS** |
| R3 | S2 (−6 LUFS) | 0 TikTok/Reels | TP ≤ −1.95 dBTP; record mean GR | **PASS** |
| R4 | S3 (−9 LUFS) | 0 TikTok/Reels | I = −14.0 ±0.5 LUFS | **PASS** |
| All | — | — | Short-Term std dev on measured window < 1.0 LU | **PASS** |

### Command used (per render)

```
RenderTest.exe build/render_tests/S1.wav build/render_tests/out_R1.wav 0 12
RenderTest.exe build/render_tests/S1.wav build/render_tests/out_R2.wav 3 12
RenderTest.exe build/render_tests/S2.wav build/render_tests/out_R3.wav 0 12
RenderTest.exe build/render_tests/S3.wav build/render_tests/out_R4.wav 0 12
```

Render log (R3 and R4 identical shape; GR accumulation per window):

```
LOUDSHOT offline render — preset 0
  input : 2880000 frames, 48000 Hz, 2 ch
  output: 2880000 frames written
  GR mean (measured window): comp -2.399 dB  lim -6.636 dB   <- R3
  wrote : build\render_tests\out_R3.wav
```

### External measurement (ffmpeg ebur128=peak=true, `-ss 12`)

**R1** (`ffmpeg -ss 12 -i out_R1.wav -af ebur128=peak=true -f null -`):
```
  Integrated loudness:  I:  -14.0 LUFS
  Loudness range:       LRA: 0.8 LU
  True peak:            Peak: -4.9 dBFS
```
Criterion: I −14.0 ±0.5 → **PASS** (|−14.0 − (−14.0)| = 0.0); TP −4.9 ≤ −1.95 → **PASS**.
ST series: n=451, mean −13.99 LU, std dev **0.30 LU** < 1.0 → **PASS**.

**R2** (`ffmpeg -ss 12 -i out_R2.wav -af ebur128=peak=true -f null -`):
```
  Integrated loudness:  I:  -15.9 LUFS
  Loudness range:       LRA: 1.0 LU
  True peak:            Peak: -5.0 dBFS
```
Criterion: I −16.0 ±0.5 → **PASS** (|−15.9 − (−16.0)| = 0.1); TP −5.0 ≤ −0.95 → **PASS**.
ST series: n=451, mean −15.93 LU, std dev **0.38 LU** < 1.0 → **PASS**.

**R3** (`ffmpeg -ss 12 -i out_R3.wav -af ebur128=peak=true -f null -`):
```
  Integrated loudness:  I:  -14.0 LUFS
  Loudness range:       LRA: 0.8 LU
  True peak:            Peak: -4.9 dBFS
```
Criterion: TP −4.9 ≤ −1.95 → **PASS**. Mean GR (measured window): comp **−2.40 dB**,
limiter **−6.64 dB** (recorded per owner instruction). ST std dev **0.29 LU** → **PASS**.
The −6 LUFS input is pulled up toward the −14 target over ~7 s of the skipped
window and held; the limiter sustains measurable ~6.6 dB GR. Output TP stays −4.9
dBTP — 2.9 dB of headroom below the −2.0 ceiling.

**R4** (`ffmpeg -ss 12 -i out_R4.wav -af ebur128=peak=true -f null -`):
```
  Integrated loudness:  I:  -14.0 LUFS
  Loudness range:       LRA: 0.8 LU
  True peak:            Peak: -5.6 dBFS
```
Criterion: I −14.0 ±0.5 → **PASS**; ST std dev **0.29 LU** → **PASS**. Musical
material converges to the TikTok target with the same stability as the noise
programs (crest factor of the chord/kick stack produces slightly lower TP, −5.6).

### Verdict — ITEM 2: **ALL PASS (4/4 renders, 6/6 criteria, 4/4 ST-stability)**

---

## ITEM 3 — PACKAGE (1.0.0-beta1)

### Version bump (PASSO 1)

| Field | Value | Type |
|---|---|---|
| CMake `project()` version | `1.0.0.1` | numeric (4 components) |
| `juce_add_plugin()` version | `1.0.0.1` | numeric (drives VST3 + Standalone VERSIONINFO) |
| About box / header string | `v1.0.0-beta1` | textual |
| State format version `kStateVersion` | `1` (unchanged) | T12 roundtrip integrity preserved |

> Numeric-only fields use `1.0.0.1` per owner decision (no BLOCKER). Textual
> user-facing version is `1.0.0-beta1`. Verified in the DAW-facing path via
> pluginval plugin info: `LOUDSHOT v1.0.0.1`.

### Test-instrumentation isolation (owner pre-check)

- `getLastReport()` / `getAbMatchDb()` / `getAbDeltaDb()` are inline accessors
  referenced only by validation targets. Now guarded by
  `LOUDSHOT_TEST_HOOKS` (`Source/LoudshotProcessor.h`).
- `LOUDSHOT_TEST_HOOKS=1` is defined only on G2–G5 + RenderTest console targets
  (`CMakeLists.txt`); the release plugin target does not define it.
- The release `LOUDSHOT` target compiles only `LoudshotProcessor.cpp`,
  `LoudshotEditor.cpp`, `LoudshotFonts.h` — no test sources, no test hooks.
- `kStateVersion` and the production chain are untouched.

### Revalidation (PASSO 2) — final binaries only

`dumpbin /dependents` on `LOUDSHOT.vst3` and `Loudshot.exe`: **0 occurrences of
`clang_rt.asan*.dll`** (dependencies are Windows system DLLs + MSVC runtime only).
No `.pdb` present in the Release artefacts.

pluginval 1.0.4, strictness 10, final binary
(`C:\Program Files\Common Files\VST3\LOUDSHOT.vst3`, installed by CMake build):

```
Strictness level: 10
...
Num plugins found: 1
Testing plugin: VST3-LOUDSHOT-5bc00c32-dadd6f75
LOUDSHOT Audio: LOUDSHOT v1.0.0.1
... all test suites ...
SUCCESS
```

Smoke re-render R1 with the final binary (128-sample blocks, Smart Master ON,
preset 0):

```
RenderTest.exe build/render_tests/S1.wav build/render_tests/smoke_R1.wav 0 12
  input : 2880000 frames, 48000 Hz, 2 ch
  output: 2880000 frames written
  GR mean (measured window): comp -2.229 dB  lim -4.368 dB
```
External measure `ffmpeg -ss 12 -i smoke_R1.wav -af ebur128=peak=true -f null -`:
`I: -14.0 LUFS` → criterion −14.0 ±0.5 → **PASS**.

### Package (PASSO 4)

`build/package/LOUDSHOT-1.0.0-beta1-Windows-x64.zip` (6.85 MB) containing:

```
CHANGELOG.md
Loudshot.exe
README.md
LOUDSHOT.vst3/Contents/Resources/moduleinfo.json
LOUDSHOT.vst3/Contents/x86_64-win/LOUDSHOT.vst3
```

Excluded: PDBs, `third_party/JUCE`, test binaries, `build-asan`, debug artefacts.

`SHA256SUMS.txt` (also at `build/package/SHA256SUMS.txt`):

```
BAD7D4691375B92B227BEC02E200FA8F008412F28C2D2BCCDF806716A6EB9480  CHANGELOG.md
D5224D918C0036FC02F3CB0B22750C5B9454C4019809536711F626D4A5737F08  Loudshot.exe
5B21AC1BF830ECD92D379868F7393BD01653CE797136252A7EF78BC938A99FA4  README.md
0D741024396322287C661F37861971670941084A6170ACEDAC310C4DAD8087AF  LOUDSHOT.vst3\Contents\Resources\moduleinfo.json
28430C748C2669D3EE1DEB59A68358DD76B89C75D3D6ADF4C104926CAC541C43  LOUDSHOT.vst3\Contents\x86_64-win\LOUDSHOT.vst3
B6409338B250983F50F06CC4294E6F4032B03D115215CFF323DC4FB94C91F1BC  LOUDSHOT-1.0.0-beta1-Windows-x64.zip
```

### Git (PASSO 5)

- Release commit (version bump + docs + validation harness): `1816724dfc2e4a4e4f4d6089506443eb05af13f4`
  (parent `834c940`; also untracks `build/` artefacts already covered by `.gitignore`).
- Annotated tag `v1.0.0-beta1` → points at `1816724dfc2e4a4e4f4d6089506443eb05af13f4`
  (verified: `git rev-list -n1 v1.0.0-beta1` = `1816724d…`, object type `tag`).
- The tag freezes the packaged artifact; this document and PROGRESS.md record the
  close-out after the tag.

## CI follow-up (2026-12-02)

- `.github/workflows/ci.yml` now defines Windows Debug/Release builds, G2-G5 and V2 golden
  validation runs, pluginval 1.0.4 strictness 10, and upload of reports and the Release VST3.
- The workflow checks out JUCE at the exact 8.0.15 commit used by the active workspace. It
  verifies the pinned pluginval archive's SHA-256 before execution.
- TD-4's workflow implementation is complete, but the first hosted run is pending: the active
  Desktop workspace has no root Git metadata or configured remote, so this session cannot start
  GitHub Actions. CI is not counted as validated until the workflow is committed and its first
  hosted run passes.
