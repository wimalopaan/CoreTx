// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/i6/hardware.hpp"
#include "platform/kl16/adc.hpp"
#include "platform/kl16/clock.hpp"
#include "platform/kl16/lcd.hpp"

namespace coretx::i6 {

template <typename Io> struct Driver {
    using Adc = kl16::Adc<Io, analogs>;
    using Clock = kl16::Clock<Io, osc_in, osc_out>;
    using Lcd = kl16::Lcd<Io, LcdPins>;

    static void hold_rf_off() noexcept {
        using namespace kl16;
        using namespace kl16::registers;
        Io::write32(scgc5, Io::read32(scgc5) | SIM_SCGC5_PORTA_MASK | SIM_SCGC5_PORTB_MASK |
                    SIM_SCGC5_PORTC_MASK | SIM_SCGC5_PORTD_MASK | SIM_SCGC5_PORTE_MASK);
        for (const auto pin : rf_disable)
            output<Io>(pin, true);
        output<Io>(rf_select, true);
        output<Io>(rf0, true);
        output<Io>(rf1, false);
        output<Io>(buzzer, false);
        // No RF SPI, storage I2C, UART, PIT or TPM activity is inherited.
        Io::write32(scgc4, Io::read32(scgc4) & ~(SIM_SCGC4_SPI0_MASK | SIM_SCGC4_I2C0_MASK |
                    SIM_SCGC4_I2C1_MASK | SIM_SCGC4_UART0_MASK | SIM_SCGC4_UART1_MASK |
                    SIM_SCGC4_UART2_MASK));
        Io::write32(scgc6, Io::read32(scgc6) & ~(SIM_SCGC6_PIT_MASK | SIM_SCGC6_TPM0_MASK |
                    SIM_SCGC6_TPM1_MASK | SIM_SCGC6_TPM2_MASK));
    }

    [[nodiscard]] static bool initialize_clock() noexcept {
        return Clock::initialize();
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
        return Adc::initialize();
    }

    [[nodiscard]] static bool sample(Snapshot &snapshot) noexcept {
        using namespace kl16::registers;
        if (!Adc::sample(snapshot.adc))
            return false;
        for (std::size_t row = 0; row < matrix_drives.size(); ++row) {
            kl16::drive<Io>(matrix_drives[row], false);
            Io::delay_us(10);
            snapshot.pressed[row] =
                static_cast<std::uint8_t>((~Io::read32(kl16::gpio(Port::b) + gpio_input) >>
                                           matrix_senses.front().index) &
                                          ((1U << matrix_senses.size()) - 1U));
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
        Lcd::initialize();
    }

    template <bool SinglePage>
    static void lcd_page(const ui::BasicFramebuffer<SinglePage>& display,
                         const std::size_t page) noexcept {
        Lcd::page(display, page);
    }
};

} // namespace coretx::i6
