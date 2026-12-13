cmake_minimum_required(VERSION 3.22)
project(SynthTame VERSION 1.0.0)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Use a local JUCE checkout if given (-DJUCE_DIR=...), otherwise download it.
if(DEFINED JUCE_DIR)
    add_subdirectory(${JUCE_DIR} juce)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE
        GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
        GIT_TAG 8.0.4
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

juce_add_plugin(SynthTame
    COMPANY_NAME "Ireground"
    PLUGIN_MANUFACTURER_CODE Irgd
    PLUGIN_CODE Sytm
    FORMATS VST3
    PRODUCT_NAME "SynthTame"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx EQ)

target_sources(SynthTame PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp
    Source/ReaperBridge.cpp)

# Needed for the REAPER extension interface (Steinberg headers shipped with JUCE)
if(DEFINED JUCE_DIR)
    set(SYNTHTAME_JUCE_ROOT ${JUCE_DIR})
else()
    set(SYNTHTAME_JUCE_ROOT ${juce_SOURCE_DIR})
endif()
target_include_directories(SynthTame PRIVATE
    ${SYNTHTAME_JUCE_ROOT}/modules/juce_audio_processors/format_types/VST3_SDK)

if(MSVC)
    target_compile_options(SynthTame PRIVATE /bigobj)
endif()

target_compile_definitions(SynthTame PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(SynthTame
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)
