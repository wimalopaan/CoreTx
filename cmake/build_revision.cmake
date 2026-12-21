# SPDX-License-Identifier: GPL-2.0-or-later
set(revision "--")
if(GIT_EXECUTABLE AND EXISTS "${SOURCE_DIR}/.git")
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${SOURCE_DIR}" rev-parse --verify HEAD
        RESULT_VARIABLE head_result OUTPUT_VARIABLE head OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET)
    if(head_result STREQUAL "0" AND head MATCHES "^[0-9a-f]+$")
        execute_process(COMMAND "${GIT_EXECUTABLE}" --no-optional-locks -C "${SOURCE_DIR}" status
            --porcelain=v1 --untracked-files=no
            RESULT_VARIABLE status_result OUTPUT_VARIABLE status)
        if(status_result STREQUAL "0")
            string(SUBSTRING "${head}" 0 7 revision)
            if(NOT status STREQUAL "")
                string(APPEND revision "*")
            endif()
        else()
            message(WARNING "Could not determine Git worktree status for the firmware revision")
        endif()
    endif()
endif()
file(CONFIGURE OUTPUT "${OUTPUT}" CONTENT [=[
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace coretx::firmware {
inline constexpr char build_revision[] = "@revision@";
}
]=] @ONLY)
