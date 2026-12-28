# F355 sources are owned by the parent project, not copied into Flycast.
# Included by the small, pinned Flycast integration fork.
set(f355_runtime "${CMAKE_CURRENT_LIST_DIR}")
if(F355_NATIVE_SAVES)
    if(NOT F355_NATIVE_INPUT)
        message(FATAL_ERROR "Native saves require the native controller build")
    endif()
    target_sources(${PROJECT_NAME} PRIVATE "${f355_runtime}/debug/f355_saves.cpp")
    set_property(SOURCE "${f355_runtime}/debug/f355_trace.cpp"
        TARGET_DIRECTORY ${PROJECT_NAME} APPEND PROPERTY COMPILE_DEFINITIONS F355_NATIVE_SAVES=1)
    set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../../hw/maple/maple_cfg.cpp"
        TARGET_DIRECTORY ${PROJECT_NAME} APPEND PROPERTY COMPILE_DEFINITIONS maple_Create=f355CreateDevice)
endif()
if(F355_NATIVE_INPUT)
    if(NOT WIN32 OR NOT F355_NATIVE_FILES)
        message(FATAL_ERROR "Native controller input requires the Windows file-service build")
    endif()
    target_sources(${PROJECT_NAME} PRIVATE "${f355_runtime}/debug/f355_controller.cpp"
        "${f355_runtime}/../input/windows.cpp")
    set_property(SOURCE "${f355_runtime}/debug/f355_menu.cpp"
        TARGET_DIRECTORY ${PROJECT_NAME} APPEND PROPERTY COMPILE_DEFINITIONS F355_NATIVE_INPUT=1)
    if(NOT F355_STANDALONE)
        set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../../hw/maple/maple_if.cpp"
            TARGET_DIRECTORY ${PROJECT_NAME} APPEND PROPERTY COMPILE_DEFINITIONS getInput=f355GetInput)
    endif()
endif()
if(F355_NATIVE_FILES)
    if(NOT F355_STATIC_ONLY)
        message(FATAL_ERROR "Native files require the static-only build")
    endif()
    target_sources(${PROJECT_NAME} PRIVATE "${f355_runtime}/debug/f355_files.cpp")
    set_property(SOURCE "${f355_runtime}/debug/f355_trace.cpp"
        TARGET_DIRECTORY ${PROJECT_NAME} APPEND PROPERTY COMPILE_DEFINITIONS F355_NATIVE_FILES=1)
    if(NOT F355_STANDALONE)
        set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../../imgread/common.cpp"
            TARGET_DIRECTORY ${PROJECT_NAME} APPEND PROPERTY COMPILE_DEFINITIONS chd_parse=f355OpenFiles)
        set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../../reios/gdrom_hle.cpp"
            TARGET_DIRECTORY ${PROJECT_NAME} APPEND PROPERTY COMPILE_DEFINITIONS libGDR_ReadSector=f355ReadFiles)
        set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../../reios/reios.cpp"
            TARGET_DIRECTORY ${PROJECT_NAME} APPEND PROPERTY COMPILE_DEFINITIONS gdrom_hle_op=f355GdService)
    endif()
endif()
if(F355_GAME_WIDESCREEN)
    if(NOT USE_DX11 OR NOT F355_STATIC_ONLY)
        message(FATAL_ERROR "Game widescreen needs the static-only DX11 build")
    endif()
    # Route only the standard D3D11 renderer's parse and output aspect calls
    # through our adapter. The original TA parser remains in the host.
    target_sources(${PROJECT_NAME} PRIVATE "${f355_runtime}/debug/f355_aspect.cpp")
    set_property(SOURCE "${f355_runtime}/debug/f355_trace.cpp"
        TARGET_DIRECTORY ${PROJECT_NAME} APPEND PROPERTY COMPILE_DEFINITIONS F355_GAME_WIDESCREEN=1)
    set_property(SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/../../rend/dx11/dx11_renderer.cpp"
        TARGET_DIRECTORY ${PROJECT_NAME} APPEND PROPERTY COMPILE_DEFINITIONS
        ta_parse=f355Parse getOutputFramebufferAspectRatio=f355OutputAspect)
endif()
if(MSVC)
    # Resolve sampled native PCs without changing optimization or rebuilding
    # every generated object just to add compiler debug information.
    target_link_options(${PROJECT_NAME} PRIVATE /MAP)
endif()
target_include_directories(${PROJECT_NAME} PRIVATE "${f355_runtime}")
foreach(component trace coverage oracle region static cpu_state aot menu fast audio)
    target_sources(${PROJECT_NAME} PRIVATE "${f355_runtime}/debug/f355_${component}.cpp")
endforeach()

if(F355_STATIC_SOURCE)
    if(EXISTS "${F355_STATIC_SOURCE}.sources.cmake")
        include("${F355_STATIC_SOURCE}.sources.cmake")
        if(F355_NATIVE_UNIT)
            get_filename_component(unit_dir "${F355_NATIVE_UNIT}" DIRECTORY)
            get_filename_component(original_dir "${F355_STATIC_SOURCE}" DIRECTORY)
            if(NOT F355_STANDALONE)
                message(FATAL_ERROR "The native graph requires the standalone game")
            endif()
            set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${F355_NATIVE_UNIT}")
            file(READ "${F355_NATIVE_UNIT}" unit_plan)
            foreach(group originals cpu host)
                string(JSON count LENGTH "${unit_plan}" ${group})
                set(parts_${group})
                if(count GREATER 0)
                    math(EXPR last "${count}-1")
                    foreach(index RANGE ${last})
                        string(JSON name GET "${unit_plan}" ${group} ${index})
                        if(group STREQUAL "originals")
                            set(original_unit "${original_dir}/${name}")
                            if(NOT original_unit IN_LIST F355_STATIC_PARTS)
                                message(FATAL_ERROR "Unknown generated source ${name}")
                            endif()
                            list(REMOVE_ITEM F355_STATIC_PARTS "${original_unit}")
                        else()
                            list(APPEND parts_${group} "${unit_dir}/${name}")
                        endif()
                    endforeach()
                endif()
            endforeach()
            if(F355_STATIC_PARTS OR parts_host OR NOT F355_FP_SOURCE)
                message(FATAL_ERROR "Expected a complete native CPU generation and FP kernels")
            endif()
            string(JSON fp_hash GET "${unit_plan}" base_fp)
            file(SHA256 "${F355_FP_SOURCE}" fp_input)
            if(NOT fp_hash STREQUAL fp_input)
                message(FATAL_ERROR "Regenerate native units with the selected FP source")
            endif()
            get_filename_component(cpu_dir "${f355_runtime}/../cpu" ABSOLUTE)
            add_library(f355_cpu_unit OBJECT ${parts_cpu} "${cpu_dir}/engine.cpp"
                "${cpu_dir}/kernels.cpp" "${cpu_dir}/fast_angles.cpp")
            target_include_directories(f355_cpu_unit PRIVATE "${cpu_dir}" "${unit_dir}"
                "${F355_DREAM_ROOT}/runtime/include")
            target_compile_features(f355_cpu_unit PRIVATE cxx_std_20)
            if(MSVC)
                target_compile_options(f355_cpu_unit PRIVATE /bigobj /MP${F355_AOT_JOBS} /fp:strict /fp:except-)
            else()
                target_compile_options(f355_cpu_unit PRIVATE -frounding-math -ffp-contract=off)
            endif()
            set(adapters "${f355_runtime}/debug/f355_guarded_unit.cpp"
                         "${f355_runtime}/debug/f355_machine.cpp"
                         "${f355_runtime}/debug/f355_session.cpp"
                         "${f355_runtime}/debug/f355_window.cpp"
                         "${f355_runtime}/debug/f355_mappings.cpp"
                         "${f355_runtime}/debug/f355_snapshot.cpp")
            target_sources(${PROJECT_NAME} PRIVATE ${adapters} $<TARGET_OBJECTS:f355_cpu_unit>)
            set_source_files_properties(${adapters} TARGET_DIRECTORY ${PROJECT_NAME}
                PROPERTIES INCLUDE_DIRECTORIES "${unit_dir}" COMPILE_DEFINITIONS F355_STANDALONE=1)
            if(MSVC)
                set_property(SOURCE ${adapters} TARGET_DIRECTORY ${PROJECT_NAME}
                    APPEND PROPERTY COMPILE_OPTIONS /bigobj)
            endif()
        endif()
        if(F355_STATIC_PARTS)
            target_sources(${PROJECT_NAME} PRIVATE ${F355_STATIC_PARTS})
        endif()
        foreach(part ${F355_STATIC_PARTS})
            if(part MATCHES "/fast.cpp$")
                set_source_files_properties("${f355_runtime}/debug/f355_fast.cpp"
                    TARGET_DIRECTORY ${PROJECT_NAME} PROPERTIES COMPILE_DEFINITIONS F355_FAST_GENERATED=1)
            endif()
        endforeach()
        if(MSVC AND F355_STATIC_PARTS)
            set_source_files_properties(${F355_STATIC_PARTS} TARGET_DIRECTORY ${PROJECT_NAME}
                PROPERTIES COMPILE_OPTIONS "/bigobj;/MP${F355_AOT_JOBS}")
        endif()
    else()
        target_sources(${PROJECT_NAME} PRIVATE "${f355_runtime}/debug/f355_static_generated.cpp")
        set_source_files_properties("${f355_runtime}/debug/f355_static_generated.cpp"
            TARGET_DIRECTORY ${PROJECT_NAME} PROPERTIES
            COMPILE_DEFINITIONS "F355_STATIC_GENERATED=\"${F355_STATIC_SOURCE}\"")
        if(MSVC)
            set_source_files_properties("${f355_runtime}/debug/f355_static_generated.cpp"
                TARGET_DIRECTORY ${PROJECT_NAME} PROPERTIES COMPILE_OPTIONS "/bigobj")
        endif()
    endif()
    set_source_files_properties("${f355_runtime}/debug/f355_static.cpp"
        TARGET_DIRECTORY ${PROJECT_NAME} PROPERTIES
        COMPILE_DEFINITIONS "F355_STATIC_GENERATED=\"${F355_STATIC_SOURCE}\"")
    if(MSVC)
        set_source_files_properties("${f355_runtime}/debug/f355_static.cpp"
            TARGET_DIRECTORY ${PROJECT_NAME} PROPERTIES COMPILE_OPTIONS "/bigobj")
    endif()
endif()

if(F355_FP_SOURCE)
    set(fp_adapter "${f355_runtime}/debug/f355_fp.cpp")
    set(fp_table "${F355_DREAM_ROOT}/runtime/src/sh4/fsca.cpp")
    set(fp_sources "${fp_table}")
    if(NOT F355_NATIVE_UNIT)
        list(APPEND fp_sources "${F355_FP_SOURCE}" "${fp_adapter}")
    endif()
    target_sources(${PROJECT_NAME} PRIVATE ${fp_sources})
    target_include_directories(${PROJECT_NAME} SYSTEM PRIVATE "${F355_DREAM_ROOT}/runtime/include")
    if(MSVC)
        set(fp_options /std:c++20 /fp:strict /fp:except- /bigobj)
    else()
        set(fp_options -std=c++20 -frounding-math -ffp-contract=off)
    endif()
    set_source_files_properties(${fp_sources}
        TARGET_DIRECTORY ${PROJECT_NAME} PROPERTIES COMPILE_OPTIONS "${fp_options}")
    # Direct FP regions obey the same host rounding/denormal contract as the
    # retained instruction kernels. No host interpreter compilation flags change.
    foreach(part ${F355_STATIC_PARTS})
        if(part MATCHES "/(driving-fast|host-driving)-[0-9]+.cpp$")
            set(driving_fp_options ${fp_options})
            if(MSVC)
                list(APPEND driving_fp_options /MP${F355_AOT_JOBS})
            endif()
            set_source_files_properties("${part}" TARGET_DIRECTORY ${PROJECT_NAME}
                PROPERTIES COMPILE_OPTIONS "${driving_fp_options}")
        endif()
    endforeach()
endif()

if(F355_AOT_SOURCE)
    if(F355_STATIC_ONLY)
        set_source_files_properties("${f355_runtime}/debug/f355_aot.cpp"
            TARGET_DIRECTORY ${PROJECT_NAME} PROPERTIES COMPILE_DEFINITIONS F355_AOT_DISABLED=1)
    else()
        target_sources(${PROJECT_NAME} PRIVATE ${F355_AOT_SOURCES})
    endif()
    target_compile_definitions(${PROJECT_NAME} PRIVATE F355_AOT_GENERATED=1)
    if(MSVC)
        set_source_files_properties(${F355_AOT_SOURCES} TARGET_DIRECTORY ${PROJECT_NAME}
            PROPERTIES COMPILE_OPTIONS "/bigobj;/MP${F355_AOT_JOBS}")
    endif()
endif()

if(F355_STANDALONE)
    if(NOT WIN32 OR NOT F355_NATIVE_SAVES OR NOT F355_STATIC_SOURCE)
        message(FATAL_ERROR "F355.exe requires the Windows native save build and a static generation")
    endif()
    set(app "${f355_runtime}/../app")
    set(core "${CMAKE_CURRENT_SOURCE_DIR}/../..")
    # Keep the host's reset/trap ABI and snapshot stream. The standalone
    # executable supplies their implementation and opens no disc image.
    set_source_files_properties("${core}/reios/reios.cpp" "${core}/reios/gdrom_hle.cpp"
        "${core}/reios/reios_elf.cpp" "${core}/reios/descrambl.cpp"
        TARGET_DIRECTORY ${PROJECT_NAME} PROPERTIES HEADER_FILE_ONLY TRUE)
    # Own Maple DMA and device identification while retaining the host's
    # device registration, snapshot stream and machine scheduler.
    set_source_files_properties("${core}/hw/maple/maple_if.cpp"
        TARGET_DIRECTORY ${PROJECT_NAME} PROPERTIES HEADER_FILE_ONLY TRUE)
    target_sources(${PROJECT_NAME} PRIVATE "${f355_runtime}/debug/f355_boot.cpp"
        "${f355_runtime}/debug/f355_maple.cpp")
    set_property(SOURCE "${f355_runtime}/debug/f355_files.cpp"
        "${f355_runtime}/debug/f355_controller.cpp" "${f355_runtime}/debug/f355_saves.cpp"
        TARGET_DIRECTORY ${PROJECT_NAME}
        APPEND PROPERTY COMPILE_DEFINITIONS F355_STANDALONE=1)
    set_property(SOURCE "${core}/imgread/common.cpp" TARGET_DIRECTORY ${PROJECT_NAME}
        APPEND PROPERTY COMPILE_DEFINITIONS initDrive=flycastInitDrive libGDR_GetDiscType=flycastGetDiscType)
    set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME F355)
    target_sources(${PROJECT_NAME} PRIVATE "${app}/application.cpp" "${app}/host.cpp"
        "${app}/launcher.cpp" "${app}/quick.cpp" "${app}/F355.rc"
        "${app}/../media/image.cpp" "${app}/../media/import.cpp")
    set_property(SOURCE "${app}/F355.rc" TARGET_DIRECTORY ${PROJECT_NAME}
        APPEND PROPERTY INCLUDE_DIRECTORIES "${app}")
    target_link_libraries(${PROJECT_NAME} PRIVATE bcrypt crypt32 gdiplus shlwapi comdlg32 shell32)
    set_source_files_properties("${core}/../shell/windows/flycast.rc"
        TARGET_DIRECTORY ${PROJECT_NAME} PROPERTIES HEADER_FILE_ONLY TRUE)
    if(NOT F355_NATIVE_UNIT)
        set_property(SOURCE "${core}/windows/winmain.cpp" TARGET_DIRECTORY ${PROJECT_NAME}
            APPEND PROPERTY COMPILE_DEFINITIONS SDL_main=f355WindowsHost flycast_init=f355Initialize)
        set_property(SOURCE "${core}/sdl/sdl.cpp" TARGET_DIRECTORY ${PROJECT_NAME}
            APPEND PROPERTY COMPILE_DEFINITIONS SDL_CreateWindow=f355Window SDL_SetWindowTitle=f355Title SDL_PollEvent=f355Event)
    endif()
    # The production executor runs compiled blocks exclusively. Research
    # builds retain Flycast's interpreter, oracle and legacy AOT comparison.
    if(ENABLE_GDB_SERVER)
        message(FATAL_ERROR "Standalone F355 requires ENABLE_GDB_SERVER=OFF (no interpreter or SHIL register access)")
    endif()
    target_compile_definitions(${PROJECT_NAME} PRIVATE FEAT_SHREC=DYNAREC_NONE)
    set_source_files_properties("${core}/hw/holly/sb.cpp" "${core}/hw/holly/holly_intc.cpp"
        "${core}/hw/pvr/pvr_sb_regs.cpp" "${core}/hw/sh4/modules/dmac.cpp"
        "${core}/hw/sh4/modules/ccn.cpp" "${core}/hw/sh4/modules/tmu.cpp"
        "${core}/hw/sh4/modules/intc.cpp" "${core}/hw/sh4/sh4_interrupts.cpp"
        "${core}/hw/sh4/sh4_sched.cpp" "${core}/hw/sh4/storeq.cpp"
        "${core}/hw/sh4/interpr/sh4_interpreter.cpp"
        "${core}/hw/sh4/interpr/sh4_opcodes.cpp" "${core}/hw/sh4/interpr/sh4_fpu.cpp"
        "${core}/hw/sh4/sh4_opcode_list.cpp" "${f355_runtime}/debug/f355_aot.cpp"
        TARGET_DIRECTORY ${PROJECT_NAME} PROPERTIES HEADER_FILE_ONLY TRUE)
    target_sources(${PROJECT_NAME} PRIVATE "${f355_runtime}/debug/f355_executor.cpp"
        "${f355_runtime}/debug/f355_arrays.cpp"
        "${f355_runtime}/debug/f355_audio_dma.cpp"
        "${f355_runtime}/debug/f355_audio_registers.cpp"
        "${f355_runtime}/debug/f355_control_registers.cpp"
        "${f355_runtime}/debug/f355_device_bus.cpp"
        "${f355_runtime}/debug/f355_dma.cpp"
        "${f355_runtime}/debug/f355_graphics_dma.cpp"
        "${f355_runtime}/debug/f355_video_memory.cpp"
        "${f355_runtime}/debug/f355_holly.cpp"
        "${f355_runtime}/debug/f355_system_bus.cpp"
        "${f355_runtime}/debug/f355_interrupts.cpp"
        "${f355_runtime}/debug/f355_onchip.cpp"
        "${f355_runtime}/debug/f355_scheduler.cpp"
        "${f355_runtime}/debug/f355_store_queues.cpp"
        "${f355_runtime}/debug/f355_timers.cpp")
    if(F355_NATIVE_UNIT)
        set_source_files_properties("${core}/nullDC.cpp" "${core}/ui/mainui.cpp"
            "${core}/emulator.cpp" "${core}/hw/mem/addrspace.cpp" "${core}/hw/sh4/sh4_core_regs.cpp"
            "${core}/hw/sh4/sh4_cycles.cpp" "${f355_runtime}/debug/f355_cpu_state.cpp"
            "${core}/hw/holly/sb_mem.cpp" "${core}/hw/sh4/sh4_rom.cpp"
            "${core}/hw/sh4/dyna/blockmanager.cpp" "${core}/hw/sh4/dyna/decoder.cpp"
            "${core}/hw/sh4/dyna/driver.cpp" "${core}/hw/sh4/dyna/shil.cpp" "${core}/hw/sh4/dyna/ssa.cpp"
            "${core}/hw/sh4/modules/ubc.cpp" "${core}/hw/sh4/modules/rtc.cpp"
            "${core}/hw/sh4/modules/bsc.cpp" "${core}/hw/sh4/modules/cpg.cpp" "${core}/hw/sh4/modules/serial.cpp"
            "${core}/hw/sh4/sh4_mem.cpp" "${core}/hw/sh4/sh4_mmr.cpp"
            "${core}/hw/sh4/modules/mmu.cpp" "${core}/hw/sh4/modules/fastmmu.cpp"
            "${core}/serialize.cpp" "${core}/hw/mem/mem_watch.cpp"
            "${core}/windows/fault_handler.cpp" "${core}/windows/win_vmem.cpp"
            "${core}/hw/naomi/multiboard.cpp" "${core}/hw/pvr/elan.cpp"
            "${f355_runtime}/debug/f355_store_queues.cpp" "${f355_runtime}/debug/f355_oracle.cpp"
            TARGET_DIRECTORY ${PROJECT_NAME} PROPERTIES HEADER_FILE_ONLY TRUE)
        set_property(SOURCE ${adapters} "${app}/quick.cpp" "${app}/host.cpp" "${f355_runtime}/debug/f355_fast.cpp"
            "${f355_runtime}/debug/f355_static.cpp" "${f355_runtime}/debug/f355_executor.cpp"
            "${f355_runtime}/debug/f355_arrays.cpp"
            TARGET_DIRECTORY ${PROJECT_NAME} APPEND PROPERTY COMPILE_DEFINITIONS F355_NATIVE_CPU=1)
        # The Windows backends and resources are added after this directory.
        # Finalize the offline link once the parent target is complete.
        function(f355_offline_link)
            get_target_property(offline_link ${PROJECT_NAME} LINK_LIBRARIES)
            list(REMOVE_ITEM offline_link chdr-static dream_pico_port_api
                LibJuice::LibJuiceStatic miniupnpc::miniupnpc libzip::zip
                tinygettext::tinygettext elf flycast::res Spout_static SpoutDX_static)
            set_property(TARGET ${PROJECT_NAME} PROPERTY LINK_LIBRARIES "${offline_link}")
            get_target_property(defs ${PROJECT_NAME} COMPILE_DEFINITIONS)
            list(REMOVE_ITEM defs VIDEO_ROUTING)
            set_property(TARGET ${PROJECT_NAME} PROPERTY COMPILE_DEFINITIONS "${defs}")
        endfunction()
        cmake_language(DEFER DIRECTORY "${PROJECT_SOURCE_DIR}" CALL f355_offline_link)
        # Compile all AV clients against the same F355 options and session interfaces.
        target_include_directories(${PROJECT_NAME} BEFORE PRIVATE "${f355_runtime}/offline")
        set(exclusions "${f355_runtime}/offline-exclusions.txt")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${exclusions}")
        file(STRINGS "${exclusions}" offline_groups)
        set(offline_sources)
        foreach(group IN LISTS offline_groups)
            string(REPLACE " " ";" names "${group}")
            list(POP_FRONT names folder)
            foreach(name IN LISTS names)
                list(APPEND offline_sources "${core}/${folder}/${name}")
            endforeach()
        endforeach()
        set_source_files_properties(${offline_sources}
            TARGET_DIRECTORY ${PROJECT_NAME} PROPERTIES HEADER_FILE_ONLY TRUE)
        set(devices "${f355_runtime}/debug/f355_platform.cpp" "${f355_runtime}/debug/f355_firmware.cpp"
            "${f355_runtime}/debug/f355_media.cpp" "${f355_runtime}/debug/f355_desktop.cpp"
            "${f355_runtime}/debug/f355_console.cpp" "${f355_runtime}/debug/f355_transfers.cpp"
            "${f355_runtime}/debug/f355_serial.cpp" "${f355_runtime}/debug/f355_peripherals.cpp"
            "${f355_runtime}/debug/f355_av_windows.cpp" "${f355_runtime}/../av/sound_windows.cpp" "${f355_runtime}/debug/f355_legacy.cpp")
        target_sources(${PROJECT_NAME} PRIVATE ${devices})
        foreach(client aspect audio_dma audio_registers boot coverage control_registers device_bus dma files
                       graphics_dma interrupts maple menu region scheduler timers
                       fast static executor arrays trace system_bus controller saves)
            list(APPEND devices "${f355_runtime}/debug/f355_${client}.cpp")
        endforeach()
        set_property(SOURCE ${adapters} ${devices} "${app}/application.cpp" "${app}/quick.cpp" "${app}/host.cpp"
            TARGET_DIRECTORY ${PROJECT_NAME} APPEND PROPERTY COMPILE_DEFINITIONS F355_NATIVE_DEVICES=1)
        # Limit the host configuration switches to their actual consumers.
        if(MSVC)
            set(force_include "/FI")
        else()
            set(force_include "-include")
        endif()
        set_property(SOURCE "${core}/hw/pvr/Renderer_if.cpp" TARGET_DIRECTORY ${PROJECT_NAME}
            APPEND PROPERTY COMPILE_OPTIONS "${force_include}debug/f355_renderer.h")
    else()
        target_sources(${PROJECT_NAME} PRIVATE "${f355_runtime}/debug/f355_timing.cpp")
    endif()
    set_property(SOURCE "${core}/hw/sh4/sh4_mmr.cpp"
        "${core}/hw/aica/aica_if.cpp"
        "${f355_runtime}/debug/f355_static.cpp" "${f355_runtime}/debug/f355_trace.cpp"
        "${f355_runtime}/debug/f355_cpu_state.cpp"
        "${f355_runtime}/debug/f355_executor.cpp" ${F355_STATIC_PARTS}
        TARGET_DIRECTORY ${PROJECT_NAME} APPEND PROPERTY COMPILE_DEFINITIONS F355_STANDALONE=1)
    file(SHA256 "${F355_STATIC_SOURCE}" kernel_hash)
    set_property(SOURCE "${app}/application.cpp" TARGET_DIRECTORY ${PROJECT_NAME}
        APPEND PROPERTY COMPILE_DEFINITIONS "F355_KERNEL_SHA256=\"${kernel_hash}\"")
endif()
