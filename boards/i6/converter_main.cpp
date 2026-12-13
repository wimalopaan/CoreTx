// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/model_converter.hpp"
#include "boards/i6/board.hpp"
#include "platform/kl16/dma.hpp"
#include "platform/kl16/native_io.hpp"
#include "platform/kl16/watchdog.hpp"

namespace {
namespace fw = coretx::firmware;
using Io = coretx::kl16::NativeIo;
using Board = coretx::i6::Board<Io>;
using Cop = coretx::kl16::Cop<Io>;
using Converter = fw::ModelConverter<Board::Memory>;
constinit Converter converter{};

void render(const char* const error, const bool ready) noexcept {
    auto& display = Board::Display::framebuffer();
    display.clear();
    display.compact();
    display.text(0, 0, "FS-i6 CONVERTER RF OFF");
    if (error || converter.state() == Converter::State::failed) {
        display.text(0, 16, error ? error : converter.error());
        display.text(0, 40, "Switch off; keep backup");
    } else if (!ready || converter.state() == Converter::State::reading) {
        display.text(0, 16, "Checking EEPROM...");
    } else if (converter.state() == Converter::State::preview) {
        display.text(0, 16, converter.resuming() ? "Resume to format" : "Convert to format");
        display.unsigned_number(96, 16, fw::converter_target);
        display.text(0, 30, "OK: confirm");
        display.text(0, 42, "CANCEL: no writes");
    } else if (converter.state() == Converter::State::converting) {
        display.text(0, 16, "Converting / verifying");
        display.text(0, 40, "Do not switch off!");
    } else if (converter.state() == Converter::State::complete) {
        display.text(0, 16, "Conversion complete");
        display.text(0, 32, "Switch off and flash");
        display.text(0, 44, "FS-i6 main firmware");
    }
}
} // namespace

extern "C" void coretx_i6_safe_pins() noexcept {
    Board::Hardware::hold_rf_off();
    Board::power_off();
    coretx::kl16::input<Io>({coretx::kl16::Port::a, 1});
    coretx::kl16::input<Io>({coretx::kl16::Port::a, 2});
    coretx::kl16::dma::stop_all<Io>();
}

extern "C" [[noreturn]] void coretx_i6_fault() noexcept {
    coretx_i6_safe_pins();
    for (;;) {
        Cop::feed();
    }
}

extern "C" [[noreturn]] int main() noexcept {
    (void)Cop::start();
    *static_cast<volatile std::uint32_t*>(&__stack_limit) = Board::stack_marker;
    if (!Board::Hardware::initialize_clock() || !Io::initialize_timebase() ||
        Board::Adc::initialize() != fw::AdcError::none ||
        Board::Display::initialize() != fw::LcdError::none) {
        coretx_i6_fault();
    }
    Board::Keys::initialize();
    Board::Probe::initialize();
    Board::Probe::service(Board::now_us());
    const bool ready =
        fw::select_memory<Board::Memory>(Board::Probe::result()) == fw::ProbeSelection::selected;
    const char* error = ready ? nullptr : "EEPROM not available";
    if (ready) {
        converter.initialize(Board::transmitter_id());
    }
    bool armed{};
    auto released_at = Board::now_us();
    Board::Display::begin_frame();
    auto drawn = converter.state();
    for (;;) {
        const auto now = Board::now_us();
        (void)Board::Adc::service(now);
        const auto key = Board::Keys::service(now);
        if (ready && !error) {
            converter.service(now);
            if (converter.state() == Converter::State::preview) {
                if (armed && key == fw::Key::ok) {
                    (void)converter.confirm();
                } else if (armed && key == fw::Key::cancel) {
                    error = "Cancelled. No writes.";
                    Board::Display::begin_frame();
                }
            }
        }
        if (!Board::Display::busy()) {
            if (drawn != converter.state()) {
                drawn = converter.state();
                armed = false;
                Board::Display::begin_frame();
            } else if (drawn == Converter::State::preview && !Board::Keys::active() &&
                       (now - released_at) >= coretx::DurationUs{30'000}) {
                armed = true;
            }
        }
        if (Board::Display::busy()) {
            released_at = now;
            Board::Display::begin_page();
            render(error, ready);
            Board::Display::send_page();
        } else if (Board::Keys::active()) {
            released_at = now;
        }
        if (!Board::stack_intact()) {
            coretx_i6_fault();
        }
        Cop::feed();
    }
}
