// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/application.hpp"
#include "boards/common/board.hpp"
#include "boards/common/usb_session.hpp"
#include "platform/stm32f072/mmio.hpp"
#include "platform/stm32f072/raw_serial.hpp"
#include "platform/stm32f072/usb/device.hpp"

#include <optional>
#include <type_traits>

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
using ModelLink = std::conditional_t<hw::features::raw_serial, hw::raw_serial::Link, hw::usb::Link>;
inline constexpr bool usb_cdc = hw::features::model_transfer && !hw::features::raw_serial;
struct UsbDevice {
    static constexpr std::uint8_t board = hw::features::i6s ? 2 : 1;
#ifdef CORETX_LANGUAGE_DE
    static constexpr std::uint8_t language = 1;
#else
    static constexpr std::uint8_t language = 2;
#endif
    static bool dfu_supported() noexcept { return Board::Bootloader::software_dfu_supported(); }
    static bool enter_dfu() noexcept {
        if (!Board::Bootloader::request_software_dfu()) {
            return false;
        }
        NVIC_SystemReset();
    }
};
template <typename Link>
constinit hw::usb::Session<Link, std::conditional_t<usb_cdc, UsbDevice, void>> model_session{};

template <typename Link> void service_model_transfer(Sender& application) noexcept {
    if constexpr (hw::features::model_transfer) {
        Link::service();
        model_session<Link>.service(application, Board::now_us());
    }
}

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
    const auto boot_ready = Board::bootloader_startup(usb_cdc);
    if ((Board::Watchdog::initialize() != hw::WatchdogError::none) || !boot_ready) {
        halt();
    }
    auto& application = application_storage.emplace();
    if (application.initialize() == hw::ApplicationState::fatal) {
        halt();
    }
    if (Board::Watchdog::start_runtime(Board::now_us()) != hw::WatchdogError::none) {
        halt();
    }
    if constexpr (hw::features::model_transfer) {
        if (!ModelLink::initialize()) {
            halt();
        }
    }
    for (;;) {
        service_model_transfer<ModelLink>(application);
        if (application.service(Board::now_us()) == hw::ApplicationState::fatal) {
            halt(static_cast<std::uint8_t>(0x80U | static_cast<unsigned>(application.failure())));
        }
        if (!Board::stack_intact()) {
            halt(static_cast<std::uint8_t>(0x80U |
                                           static_cast<unsigned>(hw::ApplicationFailure::stack)));
        }
        if (Board::Watchdog::service(Board::now_us()) != hw::WatchdogError::none) {
            halt();
        }
        Board::Watchdog::mark(0);
    }
}
