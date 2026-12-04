// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform/stm32f072/usb/device.hpp"

#include <stm32f072xb.h>
#include <tusb.h>

#include <algorithm>
#include <array>

namespace {
constexpr std::array<std::uint8_t, 18> device_descriptor{18,   TUSB_DESC_DEVICE,
                                                         0x00, 0x02,
                                                         0xEF, 0x02,
                                                         0x01, 64,
                                                         0xFE, 0xCA,
                                                         0x01, 0x40,
                                                         0x00, 0x01,
                                                         1,    2,
                                                         0,    1};
constexpr std::uint8_t configuration_descriptor[]{
    TUD_CONFIG_DESCRIPTOR(1, 2, 0, TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN, 0, 100),
    TUD_CDC_DESCRIPTOR(0, 0, 0x81, 8, 0x02, 0x82, 64)};
std::array<std::uint16_t, 32> string_descriptor{};
} // namespace

extern "C" const std::uint8_t *tud_descriptor_device_cb() { return device_descriptor.data(); }
extern "C" const std::uint8_t *tud_descriptor_configuration_cb(std::uint8_t index) {
    return index == 0 ? configuration_descriptor : nullptr;
}
extern "C" const std::uint16_t *tud_descriptor_string_cb(std::uint8_t index, std::uint16_t) {
    if (index == 0) {
        string_descriptor[0] = 0x0304;
        string_descriptor[1] = 0x0409;
        return string_descriptor.data();
    }
    const char *text = index == 1 ? "CoreTX" : index == 2 ? "CoreTX USB test" : nullptr;
    if (text == nullptr)
        return nullptr;
    std::size_t count{};
    while ((text[count] != '\0') && (count < string_descriptor.size() - 1)) {
        string_descriptor[count + 1] = static_cast<std::uint16_t>(text[count]);
        ++count;
    }
    string_descriptor[0] = static_cast<std::uint16_t>(0x0300U | (2U * count + 2U));
    return string_descriptor.data();
}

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
void service() noexcept { tud_task(); }
bool connected() noexcept { return tud_cdc_connected(); }
std::size_t read(std::uint8_t *const bytes, const std::size_t size) noexcept {
    return tud_cdc_read(bytes, static_cast<std::uint32_t>(std::min(size, std::size_t{64})));
}
std::size_t write(const std::uint8_t *const bytes, const std::size_t size) noexcept {
    const auto count =
        tud_cdc_write(bytes, static_cast<std::uint32_t>(std::min(size, std::size_t{64})));
    (void)tud_cdc_write_flush();
    return count;
}
} // namespace coretx::firmware::usb
