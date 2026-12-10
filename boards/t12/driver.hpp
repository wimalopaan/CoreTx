// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/t12/hardware.hpp"
#include "coretx/ui/ui.hpp"

namespace coretx::t12 {

template <typename Io> struct Driver {
    static void safe_pins() noexcept {
        using namespace stm32f2;
        modify<Io>(registers::rcc + 0x30U, 0, 0x1F);
        static_cast<void>(Io::read32(registers::rcc + 0x30U));
        output<Io>(power_hold, true);
        output<Io>(internal_power, false);
        output<Io>(external_power, false);
        output<Io>(audio_mute, true);
        // Stop inherited DMA and peripheral activity without resetting the power latch GPIO.
        Io::write32(registers::rcc + 0x10U, (1U << 21) | (1U << 22));
        Io::write32(registers::rcc + 0x10U, 0);
        constexpr auto apb1_reset = 0x1FFU | (3U << 14) | (0x7FU << 17) | (1U << 29);
        constexpr auto apb2_reset =
            3U | (3U << 4) | (1U << 8) | (1U << 11) | (1U << 12) | (7U << 16);
        Io::write32(registers::rcc + 0x20U, apb1_reset);
        Io::write32(registers::rcc + 0x24U, apb2_reset);
        Io::write32(registers::rcc + 0x20U, 0);
        Io::write32(registers::rcc + 0x24U, 0);
        Io::write32(registers::rcc + 0x40U, 0);
        Io::write32(registers::rcc + 0x44U, 0);
        output<Io>(internal_tx, false);
        input<Io>(internal_rx);
        output<Io>(external_tx, false);
        output<Io>(haptic, false);
        output<Io>(backlight, true);
    }

    [[nodiscard]] static bool initialize_clock() noexcept {
        using namespace stm32f2;
        modify<Io>(registers::rcc, 0, 1);
        if (!wait(registers::rcc, 2, 2))
            return false;
        modify<Io>(registers::rcc + 8U, 3, 0);
        if (!wait(registers::rcc + 8U, 0xCU, 0))
            return false;
        // Only lower prescalers after switching away from the bootloader's PLL.
        modify<Io>(registers::rcc + 8U, 0xFCF0, 0);
        modify<Io>(registers::rcc, 1U << 24, 0);
        return true;
    }

    static void initialize_inputs() noexcept {
        using namespace stm32f2;
        input<Io>(power_switch);
        for (const auto pin : keys)
            input<Io>(pin);
        for (const auto pin : trims)
            input<Io>(pin);
        for (const auto &sw : three_position) {
            input<Io>(sw.high);
            input<Io>(sw.low);
        }
        for (const auto pin : two_position)
            input<Io>(pin);
        modify<Io>(registers::rcc + 0x44U, 0, 1U << 8);
        static_cast<void>(Io::read32(registers::rcc + 0x44U));
        for (const auto analog : analogs) {
            mode<Io>(analog.pin, 3);
            modify<Io>(gpio(analog.pin) + 0xCU, 3U << (analog.pin.number * 2U), 0);
        }
        Io::write32(registers::adc_common + 4U, 0); // PCLK2 / 2 = 8 MHz.
        Io::write32(registers::adc1 + 4U, 0);
        Io::write32(registers::adc1 + 8U, 1);    // ADON, single 12-bit conversion.
        Io::write32(registers::adc1 + 0x2CU, 0); // One conversion per sequence.
        Io::delay_us(10);
    }

    [[nodiscard]] static bool sample(Snapshot &snapshot) noexcept {
        using namespace stm32f2;
        using namespace stm32f2::registers;
        for (std::size_t i = 0; i < analogs.size(); ++i) {
            const auto channel = analogs[i].channel;
            const auto sample_register = adc1 + (channel < 10 ? 0x10U : 0xCU);
            const auto shift = (channel < 10 ? channel : channel - 10U) * 3U;
            modify<Io>(sample_register, 7U << shift, 2U << shift); // 28 ADC cycles.
            Io::write32(adc1 + 0x34U, channel);
            Io::write32(adc1, 0);
            Io::write32(adc1 + 8U, 1U | (1U << 30));
            if (!wait(adc1, 2, 2))
                return false;
            const auto value = Io::read32(adc1 + 0x4CU);
            if (value > 4095)
                return false;
            snapshot.adc[i] = static_cast<std::uint16_t>(value);
        }
        snapshot.keys = pressed(keys);
        snapshot.trims = pressed(trims);
        snapshot.binary_switches = pressed(two_position);
        for (std::size_t i = 0; i < three_position.size(); ++i) {
            const auto &sw = three_position[i];
            snapshot.switch_contacts[i] = static_cast<std::uint8_t>(
                (!level<Io>(sw.high) ? 1U : 0U) | (!level<Io>(sw.low) ? 2U : 0U));
        }
        snapshot.power_pressed = !level<Io>(power_switch);
        return true;
    }

    static void lcd_initialize() noexcept {
        using namespace stm32f2;
        output<Io>(lcd::select, true);
        output<Io>(lcd::clock, true);
        output<Io>(lcd::data, false);
        output<Io>(lcd::data_command, false);
        output<Io>(lcd::reset, false);
        Io::delay_us(150'000);
        drive<Io>(lcd::reset, true);
        Io::delay_us(300'000);
        // T12's vertically inverted ST7565-compatible panel, contrast 25 - 10.
        constexpr std::array<std::uint8_t, 15> commands{0xE2, 0xA0, 0xC8, 0xF8, 0x00,
                                                        0xA3, 0x22, 0x2F, 0x24, 0x81,
                                                        0x0A, 0xA6, 0x81, 0x0F, 0xAF};
        for (const auto command : commands)
            lcd_byte(command, false);
        drive<Io>(backlight, false);
    }

    static void lcd_frame(const ui::Framebuffer &display) noexcept {
        for (std::size_t page = 0; page < 8; ++page) {
            lcd_page(display, page);
        }
    }

    static void lcd_page(const ui::Framebuffer& display, const std::size_t page) noexcept {
        lcd_byte(0x10, false);
        lcd_byte(static_cast<std::uint8_t>(0xB0U | page), false);
        lcd_byte(0, false);
        for (std::size_t x = 0; x < 128; ++x) {
            lcd_byte(display.bytes()[page * 128 + x], true);
        }
    }

    static void power_off() noexcept {
        using namespace stm32f2;
        drive<Io>(internal_power, false);
        drive<Io>(external_power, false);
        lcd_byte(0xAE, false);
        Io::delay_us(3'000);
        drive<Io>(backlight, true);
        drive<Io>(power_hold, false);
    }

  private:
    [[nodiscard]] static bool wait(const std::uintptr_t address, const std::uint32_t mask,
                                   const std::uint32_t expected) noexcept {
        for (std::uint32_t attempt = 0; attempt < 100'000; ++attempt) {
            if ((Io::read32(address) & mask) == expected)
                return true;
        }
        return false;
    }

    template <std::size_t N>
    [[nodiscard]] static std::uint8_t pressed(const std::array<Pin, N> &pins) noexcept {
        std::uint8_t result{};
        for (std::size_t i = 0; i < N; ++i) {
            if (!stm32f2::level<Io>(pins[i]))
                result |= static_cast<std::uint8_t>(1U << i);
        }
        return result;
    }

    static void lcd_byte(const std::uint8_t byte, const bool data) noexcept {
        using namespace stm32f2;
        drive<Io>(lcd::data_command, data);
        drive<Io>(lcd::select, false);
        for (unsigned bit = 0; bit < 8; ++bit) {
            drive<Io>(lcd::clock, false);
            drive<Io>(lcd::data, (byte & (0x80U >> bit)) != 0);
            Io::delay_us(1);
            drive<Io>(lcd::clock, true);
            Io::delay_us(1);
        }
        drive<Io>(lcd::select, true);
    }
};

} // namespace coretx::t12
