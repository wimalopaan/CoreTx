# SPDX-License-Identifier: GPL-2.0-or-later
find_package(Python3 REQUIRED COMPONENTS Interpreter)
enable_language(ASM)

if(CORETX_A7105 OR CORETX_MULTISWITCH OR CORETX_BLUETOOTH
   OR CORETX_STORAGE_CONVERTER OR CORETX_EXTENDED_INPUTS)
    message(FATAL_ERROR "The T12 supports external CRSF only, without MultiSwitch, Bluetooth, storage conversion or i6 hardware extensions; use preset t12")
endif()

include(cmake/cmsis.cmake)

set(target coretx-t12)
set(rf_label "RF OFF")
if(CORETX_CRSF)
    set(rf_label "external CRSF")
endif()
add_executable(${target}
    boards/common/main.cpp
    platform/stm32f2/sender_runtime.cpp
    "${PROJECT_SOURCE_DIR}/platform/stm32f2/startup.S")
add_executable(coretx-t12-converter boards/t12/converter_main.cpp platform/stm32f2/startup.S)
foreach(target IN ITEMS coretx-t12 coretx-t12-converter)
    if(target STREQUAL "coretx-t12-converter")
        set(image_label "RF OFF format converter")
    else()
        set(image_label "${rf_label}")
    endif()
    set_target_properties(${target} PROPERTIES
        SUFFIX ".elf"
        CXX_SCAN_FOR_MODULES OFF
        LINK_DEPENDS "${PROJECT_SOURCE_DIR}/platform/stm32f2/stm32f205xe.ld;${PROJECT_SOURCE_DIR}/tools/report_firmware.py")
    target_compile_options(${target} PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:-ffreestanding;-ffunction-sections;-fdata-sections;-fno-threadsafe-statics;-fno-use-cxa-atexit;-fno-unwind-tables;-fno-asynchronous-unwind-tables;-fstack-usage;-g>)
    target_link_options(${target} PRIVATE
        -nostdlib "-T${PROJECT_SOURCE_DIR}/platform/stm32f2/stm32f205xe.ld"
        -Wl,--gc-sections -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--fatal-warnings
        "-Wl,-Map=${PROJECT_BINARY_DIR}/${target}.map" -Wl,--print-memory-usage)
    target_link_libraries(${target} PRIVATE coretx coretx_stm32f072_cmsis)
    target_compile_definitions(${target} PRIVATE CORETX_T12=1)

    add_custom_command(TARGET ${target} POST_BUILD
        BYPRODUCTS "${PROJECT_BINARY_DIR}/${target}.bin"
            "${PROJECT_BINARY_DIR}/${target}.hex"
            "${PROJECT_BINARY_DIR}/${target}-resource-report.txt"
        COMMAND "${CMAKE_OBJCOPY}" -O binary "$<TARGET_FILE:${target}>"
            "${PROJECT_BINARY_DIR}/${target}.bin"
        COMMAND "${CMAKE_OBJCOPY}" -O ihex "$<TARGET_FILE:${target}>"
            "${PROJECT_BINARY_DIR}/${target}.hex"
        COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/report_firmware.py"
            "--elf=$<TARGET_FILE:${target}>"
            "--size=${CMAKE_SIZE}" "--nm=${CMAKE_NM}"
            "--stack-dir=${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/${target}.dir"
            "--output=${PROJECT_BINARY_DIR}/${target}-resource-report.txt"
            "--target=Jumper T12 / STM32F205xE / ${target} (${image_label}; bootloader reserved)"
        VERBATIM)
endforeach()
target_link_libraries(coretx-t12-converter PRIVATE -Wl,--start-group c gcc -Wl,--end-group)
set(CORETX_T12_BATTERY_OFFSET_MV "0" CACHE STRING "T12 battery display correction in mV (-1000..1000)")
if(NOT CORETX_T12_BATTERY_OFFSET_MV MATCHES "^(0|-?[1-9][0-9]*)$"
    OR CORETX_T12_BATTERY_OFFSET_MV LESS -1000 OR CORETX_T12_BATTERY_OFFSET_MV GREATER 1000)
    message(FATAL_ERROR "CORETX_T12_BATTERY_OFFSET_MV must be an integer in -1000..1000")
endif()
target_compile_definitions(coretx-t12 PRIVATE
    CORETX_T12_BATTERY_OFFSET_MV=${CORETX_T12_BATTERY_OFFSET_MV})
if(CORETX_USB)
    enable_language(C)
    include(cmake/tinyusb.cmake)
    target_sources(coretx-t12 PRIVATE platform/usb/device.cpp platform/stm32f2/usb/device.cpp)
    target_link_libraries(coretx-t12 PRIVATE coretx_usb_stack)
    target_compile_definitions(coretx-t12 PRIVATE CORETX_USB=1 CORETX_MODEL_TRANSFER=1)
endif()
if(CORETX_T12_SD_STORAGE)
    include(cmake/t12_fatfs.cmake)
    target_compile_options(coretx_t12_fatfs PRIVATE -ffreestanding -ffunction-sections -fdata-sections)
    target_sources(coretx-t12 PRIVATE boards/t12/sd_disk.cpp boards/common/sd_storage.cpp)
    target_compile_definitions(coretx-t12 PRIVATE CORETX_T12_SD_STORAGE=1)
    target_link_libraries(coretx-t12 PRIVATE coretx_t12_fatfs)
endif()
target_link_libraries(coretx-t12 PRIVATE -Wl,--start-group c gcc -Wl,--end-group)
include(CTest)
if(BUILD_TESTING)
    add_test(NAME coretx_t12_application_image
        COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/t12_image_test.py"
            "${CMAKE_CXX_COMPILER}" "${PROJECT_BINARY_DIR}/coretx-t12.bin" "$<BOOL:${CORETX_CRSF}>"
            "$<BOOL:${CORETX_USB}>")
    add_test(NAME coretx_t12_converter_image
        COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/t12_image_test.py"
            "${CMAKE_CXX_COMPILER}" "${PROJECT_BINARY_DIR}/coretx-t12-converter.bin" 0 0)
endif()
