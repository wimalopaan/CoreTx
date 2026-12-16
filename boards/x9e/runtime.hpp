// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/x9e/board.hpp"
#include "platform/stm32f4/runtime.hpp"

namespace coretx::firmware {
using Runtime = stm32f4::Runtime<x9e::Board<stm32f4::NativeIo>>;
} // namespace coretx::firmware
