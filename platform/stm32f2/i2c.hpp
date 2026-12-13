// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/storage_probe.hpp"
#include "platform/stm32f2/gpio.hpp"

#include <initializer_list>

namespace coretx::stm32f2 {

// Single-master, open-drain standard-mode bus with an EEPROM write-protect GPIO.
template <typename Io, Pin Scl, Pin Sda, Pin WriteProtect> struct GpioI2c {
    using Error = firmware::I2cError;

    static void initialize() noexcept {
        output<Io>(WriteProtect, true);
        for (const auto pin : {Scl, Sda}) {
            drive<Io>(pin, true);
            modify<Io>(gpio(pin) + registers::gpio_otyper, 0, GPIO_OTYPER_OT0 << pin.number);
            modify<Io>(gpio(pin) + registers::gpio_pupdr, GPIO_PUPDR_PUPD0 << (pin.number * 2U), 0);
            mode<Io>(pin, GPIO_MODER_MODER0_0);
        }
    }

    static void protect(const bool enabled) noexcept { drive<Io>(WriteProtect, enabled); }
    static std::uint32_t now_us() noexcept { return Io::now_us(); }

    static Error start() noexcept {
        drive<Io>(Sda, true);
        if (!clock_high()) {
            return Error::timeout;
        }
        if (!level<Io>(Sda)) {
            return Error::busy;
        }
        drive<Io>(Sda, false);
        Io::delay_us(5);
        drive<Io>(Scl, false);
        return Error::none;
    }

    static Error stop() noexcept {
        drive<Io>(Scl, false);
        drive<Io>(Sda, false);
        const bool clock = clock_high();
        drive<Io>(Sda, true);
        Io::delay_us(5);
        return clock ? Error::none : Error::timeout;
    }

    static Error send(std::uint8_t byte) noexcept {
        bool high{};
        for (unsigned i = 0; i < 8; ++i, byte <<= 1U) {
            if (!bit((byte & 0x80U) != 0, high)) {
                return Error::timeout;
            }
        }
        if (!bit(true, high)) {
            return Error::timeout;
        }
        return high ? Error::nack : Error::none;
    }

    static Error receive(std::uint8_t& byte, const bool ack) noexcept {
        byte = 0;
        bool high{};
        for (unsigned i = 0; i < 8; ++i) {
            if (!bit(true, high)) {
                return Error::timeout;
            }
            byte = static_cast<std::uint8_t>((byte << 1U) | high);
        }
        return bit(!ack, high) ? Error::none : Error::timeout;
    }

  private:
    static bool clock_high() noexcept {
        Io::delay_us(5);
        drive<Io>(Scl, true);
        const auto started = now_us();
        while (!level<Io>(Scl)) {
            if (now_us() - started >= 100U) {
                return false;
            }
        }
        Io::delay_us(5);
        return true;
    }

    static bool bit(const bool released, bool& high) noexcept {
        drive<Io>(Sda, released);
        if (!clock_high()) {
            return false;
        }
        high = level<Io>(Sda);
        drive<Io>(Scl, false);
        return true;
    }
};

} // namespace coretx::stm32f2
