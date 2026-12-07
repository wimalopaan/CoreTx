// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform/stm32f072/raw_serial.hpp"
#include "platform/stm32f072/platform.hpp"

namespace {
namespace serial = coretx::firmware::raw_serial;
constinit serial::Uart uart{};

struct InterruptGuard {
    std::uint32_t previous{__get_PRIMASK()};
    InterruptGuard() noexcept { __disable_irq(); }
    ~InterruptGuard() { __set_PRIMASK(previous); }
};
} // namespace

extern "C" void SysTick_Handler() noexcept {
    const bool tx = uart.tick((GPIOA->IDR & (1U << 11U)) != 0);
    GPIOA->BSRR = tx ? (1U << 12U) : (1U << 28U);
}

namespace coretx::firmware::raw_serial {

bool initialize() noexcept {
    constexpr auto sample_hz = baud_rate * Uart::samples_per_bit;
    static_assert(stm32f072::cpu_hz % sample_hz == 0);
    const InterruptGuard guard{};
    SysTick->CTRL = 0;
    uart = {};
    RCC->AHBENR |= RCC_AHBENR_GPIOAEN;
    (void)RCC->AHBENR;
    // Disconnect any USB pull-up left by an earlier peripheral configuration.
    RCC->APB1RSTR |= RCC_APB1RSTR_USBRST;
    RCC->APB1RSTR &= ~RCC_APB1RSTR_USBRST;
    constexpr auto mode_mask = (3U << 22U) | (3U << 24U);
    GPIOA->BSRR = 1U << 12U;
    GPIOA->OTYPER &= ~(1U << 12U);
    GPIOA->OSPEEDR &= ~mode_mask;
    GPIOA->PUPDR = (GPIOA->PUPDR & ~mode_mask) | (1U << 22U);
    GPIOA->MODER = (GPIOA->MODER & ~mode_mask) | (1U << 24U);
    SysTick->LOAD = stm32f072::cpu_hz / sample_hz - 1U;
    SysTick->VAL = 0;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
    NVIC_SetPriority(SysTick_IRQn, 2);
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_TICKINT_Msk | SysTick_CTRL_ENABLE_Msk;
    return true;
}

bool Link::take_error() noexcept {
    const InterruptGuard guard{};
    return uart.take_error();
}
std::size_t Link::read(std::uint8_t *const bytes, const std::size_t size) noexcept {
    const InterruptGuard guard{};
    return uart.read({bytes, size});
}
std::size_t Link::write(const std::uint8_t *const bytes, const std::size_t size) noexcept {
    const InterruptGuard guard{};
    return uart.write({bytes, size});
}
} // namespace coretx::firmware::raw_serial
