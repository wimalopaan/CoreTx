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

#if CORETX_CRSF
extern "C" void USART2_IRQHandler() noexcept { Runtime::Board::ExternalRFModule::interrupt(); }
#endif
