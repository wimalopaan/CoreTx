# SPDX-License-Identifier: GPL-2.0-or-later
find_package(Python3 REQUIRED COMPONENTS Interpreter)
enable_language(ASM)

if(((CORETX_A7105 OR CORETX_CRSF OR CORETX_MULTISWITCH) AND NOT CORETX_I6_SENDER) OR CORETX_BLUETOOTH
   OR CORETX_USB OR CORETX_RAW_SERIAL OR CORETX_MODUL_TANKMIX OR CORETX_STORAGE_CONVERTER
   OR CORETX_EXTENDED_INPUTS)
    message(FATAL_ERROR "FS-i6 supports A7105, CRSF and CRSF-dependent MultiSwitch only in the sender target; other enabled features are unsupported")
endif()

set(i6_target coretx-i6-diagnostic)
set(i6_sources "${PROJECT_SOURCE_DIR}/boards/i6/main.cpp")
set(i6_label "experimental RF-OFF hardware diagnostic")
if(CORETX_I6_SENDER)
    include(cmake/cmsis.cmake)
    set(i6_target coretx-i6-sender)
    set(i6_sources "${PROJECT_SOURCE_DIR}/platform/kl16/sender_runtime.cpp")
    set(i6_label "experimental sender application")
endif()

add_executable(${i6_target}
    ${i6_sources}
    "${PROJECT_SOURCE_DIR}/platform/kl16/startup.S")
set(i6_stack_dir "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/${i6_target}.dir")
set(i6_report_options)
set_target_properties(${i6_target} PROPERTIES
    SUFFIX ".elf"
    CXX_SCAN_FOR_MODULES OFF
    LINK_DEPENDS "${PROJECT_SOURCE_DIR}/platform/kl16/flash.ld;${PROJECT_SOURCE_DIR}/tools/report_firmware.py;${PROJECT_SOURCE_DIR}/cmake/prepare_lto_stack.cmake")
target_compile_options(${i6_target} PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-ffreestanding;-ffunction-sections;-fdata-sections;-fno-threadsafe-statics;-fno-use-cxa-atexit;-fno-unwind-tables;-fno-asynchronous-unwind-tables;-fstack-usage;-g>)
target_link_options(${i6_target} PRIVATE
    -nostdlib "-T${PROJECT_SOURCE_DIR}/platform/kl16/flash.ld"
    -Wl,--gc-sections -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--fatal-warnings
    "-Wl,-Map=${PROJECT_BINARY_DIR}/${i6_target}.map" -Wl,--print-memory-usage)
target_link_libraries(${i6_target} PRIVATE coretx
    -Wl,--start-group c gcc -Wl,--end-group)
if(CORETX_I6_SENDER)
    option(CORETX_I6_UART2_DIAGNOSTICS "Latch the first UART2 failure for SWD inspection" OFF)
    target_link_libraries(${i6_target} PRIVATE coretx_stm32f072_cmsis)
    target_compile_options(${i6_target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Oz>)
    target_compile_definitions(${i6_target} PRIVATE CORETX_MINIMAL_SENDER_UI=1
        CORETX_SINGLE_MODEL_STORAGE=1 CORETX_MODEL_TRANSFER=1 CORETX_I6_UART_TRANSFER=1
        CORETX_I6_PAGE_LCD=1 CORETX_I6_SWD_SWITCHES=$<BOOL:${CORETX_I6_SWD_SWITCHES}>
        CORETX_I6_UART2_DIAGNOSTICS=$<BOOL:${CORETX_I6_UART2_DIAGNOSTICS}>)
    if(CORETX_LTO)
        target_compile_options(${i6_target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-flto>)
        target_link_options(${i6_target} PRIVATE -Oz -flto -flto-partition=one
            -fstack-usage -dumpdir "${i6_stack_dir}/")
        add_custom_command(TARGET ${i6_target} PRE_LINK
            COMMAND "${CMAKE_COMMAND}" "-DCORETX_STACK_DIR=${i6_stack_dir}"
                -P "${PROJECT_SOURCE_DIR}/cmake/prepare_lto_stack.cmake"
            VERBATIM)
        list(APPEND i6_report_options --lto)
    endif()
endif()

set(i6_hex "${PROJECT_BINARY_DIR}/${i6_target}.hex")
add_custom_command(TARGET ${i6_target} POST_BUILD
    BYPRODUCTS "${i6_hex}" "${PROJECT_BINARY_DIR}/${i6_target}-resource-report.txt"
    COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/report_firmware.py"
        "--elf=$<TARGET_FILE:${i6_target}>"
        "--size=${CMAKE_SIZE}" "--nm=${CMAKE_NM}"
        "--stack-dir=${i6_stack_dir}" ${i6_report_options}
        "--output=${PROJECT_BINARY_DIR}/${i6_target}-resource-report.txt"
        "--target=FS-i6 / KL16 / ${i6_label}, direct boot / SWD"
    COMMAND "${CMAKE_OBJCOPY}" -O ihex "$<TARGET_FILE:${i6_target}>" "${i6_hex}"
    VERBATIM)

include(CTest)
if(BUILD_TESTING)
    add_test(NAME coretx_i6_flash_link
        COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/i6_core_link_test.py"
            "${CMAKE_CXX_COMPILER}" flash)
    add_test(NAME coretx_i6_built_image
        COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/i6_image_test.py"
            "${CMAKE_OBJCOPY}" "${CMAKE_NM}" "$<TARGET_FILE:${i6_target}>" "${i6_hex}"
            "$<BOOL:${CORETX_I6_SENDER}>" "$<BOOL:${CORETX_CRSF}>")
endif()
