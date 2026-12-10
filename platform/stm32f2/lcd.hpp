// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/ui/ui.hpp"
#include "platform/stm32f2/registers.hpp"

namespace coretx::stm32f2 {

template <typename Io, typename Pins> struct Lcd {
    static void initialize() noexcept {
        output<Io>(Pins::select, true);
        output<Io>(Pins::clock, true);
        output<Io>(Pins::data, false);
        output<Io>(Pins::data_command, false);
        output<Io>(Pins::reset, false);
        Io::delay_us(150'000);
        drive<Io>(Pins::reset, true);
        Io::delay_us(300'000);
        for (const auto command : Pins::commands) {
            write(command, false);
        }
    }

    static void frame(const ui::Framebuffer& display) noexcept {
        for (std::size_t page = 0; page < 8; ++page) {
            Lcd::page(display, page);
        }
    }

    static void page(const ui::Framebuffer& display, const std::size_t index) noexcept {
        write(0x10, false);
        write(static_cast<std::uint8_t>(0xB0U | index), false);
        write(0, false);
        for (std::size_t x = 0; x < 128; ++x) {
            write(display.bytes()[index * 128 + x], true);
        }
    }

    static void power_off() noexcept {
        write(0xAE, false);
        Io::delay_us(3'000);
    }

  private:
    static void write(const std::uint8_t byte, const bool data) noexcept {
        drive<Io>(Pins::data_command, data);
        drive<Io>(Pins::select, false);
        for (unsigned bit = 0; bit < 8; ++bit) {
            drive<Io>(Pins::clock, false);
            drive<Io>(Pins::data, (byte & (0x80U >> bit)) != 0);
            Io::delay_us(1);
            drive<Io>(Pins::clock, true);
            Io::delay_us(1);
        }
        drive<Io>(Pins::select, true);
    }
};

} // namespace coretx::stm32f2
