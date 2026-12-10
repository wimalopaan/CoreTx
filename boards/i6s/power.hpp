// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/power_button.hpp"
#include "boards/i6s/hardware.hpp"
#include "platform/stm32f072/clock.hpp"

namespace coretx::firmware::i6s {

using stm32f072::cpu_hz;
using stm32f072::HardwareError;
using stm32f072::ready_timeout;
using stm32f072::timer_hz;
using stm32f072::wait_for;

using firmware::PowerButton;

template <typename Io, typename Assignment = Hardware>
constexpr void initialize_power_button() noexcept {
    constexpr auto pin = Assignment::power_button;
    Io::write(stm32f072::Rcc::ahbenr, Io::read(stm32f072::Rcc::ahbenr) | gpio_clock(pin));
    (void)Io::read(stm32f072::Rcc::ahbenr);
    configure_input<Io>(pin);
}

template <typename Io, typename Assignment = Hardware>
[[nodiscard]] constexpr bool power_button_pressed() noexcept {
    constexpr auto pin = Assignment::power_button;
    return (Io::read(stm32f072::Gpio::idr(pin.port)) & (std::uint32_t{1} << pin.index)) == 0;
}

template <typename Io, typename Assignment = Hardware>
constexpr void set_power_leds(const bool on) noexcept {
    for (const auto pin : Assignment::power_leds) {
        drive<Io>(pin, on);
    }
}

template <typename Io, typename Assignment = Hardware>
constexpr void initialize_power_leds() noexcept {
    Io::write(stm32f072::Rcc::ahbenr,
              Io::read(stm32f072::Rcc::ahbenr) | gpio_clocks(Assignment::power_leds));
    (void)Io::read(stm32f072::Rcc::ahbenr);
    set_power_leds<Io, Assignment>(true);
    for (const auto pin : Assignment::power_leds) {
        configure<Io>(pin, false);
    }
}

template <typename Io, typename Assignment = Hardware> constexpr void release_power() noexcept {
    set_power_leds<Io, Assignment>(false);
    drive<Io>(Assignment::hold_power, false);
}

template <typename Io, typename Assignment = Hardware>
constexpr void hold_power(const bool enabled = true) noexcept {
    constexpr auto pin = Assignment::hold_power;
    Io::write(stm32f072::Rcc::ahbenr, Io::read(stm32f072::Rcc::ahbenr) | gpio_clock(pin));
    (void)Io::read(stm32f072::Rcc::ahbenr);
    // Load the latch level before enabling its output driver.
    drive<Io>(pin, enabled);
    Io::write(stm32f072::Gpio::otyper(pin.port),
              Io::read(stm32f072::Gpio::otyper(pin.port)) &
                  ~(std::uint32_t{GPIO_OTYPER_OT_0} << pin.index));
    Io::write(stm32f072::Gpio::moder(pin.port),
              (Io::read(stm32f072::Gpio::moder(pin.port)) &
               ~(std::uint32_t{GPIO_MODER_MODER0} << (2U * pin.index))) |
                  (std::uint32_t{GPIO_MODER_MODER0_0} << (2U * pin.index)));
}

template <typename Io>
[[nodiscard]] constexpr HardwareError
initialize(const std::uint32_t attempts = ready_timeout) noexcept {
    hold_power<Io>();
    return coretx::firmware::Clock<Io>::initialize(attempts);
}

} // namespace coretx::firmware::i6s
