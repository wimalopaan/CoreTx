# SPDX-License-Identifier: GPL-2.0-or-later
find_package(Python3 REQUIRED COMPONENTS Interpreter)
enable_language(ASM)

if(CORETX_BLUETOOTH
   OR CORETX_USB OR CORETX_RAW_SERIAL OR CORETX_MODUL_TANKMIX OR CORETX_STORAGE_CONVERTER
   OR CORETX_EXTENDED_INPUTS)
    message(FATAL_ERROR "FS-i6 does not support Bluetooth, USB, raw serial, tank mixing, the startup converter or extended inputs")
endif()

include(cmake/cmsis.cmake)
option(CORETX_I6_UART2_DIAGNOSTICS "Latch the first UART2 failure for SWD inspection" OFF)

include(CTest)
if(BUILD_TESTING)
    add_test(NAME coretx_i6_flash_link
        COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/i6_flash_link_test.py"
            "${CMAKE_CXX_COMPILER}")
endif()

foreach(language IN ITEMS en de converter)
    set(i6_target "coretx-i6-${language}")
    if(language STREQUAL "converter")
        set(i6_sources "${PROJECT_SOURCE_DIR}/boards/i6/converter_main.cpp")
    else()
        set(i6_sources
            "${PROJECT_SOURCE_DIR}/boards/common/main.cpp"
            "${PROJECT_SOURCE_DIR}/platform/kl16/runtime.cpp")
    endif()
    add_executable(${i6_target} ${i6_sources}
        "${PROJECT_SOURCE_DIR}/platform/kl16/startup.S")
    set(i6_stack_dir "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/${i6_target}.dir")
    set(i6_report_options)
    set_target_properties(${i6_target} PROPERTIES
        SUFFIX ".elf"
        CXX_SCAN_FOR_MODULES OFF
        LINK_DEPENDS "${PROJECT_SOURCE_DIR}/platform/kl16/flash.ld;${PROJECT_SOURCE_DIR}/tools/report_firmware.py;${PROJECT_SOURCE_DIR}/cmake/prepare_lto_stack.cmake")
    target_compile_options(${i6_target} PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:-ffreestanding;-ffunction-sections;-fdata-sections;-fno-threadsafe-statics;-fno-use-cxa-atexit;-fno-unwind-tables;-fno-asynchronous-unwind-tables;-fstack-usage;-g;-Oz>)
    target_link_options(${i6_target} PRIVATE
        -nostdlib "-T${PROJECT_SOURCE_DIR}/platform/kl16/flash.ld"
        -Wl,--gc-sections -Wl,--build-id=none -Wl,-z,noexecstack -Wl,--fatal-warnings
        "-Wl,-Map=${PROJECT_BINARY_DIR}/${i6_target}.map" -Wl,--print-memory-usage)
    target_link_libraries(${i6_target} PRIVATE coretx coretx_kl16_cmsis coretx_arm_runtime)
    target_compile_definitions(${i6_target} PRIVATE
        CORETX_MINIMAL_SENDER_UI=1 CORETX_PAGED_LCD=1 CORETX_KL16_FLASH_OPTIMIZATIONS=1)
    if(language STREQUAL "converter")
        set_property(TARGET ${i6_target} PROPERTY CORETX_CONVERTER TRUE)
    else()
        target_compile_definitions(${i6_target} PRIVATE
            CORETX_RUNTIME_HEADER="platform/kl16/runtime.hpp"
            CORETX_SINGLE_MODEL_STORAGE=1 CORETX_MODEL_TRANSFER=1 CORETX_I6_UART_TRANSFER=1
            CORETX_I6_SWD_SWITCHES=$<BOOL:${CORETX_I6_SWD_SWITCHES}>
            CORETX_I6_UART2_DIAGNOSTICS=$<BOOL:${CORETX_I6_UART2_DIAGNOSTICS}>)
    endif()
    if(language STREQUAL "de")
        target_compile_definitions(${i6_target} PRIVATE CORETX_LANGUAGE_DE)
    endif()
    if(CORETX_LTO)
        target_compile_options(${i6_target} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-flto>)
        target_link_options(${i6_target} PRIVATE -Oz -flto -flto-partition=one
            -fstack-usage -dumpdir "${i6_stack_dir}/")
        if(CORETX_A7105 AND CORETX_CRSF)
            # Measured with GCC: these passes increase the dual-RF image size.
            set(i6_size_options -fno-inline-small-functions -fno-tree-dominator-opts
                -fno-tree-forwprop -fno-bit-tests)
            target_compile_options(${i6_target} PRIVATE
                "$<$<COMPILE_LANGUAGE:CXX>:${i6_size_options}>")
            target_link_options(${i6_target} PRIVATE ${i6_size_options})
        endif()
        add_custom_command(TARGET ${i6_target} PRE_LINK
            COMMAND "${CMAKE_COMMAND}" "-DCORETX_STACK_DIR=${i6_stack_dir}"
                -P "${PROJECT_SOURCE_DIR}/cmake/prepare_lto_stack.cmake"
            VERBATIM)
        list(APPEND i6_report_options --lto)
    endif()

    set(i6_bin "${PROJECT_BINARY_DIR}/${i6_target}.bin")
    set(i6_hex "${PROJECT_BINARY_DIR}/${i6_target}.hex")
    add_custom_command(TARGET ${i6_target} POST_BUILD
        BYPRODUCTS "${i6_bin}" "${i6_hex}" "${PROJECT_BINARY_DIR}/${i6_target}-resource-report.txt"
        COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tools/report_firmware.py"
            "--elf=$<TARGET_FILE:${i6_target}>"
            "--size=${CMAKE_SIZE}" "--nm=${CMAKE_NM}"
            "--stack-dir=${i6_stack_dir}" ${i6_report_options}
            "--output=${PROJECT_BINARY_DIR}/${i6_target}-resource-report.txt"
            "--target=FS-i6 / KL16 / ${language} / experimental sender application, direct boot / SWD"
        COMMAND "${CMAKE_OBJCOPY}" -O binary --gap-fill=0xff "$<TARGET_FILE:${i6_target}>" "${i6_bin}"
        COMMAND "${CMAKE_OBJCOPY}" -O ihex "$<TARGET_FILE:${i6_target}>" "${i6_hex}"
        VERBATIM)

    if(BUILD_TESTING AND NOT language STREQUAL "converter")
        add_test(NAME coretx_i6_built_image_${language}
            COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/i6_image_test.py"
                "${CMAKE_OBJCOPY}" "${CMAKE_NM}" "$<TARGET_FILE:${i6_target}>" "${i6_hex}" "${i6_bin}"
                "$<BOOL:${CORETX_CRSF}>")
    endif()
endforeach()
