cmake_minimum_required(VERSION 3.22)
project(MidiBaseline VERSION 1.0 LANGUAGES C CXX OBJCXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    message(FATAL_ERROR "MidiBaseline uses macOS window events and Mach RSS")
endif()

# Standalone project: the product build and the plug-in under test are untouched.
set(JUCE_BUILD_EXTRAS ON)
# Defaults to the repository's JUCE (9.0.7). The baseline was measured with a separate
# JUCE 7.0.9 checkout; pass -DJUCE_SOURCE=/path/to/JUCE-7.0.9 to keep the host fixed across
# plug-in upgrades and compare numbers with that report.
set(JUCE_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../../../external/juce" CACHE PATH "Host JUCE checkout")
add_subdirectory("${JUCE_SOURCE}" juce EXCLUDE_FROM_ALL)
juce_add_console_app(MidiBaseline)
target_sources(MidiBaseline PRIVATE Host.mm)
target_compile_features(MidiBaseline PRIVATE cxx_std_17)
target_compile_definitions(MidiBaseline PRIVATE
    JUCE_PLUGINHOST_VST3=1 JUCE_VST3_HOST_CROSS_PLATFORM_UID=1
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(MidiBaseline PRIVATE juce::juce_audio_processors juce::juce_recommended_config_flags)
