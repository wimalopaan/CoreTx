// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/t12/board.hpp"
#include "boards/t12/model_conversion.hpp"
#include "platform/stm32f2/native_io.hpp"

namespace {
namespace firmware = coretx::firmware;
namespace t12 = coretx::t12;
namespace stm32f2 = coretx::stm32f2;
using Board = t12::Board<stm32f2::NativeIo>;
using Memory = Board::EepromMemory;
using Transfer = firmware::SlotTransfer<Memory>;
namespace models = firmware::models;
namespace migration = firmware::model_migration;

constinit std::array<std::uint8_t, models::memory_size> source{}, target{};
constinit migration::Record marker{};
constinit Transfer transfer{};
enum class Stage { read, confirm, mark, lower, upper, clear, done, failed };

[[noreturn]] void stop() noexcept {
    Board::release_power();
    for (;;) {
        asm volatile("wfi");
    }
}

void render(const char* const message, const Stage stage) noexcept {
    auto& screen = Board::Display::framebuffer();
    screen.clear();
    screen.compact();
    screen.text(0, 0, "T12 CONVERTER RF OFF");
    screen.text(0, 18, message);
    if (stage == Stage::confirm) {
        screen.text(0, 32, "Back up EEPROM first");
        screen.text(0, 46, "Hold ENTER to convert");
    } else if (stage == Stage::done) {
        screen.text(0, 32, "Switch off and flash");
        screen.text(0, 46, "T12 main firmware");
    } else if (stage == Stage::failed) {
        screen.text(0, 40, "Keep original backup");
    }
    Board::Display::begin_frame();
}
} // namespace

extern "C" [[noreturn]] void coretx_t12_fault() noexcept { stop(); }

extern "C" [[noreturn]] int main() noexcept {
    Board::Hardware::safe_pins();
    if (!Board::Hardware::initialize_clock()) {
        stop();
    }
    stm32f2::NativeIo::initialize_timebase();
    (void)Board::Adc::initialize();
    Board::Keys::initialize();
    (void)Board::Display::initialize();
    Memory::initialize();
    Memory::probe();
    auto stage = Stage::read;
    const char* message = "Reading old EEPROM...";
    if (Memory::state() == firmware::StorageProbeState::found) {
        transfer.read(0, source);
    } else {
        stage = Stage::failed;
        message = "EEPROM not available";
    }
    bool redraw{true};
    firmware::PowerButton power{};
    for (;;) {
        const auto now = Board::now_us();
        (void)Board::Adc::service(now);
        const auto key = Board::Keys::service(now);
        (void)power.update(now, Board::power_button_pressed());
        const bool writing = stage >= Stage::mark && stage <= Stage::clear;
        if (!writing && power.requested()) {
            stop();
        }
        if (stage == Stage::confirm && !Board::Display::busy() && key == firmware::Key::ok_long) {
            migration::encode(migration::Kind::conversion, models::format_version, marker);
            transfer.write(migration::address, marker, Memory::page_size, false);
            stage = Stage::mark;
            message = "Do not switch off!";
            redraw = true;
        }
        if (transfer.active()) {
            const auto result = transfer.service(now);
            if (result != Transfer::Result::busy) {
                if (result != Transfer::Result::done) {
                    stage = Stage::failed;
                    message = "EEPROM I/O / verify";
                } else {
                    auto output = std::span{target};
                    switch (stage) {
                    case Stage::read:
                        message =
                            t12::model_conversion::convert(source, output, Board::transmitter_id());
                        stage = message ? Stage::failed : Stage::confirm;
                        if (!message) {
                            message = "Format 15/16 -> 17";
                        }
                        break;
                    case Stage::mark:
                        transfer.write(models::base,
                                       output.subspan(models::base,
                                                      models::legacy_directory_base - models::base),
                                       Memory::page_size);
                        stage = Stage::lower;
                        break;
                    case Stage::lower:
                        transfer.write(models::t12_upper_banks,
                                       output.subspan(models::t12_upper_banks,
                                                      migration::address - models::t12_upper_banks),
                                       Memory::page_size);
                        stage = Stage::upper;
                        break;
                    case Stage::upper:
                        marker.fill(0xFF);
                        transfer.write(migration::address, marker, Memory::page_size, false);
                        stage = Stage::clear;
                        break;
                    case Stage::clear:
                        stage = Stage::done;
                        message = "Conversion complete";
                        break;
                    default:
                        break;
                    }
                }
                redraw = true;
            }
        }
        (void)Board::Display::service();
        if (redraw && !Board::Display::busy()) {
            render(message, stage);
            redraw = false;
        }
    }
}
