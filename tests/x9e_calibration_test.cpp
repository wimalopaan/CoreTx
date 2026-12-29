// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/application.hpp"
#include "boards/common/button_navigation.hpp"
#include "boards/common/power_button.hpp"
#if CORETX_MODEL_TRANSFER
#include "boards/common/usb_session.hpp"
#endif
#if CORETX_CRSF
#include "boards/common/multi_crsf_menu.hpp"
#endif
#include "boards/x9e/model_conversion.hpp"

#include <cstdio>
#include <vector>

namespace {

namespace fw = coretx::firmware;
using coretx::InputMode;

struct EepromImage {
    static constexpr std::size_t page_size = 64;
    inline static std::array<std::uint8_t, 32768> bytes{};
    inline static unsigned operation_writes{};
    inline static bool fail_operation_write{};
    inline static bool fail_model_write{};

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
        if (fail_model_write && address >= fw::models::bank_address(0, 1) &&
            address < fw::models::bank_address(0, 1) + fw::models::record_size) return false;
        if (address >= coretx::x9e::OperationCodec::base_address &&
            address < coretx::x9e::BatteryCodec::base_address) {
            ++operation_writes;
            if (fail_operation_write) return false;
        }
        std::copy(data.begin(), data.end(), bytes.begin() + address);
        return true;
    }
};

using Store = fw::StorageSet<EepromImage, EepromImage>;
constexpr coretx::afhds2a::TxId transmitter{0x38234567};

constexpr bool menu_key_is_debounced_and_does_not_repeat() {
    fw::BasicButtonNavigation<fw::ButtonOrder::cancel_first_page> navigation{};
    constexpr auto menu = fw::button_detail::menu_mask;
    const auto step = [&](std::uint32_t time, std::uint8_t buttons) {
        return navigation.service(coretx::TimestampUs{time}, buttons, 0);
    };
    return step(1, menu) == fw::Key::none &&
           step(20'001, menu) == fw::Key::menu &&
           step(1'000'001, menu) == fw::Key::none &&
           step(1'000'002, 0) == fw::Key::none &&
           step(1'020'002, 0) == fw::Key::none &&
           step(1'020'003, menu) == fw::Key::none &&
           step(1'040'003, menu) == fw::Key::menu;
}
static_assert(menu_key_is_debounced_and_does_not_repeat());

constexpr bool telemetry_dashboard_uses_two_columns() {
    namespace tm = coretx::telemetry;
    constexpr tm::Key voltage{tm::Source::afhds2a, tm::Quantity::receiver_voltage};
    constexpr tm::Key current{tm::Source::crsf, tm::Quantity::current};
    tm::FixedPool<4> pool{};
    pool.publish(current, 0, coretx::TimestampUs{1});
    const tm::DashboardSettings settings{true, {tm::sensor_id(voltage)}};
    coretx::ui::Framebuffer display{};
    fw::TelemetryDashboard{}.render(display, settings, pool, coretx::TimestampUs{2});
    const auto visible = [&](const int x, const int y) {
        for (int row = y; row < y + 6; ++row) {
            for (int column = x; column < x + 24; ++column) {
                if (display.pixel_at(column, row)) {
                    return true;
                }
            }
        }
        return false;
    };
    return visible(0, 10) && visible(106, 10) && !visible(0, 18);
}
static_assert(telemetry_dashboard_uses_two_columns());

constexpr bool telemetry_dashboard_scrolls_without_ok() {
    namespace tm = coretx::telemetry;
    using coretx::TimestampUs;
    using fw::Key;
    struct Store {
        struct Data {
            coretx::Model model{};
        } data_;
        constexpr Data& data() noexcept { return data_; }
        constexpr bool save() const noexcept { return true; }
        constexpr const char* message() const noexcept { return nullptr; }
    } store;
    tm::FixedPool<24> pool{};
    const auto sensor = [](std::uint8_t instance) {
        return tm::Key{tm::Source::crsf, tm::Quantity::current, instance};
    };
    for (std::uint8_t i = 0; i < 16; ++i) {
        pool.publish(sensor(i), 1000, TimestampUs{1});
    }
    fw::TelemetryDashboard page{};
    coretx::ui::Framebuffer display{};
    const auto& settings = store.data().model.telemetry_dashboard;
    const auto arrows = [&](bool up, bool down) {
        page.render(display, settings, pool, TimestampUs{2});
        const int width = coretx::ui::Framebuffer::width;
        return (display.pixel_at(width - 10, 59) == up) &&
               (display.pixel_at(width - 4, 61) == down);
    };
    if (!arrows(false, true)) {
        return false;
    }
    for (int i = 1; i <= 15; ++i) {
        if (!page.handle(Key::down, pool.entries(), store) ||
            (i == 12 && !arrows(true, true))) {
            return false;
        }
    }
    if (!arrows(true, false) || !page.handle(Key::ok, pool.entries(), store) ||
        settings.pins[0] != tm::sensor_id(sensor(15)) || !arrows(false, true)) {
        return false;
    }
    page.reset();
    store.data().model.telemetry_dashboard.pins = {};
    for (std::uint8_t i = 0; i < 12; ++i) {
        if (!page.handle(Key::ok, pool.entries(), store) ||
            settings.pins[i] != tm::sensor_id(sensor(i)) ||
            !page.handle(Key::down, pool.entries(), store)) {
            return false;
        }
    }
    const auto full = settings;
    if (!page.handle(Key::ok, pool.entries(), store) || settings != full) {
        return false;
    }
    if constexpr (fw::features::crsf_sensor_catalog) {
        namespace crsf = coretx::crsf;
        page.reset();
        store.data().model.telemetry_dashboard.pins = {};
        crsf::SensorCatalog catalog{};
        constexpr std::array<std::uint8_t, 17> payload{128, 0x13, 0xFA};
        catalog.observe(0, crsf::CRSF_FRAMETYPE_CELLS, payload, TimestampUs{1});
        const auto group_arrows = [&](bool up, bool down) {
            page.render(display, settings, pool, TimestampUs{2}, &catalog);
            const int width = coretx::ui::Framebuffer::width;
            return (display.pixel_at(width - 10, 59) == up) &&
                   (display.pixel_at(width - 4, 61) == down);
        };
        const auto handle = [&](Key key) { return page.handle(key, pool.entries(), store, &catalog); };
        if (!group_arrows(false, false) || !handle(Key::menu) || !group_arrows(false, true)) {
            return false;
        }
        for (int i = 0; i < 7; ++i) {
            if (!handle(Key::down)) {
                return false;
            }
        }
        if (!group_arrows(true, false) || !handle(Key::cancel) || !handle(Key::ok) ||
            settings.pins[0] != tm::crsf_group_id(0, crsf::CRSF_FRAMETYPE_CELLS, 128)) {
            return false;
        }
        constexpr std::array<std::uint8_t, 8> battery{0, 48, 0, 12};
        catalog.observe(1, crsf::CRSF_FRAMETYPE_BATTERY_SENSOR, battery, TimestampUs{1});
        const auto group = tm::crsf_group_id(1, crsf::CRSF_FRAMETYPE_BATTERY_SENSOR, 0);
        const auto current = tm::crsf_field_id(group, 1);
        if (!handle(Key::down) || !handle(Key::menu) || !handle(Key::down) ||
            !handle(Key::ok) || settings.pins[1] != current || !handle(Key::cancel)) {
            return false;
        }
        if (!group_arrows(false, false)) {
            return false;
        }
        coretx::ui::Framebuffer expected{};
        expected.compact();
        constexpr auto right = coretx::ui::Framebuffer::width - 3;
        const auto shows_value = [&](std::string_view value) {
            expected.clear();
            const int left = right - 4 * static_cast<int>(value.size());
            expected.text(left, 10, value);
            for (int x = left; x < right; ++x) {
                for (int y = 10; y < 16; ++y) {
                    if (expected.pixel_at(x, y) != display.pixel_at(x, y)) {
                        return false;
                    }
                }
            }
            return true;
        };
        if (!shows_value("1.2 A")) {
            return false;
        }
        page.render(display, settings, pool, TimestampUs{5'000'001}, &catalog);
        return shows_value("--") && handle(Key::up) && handle(Key::cancel_long) && handle(Key::ok) &&
               settings.pins[1] == 0;
    }
    return true;
}
static_assert(telemetry_dashboard_scrolls_without_ok());

bool check_dual_crsf_telemetry() {
    using namespace coretx;
    namespace tm = coretx::telemetry;
    tm::FixedPool<32> pool{};
    crsf::Telemetry first{}, second{}, third{};
    std::array<std::uint8_t, 14> link{0xEA, 12, 0x14, 0xB5, 0xAE, 97, 0xF8};
    link.back() = crsf::crc8(std::span{link}.subspan(2, 11));
    for (const auto byte : link) {
        first.push(byte, TimestampUs{100});
    }
    link[5] = 51;
    link.back() = crsf::crc8(std::span{link}.subspan(2, 11));
    for (const auto byte : link) {
        second.push(byte, TimestampUs{200});
    }
    link[5] = 33;
    link.back() = crsf::crc8(std::span{link}.subspan(2, 11));
    for (const auto byte : link) {
        third.push(byte, TimestampUs{300});
    }
    const tm::Key first_lq{tm::Source::crsf, tm::Quantity::link_quality};
    const tm::Key second_lq{tm::Source::crsf2, tm::Quantity::link_quality};
    const tm::Key third_lq{tm::Source::crsf3, tm::Quantity::link_quality};
    fw::publish_telemetry(first, pool, TimestampUs{200});
    fw::publish_telemetry(second, pool, TimestampUs{200}, RxVoltageSource::automatic, 0,
                          tm::Source::crsf2);
    fw::publish_telemetry(third, pool, TimestampUs{300}, RxVoltageSource::automatic, 0,
                          tm::Source::crsf3);
    if (!pool.find(first_lq) || !pool.find(second_lq) || !pool.find(third_lq) ||
        pool.find(first_lq)->value != 97 || pool.find(second_lq)->value != 51 ||
        pool.find(third_lq)->value != 33) {
        return false;
    }
    first.invalidate();
    fw::publish_telemetry(first, pool, TimestampUs{201});
    if (pool.find(first_lq)->valid || !pool.find(second_lq)->valid ||
        !pool.find(third_lq)->valid) {
        return false;
    }
    std::array<std::uint8_t, 12> battery{0xEA, 10, 0x08, 0, 52, 0, 0, 0, 0, 0, 100};
    battery.back() = crsf::crc8(std::span{battery}.subspan(2, 9));
    for (const auto byte : battery) {
        second.push(byte, TimestampUs{300});
    }
    fw::publish_telemetry(second, pool, TimestampUs{300}, RxVoltageSource::automatic, 0,
                          tm::Source::crsf2);
    battery[4] = 62;
    battery.back() = crsf::crc8(std::span{battery}.subspan(2, 9));
    for (const auto byte : battery) {
        third.push(byte, TimestampUs{400});
    }
    fw::publish_telemetry(third, pool, TimestampUs{400}, RxVoltageSource::automatic, 0,
                          tm::Source::crsf3);
    const tm::Key second_voltage{tm::Source::crsf2, tm::Quantity::flight_battery_voltage};
    const tm::Key third_voltage{tm::Source::crsf3, tm::Quantity::flight_battery_voltage};
    pool.service(TimestampUs{2'000'201});
    return pool.find(second_voltage) && pool.find(second_voltage)->value == 5200 &&
           pool.find(third_voltage) && pool.find(third_voltage)->value == 6200 &&
           !pool.find(second_lq)->fresh(TimestampUs{2'000'201}) &&
           pool.find(third_lq)->fresh(TimestampUs{2'000'201}) &&
           pool.find(second_voltage)->fresh(TimestampUs{5'000'299}) &&
           !pool.find(second_voltage)->fresh(TimestampUs{5'000'300}) &&
           pool.find(third_voltage)->fresh(TimestampUs{5'000'399}) &&
           !pool.find(third_voltage)->fresh(TimestampUs{5'000'400});
}

#if CORETX_CRSF && CORETX_MULTI_CRSF
bool check_two_and_three_link_dashboard() {
    namespace tm = coretx::telemetry;
    using Display = coretx::ui::Framebuffer;
    tm::FixedPool<32> pool{};
    constexpr coretx::TimestampUs sampled_at{100};
    pool.publish(tm::transmitter_battery, 6000, sampled_at);
    pool.publish({tm::Source::crsf, tm::Quantity::flight_battery_voltage}, 5000, sampled_at);
    pool.publish({tm::Source::crsf2, tm::Quantity::flight_battery_voltage}, 6000, sampled_at);
    pool.publish({tm::Source::crsf3, tm::Quantity::flight_battery_voltage}, 7000, sampled_at);
    pool.publish({tm::Source::crsf2, tm::Quantity::cell_voltage_sum, 7}, 12340, sampled_at);
    pool.publish({tm::Source::crsf3, tm::Quantity::cell_voltage_minimum, 9}, 3850, sampled_at);
    constexpr std::array auxiliary{
        coretx::RxVoltageSelection{coretx::RxVoltageSource::cells_sum, 7},
        coretx::RxVoltageSelection{coretx::RxVoltageSource::cells_minimum, 9}};
    constexpr std::string_view model_name{"LongModel123"};
    for (const auto source : {tm::Source::crsf, tm::Source::crsf2, tm::Source::crsf3}) {
        pool.publish({source, tm::Quantity::link_quality}, 100, sampled_at);
        pool.publish({source, tm::Quantity::rssi, 1}, -130, sampled_at);
    }
    const auto render = [&](const coretx::TimestampUs now, const unsigned enabled = 0b111U) {
        Display display{};
        display.compact();
        fw::render_overview_header(display, pool, fw::RadioOutput::external, now, model_name,
                                   coretx::RxVoltageSource::automatic, 0, 3, auxiliary, enabled);
        return display;
    };
    const auto same_region = [](const Display& left, const Display& right, const int x0,
                                const int x1, const int y0, const int y1) {
        for (int y = y0; y < y1; ++y) {
            for (int x = x0; x < x1; ++x) {
                if (left.pixel_at(x, y) != right.pixel_at(x, y)) {
                    return false;
                }
            }
        }
        return true;
    };
    const auto fresh = render(sampled_at);
    Display expected{};
    expected.compact();
    expected.text(53, 0, "RX@1");
    expected.text(81, 0, "5.00V");
    expected.text(106, 0, "RX@2");
    expected.text(130, 0, "12.34V");
    expected.text(159, 0, "MIN@3");
    expected.text(187, 0, "3.85V");
    expected.text(0, 7, "LQ/RSSI");
    expected.text(32, 7, "M1:100/-130");
    expected.text(84, 7, "M2:100/-130");
    expected.text(136, 7, "M3:100/-130");
    expected.text(164, 13, model_name);
    if (!same_region(fresh, expected, 53, 212, 0, 6) ||
        !same_region(fresh, expected, 0, 212, 7, 19)) {
        return false;
    }
    for (const auto& [indicator, suffix] : {
             std::pair{fw::ArmingIndicator::armed, "ARM"},
             std::pair{fw::ArmingIndicator::disarmed, "DISARM"},
             std::pair{fw::ArmingIndicator::unknown, "---"}}) {
        Display actual{}, wanted = expected;
        actual.compact();
        fw::render_overview_header(actual, pool, fw::RadioOutput::external, sampled_at, model_name,
                                   coretx::RxVoltageSource::automatic, 0, 3, auxiliary, 0b111U,
                                   indicator);
        wanted.text(0, fw::OverviewLayout::model_overflow_y, coretx::ui::tr::output_channels);
        wanted.text(static_cast<int>(std::string_view{coretx::ui::tr::output_channels}.size() + 1) *
                        fw::OverviewLayout::character_width,
                    fw::OverviewLayout::model_overflow_y, suffix);
        if (!same_region(actual, wanted, 0, 212, 7, 19)) return false;
    }
    const auto two_links = render(sampled_at, 0b011U);
    const Display empty{};
    Display expected_two{};
    expected_two.compact();
    expected_two.text(0, 7, "LQ/RSSI");
    expected_two.text(32, 7, "M1:100/-130");
    expected_two.text(84, 7, "M2:100/-130");
    expected_two.text(164, 7, model_name);
    if (!same_region(two_links, fresh, 53, 159, 0, 6) ||
        !same_region(two_links, empty, 159, 212, 0, 6) ||
        !same_region(two_links, expected_two, 0, 212, 7, 19)) {
        return false;
    }
    fw::Diagnostics state{true};
    auto setup = coretx::x9e_input_defaults();
    setup.external_module = false;
    setup.crsf2_enabled = true;
    setup.crsf3_enabled = false;
    if (!state.set_input_setup(setup)) return false;
    Display second_only{};
    fw::render_overview(state, second_only, pool, fw::RadioOutput::external, sampled_at,
                        "Test", nullptr, fw::OverviewSection::header, 0, 3);
    Display expected_second{};
    expected_second.compact();
    expected_second.text(53, 0, "RX@2");
    expected_second.text(81, 0, "6.00V");
    expected_second.text(0, 7, "LQ/RSSI");
    expected_second.text(32, 7, "M2:100/-130");
    expected_second.text(196, 7, "Test");
    if (!same_region(second_only, expected_second, 53, 212, 0, 6) ||
        !same_region(second_only, expected_second, 0, 212, 7, 19)) {
        return false;
    }
    tm::FixedPool<32> no_third = pool;
    no_third.clear(tm::Source::crsf3);
    Display absent{};
    absent.compact();
    fw::render_overview_header(absent, no_third, fw::RadioOutput::external, sampled_at, "Test",
                               coretx::RxVoltageSource::automatic, 0, 3, auxiliary);
    if (same_region(fresh, absent, 159, 212, 0, 6)) {
        return false;
    }
    const auto stale_link = render(coretx::TimestampUs{2'000'101});
    const auto expired_battery = render(coretx::TimestampUs{5'000'100});
    return !same_region(fresh, stale_link, 84, 128, 7, 13) &&
           !same_region(fresh, expired_battery, 159, 212, 0, 6);
}

bool check_four_link_dashboard() {
    namespace tm = coretx::telemetry;
    tm::FixedPool<32> pool{};
    constexpr coretx::TimestampUs now{5'000'000};
    pool.publish({tm::crsf_source(3), tm::Quantity::flight_battery_voltage}, 7400, now);
    coretx::ui::Framebuffer with_fourth{}, without_fourth{};
    with_fourth.compact();
    without_fourth.compact();
    fw::render_overview_header(with_fourth, pool, fw::RadioOutput::external, now, "Test",
                               coretx::RxVoltageSource::automatic, 0, 4);
    pool.clear(tm::crsf_source(3));
    fw::render_overview_header(without_fourth, pool, fw::RadioOutput::external, now, "Test",
                               coretx::RxVoltageSource::automatic, 0, 4);
    for (int y = 0; y < 6; ++y) {
        for (int x = 53; x < 106; ++x) {
            if (with_fourth.pixel_at(x, y) != without_fourth.pixel_at(x, y)) {
                return true;
            }
        }
    }
    return false;
}
#endif

struct RfOffBoard {
    using Memory = EepromImage;
    using Probe = EepromImage;
    using InternalRFModule = void;
    using ExternalRFModule = void;
    using Radio = void;
    static constexpr bool sb_three_position = true;
    static constexpr auto name = "X9E";
    inline static coretx::TimestampUs time{};
    static constexpr std::int32_t battery_millivolts(const std::uint16_t raw) noexcept { return raw; }
    static auto now_us() noexcept { return time; }
    static auto transmitter_id() noexcept { return transmitter; }
    static fw::BoardInitResult initialize() noexcept { return fw::BoardInitResult::ok; }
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
            std::array<std::uint16_t, fw::adc_input_count> values{};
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

struct TopStatusBoard : RfOffBoard {
    using Power = fw::PowerButton;
    inline static bool pressed{}, released{};
    static bool power_button_pressed() noexcept { return pressed; }
    static void release_power() noexcept { released = true; }
    struct Display : RfOffBoard::Display {
        inline static unsigned frames{};
        static void begin_frame() noexcept {
            RfOffBoard::Display::begin_frame();
            ++frames;
        }
    };
    struct Inputs : RfOffBoard::Inputs {
        static void play(coretx::TimestampUs, unsigned, coretx::DurationUs) noexcept {}
    };
};

#if CORETX_MODEL_TRANSFER
struct LiveUsbLink {
    inline static bool online{true};
    inline static std::vector<std::uint8_t> input{}, output{};
    inline static std::size_t read_at{};
    static bool connected() { return online; }
    static std::size_t read(std::uint8_t* byte, std::size_t) {
        if (read_at == input.size()) return 0;
        *byte = input[read_at++];
        return 1;
    }
    static std::size_t write(const std::uint8_t* data, std::size_t size) {
        output.insert(output.end(), data, data + size);
        return size;
    }
};

bool check_usb_live_model() {
    namespace usb = fw::usb;
    struct Identity {
        enum : std::uint8_t { board = 4, language = 1 };
    };
    EepromImage::bytes.fill(0xFF);
    fw::models::Data model{};
    model.radio.transmitter = transmitter;
    fw::models::default_name(model.name, 0);
    const auto original_name = model.name;
    fw::models::Record record{};
    if (!fw::models::encode(model, 0, true, 0, record)) return false;
    std::ranges::copy(record, EepromImage::bytes.begin() + fw::models::base);
    RfOffBoard::time = {};
    fw::Application<RfOffBoard> app{};
    usb::Session<LiveUsbLink, Identity> session{};
    if (app.initialize() != fw::ApplicationState::starting) return false;
    const auto step = [&](fw::Key key = fw::Key::none, unsigned elapsed = 10'000) {
        RfOffBoard::Keys::key = key;
        RfOffBoard::time = RfOffBoard::time + coretx::DurationUs{elapsed};
        session.service(app, RfOffBoard::time);
        (void)app.service(RfOffBoard::time);
    };
    for (unsigned i = 0; i < 700; ++i) step();
    if (!app.transfer_ready(0)) return false;
    const auto baseline = EepromImage::bytes;
    const auto send = [&](usb::Command command, usb::Reply reply,
                          std::span<const std::uint8_t> payload = {}) {
        std::array<std::uint8_t, usb::frame_size> frame{};
        const auto size = usb::encode(std::to_underlying(command), payload, frame);
        LiveUsbLink::input.assign(frame.begin(), frame.begin() + static_cast<std::ptrdiff_t>(size));
        LiveUsbLink::read_at = 0;
        LiveUsbLink::output.clear();
        for (unsigned i = 0; i < 60 && LiveUsbLink::output.empty(); ++i) step();
        return LiveUsbLink::output.size() >= 10 &&
               LiveUsbLink::output[3] == std::to_underlying(reply);
    };
    if (!send(usb::transfer_info, usb::Reply::device_info) ||
        !std::ranges::equal(std::span{LiveUsbLink::output}.subspan(6, 4),
                            std::array<std::uint8_t, 4>{4, 0, fw::models::format_version, 3})) {
        return false;
    }
    model.name[0] = 'Z';
    model.radio.output = fw::RadioOutput::external;
    if (!fw::models::encode(model, 0, true, 0, record)) return false;
    const auto preview = [&] {
        if (!send(usb::Command::live_open, usb::Reply::device_info)) return false;
        std::array<std::uint8_t, 7> header{};
        usb::put_word(header.data() + 1, static_cast<std::uint16_t>(record.size()));
        usb::put_dword(header.data() + 3, coretx::storage::crc32(record));
        if (!send(usb::Command::live_put, usb::Reply::ok, header)) return false;
        for (std::size_t offset = 0; offset < record.size(); offset += 32) {
            std::array<std::uint8_t, 34> chunk{};
            usb::put_word(chunk.data(), static_cast<std::uint16_t>(offset));
            std::copy_n(record.begin() + static_cast<std::ptrdiff_t>(offset), 32, chunk.begin() + 2);
            if (!send(usb::Command::data, usb::Reply::ok, chunk)) return false;
        }
        return send(usb::Command::live_apply, usb::Reply::live_applied) &&
               app.models().data().name == model.name &&
               app.models().data().radio.output == fw::RadioOutput::off &&
               EepromImage::bytes == baseline;
    };
    if (!preview()) return false;
    step(fw::Key::menu);
    if (app.menu().visible() || !send(usb::Command::abort, usb::Reply::ok) ||
        app.models().data().name != original_name || !preview()) return false;
    LiveUsbLink::online = false;
    for (unsigned i = 0; i < 60; ++i) step();
    LiveUsbLink::online = true;
    if (app.models().data().name != original_name || EepromImage::bytes != baseline || !preview()) {
        return false;
    }
    step(fw::Key::none, 8'100'000);
    for (unsigned i = 0; i < 60; ++i) step();
    if (app.models().data().name != original_name || EepromImage::bytes != baseline ||
        !preview() || !send(usb::Command::live_save, usb::Reply::wait)) return false;
    for (unsigned i = 0; i < 30; ++i) step();
    if (EepromImage::bytes != baseline) return false;
    LiveUsbLink::output.clear();
    step(fw::Key::ok);
    for (unsigned i = 0; i < 100; ++i) step();
    if (LiveUsbLink::output.size() < 10 ||
        LiveUsbLink::output[3] != std::to_underlying(usb::Reply::saved) ||
        app.usb_transfer_state() != fw::UsbTransferState::idle || EepromImage::bytes == baseline) {
        return false;
    }
    fw::Application<RfOffBoard> reboot{};
    if (reboot.initialize() != fw::ApplicationState::starting) return false;
    for (unsigned i = 0; i < 700; ++i) {
        RfOffBoard::time = RfOffBoard::time + coretx::DurationUs{10'000};
        (void)reboot.service(RfOffBoard::time);
    }
    return reboot.models().data().name == model.name && reboot.models().editable();
}
#endif

bool check_operation_time_shutdown(const bool fail, const bool reset = false) {
    namespace x9e = coretx::x9e;
    EepromImage::bytes.fill(0xFF);
    EepromImage::operation_writes = 0;
    EepromImage::fail_operation_write = fail;
    const auto copy = [](const auto offset, const auto& record) {
        std::ranges::copy(record, EepromImage::bytes.begin() + offset);
    };
    copy(x9e::OperationCodec::base_address, x9e::OperationCodec::encode(1000, 3));
    auto model = fw::models::Data{};
    model.radio.transmitter = transmitter;
    fw::models::Record record{};
    if (!fw::models::encode(model, 0, true, 0, record)) return false;
    copy(fw::models::base, record);
    coretx::ControlSetup setup{};
    setup.calibration.fill({0, 2048, 4095});
    setup.mapping[0].reversed = setup.mapping[1].reversed = true;
    copy(fw::calibration_storage::base_address, fw::calibration_storage::encode(setup, 0));
    TopStatusBoard::time = {};
    TopStatusBoard::pressed = TopStatusBoard::released = false;
    fw::Application<TopStatusBoard> app{};
    if (app.initialize() != fw::ApplicationState::starting) return false;
    const auto step = [&](const fw::Key key = fw::Key::none, const unsigned interval = 10'000) {
        TopStatusBoard::Keys::key = key;
        TopStatusBoard::time = TopStatusBoard::time + coretx::DurationUs{interval};
        (void)app.service(TopStatusBoard::time);
    };
    for (unsigned i = 0; i < 700; ++i) step();
    if (!app.models().editable() || EepromImage::operation_writes != 0) {
        std::fprintf(stderr, "Before shutdown: model=%s writes=%u\n",
                     app.models().message(), EepromImage::operation_writes);
        return false;
    }
    if (reset) {
        step(fw::Key::ok_long);
        step(fw::Key::down);
        step(fw::Key::down);
        step(fw::Key::ok);
        using Menu = std::remove_cvref_t<decltype(app.menu())>;
        for (std::size_t row = 0; row < Menu::top_operation_reset_row; ++row) step(fw::Key::down);
        step(fw::Key::ok);
        step(fw::Key::down);
        step(fw::Key::ok);
        if (EepromImage::operation_writes != 0) return false;
        step(fw::Key::down);
        step(fw::Key::ok);
        step(fw::Key::up);
        step(fw::Key::ok);
        for (unsigned i = 0; i < 30; ++i) step(fw::Key::none, 1'000);
        x9e::BatteryCodec::Record battery{};
        std::copy_n(EepromImage::bytes.begin() + x9e::BatteryCodec::base_address,
                    battery.size(), battery.begin());
        const auto decoded = x9e::BatteryCodec::decode(battery);
        if (!decoded.valid() || decoded.setting.warning != 1) return false;
    } else if (!fail) {
        step(fw::Key::ok_long);
        step(fw::Key::down);
        step(fw::Key::ok);
        const auto before = TopStatusBoard::Display::frames;
        for (unsigned i = 0; i < 160; ++i) {
            step(i % 40 < 20 ? fw::Key::down : fw::Key::up, 1'000);
        }
        if (app.menu().screen() != fw::MenuScreen::setup ||
            TopStatusBoard::Display::frames <= before + 1) {
            std::fputs("X9E model setup redraw starves during fast scrolling\n", stderr);
            return false;
        }
    }
    TopStatusBoard::pressed = true;
    for (unsigned i = 0; i < 160; ++i) step();
    TopStatusBoard::pressed = false;
    for (unsigned i = 0; i < 350 && !TopStatusBoard::released; ++i) step();
    EepromImage::fail_operation_write = false;
    x9e::OperationCodec::Record bank{};
    const auto offset = x9e::OperationCodec::base_address + bank.size();
    std::copy_n(EepromImage::bytes.begin() + offset, bank.size(), bank.begin());
    const auto end = x9e::OperationCodec::decode(bank);
    std::copy_n(EepromImage::bytes.begin() + x9e::OperationCodec::base_address, bank.size(), bank.begin());
    const auto old = x9e::OperationCodec::decode(bank);
    if (TopStatusBoard::released && EepromImage::operation_writes != 0 &&
        old.valid() && old.setting == 1000 &&
        (fail ? end.status == fw::SettingsStatus::empty :
                end.valid() && end.generation == 4 && end.setting == (reset ? 1U : 1008U))) return true;
    std::fprintf(stderr, "Operation time: fail=%d release=%d writes=%u status=%d gen=%lu total=%lu\n",
                 fail, TopStatusBoard::released, EepromImage::operation_writes,
                 static_cast<int>(end.status), static_cast<unsigned long>(end.generation),
                 static_cast<unsigned long>(end.setting));
    return false;
}

constexpr bool check_top_status() {
    using coretx::TimestampUs;
    using coretx::DurationUs;
    coretx::x9e::TopStatus status{};
    auto now = TimestampUs{UINT32_MAX - 100};
    status.start(now);
    status.load_operation(25);
    status.rf_slot(1);
    now = now + DurationUs{1'250'000};
    status.tick(now);
    status.rf_slot(2);
    now = now + DurationUs{2'500'000};
    status.tick(now);
    status.rf_slot(std::nullopt);
    now = now + DurationUs{1'250'000};
    status.tick(now);
    if (status.hf_seconds(1) != 1 || status.hf_seconds(2) != 2 || status.operation_seconds() != 30) {
        return false;
    }
    status.reset_hf(2);
    status.reset_operation();
    const coretx::x9e::BatterySetup battery{70, 84};
    if (status.hf_seconds(1) != 1 || status.hf_seconds(2) || status.operation_seconds() ||
        status.battery(6900, battery).bars != 1) return false;
    status.tick(now + DurationUs{500'000});
    return status.battery(7100, battery).bars == 0 &&
           status.battery(8400, battery).bars == 5 && !status.battery(std::nullopt, battery).decivolts;
}
static_assert(check_top_status());

bool check_top_rssi_model_format() {
    namespace models = fw::models;
    models::Data data{};
    data.radio.transmitter = transmitter;
    data.model.crsf_channel_blocks()[1] = true;
    models::Record legacy{};
    if (!models::encode_native<false, false, 27>(data, 0, true, 1, legacy)) return false;
    std::array<std::uint8_t, models::memory_size> upgraded{}, original{};
    original.fill(0xFF);
    const auto address = models::bank_address(0, 0);
    std::ranges::copy(legacy, original.begin() + address);
    if (coretx::x9e::convert_models(original, upgraded, transmitter)) return false;
    models::Record current{};
    std::copy_n(upgraded.begin() + address, current.size(), current.begin());
    models::Info info{};
    data.model.set_top_rssi_source(1);
    if (models::decode(current, 0, transmitter, data, info) != 1 ||
        data.model.top_rssi_source() != 0 || !data.model.crsf_channel_blocks()[1]) return false;
    data.model.set_top_rssi_source(3);
    if (!models::encode(data, 0, true, 2, current)) return false;
    data.model.set_top_rssi_source(0);
    return models::decode(current, 0, transmitter, data, info) == 1 &&
           data.model.top_rssi_source() == 3 && data.model.crsf_channel_blocks()[1];
}

#if CORETX_CRSF
struct DualRfShared {
    inline static fw::CrsfClient client{};
};

template <unsigned Index> struct FakeDualRf {
    inline static fw::CrsfDiscoveryClient discovery_client{};
    inline static coretx::crsf::Telemetry telemetry_client{};
    inline static fw::CrsfClient* bound{};
    inline static bool active{}, fault{};
    inline static unsigned starts{}, services{}, shared_frames{}, set4_frames{};
    inline static coretx::multiswitch::Frame last_set4{};
    inline static std::size_t baud{};

    static auto& config() noexcept {
        if constexpr (Index == 0) return DualRfShared::client;
        else return discovery_client;
    }
    static auto& discovery() noexcept { return discovery_client; }
    static auto& telemetry() noexcept { return telemetry_client; }
    static void set_power_inverted(bool) noexcept {}
    static void bind_config(bool enabled) noexcept requires(Index == 0) {
        bound = enabled ? &DualRfShared::client : nullptr;
    }
    static void bind_config(fw::CrsfClient* client) noexcept requires(Index != 0) {
        bound = client;
    }
    static void power_off() noexcept { active = false; }
    static void initialize(coretx::TimestampUs now) noexcept {
        active = true;
        ++starts;
        telemetry_client = {};
        publish_link(now);
    }
    static void publish_link(const coretx::TimestampUs now) noexcept {
        std::array<std::uint8_t, 14> frame{0xEA, 12, 0x14,
                                           Index == 1 ? std::uint8_t{0xA1} : std::uint8_t{0xB5},
                                           Index == 1 ? std::uint8_t{0x9E} : std::uint8_t{0xAE},
                                           Index == 0 ? std::uint8_t{97}
                                           : Index == 1 ? std::uint8_t{51}
                                           : Index == 2 ? std::uint8_t{33} : std::uint8_t{22},
                                           0xF8};
        frame.back() = coretx::crsf::crc8(std::span{frame}.subspan(2, 11));
        for (auto byte : frame) telemetry_client.push(byte, now);
    }
    static bool set_baud(std::size_t index, coretx::TimestampUs) noexcept {
        baud = index;
        return active;
    }
    static fw::CrsfError error() noexcept {
        return fault ? fw::CrsfError::dma : active ? fw::CrsfError::none
                                                    : fw::CrsfError::not_initialized;
    }
    inline static coretx::crsf::Channels last_channels{};
    static fw::CrsfError service(coretx::TimestampUs now, const coretx::crsf::Channels& channels,
                                 bool valid, coretx::TimestampUs,
                                 coretx::multiswitch::Pages* pages,
                                 std::optional<bool> = std::nullopt) noexcept {
        ++services;
        if (error() != fw::CrsfError::none) return error();
        if (!valid) return fw::CrsfError::none;
        last_channels = channels;
        if (pages) {
            if (const auto slot = pages->due(now)) {
                last_set4 = pages->frame(*slot);
                ++set4_frames;
                pages->sent(*slot, now);
            }
        }
        std::array<std::uint8_t, 23> frame{};
        frame[0] = coretx::crsf::CRSF_ADDRESS_BROADCAST;
        frame[1] = static_cast<std::uint8_t>(frame.size() - 2);
        frame[2] = coretx::crsf::CRSF_FRAMETYPE_DEVICE_INFO;
        frame[3] = coretx::crsf::CRSF_ADDRESS_RADIO_TRANSMITTER;
        frame[4] = coretx::crsf::CRSF_ADDRESS_CRSF_TRANSMITTER;
        frame[5] = 'M';
        frame[6] = static_cast<std::uint8_t>('1' + Index);
        frame[frame.size() - 3] = 1;
        frame.back() = coretx::crsf::crc8(std::span{frame}.subspan(2, frame.size() - 3));
        discovery_client.on_frame(frame, now);
        if (bound) {
            ++shared_frames;
            bound->on_frame(frame, now);
        }
        return fw::CrsfError::none;
    }
};

struct DualRfBoard : RfOffBoard {
    using ExternalRFModule = FakeDualRf<0>;
    using SecondExternalRFModule = FakeDualRf<1>;
    struct TopDisplay {
        inline static std::optional<unsigned> rssi{};
        static void initialize() noexcept { rssi.reset(); }
        static void show(std::optional<unsigned>, unsigned, coretx::x9e::BatteryReading,
                         const std::optional<unsigned> signal) noexcept {
            rssi = signal;
        }
    };
    inline static constexpr char second_label[] = "AUX";
    using CrsfModules = std::tuple<
        fw::CrsfModule<ExternalRFModule, &coretx::InputSetup::external_module, &coretx::InputSetup::crsf_baud>,
        fw::CrsfModule<SecondExternalRFModule, &coretx::InputSetup::crsf2_enabled,
                       &coretx::InputSetup::crsf2_baud, second_label>>;
};

struct TripleRfBoard : DualRfBoard {
    using ThirdExternalRFModule = FakeDualRf<2>;
    using CrsfModules = std::tuple<
        fw::CrsfModule<ExternalRFModule, &coretx::InputSetup::external_module, &coretx::InputSetup::crsf_baud>,
        fw::CrsfModule<SecondExternalRFModule, &coretx::InputSetup::crsf2_enabled, &coretx::InputSetup::crsf2_baud>,
        fw::CrsfModule<ThirdExternalRFModule, &coretx::InputSetup::crsf3_enabled, &coretx::InputSetup::crsf3_baud>>;
};

struct SingleRfBoard : RfOffBoard {
    using ExternalRFModule = FakeDualRf<0>;
};

#if CORETX_MODEL_TRANSFER
bool check_usb_bench() {
    namespace usb = fw::usb;
    using coretx::SubtrimPermille;
    using enum fw::UsbBenchState;
    using Rf = FakeDualRf<0>;
    EepromImage::bytes.fill(0xFF);
    EepromImage::fail_model_write = false;
    fw::models::Data model{};
    model.radio = {transmitter, {}, fw::RadioOutput::external};
    fw::models::Record record{};
    if (!fw::models::encode(model, 0, true, 0, record)) return false;
    std::ranges::copy(record, EepromImage::bytes.begin() + fw::models::base);
    coretx::InputSetup inputs{true};
    const auto input_record = fw::input_storage::encode(inputs, 0);
    std::ranges::copy(input_record, EepromImage::bytes.begin() + fw::input_storage::base_address);
    coretx::ControlSetup setup{};
    setup.calibration.fill({0, 2048, 4095});
    setup.mapping[0].reversed = setup.mapping[1].reversed = true;
    const auto cal = fw::calibration_storage::encode(setup, 0);
    std::ranges::copy(cal, EepromImage::bytes.begin() + fw::calibration_storage::base_address);
    SingleRfBoard::time = {};
    Rf::starts = Rf::services = 0;
    Rf::fault = false;
    LiveUsbLink::online = true;
    fw::Application<SingleRfBoard> app{};
    usb::Session<LiveUsbLink> session{};
    if (app.initialize() != fw::ApplicationState::starting) return false;
    const auto step = [&](fw::Key key = fw::Key::none) {
        SingleRfBoard::Keys::key = key;
        SingleRfBoard::time = SingleRfBoard::time + coretx::DurationUs{5'000};
        session.service(app, SingleRfBoard::time);
        (void)app.service(SingleRfBoard::time);
    };
    const auto steps = [&](const unsigned count) {
        for (unsigned i = 0; i < count; ++i) step();
    };
    steps(500);
    if (!Rf::active || Rf::starts != 1) return false;
    const auto initial_channels = Rf::last_channels;
    const auto initial_eeprom = EepromImage::bytes;
    const auto send = [&](usb::Command command, usb::Reply reply,
                          std::span<const std::uint8_t> payload = {}) {
        std::array<std::uint8_t, usb::frame_size> frame{};
        const auto size = usb::encode(std::to_underlying(command), payload, frame);
        LiveUsbLink::input.assign(frame.begin(), frame.begin() + static_cast<std::ptrdiff_t>(size));
        LiveUsbLink::read_at = 0;
        LiveUsbLink::output.clear();
        for (unsigned i = 0; i < 12 && LiveUsbLink::output.empty(); ++i) step();
        return LiveUsbLink::output.size() >= 10 &&
               LiveUsbLink::output[3] == std::to_underlying(reply);
    };
    const auto open = [&] {
        if (!send(usb::bench_open, usb::Reply::device_info) ||
            app.usb_bench_state() != authorize ||
            !send(usb::Command::live_put, usb::Reply::error, std::array<std::uint8_t, 7>{
                0, static_cast<std::uint8_t>(record.size() & 0xff),
                static_cast<std::uint8_t>(record.size() >> 8)})) return false;
        step(fw::Key::ok);
        if (app.usb_bench_state() != authorize) return false;
        step(fw::Key::ok_long);
        return app.usb_bench_state() == editing &&
               send(usb::bench_status, usb::Reply::bench_status) &&
               LiveUsbLink::output[6] == std::to_underlying(editing);
    };
    const auto preview = [&] {
        std::array<std::uint8_t, 7> header{};
        usb::put_word(header.data() + 1, static_cast<std::uint16_t>(record.size()));
        usb::put_dword(header.data() + 3, coretx::storage::crc32(record));
        if (!send(usb::Command::live_put, usb::Reply::ok, header)) return false;
        for (std::size_t offset = 0; offset < record.size(); offset += 32) {
            std::array<std::uint8_t, 34> chunk{};
            usb::put_word(chunk.data(), static_cast<std::uint16_t>(offset));
            std::copy_n(record.begin() + static_cast<std::ptrdiff_t>(offset), 32, chunk.begin() + 2);
            if (!send(usb::Command::data, usb::Reply::ok, chunk)) return false;
        }
        return send(usb::Command::live_apply, usb::Reply::live_applied);
    };
    model.model.outputs[0].subtrim_permille = SubtrimPermille::constant<250>();
    model.radio.output = fw::RadioOutput::off;
    model.hardware_revision = fw::models::review_required;
    if (!fw::models::encode(model, 0, true, 0, record) || !open() || !preview() ||
        !Rf::active || Rf::starts != 1 || Rf::last_channels == initial_channels ||
        EepromImage::bytes != initial_eeprom ||
        !send(usb::Command::live_save, usb::Reply::error) ||
        !send(usb::bench_end, usb::Reply::ok) || app.usb_bench_state() != decision ||
        EepromImage::bytes != initial_eeprom) return false;
    const auto channels = Rf::last_channels;
    const auto frames = Rf::services;
    EepromImage::fail_model_write = true;
    step(fw::Key::ok);
    steps(28);
    EepromImage::fail_model_write = false;
    if (app.usb_bench_state() != save_error || EepromImage::bytes != initial_eeprom ||
        !Rf::active || Rf::starts != 1 || Rf::services != frames + 29 ||
        Rf::last_channels != channels) return false;
    const auto before_save = Rf::services;
    step(fw::Key::ok);
    steps(160);
    if (app.usb_bench_state() != off || EepromImage::bytes == initial_eeprom ||
        !Rf::active || Rf::starts != 1 || Rf::services != before_save + 161 ||
        Rf::last_channels != channels) return false;
    const auto saved = EepromImage::bytes;
    if (!open()) return false;
    step(fw::Key::cancel);
    if (app.usb_bench_state() != decision || !Rf::active ||
        !send(usb::bench_status, usb::Reply::bench_status) ||
        LiveUsbLink::output[6] != std::to_underlying(decision) ||
        !send(usb::bench_end, usb::Reply::ok)) return false;
    step(fw::Key::ok);
    if (app.usb_bench_state() != off || !Rf::active || EepromImage::bytes != saved) return false;
    model.model.outputs[0].subtrim_permille = SubtrimPermille::constant<500>();
    if (!fw::models::encode(model, 0, true, 0, record) || !open() || !preview() ||
        Rf::last_channels == channels) return false;
    const auto latest = Rf::last_channels;
    LiveUsbLink::online = false;
    steps(4);
    if (app.usb_bench_state() != decision || !Rf::active ||
        Rf::last_channels != latest || EepromImage::bytes != saved) return false;
    step(fw::Key::cancel);
    if (Rf::active || app.output() != fw::RadioOutput::off) return false;
    steps(160);
    return app.usb_bench_state() == off && EepromImage::bytes == saved &&
           app.models().data().model.outputs[0].subtrim_permille ==
               SubtrimPermille::constant<250>();
}
#endif

bool check_crsf_shutdown() {
    using First = FakeDualRf<0>;
    using Second = FakeDualRf<1>;
    using Third = FakeDualRf<2>;
    First::active = Second::active = Third::active = true;
    fw::power_off_crsf_modules<fw::ActiveCrsfModules<DualRfBoard>>();
    const bool correct = !First::active && Second::active == (CORETX_MULTI_CRSF == 0) &&
                         Third::active;
    Second::active = Third::active = false;
    return correct;
}

bool check_single_rf_application() {
    using namespace coretx;
    using First = FakeDualRf<0>;
    using Second = FakeDualRf<1>;
    using Third = FakeDualRf<2>;
    EepromImage::bytes.fill(0xFF);
    First::starts = First::services = Second::starts = Third::starts = 0;
    First::fault = false;
    First::bound = nullptr;
    DualRfShared::client = {};
    fw::models::Data model{};
    model.radio.transmitter = transmitter;
    model.radio.output = fw::RadioOutput::external;
    model.model.crsf_channel_blocks()[0] = true;
    model.model.outputs[16].subtrim_permille = SubtrimPermille::constant<250>();
    fw::models::Record record{};
    if (!fw::models::encode(model, 0, true, 0, record)) return false;
    std::ranges::copy(record, EepromImage::bytes.begin() + fw::models::base);
    InputSetup inputs{true};
    inputs.crsf2_enabled = inputs.crsf3_enabled = true;
    inputs.crsf2_baud = 2;
    inputs.crsf3_baud = 3;
    const auto input_record = fw::input_storage::encode(inputs, 0);
    std::ranges::copy(input_record, EepromImage::bytes.begin() + fw::input_storage::base_address);
    ControlSetup setup{};
    setup.calibration.fill({0, 2048, 4095});
    setup.mapping[0].reversed = setup.mapping[1].reversed = true;
    const auto cal = fw::calibration_storage::encode(setup, 0);
    std::ranges::copy(cal, EepromImage::bytes.begin() + fw::calibration_storage::base_address);
#if CORETX_MULTI_CRSF
    fw::Application<SingleRfBoard> app{};
    using Board = SingleRfBoard;
#else
    fw::Application<TripleRfBoard> app{};
    using Board = TripleRfBoard;
#endif
    if (app.initialize() != fw::ApplicationState::starting) return false;
    unsigned tick = 0;
    while (tick < 500 && (!app.models().editable() || app.storage_pending())) {
        Board::time = TimestampUs{++tick * 5'000U};
        (void)app.service(Board::time);
    }
    for (unsigned i = 0; i < 10; ++i) {
        Board::time = TimestampUs{++tick * 5'000U};
        (void)app.service(Board::time);
    }
    const auto& restored = app.diagnostics().input_setup();
    const auto channels = std::span{app.diagnostics().evaluation().frame.channels};
    return app.output() == fw::RadioOutput::external && First::starts == 1 &&
           First::services > 0 && Second::starts == 0 && Third::starts == 0 &&
           channels.front() != channels[16] &&
           std::ranges::equal(First::last_channels, channels.last<16>()) &&
           restored.crsf2_enabled && restored.crsf3_enabled &&
           restored.crsf2_baud == 2 && restored.crsf3_baud == 3;
}

#if CORETX_MULTI_CRSF
struct FourRfBoard : TripleRfBoard {
    using FourthExternalRFModule = FakeDualRf<3>;
    using CrsfModules = std::tuple<
        fw::CrsfModule<ExternalRFModule, &coretx::InputSetup::external_module, &coretx::InputSetup::crsf_baud>,
        fw::CrsfModule<SecondExternalRFModule, &coretx::InputSetup::crsf2_enabled, &coretx::InputSetup::crsf2_baud>,
        fw::CrsfModule<ThirdExternalRFModule, &coretx::InputSetup::crsf3_enabled, &coretx::InputSetup::crsf3_baud>,
        fw::CrsfModule<FourthExternalRFModule, &coretx::InputSetup::crsf3_enabled, &coretx::InputSetup::crsf3_baud>>;
};

bool check_four_rf_application() {
    using namespace coretx;
    using First = FakeDualRf<0>;
    using Second = FakeDualRf<1>;
    using Third = FakeDualRf<2>;
    using Fourth = FakeDualRf<3>;
    EepromImage::bytes.fill(0xFF);
    const auto reset = []<typename Module>() {
        Module::starts = Module::services = Module::shared_frames = Module::set4_frames = 0;
        Module::fault = false;
        Module::bound = nullptr;
        Module::discovery_client = {};
        Module::telemetry_client = {};
    };
    reset.template operator()<First>();
    reset.template operator()<Second>();
    reset.template operator()<Third>();
    reset.template operator()<Fourth>();
    DualRfShared::client = {};

    fw::models::Data model{};
    model.radio.transmitter = transmitter;
    model.radio.output = fw::RadioOutput::external;
    model.model.crsf_dashboard = true;
    model.model.multiswitch[0].address = 42;
    fw::models::Record record{};
    if (!fw::models::encode(model, 0, true, 0, record)) return false;
    std::ranges::copy(record, EepromImage::bytes.begin() + fw::models::base);
    InputSetup inputs{true};
    inputs.crsf2_enabled = inputs.crsf3_enabled = true;
    const auto input_record = fw::input_storage::encode(inputs, 0);
    std::ranges::copy(input_record, EepromImage::bytes.begin() + fw::input_storage::base_address);
    ControlSetup setup{};
    setup.calibration.fill({0, 2048, 4095});
    setup.mapping[0].reversed = setup.mapping[1].reversed = true;
    const auto cal = fw::calibration_storage::encode(setup, 0);
    std::ranges::copy(cal, EepromImage::bytes.begin() + fw::calibration_storage::base_address);

    fw::Application<FourRfBoard> app{};
    if (app.initialize() != fw::ApplicationState::starting) return false;
    unsigned tick = 0;
    const auto step = [&](fw::Key key = fw::Key::none) {
        FourRfBoard::Keys::key = key;
        FourRfBoard::time = TimestampUs{++tick * 5'000U};
        (void)app.service(FourRfBoard::time);
    };
    while (tick < 500 && (!app.models().editable() || app.storage_pending())) step();
    for (unsigned i = 0; i < 10; ++i) step();
    if (app.output() != fw::RadioOutput::external || First::starts != 1 ||
        Second::starts != 1 || Third::starts != 1 || Fourth::starts != 1 ||
        !First::set4_frames || !Second::set4_frames || !Third::set4_frames ||
        !Fourth::set4_frames || First::last_set4 != Second::last_set4 ||
        First::last_set4 != Third::last_set4 || First::last_set4 != Fourth::last_set4 ||
        Fourth::last_set4[multiswitch::set4::address_index] != 42) {
        std::fprintf(stderr, "4-link startup/SET4: output=%u starts=%u/%u/%u/%u frames=%u/%u/%u/%u address=%u\n",
                     static_cast<unsigned>(app.output()), First::starts, Second::starts, Third::starts,
                     Fourth::starts, First::set4_frames, Second::set4_frames, Third::set4_frames,
                     Fourth::set4_frames, Fourth::last_set4[multiswitch::set4::address_index]);
        return false;
    }
    const auto* fourth = app.telemetry().find(
        {telemetry::crsf_source(3), telemetry::Quantity::link_quality});
    if (!fourth || !fourth->valid || fourth->value != 22) {
        std::fputs("4-link telemetry failed\n", stderr);
        return false;
    }

    for (unsigned i = 0; i < 10 &&
         app.diagnostics().page() != app.diagnostics().base_dashboard_pages() + 1; ++i)
        step(fw::Key::page);
    for (unsigned i = 0; i < 3; ++i) step();
    if (First::discovery().device_count() != 1 || Second::discovery().device_count() != 1 ||
        Third::discovery().device_count() != 1 || Fourth::discovery().device_count() != 1)
        {
            std::fprintf(stderr, "4-link discovery failed: page=%zu count=%zu/%zu/%zu/%zu\n",
                         static_cast<std::size_t>(app.diagnostics().page()),
                         First::discovery().device_count(), Second::discovery().device_count(),
                         Third::discovery().device_count(), Fourth::discovery().device_count());
            return false;
        }
    for (std::size_t i = 0; i < fw::menu_detail::rf_row; ++i) step(fw::Key::down);
    step(fw::Key::ok);
    step();
    if (First::bound || Second::bound || Third::bound ||
        Fourth::bound != &DualRfShared::client || !Fourth::shared_frames) {
        std::fputs("4-link menu binding failed\n", stderr);
        return false;
    }
    Fourth::fault = true;
    step();
    fourth = app.telemetry().find({telemetry::crsf_source(3), telemetry::Quantity::link_quality});
    return (!fourth || !fourth->valid) &&
           DualRfShared::client.error() == crsf::config::Error::link;
}

bool check_large_crsf_device_lists() {
    namespace c = coretx::crsf;
    constexpr coretx::TimestampUs now{10'000};
    const auto report = [&](auto& client, const std::uint8_t address) {
        std::array<std::uint8_t, 27> frame{
            c::CRSF_ADDRESS_BROADCAST, 25, c::CRSF_FRAMETYPE_DEVICE_INFO,
            c::CRSF_ADDRESS_RADIO_TRANSMITTER, address, 'D', 'e', 'v', 'i', 'c', 'e', 0};
        frame[frame.size() - 3] = 1;
        client.on_frame(frame, now);
    };
    const auto fill = [&](auto& client) {
        for (std::uint8_t address = 1; address <= 64; ++address) report(client, address);
        report(client, 64);
        return client.device_count() == 64 && !client.discovery_full();
    };
    const auto warning_visible = [](const coretx::ui::Framebuffer& display) {
        namespace md = fw::crsf_menu_detail;
        constexpr std::string_view notice{coretx::ui::tr::crsf_discovery_full};
        constexpr auto width = coretx::ui::Framebuffer::width;
        constexpr int left = width - static_cast<int>(notice.size()) * 4;
        coretx::ui::Framebuffer expected{};
        expected.small_text(left, md::header_y + 1, notice);
        for (int y = md::header_y; y < md::header_y + md::row_height; ++y) {
            for (int x = left; x < width; ++x) {
                if (display.pixel_at(x, y) != expected.pixel_at(x, y)) return false;
            }
        }
        return true;
    };

    fw::CrsfClient shared{};
    fw::CrsfMenu single{};
    single.open(shared, now);
    if (!fill(shared)) return false;
    report(shared, 65);
    coretx::ui::Framebuffer display{};
    single.render(shared, display, now);
    if (shared.device_count() != 64 || !warning_visible(display)) return false;
    for (std::size_t i = 1; i < 64; ++i) single.handle(fw::Key::down, shared, now);
    single.handle(fw::Key::ok, shared, now);
    if (!shared.selected_device() || shared.selected_device()->address != 64) return false;

    fw::MultiCrsfMenu<3> multi{};
    std::array<fw::CrsfDiscoveryClient, 3> discovery{};
    decltype(multi)::Discoveries links{&discovery[0], &discovery[1], &discovery[2]};
    multi.open(shared, links, now);
    for (auto& client : discovery) {
        if (!fill(client)) return false;
        report(client, 65);
        if (client.device_count() != 64) return false;
    }
    multi.handle(fw::Key::none, shared, links, now);
    multi.render(shared, links, display, now);
    if (multi.device_count() != 192 || !warning_visible(display)) return false;
    for (std::size_t link = 0; link < links.size(); ++link) {
        const auto last = (link + 1) * 64 - 1;
        const auto start = link == 0 ? 0 : link * 64 - 1;
        for (auto row = start; row < last; ++row) {
            multi.handle(fw::Key::down, shared, links, now);
        }
        multi.handle(fw::Key::ok, shared, links, now);
        if (multi.selected_link() != link) return false;
        report(shared, 64);
        multi.handle(fw::Key::none, shared, links, now);
        if (!shared.selected_device() || shared.selected_device()->address != 64) return false;
        multi.handle(fw::Key::cancel, shared, links, now);
    }
    return true;
}

bool check_dual_rf_application(const bool first_enabled) {
    using namespace coretx;
    using First = FakeDualRf<0>;
    using Second = FakeDualRf<1>;
    EepromImage::bytes.fill(0xFF);
    First::starts = First::services = First::shared_frames = 0;
    Second::starts = Second::services = Second::shared_frames = 0;
    First::fault = Second::fault = false;
    First::bound = Second::bound = nullptr;
    First::discovery_client = {};
    Second::discovery_client = {};
    DualRfShared::client = {};

    fw::models::Data model{};
    model.radio.transmitter = transmitter;
    model.radio.output = first_enabled ? fw::RadioOutput::external : fw::RadioOutput::off;
    model.model.crsf_dashboard = true;
    fw::models::Record record{};
    if (!fw::models::encode(model, 0, true, 0, record)) return false;
    std::ranges::copy(record, EepromImage::bytes.begin() + fw::models::base);
    InputSetup inputs{true};
    inputs.external_module = first_enabled;
    inputs.crsf2_enabled = true;
    const auto input_record = fw::input_storage::encode(inputs, 0);
    std::ranges::copy(input_record, EepromImage::bytes.begin() + fw::input_storage::base_address);
    ControlSetup setup{};
    setup.calibration.fill({0, 2048, 4095});
    setup.mapping[0].reversed = setup.mapping[1].reversed = true;
    const auto cal = fw::calibration_storage::encode(setup, 0);
    std::ranges::copy(cal, EepromImage::bytes.begin() + fw::calibration_storage::base_address);

    fw::Application<DualRfBoard> app{};
    if (app.initialize() != fw::ApplicationState::starting) return false;
    unsigned tick = 0;
    const auto step = [&](fw::Key key = fw::Key::none) {
        DualRfBoard::Keys::key = key;
        DualRfBoard::time = TimestampUs{++tick * 5'000U};
        (void)app.service(DualRfBoard::time);
    };
    while (tick < 500 && (!app.models().editable() || app.storage_pending())) step();
    for (unsigned i = 0; i < 10; ++i) step();
    if (!first_enabled) {
        step(fw::Key::ok_long);
        step(fw::Key::down);
        step(fw::Key::ok);
        for (std::size_t i = 0; i < fw::menu_detail::rf_row; ++i) step(fw::Key::down);
        step(fw::Key::ok);
        step(fw::Key::ok);
        step(fw::Key::down);
        step(fw::Key::ok);
        step(fw::Key::cancel_long);
    }
    if (app.output() != fw::RadioOutput::external || Second::starts != 1 ||
        First::starts != static_cast<unsigned>(first_enabled) || Second::services == 0 ||
        (!first_enabled && First::services != 0)) return false;
    namespace tm = coretx::telemetry;
    const tm::Key second_lq{tm::Source::crsf2, tm::Quantity::link_quality};
    const tm::Key first_lq{tm::Source::crsf, tm::Quantity::link_quality};
    const auto* second = app.telemetry().find(second_lq);
    const auto* first = app.telemetry().find(first_lq);
    if (!second || !second->valid || second->value != 51 ||
        (first_enabled && (!first || !first->valid || first->value != 97)) ||
        (!first_enabled && first && first->valid)) return false;

    if (first_enabled) {
        step(fw::Key::ok_long);
        step(fw::Key::down);
        step(fw::Key::ok);
        using Menu = std::remove_cvref_t<decltype(app.menu())>;
        for (std::size_t row = 0; row < Menu::top_rssi_row; ++row) step(fw::Key::down);
        step(fw::Key::ok);
        step(fw::Key::up);
        step(fw::Key::up);
        step(fw::Key::ok);
        for (unsigned i = 0; i < 100 && app.storage_pending(); ++i) step();
        if (app.models().data().model.top_rssi_source() != 2 || app.storage_pending() ||
            app.output() != fw::RadioOutput::external ||
            !app.models().export_active(record)) return false;
        fw::models::Info info{};
        if (fw::models::decode(record, 0, transmitter, model, info) != 1 ||
            model.model.top_rssi_source() != 2) return false;
        step(fw::Key::cancel_long);
        First::publish_link(DualRfBoard::time);
        Second::publish_link(DualRfBoard::time);
    }

    for (unsigned i = 0; i < 10 &&
         app.diagnostics().page() != app.diagnostics().base_dashboard_pages(); ++i)
        step(fw::Key::page);
    for (unsigned i = 0; i < 3; ++i) step();
    if (Second::discovery().device_count() != 1 ||
        First::discovery().device_count() != static_cast<unsigned>(first_enabled)) return false;
    if (first_enabled) step(fw::Key::down);
    const auto first_frames_before_selection = First::shared_frames;
    const auto second_frames_before_selection = Second::shared_frames;
    step(fw::Key::ok);
    step();
    if (First::bound || Second::bound != &DualRfShared::client ||
        First::shared_frames != first_frames_before_selection ||
        Second::shared_frames <= second_frames_before_selection) return false;
    if (first_enabled) {
        const auto second_calls = Second::services;
        First::fault = true;
        step();
        first = app.telemetry().find(first_lq);
        second = app.telemetry().find(second_lq);
        if (Second::services <= second_calls || Second::error() != fw::CrsfError::none ||
            DualRfShared::client.error() == crsf::config::Error::link ||
            (first && first->valid) || !second || !second->valid) return false;
        First::fault = false;
        step(fw::Key::cancel);
        step(fw::Key::ok_long);
        step();
        step(fw::Key::up);
        const auto second_frames = Second::shared_frames;
        step(fw::Key::ok);
        step();
        if (First::bound != &DualRfShared::client || Second::bound ||
            First::shared_frames == 0 || Second::shared_frames != second_frames) return false;
        const auto first_calls = First::services;
        Second::fault = true;
        step();
        first = app.telemetry().find(first_lq);
        second = app.telemetry().find(second_lq);
        if (First::services <= first_calls || First::error() != fw::CrsfError::none ||
            DualRfShared::client.error() == crsf::config::Error::link ||
            !first || !first->valid || (second && second->valid)) return false;
        Second::fault = false;
        First::publish_link(DualRfBoard::time);
        Second::publish_link(DualRfBoard::time);
        for (unsigned i = 0; i < 50; ++i) step();
        if (DualRfBoard::TopDisplay::rssi != 95) return false;
        Second::fault = true;
        First::publish_link(DualRfBoard::time);
        for (unsigned i = 0; i < 50; ++i) step();
        if (DualRfBoard::TopDisplay::rssi) return false;
    }
    return true;
}

bool check_triple_rf_application(const bool third_only) {
    using namespace coretx;
    using First = FakeDualRf<0>;
    using Second = FakeDualRf<1>;
    using Third = FakeDualRf<2>;
    EepromImage::bytes.fill(0xFF);
    const auto reset = []<typename Module>() {
        Module::starts = Module::services = Module::shared_frames = 0;
        Module::fault = false;
        Module::bound = nullptr;
        Module::baud = 0;
        Module::discovery_client = {};
        Module::telemetry_client = {};
    };
    reset.template operator()<First>();
    reset.template operator()<Second>();
    reset.template operator()<Third>();
    DualRfShared::client = {};

    fw::models::Data model{};
    model.radio.transmitter = transmitter;
    model.radio.output = fw::RadioOutput::external;
    model.model.crsf_dashboard = true;
    model.model.crsf_channel_blocks()[1] = true;
    model.model.crsf_channel_blocks()[2] = third_only;
    model.model.outputs[16].subtrim_permille = SubtrimPermille::constant<250>();
    model.model.outputs[20].subtrim_permille = SubtrimPermille::constant<250>();
    fw::models::Record record{};
    if (!fw::models::encode(model, 0, true, 0, record)) return false;
    std::ranges::copy(record, EepromImage::bytes.begin() + fw::models::base);
    InputSetup inputs{true};
    inputs.external_module = !third_only;
    inputs.crsf2_enabled = !third_only;
    inputs.crsf2_baud = 3;
    inputs.crsf3_enabled = true;
    inputs.crsf3_baud = 2;
    const auto input_record = fw::input_storage::encode(inputs, 0);
    std::ranges::copy(input_record, EepromImage::bytes.begin() + fw::input_storage::base_address);
    ControlSetup setup{};
    setup.calibration.fill({0, 2048, 4095});
    setup.mapping[0].reversed = setup.mapping[1].reversed = true;
    const auto cal = fw::calibration_storage::encode(setup, 0);
    std::ranges::copy(cal, EepromImage::bytes.begin() + fw::calibration_storage::base_address);

    fw::Application<TripleRfBoard> app{};
    if (app.initialize() != fw::ApplicationState::starting) return false;
    unsigned tick = 0;
    const auto step = [&](fw::Key key = fw::Key::none) {
        TripleRfBoard::Keys::key = key;
        TripleRfBoard::time = TimestampUs{++tick * 5'000U};
        (void)app.service(TripleRfBoard::time);
    };
    while (tick < 500 && (!app.models().editable() || app.storage_pending())) step();
    for (unsigned i = 0; i < 10; ++i) step();
    namespace tm = coretx::telemetry;
    const tm::Key first_lq{tm::Source::crsf, tm::Quantity::link_quality};
    const tm::Key second_lq{tm::Source::crsf2, tm::Quantity::link_quality};
    const tm::Key third_lq{tm::Source::crsf3, tm::Quantity::link_quality};
    const auto* third = app.telemetry().find(third_lq);
    const auto channels = std::span{app.diagnostics().evaluation().frame.channels};
    if (app.output() != fw::RadioOutput::external || Third::starts != 1 ||
        First::starts != static_cast<unsigned>(!third_only) ||
        Second::starts != static_cast<unsigned>(!third_only) ||
        Third::baud != 2 || (!third_only && Second::baud != 3) ||
        !third || !third->valid || third->value != 33 || channels.front() == channels[16] ||
        !std::ranges::equal(Third::last_channels, channels.subspan(third_only ? 16 : 0, 16))) return false;
    for (unsigned i = 0; i < 30; ++i) step();
    const auto heading_is = [&](const std::string_view suffix) {
        coretx::ui::Framebuffer expected{};
        expected.compact();
        expected.text(0, fw::OverviewLayout::model_overflow_y, coretx::ui::tr::output_channels);
        expected.text(static_cast<int>(std::string_view{coretx::ui::tr::output_channels}.size() + 1) *
                          fw::OverviewLayout::character_width,
                      fw::OverviewLayout::model_overflow_y, suffix);
        const auto& actual = TripleRfBoard::Display::presented;
        for (int y = fw::OverviewLayout::model_overflow_y;
             y < fw::OverviewLayout::model_overflow_y + fw::OverviewLayout::character_height; ++y)
            for (int x = 0; x < 64; ++x)
                if (actual.pixel_at(x, y) != expected.pixel_at(x, y)) return false;
        return true;
    };
    if (!heading_is(third_only ? "ARM" : "---")) return false;
    if (!third_only) {
        const auto* first = app.telemetry().find(first_lq);
        const auto* second = app.telemetry().find(second_lq);
        if (!first || !second || first->value != 97 || second->value != 51 ||
            !std::ranges::equal(First::last_channels, channels.first<16>()) ||
            !std::ranges::equal(Second::last_channels, channels.last<16>())) return false;

        step(fw::Key::ok_long);
        step(fw::Key::down);
        step(fw::Key::ok);
        for (std::size_t row = 0; row < std::remove_cvref_t<decltype(app.menu())>::rx_voltage_row; ++row) {
            step(fw::Key::down);
        }
        step(fw::Key::ok);
        step(fw::Key::down);
        step(fw::Key::down);
        step(fw::Key::ok);
        step(fw::Key::up);
        step(fw::Key::up);
        step(fw::Key::ok);
        for (unsigned i = 0; i < 100 && app.storage_pending(); ++i) step();
        step(fw::Key::down);
        step(fw::Key::ok);
        step(fw::Key::up);
        step(fw::Key::ok);

        std::array<std::uint8_t, 9> cells{0xEA, 7, crsf::CRSF_FRAMETYPE_CELLS,
                                           1, 0x0F, 0xA0, 0x10, 0x04};
        const auto receive_cells = [&]<typename Module>() {
            cells.back() = crsf::crc8(std::span{cells}.subspan(2, 6));
            for (const auto byte : cells) Module::telemetry().push(byte, TripleRfBoard::time);
        };
        receive_cells.template operator()<Second>();
        receive_cells.template operator()<Third>();
        cells[3] = 0;
        receive_cells.template operator()<Second>();
        step();
        const auto* voltage = app.telemetry().find({tm::Source::crsf2, tm::Quantity::cell_voltage_sum, 1});
        if (app.output() != fw::RadioOutput::external || First::starts != 1 ||
            Second::starts != 1 || Third::starts != 1 ||
            app.models().data().model.rx_voltage(1) != RxVoltageSelection{RxVoltageSource::cells_sum, 1} ||
            !voltage || !voltage->valid || voltage->value != 8100 || Third::telemetry().cells().valid) {
            return false;
        }
        step(fw::Key::cancel_long);
    }

    for (unsigned i = 0; i < 10 &&
         app.diagnostics().page() != app.diagnostics().base_dashboard_pages(); ++i)
        step(fw::Key::page);
    for (unsigned i = 0; i < 3; ++i) step();
    if (Third::discovery().device_count() != 1) return false;
    if (!third_only) {
        step(fw::Key::down);
        step(fw::Key::down);
    }
    step(fw::Key::ok);
    step();
    if (First::bound || Second::bound || Third::bound != &DualRfShared::client ||
        Third::shared_frames == 0) return false;
    if (!third_only) {
        const auto third_calls = Third::services;
        Second::fault = true;
        step();
        const auto* second = app.telemetry().find(second_lq);
        third = app.telemetry().find(third_lq);
        if (Third::services <= third_calls || !third || !third->valid ||
            (second && second->valid) || DualRfShared::client.error() == crsf::config::Error::link)
            return false;
    }
    const auto first_calls = First::services;
    Third::fault = true;
    step();
    third = app.telemetry().find(third_lq);
    return (!third || !third->valid) && DualRfShared::client.error() == crsf::config::Error::link &&
           (third_only || First::services > first_calls);
}

template <typename Board>
bool check_radio_crsf_settings_application(const bool third) {
    using namespace coretx;
    EepromImage::bytes.fill(0xFF);
    fw::models::Data model{};
    model.radio.transmitter = transmitter;
    fw::models::Record record{};
    if (!fw::models::encode(model, 0, true, 0, record)) return false;
    std::ranges::copy(record, EepromImage::bytes.begin() + fw::models::base);
    ControlSetup calibration{};
    calibration.calibration.fill({0, 2048, 4095});
    calibration.mapping[0].reversed = calibration.mapping[1].reversed = true;
    const auto cal = fw::calibration_storage::encode(calibration, 0);
    std::ranges::copy(cal, EepromImage::bytes.begin() + fw::calibration_storage::base_address);
    fw::Application<Board> app{};
    if (app.initialize() != fw::ApplicationState::starting) return false;
    unsigned tick = 0;
    const auto step = [&](fw::Key key = fw::Key::none) {
        Board::Keys::key = key;
        Board::time = TimestampUs{++tick * 5'000U};
        (void)app.service(Board::time);
    };
    while (tick < 500 && (!app.models().editable() || app.storage_pending())) step();
    if (!app.models().editable()) return false;
    step(fw::Key::ok_long);
    step(fw::Key::down);
    step(fw::Key::down);
    step(fw::Key::ok);
    for (std::size_t row = 0; row < fw::menu_detail::first_auxiliary_crsf_row; ++row)
        step(fw::Key::down);
    const unsigned rows = third ? 4U : 2U;
    for (unsigned row = 0; row < rows; ++row) {
        step(fw::Key::ok);
        const auto increments = row == 1 ? 3U : row == 3 ? 5U : 1U;
        for (unsigned i{}; i < increments; ++i) step(fw::Key::up);
        step(fw::Key::ok);
        for (unsigned i = 0; i < 80 && app.storage_pending(); ++i) step();
        if (app.storage_pending()) return false;
        if (row + 1 != rows) step(fw::Key::down);
    }
    const auto& setup = app.diagnostics().input_setup();
    if (!setup.crsf2_enabled || setup.crsf3_enabled != third || setup.crsf2_baud != 4 ||
        setup.crsf3_baud != (third ? 6 : 1)) return false;
    fw::InputStorage<EepromImage> restored;
    for (unsigned i = 0; i < 32; ++i) {
        restored.service(TimestampUs{i * 1000U},
                         {fw::StorageProbeState::found, fw::I2cError::none, 1});
    }
    return restored.loaded() && restored.setup().crsf2_enabled &&
           restored.setup().crsf3_enabled == third && restored.setup().crsf2_baud == 4 &&
           restored.setup().crsf3_baud == (third ? 6 : 1);
}
#endif
#endif

bool check_rf_off_dashboard() {
    EepromImage::bytes.fill(0xFF);
    auto model = fw::models::Data{};
    model.radio.transmitter = transmitter;
    model.model.multiswitch[0].address = 42;
    model.model.logical_switches[8].function = coretx::LogicalFunction::greater;
    model.model.logical_switches[8].threshold = coretx::resolution;
    model.model.logical_switches[15].function = coretx::LogicalFunction::greater_equal;
    model.model.logical_switches[15].threshold = -coretx::resolution;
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
    using Layout = fw::OverviewLayout;
    coretx::ui::Framebuffer expected{};
    expected.compact();
    expected.text(0, Layout::logical_switches_y, "01.");
    expected.text(8 * Layout::channel_spacing, Layout::logical_switches_y, "09-");
    expected.text(15 * Layout::channel_spacing, Layout::logical_switches_y, "16+");
    for (const int slot : {0, 8, 15}) {
        const int left = slot * Layout::channel_spacing;
        for (int x = left; x < left + Layout::channel_spacing; ++x) {
            for (int y = Layout::logical_switches_y; y < coretx::ui::Framebuffer::height; ++y) {
                if (RfOffBoard::Display::presented.pixel_at(x, y) != expected.pixel_at(x, y)) {
                    return false;
                }
            }
        }
    }
    step(fw::Key::down);
    if (diagnostics.page() != fw::Diagnostics::overview_page) {
        return false;
    }
    step(fw::Key::menu);
    if (app.menu().screen() != fw::MenuScreen::root) {
        return false;
    }
    step(fw::Key::ok);
    if (app.menu().screen() != fw::MenuScreen::models) {
        return false;
    }
    step(fw::Key::down);
    step(fw::Key::menu);
    if (app.menu().screen() != fw::MenuScreen::model_actions) {
        return false;
    }
    step(fw::Key::cancel_long);
    if (app.menu().visible()) {
        return false;
    }
    for (const auto key : {fw::Key::menu, fw::Key::down, fw::Key::ok}) {
        step(key);
    }
    for (std::size_t i = 0; i < fw::menu_detail::outputs_row; ++i) step(fw::Key::down);
    step(fw::Key::ok);
    step(fw::Key::ok_long);
    if (app.menu().screen() != fw::MenuScreen::rename_output) return false;
    step(fw::Key::up);
    step(fw::Key::ok_long);
    for (unsigned i = 0; i < 100 && app.storage_pending(); ++i) step();
    if (app.storage_pending() || app.menu().screen() != fw::MenuScreen::editor ||
        coretx::output_name_text(app.models().data().model.output_names.front()) != "A") return false;
    step(fw::Key::cancel);
    for (std::size_t i = fw::menu_detail::outputs_row;
         i < std::remove_cvref_t<decltype(app.menu())>::output_dashboard_row; ++i) {
        step(fw::Key::down);
    }
    step(fw::Key::ok);
    for (unsigned i = 0; i < 100 && app.storage_pending(); ++i) step();
    if (app.storage_pending() || !app.models().data().model.output_dashboard_enabled())
        return false;
    step(fw::Key::cancel_long);
    step(fw::Key::page);
    if (diagnostics.page() != fw::Diagnostics::system_page) {
        return false;
    }
    step(fw::Key::menu);
    if (app.menu().visible()) {
        return false;
    }
    step(fw::Key::page);
    if (!diagnostics.on_outputs_page()) {
        return false;
    }
    step(fw::Key::down);
    step(fw::Key::page);
    if (diagnostics.page() != diagnostics.base_dashboard_pages()) {
        return false;
    }
    step(fw::Key::ok);
    return app.output() == fw::RadioOutput::off &&
           diagnostics.evaluation().frame.channels[channel] > 0;
}

bool check_default_stick_channels() {
    coretx::Controls controls{};
    controls.analogs[0] = 400; // RH
    controls.analogs[1] = 300; // RV
    controls.analogs[2] = 200; // LV
    controls.analogs[3] = 100; // LH
    const auto evaluation = coretx::evaluate(fw::models::four_channel_model(), controls);
    constexpr std::array<std::int16_t, 4> expected{100, 200, 300, 400};
    return evaluation && std::ranges::equal(std::span{evaluation.frame.channels}.first<4>(), expected);
}

bool check_full_model() {
    namespace models = fw::models;
    namespace tm = coretx::telemetry;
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
    data.model.set_rx_voltage(0, {coretx::RxVoltageSource::battery, 255});
    data.model.set_rx_voltage(1, {coretx::RxVoltageSource::cells_sum, 127});
    data.model.set_rx_voltage(2, {coretx::RxVoltageSource::cells_minimum, 4});
    data.model.crsf_channel_blocks()[1] = true;
    data.model.telemetry_dashboard = {
        true, {tm::crsf_field_id(tm::crsf_group_id(2, coretx::crsf::CRSF_FRAMETYPE_TEMP, 0xEC), 19),
               tm::sensor_id({tm::Source::afhds2a, tm::Quantity::receiver_voltage, 1}),
               tm::sensor_id({tm::crsf_source(0), tm::Quantity::consumption}),
               (257U << 12) + (static_cast<unsigned>(tm::Quantity::battery_remaining) << 8) + 256}};
    for (std::size_t i = 4; i < data.model.telemetry_dashboard.pins.size(); ++i) {
        data.model.telemetry_dashboard.pins[i] = tm::sensor_id(
            {tm::Source::crsf, tm::Quantity::temperature, static_cast<std::uint8_t>(i)});
    }
    data.model.inputs[7].curve = 4;
    constexpr auto sr = coretx::physical_switch_count - 1;
    constexpr auto f4 = coretx::auxiliary_analog_indices.back();
    data.model.inputs[0].source = {coretx::SourceKind::switch_position, sr, false};
    data.model.inputs[1].source = {coretx::SourceKind::analog, f4, false};
    data.model.mixes[2].condition = {true, coretx::physical_switch_count, coretx::SwitchPosition::middle};
    auto& button = data.model.multiswitch.back().controls.back();
    if (!button.set_address(255) ||
        !button.set_condition({true, sr, coretx::SwitchPosition::down, true})) {
        return false;
    }
    models::Record record{};
    models::Data decoded{models::empty_model};
    models::Info info{};
    const auto expansion_sources = [](const coretx::Model& model) {
        const auto& condition = model.mixes[2].condition;
        return model.inputs[0].source.kind == coretx::SourceKind::switch_position &&
               model.inputs[0].source.index == sr &&
               model.inputs[1].source.kind == coretx::SourceKind::analog &&
               model.inputs[1].source.index == f4 &&
               condition.enabled() && condition.index() == coretx::physical_switch_count &&
               condition.position() == coretx::SwitchPosition::middle;
    };
    if (models::count != 8 || !models::encode(data, 7, true, 42, record) ||
        models::decode(record, 7, transmitter, decoded, info) != 1 ||
        decoded.model.inputs.size() != 64 || decoded.model.mixes.size() != 64 ||
        !expansion_sources(decoded.model) ||
        decoded.model.inputs[7].curve != 4 ||
        decoded.model.mixes[63].source.index != 63 ||
        decoded.model.mixes[63].condition.index() != last_mix.condition.index() ||
        decoded.model.dashboard_channels[15] != 32 ||
        decoded.model.logical_switches[62].threshold != coretx::resolution ||
        decoded.model.logical_switches[63].threshold != -coretx::resolution ||
        decoded.model.rx_voltage(0) != data.model.rx_voltage(0) ||
        decoded.model.rx_voltage(1) != data.model.rx_voltage(1) ||
        decoded.model.rx_voltage(2) != data.model.rx_voltage(2) ||
        !std::ranges::equal(decoded.model.crsf_channel_blocks(), std::array{false, true, false}) ||
        decoded.model.telemetry_dashboard != data.model.telemetry_dashboard ||
        decoded.model.multiswitch.back().controls.back().bytes != button.bytes) {
        std::fputs("X9E native model mismatch\n", stderr);
        return false;
    }
    namespace storage = coretx::storage;
    coretx::ControlSetup setup{};
    setup.calibration.fill({0, 2048, 4095});
    storage::Record snapshot{};
    storage::State restored{};
    if (!storage::encode(data.model, setup, 42, snapshot) ||
        !storage::decode(snapshot, restored) ||
        !expansion_sources(restored.model) ||
        restored.model.multiswitch.back().controls.back() != button ||
        !std::ranges::equal(restored.model.crsf_channel_blocks(), std::array{false, true, false})) {
        std::fputs("X9E portable model mismatch\n", stderr);
        return false;
    }
    const auto length = static_cast<std::size_t>(snapshot[6] | (std::uint16_t{snapshot[7]} << 8));
    snapshot[storage::header_size + length - 2] |= 0x80;
    storage::detail::Writer checksum{std::span{snapshot}.subspan(storage::detail::checksum_offset, 4)};
    checksum.word(storage::detail::record_crc(snapshot));
    if (storage::decode(snapshot, restored).status.code != storage::Error::field) {
        std::fputs("X9E portable corruption not rejected\n", stderr);
        return false;
    }
    coretx::LogicalState state{};
    const auto evaluation = coretx::evaluate(decoded.model, coretx::Controls{}, state);
    return evaluation && evaluation.frame.inputs[63] == coretx::resolution &&
           (evaluation.frame.logical.active & coretx::logical_bit(63)) != 0 &&
           evaluation.frame.channels[31] == -coretx::resolution;
}

bool check_switch_labels() {
    namespace models = fw::models;
    namespace storage = coretx::storage;
    models::Data data{models::empty_model};
    data.radio.transmitter = transmitter;
    auto& labels = data.model.switch_label_settings();
    constexpr auto sr = coretx::physical_switch_count - 1;
    using enum coretx::SwitchPosition;
    struct {
        std::uint32_t switch_mask() const { return (1U << sr) | 3U; }
        std::uint32_t analog_mask() const { return 0; }
        std::uint32_t six_mask() const { return 0; }
        bool three_position(std::size_t) const { return true; }
    } diagnostics;
    labels.text[0] = {'M', 'a', 'n', 'u', 'a', 'l'};
    labels.text[sr] = {'L', 'i', 'g', 'h', 't', 's'};
    if (fw::switch_label_pages(data.model, diagnostics) != 0) return false;
    labels.enabled = true;
    if (fw::switch_label_pages(data.model, diagnostics) != 0) return false;
    auto& page = data.model.multiswitch.front();
    page.address = 0;
    page.labels[0] = {'R', 'u', 'n'};
    page.labels[1] = {'S', 't', 'o', 'p'};
    if (!page.controls[0].set_condition({true, 0, up}) ||
        !page.controls[1].set_condition({true, 0, down, true}) ||
        !page.controls[2].set_condition({true, 0, down}) ||
        !data.model.multiswitch[1].controls[0].set_condition({true, sr, up})) return false;
    coretx::MixLine mixer{};
    mixer.source = {coretx::SourceKind::switch_position, sr};
    mixer.condition = {true, sr, up};
    if (!data.model.mixes.try_push_back(mixer)) return false;
    const fw::SwitchLabelUsage usage{data.model, diagnostics};
    std::array<std::string_view, 6> names{};
    std::size_t shared{};
    usage.visit([&](std::size_t row, std::size_t input, auto position, bool locked) {
        if (row < names.size()) names[row] = usage.display_text(data.model, input, position, locked);
        if (input == 0 && position == up) {
            usage.assignments(data.model, input, position, [&](auto, auto, auto) { ++shared; });
        }
    });
    const auto sr_up = coretx::SwitchLabels::key(sr, up);
    fw::SwitchLabelUsage::Suffix suffix{};
    if (usage.size() != names.size() || names != std::array<std::string_view, 6>{
            "Run", "Stop", "MS", "Lights", "Lights", "Lights"} ||
        shared != 2 || usage.editable(coretx::SwitchLabels::key(0, down)) ||
        usage.editable(coretx::SwitchLabels::key(1, up)) || !usage.editable(sr_up) ||
        usage.suffix(data.model, 0, up, suffix) != "/M11+" ||
        usage.suffix(data.model, sr, up, suffix) != "/CH1" ||
        fw::switch_label_pages(data.model, diagnostics) != 1) {
        return false;
    }
    auto arming_model = data.model;
    arming_model.elrs_arming.switch_mode = true;
    arming_model.elrs_arming.condition = {true, 1, up};
    const fw::SwitchLabelUsage arming_usage{arming_model, diagnostics};
    if (!arming_usage.editable(coretx::SwitchLabels::key(1, up)) ||
        arming_usage.suffix(arming_model, 1, up, suffix) != "/ARM") return false;
    models::Record native{};
    models::Data decoded{models::empty_model};
    models::Info info{};
    data.model.crsf_channel_blocks()[1] = true;
    coretx::ControlSetup setup{};
    setup.calibration.fill({0, 2048, 4095});
    storage::Record portable{};
    storage::State restored{};
    if (!models::encode_native<false, false, models::pre_elrs_arming_format>(
            data, 0, true, 1, native)) return false;
    if (models::decode(native, 0, transmitter, decoded, info) != 3 ||
        models::decode<true>(native, 0, transmitter, decoded, info) != 1 ||
        decoded.model.switch_label_settings().text != labels.text ||
        decoded.model.switch_label_settings().position_text != labels.position_text) return false;
    labels.position_text[sr_up] = {'U', 'p'};
    return models::encode(data, 0, true, 1, native) &&
           models::decode(native, 0, transmitter, decoded, info) == 1 &&
           decoded.model.crsf_channel_blocks()[1] &&
           decoded.model.switch_labels_enabled() && decoded.model.switch_label_settings().text == labels.text &&
           decoded.model.switch_label_settings().position_text == labels.position_text &&
           storage::encode(data.model, setup, 1, portable) && storage::decode(portable, restored) &&
           restored.model.switch_labels_enabled() && restored.model.switch_label_settings().text == labels.text &&
           restored.model.switch_label_settings().position_text == labels.position_text;
}

bool check_output_names_and_paths() {
    using namespace coretx;
    namespace models = fw::models;
    namespace dashboard = fw::output_dashboard_detail;
    constexpr auto transmitter = afhds2a::TxId{0x12345678};
    models::Data data{models::empty_model};
    data.radio.transmitter = transmitter;
    data.model.set_rx_voltage(0, {RxVoltageSource::battery, 255});
    auto& model = data.model;
    if (!model.inputs.try_push_back({.destination = 2, .source = {SourceKind::analog, 2}}) ||
        !model.mixes.try_push_back({.destination = 31, .source = {SourceKind::input, 2}}) ||
        !model.mixes.try_push_back({.destination = 31, .source = {SourceKind::maximum},
                                  .condition = {true, 0, SwitchPosition::up}})) return false;
    const auto expected = CORETX_ALTERNATE_LABELS ? "LV>I3>M1;[L8^]MAX>M2" : "LV>I3>M1;[SA^]MAX>M2";
    if (dashboard::paths(model, 31, 0, all_analogs, 1).text.view() != expected ||
        !dashboard::paths(model, 0, 0, all_analogs, 1).text.view().empty()) return false;
    for (int i = 0; i < 4; ++i) {
        if (!model.mixes.try_push_back({.destination = 31, .source = {SourceKind::maximum}}))
            return false;
    }
    const auto first = dashboard::paths(model, 31, 0, all_analogs, 1);
    const auto last = dashboard::paths(model, 31, 5, all_analogs, 1);
    if (!first.remaining || !first.text.view().contains(";+") ||
        last.remaining || last.text.view() != "<MAX>M6") return false;

    models::Record old{}, current{};
    if (!models::encode_native<false, false, 25>(data, 0, true, 1, old)) return false;
    model.output_names.fill({'M', 'o', 't', 'o', 'r', '1'});
    model.output_names.back() = {'W', 'i', 'n', 'c', 'h'};
    model.set_output_dashboard_enabled(true);
    models::Data decoded{models::empty_model};
    models::Info info{};
    if (!models::encode(data, 0, true, 2, current) ||
        models::decode(current, 0, transmitter, decoded, info) != 1 ||
        decoded.model.output_names != model.output_names ||
        !decoded.model.output_dashboard_enabled() ||
        decoded.model.rx_voltage(0) != RxVoltageSelection{RxVoltageSource::battery, 255} ||
        models::decode(old, 0, transmitter, decoded, info) != 3) return false;
    return models::decode<true>(old, 0, transmitter, decoded, info) == 1 &&
           !has_output_names(decoded.model) && !decoded.model.output_dashboard_enabled();
}

bool check_legacy_conversion(const std::uint8_t version) {
    namespace models = fw::models;
    namespace packed = coretx::storage::detail;
    namespace tm = coretx::telemetry;
    const auto legacy = [version] {
        models::Data data{models::empty_model};
        models::four_channel_model(data.model);
        data.model.outputs[15].reversed = true;
        data.model.dashboard_channels[0] = 16;
        if (version >= 18) {
            data.model.dashboard_channels[15] = 32;
            data.model.outputs[31].reversed = true;
        }
        data.model.set_rx_voltage(0, {coretx::RxVoltageSource::battery, 34});
        if (version >= 19) {
            data.model.set_rx_voltage(1, {coretx::RxVoltageSource::cells_sum, 7});
            data.model.set_rx_voltage(2, {coretx::RxVoltageSource::cells_minimum, 8});
        }
        if (version >= 20) {
            data.model.telemetry_dashboard =
                {true, {tm::sensor_id({tm::Source::crsf, tm::Quantity::current})}};
        }
        if (version >= 21) {
            data.model.inputs[0].curve = 4;
        }
        if (version >= 22) {
            data.model.crsf_channel_blocks()[1] = true;
        }
        if (version >= 23) {
            data.model.mixes[2].condition = {true, coretx::physical_switch_count - 1,
                                            coretx::SwitchPosition::up};
        }
        data.model.mixes[0].source = {coretx::SourceKind::switch_position,
                                     coretx::multiswitch_switch_base, false};
        data.model.mixes[0].condition = {
            true, coretx::multiswitch_switch_base, coretx::SwitchPosition::down};
        data.model.inputs[1].source = {
            coretx::SourceKind::switch_position, coretx::physical_switch_count, false};
        data.model.logical_switches[0] = {.function = coretx::LogicalFunction::greater,
            .a = coretx::analog_count + coretx::physical_switch_count};
        (void)data.model.multiswitch[0].controls[0].set_condition(
            {true, coretx::switch_count, coretx::SwitchPosition::down});
        return data;
    }();
    models::Record record{};
    record.fill(0xFF);
    packed::Writer out{record};
    out.word(models::magic);
    const std::uint8_t header[]{version, 7, 1, 1};
    for (const auto byte : header) {
        out.field(byte);
    }
    out.word(42);
    out.word(transmitter.value);
    out.word(0);
    out.field(std::uint8_t{0});
    out.field(std::uint8_t{0});
    for (const auto ch : std::span{legacy.name}.first(legacy.name.size() - 1)) {
        out.field(static_cast<std::uint8_t>(ch));
    }
    out.field(legacy.model.rx_voltage_instance);
    if (!packed::transfer_model_counts(out, legacy.model) ||
        !packed::transfer_model_lines(out, legacy.model, true, true, version, version >= 21) ||
        !packed::transfer_model_extension(out, legacy.model, version) ||
        !packed::transfer_multiswitch(out, legacy.model, true, true) ||
        !packed::transfer_dashboard_options(out, legacy.model, true, true, version >= 20) ||
        !(version >= 20 ? packed::transfer_native_multiswitch_controls(out, legacy.model, version)
                        : packed::transfer_multiswitch_controls(out, legacy.model, version)) ||
        !models::transfer_curves(out, legacy.model, true) ||
        !packed::transfer_tank(out, legacy.model, true, true, version >= 18)) {
        return false;
    }
    if (version >= 19) {
        for (const auto selection : legacy.model.auxiliary_rx_voltage()) {
            out.field(static_cast<std::uint8_t>(selection.source));
            out.field(selection.instance);
        }
        if (version >= 20) {
            out.field(std::uint16_t{0x2301}); // CRSF current, instance zero.
            out.field(std::uint8_t{0});
            for (int i = 0; i < (version >= 21 ? 33 : 9); ++i) {
                out.field(std::uint8_t{0});
            }
        }
    }
    if (version >= 22) {
        out.field(std::uint8_t{2}); // M2 uses channels 17-32.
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
    const auto error = coretx::x9e::convert_models(EepromImage::bytes, upgraded, transmitter);
    if (error) {
        std::fprintf(stderr, "%s\n", error);
        return false;
    }
    if (models::decode(record, 7, transmitter, decoded, info) != 3 || upgraded[0] != 37) {
        return false;
    }
    std::copy_n(upgraded.begin() + address, record.size(), record.begin());
    if (models::decode(record, 7, transmitter, decoded, info) != 1) return false;
    const auto& condition = decoded.model.mixes[2].condition;
    return info.generation == 42 &&
           !decoded.model.switch_labels_enabled() &&
           condition.enabled() == (version >= 23) &&
           (version < 23 || (condition.index() == coretx::physical_switch_count - 1 &&
                             condition.position() == coretx::SwitchPosition::up)) &&
           decoded.model.outputs[15].reversed && decoded.model.outputs[31].reversed == (version >= 18) &&
           decoded.model.dashboard_channels[0] == 16 &&
           decoded.model.dashboard_channels[15] == (version >= 18 ? 32 : 16) &&
           decoded.model.rx_voltage(0) == legacy.model.rx_voltage(0) &&
           decoded.model.rx_voltage(1) == legacy.model.rx_voltage(version >= 19 ? 1 : 0) &&
           decoded.model.rx_voltage(2) == legacy.model.rx_voltage(version >= 19 ? 2 : 0) &&
           decoded.model.telemetry_dashboard == legacy.model.telemetry_dashboard &&
           decoded.model.inputs[0].curve == legacy.model.inputs[0].curve &&
           std::ranges::equal(decoded.model.crsf_channel_blocks(),
                              std::array{false, version >= 22, false}) &&
           decoded.model.inputs[1].source.index == coretx::physical_switch_count &&
           decoded.model.logical_switches[0].a == coretx::analog_count + coretx::physical_switch_count &&
           decoded.model.multiswitch[0].controls[0].condition().index() == coretx::switch_count &&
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

bool check_expansion_controls() {
    using namespace coretx;
    auto setup = x9e_input_defaults();
    constexpr auto sr = auxiliary_count + digital_input_count - 1;
    constexpr auto f4 = auxiliary_analog_indices.back();
    const auto defaults = fw::input_storage::decode(fw::input_storage::encode(setup, 1));
    if (!defaults.valid() || defaults.setup.digital_mode(3) != DigitalInputMode::momentary ||
        defaults.setup.digital_mode(digital_input_count - 1) != DigitalInputMode::off ||
        fw::switch_names[sr] != (CORETX_ALTERNATE_LABELS ? "R9" : "SR")) {
        return false;
    }
    setup.set_digital_mode(digital_input_count - 1, DigitalInputMode::three_position);
    setup.modes.back() = InputMode::pot_detent;
    const auto saved = fw::input_storage::decode(fw::input_storage::encode(setup, 2));
    if (!saved.valid() || saved.setup != setup) return false;

    fw::Diagnostics diagnostics;
    if (!diagnostics.set_input_setup(saved.setup)) return false;
    std::array<std::uint16_t, fw::adc_input_count> samples{};
    samples.fill(2048);
    samples.back() = 4095;
    diagnostics.observe(samples, TimestampUs{1});
    const auto contacts = 1U << (2U * (digital_input_count - 1));
    diagnostics.observe_digital(contacts, TimestampUs{1});
    if ((diagnostics.analog_mask() & (1U << f4)) == 0 ||
        (diagnostics.switch_mask() & (1U << sr)) == 0 ||
        diagnostics.raw().switches[sr] != SwitchPosition::down) {
        return false;
    }
    diagnostics.observe_digital(contacts * 2, TimestampUs{1000});
    diagnostics.observe_digital(contacts * 2, TimestampUs{22000});
    if (diagnostics.raw().switches[sr] != SwitchPosition::up) return false;
    constexpr auto sh = auxiliary_count + 3;
    constexpr auto sh_contact = 1U << 6U;
    diagnostics.observe_digital(contacts * 3 + sh_contact, TimestampUs{23000});
    diagnostics.observe_digital(contacts * 3 + sh_contact, TimestampUs{44000});
    if (valid_switch_position(diagnostics.raw().switches[sr]) ||
        diagnostics.raw().switches[sh] != SwitchPosition::down) return false;
    diagnostics.observe_digital(0, TimestampUs{45000});
    diagnostics.observe_digital(0, TimestampUs{66000});
    return diagnostics.raw().switches[sr] == SwitchPosition::middle &&
           diagnostics.raw().switches[sh] == SwitchPosition::up;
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
    setup.digital_modes = coretx::x9e_input_defaults().digital_modes;
    for (const auto version : {std::uint8_t{8}, std::uint8_t{9}}) {
        old[4] = version;
        old[99] = old[100] = 0xFF;
        old[101] = old[102] = 0xFF;
        std::fill_n(old.begin() + 103, 11, 0xFF);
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

bool check_second_crsf_settings() {
    using namespace coretx;
    InputSetup setup{};
    setup.modes[8] = setup.modes[9] = InputMode::pot;
    setup.crsf_baud = 2;
    setup.crsf2_enabled = true;
    setup.crsf2_baud = 3;
    setup.crsf3_enabled = true;
    setup.crsf3_baud = 2;
    auto record = fw::input_storage::encode(setup, 12);
    auto decoded = fw::input_storage::decode(record);
    if (!decoded.valid() || decoded.generation != 12 || decoded.setup != setup) {
        return false;
    }
    const auto seal = [](auto& bytes) {
        storage::detail::Writer checksum{std::span{bytes}.last(4)};
        checksum.word(storage::crc32(std::span{bytes}.first(bytes.size() - 4)));
    };
    for (const auto version : {std::uint8_t{9}, std::uint8_t{10}, std::uint8_t{11}, std::uint8_t{12}}) {
        auto legacy = record;
        legacy[4] = version;
        if (version < 11) {
            legacy[99] = legacy[100] = 0xFF;
        }
        if (version < 12) {
            legacy[101] = legacy[102] = 0xFF;
        }
        std::fill_n(legacy.begin() + 103, 11, 0xFF);
        seal(legacy);
        auto expected = setup;
        expected.digital_modes = x9e_input_defaults().digital_modes;
        if (version < 11) {
            expected.crsf2_enabled = false;
            expected.crsf2_baud = 1;
        }
        if (version < 12) {
            expected.crsf3_enabled = false;
            expected.crsf3_baud = 1;
        }
        decoded = fw::input_storage::decode(legacy);
        if (!decoded.valid() || decoded.setup != expected) {
            return false;
        }
    }
    for (const auto& [offset, value] :
         {std::pair{std::size_t{99}, 2}, std::pair{std::size_t{100}, 7},
          std::pair{std::size_t{101}, 2}, std::pair{std::size_t{102}, 7}}) {
        auto invalid = record;
        invalid[offset] = static_cast<std::uint8_t>(value);
        seal(invalid);
        if (fw::input_storage::decode(invalid).valid()) {
            return false;
        }
    }
    EepromImage::bytes.fill(0xFF);
    fw::InputStorage<EepromImage> store;
    const auto service = [](auto& target) {
        for (unsigned i = 0; i < 32; ++i) {
            target.service(TimestampUs{i * 1000U},
                           {fw::StorageProbeState::found, fw::I2cError::none, 1});
        }
    };
    service(store);
    if (!store.save(setup)) {
        return false;
    }
    setup.hardware_revision = 1;
    service(store);
    fw::InputStorage<EepromImage> reboot;
    service(reboot);
    if (!reboot.loaded() || reboot.setup() != setup) {
        return false;
    }
#if CORETX_CRSF && CORETX_MULTI_CRSF
    fw::Diagnostics diagnostics{};
    fw::models::Data model{};
    model.radio.transmitter = transmitter;
    fw::models::Record model_record{};
    if (!fw::models::encode(model, 0, true, 0, model_record)) return false;
    std::ranges::copy(model_record, EepromImage::bytes.begin() + fw::models::base);
    Store station{InputSetup{true}};
    station.initialize(transmitter);
    if (!run_until_ready(station, diagnostics)) return false;
    fw::Menu<fw::ActiveCrsfModules<TripleRfBoard>> menu{};
    menu.open();
    const auto rx_key = [&](fw::Key key) {
        return menu.handle(key, station.models, diagnostics, fw::RadioOutput::external);
    };
    rx_key(fw::Key::down);
    rx_key(fw::Key::ok);
    for (std::size_t i = 0; i < decltype(menu)::rx_voltage_row; ++i) {
        rx_key(fw::Key::down);
    }
    rx_key(fw::Key::ok);
    if (menu.screen() != fw::MenuScreen::rx_voltage) return false;
    rx_key(fw::Key::down);
    rx_key(fw::Key::down);
    rx_key(fw::Key::ok);
    rx_key(fw::Key::up);
    rx_key(fw::Key::up);
    if (rx_key(fw::Key::ok) != fw::MenuCommand::rx_voltage_changed) return false;
    if (menu.editing() || !run_until_ready(station, diagnostics)) return false;
    rx_key(fw::Key::down);
    rx_key(fw::Key::ok);
    rx_key(fw::Key::up);
    if (rx_key(fw::Key::ok) != fw::MenuCommand::rx_voltage_changed) return false;
    if (menu.editing() || !run_until_ready(station, diagnostics)) return false;
    (void)rx_key(fw::Key::cancel);
    for (std::size_t i = 0; i < fw::menu_detail::channel_block_row; ++i) {
        (void)rx_key(fw::Key::down);
    }
    (void)rx_key(fw::Key::ok);
    if (menu.screen() != fw::MenuScreen::crsf_channel_blocks) return false;
    (void)rx_key(fw::Key::down);
    (void)rx_key(fw::Key::ok);
    if (menu.editing()) return false;
    const auto block_key = [&](fw::Key key) {
        return menu.handle(key, station.models, diagnostics, fw::RadioOutput::off);
    };
    (void)block_key(fw::Key::ok);
    (void)block_key(fw::Key::up);
    (void)rx_key(fw::Key::ok);
    if (menu.editing() || station.models.data().model.crsf_channel_blocks()[1]) return false;
    (void)block_key(fw::Key::ok);
    (void)block_key(fw::Key::up);
    (void)block_key(fw::Key::ok);
    if (menu.editing() || !run_until_ready(station, diagnostics)) return false;
    Store reloaded{InputSetup{true}};
    reloaded.initialize(transmitter);
    if (!run_until_ready(reloaded, diagnostics) ||
        !std::ranges::equal(reloaded.models.data().model.crsf_channel_blocks(),
                           std::array{false, true, false}) ||
        reloaded.models.data().model.rx_voltage(0) != coretx::RxVoltageSelection{} ||
        reloaded.models.data().model.rx_voltage(1) !=
            coretx::RxVoltageSelection{coretx::RxVoltageSource::cells_sum, 1} ||
        reloaded.models.data().model.rx_voltage(2) != coretx::RxVoltageSelection{}) {
        return false;
    }
    for (const auto output : {fw::RadioOutput::internal, fw::RadioOutput::external}) {
        for (std::size_t row = 0; row < 4; ++row) {
            menu.open();
            const auto key = [&](fw::Key value) {
                return menu.handle(value, station.models, diagnostics, fw::RadioOutput::off);
            };
            (void)key(fw::Key::down);
            (void)key(fw::Key::down);
            (void)key(fw::Key::ok);
            for (std::size_t i = 0; i < fw::menu_detail::first_auxiliary_crsf_row + row; ++i)
                (void)key(fw::Key::down);
            const auto blocked_key = [&](fw::Key value) {
                return menu.handle(value, station.models, diagnostics, output);
            };
            if (blocked_key(fw::Key::ok) != fw::MenuCommand::none || menu.editing()) return false;
            (void)key(fw::Key::ok);
            (void)key(fw::Key::up);
            if (!menu.editing() ||
                blocked_key(fw::Key::ok) != fw::MenuCommand::none ||
                blocked_key(fw::Key::down) != fw::MenuCommand::none ||
                key(fw::Key::ok) != fw::MenuCommand::auxiliary_crsf_setting ||
                menu.requested_auxiliary_crsf() != row / 2 ||
                menu.requested_auxiliary_crsf_baud() != (row % 2 != 0) ||
                menu.requested_baud() != (row % 2 == 0 ? 1 : 2)) return false;
        }
    }
    fw::Menu<fw::ActiveCrsfModules<DualRfBoard>> dual_menu{};
    dual_menu.open();
    const auto dual_key = [&](fw::Key key) {
        return dual_menu.handle(key, station.models, diagnostics, fw::RadioOutput::off);
    };
    (void)dual_key(fw::Key::down);
    (void)dual_key(fw::Key::down);
    (void)dual_key(fw::Key::ok);
    for (std::size_t i = 0; i <= fw::menu_detail::first_auxiliary_crsf_row; ++i)
        (void)dual_key(fw::Key::down);
    (void)dual_key(fw::Key::down);
    coretx::ui::Framebuffer actual{}, expected{};
    dual_menu.render(station.models, diagnostics, fw::RadioOutput::off, actual);
    constexpr int y = fw::menu_detail::list_y + (fw::menu_detail::visible_rows - 2) *
                                              fw::menu_detail::row_height;
    constexpr std::string_view label = "CRSF 2 AUX Baud";
    expected.text(1, y, label);
    for (int x = 1; x < 1 + static_cast<int>(label.size()) * 6; ++x) {
        for (int dy = 0; dy < 8; ++dy) {
            if (actual.pixel_at(x, y + dy) != expected.pixel_at(x, y + dy)) return false;
        }
    }
    if (dual_key(fw::Key::ok) != fw::MenuCommand::crsf_config) return false;
    (void)dual_key(fw::Key::down);
    if constexpr (fw::features::bluetooth) {
        if (dual_key(fw::Key::ok) != fw::MenuCommand::bluetooth) return false;
    } else {
        if (dual_key(fw::Key::ok) != fw::MenuCommand::trim_beep) return false;
        (void)dual_key(fw::Key::down);
        if (dual_key(fw::Key::ok) != fw::MenuCommand::none ||
            dual_key(fw::Key::ok) != fw::MenuCommand::backlight_timeout) return false;
    }
#endif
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

    std::array<std::uint16_t, fw::adc_input_count> samples{};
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

bool check_positional_switch_dashboard() {
    if constexpr (!CORETX_ALTERNATE_LABELS) return true;
    std::array<coretx::SwitchPosition, coretx::switch_count> positions{};
    positions.fill(coretx::SwitchPosition::up);
    positions[1] = coretx::SwitchPosition::middle;
    positions[2] = coretx::SwitchPosition::down;
    positions[5] = coretx::SwitchPosition::pos6;
    coretx::ui::Framebuffer display{}, expected{};
    display.compact();
    expected.compact();
    constexpr auto y = coretx::ui::Framebuffer::height - 18;
    constexpr auto sparse = (1U << 0) | (1U << 1) | (1U << 2) | (1U << 5) |
                            (1U << 14) | (1U << 16) | (1U << 20);
    fw::render_physical_switches(display, positions, sparse, sparse);
    expected.text(0, y + 6, "L1^L8^L9-L10^R16R7vR10^");
    if (!std::ranges::equal(display.bytes(), expected.bytes())) return false;

    display.clear();
    expected.clear();
    constexpr auto active = (1U << coretx::switch_count) - 1U;
    fw::render_physical_switches(display, positions, active, active & ~(1U << 20));
    expected.text(0, y, "L1^L2^L3^L4^L5^L6^L7^L8^L9-L10?R16R2^R3^R4^R5^R6^R7v");
    expected.text(0, y + 6, "R8^R9^R10^S1^S2^LS^RS^F3^F4^TRH^TRV^TLV^TLH^");
    return std::ranges::equal(display.bytes(), expected.bytes());
}

} // namespace

int main(int argc, char** argv) {
#if CORETX_MODEL_TRANSFER
    if (!check_usb_live_model()) {
        std::fputs("X9E USB live model transaction failed\n", stderr);
        return 1;
    }
    if (!check_usb_bench()) {
        std::fputs("X9E USB bench RF and model transaction failed\n", stderr);
        return 1;
    }
#endif
    if (!check_positional_switch_dashboard()) {
        std::fputs("X9E positional switch dashboard rendering failed\n", stderr);
        return 1;
    }
    if (!check_top_rssi_model_format()) {
        std::fputs("X9E top LCD model format migration failed\n", stderr);
        return 1;
    }
    if (!check_operation_time_shutdown(false) || !check_operation_time_shutdown(true) ||
        !check_operation_time_shutdown(false, true)) {
        std::fputs("X9E operation time shutdown persistence failed\n", stderr);
        return 1;
    }
#if CORETX_CRSF && CORETX_MULTI_CRSF
    if (argc == 2 && std::string_view{argv[1]} == "--crsf-baud-settings") {
        if (check_radio_crsf_settings_application<DualRfBoard>(false) &&
            check_radio_crsf_settings_application<TripleRfBoard>(true)) {
            return 0;
        }
        std::fputs("X9E radio CRSF settings persistence failed\n", stderr);
        return 1;
    }
#else
    (void)argc;
    (void)argv;
#endif
#if CORETX_CRSF
    if (!check_crsf_shutdown()) {
        std::fputs("X9E CRSF module shutdown selection failed\n", stderr);
        return 1;
    }
    if (!check_single_rf_application()) {
        std::fputs("X9E single CRSF application routing failed\n", stderr);
        return 1;
    }
#endif
#if CORETX_CRSF && CORETX_MULTI_CRSF
    if (!check_large_crsf_device_lists()) {
        std::fputs("X9E 64-device CRSF lists failed\n", stderr);
        return 1;
    }
    if (!check_four_rf_application()) {
        std::fputs("X9E four CRSF application routing failed\n", stderr);
        return 1;
    }
    if (!check_dual_rf_application(false) || !check_dual_rf_application(true)) {
        std::fputs("X9E dual CRSF application routing failed\n", stderr);
        return 1;
    }
    if (!check_triple_rf_application(false) || !check_triple_rf_application(true)) {
        std::fputs("X9E triple CRSF application routing failed\n", stderr);
        return 1;
    }
#endif
    if (!check_dual_crsf_telemetry()) {
        std::fputs("X9E triple CRSF telemetry isolation failed\n", stderr);
        return 1;
    }
#if CORETX_CRSF && CORETX_MULTI_CRSF
    if (!check_two_and_three_link_dashboard()) {
        std::fputs("X9E two- or three-link dashboard rendering failed\n", stderr);
        return 1;
    }
    if (!check_four_link_dashboard()) {
        std::fputs("X9E four-link dashboard rendering failed\n", stderr);
        return 1;
    }
#endif
    if (!check_default_stick_channels()) {
        std::fputs("X9E default stick-to-channel assignment failed\n", stderr);
        return 1;
    }
    if (!check_full_model()) {
        std::fputs("X9E expanded model round trip failed\n", stderr);
        return 1;
    }
    if (!check_switch_labels()) {
        std::fputs("X9E switch label round trip failed\n", stderr);
        return 1;
    }
    if (!check_output_names_and_paths()) {
        std::fputs("X9E output names or signal paths failed\n", stderr);
        return 1;
    }
    for (const auto version : {std::uint8_t{17}, std::uint8_t{18}, std::uint8_t{19},
                               std::uint8_t{20}, std::uint8_t{21}, std::uint8_t{22},
                               std::uint8_t{23}}) {
        if (!check_legacy_conversion(version)) {
            std::fprintf(stderr, "X9E format %u conversion failed\n", static_cast<unsigned>(version));
            return 1;
        }
    }
    if (!check_rf_off_dashboard()) {
        std::fputs("X9E System Info or RF-off MultiSwitch failed\n", stderr);
        return 1;
    }
    if (!check_old_input_setup()) {
        std::fputs("X9E side-slider migration failed\n", stderr);
        return 1;
    }
    if (!check_expansion_controls()) {
        std::fputs("X9E expansion inputs, configuration or debounce failed\n", stderr);
        return 1;
    }
    if (!check_second_crsf_settings()) {
        std::fputs("X9E second CRSF settings failed\n", stderr);
        return 1;
    }
    if (!check_sliders()) {
        std::fputs("X9E slider calibration, wide layout or EEPROM restart failed\n", stderr);
        return 1;
    }
}
