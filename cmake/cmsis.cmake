include(FetchContent)

# Serialize the first download when several build directories are configured.
file(MAKE_DIRECTORY "${PROJECT_SOURCE_DIR}/deps")
file(LOCK "${PROJECT_SOURCE_DIR}/deps/cmsis.lock" GUARD FILE TIMEOUT 600)

set(cmsis_core_dir "${PROJECT_SOURCE_DIR}/deps/cmsis-core-2b7495b8535bdcb306dac29b9ded4cfb679d7e5c")
set(cmsis_f0_dir "${PROJECT_SOURCE_DIR}/deps/cmsis-f0-f6fbbfcdc80797779a7a1eec87f1002516ef0483")
if(EXISTS "${cmsis_core_dir}/CMSIS/Core/Include/core_cm0.h")
    set(FETCHCONTENT_SOURCE_DIR_CORETX_CMSIS_CORE "${cmsis_core_dir}")
endif()

# CMSIS-Core 5.9.0 supports native register mocks without Arm-only ACLE headers.
# Device dependencies are pinned to verified archives.
FetchContent_Declare(coretx_cmsis_core
    SOURCE_DIR "${cmsis_core_dir}"
    URL https://codeload.github.com/ARM-software/CMSIS_5/tar.gz/2b7495b8535bdcb306dac29b9ded4cfb679d7e5c
    URL_HASH SHA256=9f7f0080795b1635b82d9f7b084d37011866cd78365749997391ba0f9602f9fe
    SOURCE_SUBDIR CMSIS/Core/Include
)
FetchContent_MakeAvailable(coretx_cmsis_core)

if(NOT CORETX_T12 AND NOT CORETX_I6_SENDER)
    if(EXISTS "${cmsis_f0_dir}/Include/stm32f072xb.h")
        set(FETCHCONTENT_SOURCE_DIR_CORETX_CMSIS_F0 "${cmsis_f0_dir}")
    endif()
    FetchContent_Declare(coretx_cmsis_f0
        SOURCE_DIR "${cmsis_f0_dir}"
        URL https://codeload.github.com/STMicroelectronics/cmsis-device-f0/tar.gz/f6fbbfcdc80797779a7a1eec87f1002516ef0483
        URL_HASH SHA256=cb8744632efce52c93b575af4dec46b135b47363c01be7ff325ae12e0b879dad
        SOURCE_SUBDIR Include)
    FetchContent_MakeAvailable(coretx_cmsis_f0)
    add_library(coretx_stm32f072_cmsis INTERFACE)
    target_include_directories(coretx_stm32f072_cmsis SYSTEM INTERFACE
        "${coretx_cmsis_core_SOURCE_DIR}/CMSIS/Core/Include"
        "${coretx_cmsis_f0_SOURCE_DIR}/Include")
endif()

if(CORETX_T12 OR (NOT CMAKE_CROSSCOMPILING AND BUILD_TESTING))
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
    add_library(coretx_stm32f205_cmsis INTERFACE)
    target_include_directories(coretx_stm32f205_cmsis SYSTEM INTERFACE
        "${coretx_cmsis_core_SOURCE_DIR}/CMSIS/Core/Include"
        "${coretx_cmsis_f2_SOURCE_DIR}/Include")
endif()

if(CORETX_I6_SENDER OR (NOT CMAKE_CROSSCOMPILING AND BUILD_TESTING))
    set(cmsis_kl16_dir "${PROJECT_SOURCE_DIR}/deps/cmsis-kl16-1.15.1")
    if(NOT EXISTS "${cmsis_kl16_dir}/Device/Include/MKL16Z4.h" OR
       NOT EXISTS "${cmsis_kl16_dir}/Device/Include/system_MKL16Z4.h")
        set(cmsis_kl16_pack "${cmsis_kl16_dir}/Keil.Kinetis_KLxx_DFP.1.15.1.pack")
        file(MAKE_DIRECTORY "${cmsis_kl16_dir}")
        file(DOWNLOAD
            "https://www.keil.com/pack/Keil.Kinetis_KLxx_DFP.1.15.1.pack"
            "${cmsis_kl16_pack}"
            EXPECTED_HASH SHA256=ef1c5d86c52c22806cfb56c9b97a647ff125ec8fed8ccd1a276f114d43d571ef
            TIMEOUT 600 TLS_VERIFY ON)
        file(ARCHIVE_EXTRACT INPUT "${cmsis_kl16_pack}" DESTINATION "${cmsis_kl16_dir}"
            PATTERNS "Device/Include/MKL16Z4.h" "Device/Include/system_MKL16Z4.h")
        file(REMOVE "${cmsis_kl16_pack}")
    endif()
    add_library(coretx_kl16_cmsis INTERFACE)
    target_include_directories(coretx_kl16_cmsis SYSTEM INTERFACE
        "${coretx_cmsis_core_SOURCE_DIR}/CMSIS/Core/Include"
        "${cmsis_kl16_dir}/Device/Include")
endif()
