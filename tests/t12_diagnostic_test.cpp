// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/t12/board.hpp"
#include "boards/t12/diagnostic.hpp"
#include "boards/t12/driver.hpp"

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

using namespace coretx::stm32f2;
using namespace coretx::stm32f2::registers;
using namespace coretx::t12;

struct FakeIo {
    inline static std::map<std::uintptr_t, std::uint32_t> values{};
    inline static std::vector<std::pair<std::uintptr_t, std::uint32_t>> writes{};
    inline static std::vector<std::pair<bool, std::uint8_t>> lcd_bytes{};
    inline static std::array<std::uint16_t, 19> channels{};
    inline static bool clock_stuck{}, switch_stuck{}, adc_stuck{};
    inline static unsigned bits{};
    inline static std::uint8_t byte{};
    inline static std::uint32_t time{};

    static void reset() {
        values.clear();
        writes.clear();
        lcd_bytes.clear();
        clock_stuck = switch_stuck = adc_stuck = false;
        bits = 0;
        byte = 0;
        time = 0;
        for (const auto port : {Port::a, Port::b, Port::c, Port::d, Port::e})
            values[gpio({port, 0}) + 0x10U] = 0xFFFF;
        for (std::size_t i = 0; i < channels.size(); ++i)
            channels[i] = static_cast<std::uint16_t>(i * 200U);
    }
    static std::uint32_t read32(const std::uintptr_t address) {
        if (address == rcc)
            return (values[address] & ~2U) | (clock_stuck ? 0U : 2U);
        if (address == rcc + 8U)
            return (values[address] & ~0xCU) | (switch_stuck ? 8U : 0U);
        return values[address];
    }
    static void write32(const std::uintptr_t address, const std::uint32_t value) {
        writes.emplace_back(address, value);
        values[address] = value;
        for (const auto port : {Port::a, Port::b, Port::c, Port::d, Port::e}) {
            const auto base = gpio({port, 0});
            if (address == base + 0x18U) {
                const auto old = values[base + 0x14U];
                auto &out = values[base + 0x14U];
                out = (out | (value & 0xFFFFU)) & ~(value >> 16);
                if (port == lcd::clock.port && !(old & (1U << lcd::clock.number)) &&
                    (out & (1U << lcd::clock.number)) &&
                    !(values[gpio(lcd::select) + 0x14U] & (1U << lcd::select.number))) {
                    byte =
                        static_cast<std::uint8_t>((byte << 1) | ((out >> lcd::data.number) & 1U));
                    if (++bits == 8) {
                        lcd_bytes.emplace_back((out & (1U << lcd::data_command.number)) != 0, byte);
                        bits = byte = 0;
                    }
                }
            }
        }
        if (address == adc1 + 8U && (value & (1U << 30)) && !adc_stuck) {
            values[adc1] = 2;
            values[adc1 + 0x4CU] = channels.at(values[adc1 + 0x34U]);
        }
    }
    static void delay_us(const std::uint32_t delay) { time += delay; }
    static std::uint32_t now_us() { return time; }
};

using Board = Driver<FakeIo>;

void safety_preloads_power_and_rf_before_output_mode() {
    FakeIo::reset();
    // Simulate an inherited active-low/output latch state from another firmware.
    FakeIo::values[gpio(internal_power) + 0x14U] = 1U << internal_power.number;
    FakeIo::values[gpio(external_power) + 0x14U] = 1U << external_power.number;
    Board::safe_pins();
    CHECK((FakeIo::values[gpio(power_hold) + 0x14U] & 1U) != 0);
    CHECK((FakeIo::values[gpio(internal_power) + 0x14U] & (1U << 6)) == 0);
    CHECK((FakeIo::values[gpio(external_power) + 0x14U] & (1U << 8)) == 0);
    CHECK((FakeIo::values[gpio(audio_mute) + 0x14U] & (1U << 12)) != 0);
    std::map<std::uintptr_t, std::uint32_t> preloaded{};
    for (const auto &[address, value] : FakeIo::writes) {
        for (const auto pin : {power_hold, internal_power, external_power}) {
            if (address == gpio(pin) + 0x18U)
                preloaded[gpio(pin)] |= value;
            if (address == gpio(pin) && ((value >> (pin.number * 2U)) & 3U) == 1) {
                const auto shift = pin.number + (pin.number == power_hold.number ? 0U : 16U);
                CHECK((preloaded[gpio(pin)] & (1U << shift)) != 0);
            }
        }
    }
    CHECK(FakeIo::values[rcc + 0x10U] == 0);
    CHECK(FakeIo::values[rcc + 0x20U] == 0);
    CHECK(FakeIo::values[rcc + 0x24U] == 0);
}

void clock_and_adc_failures_are_reported() {
    FakeIo::reset();
    FakeIo::values[rcc + 8U] = 0xFCF2;
    CHECK(Board::initialize_clock());
    CHECK((FakeIo::values[rcc + 8U] & 0xFCF3) == 0);
    FakeIo::clock_stuck = true;
    CHECK(!Board::initialize_clock());
    FakeIo::reset();
    FakeIo::switch_stuck = true;
    CHECK(!Board::initialize_clock());
    FakeIo::reset();
    Board::initialize_inputs();
    Snapshot snapshot{};
    CHECK(Board::sample(snapshot));
    CHECK((snapshot.adc == std::array<std::uint16_t, 7>{600, 400, 0, 200, 1600, 1200, 2000}));
    FakeIo::adc_stuck = true;
    CHECK(!Board::sample(snapshot));
    FakeIo::adc_stuck = false;
    FakeIo::channels[8] = 4096;
    CHECK(!Board::sample(snapshot));
}

void inputs_and_lcd_do_not_enable_rf_or_access_storage() {
    FakeIo::reset();
    Board::safe_pins();
    Board::initialize_inputs();
    FakeIo::values[gpio({Port::d, 0}) + 0x10U] &= ~((1U << 2) | (1U << 15));
    FakeIo::values[gpio({Port::e, 0}) + 0x10U] &= ~((1U << 13) | (1U << 14));
    Snapshot snapshot{};
    CHECK(Board::sample(snapshot));
    CHECK(snapshot.keys == 1);
    CHECK(snapshot.trims == 1);
    CHECK(snapshot.switch_contacts[0] == 1);
    CHECK(snapshot.binary_switches == 1);
    CHECK(!snapshot.power_pressed);
    Board::lcd_initialize();
    CHECK(FakeIo::lcd_bytes.front() == std::pair(false, std::uint8_t{0xE2}));
    CHECK(FakeIo::lcd_bytes[1] == std::pair(false, std::uint8_t{0xA0}));
    CHECK(FakeIo::lcd_bytes[2] == std::pair(false, std::uint8_t{0xC8}));
    CHECK(FakeIo::lcd_bytes.back() == std::pair(false, std::uint8_t{0xAF}));
    FakeIo::lcd_bytes.clear();
    coretx::ui::Framebuffer display{};
    display.pixel(0, 0);
    display.pixel(127, 63);
    Board::lcd_frame(display);
    CHECK(FakeIo::lcd_bytes.size() == 8 * 131);
    CHECK(FakeIo::lcd_bytes[0] == std::pair(false, std::uint8_t{0x10}));
    CHECK(FakeIo::lcd_bytes[1] == std::pair(false, std::uint8_t{0xB0}));
    CHECK(FakeIo::lcd_bytes[2] == std::pair(false, std::uint8_t{0}));
    CHECK(FakeIo::lcd_bytes[3] == std::pair(true, std::uint8_t{1}));
    CHECK(FakeIo::lcd_bytes.back() == std::pair(true, std::uint8_t{128}));
    Board::power_off();
    CHECK(FakeIo::lcd_bytes.back() == std::pair(false, std::uint8_t{0xAE}));
    CHECK((FakeIo::values[gpio(power_hold) + 0x14U] & 1U) == 0);
    for (const auto &[address, value] : FakeIo::writes) {
        CHECK(address == rcc || (address >= rcc + 0x10U && address <= rcc + 0x44U) ||
              (address >= 0x40020000 && address < 0x40021400) ||
              (address >= adc1 && address <= adc_common + 4U));
        if (address == gpio(internal_power) + 0x18U)
            CHECK((value & (1U << internal_power.number)) == 0);
        if (address == gpio(external_power) + 0x18U)
            CHECK((value & (1U << external_power.number)) == 0);
    }
}

void core_evaluation_inverts_axes_and_debounces_navigation() {
    Diagnostic diagnostic{};
    Snapshot snapshot{};
    snapshot.adc = {0, 2048, 4095, 2048, 0, 4095, 3000};
    CHECK(diagnostic.update(snapshot));
    const auto &channels = diagnostic.evaluation().frame.channels;
    CHECK(channels[0] == 1024);
    CHECK(channels[1] == 0);
    CHECK(channels[2] == -1024);
    CHECK(channels[3] == 0);
    CHECK(channels[4] == -1024);
    CHECK(channels[5] == 1024);
    snapshot.keys = 2;
    CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.page() == 0);
    CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.page() == 1);
    for (unsigned i = 0; i < 10; ++i)
        CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.page() == 1);
    snapshot.keys = 0;
    CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.update(snapshot));
    snapshot.keys = 4;
    CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.page() == 0);
    snapshot.adc[0] = 4096;
    CHECK(!diagnostic.update(snapshot));
    snapshot.adc[0] = 2048;
    snapshot.switch_contacts[2] = 3;
    CHECK(!diagnostic.update(snapshot));
    snapshot.switch_contacts[2] = 0;
    CHECK(diagnostic.update(snapshot));
    coretx::ui::Framebuffer display{};
    diagnostic.render(display, snapshot);
    bool lit{};
    for (const auto byte : display.bytes())
        lit = lit || byte != 0;
    CHECK(lit);
}
void application_controls() {
    using namespace coretx;
    using coretx::firmware::Key;
    t12::Snapshot sample{};
    sample.adc = {100, 200, 300, 400, 500, 600, 700};
    sample.switch_contacts = {0, 1, 2, 0};
    const auto converted = t12::stock_samples(sample);
    CHECK((converted == decltype(converted){3695, 300, 200, 3995, 2048, 4095,
                                             500, 600, 0, 2048, 700}));
    t12::Navigation keys{};
    CHECK(keys.service(TimestampUs{0}, 2, 1) == Key::none);
    CHECK(keys.service(TimestampUs{20'000}, 2, 1) == Key::none);
    CHECK(keys.ok_held());
    CHECK(keys.trims() == 0x40);
    CHECK(keys.service(TimestampUs{820'000}, 2, 1) == Key::ok_long);
    CHECK(keys.service(TimestampUs{830'000}, 0, 0) == Key::none);
    CHECK(keys.service(TimestampUs{850'000}, 0, 0) == Key::none);
    CHECK(keys.service(TimestampUs{860'000}, 2, 0) == Key::none);
    CHECK(keys.service(TimestampUs{880'000}, 2, 0) == Key::none);
    CHECK(keys.service(TimestampUs{890'000}, 0, 0) == Key::none);
    CHECK(keys.service(TimestampUs{910'000}, 0, 0) == Key::ok);
}

void crsf_bay_sends_fresh_channels_and_turns_around_for_telemetry() {
    using namespace coretx;
    using Module = t12::Board<FakeIo>::CrsfModule;
    using firmware::CrsfError;
    constexpr auto sr = usart2, dr = sr + 4U, brr = sr + 8U;
    const auto high = [](const Pin pin) {
        return (FakeIo::values[gpio(pin) + 0x14U] & (1U << pin.number)) != 0;
    };
    crsf::Channels channels{};
    channels[0] = -500;
    const auto service = [&](const std::uint32_t now, const bool valid, const std::uint32_t sample) {
        FakeIo::time = now;
        return Module::service(TimestampUs{now}, channels, valid, TimestampUs{sample}, nullptr);
    };
    FakeIo::reset();
    Board::safe_pins();
    CHECK(service(0, true, 0) == CrsfError::not_initialized);
    CHECK(!high(external_power) && !high(crsf_direction));
    Module::initialize(TimestampUs{0});
    CHECK(high(external_power) && !high(internal_power) && !high(crsf_direction));
    CHECK(FakeIo::values[brr] == 40);
    CHECK(service(249'000, true, 248'999) == CrsfError::none && !high(crsf_direction));
    CHECK(service(250'000, false, 250'000) == CrsfError::none && !high(crsf_direction));
    CHECK(service(255'000, true, 245'000) == CrsfError::none && !high(crsf_direction));
    CHECK(service(256'000, true, 256'000) == CrsfError::none && high(crsf_direction));
    const auto frame = crsf::encode(channels);
    for (const auto byte : frame) {
        FakeIo::values[sr] = 1U << 7U; // TXE.
        Module::interrupt();
        CHECK(FakeIo::values[dr] == byte);
    }
    CHECK(high(crsf_direction));
    FakeIo::values[sr] = 1U << 6U; // TC: the last stop bit has left the pin.
    Module::interrupt();
    CHECK(!high(crsf_direction));

    std::array<std::uint8_t, 14> reply{crsf::CRSF_ADDRESS_RADIO_TRANSMITTER, 12,
                                      crsf::CRSF_FRAMETYPE_LINK_STATISTICS, 51, 57, 99};
    reply.back() = crsf::crc8(std::span{reply}.subspan(2, reply.size() - 3));
    for (const auto byte : reply) {
        FakeIo::values[sr] = 1U << 5U; // RXNE.
        FakeIo::values[dr] = byte;
        Module::interrupt();
    }
    FakeIo::values[sr] = 1U << 7U;
    CHECK(service(258'000, true, 258'000) == CrsfError::none);
    CHECK(Module::telemetry().link().quality == 99);

    CHECK(Module::set_baud(3, TimestampUs{259'000}));
    CHECK(service(259'000, true, 259'000) == CrsfError::none && FakeIo::values[brr] == 38);
    CHECK(service(260'000, true, 260'000) == CrsfError::none && high(crsf_direction));
    CHECK(service(270'000, true, 270'000) == CrsfError::timeout);
    CHECK(!high(external_power) && !high(crsf_direction));

    Module::initialize(TimestampUs{271'000});
    CHECK(!Module::set_baud(4, TimestampUs{271'000}));
    CHECK(Module::error() == CrsfError::sequence && !high(external_power));
    Module::power_off();
}
} // namespace

int main() {
    safety_preloads_power_and_rf_before_output_mode();
    clock_and_adc_failures_are_reported();
    inputs_and_lcd_do_not_enable_rf_or_access_storage();
    core_evaluation_inverts_axes_and_debounces_navigation();
    application_controls();
    crsf_bay_sends_fresh_channels_and_turns_around_for_telemetry();
}
