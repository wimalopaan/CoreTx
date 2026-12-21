// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/crsf_client.hpp"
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

using CrsfDiscovery = firmware::CrsfDiscoveryClient;

namespace detail {
#if defined(CORETX_STM32F407) && CORETX_STM32F407 && CORETX_CRSF && CORETX_MULTI_CRSF
// Keep the larger device lists in SRAM so they do not reduce the CCM parameter pool.
inline constinit CrsfDiscovery discovery1{};
inline constinit CrsfDiscovery discovery2{};
inline constinit CrsfDiscovery discovery3{};
#endif
}

template <std::size_t Link>
constexpr CrsfDiscovery* discovery_client() noexcept {
    static_assert(Link < 3);
#if defined(CORETX_STM32F407) && CORETX_STM32F407 && CORETX_CRSF && CORETX_MULTI_CRSF
    return std::array{&detail::discovery1, &detail::discovery2, &detail::discovery3}[Link];
#else
    return nullptr;
#endif
}

template <typename Io, typename Pins, typename Client, bool Multi = false>
using Crsf = stm32::CrsfHalfDuplex<Io, CrsfBay<Io, Pins>, Client, CrsfDiscovery, Multi,
                                Multi ? discovery_client<0>() : nullptr>;

} // namespace coretx::stm32f4
