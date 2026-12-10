// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform/usb/device.hpp"
#include "boards/t12/hardware.hpp"
#include "platform/stm32f2/clock.hpp"

#include <stm32f205xx.h>
#include <tusb.h>

namespace {
struct Io {
    static std::uint32_t read32(const std::uintptr_t address) noexcept {
        return *reinterpret_cast<volatile std::uint32_t*>(address);
    }
    static void write32(const std::uintptr_t address, const std::uint32_t value) noexcept {
        *reinterpret_cast<volatile std::uint32_t*>(address) = value;
    }
};
} // namespace

extern "C" void OTG_FS_IRQHandler() { tud_int_handler(0); }
extern "C" {
constinit std::uint32_t SystemCoreClock = 16'000'000;
}

namespace coretx::firmware::usb {
bool initialize() noexcept {
    using namespace coretx::stm32f2;
    constexpr auto hse_ready = 1U << 17U, pll_ready = 1U << 25U;
    modify<Io>(registers::rcc, 1U << 24U, 0);
    if (!wait_for<Io>(registers::rcc, pll_ready, 0)) {
        return false;
    }
    modify<Io>(registers::rcc, 0, 1U << 16U);
    if (!wait_for<Io>(registers::rcc, hse_ready, hse_ready)) {
        return false;
    }
    // Keep SYSCLK on HSI. Only USB uses the 12 MHz crystal via PLLQ (192 / 4).
    Io::write32(registers::rcc + 4U,
                t12::hse_mhz | (192U << 6U) | (1U << 16U) | (1U << 22U) | (4U << 24U));
    modify<Io>(registers::rcc, 0, 1U << 24U);
    if (!wait_for<Io>(registers::rcc, pll_ready, pll_ready)) {
        return false;
    }
    for (const auto pin : {t12::usb_dm, t12::usb_dp}) {
        const auto shift = pin.number * 2U;
        const auto af_shift = (pin.number - 8U) * 4U;
        modify<Io>(gpio(pin) + 4U, 1U << pin.number, 0);
        modify<Io>(gpio(pin) + 8U, 3U << shift, 3U << shift);
        modify<Io>(gpio(pin) + 0xCU, 3U << shift, 0);
        modify<Io>(gpio(pin) + 0x24U, 15U << af_shift, 10U << af_shift);
        mode<Io>(pin, 2);
    }
    mode<Io>(t12::usb_vbus, 0);
    modify<Io>(gpio(t12::usb_vbus) + 0xCU, 3U << (t12::usb_vbus.number * 2U), 0);
    constexpr auto otg_clock = 1U << 7U;
    modify<Io>(registers::rcc + 0x34U, 0, otg_clock);
    static_cast<void>(Io::read32(registers::rcc + 0x34U));
    modify<Io>(registers::rcc + 0x14U, 0, otg_clock);
    modify<Io>(registers::rcc + 0x14U, otg_clock, 0);
    NVIC_SetPriority(OTG_FS_IRQn, 3);
    if (!tusb_init()) {
        return false;
    }
    modify<Io>(USB_OTG_FS_PERIPH_BASE + 0x38U, USB_OTG_GCCFG_NOVBUSSENS | USB_OTG_GCCFG_VBUSASEN,
               USB_OTG_GCCFG_VBUSBSEN);
    return true;
}
} // namespace coretx::firmware::usb
