cmake_minimum_required(VERSION 3.21)
project(SharpX1Pocket LANGUAGES CXX)

add_library(x1core src/cassette.cpp src/disk_image.cpp src/floppy.cpp src/input_assist.cpp src/kanji_rom.cpp src/machine.cpp src/psg.cpp src/state.cpp src/video.cpp src/z80.cpp)
target_include_directories(x1core PUBLIC src)
target_compile_features(x1core PUBLIC cxx_std_20)
set_target_properties(x1core PROPERTIES CXX_EXTENSIONS OFF)

if(WIN32)
    enable_language(RC)
    add_executable(x1pocket src/windows.cpp src/windows_devices.cpp src/windows.rc)
    target_compile_definitions(x1pocket PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(x1pocket PRIVATE x1core user32 gdi32 xinput winmm)
elseif(ANDROID)
    add_library(x1pocket SHARED android/native.cpp)
    target_link_libraries(x1pocket PRIVATE x1core)
    target_link_options(x1pocket PRIVATE -Wl,-z,max-page-size=16384)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(x1core_smoke tests/core_smoke.cpp)
    target_link_libraries(x1core_smoke PRIVATE x1core)
    add_test(NAME core_smoke COMMAND x1core_smoke)
    add_executable(x1core_state_smoke tests/state_smoke.cpp)
    target_link_libraries(x1core_state_smoke PRIVATE x1core)
    add_test(NAME core_state_smoke COMMAND x1core_state_smoke)

    set(X1_TEST_ROM_ROOT "" CACHE PATH "Optional directory containing the X1 and X1 turbo ROM sets")
    if(WIN32 AND X1_TEST_ROM_ROOT)
        function(add_ipl_test name folder)
            add_test(NAME "${name}" COMMAND "${CMAKE_COMMAND}"
                "-DPROGRAM=$<TARGET_FILE:x1pocket>" "-DROM_DIR=${X1_TEST_ROM_ROOT}/${folder}"
                ${ARGN}
                -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/ipl_smoke.cmake")
        endfunction()
        add_ipl_test(ipl_e70011d3 "[BIOS] X1 [ROM]" -DMODEL=x1ck)
        add_ipl_test(ipl_7b28d9de "[BIOS] X1 [ROM] [Set 1]")
        set(hubasic_v10 "${X1_TEST_ROM_ROOT}/[OS] HuBASIC CZ-8FB01 V1.0 [FD d88]/[OS] HuBASIC CZ-8FB01 V1.0.d88")
        set(xevious "${X1_TEST_ROM_ROOT}/Xevious [FD d88]/Xevious.d88")
        set(turbo_rom_dir "[BIOS] X1turbo [ROM]")
        set(turbo_basic "${X1_TEST_ROM_ROOT}/[OS] HuBASIC CZ-8FB02 V1.0 (X1turbo) [FD]/[OS] HuBASIC CZ-8FB02 V1.0 (X1turbo)")
        if(EXISTS "${X1_TEST_ROM_ROOT}/${turbo_rom_dir}/IPLROM.x1t"
            AND EXISTS "${X1_TEST_ROM_ROOT}/${turbo_rom_dir}/FNT0808.x1")
            add_ipl_test(turbo30_ipl "${turbo_rom_dir}" -DMODEL=turbo30 -DIPL_NAME=IPLROM.x1t
                "-DIPL_IMAGE=${CMAKE_CURRENT_BINARY_DIR}/turbo30-ipl.bmp")
            if(EXISTS "${X1_TEST_ROM_ROOT}/${turbo_rom_dir}/FNT0816.x1")
                set(turbo_roms "${X1_TEST_ROM_ROOT}/${turbo_rom_dir}/IPLROM.x1t"
                    "${X1_TEST_ROM_ROOT}/${turbo_rom_dir}/FNT0808.x1"
                    "${X1_TEST_ROM_ROOT}/${turbo_rom_dir}/FNT0816.x1")
                if(EXISTS "${xevious}")
                    add_ipl_test(turbo30_xevious_title "${turbo_rom_dir}"
                        -DMODEL=turbo30 -DIPL_NAME=IPLROM.x1t -DFONT16_NAME=FNT0816.x1 "-DDISK=${xevious}"
                        "-DTITLE_IMAGE=${CMAKE_CURRENT_BINARY_DIR}/turbo30-xevious-title.bmp")
                    add_executable(x1core_turbo_xevious_input tests/turbo_xevious_input.cpp src/windows_devices.cpp)
                    target_compile_definitions(x1core_turbo_xevious_input PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
                    target_link_libraries(x1core_turbo_xevious_input PRIVATE x1core xinput winmm)
                    add_test(NAME turbo30_xevious_input_and_psg COMMAND x1core_turbo_xevious_input
                        ${turbo_roms} "${xevious}")
                endif()
                foreach(format IN ITEMS d88 2d)
                    if(EXISTS "${turbo_basic}.${format}")
                        add_ipl_test(turbo30_hubasic_v10_${format} "${turbo_rom_dir}"
                            -DMODEL=turbo30 -DIPL_NAME=IPLROM.x1t -DFONT16_NAME=FNT0816.x1
                            "-DDISK=${turbo_basic}.${format}"
                            "-DBASIC_IMAGE=${CMAKE_CURRENT_BINARY_DIR}/turbo30-hubasic-${format}.bmp")
                    endif()
                endforeach()
                if(EXISTS "${turbo_basic}.2d" OR (EXISTS "${turbo_basic}.d88" AND EXISTS "${hubasic_v10}"))
                    add_executable(x1core_turbo_basic tests/turbo_basic.cpp)
                    target_link_libraries(x1core_turbo_basic PRIVATE x1core)
                    if(EXISTS "${turbo_basic}.2d")
                        add_test(NAME turbo30_hubasic_v10_2d_enter COMMAND x1core_turbo_basic
                            ${turbo_roms} "${turbo_basic}.2d")
                        if(EXISTS "${hubasic_v10}")
                            add_test(NAME turbo30_hubasic_files_raw2d_and_d88 COMMAND x1core_turbo_basic
                                ${turbo_roms} "${turbo_basic}.2d" "${hubasic_v10}")
                        endif()
                    endif()
                    if(EXISTS "${turbo_basic}.d88" AND EXISTS "${hubasic_v10}")
                        add_test(NAME turbo30_hubasic_files_two_drives COMMAND x1core_turbo_basic
                            ${turbo_roms} "${turbo_basic}.d88" "${hubasic_v10}")
                    endif()
                endif()
            endif()
        endif()
        set(hubasic_v20 "${X1_TEST_ROM_ROOT}/[OS] HuBASIC CZ-8FB01 V2.0 [FD]/[OS] HuBASIC CZ-8FB01 V2.0.d88")
        set(hubasic_v10_2d "${X1_TEST_ROM_ROOT}/[OS] HuBASIC CZ-8FB01 V1.0 [FD 2d]/[OS] HuBASIC CZ-8FB01 V1.0.2d")
        set(hubasic_cb01_tap "${X1_TEST_ROM_ROOT}/[OS] HuBASIC CZ-8CB01 [CT]/[OS] HuBASIC CZ-8CB01.tap")
        add_ipl_test(hubasic_v10_7b28d9de "[BIOS] X1 [ROM] [Set 1]" "-DDISK=${hubasic_v10}" -DBASIC_VERSION=V1.0)
        add_ipl_test(hubasic_v10_e70011d3 "[BIOS] X1 [ROM]" "-DDISK=${hubasic_v10}" -DBASIC_VERSION=V1.0)
        add_ipl_test(hubasic_v20_7b28d9de "[BIOS] X1 [ROM] [Set 1]" "-DDISK=${hubasic_v20}" -DBASIC_VERSION=V2.0)
        add_ipl_test(hubasic_v20_e70011d3 "[BIOS] X1 [ROM]" "-DDISK=${hubasic_v20}" -DBASIC_VERSION=V2.0)
        add_ipl_test(hubasic_v10_2d_7b28d9de "[BIOS] X1 [ROM] [Set 1]" "-DDISK=${hubasic_v10_2d}" -DBASIC_VERSION=V1.0)
        add_ipl_test(hubasic_v10_2d_e70011d3 "[BIOS] X1 [ROM]" "-DDISK=${hubasic_v10_2d}" -DBASIC_VERSION=V1.0)
        add_ipl_test(hubasic_cb01_tap_7b28d9de "[BIOS] X1 [ROM] [Set 1]" "-DTAPE=${hubasic_cb01_tap}")
        add_ipl_test(hubasic_cb01_tap_e70011d3 "[BIOS] X1 [ROM]" "-DTAPE=${hubasic_cb01_tap}")
        set(xevious_tap "${X1_TEST_ROM_ROOT}/Xevious [CT]/Xevious.tap")
        if(EXISTS "${xevious_tap}")
            add_ipl_test(xevious_tape_title_e70011d3 "[BIOS] X1 [ROM]" "-DTAPE=${xevious_tap}"
                "-DTAPE_TITLE_IMAGE=${CMAKE_CURRENT_BINARY_DIR}/xevious-tape-title-e70011d3.bmp")
        endif()
        set(lizard_tap "${X1_TEST_ROM_ROOT}/Lizard [CT]/Lizard.tap")
        if(EXISTS "${lizard_tap}")
            add_ipl_test(lizard_tape_title_e70011d3 "[BIOS] X1 [ROM]" "-DLIZARD_TAPE=${lizard_tap}")
        endif()
        if(EXISTS "${xevious}")
            add_ipl_test(xevious_title_7b28d9de "[BIOS] X1 [ROM] [Set 1]" "-DDISK=${xevious}"
                "-DTITLE_IMAGE=${CMAKE_CURRENT_BINARY_DIR}/xevious-title-7b28d9de.bmp")
            add_ipl_test(xevious_title_e70011d3 "[BIOS] X1 [ROM]" "-DDISK=${xevious}"
                "-DTITLE_IMAGE=${CMAKE_CURRENT_BINARY_DIR}/xevious-title-e70011d3.bmp")
        endif()
    endif()
endif()

if(MSVC)
    target_compile_options(x1core PRIVATE /W4 /permissive-)
    if(TARGET x1pocket)
        target_compile_options(x1pocket PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/W4;/permissive->")
    endif()
else()
    target_compile_options(x1core PRIVATE -Wall -Wextra -Wpedantic)
endif()
