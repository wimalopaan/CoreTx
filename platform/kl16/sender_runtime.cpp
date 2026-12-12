// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/i6/board.hpp"
#include "boards/common/sender_loop.hpp"
#include "boards/common/usb_session.hpp"
#include "platform/kl16/dma.hpp"
#include "platform/kl16/native_io.hpp"
#include "platform/kl16/uart2.hpp"

#include <new>

#if !defined(__ARM_ARCH_6M__) || !defined(__thumb__) || __STDC_HOSTED__
#error "The FS-i6 sender requires a freestanding ARMv6-M Thumb build"
#endif

namespace {
using Io = coretx::kl16::NativeIo;
using Board = coretx::i6::Board<Io>;
namespace fw = coretx::firmware;

using Sender = fw::Application<Board>;
using Uart = coretx::kl16::Uart2<Io>;
struct UartDevice {
    static constexpr std::uint8_t board = 3;
#ifdef CORETX_LANGUAGE_DE
    static constexpr std::uint8_t language = 1;
#else
    static constexpr std::uint8_t language = 2;
#endif
};
fw::usb::Session<Uart, UartDevice> session{};
// Keep the app in .bss instead of storing its full initial state in flash.
alignas(Sender) std::byte application_storage[sizeof(Sender)];
} // namespace

extern "C" void DMA2_IRQHandler() noexcept { Uart::dma_rx_interrupt(); }
#if CORETX_CRSF
extern "C" void DMA0_IRQHandler() noexcept { Board::ExternalRFModule::dma_rx_interrupt(); }
#endif

extern "C" void coretx_i6_safe_pins() noexcept {
    Io::write32(coretx::kl16::registers::copc, 0);
    Board::Hardware::hold_rf_off();
    coretx::kl16::input<Io>(coretx::i6::elrs_enable);
    coretx::kl16::input<Io>({coretx::kl16::Port::a, 1});
    coretx::kl16::input<Io>({coretx::kl16::Port::a, 2});
    coretx::kl16::dma::stop_all<Io>();
}

extern "C" [[noreturn]] void coretx_i6_fault() noexcept {
    coretx_i6_safe_pins();
    coretx::kl16::output<Io>(coretx::i6::backlight, false);
    for (bool on = true;; on = !on) {
        coretx::kl16::drive<Io>(coretx::i6::backlight, on);
        for (std::uint32_t delay = 0; delay < 800'000; ++delay)
            asm volatile("nop");
    }
}

namespace {
struct SenderRuntime {
    using Board = coretx::i6::Board<Io>;

    [[noreturn]] static void halt(fw::ApplicationFailure = fw::ApplicationFailure::none) noexcept {
        coretx_i6_fault();
    }

    // Inline the KL16 hooks to keep the dual-RF build within 64 KiB.
    [[gnu::always_inline]] static void prepare() noexcept {
        *static_cast<volatile std::uint32_t*>(&__stack_limit) = Board::stack_marker;
        if (!Board::Hardware::initialize_clock() || !Io::initialize_timebase()) {
            halt();
        }
    }
    [[gnu::always_inline]] static Sender& application() noexcept {
        return *::new (application_storage) Sender{};
    }

    [[gnu::always_inline]] static void start() noexcept {
        Uart::initialize();
        asm volatile("cpsie i" ::: "memory");
    }
    static void before_service(Sender&) noexcept {}
    [[gnu::always_inline]] static void after_service(Sender& sender) noexcept {
        Uart::set_enabled(sender.serial_model_transfer_enabled());
        session.service(sender, Board::now_us());
    }
    [[noreturn]] static void powered_off() noexcept { halt(); }
};
} // namespace

extern "C" [[noreturn]] int main() noexcept {
    fw::run_sender<SenderRuntime>();
}
