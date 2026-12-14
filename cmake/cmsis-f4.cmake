# SPDX-License-Identifier: GPL-2.0-or-later
include(FetchContent)
file(MAKE_DIRECTORY "${PROJECT_SOURCE_DIR}/deps")
file(LOCK "${PROJECT_SOURCE_DIR}/deps/cmsis.lock" GUARD FILE TIMEOUT 600)

set(cmsis_core_dir "${PROJECT_SOURCE_DIR}/deps/cmsis-core-2b7495b8535bdcb306dac29b9ded4cfb679d7e5c")
set(cmsis_f4_dir "${PROJECT_SOURCE_DIR}/deps/cmsis-f4-b364e5ad14523994ebb30f9e854a7c28537b0c28")
if(EXISTS "${cmsis_core_dir}/CMSIS/Core/Include/core_cm4.h")
    set(FETCHCONTENT_SOURCE_DIR_CORETX_CMSIS_CORE "${cmsis_core_dir}")
endif()
if(EXISTS "${cmsis_f4_dir}/Include/stm32f407xx.h")
    set(FETCHCONTENT_SOURCE_DIR_CORETX_CMSIS_F4 "${cmsis_f4_dir}")
endif()
FetchContent_Declare(coretx_cmsis_core
    SOURCE_DIR "${cmsis_core_dir}"
    URL https://codeload.github.com/ARM-software/CMSIS_5/tar.gz/2b7495b8535bdcb306dac29b9ded4cfb679d7e5c
    URL_HASH SHA256=9f7f0080795b1635b82d9f7b084d37011866cd78365749997391ba0f9602f9fe
    SOURCE_SUBDIR CMSIS/Core/Include)
FetchContent_Declare(coretx_cmsis_f4
    SOURCE_DIR "${cmsis_f4_dir}"
    URL https://codeload.github.com/STMicroelectronics/cmsis-device-f4/tar.gz/b364e5ad14523994ebb30f9e854a7c28537b0c28
    URL_HASH SHA256=87158cf73f0787726c909c9e1f1eebb566befc742ba29410dc1fc14146d9a97d
    SOURCE_SUBDIR Include)
FetchContent_MakeAvailable(coretx_cmsis_core coretx_cmsis_f4)

add_library(coretx_stm32f407_cmsis INTERFACE)
target_include_directories(coretx_stm32f407_cmsis SYSTEM INTERFACE
    "${coretx_cmsis_core_SOURCE_DIR}/CMSIS/Core/Include"
    "${coretx_cmsis_f4_SOURCE_DIR}/Include")
target_compile_definitions(coretx_stm32f407_cmsis INTERFACE STM32F407xx)
