// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <stm32f407xx.h>
#include <cstddef>
#include <cstdint>

namespace coretx::stm32f4 {

template <typename Io>
void modify(const std::uintptr_t address, const std::uint32_t mask,
            const std::uint32_t value) noexcept {
    Io::write32(address, (Io::read32(address) & ~mask) | value);
}

template <typename Io>
[[nodiscard]] bool wait_for(const std::uintptr_t address, const std::uint32_t mask,
                            const std::uint32_t expected) noexcept {
    for (unsigned attempt = 0; attempt < 20'000; ++attempt) {
        if ((Io::read32(address) & mask) == expected) {
            return true;
        }
    }
    return false;
}

} // namespace coretx::stm32f4
