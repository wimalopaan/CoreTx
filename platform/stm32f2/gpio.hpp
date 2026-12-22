// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f2/pin.hpp"
#include "platform/stm32f2/registers.hpp"

#include <bit>

namespace coretx::stm32f2 {

[[nodiscard]] constexpr std::uintptr_t gpio(const Pin pin) noexcept {
    return GPIOA_BASE + static_cast<std::uintptr_t>(pin.port) * (GPIOB_BASE - GPIOA_BASE);
}

template <typename Io> void drive(const Pin pin, const bool high) noexcept {
    Io::write32(gpio(pin) + offsetof(GPIO_TypeDef, BSRR),
                GPIO_BSRR_BS0 << (pin.number + (high ? 0U : std::countr_zero(GPIO_BSRR_BR0))));
}

template <typename Io> void mode(const Pin pin, const std::uint32_t value) noexcept {
    modify<Io>(gpio(pin) + offsetof(GPIO_TypeDef, MODER),
               GPIO_MODER_MODER0_Msk << (pin.number * 2U), value << (pin.number * 2U));
}

template <typename Io> void output(const Pin pin, const bool high) noexcept {
    drive<Io>(pin, high);
    modify<Io>(gpio(pin) + registers::gpio_otyper, GPIO_OTYPER_OT0 << pin.number, 0);
    modify<Io>(gpio(pin) + registers::gpio_ospeedr, GPIO_OSPEEDR_OSPEED0 << (pin.number * 2U), 0);
    modify<Io>(gpio(pin) + registers::gpio_pupdr, GPIO_PUPDR_PUPD0 << (pin.number * 2U), 0);
    mode<Io>(pin, GPIO_MODER_MODER0_0);
}

template <typename Io> void input(const Pin pin) noexcept {
    mode<Io>(pin, 0);
    modify<Io>(gpio(pin) + registers::gpio_pupdr, GPIO_PUPDR_PUPD0 << (pin.number * 2U),
               GPIO_PUPDR_PUPD0_0 << (pin.number * 2U));
}

template <typename Io> void alternate(const Pin pin, const std::uint8_t function) noexcept {
    const auto base = gpio(pin);
    const auto shift = (pin.number % 8U) * 4U;
    modify<Io>(base + offsetof(GPIO_TypeDef, AFR) + (pin.number / 8U) * 4U,
               15U << shift, std::uint32_t{function} << shift);
    modify<Io>(base + registers::gpio_otyper, 1U << pin.number, 0);
    modify<Io>(base + registers::gpio_ospeedr, 3U << (pin.number * 2U), 2U << (pin.number * 2U));
    modify<Io>(base + registers::gpio_pupdr, 3U << (pin.number * 2U), 0);
    mode<Io>(pin, GPIO_MODER_MODER0_1);
}

template <typename Io> [[nodiscard]] bool level(const Pin pin) noexcept {
    return (Io::read32(gpio(pin) + offsetof(GPIO_TypeDef, IDR)) & (GPIO_IDR_ID0 << pin.number)) != 0;
}

} // namespace coretx::stm32f2
