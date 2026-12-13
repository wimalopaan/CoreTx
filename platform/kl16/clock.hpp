// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/kl16/gpio.hpp"

namespace coretx::kl16 {

template <typename Io, Pin OscIn, Pin OscOut> struct Clock {
    [[nodiscard]] static bool initialize() noexcept {
        using namespace registers;
        Io::write32(copc, 0);
        // Enter external bypass before configuring the PLL.
        Io::write32(clkdiv1, SIM_CLKDIV1_OUTDIV1(15) | SIM_CLKDIV1_OUTDIV4(7));
        Io::write32(pcr(OscIn), 0);
        Io::write32(pcr(OscOut), 0);
        constexpr auto external_clock = MCG_S_CLKST(2);
        constexpr auto pll_clock = MCG_S_CLKST(3);
        constexpr auto reference = MCG_C1_FRDIV(3) | MCG_C1_IRCLKEN_MASK;
        Io::write8(mcg + offsetof(MCG_Type, C2), MCG_C2_RANGE0(2) | MCG_C2_EREFS0_MASK);
        Io::write8(mcg + offsetof(MCG_Type, C1), MCG_C1_CLKS(2) | reference);
        if (!clock_status(MCG_S_IREFST_MASK | MCG_S_CLKST_MASK | MCG_S_OSCINIT0_MASK,
                          external_clock | MCG_S_OSCINIT0_MASK))
            return false;
        Io::write8(mcg + offsetof(MCG_Type, C6), 0);
        if (!clock_status(MCG_S_PLLST_MASK, 0))
            return false;
        Io::write8(mcg + offsetof(MCG_Type, C5), MCG_C5_PRDIV0(1));
        Io::write8(mcg + offsetof(MCG_Type, C6), MCG_C6_PLLS_MASK);
        constexpr auto pll_locked = MCG_S_LOCK0_MASK | MCG_S_PLLST_MASK;
        if (!clock_status(pll_locked, pll_locked))
            return false;
        Io::write32(clkdiv1, SIM_CLKDIV1_OUTDIV1(1) | SIM_CLKDIV1_OUTDIV4(1));
        Io::write8(mcg + offsetof(MCG_Type, C1), reference);
        return clock_status(MCG_S_CLKST_MASK, pll_clock);
    }

  private:
    [[nodiscard]] static bool clock_status(const std::uint8_t mask,
                                           const std::uint8_t expected) noexcept {
        for (std::uint32_t attempt = 0; attempt < 1'000'000; ++attempt) {
            if ((Io::read8(MCG_BASE + offsetof(MCG_Type, S)) & mask) == expected)
                return true;
        }
        return false;
    }
};

} // namespace coretx::kl16
