// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/storage_probe.hpp"

namespace coretx::platform {

// Single-master, open-drain standard-mode bus with an EEPROM write-protect GPIO.
template <typename Io, typename Gpio, auto Scl, auto Sda, auto WriteProtect> struct GpioI2c {
    using Error = firmware::I2cError;

    static void initialize() noexcept {
        Gpio::output(WriteProtect, true);
        Gpio::open_drain(Scl);
        Gpio::open_drain(Sda);
    }

    static void protect(const bool enabled) noexcept { Gpio::drive(WriteProtect, enabled); }
    static std::uint32_t now_us() noexcept { return Io::now_us(); }

    static Error start() noexcept {
        Gpio::drive(Sda, true);
        if (!clock_high()) {
            return Error::timeout;
        }
        if (!Gpio::level(Sda)) {
            return Error::busy;
        }
        Gpio::drive(Sda, false);
        Io::delay_us(5);
        Gpio::drive(Scl, false);
        return Error::none;
    }

    static Error stop() noexcept {
        Gpio::drive(Scl, false);
        Gpio::drive(Sda, false);
        const bool clock = clock_high();
        Gpio::drive(Sda, true);
        Io::delay_us(5);
        return clock ? Error::none : Error::timeout;
    }

    static Error send(std::uint8_t byte) noexcept {
        bool high{};
        for (unsigned i = 0; i < 8; ++i, byte = static_cast<std::uint8_t>(byte << 1U)) {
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
        Gpio::drive(Scl, true);
        const auto started = now_us();
        while (!Gpio::level(Scl)) {
            if (now_us() - started >= 100U) {
                return false;
            }
        }
        Io::delay_us(5);
        return true;
    }

    static bool bit(const bool released, bool& high) noexcept {
        Gpio::drive(Sda, released);
        if (!clock_high()) {
            return false;
        }
        high = Gpio::level(Sda);
        Gpio::drive(Scl, false);
        return true;
    }
};

} // namespace coretx::platform
