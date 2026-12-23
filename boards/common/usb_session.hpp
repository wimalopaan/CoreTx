// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/controls.hpp"
#include "boards/common/model_transfer.hpp"
#include "boards/common/usb_protocol.hpp"
#include "coretx/version.hpp"

namespace coretx::firmware::usb {

template <typename Link, typename Device = void> class Session {
  public:
    template <typename App> void service(App& app, const TimestampUs now) noexcept {
        if (!Link::connected()) {
            end_live(app);
            parser_.reset();
            upload_.abort();
            export_record_ = nullptr;
            output_size_ = output_sent_ = 0;
            pending_error_ = 0;
            sending_ = false;
            dfu_notified_ = false;
            if ((app.usb_transfer_state() != UsbTransferState::saving) || !save_pending(app)) {
                app.usb_end();
            }
            return;
        }
        if constexpr (supports_live<App>) {
            if (live_.discarding) {
                if (app.models().busy()) {
                    return;
                }
                live_.discarding = false;
                if (app.models().editable()) {
                    reply(Reply::ok);
                } else {
                    error(Error::storage);
                }
            }
            if (live_.active && app.usb_transfer_state() != UsbTransferState::saving &&
                (now - last_activity_) >= 8'000'000_us) {
                cancel(app, Error::timeout);
            }
        }
        if constexpr (requires { Link::take_error(); }) {
            if (Link::take_error()) {
                parser_.reset();
                output_size_ = output_sent_ = 0;
                cancel(app, Error::transfer);
            }
        }
        if (app.usb_transfer_state() == UsbTransferState::cancelled) {
            cancel(app, Error::cancelled);
        }
        if constexpr (supports_calibration<App>) {
            if (app.usb_calibration_active() &&
                app.usb_transfer_state() == UsbTransferState::receiving &&
                (now - last_activity_) >= 8'000'000_us) {
                cancel(app, Error::timeout);
            }
        }
        if ((app.usb_transfer_state() == UsbTransferState::receiving ||
             app.usb_transfer_state() == UsbTransferState::confirm ||
             app.usb_transfer_state() == UsbTransferState::dfu_confirm ||
             app.usb_transfer_state() == UsbTransferState::dfu_approved) &&
            (now - last_activity_) >= 60'000'000_us) {
            cancel(app, Error::timeout);
        }
        if ((app.usb_transfer_state() == UsbTransferState::approved) && (output_size_ == 0)) {
            bool saved{};
            if constexpr (supports_calibration<App>) {
                if (app.usb_calibration_active()) {
                    if (!app.usb_calibration_save()) {
                        if (app.usb_transfer_state() == UsbTransferState::receiving) {
                            last_activity_ = now;
                            calibration_sample(app);
                        } else {
                            cancel(app, Error::storage);
                        }
                    }
                    return;
                }
            }
            if constexpr (supports_live<App>) {
                if (live_.active) {
                    saved = app.usb_live_save();
                }
            }
            if (!live_.active) {
                saved = upload_.record() && app.usb_import(*upload_.record());
            }
            if (!saved) {
                cancel(app, Error::import);
            }
        }
        if ((app.usb_transfer_state() == UsbTransferState::saving) && !save_pending(app) &&
            (output_size_ == 0)) {
            bool saved = app.models().editable();
            if constexpr (supports_calibration<App>) {
                if (app.usb_calibration_active()) {
                    saved = app.usb_calibration_saved();
                }
            }
            if (saved) {
                reply(Reply::saved);
            } else {
                error(Error::storage);
            }
            upload_.abort();
            app.usb_end();
            if constexpr (supports_live<App>) {
                if constexpr (requires { app.usb_live_close(); }) {
                    if (live_.active) app.usb_live_close();
                }
                live_ = {};
            }
        }
        if (output_size_ != 0) {
            output_sent_ += Link::write(output_.data() + output_sent_, output_size_ - output_sent_);
            if (output_sent_ == output_size_) {
                output_size_ = output_sent_ = 0;
            }
            return;
        }
        if (pending_error_ != 0) {
            error(static_cast<Error>(pending_error_));
            pending_error_ = 0;
            return;
        }
        if constexpr (has_dfu) {
            if ((app.usb_transfer_state() == UsbTransferState::dfu_approved) && !dfu_notified_) {
                dfu_notified_ = true;
                reply(Reply::ok);
                return;
            }
        }
        if (sending_) {
            next_data(app);
            return;
        }
        for (unsigned budget{0}; budget < 32; ++budget) {
            std::uint8_t byte{};
            if (Link::read(&byte, 1) != 1) {
                return;
            }
            if (const auto request = parser_.receive(byte); request.command != Command::none) {
                last_activity_ = now;
                if constexpr (supports_calibration<App>) {
                    if (handle_calibration(app, request)) {
                        return;
                    }
                }
                if constexpr (supports_live<App>) {
                    if (handle_live(app, request, now)) {
                        return;
                    }
                }
                handle(app, request);
                return;
            }
        }
    }

  private:
    static constexpr bool has_dfu = requires { Device::enter_dfu(); };

    template <typename App>
    inline static constexpr bool supports_live = requires(App& app) { app.usb_live_discard(); };

    template <typename App>
    inline static constexpr bool supports_calibration =
        requires(App& app) { app.usb_calibration_open(); };

    template <typename App> static bool save_pending(const App& app) noexcept {
        if constexpr (supports_calibration<App>) {
            return app.usb_save_pending();
        }
        return app.models().busy();
    }

    template <typename App> void calibration_sample(const App& app) noexcept {
        const auto& diagnostics = app.usb_calibration_diagnostics();
        // Keep the write-capable flag for older FS-i6 browser clients; saves still require confirmation.
        std::array<std::uint8_t, 20> data{
            static_cast<std::uint8_t>((diagnostics.valid() ? 1U : 0U) |
                                      (diagnostics.calibrated() ? 2U : 0U) | 4U),
            static_cast<std::uint8_t>(diagnostics.phase()),
            static_cast<std::uint8_t>(diagnostics.calibration_error()),
            static_cast<std::uint8_t>(diagnostics.bad_axis())};
        for (std::size_t i{}; i < 6; ++i) {
            put_word(data.data() + 4 + 2 * i, diagnostics.raw().analogs[i]);
        }
        for (std::size_t i{}; i < 4; ++i) {
            data[16 + i] = static_cast<std::uint8_t>(diagnostics.raw().switches[i]);
        }
        if constexpr (features::i6_swd_switches) {
            // Presence, then the active-low SE/SF contacts as debounced down positions.
            const auto& switches = diagnostics.raw().switches;
            data[0] = static_cast<std::uint8_t>(
                data[0] | 8U | (switches[auxiliary_count] == SwitchPosition::down ? 16U : 0U) |
                (switches[auxiliary_count + 1] == SwitchPosition::down ? 32U : 0U));
        }
        reply(Reply::calibration, data);
    }

    template <typename App> bool handle_calibration(App& app, const Request& request) noexcept {
        const auto command = request.command;
        if (command == Command::calibration_open) {
            if (live_.active || !app.usb_calibration_open()) {
                error(Error::unavailable);
            } else {
                calibration_sample(app);
            }
            return true;
        }
        if (!app.usb_calibration_active()) {
            return false;
        }
        const auto state = app.usb_transfer_state();
        if (state == UsbTransferState::saving) {
            error(Error::busy);
        } else if (command == Command::abort) {
            app.usb_end();
            reply(Reply::ok);
        } else if (state != UsbTransferState::receiving) {
            error(Error::busy);
        } else if (command == Command::calibration_poll) {
            calibration_sample(app);
        } else if (command == Command::input_settings) {
            const auto& setup = app.usb_calibration_diagnostics().input_setup();
            const std::array data{
                setup.backlight_timeout, static_cast<std::uint8_t>(setup.modes[4]),
                static_cast<std::uint8_t>(setup.modes[5]),
                static_cast<std::uint8_t>((app.usb_input_settings_writable() ? 1U : 0U) |
                                          (features::crsf ? 2U : 0U) |
                                          (app.fixed_switch_update_pending() ? 4U : 0U) |
                                          (features::crsf ? (setup.external_module_inverted ? 24U : 8U) : 0U)),
                supported_crsf_baud(setup.crsf_baud)};
            reply(Reply::input_settings, std::span{data}.first(features::crsf ? 5 : 4));
        } else if (command == Command::input_settings_save) {
            if (app.usb_confirm_input_settings(std::span{request.data}.first(request.size))) {
                reply(Reply::wait);
            } else {
                error(Error::unavailable);
            }
        } else {
            auto phase = CalibrationPhase::idle;
            switch (command) {
            case Command::calibration_start: break;
            case Command::calibration_center: phase = CalibrationPhase::center; break;
            case Command::calibration_save: phase = CalibrationPhase::range; break;
            default:
                error(Error::command);
                return true;
            }
            if (!app.usb_calibration_step(phase)) {
                error(Error::unavailable);
            } else if (phase == CalibrationPhase::range) {
                reply(Reply::wait);
            } else {
                calibration_sample(app);
            }
        }
        return true;
    }

    template <typename App> bool end_live(App& app) noexcept {
        if constexpr (supports_live<App>) {
            if constexpr (requires { app.usb_bench_end(); }) {
                if (live_.bench) {
                    app.usb_bench_end();
                    live_ = {};
                    return false;
                }
            }
            const bool restore = live_.preview && app.usb_transfer_state() != UsbTransferState::saving;
            if constexpr (requires { app.usb_live_close(); }) {
                if (live_.active) app.usb_live_close();
            }
            live_ = {};
            return restore && app.usb_live_discard();
        }
        return false;
    }

    template <typename App>
    bool handle_live(App& app, const Request& request, const TimestampUs now) noexcept {
        const auto command = request.command;
        const auto state = app.usb_transfer_state();
        if constexpr (requires { app.usb_bench_open(); }) {
            if (command == bench_open) {
                if (live_.active || !app.usb_bench_open()) {
                    error(Error::unavailable);
                } else {
                    live_.active = live_.bench = true;
                    const std::array info{static_cast<std::uint8_t>(app.models().active())};
                    reply(Reply::device_info, info);
                }
                return true;
            }
            if (live_.bench) {
                const auto bench = app.usb_bench_state();
                if (command == bench_status) {
                    const std::array status{static_cast<std::uint8_t>(bench)};
                    reply(Reply::bench_status, status);
                    return true;
                }
                if (command == bench_end) {
                    end_live(app);
                    close_upload(app);
                    reply(Reply::ok);
                    return true;
                }
                if (bench == UsbBenchState::editing &&
                    (command == Command::hello || command == Command::get || command == Command::live_put ||
                     command == Command::data || command == Command::live_apply)) {
                    return false;
                }
                error(Error::unavailable);
                return true;
            }
        }
        if (command == Command::live_open) {
            const auto slot = app.models().active();
            if (live_.active || state != UsbTransferState::idle || !app.transfer_ready(slot)) {
                error(Error::unavailable);
            } else {
                if constexpr (requires { app.usb_live_open(); }) {
                    app.usb_live_open();
                }
                live_.active = true;
                app.usb_live_activity(now);
                const std::array info{static_cast<std::uint8_t>(slot), std::uint8_t{1}};
                reply(Reply::device_info, info);
            }
            return true;
        }
        if (!live_.active) {
            return false;
        }
        app.usb_live_activity(now);
        if (command == Command::live_ping) {
            if (state == UsbTransferState::idle) {
                reply(Reply::ok);
            }
            return true;
        }
        if (state == UsbTransferState::saving) {
            error(Error::busy);
            return true;
        }
        switch (command) {
        case Command::abort:
        case Command::live_put:
        case Command::live_apply:
        case Command::data:
            return false;
        case Command::live_save:
            if (state != UsbTransferState::idle || !live_.preview || !app.usb_live_confirm_save()) {
                error(Error::unavailable);
            } else {
                reply(Reply::wait);
            }
            return true;
        case Command::hello:
        case Command::get:
            if (state == UsbTransferState::idle) {
                return false;
            }
            error(Error::busy);
            return true;
        default:
            cancel(app, Error::command);
            return true;
        }
    }

    template <typename App> void cancel(App& app, const Error cause) noexcept {
        end_live(app);
        upload_.abort();
        export_record_ = nullptr;
        sending_ = false;
        dfu_notified_ = false;
        app.usb_end();
        pending_error_ = static_cast<std::uint8_t>(cause);
    }
    template <typename App> void handle(App& app, const Request& request) noexcept {
        const auto state = app.usb_transfer_state();
        const bool live = supports_live<App> && live_.active;
        if (!live) {
            if ((state == UsbTransferState::saving) ||
                (((state == UsbTransferState::confirm) || (state == UsbTransferState::approved)) &&
                 (request.command != Command::abort))) {
                error(Error::busy);
                return;
            }
            if (((state == UsbTransferState::dfu_confirm) ||
                 (state == UsbTransferState::dfu_approved)) &&
                (request.command != Command::abort) && (request.command != Command::dfu_reset)) {
                error(Error::busy);
                return;
            }
            if (request.command == Command::live_put || request.command == Command::live_apply) {
                reject_upload(app, Error::command);
                return;
            }
        }
        if constexpr (!std::is_void_v<Device> && !supports_calibration<App>) {
            if (request.command == transfer_info) {
                if (state == UsbTransferState::idle && app.models().loaded()) {
                    const std::array<std::uint8_t, 4> info{
                        Device::board, static_cast<std::uint8_t>(app.models().active()),
                        models::format_version,
                        static_cast<std::uint8_t>(supports_live<App> |
                            (requires { app.usb_bench_open(); } ? 2 : 0))};
                    reply(Reply::device_info, info);
                } else {
                    error(Error::unavailable);
                }
                return;
            }
        }
        switch (request.command) {
        case Command::hello:
            if (state == UsbTransferState::idle) {
                reply(Reply::ok);
            } else {
                error(Error::busy);
            }
            break;
        case Command::device_info:
            if constexpr (!std::is_void_v<Device>) {
                if (state == UsbTransferState::idle) {
                    std::array<std::uint8_t, 5> info{Device::board, Device::language};
                    put_word(info.data() + 2, coretx::firmware_version);
                    if constexpr (has_dfu) {
                        info[4] = static_cast<std::uint8_t>(Device::dfu_supported());
                    }
                    reply(Reply::device_info, info);
                } else {
                    error(Error::busy);
                }
            } else {
                error(Error::command);
            }
            break;
        case Command::dfu_prepare:
            if constexpr (has_dfu) {
                if (Device::dfu_supported() && app.usb_confirm_dfu()) {
                    dfu_notified_ = false;
                    reply(Reply::wait);
                } else {
                    error(Error::unavailable);
                }
            } else {
                error(Error::command);
            }
            break;
        case Command::dfu_reset:
            if constexpr (has_dfu) {
                if ((state != UsbTransferState::dfu_approved) || !dfu_notified_ ||
                    !app.usb_dfu_ready()) {
                    error(Error::unavailable);
                } else if (!Device::enter_dfu()) {
                    cancel(app, Error::transfer);
                }
            } else {
                error(Error::command);
            }
            break;
        case Command::get: {
            if ((state != UsbTransferState::idle) || !app.usb_begin(request.slot)) {
                error(Error::unavailable);
                break;
            }
            auto* const record = app.usb_buffer();
            if (!record || !app.export_active_model(request.slot, *record)) {
                app.usb_end();
                error(Error::unavailable);
                break;
            }
            export_record_ = record;
            std::array<std::uint8_t, 6> info{};
            put_word(info.data(), static_cast<std::uint16_t>(record->size()));
            put_dword(info.data() + 2, coretx::storage::crc32(*record));
            reply(Reply::info, info);
            offset_ = 0;
            sending_ = true;
            break;
        }
        case Command::live_put:
        case Command::put:
            if ((state != UsbTransferState::idle) || !app.usb_begin(request.slot)) {
                error(Error::unavailable);
            } else if (auto* const buffer = app.usb_buffer();
                     !buffer || !upload_.begin(request, *buffer)) {
                if (live) {
                    cancel(app, Error::put);
                } else {
                    app.usb_end();
                    error(Error::put);
                }
            } else {
                reply(Reply::ok);
            }
            break;
        case Command::data:
            if ((state != UsbTransferState::receiving) || !upload_.append(request)) {
                if (live) {
                    cancel(app, Error::data);
                } else {
                    reject_upload(app, Error::data);
                }
            } else {
                reply(Reply::ok);
            }
            break;
        case Command::live_apply:
        case Command::commit:
            if ((state != UsbTransferState::receiving) || !upload_.finish()) {
                if (live) {
                    cancel(app, Error::import);
                } else {
                    reject_upload(app, Error::commit);
                }
            } else if (live) {
                if constexpr (supports_live<App>) {
                    if (app.usb_live_apply(*upload_.record())) {
                        live_.preview = true;
                        close_upload(app);
                        reply(Reply::live_applied);
                    } else {
                        cancel(app, Error::import);
                    }
                }
            } else if (!app.usb_confirm()) {
                reject_upload(app, Error::commit);
            } else {
                reply(Reply::wait);
            }
            break;
        case Command::abort: {
            const bool had_preview = live && live_.preview;
            close_upload(app);
            if (live) {
                live_.discarding = end_live(app);
            }
            if (!live || !live_.discarding) {
                if (had_preview) {
                    error(Error::storage);
                } else {
                    reply(Reply::ok);
                }
            }
            break;
        }
        case Command::live_open:
        case Command::live_save:
        case Command::live_ping:
        case Command::calibration_open:
        case Command::calibration_poll:
        case Command::calibration_start:
        case Command::calibration_center:
        case Command::calibration_save:
        case Command::input_settings:
        case Command::input_settings_save:
        case Command::invalid:
            reject_upload(app, Error::command);
            break;
        case Command::none:
            break;
        }
    }

    template <typename App> void close_upload(App& app) noexcept {
        upload_.abort();
        app.usb_end();
    }

    template <typename App> void reject_upload(App& app, const Error cause) noexcept {
        close_upload(app);
        error(cause);
    }

    template <typename App> void next_data(App& app) noexcept {
        if (!export_record_) {
            sending_ = false;
            error(Error::transfer);
            return;
        }
        if (offset_ == export_record_->size()) {
            sending_ = false;
            export_record_ = nullptr;
            app.usb_end();
            reply(Reply::end);
            return;
        }
        std::array<std::uint8_t, max_payload> data{};
        put_word(data.data(), static_cast<std::uint16_t>(offset_));
        const auto count = std::min<std::size_t>(32, export_record_->size() - offset_);
        std::copy_n(export_record_->begin() + static_cast<std::ptrdiff_t>(offset_), count,
                    data.begin() + 2);
        offset_ += count;
        reply(Reply::data, std::span{data}.first(count + 2));
    }
#if defined(CORETX_KL16_FLASH_OPTIMIZATIONS) && CORETX_KL16_FLASH_OPTIMIZATIONS
    // Share one implementation even when callers pass constant error codes.
    [[gnu::noinline, gnu::noclone]]
#endif
    void error(const Error code) noexcept {
        const auto byte = static_cast<std::uint8_t>(code);
        reply(Reply::error, std::span{&byte, 1});
    }
    void reply(const Reply type, const std::span<const std::uint8_t> payload = {}) noexcept {
        output_size_ = encode(static_cast<std::uint8_t>(type), payload, output_);
        output_sent_ = 0;
    }

    Upload upload_{};
    models::Record* export_record_{};
    Parser parser_{};
    std::array<std::uint8_t, frame_size> output_{};
    TimestampUs last_activity_{};
    std::size_t output_size_{}, output_sent_{}, offset_{};
    std::uint8_t pending_error_{};
    bool sending_{};
    bool dfu_notified_{};
    struct {
        bool active{}, preview{}, discarding{}, bench{};
    } live_{};
};
} // namespace coretx::firmware::usb
