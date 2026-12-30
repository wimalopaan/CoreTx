// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform/web/simulator.hpp"
#include "platform/stm32f072/hardware.hpp"
#include "boards/t12/hardware.hpp"
#include "boards/t12/input_setup.hpp"
#include "boards/t12/keys.hpp"
#if defined(CORETX_X9E) && CORETX_X9E
#include "boards/x9e/model_conversion.hpp"
#endif
#include "boards/common/button_navigation.hpp"
#include "boards/common/elrs_bind_history.hpp"
#include "boards/common/elrs_bind_transport.hpp"
#include "platform/web/model_editor.hpp"

#include "boards/i6s/setup_controls.hpp"
#include "boards/i6s/touch_input.hpp"
#include "coretx/radio/a7105.hpp"
#include "coretx/version.hpp"
#include "platform/web/input_help.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <memory>
#include <string>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#else
#define EMSCRIPTEN_KEEPALIVE
#endif

namespace {
namespace fw = coretx::firmware;
using coretx::TimestampUs;
using coretx::web::translate;
inline constexpr auto extra_analog_count = fw::input_profile.extra_adc_count();
using Lcd = coretx::ui::Framebuffer;
using DigitalContacts = fw::Diagnostics::DigitalContacts;

struct Peripherals {
    std::array<std::uint8_t, fw::models::memory_size> eeprom{};
    fw::models::Record model_transfer{};
    std::array<std::uint16_t, fw::adc_input_count> adc{};
    std::array<std::uint8_t, Lcd::width * Lcd::height> lcd{};
    coretx::firmware::CrsfClient crsf{};
    std::array<std::uint8_t, coretx::crsf::CRSF_MAX_PACKET_LEN> serial{};
    std::uint32_t serial_baud{};
    bool web_crsf_config{};
    int serial_link{};
    fw::i6s::TouchSample contact{};
    std::array<fw::i6s::TouchSample, 64> touch_events{};
    std::uint32_t now{}, revision{}, touch_polled{};
    DigitalContacts x9e_contacts{};
    std::uint32_t repeat_started{}, repeated_at{};
    int repeat_key{};
    std::array<bool, 7> keys{};
    std::array<std::uint32_t, 2> long_started{};
    std::array<bool, 2> long_sent{};
    std::array<fw::Key, 32> events{};
    std::size_t event_read{}, event_write{};
    std::size_t touch_read{}, touch_write{};
    std::uint8_t trims{}, digital{}, rear{};
    fw::I2cError memory_error{};
    bool extended{}, display_busy{}, started{}, backlight{true};
};
Peripherals io{};
const char* bridge_error{};

void queue(const fw::Key key) {
    if (const auto next = (io.event_write + 1) % io.events.size(); next != io.event_read) {
        io.events[io.event_write] = key;
        io.event_write = next;
    } else {
        bridge_error = translate("Sendertasten-Ereignispuffer uebergelaufen.",
                                 "Sender key event queue overflow.");
    }
}

struct Keys {
    static void initialize() {}
    static fw::Key directions() {
        if (io.event_read != io.event_write) {
            const auto key = io.events[io.event_read];
            io.event_read = (io.event_read + 1) % io.events.size();
            return key;
        }
        if ((io.repeat_key != 0) && io.keys[static_cast<std::size_t>(io.repeat_key)] &&
            (io.now - io.repeat_started >= 400'000) && (io.now - io.repeated_at >= 100'000)) {
            io.repeated_at = io.now;
            return io.repeat_key == 1 ? fw::Key::up : fw::Key::down;
        }
        return fw::Key::none;
    }
    static fw::Key service(TimestampUs) {
        if (io.event_read == io.event_write) {
            for (std::size_t key{5}; key <= 6; ++key) {
                const auto index = key - 5;
                if (io.keys[key] && !io.long_sent[index] &&
                    (io.now - io.long_started[index] >= 800'000)) {
                    io.long_sent[index] = true;
                    return key == 5 ? fw::Key::ok_long : fw::Key::cancel_long;
                }
            }
        }
        return directions();
    }
    static bool ok_held() { return io.keys[5]; }
    static std::uint8_t trim_buttons() { return io.trims; }
};

struct X9eKeys {
    inline static fw::BasicButtonNavigation<fw::ButtonOrder::cancel_first_page> navigation{};
    static std::uint8_t buttons() {
        return static_cast<std::uint8_t>((io.keys[6] ? 1U : 0U) | (io.keys[5] ? 2U : 0U) |
            (io.keys[3] ? 8U : 0U) | (io.keys[4] ? fw::button_detail::menu_mask : 0U));
    }
    static void initialize() { navigation = {}; }
    static fw::Key service(TimestampUs now) {
        const auto key = navigation.service(now, buttons(), io.trims);
        return key == fw::Key::none ? Keys::directions() : key;
    }
    static bool ok_held() { return navigation.ok_held(); }
    static std::uint8_t trim_buttons() { return navigation.trims(); }
    static bool active() { return buttons() != 0 || io.keys[1] || io.keys[2] || io.trims != 0; }
};

struct T12Keys {
    inline static coretx::t12::Navigation navigation{};
    static std::uint8_t buttons() {
        return static_cast<std::uint8_t>((io.keys[6] ? 1U : 0U) | (io.keys[5] ? 2U : 0U) |
                                         (io.keys[1] ? 4U : 0U) | (io.keys[2] ? 8U : 0U) |
                                         (io.keys[3] ? 16U : 0U) | (io.keys[4] ? 32U : 0U));
    }
    static void initialize() { navigation = {}; }
    static fw::Key service(TimestampUs now) {
        // The bridge uses logical trim order; Navigation expects the physical T12 bit order.
        return navigation.service(now, buttons(), coretx::t12::trim_buttons(io.trims));
    }
    static bool ok_held() { return navigation.ok_held(); }
    static std::uint8_t trim_buttons() { return navigation.trims(); }
    static bool active() { return buttons() != 0 || trim_buttons() != 0; }
};

struct I6Keys {
    inline static fw::BasicButtonNavigation<fw::ButtonOrder::down_first> navigation{};
    static std::uint8_t buttons() {
        return static_cast<std::uint8_t>((io.keys[2] ? 1U : 0U) | (io.keys[1] ? 2U : 0U) |
                                         (io.keys[5] ? 4U : 0U) | (io.keys[6] ? 8U : 0U));
    }
    static void initialize() { navigation = {}; }
    static fw::Key service(TimestampUs now) { return navigation.service(now, buttons(), io.trims); }
    static bool ok_held() { return navigation.ok_held(); }
    static std::uint8_t trim_buttons() { return navigation.trims(); }
    static bool active() { return buttons() != 0 || io.trims != 0; }
};

struct Touch {
    static void initialize() {}
    static fw::i6s::TouchEvent service(TimestampUs) {
        if (io.touch_read != io.touch_write) {
            io.contact = io.touch_events[io.touch_read];
            io.touch_read = (io.touch_read + 1) % io.touch_events.size();
        } else if (io.now - io.touch_polled < 10'000) {
            return fw::i6s::TouchEvent::none;
        }
        io.touch_polled = io.now;
        return fw::i6s::TouchEvent::sample;
    }
    static bool ready() { return true; }
    static fw::i6s::TouchError error() { return {}; }
    static const auto& sample() { return io.contact; }
};

struct SetupControls {
    void initialize() { navigation_ = {}; }
    fw::Key service(TimestampUs now, bool enabled, std::int16_t vra, std::int16_t vrb, bool jog) {
        const auto physical = navigation_.service(now, io.rear, enabled, vra, vrb, jog);
        const auto keyboard = Keys::service(now);
        return keyboard != fw::Key::none ? keyboard : physical;
    }
    void set_mode(TimestampUs now, bool active) { navigation_.set_mode(now, active); }
    std::uint8_t buttons() const { return navigation_.buttons(); }

  private:
    fw::i6s::SetupNavigation navigation_{};
};

struct Adc {
    static fw::AdcError initialize() { return {}; }
    static fw::AdcError error() { return {}; }
    static fw::ScanEvent service(TimestampUs) { return fw::ScanEvent::complete; }
    static auto samples() {
        auto values = io.adc;
        if (!fw::features::x9e && !io.extended) {
            std::fill(values.begin() + 11, values.end(), std::uint16_t{2048});
        }
        return values;
    }
    static fw::AdcError set_extended(bool enabled) {
        io.extended = enabled;
        return {};
    }
};

struct Display {
    inline static coretx::ui::Framebuffer frame{};
    static coretx::ui::Framebuffer& framebuffer() { return frame; }
    static fw::LcdError initialize() {
        io.backlight = true;
        return {};
    }
    template <bool Backlight = fw::features::t12 || fw::features::x9e>
        requires Backlight
    static void set_backlight(const bool enabled) {
        io.backlight = enabled;
    }
    static fw::LcdError service() {
        if (!io.display_busy) {
            return {};
        }
        for (int y{0}; y < Lcd::height; ++y) {
            for (int x{0}; x < Lcd::width; ++x) {
                io.lcd[static_cast<std::size_t>(y * Lcd::width + x)] = frame.pixel_at(x, y) ? 1 : 0;
            }
        }
        io.display_busy = false;
        return {};
    }
    static bool busy() { return io.display_busy; }
    static void begin_frame() { io.display_busy = true; }
};

struct Inputs {
    static void initialize() {}
    static void configure(std::uint8_t) {}
    static DigitalContacts read() {
        if constexpr (fw::features::x9e) return io.x9e_contacts;
        return io.digital;
    }
    static void service(TimestampUs, bool, fw::ClickTone = fw::ClickTone::control) {}
    static void play(TimestampUs, std::uint32_t, coretx::DurationUs) {}
    static void stop() {}
};

struct Probe {
    static void initialize() {}
    static void service(TimestampUs) {}
    static fw::StorageProbeState state() { return fw::StorageProbeState::found; }
    static fw::I2cError error() { return {}; }
    static std::uint8_t acknowledged() { return 1; }
    static fw::StorageProbeResult result() { return {state(), fw::I2cError::none, 1}; }
};

struct Memory {
    inline static constexpr std::size_t page_size = 64;
    static void select(std::uint8_t) {}
    static void service(TimestampUs) {}
    static bool busy() { return false; }
    static fw::I2cError error() { return io.memory_error; }
    static bool read(std::uint16_t address, std::span<std::uint8_t> bytes) {
        if (address + bytes.size() > io.eeprom.size()) {
            io.memory_error = fw::I2cError::bus;
            return false;
        }
        std::copy_n(io.eeprom.begin() + address, bytes.size(), bytes.begin());
        return true;
    }
    static bool write(std::uint16_t address, std::span<const std::uint8_t> bytes) {
        if (address + bytes.size() > io.eeprom.size()) {
            io.memory_error = fw::I2cError::bus;
            return false;
        }
        if (!std::equal(bytes.begin(), bytes.end(), io.eeprom.begin() + address)) {
            std::copy(bytes.begin(), bytes.end(), io.eeprom.begin() + address);
            ++io.revision;
        }
        return true;
    }
};

using BindHistory = fw::ElrsBindHistory<Memory>;
std::array<char, BindHistory::max_length + 1> bind_history_text{};
std::array<char, fw::ElrsBindTransport::phrase_max> live_bind_text{};
int live_bind_slot{-1};

bool settle_bind_history(BindHistory& history) {
    // The simulated EEPROM completes each page operation synchronously.
    for (unsigned step{}; step < 64; ++step) {
        history.service(TimestampUs{io.now}, Probe::result());
        if (!history.busy()) return !history.error();
    }
    return false;
}

bool load_bind_history(BindHistory& history) {
    return !fw::features::minimal_sender_ui && io.started && settle_bind_history(history);
}

// The internal radio has no transport or receiver in the browser.
struct Radio {
    static void initialize(TimestampUs) {}
    static void service(TimestampUs) {}
    static fw::A7105Info info() { return {fw::A7105State::ready, fw::A7105Error::none}; }
};
class Internal {
  public:
    void initialize(coretx::afhds2a::TxId tx, coretx::afhds2a::RxId rx, TimestampUs,
                    coretx::afhds2a::ChannelMode mode, coretx::afhds2a::ReceiverOutput output) {
        (void)session_.initialize(tx, rx, mode, output);
    }
    void activate() { active_ = true; }
    void deactivate() {
        active_ = false;
        session_.cancel_bind();
    }
    void set_channel_mode(coretx::afhds2a::ChannelMode mode) { session_.set_channel_mode(mode); }
    void set_receiver_output(coretx::afhds2a::ReceiverOutput output) { session_.set_receiver_output(output); }
    void service(TimestampUs, const coretx::afhds2a::Channels&, bool, TimestampUs) {}
    bool bind(TimestampUs now) {
        if (!active_) {
            return false;
        }
        if (session_.binding()) {
            session_.cancel_bind();
        } else {
            session_.start_bind(now);
        }
        return true;
    }
    bool ready() const { return true; }
    fw::Afhds2aError error() const { return {}; }
    const auto& session() const { return session_; }
    auto telemetry() const { return session_.telemetry(); }
    bool take_receiver_changed() { return false; }

  private:
    coretx::afhds2a::Session session_{};
    bool active_{};
};

template <int Link> struct ExternalLink {
    inline static constexpr bool multi = fw::features::x9e && CORETX_MULTI_CRSF;
    inline static coretx::crsf::Telemetry telemetry_{};
    inline static fw::CrsfDiscoveryClient discovery_{};
    inline static fw::CrsfClient* bound_{};
    [[maybe_unused]] inline static coretx::crsf::config::CompactClient compact_{};

    static auto& config() {
        if constexpr (fw::virtual_i6) return compact_;
        else if constexpr (Link == 0) return io.crsf;
        else return discovery_;
    }

    struct Frames {
        using ReceiveMspResponses = void;
        void on_frame(std::span<const std::uint8_t> frame, TimestampUs now) const {
            if (io.web_crsf_config) return;
            if (frame[2] == coretx::crsf::CRSF_FRAMETYPE_MSP_RESP) {
                fw::elrs_bind_transport.on_frame(&config(), frame, now);
            }
            if constexpr (multi) {
                discovery_.on_frame(frame, now);
                if (bound_) bound_->on_frame(frame, now);
            } else {
                config().on_frame(frame, now);
            }
        }
    };
    static void bind_config(bool enabled) { bound_ = enabled ? &io.crsf : nullptr; }
    static void bind_config(fw::CrsfClient* client) { bound_ = client; }
    static auto& discovery() { return discovery_; }
    static void disconnect_config() {
        fw::elrs_bind_transport.transport_lost(&config());
        if constexpr (multi) {
            discovery_.transport_lost();
            if (bound_) bound_->transport_lost();
        } else {
            config().close();
        }
    }
    static void disconnect() {
        disconnect_config();
        telemetry_.invalidate();
    }
    static void set_power_inverted(bool) {}
    static void power_off() {
        active_ = valid_ = false;
        pages_ = nullptr;
        arm_switch_ = std::nullopt;
        disconnect();
        bound_ = nullptr;
    }
    static void initialize(TimestampUs) {
        power_off();
        active_ = true;
        frames_ = 0;
        last_multiswitch_ = false;
    }
    static bool set_baud(std::size_t index, TimestampUs = {}) {
        if (index >= fw::crsf_baudrates.size()) {
            return false;
        }
        baud_ = index;
        return true;
    }
    static void next_baud(TimestampUs now) {
        (void)set_baud((baud_ + 1) % fw::crsf_baudrates.size(), now);
    }
    static fw::CrsfError service(TimestampUs now, const coretx::crsf::Channels& channels,
                                 bool valid, TimestampUs sampled_at,
                                 coretx::multiswitch::Pages* pages = nullptr,
                                 std::optional<bool> arm_switch = std::nullopt) {
        channels_ = channels;
        valid_ = valid;
        sampled_at_ = sampled_at;
        pages_ = pages;
        arm_switch_ = arm_switch;
        Frames receiver{};
        telemetry_.service(now, receiver);
        if constexpr (multi) {
            discovery_.service(now);
            if (bound_) bound_->service(now);
        } else {
            config().service(now);
        }
        return {};
    }
    static int transmit(bool channels_due) {
        const auto now = TimestampUs{io.now};
        if (!active_ || !valid_ || !io.serial_baud || ((now - sampled_at_).count() >= 10'000)) {
            return 0;
        }
        if (channels_due) {
            const auto frame = coretx::crsf::encode(channels_, arm_switch_);
            std::ranges::copy(frame.bytes(), io.serial.begin());
            ++frames_;
            return static_cast<int>(frame.size);
        }
        if (!io.web_crsf_config) {
            if (const auto size = fw::elrs_bind_transport.prepare_frame(&config(), io.serial)) {
                fw::elrs_bind_transport.frame_sent(&config(), now);
                last_multiswitch_ = false;
                return static_cast<int>(size);
            }
        }
        std::optional<std::size_t> slot{};
        if constexpr (fw::features::multiswitch) {
            if (pages_) {
                slot = pages_->due(now);
            }
        }
        if (!io.web_crsf_config && last_multiswitch_ &&
            (multi ? (bound_ && bound_->next_frame_size() != 0) : config().next_frame_size() != 0)) {
            slot.reset();
        }
        last_multiswitch_ = slot.has_value();
        if (slot) {
            const auto frame = pages_->frame(*slot);
            std::copy(frame.begin(), frame.end(), io.serial.begin());
            pages_->sent(*slot, now);
            return static_cast<int>(frame.size());
        }
        if (io.web_crsf_config) return 0;
        if constexpr (multi) {
            if (bound_) {
                if (const auto size = bound_->next_frame(now, io.serial)) return static_cast<int>(size);
            }
            return static_cast<int>(discovery_.next_frame(now, io.serial));
        } else {
            return static_cast<int>(config().next_frame(now, io.serial));
        }
    }
    static void receive(std::span<const std::uint8_t> bytes) {
        if (!active_) return;
        Frames receiver{};
        for (const auto byte : bytes) telemetry_.push(byte, TimestampUs{io.now}, receiver);
    }
    static auto& telemetry() { return telemetry_; }
    static fw::CrsfError error() { return {}; }
    static std::uint32_t baudrate() { return fw::crsf_baudrates[baud_].rate; }
    static std::uint32_t actual_baudrate() {
        return io.serial_baud && io.serial_link == Link ? io.serial_baud : baudrate();
    }
    static std::uint32_t frames() { return frames_; }
    static std::uint32_t receive_errors_per_second() { return 0; }
    static std::uint32_t receive_overruns() { return 0; }
    [[maybe_unused]] inline static std::size_t baud_{fw::crsf_default_baudrate_index};
    inline static coretx::crsf::Channels channels_{};
    inline static coretx::multiswitch::Pages* pages_{};
    inline static std::optional<bool> arm_switch_{};
    inline static TimestampUs sampled_at_{};
    [[maybe_unused]] inline static std::uint32_t frames_{};
    inline static bool active_{}, valid_{}, last_multiswitch_{};
};
using External = ExternalLink<0>;

struct Board {
    inline static constexpr auto name =
        fw::virtual_i6 ? "FlySky FS-i6" : fw::features::x9e ? "X9E"
        : fw::features::t12 ? "Jumper T12" : fw::features::pocket ? "Pocket" : fw::stm32f072::Hardware::name;
    inline static constexpr bool sb_three_position =
        fw::features::x9e || fw::features::t12 || fw::features::pocket || fw::stm32f072::Hardware::sb_three_position;
    inline static constexpr bool uart_model_transfer = fw::virtual_i6;
    using Adc = ::Adc;
    using Display = ::Display;
    using Inputs = ::Inputs;
    using Probe = ::Probe;
    using Memory = ::Memory;
    using Radio = ::Radio;
    using InternalRFModule = std::conditional_t<fw::features::a7105, Internal, void>;
    using ExternalRFModule = std::conditional_t<fw::features::crsf, External, void>;
#if defined(CORETX_X9E) && CORETX_X9E
    inline static constexpr char second_label[] = "BT";
    inline static constexpr char third_label[] = "P12";
    using CrsfModules = std::tuple<
        fw::CrsfModule<External, &coretx::InputSetup::external_module, &coretx::InputSetup::crsf_baud>,
        fw::CrsfModule<ExternalLink<1>, &coretx::InputSetup::crsf2_enabled,
                      &coretx::InputSetup::crsf2_baud, second_label>,
        fw::CrsfModule<ExternalLink<2>, &coretx::InputSetup::crsf3_enabled,
                      &coretx::InputSetup::crsf3_baud, third_label>>;
#endif
    using Input =
        std::conditional_t<fw::features::i6s, fw::TouchInput<Touch, SetupControls>,
                           fw::PhysicalInput<std::conditional_t<fw::features::x9e, X9eKeys,
                           std::conditional_t<fw::features::t12, T12Keys,
                           std::conditional_t<fw::virtual_i6, I6Keys, Keys>>>>>;
    // The browser's module configuration dialog must not leave the dashboard switch engaged.
    static bool module_configuration_open() noexcept { return io.web_crsf_config; }
    static constexpr coretx::InputSetup input_defaults() {
        if constexpr (fw::features::x9e) {
            return coretx::x9e_input_defaults();
        }
        if constexpr (fw::virtual_i6) {
            coretx::InputSetup setup{};
            setup.external_module = false;
            setup.trim_beep = false;
            return setup;
        }
        if constexpr (fw::features::pocket) {
            coretx::InputSetup setup{true};
            setup.modes[5] = coretx::InputMode::off;
            setup.set_digital_mode(0, coretx::DigitalInputMode::two_position);
            setup.external_module = false;
            return setup;
        }
        return fw::features::t12 ? coretx::t12::input_defaults()
                                 : coretx::InputSetup{sb_three_position};
    }
    static std::int32_t battery_millivolts(const std::uint16_t raw) {
        if constexpr (fw::virtual_i6) {
            return static_cast<std::int32_t>((std::uint32_t{raw} * 6600U + 2047U) / 4095U);
        } else if constexpr (fw::features::x9e) {
            return raw == 0 ? 0 : static_cast<std::int32_t>((std::uint32_t{raw} * 100'000U) / 26'214U) + 200;
        } else if constexpr (fw::features::t12) {
            return coretx::t12::battery_millivolts(raw);
        } else {
            return fw::stm32f072::battery_millivolts(raw);
        }
    }
    struct Watchdog {
        static std::uint32_t resets() { return 0; }
        static std::uint32_t last_fault() { return 0; }
        static void mark(std::uint8_t) {}
    };
    static fw::BoardInitResult initialize() {
        External::baud_ = fw::crsf_default_baudrate_index;
        return fw::BoardInitResult::ok;
    }
    static TimestampUs now_us() { return TimestampUs{io.now}; }
    static bool stack_intact() { return true; }
    static void power_off() {}
    static void reset() {}
    static coretx::afhds2a::TxId transmitter_id() { return {0x12345678}; }
};

template <typename Function>
decltype(auto) serial_module(Function call) {
    if constexpr (External::multi) {
        if (io.serial_link == 1) return call.template operator()<ExternalLink<1>>();
        if (io.serial_link == 2) return call.template operator()<ExternalLink<2>>();
    }
    return call.template operator()<External>();
}

using Application = fw::Application<Board, Board::Input>;
Application app{};
coretx::web::ModelEditor model_editor{};
std::array<std::int32_t, coretx::web::model_template::capacity> template_buffer{};
std::array<std::int16_t, coretx::channel_count> channels{};
struct TextBridge {
    std::uint32_t token{}, id{}, input_revision{};
    std::string label{}, value{}, characters{};
    std::size_t limit{};
    std::array<char, coretx::crsf::config::maximum_value_bytes> buffer{};
    const char* error{};
    coretx::ui::ValueInput scalar{};
};
TextBridge text{};

struct HardwareBridge {
    coretx::InputSetup observed{};
    std::array<std::int32_t, 3 + coretx::auxiliary_count + coretx::digital_input_count> buffer{};
    std::string json{};
    const char* error{};
    std::uint32_t token{};

    void refresh() {
        const auto& setup = app.diagnostics().input_setup();
        if (token == 0 || observed != setup) {
            observed = setup;
            advance();
        }
    }
    void advance() {
        if (++token == 0) {
            ++token;
        }
    }
    int fail(const char* message) {
        error = message;
        return -1;
    }
};
HardwareBridge hardware{};

void refresh_text() {
    const auto field = app.text_input();
    auto scalar = field.id == 0 ? app.value_input() : coretx::ui::ValueInput{};
    std::string value{field.value};
    if (field.fixed_width) {
        std::replace(value.begin(), value.end(), '\0', ' ');
        while (!value.empty() && value.back() == ' ')
            value.pop_back();
    }
    if (text.id == field.id && text.label == field.label && text.value == value &&
        text.characters == field.characters && text.limit == field.limit && text.scalar == scalar &&
        text.input_revision == app.input_revision()) {
        return;
    }
    text.id = field.id;
    text.label = field.label;
    text.value = std::move(value);
    text.characters = field.characters;
    text.limit = field.limit;
    text.scalar = std::move(scalar);
    text.input_revision = app.input_revision();
    if (++text.token == 0) {
        ++text.token;
    }
}

bool defaults() {
    coretx::ControlSetup setup{};
    setup.calibration.fill({0, 2048, 4095});
    setup.mapping[0].reversed = setup.mapping[1].reversed = true;
    const auto calibration = fw::calibration_storage::encode(setup, 0);
    std::copy(calibration.begin(), calibration.end(),
              io.eeprom.begin() + fw::calibration_storage::base_address);
    fw::models::Data data{};
    fw::models::four_channel_model(data.model);
    data.radio = {Board::transmitter_id(),
                  {},
                  fw::RadioOutput::off,
                  coretx::afhds2a::ChannelMode::extended16};
    data.baud_index = static_cast<std::uint8_t>(fw::crsf_default_baudrate_index);
    fw::models::default_name(data.name, 0);
    fw::models::Record model{};
    if (!fw::models::encode(data, 0, true, 0, model)) {
        return false;
    }
    std::copy(model.begin(), model.end(), io.eeprom.begin() + fw::models::bank_address(0, 0));
    auto sender = Board::input_defaults();
    if constexpr (fw::features::crsf) {
        sender.crsf_baud = static_cast<std::uint8_t>(fw::crsf_default_baudrate_index);
    }
    const auto inputs = fw::input_storage::encode(sender, 0);
    std::copy(inputs.begin(), inputs.end(), io.eeprom.begin() + fw::input_storage::base_address);
    ++io.revision;
    return true;
}
} // namespace

extern "C" {
int sim_version() { return coretx::firmware_version; }
EMSCRIPTEN_KEEPALIVE const char* sim_profile() {
    static const std::string json =
        std::string{"{\"id\":\""} +
        (fw::virtual_i6    ? "i6"
         : fw::features::x9e ? "x9e"
         : fw::features::t12 ? "t12"
         : fw::features::pocket ? "pocket"
         : fw::features::i6s ? "i6s"
                             : "i6x") +
        "\",\"eepromSize\":" + std::to_string(fw::models::memory_size) +
        ",\"recordSize\":" + std::to_string(fw::models::record_size) +
        ",\"inputLines\":" + std::to_string(coretx::max_input_lines) +
        ",\"mixLines\":" + std::to_string(coretx::max_mix_lines) +
        ",\"logicalSwitches\":" + std::to_string(coretx::logical_switch_count) + "}";
    return json.c_str();
}
EMSCRIPTEN_KEEPALIVE int sim_backlight() { return io.backlight ? 1 : 0; }
const char* sim_hardware_state() {
    hardware.refresh();
    const auto& setup = app.diagnostics().input_setup();
    auto& json = hardware.json;
    json = "{\"token\":" + std::to_string(hardware.token) +
           ",\"ready\":" + std::to_string(app.input_setup_ready() && !model_editor.active()) +
           ",\"extra\":" + std::to_string(setup.extra_analog) +
           ",\"extended\":" + std::to_string(fw::features::extended_inputs) +
           ",\"external\":" + std::to_string(setup.external_module) +
           ",\"swd\":" + std::to_string(fw::input_profile.swd_digital_mask) +
           ",\"module\":" + std::to_string(fw::input_profile.external_module_digital_mask);
    if constexpr (fw::features::crsf) {
        json += ",\"crsfBaud\":" + std::to_string(fw::supported_crsf_baud(setup.crsf_baud)) +
                ",\"crsfBaudCount\":" + std::to_string(fw::crsf_selectable_baudrates);
    }
    json += ",\"aux\":[";
    for (std::size_t i{0}; i < coretx::auxiliary_count; ++i) {
        if (i != 0) {
            json += ',';
        }
        json += "{\"name\":";
        coretx::web::editor_detail::quote(json, fw::auxiliary_input_name(i));
        json += ",\"mode\":" + std::to_string(static_cast<unsigned>(setup.modes[i])) +
                ",\"available\":" + std::to_string(i < 6 + extra_analog_count) +
                ",\"enabled\":" + std::to_string(app.diagnostics().auxiliary_enabled(i)) +
                ",\"choices\":[";
        const auto last = fw::features::x9e && i >= 10 ? coretx::InputMode::pot_detent
                                                       : coretx::InputMode::six_position;
        for (unsigned mode{0}; mode <= static_cast<unsigned>(last); ++mode) {
            if (mode != 0) {
                json += ',';
            }
            json += std::to_string(mode);
        }
        if ((fw::features::bluetooth && i >= 6) || setup.modes[i] == coretx::InputMode::bluetooth) {
            json += ",6";
        }
        json += "]}";
    }
    json += "],\"digital\":[";
    for (std::size_t i{0}; i < coretx::digital_input_count; ++i) {
        if (i != 0) {
            json += ',';
        }
        json += "{\"name\":";
        coretx::web::editor_detail::quote(json, fw::switch_names[coretx::auxiliary_count + i]);
        json +=
            ",\"available\":" + std::to_string(i < fw::input_profile.digital_slots) +
            ",\"mode\":" + std::to_string(static_cast<unsigned>(setup.digital_mode(i))) +
            ",\"pair\":" + std::to_string(!fw::virtual_i6 && coretx::digital_three_position(i)) +
            "}";
    }
    json += "]}";
    return json.c_str();
}
std::int32_t* sim_hardware_buffer() { return hardware.buffer.data(); }
const char* sim_hardware_error() { return hardware.error ? hardware.error : ""; }
int sim_hardware_apply(const std::uint32_t token, const int length) {
    hardware.error = nullptr;
    hardware.refresh();
    if (token != hardware.token) {
        return hardware.fail(translate("Eingangskonfiguration geaendert. Bitte neu laden.",
                                       "Input configuration changed. Please reload."));
    }
    if (!app.input_setup_ready() || model_editor.active()) {
        return hardware.fail(translate(
            "HF ausschalten, Menues und Modell-Entwurf schliessen und Speichern abwarten.",
            "Turn RF off, close menus and model drafts, and wait for storage."));
    }
    if (length != static_cast<int>(hardware.buffer.size())) {
        return hardware.fail(coretx::ui::tr::bad_request);
    }
    const auto& values = hardware.buffer;
    auto setup = app.diagnostics().input_setup();
    const auto original = setup;
    if (values[0] < 0 || values[0] > 1 || values[1] < 0 || values[1] > 1 ||
        (!fw::features::extended_inputs && values[0] != static_cast<int>(setup.extra_analog))) {
        return hardware.fail(coretx::ui::tr::bad_request);
    }
    setup.extra_analog = values[0] != 0;
    setup.external_module = values[1] != 0;
    if constexpr (fw::features::crsf) {
        if (values.back() < 0 || values.back() >= static_cast<int>(fw::crsf_selectable_baudrates)) {
            return hardware.fail(coretx::ui::tr::bad_request);
        }
        setup.crsf_baud = static_cast<std::uint8_t>(values.back());
    }
    for (std::size_t i{0}; i < coretx::auxiliary_count; ++i) {
        const auto mode = values[2 + i];
        if (mode < 0 || mode > static_cast<int>(coretx::InputMode::bluetooth) ||
            (i >= 6 + extra_analog_count && mode != static_cast<int>(setup.modes[i])) ||
            (mode == static_cast<int>(coretx::InputMode::bluetooth) &&
             (!fw::features::bluetooth || i < 6) && mode != static_cast<int>(setup.modes[i]))) {
            return hardware.fail(coretx::ui::tr::bad_request);
        }
        setup.modes[i] = static_cast<coretx::InputMode>(mode);
    }
    for (std::size_t i{0}; i < coretx::digital_input_count; ++i) {
        const auto mode = values[2 + coretx::auxiliary_count + i];
        const auto max_mode = fw::virtual_i6 ? coretx::DigitalInputMode::two_position
                            : fw::features::x9e ? coretx::DigitalInputMode::momentary
                                                : coretx::DigitalInputMode::three_position;
        if (mode < 0 || mode > static_cast<int>(max_mode) ||
            (((!fw::features::extended_inputs && !fw::features::x9e && !fw::virtual_i6) ||
              i >= fw::input_profile.digital_slots ||
              (setup.external_module && fw::input_profile.external_module_input(i))) &&
             mode != static_cast<int>(original.digital_mode(i)))) {
            return hardware.fail(coretx::ui::tr::bad_request);
        }
        setup.set_digital_mode(i, static_cast<coretx::DigitalInputMode>(mode));
    }
    if (const auto error = app.apply_input_setup(setup)) {
        return hardware.fail(error);
    }
    hardware.refresh();
    return 0;
}
int sim_set_auxiliary(const int index, const int raw) {
    if (index < 0 || index >= static_cast<int>(6 + extra_analog_count) || raw < 0 || raw > 4095) {
        return hardware.fail(coretx::ui::tr::bad_request);
    }
    const auto i = static_cast<std::size_t>(index);
    io.adc[i < 4   ? fw::switch_indices[i]
           : i < 6 ? fw::analog_indices[i]
                   : fw::battery_index + 1 + i - 6] = static_cast<std::uint16_t>(raw);
    return 0;
}
const char* sim_editor_state() { return model_editor.state(app); }
const char* sim_editor_snapshot() { return model_editor.snapshot(app); }
const char* sim_editor_error() { return model_editor.error(); }
int sim_editor_begin() { return model_editor.begin(app); }
EMSCRIPTEN_KEEPALIVE int sim_editor_live_begin() {
    return model_editor.begin_live(app, io.model_transfer);
}
EMSCRIPTEN_KEEPALIVE int sim_editor_live_export(const std::uint32_t token) {
    return model_editor.export_live(app, token, io.model_transfer);
}
EMSCRIPTEN_KEEPALIVE void sim_editor_live_end() { model_editor.reset(); }
EMSCRIPTEN_KEEPALIVE int sim_editor_live_radio(const std::uint32_t token, const int output,
                                              const int mode, const int receiver_output) {
    return model_editor.set_live_radio(app, token, output, mode, receiver_output);
}
EMSCRIPTEN_KEEPALIVE int sim_editor_multiswitch_target(const std::uint32_t token, const int page,
                                                     const int button, const int address,
                                                     const int output, const int momentary) {
    return model_editor.set_multiswitch_target(app, token, page, button, address, output,
                                               momentary);
}
EMSCRIPTEN_KEEPALIVE int sim_editor_multiswitch_detail(const std::uint32_t token, const int page,
                                                     const int button, const int value,
                                                     const int length) {
    const auto size = length < 0 ? text.buffer.size()
                                 : std::min(static_cast<std::size_t>(length), text.buffer.size());
    return model_editor.set_multiswitch_detail(
        app, token, page, button, value,
        length == -1 ? std::nullopt
                     : std::optional{std::string_view{text.buffer.data(), size}});
}
int sim_model_review() { return app.model_review_required() ? 1 : 0; }
int sim_editor_review(const std::uint32_t token, const std::uint32_t stamp) {
    return model_editor.confirm_review(app, token, stamp);
}
int sim_editor_set(const std::uint32_t token, const int section, const int row, const int field,
                   const double value) {
    return model_editor.set(app, token, section, row, field, value);
}
#if CORETX_HAS_OUTPUT_NAMES
EMSCRIPTEN_KEEPALIVE int sim_editor_output_name(const std::uint32_t token, const int row,
                                               const int length) {
    const auto size = length < 0 ? text.buffer.size()
                                 : std::min(static_cast<std::size_t>(length), text.buffer.size());
    return model_editor.set_output_name(app, token, row, {text.buffer.data(), size});
}
EMSCRIPTEN_KEEPALIVE int sim_editor_output_dashboard(const std::uint32_t token, const int enabled) {
    return model_editor.set_output_dashboard(app, token, enabled != 0);
}
#endif
EMSCRIPTEN_KEEPALIVE int sim_editor_switch_label(const std::uint32_t token,
                                                const std::uint32_t stamp, const int index,
                                                const int length) {
    if (length < 0 || static_cast<std::size_t>(length) > text.buffer.size()) return -1;
    return model_editor.set_switch_label(app, token, stamp, index,
                                         {text.buffer.data(), static_cast<std::size_t>(length)});
}
int sim_editor_action(const std::uint32_t token, const int section, const int row,
                      const int action) {
    return model_editor.action(app, token, section, row, action);
}
int sim_editor_apply(const std::uint32_t token) { return model_editor.apply(app, token); }
int sim_editor_discard(const std::uint32_t token) { return model_editor.discard(token); }
std::int32_t* sim_template_buffer() { return template_buffer.data(); }
int sim_template_capacity() { return static_cast<int>(template_buffer.size()); }
int sim_template_export() { return model_editor.export_template(app, template_buffer); }
int sim_template_load(const std::uint32_t token, const std::uint32_t stamp, const int length) {
    if (length < 0 || static_cast<std::size_t>(length) > template_buffer.size()) {
        return model_editor.load_template(app, token, stamp, {});
    }
    return model_editor.load_template(
        app, token, stamp, std::span{template_buffer}.first(static_cast<std::size_t>(length)));
}

void sim_init() {
    bind_history_text.fill('\0');
    live_bind_text.fill('\0');
    fw::elrs_bind_transport = {};
    live_bind_slot = -1;
    model_editor.reset();
    hardware.advance();
    hardware.error = nullptr;
    io.serial_baud = 0;
    io.web_crsf_config = false;
    io.serial_link = 0;
    External::power_off();
    External::telemetry() = {};
    if constexpr (External::multi) {
        fw::power_off_crsf_modules<fw::ActiveCrsfModules<Board>>();
        External::discovery() = {};
        ExternalLink<1>::discovery() = {};
        ExternalLink<2>::discovery() = {};
        ExternalLink<1>::telemetry() = {};
        ExternalLink<2>::telemetry() = {};
    }
    io.adc.fill(2048);
    for (const auto index : fw::switch_indices) {
        io.adc[index] = 0;
    }
    io.adc[fw::battery_index] = 3200;
    io.now = 0;
    io.touch_polled = 0;
    io.repeat_key = 0;
    io.repeat_started = io.repeated_at = 0;
    io.keys.fill(false);
    io.long_started.fill(0);
    io.long_sent.fill(false);
    io.trims = io.digital = io.rear = 0;
    io.x9e_contacts = 0;
    io.event_read = io.event_write = 0;
    io.touch_read = io.touch_write = 0;
    io.contact = {};
    io.crsf = {};
    io.memory_error = {};
    io.extended = io.display_busy = false;
    io.started = true;
    io.lcd.fill(0);
    channels.fill(0);
    bridge_error = nullptr;
    if (std::all_of(io.eeprom.begin(), io.eeprom.end(), [](auto byte) { return byte == 0xFF; }) &&
        !defaults()) {
        bridge_error = translate("Simulator-Werkseinstellungen konnten nicht kodiert werden.",
                                 "Simulator defaults could not be encoded.");
    }
    std::destroy_at(&app);
    std::construct_at(&app);
    (void)app.initialize();
    text.id = 0;
    text.label.clear();
    text.value.clear();
    text.characters.clear();
    text.limit = 0;
    text.scalar = {};
    text.error = nullptr;
    if (++text.token == 0) {
        ++text.token;
    }
}
int sim_step(int elapsed_ms) {
    if (io.started && !bridge_error) {
        for (int ms{0}; ms < std::clamp(elapsed_ms, 0, 100); ++ms) {
            io.now += 1000;
            (void)app.service(TimestampUs{io.now});
            model_editor.service(app);
            refresh_text();
        }
        if ((sim_status() & 4) != 0) {
            channels = app.diagnostics().evaluation().frame.channels;
        } else {
            channels.fill(0);
        }
        refresh_text();
    }
    return sim_status();
}
std::uint32_t sim_text_token() {
    refresh_text();
    return text.id == 0 ? 0 : text.token;
}
const char* sim_text_label() { return text.label.c_str(); }
const char* sim_text_value() { return text.value.c_str(); }
const char* sim_text_characters() { return text.characters.c_str(); }
int sim_text_limit() { return static_cast<int>(text.limit); }
char* sim_text_buffer() { return text.buffer.data(); }
const char* sim_text_error() { return text.error ? coretx::web::localize_error(text.error) : ""; }
std::uint32_t sim_input_token() {
    refresh_text();
    return text.id == 0 && text.scalar.id == 0 ? 0 : text.token;
}
int sim_input_kind() {
    return text.id != 0 ? 1 : text.scalar.id != 0 ? 1 + static_cast<int>(text.scalar.kind) : 0;
}
const char* sim_input_label() {
    return text.id != 0 ? text.label.c_str() : text.scalar.label.c_str();
}
const char* sim_value_unit() { return text.scalar.unit.c_str(); }
double sim_value_current() { return static_cast<double>(text.scalar.value); }
double sim_value_minimum() { return static_cast<double>(text.scalar.minimum); }
double sim_value_maximum() { return static_cast<double>(text.scalar.maximum); }
double sim_value_step() { return static_cast<double>(text.scalar.step); }
int sim_value_decimals() { return text.scalar.decimals; }
int sim_value_option_count() { return static_cast<int>(text.scalar.options.size()); }
const char* sim_value_option_label(const int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= text.scalar.options.size()) {
        text.error = translate("Ungueltige Auswahloption.", "Invalid selection option.");
        return "";
    }
    return text.scalar.options[static_cast<std::size_t>(index)].label.c_str();
}
double sim_value_option_value(const int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= text.scalar.options.size()) {
        text.error = translate("Ungueltige Auswahloption.", "Invalid selection option.");
        return std::numeric_limits<double>::quiet_NaN();
    }
    return static_cast<double>(text.scalar.options[static_cast<std::size_t>(index)].value);
}
int sim_value_submit(const std::uint32_t token, const double value) {
    refresh_text();
    text.error = nullptr;
    if (text.scalar.id == 0 || token != text.token) {
        text.error = translate("Feld wurde gewechselt. Eingabe verworfen.",
                               "Field changed. Input discarded.");
        return -1;
    }
    if (!std::isfinite(value) || std::trunc(value) != value ||
        value < static_cast<double>(std::numeric_limits<std::int32_t>::min()) ||
        value > static_cast<double>(std::numeric_limits<std::uint32_t>::max())) {
        text.error = translate("Ungueltiger Zahlenwert.", "Invalid number.");
        return -1;
    }
    text.error = app.submit_value(static_cast<std::int64_t>(value));
    refresh_text();
    return text.error ? -1 : 0;
}
int sim_text_submit(const std::uint32_t token, const int size) {
    refresh_text();
    text.error = nullptr;
    if ((text.id == 0) || (token != text.token)) {
        text.error = translate("Textfeld wurde gewechselt. Eingabe verworfen.",
                               "Text field changed. Input discarded.");
        return -1;
    }
    if ((size < 0) || (static_cast<std::size_t>(size) >= text.buffer.size())) {
        text.error = translate("Text ist zu lang.", "Text is too long.");
        return -1;
    }
    text.error = app.submit_text({text.buffer.data(), static_cast<std::size_t>(size)});
    refresh_text();
    return text.error ? -1 : 0;
}
std::uint8_t* sim_crsf_buffer() { return io.serial.data(); }
EMSCRIPTEN_KEEPALIVE int sim_crsf_select(int link) {
    if (io.serial_baud || link < 0 || link >= (External::multi ? 3 : 1)) return -1;
    io.serial_link = link;
    return 0;
}
int sim_crsf_connect(int baudrate) {
    if (baudrate != 0 &&
        std::none_of(fw::crsf_baudrates.begin(), fw::crsf_baudrates.end(), [baudrate](auto baud) {
            return baud.rate == static_cast<unsigned>(baudrate);
        })) {
        return -1;
    }
    io.serial_baud = static_cast<std::uint32_t>(baudrate);
    io.web_crsf_config = false;
    serial_module([]<typename Module> {
        Module::disconnect();
        Module::telemetry().reset_counters();
    });
    live_bind_text.fill('\0');
    fw::elrs_bind_transport = {};
    live_bind_slot = -1;
    return 0;
}
EMSCRIPTEN_KEEPALIVE void sim_crsf_web_config(int enabled) {
    const bool active = enabled != 0 && io.serial_baud != 0;
    if (io.web_crsf_config == active) return;
    io.web_crsf_config = active;
    if (active) serial_module([]<typename Module> { Module::disconnect_config(); });
}
int sim_crsf_receive(int size) {
    if (size < 0 || static_cast<std::size_t>(size) > io.serial.size()) {
        return -1;
    }
    if (io.serial_baud && sim_output() == 2) {
        serial_module([&]<typename Module> {
            Module::receive(std::span{io.serial}.first(static_cast<std::size_t>(size)));
        });
    }
    return 0;
}
EMSCRIPTEN_KEEPALIVE int sim_live_bind_ready() {
   if (fw::features::minimal_sender_ui || !io.serial_baud || io.web_crsf_config || sim_output() != 2 ||
       (sim_status() & (4 | 8 | 16 | 32 | 64)) != 4) return 0;
   return serial_module([]<typename Module> {
       if (!Module::active_ || !Module::valid_) return 0;
       const auto& telemetry = Module::telemetry();
       return telemetry.fresh(TimestampUs{io.now}) && telemetry.link().quality ? 2 : 1;
   });
}
int sim_crsf_transmit(int channels_due) {
   if (fw::elrs_bind_transport.busy()) {
       const auto ready = sim_live_bind_ready();
       if (ready == 0 || live_bind_slot != static_cast<int>(app.models().active()) ||
           (ready != 2 && fw::elrs_bind_transport.starting_receiver_operation())) {
           serial_module([]<typename Module> {
               fw::elrs_bind_transport.transport_lost(&Module::config());
           });
       } else {
           fw::elrs_bind_transport.service(TimestampUs{io.now});
       }
   }
   if (sim_output() != 2 || (sim_status() & 4) == 0) {
        return 0;
    }
    return serial_module([&]<typename Module> { return Module::transmit(channels_due != 0); });
}
std::uint32_t sim_crsf_received_frames() {
    return serial_module([]<typename Module> { return Module::telemetry().frames(); });
}
std::uint32_t sim_crsf_receive_errors() {
    return serial_module([]<typename Module> {
        return Module::telemetry().crc_errors() + Module::telemetry().framing_errors();
    });
}
// Analog indices: sticks 0..3, VRA/VRB 4..5, then the additional inputs VRC.. of the board.
int sim_analog_count() { return static_cast<int>(6 + extra_analog_count); }
void sim_set_analog(int index, int raw) {
    if ((index < 0) || (index >= sim_analog_count()) || (raw < 0) || (raw > 4095)) {
        return;
    }
    const auto analog = static_cast<std::size_t>(index);
    io.adc[analog < 4   ? analog
           : analog < 6 ? analog + 2
                        : fw::battery_index + 1 + (analog - 6)] = static_cast<std::uint16_t>(raw);
}
void sim_set_switch(int index, int position) {
    if ((index < 0) || (index >= (fw::features::x9e ? 4 + static_cast<int>(coretx::digital_input_count) : 16)) ||
        (position < 0) || (position > 2)) {
        return;
    }
    if (index < 4) {
        io.adc[fw::switch_indices[static_cast<std::size_t>(index)]] =
            static_cast<std::uint16_t>(position == 0   ? 0
                                       : position == 1 ? 2048
                                                       : 4095);
    } else if constexpr (fw::features::x9e) {
        const auto input = static_cast<std::size_t>(index - 4);
        const auto shift = 2U * input;
        const auto mode = app.diagnostics().digital_mode(input);
        const auto contacts = position == 2 ? 1U
                            : position == 0 && mode == coretx::DigitalInputMode::three_position ? 2U
                                                                                              : 0U;
        io.x9e_contacts = static_cast<fw::Diagnostics::DigitalContacts>(
            (io.x9e_contacts & ~(3U << shift)) | (contacts << shift));
    } else if (index < 9) {
        const auto bit = static_cast<std::uint8_t>(1U << (index - 4));
        io.digital = static_cast<std::uint8_t>((io.digital & ~bit) | (position == 2 ? bit : 0));
    } else if (index >= 14) {
        const auto bit = static_cast<std::uint8_t>(1U << (index - 14));
        io.rear = static_cast<std::uint8_t>((io.rear & ~bit) | (position == 2 ? bit : 0));
    }
}
int sim_digital_inputs() {
    const auto& diagnostics = app.diagnostics();
    int result{};
    for (std::size_t i{0}; i < coretx::digital_input_count; ++i) {
        if (diagnostics.digital_enabled(i)) {
            result |= static_cast<int>(diagnostics.input_setup().digital_mode(i)) << (2 * i);
        }
    }
    return result;
}
void sim_key(int key, int down) {
    if constexpr (fw::features::i6s) {
        return;
    }
    if constexpr (fw::features::x9e) {
        if (key >= 3 && key <= 6) {
            io.keys[static_cast<std::size_t>(key)] = down != 0;
            return;
        }
    } else if constexpr (fw::features::t12 || fw::virtual_i6) {
        if (key >= 1 && key <= 6) {
            io.keys[static_cast<std::size_t>(key)] = down != 0;
        }
        return;
    }
    if ((key != 1) && (key != 2) && (key != 5) && (key != 6)) {
        return;
    }
    const auto index = static_cast<std::size_t>(key);
    if ((down != 0) == io.keys[index]) {
        return;
    }
    if (key <= 2) {
        if (down) {
            queue(key == 1 ? fw::Key::up : fw::Key::down);
            io.repeat_key = key;
            io.repeat_started = io.repeated_at = io.now;
        }
    } else {
        const auto long_index = index - 5;
        if (down) {
            io.long_started[long_index] = io.now;
            io.long_sent[long_index] = false;
        } else if (!io.long_sent[long_index]) {
            queue(key == 5 ? fw::Key::ok : fw::Key::cancel);
        }
    }
    io.keys[index] = down != 0;
}
void sim_trim(int button, int down) {
    if ((button < 0) || (button >= 8)) {
        return;
    }
    const auto bit = static_cast<std::uint8_t>(1U << button);
    io.trims = static_cast<std::uint8_t>((io.trims & ~bit) | (down ? bit : 0));
}
void sim_touch(int x, int y, int down) {
    const auto next = (io.touch_write + 1) % io.touch_events.size();
    if (next == io.touch_read) {
        bridge_error = translate("Sender-Touch-Ereignispuffer uebergelaufen.",
                                 "Sender touch event queue overflow.");
        return;
    }
    auto& sample = io.touch_events[io.touch_write];
    sample = {};
    sample.x = static_cast<std::uint8_t>(std::clamp(x, 0, 127));
    sample.y = static_cast<std::uint8_t>(std::clamp(y, 0, 63));
    sample.contacts = down < 0 ? 2 : down ? 1 : 0;
    sample.position_valid = true;
    io.touch_write = next;
    if (down < 0) {
        sim_touch(x, y, 0);
    }
}
std::uint8_t* sim_eeprom() { return io.eeprom.data(); }
EMSCRIPTEN_KEEPALIVE int sim_bind_history_capacity() {
    return fw::features::minimal_sender_ui ? 0 : BindHistory::capacity;
}
EMSCRIPTEN_KEEPALIVE char* sim_bind_history_buffer() { return bind_history_text.data(); }
EMSCRIPTEN_KEEPALIVE int sim_bind_history_count() {
    BindHistory history{};
    return load_bind_history(history) ? history.count() : -1;
}
EMSCRIPTEN_KEEPALIVE int sim_bind_history_read(const int index) {
    bind_history_text.fill('\0');
    BindHistory history{};
    if (!load_bind_history(history) || index < 0 || index >= history.count()) return -1;
    const auto entry = static_cast<std::uint8_t>(index);
    if (!history.read(entry, bind_history_text) &&
        (!settle_bind_history(history) || !history.read(entry, bind_history_text))) return -1;
    return static_cast<int>(std::char_traits<char>::length(bind_history_text.data()));
}
EMSCRIPTEN_KEEPALIVE int sim_bind_history_write(const int index, const int length) {
    BindHistory history{};
    bool queued{};
    if (length > 0 && static_cast<std::size_t>(length) <= BindHistory::max_length &&
        load_bind_history(history) && index >= -1 && index < history.count()) {
        const std::string_view text{bind_history_text.data(), static_cast<std::size_t>(length)};
        if (std::ranges::all_of(text, [](char ch) { return ch >= ' ' && ch <= '~'; })) {
            queued = index < 0 ? history.add(text)
                               : history.replace(static_cast<std::uint8_t>(index), text);
        }
    }
    bind_history_text.fill('\0');
    return queued && settle_bind_history(history) ? 0 : -1;
}
EMSCRIPTEN_KEEPALIVE int sim_bind_history_delete(const int index) {
    BindHistory history{};
    if (!load_bind_history(history) || index < -1 || index >= history.count()) return -1;
    const bool queued = index < 0 ? history.clear() : history.remove(static_cast<std::uint8_t>(index));
    return queued && settle_bind_history(history) ? 0 : -1;
}
EMSCRIPTEN_KEEPALIVE char* sim_live_bind_buffer() { return live_bind_text.data(); }
EMSCRIPTEN_KEEPALIVE int sim_live_bind_start(int action, int target, int length) {
    using Transport = fw::ElrsBindTransport;
    using Target = Transport::Target;
    auto& bind = fw::elrs_bind_transport;
    const int ready = sim_live_bind_ready();
    int result = -1;
    if (ready && !bind.busy() && target >= 0 && target <= 2 && action >= 0 && action <= 3 &&
        (action != 0 || target == 0)) {
        result = target && ready != 2 ? -2 : serial_module([&]<typename Module> {
            const auto endpoint = &Module::config();
            const auto device = static_cast<Target>(target);
            if (action == 0) return bind.bind_tx(endpoint) ? 0 : -1;
            if (action == 1) return bind.read_uid(endpoint, device) ? 0 : -1;
            if (length <= 0 || static_cast<std::size_t>(length) > live_bind_text.size()) return -3;
            const std::string_view value{live_bind_text.data(), static_cast<std::size_t>(length)};
            if (action == 2) {
                if (!std::ranges::all_of(value, [](char ch) { return ch >= ' ' && ch <= '~'; })) return -3;
                return bind.write_phrase(endpoint, device, value) ? 0 : -1;
            }
            Transport::Uid uid{};
            if (!Transport::parse_uid(value, uid)) return -3;
            return bind.write_uid(endpoint, device, uid) ? 0 : -1;
        });
    }
    live_bind_text.fill('\0');
    if (result == 0) live_bind_slot = static_cast<int>(app.models().active());
    return result;
}
EMSCRIPTEN_KEEPALIVE int sim_live_bind_status(int target) {
    if (target < 0 || target > 2) return -1;
    const auto device = static_cast<fw::ElrsBindTarget>(target);
    auto& bind = fw::elrs_bind_transport;
    return static_cast<int>(bind.status(device)) | (bind.write_transmitted(device) ? 16 : 0);
}
EMSCRIPTEN_KEEPALIVE int sim_live_bind_uid(int target) {
    live_bind_text.fill('\0');
    if (target < 0 || target > 1) return 0;
    const auto uid = fw::elrs_bind_transport.uid(static_cast<fw::ElrsBindTarget>(target));
    if (!uid) return 0;
    std::copy(uid->begin(), uid->end(), reinterpret_cast<std::uint8_t*>(live_bind_text.data()));
    return static_cast<int>(uid->size());
}
EMSCRIPTEN_KEEPALIVE void sim_live_bind_cancel() { fw::elrs_bind_transport.cancel(); }
#if defined(CORETX_LEGACY_RADIO) && CORETX_LEGACY_RADIO
EMSCRIPTEN_KEEPALIVE int sim_i6_upgrade_eeprom() {
    namespace models = fw::models;
    const auto marker = std::span{io.eeprom}.subspan(fw::model_migration::address, fw::model_migration::Record{}.size());
    if (!std::ranges::all_of(marker, [](std::uint8_t byte) { return byte == 0xFF; })) return 0;
    auto target = io.eeprom;
    models::Data data{models::empty_model};
    models::Record record{};
    bool changed{};
    for (std::size_t slot{}; slot < models::count; ++slot) {
        for (std::size_t bank{}; bank < 2; ++bank) {
            const auto bytes = std::span{target}.subspan(models::bank_address(slot, bank), models::record_size);
            coretx::storage::detail::Reader header{bytes};
            std::uint32_t magic{};
            header.word(magic);
            if (magic != models::magic || header.byte() != models::original_i6_legacy_format) continue;
            coretx::afhds2a::TxId transmitter{};
            header.position = 12;
            header.word(transmitter.value);
            std::ranges::copy(bytes, record.begin());
            models::Info info{};
            if (models::decode<true>(record, slot, transmitter, data, info) != 1) continue;
            if (!models::encode(data, slot, info.present, info.generation, record))
                return hardware.fail(translate("FS-i6-Modell konnte nicht konvertiert werden.",
                                               "Could not convert FS-i6 model."));
            std::ranges::copy(record, bytes.begin());
            changed = true;
        }
    }
    if (changed) io.eeprom = target;
    return changed;
}
#endif
#if defined(CORETX_X9E) && CORETX_X9E
EMSCRIPTEN_KEEPALIVE int sim_x9e_upgrade_eeprom() {
    namespace models = fw::models;
    bool old_models{};
    for (std::size_t slot{}; slot < models::count; ++slot) {
        for (std::size_t bank{}; bank < 2; ++bank) {
            coretx::storage::detail::Reader header{io.eeprom, models::bank_address(slot, bank)};
            std::uint32_t magic{};
            header.word(magic);
            const auto version = header.byte();
            old_models |= magic == models::magic && version >= 17 &&
                          version < models::format_version;
        }
    }
    if (!old_models) return 0;
    decltype(io.eeprom) target{};
    if (const auto error = coretx::x9e::convert_models(io.eeprom, target)) {
        return hardware.fail(error);
    }
    io.eeprom = target;
    return 1;
}
#endif
std::uint32_t sim_revision() { return io.revision; }
int sim_busy() { return !io.started || app.storage_pending(); }
std::uint8_t* sim_model_buffer() { return io.model_transfer.data(); }
int sim_model_slot() { return io.started ? static_cast<int>(app.models().active()) : -1; }
int sim_model_export() {
    return io.started && app.export_active_model(app.models().active(), io.model_transfer) ? 0 : -1;
}
bool sim_default_elrs_arming(const coretx::Model& model) {
    const auto& arming = model.elrs_arming;
    return !arming.switch_mode && !arming.condition.enabled() && arming.condition.index() == 0 &&
           arming.condition.position() == coretx::SwitchPosition::up && !arming.condition.inverted();
}
EMSCRIPTEN_KEEPALIVE int sim_model_convert_i6_standard(const int allow_label_loss,
                                                       const int target_version) {
    return [&]<bool Labels = fw::features::i6_switch_labels> {
        if constexpr (fw::models::receiver_output_layout && !fw::features::minimal_sender_ui) {
            namespace models = fw::models;
            auto& record = io.model_transfer;
            const auto slot = record[5];
            if (slot >= models::count) return -1;
            coretx::storage::detail::Reader header{record, 12};
            coretx::afhds2a::TxId transmitter{};
            header.word(transmitter.value);
            models::Data data{models::empty_model};
            models::Info info{};
            if (models::decode(record, slot, transmitter, data, info) != 1 || !info.present) {
                return -1;
            }
            const auto target = target_version == 0 ? models::pre_switch_labels_format : target_version;
            if (target < models::flysky_elrs_arming_format &&
                !sim_default_elrs_arming(data.model)) return -6;
            if (target < models::receiver_output_format &&
                data.radio.receiver_output == coretx::afhds2a::ReceiverOutput::sbus) return -4;
            if (target < models::elrs_bind_format && data.model.elrs_bind_dashboard) return -5;
            if (target == models::pre_switch_labels_format || target == models::receiver_output_format ||
                target == models::flysky_elrs_bind_format) {
                if (!allow_label_loss && data.model.has_switch_label_settings()) return -2;
                if constexpr (Labels) data.model.switch_labels = {};
                if (target == models::pre_switch_labels_format) {
                    return models::encode_native<false, Labels, models::pre_switch_labels_format>(
                        data, slot, true, info.generation, record) ? 0 : -1;
                }
                if (target == models::receiver_output_format) {
                    return models::encode_native<false, Labels, models::receiver_output_format>(
                        data, slot, true, info.generation, record) ? 0 : -1;
                }
                return models::encode_native<false, Labels, models::flysky_elrs_bind_format>(
                    data, slot, true, info.generation, record) ? 0 : -1;
            }
            if constexpr (Labels) {
                if (target == models::pre_elrs_bind_format) {
                    return models::encode_native<false, false, models::pre_elrs_bind_format>(
                        data, slot, true, info.generation, record) ? 0 : -1;
                }
                if (target == models::flysky_elrs_bind_format + 1) {
                    return models::encode_native<false, false, models::flysky_elrs_bind_format + 1>(
                        data, slot, true, info.generation, record) ? 0 : -1;
                }
                if (target == models::flysky_elrs_arming_format) {
                    if (!allow_label_loss && data.model.has_switch_label_settings()) return -2;
                    data.model.switch_labels = {};
                    return models::encode_native<false, Labels, models::flysky_elrs_arming_format>(
                        data, slot, true, info.generation, record) ? 0 : -1;
                }
            }
            return -1;
        } else {
            return -1;
        }
    }();
}
int sim_model_import() {
    if constexpr (fw::features::output_names || fw::models::receiver_output_layout) {
        namespace models = fw::models;
        auto& record = io.model_transfer;
        if (record[4] >= (fw::features::x9e ? models::channel_blocks_format_version
                                           : models::pre_switch_labels_format) &&
            record[4] < models::format_version) {
            coretx::storage::detail::Reader header{record, 12};
            coretx::afhds2a::TxId transmitter{};
            header.word(transmitter.value);
            models::Data data{models::empty_model};
            models::Info info{};
            const auto slot = record[5];
            if (slot >= models::count ||
                models::decode<true>(record, slot, transmitter, data, info) != 1 ||
                !info.present || !models::encode(data, slot, true, info.generation, record)) {
                return -1;
            }
        }
    }
    return io.started && app.import_active_model(app.models().active(), io.model_transfer) ? 0 : -1;
}
EMSCRIPTEN_KEEPALIVE int sim_model_convert_i6(const int to_sender, const int target_version) {
    namespace models = fw::models;
    if constexpr (!fw::models::receiver_output_layout) {
        return -1;
    } else {
        auto& record = io.model_transfer;
        const auto slot = record[5];
        if ((to_sender && record[4] != fw::models::format_version) || slot >= fw::models::count) {
            return -1;
        }
        coretx::storage::detail::Reader header{record};
        header.position = 12;
        coretx::afhds2a::TxId transmitter{};
        header.word(transmitter.value);
        fw::models::Data data{fw::models::empty_model};
        fw::models::Info info{};
        const auto result = to_sender ? fw::models::decode(record, slot, transmitter, data, info)
                                      : fw::models::decode<true, false, true>(record, slot, transmitter, data, info);
        if (result != 1 || !info.present) {
            return -1;
        }
        if (to_sender) {
            if (data.model.elrs_bind_dashboard) return -5;
            const auto target = target_version == 0 ? models::original_i6_legacy_format : target_version;
            if (target != models::original_i6_arming_format &&
                target != models::original_i6_telemetry_format &&
                !sim_default_elrs_arming(data.model)) return -6;
            if ((target == models::original_i6_arming_format ||
                 target == models::original_i6_telemetry_format) &&
                data.model.elrs_arming.condition.index() != coretx::dashboard_switch_index &&
                data.model.elrs_arming.condition.index() >=
                    coretx::switch_count + coretx::legacy_logical_switch_count) return -6;
            if (target == models::original_i6_legacy_format &&
                data.radio.receiver_output == coretx::afhds2a::ReceiverOutput::sbus) {
                return -4;
            }
            if (target != models::original_i6_telemetry_format &&
                data.model.telemetry_dashboard != coretx::telemetry::DashboardSettings{}) {
                return -2;
            }
            if (data.model.has_switch_label_settings()) {
                return -3;
            }
            if (target == models::original_i6_legacy_format) {
                return fw::models::encode_native<true, false, models::original_i6_legacy_format, true>(
                    data, slot, true, info.generation, record) ? 0 : -1;
            }
            if (target == models::original_i6_receiver_output_format) {
                return fw::models::encode_native<true, false, models::original_i6_receiver_output_format, true>(
                    data, slot, true, info.generation, record) ? 0 : -1;
            }
            if (target == models::original_i6_arming_format) {
                return fw::models::encode_native<true, false, models::original_i6_arming_format, true>(
                    data, slot, true, info.generation, record) ? 0 : -1;
            }
            if (target == models::original_i6_telemetry_format) {
                if (std::ranges::any_of(std::span{data.model.telemetry_dashboard.pins}.subspan(
                        coretx::telemetry::legacy_dashboard_pin_capacity),
                        [](const auto pin) { return pin != 0; })) return -2;
                return fw::models::encode_native<true, false, models::original_i6_telemetry_format, true>(
                    data, slot, true, info.generation, record) ? 0 : -1;
            }
            return -1;
        }
        return fw::models::encode(data, slot, true, info.generation, record) ? 0 : -1;
    }
}
int sim_status() {
    if (!io.started) {
        return 0;
    }
    const bool fatal = bridge_error || app.state() == fw::ApplicationState::fatal;
    const bool valid = !fatal && app.models().editable() && app.diagnostics().output_valid() &&
                       app.state() == fw::ApplicationState::running;
    return (app.models().loaded() ? 1 : 0) | (app.models().editable() ? 2 : 0) | (valid ? 4 : 0) |
           (sim_busy() ? 8 : 0) | (app.models().recovery_required() ? 16 : 0) |
           (app.state() == fw::ApplicationState::powered_off ? 32 : 0) | (fatal ? 64 : 0);
}
const std::uint8_t* sim_lcd() { return io.lcd.data(); }
const std::int16_t* sim_channels() { return channels.data(); }
const char* sim_error() {
    if (bridge_error) {
        return bridge_error;
    }
    if (app.state() == fw::ApplicationState::fatal) {
        return translate("Virtuelle Senderanwendung fehlgeschlagen.",
                         "Virtual sender application failed.");
    }
    if (app.models().recovery_required()) {
        return app.models().message();
    }
    if (!app.models().loaded()) {
        return translate("EEPROM wird geladen", "Loading EEPROM");
    }
    if (!app.diagnostics().calibrated()) {
        return translate("Kalibrierung in den Sendereinstellungen erforderlich",
                         "Calibration required in sender settings");
    }
    if (!app.diagnostics().output_valid()) {
        return translate("Ungueltige Geber- oder Modelldaten", "Invalid control or model data");
    }
    return "";
}
int sim_output() { return static_cast<int>(app.output()); }
}
