// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/interrupt_vectors.h"

#include <stm32f407xx.h>
#include <cstddef>
#include <cstdint>

namespace coretx::stm32f4 {

static_assert(CORETX_F407_RCC_AHB1ENR == RCC_BASE + offsetof(RCC_TypeDef, AHB1ENR));
static_assert(CORETX_F407_CCMDATARAMEN == RCC_AHB1ENR_CCMDATARAMEN);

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
