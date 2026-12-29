cmake_minimum_required(VERSION 3.22)
project(EditorBench VERSION 1.0.0 LANGUAGES C CXX OBJCXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Darwin" OR NOT JUCE_SOURCE)
    message(FATAL_ERROR "Configure on macOS with -DJUCE_SOURCE=/path/to/JUCE-9.0.7")
endif()
add_subdirectory("${JUCE_SOURCE}" juce EXCLUDE_FROM_ALL)

function(add_editor target code web)
    juce_add_plugin(${target}
        COMPANY_NAME Bench BUNDLE_ID "local.bench.${target}"
        PLUGIN_MANUFACTURER_CODE Bnch PLUGIN_CODE ${code}
        FORMATS VST3 IS_MIDI_EFFECT TRUE NEEDS_MIDI_INPUT TRUE NEEDS_MIDI_OUTPUT TRUE
        NEEDS_WEB_BROWSER ${web} COPY_PLUGIN_AFTER_BUILD FALSE)
    target_sources(${target} PRIVATE Processor.cpp)
    target_compile_features(${target} PRIVATE cxx_std_17)
    target_compile_definitions(${target} PUBLIC JUCE_WEB_BROWSER=${web} JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0)
    target_link_libraries(${target} PRIVATE juce::juce_audio_processors juce::juce_recommended_config_flags)
    # Don't coalesce JUCE 9 singleton symbols with a host built against JUCE 7.
    target_link_options(${target}_VST3 PRIVATE
        LINKER:-exported_symbol,_bundleEntry LINKER:-exported_symbol,_bundleExit
        LINKER:-exported_symbol,_GetPluginFactory)
endfunction()

add_editor(BenchWeb Bweb 1)
add_editor(BenchNative Bnat 0)
