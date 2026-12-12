// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/utility/time.hpp"

#include <cstdint>

namespace coretx::firmware {

enum class A7105State : std::uint8_t { off, starting, checking, ready, failed };
enum class A7105Error : std::uint8_t {
    none,
    not_initialized,
    spi,
    timeout,
    signature,
    verify,
    sequence
};
enum class A7105FrontEnd : std::uint8_t { off, receive, transmit };

struct A7105Info {
    A7105State state{A7105State::off};
    A7105Error error{A7105Error::not_initialized};
    std::uint8_t signature{};
    std::uint8_t mode{};
    A7105FrontEnd front_end{};
};

namespace a7105 {
using literals::operator""_ms;

inline constexpr std::uint8_t mode = 0x00;
inline constexpr std::uint8_t mode_control = 0x01;
inline constexpr std::uint8_t calibration = 0x02;
inline constexpr std::uint8_t fifo_i = 0x03;
inline constexpr std::uint8_t fifo_ii = 0x04;
inline constexpr std::uint8_t fifo_data = 0x05;
inline constexpr std::uint8_t id_data = 0x06;
inline constexpr std::uint8_t coretx_osc_i = 0x07;
inline constexpr std::uint8_t coretx_osc_ii = 0x08;
inline constexpr std::uint8_t coretx_osc_iii = 0x09;
inline constexpr std::uint8_t cko_pin = 0x0A;
inline constexpr std::uint8_t gpio1 = 0x0B;
inline constexpr std::uint8_t gpio2 = 0x0C;
inline constexpr std::uint8_t clock = 0x0D;
inline constexpr std::uint8_t data_rate = 0x0E;
inline constexpr std::uint8_t pll_i = 0x0F;
inline constexpr std::uint8_t pll_ii = 0x10;
inline constexpr std::uint8_t pll_iii = 0x11;
inline constexpr std::uint8_t pll_iv = 0x12;
inline constexpr std::uint8_t pll_v = 0x13;
inline constexpr std::uint8_t tx_i = 0x14;
inline constexpr std::uint8_t tx_ii = 0x15;
inline constexpr std::uint8_t delay_i = 0x16;
inline constexpr std::uint8_t delay_ii = 0x17;
inline constexpr std::uint8_t rx = 0x18;
inline constexpr std::uint8_t rx_gain_i = 0x19;
inline constexpr std::uint8_t rx_gain_iv = 0x1C;
inline constexpr std::uint8_t rssi_threshold = 0x1D;
inline constexpr std::uint8_t adc = 0x1E;
inline constexpr std::uint8_t code_i = 0x1F;
inline constexpr std::uint8_t code_ii = 0x20;
inline constexpr std::uint8_t if_calibration_i = 0x22;
inline constexpr std::uint8_t vco_current_calibration = 0x24;
inline constexpr std::uint8_t vco_sbcal_i = 0x25;
inline constexpr std::uint8_t vco_sbcal_ii = 0x26;
inline constexpr std::uint8_t battery_detect = 0x27;
inline constexpr std::uint8_t tx_test = 0x28;
inline constexpr std::uint8_t rx_demod_test_i = 0x29;
inline constexpr std::uint8_t rx_demod_test_ii = 0x2A;
inline constexpr std::uint8_t cpc = 0x2B;
inline constexpr std::uint8_t xtal_test = 0x2C;
inline constexpr std::uint8_t pll_test = 0x2D;
inline constexpr std::uint8_t vco_test_i = 0x2E;
inline constexpr std::uint8_t vco_test_ii = 0x2F;
inline constexpr std::uint8_t if_test = 0x30;
inline constexpr std::uint8_t rs_scale = 0x31;
inline constexpr std::uint8_t read = 0x40;
inline constexpr std::uint8_t standby = 0xA0;
inline constexpr std::uint8_t receive = 0xC0;
inline constexpr std::uint8_t transmit = 0xD0;
inline constexpr std::uint8_t reset_write_pointer = 0xE0;
inline constexpr std::uint8_t reset_read_pointer = 0xF0;
inline constexpr std::uint8_t mode_trer = 0x01;
inline constexpr std::uint8_t mode_crc_fail = 0x20;
inline constexpr std::uint8_t mode_fec_fail = 0x40;
inline constexpr std::uint8_t calibration_if = 0x01;
inline constexpr std::uint8_t calibration_vco = 0x02;
inline constexpr std::uint8_t if_calibration_fail = 0x10;
inline constexpr std::uint8_t reset = 0x00;
inline constexpr std::uint8_t gpio1_sdo = 0x19;
inline constexpr std::uint8_t gpio2_wtr = 0x01;
inline constexpr std::uint8_t signature = 0x9E;
inline constexpr std::uint8_t probe_mask = 0x5A;
inline constexpr auto settling_time = 1_ms;
} // namespace a7105

} // namespace coretx::firmware
