// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f4/board.hpp"

namespace coretx::x9e {

// EdgeTX aeed03f75b1466a7d063934eb31ce0fc45d712e4: hw_defs/x9e.json and taranis/hal.h.
using stm32f4::Pin;
using enum stm32f4::Port;

struct Hardware {
    inline static constexpr auto name = "X9E";
    inline static constexpr Pin usb_vbus{a, 9}, usb_dm{a, 11}, usb_dp{a, 12};
    inline static constexpr std::uint32_t hse_mhz = 12;
    inline static constexpr Pin power_hold{d, 0}, power_button{d, 1};
    inline static constexpr Pin eeprom_scl{b, 6}, eeprom_sda{b, 7}, eeprom_wp{b, 9};
    inline static constexpr std::uint8_t eeprom_address = 0x51;
    inline static constexpr std::uint8_t volume_address = 0x2E;
    inline static constexpr std::size_t eeprom_capacity = 32'768;
    inline static constexpr Pin module_external_power{d, 8}, module_direction{d, 4};
    inline static constexpr Pin module_tx{d, 5}, module_rx{d, 6};
    // EdgeTX X9E Bluetooth USART6 pins; module wiring is external to this board definition.
    inline static constexpr Pin second_module_tx{g, 14}, second_module_rx{g, 9};
    // EdgeTX AUX serial mapping: USART3 on PB10/PB11; connector wiring is external.
    inline static constexpr Pin third_module_tx{b, 10}, third_module_rx{b, 11};
    inline static constexpr std::array module_power{Pin{c, 6}, module_external_power};
    inline static constexpr std::array module_signals{Pin{a, 10}, Pin{a, 7}, module_tx, module_rx};
    inline static constexpr std::array keys{Pin{d, 2}, Pin{f, 0}};
    inline static constexpr Pin page_key{d, 3}, menu_key{d, 7};
    inline static constexpr std::array trims{Pin{c, 13}, Pin{c, 1}, Pin{c, 2}, Pin{c, 3},
                                             Pin{e, 3}, Pin{e, 4}, Pin{g, 0}, Pin{g, 1}};
    inline static constexpr std::array encoder{Pin{d, 12}, Pin{d, 13}};
    inline static constexpr bool encoder_inverted = false;
    inline static constexpr int encoder_steps_per_detent = 2;
    inline static constexpr bool second_pot = true;
    inline static constexpr bool adc_dma = true;
    inline static constexpr std::array<stm32f4::Switch, 4> switches{{
        {{d, 10}, {d, 14}, true}, {{g, 11}, {g, 10}, true},
        {{f, 13}, {f, 14}, true}, {{e, 1}, {e, 2}, true}}};
    inline static constexpr std::array<stm32f4::Switch, 14> additional_switches{{
        {{e, 7}, {e, 13}, true}, {{e, 11}, {}, false},
        {{f, 3}, {f, 4}, true}, {{f, 1}, {}, false},
        {{f, 15}, {e, 14}, true}, {{g, 7}, {g, 8}, true},
        {{g, 13}, {g, 12}, true}, {{e, 9}, {e, 8}, true},
        {{e, 15}, {a, 5}, true}, {{b, 3}, {b, 4}, true},
        {{f, 7}, {e, 10}, true}, {{f, 11}, {f, 12}, true},
        {{f, 5}, {f, 6}, true}, {{b, 5}, {e, 0}, true}}};
    inline static constexpr std::array<stm32f4::AnalogSlot, 13> analogs{{
        {{{a, 1}, 1}, 0}, {{{a, 0}, 0}, 1}, {{{a, 3}, 3}, 2}, {{{a, 2}, 2}, 3},
        {{{f, 8}, 6, true, true}, 6}, {{{b, 0}, 8, true}, 7}, {{{c, 0}, 10}, 10},
        {{{f, 10}, 8, true, true}, 11}, {{{f, 9}, 7, false, true}, 12},
        {{{a, 6}, 6}, 13}, {{{b, 1}, 9, true}, 14},
        {{{c, 5}, 15, true}, 15}, {{{c, 4}, 14}, 16}}};

    inline static constexpr Pin lcd_cs{a, 15}, lcd_reset{d, 15}, lcd_a0{c, 11};
    inline static constexpr Pin lcd_clock{c, 10}, lcd_data{c, 12};
    inline static constexpr std::array backlights{Pin{e, 5}, Pin{e, 6}};
    inline static constexpr Pin primary_backlight{e, 5};
    inline static constexpr std::array top_lcd_select{Pin{g, 3}, Pin{g, 15}};
    inline static constexpr Pin top_lcd_data{g, 5}, top_lcd_write{g, 4}, top_lcd_light{g, 2};
    inline static constexpr Pin speaker{a, 4};
    inline static constexpr int lcd_width = 212;
    inline static constexpr unsigned lcd_reset_us = 1'000, lcd_start_us = 0;
    inline static constexpr std::array<std::uint8_t, 24> lcd_commands{
        0x2F, 0x24, 0xE9, 0x81, 0xB9, 0xA2, 0x28, 0x40, 0x50, 0x89, 0xC0, 0x04, 0xD0,
        0xF1, 0x3F, 0xF8, 0xF5, 0x00, 0xF7, 0x1F, 0xF4, 0x00, 0xF6, 0xD3};

    static constexpr std::int32_t battery_millivolts(const std::uint16_t raw) noexcept {
        return raw == 0 ? 0 : static_cast<std::int32_t>((std::uint32_t{raw} * 100'000U) / 26'214U)
                               + 200;
    }
};

} // namespace coretx::x9e
