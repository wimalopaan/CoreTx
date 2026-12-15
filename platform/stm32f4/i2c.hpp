// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/common/gpio_i2c.hpp"
#include "platform/stm32f4/gpio.hpp"

namespace coretx::stm32f4 {

namespace detail {
template <typename Io, bool PullUp = false> struct I2cGpio {
    static void output(Pin pin, bool high) noexcept { stm32f4::output<Io>(pin, high); }
    static void drive(Pin pin, bool high) noexcept { stm32f4::drive<Io>(pin, high); }
    static bool level(Pin pin) noexcept { return stm32f4::level<Io>(pin); }
    static void open_drain(Pin pin) noexcept {
        configure<Io>(pin, 0);
        drive(pin, true);
        modify<Io>(gpio(pin) + offsetof(GPIO_TypeDef, OTYPER), 0, 1U << pin.number);
        configure<Io>(pin, 1, PullUp ? 1 : 0);
    }
};
} // namespace detail

template <typename Io, Pin Scl, Pin Sda, Pin WriteProtect, bool PullUp = false>
using GpioI2c = platform::GpioI2c<Io, detail::I2cGpio<Io, PullUp>, Scl, Sda, WriteProtect>;

} // namespace coretx::stm32f4
