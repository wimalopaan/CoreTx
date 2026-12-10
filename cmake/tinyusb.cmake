# SPDX-License-Identifier: GPL-2.0-or-later
include(FetchContent)

file(MAKE_DIRECTORY "${PROJECT_SOURCE_DIR}/deps")
file(LOCK "${PROJECT_SOURCE_DIR}/deps/tinyusb.lock" GUARD FILE TIMEOUT 600)
set(tinyusb_dir "${PROJECT_SOURCE_DIR}/deps/tinyusb-0.18.0")
if(EXISTS "${tinyusb_dir}/src/tusb.h")
    set(FETCHCONTENT_SOURCE_DIR_CORETX_TINYUSB "${tinyusb_dir}")
endif()
FetchContent_Declare(coretx_tinyusb
    SOURCE_DIR "${tinyusb_dir}"
    URL https://codeload.github.com/hathach/tinyusb/tar.gz/refs/tags/0.18.0
    URL_HASH SHA256=e7fa1bd723213749a0362c79eaccc99e84c8adea8f0a63588c4e4812608b7aa9
    SOURCE_SUBDIR coretx-no-cmake
)
FetchContent_MakeAvailable(coretx_tinyusb)

if(CORETX_T12)
    set(cmsis_f2_dir "${PROJECT_SOURCE_DIR}/deps/cmsis-f2-30e6e50fb0bfc4456a468d74fc87b36465abaa5b")
    if(EXISTS "${cmsis_f2_dir}/Include/stm32f205xx.h")
        set(FETCHCONTENT_SOURCE_DIR_CORETX_CMSIS_F2 "${cmsis_f2_dir}")
    endif()
    FetchContent_Declare(coretx_cmsis_f2
        SOURCE_DIR "${cmsis_f2_dir}"
        URL https://codeload.github.com/STMicroelectronics/cmsis-device-f2/tar.gz/30e6e50fb0bfc4456a468d74fc87b36465abaa5b
        URL_HASH SHA256=212bc22b7831baee01bcae4a2e6ed356578d864acd08382ff78d9848a1567448
        SOURCE_SUBDIR Include)
    FetchContent_MakeAvailable(coretx_cmsis_f2)
    set(usb_driver
        "${coretx_tinyusb_SOURCE_DIR}/src/portable/synopsys/dwc2/dcd_dwc2.c"
        "${coretx_tinyusb_SOURCE_DIR}/src/portable/synopsys/dwc2/dwc2_common.c")
else()
    set(usb_driver "${coretx_tinyusb_SOURCE_DIR}/src/portable/st/stm32_fsdev/dcd_stm32_fsdev.c")
endif()

add_library(coretx_usb_stack STATIC
    "${coretx_tinyusb_SOURCE_DIR}/src/tusb.c"
    "${coretx_tinyusb_SOURCE_DIR}/src/common/tusb_fifo.c"
    "${coretx_tinyusb_SOURCE_DIR}/src/device/usbd.c"
    "${coretx_tinyusb_SOURCE_DIR}/src/device/usbd_control.c"
    "${coretx_tinyusb_SOURCE_DIR}/src/class/cdc/cdc_device.c"
    ${usb_driver}
)
target_include_directories(coretx_usb_stack PUBLIC "${PROJECT_SOURCE_DIR}/platform/usb")
target_include_directories(coretx_usb_stack SYSTEM PUBLIC "${coretx_tinyusb_SOURCE_DIR}/src")
if(CORETX_T12)
    target_include_directories(coretx_usb_stack SYSTEM PUBLIC
        "${coretx_cmsis_f2_SOURCE_DIR}/Include" "${coretx_cmsis_core_SOURCE_DIR}/CMSIS/Core/Include")
    target_compile_definitions(coretx_usb_stack PUBLIC CFG_TUSB_MCU=OPT_MCU_STM32F2 STM32F205xx)
else()
    target_link_libraries(coretx_usb_stack PRIVATE coretx_stm32f072_cmsis)
    target_compile_definitions(coretx_usb_stack PUBLIC CFG_TUSB_MCU=OPT_MCU_STM32F0 STM32F072xB)
endif()
target_compile_options(coretx_usb_stack PRIVATE -Os -flto -ffunction-sections -fdata-sections)
