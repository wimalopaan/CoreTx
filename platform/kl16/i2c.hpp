// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/storage_probe.hpp"
#include "platform/kl16/gpio.hpp"

namespace coretx::kl16 {

template <typename Io, Pin Scl, Pin Sda> struct GpioI2c {
    using Error = firmware::I2cError;

    static void initialize() noexcept {
        for (const auto pin : {Scl, Sda}) {
            input<Io>(pin);
            drive<Io>(pin, false);
        }
    }

    static void protect(bool) noexcept {} // No board-controlled write-protect pin.
    static std::uint32_t now_us() noexcept { return Io::now_us(); }

    static Error start() noexcept {
        line(Sda, true);
        if (!clock_high())
            return Error::timeout;
        if (!level<Io>(Sda))
            return Error::busy;
        line(Sda, false);
        Io::delay_us(5);
        line(Scl, false);
        return Error::none;
    }

    static Error stop() noexcept {
        line(Scl, false);
        line(Sda, false);
        const auto clock = clock_high();
        line(Sda, true);
        Io::delay_us(5);
        return clock ? Error::none : Error::timeout;
    }

    static Error send(std::uint8_t byte) noexcept {
        bool high{};
        for (unsigned i = 0; i < 8; ++i, byte = static_cast<std::uint8_t>(byte << 1U))
            if (!bit((byte & 0x80U) != 0, high))
                return Error::timeout;
        if (!bit(true, high))
            return Error::timeout;
        return high ? Error::nack : Error::none;
    }

    static Error receive(std::uint8_t& byte, const bool ack) noexcept {
        byte = 0;
        bool high{};
        for (unsigned i = 0; i < 8; ++i) {
            if (!bit(true, high))
                return Error::timeout;
            byte = static_cast<std::uint8_t>((byte << 1U) | high);
        }
        return bit(!ack, high) ? Error::none : Error::timeout;
    }

  private:
    static void line(const Pin pin, const bool released) noexcept {
        const auto direction = gpio(pin.port) + registers::gpio_direction;
        const auto old = Io::read32(direction);
        Io::write32(direction, released ? old & ~mask(pin) : old | mask(pin));
    }

    static bool clock_high() noexcept {
        Io::delay_us(5);
        line(Scl, true);
        const auto started = now_us();
        while (!level<Io>(Scl)) {
            if (now_us() - started >= 100U)
                return false;
        }
        Io::delay_us(5);
        return true;
    }

    static bool bit(const bool released, bool& high) noexcept {
        line(Sda, released);
        if (!clock_high())
            return false;
        high = level<Io>(Sda);
        line(Scl, false);
        return true;
    }
};

} // namespace coretx::kl16
