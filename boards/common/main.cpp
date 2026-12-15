// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/sender_loop.hpp"

#if defined(CORETX_STM32F407) && CORETX_STM32F407
#include "platform/stm32f4/crsf_irq.hpp"
#include "platform/stm32f4/sender_runtime.hpp"
using Runtime = coretx::stm32f4::SenderRuntime;

extern "C" [[noreturn]] void coretx_stm32f4_fault() noexcept { Runtime::halt(); }
#if CORETX_CRSF
extern "C" [[noreturn]] void Default_Handler() noexcept;
namespace {
template <IRQn_Type Irq> void dispatch_crsf_irq() noexcept {
    using Modules = coretx::firmware::ActiveCrsfModules<Runtime::Board>;
    if constexpr (constexpr auto handler = coretx::stm32f4::crsf_irq_handler<Irq, Modules>(); handler) {
        handler();
    } else {
        Default_Handler();
    }
}
} // namespace

#define CORETX_CRSF_IRQ_HANDLER(name) \
    extern "C" void name##_IRQHandler() noexcept { dispatch_crsf_irq<name##_IRQn>(); }
CORETX_CRSF_IRQ_HANDLER(DMA1_Stream1)
CORETX_CRSF_IRQ_HANDLER(DMA1_Stream3)
CORETX_CRSF_IRQ_HANDLER(DMA1_Stream5)
CORETX_CRSF_IRQ_HANDLER(DMA1_Stream6)
CORETX_CRSF_IRQ_HANDLER(USART2)
CORETX_CRSF_IRQ_HANDLER(USART3)
CORETX_CRSF_IRQ_HANDLER(DMA2_Stream1)
CORETX_CRSF_IRQ_HANDLER(DMA2_Stream6)
CORETX_CRSF_IRQ_HANDLER(USART6)
#undef CORETX_CRSF_IRQ_HANDLER
#endif
#elif defined(CORETX_T12) && CORETX_T12
#include "platform/stm32f2/sender_runtime.hpp"
using Runtime = coretx::stm32f2::SenderRuntime;
#else
#include "platform/stm32f072/sender_runtime.hpp"
using Runtime = coretx::firmware::stm32f072::SenderRuntime;

extern "C" {
// Exception number (IPSR) saved by startup's Default_Handler before halting.
constinit volatile std::uint32_t coretx_fault{};
}
#endif

extern "C" [[noreturn]] int main() noexcept {
    coretx::firmware::run_sender<Runtime>();
}
