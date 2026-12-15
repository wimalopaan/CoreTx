// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/application.hpp"
#include "boards/common/usb_session.hpp"
#include "boards/i6/board.hpp"
#include "platform/kl16/native_io.hpp"
#include "platform/kl16/uart2.hpp"
#include "platform/kl16/watchdog.hpp"

#include <new>

#if !defined(__ARM_ARCH_6M__) || !defined(__thumb__) || __STDC_HOSTED__
#error "The FS-i6 sender requires a freestanding ARMv6-M Thumb build"
#endif

extern "C" [[noreturn]] void coretx_i6_fault() noexcept;

namespace coretx::kl16::sender_detail {
using Io = NativeIo;
namespace fw = coretx::firmware;
using Cop = kl16::Cop<Io>;

extern volatile std::uint32_t i6_rf_restart;
extern RfRestart rf_restart;
using BaseBoard = i6::Board<Io>;
struct Board : BaseBoard {
    struct Watchdog : BaseBoard::Watchdog {
        inline static bool reset_detected{};
        static std::uint32_t resets() noexcept { return reset_detected; }
        static void forget_rf() noexcept { i6_rf_restart = 0; }
    };
};

using Sender = fw::Application<Board>;
using Uart = Uart2<Io>;
struct UartDevice {
    static constexpr std::uint8_t board = 3;
#ifdef CORETX_LANGUAGE_DE
    static constexpr std::uint8_t language = 1;
#else
    static constexpr std::uint8_t language = 2;
#endif
};
extern fw::usb::Session<Uart, UartDevice> session;
alignas(Sender) extern std::byte application_storage[sizeof(Sender)];
} // namespace coretx::kl16::sender_detail

namespace coretx::kl16 {

struct Runtime {
    using Board = sender_detail::Board;
    using Sender = sender_detail::Sender;
    using Uart = sender_detail::Uart;

    [[noreturn]] static void halt(
        firmware::ApplicationFailure = firmware::ApplicationFailure::none) noexcept {
        coretx_i6_fault();
    }

    [[gnu::noinline]] static void prepare() noexcept {
        Board::Watchdog::reset_detected = sender_detail::Cop::start();
        sender_detail::rf_restart.boot(Board::Watchdog::reset_detected,
                                       sender_detail::i6_rf_restart);
        *static_cast<volatile std::uint32_t*>(&__stack_limit) = Board::stack_marker;
        if (!Board::Hardware::initialize_clock() || !NativeIo::initialize_timebase()) {
            halt();
        }
    }
    [[gnu::always_inline]] static Sender& application() noexcept {
        return *::new (sender_detail::application_storage) Sender{};
    }

    [[gnu::always_inline]] static void start() noexcept {
        Uart::initialize();
        asm volatile("cpsie i" ::: "memory");
    }
    static void before_service(Sender&) noexcept {}
    [[gnu::noinline]] static void after_service(Sender& sender) noexcept {
        Uart::set_enabled(sender.serial_model_transfer_enabled());
        const auto now = Board::now_us();
        sender_detail::session.service(sender, now);
        const auto uptime = now.count();
        if (sender_detail::rf_restart.resume_pending(uptime) &&
            (sender.menu().visible() || sender.resume_rf_after_watchdog(now))) {
            sender_detail::rf_restart.consume();
        }
        sender_detail::rf_restart.completed_cycle(sender.output() != firmware::RadioOutput::off,
                                                  sender_detail::i6_rf_restart);
        sender_detail::Cop::feed();
    }
    [[noreturn]] static void powered_off() noexcept { halt(); }
};
} // namespace coretx::kl16

namespace coretx::firmware {
using coretx::kl16::Runtime;
}
