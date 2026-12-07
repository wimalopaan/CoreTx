// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/t12/diagnostic.hpp"
#include "boards/t12/driver.hpp"
#include "platform/stm32f2/native_io.hpp"

#if !defined(__ARM_ARCH_7M__) || !defined(__thumb__) || __STDC_HOSTED__
#error "The T12 diagnostic requires a freestanding Cortex-M3 Thumb build"
#endif

namespace {
using Io = coretx::stm32f2::NativeIo;
using Board = coretx::t12::Driver<Io>;
constinit coretx::t12::Diagnostic diagnostic{};
constinit coretx::t12::Snapshot snapshot{};
constinit coretx::ui::Framebuffer display{};

[[noreturn]] void fault(const unsigned code) noexcept {
    coretx::stm32f2::drive<Io>(coretx::t12::internal_power, false);
    coretx::stm32f2::drive<Io>(coretx::t12::external_power, false);
    for (;;) {
        for (unsigned phase = 0; phase < code * 2U + 8U; ++phase) {
            coretx::stm32f2::drive<Io>(coretx::t12::backlight,
                                       !(phase < code * 2U && !(phase & 1U)));
            for (std::uint32_t delay = 0; delay < 800'000; ++delay)
                asm volatile("nop");
        }
    }
}

[[noreturn]] void screen_fault(const std::string_view message) noexcept {
    display.clear();
    display.compact();
    display.text(0, 0, "CoreTX T12 ERROR / RF OFF");
    display.text(0, 20, message);
    display.text(0, 36, "STORAGE UNTOUCHED");
    display.text(0, 52, "REMOVE BATTERY TO STOP");
    Board::lcd_frame(display);
    fault(2);
}
} // namespace

extern "C" [[noreturn]] void coretx_t12_fault() noexcept { fault(3); }

extern "C" [[noreturn]] void coretx_t12_main() noexcept {
    Board::safe_pins();
    if (!Board::initialize_clock())
        fault(1);
    Io::initialize_timebase();
    Board::initialize_inputs();
    Board::lcd_initialize();
    std::uint32_t power_started{};
    bool power_pressed{};
    bool power_released{};
    for (;;) {
        const auto started = Io::now_us();
        if (!Board::sample(snapshot))
            screen_fault("ADC TIMEOUT / BAD SAMPLE");
        if (!diagnostic.update(snapshot))
            screen_fault("SWITCH / EVALUATOR ERROR");
        diagnostic.render(display, snapshot);
        Board::lcd_frame(display);
        // Ignore the power-on press; a subsequent two-second hold shuts down.
        power_released = power_released || !snapshot.power_pressed;
        if (snapshot.power_pressed && !power_pressed)
            power_started = started;
        power_pressed = snapshot.power_pressed;
        if (power_released && power_pressed && (started - power_started) >= 2'000'000) {
            Board::power_off();
            for (;;) {
            }
        }
        while ((Io::now_us() - started) < 50'000) {
        }
    }
}
