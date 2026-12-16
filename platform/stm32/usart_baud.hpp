// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdint>

namespace coretx::stm32 {

struct UsartBaud {
    std::uint32_t divisor;
    bool over8;

    [[nodiscard]] constexpr std::uint32_t brr() const noexcept {
        return over8 ? ((divisor & ~7U) << 1U) | (divisor & 7U) : divisor;
    }
};

[[nodiscard]] constexpr UsartBaud usart_baud(const std::uint32_t clock_hz,
                                            const std::uint32_t rate) noexcept {
    const auto divisor = (clock_hz + rate / 2U) / rate;
    return {divisor, divisor < 16U};
}

} // namespace coretx::stm32
