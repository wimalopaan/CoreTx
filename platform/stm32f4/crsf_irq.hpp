// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <tuple>
#include <type_traits>

namespace coretx::stm32f4 {

using CrsfIrqHandler = void (*)() noexcept;

namespace crsf_irq_detail {
template <auto Irq, typename Module>
consteval bool claims_irq() noexcept {
    static_assert(Module::rx_irq != Module::tx_irq && Module::rx_irq != Module::usart_irq &&
                  Module::tx_irq != Module::usart_irq, "CRSF transport IRQs must be distinct");
    return Irq == Module::rx_irq || Irq == Module::tx_irq || Irq == Module::usart_irq;
}

template <auto Irq, typename Module>
consteval CrsfIrqHandler handler() noexcept {
    if constexpr (Irq == Module::rx_irq) {
        return &Module::rx_interrupt;
    } else if constexpr (Irq == Module::tx_irq) {
        return &Module::tx_interrupt;
    } else if constexpr (Irq == Module::usart_irq) {
        return &Module::usart_interrupt;
    } else {
        return nullptr;
    }
}
} // namespace crsf_irq_detail

template <auto Irq, typename Modules>
consteval CrsfIrqHandler crsf_irq_handler() noexcept {
    return []<typename... Entries>(std::type_identity<std::tuple<Entries...>>) {
        constexpr auto matches =
            (0 + ... + crsf_irq_detail::claims_irq<Irq, typename Entries::Module>());
        static_assert(matches <= 1, "multiple CRSF transports claim the same IRQ");
        CrsfIrqHandler selected = nullptr;
        ([&] {
            if constexpr (crsf_irq_detail::claims_irq<Irq, typename Entries::Module>()) {
                selected = crsf_irq_detail::handler<Irq, typename Entries::Module>();
            }
        }(), ...);
        return selected;
    }(std::type_identity<Modules>{});
}

} // namespace coretx::stm32f4
