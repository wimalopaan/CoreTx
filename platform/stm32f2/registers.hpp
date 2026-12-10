// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdint>

namespace coretx::stm32f2 {

enum class Port : std::uint8_t { a, b, c, d, e };
struct Pin {
    Port port;
    std::uint8_t number;
};

namespace registers {
inline constexpr std::uintptr_t rcc = 0x40023800;
inline constexpr std::uintptr_t adc1 = 0x40012000;
inline constexpr std::uintptr_t adc_common = 0x40012300;
inline constexpr std::uintptr_t spi2 = 0x40003800;
inline constexpr std::uintptr_t usart2 = 0x40004400;
inline constexpr std::uintptr_t systick = 0xE000E010;
} // namespace registers

[[nodiscard]] constexpr std::uintptr_t gpio(const Pin pin) noexcept {
    return 0x40020000U + static_cast<std::uintptr_t>(pin.port) * 0x400U;
}

template <typename Io>
void modify(const std::uintptr_t address, const std::uint32_t mask,
            const std::uint32_t value) noexcept {
    Io::write32(address, (Io::read32(address) & ~mask) | value);
}

template <typename Io> void drive(const Pin pin, const bool high) noexcept {
    Io::write32(gpio(pin) + 0x18U, 1U << (pin.number + (high ? 0U : 16U)));
}

template <typename Io> void mode(const Pin pin, const std::uint32_t value) noexcept {
    modify<Io>(gpio(pin), 3U << (pin.number * 2U), value << (pin.number * 2U));
}

template <typename Io> void output(const Pin pin, const bool high) noexcept {
    drive<Io>(pin, high);
    modify<Io>(gpio(pin) + 4U, 1U << pin.number, 0);
    modify<Io>(gpio(pin) + 8U, 3U << (pin.number * 2U), 0);
    modify<Io>(gpio(pin) + 0xCU, 3U << (pin.number * 2U), 0);
    mode<Io>(pin, 1);
}

template <typename Io> void input(const Pin pin) noexcept {
    mode<Io>(pin, 0);
    modify<Io>(gpio(pin) + 0xCU, 3U << (pin.number * 2U), 1U << (pin.number * 2U));
}

template <typename Io> [[nodiscard]] bool level(const Pin pin) noexcept {
    return (Io::read32(gpio(pin) + 0x10U) & (1U << pin.number)) != 0;
}

} // namespace coretx::stm32f2
