// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/application.hpp"
#include "boards/common/usb_protocol.hpp"

namespace coretx::firmware::usb {

template <typename Link> class Session {
  public:
    template <typename App> void service(App &app, const TimestampUs now) noexcept {
        if (!Link::connected()) {
            parser_.reset();
            upload_.abort();
            export_record_ = nullptr;
            output_size_ = output_sent_ = 0;
            pending_error_ = 0;
            sending_ = false;
            if ((app.usb_transfer_state() != UsbTransferState::saving) || !app.models().busy()) {
                app.usb_end();
            }
            return;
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
        if ((app.usb_transfer_state() == UsbTransferState::receiving ||
             app.usb_transfer_state() == UsbTransferState::confirm) &&
            (now - last_activity_) >= 60'000'000_us) {
            cancel(app, Error::timeout);
        }
        if ((app.usb_transfer_state() == UsbTransferState::approved) && (output_size_ == 0)) {
            if (!upload_.record() || !app.usb_import(*upload_.record())) {
                upload_.abort();
                app.usb_end();
                error(Error::import);
            }
        }
        if ((app.usb_transfer_state() == UsbTransferState::saving) && !app.models().busy() &&
            (output_size_ == 0)) {
            if (app.models().editable()) {
                reply(Reply::saved);
            } else {
                error(Error::storage);
            }
            upload_.abort();
            app.usb_end();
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
        if (sending_) {
            next_data(app);
            return;
        }
        for (unsigned budget = 0; budget < 32; ++budget) {
            std::uint8_t byte{};
            if (Link::read(&byte, 1) != 1) {
                return;
            }
            const auto request = parser_.receive(byte);
            if (request.command != Command::none) {
                last_activity_ = now;
                handle(app, request);
                return;
            }
        }
    }

  private:
    template <typename App> void cancel(App &app, const Error cause) noexcept {
        upload_.abort();
        export_record_ = nullptr;
        sending_ = false;
        app.usb_end();
        pending_error_ = static_cast<std::uint8_t>(cause);
    }
    template <typename App> void handle(App &app, const Request &request) noexcept {
        const auto state = app.usb_transfer_state();
        if ((state == UsbTransferState::saving) ||
            (((state == UsbTransferState::confirm) || (state == UsbTransferState::approved)) &&
             (request.command != Command::abort))) {
            error(Error::busy);
            return;
        }
        switch (request.command) {
        case Command::hello:
            if (state == UsbTransferState::idle) {
                reply(Reply::ok);
            } else {
                error(Error::busy);
            }
            break;
        case Command::get: {
            if ((state != UsbTransferState::idle) || !app.usb_begin(request.slot)) {
                error(Error::unavailable);
                break;
            }
            auto *const record = app.usb_buffer();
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
        case Command::put:
            if ((state != UsbTransferState::idle) || !app.usb_begin(request.slot)) {
                error(Error::unavailable);
            } else if (auto *const buffer = app.usb_buffer();
                     !buffer || !upload_.begin(request, *buffer)) {
                app.usb_end();
                error(Error::put);
            } else {
                reply(Reply::ok);
            }
            break;
        case Command::data:
            if ((state != UsbTransferState::receiving) || !upload_.append(request)) {
                upload_.abort();
                app.usb_end();
                error(Error::data);
            } else {
                reply(Reply::ok);
            }
            break;
        case Command::commit:
            if ((state != UsbTransferState::receiving) || !upload_.finish() || !app.usb_confirm()) {
                upload_.abort();
                app.usb_end();
                error(Error::commit);
            } else {
                reply(Reply::wait);
            }
            break;
        case Command::abort:
            upload_.abort();
            app.usb_end();
            reply(Reply::ok);
            break;
        case Command::invalid:
            upload_.abort();
            app.usb_end();
            error(Error::command);
            break;
        case Command::none:
            break;
        }
    }

    template <typename App> void next_data(App &app) noexcept {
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
    void error(const Error code) noexcept {
        const auto byte = static_cast<std::uint8_t>(code);
        reply(Reply::error, std::span{&byte, 1});
    }
    void reply(const Reply type, const std::span<const std::uint8_t> payload = {}) noexcept {
        output_size_ = encode(static_cast<std::uint8_t>(type), payload, output_);
        output_sent_ = 0;
    }

    Upload upload_{};
    models::Record *export_record_{};
    Parser parser_{};
    std::array<std::uint8_t, frame_size> output_{};
    TimestampUs last_activity_{};
    std::size_t output_size_{}, output_sent_{}, offset_{};
    std::uint8_t pending_error_{};
    bool sending_{};
};
} // namespace coretx::firmware::usb
