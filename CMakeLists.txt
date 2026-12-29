cmake_minimum_required(VERSION 3.22)

set(PROJECT_NAME "ScaleRemapper")

# Preserve the desktop deployment target unless the caller specifies one.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin"
   AND (NOT CMAKE_SYSTEM_NAME OR CMAKE_SYSTEM_NAME STREQUAL "Darwin")
   AND "$ENV{MACOSX_DEPLOYMENT_TARGET}" STREQUAL "")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING "macOS deployment target")
endif()

if(CMAKE_BUILD_TYPE MATCHES "Debug")
    set(PROJECT_NAME "${PROJECT_NAME}Dev")
endif()

set(VERSION "1.0.0")

set(SRC_DIR "./src")
set(JUCE_DIR "external/juce")
set(ROLI_BLOCKS "roli_blocks_basics")
set(BLOCKS_DIR "external/${ROLI_BLOCKS}")
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

project(${PROJECT_NAME} VERSION ${VERSION})

# Desktop macOS ships VST3, AU and Standalone; AUv3 is only the iOS app extension, and LV2 is
# only packaged for Linux and Windows. Building unpackaged formats costs time and size.
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin") # not iOS, whose AUv3 appex is the product
    set(FORMATS "Standalone" "VST3" "AU")
else()
    set(FORMATS "Standalone" "VST3" "AUv3" "AU" "LV2")
endif()

# JUCE configures juceaide in a separate CMake process, with its own cache.
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin" AND CMAKE_OSX_DEPLOYMENT_TARGET)
    set(ENV{MACOSX_DEPLOYMENT_TARGET} "${CMAKE_OSX_DEPLOYMENT_TARGET}")
endif()

add_subdirectory(${JUCE_DIR} "juce")

juce_add_module(${BLOCKS_DIR})
if(WIN32)
    message(STATUS "Building for Windows...")
    set(ASIO_DIR "sdk/asio")
    if(EXISTS ${CMAKE_CURRENT_LIST_DIR}/${ASIO_DIR})
        set(BUILD_ASIO 1)
    endif()
endif()

set(VST2_DIR "sdk/vst2")
if(EXISTS ${CMAKE_CURRENT_LIST_DIR}/${VST2_DIR})
    set(BUILD_VST2 1)
    juce_set_vst2_sdk_path(${VST2_DIR})
    list(APPEND FORMATS "VST")
endif()

message(STATUS "Formats added: ${FORMATS}")

juce_add_plugin(${PROJECT_NAME}
    COMPANY_NAME XivilaY
    PRODUCT_NAME "${PROJECT_NAME}"
    NEEDS_MIDI_INPUT TRUE
    NEEDS_MIDI_OUTPUT TRUE
    IS_MIDI_EFFECT TRUE
    PLUGIN_MANUFACTURER_CODE XivY
    PLUGIN_CODE Xiv8
    LV2URI "https://github.com/xivilay/scale-remapper"
    VST3_CATEGORIES "Instrument Tools"
    ICON_SMALL "${SRC_DIR}/icons/64.png"
    ICON_BIG "${SRC_DIR}/icons/512.png"
    FORMATS ${FORMATS}
    AU_SANDBOX_SAFE TRUE  
    BUNDLE_ID "dev.xivilay.scaleRemapper"
    BLUETOOTH_PERMISSION_ENABLED TRUE 
    BLUETOOTH_PERMISSION_TEXT "Needed for bluetooth midi input devices"
)

# Keep JUCE singletons private when a JUCE 7 host loads the JUCE 9 VST3.
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin" AND TARGET ${PROJECT_NAME}_VST3)
    target_link_options(${PROJECT_NAME}_VST3 PRIVATE
        LINKER:-exported_symbol,_bundleEntry LINKER:-exported_symbol,_bundleExit
        LINKER:-exported_symbol,_GetPluginFactory)
endif()

juce_generate_juce_header(${PROJECT_NAME})

target_sources(${PROJECT_NAME} PRIVATE
    "${SRC_DIR}/Main.cpp"
)

target_compile_definitions(${PROJECT_NAME} PRIVATE
    JUCE_USE_CURL=0
    JUCE_WEB_BROWSER=0
)

if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    target_compile_definitions(${PROJECT_NAME} PRIVATE 
        JUCE_SILENCE_XCODE_15_LINKER_WARNING=1
    )
endif()

# Xcode 15+ linker: tolerate weak references to newer system symbols. Only the targets that link.
function(sr_weak_reference_mismatches)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        return()
    endif()
    foreach(target IN LISTS ARGN)
        if(TARGET ${target})
            target_link_options(${target} PRIVATE "-Wl,-weak_reference_mismatches,weak")
        endif()
    endforeach()
endfunction()
sr_weak_reference_mismatches(${PROJECT_NAME}_Standalone ${PROJECT_NAME}_VST3 ${PROJECT_NAME}_AU ${PROJECT_NAME}_AUv3)

if(BUILD_VST2)
    message(STATUS "Adding VST2...")
    target_compile_definitions(${PROJECT_NAME} PUBLIC JUCE_VST3_CAN_REPLACE_VST2=1)
else()
    target_compile_definitions(${PROJECT_NAME} PUBLIC JUCE_VST3_CAN_REPLACE_VST2=0)
endif(BUILD_VST2)

if(BUILD_ASIO)
    message(STATUS "Adding ASIO...")
    target_compile_definitions(${PROJECT_NAME} PRIVATE JUCE_ASIO=1)
    target_include_directories(${PROJECT_NAME} PRIVATE ${ASIO_DIR})
endif(BUILD_ASIO)

target_link_libraries(${PROJECT_NAME} PRIVATE
    juce::juce_recommended_config_flags
    juce::juce_recommended_lto_flags
    juce::juce_recommended_warning_flags

    juce::juce_audio_basics
    juce::juce_audio_devices
    juce::juce_audio_processors
    juce::juce_core
    juce::juce_data_structures
    juce::juce_events
    juce::juce_graphics
    juce::juce_gui_basics

    ${ROLI_BLOCKS}
)

# juce_audio_utils (and juce_gui_extra) are needed only by the Standalone wrapper, and by the iOS
# AUv3 extension (CoreAudioKit's AUViewController). Module libraries compile their sources into the
# target they are linked to, and an AUv3 target cannot compile them itself, so iOS keeps
# them on the shared target. Desktop VST3, AU and LV2 never see them.
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    target_link_libraries(${PROJECT_NAME} PRIVATE juce::juce_audio_utils juce::juce_gui_extra)
elseif(TARGET ${PROJECT_NAME}_Standalone)
    target_link_libraries(${PROJECT_NAME}_Standalone PRIVATE juce::juce_audio_utils juce::juce_gui_extra)
endif()

target_link_libraries(${PROJECT_NAME} PRIVATE
    juce::juce_audio_plugin_client
)

# Golden MIDI behaviour tests. Off by default; does not change the plug-in build.
option(SR_BUILD_TESTS "Build golden MIDI behaviour tests" OFF)
if(SR_BUILD_TESTS)
    juce_add_console_app(ScaleRemapperTests PRODUCT_NAME "ScaleRemapperTests")
    target_sources(ScaleRemapperTests PRIVATE "tests/golden/GoldenMidiTests.cpp")
    target_include_directories(ScaleRemapperTests PRIVATE "${SRC_DIR}")
    # Count C as well as C++ allocations (JUCE HeapBlock uses realloc). Only
    # link the allocator runtime into the test executable, never the plugin.
    option(SR_COUNT_ALLOCATIONS "Count allocations using the Clang ASan runtime" OFF)
    set_property(SOURCE tests/golden/GoldenMidiTests.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        SR_TEST_BUILD=1 SR_COUNT_ALLOCATIONS=$<BOOL:${SR_COUNT_ALLOCATIONS}>)
    if(SR_COUNT_ALLOCATIONS)
        target_link_options(ScaleRemapperTests PRIVATE -fsanitize=address)
    endif()
    target_compile_definitions(ScaleRemapperTests PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 JUCE_MODAL_LOOPS_PERMITTED=1)
    target_link_libraries(ScaleRemapperTests PRIVATE
        juce::juce_recommended_config_flags
        juce::juce_audio_basics
        juce::juce_audio_processors
        juce::juce_core
        juce::juce_events
        ${ROLI_BLOCKS}
    )
    juce_generate_juce_header(ScaleRemapperTests)
    sr_weak_reference_mismatches(ScaleRemapperTests)

    enable_testing()
    add_test(NAME GoldenMidi COMMAND ScaleRemapperTests)
    # The editor test creates real desktop components and needs a display.
    if(APPLE OR WIN32 OR DEFINED ENV{DISPLAY})
        add_test(NAME EditorMidi COMMAND ScaleRemapperTests --editor)
    endif()
endif()
