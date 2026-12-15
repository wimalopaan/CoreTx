// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform/stm32f4/crsf_irq.hpp"
#include "platform/stm32f4/runtime.hpp"

using coretx::stm32f4::Runtime;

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
#if CORETX_POCKET && CORETX_MULTI_CRSF
CORETX_CRSF_IRQ_HANDLER(USART1)
CORETX_CRSF_IRQ_HANDLER(DMA2_Stream2)
CORETX_CRSF_IRQ_HANDLER(DMA2_Stream7)
#endif
#undef CORETX_CRSF_IRQ_HANDLER
#endif
