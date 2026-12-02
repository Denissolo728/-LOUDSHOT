# Spec refs: §0.3 P2 (stack), §0.5 SK-A (CMake targets/JUCE lifecycle), §0.9-B2 (LOUDSHOT branding,
#            codes LdSh/LODS, bundle com.loudshot.loudshot, VST3 subcategory "Fx|Mastering"),
#            §13 Phase 1 (Gate G1) / Phase 2 (Gate G2, juce_dsp for the §4 chain)
cmake_minimum_required(VERSION 3.24)

project(LOUDSHOT VERSION 1.0.0.1 LANGUAGES C CXX)

add_subdirectory(third_party/JUCE)

# ---- loudshot_core: static library with the algorithmic core ----
# Extracted from the beta so that plugin, standalone and test harnesses
# share the same code (no duplication). Contains DSP, AI and metering modules.
add_library(loudshot_core STATIC
        Source/LoudshotDSP.h
        Source/LoudshotAI.h
        Source/LoudshotMetering.h
        Source/LoudshotAudioFifo.h
        Source/LoudshotDecision.h
        Source/LoudshotExport.h
        Source/LoudshotArtifact.h)
target_compile_features(loudshot_core PUBLIC cxx_std_20)
target_include_directories(loudshot_core PUBLIC Source)
target_compile_definitions(loudshot_core
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(loudshot_core
    PUBLIC
        juce::juce_dsp
        juce::juce_graphics
        juce::juce_gui_basics
        juce::juce_audio_processors
        juce::juce_audio_utils)

# ---- LOUDSHOT plugin -------------------------------------------------------
juce_add_plugin(LOUDSHOT
    VERSION 1.0.0.1
    PLUGIN_MANUFACTURER_CODE LdSh
    PLUGIN_CODE LODS
    COMPANY_NAME "LOUDSHOT Audio"
    BUNDLE_ID "com.loudshot.loudshot"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    FORMATS AU VST3 Standalone
    PRODUCT_NAME "LOUDSHOT"
    VST3_CATEGORIES Fx Mastering
    COPY_PLUGIN_AFTER_BUILD ON
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

juce_generate_juce_header(LOUDSHOT)

# ---------------------------------------------------------------------------
# §0.9-B4: embedded typography (OFL fonts only). juce_add_binary_data encodes the
# font files from Assets/Fonts (whatever landed at configure time) into BinaryData;
# LOUDSHOT_HAS_FONTS makes the editor switch from fallback to embedded at compile time.
# ---------------------------------------------------------------------------
set(LOUDSHOT_FONT_DIR ${CMAKE_CURRENT_SOURCE_DIR}/Assets/Fonts)
file(GLOB LOUDSHOT_FONT_FILES
    ${LOUDSHOT_FONT_DIR}/SpaceGrotesk-*.ttf
    ${LOUDSHOT_FONT_DIR}/JetBrainsMono-*.ttf
    ${LOUDSHOT_FONT_DIR}/OFL-*.txt)

# Plugin sources: Processor and Editor are compiled into the plugin target.
# Core DSP/AI/Metering come through loudshot_core link.
target_sources(LOUDSHOT
    PRIVATE
        Source/LoudshotProcessor.cpp
        Source/LoudshotEditor.cpp)

target_link_libraries(LOUDSHOT PRIVATE loudshot_core)

if(LOUDSHOT_FONT_FILES)
    juce_add_binary_data(LOUDSHOT_RESOURCES
        SOURCES
            ${LOUDSHOT_FONT_FILES})
    target_compile_definitions(LOUDSHOT PRIVATE LOUDSHOT_HAS_FONTS=1)
    target_link_libraries(LOUDSHOT PRIVATE LOUDSHOT_RESOURCES)
endif()

target_compile_features(LOUDSHOT PRIVATE cxx_std_20)

target_compile_definitions(LOUDSHOT
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(LOUDSHOT
    PRIVATE
        juce::juce_dsp
        juce::juce_graphics
        juce::juce_gui_basics
        juce::juce_audio_processors
        juce::juce_audio_utils
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# ---------------------------------------------------------------------------
# §13 Phase 2 (Gate G2): headless validation harness for T4/T5/T6/T11. The
# processor/editor host glue is compiled into the harness; DSP algorithms come
# from loudshot_core. T11 budget is asserted in Release only (juce::isDebugBuild).
# ---------------------------------------------------------------------------
juce_add_console_app(G2Validation
    PRODUCT_NAME "G2Validation"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

juce_generate_juce_header(G2Validation)

target_sources(G2Validation
    PRIVATE
        tests/g2_validation.cpp
        Source/LoudshotProcessor.cpp
        Source/LoudshotEditor.cpp)

target_compile_features(G2Validation PRIVATE cxx_std_20)

target_compile_definitions(G2Validation
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JucePlugin_Name="LOUDSHOT"
        LOUDSHOT_TEST_HOOKS=1)

target_include_directories(G2Validation
    PRIVATE
        Source)

target_link_libraries(G2Validation
    PRIVATE
        juce::juce_dsp
        juce::juce_graphics
        juce::juce_gui_basics
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
        loudshot_core)

# ---------------------------------------------------------------------------
# §13 Phase 3 (Gate G3): metering (T1/T2/T3) + AI (T8/T9 + LIVE convergence) harness.
# Compiles the processor/editor host glue; DSP algorithms come from loudshot_core.
# EBU vectors are read from tests/ebu/ when present (T1/T2 opt-in).
# ---------------------------------------------------------------------------
juce_add_console_app(G3Validation
    PRODUCT_NAME "G3Validation"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

juce_generate_juce_header(G3Validation)

target_sources(G3Validation
    PRIVATE
        tests/g3_validation.cpp
        Source/LoudshotProcessor.cpp
        Source/LoudshotEditor.cpp)

target_compile_features(G3Validation PRIVATE cxx_std_20)

target_compile_definitions(G3Validation
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JucePlugin_Name="LOUDSHOT"
        LOUDSHOT_TEST_HOOKS=1)

target_include_directories(G3Validation
    PRIVATE
        Source)

target_link_libraries(G3Validation
    PRIVATE
        juce::juce_dsp
        juce::juce_graphics
        juce::juce_gui_basics
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
        loudshot_core)

# ---------------------------------------------------------------------------
# LOUDSHOT Analyzer — Analysis-only console application (Phase 0 / V2).
# Reads a WAV file, measures audio quality metrics, outputs report.
# Never modifies or overwrites the original audio file.
# ---------------------------------------------------------------------------
juce_add_console_app(LoudshotAnalyzer
    PRODUCT_NAME "LoudshotAnalyzer"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

juce_generate_juce_header(LoudshotAnalyzer)

target_sources(LoudshotAnalyzer
    PRIVATE
        tests/loudshot_analyzer.cpp)

target_compile_features(LoudshotAnalyzer PRIVATE cxx_std_20)

target_compile_definitions(LoudshotAnalyzer
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JucePlugin_Name="LOUDSHOT"
        LOUDSHOT_ANALYZER=1)

target_include_directories(LoudshotAnalyzer
    PRIVATE
        Source)

target_link_libraries(LoudshotAnalyzer
    PRIVATE
        juce::juce_dsp
        juce::juce_graphics
        juce::juce_gui_basics
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
        loudshot_core)

# ---------------------------------------------------------------------------
# Analyzer Golden Validation — ITEM 1 de Fase 1 V2.
# Console app que lê arquivos WAV de teste e valida cada modulo do Analyzer
# contra valores de resposta conhecida (golden tests), com saida PASS/FAIL.
# Baseado na mesma disciplina dos vectors EBU do G3 (tests/ebu/).
# Usage: AnalyzerGoldenValidation <caminho_wav> [<nome_teste>]
# ---------------------------------------------------------------------------
juce_add_console_app(AnalyzerGoldenValidation
    PRODUCT_NAME "AnalyzerGoldenValidation"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

juce_generate_juce_header(AnalyzerGoldenValidation)

target_sources(AnalyzerGoldenValidation
    PRIVATE
        tests/analyzer_golden.cpp)

target_compile_features(AnalyzerGoldenValidation PRIVATE cxx_std_20)

target_compile_definitions(AnalyzerGoldenValidation
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JucePlugin_Name="LOUDSHOT"
        LOUDSHOT_ANALYZER=1)

target_include_directories(AnalyzerGoldenValidation
    PRIVATE
        Source)

target_link_libraries(AnalyzerGoldenValidation
    PRIVATE
        juce::juce_dsp
        juce::juce_graphics
        juce::juce_gui_basics
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
        loudshot_core)

# ---------------------------------------------------------------------------
# §13 Phase 4 (Gate G4): GUI validation, A/B crossfade, ballistics, smart master.
# Compiles processor + editor sources.
# ---------------------------------------------------------------------------
juce_add_console_app(G4Validation
    PRODUCT_NAME "G4Validation"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

juce_generate_juce_header(G4Validation)

target_sources(G4Validation
    PRIVATE
        tests/g4_validation.cpp
        Source/LoudshotProcessor.cpp
        Source/LoudshotEditor.cpp)

target_compile_features(G4Validation PRIVATE cxx_std_20)

target_compile_definitions(G4Validation
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JucePlugin_Name="LOUDSHOT"
        LOUDSHOT_TEST_HOOKS=1)

target_include_directories(G4Validation
    PRIVATE
        Source)

target_link_libraries(G4Validation
    PRIVATE
        juce::juce_dsp
        juce::juce_graphics
        juce::juce_gui_basics
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
        loudshot_core)

if(LOUDSHOT_FONT_FILES)
    target_compile_definitions(G4Validation PRIVATE LOUDSHOT_HAS_FONTS=1)
    target_link_libraries(G4Validation PRIVATE LOUDSHOT_RESOURCES)
endif()

# ---------------------------------------------------------------------------
# §13 Phase 5 (Gate G5): T12 (state roundtrip incl. version, unknown rejected),
# T11 re-audit @48k at 64 and 128 blocks, and the T10 ASAN path. Built in the
# normal Release/Debug configs and again under build-asan (-fsanitize=address:
# TSAN is formally N/A on MSVC/Windows).
# ---------------------------------------------------------------------------
juce_add_console_app(G5Validation
    PRODUCT_NAME "G5Validation"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

juce_generate_juce_header(G5Validation)

target_sources(G5Validation
    PRIVATE
        tests/g5_validation.cpp
        Source/LoudshotProcessor.cpp
        Source/LoudshotEditor.cpp)

target_compile_features(G5Validation PRIVATE cxx_std_20)

target_compile_definitions(G5Validation
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JucePlugin_Name="LOUDSHOT"
        LOUDSHOT_TEST_HOOKS=1)

target_include_directories(G5Validation
    PRIVATE
        Source)

target_link_libraries(G5Validation
    PRIVATE
        juce::juce_dsp
        juce::juce_graphics
        juce::juce_gui_basics
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
        loudshot_core)

# ---------------------------------------------------------------------------
# Phase 6 (ITEM 2): offline render tool for independent LUFS/TP validation.
# Links loudshot_core and compiles the processor/editor host glue.
# ---------------------------------------------------------------------------
juce_add_console_app(RenderTest
    PRODUCT_NAME "RenderTest"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

juce_generate_juce_header(RenderTest)

target_sources(RenderTest
    PRIVATE
        tests/render_test.cpp
        Source/LoudshotProcessor.cpp
        Source/LoudshotEditor.cpp)

target_compile_features(RenderTest PRIVATE cxx_std_20)

target_compile_definitions(RenderTest
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JucePlugin_Name="LOUDSHOT"
        LOUDSHOT_TEST_HOOKS=1)

target_include_directories(RenderTest
    PRIVATE
        Source)

target_link_libraries(RenderTest
    PRIVATE
        juce::juce_dsp
        juce::juce_graphics
        juce::juce_gui_basics
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
        loudshot_core)

# ---------------------------------------------------------------------------
# LOUDSHOT Export — V2 Phase 4 (Distribution)
# Exports audio through the chain for one or all platform profiles.
# Supports --all, --platform, and --validate flags.
# ---------------------------------------------------------------------------
juce_add_console_app(LoudshotExport
    PRODUCT_NAME "LoudshotExport"
    NEEDS_WEB_BROWSER FALSE
    NEEDS_CURL FALSE)

juce_generate_juce_header(LoudshotExport)

target_sources(LoudshotExport
    PRIVATE
        tests/loudshot_export.cpp
        Source/LoudshotProcessor.cpp
        Source/LoudshotEditor.cpp)

target_compile_features(LoudshotExport PRIVATE cxx_std_20)

target_compile_definitions(LoudshotExport
    PRIVATE
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JucePlugin_Name="LOUDSHOT")

target_include_directories(LoudshotExport
    PRIVATE
        Source)

target_link_libraries(LoudshotExport
    PRIVATE
        juce::juce_dsp
        juce::juce_graphics
        juce::juce_gui_basics
        juce::juce_audio_processors
        juce::juce_audio_utils
        juce::juce_recommended_config_flags
        juce::juce_recommended_warning_flags
        loudshot_core)
