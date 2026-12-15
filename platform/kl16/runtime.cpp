// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform/kl16/dma.hpp"
#include "platform/kl16/runtime.hpp"

namespace coretx::kl16::sender_detail {
[[gnu::section(".noinit")]] constinit volatile std::uint32_t i6_rf_restart;
constinit RfRestart rf_restart{};
fw::usb::Session<Uart, UartDevice> session{};
// Keep the app in .bss instead of storing its full initial state in flash.
alignas(Sender) std::byte application_storage[sizeof(Sender)];
} // namespace coretx::kl16::sender_detail

using coretx::kl16::sender_detail::Board;
using coretx::kl16::sender_detail::Io;
using coretx::kl16::sender_detail::Uart;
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
