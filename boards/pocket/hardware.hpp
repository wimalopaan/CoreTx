// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f4/board.hpp"

namespace coretx::pocket {

// EdgeTX aeed03f75b1466a7d063934eb31ce0fc45d712e4: hw_defs/pocket.json and taranis/hal.h.
using stm32f4::Pin;
using enum stm32f4::Port;

struct Hardware {
    inline static constexpr auto name = "Pocket";
    inline static constexpr std::uint32_t hse_mhz = 12;
    inline static constexpr Pin power_hold{d, 0}, power_button{d, 1};
    inline static constexpr Pin usb_vbus{a, 9}, usb_dm{a, 11}, usb_dp{a, 12};
    inline static constexpr Pin internal_module_power{c, 4}, internal_module_boot{b, 1};
    inline static constexpr Pin internal_module_tx{b, 6}, internal_module_rx{b, 7};
    inline static constexpr Pin module_external_power{d, 8}, module_direction{d, 4};
    inline static constexpr Pin module_tx{d, 5}, module_rx{d, 6};
    inline static constexpr std::array module_power{internal_module_power, module_external_power,
                                                    internal_module_boot};
    inline static constexpr std::array module_signals{internal_module_tx, internal_module_rx,
                                                      Pin{c, 6}, Pin{c, 7}};
    inline static constexpr Pin eeprom_scl{b, 8}, eeprom_sda{b, 9}, eeprom_wp{d, 10};
    inline static constexpr std::uint8_t eeprom_address = 0x51;
    inline static constexpr std::size_t eeprom_capacity = 32 * 1024;
    inline static constexpr std::array keys{Pin{c, 5}, Pin{a, 13}, Pin{d, 3}, Pin{d, 7}};
    inline static constexpr std::array shortcut_keys{Pin{b, 4}, Pin{e, 11}, Pin{d, 2}};
    inline static constexpr std::array trims{Pin{e, 4}, Pin{e, 3}, Pin{c, 2}, Pin{c, 3},
                                             Pin{e, 5}, Pin{e, 6}, Pin{c, 1}, Pin{d, 15}};
    inline static constexpr std::array encoder{Pin{e, 9}, Pin{e, 10}};
    inline static constexpr bool encoder_inverted = true;
    inline static constexpr int encoder_steps_per_detent = 4;
    inline static constexpr bool second_pot = false;
    inline static constexpr Pin extra_switch{e, 7};
    inline static constexpr std::array<stm32f4::Switch, 4> switches{{
        {{c, 13}}, {{a, 5}, {e, 15}, true}, {{d, 11}, {e, 0}, true}, {{e, 8}}}};
    inline static constexpr std::array<stm32f4::AnalogSlot, 6> analogs{{
        {{{a, 1}, 1}, 0}, {{{a, 0}, 0, true}, 1}, {{{a, 2}, 2}, 2}, {{{a, 3}, 3, true}, 3},
        {{{b, 0}, 8, true}, 6}, {{{c, 0}, 10}, 10}}};

    inline static constexpr Pin lcd_cs{a, 15}, lcd_reset{d, 12}, lcd_a0{c, 11};
    inline static constexpr Pin lcd_clock{c, 10}, lcd_data{c, 12};
    inline static constexpr std::array backlights{Pin{d, 13}};
    inline static constexpr int lcd_width = 128;
    inline static constexpr unsigned lcd_reset_us = 150'000, lcd_start_us = 300'000;
    inline static constexpr std::array<std::uint8_t, 12> lcd_commands{
        0xE2, 0xA0, 0xC8, 0xF8, 0x00, 0xA3, 0x22, 0x2F, 0x24, 0x81, 0x0A, 0xA6};

    static constexpr std::int32_t battery_millivolts(const std::uint16_t raw) noexcept {
        return raw == 0 ? 0 : static_cast<std::int32_t>(
            (std::uint64_t{raw} * 3300U * 659U) / (4095U * 160U)) + 250;
    }
};

} // namespace coretx::pocket
