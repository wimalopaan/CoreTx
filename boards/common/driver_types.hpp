// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/utility/time.hpp"
#include "coretx/ui/translation.hpp"

namespace coretx::firmware {
using literals::operator""_us;
using literals::operator""_ms;

enum class ClickTone : std::uint8_t { control, multiswitch };
enum class LcdError : std::uint8_t { none, not_initialized, frame_busy };
enum class AdcError : std::uint8_t {
    none,
    not_initialized,
    calibration,
    ready,
    overrun,
    timeout,
    sequence,
    dma
};
enum class ScanEvent : std::uint8_t { pending, complete, failed };

[[nodiscard]] constexpr const char* error_message(const AdcError error) noexcept {
    switch (error) {
    case AdcError::none:
        return nullptr;
    case AdcError::not_initialized:
        return coretx::ui::tr::not_initialized;
    case AdcError::calibration:
        return coretx::ui::tr::cal_timeout;
    case AdcError::ready:
        return coretx::ui::tr::ready_timeout;
    case AdcError::overrun:
        return coretx::ui::tr::overrun;
    case AdcError::timeout:
        return coretx::ui::tr::scan_timeout;
    case AdcError::sequence:
        return coretx::ui::tr::scan_length;
    case AdcError::dma:
        return coretx::ui::tr::dma_transfer;
    }
    return coretx::ui::tr::unknown_adc_error;
}

namespace stm32f072 {
enum class HardwareError : std::uint8_t {
    none,
    hsi_ready,
    hsi_switch,
    oscillators_off,
    hse_ready,
    flash_latency,
    pll_ready,
    pll_switch,
    timer_stopped,
    stack_guard,
    watchdog,
    bootloader
};
} // namespace stm32f072
} // namespace coretx::firmware
