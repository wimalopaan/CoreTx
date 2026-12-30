// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/bluetooth_control.hpp"
#include "boards/common/crsf_compact_menu.hpp"
#include "boards/common/crsf_modules.hpp"
#include "boards/common/crsf_ui.hpp"
#include "boards/common/dashboard.hpp"
#include "boards/common/driver_types.hpp"
#include "boards/common/elrs_arming.hpp"
#if CORETX_ELRS_BIND_MANAGER
#include "boards/common/elrs_bind_dashboard.hpp"
#endif
#include "boards/common/input_menu.hpp"
#include "boards/common/menu.hpp"
#include "boards/common/model_transfer.hpp"
#include "boards/common/multi_crsf_menu.hpp"
#include "boards/common/output_dashboard.hpp"
#include "boards/common/radio_errors.hpp"
#include "boards/common/physical_input.hpp"
#include "boards/common/storage_set.hpp"
#include "boards/common/telemetry_adapters.hpp"
#include "boards/common/telemetry_dashboard.hpp"

#include <optional>
#include <type_traits>

namespace coretx::firmware {

enum class ApplicationState : std::uint8_t { starting, running, input_error, fatal, powered_off };
enum class ApplicationFailure : std::uint8_t { none, not_initialized, hardware, lcd, stack };

namespace application_detail {
struct X9eTopState {
    x9e::TopStatus status{};
    TimestampUs drawn{};
    std::optional<TimestampUs> save_failed;
    bool loaded{};
    bool saving{};
};
// Keep the optional transfer type dependent so disabled branches need no transfer API.
template <typename> inline constexpr bool model_transfer = features::model_transfer;

template <typename Board> struct BoardPower {
    using Type = void;
};
template <typename Board>
    requires requires { typename Board::Power; }
struct BoardPower<Board> {
    using Type = typename Board::Power;
};
template <typename Board> struct BoardBluetooth {
    using Type = void;
};
template <typename Board>
    requires requires { typename Board::Bluetooth; }
struct BoardBluetooth<Board> {
    using Type = typename Board::Bluetooth;
};
template <std::size_t Links> struct LocalMultiSwitch {
    crsf_ui_detail::MultiSwitchState<Links> multiswitch{};
    constexpr void reset_multiswitch() noexcept { multiswitch = {}; }
};
} // namespace application_detail

template <typename Board, typename Input = PhysicalInput<typename Board::Keys>> class Application {
    using Adc = typename Board::Adc;
    using Display = typename Board::Display;
    using Probe = typename Board::Probe;
    using DashboardProbe = typename decltype([] {
        if constexpr (requires { typename Board::DashboardProbe; }) {
            return std::type_identity<typename Board::DashboardProbe>{};
        } else {
            return std::type_identity<Probe>{};
        }
    }())::type;
    using Memory = typename Board::Memory;
    using Inputs = typename Board::Inputs;
    using ExternalRFModule = typename Board::ExternalRFModule;
    using Radio = typename Board::Radio;
    using InternalRFModule = typename Board::InternalRFModule;
    using CrsfModules = ActiveCrsfModules<Board>;
    inline static constexpr std::size_t crsf_count = std::tuple_size_v<CrsfModules>;
    static_assert(crsf_count <= telemetry::crsf_link_limit,
                  "not enough telemetry sources for the active CRSF links");
    inline static constexpr bool has_second_external_rf = crsf_count > 1;

    template <typename Function>
    static constexpr void for_each_auxiliary_crsf(Function&& function) noexcept {
        [&]<std::size_t... I>(std::index_sequence<I...>) {
            (function.template operator()<
                typename std::tuple_element_t<I + 1, CrsfModules>::Module, I + 1,
                telemetry::crsf_source(static_cast<std::uint8_t>(I + 1)),
                std::tuple_element_t<I + 1, CrsfModules>::enabled,
                std::tuple_element_t<I + 1, CrsfModules>::baud>(), ...);
        }(std::make_index_sequence<(crsf_count > 0 ? crsf_count - 1 : 0)>{});
    }

    template <typename Function>
    static constexpr decltype(auto) with_crsf_discoveries(Function&& function) noexcept {
        typename MultiCrsfMenu<(crsf_count ? crsf_count : 1)>::Discoveries clients{};
        clients[0] = &ExternalRFModule::discovery();
        for_each_auxiliary_crsf([&]<typename Module, std::size_t Index, auto, auto, auto>() {
            clients[Index] = &Module::config();
        });
        return function(clients);
    }
    [[nodiscard]] constexpr bool auxiliary_crsf_enabled() const noexcept {
        bool enabled{};
        for_each_auxiliary_crsf([&]<typename, std::size_t, auto, auto Enabled, auto>() {
            enabled = enabled || (diagnostics_.input_setup().*Enabled);
        });
        return enabled;
    }
    inline static constexpr bool has_internal_rf = !std::is_void_v<InternalRFModule>;
    inline static constexpr bool has_external_rf = !std::is_void_v<ExternalRFModule>;
    inline static constexpr bool minimal_ui = features::minimal_sender_ui && !Input::touch;
    inline static constexpr bool has_telemetry_dashboard =
        features::telemetry_dashboard && (has_internal_rf || has_external_rf);
    inline static constexpr bool has_crsf_sensors =
        has_telemetry_dashboard && has_external_rf && features::crsf_sensor_catalog;
    static_assert(!has_crsf_sensors || crsf_count <= telemetry::crsf_field_link_limit);
    using TelemetryPool = telemetry::FixedPool<(has_internal_rf || has_external_rf)
                                                   ? (has_second_external_rf
                                                          ? std::min(crsf_count * 24, std::size_t{255}) :
                                                      minimal_ui ? (has_internal_rf ? 20 : 6)
                                                                 : has_external_rf ? 24
                                                                                       : telemetry::Pool::capacity)
                                                   : 1>;
    inline static constexpr bool has_crsf_ui = has_external_rf && !minimal_ui;
    inline static constexpr bool has_touch_trace = features::i6s_touch_trace && Input::touch;
    inline static constexpr bool has_i6_uart =
        features::i6_uart_transfer && requires { requires Board::uart_model_transfer; };
    inline static constexpr bool has_usb_live = features::usb_live_model && !has_i6_uart;
    inline static constexpr bool has_multiswitch =
        features::multiswitch &&
        (features::local_multiswitch || has_crsf_ui || (has_external_rf && has_i6_uart));
    inline static constexpr bool has_compact_crsf = minimal_ui && has_i6_uart && requires {
        { ExternalRFModule::config() } -> std::same_as<crsf::config::CompactClient&>;
    };
    inline static constexpr bool paged_lcd = requires { Display::begin_page(); Display::send_page(); };
    struct WebInputState {
        std::uint32_t revision{};
    };
    using Bluetooth = typename application_detail::BoardBluetooth<Board>::Type;
    inline static constexpr bool has_bluetooth =
        features::bluetooth && has_multiswitch && !std::is_void_v<Bluetooth>;
    using Watchdog = typename Board::Watchdog;
    using Power = typename application_detail::BoardPower<Board>::Type;
    inline static constexpr bool has_power = !std::is_void_v<Power> && requires {
        Board::power_button_pressed();
        Board::release_power();
    };

  public:
    [[nodiscard]] constexpr ApplicationState initialize() noexcept {
        state_ = ApplicationState::fatal;
        failure_ = ApplicationFailure::none;
        if constexpr (has_power) {
            power_ = {};
        }
        sampled_at_ = {};
        diagnostics_.invalidate();
        telemetry_ = {};
        if constexpr (has_crsf_sensors) {
            crsf_sensors_.clear();
        }
        dashboard_draw_.reset();
        Board::power_off();
        if constexpr (has_bluetooth) {
            bluetooth_.stop();
        }
        if (Board::initialize() != BoardInitResult::ok) {
            return fail(ApplicationFailure::hardware);
        }
        if (Display::initialize() != LcdError::none) {
            return fail(ApplicationFailure::lcd);
        }
        state_ = Adc::initialize() == AdcError::none ? ApplicationState::starting
                                                     : ApplicationState::input_error;
        input_.initialize();
        if constexpr (!Input::touch) {
            trim_keys_.reset();
        }
        Inputs::initialize();
        if constexpr (requires { typename Board::TopDisplay; }) Board::TopDisplay::initialize();
        if constexpr (features::x9e) {
            top_ = {};
            top_.status.start(Board::now_us());
            top_.drawn = Board::now_us();
        }
        storage_.initialize(Board::transmitter_id());
        model_applied_ = false;
        startup_calibration_checked_ = false;
        recovery_ = Recovery::none;
        if constexpr (features::model_transfer) {
            transfer_ = {};
        }
        recovery_selected_ = 0;
        recovery_drawn_ = false;
        menu_ = {};
        if constexpr (has_crsf_ui) {
            crsf_.reset();
            if constexpr (has_second_external_rf) {
                multi_crsf_menu_ = {};
            }
        } else if constexpr (has_multiswitch) {
            crsf_.reset_multiswitch();
        }
        if constexpr (has_compact_crsf) {
            compact_crsf_.close(ExternalRFModule::config());
        }
        framebuffer_.reset_clip();
        framebuffer_.compact(false);
        framebuffer_.clear();

        if constexpr (paged_lcd) {
            Display::begin_frame();
        } else {
            render();
        }
        drawn_at_ = Board::now_us();
        backlight_activity_ = drawn_at_;
        backlight_on_ = true;
        return state_;
    }
#if defined(CORETX_KL16_FLASH_OPTIMIZATIONS) && CORETX_KL16_FLASH_OPTIMIZATIONS
    // Keep GCC LTO from inlining the service loop into main on the 64 KiB FS-i6.
    [[gnu::noinline]]
#endif
    [[nodiscard]] constexpr ApplicationState service(TimestampUs now) noexcept {
        if ((state_ == ApplicationState::fatal) || (state_ == ApplicationState::powered_off)) {
            return state_;
        }
        if (!Board::stack_intact()) {
            return fail(ApplicationFailure::stack);
        }
        if constexpr (features::x9e) top_.status.tick(now);
        if constexpr (has_power) {
            service_power_button(now);
        }
        if constexpr (!paged_lcd) {
            if (Display::service() != LcdError::none) {
                return fail(ApplicationFailure::lcd);
            }
        }
        if (!Board::stack_intact()) {
            return fail(ApplicationFailure::stack);
        }
        service_storage(now);
        if (storage_.models.recovery_required() &&
            ((recovery_ == Recovery::none) || (recovery_ == Recovery::resetting) ||
             (recovery_ == Recovery::converting))) {
            select_output(RadioOutput::off, now);
            Board::power_off();
            recovery_ = Recovery::choice;
            recovery_selected_ = false;
            request_redraw(now);
        } else if (((recovery_ == Recovery::resetting) || (recovery_ == Recovery::converting)) &&
                   storage_.models.editable()) {
            recovery_ = Recovery::none;
        }
        diagnostics_.allow_logical_commit(!menu_.pending_model_edit());
        diagnostics_.observe_dashboard(dashboard_switch_active());

        // Loading input settings can restart the ADC with a newer initialization timestamp.
        now = Board::now_us();
        sample_inputs(now);
        if constexpr (features::x9e && has_second_external_rf) {
            // Menu work can consume the auxiliary window between channel frames.
            // Poll once before it as well, using the transport's normal timing and freshness guards.
            if (crsf_menu_visible() && output_ == RadioOutput::external && !shutting_down()) {
                service_rf();
            }
        }
        service_keys(now);
        diagnostics_.observe_dashboard(dashboard_switch_active());
#if CORETX_ELRS_BIND_MANAGER
        if constexpr (has_external_rf) {
            if (elrs_bind_page() && !shutting_down() && !model_transfer_active()) {
                bind_dashboard_.engage();
                if (output_ != RadioOutput::external && elrs_bind_transport.busy()) {
                    elrs_bind_transport.cancel();
                }
                elrs_bind_transport.service(now);
                bind_dashboard_.service(storage_.bind_history);
            } else if (bind_dashboard_.engaged()) {
                bind_dashboard_.reset();
            }
        }
#endif
        if constexpr (has_external_rf) {
            sync_crsf_dashboard(now);
            if constexpr (has_multiswitch) {
                service_multiswitch(now);
            }
        } else if constexpr (has_multiswitch) {
            service_multiswitch(now);
        }
        service_rf();
        telemetry_.service(Board::now_us());
        if constexpr (features::x9e) service_top_display(Board::now_us());
        service_display(now);
        if ((recovery_ == Recovery::power_off) && recovery_drawn_ && !Display::busy()) {
            Inputs::stop();
            if constexpr (has_power) {
                Board::release_power();
            }
            state_ = ApplicationState::powered_off;
        }
        if constexpr (has_power) {
            finish_shutdown(now);
        }
        return state_;
    }

    [[nodiscard]] constexpr ApplicationState state() const noexcept { return state_; }
    [[nodiscard]] constexpr ApplicationFailure failure() const noexcept { return failure_; }
    [[nodiscard]] constexpr const Diagnostics& diagnostics() const noexcept { return diagnostics_; }
    [[nodiscard]] constexpr RadioOutput output() const noexcept { return output_; }
    constexpr bool resume_rf_after_watchdog(const TimestampUs now) noexcept
        requires requires { Watchdog::forget_rf(); }
    {
        if (!ready_to_enable_rf()) {
            return false;
        }
        select_output(settings_.output, now);
        return true;
    }
    [[nodiscard]] constexpr bool model_review_required() const noexcept {
        return storage_.models.loaded() &&
               storage_.models.data().hardware_revision != storage_.input.setup().hardware_revision;
    }
    [[nodiscard]] constexpr bool model_review_ready() const noexcept {
        return model_review_required() && !fixed_switch_update_pending() &&
               (output_ == RadioOutput::off) &&
               (state_ == ApplicationState::running) && !shutting_down() &&
               storage_.models.editable() && storage_.shutdown_ready() &&
               !menu_.pending_model_edit() && !input_menu_.visible() &&
               (diagnostics_.phase() == CalibrationPhase::idle) && !model_transfer_active();
    }
    constexpr const char* confirm_model_review() noexcept {
        if (!model_review_ready()) {
            return coretx::ui::tr::bad_request;
        }
        if (!storage_.models.confirm_review(storage_.input.setup().hardware_revision)) {
            return storage_.models.message() ? storage_.models.message()
                                             : coretx::ui::tr::bad_request;
        }
        request_redraw(Board::now_us());
        return nullptr;
    }
    [[nodiscard]] constexpr bool storage_pending() const noexcept {
        return !storage_.shutdown_ready() || menu_.editing() || input_menu_.editing() ||
               (diagnostics_.phase() != CalibrationPhase::idle);
    }
    [[nodiscard]] constexpr const TelemetryPool& telemetry() const noexcept { return telemetry_; }
    [[nodiscard]] constexpr const auto& menu() const noexcept { return menu_; }
    [[nodiscard]] bool model_editor_ready() const noexcept
        requires(features::web_input_help);
    [[nodiscard]] bool live_switch_label_ready() const noexcept
        requires(features::web_input_help);
    const char* save_live_switch_label(std::size_t index, const MultiSwitchLabel& label) noexcept
        requires(features::web_input_help && features::switch_labels);
    [[nodiscard]] bool input_setup_ready() const noexcept
        requires(features::web_input_help);
    const char* apply_input_setup(const InputSetup& setup) noexcept
        requires(features::web_input_help);
    bool import_editor_model(const models::Record& record) noexcept
        requires(features::web_input_help);
    [[nodiscard]] std::uint32_t input_revision() const noexcept
        requires(features::web_input_help);
    [[nodiscard]] coretx::ui::ValueInput value_input() const
        requires(features::web_input_help);
    const char* submit_value(const std::int64_t value)
        requires(features::web_input_help);
    [[nodiscard]] TextInput text_input() const noexcept
        requires(features::web_input_help);
    const char* submit_text(const std::string_view text) noexcept
        requires(features::web_input_help);
    [[nodiscard]] const CrsfMenu& crsf_menu() const noexcept
        requires(has_crsf_ui)
    {
        return crsf_.menu;
    }
    [[nodiscard]] constexpr const ModelStorage<Memory>& models() const noexcept {
        return storage_.models;
    }
    [[nodiscard]] constexpr bool transfer_ready(const std::size_t slot) const noexcept {
        if constexpr (has_usb_live) {
            if (bench_.state != UsbBenchState::off) {
                return bench_.state == UsbBenchState::editing &&
                       slot == storage_.models.active() && ready_for_usb_bench();
            }
        }
        return (slot == storage_.models.active()) && !menu_.visible() && ready_with_rf_off();
    }
    [[nodiscard]] constexpr bool export_active_model(const std::size_t slot,
                                                     models::Record& record) const noexcept {
        return transfer_ready(slot) && storage_.models.export_active(record);
    }
    constexpr bool import_active_model(const std::size_t slot,
                                       const models::Record& record) noexcept {
        return transfer_ready(slot) && storage_.models.import_active(record);
    }
    [[nodiscard]] constexpr UsbTransferState usb_transfer_state() const noexcept
        requires(features::model_transfer)
    {
        return transfer_.state();
    }
    [[nodiscard]] constexpr bool serial_model_transfer_enabled() const noexcept
        requires(has_i6_uart)
    {
        return uart_transfer_.armed() && output_ == RadioOutput::off &&
               (state_ == ApplicationState::running) && (recovery_ == Recovery::none) &&
               !shutting_down();
    }
    constexpr void usb_live_activity(const TimestampUs now) noexcept
        requires(has_i6_uart || features::usb_live_model)
    {
        if constexpr (has_i6_uart) uart_transfer_.activity(now);
    }
    constexpr void usb_live_open() noexcept
        requires(has_usb_live)
    {
        usb_live_active_ = true;
        redraw_transfer();
    }
    constexpr void usb_live_close() noexcept
        requires(has_usb_live)
    {
        usb_live_active_ = false;
        redraw_transfer();
    }
    constexpr bool usb_bench_open() noexcept
        requires(has_usb_live)
    {
        if (usb_live_active_ || bench_.state != UsbBenchState::off || transfer_.active() ||
            !ready_for_usb_bench()) return false;
        set_bench_state(UsbBenchState::authorize);
        return true;
    }
    [[nodiscard]] constexpr UsbBenchState usb_bench_state() const noexcept
        requires(has_usb_live)
    {
        return bench_.state;
    }
    constexpr void usb_bench_end() noexcept
        requires(has_usb_live)
    {
        if (bench_.state == UsbBenchState::authorize) {
            set_bench_state(UsbBenchState::off);
        } else if (bench_.state == UsbBenchState::editing) {
            usb_end();
            set_bench_state(UsbBenchState::decision);
        }
    }
    [[nodiscard]] constexpr bool usb_calibration_active() const noexcept {
        if constexpr (has_i6_uart) {
            return uart_transfer_.calibration();
        }
        return false;
    }
    constexpr bool usb_calibration_open() noexcept
        requires(has_i6_uart)
    {
        if (!usb_begin(storage_.models.active())) {
            return false;
        }
        uart_transfer_.begin_calibration();
        return true;
    }
    [[nodiscard]] constexpr const Diagnostics& usb_calibration_diagnostics() const noexcept
        requires(has_i6_uart)
    {
        return diagnostics_;
    }
    [[nodiscard]] constexpr bool fixed_switch_update_pending() const noexcept {
        if constexpr (has_i6_uart) {
            return storage_.input.loaded() &&
                   !std::equal(fixed_switch_modes.begin(), fixed_switch_modes.end(),
                               storage_.input.setup().modes.begin());
        }
        return false;
    }
    constexpr bool usb_confirm_input_settings(const std::span<const std::uint8_t> values) noexcept
        requires(has_i6_uart)
    {
        if (diagnostics_.phase() != CalibrationPhase::idle || !usb_input_settings_writable() ||
            !uart_transfer_.confirm_input_settings(
                values, diagnostics_.input_setup(), has_compact_crsf, transfer_)) {
            return false;
        }
        redraw_transfer();
        return true;
    }
    [[nodiscard]] constexpr bool usb_input_settings_writable() const noexcept
        requires(has_i6_uart)
    {
        return storage_.input.writable();
    }
    constexpr bool usb_calibration_step(const CalibrationPhase phase) noexcept
        requires(has_i6_uart)
    {
        if (transfer_.state() != UsbTransferState::receiving || diagnostics_.phase() != phase) {
            return false;
        }
        switch (phase) {
        case CalibrationPhase::idle:
            diagnostics_.begin_calibration();
            return true;
        case CalibrationPhase::center:
            diagnostics_.handle(Key::ok);
            return true;
        case CalibrationPhase::range:
            return storage_.calibration.writable() && storage_.input.writable() && usb_confirm();
        }
        return false;
    }
    constexpr bool usb_calibration_save() noexcept
        requires(has_i6_uart)
    {
        if (uart_transfer_.has_input_settings()) {
            auto setup = diagnostics_.input_setup();
            uart_transfer_.apply_input_draft(setup);
            if (!storage_.input.save(setup)) {
                return false;
            }
        } else {
            diagnostics_.handle(Key::ok);
            if (diagnostics_.phase() != CalibrationPhase::idle) {
                transfer_.begin();
                request_redraw(Board::now_us());
                return false;
            }
            const bool calibration = storage_.calibration.save(diagnostics_.setup());
            const bool input = storage_.input.save(diagnostics_.input_setup());
            if (!calibration || !input) {
                return false;
            }
        }
        start_transfer_save();
        return true;
    }
    [[nodiscard]] constexpr bool usb_save_pending() const noexcept {
        return usb_calibration_active() ? !storage_.shutdown_ready() : storage_.models.busy();
    }
    [[nodiscard]] constexpr bool usb_calibration_saved() const noexcept
        requires(has_i6_uart)
    {
        return storage_.input.status() == SettingsStatus::saved &&
               (uart_transfer_.has_input_settings() ||
                storage_.calibration.status() == SettingsStatus::saved);
    }
    constexpr bool usb_live_apply(const models::Record& record) noexcept
        requires(has_i6_uart || features::usb_live_model)
    {
        if constexpr (has_usb_live) {
            if (bench_.state == UsbBenchState::editing) {
                if (transfer_.state() != UsbTransferState::receiving ||
                    !transfer_ready(storage_.models.active()) ||
                    !storage_.models.preview_active(record, true)) return false;
                bench_.changed = true;
                return true;
            }
        }
        return transfer_.state() == UsbTransferState::receiving &&
               transfer_ready(storage_.models.active()) && storage_.models.preview_active(record);
    }
    constexpr bool usb_live_confirm_save() noexcept
        requires(has_i6_uart || features::usb_live_model)
    {
        return usb_begin(storage_.models.active()) && usb_confirm();
    }
    constexpr bool usb_live_save() noexcept
        requires(has_i6_uart || features::usb_live_model)
    {
        if (transfer_.state() != UsbTransferState::approved ||
            !transfer_ready(storage_.models.active()) || !storage_.models.save_preview()) {
            return false;
        }
        start_transfer_save();
        return true;
    }
    constexpr bool usb_live_discard() noexcept
        requires(has_i6_uart || features::usb_live_model)
    {
        return storage_.models.discard_preview();
    }
    constexpr bool usb_begin(const std::size_t slot) noexcept
        requires(features::model_transfer)
    {
        if constexpr (has_i6_uart) {
            if (!serial_model_transfer_enabled()) {
                return false;
            }
        }
        if (transfer_.active() || !transfer_ready(slot)) {
            return false;
        }
        transfer_.begin();
        redraw_transfer();
        return true;
    }
    constexpr bool usb_confirm() noexcept
        requires(features::model_transfer)
    {
        if (!transfer_.request_confirmation()) {
            return false;
        }
        redraw_transfer();
        return true;
    }
    constexpr bool usb_confirm_dfu() noexcept
        requires(features::model_transfer)
    {
        if (transfer_.active() || !usb_dfu_ready()) {
            return false;
        }
        transfer_.request_dfu_confirmation();
        redraw_transfer();
        return true;
    }
    [[nodiscard]] constexpr bool usb_dfu_ready() const noexcept {
        return transfer_ready(storage_.models.active());
    }
    [[nodiscard]] constexpr models::Record* usb_buffer() noexcept
        requires(features::model_transfer)
    {
        return transfer_.state() == UsbTransferState::receiving
                   ? storage_.models.transfer_buffer()
                   : nullptr;
    }
    constexpr bool usb_import(const models::Record& record) noexcept
        requires(features::model_transfer)
    {
        if ((transfer_.state() != UsbTransferState::approved) ||
            !transfer_ready(storage_.models.active()) || !storage_.models.import_active(record)) {
            return false;
        }
        start_transfer_save();
        return true;
    }
    constexpr void usb_end() noexcept
        requires(features::model_transfer)
    {
        if (!transfer_.active() ||
            (transfer_.state() == UsbTransferState::saving && usb_save_pending())) {
            return;
        }
        if constexpr (has_i6_uart) {
            if (transfer_.state() == UsbTransferState::saving &&
                uart_transfer_.has_input_settings() &&
                storage_.input.status() == SettingsStatus::saved) {
                if (diagnostics_.set_input_setup(storage_.input.setup())) {
                    apply_inputs();
                } else {
                    radio_message_ = coretx::ui::tr::inputs_invalid;
                }
            }
        }
        transfer_.end();
        if constexpr (has_i6_uart) {
            const bool calibration = uart_transfer_.calibration();
            uart_transfer_.end(Board::now_us());
            if (calibration && diagnostics_.phase() != CalibrationPhase::idle) {
                diagnostics_.handle(Key::cancel);
            }
        }
        redraw_transfer();
    }

  private:
    inline static constexpr std::array fixed_switch_modes{
        InputMode::two_position, InputMode::two_position, InputMode::three_position,
        InputMode::two_position};
    constexpr bool apply_stored_input_setup(const bool custom) noexcept {
        if constexpr (has_i6_uart) {
            auto setup = storage_.input.setup();
            std::copy(fixed_switch_modes.begin(), fixed_switch_modes.end(), setup.modes.begin());
            return diagnostics_.set_input_setup(setup, custom);
        }
        return diagnostics_.set_input_setup(storage_.input.setup(), custom);
    }
    [[no_unique_address]]
    std::conditional_t<features::web_input_help, WebInputState, DisabledFeature> web_input_{};
    [[nodiscard]] constexpr bool crsf_menu_visible() const noexcept {
        if constexpr (has_crsf_ui) {
            if constexpr (has_second_external_rf) {
                return multi_crsf_menu_.visible();
            }
            return crsf_.menu.visible();
        } else if constexpr (has_compact_crsf) {
            return compact_crsf_.visible();
        }
        return false;
    }
    [[nodiscard]] constexpr bool model_transfer_active() const noexcept {
        if constexpr (features::model_transfer) {
            if constexpr (has_usb_live) {
                if (usb_live_active_ || bench_.state != UsbBenchState::off) return true;
            }
            if constexpr (has_i6_uart) {
                if (serial_model_transfer_enabled()) {
                    return true;
                }
            }
            return transfer_.active();
        }
        return false;
    }
    // A held power button closes all menus, switches RF off and starts the shutdown screen.
    constexpr void service_power_button(const TimestampUs now) noexcept {
        if (power_.update(now, Board::power_button_pressed())) {
            if constexpr (features::model_transfer) {
                if constexpr (has_usb_live) {
                    if (usb_live_active_ && !transfer_.active()) transfer_.begin();
                    usb_bench_end();
                }
                transfer_.cancel_for_shutdown();
            }
            if (storage_.models.recovery_required()) {
                recovery_ = Recovery::power_off;
                request_redraw(now);
                return;
            }
            select_output(RadioOutput::off, now);
            Board::power_off();
            Inputs::stop();
            diagnostics_.defer_refresh();
            (void)menu_.handle(Key::cancel_long, storage_.models, diagnostics_, output_);
            diagnostics_.handle(Key::cancel);
            diagnostics_.flush_refresh();
            dashboard_draw_.reset();
            request_redraw(now);
        }
    }
    // Loads stored records in order (calibration, inputs, models) and applies them.
    constexpr void service_storage(const TimestampUs now) noexcept {
        storage_.service_inputs(now, diagnostics_);
        if (!input_applied_ && storage_.input.loaded() &&
            (diagnostics_.phase() == CalibrationPhase::idle)) {
            dashboard_draw_.reset();
            if (!apply_stored_input_setup(
                    (storage_.input.status() == SettingsStatus::ready) ||
                        (storage_.input.status() == SettingsStatus::saved))) {
                radio_message_ = coretx::ui::tr::inputs_invalid;
            } else {
                apply_inputs();
            }
            input_applied_ = true;
        }
        if (!settings_applied_ && input_applied_) {
            settings_ = {Board::transmitter_id()};
            settings_applied_ = true;
            if constexpr (has_internal_rf) {
                initialize_internal_rf(now);
            }
            select_output(RadioOutput::off, now);
        }
        // Live field previews must not be journaled by an asynchronous receiver update.
        const bool models_loading_in_background = storage_.models.background_loading();
        if (settings_applied_ && !menu_.pending_model_edit()) {
            if constexpr (features::single_model_storage) {
                if (menu_.screen() == MenuScreen::models && output_ == RadioOutput::off) {
                    (void)storage_.models.load_catalog();
                }
            }
            storage_.service_models(now, storage_.models.data().model, settings_);
        }
        if constexpr (features::x9e) {
            if (!top_.loaded && storage_.top.operation.loaded()) {
                top_.status.load_operation(storage_.top.operation.value());
                top_.loaded = true;
            }
            menu_.set_top_battery(storage_.top.battery.value());
        }
        diagnostics_.set_model_available(!storage_.models.replacing_model());
        if (storage_.models.take_changed()) {
#if CORETX_ELRS_BIND_MANAGER
            if constexpr (has_external_rf) {
                bind_dashboard_.reset();
            }
#endif
            if constexpr (has_telemetry_dashboard) {
                telemetry_dashboard_.reset();
            }
            if constexpr (has_external_rf) {
                if (!model_applied_ && storage_.input.writable() &&
                    diagnostics_.input_setup().crsf_baud == unset_crsf_baud) {
                    auto setup = diagnostics_.input_setup();
                    setup.crsf_baud = supported_crsf_baud(storage_.models.data().baud_index);
                    if (storage_.input.save(setup)) {
                        diagnostics_.set_crsf_baud(setup.crsf_baud);
                    }
                }
            }
            if constexpr (has_bluetooth) {
                bluetooth_.model_changed(now);
            }
            if constexpr (!Input::touch) {
                trim_keys_.reset();
            }
            dashboard_draw_.reset();
            menu_.model_changed(storage_.models.active());
            diagnostics_.use_model(storage_.models.data().model);
            if constexpr (has_multiswitch) {
                if constexpr (has_second_external_rf) {
                    (void)crsf_.multiswitch.pages.reset_model(diagnostics_.model());
                    crsf_.multiswitch.tapped.reset();
                    crsf_.multiswitch.selected = 0;
                    crsf_.multiswitch.select = false;
                } else {
                    crsf_.reset_multiswitch();
                }
            }
            settings_ = storage_.models.data().radio;
            if constexpr (has_internal_rf) {
                internal_.deactivate();
                initialize_internal_rf(Board::now_us());
            }
            if (!bench_preview_running()) {
                const auto selected_output =
                    minimal_ui || features::t12 || model_applied_ || shutting_down() ||
                            storage_.models.background_loading()
                        ? RadioOutput::off
                        : settings_.output;
                model_applied_ = true;
                select_output(selected_output, Board::now_us());
            }
        } else if (!minimal_ui && !features::t12 && models_loading_in_background &&
                   storage_.models.editable() && !shutting_down()) {
            select_output(settings_.output, Board::now_us());
        }
        if constexpr (has_usb_live) {
            if (!storage_.models.busy()) {
                if (bench_.state == UsbBenchState::saving && storage_.models.bench_save_failed()) {
                    set_bench_state(UsbBenchState::save_error);
                } else if (bench_.state == UsbBenchState::saving ||
                           bench_.state == UsbBenchState::restoring) {
                    set_bench_state(UsbBenchState::off);
                }
            }
        }
        if constexpr (Input::touch || features::t12) {
            if (!startup_calibration_checked_ && input_applied_ &&
                storage_.calibration.loaded() && storage_.models.editable() &&
                !storage_.memory_busy() && (recovery_ == Recovery::none) && !shutting_down()) {
                startup_calibration_checked_ = true;
                if (!diagnostics_.calibrated() && storage_.calibration.writable() &&
                    storage_.input.writable() && !menu_.visible() && !input_menu_.visible() &&
                    (diagnostics_.phase() == CalibrationPhase::idle)) {
                    select_output(RadioOutput::off, Board::now_us());
                    diagnostics_.begin_calibration();
                    dashboard_draw_.reset();
                    request_redraw(now);
                }
            }
        }
    }
#if defined(CORETX_KL16_FLASH_OPTIMIZATIONS) && CORETX_KL16_FLASH_OPTIMIZATIONS
    [[gnu::noinline]]
#endif
    constexpr void sample_inputs(const TimestampUs now) noexcept {
        if (const auto event = Adc::service(now);
            (event == ScanEvent::failed) || (Adc::error() != AdcError::none)) {
            diagnostics_.invalidate();
            telemetry_.invalidate(telemetry::transmitter_battery);
            state_ = ApplicationState::input_error;
        } else if (event == ScanEvent::complete) {
            if constexpr (requires { Adc::sampled_at(); }) {
                sampled_at_ = Adc::sampled_at();
            } else {
                sampled_at_ = now;
            }
            const auto& samples = Adc::samples();
            diagnostics_.observe(std::span{samples}, now);
            telemetry_.publish(telemetry::transmitter_battery,
                               Board::battery_millivolts(samples[battery_index]), now);
            state_ = ApplicationState::running;
        }
        diagnostics_.observe_digital(Inputs::read(), now);
        Inputs::service(now, diagnostics_.take_click() && !shutting_down());
    }
    constexpr void service_keys(const TimestampUs now) noexcept {
        display_ready_ = display_ready_ || !Display::busy();
        if constexpr (has_external_rf || features::local_multiswitch) {
            if constexpr (has_multiswitch) {
                if (!multiswitch_slot()) {
                    crsf_.multiswitch.select = false;
                }
            }
            diagnostics_.constrain_page();
            sync_crsf_dashboard(now);
        }
        auto key =
            input_.service(now, !Input::needs_display || display_ready_, input_context());
        if constexpr (features::pocket) {
            if (recovery_ != Recovery::none || !dashboard_touch()) {
                if (key == Key::page) {
                    key = Key::down;
                } else if (key == Key::page_back) {
                    key = Key::up;
                }
            }
        }
        service_backlight(now, key);
        if constexpr (Input::touch) {
            // Audible confirmation that a touch stroke was recognized.
            if ((key != Key::none) && diagnostics_.input_setup().trim_beep && !shutting_down()) {
                Inputs::service(now, true);
            }
        }
        if constexpr (has_touch_trace) {
            if (key != Key::none) {
                trace_key_ = key;
            }
        }
        // Keep RC evaluation out of nested UI handlers on the 2 KiB stack.
        diagnostics_.defer_refresh();
        if (!shutting_down()) {
            const bool transfer_active = model_transfer_active();
            if constexpr (features::model_transfer) {
                if (handle_usb_bench_key(key, now)) {
                    // This screen owns the keys, including while the USB link is gone.
                } else if (transfer_active) {
                    const bool cancel = (key == Key::cancel) || (key == Key::cancel_long);
                    if constexpr (has_i6_uart) {
                        if (!transfer_.active() && (cancel || uart_transfer_.timed_out(now))) {
                            uart_transfer_.disarm();
                            request_redraw(now);
                        }
                    }
                    if (cancel) {
                        if constexpr (has_usb_live) {
                            if (usb_live_active_ && !transfer_.active()) transfer_.begin();
                        }
                        transfer_.cancel();
                    } else if ((key == Key::ok) && transfer_.pending_confirmation() &&
                               transfer_.confirmation_drawn() && !Display::busy() &&
                               (transfer_.state() != UsbTransferState::dfu_confirm || usb_dfu_ready())) {
                        transfer_.approve();
                    }
                }
            }
            if (!transfer_active) {
                if (recovery_ != Recovery::none) {
                    handle_recovery(key, now);
                } else if (storage_.models.loaded()) {
                    handle(key, now);
                }
            }
            if constexpr (paged_lcd) {
                // Restart from the top after navigation, never halfway through a new screen.
                if (key != Key::none && (!transfer_pending_confirmation() || key == Key::cancel ||
                                         key == Key::cancel_long)) {
                    Display::begin_frame();
                }
            }
        }
        if constexpr (requires { input_.rear_buttons(); }) {
            const bool setup =
                ((recovery_ != Recovery::none) || !dashboard_touch()) && !shutting_down();
            diagnostics_.observe_setup_controls(setup, input_.rear_buttons());
            input_.set_setup_mode(now, setup);
        }
        diagnostics_.set_model_available(!storage_.models.replacing_model());
        diagnostics_.flush_refresh();
        if constexpr (!Input::touch) {
            const auto buttons = input_.trim_buttons();
            bool binding{};
            if constexpr (has_i6_uart && has_internal_rf) {
                binding = internal_.session().binding();
            }
            if (shutting_down() || (diagnostics_.phase() != CalibrationPhase::idle) ||
                model_transfer_active() || binding) {
                trim_keys_.reset();
            } else if (storage_.models.editable() &&
                     trim_keys_.update(storage_.models.data().model, diagnostics_.setup(), buttons,
                                       now)) {
                diagnostics_.refresh_model();
                if constexpr (requires { Inputs::trim_click(now); }) {
                    Inputs::trim_click(now);
                } else {
                    Inputs::service(now, diagnostics_.input_setup().trim_beep);
                }
                if (!storage_.models.save_trims(now)) {
                    radio_message_ = storage_.models.message();
                }
            }
            diagnostics_.observe_trims(buttons);
        }
    }
    constexpr void service_backlight(const TimestampUs now, const Key key) noexcept {
        if constexpr (requires { Display::set_backlight(true); }) {
            bool active = shutting_down();
            if constexpr (!Input::touch) {
                active = active || key != Key::none || input_.trim_buttons() != 0;
            }
            if constexpr (requires { input_.active(); }) {
                active = active || input_.active();
            }
            if (active) {
                backlight_activity_ = now;
            }
            const auto seconds = backlight_timeouts[diagnostics_.input_setup().backlight_timeout];
            const bool enabled = active || seconds == 0 ||
                                 (backlight_on_ &&
                                  (now - backlight_activity_) < DurationUs{seconds * 1'000'000U});
            if (enabled != backlight_on_) {
                Display::set_backlight(enabled);
                if constexpr (requires { typename Board::TopDisplay; }) {
                    Board::TopDisplay::set_backlight(enabled);
                }
                backlight_on_ = enabled;
            }
        }
    }
    // Updates local mixer sources and, when available, the states sent over CRSF.
    constexpr void service_multiswitch(const TimestampUs now) noexcept {
        const auto invalidated = crsf_.multiswitch.pages.configure(diagnostics_.model());
        if constexpr (has_bluetooth) {
            bluetooth_.release(invalidated);
        }
        auto& pages = crsf_.multiswitch.pages;
        std::uint32_t remote_held{};
        if constexpr (has_bluetooth) {
            if (!shutting_down() && input_applied_ && (recovery_ == Recovery::none)) {
                bluetooth_.configure(diagnostics_.input_setup(), now);
                bluetooth_.service(now, pages, multiswitch_operable(),
                                   diagnostics_.bluetooth_analog_mask());
                remote_held = bluetooth_.held();
            } else {
                bluetooth_.stop();
            }
            diagnostics_.observe_bluetooth(bluetooth_.analogs());
        }
        const auto slot = multiswitch_operable() ? multiswitch_slot() : std::nullopt;
        const auto held = Input::touch       ? input_.held_switch()
                          : input_.ok_held() ? crsf_.multiswitch.selection()
                                             : std::nullopt;
        const auto tapped = Input::touch ? input_.tapped_switch() : crsf_.multiswitch.tapped;
        const auto* const controls =
            multiswitch_signal_operable() ? &diagnostics_.prepared().controls : nullptr;
        const auto changed =
            pages.update(slot, held, tapped, controls, diagnostics_.evaluation().frame.logical,
                         remote_held);
        if constexpr (requires { Inputs::service(now, true, ClickTone::multiswitch); }) {
            if (changed && diagnostics_.model().multiswitch_beep && !shutting_down()) {
                Inputs::service(now, true, ClickTone::multiswitch);
            }
        }
        crsf_.multiswitch.tapped.reset();
        diagnostics_.observe_multiswitch(pages.states(), pages.available());
        if constexpr (has_bluetooth) {
            bluetooth_.publish(now, pages, diagnostics_.bluetooth_analog_mask());
        }
    }
    constexpr void service_rf() noexcept {
        if (model_review_required() && output_ != RadioOutput::off) {
            select_output(RadioOutput::off, Board::now_us());
        }
        if constexpr (has_internal_rf) {
            if (settings_applied_ && !shutting_down()) {
                internal_.service(Board::now_us(), diagnostics_.evaluation().frame.channels,
                                  (state_ == ApplicationState::running) &&
                                      diagnostics_.output_valid(),
                                  sampled_at_);
                if (internal_.take_receiver_changed()) {
                    telemetry_.clear(telemetry::Source::afhds2a);
                    settings_.receiver = internal_.session().receiver();
                    save_radio();
                }
                if (output_ == RadioOutput::internal) {
                    publish_telemetry(internal_.session(), telemetry_);
                }
            }
        }
        if constexpr (has_external_rf) {
            if (output_ == RadioOutput::external) {
                if constexpr (has_second_external_rf) {
#ifndef CORETX_LEGACY_RADIO
                    with_crsf_discoveries([&](auto& discovery) {
                        multi_crsf_menu_.service_background(
                            ExternalRFModule::config(), discovery, Board::now_us(),
                            diagnostics_.model().crsf_dashboard);
                    });
#endif
                    const auto selected = multi_crsf_menu_.selected_link();
                    ExternalRFModule::bind_config(selected && *selected == 0);
                    for_each_auxiliary_crsf(
                        [&]<typename Module, std::size_t Index, auto, auto, auto>() {
                            Module::bind_config(selected && *selected == Index
                                                    ? &ExternalRFModule::config() : nullptr);
                        });
                }
                const auto& model = diagnostics_.model();
                const auto& frame = diagnostics_.evaluation().frame;
                const auto& channels = frame.channels;
                const auto arming_now = Board::now_us();
                if ((arming_now - arming_updated_at_) >= DurationUs{10'000}) {
                    elrs_arming_.reset();
                }
                arming_updated_at_ = arming_now;
                const auto arming = elrs_arming_.update(
                    model.elrs_arming, diagnostics_.prepared().controls, frame.logical,
                    state_ == ApplicationState::running && diagnostics_.output_valid() &&
                        (arming_now - sampled_at_) < DurationUs{10'000});
                const auto channel_block = [&](const std::size_t link) {
                    const auto blocks = model.crsf_channel_blocks();
                    const bool upper = link < blocks.size() && blocks[link];
                    crsf::Channels wire{};
                    std::copy_n(channels.begin() + (upper ? wire.size() : 0), wire.size(), wire.begin());
                    return wire;
                };
                if (!has_second_external_rf || diagnostics_.input_setup().external_module) {
                    observe_crsf_sensors<ExternalRFModule>(0);
                    const auto error = ExternalRFModule::service(
                        Board::now_us(), [&]() -> decltype(auto) {
                            if constexpr (features::x9e && channel_count != crsf::CRSF_NUM_CHANNELS) {
                                return channel_block(0);
                            } else {
                                return (channels);
                            }
                        }(),
                        (state_ == ApplicationState::running) && diagnostics_.output_valid(),
                        sampled_at_, [&]() constexpr -> coretx::multiswitch::Pages* {
                            if constexpr (has_multiswitch) {
                                return crsf_.multiswitch.pages_for_link(0);
                            } else {
                                return nullptr;
                            }
                        }(), arming);
                    if constexpr (minimal_ui) {
                        if (error != CrsfError::none) {
                            select_output(RadioOutput::off, Board::now_us());
                            radio_message_ = coretx::ui::tr::crsf_link;
                            return;
                        }
                    }
                    publish_telemetry(
                        ExternalRFModule::telemetry(), telemetry_, Board::now_us(),
                        model.rx_voltage_source, model.rx_voltage_instance);
                    invalidate_crsf_sensors(0, error);
                    if constexpr (has_second_external_rf) {
                        if (error != CrsfError::none) {
                            telemetry_.clear(telemetry::Source::crsf);
                        }
                    }
                }
                if constexpr (has_second_external_rf) {
                    for_each_auxiliary_crsf(
                        [&]<typename Module, std::size_t Index, telemetry::Source Source,
                            auto Enabled, auto>() {
                            if (!(diagnostics_.input_setup().*Enabled)) {
                                return;
                            }
                            observe_crsf_sensors<Module>(Index);
                            const auto error = Module::service(
                                Board::now_us(), channel_block(Index),
                                state_ == ApplicationState::running && diagnostics_.output_valid(),
                                sampled_at_, [&]() constexpr -> coretx::multiswitch::Pages* {
                                    if constexpr (has_multiswitch) {
                                        return crsf_.multiswitch.pages_for_link(Index);
                                    } else {
                                        return nullptr;
                                    }
                                }(), arming);
                            const auto selection = model.rx_voltage(Index);
                            publish_telemetry(
                                Module::telemetry(), telemetry_, Board::now_us(), selection.source,
                                selection.instance, Source);
                            invalidate_crsf_sensors(Index, error);
                            if (error != CrsfError::none) {
                                telemetry_.clear(Source);
                                Module::config().transport_lost();
#ifndef CORETX_LEGACY_RADIO
                                ExternalRFModule::config().mark_routed_stale(Index);
#endif
                                if (multi_crsf_menu_.selected_link() == Index) {
                                    ExternalRFModule::config().transport_lost();
                                }
                            }
                        });
                    if (diagnostics_.input_setup().external_module &&
                        ExternalRFModule::error() != CrsfError::none) {
                        ExternalRFModule::discovery().transport_lost();
#ifndef CORETX_LEGACY_RADIO
                        ExternalRFModule::config().mark_routed_stale(0);
#endif
                        if (multi_crsf_menu_.selected_link() == 0) {
                            ExternalRFModule::config().transport_lost();
                        }
                    }
                }
            }
        }
    }
    [[nodiscard]] constexpr bool transfer_pending_confirmation() const noexcept {
        if constexpr (features::model_transfer) {
            return transfer_.pending_confirmation();
        }
        return false;
    }
    constexpr void request_redraw(const TimestampUs now) noexcept {
        if constexpr (paged_lcd) {
            Display::begin_frame();
        } else {
            drawn_at_ = now - redraw_interval;
        }
    }
#if defined(CORETX_KL16_FLASH_OPTIMIZATIONS) && CORETX_KL16_FLASH_OPTIMIZATIONS
    [[gnu::noinline]]
#endif
    constexpr void redraw_transfer() noexcept {
        dashboard_draw_.reset();
        request_redraw(Board::now_us());
    }
#if defined(CORETX_KL16_FLASH_OPTIMIZATIONS) && CORETX_KL16_FLASH_OPTIMIZATIONS
    [[gnu::noinline]]
#endif
    constexpr void start_transfer_save() noexcept {
        transfer_.begin_save();
        request_redraw(Board::now_us());
    }
    constexpr void service_display(const TimestampUs now) noexcept {
        if constexpr (features::model_transfer) {
            // Don't redraw a completed confirmation while waiting for OK.
            if (transfer_pending_confirmation() && transfer_.confirmation_drawn() &&
                (!paged_lcd || !Display::busy()) &&
                (recovery_ == Recovery::none) && !shutting_down()) {
                return;
            }
        }
        if constexpr (paged_lcd) {
            if (!Display::busy() && (now - drawn_at_) >= redraw_interval) {
                Display::begin_frame();
            }
            if (Display::busy()) {
                Display::begin_page();
                render();
                Display::send_page();
                if (!Display::busy()) {
                    drawn_at_ = Board::now_us();
                }
            }
        } else if (!Display::busy() &&
            (dashboard_draw_.in_progress() || ((now - drawn_at_) >= redraw_interval))) {
            render();
            if constexpr (has_touch_trace) {
                if (!dashboard_draw_.in_progress() && (recovery_ == Recovery::none)) {
                    input_.template render_trace<Memory>(
                        framebuffer_, trace_key_, static_cast<unsigned>(diagnostics_.phase()),
                        menu_.visible());
                }
            }
            if (!dashboard_draw_.in_progress()) {
                drawn_at_ = Board::now_us();
            }
        }
    }
    // Releases the supply latch once the farewell has played and all records are saved.
    constexpr void service_top_display(const TimestampUs now) noexcept requires(features::x9e) {
        std::optional<std::uint8_t> rssi_link;
        bool transmitting = false;
        if constexpr (has_external_rf) {
            if (output_ == RadioOutput::external && !shutting_down() &&
                state_ == ApplicationState::running && diagnostics_.output_valid()) {
                const auto selected = diagnostics_.model().top_rssi_source();
                const auto observe = [&]<typename Module>(const std::size_t link) {
                    if constexpr (requires { Module::channels_recent(now); }) {
                        transmitting |= Module::error() == CrsfError::none && Module::channels_recent(now);
                    }
                    if (selected == link + 1 && Module::error() == CrsfError::none) {
                        rssi_link = static_cast<std::uint8_t>(link);
                    }
                };
                if (!has_second_external_rf || diagnostics_.input_setup().external_module) {
                    observe.template operator()<ExternalRFModule>(0);
                }
                for_each_auxiliary_crsf(
                    [&]<typename Module, std::size_t Index, telemetry::Source, auto Enabled, auto>() {
                        if (diagnostics_.input_setup().*Enabled) observe.template operator()<Module>(Index);
                    });
            }
        }
        top_.status.tick(now);
        const auto slot = storage_.models.active();
        const bool present = model_applied_ && slot < models::count &&
                             !storage_.models.replacing_model();
        top_.status.rf_slot(present && transmitting ? std::optional{slot} : std::nullopt);
        if constexpr (requires { typename Board::TopDisplay; }) {
            if ((now - top_.drawn) < DurationUs{250'000} || shutting_down()) return;
            top_.drawn = now;
            const auto* entry = telemetry_.find(telemetry::transmitter_battery);
            const auto voltage = entry && entry->fresh(now) ?
                std::optional{entry->value} : std::nullopt;
            std::optional<unsigned> rssi;
            if (present && rssi_link) {
                const auto source = telemetry::crsf_source(*rssi_link);
                for (const auto antenna : {std::uint8_t{1}, std::uint8_t{2}}) {
                    const auto* signal = telemetry_.find({source, telemetry::Quantity::rssi, antenna});
                    if (signal && signal->fresh(now) && signal->value != 0 &&
                        signal->value >= -127 && signal->value <= 127) {
                        const auto magnitude = static_cast<unsigned>(
                            signal->value < 0 ? -signal->value : signal->value);
                        rssi = std::min(rssi.value_or(magnitude), magnitude);
                    }
                }
            }
            Board::TopDisplay::show(
                present ? std::optional{top_.status.hf_seconds(slot)} : std::nullopt,
                top_.status.operation_seconds(), top_.status.battery(voltage, storage_.top.battery.value()),
                rssi);
        }
    }

    constexpr void finish_shutdown(const TimestampUs now) noexcept {
        if (const auto tone = power_.next_tone(now); tone.hz != 0) {
            Inputs::play(now, tone.hz, tone.duration);
        }
        if constexpr (features::x9e) {
            if (shutting_down() && shutdown_ready() &&
                (top_.saving || !shutdown_error() || can_shutdown_without_storage())) {
                const auto& journal = storage_.top.operation;
                if (!top_.saving && top_.status.operation_seconds() != journal.value() &&
                    !can_shutdown_without_storage()) {
                    top_.saving = true;
                    if (storage_.top.operation.save(top_.status.operation_seconds())) return;
                    top_.save_failed = now;
                    request_redraw(now);
                } else if (top_.saving && journal.status() != SettingsStatus::saved &&
                           !top_.save_failed) {
                    top_.save_failed = now;
                    request_redraw(now);
                }
                if (top_.save_failed &&
                    ((now - *top_.save_failed) < DurationUs{1'500'000} || Display::busy())) return;
                if (top_.save_failed && power_.animation_done(now)) {
                    state_ = ApplicationState::powered_off;
                    Inputs::stop();
                    Board::release_power();
                    return;
                }
            }
        }
        if (shutting_down() && shutdown_ready() &&
            (!shutdown_error() || can_shutdown_without_storage()) &&
            power_.animation_done(now)) {
            state_ = ApplicationState::powered_off;
            Inputs::stop();
            Board::release_power();
        }
    }
    [[nodiscard]] constexpr bool shutting_down() const noexcept {
        if constexpr (has_power) {
            return power_.requested() && (recovery_ == Recovery::none);
        }
        return false;
    }
    [[nodiscard]] constexpr bool shutdown_ready() const noexcept {
        return storage_.shutdown_ready();
    }
    [[nodiscard]] constexpr const char* shutdown_error() const noexcept {
        if constexpr (features::x9e) {
            if (top_.save_failed) return coretx::ui::tr::top_operation_save_error;
        }
        return storage_.shutdown_error();
    }
    [[nodiscard]] static constexpr bool can_shutdown_without_storage() noexcept {
        if constexpr (requires { Probe::unavailable_since_startup(); }) {
            return Probe::unavailable_since_startup();
        }
        return false;
    }
    [[no_unique_address]] std::conditional_t<has_touch_trace, Key, DisabledFeature> trace_key_{};
    [[nodiscard]] constexpr InputContext input_context() const noexcept {
        InputContext context{};
        if (model_transfer_active()) {
            context.taps = true;
            return context;
        }
        if (recovery_ != Recovery::none) {
            context.taps = true;
            return context;
        }
        if constexpr (has_multiswitch) {
            if (const auto slot = multiswitch_slot()) {
                context.active = true;
                context.momentary = diagnostics_.model().multiswitch[*slot].momentary;
                context.layout = diagnostics_.model().multiswitch[*slot].layout;
            }
        }
        context.taps = !context.active && (telemetry_dashboard_page() || crsf_dashboard_page() ||
                                           elrs_bind_page() ||
                                           menu_.visible() ||
                                           (diagnostics_.phase() != CalibrationPhase::idle));
#if CORETX_ELRS_BIND_MANAGER
        if constexpr (has_external_rf) {
            context.long_back = elrs_bind_page();
        }
#endif
        if constexpr (Input::touch && has_crsf_sensors) {
            context.long_back = context.long_back ||
                                (telemetry_dashboard_page() && sensor_catalog() != nullptr);
        }
        if constexpr (requires { input_.rear_buttons(); }) {
            context.jog_enabled = diagnostics_.valid() && !input_menu_.visible() &&
                                  (diagnostics_.phase() == CalibrationPhase::idle);
            const auto& setup = diagnostics_.input_setup();
            if (is_pot(setup.modes[4])) {
                context.vra = decode_pot(diagnostics_.samples()[6], setup.calibration[4], true);
            }
            if (is_pot(setup.modes[5])) {
                context.vrb = decode_pot(diagnostics_.samples()[7], setup.calibration[5], true);
            }
            context.jog_enabled =
                context.jog_enabled && (is_pot(setup.modes[4]) || is_pot(setup.modes[5]));
        }
        return context;
    }
    [[nodiscard]] constexpr bool dashboard_touch() const noexcept {
        if (menu_.visible()) {
            return false;
        }

        if constexpr (has_crsf_ui) {
            if (crsf_menu_visible() && !crsf_dashboard_page()) {
                return false;
            }
        }
        return !input_menu_.visible() && (diagnostics_.phase() == CalibrationPhase::idle);
    }
    [[nodiscard]] constexpr bool dashboard_switch_active() const noexcept {
        if constexpr (requires { Board::module_configuration_open(); }) {
            if (Board::module_configuration_open()) return false;
        }
        return state_ == ApplicationState::running && recovery_ == Recovery::none &&
               !shutting_down() && !model_transfer_active() && dashboard_touch();
    }
    [[nodiscard]] constexpr bool crsf_dashboard_page() const noexcept {
        if constexpr (has_crsf_ui) {
            return diagnostics_.model().crsf_dashboard && !menu_.visible() &&
                   !input_menu_.visible() && (diagnostics_.phase() == CalibrationPhase::idle) &&
                   (diagnostics_.page() ==
                    (diagnostics_.base_dashboard_pages() +
                     (features::multiswitch ? coretx::multiswitch::count(diagnostics_.model())
                                            : 0)));
        }
        return false;
    }
    [[nodiscard]] constexpr bool elrs_bind_page() const noexcept {
        if constexpr (features::elrs_bind_manager && has_external_rf) {
            return recovery_ == Recovery::none && diagnostics_.model().elrs_bind_dashboard &&
                   dashboard_touch() && !crsf_menu_visible() &&
                   diagnostics_.page() + 1 == diagnostics_.dashboard_pages();
        }
        return false;
    }
#if CORETX_ELRS_BIND_MANAGER
    [[nodiscard]] const void* bind_endpoint(unsigned link, ElrsBindTarget target,
                                            TimestampUs now) const noexcept {
        if (output_ != RadioOutput::external || !diagnostics_.output_valid()) return nullptr;
        const auto endpoint = [&]<typename Module>() -> const void* {
            const auto& telemetry = Module::telemetry();
            if (target != ElrsBindTarget::tx && (!telemetry.fresh(now) || !telemetry.link().quality)) {
                return nullptr;
            }
            return &Module::config();
        };
        const void* selected{};
        if (link == 0 && (!has_second_external_rf || diagnostics_.input_setup().external_module)) {
            selected = endpoint.template operator()<ExternalRFModule>();
        }
        for_each_auxiliary_crsf([&]<typename Module, std::size_t Index, auto, auto Enabled, auto>() {
            if (link == Index && (diagnostics_.input_setup().*Enabled)) {
                selected = endpoint.template operator()<Module>();
            }
        });
        return selected;
    }
    [[nodiscard]] static constexpr std::string_view bind_link_label(unsigned link) noexcept {
        if (link == 0) return features::pocket ? "EXT" : "";
        constexpr auto& links = menu_detail::auxiliary_crsf_settings<CrsfModules>;
        return link <= links.size() ? links[link - 1].label : std::string_view{};
    }
#endif
    [[nodiscard]] constexpr bool crsf_dashboard_busy() const noexcept {
        if constexpr (has_crsf_ui) {
            if (crsf_dashboard_page()) {
                const auto& config = ExternalRFModule::config();
                const bool editing = [&] {
                    if constexpr (has_second_external_rf) {
                        return multi_crsf_menu_.editing();
                    }
                    return crsf_.menu.editing();
                }();
                return editing || config.pending_write() ||
                       config.command() != crsf::config::Command::idle;
            }
        }
        return false;
    }
    [[nodiscard]] constexpr bool telemetry_dashboard_page() const noexcept {
        if constexpr (has_telemetry_dashboard) {
            return diagnostics_.on_telemetry_page() && !menu_.visible() && !input_menu_.visible() &&
                   !crsf_menu_visible() && diagnostics_.phase() == CalibrationPhase::idle;
        }
        return false;
    }
    constexpr void sync_crsf_dashboard(const TimestampUs now) noexcept {
        if constexpr (has_crsf_ui) {
            if constexpr (has_second_external_rf) {
                const bool active = crsf_dashboard_page() && output_ == RadioOutput::external;
                auto& shared = ExternalRFModule::config();
                with_crsf_discoveries([&](auto& discovery) {
                    if (active != crsf_.dashboard_active) {
                        crsf_.dashboard_active = active;
                        crsf_.dashboard_interacting = active;
                        if (active) {
                            if (crsf_.dashboard_saved) {
                                multi_crsf_menu_.resume(shared, discovery, now);
                            } else {
                                multi_crsf_menu_.open(shared, discovery, now);
                            }
                        } else {
                            multi_crsf_menu_.suspend(shared, discovery);
                            crsf_.dashboard_saved = true;
                        }
                    } else if (active || multi_crsf_menu_.visible()) {
                        multi_crsf_menu_.handle(Key::none, shared, discovery, now);
                    }
                });
                return;
            }
            crsf_.sync_dashboard(crsf_dashboard_page() && (output_ == RadioOutput::external), now);
        }
    }
    [[nodiscard]] constexpr std::optional<std::size_t> multiswitch_slot() const noexcept {
        if constexpr (has_multiswitch) {
            if (!menu_.visible() && !crsf_menu_visible() && !input_menu_.visible() &&
                (diagnostics_.phase() == CalibrationPhase::idle) &&
                (diagnostics_.page() >= diagnostics_.base_dashboard_pages())) {
                return coretx::multiswitch::slot(diagnostics_.model(),
                                                 diagnostics_.page() - diagnostics_.base_dashboard_pages());
            }
        }
        return std::nullopt;
    }
    [[nodiscard]] constexpr bool multiswitch_operable() const noexcept {
        if constexpr (has_multiswitch) {
            return multiswitch_signal_operable() && storage_.models.editable();
        }
        return false;
    }
    // States also drive M11..M48 in the core, so they work with every radio output.
    [[nodiscard]] constexpr bool multiswitch_signal_operable() const noexcept {
        if constexpr (has_multiswitch) {
            return (state_ == ApplicationState::running) && diagnostics_.output_valid() &&
                   storage_.models.loaded() && !input_.message();
        }
        return false;
    }
    constexpr void apply_inputs() noexcept {
        diagnostics_.set_hardware_revision(storage_.input.setup().hardware_revision);
        if constexpr (has_compact_crsf) {
            if (output_ == RadioOutput::off) {
                ExternalRFModule::set_power_inverted(diagnostics_.input_setup().external_module_inverted);
            }
        }
        const bool extended = features::extended_inputs && diagnostics_.input_setup().extra_analog;
        if (extended != adc_extended_) {
            if (Adc::set_extended(extended) != AdcError::none) {
                radio_message_ = error_message(Adc::error());
                state_ = ApplicationState::input_error;
            } else {
                adc_extended_ = extended;
            }
        }
        Inputs::configure(diagnostics_.digital_pin_mask());
        diagnostics_.invalidate();
    }
    constexpr void save_radio() noexcept {
        if constexpr (has_usb_live) {
            if (bench_.state != UsbBenchState::off) return;
        }
        storage_.models.data().radio = settings_;
        if (!storage_.models.save()) {
            radio_message_ = storage_.models.message();
        }
    }
    template <typename Module>
    constexpr void observe_crsf_sensors(std::uint8_t link) noexcept {
        if constexpr (has_crsf_sensors && requires { Module::telemetry().observe_sensors(crsf_sensors_, link); }) {
            Module::telemetry().observe_sensors(crsf_sensors_, link);
        }
    }
    constexpr void invalidate_crsf_sensors(std::uint8_t link, CrsfError error) noexcept {
        if constexpr (has_crsf_sensors) {
            if (error != CrsfError::none) {
                crsf_sensors_.invalidate(link);
            }
        }
    }
    [[nodiscard]] constexpr const crsf::SensorCatalog* sensor_catalog() const noexcept {
        if constexpr (has_crsf_sensors) {
            return output_ == RadioOutput::external ? &crsf_sensors_ : nullptr;
        }
        return nullptr;
    }
    template <typename Module>
    static constexpr void select_crsf_voltage(const RxVoltageSelection selection) noexcept {
        if constexpr (requires { Module::telemetry().select_voltage(0, 0); }) {
            const auto type =
                crsf_voltage_quantity(selection.source) != telemetry::Quantity::flight_battery_voltage
                    ? crsf::CRSF_FRAMETYPE_CELLS
                : selection.source == RxVoltageSource::battery
                    ? crsf::CRSF_FRAMETYPE_BATTERY_SENSOR : std::uint8_t{};
            Module::telemetry().select_voltage(type, selection.instance);
        }
    }

    constexpr void select_output(const RadioOutput output, const TimestampUs now) noexcept {
        if constexpr (has_external_rf) {
            elrs_arming_.reset();
        }
        if constexpr (requires { Watchdog::forget_rf(); }) {
            Watchdog::forget_rf();
        }
        telemetry_.clear(telemetry::Source::afhds2a);
        telemetry_.clear(telemetry::Source::crsf);
        if constexpr (has_crsf_sensors) {
            crsf_sensors_.clear();
        }
        for_each_auxiliary_crsf([&]<typename Module, std::size_t, telemetry::Source Source,
                                    auto, auto>() {
            telemetry_.clear(Source);
            Module::power_off();
        });
        if constexpr (has_crsf_ui) {
            if constexpr (has_second_external_rf) {
                with_crsf_discoveries([&](auto& discovery) {
                    multi_crsf_menu_.close(ExternalRFModule::config(), discovery);
                });
            }
            crsf_.close();
        } else if constexpr (has_compact_crsf) {
            compact_crsf_.close(ExternalRFModule::config());
        }
        if constexpr (has_external_rf) {
            if constexpr (!minimal_ui) {
                ExternalRFModule::set_power_inverted(
                    diagnostics_.input_setup().external_module_inverted);
            }
            ExternalRFModule::power_off();
        }
        if constexpr (has_internal_rf) {
            internal_.deactivate();
        }
        output_ = RadioOutput::off;
        radio_message_ = nullptr;
        if ((output != RadioOutput::off) && !storage_.models.editable()) {
            radio_message_ = storage_.models.message();
            return;
        }
        if ((output != RadioOutput::off) && fixed_switch_update_pending()) {
            radio_message_ = coretx::ui::tr::uart_save_switches;
            return;
        }
        if ((output != RadioOutput::off) && model_review_required()) {
            radio_message_ = coretx::ui::tr::model_review_blocked;
            return;
        }
        if ((output != RadioOutput::off) &&
            (!input_applied_ || ((storage_.input.status() != SettingsStatus::ready) &&
                                 (storage_.input.status() != SettingsStatus::empty) &&
                                 (storage_.input.status() != SettingsStatus::saved) &&
                                 (storage_.input.status() != SettingsStatus::missing)))) {
            radio_message_ = storage_.input.message();
            return;
        }
        if (!minimal_ui && (output == RadioOutput::external) &&
            !diagnostics_.input_setup().external_module && !auxiliary_crsf_enabled()) {
            radio_message_ = coretx::ui::tr::inputs_module_disabled;
            return;
        }
        if (((output == RadioOutput::internal) && !has_internal_rf) ||
            ((output == RadioOutput::external) && !has_external_rf)) {
            radio_message_ = coretx::ui::tr::radio_not_built;
            return;
        }
        if constexpr (has_compact_crsf) {
            if (output == RadioOutput::external &&
                !ExternalRFModule::set_baud(supported_crsf_baud(diagnostics_.input_setup().crsf_baud))) {
                radio_message_ = coretx::ui::tr::bad_request;
                return;
            }
        }
        output_ = output;
        if constexpr (has_external_rf) {
            if (output == RadioOutput::external) {
                if (!has_second_external_rf || diagnostics_.input_setup().external_module) {
                    ExternalRFModule::initialize(now);
                    observe_crsf_sensors<ExternalRFModule>(0);
                    select_crsf_voltage<ExternalRFModule>(diagnostics_.model().rx_voltage(0));
                }
                for_each_auxiliary_crsf(
                    [&]<typename Module, std::size_t Index, auto, auto Enabled, auto Baud>() {
                        if (!(diagnostics_.input_setup().*Enabled)) {
                            return;
                        }
                        Module::initialize(now);
                        observe_crsf_sensors<Module>(Index);
                        select_crsf_voltage<Module>(diagnostics_.model().rx_voltage(Index));
                        if (!Module::set_baud(
                                supported_crsf_baud(diagnostics_.input_setup().*Baud), now)) {
                            radio_message_ = coretx::ui::tr::bad_request;
                        }
                    });
            }
            if constexpr (!minimal_ui) {
                if ((output == RadioOutput::external) && storage_.models.loaded() &&
                    (!has_second_external_rf || diagnostics_.input_setup().external_module) &&
                    !ExternalRFModule::set_baud(
                        supported_crsf_baud(diagnostics_.input_setup().crsf_baud), now)) {
                    radio_message_ = coretx::ui::tr::bad_request;
                }
            }
        }
        if constexpr (has_internal_rf) {
            if (output == RadioOutput::internal) {
                if (internal_.error() != Afhds2aError::none) {
                    initialize_internal_rf(now);
                }
                internal_.activate();
            }
        }
        (void)now;
    }
    constexpr void handle(const Key key, const TimestampUs now) noexcept {
        if constexpr (features::web_input_help) {
            if (key != Key::none) {
                ++web_input_.revision;
            }
        }
        if (key != Key::none) {
            dashboard_draw_.reset();
        }
#if CORETX_ELRS_BIND_MANAGER
        if constexpr (has_external_rf) {
            if (elrs_bind_page()) {
                const bool leaving = key == Key::page || key == Key::page_back ||
                    key == Key::radio_setup || key == Key::model_setup || key == Key::telemetry;
                if (leaving && bind_dashboard_.active()) return;
                if (!leaving && bind_dashboard_.handle(key, storage_.bind_history,
                    [&](unsigned link, ElrsBindTarget target) {
                        return bind_endpoint(link, target, now);
                    }, crsf_count)) {
                    request_redraw(now);
                    return;
                }
                if (key == Key::cancel || key == Key::cancel_long) {
                    diagnostics_.handle(Key::down);
                    request_redraw(now);
                    return;
                }
            }
        }
#endif
        if constexpr (features::pocket) {
            if (key != Key::none) {
                pocket_shortcuts_.notice_at.reset();
            }
            if (key == Key::radio_setup || key == Key::model_setup || key == Key::telemetry) {
                if (dashboard_touch() && !crsf_dashboard_busy()) {
                    if (key == Key::telemetry) {
                        if (!diagnostics_.toggle_telemetry_page(pocket_shortcuts_.return_page)) {
                            pocket_shortcuts_.notice_at = now;
                        } else {
                            if constexpr (has_telemetry_dashboard) {
                                telemetry_dashboard_.reset();
                            }
                            if constexpr (features::output_names) {
                                output_dashboard_.reset_paths();
                            }
                        }
                    } else {
                        menu_.open(key == Key::radio_setup ? MenuScreen::radio : MenuScreen::setup);
                        radio_message_ = nullptr;
                    }
                    if constexpr (has_multiswitch) {
                        crsf_.multiswitch.select = false;
                    }
                    request_redraw(now);
                }
                return;
            }
        }
        if constexpr (features::x9e || features::pocket) {
            if (key == Key::page || (features::pocket && key == Key::page_back)) {
                if (dashboard_touch() && !crsf_dashboard_busy()) {
                    output_dashboard_.reset_paths();
                    if constexpr (has_telemetry_dashboard) {
                        telemetry_dashboard_.reset();
                    }
                    if constexpr (has_multiswitch) {
                        crsf_.multiswitch.select = false;
                    }
                    const auto previous_page = diagnostics_.page();
                    diagnostics_.handle(key == Key::page_back ? Key::up : Key::down);
                    if constexpr (features::pocket) {
                        if (diagnostics_.on_telemetry_page() && previous_page != diagnostics_.page()) {
                            pocket_shortcuts_.return_page = previous_page;
                        }
                    }
                    request_redraw(now);
                }
                return;
            }
        }
        if constexpr (has_telemetry_dashboard) {
            if (!telemetry_dashboard_page()) {
                telemetry_dashboard_.reset();
            } else if (telemetry_dashboard_.handle(key, telemetry_.entries(), storage_.models,
                                                   sensor_catalog())) {
                return;
            }
        }
        if constexpr (Input::touch) {
            if (handle_touch_dashboard(key, now)) {
                return;
            }
        }
        if constexpr (has_crsf_ui) {
            if constexpr (has_second_external_rf) {
                if (multi_crsf_menu_.visible() ||
                    (crsf_dashboard_page() && output_ == RadioOutput::external)) {
                    if (output_ == RadioOutput::external) {
                        with_crsf_discoveries([&](auto& discovery) {
                            if (crsf_dashboard_page() &&
                                (key == Key::cancel || key == Key::cancel_long) &&
                                multi_crsf_menu_.at_device_root(ExternalRFModule::config(),
                                                               discovery)) {
                                return;
                            }
                            multi_crsf_menu_.handle(key, ExternalRFModule::config(), discovery,
                                                   now);
                        });
                    }
                    return;
                }
            } else if (crsf_dashboard_page() && !Input::touch) {
                if (crsf_.handle_dashboard(key, now, output_ == RadioOutput::external,
                                           radio_message_)) {
                    return;
                }
            } else if (crsf_.menu.visible() && !crsf_dashboard_page()) {
                crsf_.menu.handle(key, ExternalRFModule::config(), now);
                return;
            }
        }
        if constexpr (has_compact_crsf) {
            if (compact_crsf_.visible()) {
                compact_crsf_.handle(key, ExternalRFModule::config(), now);
                return;
            }
        }
        if (input_menu_.visible()) {
            handle_input_menu(key);
            return;
        }
        if constexpr (has_internal_rf) {
            if (((key == Key::cancel) || (key == Key::cancel_long)) &&
                internal_.session().binding()) {
                (void)internal_.bind(now);
                telemetry_.clear(telemetry::Source::afhds2a);
            }
        }
        if constexpr (has_multiswitch) {
            if (const auto slot = multiswitch_slot(); slot && !Input::touch) {
                if constexpr (!has_external_rf) {
                    if ((key == Key::ok) && !crsf_.multiswitch.select && !multiswitch_operable()) {
                        radio_message_ = coretx::ui::tr::control_error;
                        return;
                    }
                }
                if (crsf_.multiswitch.handle(
                        key, multiswitch_operable(), radio_message_,
                        multiswitch_buttons(diagnostics_.model().multiswitch[*slot].layout))) {
                    return;
                }
            }
        }
        if ((key == Key::ok_long ||
             (features::x9e && key == Key::menu && diagnostics_.page() == Diagnostics::overview_page)) &&
            !menu_.visible() &&
            (diagnostics_.phase() == CalibrationPhase::idle)) {
            menu_.open();
            if constexpr (minimal_ui) {
                menu_.offer_input_recovery(storage_.input.can_recover());
            }
            if constexpr (has_multiswitch) {
                crsf_.multiswitch.select = false;
            }
            radio_message_ = nullptr;
            return;
        }
        if (menu_.visible()) {
            handle_menu(key, now);
            return;
        }
        if constexpr (features::output_names) {
            if (diagnostics_.phase() == CalibrationPhase::idle && diagnostics_.on_outputs_page() &&
                output_dashboard_.handle(key, diagnostics_)) {
                request_redraw(now);
                return;
            }
        }
        if constexpr (features::x9e) {
            if (diagnostics_.phase() == CalibrationPhase::idle &&
                ((key == Key::up) || (key == Key::down))) {
                return;
            }
        }
        if constexpr (!minimal_ui) {
            handle_calibration(key, now);
        } else if constexpr (has_multiswitch || has_telemetry_dashboard) {
            if (key == Key::up || key == Key::down) {
                diagnostics_.handle(key);
            }
        }
    }
    // Touch on the dashboard pages: plain taps on the ok/cancel areas flip pages, the CRSF
    // dashboard receives everything else.
    [[nodiscard]] constexpr bool handle_touch_dashboard(const Key key,
                                                        const TimestampUs now) noexcept {
        if (!dashboard_touch()) {
            return false;
        }
        if constexpr (has_crsf_ui) {
            if (crsf_dashboard_page() && ((key != Key::ok_long) || crsf_.menu.editing()) &&
                !((key == Key::cancel) && crsf_.menu.at_device_root(ExternalRFModule::config()))) {
                if (const auto error = crsf_.unavailable(output_ == RadioOutput::external)) {
                    if (key != Key::none) {
                        radio_message_ = error;
                    }
                } else if (key == Key::cancel) {
                    crsf_.menu.back(ExternalRFModule::config(), now);
                } else {
                    crsf_.menu.handle(key, ExternalRFModule::config(), now);
                }
                return true;
            }
        }
        if ((key == Key::ok) || (key == Key::cancel)) {
            diagnostics_.handle(key == Key::cancel ? Key::down : Key::up);
            return true;
        }
        return (key == Key::up) || (key == Key::down);
    }
    [[nodiscard]] constexpr const char* input_storage_error() const noexcept {
        const auto message = storage_.input.message();
        return message ? message : coretx::ui::tr::bad_request;
    }
    [[nodiscard]] constexpr bool save_menu_input_setup(const InputSetup& setup) noexcept {
        if (storage_.input.save(setup)) {
            return true;
        }
        radio_message_ = input_storage_error();
        return false;
    }
    constexpr void handle_input_menu(const Key key) noexcept {
        const auto command = input_menu_.handle(
            key, diagnostics_, output_, storage_.input.writable(), storage_.memory_busy(),
            storage_.input.message(), storage_.input.can_recover());
        if (command == InputMenuCommand::save) {
            if (!save_menu_input_setup(diagnostics_.input_setup())) {
                (void)apply_stored_input_setup(true);
            }
            apply_inputs();
        } else if (command == InputMenuCommand::recover) {
            if constexpr (features::single_model_storage) {
                if (output_ != RadioOutput::off) {
                    radio_message_ = coretx::ui::tr::menu_rf_off;
                    return;
                }
                if (!storage_.models.load_catalog()) {
                    radio_message_ = storage_.models.message();
                    return;
                }
            }
            if (storage_.input.recover(storage_.models.next_hardware_revision())) {
                input_applied_ = false;
                radio_message_ = nullptr;
                if constexpr (minimal_ui) {
                    input_menu_.close();
                }
            } else {
                radio_message_ = input_storage_error();
            }
        } else if (!minimal_ui && command == InputMenuCommand::calibrate) {
            diagnostics_.begin_calibration();
            menu_.handle(Key::cancel_long, storage_.models, diagnostics_, output_);
        }
    }
    [[nodiscard]] bool editor_storage_ready() const noexcept
        requires(features::web_input_help);
    [[nodiscard]] constexpr bool ready_with_rf_off() const noexcept {
        return (output_ == RadioOutput::off) && (state_ == ApplicationState::running) &&
               (recovery_ == Recovery::none) && !shutting_down() && !input_menu_.visible() &&
               (diagnostics_.phase() == CalibrationPhase::idle) && storage_.shutdown_ready() &&
               storage_.models.editable() && !crsf_menu_visible();
    }
    [[nodiscard]] constexpr bool ready_to_enable_rf() const noexcept {
        return ready_with_rf_off() && diagnostics_.calibrated() && diagnostics_.output_valid();
    }
    [[nodiscard]] constexpr bool bench_preview_running() const noexcept {
        if constexpr (has_usb_live) {
            return bench_.state == UsbBenchState::editing || bench_.state == UsbBenchState::decision;
        }
        return false;
    }
    [[nodiscard]] constexpr bool ready_for_usb_bench() const noexcept
        requires(has_usb_live)
    {
        return state_ == ApplicationState::running && !shutting_down() &&
               recovery_ == Recovery::none && !menu_.visible() && !input_menu_.visible() &&
               !crsf_menu_visible() && diagnostics_.phase() == CalibrationPhase::idle &&
               storage_.shutdown_ready() && storage_.models.editable() && !model_review_required() &&
               diagnostics_.calibrated() && diagnostics_.output_valid();
    }
    constexpr void set_bench_state(const UsbBenchState state) noexcept
        requires(has_usb_live)
    {
        if (state == UsbBenchState::off) bench_ = {};
        bench_.state = state;
        bench_.drawn = false;
        redraw_transfer();
    }
    constexpr bool handle_usb_bench_key(const Key key, const TimestampUs now) noexcept {
        if constexpr (has_usb_live) {
            const auto state = bench_.state;
            if (state == UsbBenchState::off) return false;
            const bool cancel = key == Key::cancel || key == Key::cancel_long;
            if (state == UsbBenchState::authorize || state == UsbBenchState::editing) {
                if (cancel) usb_bench_end();
                else if (state == UsbBenchState::authorize && key == Key::ok_long &&
                         bench_.drawn && !Display::busy() && ready_for_usb_bench()) {
                    set_bench_state(UsbBenchState::editing);
                }
            } else if ((state == UsbBenchState::decision || state == UsbBenchState::save_error) &&
                       bench_.drawn && !Display::busy()) {
                if (key == Key::ok) {
                    set_bench_state(!bench_.changed ? UsbBenchState::off :
                        storage_.models.save_preview() ? UsbBenchState::saving :
                                                        UsbBenchState::save_error);
                } else if (cancel) {
                    select_output(RadioOutput::off, now);
                    set_bench_state(bench_.changed && storage_.models.discard_preview() ?
                                    UsbBenchState::restoring : UsbBenchState::off);
                }
            }
            return true;
        }
        return false;
    }
#if defined(CORETX_KL16_FLASH_OPTIMIZATIONS) && CORETX_KL16_FLASH_OPTIMIZATIONS
    [[gnu::noinline]]
#endif
    constexpr void handle_menu(const Key key, const TimestampUs now) noexcept {
        // Turning RF off must not depend on EEPROM write progress.
        if ((key == Key::ok) && storage_.settings_busy() &&
            !(minimal_ui && has_external_rf && output_ == RadioOutput::external)) {
            radio_message_ = coretx::ui::tr::saving;
            return;
        }
        const auto command = [&] {
            if constexpr (minimal_ui) {
                return menu_.handle(key, storage_.models, diagnostics_, output_,
                                    model_review_required());
            } else {
                return menu_.handle(key, storage_.models, diagnostics_, output_);
            }
        }();
        if (command != MenuCommand::none) {
            radio_message_ = nullptr;
        }
        if constexpr (features::x9e) {
            if (command == MenuCommand::reset_top_hf || command == MenuCommand::clear_top_hf_slot) {
                const auto slot = command == MenuCommand::reset_top_hf ? storage_.models.active() :
                                                                       menu_.top_deleted_slot();
                if (slot < models::count) top_.status.reset_hf(slot);
                return;
            }
            if (command == MenuCommand::reset_top_operation) {
                if (top_.loaded) top_.status.reset_operation();
                else radio_message_ = coretx::ui::tr::saving;
                return;
            }
            if (command == MenuCommand::top_battery) {
                const auto setup = menu_.requested_top_battery();
                if (setup != storage_.top.battery.value() && !storage_.top.battery.save(setup)) {
                    radio_message_ = coretx::ui::tr::bad_request;
                }
                return;
            }
        }
        if (!minimal_ui && command == MenuCommand::calibrate) {
            if (!storage_.calibration.busy() && !storage_.models.busy()) {
                diagnostics_.begin_calibration();
            }
            menu_.handle(Key::cancel_long, storage_.models, diagnostics_, output_);
        } else if (command == MenuCommand::input_setup) {
            input_menu_.open();
        } else if constexpr (has_i6_uart) {
            if constexpr (has_compact_crsf) {
                if (command == MenuCommand::crsf_config) {
                    if (output_ == RadioOutput::external && ExternalRFModule::error() == CrsfError::none) {
                        compact_crsf_.open(ExternalRFModule::config(), now);
                    } else {
                        radio_message_ = coretx::ui::tr::crsf_select_external;
                    }
                    return;
                }
            }
            if constexpr (has_internal_rf || has_external_rf) {
                if (command == MenuCommand::model_review) {
                    radio_message_ = confirm_model_review();
                    return;
                }
                if (command == MenuCommand::output) {
                    if (output_ != RadioOutput::off) {
                        select_output(RadioOutput::off, now);
                    } else if (!ready_to_enable_rf()) {
                        radio_message_ = coretx::ui::tr::bad_request;
                    } else if (settings_.output == RadioOutput::off) {
                        radio_message_ = coretx::ui::tr::uart_select_rf;
                    } else {
                        select_output(settings_.output, now);
                    }
                    return;
                }
            }
            if constexpr (has_internal_rf) {
                if (command == MenuCommand::bind) {
                    if (!storage_.shutdown_ready() || !diagnostics_.output_valid()) {
                        radio_message_ = coretx::ui::tr::bad_request;
                    } else {
                        bind_internal(now);
                    }
                    return;
                }
                if constexpr (features::web_input_help) {
                    if (command == MenuCommand::receiver_output) {
                        set_receiver_output(settings_.receiver_output == afhds2a::ReceiverOutput::ibus
                                                ? afhds2a::ReceiverOutput::sbus
                                                : afhds2a::ReceiverOutput::ibus);
                        return;
                    }
                }
            }
            if (command == MenuCommand::serial_model_transfer) {
                menu_.handle(Key::cancel_long, storage_.models, diagnostics_, output_);
                if (transfer_ready(storage_.models.active())) {
                    uart_transfer_.arm(now);
                    dashboard_draw_.reset();
                    request_redraw(now);
                } else {
                    radio_message_ = coretx::ui::tr::bad_request;
                }
            }
        } else if constexpr (!minimal_ui) {
            handle_full_menu(command, now);
        }
    }

#if defined(CORETX_KL16_FLASH_OPTIMIZATIONS) && CORETX_KL16_FLASH_OPTIMIZATIONS
    [[gnu::noinline]]
#endif
    constexpr void initialize_internal_rf(const TimestampUs now) noexcept {
        internal_.initialize(settings_.transmitter, settings_.receiver, now,
                             settings_.channel_mode, settings_.receiver_output);
    }

    constexpr void set_receiver_output(const afhds2a::ReceiverOutput output) noexcept {
        if constexpr (has_internal_rf) {
            if (output_ != RadioOutput::off) {
                radio_message_ = coretx::ui::tr::menu_rf_off;
                return;
            }
            settings_.receiver_output = output;
            internal_.set_receiver_output(output);
            save_radio();
        }
    }

    constexpr void bind_internal(const TimestampUs now) noexcept {
        if constexpr (has_internal_rf) {
            radio_message_ = output_ != RadioOutput::internal
                                 ? coretx::ui::tr::radio_select_internal
                             : !internal_.bind(now) ? coretx::ui::tr::not_initialized
                                                    : nullptr;
            if (!radio_message_) {
                telemetry_.clear(telemetry::Source::afhds2a);
            }
        } else {
            radio_message_ = coretx::ui::tr::radio_not_built;
        }
    }

    [[nodiscard]] constexpr bool save_and_apply_menu_input_setup(const InputSetup& setup) noexcept {
        if (!save_menu_input_setup(setup)) {
            return false;
        }
        if (!diagnostics_.set_input_setup(setup)) {
            radio_message_ = coretx::ui::tr::bad_request;
            return false;
        }
        apply_inputs();
        return true;
    }

    constexpr void handle_full_menu(const MenuCommand command, const TimestampUs now) noexcept {
        switch (command) {
        case MenuCommand::reset_top_hf:
        case MenuCommand::reset_top_operation:
        case MenuCommand::top_battery:
        case MenuCommand::clear_top_hf_slot:
            break;
        case MenuCommand::rx_voltage_changed:
            if constexpr (features::x9e && has_external_rf) {
                if (output_ == RadioOutput::external) {
                    const auto link = menu_.changed_rx_voltage_link();
                    const auto selection = diagnostics_.model().rx_voltage(link);
                    const auto& setup = diagnostics_.input_setup();
                    if (link == 0 && (!has_second_external_rf || setup.external_module)) {
                        select_crsf_voltage<ExternalRFModule>(selection);
                    }
                    for_each_auxiliary_crsf([&]<typename Module, std::size_t Index, auto,
                                               auto Enabled, auto>() {
                        if (link == Index && setup.*Enabled) {
                            select_crsf_voltage<Module>(selection);
                        }
                    });
                }
            }
            break;
        case MenuCommand::output:
            select_output(menu_.requested_output(), now);
            settings_.output = output_;
            save_radio();
            break;
        case MenuCommand::format:
            settings_.channel_mode = menu_.requested_format();
            if constexpr (has_internal_rf) {
                internal_.set_channel_mode(settings_.channel_mode);
            }
            save_radio();
            break;
        case MenuCommand::receiver_output:
            set_receiver_output(menu_.requested_receiver_output());
            break;
        case MenuCommand::bind:
            bind_internal(now);
            break;
        case MenuCommand::baud: {
            auto setup = diagnostics_.input_setup();
            setup.crsf_baud = menu_.requested_baud();
            if (output_ != RadioOutput::off) {
                radio_message_ = coretx::ui::tr::menu_rf_off;
            } else if (save_menu_input_setup(setup)) {
                diagnostics_.set_crsf_baud(setup.crsf_baud);
            }
            break;
        }
        case MenuCommand::auxiliary_crsf_setting: {
            constexpr auto& links = menu_detail::auxiliary_crsf_settings<CrsfModules>;
            const auto index = menu_.requested_auxiliary_crsf();
            if (output_ != RadioOutput::off) {
                radio_message_ = coretx::ui::tr::menu_rf_off;
                break;
            }
            if (index >= links.size() || diagnostics_.phase() != CalibrationPhase::idle) {
                radio_message_ = coretx::ui::tr::bad_request;
                break;
            }
            const auto& link = links[index];
            auto setup = diagnostics_.input_setup();
            if (menu_.requested_auxiliary_crsf_baud()) {
                setup.*link.baud = menu_.requested_baud();
            } else {
                setup.*link.enabled = menu_.requested_baud() != 0;
            }
            (void)save_and_apply_menu_input_setup(setup);
            break;
        }
        case MenuCommand::model_review:
            radio_message_ = confirm_model_review();
            break;
        case MenuCommand::trim_beep: {
            auto setup = diagnostics_.input_setup();
            setup.trim_beep = !setup.trim_beep;
            if (save_menu_input_setup(setup)) {
                diagnostics_.set_trim_beep(setup.trim_beep);
            }
            break;
        }
        case MenuCommand::backlight_timeout: {
            auto setup = diagnostics_.input_setup();
            setup.backlight_timeout = menu_.requested_backlight_timeout();
            if (save_menu_input_setup(setup)) {
                diagnostics_.set_backlight_timeout(setup.backlight_timeout);
            }
            break;
        }
        case MenuCommand::external_module:
        case MenuCommand::external_module_polarity: {
            auto setup = diagnostics_.input_setup();
            const bool polarity = command == MenuCommand::external_module_polarity;
            if (polarity) {
                setup.external_module_inverted =
                    input_profile.external_module_active_high != menu_.requested_module_positive();
            } else {
                setup.external_module = !setup.external_module;
            }
            if (polarity && output_ != RadioOutput::off) {
                radio_message_ = coretx::ui::tr::menu_rf_off;
            } else if (diagnostics_.phase() != CalibrationPhase::idle) {
                radio_message_ = coretx::ui::tr::bad_request;
            } else if (save_and_apply_menu_input_setup(setup) && polarity) {
                select_output(RadioOutput::off, now);
            }
            break;
        }
        case MenuCommand::bluetooth:
        case MenuCommand::bluetooth_baud: {
            if constexpr (has_bluetooth) {
                auto setup = diagnostics_.input_setup();
                if (command == MenuCommand::bluetooth) {
                    setup.bluetooth = !setup.bluetooth;
                } else {
                    setup.bluetooth_baud = menu_.requested_baud();
                }
                if (diagnostics_.phase() != CalibrationPhase::idle) {
                    radio_message_ = coretx::ui::tr::bad_request;
                    break;
                }
                if (!save_menu_input_setup(setup)) {
                    break;
                }
                if (!diagnostics_.set_bluetooth(setup.bluetooth, setup.bluetooth_baud)) {
                    radio_message_ = coretx::ui::tr::bad_request;
                } else {
                    diagnostics_.set_hardware_revision(storage_.input.setup().hardware_revision);
                }
            } else {
                radio_message_ = coretx::ui::tr::radio_not_built;
            }
            break;
        }
        case MenuCommand::crsf_config:
            if constexpr (has_external_rf) {
                if constexpr (has_second_external_rf) {
                    radio_message_ = output_ == RadioOutput::external ? nullptr
                        : coretx::ui::tr::crsf_select_external;
                    if (!radio_message_) {
                        with_crsf_discoveries([&](auto& discovery) {
                            multi_crsf_menu_.open(ExternalRFModule::config(), discovery, now);
                        });
                    }
                } else {
                    radio_message_ = crsf_.unavailable(output_ == RadioOutput::external);
                    if (!radio_message_) {
                        crsf_.menu.open(ExternalRFModule::config(), now);
                    }
                }
            } else {
                radio_message_ = coretx::ui::tr::radio_not_built;
            }
            break;
        case MenuCommand::initialize_models:
            if (features::secure_ui && (output_ != RadioOutput::off)) {
                radio_message_ = coretx::ui::tr::menu_rf_off;
            } else if (!storage_.models.initialize_models()) {
                radio_message_ = storage_.models.message();
            }
            break;
        case MenuCommand::calibrate:
        case MenuCommand::input_setup:
        case MenuCommand::serial_model_transfer:
        case MenuCommand::none:
            break;
        }
    }
    // Without an open menu, keys drive the calibration on the dashboard pages.
    constexpr void handle_calibration(const Key key, const TimestampUs now) noexcept {
        if (key == Key::cancel_long) {
            storage_.calibration.handle(Key::cancel, diagnostics_);
            return;
        }
        if ((key == Key::ok) && storage_.models.busy()) {
            radio_message_ = storage_.models.message();
            return;
        }

        if constexpr (has_internal_rf) {
            if ((key == Key::cancel) && internal_.session().binding()) {
                (void)internal_.bind(now);
                telemetry_.clear(telemetry::Source::afhds2a);
                return;
            }
        }
        if ((key == Key::ok) && storage_.input.owns_memory()) {
            return;
        }
        const auto phase = diagnostics_.phase();
        const auto previous_page = diagnostics_.page();
        if ((phase == CalibrationPhase::range) && (key == Key::ok)) {
            Watchdog::mark(1);
        }
        storage_.calibration.handle(key, diagnostics_);
        if constexpr (features::pocket) {
            if (diagnostics_.on_telemetry_page() && previous_page != diagnostics_.page()) {
                pocket_shortcuts_.return_page = previous_page;
            }
        }
        if ((phase == CalibrationPhase::range) && (key == Key::ok)) {
            Watchdog::mark(2);
            if ((diagnostics_.phase() == CalibrationPhase::idle) && diagnostics_.calibrated() &&
                !storage_.input.save(diagnostics_.input_setup())) {
                radio_message_ = storage_.input.message();
            }
            Watchdog::mark(3);
        }
        (void)now;
    }
    constexpr void present_display() noexcept {
        if constexpr (!paged_lcd) {
            if constexpr (features::pocket) {
                if (const auto started = pocket_shortcuts_.notice_at;
                    started && (Board::now_us() - *started) < 2'000'000_us &&
                    !shutting_down() && recovery_ == Recovery::none && !model_transfer_active()) {
                    draw_notice(coretx::ui::tr::telemetry_page_disabled);
                }
            }
            Display::begin_frame();
        }
    }
    constexpr void begin_menu_band() noexcept {
        if constexpr (!paged_lcd) {
            dashboard_draw_.begin_band(framebuffer_);
        }
    }
    constexpr void finish_menu_band() noexcept {
        if constexpr (!paged_lcd) {
            if (dashboard_draw_.finish_band(framebuffer_)) {
                present_display();
            }
        }
    }
    struct ModelView {
        std::string_view name;
        const char* error;
        bool saving;
    };
    [[nodiscard]] constexpr ModelView model_view() const noexcept {
        const auto& models = storage_.models;
        if constexpr (requires { Probe::message(); }) {
            if (const auto message = Probe::message()) {
                return {"--", message, false};
            }
        }
        const bool scanning_in_background = models.background_loading();
        return {models.loaded() ? std::string_view{models.data().name.data()} : "--",
                !scanning_in_background && (!models.loaded() || !models.editable())
                    ? models.message()
                    : nullptr,
                models.loaded() && models.busy() && !scanning_in_background};
    }
    // Touch or ADC failures take precedence over all other notices.
    [[nodiscard]] constexpr const char* input_notice() const noexcept {
        if (const auto error = input_.message()) {
            return error;
        }
        return error_message(Adc::error());
    }
    // The pending radio message, replaced by an internal RF module failure.
    [[nodiscard]] constexpr const char* radio_notice() const noexcept {
        if constexpr (has_second_external_rf) {
            if (output_ == RadioOutput::external) {
                if (diagnostics_.input_setup().external_module &&
                    ExternalRFModule::error() != CrsfError::none) {
                    return "M1 CRSF";
                }
                std::optional<std::size_t> auxiliary_error{};
                for_each_auxiliary_crsf(
                    [&]<typename Module, std::size_t Index, auto, auto Enabled, auto>() {
                        if (!auxiliary_error && (diagnostics_.input_setup().*Enabled) &&
                            Module::error() != CrsfError::none) {
                            auxiliary_error = Index;
                        }
                    });
                if (auxiliary_error) {
                    auto number = *auxiliary_error + 1;
                    char digits[3]{};
                    std::size_t length{};
                    do {
                        digits[length++] = static_cast<char>('0' + number % 10);
                        number /= 10;
                    } while (number);
                    std::size_t position{};
                    crsf_error_notice_[position++] = 'M';
                    while (length) crsf_error_notice_[position++] = digits[--length];
                    for (const char c : " CRSF") crsf_error_notice_[position++] = c;
                    return crsf_error_notice_.data();
                }
            }
        }
        if constexpr (features::t12 && has_external_rf) {
            if (output_ == RadioOutput::external && ExternalRFModule::error() != CrsfError::none) {
                return coretx::ui::tr::crsf_link;
            }
        }
        if constexpr (has_internal_rf) {
            if (const auto error = internal_.error();
                error != Afhds2aError::none && (!minimal_ui || output_ == RadioOutput::internal)) {
                const auto bus_error = Radio::info().error;
                return (error == Afhds2aError::bus) && (bus_error != A7105Error::none)
                           ? error_message(bus_error)
                           : error_message(error);
            }
        }
        return pending_notice();
    }
    [[nodiscard]] constexpr const char* pending_notice() const noexcept {
        if constexpr (has_bluetooth) {
            if (const auto message = bluetooth_.message()) {
                return message;
            }
        }
        if constexpr (has_external_rf) {
            const auto& arming = diagnostics_.model().elrs_arming;
            if (!radio_message_ && output_ == RadioOutput::external && arming.switch_mode &&
                !arming.condition.enabled()) {
                return coretx::ui::tr::elrs_arm_switch_missing;
            }
        }
        return radio_message_ ? radio_message_
               : (!minimal_ui || has_internal_rf || has_external_rf) && model_review_required() &&
                         diagnostics_.phase() == CalibrationPhase::idle
                   ? coretx::ui::tr::model_review_blocked
                   : nullptr;
    }

    constexpr void render_usb_bench() noexcept
        requires(has_usb_live)
    {
        using namespace coretx::ui::tr;
        framebuffer_.reset_clip();
        framebuffer_.clear();
        framebuffer_.compact();
        framebuffer_.text(0, 0, output_ == RadioOutput::off ? bench_rf_off : bench_rf_on);
        switch (bench_.state) {
        case UsbBenchState::authorize:
            framebuffer_.text(0, 20, bench_authorize);
            framebuffer_.text(0, 42, bench_hold_ok);
            break;
        case UsbBenchState::editing:
            framebuffer_.text(0, 20, bench_live);
            framebuffer_.text(0, 42, bench_end);
            break;
        case UsbBenchState::decision:
        case UsbBenchState::save_error:
            framebuffer_.text(0, 18, bench_.state == UsbBenchState::save_error ?
                                                bench_save_error : bench_decision);
            framebuffer_.text(0, 34, bench_save);
            framebuffer_.text(0, 49, bench_discard);
            break;
        case UsbBenchState::saving: framebuffer_.text(0, 20, models_saving); break;
        case UsbBenchState::restoring: framebuffer_.text(0, 20, models_loading_one); break;
        case UsbBenchState::off: break;
        }
        framebuffer_.compact(false);
        dashboard_draw_.reset();
        present_display();
        bench_.drawn = true;
    }
    constexpr void render() noexcept {
        if (shutting_down()) {
            render_shutdown();
            dashboard_draw_.reset();
            present_display();
            return;
        }
        if (recovery_ != Recovery::none) {
            render_recovery();
            dashboard_draw_.reset();
            present_display();
            return;
        }
        if constexpr (features::single_model_storage) {
            if (storage_.models.replacing_model()) {
                framebuffer_.reset_clip();
                framebuffer_.clear();
                framebuffer_.compact(false);
                framebuffer_.text(0, 20, storage_.models.message());
                dashboard_draw_.reset();
                present_display();
                return;
            }
        }
        if constexpr (features::model_transfer) {
            if constexpr (has_usb_live) {
                if (bench_.state != UsbBenchState::off) {
                    render_usb_bench();
                    return;
                }
            }
            if (model_transfer_active()) {
                framebuffer_.clear();
                framebuffer_.compact();
                constexpr bool serial = features::raw_serial || has_i6_uart;
                framebuffer_.text(0, 0, serial ? "UART" : "USB");
                auto receiving =
                    serial ? coretx::ui::tr::uart_receiving : coretx::ui::tr::usb_receiving;
                auto confirmation = coretx::ui::tr::usb_replace_model;
                if constexpr (has_i6_uart) {
                    if (uart_transfer_.has_input_settings()) {
                        confirmation = coretx::ui::tr::uart_save_inputs;
                    } else if (uart_transfer_.calibration()) {
                        confirmation = coretx::ui::tr::uart_save_cal;
                    }
                }
                const auto state = transfer_.state();
                if constexpr (has_usb_live) {
                    if (usb_live_active_ && state == UsbTransferState::idle) {
                        receiving = coretx::ui::tr::usb_live_edit;
                    }
                }
                const bool dfu = (state == UsbTransferState::dfu_confirm) ||
                                 (state == UsbTransferState::dfu_approved);
                framebuffer_.text(0, 20,
                                  (has_i6_uart && state == UsbTransferState::idle)
                                      ? coretx::ui::tr::uart_wait_adapter
                                  : dfu ? coretx::ui::tr::usb_start_dfu
                                  : state == UsbTransferState::confirm
                                      ? confirmation
                                  : state == UsbTransferState::saving
                                      ? coretx::ui::tr::models_saving
                                      : receiving);
                const bool pending = transfer_.pending_confirmation();
                if (pending || state == UsbTransferState::receiving ||
                    (has_i6_uart && state == UsbTransferState::idle)) {
                    if (pending) {
                        framebuffer_.text(0, 50, "OK");
                    }
                    framebuffer_.text(72, 50, coretx::ui::tr::touch_cancel);
                    if (pending) {
                        transfer_.mark_confirmation_drawn();
                    }
                }
                framebuffer_.compact(false);
                dashboard_draw_.reset();
                present_display();
                return;
            }
        }
#if CORETX_ELRS_BIND_MANAGER
        if constexpr (has_external_rf) {
            if (elrs_bind_page()) {
                begin_menu_band();
                bind_dashboard_.render(framebuffer_, storage_.bind_history,
                                       bind_link_label(bind_dashboard_.link()));
                finish_menu_band();
                return;
            }
        }
#endif
        if constexpr (has_crsf_ui) {
            if (crsf_menu_visible() || crsf_dashboard_page()) {
                begin_menu_band();
                render_crsf();
                finish_menu_band();
                return;
            }
        }
        if constexpr (has_compact_crsf) {
            if (compact_crsf_.visible()) {
                begin_menu_band();
                compact_crsf_.render(ExternalRFModule::config(), framebuffer_, Board::now_us());
                finish_menu_band();
                return;
            }
        }
        if (input_menu_.visible()) {
            begin_menu_band();
            input_menu_.render(diagnostics_, framebuffer_, storage_.input.message(),
                               storage_.input.can_recover());
            if (const auto notice = pending_notice()) {
                draw_notice(notice);
            }
            finish_menu_band();
            return;
        }
        if (menu_.visible()) {
            // A new encoder detent can restart a banded redraw before any frame is shown.
            const bool whole_setup = features::x9e && !paged_lcd && !minimal_ui &&
                                     menu_.screen() == MenuScreen::setup;
            if (!whole_setup) begin_menu_band();
            bool binding = false;
            if constexpr (has_internal_rf) {
                binding = internal_.session().binding();
            }
            if constexpr (minimal_ui) {
                menu_.render(storage_.models, diagnostics_, output_, framebuffer_, binding,
                             model_review_required());
            } else {
                menu_.render(storage_.models, diagnostics_, output_, framebuffer_, binding,
                             Input::touch);
            }
            const auto input_error = input_notice();
            if (const auto notice = input_error ? input_error : radio_notice()) {
                draw_notice(notice);
            }
            if (whole_setup) {
                dashboard_draw_.reset();
                present_display();
            } else {
                finish_menu_band();
            }
            return;
        }
        const auto model = model_view();
        if constexpr (has_telemetry_dashboard) {
            if (telemetry_dashboard_page()) {
                begin_menu_band();
                telemetry_dashboard_.render(framebuffer_, diagnostics_.model().telemetry_dashboard,
                                            telemetry_, Board::now_us(), sensor_catalog());
                finish_menu_band();
                return;
            }
        }
        if constexpr (has_multiswitch) {
            if (const auto slot = multiswitch_slot()) {
                begin_menu_band();
                render_multiswitch_page(*slot, model);
                finish_menu_band();
                return;
            }
        }
        if constexpr (!minimal_ui) {
            if ((diagnostics_.page() == Diagnostics::overview_page) &&
                (diagnostics_.phase() == CalibrationPhase::idle) && !input_notice() &&
                !model.error && diagnostics_.calibrated() && diagnostics_.output_valid()) {
                render_overview_page(model.name);
                return;
            }
        }
        dashboard_draw_.reset();
        render_dashboard_page(model);
        present_display();
    }
    enum class Recovery : std::uint8_t { none, choice, confirm, resetting, converting, power_off };
    constexpr void handle_recovery(Key key, const TimestampUs now) noexcept {
        if ((recovery_ == Recovery::resetting) || (recovery_ == Recovery::converting) ||
            (recovery_ == Recovery::power_off)) {
            return;
        }
        if ((key == Key::up) || (key == Key::down)) {
            const std::uint8_t last =
                (recovery_ == Recovery::choice) && storage_.models.can_convert() ? 2 : 1;
            if ((key == Key::down) && (recovery_selected_ < last)) {
                ++recovery_selected_;
            } else if ((key == Key::up) && (recovery_selected_ > 0)) {
                --recovery_selected_;
            }
        } else if ((key == Key::cancel) || (key == Key::cancel_long)) {
            recovery_ = Recovery::choice;
            recovery_selected_ = false;
        } else if (key == Key::ok) {
            if (recovery_ == Recovery::choice) {
                if (recovery_selected_ == 2) {
                    if (storage_.models.convert_models()) {
                        recovery_ = Recovery::converting;
                    }
                } else {
                    recovery_ = recovery_selected_ ? Recovery::confirm : Recovery::power_off;
                }
                recovery_selected_ = false;
            } else if (!recovery_selected_) {
                recovery_ = Recovery::choice;
            } else if (storage_.models.initialize_models()) {
                recovery_ = Recovery::resetting;
                recovery_selected_ = false;
            }
        }
        if (key != Key::none) {
            request_redraw(now);
        }
    }
    constexpr void render_recovery() noexcept {
        namespace tr = coretx::ui::tr;
        framebuffer_.clear();
        framebuffer_.compact();
        framebuffer_.text(0, 0, tr::models_recovery);
        if (recovery_ == Recovery::power_off) {
            framebuffer_.text(0, 20, tr::models_recovery_switch_off);
            framebuffer_.text(0, 40, tr::models_recovery_converter);
            recovery_drawn_ = true;
        } else if ((recovery_ == Recovery::resetting) || (recovery_ == Recovery::converting)) {
            framebuffer_.text(0, 24, storage_.models.message());
        } else {
            const bool confirm = recovery_ == Recovery::confirm;
            framebuffer_.text(0, 10,
                              confirm ? tr::models_recovery_confirm : storage_.models.message());
            if (const auto version = storage_.models.detected_version(); !confirm && version) {
                const std::uint32_t expected = storage_.models.expected_version();
                framebuffer_.text(0, 20, "Format:");
                framebuffer_.unsigned_number(47, 20, *version);
                framebuffer_.text(56, 20, "->");
                framebuffer_.unsigned_number(92, 20, expected);
            }
            const bool convert = !confirm && storage_.models.can_convert();
            framebuffer_.text(0, 32 + recovery_selected_ * 12, ">");
            framebuffer_.text(8, 32,
                              confirm ? tr::models_recovery_cancel : tr::models_recovery_off);
            framebuffer_.text(8, 44,
                              confirm ? tr::models_recovery_delete : tr::models_recovery_reset);
            if (convert) {
                framebuffer_.text(8, 56, tr::models_recovery_convert);
            }
        }
        framebuffer_.compact(false);
    }
    constexpr void render_shutdown() noexcept {
        framebuffer_.clear();
        const auto error = shutdown_error();
        if constexpr (has_power) {
            if (!error && !power_.animation_done(Board::now_us())) {
                power_.render(framebuffer_, Board::now_us());
                return;
            }
        }
        framebuffer_.compact();
        framebuffer_.text(0, 0, coretx::ui::tr::power_off);
        framebuffer_.text(0, 20, error ? error : coretx::ui::tr::saving);
        if (error && (error != coretx::ui::tr::power_off_error)) {
            framebuffer_.text(0, 48, coretx::ui::tr::power_off_error);
        }
        framebuffer_.compact(false);
    }
    constexpr void render_crsf() noexcept {
        const bool dashboard = crsf_dashboard_page();
        const char* const navigation_help = !dashboard ? nullptr
                                            : !crsf_.dashboard_interacting
                                                ? coretx::ui::tr::crsf_dashboard_help
                                                : coretx::ui::tr::crsf_dashboard_active_help;
        if constexpr (has_second_external_rf) {
            with_crsf_discoveries([&](auto& discovery) {
                multi_crsf_menu_.render(ExternalRFModule::config(), discovery, framebuffer_,
                                       Board::now_us(), dashboard && crsf_.dashboard_interacting,
                                       navigation_help, false);
            });
        } else {
            crsf_.menu.render(ExternalRFModule::config(), framebuffer_, Board::now_us(),
                              dashboard && crsf_.dashboard_interacting, navigation_help,
                              dashboard && Input::touch);
        }
        const auto input_error = input_notice();
        const auto notice = dashboard && (output_ != RadioOutput::external)
                                ? coretx::ui::tr::crsf_select_external
                            : input_error ? input_error
                                          : pending_notice();
        if (notice) {
            draw_notice(notice);
        }
    }
    constexpr void render_multiswitch_page(const std::size_t slot,
                                           const ModelView& model) noexcept {
        const auto& page = diagnostics_.model().multiswitch[slot];
        const auto& state = crsf_.multiswitch;
        const bool operable = multiswitch_operable();
        framebuffer_.clear();
        render_multiswitch(page, slot, state.pages.switches(slot), state.selection(), framebuffer_,
                           Input::touch && operable);
        if constexpr (!minimal_ui) {
            if (const auto pressed = input_.pressed_switch(); pressed && operable) {
                highlight_multiswitch(page.layout, *pressed, framebuffer_);
            }
        }
        framebuffer_.small_text(0, 52, model.name);
        const auto input_error = input_notice();
        const auto message = radio_notice();
        constexpr bool direct = features::x9e || features::pocket;
        const auto key_help =
            !state.select ? coretx::ui::tr::multiswitch_help
            : page.controls[state.selected].condition().enabled()
                ? (direct ? coretx::ui::tr::multiswitch_direct_bound_help
                          : coretx::ui::tr::multiswitch_bound_help)
                : (direct ? coretx::ui::tr::multiswitch_direct_help
                          : coretx::ui::tr::multiswitch_select_help);
        if constexpr (minimal_ui || !has_external_rf) {
            const auto notice = input_error ? input_error : model.error ? model.error
                                : message ? message
                                : !diagnostics_.calibrated() ? coretx::ui::tr::need_cal
                                : !operable ? coretx::ui::tr::control_error
                                : key_help;
            framebuffer_.small_text(0, 58, notice);
        } else {
            const auto notice =
                input_error               ? input_error
                : model.error             ? model.error
                : model_review_required() ? coretx::ui::tr::model_review_blocked
                : (output_ == RadioOutput::external) &&
                  (!has_second_external_rf || diagnostics_.input_setup().external_module) &&
                  (ExternalRFModule::error() != CrsfError::none)
                    ? coretx::ui::tr::crsf_link
                : message                     ? message
                : !diagnostics_.calibrated()   ? coretx::ui::tr::need_cal
                : !diagnostics_.valid()        ? coretx::ui::tr::wait_for_adc
                : !diagnostics_.output_valid() ? coretx::ui::tr::control_error
                : !operable                    ? coretx::ui::tr::crsf_select_external
                : Input::touch                 ? coretx::ui::tr::multiswitch_touch_help
                                               : key_help;
            framebuffer_.small_text(0, 58, notice);
        }
    }
    [[nodiscard]] constexpr ArmingIndicator arming_indicator(const TimestampUs now) const noexcept {
        if constexpr (!has_external_rf) {
            return ArmingIndicator::hidden;
        } else {
            if (settings_.output == RadioOutput::internal) return ArmingIndicator::hidden;
            if (settings_.output != RadioOutput::external || output_ != RadioOutput::external ||
                state_ != ApplicationState::running ||
                !diagnostics_.output_valid() || shutting_down() ||
                (now - sampled_at_) >= DurationUs{10'000} ||
                (now - arming_updated_at_) >= DurationUs{10'000}) {
                return ArmingIndicator::unknown;
            }
            const auto& model = diagnostics_.model();
            const auto& channels = diagnostics_.evaluation().frame.channels;
            const auto blocks = model.crsf_channel_blocks();
            std::optional<bool> result{};
            bool invalid{};
            const auto add_link = [&](const std::size_t link, const CrsfError error) {
                if (error != CrsfError::none) {
                    invalid = true;
                    return;
                }
                const auto offset = link < blocks.size() && blocks[link] ? crsf::CRSF_NUM_CHANNELS : 0U;
                const bool armed = model.elrs_arming.switch_mode
                                       ? elrs_arming_.armed()
                                       : crsf::channel_arm_command(channels[offset + 4]);
                if (result && *result != armed) invalid = true;
                result = armed;
            };
            if (!has_second_external_rf || diagnostics_.input_setup().external_module) {
                add_link(0, ExternalRFModule::error());
            }
            if constexpr (has_second_external_rf) {
                for_each_auxiliary_crsf(
                    [&]<typename Module, std::size_t Index, auto, auto Enabled, auto>() {
                        if (diagnostics_.input_setup().*Enabled) add_link(Index, Module::error());
                    });
            }
            return invalid || !result ? ArmingIndicator::unknown
                 : *result             ? ArmingIndicator::armed
                                       : ArmingIndicator::disarmed;
        }
    }

    constexpr void render_overview_page(const std::string_view model_name) noexcept {
        if (!dashboard_draw_.draw_overview(diagnostics_, framebuffer_, telemetry_, output_,
                                           storage_.models.active(), model_name, crsf_count,
                                           [] { return Board::now_us(); },
                                           arming_indicator(Board::now_us()))) {
            return;
        }
        if (storage_.input.message()) {
            draw_notice(storage_.input.message());
        } else if (model_review_required()) {
            draw_notice(coretx::ui::tr::model_review_blocked);
        } else if constexpr (has_second_external_rf) {
            if (const auto notice = radio_notice()) {
                draw_notice(notice);
            }
        } else if constexpr (has_bluetooth) {
            if (const auto message = bluetooth_.message()) {
                draw_notice(message);
            }
        }
        present_display();
    }
    constexpr void render_dashboard_page(const ModelView& model) noexcept {
        const bool outputs = features::output_names && diagnostics_.phase() == CalibrationPhase::idle &&
            diagnostics_.on_outputs_page() && !input_.message() &&
            !error_message(Adc::error()) && !model.error;
        if constexpr (features::output_names) {
            if (outputs) output_dashboard_.render(diagnostics_, framebuffer_);
        }
        if (!outputs) render_dashboard(
            diagnostics_, error_message(Adc::error()), framebuffer_,
            {DashboardProbe::state(), DashboardProbe::error(), DashboardProbe::acknowledged(),
             model.saving ? coretx::ui::tr::saving
                          : storage_.calibration.label(diagnostics_.calibrated()),
             Watchdog::resets(), storage_.input.message(), Board::name, Watchdog::last_fault()},
            telemetry_, output_, input_.message(), Board::now_us(), model.name, model.error,
            crsf_count, arming_indicator(Board::now_us()));
        if (!diagnostics_.on_system_page() && storage_.input.message()) {
            draw_notice(storage_.input.message());
        } else if ((!minimal_ui || has_internal_rf || has_external_rf) &&
                 model_review_required() && !input_notice() &&
                 diagnostics_.phase() == CalibrationPhase::idle) {
            draw_notice(coretx::ui::tr::model_review_blocked);
        } else if constexpr (minimal_ui && (has_internal_rf || has_external_rf)) {
            if (const auto notice = radio_notice(); notice && !input_notice()) {
                draw_notice(notice);
            }
        }
        if constexpr (has_bluetooth) {
            if (bluetooth_.message() && !input_notice() && !storage_.input.message()) {
                draw_notice(bluetooth_.message());
            }
        }
    }
    constexpr void draw_notice(const char* const notice) noexcept {
        framebuffer_.rectangle(0, 58, ui::Framebuffer::width, 6, false);
        framebuffer_.small_text(0, 58, notice);
    }
    constexpr ApplicationState fail(const ApplicationFailure failure) noexcept {
        if constexpr (has_bluetooth) {
            bluetooth_.stop();
        }
        Board::power_off();
        Inputs::stop();
        failure_ = failure;
        state_ = ApplicationState::fatal;
        return state_;
    }

    inline static constexpr auto redraw_interval = 20'000_us;
    struct PocketShortcuts {
        std::size_t return_page{};
        std::optional<TimestampUs> notice_at{};
    };
    [[no_unique_address]] std::conditional_t<features::pocket, PocketShortcuts, DisabledFeature>
        pocket_shortcuts_{};
    DashboardDrawProgress dashboard_draw_{};
    [[no_unique_address]] std::conditional_t<features::output_names, OutputDashboard,
                                             DisabledOutputDashboard> output_dashboard_{};
    [[no_unique_address]] Input input_{};
#if CORETX_ELRS_BIND_MANAGER
    [[no_unique_address]] std::conditional_t<has_external_rf, ElrsBindDashboard, DisabledFeature>
        bind_dashboard_{};
#endif
    [[no_unique_address]] std::conditional_t<Input::touch, DisabledFeature, TrimKeys> trim_keys_{};
    StorageSet<Memory, Probe> storage_{[] {
        if constexpr (requires { Board::input_defaults(); }) {
            return Board::input_defaults();
        } else {
            return InputSetup{Board::sb_three_position};
        }
    }()};
    [[no_unique_address]]
    std::conditional_t<features::x9e && (sizeof(Board) > 0),
                       application_detail::X9eTopState, DisabledFeature> top_{};
    InputMenu input_menu_{};
    // Declared after storage_ so that it can refer to the model storage's active model.
    Diagnostics diagnostics_{Board::sb_three_position, storage_.models.data().model};
    std::conditional_t<minimal_ui, MinimalMenu, Menu<CrsfModules>> menu_{};
    [[no_unique_address]]
    std::conditional_t<has_crsf_ui, CrsfUi<ExternalRFModule, has_multiswitch, crsf_count>,
                       std::conditional_t<has_multiswitch,
                                          application_detail::LocalMultiSwitch<crsf_count>,
                                          DisabledFeature>>
        crsf_{};
    [[no_unique_address]]
    std::conditional_t<has_second_external_rf, MultiCrsfMenu<(crsf_count ? crsf_count : 1)>,
                       DisabledFeature> multi_crsf_menu_{};
    [[no_unique_address]]
    mutable std::conditional_t<has_second_external_rf, std::array<char, 10>, DisabledFeature>
        crsf_error_notice_{};
    [[no_unique_address]]
    std::conditional_t<has_compact_crsf, CompactCrsfMenu, DisabledFeature> compact_crsf_{};
    RadioSettings settings_{};
    [[no_unique_address]]
    std::conditional_t<has_external_rf, ElrsArmingState, DisabledFeature> elrs_arming_{};
    [[no_unique_address]]
    std::conditional_t<has_external_rf, TimestampUs, DisabledFeature> arming_updated_at_{};
    [[no_unique_address]]
    std::conditional_t<has_bluetooth, BluetoothControl<Bluetooth>, DisabledFeature> bluetooth_{};
    TelemetryPool telemetry_{};
    [[no_unique_address]]
    std::conditional_t<has_crsf_sensors, crsf::SensorCatalog, DisabledFeature> crsf_sensors_{};
    [[no_unique_address]]
    std::conditional_t<has_telemetry_dashboard, TelemetryDashboard, DisabledFeature>
        telemetry_dashboard_{};
    [[no_unique_address]]
    std::conditional_t<has_internal_rf, InternalRFModule, DisabledFeature> internal_{};
    coretx::ui::Framebuffer& framebuffer_{Display::framebuffer()};
    TimestampUs drawn_at_{};
    TimestampUs sampled_at_{};
    TimestampUs backlight_activity_{};
    ApplicationState state_{ApplicationState::fatal};
    ApplicationFailure failure_{ApplicationFailure::not_initialized};
    RadioOutput output_{};
    const char* radio_message_{};
    bool settings_applied_{};
    bool display_ready_{};
    bool model_applied_{};
    bool input_applied_{};
    bool adc_extended_{};
    bool backlight_on_{};
    bool startup_calibration_checked_{};
    [[no_unique_address]]
    std::conditional_t<application_detail::model_transfer<Board>, ModelTransfer, DisabledFeature>
        transfer_{};
    [[no_unique_address]]
    std::conditional_t<has_i6_uart, UartModelTransfer, DisabledFeature> uart_transfer_{};
    [[no_unique_address]] std::conditional_t<has_usb_live, bool, DisabledFeature> usb_live_active_{};
    struct UsbBench {
        UsbBenchState state{};
        bool drawn{}, changed{};
    };
    [[no_unique_address]] std::conditional_t<has_usb_live, UsbBench, DisabledFeature> bench_{};
    Recovery recovery_{};
    std::uint8_t recovery_selected_{};
    bool recovery_drawn_{};
    [[no_unique_address]]
    std::conditional_t<has_power, Power, DisabledFeature> power_{};
};

} // namespace coretx::firmware
