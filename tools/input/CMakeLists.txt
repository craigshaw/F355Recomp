cmake_minimum_required(VERSION 3.20)
project(F355InputProbe LANGUAGES CXX)
foreach(target IN ITEMS rig_probe F355-Wheel-Test)
    add_executable(${target} rig_probe.cpp)
    target_compile_features(${target} PRIVATE cxx_std_17)
    target_compile_options(${target} PRIVATE /W4 /utf-8)
    target_link_libraries(${target} PRIVATE dinput8 dxguid user32)
    # The rig PC needs only the executable and its usual device drivers.
    set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endforeach()
target_compile_definitions(F355-Wheel-Test PRIVATE F355_GUIDED_PROBE)

# Built separately. Never run a motor test from probe.ps1 or a build.
add_executable(F355-DD1-Test WIN32 EXCLUDE_FROM_ALL dd1_test.cpp)
target_compile_features(F355-DD1-Test PRIVATE cxx_std_17)
target_compile_options(F355-DD1-Test PRIVATE /W4 /utf-8)
target_link_libraries(F355-DD1-Test PRIVATE dinput8 dxguid user32 gdi32)
set_property(TARGET F355-DD1-Test PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
