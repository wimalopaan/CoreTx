# SPDX-License-Identifier: GPL-2.0-or-later
if(NOT DEFINED CORETX_STACK_DIR OR NOT IS_DIRECTORY "${CORETX_STACK_DIR}")
    message(FATAL_ERROR "CORETX_STACK_DIR must name the target's existing object directory")
endif()
file(GLOB frames "${CORETX_STACK_DIR}/*.ltrans*.su")
if(frames)
    file(REMOVE ${frames})
endif()
