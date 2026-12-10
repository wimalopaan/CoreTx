# SPDX-License-Identifier: GPL-2.0-or-later
include(FetchContent)
enable_language(C)
# FatFs R0.16 mirror; the upstream ZIP returns HTTP 403 on GitHub Actions.
FetchContent_Declare(coretx_fatfs
    URL https://codeload.github.com/abbrev/fatfs/tar.gz/30ca13c62615df0d2e9104ab41256985b96590c1
    URL_HASH SHA256=4ff16c70cc6a01fce8009ac1609814908dd2f19ebd1c1b158a2d66aa422a5eda
    SOURCE_SUBDIR source)
FetchContent_MakeAvailable(coretx_fatfs)
add_library(coretx_t12_fatfs STATIC "${coretx_fatfs_SOURCE_DIR}/source/ff.c")
target_include_directories(coretx_t12_fatfs SYSTEM PUBLIC "${coretx_fatfs_SOURCE_DIR}/source")
