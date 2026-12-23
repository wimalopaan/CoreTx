// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/crsf_link.hpp"
#include "coretx/core/input_setup.hpp"
#include "coretx/utility/time.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace coretx::firmware {

enum class UsbBenchState : std::uint8_t {
    off, authorize, editing, decision, saving, restoring, save_error,
};

enum class UsbTransferState : std::uint8_t {
    idle,
    receiving,
    confirm,
    approved,
    saving,
    dfu_confirm,
    dfu_approved,
    cancelled
};

class ModelTransfer {
  public:
    [[nodiscard]] constexpr UsbTransferState state() const noexcept { return state_; }
    [[nodiscard]] constexpr bool active() const noexcept { return state_ != UsbTransferState::idle; }
    // An out-of-line predicate costs flash on the dual-RF FS-i6 build.
    [[nodiscard, gnu::always_inline]] constexpr bool pending_confirmation() const noexcept {
        return state_ == UsbTransferState::confirm || state_ == UsbTransferState::dfu_confirm;
    }
    [[nodiscard]] constexpr bool confirmation_drawn() const noexcept { return confirm_drawn_; }

    constexpr void begin() noexcept { state_ = UsbTransferState::receiving; }
    constexpr bool request_confirmation() noexcept {
        if (state_ != UsbTransferState::receiving) {
            return false;
        }
        state_ = UsbTransferState::confirm;
        confirm_drawn_ = false;
        return true;
    }
    constexpr void request_dfu_confirmation() noexcept {
        state_ = UsbTransferState::dfu_confirm;
        confirm_drawn_ = false;
    }
    constexpr void mark_confirmation_drawn() noexcept { confirm_drawn_ = true; }
    constexpr void approve() noexcept {
        state_ = state_ == UsbTransferState::confirm ? UsbTransferState::approved
                                                    : UsbTransferState::dfu_approved;
    }
    constexpr void cancel() noexcept {
        if (state_ == UsbTransferState::receiving || pending_confirmation() ||
            state_ == UsbTransferState::dfu_approved) {
            state_ = UsbTransferState::cancelled;
        }
    }
    constexpr void cancel_for_shutdown() noexcept {
        if (state_ == UsbTransferState::approved) {
            state_ = UsbTransferState::cancelled;
        } else {
            cancel();
        }
    }
    constexpr void begin_save() noexcept { state_ = UsbTransferState::saving; }
    constexpr void end() noexcept { state_ = UsbTransferState::idle; }

  private:
    UsbTransferState state_{UsbTransferState::idle};
    bool confirm_drawn_{};
};

class UartModelTransfer {
  public:
    constexpr void arm(const TimestampUs now) noexcept {
        *this = {};
        armed_at_ = now;
        armed_ = true;
    }
    [[nodiscard]] constexpr bool armed() const noexcept { return armed_; }
    [[nodiscard]] constexpr bool timed_out(const TimestampUs now) const noexcept {
        return (now - armed_at_) >= 60'000'000_us;
    }
    constexpr void disarm() noexcept { armed_ = false; }
    constexpr void activity(const TimestampUs now) noexcept { armed_at_ = now; }
    constexpr void begin_calibration() noexcept { calibration_ = true; }
    [[nodiscard]] constexpr bool calibration() const noexcept { return calibration_; }
    [[nodiscard]] constexpr bool has_input_settings() const noexcept { return input_settings_; }

    constexpr bool confirm_input_settings(const std::span<const std::uint8_t> values,
                                           const InputSetup& current, const bool compact_crsf,
                                           ModelTransfer& transfer) noexcept {
        if (values.size() != 3 &&
            !(compact_crsf && (values.size() == 4 || values.size() == 5) &&
              values[3] <= 1 && (values.size() == 4 || values[4] < crsf_selectable_baudrates))) {
            return false;
        }
        if (values[0] >= backlight_timeouts.size() ||
            static_cast<InputMode>(values[1]) > InputMode::six_position ||
            static_cast<InputMode>(values[2]) > InputMode::six_position ||
            !transfer.request_confirmation()) {
            return false;
        }
        std::copy(values.begin(), values.end(), input_draft_.begin());
        if (values.size() == 3) {
            input_draft_[3] = current.external_module_inverted;
        }
        if (values.size() < 5) {
            input_draft_[4] = current.crsf_baud;
        }
        input_settings_ = true;
        return true;
    }
    constexpr void apply_input_draft(InputSetup& setup) const noexcept {
        setup.backlight_timeout = input_draft_[0];
        setup.modes[4] = static_cast<InputMode>(input_draft_[1]);
        setup.modes[5] = static_cast<InputMode>(input_draft_[2]);
        setup.external_module_inverted = input_draft_[3] != 0;
        setup.crsf_baud = input_draft_[4];
    }
    constexpr void end(const TimestampUs now) noexcept {
        activity(now);
        calibration_ = false;
        input_settings_ = false;
    }

  private:
    TimestampUs armed_at_{};
    bool armed_{};
    bool calibration_{};
    bool input_settings_{};
    std::array<std::uint8_t, 5> input_draft_{};
};

} // namespace coretx::firmware
