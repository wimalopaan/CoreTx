// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdint>

namespace coretx::kl16 {

namespace registers {
inline constexpr std::uintptr_t sopt2 = 0x40048004;
inline constexpr std::uintptr_t sopt5 = 0x40048010;
inline constexpr std::uintptr_t scgc4 = 0x40048034;
inline constexpr std::uintptr_t scgc5 = 0x40048038;
inline constexpr std::uintptr_t scgc6 = 0x4004803C;
inline constexpr std::uintptr_t scgc7 = 0x40048040;
inline constexpr std::uintptr_t clkdiv1 = 0x40048044;
inline constexpr std::uintptr_t uid_low = 0x40048060;
inline constexpr std::uintptr_t copc = 0x40048100;
inline constexpr std::uintptr_t mcg = 0x40064000;
inline constexpr std::uintptr_t adc = 0x4003B000;
inline constexpr std::uintptr_t pit = 0x40037000;
inline constexpr std::uintptr_t spi0 = 0x40076000;
inline constexpr std::uintptr_t systick = 0xE000E010;
inline constexpr std::uintptr_t vtor = 0xE000ED08;
inline constexpr std::uintptr_t nvic_enable = 0xE000E100;
inline constexpr std::uintptr_t nvic_disable = 0xE000E180;
inline constexpr std::uintptr_t nvic_clear = 0xE000E280;
} // namespace registers

enum class Port : std::uint8_t { a, b, c, d, e };

struct Pin {
    Port port;
    std::uint8_t index;
};

[[nodiscard]] constexpr std::uintptr_t gpio(const Port port) noexcept {
    return 0x400FF000U + static_cast<std::uintptr_t>(port) * 0x40U;
}

[[nodiscard]] constexpr std::uintptr_t pcr(const Pin pin) noexcept {
    return 0x40049000U + static_cast<std::uintptr_t>(pin.port) * 0x1000U +
           static_cast<std::uintptr_t>(pin.index) * 4U;
}

[[nodiscard]] constexpr std::uint32_t mask(const Pin pin) noexcept {
    return std::uint32_t{1} << pin.index;
}

template <typename Io> void drive(const Pin pin, const bool high) noexcept {
    Io::write32(gpio(pin.port) + (high ? 4U : 8U), mask(pin));
}

template <typename Io> void output(const Pin pin, const bool high) noexcept {
    // Load the inactive level before enabling the output or changing its mux.
    drive<Io>(pin, high);
    Io::write32(gpio(pin.port) + 0x14U, Io::read32(gpio(pin.port) + 0x14U) | mask(pin));
    Io::write32(pcr(pin), 0x100);
}

template <typename Io> void input(const Pin pin, const bool pull_up = false) noexcept {
    Io::write32(gpio(pin.port) + 0x14U, Io::read32(gpio(pin.port) + 0x14U) & ~mask(pin));
    Io::write32(pcr(pin), pull_up ? 0x103 : 0x100);
}

template <typename Io> [[nodiscard]] bool level(const Pin pin) noexcept {
    return (Io::read32(gpio(pin.port) + 0x10U) & mask(pin)) != 0;
}

} // namespace coretx::kl16
