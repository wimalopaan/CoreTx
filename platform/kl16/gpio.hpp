// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/kl16/registers.hpp"

namespace coretx::kl16 {

enum class Port : std::uint8_t { a, b, c, d, e };

// Halfword alignment lets Cortex-M0+ load both fields without a bytewise copy.
struct alignas(std::uint16_t) Pin {
    Port port;
    std::uint8_t index;
};

[[nodiscard]] constexpr std::uintptr_t gpio(const Port port) noexcept {
    return PTA_BASE + static_cast<std::uintptr_t>(port) * (PTB_BASE - PTA_BASE);
}

[[nodiscard]] constexpr std::uintptr_t port_control(const Port port) noexcept {
    return PORTA_BASE + static_cast<std::uintptr_t>(port) * (PORTB_BASE - PORTA_BASE);
}
[[nodiscard]] constexpr std::uintptr_t pcr(const Pin pin) noexcept {
    return port_control(pin.port) + offsetof(PORT_Type, PCR) +
           static_cast<std::uintptr_t>(pin.index) * sizeof(PORT_Type::PCR[0]);
}

[[nodiscard]] constexpr std::uint32_t mask(const Pin pin) noexcept {
    return std::uint32_t{1} << pin.index;
}

template <typename Io> void drive(const Pin pin, const bool high) noexcept {
    Io::write32(gpio(pin.port) + (high ? registers::gpio_set : registers::gpio_clear), mask(pin));
}

template <typename Io> void output(const Pin pin, const bool high) noexcept {
    // Load the inactive level before enabling the output or changing its mux.
    drive<Io>(pin, high);
    const auto direction = gpio(pin.port) + registers::gpio_direction;
    Io::write32(direction, Io::read32(direction) | mask(pin));
    Io::write32(pcr(pin), PORT_PCR_MUX(1));
}

template <typename Io> void input(const Pin pin, const bool pull_up = false) noexcept {
    const auto direction = gpio(pin.port) + registers::gpio_direction;
    Io::write32(direction, Io::read32(direction) & ~mask(pin));
    Io::write32(pcr(pin), pull_up ? PORT_PCR_MUX(1) | PORT_PCR_PE_MASK | PORT_PCR_PS_MASK
                                : PORT_PCR_MUX(1));
}

template <typename Io> [[nodiscard]] bool level(const Pin pin) noexcept {
    return (Io::read32(gpio(pin.port) + registers::gpio_input) & mask(pin)) != 0;
}

} // namespace coretx::kl16
