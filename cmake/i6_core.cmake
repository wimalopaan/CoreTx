# SPDX-License-Identifier: GPL-2.0-or-later
find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_executable(coretx-i6-core-probe "${PROJECT_SOURCE_DIR}/boards/i6/core_probe.cpp")
set_target_properties(coretx-i6-core-probe PROPERTIES
    SUFFIX ".elf"
    CXX_SCAN_FOR_MODULES OFF
    LINK_DEPENDS "${PROJECT_SOURCE_DIR}/platform/kl16/core_probe.ld;${PROJECT_SOURCE_DIR}/tools/report_firmware.py"
)
target_compile_options(coretx-i6-core-probe PRIVATE
    -ffreestanding -ffunction-sections -fdata-sections
    -fno-threadsafe-statics -fno-use-cxa-atexit
    -fno-unwind-tables -fno-asynchronous-unwind-tables -fstack-usage -g
)
target_link_options(coretx-i6-core-probe PRIVATE
    -nostdlib
    "-T${PROJECT_SOURCE_DIR}/platform/kl16/core_probe.ld"
    -Wl,--gc-sections -Wl,--build-id=none -Wl,-z,noexecstack
    -Wl,--fatal-warnings
    "-Wl,-Map=${PROJECT_BINARY_DIR}/coretx-i6-core-probe.map"
    -Wl,--print-memory-usage
)
target_link_libraries(coretx-i6-core-probe PRIVATE coretx
    -Wl,--start-group c gcc -Wl,--end-group)

add_custom_command(TARGET coretx-i6-core-probe POST_BUILD
    BYPRODUCTS "${PROJECT_BINARY_DIR}/coretx-i6-core-probe-resource-report.txt"
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/report_firmware.py"
        "--elf=$<TARGET_FILE:coretx-i6-core-probe>"
        "--size=${CMAKE_SIZE}" "--nm=${CMAKE_NM}"
        "--stack-dir=${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/coretx-i6-core-probe.dir"
        "--output=${PROJECT_BINARY_DIR}/coretx-i6-core-probe-resource-report.txt"
        "--target=FS-i6 / KL16 / Cortex-M0+ / link-only core probe, NOT sender firmware"
    VERBATIM)

include(CTest)
if(BUILD_TESTING)
    add_test(NAME coretx_i6_core_link
        COMMAND Python3::Interpreter -B "${PROJECT_SOURCE_DIR}/tests/i6_core_link_test.py"
            "${CMAKE_CXX_COMPILER}")
endif()
