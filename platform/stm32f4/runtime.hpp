// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/application.hpp"
#include "platform/stm32f4/clock.hpp"
#include "platform/stm32f4/native_io.hpp"
#include "platform/stm32f4/watchdog.hpp"
#if CORETX_USB
#include "boards/common/usb_session.hpp"
#include "platform/usb/device.hpp"
#endif

#if !defined(__ARM_ARCH_7EM__) || !defined(__thumb__) || __STDC_HOSTED__
#error "The F4 application requires a freestanding Cortex-M4 Thumb build"
#endif

namespace coretx::stm32f4 {

template <typename RadioBoard> struct Runtime {
    using Board = RadioBoard;
    using Sender = firmware::Application<Board>;
    static void prepare() noexcept {
        Board::power_off();
        output<NativeIo>(Board::Hardware::power_hold, true);
        if (!Watchdog<NativeIo>::start() ||
            !initialize_clock<NativeIo, Board::Hardware::hse_mhz>()) {
            halt();
        }
        NativeIo::initialize_timebase();
        timebase_ready_ = true;
        *static_cast<volatile std::uint32_t*>(&__stack_limit) = Board::stack_marker;
    }
    static Sender& application() noexcept { return sender_; }
    static void start() noexcept {
#if CORETX_USB
        if (!firmware::usb::Link::initialize()) {
            halt();
        }
        __enable_irq();
#else
        if constexpr (std::tuple_size_v<firmware::ActiveCrsfModules<Board>> != 0) {
            __enable_irq();
        }
#endif
    }
    static void before_service([[maybe_unused]] Sender& sender) noexcept {
#if CORETX_USB
        firmware::usb::Link::service();
        usb_session_.service(sender, Board::now_us());
#endif
    }
    static void after_service(Sender&) noexcept { Watchdog<NativeIo>::feed(); }
    [[noreturn]] static void halt(firmware::ApplicationFailure = {}) noexcept {
        Board::power_off();
        configure<NativeIo>(Board::Hardware::power_button, 0, 1);
        firmware::PowerButton power;
        for (;;) {
            Watchdog<NativeIo>::feed();
            if (timebase_ready_ && power.update(Board::now_us(), Board::power_button_pressed())) {
                // Do not touch the display or storage after a fatal fault.
                Board::release_power_latch();
                powered_off();
            }
        }
    }
    [[noreturn]] static void powered_off() noexcept {
        for (;;) {
            asm volatile("wfi");
        }
    }

  private:
    inline static bool timebase_ready_{};
    inline static constinit Sender sender_{};
#if CORETX_USB
    struct UsbIdentity {
        static constexpr std::uint8_t board = firmware::features::x9e ? 4 : 6;
#ifdef CORETX_LANGUAGE_DE
        static constexpr std::uint8_t language = 1;
#else
        static constexpr std::uint8_t language = 2;
#endif
    };
    inline static constinit firmware::usb::Session<firmware::usb::Link, UsbIdentity> usb_session_{};
#endif
};

} // namespace coretx::stm32f4
