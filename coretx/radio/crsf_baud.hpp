// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/utility/time.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace coretx::crsf {

using literals::operator""_us;

struct CrsfBaud {
    std::uint32_t rate{};
    DurationUs period_us{};
};

inline constexpr std::array crsf_baudrates{
    CrsfBaud{115'200, 16'000_us},  CrsfBaud{400'000, 4'000_us},  CrsfBaud{416'666, 4'000_us},
    CrsfBaud{420'000, 4'000_us},   CrsfBaud{921'600, 2'000_us},  CrsfBaud{1'870'000, 2'000_us},
    CrsfBaud{3'750'000, 2'000_us}, CrsfBaud{5'250'000, 2'000_us}};
inline constexpr std::size_t crsf_default_baudrate_index = 1; // 400 kbaud RC-to-TX default.
inline constexpr std::size_t stm32_baudrate_count = 7; // Up to 3.75 Mbaud.

} // namespace coretx::crsf
