// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/application.hpp"
#include "boards/common/board.hpp"
#include "platform/stm32f072/mmio.hpp"
#ifdef CORETX_USB
#include "boards/common/usb_session.hpp"
#include "platform/stm32f072/usb/device.hpp"
#endif

#include <optional>

extern "C" {
// Exception number (IPSR) saved by startup's Default_Handler before halting.
constinit volatile std::uint32_t coretx_fault{};
}

namespace {

namespace hw = coretx::firmware;
using Board = hw::SenderBoard<hw::stm32f072::Mmio>;
using Sender = hw::Application<Board, Board::Input>;

// Construct in place in main, after startup hardware initialization.
constinit std::optional<Sender> application_storage{};
#ifdef CORETX_USB
constinit hw::usb::Session<hw::usb::Link> usb_session{};
#endif

[[noreturn]] void halt(const std::uint8_t failure = 0x80) noexcept {
    Board::Watchdog::record_failure(failure);
    Board::power_off();
    asm volatile("cpsid i");
    for (;;) {
        asm volatile("wfi");
    }
}

} // namespace

extern "C" [[noreturn]] int main() noexcept {
    Board::prepare_power();
    Board::power_off();
    const auto boot_ready = Board::bootloader_startup();
    if ((Board::Watchdog::initialize() != hw::WatchdogError::none) || !boot_ready) {
        halt();
    }
    auto &application = application_storage.emplace();
    if (application.initialize() == hw::ApplicationState::fatal) {
        halt();
    }
    if (Board::Watchdog::start_runtime(Board::now_us()) != hw::WatchdogError::none) {
        halt();
    }
#ifdef CORETX_USB
    if (!hw::usb::initialize())
        halt();
#endif
    for (;;) {
#ifdef CORETX_USB
        hw::usb::service();
        usb_session.service(application, Board::now_us());
#endif
        if (application.service(Board::now_us()) == hw::ApplicationState::fatal) {
            halt(static_cast<std::uint8_t>(0x80U | static_cast<unsigned>(application.failure())));
        }
        if (!Board::stack_intact())
            halt(static_cast<std::uint8_t>(0x80U |
                                           static_cast<unsigned>(hw::ApplicationFailure::stack)));
        if (Board::Watchdog::service(Board::now_us()) != hw::WatchdogError::none) {
            halt();
        }
        Board::Watchdog::mark(0);
    }
}
