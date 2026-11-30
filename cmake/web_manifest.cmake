# SPDX-License-Identifier: GPL-2.0-or-later
file(SHA256 "${CORETX_WEB_BASE}.js" javascript)
file(SHA256 "${CORETX_WEB_BASE}.wasm" wasm)
file(SHA256 "${CORETX_WEB_UI}" ui)
file(WRITE "${CORETX_WEB_BASE}.json"
    "{\"javascript\":\"${javascript}\",\"wasm\":\"${wasm}\",\"ui\":\"${ui}\"}\n")
