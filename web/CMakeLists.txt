set(demo_output "${CMAKE_CURRENT_BINARY_DIR}/site")
set(browser_output "${CMAKE_CURRENT_BINARY_DIR}/browser-site")
find_program(X1_WEB_SJASMPLUS NAMES sjasmplus REQUIRED)
find_program(X1_WEB_PYTHON NAMES python3 python REQUIRED)
set(firmware_header "${CMAKE_CURRENT_BINARY_DIR}/firmware.hpp")
set(ipl_image "${CMAKE_CURRENT_BINARY_DIR}/ipl.bin")
add_custom_command(OUTPUT "${firmware_header}"
    BYPRODUCTS "${ipl_image}"
    COMMAND "${X1_WEB_SJASMPLUS}" "--raw=${ipl_image}" "${CMAKE_CURRENT_SOURCE_DIR}/demo/firmware/ipl.asm"
    COMMAND "${X1_WEB_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/demo/firmware/make_header.py" "${ipl_image}" "${firmware_header}"
    DEPENDS demo/firmware/ipl.asm demo/firmware/cassette.asm demo/firmware/make_header.py
    VERBATIM)
target_compile_options(x1core PRIVATE -fexceptions)

function(add_x1e_web target frontend output)
    add_executable(${target} emulator.cpp "${firmware_header}")
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    set_target_properties(${target} PROPERTIES
        OUTPUT_NAME x1e
        SUFFIX .js
        RUNTIME_OUTPUT_DIRECTORY "${output}")
    target_link_libraries(${target} PRIVATE x1core)
    target_compile_options(${target} PRIVATE -fexceptions)
    target_link_options(${target} PRIVATE
        --no-entry
        -fexceptions
        -sMODULARIZE=1
        -sEXPORT_ES6=1
        -sALLOW_MEMORY_GROWTH=1
        "-sEXPORTED_FUNCTIONS=_malloc,_free"
        "-sEXPORTED_RUNTIME_METHODS=HEAPU8,HEAP16,UTF8ToString")

    foreach(asset IN ITEMS index.html app.js style.css)
        configure_file("${frontend}/${asset}" "${output}/${asset}" COPYONLY)
    endforeach()
    configure_file("player.js" "${output}/player.js" COPYONLY)
    configure_file("${PROJECT_SOURCE_DIR}/src/x1e.ico" "${output}/favicon.ico" COPYONLY)
    configure_file("demo/firmware/LICENSE.txt" "${output}/firmware-license.txt" COPYONLY)
endfunction()

add_x1e_web(x1e_web_demo demo "${demo_output}")
add_x1e_web(x1e_web browser "${browser_output}")
target_compile_definitions(x1e_web PRIVATE X1_WEB_INTERACTIVE)
configure_file("${PROJECT_SOURCE_DIR}/games/isana-x1/Isana-X1.d88"
    "${demo_output}/Isana-X1.d88" COPYONLY)
