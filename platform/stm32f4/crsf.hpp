// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/stm32f4/gpio.hpp"
#include "platform/stm32f4/clock.hpp"
#include "platform/stm32/crsf_half_duplex.hpp"

namespace coretx::stm32f4 {

template <typename Io, typename Pins> struct CrsfBay {
    static constexpr auto uart_clock_hz = apb1_clock_hz;
    static constexpr std::uint32_t ring_size = 512;
    static constexpr bool fail_on_invalid_baud = false;
    static constexpr bool reserve_tx_wire_time = true;
    static constexpr bool wait_for_rx_quiet = true;
    static constexpr bool send_multiswitch = true;
    static constexpr bool discard_on_uart_error = false;

    static void power_off() noexcept {
        output<Io>(Pins::module_external_power, false);
        output<Io>(Pins::module_direction, false);
        configure<Io>(Pins::module_tx, 0);
        configure<Io>(Pins::module_rx, 0);
    }
    static void alternate() noexcept {
        stm32f4::alternate<Io>(Pins::module_tx, 7);
        stm32f4::alternate<Io>(Pins::module_rx, 7);
    }
    static void power_on() noexcept { drive<Io>(Pins::module_external_power, true); }
    static void direction(bool transmit) noexcept { drive<Io>(Pins::module_direction, transmit); }
    static bool wait_for(std::uintptr_t address, std::uint32_t mask, std::uint32_t expected) noexcept {
        return stm32f4::wait_for<Io>(address, mask, expected);
    }
};

using CrsfDiscovery = crsf::config::BasicClient<crsf::config::Limits{
    2, 256, firmware::tuning::crsf_remote_timeout_ms, firmware::tuning::crsf_remote_retries, 1}>;

namespace detail {
#if defined(CORETX_STM32F407) && CORETX_STM32F407 && CORETX_CRSF && CORETX_MULTI_CRSF
static_assert(firmware::tuning::crsf_cache_bytes + 3 * sizeof(CrsfDiscovery) <= 64 * 1024,
              "CCM must hold the parameter pool and all three discovery clients");
inline constinit CrsfDiscovery discovery1 [[gnu::section(".ccm_bss.crsf_discovery1")]] {};
inline constinit CrsfDiscovery discovery2 [[gnu::section(".ccm_bss.crsf_discovery2")]] {};
inline constinit CrsfDiscovery discovery3 [[gnu::section(".ccm_bss.crsf_discovery3")]] {};
#endif
}

template <std::size_t Link>
constexpr CrsfDiscovery* ccm_discovery() noexcept {
    static_assert(Link < 3);
#if defined(CORETX_STM32F407) && CORETX_STM32F407 && CORETX_CRSF && CORETX_MULTI_CRSF
    return std::array{&detail::discovery1, &detail::discovery2, &detail::discovery3}[Link];
#else
    return nullptr;
#endif
}

template <typename Io, typename Pins, typename Client, bool Multi = false>
using Crsf = stm32::CrsfHalfDuplex<Io, CrsfBay<Io, Pins>, Client, CrsfDiscovery, Multi,
                                Multi ? ccm_discovery<0>() : nullptr>;

} // namespace coretx::stm32f4
