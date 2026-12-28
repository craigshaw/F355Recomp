# Only the backends see Flycast headers. Build these sources directly, never
# configure the emulator or import objects from a previously built host.
set(core "${PROJECT_SOURCE_DIR}/third_party/flycast/core")
set(runtime "${CMAKE_CURRENT_SOURCE_DIR}/..")
foreach(feature BZIP2 HARFBUZZ BROTLI ZLIB PNG)
    set(FT_DISABLE_${feature} ON CACHE BOOL "" FORCE)
endforeach()
add_subdirectory("${deps}/freetype" vendor/freetype EXCLUDE_FROM_ALL)
# Private glue shared by the two real backends. It contains only parent
# sources and is absent when both device implementations are substituted.
add_library(game_av_platform OBJECT "${bridge}/f355_platform.cpp")
add_library(game_sound OBJECT sound.cpp sound_windows.cpp
    "${core}/audio/audiobackend_directsound.cpp"
    "${core}/audio/audiobackend_sdl2.cpp"
    "${core}/audio/audiobackend_null.cpp"
    "${core}/audio/audiostream.cpp"
    "${core}/hw/aica/aica.cpp"
    "${core}/hw/aica/aica_mem.cpp"
    "${core}/hw/aica/sgc_if.cpp"
    "${core}/hw/aica/dsp.cpp"
    "${core}/hw/aica/dsp_interp.cpp"
    "${core}/hw/aica/dsp_x64.cpp"
    "${core}/hw/arm7/arm7.cpp"
    "${core}/hw/arm7/arm_mem.cpp"
    "${core}/hw/arm7/arm7_rec.cpp"
    "${core}/hw/arm7/arm7_rec_x64.cpp"
    "${core}/windows/unwind_info.cpp")

add_library(game_graphics OBJECT graphics.cpp
    cockpit_textures.cpp
    display.cpp
    "${bridge}/f355_desktop.cpp"
    "${bridge}/f355_aspect.cpp"
    "${bridge}/f355_av_windows.cpp"
    "${core}/rend/norend/norend.cpp"
    "${core}/hw/pvr/pvr.cpp"
    "${core}/hw/pvr/pvr_mem.cpp"
    "${core}/hw/pvr/pvr_regs.cpp"
    "${core}/hw/pvr/Renderer_if.cpp"
    "${core}/hw/pvr/spg.cpp"
    "${core}/hw/pvr/ta.cpp"
    "${core}/hw/pvr/ta_ctx.cpp"
    "${core}/hw/pvr/ta_util.cpp"
    "${core}/hw/pvr/ta_vtx.cpp"
    "${core}/wsi/context.cpp"
    "${core}/wsi/switcher.cpp"
    "${core}/wsi/gl_context.cpp"
    "${core}/wsi/sdl.cpp"
    "${core}/rend/osd.cpp"
    "${core}/rend/sorter.cpp"
    "${core}/rend/TexCache.cpp"
    "${core}/rend/texconv.cpp"
    "${core}/rend/transform_matrix.cpp"
    "${core}/rend/gl4/abuffer.cpp"
    "${core}/rend/gl4/gldraw.cpp"
    "${core}/rend/gl4/gles.cpp"
    "${core}/rend/gl4/gl4naomi2.cpp"
    "${core}/rend/gles/gldraw.cpp"
    "${core}/rend/gles/gles.cpp"
    "${core}/rend/gles/gltex.cpp"
    "${core}/rend/gles/quad.cpp"
    "${core}/rend/gles/postprocess.cpp"
    "${core}/rend/gles/naomi2.cpp"
    "${core}/rend/gles/opengl_driver.cpp"
    "${core}/rend/dx11/dx11_overlay.cpp"
    "${core}/rend/dx11/dx11_renderer.cpp"
    "${core}/rend/dx11/dx11_renderstate.cpp"
    "${core}/rend/dx11/dx11_shaders.cpp"
    "${core}/rend/dx11/dx11_texture.cpp"
    "${core}/rend/dx11/dx11context.cpp"
    "${core}/rend/dx11/dx11_naomi2.cpp"
    "${core}/rend/dx11/oit/dx11_oitrenderer.cpp"
    "${core}/rend/dx11/oit/dx11_oitshaders.cpp"
    "${deps}/glad/src/gl.c"
    "${deps}/xbrz/xbrz.cpp"
    "${deps}/imgui/imgui.cpp"
    "${deps}/imgui/imgui_demo.cpp"
    "${deps}/imgui/imgui_draw.cpp"
    "${deps}/imgui/imgui_cjk.cpp"
    "${deps}/imgui/imgui_stdlib.cpp"
    "${deps}/imgui/imgui_tables.cpp"
    "${deps}/imgui/imgui_widgets.cpp"
    "${deps}/imgui/misc/freetype/imgui_freetype.cpp"
    "${deps}/imgui/backends/imgui_impl_opengl3.cpp"
    "${deps}/imgui/backends/imgui_impl_dx11.cpp")
set_source_files_properties("${core}/hw/pvr/Renderer_if.cpp" PROPERTIES
    COMPILE_OPTIONS "/FIdebug/f355_renderer.h")
set_source_files_properties("${core}/rend/dx11/dx11_renderer.cpp" PROPERTIES
    COMPILE_DEFINITIONS "ta_parse=f355Parse;getOutputFramebufferAspectRatio=f355OutputAspect")
foreach(target game_graphics game_sound game_av_platform)
    target_compile_features(${target} PRIVATE cxx_std_17)
    target_compile_options(${target} PRIVATE /bigobj /utf-8 /openmp)
    target_compile_definitions(${target} PRIVATE F355_BACKEND F355_NATIVE_CPU F355_NATIVE_DEVICES
        F355_STANDALONE=1 DEBUGFAST _CRT_NONSTDC_NO_WARNINGS _CRT_SECURE_NO_WARNINGS
        _WINSOCK_DEPRECATED_NO_WARNINGS NOMINMAX _USE_MATH_DEFINES USE_SDL USE_SDL_AUDIO
        IMGUI_DISABLE_DEMO_WINDOWS IMGUI_DISABLE_DEBUG_TOOLS IMGUI_DEFINE_MATH_OPERATORS
        USE_OPENGL HAVE_D3D11 NOWIDE_NO_LIB FEAT_SHREC=DYNAREC_NONE)
    target_include_directories(${target} BEFORE PRIVATE "${runtime}/flycast/offline"
        "${core}" "${runtime}/flycast" "${deps}" "${deps}/imgui" "${deps}/imgui/backends"
        "${deps}/stb" "${deps}/json" "${deps}/xbyak" "${deps}/glm" "${deps}/glad/include")
    target_link_libraries(${target} PRIVATE SDL2-static game_hash nowide)
endforeach()
target_link_libraries(game_graphics PRIVATE freetype)
add_executable(F355 WIN32 "${runtime}/app/F355.rc")
target_include_directories(F355 PRIVATE "${runtime}/app")
# Release builds use the same tracked artwork as a fresh checkout.
option(F355_LOCAL_LAUNCHER_ART "Embed the private 1440p race capture in a developer build" OFF)
set(motegi "${PROJECT_SOURCE_DIR}/private/recomp/static-v1/superwide-launcher-v1/1440/menu-3960.png")
if(F355_LOCAL_LAUNCHER_ART AND EXISTS "${motegi}")
    file(SHA256 "${motegi}" motegi_hash)
    if(motegi_hash STREQUAL "ad5ef1b9d70767067f03873c57c5d52c6bd97f48235b1e673136de486df2049d")
        target_compile_definitions(F355 PRIVATE F355_MOTEGI="${motegi}")
    endif()
endif()
function(f355_graphics target)
    target_link_libraries(${target} PRIVATE game_graphics freetype d3d11 d3dcompiler dxgi)
endfunction()
function(f355_sound target)
    target_link_libraries(${target} PRIVATE game_sound dsound)
endfunction()
function(f355_av_platform target)
    target_link_libraries(${target} PRIVATE game_av_platform winmm ws2_32 cfgmgr32 wininet psapi setupapi)
endfunction()
f355_graphics(F355)
f355_sound(F355)
f355_av_platform(F355)
target_link_libraries(F355 PRIVATE SDL2main)
f355_program(F355)

# Each half must stand on its own with the other half replaced. Keep every
# object live so an unexercised callback cannot hide an accidental dependency.
foreach(device graphics sound)
    set(test "${device}_test")
    f355_machine_test(${test})
    f355_av_platform(${test})
    if(device STREQUAL "graphics")
        target_compile_definitions(${test} PRIVATE F355_REAL_GRAPHICS)
        f355_graphics(${test})
    else()
        target_compile_definitions(${test} PRIVATE F355_REAL_SOUND)
        f355_sound(${test})
    endif()
endforeach()
