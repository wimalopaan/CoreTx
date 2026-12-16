// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform/stm32f072/raw_serial.hpp"
#include "platform/stm32f072/hardware.hpp"
#include "platform/stm32f072/native_io.hpp"

namespace {
namespace serial = coretx::firmware::raw_serial;
namespace chip = coretx::firmware::stm32f072;
using Uart = serial::Uart<chip::Mmio>;
static_assert(chip::Hardware::clock_timer != Uart::timer_number &&
                  chip::Hardware::buzzer_timer != Uart::timer_number,
              "Raw Serial reserves TIM3");
constinit Uart uart{};

struct InterruptGuard {
    std::uint32_t previous{__get_PRIMASK()};
    InterruptGuard() noexcept { __disable_irq(); }
    ~InterruptGuard() {
        __DMB();
        __set_PRIMASK(previous);
    }
};
} // namespace

extern "C" void EXTI4_15_IRQHandler() noexcept { uart.edge_interrupt(); }
extern "C" void TIM3_IRQHandler() noexcept { uart.timer_interrupt(); }

namespace coretx::firmware::raw_serial {

bool initialize() noexcept {
    const InterruptGuard guard{};
    uart.initialize();
    return true;
}

bool Link::take_error() noexcept {
    const InterruptGuard guard{};
    return uart.take_error();
}
std::size_t Link::read(std::uint8_t* const bytes, const std::size_t size) noexcept {
    const InterruptGuard guard{};
    return uart.read({bytes, size});
}
std::size_t Link::write(const std::uint8_t* const bytes, const std::size_t size) noexcept {
    const InterruptGuard guard{};
    return uart.write({bytes, size});
}
} // namespace coretx::firmware::raw_serial
