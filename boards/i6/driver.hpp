// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/i6/hardware.hpp"
#include "coretx/ui/ui.hpp"

namespace coretx::i6 {

template <typename Io> struct Driver {
    static void hold_rf_off() noexcept {
        using namespace kl16;
        using namespace kl16::registers;
        Io::write32(scgc5, Io::read32(scgc5) | 0x3E00U);
        for (const auto pin : rf_disable)
            output<Io>(pin, true);
        output<Io>(rf_select, true);
        output<Io>(rf0, true);
        output<Io>(rf1, false);
        output<Io>(buzzer, false);
        // No RF SPI, storage I2C, UART, PIT or TPM activity is inherited.
        Io::write32(scgc4, Io::read32(scgc4) & ~0x00401CC0U);
        Io::write32(scgc6, Io::read32(scgc6) & ~0x07800000U);
    }

    [[nodiscard]] static bool initialize_clock() noexcept {
        using namespace kl16::registers;
        Io::write32(copc, 0);
        // Enter external bypass before configuring the PLL.
        Io::write32(clkdiv1, 0xF0070000);
        Io::write32(kl16::pcr({Port::a, 18}), 0);
        Io::write32(kl16::pcr({Port::a, 19}), 0);
        Io::write8(mcg + 1U, 0x24);
        Io::write8(mcg, 0x9A);
        if (!clock_status(0x1EU, 0x0AU))
            return false;
        Io::write8(mcg + 5U, 0);
        if (!clock_status(0x20U, 0))
            return false;
        Io::write8(mcg + 4U, 1);
        Io::write8(mcg + 5U, 0x40);
        if (!clock_status(0x60U, 0x60U))
            return false;
        Io::write32(clkdiv1, 0x10010000);
        Io::write8(mcg, 0x1A);
        return clock_status(0x0CU, 0x0CU);
    }

    static void initialize_inputs() noexcept {
        for (const auto pin : matrix_drives)
            kl16::output<Io>(pin, true);
        for (const auto pin : matrix_senses)
            kl16::input<Io>(pin);
        for (const auto pin : switches)
            kl16::input<Io>(pin);
    }

    [[nodiscard]] static bool initialize_adc() noexcept {
        using namespace kl16::registers;
        Io::write32(scgc6, Io::read32(scgc6) | (1U << 27));
        for (const auto analog : analogs)
            Io::write32(kl16::pcr(analog.pin), 0);
        Io::write32(adc, 31);
        Io::write32(adc + 8U, 0x37); // 12-bit, long sample, asynchronous ADC clock / 2.
        Io::write32(adc + 0xCU, 0x19);
        Io::write32(adc + 0x20U, 0);
        Io::write32(adc + 0x24U, 0x47); // Clear CALF; average 32 samples.
        Io::write32(adc + 0x24U, 0x87);
        if (!adc_status(adc + 0x24U, 0x80, 0) || (Io::read32(adc + 0x24U) & 0x40U))
            return false;
        for (const auto base : {std::uintptr_t{0x38}, std::uintptr_t{0x58}}) {
            std::uint32_t sum{};
            for (std::uintptr_t offset = 0; offset < 24; offset += 4)
                sum += Io::read32(adc + base + offset);
            Io::write32(adc + (base == 0x38 ? 0x2CU : 0x30U), (sum / 2U) | 0x8000U);
        }
        Io::write32(adc + 8U, 0x34); // 12-bit, long sample, 24 MHz bus clock / 2.
        Io::write32(adc + 0x24U, 5); // Average eight samples during normal operation.
        return true;
    }

    [[nodiscard]] static bool sample(Snapshot &snapshot) noexcept {
        using namespace kl16::registers;
        for (std::size_t i = 0; i < analogs.size(); ++i) {
            // Use the longest sample time with high-speed conversions on either mux bank.
            Io::write32(adc + 0xCU, analogs[i].bank_b ? 0x14U : 0x04U);
            Io::write32(adc, analogs[i].channel);
            if (!adc_status(adc, 0x80, 0x80))
                return false;
            const auto value = Io::read32(adc + 0x10U);
            if (value > 4095)
                return false;
            snapshot.adc[i] = static_cast<std::uint16_t>(value);
        }
        Io::write32(adc + 0xCU, 0x14);
        for (std::size_t row = 0; row < matrix_drives.size(); ++row) {
            kl16::drive<Io>(matrix_drives[row], false);
            Io::delay_us(10);
            snapshot.pressed[row] =
                static_cast<std::uint8_t>((~Io::read32(kl16::gpio(Port::b) + 0x10U) >> 16) & 0xFU);
            kl16::drive<Io>(matrix_drives[row], true);
        }
        snapshot.switch_levels = 0;
        for (std::size_t i = 0; i < switches.size(); ++i) {
            if (kl16::level<Io>(switches[i]))
                snapshot.switch_levels |= static_cast<std::uint8_t>(1U << i);
        }
        return true;
    }

    static void lcd_initialize() noexcept {
        using namespace kl16;
        output<Io>(lcd::select, true);
        output<Io>(lcd::strobe, false);
        output<Io>(lcd::rw, false);
        output<Io>(lcd::rs, false);
        for (const auto pin : lcd::data)
            output<Io>(pin, false);
        output<Io>(backlight, true);
        output<Io>(lcd::reset, false);
        Io::delay_us(100'000);
        drive<Io>(lcd::reset, true);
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
    static void lcd_page(const ui::BasicFramebuffer<SinglePage>& display,
                         const std::size_t page) noexcept {
        using namespace kl16;
        lcd_command(static_cast<std::uint8_t>(0xB0U | page));
        lcd_command(4);
        lcd_command(0x10);
        drive<Io>(lcd::rs, true);
        drive<Io>(lcd::select, false);
        for (const auto byte : display.page_bytes(page))
            lcd_strobe_byte(byte);
        drive<Io>(lcd::select, true);
        if (page == 7)
            lcd_command(0xAF);
    }

  private:
    [[nodiscard]] static bool clock_status(const std::uint8_t mask,
                                           const std::uint8_t expected) noexcept {
        for (std::uint32_t attempt = 0; attempt < 1'000'000; ++attempt) {
            if ((Io::read8(kl16::registers::mcg + 6U) & mask) == expected)
                return true;
        }
        return false;
    }

    [[nodiscard]] static bool adc_status(const std::uintptr_t address, const std::uint32_t mask,
                                         const std::uint32_t expected) noexcept {
        const auto started = Io::now_us();
        for (std::uint32_t attempt = 0; attempt < 1'000'000; ++attempt) {
            if ((Io::read32(address) & mask) == expected)
                return true;
            if ((Io::now_us() - started) >= 100'000)
                return false;
        }
        return false;
    }

    static void lcd_command(const std::uint8_t byte) noexcept {
        using namespace kl16;
        drive<Io>(lcd::rs, false);
        drive<Io>(lcd::select, false);
        lcd_strobe_byte(byte);
        drive<Io>(lcd::select, true);
    }

    static void lcd_strobe_byte(const std::uint8_t byte) noexcept {
        using namespace kl16;
        Io::write32(gpio(Port::e) + 8U, 0x003C0000);
        Io::write32(gpio(Port::e) + 4U, (std::uint32_t{byte} & 0xFU) << 18);
        Io::write32(gpio(Port::c) + 8U, 0xF00);
        Io::write32(gpio(Port::c) + 4U, (std::uint32_t{byte} >> 4) << 8);
        drive<Io>(lcd::strobe, true);
        Io::delay_us(1);
        drive<Io>(lcd::strobe, false);
    }
};

} // namespace coretx::i6
