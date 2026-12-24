cmake_minimum_required(VERSION 3.24)
project(StrangeKey VERSION 0.1.0)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.4 GIT_SHALLOW ON)
FetchContent_Declare(stretch GIT_REPOSITORY https://github.com/Signalsmith-Audio/signalsmith-stretch.git GIT_TAG 1.4.0)
FetchContent_MakeAvailable(JUCE stretch)

juce_add_plugin(StrangeKey
    COMPANY_NAME "strange" PRODUCT_NAME "StrangeKey"
    PLUGIN_MANUFACTURER_CODE Strg PLUGIN_CODE Skey
    FORMATS VST3 IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE
    VST3_CATEGORIES Instrument Sampler)
target_sources(StrangeKey PRIVATE Source/Plugin.cpp)
target_compile_definitions(StrangeKey PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(StrangeKey PRIVATE juce::juce_audio_utils juce::juce_dsp signalsmith-stretch
    PUBLIC juce::juce_recommended_config_flags)
