// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f4/registers.hpp"

namespace coretx::stm32f4 {

template <typename Io> struct Watchdog {
    static bool start() noexcept {
        Io::write32(key, 0xCCCC);
        Io::write32(key, 0x5555);
        Io::write32(IWDG_BASE + offsetof(IWDG_TypeDef, PR), 4U); // LSI / 64.
        Io::write32(IWDG_BASE + offsetof(IWDG_TypeDef, RLR), 999U);
        const auto ready = wait_for<Io>(IWDG_BASE + offsetof(IWDG_TypeDef, SR),
                                        IWDG_SR_PVU | IWDG_SR_RVU, 0);
        feed();
        return ready;
    }

    static void feed() noexcept { Io::write32(key, 0xAAAA); }

  private:
    inline static constexpr auto key = IWDG_BASE + offsetof(IWDG_TypeDef, KR);
};

} // namespace coretx::stm32f4
