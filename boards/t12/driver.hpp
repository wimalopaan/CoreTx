// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/t12/hardware.hpp"
#include "platform/stm32f2/adc.hpp"
#include "platform/stm32f2/lcd.hpp"

namespace coretx::t12 {

template <typename Io> struct Driver {
    using Lcd = stm32f2::Lcd<Io, LcdPins>;
    using Adc = stm32f2::Adc<Io>;
    static void safe_pins() noexcept {
        using namespace stm32f2;
        modify<Io>(registers::rcc_ahb1enr, 0, RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN |
                   RCC_AHB1ENR_GPIOCEN | RCC_AHB1ENR_GPIODEN | RCC_AHB1ENR_GPIOEEN);
        static_cast<void>(Io::read32(registers::rcc_ahb1enr));
        output<Io>(power_hold, true);
        output<Io>(internal_power, false);
        output<Io>(external_power, false);
        output<Io>(crsf_direction, false);
        for (const auto pin : {crsf_tx, crsf_rx}) {
            mode<Io>(pin, GPIO_MODER_MODER0_Msk);
        }
        output<Io>(audio_mute, true);
        reset_peripherals<Io>();
        output<Io>(internal_tx, false);
        input<Io>(internal_rx);
        output<Io>(external_tx, false);
        output<Io>(haptic, false);
        output<Io>(backlight, false);
    }

    [[nodiscard]] static bool initialize_clock() noexcept {
        return stm32f2::initialize_hsi<Io>() &&
               stm32::initialize_pll_clock<Io, hse_mhz>([] { return true; });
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
        Adc::initialize(analogs);
    }

    [[nodiscard]] static bool sample(Snapshot &snapshot) noexcept {
        using namespace stm32f2;
        for (std::size_t i = 0; i < analogs.size(); ++i) {
            if (!Adc::sample(analogs[i].channel, snapshot.adc[i])) {
                return false;
            }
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
        Lcd::initialize();
        stm32f2::drive<Io>(backlight, true);
    }

    static void lcd_page(const ui::Framebuffer& display, const std::size_t page) noexcept {
        Lcd::page(display, page);
    }

    static void power_off() noexcept {
        using namespace stm32f2;
        drive<Io>(audio_mute, true);
        drive<Io>(internal_power, false);
        drive<Io>(external_power, false);
        Lcd::power_off();
        drive<Io>(backlight, false);
        drive<Io>(power_hold, false);
    }

  private:
    template <std::size_t N>
    [[nodiscard]] static std::uint8_t pressed(const std::array<Pin, N> &pins) noexcept {
        std::uint8_t result{};
        for (std::size_t i = 0; i < N; ++i) {
            if (!stm32f2::level<Io>(pins[i]))
                result |= static_cast<std::uint8_t>(1U << i);
        }
        return result;
    }

};

} // namespace coretx::t12
