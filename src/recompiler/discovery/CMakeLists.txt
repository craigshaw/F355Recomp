cmake_minimum_required(VERSION 3.24)
project(f355_static_analysis LANGUAGES CXX)
if(MSVC)
  add_compile_options(/EHsc)
endif()
set(DREAM_WERROR ON)
include("${DREAM_ROOT}/cmake/DreamTargetDefaults.cmake")
add_executable(f355_analysis analysis.cpp
  "${DREAM_ROOT}/translator/src/sh4/decoder.cpp"
  "${DREAM_ROOT}/translator/src/analysis/constprop.cpp")
target_include_directories(f355_analysis PRIVATE "${DREAM_ROOT}/translator/include")
dream_target_defaults(f355_analysis)
if(PILOT_GENERATED)
  add_executable(static_pilot "${CMAKE_CURRENT_SOURCE_DIR}/../../../tests/recompiler/dream_probe/runner.cpp"
    "${PILOT_GENERATED}/mapping.cpp" "${PILOT_GENERATED}/unit_0.cpp"
    "${DREAM_ROOT}/runtime/src/fenv.cpp" "${DREAM_ROOT}/runtime/src/sh4/fsca.cpp"
    "${DREAM_ROOT}/runtime/src/sh4/abi_bare.cpp")
  target_compile_definitions(static_pilot PRIVATE F355_WHOLE_FUNCTIONS)
  target_include_directories(static_pilot PRIVATE "${DREAM_ROOT}/runtime/include")
  dream_target_defaults(static_pilot)
endif()
