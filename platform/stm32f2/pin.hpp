// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdint>

namespace coretx::stm32f2 {

enum class Port : std::uint8_t { a, b, c, d, e };
struct Pin {
    Port port;
    std::uint8_t number;
};

} // namespace coretx::stm32f2
