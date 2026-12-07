# SPDX-License-Identifier: GPL-2.0-or-later
find_package(Python3 REQUIRED COMPONENTS Interpreter)
enable_language(ASM)

if(CORETX_A7105 OR CORETX_CRSF OR CORETX_MULTISWITCH OR CORETX_BLUETOOTH
   OR CORETX_USB OR CORETX_MODUL_TANKMIX OR CORETX_STORAGE_CONVERTER OR CORETX_EXTENDED_INPUTS)
    message(FATAL_ERROR "The T12 diagnostic requires optional sender modules OFF; use preset t12")
endif()

add_executable(coretx-t12-diagnostic
    "${PROJECT_SOURCE_DIR}/boards/t12/main.cpp"
    "${PROJECT_SOURCE_DIR}/platform/stm32f2/startup.S")
set_target_properties(coretx-t12-diagnostic PROPERTIES
    SUFFIX ".elf"
    CXX_SCAN_FOR_MODULES OFF
    LINK_DEPENDS "${PROJECT_SOURCE_DIR}/platform/stm32f2/stm32f205xe.ld;${PROJECT_SOURCE_DIR}/tools/report_firmware.py")
target_compile_options(coretx-t12-diagnostic PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-ffreestanding;-ffunction-sections;-fdata-sections;-fno-threadsafe-statics;-fno-use-cxa-atexit;-fno-unwind-tables;-fno-asynchronous-unwind-tables;-fstack-usage;-g>)
target_link_options(coretx-t12-diagnostic PRIVATE
    -nostdlib "-T${PROJECT_SOURCE_DIR}/platform/stm32f2/stm32f205xe.ld"
    -Wl,--gc-sections -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--fatal-warnings
    "-Wl,-Map=${PROJECT_BINARY_DIR}/coretx-t12-diagnostic.map" -Wl,--print-memory-usage)
target_link_libraries(coretx-t12-diagnostic PRIVATE coretx
    -Wl,--start-group c gcc -Wl,--end-group)

add_custom_command(TARGET coretx-t12-diagnostic POST_BUILD
    BYPRODUCTS "${PROJECT_BINARY_DIR}/coretx-t12-diagnostic.bin"
        "${PROJECT_BINARY_DIR}/coretx-t12-diagnostic.hex"
        "${PROJECT_BINARY_DIR}/coretx-t12-diagnostic-resource-report.txt"
    COMMAND "${CMAKE_OBJCOPY}" -O binary "$<TARGET_FILE:coretx-t12-diagnostic>"
        "${PROJECT_BINARY_DIR}/coretx-t12-diagnostic.bin"
    COMMAND "${CMAKE_OBJCOPY}" -O ihex "$<TARGET_FILE:coretx-t12-diagnostic>"
        "${PROJECT_BINARY_DIR}/coretx-t12-diagnostic.hex"
    COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/report_firmware.py"
        "--elf=$<TARGET_FILE:coretx-t12-diagnostic>"
        "--size=${CMAKE_SIZE}" "--nm=${CMAKE_NM}"
        "--stack-dir=${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/coretx-t12-diagnostic.dir"
        "--output=${PROJECT_BINARY_DIR}/coretx-t12-diagnostic-resource-report.txt"
        "--target=Jumper T12 / STM32F205xE / experimental RF-OFF diagnostic; bootloader reserved"
    VERBATIM)

include(CTest)
if(BUILD_TESTING)
    add_test(NAME coretx_t12_image
        COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/t12_image_test.py"
            "${CMAKE_CXX_COMPILER}" "${PROJECT_BINARY_DIR}/coretx-t12-diagnostic.bin")
endif()
