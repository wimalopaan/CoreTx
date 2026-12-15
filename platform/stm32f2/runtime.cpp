// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform/stm32f2/runtime.hpp"

namespace coretx::stm32f2 {

[[noreturn]] void Runtime::halt(firmware::ApplicationFailure) noexcept {
    asm volatile("cpsid i" ::: "memory");
    Board::Hardware::safe_pins();
    for (;;) {
        for (unsigned phase = 0; phase < 12; ++phase) {
            drive<NativeIo>(t12::backlight, phase < 6 && (phase & 1U) == 0);
            for (std::uint32_t delay = 0; delay < 800'000; ++delay) {
                asm volatile("nop");
            }
        }
    }
}
} // namespace coretx::stm32f2

using coretx::stm32f2::Runtime;

extern "C" [[noreturn]] void coretx_t12_fault() noexcept { Runtime::halt(); }
extern "C" void TIM6_DAC_IRQHandler() noexcept { Runtime::Board::Inputs::Buzzer::interrupt(); }

#if CORETX_CRSF
extern "C" void DMA1_Stream5_IRQHandler() noexcept { Runtime::Board::ExternalRFModule::rx_interrupt(); }
extern "C" void DMA1_Stream6_IRQHandler() noexcept { Runtime::Board::ExternalRFModule::tx_interrupt(); }
extern "C" void USART2_IRQHandler() noexcept { Runtime::Board::ExternalRFModule::usart_interrupt(); }
#endif
