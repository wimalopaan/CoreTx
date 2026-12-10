// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/t12/board.hpp"
#include "platform/stm32f2/native_io.hpp"

#if !defined(__ARM_ARCH_7M__) || !defined(__thumb__) || __STDC_HOSTED__
#error "The T12 application requires a freestanding Cortex-M3 Thumb build"
#endif

namespace coretx::stm32f2 {

struct SenderRuntime {
    using Board = t12::Board<NativeIo>;
    using Sender = firmware::Application<Board>;

    [[noreturn]] static void
        halt(firmware::ApplicationFailure = firmware::ApplicationFailure::none) noexcept;

    static void prepare() noexcept {
        Board::Hardware::safe_pins();
        if (!Board::Hardware::initialize_clock()) {
            halt();
        }
        NativeIo::initialize_timebase();
        *static_cast<volatile std::uint32_t*>(&__stack_limit) = Board::stack_marker;
    }
    static Sender& application() noexcept { return storage_; }

    static void start() noexcept {
#if CORETX_CRSF
        asm volatile("cpsie i" ::: "memory");
#endif
    }
    static void before_service(Sender&) noexcept {}
    static void after_service() noexcept {}
    [[noreturn]] static void powered_off() noexcept {
        for (;;) {
            asm volatile("wfi");
        }
    }

  private:
    inline static constinit Sender storage_{};
};

} // namespace coretx::stm32f2
