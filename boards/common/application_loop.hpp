// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/application.hpp"

namespace coretx::firmware {

template <typename Runtime> [[noreturn, gnu::always_inline]] inline void run_application() noexcept {
    Runtime::prepare();
    auto& application = Runtime::application();
    if (application.initialize() == ApplicationState::fatal) {
        Runtime::halt();
    }
    Runtime::start();
    for (;;) {
        Runtime::before_service(application);
        switch (application.service(Runtime::Board::now_us())) {
        case ApplicationState::fatal:
            Runtime::halt(application.failure());
        case ApplicationState::powered_off:
            Runtime::powered_off();
            break;
        default:
            break;
        }
        Runtime::after_service(application);
    }
}

} // namespace coretx::firmware
