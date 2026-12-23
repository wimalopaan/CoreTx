// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/calibration_storage.hpp"
#include "boards/common/input_storage.hpp"
#include "boards/common/model_storage.hpp"
#include "boards/common/radio_errors.hpp"
#include "boards/x9e/top_status.hpp"
#if CORETX_ELRS_BIND_MANAGER
#include "boards/common/elrs_bind_history.hpp"
#endif

namespace coretx::firmware {

template <typename Memory> struct X9eTopStorage {
    SettingsStorage<Memory, x9e::OperationCodec> operation;
    SettingsStorage<Memory, x9e::BatteryCodec> battery;

    [[nodiscard]] constexpr bool owns_memory() const noexcept {
        return operation.owns_memory() || battery.owns_memory();
    }
    [[nodiscard]] constexpr bool busy() const noexcept { return operation.busy() || battery.busy(); }
    constexpr void service(const TimestampUs now, const StorageProbeResult probe) noexcept {
        if (!battery.owns_memory()) operation.service(now, probe);
        if (!operation.owns_memory()) battery.service(now, probe);
    }
};

// All EEPROM-backed records share one I2C memory. StorageSet arbitrates which record may use
// the bus and summarizes whether the radio can be switched off without losing data.
template <typename Memory, typename Probe> struct StorageSet {
    explicit constexpr StorageSet(const bool sb_three_position) noexcept
        : input{sb_three_position} {}
    explicit constexpr StorageSet(const InputSetup& defaults) noexcept : input{defaults} {}

    constexpr void initialize(const afhds2a::TxId transmitter_id) noexcept {
        Probe::initialize();
        models.initialize(transmitter_id);
    }

    // Calibration or input settings are being written or own the memory.
    [[nodiscard]] constexpr bool settings_busy() const noexcept {
        return calibration.busy() || input.owns_memory();
    }
    [[nodiscard]] constexpr bool memory_busy() const noexcept {
        if constexpr (features::x9e) {
            if (top.owns_memory()) return true;
        }
#if CORETX_ELRS_BIND_MANAGER
        if (bind_history.owns_memory()) return true;
#endif
        return settings_busy() || models.owns_memory();
    }

    // Probe the memory, then service calibration, input setup and optional sender records.
    constexpr void service_inputs(const TimestampUs now, Diagnostics& diagnostics) noexcept {
        Probe::service(now);
        if constexpr (features::x9e) {
            if (top.owns_memory()) {
                top.service(now, Probe::result());
                return;
            }
        }
#if CORETX_ELRS_BIND_MANAGER
        if (bind_history.owns_memory()) return;
#endif
        const bool model_memory = models.owns_memory();
        if (!model_memory && !input.owns_memory()) {
            calibration.service(now, Probe::result(), diagnostics);
        }
        if (!calibration.busy() && !model_memory) {
            input.service(now, Probe::result());
        }
        if constexpr (features::x9e) {
            if (!model_memory && !calibration.busy() && !input.busy() && !Memory::busy()) {
                top.service(now, Probe::result());
            }
        }
    }
    constexpr void service_models(const TimestampUs now, const Model& active,
                                  const RadioSettings& settings) noexcept {
        if constexpr (features::x9e) {
            if (top.owns_memory()) return;
        }
#if CORETX_ELRS_BIND_MANAGER
        if (bind_history.owns_memory() ||
            (!calibration.busy() && !input.busy() && !models.busy() && !Memory::busy())) {
            bind_history.service(now, Probe::result());
            if (bind_history.owns_memory()) return;
        }
#endif
        if (!calibration.busy() && !input.owns_memory()) {
            models.service(now, Probe::result(), active, settings);
        }
    }

    [[nodiscard]] constexpr bool shutdown_ready() const noexcept {
        if constexpr (features::x9e) {
            if (top.busy()) return false;
        }
#if CORETX_ELRS_BIND_MANAGER
        if (bind_history.busy()) return false;
#endif
        return !calibration.busy() && !input.busy() && !Memory::busy() && !models.busy();
    }
    [[nodiscard]] constexpr const char* shutdown_error() const noexcept {
        if constexpr (requires { Probe::message(); }) {
            if (const auto message = Probe::message()) {
                return message;
            }
        }
        if (Memory::error() != I2cError::none) {
            return error_message(Memory::error());
        }
        if ((Probe::state() == StorageProbeState::not_found) ||
            (Probe::state() == StorageProbeState::failed)) {
            return coretx::ui::tr::models_unique_eeprom;
        }
        const auto failed = [](const SettingsStatus status) constexpr {
            return (status == SettingsStatus::missing) || (status == SettingsStatus::multiple) ||
                   (status == SettingsStatus::io_error) || (status == SettingsStatus::invalid) ||
                   (status == SettingsStatus::version) || (status == SettingsStatus::verify);
        };
        if (failed(calibration.status())) {
            return coretx::ui::tr::power_off_error;
        }
        if (failed(input.status())) {
            return input.message();
        }
        if (models.loaded() && !models.editable()) {
            return models.message() ? models.message() : coretx::ui::tr::power_off_error;
        }
        return nullptr;
    }

    CalibrationStorage<Memory> calibration{};
    InputStorage<Memory> input;
    ModelStorage<Memory> models{};
    [[no_unique_address]] std::conditional_t<features::x9e, X9eTopStorage<Memory>, DisabledFeature>
        top{};
#if CORETX_ELRS_BIND_MANAGER
    ElrsBindHistory<Memory> bind_history{};
#endif
};

} // namespace coretx::firmware
