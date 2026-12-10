// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f2/registers.hpp"

namespace coretx::stm32f2 {

template <typename Io>
[[nodiscard]] bool wait_for(std::uintptr_t address, std::uint32_t mask,
                            std::uint32_t expected) noexcept {
    for (std::uint32_t attempt = 0; attempt < 100'000; ++attempt) {
        if ((Io::read32(address) & mask) == expected) {
            return true;
        }
    }
    return false;
}

template <typename Io> [[nodiscard]] bool initialize_hsi() noexcept {
    using registers::rcc;
    modify<Io>(rcc, 0, 1);
    if (!wait_for<Io>(rcc, 2, 2)) {
        return false;
    }
    modify<Io>(rcc + 8U, 3, 0);
    if (!wait_for<Io>(rcc + 8U, 0xCU, 0)) {
        return false;
    }
    // Only lower prescalers after switching away from the bootloader's PLL.
    modify<Io>(rcc + 8U, 0xFCF0, 0);
    modify<Io>(rcc, 1U << 24, 0);
    return true;
}

template <typename Io> void reset_peripherals() noexcept {
    using registers::rcc;
    // Preserve GPIO and the power latch while stopping inherited bus activity.
    Io::write32(rcc + 0x10U, (1U << 21) | (1U << 22));
    Io::write32(rcc + 0x10U, 0);
    constexpr auto apb1_reset = 0x1FFU | (3U << 14) | (0x7FU << 17) | (1U << 29);
    constexpr auto apb2_reset = 3U | (3U << 4) | (1U << 8) | (1U << 11) | (1U << 12) | (7U << 16);
    Io::write32(rcc + 0x20U, apb1_reset);
    Io::write32(rcc + 0x24U, apb2_reset);
    Io::write32(rcc + 0x20U, 0);
    Io::write32(rcc + 0x24U, 0);
    Io::write32(rcc + 0x40U, 0);
    Io::write32(rcc + 0x44U, 0);
}

} // namespace coretx::stm32f2
