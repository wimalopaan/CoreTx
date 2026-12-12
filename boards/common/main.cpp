// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/sender_loop.hpp"

#if defined(CORETX_T12) && CORETX_T12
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
