// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform/usb/device.hpp"
#include "boards/t12/hardware.hpp"
#include "platform/stm32f2/clock.hpp"
#include "platform/stm32f2/gpio.hpp"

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
    constexpr auto rcc_cr = RCC_BASE + offsetof(RCC_TypeDef, CR);
    modify<Io>(rcc_cr, RCC_CR_PLLON, 0);
    if (!wait_for<Io>(rcc_cr, RCC_CR_PLLRDY, 0)) {
        return false;
    }
    modify<Io>(rcc_cr, 0, RCC_CR_HSEON);
    if (!wait_for<Io>(rcc_cr, RCC_CR_HSERDY, RCC_CR_HSERDY)) {
        return false;
    }
    // Keep SYSCLK on HSI. Only USB uses the 12 MHz crystal via PLLQ (192 / 4).
    Io::write32(RCC_BASE + offsetof(RCC_TypeDef, PLLCFGR),
                (t12::hse_mhz << RCC_PLLCFGR_PLLM_Pos) | (192U << RCC_PLLCFGR_PLLN_Pos) |
                    (1U << RCC_PLLCFGR_PLLP_Pos) | RCC_PLLCFGR_PLLSRC_HSE |
                    (4U << RCC_PLLCFGR_PLLQ_Pos));
    modify<Io>(rcc_cr, 0, RCC_CR_PLLON);
    if (!wait_for<Io>(rcc_cr, RCC_CR_PLLRDY, RCC_CR_PLLRDY)) {
        return false;
    }
    using namespace registers;
    constexpr auto usb_alternate_function = 10U;
    for (const auto pin : {t12::usb_dm, t12::usb_dp}) {
        const auto shift = pin.number * 2U;
        const auto af_shift = (pin.number - 8U) * 4U;
        modify<Io>(gpio(pin) + gpio_otyper, GPIO_OTYPER_OT0 << pin.number, 0);
        const auto high_speed = GPIO_OSPEEDR_OSPEED0 << shift;
        modify<Io>(gpio(pin) + gpio_ospeedr, high_speed, high_speed);
        modify<Io>(gpio(pin) + gpio_pupdr, GPIO_PUPDR_PUPD0 << shift, 0);
        modify<Io>(gpio(pin) + gpio_afrh, GPIO_AFRH_AFSEL8 << af_shift,
                   usb_alternate_function << af_shift);
        mode<Io>(pin, GPIO_MODER_MODER0_1);
    }
    mode<Io>(t12::usb_vbus, 0);
    modify<Io>(gpio(t12::usb_vbus) + gpio_pupdr, GPIO_PUPDR_PUPD0 << (t12::usb_vbus.number * 2U), 0);
    constexpr auto ahb2enr = RCC_BASE + offsetof(RCC_TypeDef, AHB2ENR);
    constexpr auto ahb2rstr = RCC_BASE + offsetof(RCC_TypeDef, AHB2RSTR);
    modify<Io>(ahb2enr, 0, RCC_AHB2ENR_OTGFSEN);
    static_cast<void>(Io::read32(ahb2enr));
    modify<Io>(ahb2rstr, 0, RCC_AHB2RSTR_OTGFSRST);
    modify<Io>(ahb2rstr, RCC_AHB2RSTR_OTGFSRST, 0);
    NVIC_SetPriority(OTG_FS_IRQn, 3);
    if (!tusb_init()) {
        return false;
    }
    modify<Io>(USB_OTG_FS_PERIPH_BASE + offsetof(USB_OTG_GlobalTypeDef, GCCFG),
               USB_OTG_GCCFG_NOVBUSSENS | USB_OTG_GCCFG_VBUSASEN,
               USB_OTG_GCCFG_VBUSBSEN);
    return true;
}
} // namespace coretx::firmware::usb
