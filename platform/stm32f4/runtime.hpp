// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <board.hpp> // Selected by the board target's include path.
#include "boards/common/application.hpp"
#include "platform/stm32f4/clock.hpp"
#include "platform/stm32f4/native_io.hpp"
#include "platform/stm32f4/watchdog.hpp"

#if !defined(__ARM_ARCH_7EM__) || !defined(__thumb__) || __STDC_HOSTED__
#error "The F4 application requires a freestanding Cortex-M4 Thumb build"
#endif

namespace coretx::stm32f4 {

struct Runtime {
    using Board = f4_board::Board<NativeIo>;
    using Sender = firmware::Application<Board>;
    static void prepare() noexcept {
        Board::power_off();
        output<NativeIo>(f4_board::Hardware::power_hold, true);
        if (!Watchdog<NativeIo>::start() || !initialize_hsi<NativeIo>()) {
            halt();
        }
        NativeIo::initialize_timebase();
        *static_cast<volatile std::uint32_t*>(&__stack_limit) = Board::stack_marker;
    }
    static Sender& application() noexcept { return sender_; }
    static void start() noexcept {
        if constexpr (std::tuple_size_v<firmware::ActiveCrsfModules<Board>> != 0) {
            __enable_irq();
        }
    }
    static void before_service(Sender&) noexcept {}
    static void after_service(Sender&) noexcept { Watchdog<NativeIo>::feed(); }
    [[noreturn]] static void halt(firmware::ApplicationFailure = {}) noexcept {
        Board::power_off();
        for (;;) {
            Watchdog<NativeIo>::feed();
        }
    }
    [[noreturn]] static void powered_off() noexcept {
        for (;;) {
            asm volatile("wfi");
        }
    }

  private:
    inline static constinit Sender sender_{};
};

} // namespace coretx::stm32f4

namespace coretx::firmware {
using coretx::stm32f4::Runtime;
}
