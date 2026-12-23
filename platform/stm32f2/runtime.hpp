// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/application.hpp"
#include "boards/t12/board.hpp"
#include "platform/stm32f2/native_io.hpp"
#if CORETX_USB
#include "boards/common/usb_session.hpp"
#include "platform/usb/device.hpp"
#endif

#if !defined(__ARM_ARCH_7M__) || !defined(__thumb__) || __STDC_HOSTED__
#error "The T12 application requires a freestanding Cortex-M3 Thumb build"
#endif

namespace coretx::stm32f2 {

struct Runtime {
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
#if CORETX_USB
        if (!firmware::usb::Link::initialize()) {
            halt();
        }
#endif
        NVIC_SetPriority(TIM6_DAC_IRQn, (1U << __NVIC_PRIO_BITS) - 1U);
        asm volatile("cpsie i" ::: "memory");
    }
    static void before_service([[maybe_unused]] Sender& sender) noexcept {
#if CORETX_USB
        firmware::usb::Link::service();
        usb_session_.service(sender, Board::now_us());
#endif
    }
    static void after_service(Sender&) noexcept {}
    [[noreturn]] static void powered_off() noexcept {
        for (;;) {
            asm volatile("wfi");
        }
    }

  private:
    inline static constinit Sender storage_{};
#if CORETX_USB
    struct UsbIdentity {
        static constexpr std::uint8_t board = 5;
#ifdef CORETX_LANGUAGE_DE
        static constexpr std::uint8_t language = 1;
#else
        static constexpr std::uint8_t language = 2;
#endif
    };
    inline static constinit firmware::usb::Session<firmware::usb::Link, UsbIdentity> usb_session_{};
#endif
};

} // namespace coretx::stm32f2

namespace coretx::firmware {
using coretx::stm32f2::Runtime;
}
