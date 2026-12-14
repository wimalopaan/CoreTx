// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f4/registers.hpp"

namespace coretx::stm32f4 {

enum class Port : std::uint8_t { a, b, c, d, e, f, g };
struct Pin {
    Port port;
    std::uint8_t number;
};

[[nodiscard]] constexpr std::uintptr_t gpio(const Pin pin) noexcept {
    return GPIOA_BASE + (GPIOB_BASE - GPIOA_BASE) * static_cast<unsigned>(pin.port);
}

template <typename Io>
void configure(const Pin pin, const std::uint32_t mode, const std::uint32_t pull = 0) noexcept {
    constexpr auto clocks = RCC_BASE + offsetof(RCC_TypeDef, AHB1ENR);
    modify<Io>(clocks, 0, 1U << static_cast<unsigned>(pin.port));
    (void)Io::read32(clocks);
    const auto shift = pin.number * 2U;
    modify<Io>(gpio(pin) + offsetof(GPIO_TypeDef, PUPDR), 3U << shift, pull << shift);
    modify<Io>(gpio(pin) + offsetof(GPIO_TypeDef, MODER), 3U << shift, mode << shift);
}

template <typename Io> void drive(const Pin pin, const bool high) noexcept {
    Io::write32(gpio(pin) + offsetof(GPIO_TypeDef, BSRR), 1U << (pin.number + (high ? 0U : 16U)));
}

template <typename Io> void output(const Pin pin, const bool high) noexcept {
    constexpr auto clocks = RCC_BASE + offsetof(RCC_TypeDef, AHB1ENR);
    modify<Io>(clocks, 0, 1U << static_cast<unsigned>(pin.port));
    (void)Io::read32(clocks);
    drive<Io>(pin, high);
    modify<Io>(gpio(pin) + offsetof(GPIO_TypeDef, OTYPER), 1U << pin.number, 0);
    configure<Io>(pin, 1);
}

template <typename Io> void alternate(const Pin pin, const std::uint8_t function) noexcept {
    constexpr auto clocks = RCC_BASE + offsetof(RCC_TypeDef, AHB1ENR);
    modify<Io>(clocks, 0, 1U << static_cast<unsigned>(pin.port));
    (void)Io::read32(clocks);
    const auto shift = (pin.number % 8U) * 4U;
    const auto afr = gpio(pin) + offsetof(GPIO_TypeDef, AFR) + (pin.number / 8U) * 4U;
    modify<Io>(afr, 15U << shift, std::uint32_t{function} << shift);
    modify<Io>(gpio(pin) + offsetof(GPIO_TypeDef, OTYPER), 1U << pin.number, 0);
    const auto speed_shift = pin.number * 2U;
    modify<Io>(gpio(pin) + offsetof(GPIO_TypeDef, OSPEEDR), 3U << speed_shift, 2U << speed_shift);
    configure<Io>(pin, 2);
}

template <typename Io> [[nodiscard]] bool level(const Pin pin) noexcept {
    return (Io::read32(gpio(pin) + offsetof(GPIO_TypeDef, IDR)) & (1U << pin.number)) != 0;
}

} // namespace coretx::stm32f4
