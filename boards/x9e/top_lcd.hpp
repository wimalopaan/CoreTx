// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/x9e/top_status.hpp"
#include "platform/stm32f4/board.hpp"

namespace coretx::x9e {

struct TopSegments {
    std::array<std::uint8_t, 11> first{};
    std::array<std::uint8_t, 7> second{};

    static constexpr TopSegments render(const std::optional<unsigned> hf, unsigned operation,
                                         const BatteryReading battery,
                                         const std::optional<unsigned> rssi) noexcept {
        TopSegments result{};
        auto& a = result.first;
        auto& b = result.second;
        constexpr std::array<std::uint8_t, 10> timer_digits{
            0xAF, 0x06, 0x6D, 0x4F, 0xC6, 0xCB, 0xEB, 0x0E, 0xEF, 0xCF};
        constexpr std::array<std::uint8_t, 10> meter_digits{
            0xFA, 0x60, 0xBC, 0xF4, 0x66, 0xD6, 0xDE, 0x70, 0xFE, 0xF6};
        constexpr std::array<std::uint8_t, 10> operation_digits{
            0x5F, 0x06, 0x6B, 0x2F, 0x36, 0x3D, 0x7D, 0x07, 0x7F, 0x3F};
        if (hf) {
            const auto time = std::min(*hf, 5999U);
            a[0] = timer_digits[time / 600];
            a[1] = timer_digits[time / 60 % 10];
            a[2] = timer_digits[time % 60 / 10] | 0x10;
            a[3] = timer_digits[time % 10];
        }
        operation = std::min(operation, 359'999U);
        for (const auto i : {4U, 6U, 8U}) {
            const auto pair = operation % 60;
            // The final pair is hours, not a base-60 digit pair.
            const auto value = i == 8 ? operation : pair;
            const auto units = operation_digits[value % 10];
            const auto tens = operation_digits[value / 10];
            a[i] |= units & 0x0F;
            a[i + 1] |= (units & 0x70) | (tens & 0x0F);
            a[i + 2] |= tens & 0x70;
            operation /= 60;
        }
        a[3] |= 0x10;
        a[6] |= 0x80;
        a[8] |= 0x80;
        if (battery.decivolts) {
            const auto voltage = std::min(*battery.decivolts, 199U);
            if (voltage >= 100) b[4] = meter_digits[1];
            const auto whole = meter_digits[voltage / 10 % 10];
            const auto tenth = meter_digits[voltage % 10];
            b[4] |= whole & 0x0E;
            b[5] |= (whole & 0xF0) | (tenth & 0x0E) | 1;
            b[6] |= tenth & 0xF0;
            a[4] |= 0x60;
            constexpr std::array bar_bytes{7U, 9U, 5U, 10U, 4U};
            for (unsigned i = 0; i < std::min<unsigned>(battery.bars, bar_bytes.size()); ++i) {
                a[bar_bytes[i]] |= 0x80;
            }
        }
        if (rssi && *rssi > 0) {
            const auto magnitude = std::min(*rssi, 199U);
            a[4] |= 0x10;
            b[3] |= 1;
            b[4] |= 1;
            b[0] |= meter_digits[magnitude % 10];
            if (magnitude >= 10) b[1] |= meter_digits[magnitude / 10 % 10];
            if (magnitude >= 100) b[2] |= meter_digits[1];
            constexpr std::array limits{110U, 103U, 96U, 89U, 82U, 75U, 68U};
            for (unsigned i = 0; i < limits.size() && magnitude <= limits[i]; ++i) {
                if (i < 3) b[2 - i] |= 1;
                else b[3] |= static_cast<std::uint8_t>(1U << (i + 1));
            }
        }
        return result;
    }
};

template <typename Io, typename Pins> struct TopLcd {
    static void initialize() noexcept {
        previous_ = {};
        for (const auto pin : Pins::top_lcd_select) stm32f4::output<Io>(pin, true);
        stm32f4::output<Io>(Pins::top_lcd_write, true);
        stm32f4::output<Io>(Pins::top_lcd_data, false);
        stm32f4::output<Io>(Pins::top_lcd_light, true);
        for (const auto pin : Pins::top_lcd_select) {
            command(pin, 0x03); // LCD on.
            command(pin, 0x01); // System oscillator.
            command(pin, 0x29); // 1/3 bias, four commons.
        }
        write(Pins::top_lcd_select[0], previous_.first);
        write(Pins::top_lcd_select[1], previous_.second);
    }

    static void show(const std::optional<unsigned> hf, const unsigned operation,
                     const BatteryReading battery, const std::optional<unsigned> rssi) noexcept {
        const auto image = TopSegments::render(hf, operation, battery, rssi);
        if (image.first != previous_.first) write(Pins::top_lcd_select[0], image.first);
        if (image.second != previous_.second) write(Pins::top_lcd_select[1], image.second);
        previous_ = image;
    }

    static void set_backlight(const bool enabled) noexcept {
        stm32f4::drive<Io>(Pins::top_lcd_light, enabled);
    }

    static void power_off() noexcept {
        set_backlight(false);
        for (const auto pin : Pins::top_lcd_select) command(pin, 0x02);
    }

  private:
    static void bits(const unsigned value, const unsigned count) noexcept {
        for (unsigned shift = count; shift != 0; --shift) {
            stm32f4::drive<Io>(Pins::top_lcd_write, false);
            stm32f4::drive<Io>(Pins::top_lcd_data, (value >> (shift - 1)) & 1);
            Io::delay_us(2);
            stm32f4::drive<Io>(Pins::top_lcd_write, true);
            Io::delay_us(2);
        }
    }
    static void command(const stm32f4::Pin select, const unsigned value) noexcept {
        stm32f4::drive<Io>(select, false);
        bits(0b100, 3);
        bits(value << 1, 9);
        stm32f4::drive<Io>(select, true);
        Io::delay_us(2);
    }
    static void write(const stm32f4::Pin select, const auto& segments) noexcept {
        stm32f4::drive<Io>(select, false);
        bits(0b101, 3);
        bits(0, 6);
        for (const auto byte : segments) bits(byte, 8);
        stm32f4::drive<Io>(select, true);
        Io::delay_us(2);
    }
    inline static TopSegments previous_{};
};

} // namespace coretx::x9e
