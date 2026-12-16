// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/application.hpp"
#include "platform/stm32f072/board.hpp"
#include "boards/common/usb_session.hpp"
#include "platform/stm32f072/native_io.hpp"
#include "platform/stm32f072/raw_serial.hpp"
#include "platform/usb/device.hpp"

#include <optional>
#include <type_traits>

namespace coretx::firmware::stm32f072 {

struct Runtime {
    using ModelLink = std::conditional_t<features::raw_serial, raw_serial::Link, usb::Link>;
    using Board = stm32f072::Board<Mmio>;
    using Sender = Application<Board, Board::Input>;

    [[noreturn]] static void halt(ApplicationFailure failure = ApplicationFailure::none) noexcept {
        Board::Watchdog::record_failure(
            static_cast<std::uint8_t>(0x80U | static_cast<unsigned>(failure)));
        Board::power_off();
        asm volatile("cpsid i");
        for (;;) {
            asm volatile("wfi");
        }
    }

    static void prepare() noexcept {
        Board::prepare_power();
        Board::power_off();
        const auto boot_ready = Board::bootloader_startup(usb_cdc);
        if ((Board::Watchdog::initialize() != WatchdogError::none) || !boot_ready) {
            halt();
        }
    }
    static Sender& application() noexcept { return storage_.emplace(); }

    static void start() noexcept {
        if (Board::Watchdog::start_runtime(Board::now_us()) != WatchdogError::none) {
            halt();
        }
        if constexpr (features::model_transfer) {
            if (!ModelLink::initialize()) {
                halt();
            }
        }
    }

    template <typename Link = ModelLink> static void before_service(Sender& application) noexcept {
        if constexpr (features::model_transfer) {
            Link::service();
            model_session<Link>.service(application, Board::now_us());
        }
    }
    static void after_service(Sender&) noexcept {
        if (!Board::stack_intact()) {
            halt(ApplicationFailure::stack);
        }
        if (Board::Watchdog::service(Board::now_us()) != WatchdogError::none) {
            halt();
        }
        Board::Watchdog::mark(0);
    }
    static void powered_off() noexcept {}

  private:
    // Construct in place after startup hardware initialization.
    inline static constinit std::optional<Sender> storage_{};
    inline static constexpr bool usb_cdc = features::model_transfer && !features::raw_serial;

    struct UsbDevice {
        static constexpr std::uint8_t board = features::i6s ? 2 : 1;
#ifdef CORETX_LANGUAGE_DE
        static constexpr std::uint8_t language = 1;
#else
        static constexpr std::uint8_t language = 0;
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
    inline static constinit usb::Session<Link, std::conditional_t<usb_cdc, UsbDevice, void>>
        model_session{};
};

} // namespace coretx::firmware::stm32f072

namespace coretx::firmware {
using stm32f072::Runtime;
}
