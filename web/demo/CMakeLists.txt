set(web_output "${CMAKE_CURRENT_BINARY_DIR}/site")
find_program(X1_WEB_SJASMPLUS NAMES sjasmplus REQUIRED)
find_program(X1_WEB_PYTHON NAMES python3 python REQUIRED)
set(firmware_header "${CMAKE_CURRENT_BINARY_DIR}/firmware.hpp")
set(ipl_image "${CMAKE_CURRENT_BINARY_DIR}/ipl.bin")
add_custom_command(OUTPUT "${firmware_header}"
    BYPRODUCTS "${ipl_image}"
    COMMAND "${X1_WEB_SJASMPLUS}" "--raw=${ipl_image}" "${CMAKE_CURRENT_SOURCE_DIR}/firmware/ipl.asm"
    COMMAND "${X1_WEB_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/firmware/make_header.py" "${ipl_image}" "${firmware_header}"
    DEPENDS firmware/ipl.asm firmware/make_header.py
    VERBATIM)
add_executable(x1e_web_demo emulator.cpp "${firmware_header}")
target_include_directories(x1e_web_demo PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
set_target_properties(x1e_web_demo PROPERTIES
    OUTPUT_NAME x1e
    SUFFIX .js
    RUNTIME_OUTPUT_DIRECTORY "${web_output}")

target_link_libraries(x1e_web_demo PRIVATE x1core)
target_compile_options(x1core PRIVATE -fexceptions)
target_compile_options(x1e_web_demo PRIVATE -fexceptions)
target_link_options(x1e_web_demo PRIVATE
    --no-entry
    -fexceptions
    -sMODULARIZE=1
    -sEXPORT_ES6=1
    -sALLOW_MEMORY_GROWTH=1
    "-sEXPORTED_FUNCTIONS=_malloc,_free"
    "-sEXPORTED_RUNTIME_METHODS=HEAPU8,HEAP16,UTF8ToString")

foreach(asset IN ITEMS index.html app.js style.css)
    configure_file("${asset}" "${web_output}/${asset}" COPYONLY)
endforeach()
configure_file("${PROJECT_SOURCE_DIR}/src/x1e.ico" "${web_output}/favicon.ico" COPYONLY)
configure_file("firmware/LICENSE.txt" "${web_output}/firmware-license.txt" COPYONLY)
configure_file("${PROJECT_SOURCE_DIR}/games/isana-x1/Isana-X1.d88"
    "${web_output}/Isana-X1.d88" COPYONLY)
