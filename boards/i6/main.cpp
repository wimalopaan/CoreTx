// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/i6/diagnostic.hpp"
#include "boards/i6/driver.hpp"
#include "platform/kl16/native_io.hpp"

#if !defined(__ARM_ARCH_6M__) || !defined(__thumb__) || __STDC_HOSTED__
#error "The FS-i6 diagnostic requires a freestanding ARMv6-M Thumb build"
#endif

namespace {

using Io = coretx::kl16::NativeIo;
using Board = coretx::i6::Driver<Io>;

constinit coretx::i6::Diagnostic diagnostic{};
constinit coretx::i6::Snapshot snapshot{};
constinit coretx::ui::Framebuffer display{};

[[noreturn]] void fault(const unsigned code) noexcept {
    Board::hold_rf_off();
    coretx::kl16::output<Io>(coretx::i6::backlight, false);
    for (;;) {
        for (unsigned pulse = 0; pulse < code * 2U + 6U; ++pulse) {
            coretx::kl16::drive<Io>(coretx::i6::backlight, pulse < code * 2U && !(pulse & 1U));
            for (std::uint32_t delay = 0; delay < 800'000; ++delay)
                asm volatile("nop");
        }
    }
}

[[noreturn]] void screen_fault(const unsigned code, const std::string_view message) noexcept {
    display.clear();
    display.compact();
    display.text(0, 0, "CoreTX i6 DIAGNOSTIC ERROR");
    display.text(0, 16, message);
    display.text(0, 32, "RF OFF / EEPROM UNTOUCHED");
    display.text(0, 48, "POWER OFF; DO NOT USE AS TX");
    Board::lcd_frame(display);
    fault(code);
}

} // namespace

extern "C" [[gnu::used, gnu::section(".signature")]] const std::uint32_t coretx_i6_signature[4] = {
    0xC87251CC, 0x92017EA0, 0xE7FD, coretx::firmware_version};

extern "C" void coretx_i6_safe_pins() noexcept {
    Io::write32(coretx::kl16::registers::copc, 0);
    Board::hold_rf_off();
}

extern "C" [[noreturn]] void coretx_i6_fault() noexcept { fault(4); }

extern "C" [[noreturn]] void coretx_i6_main() noexcept {
    if (!Board::initialize_clock())
        fault(1);
    Io::initialize_timebase();
    Board::initialize_inputs();
    Board::lcd_initialize();
    if (!Board::initialize_adc())
        screen_fault(2, "ADC CALIBRATION FAILED");
    for (;;) {
        const auto started = Io::now_us();
        if (!Board::sample(snapshot))
            screen_fault(3, "ADC TIMEOUT / INVALID SAMPLE");
        if (!diagnostic.update(snapshot))
            screen_fault(5, "CONTROL / EVALUATOR ERROR");
        diagnostic.render(display, snapshot);
        Board::lcd_frame(display);
        while ((Io::now_us() - started) < 50'000) {
        }
    }
}
