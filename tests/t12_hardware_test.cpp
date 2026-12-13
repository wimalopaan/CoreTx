// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/t12/board.hpp"
#include "boards/t12/driver.hpp"
#include "boards/t12/model_conversion.hpp"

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
    const auto backlight_on = [] {
        return (FakeIo::values[gpio(backlight) + 0x14U] & (1U << backlight.number)) != 0;
    };
    CHECK(!backlight_on());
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
    CHECK(backlight_on());
    CHECK(FakeIo::lcd_bytes.front() == std::pair(false, std::uint8_t{0xE2}));
    CHECK(FakeIo::lcd_bytes[1] == std::pair(false, std::uint8_t{0xA0}));
    CHECK(FakeIo::lcd_bytes[2] == std::pair(false, std::uint8_t{0xC8}));
    CHECK(FakeIo::lcd_bytes.back() == std::pair(false, std::uint8_t{0xAF}));
    FakeIo::lcd_bytes.clear();
    coretx::ui::Framebuffer display{};
    display.pixel(0, 0);
    display.pixel(127, 63);
    for (std::size_t page = 0; page < 8; ++page) {
        Board::lcd_page(display, page);
    }
    CHECK(FakeIo::lcd_bytes.size() == 8 * 131);
    CHECK(FakeIo::lcd_bytes[0] == std::pair(false, std::uint8_t{0x10}));
    CHECK(FakeIo::lcd_bytes[1] == std::pair(false, std::uint8_t{0xB0}));
    CHECK(FakeIo::lcd_bytes[2] == std::pair(false, std::uint8_t{0}));
    CHECK(FakeIo::lcd_bytes[3] == std::pair(true, std::uint8_t{1}));
    CHECK(FakeIo::lcd_bytes.back() == std::pair(true, std::uint8_t{128}));
    Board::power_off();
    CHECK(!backlight_on());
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

void buzzer_plays_click_and_stops_at_midscale() {
    using Inputs = coretx::t12::Board<FakeIo>::Inputs;
    constexpr auto timer = 0x40001000U, dac = 0x40007400U, stream = 0x40026088U;
    FakeIo::reset();
    Board::safe_pins();
    Inputs::initialize();
    CHECK((FakeIo::values[gpio(audio_mute) + 0x14U] & (1U << audio_mute.number)) == 0);
    CHECK(FakeIo::values[stream + 4U] == 2);
    CHECK(FakeIo::values[stream + 8U] == dac + 8U);
    Inputs::service(coretx::TimestampUs{100}, true);
    CHECK(FakeIo::values[timer + 0x2CU] == 226);
    CHECK(FakeIo::values[timer] == 1);
    Inputs::service(coretx::TimestampUs{10'099}, false);
    CHECK(FakeIo::values[timer] == 1);
    Inputs::service(coretx::TimestampUs{10'100}, false);
    CHECK(FakeIo::values[timer] == 0);
    CHECK(FakeIo::values[dac + 8U] == 2048);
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

void battery_scaling_uses_the_stock_divider_and_calibration() {
    CHECK(battery_millivolts(0, 100) == 0);
    CHECK(battery_millivolts(2048) == 7'296);
    CHECK(battery_millivolts(2048, -96) == 7'200);
    CHECK(battery_millivolts(4095) == 14'089);
}

void expanded_model_round_trips_and_evaluates_l64() {
    using namespace coretx;
    namespace models = firmware::models;
    constexpr afhds2a::TxId transmitter{0x12345678};
    constexpr auto l64 = static_cast<std::uint8_t>(switch_count + 63);
    models::Data data{models::empty_model}, decoded{models::empty_model};
    data.radio.transmitter = transmitter;
    CHECK(data.model.inputs.try_resize(64) && data.model.mixes.try_resize(64));
    for (std::size_t i{0}; i < 63; ++i) {
        data.model.logical_switches[i] = {LogicalFunction::and_,
                                           static_cast<std::uint8_t>(switch_count + i + 1),
                                           static_cast<std::uint8_t>(switch_count + i + 1),
                                           SwitchPosition::down, SwitchPosition::down};
    }
    data.model.logical_switches.back().function = LogicalFunction::greater;
    data.model.inputs[63].destination = 7;
    data.model.inputs[63].condition = {true, l64, SwitchPosition::down};
    data.model.mixes[63].destination = 15;
    data.model.mixes[63].source.index = 7;
    data.model.mixes[63].condition = {true, l64, SwitchPosition::down};
    data.model.mixes[63].curve = 4;
    models::Record bank{};
    models::Info info{};
    CHECK(models::encode(data, 7, true, 12, bank));
    CHECK(models::decode(bank, 7, transmitter, decoded, info) == 1);
    CHECK(info.present && info.generation == 12);
    CHECK(decoded.model.inputs.size() == 64 && decoded.model.mixes.size() == 64);
    CHECK(decoded.model.inputs[63].condition.index() == l64);
    CHECK(decoded.model.mixes[63].condition.index() == l64 && decoded.model.mixes[63].curve == 4);
    Controls controls{};
    controls.analogs[0] = 100;
    const auto on = evaluate(decoded.model, controls);
    CHECK(on.frame.logical.active == std::numeric_limits<LogicalMask>::max());
    CHECK(on.frame.active_input_lines[63] && on.frame.active_mix_lines[63]);
    controls.analogs[0] = -100;
    CHECK(evaluate(decoded.model, controls).frame.logical.active == 0);
    decoded.model.logical_switches.back() =
        {LogicalFunction::or_, static_cast<std::uint8_t>(switch_count), 0};
    CHECK(validate(decoded.model).code == ErrorCode::logical_cycle);
}

void legacy_t12_banks_convert_without_changing_sender_settings() {
    using namespace coretx;
    namespace models = firmware::models;
    namespace codec = storage::detail;
    constexpr afhds2a::TxId transmitter{0x12345678};
    constexpr auto settings = firmware::input_storage::base_address;
    std::array<std::uint8_t, models::legacy_memory_size> source{};
    std::array<std::uint8_t, models::memory_size> target{};
    source.fill(0xFF);
    source[settings] = 0x49;
    source[firmware::calibration_storage::base_address] = 0x43;
    constexpr std::size_t slot{7};
    models::Data data{models::empty_model};
    data.radio.transmitter = transmitter;
    data.hardware_revision = 7;
    models::four_channel_model(data.model);
    data.model.logical_switches[7].function = LogicalFunction::greater;
    data.model.inputs[3].condition = {true, static_cast<std::uint8_t>(switch_count + 7),
                                     SwitchPosition::down};
    models::Record current{};
    CHECK(models::encode(data, slot, true, 42, current));
    auto legacy = std::span{source}.subspan(models::legacy_base + (slot * 2 + 1) *
                                                                models::legacy_record_size,
                                            models::legacy_record_size);
    std::ranges::copy(std::span{current}.first(34), legacy.begin());
    legacy[4] = 15;
    data.model.inputs[2].condition = {
        true, static_cast<std::uint8_t>(switch_count + legacy_logical_switch_count),
        SwitchPosition::down};
    const auto& model = data.model;
    codec::Writer out{legacy.first(legacy.size() - 4), 34};
    CHECK(codec::transfer_model_counts(out, model));
    CHECK(codec::transfer_model_lines<true>(out, model, true));
    CHECK(codec::transfer_model_extension(out, model, 15));
    CHECK(codec::transfer_multiswitch(out, model, true, true));
    CHECK(codec::transfer_dashboard_options(out, model));
    CHECK(codec::transfer_multiswitch_controls(out, model));
    CHECK(models::transfer_curves(out, model, true));
    CHECK(codec::transfer_tank(out, model));
    codec::Writer crc{legacy.last(4)};
    crc.word(storage::crc32(legacy.first(legacy.size() - 4)));
    auto directory = std::span{source}.subspan(models::legacy_directory_base, 64);
    codec::Writer dir{directory};
    dir.word(models::directory_magic);
    dir.field(std::uint8_t{1});
    dir.field(static_cast<std::uint8_t>(slot));
    dir.word(std::uint32_t{2});
    codec::Writer dir_crc{directory.last(4)};
    dir_crc.word(storage::crc32(directory.first(60)));
    CHECK(model_conversion::convert(source, target, transmitter) == nullptr);
    CHECK(target[settings] == 0x49 &&
          target[firmware::calibration_storage::base_address] == 0x43);
    CHECK(std::ranges::equal(directory, std::span{target}.subspan(models::directory_base, 64)));
    std::ranges::copy(std::span{target}.subspan(models::bank_address(slot, 1), current.size()),
                      current.begin());
    models::Info info{};
    CHECK(models::decode(current, slot, transmitter, data, info) == 1);
    CHECK(info.present && info.generation == 42 && data.hardware_revision == 7);
    CHECK(data.model.inputs[2].condition.index() == multiswitch_switch_base);
    CHECK(data.model.inputs[3].condition.index() == switch_count + 7);
    CHECK(data.model.logical_switches[63].function == LogicalFunction::disabled);
    CHECK(data.model.rx_voltage_source == RxVoltageSource::automatic);
    auto format16 = target;
    auto bank = std::span{format16}.subspan(models::bank_address(slot, 1), current.size());
    std::ranges::copy(current, bank.begin());
    bank[4] = 16; // The default RX selection uses the same zero bits as format 16.
    codec::Writer previous_crc{bank.last(4)};
    previous_crc.word(storage::crc32(bank.first(bank.size() - 4)));
    CHECK(model_conversion::convert(format16, target, transmitter) == nullptr);
    CHECK(std::ranges::equal(current, std::span{target}.subspan(models::bank_address(slot, 1),
                                                               current.size())));
    CHECK(target[settings] == format16[settings] &&
          target[models::directory_base] == format16[models::directory_base]);
    legacy[100] ^= 1;
    CHECK(model_conversion::convert(source, target, transmitter) != nullptr);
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
    expanded_model_round_trips_and_evaluates_l64();
    legacy_t12_banks_convert_without_changing_sender_settings();
    battery_scaling_uses_the_stock_divider_and_calibration();
    buzzer_plays_click_and_stops_at_midscale();
    safety_preloads_power_and_rf_before_output_mode();
    clock_and_adc_failures_are_reported();
    inputs_and_lcd_do_not_enable_rf_or_access_storage();
    application_controls();
    crsf_bay_sends_fresh_channels_and_turns_around_for_telemetry();
}
