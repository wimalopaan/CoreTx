// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/application.hpp"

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
    using State = coretx::firmware::ApplicationState;
    Runtime::prepare();
    auto& application = Runtime::application();
    if (application.initialize() == State::fatal) {
        Runtime::halt();
    }
    Runtime::start();
    for (;;) {
        Runtime::before_service(application);
        switch (application.service(Runtime::Board::now_us())) {
        case State::fatal:
            Runtime::halt(application.failure());
        case State::powered_off:
            Runtime::powered_off();
            break;
        default:
            break;
        }
        Runtime::after_service();
    }
}
