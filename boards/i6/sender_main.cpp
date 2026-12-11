// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/i6/board.hpp"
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
fw::usb::Session<Uart> session{};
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
    coretx::kl16::output<Io>(coretx::i6::elrs_enable, false);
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

extern "C" [[noreturn]] void coretx_i6_main() noexcept {
    *static_cast<volatile std::uint32_t*>(&__stack_limit) = Board::stack_marker;
    if (!Board::Hardware::initialize_clock())
        coretx_i6_fault();
    Io::initialize_timebase();
    auto& application = *::new (application_storage) Sender{};
    if (application.initialize() == fw::ApplicationState::fatal)
        coretx_i6_fault();
    Uart::initialize();
    asm volatile("cpsie i" ::: "memory");
    for (;;) {
        const auto state = application.service(Board::now_us());
        if (state == fw::ApplicationState::fatal || state == fw::ApplicationState::powered_off)
            coretx_i6_fault();
        Uart::set_enabled(application.serial_model_transfer_enabled());
        session.service(application, Board::now_us());
    }
}
