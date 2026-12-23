cmake_minimum_required(VERSION 3.22)
project(VinylDeck VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "10.13" CACHE STRING "")
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>") # static CRT

# Use a local JUCE checkout (-DJUCE_DIR=...) or fetch a pinned release.
set(JUCE_DIR "" CACHE PATH "Path to JUCE source")
if(JUCE_DIR)
    add_subdirectory(${JUCE_DIR} JUCE)
else()
    include(FetchContent)
    FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
                         GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(JUCE)
endif()

juce_add_plugin(VinylDeck
    COMPANY_NAME "VinylDeck Audio"
    PLUGIN_MANUFACTURER_CODE Vdck
    PLUGIN_CODE Vd01
    PRODUCT_NAME "VinylDeck"
    FORMATS VST3 Standalone
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    VST3_CATEGORIES Instrument Sampler
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(VinylDeck PRIVATE Source/PluginProcessor.cpp Source/PluginEditor.cpp)

target_compile_definitions(VinylDeck PUBLIC
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_USE_MP3AUDIOFORMAT=1 JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(VinylDeck
    PRIVATE juce::juce_audio_utils
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags
           juce::juce_recommended_warning_flags)

option(VINYLDECK_TESTS "Build the headless DSP smoke test" OFF)
if(VINYLDECK_TESTS)
    add_executable(dsp_test Tests/dsp_test.cpp)
    target_link_libraries(dsp_test PRIVATE VinylDeck)
    target_compile_definitions(dsp_test PRIVATE $<TARGET_PROPERTY:VinylDeck,COMPILE_DEFINITIONS>)
    target_include_directories(dsp_test PRIVATE $<TARGET_PROPERTY:VinylDeck,INCLUDE_DIRECTORIES>)
endif()
