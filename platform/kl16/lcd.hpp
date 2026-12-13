// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/ui/ui.hpp"
#include "platform/kl16/gpio.hpp"

#include <array>

namespace coretx::kl16 {

template <typename Io, typename Pins> struct Lcd {
    static void initialize() noexcept {
        output<Io>(Pins::select, true);
        output<Io>(Pins::strobe, false);
        output<Io>(Pins::rw, false);
        output<Io>(Pins::rs, false);
        for (const auto pin : Pins::data)
            output<Io>(pin, false);
        output<Io>(Pins::backlight, true);
        output<Io>(Pins::reset, false);
        Io::delay_us(100'000);
        drive<Io>(Pins::reset, true);
        Io::delay_us(1'000);
        lcd_command(0xE2);
        Io::delay_us(10'000);
        constexpr std::array<std::uint8_t, 11> commands{0xAE, 0xA1, 0xA6, 0xA4, 0xA2, 0xC0,
                                                        0x2F, 0x24, 0x81, 0x28, 0x40};
        for (const auto command : commands)
            lcd_command(command);
        Io::delay_us(20'000);
    }

    template <bool SinglePage>
    static void page(const ui::BasicFramebuffer<SinglePage>& display,
                     const std::size_t page) noexcept {
        lcd_command(static_cast<std::uint8_t>(0xB0U | page));
        lcd_command(4);
        lcd_command(0x10);
        drive<Io>(Pins::rs, true);
        drive<Io>(Pins::select, false);
        for (const auto byte : display.page_bytes(page))
            lcd_strobe_byte(byte);
        drive<Io>(Pins::select, true);
        if (page == 7)
            lcd_command(0xAF);
    }

  private:
    static void lcd_command(const std::uint8_t byte) noexcept {
        drive<Io>(Pins::rs, false);
        drive<Io>(Pins::select, false);
        lcd_strobe_byte(byte);
        drive<Io>(Pins::select, true);
    }

    static void lcd_strobe_byte(const std::uint8_t byte) noexcept {
        constexpr auto low = Pins::data[0], high = Pins::data[4];
        constexpr auto nibble = 0xFU;
        Io::write32(gpio(low.port) + registers::gpio_clear, nibble << low.index);
        Io::write32(gpio(low.port) + registers::gpio_set, (std::uint32_t{byte} & nibble) << low.index);
        Io::write32(gpio(high.port) + registers::gpio_clear, nibble << high.index);
        Io::write32(gpio(high.port) + registers::gpio_set, (std::uint32_t{byte} >> 4) << high.index);
        drive<Io>(Pins::strobe, true);
        Io::delay_us(1);
        drive<Io>(Pins::strobe, false);
    }
};

} // namespace coretx::kl16
