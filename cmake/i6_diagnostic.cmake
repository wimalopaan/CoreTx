# SPDX-License-Identifier: GPL-2.0-or-later
find_package(Python3 REQUIRED COMPONENTS Interpreter)
enable_language(ASM)

if(CORETX_A7105 OR CORETX_CRSF OR CORETX_MULTISWITCH OR CORETX_BLUETOOTH
   OR CORETX_USB OR CORETX_MODUL_TANKMIX OR CORETX_STORAGE_CONVERTER OR CORETX_EXTENDED_INPUTS)
    message(FATAL_ERROR "The FS-i6 diagnostic requires all optional sender modules OFF; use preset i6")
endif()

add_executable(coretx-i6-diagnostic
    "${PROJECT_SOURCE_DIR}/boards/i6/main.cpp"
    "${PROJECT_SOURCE_DIR}/platform/kl16/startup.S")
set_target_properties(coretx-i6-diagnostic PROPERTIES
    SUFFIX ".elf"
    CXX_SCAN_FOR_MODULES OFF
    LINK_DEPENDS "${PROJECT_SOURCE_DIR}/platform/kl16/diagnostic.ld;${PROJECT_SOURCE_DIR}/tools/i6_image.py;${PROJECT_SOURCE_DIR}/tools/report_firmware.py")
target_compile_options(coretx-i6-diagnostic PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-ffreestanding;-ffunction-sections;-fdata-sections;-fno-threadsafe-statics;-fno-use-cxa-atexit;-fno-unwind-tables;-fno-asynchronous-unwind-tables;-fstack-usage;-g>)
target_link_options(coretx-i6-diagnostic PRIVATE
    -nostdlib "-T${PROJECT_SOURCE_DIR}/platform/kl16/diagnostic.ld"
    -Wl,--gc-sections -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--fatal-warnings
    "-Wl,-Map=${PROJECT_BINARY_DIR}/coretx-i6-diagnostic.map" -Wl,--print-memory-usage)
target_link_libraries(coretx-i6-diagnostic PRIVATE coretx
    -Wl,--start-group c gcc -Wl,--end-group)

set(i6_raw "${PROJECT_BINARY_DIR}/coretx-i6-diagnostic.application.bin")
set(i6_updater "${PROJECT_BINARY_DIR}/coretx-i6-diagnostic.updater.bin")
add_custom_command(TARGET coretx-i6-diagnostic POST_BUILD
    BYPRODUCTS "${i6_raw}" "${i6_updater}" "${PROJECT_BINARY_DIR}/coretx-i6-diagnostic-resource-report.txt"
    COMMAND "${CMAKE_OBJCOPY}" -O binary --gap-fill=0xff
        "$<TARGET_FILE:coretx-i6-diagnostic>" "${i6_raw}"
    COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/i6_image.py"
        pack "${i6_raw}" "${i6_updater}"
    COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/report_firmware.py"
        "--elf=$<TARGET_FILE:coretx-i6-diagnostic>"
        "--size=${CMAKE_SIZE}" "--nm=${CMAKE_NM}"
        "--stack-dir=${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/coretx-i6-diagnostic.dir"
        "--output=${PROJECT_BINARY_DIR}/coretx-i6-diagnostic-resource-report.txt"
        "--target=FS-i6 / KL16 / experimental RF-OFF hardware diagnostic, original bootloader retained"
    VERBATIM)

include(CTest)
if(BUILD_TESTING)
    add_test(NAME coretx_i6_diagnostic_link
        COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/i6_core_link_test.py"
            "${CMAKE_CXX_COMPILER}" diagnostic)
    add_test(NAME coretx_i6_image
        COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/i6_image_test.py")
    add_test(NAME coretx_i6_built_image
        COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/i6_image.py" check "${i6_updater}")
endif()
