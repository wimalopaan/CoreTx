# SPDX-License-Identifier: GPL-2.0-or-later
function(coretx_add_edgetx_sd_image target model)
    target_compile_definitions(${target} PRIVATE
        "$<$<COMPILE_LANGUAGE:ASM>:CORETX_EDGETX_MODEL=\"${model}\">")
    set(packager "${PROJECT_SOURCE_DIR}/tools/package_edgetx_sd.py")
    set(image "${PROJECT_BINARY_DIR}/${target}-edgetx-sd.bin")
    set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${packager}")
    add_custom_command(TARGET ${target} POST_BUILD
        BYPRODUCTS "${image}"
        COMMAND Python3::Interpreter -B "${packager}"
            "${PROJECT_BINARY_DIR}/${target}.bin" "${image}"
        VERBATIM)
endfunction()
