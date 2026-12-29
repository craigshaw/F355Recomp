# The game is built from the parent project. No reference build inputs.
if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "F355 requires the Windows x64 MSVC toolchain")
endif()
set(generated "${CMAKE_BINARY_DIR}/generated")
set(dream "${PROJECT_SOURCE_DIR}/third_party/dream-recomp/runtime")
set(manifest "${generated}/candidate.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${manifest}")
file(READ "${manifest}" graph)
string(JSON count LENGTH "${graph}" cpu)
math(EXPR last "${count}-1")
foreach(i RANGE ${last})
    string(JSON name GET "${graph}" cpu ${i})
    list(APPEND units "${generated}/${name}")
endforeach()
add_library(game_cpu OBJECT ${units} cpu/engine.cpp cpu/kernels.cpp cpu/fast_angles.cpp
    "${dream}/src/sh4/fsca.cpp")
target_compile_features(game_cpu PRIVATE cxx_std_20)
target_include_directories(game_cpu PRIVATE cpu "${generated}" "${dream}/include")
target_compile_options(game_cpu PRIVATE /bigobj /fp:strict /fp:except-)

# Third-party libraries can be supplied separately. The checkout carries
# the pinned upstream distributions in core/deps alongside the backend.
set(F355_DEPS "${PROJECT_SOURCE_DIR}/third_party/flycast/core/deps" CACHE PATH "Upstream dependency sources")
set(deps "${F355_DEPS}")
option(F355_WITH_FLYCAST "Build the graphics and sound backends" ON)
set(BUILD_SHARED_LIBS OFF)
set(SDL_SHARED OFF)
set(SDL_STATIC ON)
set(SDL_TEST OFF)
set(SDL_TESTS OFF)
set(SDL_INSTALL OFF)
set(SDL_INSTALL_TESTS OFF)
set(SDL2_DISABLE_INSTALL ON)
set(ZSTD_BUILD_PROGRAMS OFF)
set(ZSTD_BUILD_TESTS OFF)
set(ZSTD_BUILD_SHARED OFF)
set(ZSTD_BUILD_STATIC ON)
set(ZSTD_MULTITHREAD_SUPPORT OFF)
set(BUILD_TESTING OFF)
set(NOWIDE_BUILD_TESTS OFF)
set(NOWIDE_BUILD_DOCS OFF)
set(zstd "${deps}/libchdr/deps/zstd-1.5.6")
add_subdirectory("${deps}/SDL" vendor/sdl EXCLUDE_FROM_ALL)
add_subdirectory("${deps}/nowide" vendor/nowide EXCLUDE_FROM_ALL)
add_subdirectory("${zstd}/build/cmake" vendor/zstd EXCLUDE_FROM_ALL)
# libchdr is an independent upstream library. Supply its inflate dependency
# here because zlib's own configure step renames a tracked header in-place.
set(zlib "${deps}/libchdr/deps/zlib-1.3.1")
configure_file("${zlib}/zconf.h.in" vendor/inflate/zconf.h COPYONLY)
add_library(zlibstatic STATIC "${zlib}/adler32.c" "${zlib}/crc32.c" "${zlib}/inffast.c"
    "${zlib}/inflate.c" "${zlib}/inftrees.c" "${zlib}/zutil.c")
target_include_directories(zlibstatic PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/vendor/inflate" "${zlib}")
add_subdirectory("${deps}/libchdr" vendor/chdr EXCLUDE_FROM_ALL)
target_include_directories(chdr-static PRIVATE "${zstd}/lib")
add_library(game_media OBJECT media/image.cpp media/import.cpp)
target_compile_features(game_media PRIVATE cxx_std_17)
target_compile_definitions(game_media PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_link_libraries(game_media PRIVATE chdr-static)
add_executable(media_test EXCLUDE_FROM_ALL "${PROJECT_SOURCE_DIR}/tests/flycast/media_test.cpp")
target_compile_features(media_test PRIVATE cxx_std_17)
target_link_libraries(media_test PRIVATE game_media chdr-static bcrypt)
add_library(game_hash STATIC "${deps}/xxHash/xxhash.c")
target_include_directories(game_hash PUBLIC "${deps}/xxHash")

set(bridge "${CMAKE_CURRENT_SOURCE_DIR}/flycast/debug")
set(machine_sources
    arrays audio audio_dma audio_registers boot console control_registers controller coverage device_bus dma
    executor fast files firmware graphics_dma guarded_unit holly interrupts legacy machine maple
    mappings media menu onchip peripherals region saves scheduler serial session snapshot static
    system_bus timers trace transfers video_memory)
list(TRANSFORM machine_sources PREPEND "${bridge}/f355_")
list(TRANSFORM machine_sources APPEND ".cpp")
add_library(game_machine OBJECT ${machine_sources} app/application.cpp app/host.cpp app/launcher.cpp app/quick.cpp input/windows.cpp input/wheel_windows.cpp)
target_compile_features(game_machine PRIVATE cxx_std_17)
target_include_directories(game_machine PRIVATE flycast "${generated}" "${deps}/stb"
    "${deps}/json" "${zstd}/lib")
target_link_libraries(game_machine PRIVATE SDL2-static game_hash nowide libzstd_static)
string(JSON kernel_hash ERROR_VARIABLE kernel_error GET "${graph}" kernel_sha256)
if(kernel_error)
    # Historical manifests predate standalone emission and identify kernel.inc.
    set(kernel "${PROJECT_SOURCE_DIR}/private/recomp/static-v1/saved-lap-v1/generated/kernel.inc")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${kernel}")
    file(SHA256 "${kernel}" kernel_hash)
endif()
string(LENGTH "${kernel_hash}" kernel_length)
if(NOT kernel_length EQUAL 64 OR NOT kernel_hash MATCHES "^[a-f0-9]+$")
    message(FATAL_ERROR "Invalid standalone kernel identity")
endif()
target_compile_definitions(game_machine PRIVATE F355_KERNEL_SHA256="${kernel_hash}"
    F355_MACHINE F355_STANDALONE F355_NATIVE_CPU F355_NATIVE_DEVICES F355_STATIC_GENERATED=1
    F355_GAME_WIDESCREEN F355_NATIVE_FILES F355_NATIVE_INPUT F355_NATIVE_SAVES
    NOMINMAX NOWIDE_NO_LIB _CRT_SECURE_NO_WARNINGS _USE_MATH_DEFINES)
target_compile_options(game_machine PRIVATE /bigobj /utf-8)

# Link the same application and CPU objects into the real game and the
# independent contract test. The latter keeps even uncalled code live.
function(f355_program target)
    target_link_libraries(${target} PRIVATE game_machine game_cpu SDL2-static game_hash
        game_media chdr-static nowide libzstd_static bcrypt crypt32 gdiplus shlwapi xinput9_1_0 dinput8 comdlg32)
    set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/Release")
endfunction()

function(f355_machine_test target)
    add_executable(${target} EXCLUDE_FROM_ALL "${PROJECT_SOURCE_DIR}/tests/flycast/machine_test.cpp")
    target_compile_features(${target} PRIVATE cxx_std_17)
    target_compile_definitions(${target} PRIVATE F355_MACHINE F355_NATIVE_DEVICES F355_NATIVE_CPU NOMINMAX)
    target_link_options(${target} PRIVATE /OPT:NOREF)
    f355_program(${target})
endfunction()
f355_machine_test(machine_test)
if(F355_WITH_FLYCAST)
    add_subdirectory(av)
endif()
