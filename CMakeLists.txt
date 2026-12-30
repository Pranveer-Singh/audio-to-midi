cmake_minimum_required(VERSION 3.22)
project(AudioToMidi VERSION 0.1.0)

option(A2M_TESTS_ONLY "Build only the JUCE-free unit tests" OFF)

if(A2M_TESTS_ONLY)
    set(CMAKE_CXX_STANDARD 17)
    enable_testing()
    add_executable(test_pitch_tracker tests/test_pitch_tracker.cpp)
    target_include_directories(test_pitch_tracker PRIVATE Source)
    add_test(NAME pitch_tracker COMMAND test_pitch_tracker)
    return()
endif()

include(FetchContent)
FetchContent_Declare(JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 8.0.4
    GIT_SHALLOW ON)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(AudioToMidi
    COMPANY_NAME "Pretzel"
    PLUGIN_MANUFACTURER_CODE Prtz
    PLUGIN_CODE A2md
    FORMATS VST3 Standalone
    PRODUCT_NAME "Audio To MIDI"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(AudioToMidi PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginProcessor.h
    Source/PluginEditor.cpp
    Source/PluginEditor.h
    Source/PitchTracker.h)

target_compile_definitions(AudioToMidi PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_USE_MP3AUDIOFORMAT=1
    JUCE_VST3_CAN_REPLACE_VST2=0)

target_link_libraries(AudioToMidi
    PRIVATE juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags
           juce::juce_recommended_lto_flags)
