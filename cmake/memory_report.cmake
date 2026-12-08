# SPDX-License-Identifier: GPL-2.0-or-later
if(NOT CMAKE_SCRIPT_MODE_FILE)
    add_custom_target(memory-report
        COMMAND "${CMAKE_COMMAND}"
            "-DCORETX_REPORT_BINARY_DIR=${PROJECT_BINARY_DIR}/memory-report-builds"
            -P "${CMAKE_CURRENT_LIST_FILE}"
        COMMENT "Comparing i6X/i6S USB and Raw Serial firmware memory"
        USES_TERMINAL
        VERBATIM
    )
    return()
endif()

cmake_minimum_required(VERSION 3.30)

if(NOT DEFINED CORETX_REPORT_BINARY_DIR OR CORETX_REPORT_BINARY_DIR STREQUAL "")
    message(FATAL_ERROR "CORETX_REPORT_BINARY_DIR must name a separate report build directory")
endif()
file(REAL_PATH "${CMAKE_CURRENT_LIST_DIR}/.." source_dir)

function(run_checked)
    execute_process(COMMAND ${ARGV}
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(NOT result STREQUAL "0")
        message(FATAL_ERROR "Memory-report command failed (${result}):\n${output}${error}")
    endif()
    if(NOT error STREQUAL "")
        message("${error}")
    endif()
endfunction()

set(summary "")
foreach(board IN ITEMS i6x i6s)
    string(TOUPPER "${board}" board_option)
    foreach(transport IN ITEMS usb raw-serial)
        if(transport STREQUAL "usb")
            set(usb ON)
            set(raw_serial OFF)
        else()
            set(usb OFF)
            set(raw_serial ON)
        endif()
        set(build_dir "${CORETX_REPORT_BINARY_DIR}/${board}-${transport}")
        message(STATUS "Building ${board} / ${transport} / EN + DE")
        run_checked("${CMAKE_COMMAND}" -S "${source_dir}" -B "${build_dir}" -G Ninja
            "-DCMAKE_TOOLCHAIN_FILE=${source_dir}/cmake/arm-none-eabi-gcc.cmake"
            -DCMAKE_BUILD_TYPE=MinSizeRel -DCORETX_STM32F072=ON
            "-DCORETX_BOARD=${board_option}" "-DCORETX_USB=${usb}"
            "-DCORETX_RAW_SERIAL=${raw_serial}")
        run_checked("${CMAKE_COMMAND}" --build "${build_dir}"
            --target "coretx-${board}-en" "coretx-${board}-de" --parallel 2)
        foreach(language IN ITEMS en de)
            set(report "${build_dir}/coretx-${board}-${language}-resource-report.txt")
            file(STRINGS "${report}" lines LIMIT_COUNT 5)
            list(LENGTH lines count)
            if(NOT count EQUAL 5)
                message(FATAL_ERROR "Incomplete memory report: ${report}")
            endif()
            set(metrics "")
            foreach(index RANGE 1 4)
                list(GET lines ${index} line)
                if(NOT line MATCHES ": ([0-9]+)")
                    message(FATAL_ERROR "Invalid memory report line in ${report}: ${line}")
                endif()
                list(APPEND metrics "${CMAKE_MATCH_1}")
            endforeach()
            list(JOIN metrics " | " row)
            string(APPEND summary "${board} / ${transport} / ${language}: ${row}\n")
        endforeach()
    endforeach()
endforeach()

message("\nFirmware memory comparison (MinSizeRel, bytes)\n"
    "Board / transport / language: Flash | Static RAM | Reserved stack | Free RAM\n"
    "${summary}"
    "Flash limit: 131072 bytes; RAM limit: 16384 bytes.\n"
    "Free RAM excludes static data and the reserved stack; it is not measured peak headroom.\n"
    "Full reports and compiler stack frames: ${CORETX_REPORT_BINARY_DIR}")
