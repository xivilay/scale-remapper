cmake_minimum_required(VERSION 3.22)
project(EditorSmoke VERSION 1.0 LANGUAGES C CXX OBJCXX)

add_subdirectory(../../../../external/juce juce EXCLUDE_FROM_ALL)
juce_add_console_app(EditorSmoke)
target_sources(EditorSmoke PRIVATE StateCheck.mm)
target_compile_features(EditorSmoke PRIVATE cxx_std_17)
target_compile_definitions(EditorSmoke PRIVATE
    JUCE_PLUGINHOST_VST3=1 JUCE_VST3_HOST_CROSS_PLATFORM_UID=1
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1)
target_link_libraries(EditorSmoke PRIVATE juce::juce_audio_processors juce::juce_recommended_config_flags)
