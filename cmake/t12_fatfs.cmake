# SPDX-License-Identifier: GPL-2.0-or-later
include(FetchContent)
enable_language(C)
FetchContent_Declare(coretx_fatfs
    URL https://elm-chan.org/fsw/ff/arc/ff16.zip
    URL_HASH SHA256=99f7dc1f7e095356e4a9e3dbe29959090d8b948afe2bbc5441e52fdf4b85449e
    SOURCE_SUBDIR source)
FetchContent_MakeAvailable(coretx_fatfs)
add_library(coretx_t12_fatfs STATIC "${coretx_fatfs_SOURCE_DIR}/source/ff.c")
target_include_directories(coretx_t12_fatfs SYSTEM PUBLIC "${coretx_fatfs_SOURCE_DIR}/source")
