# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [1.0.0-beta1] - 2026-09-09

### Added

- **SMART MASTER** — live loudness servo that converges to the target of the
  active platform preset, plus a preset matrix for social media platforms.
- **4-band dynamic EQ** (adaptive HPF, bass presence, presence bell, air shelf)
  with per-band dynamic gain driven by program material analysis.
- **Sub-harmonic exciter** (pitch-octave-down synthesis layer).
- **Look-ahead true-peak limiter** (oversampled, polyphase IIR halfband path)
  with a precision ceiling (dBTP).
- **Metering EBU R128** — momentary / short-term / integrated loudness, LRA,
  correlation, and true-peak readouts on the UI.
- **A/B comparison with automatic loudness match**.
- Standalone host application and VST3 plugin (AU target is part of the JUCE
  build matrix but is not part of the Windows x64 package).

### Known limitations

- TSAN (ThreadSanitizer) is formally unavailable on MSVC/Windows — remains
  pending on non-Windows toolchains (registered as technical debt TD-1).
- The Standalone application has been exercised in automated validation but
  final manual QA in a DAW environment is still pending.