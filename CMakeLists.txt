cmake_minimum_required(VERSION 3.22)
# Release support: Apple Silicon (M2 and later), macOS 11+.
if(CMAKE_HOST_APPLE)
  if(NOT DEFINED CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES arm64 CACHE STRING "Supported Mac architecture")
  endif()
  if(NOT CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
    message(FATAL_ERROR "AirEq supports native Apple Silicon arm64 builds only")
  endif()
  set(CMAKE_OSX_DEPLOYMENT_TARGET 11.0 CACHE STRING "Minimum macOS version")
endif()
project(AirEqStudio VERSION 0.5.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(CTest)
add_library(eq_engine Source/FastDistanceEngine.cpp Source/PearLiteEQEngine.cpp Source/BezEQ3Engine.cpp Source/BezEQ4Engine.cpp
  Source/FatEQEngine.cpp Source/SmoothEQ3Engine.cpp Source/SmoothEQ2Engine.cpp Source/PearEQEngine.cpp
  Source/EverySlewEngine.cpp Source/Slew4Engine.cpp Source/Air4Engine.cpp Source/BiquadHiLoEngine.cpp Source/BiquadStackEngine.cpp Source/BiquadNonLinEngine.cpp)
set_target_properties(eq_engine PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(eq_engine PUBLIC Source)
if(MSVC)
  target_compile_definitions(eq_engine PUBLIC _USE_MATH_DEFINES)
endif()
if(BUILD_TESTING)
  foreach(model IN ITEMS FastDistance PearLiteEQ BezEQ3 BezEQ4 FatEQ SmoothEQ3 SmoothEQ2 PearEQ EverySlew Slew4 Air4)
    add_executable(reference_${model} tests/Reference${model}.cpp)
    target_include_directories(reference_${model} PRIVATE tests/shim)
    target_link_libraries(reference_${model} PRIVATE eq_engine)
    add_test(NAME upstream_${model} COMMAND reference_${model})
  endforeach()
  foreach(model IN ITEMS BiquadHiLo BiquadStack BiquadNonLin)
    add_executable(reference_${model} tests/Reference${model}.cpp
      third_party/airwindows/${model}/${model}.cpp third_party/airwindows/${model}/${model}Proc.cpp)
    target_include_directories(reference_${model} PRIVATE tests/shim)
    target_link_libraries(reference_${model} PRIVATE eq_engine)
    add_test(NAME upstream_${model} COMMAND reference_${model})
  endforeach()
  add_library(ebur128_reference STATIC third_party/libebur128/ebur128.c)
  target_include_directories(ebur128_reference PUBLIC third_party/libebur128 PRIVATE third_party/libebur128/queue)
  if(UNIX)
    target_link_libraries(ebur128_reference PUBLIC m)
  endif()
  add_executable(loudness_tests tests/LoudnessTests.cpp)
  target_include_directories(loudness_tests PRIVATE Source)
  target_link_libraries(loudness_tests PRIVATE ebur128_reference)
  add_test(NAME loudness_match COMMAND loudness_tests)
endif()
option(AIREQ_DSP_ONLY "Build engine and loudness tests without GUI dependencies" OFF)
if(AIREQ_DSP_ONLY)
  return()
endif()
include(FetchContent)
set(JUCE_PATH "" CACHE PATH "Optional existing JUCE 8.0.12 checkout")
if(JUCE_PATH)
  add_subdirectory("${JUCE_PATH}" "${CMAKE_BINARY_DIR}/JUCE")
else()
  FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG 29396c22c93392d6738e021b83196283d6e4d850 GIT_SHALLOW FALSE)
  FetchContent_MakeAvailable(JUCE)
endif()
juce_add_plugin(AirEqStudio
  COMPANY_NAME "Doornenbal Audio"
  BUNDLE_ID "nl.doornenbal.aireqstudio"
  PLUGIN_MANUFACTURER_CODE Jdau
  PLUGIN_CODE Aeq1
  FORMATS VST3
  PRODUCT_NAME "AirEq Studio"
  IS_SYNTH FALSE NEEDS_MIDI_INPUT FALSE NEEDS_MIDI_OUTPUT FALSE
  IS_MIDI_EFFECT FALSE EDITOR_WANTS_KEYBOARD_FOCUS FALSE
  COPY_PLUGIN_AFTER_BUILD FALSE VST3_CATEGORIES Fx EQ)
juce_generate_juce_header(AirEqStudio)
target_sources(AirEqStudio PRIVATE Source/Plugin.cpp)
target_compile_definitions(AirEqStudio PUBLIC
  JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0
  JUCE_DISPLAY_SPLASH_SCREEN=0)
target_link_libraries(AirEqStudio PRIVATE eq_engine juce::juce_audio_utils juce::juce_dsp
  PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
if(BUILD_TESTING)
  foreach(test IN ITEMS PluginChecks LevelMatchChecks SpectrumChecks)
    add_executable(${test} tests/${test}.cpp)
    target_include_directories(${test} PRIVATE "${JUCE_MODULES_DIR}")
    target_compile_definitions(${test} PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1)
    target_link_libraries(${test} PRIVATE AirEqStudio)
    add_test(NAME ${test} COMMAND ${test})
  endforeach()
endif()
