cmake_minimum_required(VERSION 3.22)
project(LumaState VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")
if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
endif()

# JUCE 8 (AGPLv3): deps/JUCE, a clone of github.com/juce-framework/JUCE
add_subdirectory(deps/JUCE)

option(LUMA_COPY_PLUGINS "Copy the built plugins to the user's plug-in folders" ON)

juce_add_plugin(LumaState
    PRODUCT_NAME "Luma-1 State"
    COMPANY_NAME "Luma Tools"
    BUNDLE_ID "tools.luma.lumastate"
    PLUGIN_MANUFACTURER_CODE Lmtl
    PLUGIN_CODE L1st
    FORMATS AU VST3 Standalone
    IS_SYNTH TRUE
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    AU_MAIN_TYPE kAudioUnitType_MusicDevice
    VST3_CATEGORIES Instrument Tools
    DESCRIPTION "Saves the Luma-1's sounds and patterns in the DAW project and restores them"
    COPY_PLUGIN_AFTER_BUILD ${LUMA_COPY_PLUGINS})

target_sources(LumaState PRIVATE
    Source/LumaProtocol.cpp
    Source/LumaSnapshot.cpp
    Source/LumaSession.cpp
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

target_compile_definitions(LumaState PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(LumaState
    PRIVATE juce::juce_audio_utils juce::juce_audio_devices
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_lto_flags juce::juce_recommended_warning_flags)

# Tests: the protocol against Luma.tools' output, Save / Restore against a fake Luma-1
juce_add_console_app(LumaStateTests PRODUCT_NAME "LumaStateTests")
target_sources(LumaStateTests PRIVATE
    Source/LumaProtocol.cpp
    Source/LumaSnapshot.cpp
    Source/LumaSession.cpp
    Tests/FakeLuma.cpp
    Tests/Tests.cpp)
target_compile_definitions(LumaStateTests PRIVATE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    LUMA_TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Tests")
target_link_libraries(LumaStateTests
    PRIVATE juce::juce_data_structures
    PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

enable_testing()
add_test(NAME LumaStateTests COMMAND LumaStateTests)

# End to end: the built plugin in a host, against a fake Luma-1 on virtual MIDI ports (macOS)
if(APPLE)
    juce_add_console_app(LumaStateE2E PRODUCT_NAME "LumaStateE2E")
    target_sources(LumaStateE2E PRIVATE
        Source/LumaProtocol.cpp Source/LumaSnapshot.cpp Source/LumaSession.cpp
        Source/PluginProcessor.cpp Source/PluginEditor.cpp
        Tests/FakeLuma.cpp Tests/E2E.cpp)
    target_compile_definitions(LumaStateE2E PRIVATE
        JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_PLUGINHOST_VST3=1 JUCE_PLUGINHOST_AU=1 JUCE_MODAL_LOOPS_PERMITTED=1
        JucePlugin_Name="Luma-1 State")
    target_link_libraries(LumaStateE2E
        PRIVATE juce::juce_audio_processors juce::juce_audio_devices juce::juce_gui_basics "-framework CoreAudioKit"
        PUBLIC juce::juce_recommended_config_flags)
endif()
