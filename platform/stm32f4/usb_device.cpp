// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform/usb/device.hpp"
#if defined(CORETX_POCKET)
#include "boards/pocket/hardware.hpp"
#else
#include "boards/x9e/hardware.hpp"
#endif
#include "platform/stm32f4/native_io.hpp"

#include <tusb.h>

extern "C" void OTG_FS_IRQHandler() { tud_int_handler(0); }
extern "C" {
constinit std::uint32_t SystemCoreClock = coretx::stm32f4::core_clock_hz;
}

namespace coretx::firmware::usb {
bool initialize() noexcept {
    using namespace coretx::stm32f4;
#if defined(CORETX_POCKET)
    using Hardware = pocket::Hardware;
#else
    using Hardware = x9e::Hardware;
#endif
    configure<NativeIo>(Hardware::usb_vbus, 0);
    for (const auto pin : {Hardware::usb_dm, Hardware::usb_dp}) {
        alternate<NativeIo>(pin, 10);
        modify<NativeIo>(gpio(pin) + offsetof(GPIO_TypeDef, OSPEEDR), 0,
                         3U << (pin.number * 2U));
    }
    constexpr auto ahb2enr = RCC_BASE + offsetof(RCC_TypeDef, AHB2ENR);
    constexpr auto ahb2rstr = RCC_BASE + offsetof(RCC_TypeDef, AHB2RSTR);
    modify<NativeIo>(ahb2enr, 0, RCC_AHB2ENR_OTGFSEN);
    (void)NativeIo::read32(ahb2enr);
    modify<NativeIo>(ahb2rstr, 0, RCC_AHB2RSTR_OTGFSRST);
    modify<NativeIo>(ahb2rstr, RCC_AHB2RSTR_OTGFSRST, 0);
    NVIC_SetPriority(OTG_FS_IRQn, 3);
    if (!tusb_init()) {
        return false;
    }
    modify<NativeIo>(USB_OTG_FS_PERIPH_BASE + offsetof(USB_OTG_GlobalTypeDef, GCCFG),
                     USB_OTG_GCCFG_NOVBUSSENS | USB_OTG_GCCFG_VBUSASEN,
                     USB_OTG_GCCFG_VBUSBSEN);
    return true;
}
} // namespace coretx::firmware::usb
