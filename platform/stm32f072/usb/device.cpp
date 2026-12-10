// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform/usb/device.hpp"

#include <stm32f072xb.h>
#include <tusb.h>

extern "C" void USB_IRQHandler() { tud_int_handler(0); }

namespace coretx::firmware::usb {
bool initialize() noexcept {
    RCC->AHBENR |= RCC_AHBENR_GPIOAEN;
    (void)RCC->AHBENR;
    constexpr auto mask = (3U << 22U) | (3U << 24U);
    GPIOA->MODER = (GPIOA->MODER & ~mask) | (2U << 22U) | (2U << 24U);
    GPIOA->PUPDR &= ~mask;
    GPIOA->AFR[1] = (GPIOA->AFR[1] & ~((15U << 12U) | (15U << 16U))) | (2U << 12U) | (2U << 16U);
    RCC->CFGR3 |= RCC_CFGR3_USBSW_PLLCLK;
    RCC->APB1ENR |= RCC_APB1ENR_USBEN;
    (void)RCC->APB1ENR;
    NVIC_SetPriority(USB_IRQn, 3);
    return tusb_init();
}
} // namespace coretx::firmware::usb
