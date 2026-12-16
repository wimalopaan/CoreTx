// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f2/clock.hpp"
#include "platform/stm32f2/gpio.hpp"
#include "platform/stm32/crsf_half_duplex.hpp"

namespace coretx::stm32f2 {

template <typename Io, typename Pins> struct CrsfBay {
    static constexpr auto uart_clock_hz = stm32::apb1_clock_hz;
    // The bit-banged LCD can occupy the main loop for several milliseconds.
    static constexpr std::uint32_t ring_size = 2'048;
    static constexpr bool fail_on_invalid_baud = true;
    static constexpr bool reserve_tx_wire_time = false;
    static constexpr bool wait_for_rx_quiet = false;
    static constexpr bool send_multiswitch = false;
    static constexpr bool discard_on_uart_error = true;

    static void power_off() noexcept {
        direction(false);
        drive<Io>(Pins::power, !Pins::active_high);
        for (const auto pin : {Pins::tx, Pins::rx}) {
            mode<Io>(pin, GPIO_MODER_MODER0_Msk);
        }
    }
    static void alternate() noexcept {
        for (const auto pin : {Pins::tx, Pins::rx}) {
            const auto shift = pin.number * 4U;
            modify<Io>(gpio(pin) + registers::gpio_afrl, GPIO_AFRL_AFSEL0 << shift, 7U << shift);
            modify<Io>(gpio(pin) + registers::gpio_pupdr, GPIO_PUPDR_PUPD0 << (pin.number * 2U), 0);
            const auto speed = pin.number * 2U;
            modify<Io>(gpio(pin) + registers::gpio_ospeedr, 3U << speed, 2U << speed);
            mode<Io>(pin, GPIO_MODER_MODER0_1);
        }
        output<Io>(Pins::direction, false);
    }
    static void power_on() noexcept { drive<Io>(Pins::power, Pins::active_high); }
    static void direction(bool transmit) noexcept { drive<Io>(Pins::direction, transmit); }
    static bool wait_for(std::uintptr_t address, std::uint32_t mask, std::uint32_t expected) noexcept {
        return stm32f2::wait_for<Io>(address, mask, expected);
    }
};

template <typename Io, typename Pins, typename Client>
using Crsf = stm32::CrsfHalfDuplex<Io, CrsfBay<Io, Pins>, Client>;

} // namespace coretx::stm32f2
