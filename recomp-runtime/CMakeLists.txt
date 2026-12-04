cmake_minimum_required(VERSION 3.20)

project(doaxbv_recomp_runtime C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Official SDL3 VC build for the Windows input host; SDL3.dll is copied beside
# each target that uses it.
if(WIN32)
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    include(FetchContent)
    FetchContent_Declare(SDL3
        URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.16/SDL3-devel-3.4.16-VC.zip
        URL_HASH SHA256=1a784cb2a5c64d56fe7a62090fe9d242d9865f235e4ea9678f1a6ba4e693e7de)
    FetchContent_MakeAvailable(SDL3)
    find_package(SDL3 3.4 CONFIG REQUIRED PATHS "${sdl3_SOURCE_DIR}/cmake" NO_DEFAULT_PATH)
    function(recomp_use_sdl3 target)
        target_link_libraries(${target} PRIVATE SDL3::SDL3)
        add_custom_command(TARGET ${target} POST_BUILD COMMAND "${CMAKE_COMMAND}" -E
            copy_if_different "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:${target}>")
    endfunction()
    # The Vulkan runner compiles its shaders at run time with shaderc. LWJGL's
    # build of shaderc 2c8cae7 imports only KERNEL32; the jar is a zip.
    # shortcut: x64 only; add natives-windows-arm64 when Windows on Arm builds ship.
    set(_shaderc_jar "${CMAKE_BINARY_DIR}/_deps/lwjgl-shaderc-3.4.3-natives-windows.jar")
    set(RECOMP_SHADERC_DLL "${CMAKE_BINARY_DIR}/_deps/shaderc/windows/x64/org/lwjgl/shaderc/shaderc.dll")
    if(NOT EXISTS "${RECOMP_SHADERC_DLL}")
        file(DOWNLOAD
            https://repo1.maven.org/maven2/org/lwjgl/lwjgl-shaderc/3.4.3/lwjgl-shaderc-3.4.3-natives-windows.jar
            "${_shaderc_jar}"
            EXPECTED_HASH SHA256=E8E631D007B36EDF1440CB4D42654A9B5C03BCB91B9C333C6A81EC6A3911F8BC)
        # exFAT and FAT drives cannot restore the jar's entry times; SDL3 above
        # skips them too (CMP0135). TOUCH extracts with the current time instead.
        if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.24)
            set(_shaderc_touch TOUCH)
        endif()
        file(ARCHIVE_EXTRACT INPUT "${_shaderc_jar}" DESTINATION "${CMAKE_BINARY_DIR}/_deps/shaderc"
            PATTERNS windows/x64/org/lwjgl/shaderc/shaderc.dll ${_shaderc_touch})
    endif()
    function(recomp_use_shaderc target)
        add_custom_command(TARGET ${target} POST_BUILD COMMAND "${CMAKE_COMMAND}" -E
            copy_if_different "${RECOMP_SHADERC_DLL}" "$<TARGET_FILE_DIR:${target}>")
    endfunction()
else()
    include(cmake/RecompSDL3.cmake)
endif()

# Dear ImGui draws the runtime's overlay text over the game, through the SDL
# GPU presenter, and on Windows also the D3D11 one; see overlay_*.cpp. Set
# FETCHCONTENT_SOURCE_DIR_IMGUI to configure offline.
if(WIN32 OR SDL3_FOUND)
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    include(FetchContent)
    FetchContent_Declare(imgui
        URL https://github.com/ocornut/imgui/archive/refs/tags/v1.91.9.tar.gz
        URL_HASH SHA256=3872a5f90df78fced023c1945f4466b654fd74573370b77b17742149763a7a7c)
    FetchContent_MakeAvailable(imgui)
    set(_recomp_imgui_backend "${imgui_SOURCE_DIR}/backends/imgui_impl_sdlgpu3.cpp")
    if(WIN32)
        list(APPEND _recomp_imgui_backend "${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp")
    endif()
    add_library(recomp_imgui STATIC
        "${imgui_SOURCE_DIR}/imgui.cpp"
        "${imgui_SOURCE_DIR}/imgui_draw.cpp"
        "${imgui_SOURCE_DIR}/imgui_tables.cpp"
        "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
        "${_recomp_imgui_backend}")
    target_include_directories(recomp_imgui PUBLIC "${imgui_SOURCE_DIR}")
    if(WIN32)
        target_link_libraries(recomp_imgui PUBLIC d3d11 d3dcompiler SDL3::SDL3)
    else()
        recomp_use_sdl3(recomp_imgui)
    endif()
endif()
# Adds the presenter's overlay drawer; the text model and screen queue,
# overlay_text.c, are added where the game side is. Windows draws with D3D11
# unless SDL_GPU follows the target, as for the Vulkan runner.
function(recomp_use_overlay target)
    target_sources(${target} PRIVATE overlay_screen.c overlay_imgui_panel.cpp screenshot.c)
    if(WIN32 AND NOT "${ARGV1}" STREQUAL "SDL_GPU")
        target_sources(${target} PRIVATE overlay_d3d11.cpp)
    else()
        target_sources(${target} PRIVATE overlay_sdl_gpu.cpp)
    endif()
    if(WIN32)
        # screenshot.c asks the shell for the Pictures folder.
        target_link_libraries(${target} PRIVATE shell32 ole32 uuid)
    endif()
    target_link_libraries(${target} PRIVATE recomp_imgui)
endfunction()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Threads REQUIRED)
    add_compile_definitions(_GNU_SOURCE)
    link_libraries(Threads::Threads ${CMAKE_DL_LIBS})
endif()

# Clang contracts a*b+c into FMA by default on AArch64. Keep IEEE operation
# order so guest float results match the x86 hosts and the Windows build.
if(NOT MSVC)
    add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:-ffp-contract=off>)
endif()

if(NOT WIN32)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
        set(RECOMP_FIBER_ASM fiber_switch_arm64.S)
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|amd64")
        set(RECOMP_FIBER_ASM fiber_switch_x86_64.S)
    endif()
    if(CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
        set(RECOMP_FIBER_ASM fiber_switch_arm64.S)
    elseif(CMAKE_OSX_ARCHITECTURES STREQUAL "x86_64")
        set(RECOMP_FIBER_ASM fiber_switch_x86_64.S)
    endif()
endif()

if(MINGW)
    # Match the Windows SDK default so Windows 10 media and audio declarations exist.
    add_compile_definitions(_WIN32_WINNT=0x0A00 WINVER=0x0A00)
    # Link libc++ and libunwind in so the runner needs no toolchain DLLs.
    add_link_options(-static)
endif()

# miniaudio 0.11.22 decodes UserMusic songs where Media Foundation is absent.
if(NOT WIN32)
    set(_miniaudio_dir "${CMAKE_BINARY_DIR}/_deps/miniaudio")
    file(DOWNLOAD
        https://raw.githubusercontent.com/mackron/miniaudio/0.11.22/miniaudio.h
        "${_miniaudio_dir}/miniaudio.h"
        EXPECTED_HASH SHA256=9019743287e443c55e5737a7297f38e5e358561701d6db2d905afb114390c410)
    set_source_files_properties(custom_music.cpp PROPERTIES INCLUDE_DIRECTORIES "${_miniaudio_dir}")
endif()

# Optional SMAA from the third_party/smaa submodule; without it RECOMP_D3D_SMAA
# reports unavailable. The shader source is embedded as a byte list.
set(_smaa_dir "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/smaa")
if(EXISTS "${_smaa_dir}/SMAA.hlsl")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_smaa_dir}/SMAA.hlsl")
    file(READ "${_smaa_dir}/SMAA.hlsl" _smaa_hex HEX)
    # Character literals keep bytes above 0x7f valid in a char array under clang.
    string(REGEX REPLACE "(..)" "'\\\\x\\1'," _smaa_hex "${_smaa_hex}")
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/smaa_hlsl.inc" CONTENT "${_smaa_hex}")
    # Only the presenter uses SMAA; scoping it keeps generated chunks untouched.
    set_source_files_properties(d3d_presenter_d3d11.cpp d3d_presenter_d3d11_test.cpp
        PROPERTIES COMPILE_DEFINITIONS RECOMP_SMAA
        INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR};${_smaa_dir}/Textures")
endif()

# Optional AMD FSR 1.0 from third_party/fsr1 (MIT); without it RECOMP_D3D_UPSCALE=fsr
# falls back to bilinear. The headers are embedded for the shader and included
# directly for their CPU constant setup.
set(_fsr1_dir "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/fsr1")
if(EXISTS "${_fsr1_dir}/ffx_fsr1.h" AND EXISTS "${_fsr1_dir}/ffx_a.h")
    foreach(_fsr1_file ffx_a ffx_fsr1)
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_fsr1_dir}/${_fsr1_file}.h")
        file(READ "${_fsr1_dir}/${_fsr1_file}.h" _fsr1_hex HEX)
        string(REGEX REPLACE "(..)" "'\\\\x\\1'," _fsr1_hex "${_fsr1_hex}")
        file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${_fsr1_file}_hlsl.inc" CONTENT "${_fsr1_hex}")
    endforeach()
    set_property(SOURCE d3d_fsr.cpp APPEND PROPERTY COMPILE_DEFINITIONS RECOMP_FSR1)
    set_property(SOURCE d3d_fsr.cpp
        APPEND PROPERTY INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR};${_fsr1_dir}")
endif()

option(RECOMP_ENABLE_RTGI "Build optional hardware ray-traced GI" ON)
if(WIN32 AND RECOMP_ENABLE_RTGI)
    file(GLOB _rtgi_sdk_bins "$ENV{ProgramFiles\(x86\)}/Windows Kits/10/bin/*/x64")
    list(SORT _rtgi_sdk_bins COMPARE NATURAL ORDER DESCENDING)
    # Setup downloads the pinned DXC into tools/dxc; prefer it over an installed SDK.
    find_program(RECOMP_DXC_EXECUTABLE NAMES dxc
        HINTS "${CMAKE_CURRENT_SOURCE_DIR}/../tools/dxc/bin/x64" ${_rtgi_sdk_bins})
    if(RECOMP_DXC_EXECUTABLE)
        set(_rtgi_enabled TRUE)
        foreach(_stage IN ITEMS trace temporal spatial)
            set(_header "${CMAKE_CURRENT_BINARY_DIR}/rtgi_${_stage}_shader.h")
            string(SUBSTRING "${_stage}" 0 1 _initial)
            string(TOUPPER "${_initial}" _initial)
            string(SUBSTRING "${_stage}" 1 -1 _rest)
            add_custom_command(OUTPUT "${_header}"
                COMMAND "${RECOMP_DXC_EXECUTABLE}" -T cs_6_5 -E ${_stage}Main -WX -O3
                    -Fh "${_header}" -Vn kRtgi${_initial}${_rest}Shader
                    -Fo "${CMAKE_CURRENT_BINARY_DIR}/rtgi_${_stage}_shader.dxil"
                    "${CMAKE_CURRENT_SOURCE_DIR}/d3d_rtgi.hlsl"
                DEPENDS d3d_rtgi.hlsl "${RECOMP_DXC_EXECUTABLE}"
                VERBATIM)
            list(APPEND _rtgi_headers "${_header}")
        endforeach()
        add_custom_target(recomp_rtgi_shaders DEPENDS ${_rtgi_headers})
        # The presenter test includes the presenter source directly.
        set_property(SOURCE d3d_presenter_d3d11.cpp d3d_presenter_d3d11_test.cpp
            d3d_rtgi.cpp APPEND PROPERTY COMPILE_DEFINITIONS RECOMP_RTGI)
    else()
        message(STATUS "RTGI disabled: DXC was not found")
    endif()
elseif(NOT WIN32)
    message(STATUS "RTGI disabled: Windows is required")
else()
    message(STATUS "RTGI disabled: RECOMP_ENABLE_RTGI is OFF")
endif()

set(RECOMP_FUNCTION_SOURCE "" CACHE FILEPATH
    "Authenticated generated function source to compile")
set(RECOMP_FUNCTION_SHA256 "" CACHE STRING
    "SHA-256 from the generated function's authenticated receipt")
set(RECOMP_BOUNDARY_SOURCE "" CACHE FILEPATH
    "Optional authenticated generated caller/callee source to compile")
set(RECOMP_BOUNDARY_SHA256 "" CACHE STRING
    "SHA-256 of the authenticated generated caller/callee source")
set(RECOMP_ENTRY_SOURCE "" CACHE FILEPATH
    "Optional authenticated generated XBE entry source to compile")
set(RECOMP_ENTRY_SHA256 "" CACHE STRING
    "SHA-256 of the authenticated generated XBE entry source")
set(RECOMP_PROGRAM_DIR "" CACHE PATH
    "Authenticated complete generated-source snapshot")
set(RECOMP_PROGRAM_MANIFEST_SHA256 "" CACHE STRING
    "SHA-256 of the authenticated generated-source tree manifest")
if((RECOMP_FUNCTION_SOURCE AND NOT RECOMP_FUNCTION_SHA256) OR
   (RECOMP_FUNCTION_SHA256 AND NOT RECOMP_FUNCTION_SOURCE))
    message(FATAL_ERROR
        "RECOMP_FUNCTION_SOURCE and RECOMP_FUNCTION_SHA256 must be supplied together")
endif()
if((RECOMP_BOUNDARY_SOURCE AND NOT RECOMP_BOUNDARY_SHA256) OR
   (RECOMP_BOUNDARY_SHA256 AND NOT RECOMP_BOUNDARY_SOURCE))
    message(FATAL_ERROR
        "RECOMP_BOUNDARY_SOURCE and RECOMP_BOUNDARY_SHA256 must be supplied together")
endif()
if((RECOMP_ENTRY_SOURCE AND NOT RECOMP_ENTRY_SHA256) OR
   (RECOMP_ENTRY_SHA256 AND NOT RECOMP_ENTRY_SOURCE))
    message(FATAL_ERROR
        "RECOMP_ENTRY_SOURCE and RECOMP_ENTRY_SHA256 must be supplied together")
endif()
if((RECOMP_PROGRAM_DIR AND NOT RECOMP_PROGRAM_MANIFEST_SHA256) OR
   (RECOMP_PROGRAM_MANIFEST_SHA256 AND NOT RECOMP_PROGRAM_DIR))
    message(FATAL_ERROR
        "RECOMP_PROGRAM_DIR and RECOMP_PROGRAM_MANIFEST_SHA256 must be supplied together")
endif()

# The binary .ico stays out of git; see docs/building.md.
set(RECOMP_APP_ICON "" CACHE FILEPATH "Optional .ico embedded in the program and launcher")
if(RECOMP_APP_ICON)
    file(TO_CMAKE_PATH "${RECOMP_APP_ICON}" app_icon)
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/app_icon.rc"
        CONTENT "1 ICON \"${app_icon}\"\n")
endif()

# Windows entry points for the PowerShell launcher, so the files carry the app icon:
# recomp_launcher opens it, recomp_play (DOAXBV.exe) plays with the saved settings.
if(WIN32)
    add_executable(recomp_launcher ../tools/launcher_windows.c)
    add_executable(recomp_play ../tools/launcher_windows.c)
    target_compile_definitions(recomp_play PRIVATE RECOMP_LAUNCHER_PLAY)
    foreach(entry recomp_launcher recomp_play)
        set_target_properties(${entry} PROPERTIES WIN32_EXECUTABLE TRUE)
        target_link_libraries(${entry} PRIVATE user32)
        if(RECOMP_APP_ICON)
            target_sources(${entry} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/app_icon.rc")
        endif()
    endforeach()
endif()
if(MSVC)
    set(_recomp_force_include "/FI${CMAKE_CURRENT_SOURCE_DIR}/runtime.h")
else()
    set(_recomp_force_include
        "-include" "${CMAKE_CURRENT_SOURCE_DIR}/runtime.h")
endif()

set(_recomp_test_leaf_source runtime_public_fixture.c)
set(_recomp_test_uses_public_fixture TRUE)
if(RECOMP_FUNCTION_SOURCE)
    get_filename_component(_recomp_function_source
        "${RECOMP_FUNCTION_SOURCE}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    if(NOT EXISTS "${_recomp_function_source}")
        message(FATAL_ERROR "RECOMP_FUNCTION_SOURCE does not exist")
    endif()

    file(SHA256 "${_recomp_function_source}" _recomp_function_sha256)
    string(TOLOWER "${RECOMP_FUNCTION_SHA256}" _expected_function_sha256)
    if(NOT _recomp_function_sha256 STREQUAL _expected_function_sha256)
        message(FATAL_ERROR
            "RECOMP_FUNCTION_SOURCE does not match the authenticated receipt")
    endif()

    set_source_files_properties("${_recomp_function_source}" PROPERTIES
        COMPILE_DEFINITIONS RECOMP_GENERATED_CODE
        COMPILE_OPTIONS "${_recomp_force_include}")
    set(_recomp_test_leaf_source "${_recomp_function_source}")
    set(_recomp_test_uses_public_fixture FALSE)
endif()

set(RECOMP_PROGRAM_EBP_EXPECTED 11052 CACHE STRING
    "Expected generated EBP prologue override count")

add_executable(recomp_runtime_test
    runtime.c
    stop_report.c
    runtime_test.c
    animation_track_adapter_test.c
    xapi_time_adapter_test.cpp
    device_model.c
    device_model_test.c
    d3d_creation_model.c
    d3d_creation_adapter.c
    d3d_creation_model_test.c
    d3d_draw_model.c
    d3d_draw_adapter_test.c
    d3d_draw_model_test.c
    d3d_frame_model.c
    d3d_frame_model_test.c
    d3d_frame_adapter.c
    d3d_frame_adapter_test.c
    d3d_vblank.cpp
    d3d_presenter_memory.c
    d3d_presenter_memory_test.c
    d3d_render_state_model.c
    d3d_render_state_adapter.c
    d3d_render_state_model_test.c
    d3d_texture_model.c
    d3d_texture_adapter.c
    d3d_texture_model_test.c
    d3d_tile_model.c
    d3d_tile_adapter.c
    d3d_tile_model_test.c
    d3d_vertex_shader_model.c
    d3d_vertex_shader_adapter.c
    d3d_vertex_shader_model_test.c
    xbox_adpcm.c
    dsound_service_model.c
    dsound_service_adapter.c
    dsound_service_adapter_test.c
    custom_music.cpp
    soundtrack_adapter.c
    custom_music_test.cpp
    movie_color_model.c
    cri_service_model.c
    cri_service_model_test.c
    cri_service_adapter.c
    cri_service_adapter_test.c
    crt_format_model.c
    crt_format_adapter.c
    crt_format_adapter_test.c
    crt_string_adapter.c
    crt_string_adapter_test.c
    fiber_model.c
    fiber_adapter.c
    native_fiber.c
    fiber_adapter_test.c
    fiber_model_test.c
    flag_macro_test.c
    sse_semantics_test.c
    directory_model.c
    directory_model_test.c
    input_model.c
    input_adapter.c
    input_model_test.c
    input_pulse_source.c
    input_pulse_source_test.c
    symbolic_link_model.c
    symbolic_link_model_test.c
    xapi_time_adapter.cpp
    game_scheduler.c
    game_display.c
    game_rollback.c
    guest_snapshot.c
    game_frame_replay.c
    game_scene.c
    game_world.c
    game_world_timers.c
    game_world_motion.c
    game_world_wave.c
    game_actor.c
    game_secondary.c
    game_actor_transition.c
    game_scene_test.c
    game_actor_test.c
    game_world_test.c
    game_camera.c
    game_camera_smoothing.c
    game_camera_timers.c
    game_camera_script.c
    game_camera_test.c
    game_environment.c
    game_environment_test.c
    game_input.c
    game_input_test.c
    game_scheduler_test.c
    program_manual.c
    free_camera_adapter.c
    viewer_menu_adapter.c
    animation_track.c
    animation_track_adapter.c
    animation_probe.c
    d3d_pose_replay.c
    animation_palette.c
    animation_skeleton.c
    animation_pose.c
    animation_seam.c
    animation_visual.c
    animation_camera.c
    animation_split_adapter.c
    d3d_split_pose.c
    save_adapter.c
    body_joints.c
    body_joints_adapter.c
    body_morph.c
    body_morph_adapter.c
    ohci_model.c
    ohci_model_test.c
    apu_model.c
    apu_model_test.c
    kernel_interrupt.c
    kernel_memory.c
    kernel_memory_test.c
    kernel_file.c
    kernel_file_save_test.c
    save_transaction.cpp
    kernel_rtl.c
    kernel_rtl_test.c
    kernel_crypto.c
    kernel_crypto_test.c
    kernel_thread.c
    kernel_thread_test.c
    kernel_video.c
    kernel_video_test.c
    kernel_ordinals.c
    "${_recomp_test_leaf_source}")
# Generated code calls the x87 transcendentals in recomp_portable_math.
target_link_libraries(recomp_runtime_test PRIVATE recomp_portable_math)
if(NOT MSVC)
    target_link_libraries(recomp_runtime_test PRIVATE m)
endif()
target_include_directories(recomp_runtime_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
if(WIN32)
    # Media Foundation is delay-loaded: Windows N editions and Server without the
    # Media Foundation feature lack it, and custom music then stays disabled.
    set(RECOMP_MEDIA_FOUNDATION mfplat mfreadwrite mfuuid ole32 delayimp)
    if(MSVC)
        set(RECOMP_MEDIA_FOUNDATION_DELAYLOAD /DELAYLOAD:mfplat.dll /DELAYLOAD:mfreadwrite.dll)
    else()
        set(RECOMP_MEDIA_FOUNDATION_DELAYLOAD
            -Wl,-Xlink=-delayload:mfplat.dll -Wl,-Xlink=-delayload:mfreadwrite.dll)
    endif()
    target_link_libraries(recomp_runtime_test PRIVATE ${RECOMP_MEDIA_FOUNDATION})
    target_link_options(recomp_runtime_test PRIVATE ${RECOMP_MEDIA_FOUNDATION_DELAYLOAD})
else()
    target_sources(recomp_runtime_test PRIVATE win32_compat.c)
    if(RECOMP_FIBER_ASM)
        enable_language(ASM)
        target_sources(recomp_runtime_test PRIVATE ${RECOMP_FIBER_ASM})
    endif()
endif()
target_compile_definitions(recomp_runtime_test PRIVATE
    RECOMP_D3D_FRAME_ENABLED RECOMP_DSOUND_TEST_CLOCK)

if(_recomp_test_uses_public_fixture)
    target_compile_definitions(recomp_runtime_test PRIVATE
        RECOMP_PUBLIC_LEAF_FIXTURE)
endif()

if(RECOMP_BOUNDARY_SOURCE)
    get_filename_component(_recomp_boundary_source
        "${RECOMP_BOUNDARY_SOURCE}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    if(NOT EXISTS "${_recomp_boundary_source}")
        message(FATAL_ERROR "RECOMP_BOUNDARY_SOURCE does not exist")
    endif()

    file(SHA256 "${_recomp_boundary_source}" _recomp_boundary_sha256)
    string(TOLOWER "${RECOMP_BOUNDARY_SHA256}" _expected_boundary_sha256)
    if(NOT _recomp_boundary_sha256 STREQUAL _expected_boundary_sha256)
        message(FATAL_ERROR
            "RECOMP_BOUNDARY_SOURCE does not match its authenticated SHA-256")
    endif()

    set_source_files_properties("${_recomp_boundary_source}" PROPERTIES
        COMPILE_DEFINITIONS RECOMP_GENERATED_CODE
        COMPILE_OPTIONS "${_recomp_force_include}")
    add_executable(recomp_runtime_boundary_test
        runtime.c
        stop_report.c
        runtime_boundary_test.c
        ohci_model.c
        kernel_ordinals.c
        apu_model.c
        "${_recomp_boundary_source}")
    target_include_directories(recomp_runtime_boundary_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(recomp_runtime_boundary_test PRIVATE recomp_portable_math)
endif()

if(RECOMP_ENTRY_SOURCE)
    get_filename_component(_recomp_entry_source
        "${RECOMP_ENTRY_SOURCE}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    if(NOT EXISTS "${_recomp_entry_source}")
        message(FATAL_ERROR "RECOMP_ENTRY_SOURCE does not exist")
    endif()

    file(SHA256 "${_recomp_entry_source}" _recomp_entry_sha256)
    string(TOLOWER "${RECOMP_ENTRY_SHA256}" _expected_entry_sha256)
    if(NOT _recomp_entry_sha256 STREQUAL _expected_entry_sha256)
        message(FATAL_ERROR
            "RECOMP_ENTRY_SOURCE does not match its authenticated SHA-256")
    endif()

    set_source_files_properties("${_recomp_entry_source}" PROPERTIES
        COMPILE_DEFINITIONS RECOMP_GENERATED_CODE
        COMPILE_OPTIONS "${_recomp_force_include}")
    add_executable(recomp_runner
        runtime.c
        stop_report.c
        runner.cpp
        guest_snapshot.c
        runner_imports.c
        kernel_ordinals.c
        kernel_dispatch.c
        kernel_config.c
        kernel_debug.c
        device_model.c
        ohci_model.c
        apu_model.c
        kernel_device.c
        kernel_interrupt.c
        kernel_file.c
        save_transaction.cpp
        kernel_memory.c
        kernel_rtl.c
        kernel_crypto.c
        kernel_thread.c
        kernel_video.c
        host_diagnostics.cpp
        directory_model.c
        symbolic_link_model.c
        "${_recomp_entry_source}"
        ../xbe/sha.cpp
        ../xbe/xbe_parser.cpp)
    target_include_directories(recomp_runner PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/../xbe")
    target_link_libraries(recomp_runner PRIVATE recomp_portable_math)
    if(WIN32)
        target_link_libraries(recomp_runner PRIVATE bcrypt dbghelp winmm)
    else()
        target_sources(recomp_runner PRIVATE win32_compat.c)
        if(RECOMP_FIBER_ASM)
            enable_language(ASM)
            target_sources(recomp_runner PRIVATE ${RECOMP_FIBER_ASM})
        endif()
        recomp_use_sdl3(recomp_runner)
    endif()
endif()

if(RECOMP_PROGRAM_DIR)
    get_filename_component(_recomp_program_dir
        "${RECOMP_PROGRAM_DIR}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    file(GLOB _recomp_program_names LIST_DIRECTORIES false
        RELATIVE "${_recomp_program_dir}"
        "${_recomp_program_dir}/recomp_[0-9][0-9][0-9][0-9].c")
    list(SORT _recomp_program_names)
    if(NOT _recomp_program_names)
        message(FATAL_ERROR "Authenticated program has no source chunks")
    endif()
    set(_chunk_index 0)
    foreach(_name IN LISTS _recomp_program_names)
        string(REGEX REPLACE "^recomp_0*([0-9]+)\\.c$" "\\1" _number "${_name}")
        if(NOT _number EQUAL _chunk_index)
            message(FATAL_ERROR "Authenticated program chunk sequence has a gap: ${_name}")
        endif()
        math(EXPR _chunk_index "${_chunk_index} + 1")
    endforeach()
    # The manifest authenticates both membership and contents at any chunk count.
    # Never include the lifter's empty unresolved-stub file; use fail-loud stubs below.
    list(APPEND _recomp_program_names recomp_dispatch.c recomp_funcs.h)
    set(_recomp_program_sources)
    set(_recomp_program_manifest "")
    foreach(_name IN LISTS _recomp_program_names)
        set(_path "${_recomp_program_dir}/${_name}")
        if(NOT EXISTS "${_path}")
            message(FATAL_ERROR "Authenticated program member is missing: ${_name}")
        endif()
        file(SIZE "${_path}" _size)
        file(SHA256 "${_path}" _sha256)
        string(APPEND _recomp_program_manifest
            "${_name}\t${_size}\t${_sha256}\n")
        if(_name MATCHES "\\.c$")
            list(APPEND _recomp_program_sources "${_path}")
        endif()
    endforeach()
    string(SHA256 _recomp_program_manifest_sha256
        "${_recomp_program_manifest}")
    string(TOLOWER "${RECOMP_PROGRAM_MANIFEST_SHA256}"
        _expected_program_manifest_sha256)
    if(NOT _recomp_program_manifest_sha256 STREQUAL
       _expected_program_manifest_sha256)
        message(FATAL_ERROR
            "RECOMP_PROGRAM_DIR does not match its authenticated manifest")
    endif()

    # The lifter leaves the local EBP of every "push ebp; mov ebp, esp"
    # prologue undefined. The runtime holds the incoming guest EBP in
    # g_seh_ebp, which the generated fpo_leaf bodies already read.
    set(_ebp_before "\n    uint32_t ebp;\n")
    set(_ebp_after "\n    uint32_t ebp = g_seh_ebp;\n")
    set(_ebp_growth 12)
    if(NOT RECOMP_PROGRAM_EBP_EXPECTED MATCHES "^[0-9]+$")
        message(FATAL_ERROR
            "RECOMP_PROGRAM_EBP_EXPECTED must be a non-negative integer")
    endif()
    set(_ebp_expected "${RECOMP_PROGRAM_EBP_EXPECTED}")
    set(_ebp_applied 0)
    set(_recomp_derived_sources)
    foreach(_source IN LISTS _recomp_program_sources)
        file(READ "${_source}" _source_text)
        string(LENGTH "${_source_text}" _length_before)
        string(REPLACE "${_ebp_before}" "${_ebp_after}"
            _derived_text "${_source_text}")
        string(LENGTH "${_derived_text}" _length_after)
        math(EXPR _applied
            "(${_length_after} - ${_length_before}) / ${_ebp_growth}")
        math(EXPR _ebp_applied "${_ebp_applied} + ${_applied}")
        get_filename_component(_derived_name "${_source}" NAME_WE)
        set(_derived_source
            "${CMAKE_CURRENT_BINARY_DIR}/${_derived_name}_ebp.c")
        file(WRITE "${_derived_source}" "${_derived_text}")
        if(MSVC AND _derived_name STREQUAL "recomp_0016")
            # Retain the verified workaround for an MSVC Release optimizer hang.
            set_property(SOURCE "${_derived_source}" APPEND PROPERTY
                COMPILE_OPTIONS "$<$<CONFIG:Release>:/Od>")
        endif()
        list(APPEND _recomp_derived_sources "${_derived_source}")
    endforeach()
    if(NOT _ebp_applied EQUAL _ebp_expected)
        message(FATAL_ERROR
            "Authenticated EBP prologue count is ${_ebp_applied}, "
            "expected ${_ebp_expected}")
    endif()
    set(_recomp_program_sources ${_recomp_derived_sources})
    message(STATUS
        "Applied ${_ebp_applied} authenticated EBP prologue build overrides")

    set(_recomp_program_definitions)
    foreach(_source IN LISTS _recomp_program_sources)
        file(READ "${_source}" _source_text)
        string(REGEX MATCHALL
            "void[ \t\r\n]+sub_[0-9A-Fa-f]+[ \t\r\n]*\\([ \t\r\n]*void[ \t\r\n]*\\)"
            _matches "${_source_text}")
        foreach(_match IN LISTS _matches)
            string(REGEX MATCH "sub_[0-9A-Fa-f]+" _name "${_match}")
            list(APPEND _recomp_program_definitions "${_name}")
        endforeach()
    endforeach()
    file(READ "${CMAKE_CURRENT_SOURCE_DIR}/program_adapters.c"
        _adapter_text)
    string(REGEX MATCHALL
        "void[ \t\r\n]+sub_[0-9A-Fa-f]+[ \t\r\n]*\\([ \t\r\n]*void[ \t\r\n]*\\)"
        _adapter_matches "${_adapter_text}")
    foreach(_match IN LISTS _adapter_matches)
        string(REGEX MATCH "sub_[0-9A-Fa-f]+" _name "${_match}")
        list(APPEND _recomp_program_definitions "${_name}")
    endforeach()
    list(REMOVE_DUPLICATES _recomp_program_definitions)

    set(_recomp_program_references)
    foreach(_source IN LISTS _recomp_program_sources)
        file(READ "${_source}" _source_text)
        string(REGEX MATCHALL "sub_[0-9A-Fa-f]+[ \t\r\n]*\\("
            _references "${_source_text}")
        foreach(_reference IN LISTS _references)
            string(REGEX MATCH "sub_[0-9A-Fa-f]+" _name "${_reference}")
            list(APPEND _recomp_program_references "${_name}")
        endforeach()
    endforeach()
    list(REMOVE_DUPLICATES _recomp_program_references)
    set(_missing_source
        "${CMAKE_CURRENT_BINARY_DIR}/recomp_program_missing.c")
    file(WRITE "${_missing_source}"
        "#include <stdint.h>\nvoid recomp_program_missing(uint32_t);\n")
    set(_missing_count 0)
    foreach(_name IN LISTS _recomp_program_references)
        list(FIND _recomp_program_definitions "${_name}" _defined_index)
        if(_defined_index EQUAL -1)
            string(SUBSTRING "${_name}" 4 8 _address)
            file(APPEND "${_missing_source}"
                "void ${_name}(void) { recomp_program_missing(0x${_address}u); }\n")
            math(EXPR _missing_count "${_missing_count} + 1")
        endif()
    endforeach()
    message(STATUS
        "Generated ${_missing_count} fail-loud stubs for absent snapshot bodies")

    # The netplay host forwards its UDP port through the router with UPnP.
    set(UPNPC_BUILD_SHARED OFF CACHE INTERNAL "")
    set(UPNPC_BUILD_TESTS OFF CACHE INTERNAL "")
    set(UPNPC_BUILD_SAMPLE OFF CACHE INTERNAL "")
    set(UPNPC_NO_INSTALL ON CACHE INTERNAL "")
    include(FetchContent)
    FetchContent_Declare(miniupnpc
        URL https://github.com/miniupnp/miniupnp/archive/refs/tags/miniupnpc_2_3_3.tar.gz
        URL_HASH SHA256=8cf2c833b3e76fc4893ff29c2a376e3394962449e5970e373c0a91421724d222
        SOURCE_SUBDIR miniupnpc)
    FetchContent_MakeAvailable(miniupnpc)
    # Two runners pair only when they simulate alike: the same source and generated program.
    set(RECOMP_NETPLAY_VERSION "" CACHE STRING "Release or commit netplay pairs on; empty reads package.json or Git")
    set(_netplay_version "${RECOMP_NETPLAY_VERSION}")
    if(NOT _netplay_version AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../package.json")
        # A release ZIP has no Git metadata; every platform's ZIP names the commit it was packed from.
        file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../package.json" _netplay_package)
        string(JSON _netplay_version ERROR_VARIABLE _netplay_package_error GET "${_netplay_package}" source_base)
    endif()
    if(NOT _netplay_version)
        execute_process(COMMAND git rev-parse HEAD WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            OUTPUT_VARIABLE _netplay_version OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        # Configure again when HEAD moves: a checkout rewrites HEAD, a commit its branch's ref and HEAD's log.
        execute_process(COMMAND git symbolic-ref -q HEAD WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            OUTPUT_VARIABLE _git_branch OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(NOT _git_branch)
            set(_git_branch HEAD)
        endif()
        execute_process(COMMAND git rev-parse --git-path HEAD --git-path logs/HEAD --git-path "${_git_branch}" --git-path packed-refs
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            OUTPUT_VARIABLE _git_head_files OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        string(REPLACE "\n" ";" _git_head_files "${_git_head_files}")
        foreach(_git_head_file IN LISTS _git_head_files)
            get_filename_component(_git_head_file "${_git_head_file}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
            if(EXISTS "${_git_head_file}")
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_git_head_file}")
            endif()
        endforeach()
    endif()
    if(NOT _netplay_version)
        message(FATAL_ERROR "Netplay needs a release package.json, a Git checkout or RECOMP_NETPLAY_VERSION")
    endif()
    string(SHA256 _netplay_build "${_netplay_version}\n${_recomp_program_manifest_sha256}\n")
    message(STATUS "Netplay build ${_netplay_build} (${_netplay_version})")

    # The generated program and runner compile once; each runner below links
    # them with one presenter.
    add_library(recomp_program OBJECT
        runtime.c
        stop_report.c
        runner.cpp
        controller_settings.cpp
        program_adapters.c
        xapi_time_adapter.cpp
        game_scheduler.c
        game_display.c
    game_rollback.c
        game_frame_replay.c
        game_scene.c
        game_world.c
        game_world_timers.c
        game_world_motion.c
        game_world_wave.c
        game_actor.c
        game_secondary.c
        game_actor_transition.c
        game_camera.c
        game_camera_smoothing.c
        game_camera_timers.c
        game_camera_script.c
        game_environment.c
        game_input.c
        program_manual.c
        animation_track.c
        animation_track_adapter.c
        animation_probe.c
        animation_palette.c
        animation_skeleton.c
        animation_pose.c
        animation_seam.c
        animation_visual.c
        animation_camera.c
        animation_split_adapter.c
        d3d_split_pose.c
        save_adapter.c
        body_joints.c
        body_joints_adapter.c
        body_morph.c
        body_morph_adapter.c
        cpu_exhibition.c
        title_idle.c
        free_camera.c
        free_camera_adapter.c
        scene_freeze.c
        scene_freeze_adapter.c
        actor_pose.c
        actor_pose_adapter.c
        viewer_menu_adapter.c
        viewer_scene.c
        suit_switch.c
        suit_switch_adapter.c
        overlay_text.c
        input_text.c
        unlock_swimsuits.c
        ui_log.c
        d3d_creation_model.c
        d3d_creation_adapter.c
        d3d_draw_model.c
        d3d_draw_adapter.c
        d3d_frame_model.c
        d3d_frame_adapter.c
        d3d_vblank.cpp
        $<$<PLATFORM_ID:Windows>:audio_output_xaudio2.cpp>
        $<$<NOT:$<PLATFORM_ID:Windows>>:audio_output_sdl.cpp>
        d3d_presenter_capture.cpp
        d3d_pose_replay.c
        d3d_vertex_program.cpp
        d3d_smooth_normals.cpp
        d3d_render_state_model.c
        d3d_render_state_adapter.c
        d3d_texture_model.c
        d3d_texture_adapter.c
        d3d_tile_model.c
        d3d_tile_adapter.c
        d3d_vertex_shader_model.c
        d3d_vertex_shader_adapter.c
        xbox_adpcm.c
        dsound_service_model.c
        dsound_service_adapter.c
        custom_music.cpp
        soundtrack_adapter.c
        movie_color_model.c
        cri_service_model.c
        cri_service_adapter.c
        crt_format_model.c
        crt_format_adapter.c
        crt_string_adapter.c
        fiber_model.c
        fiber_adapter.c
        native_fiber.c
        directory_model.c
        input_model.c
        input_adapter.c
        input_host_win32.c
        input_pulse_source.c
        settings_file.cpp
        keyboard_settings.cpp
        symbolic_link_model.c
        kernel_ordinals.c
        kernel_dispatch.c
        kernel_config.c
        kernel_debug.c
        device_model.c
        ohci_model.c
        apu_model.c
        kernel_device.c
        kernel_interrupt.c
        kernel_file.c
        save_transaction.cpp
        kernel_memory.c
        kernel_rtl.c
        kernel_crypto.c
        kernel_thread.c
        kernel_video.c
        host_diagnostics.cpp
        synctest.c
        synctest_modules.c
        guest_snapshot.c
        rollback.c
        replay.c
        netplay.c
        netplay_room.c
        netplay_names.c
        netplay_upnp.c
        netplay_game.c
        netplay_game_pad.c
        netplay_profile.cpp
        netplay_settings.cpp
        netplay_menu.cpp
        netplay_menu_room.cpp
        netplay_menu_find.cpp
        netplay_session.cpp
        netplay_launch.cpp
        "${_missing_source}"
        ${_recomp_program_sources}
        ../xbe/sha.cpp
        ../xbe/xbe_parser.cpp)
    target_compile_definitions(recomp_program PUBLIC
        RECOMP_FULL_PROGRAM
        RECOMP_D3D_FRAME_ENABLED)
    # Only runner.cpp reads it, so a new commit does not recompile the generated program.
    set_property(SOURCE runner.cpp APPEND PROPERTY COMPILE_DEFINITIONS RECOMP_NETPLAY_BUILD="${_netplay_build}")
    target_include_directories(recomp_program PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${_recomp_program_dir}"
        "${CMAKE_CURRENT_SOURCE_DIR}/../xbe")
    if(WIN32)
        target_link_libraries(recomp_program PUBLIC
            bcrypt dbghelp d3d11 d3dcompiler dwmapi dxgi user32 windowscodecs ole32 winmm ws2_32
            $<IF:$<BOOL:${MINGW}>,xaudio2_9,xaudio2> ${RECOMP_MEDIA_FOUNDATION})
        target_link_options(recomp_program PUBLIC ${RECOMP_MEDIA_FOUNDATION_DELAYLOAD})
    else()
        target_sources(recomp_program PRIVATE win32_compat.c)
        if(RECOMP_FIBER_ASM)
            enable_language(ASM)
            target_sources(recomp_program PRIVATE ${RECOMP_FIBER_ASM})
        endif()
    endif()
    if(TARGET SDL3::SDL3)
        target_link_libraries(recomp_program PUBLIC SDL3::SDL3)
    endif()
    target_link_libraries(recomp_program PUBLIC libminiupnpc-static recomp_portable_math recomp_imgui)
    if(NOT MSVC)
        target_link_libraries(recomp_program PUBLIC m)
    endif()

    # Windows plays with D3D11 unless the launcher picks the Vulkan runner,
    # which draws through SDL GPU as the macOS and Linux builds do.
    if(WIN32)
        add_executable(recomp_program_runner
            d3d_presenter_d3d11.cpp d3d_draw_shader.cpp d3d_fsr.cpp d3d_motion.cpp d3d_dlss.cpp
            texture_replacement.cpp d3d_presenter_thread.cpp)
        add_executable(recomp_program_runner_vulkan d3d_presenter_sdl_gpu.cpp)
        recomp_use_overlay(recomp_program_runner_vulkan SDL_GPU)
        recomp_use_shaderc(recomp_program_runner_vulkan)
        set(_recomp_program_runners recomp_program_runner recomp_program_runner_vulkan)
    else()
        add_executable(recomp_program_runner d3d_presenter_sdl_gpu.cpp)
        set(_recomp_program_runners recomp_program_runner)
    endif()
    recomp_use_overlay(recomp_program_runner)
    foreach(_runner IN LISTS _recomp_program_runners)
        target_link_libraries(${_runner} PRIVATE recomp_program)
        recomp_use_sdl3(${_runner})
        if(RECOMP_APP_ICON)
            target_sources(${_runner} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/app_icon.rc")
        endif()
    endforeach()
endif()

option(RECOMP_BUILD_DXR_SMOKE_TEST "Build the hardware DXR 1.1 smoke test" OFF)
if(RECOMP_BUILD_DXR_SMOKE_TEST)
    if(NOT WIN32)
        message(FATAL_ERROR "The DXR smoke test requires Windows")
    endif()
    if(NOT RECOMP_DXC_EXECUTABLE)
        find_program(RECOMP_DXC_EXECUTABLE NAMES dxc REQUIRED)
    endif()
    set(_dxr_shader "${CMAKE_CURRENT_BINARY_DIR}/dxr_smoke_shader.h")
    set(_dxr_image_shader "${CMAKE_CURRENT_BINARY_DIR}/dxr_image_shader.h")
    add_custom_command(OUTPUT "${_dxr_shader}" "${_dxr_image_shader}"
        COMMAND "${RECOMP_DXC_EXECUTABLE}" -T cs_6_5 -E main -WX -O3
            -Fh "${_dxr_shader}" -Vn kDxrSmokeShader
            -Fo "${CMAKE_CURRENT_BINARY_DIR}/dxr_smoke_shader.dxil"
            "${CMAKE_CURRENT_SOURCE_DIR}/d3d12_dxr_smoke_test.hlsl"
        COMMAND "${RECOMP_DXC_EXECUTABLE}" -T cs_6_5 -E imageMain -WX -O3
            -Fh "${_dxr_image_shader}" -Vn kDxrImageShader
            -Fo "${CMAKE_CURRENT_BINARY_DIR}/dxr_image_shader.dxil"
            "${CMAKE_CURRENT_SOURCE_DIR}/d3d12_dxr_smoke_test.hlsl"
        DEPENDS d3d12_dxr_smoke_test.hlsl "${RECOMP_DXC_EXECUTABLE}"
        VERBATIM)
    add_executable(recomp_dxr_smoke_test d3d12_dxr_smoke_test.cpp
        "${_dxr_shader}" "${_dxr_image_shader}")
    target_include_directories(recomp_dxr_smoke_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(recomp_dxr_smoke_test PRIVATE d3d11 d3d12 d3dcompiler dxgi)
endif()

if(WIN32)
    add_executable(recomp_texture_replacement_test
        texture_replacement_test.cpp d3d_presenter_capture.cpp
        d3d_texture_model.c ../xbe/sha.cpp)
    target_link_libraries(recomp_texture_replacement_test PRIVATE
        d3d11 d3dcompiler windowscodecs ole32 bcrypt)
    add_test(NAME recomp-runtime-texture-replacement COMMAND recomp_texture_replacement_test)
    add_executable(recomp_d3d_presenter_d3d11_test
        d3d_presenter_d3d11_test.cpp
        d3d_draw_shader.cpp
        d3d_fsr.cpp
        d3d_motion.cpp
        d3d_dlss.cpp
        texture_replacement.cpp
        ../xbe/sha.cpp
        d3d_vblank.cpp
        d3d_vertex_program.cpp
        d3d_smooth_normals.cpp
        d3d_draw_model.c
        d3d_render_state_model.c
        d3d_texture_model.c)
    target_link_libraries(recomp_d3d_presenter_d3d11_test PRIVATE
        d3d11 d3dcompiler dxgi user32 windowscodecs ole32 bcrypt)
    recomp_use_overlay(recomp_d3d_presenter_d3d11_test)
    target_sources(recomp_d3d_presenter_d3d11_test PRIVATE overlay_text.c input_text.c)
    add_executable(recomp_d3d_presenter_thread_test
        d3d_presenter_thread_test.cpp
        ../xbe/sha.cpp
        d3d_presenter_thread.cpp
        d3d_pose_replay.c
        d3d_split_pose.c
        animation_visual.c
        animation_camera.c
        animation_pose.c
        animation_skeleton.c
        animation_palette.c
        animation_seam.c
        d3d_presenter_capture.cpp
        d3d_presenter_d3d11.cpp
        d3d_draw_shader.cpp
        d3d_fsr.cpp
        d3d_motion.cpp
        d3d_dlss.cpp
        texture_replacement.cpp
        d3d_vblank.cpp
        d3d_vertex_program.cpp
        d3d_smooth_normals.cpp
        d3d_draw_model.c
        d3d_render_state_model.c
        d3d_texture_model.c)
    target_link_libraries(recomp_d3d_presenter_thread_test PRIVATE
        d3d11 d3dcompiler dwmapi dxgi user32 windowscodecs ole32 bcrypt)
    recomp_use_overlay(recomp_d3d_presenter_thread_test)
    target_sources(recomp_d3d_presenter_thread_test PRIVATE overlay_text.c input_text.c)
    add_executable(recomp_d3d_presenter_replay_test
        d3d_presenter_replay_test.cpp d3d_presenter_capture.cpp d3d_pose_replay.c
        d3d_split_pose.c animation_visual.c animation_camera.c animation_pose.c
        animation_skeleton.c animation_palette.c animation_seam.c d3d_draw_model.c)
    target_link_libraries(recomp_d3d_presenter_replay_test PRIVATE dwmapi user32)
    add_executable(recomp_animation_adapter_test animation_adapter_test.c
        animation_track.c d3d_split_pose.c animation_visual.c animation_camera.c
        animation_pose.c animation_skeleton.c animation_palette.c animation_seam.c
        d3d_pose_replay.c d3d_draw_model.c)
    if(NOT MSVC)
        target_link_libraries(recomp_animation_adapter_test PRIVATE m)
        target_link_libraries(recomp_d3d_presenter_replay_test PRIVATE m)
    endif()
    add_executable(recomp_audio_output_xaudio2_test audio_output_xaudio2_test.cpp)
    add_executable(recomp_input_host_test input_host_win32.c input_host_win32_test.c)
    target_compile_definitions(recomp_input_host_test PRIVATE RECOMP_INPUT_TEST_FOCUSED)
    target_link_libraries(recomp_input_host_test PRIVATE user32)
    recomp_use_sdl3(recomp_input_host_test)
    add_executable(recomp_keyboard_settings_test
        keyboard_settings.cpp settings_file.cpp input_host_win32.c keyboard_settings_test.cpp)
    target_compile_definitions(recomp_keyboard_settings_test PRIVATE RECOMP_INPUT_TEST_FOCUSED)
    target_link_libraries(recomp_keyboard_settings_test PRIVATE user32)
    recomp_use_sdl3(recomp_keyboard_settings_test)
else()
    add_executable(recomp_audio_output_sdl_test audio_output_sdl.cpp audio_output_sdl_test.cpp)
    recomp_use_sdl3(recomp_audio_output_sdl_test)
    add_executable(recomp_input_host_test input_host_win32.c input_host_win32_test.c)
    target_compile_definitions(recomp_input_host_test PRIVATE RECOMP_INPUT_TEST_FOCUSED)
    recomp_use_sdl3(recomp_input_host_test)
    add_executable(recomp_keyboard_settings_test
        keyboard_settings.cpp settings_file.cpp input_host_win32.c keyboard_settings_test.cpp)
    target_compile_definitions(recomp_keyboard_settings_test PRIVATE RECOMP_INPUT_TEST_FOCUSED)
    recomp_use_sdl3(recomp_keyboard_settings_test)
    add_executable(recomp_win32_compat_test win32_compat.c win32_compat_test.c)
    add_test(NAME recomp-runtime-win32-compat COMMAND recomp_win32_compat_test)
endif()
add_executable(recomp_d3d_presenter_sdl_gpu_test
    d3d_presenter_sdl_gpu.cpp
    d3d_presenter_sdl_gpu_test.cpp
    d3d_vertex_program.cpp
    d3d_draw_model.c
    d3d_texture_model.c)
recomp_use_sdl3(recomp_d3d_presenter_sdl_gpu_test)
recomp_use_overlay(recomp_d3d_presenter_sdl_gpu_test SDL_GPU)
target_sources(recomp_d3d_presenter_sdl_gpu_test PRIVATE overlay_text.c input_text.c)
if(WIN32)
    recomp_use_shaderc(recomp_d3d_presenter_sdl_gpu_test)
endif()

add_executable(recomp_sha_test sha_test.cpp ../xbe/sha.cpp)
target_include_directories(recomp_sha_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../xbe")
if(WIN32)
    target_link_libraries(recomp_sha_test PRIVATE bcrypt)
endif()
add_test(NAME recomp-runtime-sha COMMAND recomp_sha_test)

# Rollback netplay, ported from doa2u-re (docs/rollback-netcode.md).
add_executable(recomp_guest_snapshot_test guest_snapshot.c guest_snapshot_test.c)
add_test(NAME recomp-runtime-guest-snapshot COMMAND recomp_guest_snapshot_test)
add_executable(recomp_synctest_test synctest.c guest_snapshot.c synctest_test.c)
add_test(NAME recomp-runtime-synctest COMMAND recomp_synctest_test)
add_executable(recomp_rollback_test rollback.c rollback_test.c)
add_test(NAME recomp-runtime-rollback COMMAND recomp_rollback_test)
add_executable(recomp_replay_test replay.c replay_test.c)
add_test(NAME recomp-runtime-replay COMMAND recomp_replay_test)
add_executable(recomp_netplay_test netplay.c netplay_room.c netplay_names.c rollback.c netplay_game_pad.c netplay_test.c)
add_executable(recomp_netplay_lobby_test netplay.c netplay_room.c netplay_names.c rollback.c netplay_lobby_test.cpp)
if(WIN32)
    target_link_libraries(recomp_netplay_test PRIVATE ws2_32)
    target_link_libraries(recomp_netplay_lobby_test PRIVATE ws2_32)
endif()
add_test(NAME recomp-runtime-netplay COMMAND recomp_netplay_test)
add_test(NAME recomp-runtime-netplay-lobby COMMAND recomp_netplay_lobby_test)
add_executable(recomp_netplay_settings_test netplay_settings.cpp netplay_settings_test.cpp)
add_test(NAME recomp-runtime-netplay-settings COMMAND recomp_netplay_settings_test)
add_executable(recomp_netplay_profile_test netplay_profile.cpp netplay_profile_test.cpp ../xbe/sha.cpp)
target_include_directories(recomp_netplay_profile_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../xbe")
if(WIN32)
    target_link_libraries(recomp_netplay_profile_test PRIVATE bcrypt)
endif()
add_test(NAME recomp-runtime-netplay-profile COMMAND recomp_netplay_profile_test)
# One x87 transcendental implementation for every host (portable_math.h).
add_library(recomp_portable_math STATIC
    musl_math/sin.c musl_math/cos.c musl_math/tan.c musl_math/__sin.c musl_math/__cos.c musl_math/__tan.c
    musl_math/__rem_pio2.c musl_math/__rem_pio2_large.c musl_math/atan.c musl_math/atan2.c
    musl_math/log2.c musl_math/expm1.c)
target_include_directories(recomp_portable_math PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
# Same bits on every host: no fused multiply-add (arm64 has it by default) and no fast-math.
if(MSVC)
    target_compile_options(recomp_portable_math PRIVATE /fp:precise)
else()
    target_compile_options(recomp_portable_math PRIVATE -ffp-contract=off -fno-fast-math)
endif()
if(NOT WIN32)
    target_link_libraries(recomp_portable_math PUBLIC m)
endif()
add_executable(recomp_portable_math_test portable_math_test.c)
target_link_libraries(recomp_portable_math_test PRIVATE recomp_portable_math)
add_test(NAME recomp-runtime-portable-math COMMAND recomp_portable_math_test)

add_executable(recomp_d3d_smooth_normals_test
    d3d_smooth_normals.cpp d3d_smooth_normals_test.cpp)

add_executable(recomp_d3d_presenter_capture_test
    d3d_presenter_capture.cpp d3d_presenter_capture_test.cpp)

add_executable(recomp_save_transaction_test
    save_transaction.cpp save_transaction_test.cpp)

add_executable(recomp_xbox_adpcm_test xbox_adpcm.c xbox_adpcm_test.c)

add_executable(recomp_movie_color_test movie_color_model.c movie_color_model_test.c)

add_executable(recomp_animation_track_test animation_track.c animation_track_test.c)
if(NOT MSVC)
    target_link_libraries(recomp_animation_track_test PRIVATE m)
endif()

add_executable(recomp_body_joints_test body_joints.c body_joints_test.c)
if(NOT MSVC)
    target_link_libraries(recomp_body_joints_test PRIVATE m)
endif()
add_executable(recomp_body_morph_test body_morph.c body_morph_test.c)

add_executable(recomp_animation_palette_test animation_palette.c animation_palette_test.c)
add_executable(recomp_cpu_exhibition_test cpu_exhibition_test.c)
add_executable(recomp_title_idle_test title_idle_test.c)
add_executable(recomp_free_camera_test free_camera.c free_camera_test.c)
add_executable(recomp_scene_freeze_test scene_freeze.c scene_freeze_test.c)
add_executable(recomp_actor_pose_test actor_pose.c actor_pose_test.c)
add_executable(recomp_overlay_text_test overlay_text.c overlay_text_test.c)
add_executable(recomp_screenshot_test screenshot.c screenshot_test.c)
if(WIN32)
    target_link_libraries(recomp_screenshot_test PRIVATE shell32 ole32 uuid)
endif()
add_executable(recomp_viewer_scene_test viewer_scene.c viewer_scene_test.c)
add_executable(recomp_suit_switch_test suit_switch.c suit_switch_test.c)
add_executable(recomp_unlock_swimsuits_test unlock_swimsuits_test.c)
add_executable(recomp_ui_log_test ui_log_test.c)
add_executable(recomp_animation_skeleton_test animation_skeleton_test.c)
add_executable(recomp_animation_pose_test animation_pose.c animation_skeleton.c animation_pose_test.c)
add_executable(recomp_d3d_pose_replay_test d3d_pose_replay.c d3d_pose_replay_test.c d3d_draw_model.c)
if(NOT MSVC)
    target_link_libraries(recomp_animation_skeleton_test PRIVATE m)
    target_link_libraries(recomp_free_camera_test PRIVATE m)
    target_link_libraries(recomp_animation_pose_test PRIVATE m)
    target_link_libraries(recomp_d3d_pose_replay_test PRIVATE m)
endif()
if(_rtgi_enabled)
    foreach(_target IN ITEMS recomp_program_runner recomp_d3d_presenter_thread_test
            recomp_d3d_presenter_d3d11_test)
        if(TARGET ${_target})
            target_sources(${_target} PRIVATE d3d_rtgi.cpp)
            add_dependencies(${_target} recomp_rtgi_shaders)
            target_include_directories(${_target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
            target_link_libraries(${_target} PRIVATE d3d12)
        endif()
    endforeach()
    add_executable(recomp_rtgi_test d3d_rtgi_test.cpp d3d_rtgi.cpp d3d_draw_model.c)
    add_dependencies(recomp_rtgi_test recomp_rtgi_shaders)
    target_include_directories(recomp_rtgi_test PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    target_link_libraries(recomp_rtgi_test PRIVATE d3d11 d3d12 d3dcompiler dxgi)
endif()

include(CTest)
add_test(NAME recomp-runtime-animation-track COMMAND recomp_animation_track_test)
add_test(NAME recomp-runtime-animation-palette COMMAND recomp_animation_palette_test)
add_test(NAME recomp-runtime-body-joints COMMAND recomp_body_joints_test)
add_test(NAME recomp-runtime-body-morph COMMAND recomp_body_morph_test)
add_test(NAME recomp-runtime-cpu-exhibition COMMAND recomp_cpu_exhibition_test)
add_test(NAME recomp-runtime-title-idle COMMAND recomp_title_idle_test)
add_test(NAME recomp-runtime-free-camera COMMAND recomp_free_camera_test)
add_test(NAME recomp-runtime-scene-freeze COMMAND recomp_scene_freeze_test)
add_test(NAME recomp-runtime-actor-pose COMMAND recomp_actor_pose_test)
add_test(NAME recomp-runtime-overlay-text COMMAND recomp_overlay_text_test)
add_test(NAME recomp-runtime-screenshot COMMAND recomp_screenshot_test)
add_test(NAME recomp-runtime-viewer-scene COMMAND recomp_viewer_scene_test)
add_test(NAME recomp-runtime-suit-switch COMMAND recomp_suit_switch_test)
add_test(NAME recomp-runtime-title-idle-unexpected-table COMMAND recomp_title_idle_test --unexpected-table)
add_test(NAME recomp-runtime-title-idle-cpu-exhibition COMMAND recomp_title_idle_test --cpu-exhibition)
add_test(NAME recomp-runtime-unlock-swimsuits COMMAND recomp_unlock_swimsuits_test)
add_test(NAME recomp-runtime-ui-log COMMAND recomp_ui_log_test)
add_test(NAME recomp-runtime-title-idle-cut-hold COMMAND recomp_title_idle_test --cut-hold)
add_test(NAME recomp-runtime-animation-skeleton COMMAND recomp_animation_skeleton_test)
add_test(NAME recomp-runtime-animation-pose COMMAND recomp_animation_pose_test)
add_test(NAME recomp-runtime-pose-replay COMMAND recomp_d3d_pose_replay_test)
add_test(NAME recomp-runtime-smooth-normals COMMAND recomp_d3d_smooth_normals_test)
add_test(NAME recomp-runtime-custom-music COMMAND recomp_runtime_test --custom-music)
set_tests_properties(recomp-runtime-custom-music PROPERTIES SKIP_RETURN_CODE 77)
if(TARGET recomp_rtgi_test)
    add_test(NAME recomp-runtime-rtgi COMMAND recomp_rtgi_test)
    set_tests_properties(recomp-runtime-rtgi PROPERTIES
        LABELS "gpu;dxr" TIMEOUT 60 SKIP_RETURN_CODE 77)
endif()
if(TARGET recomp_dxr_smoke_test)
    add_test(NAME recomp-runtime-dxr-smoke COMMAND recomp_dxr_smoke_test)
    add_test(NAME recomp-runtime-dx11-fallback COMMAND recomp_dxr_smoke_test --dx11-only)
    add_test(NAME recomp-runtime-dx11-warp-fallback COMMAND recomp_dxr_smoke_test --dx11-warp)
    set_tests_properties(recomp-runtime-dxr-smoke PROPERTIES
        SKIP_RETURN_CODE 77 TIMEOUT 30 LABELS "gpu;dxr")
    set_tests_properties(recomp-runtime-dx11-fallback recomp-runtime-dx11-warp-fallback
        PROPERTIES TIMEOUT 30 LABELS "gpu;dx11")
endif()
add_test(NAME recomp-runtime-movie-color COMMAND recomp_movie_color_test)
add_test(NAME recomp-runtime-xbox-adpcm COMMAND recomp_xbox_adpcm_test)
if(TARGET recomp_audio_output_xaudio2_test)
    add_test(NAME recomp-runtime-audio-output COMMAND recomp_audio_output_xaudio2_test)
elseif(TARGET recomp_audio_output_sdl_test)
    add_test(NAME recomp-runtime-audio-output COMMAND recomp_audio_output_sdl_test)
endif()
if(TARGET recomp_input_host_test)
    add_test(NAME recomp-runtime-input-host-sdl COMMAND recomp_input_host_test)
endif()
if(TARGET recomp_keyboard_settings_test)
    add_test(NAME recomp-runtime-keyboard-settings COMMAND recomp_keyboard_settings_test)
endif()
if(TARGET recomp_d3d_presenter_thread_test)
    add_test(NAME recomp-runtime-d3d-presenter COMMAND recomp_d3d_presenter_thread_test)
    # The Vulkan runner's presenter; machines without a Vulkan driver skip it.
    add_test(NAME recomp-runtime-d3d-presenter-vulkan COMMAND recomp_d3d_presenter_sdl_gpu_test)
    set_tests_properties(recomp-runtime-d3d-presenter-vulkan PROPERTIES SKIP_RETURN_CODE 77)
elseif(TARGET recomp_d3d_presenter_sdl_gpu_test)
    add_test(NAME recomp-runtime-d3d-presenter COMMAND recomp_d3d_presenter_sdl_gpu_test)
endif()
add_test(NAME recomp-runtime-save-transaction COMMAND recomp_save_transaction_test)
add_test(NAME recomp-runtime-d3d-presenter-capture COMMAND recomp_d3d_presenter_capture_test)
add_test(NAME recomp-runtime-four-cases COMMAND recomp_runtime_test)
foreach(draw_case IN ITEMS draw up)
    add_test(NAME recomp-runtime-presenter-close-${draw_case}
        COMMAND recomp_runtime_test --presenter-close-${draw_case})
    set_tests_properties(recomp-runtime-presenter-close-${draw_case} PROPERTIES
        PASS_REGULAR_EXPRESSION "host-window-close.*kind=normal-exit.*exit_code=0")
endforeach()
add_test(NAME recomp-runtime-presenter-close-release
    COMMAND recomp_runtime_test --presenter-close-release)
set_tests_properties(recomp-runtime-presenter-close-release PROPERTIES
    PASS_REGULAR_EXPRESSION "host-window-close.*kind=normal-exit.*exit_code=0")
add_test(
    NAME recomp-runtime-fiber-stack-recycling
    COMMAND recomp_runtime_test --fiber-stack-recycling)
set(_invalid_access_check
    "${CMAKE_CURRENT_BINARY_DIR}/check-invalid-access-$<CONFIG>.cmake")
file(GENERATE OUTPUT "${_invalid_access_check}" CONTENT [=[
execute_process(
    COMMAND "$<TARGET_FILE:recomp_runtime_test>" --invalid-access
    RESULT_VARIABLE result
    ERROR_VARIABLE error)
string(STRIP "${error}" error)
if(NOT result EQUAL 2)
    message(FATAL_ERROR "invalid access exited ${result}, expected 2")
endif()
if(NOT error MATCHES
        "^recomp runtime: undeclared 4-byte guest memory access at 0xffffffff")
    message(FATAL_ERROR "unexpected invalid-access diagnostic: ${error}")
endif()
foreach(mode IN ITEMS --ram-overrun --ram-pending-ohci --kernel-span-overrun)
    execute_process(
        COMMAND "$<TARGET_FILE:recomp_runtime_test>" "${mode}"
        RESULT_VARIABLE result ERROR_VARIABLE error)
    if(mode STREQUAL "--ram-overrun")
        set(expected "^recomp runtime: undeclared 4-byte guest memory access at 0x83ffffff")
    elseif(mode STREQUAL "--kernel-span-overrun")
        set(expected "^recomp runtime: undeclared 16-byte guest memory access at 0x2a000ffc")
    else()
        set(expected "^recomp runtime: unsupported OHCI write 0xffffffff at 0xfed00004")
    endif()
    if(NOT result EQUAL 2 OR NOT error MATCHES "${expected}")
        message(FATAL_ERROR "${mode}: exit=${result}, diagnostic=${error}")
    endif()
endforeach()
]=])
add_test(NAME recomp-runtime-invalid-access
    COMMAND "${CMAKE_COMMAND}" -P "${_invalid_access_check}")
if(TARGET recomp_runtime_boundary_test)
    add_test(NAME recomp-runtime-caller-callee-integration
        COMMAND recomp_runtime_boundary_test)
endif()
if(TARGET recomp_d3d_presenter_d3d11_test)
    add_test(NAME recomp-runtime-d3d11-texture-cache
        COMMAND recomp_d3d_presenter_d3d11_test)
    add_test(NAME recomp-runtime-d3d-presenter-replay COMMAND recomp_d3d_presenter_replay_test)
    foreach(mode IN ITEMS normal strict verify off)
        add_test(NAME recomp-runtime-animation-adapter-${mode} COMMAND recomp_animation_adapter_test ${mode})
    endforeach()
    add_test(NAME recomp-runtime-d3d-presenter-thread
        COMMAND recomp_d3d_presenter_thread_test)
endif()

if(MSVC)
    add_executable(recomp_stop_report_test
        stop_report_test.cpp stop_report.c host_diagnostics.cpp)
    target_link_libraries(recomp_stop_report_test PRIVATE dbghelp)
    set(_stop_report_check
        "${CMAKE_CURRENT_BINARY_DIR}/check-stop-report-$<CONFIG>.cmake")
    file(GENERATE OUTPUT "${_stop_report_check}" CONTENT [=[
set(crash_kind_crash unhandled-exception)
set(crash_kind_overflow stack-overflow)
set(crash_kind_abort abort)
set(crash_kind_invalid-parameter invalid-crt-parameter)
foreach(mode IN ITEMS normal mismatch expected-error error boundary handled
        crash overflow abort invalid-parameter)
    set(log "${CMAKE_CURRENT_LIST_DIR}/stop-report-${mode}.log")
    file(REMOVE "${log}")
    execute_process(COMMAND "$<TARGET_FILE:recomp_stop_report_test>" "${mode}" "${log}"
        RESULT_VARIABLE result ERROR_VARIABLE error TIMEOUT 10)
    if(DEFINED crash_kind_${mode})
        if(result STREQUAL "0" OR NOT error MATCHES "event=host-crash kind=${crash_kind_${mode}}"
                OR error MATCHES "event=runtime-stop" OR EXISTS "${log}")
            message(FATAL_ERROR "${mode}: exit=${result}, diagnostic=${error}")
        endif()
        continue()
    endif()
    set(expected_code 0)
    set(fallback_code 0)
    set(kind "normal-exit")
    set(expectation "unchecked")
    if(mode STREQUAL "mismatch")
        set(expected_code 3)
        set(expectation "mismatch")
    elseif(mode STREQUAL "expected-error" OR mode STREQUAL "error")
        set(fallback_code 2)
        set(kind "runtime-error")
        if(mode STREQUAL "expected-error")
            set(expectation "match")
        else()
            set(expected_code 2)
        endif()
    elseif(mode STREQUAL "boundary")
        set(kind "diagnostic-boundary")
    endif()
    if(NOT result STREQUAL "${expected_code}" OR error MATCHES "event=host-crash")
        message(FATAL_ERROR "${mode}: exit=${result}, diagnostic=${error}")
    endif()
    file(READ "${log}" milestone)
    foreach(output IN ITEMS "${error}" "${milestone}")
        foreach(field IN ITEMS "event=runtime-stop" "kind=${kind}"
                "fallback_code=${fallback_code}" "exit_code=${expected_code}" "result=${expectation}")
            if(NOT output MATCHES "${field}")
                message(FATAL_ERROR "${mode}: missing ${field} in ${output}")
            endif()
        endforeach()
    endforeach()
    if(mode STREQUAL "handled" AND "$<CONFIG>" STREQUAL "Debug"
            AND NOT error MATCHES "event=exception-observed terminal=unknown")
        message(FATAL_ERROR "handled exception observation missing: ${error}")
    endif()
endforeach()
]=])
    add_test(NAME recomp-runtime-stop-report
        COMMAND "${CMAKE_COMMAND}" -P "${_stop_report_check}")
endif()

add_executable(recomp_controller_settings_test controller_settings.cpp controller_settings_test.cpp)
add_test(NAME recomp-runtime-controller-settings COMMAND recomp_controller_settings_test)

add_executable(recomp_animation_seam_test animation_seam.c animation_seam_test.c)
if(NOT MSVC)
    target_link_libraries(recomp_animation_seam_test PRIVATE m)
endif()
add_test(NAME recomp-runtime-animation-seam COMMAND recomp_animation_seam_test)

add_executable(recomp_d3d_split_pose_test d3d_split_pose_test.c d3d_split_pose.c
    d3d_pose_replay.c d3d_draw_model.c animation_visual.c animation_camera.c
    animation_pose.c animation_skeleton.c animation_palette.c animation_seam.c)
if(NOT MSVC)
    target_link_libraries(recomp_d3d_split_pose_test PRIVATE m)
endif()
add_test(NAME recomp-runtime-split-pose COMMAND recomp_d3d_split_pose_test)
