// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/sender_loop.hpp"

#if defined(CORETX_STM32F407) && CORETX_STM32F407
#include "platform/stm32f4/sender_runtime.hpp"
using Runtime = coretx::stm32f4::SenderRuntime;

extern "C" [[noreturn]] void coretx_stm32f4_fault() noexcept { Runtime::halt(); }
#if CORETX_X9E && CORETX_CRSF
extern "C" void DMA1_Stream5_IRQHandler() { Runtime::Board::ExternalRFModule::rx_interrupt(); }
extern "C" void DMA1_Stream6_IRQHandler() { Runtime::Board::ExternalRFModule::tx_interrupt(); }
extern "C" void USART2_IRQHandler() { Runtime::Board::ExternalRFModule::usart_interrupt(); }
#if CORETX_MULTI_CRSF
extern "C" void DMA1_Stream1_IRQHandler() { Runtime::Board::ThirdExternalRFModule::rx_interrupt(); }
extern "C" void DMA1_Stream3_IRQHandler() { Runtime::Board::ThirdExternalRFModule::tx_interrupt(); }
extern "C" void USART3_IRQHandler() { Runtime::Board::ThirdExternalRFModule::usart_interrupt(); }
extern "C" void DMA2_Stream1_IRQHandler() { Runtime::Board::SecondExternalRFModule::rx_interrupt(); }
extern "C" void DMA2_Stream6_IRQHandler() { Runtime::Board::SecondExternalRFModule::tx_interrupt(); }
extern "C" void USART6_IRQHandler() { Runtime::Board::SecondExternalRFModule::usart_interrupt(); }
#endif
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
