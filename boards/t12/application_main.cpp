// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/t12/board.hpp"
#include "platform/stm32f2/native_io.hpp"

#if !defined(__ARM_ARCH_7M__) || !defined(__thumb__) || __STDC_HOSTED__
#error "The T12 application requires a freestanding Cortex-M3 Thumb build"
#endif

namespace {
using Io = coretx::stm32f2::NativeIo;
using Board = coretx::t12::Board<Io>;
using State = coretx::firmware::ApplicationState;
constinit coretx::firmware::Application<Board> sender{};

[[noreturn]] void fault() noexcept {
    Board::Hardware::safe_pins();
    for (;;) {
        for (unsigned phase = 0; phase < 12; ++phase) {
            coretx::stm32f2::drive<Io>(coretx::t12::backlight, phase >= 6 || (phase & 1U) != 0);
            for (std::uint32_t delay = 0; delay < 800'000; ++delay) {
                asm volatile("nop");
            }
        }
    }
}
} // namespace

extern "C" [[noreturn]] void coretx_t12_fault() noexcept { fault(); }

extern "C" [[noreturn]] void coretx_t12_main() noexcept {
    Board::Hardware::safe_pins();
    if (!Board::Hardware::initialize_clock()) {
        fault();
    }
    Io::initialize_timebase();
    *static_cast<volatile std::uint32_t*>(&__stack_limit) = Board::stack_marker;
    if (sender.initialize() == State::fatal) {
        fault();
    }
    for (;;) {
        switch (sender.service(Board::now_us())) {
        case State::fatal:
            fault();
        case State::powered_off:
            for (;;) {
                asm volatile("wfi");
            }
        default:
            break;
        }
    }
}
