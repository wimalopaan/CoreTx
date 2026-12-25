# SPDX-License-Identifier: GPL-2.0-or-later
find_program(EMCMAKE NAMES emcmake HINTS /usr/lib/emscripten REQUIRED)

set(site "${PROJECT_SOURCE_DIR}/build-web-site")
set(build_commands)
set(site_files)
foreach(asset index.html simulator.js simulator.css logo.png crsf.html crsf_config.js crsf_protocol.js)
    list(APPEND site_files "${PROJECT_SOURCE_DIR}/platform/web/${asset}")
endforeach()

foreach(board I6 I6X I6S T12 X9E POCKET)
    string(TOLOWER "${board}" profile)
    set(switch_labels OFF)
    if(CORETX_I6_SWITCH_LABELS AND board MATCHES "^I6[XS]$")
        set(switch_labels ON)
    endif()
    foreach(language DE EN)
        set(variant "${profile}")
        if(language STREQUAL "EN")
            string(APPEND variant "-en")
        endif()
        set(directory "${PROJECT_SOURCE_DIR}/build-web-${variant}")
        list(APPEND build_commands
            COMMAND "${EMCMAKE}" "${CMAKE_COMMAND}" -S "${PROJECT_SOURCE_DIR}" -B "${directory}"
                -G Ninja -DCORETX_WEB=ON "-DCORETX_BOARD=${board}"
                "-DCORETX_I6_SWITCH_LABELS=${switch_labels}"
                "-DCORETX_ALTERNATE_LABELS=${CORETX_ALTERNATE_LABELS}"
                "-DTRANSLATION=${language}" -DCMAKE_BUILD_TYPE=Release
            COMMAND "${CMAKE_COMMAND}" --build "${directory}" --parallel 2)
        foreach(extension js wasm json)
            list(APPEND site_files "${directory}/coretx-${variant}.${extension}")
        endforeach()
    endforeach()
endforeach()

add_custom_target(web-sim ALL
    ${build_commands}
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${site}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${site_files} "${site}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${site}/boards/i6"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${PROJECT_SOURCE_DIR}/boards/i6/i6-uart-pads.html" "${site}/boards/i6/"
    USES_TERMINAL
    VERBATIM)
