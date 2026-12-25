# SPDX-License-Identifier: GPL-2.0-or-later
include("${PROJECT_SOURCE_DIR}/cmake/cmsis.cmake")

set(CORETX_BOARD "I6X" CACHE STRING "Virtual transmitter: I6, I6X, I6S, T12, X9E or POCKET")
set_property(CACHE CORETX_BOARD PROPERTY STRINGS I6 I6X I6S T12 X9E POCKET)
if(NOT CORETX_BOARD MATCHES "^(I6|I6X|I6S|T12|X9E|POCKET)$")
    message(FATAL_ERROR "CORETX_BOARD must be I6, I6X, I6S, T12, X9E or POCKET")
endif()
if(CORETX_I6_SWITCH_LABELS AND NOT CORETX_BOARD MATCHES "^I6[XS]$")
    message(FATAL_ERROR "CORETX_I6_SWITCH_LABELS requires an FS-i6X or FS-i6S web profile")
endif()
string(TOLOWER "${CORETX_BOARD}" web_profile)
set(web_base "coretx-${web_profile}")
if(TRANSLATION STREQUAL "EN")
    string(APPEND web_base "-en")
endif()
add_executable(coretx_web platform/web/simulator.cpp)
target_compile_definitions(coretx_web PRIVATE CORETX_WEB_INPUT_HELP=1)
if(CORETX_I6_SWITCH_LABELS)
    target_compile_definitions(coretx_web PRIVATE CORETX_I6_SWITCH_LABELS=1)
endif()
if(CORETX_BOARD STREQUAL "I6")
    target_compile_definitions(coretx_web PRIVATE CORETX_MINIMAL_SENDER_UI=1 CORETX_LEGACY_RADIO=1
        CORETX_SINGLE_MODEL_STORAGE=1 CORETX_MODEL_TRANSFER=1 CORETX_I6_UART_TRANSFER=1)
elseif(CORETX_BOARD STREQUAL "T12")
    target_compile_definitions(coretx_web PRIVATE CORETX_T12=1)
elseif(CORETX_BOARD STREQUAL "X9E")
    target_compile_definitions(coretx_web PRIVATE CORETX_X9E=1)
elseif(CORETX_BOARD STREQUAL "POCKET")
    target_compile_definitions(coretx_web PRIVATE CORETX_POCKET=1)
endif()
target_link_libraries(coretx_web PRIVATE coretx coretx_stm32f072_cmsis)
set_target_properties(coretx_web PROPERTIES
    OUTPUT_NAME "${web_base}" SUFFIX ".js" CXX_SCAN_FOR_MODULES OFF)
target_link_options(coretx_web PRIVATE
    -sMODULARIZE=1
    -sEXPORT_ES6=1
    -sEXPORT_NAME=createCoreTX
    -sENVIRONMENT=web,node
    -sALLOW_MEMORY_GROWTH=1
    -sSTACK_SIZE=1048576
    "-sEXPORTED_FUNCTIONS=['_sim_version','_sim_init','_sim_step','_sim_analog_count','_sim_set_analog','_sim_set_switch','_sim_digital_inputs','_sim_hardware_state','_sim_hardware_buffer','_sim_hardware_apply','_sim_hardware_error','_sim_set_auxiliary','_sim_key','_sim_trim','_sim_touch','_sim_eeprom','_sim_model_buffer','_sim_model_slot','_sim_model_export','_sim_model_import','_sim_revision','_sim_busy','_sim_status','_sim_lcd','_sim_channels','_sim_error','_sim_output','_sim_crsf_buffer','_sim_crsf_connect','_sim_crsf_receive','_sim_crsf_transmit','_sim_crsf_received_frames','_sim_crsf_receive_errors','_sim_text_token','_sim_text_label','_sim_text_value','_sim_text_characters','_sim_text_limit','_sim_text_buffer','_sim_text_submit','_sim_text_error','_sim_input_token','_sim_input_kind','_sim_input_label','_sim_value_unit','_sim_value_current','_sim_value_minimum','_sim_value_maximum','_sim_value_step','_sim_value_decimals','_sim_value_option_count','_sim_value_option_label','_sim_value_option_value','_sim_value_submit','_sim_editor_state','_sim_editor_snapshot','_sim_editor_error','_sim_editor_begin','_sim_model_review','_sim_editor_review','_sim_editor_set','_sim_editor_action','_sim_editor_apply','_sim_editor_discard','_sim_template_buffer','_sim_template_capacity','_sim_template_export','_sim_template_load']"
    "-sEXPORTED_RUNTIME_METHODS=['HEAPU8','HEAP16','UTF8ToString']"
)
set_property(TARGET coretx_web APPEND PROPERTY LINK_DEPENDS
    "${PROJECT_SOURCE_DIR}/cmake/web_manifest.cmake"
    "${PROJECT_SOURCE_DIR}/platform/web/simulator.js")
add_custom_command(TARGET coretx_web POST_BUILD
    COMMAND "${CMAKE_COMMAND}"
        "-DCORETX_WEB_BASE=${CMAKE_CURRENT_BINARY_DIR}/${web_base}"
        "-DCORETX_WEB_UI=${PROJECT_SOURCE_DIR}/platform/web/simulator.js"
        -P "${PROJECT_SOURCE_DIR}/cmake/web_manifest.cmake"
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/${web_base}.json"
    VERBATIM)
foreach(asset index.html simulator.js simulator.css logo.png crsf.html crsf_config.js crsf_protocol.js)
    configure_file("${PROJECT_SOURCE_DIR}/platform/web/${asset}"
                   "${CMAKE_CURRENT_BINARY_DIR}/${asset}" COPYONLY)
endforeach()
