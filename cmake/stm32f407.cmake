# SPDX-License-Identifier: GPL-2.0-or-later
if(NOT CORETX_BOARD MATCHES "^(POCKET|X9E)$")
    message(FATAL_ERROR "CORETX_BOARD must be POCKET or X9E")
endif()
if(NOT CMAKE_CROSSCOMPILING OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU"
   OR NOT CMAKE_SYSTEM_PROCESSOR STREQUAL "arm")
    message(FATAL_ERROR "STM32F407 requires the Cortex-M4 ARM GCC toolchain")
endif()
if(CORETX_A7105 OR CORETX_EXTENDED_INPUTS OR CORETX_STORAGE_CONVERTER)
    message(FATAL_ERROR "Use the pocket, x9e or x9e-rf-off preset")
endif()
set(rf "RF OFF")
if(CORETX_CRSF)
    set(rf "external CRSF")
    if(CORETX_BOARD STREQUAL "POCKET" AND CORETX_MULTI_CRSF)
        set(rf "external CRSF and optional internal ELRS")
    endif()
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)
enable_language(ASM)
include(cmake/cmsis-f4.cmake)
string(TOLOWER "${CORETX_BOARD}" board)
set(linker "${PROJECT_SOURCE_DIR}/platform/stm32f4/flash.ld")
set(firmware_targets coretx-${board})
add_executable(coretx-${board}
    boards/common/main.cpp
    platform/stm32f4/runtime.cpp
    platform/stm32f4/startup.S)
target_compile_definitions(coretx-${board} PRIVATE
    CORETX_RUNTIME_HEADER="boards/${board}/runtime.hpp")
if(CORETX_USB)
    enable_language(C)
    include(cmake/tinyusb.cmake)
    target_sources(coretx-${board} PRIVATE platform/usb/device.cpp platform/stm32f4/usb_device.cpp)
    target_link_libraries(coretx-${board} PRIVATE coretx_usb_stack)
    target_compile_definitions(coretx-${board} PRIVATE CORETX_USB=1 CORETX_MODEL_TRANSFER=1)
endif()
if(CORETX_SD_STORAGE)
    include(cmake/sd_storage.cmake)
    coretx_enable_sd_storage(coretx-${board})
endif()
if(CORETX_BOARD STREQUAL "X9E")
    target_compile_definitions(coretx-x9e PRIVATE CORETX_X9E_EDGETX_SD=1)
    add_executable(coretx-x9e-converter boards/x9e/converter_main.cpp platform/stm32f4/startup.S)
    list(APPEND firmware_targets coretx-x9e-converter)
endif()
include(CTest)
foreach(target IN LISTS firmware_targets)
    set(target_rf "${rf}")
    set(target_crsf "${CORETX_CRSF}")
    set(target_usb "${CORETX_USB}")
    if(target STREQUAL "coretx-x9e-converter")
        set(target_rf "converter; RF OFF")
        set(target_crsf OFF)
        set(target_usb OFF)
    endif()
    target_compile_definitions(${target} PRIVATE CORETX_STM32F407=1)
    if(CORETX_BOARD STREQUAL "X9E")
        target_compile_definitions(${target} PRIVATE CORETX_X9E=1)
        if(CORETX_MULTISWITCH AND NOT CORETX_CRSF)
            target_compile_definitions(${target} PRIVATE CORETX_LOCAL_MULTISWITCH=1)
        endif()
    else()
        target_compile_definitions(${target} PRIVATE CORETX_POCKET=1)
    endif()
    target_link_libraries(${target} PRIVATE coretx coretx_stm32f407_cmsis coretx_arm_runtime)
    set_target_properties(${target} PROPERTIES SUFFIX ".elf" CXX_SCAN_FOR_MODULES OFF
        LINK_DEPENDS "${linker};${PROJECT_SOURCE_DIR}/tools/report_firmware.py")
    target_compile_options(${target} PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:-ffreestanding;-ffunction-sections;-fdata-sections;-fno-threadsafe-statics;-fno-use-cxa-atexit;-fno-unwind-tables;-fno-asynchronous-unwind-tables;-fstack-usage;-g>)
    target_link_options(${target} PRIVATE
        -nostdlib "-T${linker}" -Wl,--gc-sections -Wl,--build-id=none -Wl,-z,noexecstack
        -Wl,--fatal-warnings "-Wl,-Map=${PROJECT_BINARY_DIR}/${target}.map" -Wl,--print-memory-usage)
    add_custom_command(TARGET ${target} POST_BUILD
        BYPRODUCTS "${PROJECT_BINARY_DIR}/${target}.bin" "${PROJECT_BINARY_DIR}/${target}.hex"
            "${PROJECT_BINARY_DIR}/${target}-resource-report.txt"
        COMMAND "${CMAKE_OBJCOPY}" -O binary "$<TARGET_FILE:${target}>" "${PROJECT_BINARY_DIR}/${target}.bin"
        COMMAND "${CMAKE_OBJCOPY}" -O ihex "$<TARGET_FILE:${target}>" "${PROJECT_BINARY_DIR}/${target}.hex"
        COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/report_firmware.py"
            "--elf=$<TARGET_FILE:${target}>" "--size=${CMAKE_SIZE}" "--nm=${CMAKE_NM}"
            "--stack-dir=${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/${target}.dir"
            "--output=${PROJECT_BINARY_DIR}/${target}-resource-report.txt"
            "--target=${target} / STM32F407xE (${target_rf}; bootloader reserved)"
        VERBATIM)
    set(sd_image "")
    if(target STREQUAL "coretx-${board}")
        set(sd_image "${PROJECT_BINARY_DIR}/${target}-edgetx-sd.bin")
        set(sd_packager "${PROJECT_SOURCE_DIR}/tools/package_edgetx_sd.py")
        set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${sd_packager}")
        add_custom_command(TARGET ${target} POST_BUILD
            BYPRODUCTS "${sd_image}"
            COMMAND Python3::Interpreter -B "${sd_packager}"
                "${PROJECT_BINARY_DIR}/${target}.bin" "${sd_image}"
            VERBATIM)
    endif()
    if(BUILD_TESTING)
        set(discovery_count 0)
        if(target_crsf AND CORETX_MULTI_CRSF)
            if(board STREQUAL "pocket")
                set(discovery_count 2)
            else()
                set(discovery_count 3)
            endif()
        endif()
        add_test(NAME ${target}_image
            COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/stm32f407_image_test.py"
                "${CMAKE_NM}" "$<TARGET_FILE:${target}>" "${PROJECT_BINARY_DIR}/${target}.bin"
                "$<BOOL:${target_crsf}>"
                "$<AND:$<BOOL:${target_crsf}>,$<STREQUAL:${board},pocket>,$<BOOL:${CORETX_MULTI_CRSF}>>"
                "${CORETX_CRSF_CACHE_BYTES}" "${discovery_count}" "$<BOOL:${target_usb}>" ${sd_image})
    endif()
endforeach()
