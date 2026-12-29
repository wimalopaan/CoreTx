find_package(Python3 REQUIRED COMPONENTS Interpreter)

string(TOLOWER "${CORETX_BOARD}" board_name)
set(sender_sources common/main.cpp "${PROJECT_SOURCE_DIR}/platform/stm32f072/runtime.cpp")
set(runtime_header CORETX_RUNTIME_HEADER="platform/stm32f072/runtime.hpp")
# Without A7105, retain startup's Default_Handler aliases for the radio IRQs.
if(CORETX_A7105)
    list(APPEND sender_sources "${PROJECT_SOURCE_DIR}/platform/stm32f072/rf_interrupts.cpp")
endif()
set(firmware_targets)
foreach(language IN ITEMS en de)
    set(firmware "coretx-${board_name}-${language}")
    add_executable(${firmware} ${sender_sources}
        "${PROJECT_SOURCE_DIR}/platform/stm32f072/startup.S")
    target_compile_definitions(${firmware} PRIVATE ${runtime_header})
    if(CORETX_BOARD STREQUAL "I6X")
        target_compile_definitions(${firmware} PRIVATE
            CORETX_ADC_COHERENT_SNAPSHOTS=$<BOOL:${CORETX_ADC_COHERENT_SNAPSHOTS}>)
    endif()
    if(CORETX_A7105 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        # These passes expand the combined AFHDS 2A and CRSF sender past 128 KiB.
        set(size_options -fno-tree-dominator-opts -fno-tree-forwprop -fno-bit-tests)
        target_compile_options(${firmware} PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:${size_options}>")
        if(CORETX_BOARD STREQUAL "I6S" AND CORETX_LTO)
            target_link_options(${firmware} PRIVATE ${size_options})
        endif()
    endif()
    if(language STREQUAL "de")
        target_compile_definitions(${firmware} PRIVATE CORETX_LANGUAGE_DE)
    endif()
    if(CORETX_USB)
        target_sources(${firmware} PRIVATE "${PROJECT_SOURCE_DIR}/platform/stm32f072/usb/device.cpp"
            "${PROJECT_SOURCE_DIR}/platform/usb/device.cpp")
        target_link_libraries(${firmware} PRIVATE coretx_usb_stack)
        target_compile_definitions(${firmware} PRIVATE CORETX_USB=1)
    endif()
    if(CORETX_RAW_SERIAL)
        target_sources(${firmware} PRIVATE
            "${PROJECT_SOURCE_DIR}/platform/stm32f072/raw_serial.cpp")
        target_compile_definitions(${firmware} PRIVATE CORETX_RAW_SERIAL=1)
    endif()
    if(CORETX_USB OR CORETX_RAW_SERIAL)
        target_compile_definitions(${firmware} PRIVATE CORETX_MODEL_TRANSFER=1)
    endif()
    list(APPEND firmware_targets ${firmware})
endforeach()

add_executable(coretx-${board_name}-converter "${PROJECT_SOURCE_DIR}/platform/stm32f072/converter_main.cpp"
    "${PROJECT_SOURCE_DIR}/platform/stm32f072/startup.S")
set_property(TARGET coretx-${board_name}-converter PROPERTY CORETX_CONVERTER TRUE)
list(APPEND firmware_targets coretx-${board_name}-converter)

if(CORETX_BOARD STREQUAL "I6S")
    add_executable(coretx-i6s-touch-trace EXCLUDE_FROM_ALL ${sender_sources}
        "${PROJECT_SOURCE_DIR}/platform/stm32f072/startup.S")
    target_compile_definitions(coretx-i6s-touch-trace PRIVATE
        ${runtime_header} CORETX_I6S_TOUCH_TRACE=1)
    list(APPEND firmware_targets coretx-i6s-touch-trace)
    add_executable(coretx-i6s-touch-diagnostic EXCLUDE_FROM_ALL i6s/touch_diagnostic_main.cpp
        "${PROJECT_SOURCE_DIR}/platform/stm32f072/startup.S")
    list(APPEND firmware_targets coretx-i6s-touch-diagnostic)
    add_executable(coretx-i6s-measurement EXCLUDE_FROM_ALL i6s/measurement_main.cpp
        "${PROJECT_SOURCE_DIR}/platform/stm32f072/startup.S")
    list(APPEND firmware_targets coretx-i6s-measurement)
endif()

foreach(firmware IN LISTS firmware_targets)
    if(CORETX_I6_SWITCH_LABELS)
        target_compile_definitions(${firmware} PRIVATE
            CORETX_I6_SWITCH_LABELS=1 CORETX_SINGLE_MODEL_STORAGE=1)
    endif()
    set(stack_dir "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/${firmware}.dir")
    set(report_options)
    if(CORETX_LTO)
        set_property(TARGET ${firmware} PROPERTY INTERPROCEDURAL_OPTIMIZATION TRUE)
        target_link_options(${firmware} PRIVATE -fstack-usage -dumpdir "${stack_dir}/")
        add_custom_command(TARGET ${firmware} PRE_LINK
            COMMAND "${CMAKE_COMMAND}" "-DCORETX_STACK_DIR=${stack_dir}"
                -P "${PROJECT_SOURCE_DIR}/cmake/prepare_lto_stack.cmake"
            VERBATIM)
        list(APPEND report_options --lto)
    endif()
    set_target_properties(${firmware} PROPERTIES
        SUFFIX ".elf"
        RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}"
        CXX_SCAN_FOR_MODULES OFF
        LINK_DEPENDS "${PROJECT_SOURCE_DIR}/platform/stm32f072/flash.ld;${PROJECT_SOURCE_DIR}/tools/report_firmware.py;${PROJECT_SOURCE_DIR}/cmake/prepare_lto_stack.cmake"
    )
    target_compile_options(${firmware} PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:-ffreestanding>
        $<$<COMPILE_LANGUAGE:CXX>:-ffunction-sections>
        $<$<COMPILE_LANGUAGE:CXX>:-fdata-sections>
        $<$<COMPILE_LANGUAGE:CXX>:-fno-threadsafe-statics>
        $<$<COMPILE_LANGUAGE:CXX>:-fno-use-cxa-atexit>
        $<$<COMPILE_LANGUAGE:CXX>:-fno-unwind-tables>
        $<$<COMPILE_LANGUAGE:CXX>:-fno-asynchronous-unwind-tables>
        $<$<COMPILE_LANGUAGE:CXX>:-fstack-usage>
        $<$<COMPILE_LANGUAGE:CXX>:-g>
    )
    target_link_options(${firmware} PRIVATE
        -nostdlib
        "-T${PROJECT_SOURCE_DIR}/platform/stm32f072/flash.ld"
        -Wl,--gc-sections
        -Wl,--build-id=none
        -Wl,-z,noexecstack
        -Wl,--fatal-warnings
        "-Wl,-Map=${PROJECT_BINARY_DIR}/${firmware}.map"
        -Wl,--print-memory-usage
    )
    target_link_libraries(${firmware} PRIVATE coretx coretx_stm32f072_cmsis coretx_arm_runtime)

    add_custom_command(TARGET ${firmware} POST_BUILD
        BYPRODUCTS "${PROJECT_BINARY_DIR}/${firmware}.bin"
            "${PROJECT_BINARY_DIR}/${firmware}.hex"
            "${PROJECT_BINARY_DIR}/${firmware}-resource-report.txt"
        COMMAND "${CMAKE_OBJCOPY}" -O binary
            "$<TARGET_FILE:${firmware}>" "${PROJECT_BINARY_DIR}/${firmware}.bin"
        COMMAND "${CMAKE_OBJCOPY}" -O ihex
            "$<TARGET_FILE:${firmware}>" "${PROJECT_BINARY_DIR}/${firmware}.hex"
        COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/report_firmware.py"
            --elf "$<TARGET_FILE:${firmware}>"
            --size "${CMAKE_SIZE}" --nm "${CMAKE_NM}"
            --stack-dir "${stack_dir}" ${report_options}
            --output "${PROJECT_BINARY_DIR}/${firmware}-resource-report.txt"
        VERBATIM
    )
endforeach()
