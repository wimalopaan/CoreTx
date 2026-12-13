// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/i6/board.hpp"
#include "boards/common/sender_loop.hpp"
#include "boards/common/usb_session.hpp"
#include "platform/kl16/dma.hpp"
#include "platform/kl16/native_io.hpp"
#include "platform/kl16/uart2.hpp"
#include "platform/kl16/watchdog.hpp"

#include <new>

#if !defined(__ARM_ARCH_6M__) || !defined(__thumb__) || __STDC_HOSTED__
#error "The FS-i6 sender requires a freestanding ARMv6-M Thumb build"
#endif

namespace {
using Io = coretx::kl16::NativeIo;
namespace fw = coretx::firmware;
using Cop = coretx::kl16::Cop<Io>;

[[gnu::section(".noinit")]] constinit volatile std::uint32_t i6_rf_restart;
constinit coretx::kl16::RfRestart rf_restart{};
using BaseBoard = coretx::i6::Board<Io>;
struct Board : BaseBoard {
    struct Watchdog : BaseBoard::Watchdog {
        inline static bool reset_detected{};
        static std::uint32_t resets() noexcept { return reset_detected; }
        static void forget_rf() noexcept { i6_rf_restart = 0; }
    };
};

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
    Board::Hardware::hold_rf_off();
    coretx::kl16::input<Io>(coretx::i6::elrs_enable);
    coretx::kl16::input<Io>({coretx::kl16::Port::a, 1});
    coretx::kl16::input<Io>({coretx::kl16::Port::a, 2});
    coretx::kl16::dma::stop_all<Io>();
}

extern "C" [[noreturn]] void coretx_i6_fault() noexcept {
    using namespace coretx::kl16;
    constexpr auto pin = coretx::i6::backlight;
    Board::Watchdog::forget_rf();
    coretx_i6_safe_pins();
    output<Io>(pin, false);
    for (;;) {
        Io::write32(gpio(pin.port) + offsetof(GPIO_Type, PTOR), mask(pin));
        for (std::uint32_t delay = 0; delay < 800'000; ++delay)
            asm volatile("nop");
    }
}

namespace {
struct SenderRuntime {
    using Board = ::Board;

    [[noreturn]] static void halt(fw::ApplicationFailure = fw::ApplicationFailure::none) noexcept {
        coretx_i6_fault();
    }

    [[gnu::noinline]] static void prepare() noexcept {
        Board::Watchdog::reset_detected = Cop::start();
        rf_restart.boot(Board::Watchdog::reset_detected, i6_rf_restart);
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
    [[gnu::noinline]] static void after_service(Sender& sender) noexcept {
        Uart::set_enabled(sender.serial_model_transfer_enabled());
        const auto now = Board::now_us();
        session.service(sender, now);
        const auto uptime = now.count();
        if (rf_restart.resume_pending(uptime) &&
            (sender.menu().visible() || sender.resume_rf_after_watchdog(now))) {
            rf_restart.consume();
        }
        rf_restart.completed_cycle(sender.output() != fw::RadioOutput::off, i6_rf_restart);
        Cop::feed();
    }
    [[noreturn]] static void powered_off() noexcept { halt(); }
};
} // namespace

extern "C" [[noreturn]] int main() noexcept {
    fw::run_sender<SenderRuntime>();
}
