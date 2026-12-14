// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/application.hpp"
#include "boards/x9e/model_conversion.hpp"

#include <cstdio>

namespace {

namespace fw = coretx::firmware;
using coretx::InputMode;

struct EepromImage {
    static constexpr std::size_t page_size = 64;
    inline static std::array<std::uint8_t, 32768> bytes{};

    static void initialize() noexcept {}
    static void select(std::uint8_t) noexcept {}
    static void service(coretx::TimestampUs) noexcept {}
    static bool busy() noexcept { return false; }
    static fw::I2cError error() noexcept { return fw::I2cError::none; }
    static auto state() noexcept { return fw::StorageProbeState::found; }
    static std::uint8_t acknowledged() noexcept { return 2; }
    static fw::StorageProbeResult result() noexcept {
        return {state(), error(), acknowledged()};
    }
    static bool read(std::uint16_t address, std::span<std::uint8_t> data) noexcept {
        std::copy_n(bytes.begin() + address, data.size(), data.begin());
        return true;
    }
    static bool write(std::uint16_t address, std::span<const std::uint8_t> data) noexcept {
        std::copy(data.begin(), data.end(), bytes.begin() + address);
        return true;
    }
};

using Store = fw::StorageSet<EepromImage, EepromImage>;
constexpr coretx::afhds2a::TxId transmitter{0x38234567};

struct RfOffBoard {
    using Memory = EepromImage;
    using Probe = EepromImage;
    using InternalRFModule = void;
    using ExternalRFModule = void;
    using Radio = void;
    static constexpr bool sb_three_position = true;
    static constexpr auto name = "X9E";
    inline static coretx::TimestampUs time{};
    static auto now_us() noexcept { return time; }
    static auto transmitter_id() noexcept { return transmitter; }
    static auto initialize() noexcept { return fw::stm32f072::HardwareError::none; }
    static bool stack_intact() noexcept { return true; }
    static void power_off() noexcept {}

    struct Display {
        inline static coretx::ui::Framebuffer frame{};
        inline static coretx::ui::Framebuffer presented{};
        static auto& framebuffer() noexcept { return frame; }
        static auto initialize() noexcept { return fw::LcdError::none; }
        static auto service() noexcept { return fw::LcdError::none; }
        static void begin_frame() noexcept { presented = frame; }
        static bool busy() noexcept { return false; }
    };
    struct Keys {
        inline static fw::Key key{};
        static void initialize() noexcept {}
        static fw::Key service(coretx::TimestampUs) noexcept {
            return std::exchange(key, fw::Key::none);
        }
    };
    struct Adc {
        static auto initialize() noexcept { return fw::AdcError::none; }
        static auto set_extended(bool) noexcept { return fw::AdcError::none; }
        static auto error() noexcept { return fw::AdcError::none; }
        static auto service(coretx::TimestampUs) noexcept { return fw::ScanEvent::complete; }
        static auto samples() noexcept {
            std::array<std::uint16_t, fw::sender_input_count> values{};
            values.fill(2048);
            return values;
        }
    };
    struct Inputs {
        static void initialize() noexcept {}
        static void configure(std::uint8_t) noexcept {}
        static std::uint8_t read() noexcept { return 0; }
        static void service(coretx::TimestampUs, bool) noexcept {}
        static void stop() noexcept {}
    };
    struct Watchdog {
        static void mark(unsigned) noexcept {}
        static std::uint32_t resets() noexcept { return 0; }
        static std::uint32_t last_fault() noexcept { return 0; }
    };
};

bool check_rf_off_dashboard() {
    EepromImage::bytes.fill(0xFF);
    auto model = fw::models::Data{};
    model.radio.transmitter = transmitter;
    model.model.multiswitch[0].address = 42;
    auto& mix = model.model.mixes[model.model.mixes.size() - 1];
    mix.source = {coretx::SourceKind::switch_position,
                  static_cast<std::uint8_t>(coretx::multiswitch_switch_base), false};
    const auto channel = mix.destination;
    fw::models::Record record{};
    if (!fw::models::encode(model, 0, true, 0, record)) {
        return false;
    }
    std::ranges::copy(record, EepromImage::bytes.begin() + fw::models::base);
    coretx::ControlSetup setup{};
    setup.calibration.fill({0, 2048, 4095});
    setup.mapping[0].reversed = setup.mapping[1].reversed = true;
    const auto cal = fw::calibration_storage::encode(setup, 0);
    std::ranges::copy(cal, EepromImage::bytes.begin() + fw::calibration_storage::base_address);

    fw::Application<RfOffBoard> app{};
    if (app.initialize() != fw::ApplicationState::starting) {
        return false;
    }
    unsigned tick = 0;
    const auto step = [&](const fw::Key key = fw::Key::none) {
        RfOffBoard::Keys::key = key;
        RfOffBoard::time = coretx::TimestampUs{++tick * 5'000U};
        (void)app.service(RfOffBoard::time);
    };
    while (tick < 500 && (!app.models().editable() || app.storage_pending())) {
        step();
    }
    const auto& diagnostics = app.diagnostics();
    if (!app.models().editable() || !diagnostics.output_valid() ||
        diagnostics.evaluation().frame.channels[channel] >= 0) {
        return false;
    }
    for (unsigned pass = 0; pass < 24; ++pass) {
        step();
    }
    for (int slot = 0; slot < 16; ++slot) {
        using Layout = fw::OverviewLayout;
        const auto x = slot * Layout::channel_spacing + Layout::bar_left;
        if (!RfOffBoard::Display::presented.pixel_at(x, Layout::bar_top)) {
            return false;
        }
    }
    step(fw::Key::down);
    if (diagnostics.page() != fw::Diagnostics::overview_page) {
        return false;
    }
    step(fw::Key::page);
    if (diagnostics.page() != fw::Diagnostics::system_page) {
        return false;
    }
    step(fw::Key::page);
    if (diagnostics.page() != fw::Diagnostics::page_count) {
        return false;
    }
    step(fw::Key::ok);
    return app.output() == fw::RadioOutput::off &&
           diagnostics.evaluation().frame.channels[channel] > 0;
}

bool check_full_model() {
    namespace models = fw::models;
    models::Data data{models::empty_model};
    data.radio.transmitter = transmitter;
    data.model.dashboard_channels[15] = 32;
    if (!data.model.inputs.try_resize(64) || !data.model.mixes.try_resize(64)) {
        return false;
    }
    for (std::size_t i = 0; i < 64; ++i) {
        auto& input = data.model.inputs[i];
        input.destination = static_cast<std::uint8_t>(i);
        input.source = {coretx::SourceKind::maximum, 0, false};
        auto& mix = data.model.mixes[i];
        mix.destination = static_cast<std::uint8_t>(i / 2);
        mix.source.index = static_cast<std::uint8_t>(i);
        auto& logical = data.model.logical_switches[i];
        logical.function = coretx::LogicalFunction::greater;
        logical.threshold = (i % 2 == 0) ? coretx::resolution : -coretx::resolution;
    }
    auto& last_mix = data.model.mixes[63];
    last_mix.multiplex = coretx::Multiplex::replace;
    last_mix.condition = {true, static_cast<std::uint8_t>(coretx::switch_count + 63U),
                          coretx::SwitchPosition::down};
    data.model.outputs[31].reversed = true;
    models::Record record{};
    models::Data decoded{models::empty_model};
    models::Info info{};
    if (models::count != 8 || !models::encode(data, 7, true, 42, record) ||
        models::decode(record, 7, transmitter, decoded, info) != 1 ||
        decoded.model.inputs.size() != 64 || decoded.model.mixes.size() != 64 ||
        decoded.model.mixes[63].source.index != 63 ||
        decoded.model.mixes[63].condition.index() != last_mix.condition.index() ||
        decoded.model.dashboard_channels[15] != 32 ||
        decoded.model.logical_switches[62].threshold != coretx::resolution ||
        decoded.model.logical_switches[63].threshold != -coretx::resolution) {
        return false;
    }
    coretx::LogicalState state{};
    const auto evaluation = coretx::evaluate(decoded.model, coretx::Controls{}, state);
    return evaluation && evaluation.frame.inputs[63] == coretx::resolution &&
           (evaluation.frame.logical.active & coretx::logical_bit(63)) != 0 &&
           evaluation.frame.channels[31] == -coretx::resolution;
}

bool check_v17_conversion() {
    namespace models = fw::models;
    namespace packed = coretx::storage::detail;
    const auto legacy = [] {
        models::Data data{models::empty_model};
        models::four_channel_model(data.model);
        data.model.outputs[15].reversed = true;
        data.model.dashboard_channels[0] = 16;
        data.model.mixes[0].source = {coretx::SourceKind::switch_position,
                                     coretx::multiswitch_switch_base, false};
        data.model.mixes[0].condition = {
            true, coretx::switch_count + coretx::legacy_logical_switch_count,
            coretx::SwitchPosition::down};
        return data;
    }();
    models::Record record{};
    record.fill(0xFF);
    packed::Writer out{record};
    out.word(models::magic);
    constexpr std::uint8_t header[]{17, 7, 1, 1};
    for (const auto byte : header) {
        out.field(byte);
    }
    out.word(42);
    out.word(transmitter.value);
    out.word(0);
    out.field(std::uint8_t{0});
    out.field(std::uint8_t{0});
    for (const auto ch : legacy.name) {
        out.field(static_cast<std::uint8_t>(ch));
    }
    if (!packed::transfer_model_counts(out, legacy.model) ||
        !packed::transfer_model_lines(out, legacy.model, true, true, 17) ||
        !packed::transfer_model_extension(out, legacy.model, 17) ||
        !packed::transfer_multiswitch(out, legacy.model, true, true) ||
        !packed::transfer_dashboard_options(out, legacy.model, true, true) ||
        !packed::transfer_multiswitch_controls(out, legacy.model) ||
        !models::transfer_curves(out, legacy.model, true) ||
        !packed::transfer_tank(out, legacy.model, true, true, false)) {
        return false;
    }
    packed::Writer crc{std::span{record}.last(4)};
    crc.word(coretx::storage::crc32(std::span{record}.first(record.size() - 4)));
    EepromImage::bytes.fill(0xFF);
    EepromImage::bytes[0] = 37;
    constexpr auto address = models::bank_address(7, 1);
    std::ranges::copy(record, EepromImage::bytes.begin() + address);
    std::array<std::uint8_t, models::memory_size> upgraded{};
    models::Data decoded{models::empty_model};
    models::Info info{};
    if (models::decode(record, 7, transmitter, decoded, info) != 3 ||
        coretx::x9e::convert_models(EepromImage::bytes, upgraded, transmitter) || upgraded[0] != 37) {
        return false;
    }
    std::copy_n(upgraded.begin() + address, record.size(), record.begin());
    return models::decode(record, 7, transmitter, decoded, info) == 1 && info.generation == 42 &&
           decoded.model.outputs[15].reversed && !decoded.model.outputs[31].reversed &&
           decoded.model.dashboard_channels[0] == 16 && decoded.model.dashboard_channels[15] == 16 &&
           decoded.model.mixes[0].source.index == coretx::multiswitch_switch_base &&
           decoded.model.mixes[0].condition.index() == coretx::multiswitch_switch_base;
}

bool run_until_ready(Store& store, fw::Diagnostics& diagnostics) {
    for (unsigned i = 0; i < 5000; ++i) {
        const coretx::TimestampUs now{i * 5000U};
        store.service_inputs(now, diagnostics);
        if (store.input.loaded()) {
            store.service_models(now, store.models.data().model, fw::RadioSettings{transmitter});
        }
        if (store.models.editable() && store.shutdown_ready()) {
            return true;
        }
    }
    return false;
}

bool check_old_input_setup() {
    coretx::InputSetup setup{};
    setup.modes[6] = setup.modes[7] = InputMode::pot;
    setup.calibration[6] = {321, 1800, 3810};
    auto old = fw::input_storage::encode(setup, 7);
    const auto current = fw::input_storage::decode(old);
    if (!current.valid() || !(current.setup == setup)) {
        return false;
    }

    setup.modes[8] = setup.modes[9] = InputMode::pot;
    for (const auto version : {std::uint8_t{8}, std::uint8_t{9}}) {
        old[4] = version;
        const auto payload = std::span{old}.first(old.size() - 4);
        coretx::storage::detail::Writer checksum{std::span{old}.last(4)};
        checksum.word(coretx::storage::crc32(payload));
        const auto upgraded = fw::input_storage::decode(old);
        if (!upgraded.valid() || upgraded.generation != 7 || !(upgraded.setup == setup)) {
            return false;
        }
    }
    return true;
}

bool check_sliders() {
    fw::Diagnostics diagnostics{};
    auto setup = diagnostics.input_setup();
    setup.modes[6] = setup.modes[7] = InputMode::pot;
    setup.modes[8] = setup.modes[9] = InputMode::pot;
    if (!diagnostics.set_input_setup(setup)) {
        return false;
    }

    std::array<std::uint16_t, fw::sender_input_count> samples{};
    samples.fill(2048);
    diagnostics.begin_calibration();
    diagnostics.observe(samples, {});
    diagnostics.handle(fw::Key::ok);

    samples.fill(400);
    samples[12] = 720;
    samples[13] = 480;
    samples[14] = 560;
    diagnostics.observe(samples, {});
    samples.fill(3600);
    samples[11] = 3250;
    samples[13] = 3420;
    samples[14] = 3500;
    diagnostics.observe(samples, {});

    const auto s1 = diagnostics.calibration_row(6);
    const auto s2 = diagnostics.calibration_row(7);
    const auto ls = diagnostics.calibration_row(8);
    const auto rs = diagnostics.calibration_row(9);
    if (diagnostics.calibration_pages() != 1 || !s1 || !s2 || !ls || !rs ||
        s1->name != "S1" || s1->sample != 3250 || s2->name != "S2" || s2->sample != 3600 ||
        ls->name != "LS" || ls->sample != 3420 || rs->name != "RS" || rs->sample != 3500) {
        return false;
    }

    coretx::ui::Framebuffer display;
    fw::render_dashboard(diagnostics, nullptr, display);
    bool slider_value_on_wide_panel = false;
    for (int x = 190; x < display.width; ++x) {
        for (int y = 54; y < 60; ++y) {
            slider_value_on_wide_panel |= display.pixel_at(x, y);
        }
    }

    diagnostics.handle(fw::Key::ok);
    if (!slider_value_on_wide_panel || !diagnostics.calibrated()) {
        return false;
    }

    EepromImage::bytes.fill(0xFF);
    Store store{setup};
    fw::Diagnostics initial{};
    store.initialize(transmitter);
    if (!run_until_ready(store, initial) || !store.calibration.save(diagnostics.setup()) ||
        !store.input.save(diagnostics.input_setup()) ||
        !store.models.rename(store.models.active(), fw::models::Name{"X9E"}) ||
        !run_until_ready(store, initial)) {
        return false;
    }
    const auto upper_half = std::span{EepromImage::bytes}.last(16'384);
    if (std::ranges::all_of(upper_half, [](auto byte) { return byte == 0xFF; })) {
        return false;
    }

    Store reboot{setup};
    fw::Diagnostics restored{};
    reboot.initialize(transmitter);
    if (!run_until_ready(reboot, restored) ||
        !restored.set_input_setup(reboot.input.setup())) {
        return false;
    }
    const auto& axes = restored.input_setup().calibration;
    return restored.calibrated() && std::string_view{reboot.models.data().name.data()} == "X9E" &&
           axes[6].minimum == 400 && axes[6].maximum == 3250 &&
           axes[7].minimum == 720 && axes[7].maximum == 3600 &&
           axes[8].minimum == 480 && axes[8].maximum == 3420 &&
           axes[9].minimum == 560 && axes[9].maximum == 3500;
}

} // namespace

int main() {
    if (!check_full_model() || !check_v17_conversion()) {
        std::fputs("X9E expanded model or format 17 conversion failed\n", stderr);
        return 1;
    }
    if (!check_rf_off_dashboard()) {
        std::fputs("X9E System Info or RF-off MultiSwitch failed\n", stderr);
        return 1;
    }
    if (!check_old_input_setup()) {
        std::fputs("X9E side-slider migration failed\n", stderr);
        return 1;
    }
    if (!check_sliders()) {
        std::fputs("X9E slider calibration, wide layout or EEPROM restart failed\n", stderr);
        return 1;
    }
}
