# SPDX-License-Identifier: GPL-2.0-or-later
find_program(EMCMAKE NAMES emcmake HINTS /usr/lib/emscripten REQUIRED)

set(site "${PROJECT_SOURCE_DIR}/build-web-site")
set(build_commands)
set(site_files)
foreach(asset index.html simulator.js simulator.css logo.png)
    list(APPEND site_files "${PROJECT_SOURCE_DIR}/platform/web/${asset}")
endforeach()

foreach(board I6X I6S T12)
    string(TOLOWER "${board}" profile)
    foreach(language DE EN)
        set(variant "${profile}")
        if(language STREQUAL "EN")
            string(APPEND variant "-en")
        endif()
        set(directory "${PROJECT_SOURCE_DIR}/build-web-${variant}")
        list(APPEND build_commands
            COMMAND "${EMCMAKE}" "${CMAKE_COMMAND}" -S "${PROJECT_SOURCE_DIR}" -B "${directory}"
                -G Ninja -DCORETX_WEB=ON "-DCORETX_BOARD=${board}"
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
    USES_TERMINAL
    VERBATIM)
