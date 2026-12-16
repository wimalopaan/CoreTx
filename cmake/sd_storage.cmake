# SPDX-License-Identifier: GPL-2.0-or-later
include(FetchContent)
enable_language(C)
# FatFs R0.16 mirror; the upstream ZIP returns HTTP 403 on GitHub Actions.
FetchContent_Declare(coretx_fatfs
    URL https://codeload.github.com/abbrev/fatfs/tar.gz/30ca13c62615df0d2e9104ab41256985b96590c1
    URL_HASH SHA256=4ff16c70cc6a01fce8009ac1609814908dd2f19ebd1c1b158a2d66aa422a5eda
    SOURCE_SUBDIR source)
FetchContent_MakeAvailable(coretx_fatfs)
add_library(coretx_sd_fatfs STATIC "${coretx_fatfs_SOURCE_DIR}/source/ff.c")
target_include_directories(coretx_sd_fatfs SYSTEM PUBLIC "${coretx_fatfs_SOURCE_DIR}/source")

function(coretx_enable_sd_storage target)
    target_compile_options(coretx_sd_fatfs PRIVATE -ffreestanding -ffunction-sections -fdata-sections)
    target_sources(${target} PRIVATE boards/common/sd_disk.cpp boards/common/sd_storage.cpp)
    target_compile_definitions(${target} PRIVATE CORETX_SD_STORAGE=1)
    target_link_libraries(${target} PRIVATE coretx_sd_fatfs)
endfunction()
