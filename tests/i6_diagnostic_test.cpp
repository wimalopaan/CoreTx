// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/i6/diagnostic.hpp"
#include "boards/i6/driver.hpp"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <utility>
#include <vector>

namespace {

void check(const bool condition, const char *expression, const int line) {
    if (!condition) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
        std::exit(EXIT_FAILURE);
    }
}
#define CHECK(expression) check(static_cast<bool>(expression), #expression, __LINE__)

using namespace coretx::kl16;
using namespace coretx::kl16::registers;

struct FakeIo {
    inline static std::map<std::uintptr_t, std::uint32_t> values{};
    inline static std::vector<std::pair<std::uintptr_t, std::uint32_t>> writes{};
    inline static std::vector<std::pair<bool, std::uint8_t>> lcd_bytes{};
    inline static std::array<std::uint8_t, 3> matrix{};
    inline static std::uint32_t time{};
    inline static bool clock_stuck{};
    inline static bool calibration_stuck{};
    inline static bool calibration_failed{};
    inline static bool conversion_stuck{};
    inline static bool invalid_sample{};

    static void reset() {
        values.clear();
        writes.clear();
        lcd_bytes.clear();
        matrix = {};
        time = 0;
        clock_stuck = calibration_stuck = calibration_failed = conversion_stuck = invalid_sample =
            false;
        for (std::uintptr_t offset = 0; offset < 24; offset += 4) {
            values[adc + 0x38U + offset] = 10;
            values[adc + 0x58U + offset] = 20;
        }
    }

    static std::uint32_t read32(const std::uintptr_t address) {
        if (address == adc + 0x24U && !calibration_stuck)
            return (values[address] & ~0xC0U) | (calibration_failed ? 0x40U : 0U);
        if (address == adc)
            return values[address] | (conversion_stuck ? 0U : 0x80U);
        if (address == gpio(Port::b) + 0x10U) {
            std::uint32_t pressed{};
            for (std::size_t row = 0; row < matrix.size(); ++row) {
                if (!(values[gpio(Port::b)] & mask(coretx::i6::matrix_drives[row])))
                    pressed |= matrix[row];
            }
            return (~pressed & 0xFU) << 16;
        }
        return values[address];
    }

    static void write32(const std::uintptr_t address, const std::uint32_t value) {
        writes.emplace_back(address, value);
        values[address] = value;
        for (const auto port : {Port::a, Port::b, Port::c, Port::d, Port::e}) {
            if (address == gpio(port) + 4U)
                values[gpio(port)] |= value;
            if (address == gpio(port) + 8U)
                values[gpio(port)] &= ~value;
        }
        if (address == adc) {
            values[adc + 0x10U] =
                invalid_sample ? 4096U : value * 100U + ((values[adc + 0xCU] & 16U) ? 0U : 1000U);
        }
        if (address == gpio(Port::e) + 4U && (value & (1U << 30)) &&
            !(values[gpio(Port::a)] & (1U << 4))) {
            const auto data =
                ((values[gpio(Port::e)] >> 18) & 15U) | ((values[gpio(Port::c)] >> 8) << 4 & 0xF0U);
            lcd_bytes.emplace_back((values[gpio(Port::a)] & (1U << 13)) != 0,
                                   static_cast<std::uint8_t>(data));
        }
    }

    static std::uint8_t read8(const std::uintptr_t address) {
        if (address != mcg + 6U)
            return static_cast<std::uint8_t>(values[address]);
        if (clock_stuck)
            return 0;
        const auto clks = (values[mcg] >> 6) & 3U;
        const bool pll = (values[mcg + 5U] & 0x40U) != 0;
        return static_cast<std::uint8_t>(2U | (pll ? 0x60U : 0U) |
                                         ((clks == 0 && pll) ? 12U : clks << 2) |
                                         ((values[mcg] & 4U) ? 16U : 0U));
    }
    static void write8(const std::uintptr_t address, const std::uint8_t value) {
        write32(address, value);
    }
    static std::uint32_t now_us() { return time += 1000; }
    static void delay_us(const std::uint32_t delay) { time += delay; }
};

using Board = coretx::i6::Driver<FakeIo>;

void rf_off_precedes_output_enable() {
    FakeIo::reset();
    FakeIo::values[scgc4] = FakeIo::values[scgc6] = 0xFFFFFFFF;
    Board::hold_rf_off();
    CHECK((FakeIo::values[gpio(Port::e)] & 3U) == 3U);
    CHECK((FakeIo::values[gpio(Port::c)] & 0x10U) != 0);
    CHECK((FakeIo::values[scgc4] & 0x00401CC0U) == 0);
    CHECK((FakeIo::values[scgc6] & 0x07800000U) == 0);
    std::uint32_t latched{};
    for (const auto &[address, value] : FakeIo::writes) {
        if (address == gpio(Port::e) + 4U)
            latched |= value;
        if (address == gpio(Port::e) + 0x14U)
            CHECK((value & 3U & ~latched) == 0);
        if (address == pcr({Port::e, 0}))
            CHECK((latched & 1U) != 0);
        if (address == pcr({Port::e, 1}))
            CHECK((latched & 2U) != 0);
    }
}

void clock_and_adc_errors_are_reported() {
    FakeIo::reset();
    CHECK(Board::initialize_clock());
    CHECK(FakeIo::values[clkdiv1] == 0x10010000);
    FakeIo::clock_stuck = true;
    CHECK(!Board::initialize_clock());
    FakeIo::reset();
    CHECK(Board::initialize_adc());
    CHECK(FakeIo::values[adc + 0x2CU] == (0x8000 | 30));
    CHECK(FakeIo::values[adc + 0x30U] == (0x8000 | 60));
    FakeIo::calibration_failed = true;
    CHECK(!Board::initialize_adc());
    FakeIo::reset();
    FakeIo::calibration_stuck = true;
    CHECK(!Board::initialize_adc());
}

void inputs_preserve_adc_banks_and_scan_rows() {
    FakeIo::reset();
    Board::initialize_inputs();
    CHECK(Board::initialize_adc());
    FakeIo::matrix = {1, 8, 2};
    FakeIo::values[gpio(Port::d) + 0x10U] = 0x11;
    FakeIo::values[gpio(Port::a) + 0x10U] = 0x20;
    coretx::i6::Snapshot snapshot{};
    CHECK(Board::sample(snapshot));
    CHECK(snapshot.adc[0] == 700);
    CHECK(snapshot.adc[1] == 600);
    CHECK(snapshot.adc[2] == 500);
    CHECK(snapshot.adc[5] == 1700);
    CHECK(snapshot.adc[6] == 400);
    CHECK(snapshot.adc[7] == 1400);
    CHECK((FakeIo::values[adc + 0xCU] & 16U) != 0);
    CHECK(snapshot.pressed == FakeIo::matrix);
    CHECK(snapshot.switch_levels == 5);
    CHECK(!snapshot.bind_pressed);
    CHECK((FakeIo::values[gpio(Port::b)] & 0xEU) == 0xEU);
    FakeIo::conversion_stuck = true;
    CHECK(!Board::sample(snapshot));
    FakeIo::conversion_stuck = false;
    FakeIo::invalid_sample = true;
    CHECK(!Board::sample(snapshot));
}

void lcd_uses_split_bus_without_changing_rf_or_storage() {
    FakeIo::reset();
    Board::hold_rf_off();
    Board::lcd_initialize();
    CHECK(!FakeIo::lcd_bytes.empty());
    CHECK(FakeIo::lcd_bytes.front() == std::pair(false, std::uint8_t{0xE2}));
    FakeIo::lcd_bytes.clear();
    coretx::ui::Framebuffer display{};
    display.pixel(0, 0);
    display.pixel(127, 63);
    Board::lcd_frame(display);
    CHECK(FakeIo::lcd_bytes.size() == 8 * 131 + 1);
    CHECK(FakeIo::lcd_bytes[0] == std::pair(false, std::uint8_t{0xB0}));
    CHECK(FakeIo::lcd_bytes[1] == std::pair(false, std::uint8_t{4}));
    CHECK(FakeIo::lcd_bytes[3] == std::pair(true, std::uint8_t{1}));
    CHECK(FakeIo::lcd_bytes[7 * 131 + 130] == std::pair(true, std::uint8_t{128}));
    CHECK((FakeIo::values[gpio(Port::e)] & 3U) == 3U);
    CHECK((FakeIo::values[gpio(Port::c)] & 0x10U) != 0);
    for (const auto &[address, value] : FakeIo::writes) {
        CHECK(!(address >= 0x40066000 && address < 0x40067000));
        CHECK(!(address >= 0x40076000 && address < 0x40077000));
        if (address == gpio(Port::e) + 8U)
            CHECK((value & 3U) == 0);
    }
}

void diagnostic_calculation_and_debounced_pages() {
    coretx::i6::Diagnostic diagnostic{};
    coretx::i6::Snapshot snapshot{};
    snapshot.adc = {0, 2048, 4095, 2048, 2048, 2048, 3000, 2048};
    CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.evaluation().frame.channels[0] == -1024);
    CHECK(diagnostic.evaluation().frame.channels[1] == 0);
    CHECK(diagnostic.evaluation().frame.channels[2] == 1024);
    snapshot.pressed[2] = 1;
    CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.page() == 0);
    CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.page() == 1);
    CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.page() == 1);
    coretx::ui::Framebuffer display{};
    for (unsigned page = 0; page < 4; ++page) {
        snapshot.pressed[2] = 0;
        CHECK(diagnostic.update(snapshot));
        CHECK(diagnostic.update(snapshot));
        snapshot.pressed[2] = 4;
        CHECK(diagnostic.update(snapshot));
        CHECK(diagnostic.update(snapshot));
        diagnostic.render(display, snapshot);
        bool ink{};
        for (const auto byte : display.bytes())
            ink |= byte != 0;
        CHECK(ink);
        if (diagnostic.page() == 3) {
            CHECK(display.pixel_at(8, 25));
            CHECK(!display.pixel_at(9, 25));
            CHECK(display.pixel_at(127, 53));
        }
    }
    snapshot.pressed[2] = 8;
    CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.page() == 0);
}

} // namespace

int main() {
    rf_off_precedes_output_enable();
    clock_and_adc_errors_are_reported();
    inputs_preserve_adc_banks_and_scan_rows();
    lcd_uses_split_bus_without_changing_rf_or_storage();
    diagnostic_calculation_and_debounced_pages();
}
