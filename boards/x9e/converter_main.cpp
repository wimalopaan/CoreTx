// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/slot_transfer.hpp"
#include "boards/x9e/model_conversion.hpp"
#include "platform/stm32f4/runtime.hpp"

namespace {
namespace fw = coretx::firmware;
namespace models = fw::models;
namespace migration = fw::model_migration;
using coretx::stm32f4::Runtime;
using Board = Runtime::Board;
using Memory = Board::EepromMemory;
using Transfer = fw::SlotTransfer<Memory>;
using Watchdog = coretx::stm32f4::Watchdog<coretx::stm32f4::NativeIo>;

constinit std::array<std::uint8_t, models::memory_size> source{}, target{};
constinit migration::Record marker{};
constinit Transfer transfer{};
enum class Stage { read, confirm, mark, lower, upper, clear, done, failed };

void render(const char* message, const Stage stage) noexcept {
    auto& screen = Board::Display::framebuffer();
    screen.clear();
    screen.compact();
    screen.text(0, 0, "X9E EEPROM: 17/18 -> 19");
    screen.text(0, 17, message);
    if (stage == Stage::confirm) {
        screen.text(0, 33, "EEPROM vorher sichern");
        screen.text(0, 47, "ENTER halten zum Konvertieren");
    } else if (stage == Stage::done) {
        screen.text(0, 33, "Ausschalten, Hauptfirmware flashen");
    } else if (stage == Stage::failed) {
        screen.text(0, 33, "Original-Backup behalten");
    }
    Board::Display::begin_frame();
}
} // namespace

extern "C" [[noreturn]] void coretx_stm32f4_fault() noexcept { Runtime::halt(); }

extern "C" [[noreturn]] int main() noexcept {
    Runtime::prepare();
    if (Board::initialize() != fw::BoardInitResult::ok) {
        Runtime::halt();
    }
    Board::Keys::initialize();
    if (Board::Display::initialize() != fw::LcdError::none) {
        Runtime::halt();
    }
    Memory::initialize();
    Memory::probe();
    auto stage = Stage::read;
    const char* message = "Lese EEPROM ...";
    if (Memory::state() == fw::StorageProbeState::found) {
        transfer.read(0, source);
    } else {
        stage = Stage::failed;
        message = "EEPROM nicht gefunden";
    }
    fw::PowerButton power{};
    bool redraw{true};
    for (;;) {
        Watchdog::feed();
        const auto now = Board::now_us();
        const auto key = Board::Keys::service(now);
        (void)power.update(now, Board::power_button_pressed());
        if (!(stage >= Stage::mark && stage <= Stage::clear) && power.requested()) {
            Board::release_power();
            Runtime::powered_off();
        }
        if (stage == Stage::confirm && !Board::Display::busy() && key == fw::Key::ok_long) {
            migration::encode(migration::Kind::conversion, models::format_version, marker);
            transfer.write(migration::address, marker, Memory::page_size, false);
            stage = Stage::mark;
            message = "Nicht ausschalten!";
            redraw = true;
        }
        if (transfer.active()) {
            const auto result = transfer.service(now);
            if (result != Transfer::Result::busy) {
                if (result != Transfer::Result::done) {
                    stage = Stage::failed;
                    message = "EEPROM: Schreib-/Lesefehler";
                } else {
                    auto output = std::span{target};
                    switch (stage) {
                    case Stage::read:
                        message = coretx::x9e::convert_models(source, target, Board::transmitter_id());
                        stage = message ? Stage::failed : Stage::confirm;
                        if (!message) {
                            message = "Bereit (HF aus)";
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
                                                      models::directory_base - models::t12_upper_banks),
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
                        message = "Konvertierung fertig";
                        break;
                    default:
                        Runtime::halt();
                    }
                }
                redraw = true;
            }
        }
        if (Board::Display::service() != fw::LcdError::none) {
            Runtime::halt();
        }
        if (redraw && !Board::Display::busy()) {
            render(message, stage);
            redraw = false;
        }
    }
}
