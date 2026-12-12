# ScoreBridge: the VST3 plugin that brings a MuseScore score into a DAW (see ../README.md).
#
#   cmake -B build -Dvst3sdk_SOURCE_DIR=/path/to/vst3sdk -DCMAKE_BUILD_TYPE=Release
#   cmake --build build --config Release
#
# The bundle is build/VST3/Release/ScoreBridge.vst3. It plays with FluidSynth and stb_vorbis, the copies MuseScore
# has in this repository (src/framework/audio/thirdparty). CI (.github/workflows/scorebridge.yml) builds it for
# Windows and macOS (and Linux, for the tests).
cmake_minimum_required(VERSION 3.25)
set(CMAKE_OSX_DEPLOYMENT_TARGET 10.15 CACHE STRING "")

if(NOT vst3sdk_SOURCE_DIR)
    message(FATAL_ERROR "Set vst3sdk_SOURCE_DIR to the VST 3 SDK (https://github.com/steinbergmedia/vst3sdk, MIT)")
endif()

project(ScoreBridge VERSION 1.0.0 DESCRIPTION "A MuseScore score in a DAW" LANGUAGES C CXX)
if(APPLE)
    enable_language(OBJCXX)
endif()

set(SMTG_ENABLE_VST3_PLUGIN_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SMTG_ENABLE_VSTGUI_SUPPORT OFF CACHE BOOL "" FORCE)
set(SMTG_CREATE_PLUGIN_LINK OFF CACHE BOOL "" FORCE)
set(SMTG_RUN_VST_VALIDATOR OFF CACHE BOOL "" FORCE)   # CI runs it
set(SMTG_USE_STATIC_CRT ON CACHE BOOL "" FORCE)       # no Visual C++ runtime to install on Windows
option(SCOREBRIDGE_HOSTING "Build the SDK's validator too" OFF)
set(SMTG_ENABLE_VST3_HOSTING_EXAMPLES ${SCOREBRIDGE_HOSTING} CACHE BOOL "" FORCE)

add_subdirectory(${vst3sdk_SOURCE_DIR} ${PROJECT_BINARY_DIR}/vst3sdk)
smtg_enable_vst3_sdk()

# FluidSynth 2.3.3 as MuseScore builds it: no glib, no threads, Ogg Vorbis samples (.sf3) through stb_vorbis
set(MUSE_AUDIO_THIRDPARTY ${CMAKE_CURRENT_LIST_DIR}/../../../src/framework/audio/thirdparty)
include(${MUSE_AUDIO_THIRDPARTY}/fluidsynth/fluidsynth.cmake)
list(FILTER FLUIDSYNTH_SRC EXCLUDE REGEX "\\.h$")
add_library(sb_fluidsynth STATIC ${FLUIDSYNTH_SRC} ${MUSE_AUDIO_THIRDPARTY}/stb/stb_vorbis.c)
target_include_directories(sb_fluidsynth PUBLIC ${FLUIDSYNTH_INC})
target_compile_definitions(sb_fluidsynth PUBLIC ${FLUIDSYNTH_DEF} PRIVATE EXTERN_VORBIS_SUPPORT)
set_target_properties(sb_fluidsynth PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_STANDARD 17)
if(MSVC)
    target_compile_options(sb_fluidsynth PRIVATE /W0 /wd4996)
    set_property(TARGET sb_fluidsynth PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
    target_compile_options(sb_fluidsynth PRIVATE -w)
endif()
if(NOT WIN32)
    target_link_libraries(sb_fluidsynth PUBLIC m)
endif()

# The parts that do not need the SDK, also for the unit tests
add_library(sb_core STATIC
    source/config.cpp
    source/config.h
    source/player.cpp
    source/player.h
    source/sequence.cpp
    source/sequence.h
    source/shared.cpp
    source/shared.h
    source/synth.cpp
    source/synth.h
    source/sync.cpp
    source/sync.h
)
target_compile_features(sb_core PUBLIC cxx_std_17)
set_target_properties(sb_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(sb_core PUBLIC sb_fluidsynth)
if(MSVC)
    set_property(TARGET sb_core PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(VIEW_SOURCES source/view_none.cpp)
if(WIN32)
    set(VIEW_SOURCES source/view_win.cpp)
elseif(APPLE)
    set(VIEW_SOURCES source/view_mac.mm)
endif()

smtg_add_vst3plugin(ScoreBridge
    source/bridge.cpp
    source/bridge.h
    source/controller.cpp
    source/controller.h
    source/entry.cpp
    source/params.h
    source/processor.cpp
    source/processor.h
    source/version.h
    ${VIEW_SOURCES}
)
target_compile_features(ScoreBridge PUBLIC cxx_std_17)
target_link_libraries(ScoreBridge PRIVATE sdk sb_core)
if(WIN32)
    target_link_libraries(ScoreBridge PRIVATE ws2_32 comdlg32 user32 gdi32 winmm)
elseif(APPLE)
    target_link_libraries(ScoreBridge PRIVATE "-framework Cocoa")
    set_source_files_properties(source/view_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    smtg_target_set_bundle(ScoreBridge
        BUNDLE_IDENTIFIER work.appgate.scorebridge
        COMPANY_NAME "appgate.work"
    )
else()
    target_link_libraries(ScoreBridge PRIVATE dl pthread)
endif()

option(SCOREBRIDGE_TESTS "Unit tests (sequence, player)" OFF)
if(SCOREBRIDGE_TESTS)
    enable_testing()
    add_executable(sb_tests tests/core_tests.cpp)
    target_link_libraries(sb_tests PRIVATE sb_core)
    add_test(NAME core COMMAND sb_tests)
endif()
