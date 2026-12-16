// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/pocket/board.hpp"
#include "platform/stm32f4/runtime.hpp"

namespace coretx::firmware {
using Runtime = stm32f4::Runtime<pocket::Board<stm32f4::NativeIo>>;
} // namespace coretx::firmware
