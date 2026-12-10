# SPDX-License-Identifier: GPL-2.0-or-later
if(NOT CMAKE_SCRIPT_MODE_FILE)
    add_custom_target(memory-report
        COMMAND "${CMAKE_COMMAND}"
            "-DCORETX_REPORT_BINARY_DIR=${PROJECT_BINARY_DIR}/memory-report-builds"
            -P "${CMAKE_CURRENT_LIST_FILE}"
        COMMENT "Comparing i6X, i6S and Jumper T12 firmware memory"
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

function(format_row result)
    set(widths 5 10 4 7 10 14 8)
    set(cells ${ARGN})
    set(row "|")
    foreach(index RANGE 0 6)
        list(GET widths ${index} width)
        list(GET cells ${index} cell)
        string(LENGTH "${cell}" length)
        math(EXPR padding "${width} - ${length}")
        string(REPEAT " " ${padding} spaces)
        if(index LESS 3)
            string(APPEND row " ${cell}${spaces} |")
        else()
            string(APPEND row " ${spaces}${cell} |")
        endif()
    endforeach()
    set(${result} "${row}" PARENT_SCOPE)
endfunction()

function(format_report_row result report board transport language)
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
    format_row(row "${board}" "${transport}" "${language}" ${metrics})
    set(${result} "${row}" PARENT_SCOPE)
endfunction()

function(read_build_options result directory)
    file(STRINGS "${directory}/CMakeCache.txt" entries
        REGEX "^CORETX_[A-Z0-9_]+:(BOOL|STRING)=")
    list(FILTER entries EXCLUDE REGEX "^CORETX_(BOARD|USB|RAW_SERIAL):")
    list(SORT entries)
    if(NOT entries)
        message(FATAL_ERROR "No CoreTX build options found in ${directory}/CMakeCache.txt")
    endif()
    set(width 0)
    foreach(entry IN LISTS entries)
        string(REGEX REPLACE ":.*" "" name "${entry}")
        string(LENGTH "${name}" length)
        if(length GREATER width)
            set(width ${length})
        endif()
    endforeach()
    set(options "")
    foreach(entry IN LISTS entries)
        string(REGEX MATCH "^([^:]+):[^=]+=(.*)$" match "${entry}")
        set(name "${CMAKE_MATCH_1}")
        set(value "${CMAKE_MATCH_2}")
        string(LENGTH "${name}" length)
        math(EXPR padding "${width} - ${length}")
        string(REPEAT " " ${padding} spaces)
        string(APPEND options "  ${name}${spaces} = ${value}\n")
    endforeach()
    set(${result} "${options}" PARENT_SCOPE)
endfunction()

set(separator "+-------+------------+------+---------+------------+----------------+----------+")
format_row(header Board Transport Lang Flash "Static RAM" "Reserved stack" "Free RAM")
set(summary "${separator}\n${header}\n${separator}\n")
set(shared_options TRUE)
set(option_sections "")
foreach(board IN ITEMS i6x i6s)
    string(TOUPPER "${board}" board_option)
    foreach(transport IN ITEMS usb raw-serial)
        if(transport STREQUAL "usb")
            set(usb ON)
            set(raw_serial OFF)
            set(transport_label "USB")
        else()
            set(usb OFF)
            set(raw_serial ON)
            set(transport_label "Raw Serial")
        endif()
        set(build_dir "${CORETX_REPORT_BINARY_DIR}/${board}-${transport}")
        message(STATUS "Building ${board} / ${transport} / EN + DE")
        run_checked("${CMAKE_COMMAND}" -S "${source_dir}" -B "${build_dir}" -G Ninja
            "-DCMAKE_TOOLCHAIN_FILE=${source_dir}/cmake/arm-none-eabi-gcc.cmake"
            -DCMAKE_BUILD_TYPE=MinSizeRel -DCORETX_STM32F072=ON -DCORETX_BLUETOOTH=ON
            "-DCORETX_BOARD=${board_option}" "-DCORETX_USB=${usb}"
            "-DCORETX_RAW_SERIAL=${raw_serial}")
        read_build_options(options "${build_dir}")
        if(NOT DEFINED common_options)
            set(common_options "${options}")
        elseif(NOT options STREQUAL common_options)
            set(shared_options FALSE)
        endif()
        string(APPEND option_sections "\n${board} / ${transport_label} (EN + DE):\n${options}")
        run_checked("${CMAKE_COMMAND}" --build "${build_dir}"
            --target "coretx-${board}-en" "coretx-${board}-de" --parallel 2)
        foreach(language IN ITEMS en de)
            string(TOUPPER "${language}" language_label)
            format_report_row(row "${build_dir}/coretx-${board}-${language}-resource-report.txt"
                "${board}" "${transport_label}" "${language_label}")
            string(APPEND summary "${row}\n")
        endforeach()
    endforeach()
    string(APPEND summary "${separator}\n")
endforeach()

set(build_dir "${CORETX_REPORT_BINARY_DIR}/t12")
message(STATUS "Building t12 / external CRSF / EN")
run_checked("${CMAKE_COMMAND}" --preset t12 -S "${source_dir}" -B "${build_dir}"
    -DTRANSLATION=EN -DCORETX_T12_SD_STORAGE=OFF)
run_checked("${CMAKE_COMMAND}" --build "${build_dir}" --target coretx-t12 --parallel 2)
format_report_row(row "${build_dir}/coretx-t12-resource-report.txt" "T12" "-" "EN")
string(APPEND summary "${row}\n${separator}\n")
read_build_options(t12_options "${build_dir}")

if(shared_options)
    set(option_summary "Other CMake options (all i6X/i6S builds):\n${common_options}")
else()
    set(option_summary "Other CMake options by i6X/i6S build:\n${option_sections}")
endif()
string(APPEND option_summary "\nT12 / EEPROM (EN, external CRSF):\n${t12_options}")

message("\nFirmware memory comparison (MinSizeRel, bytes)\n\n"
    "${summary}\n"
    "${option_summary}\n"
    "Options above are read from the report builds, not the invoking build.\n\n"
    "i6X/i6S: 131072 bytes flash, 16384 bytes RAM.\n"
    "T12: 491520 bytes application flash (32768 bytes reserved for bootloader), 131072 bytes RAM.\n"
    "Free RAM excludes static data and the reserved stack;\n"
    "it is not measured peak headroom.\n\n"
    "Full reports and compiler stack frames:\n  ${CORETX_REPORT_BINARY_DIR}")
