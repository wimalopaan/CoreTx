// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/ui/translation.hpp"
#include "coretx/utility/time.hpp"

namespace coretx::firmware {

enum class StorageProbeState : std::uint8_t { idle, scanning, found, not_found, failed };
enum class I2cError : std::uint8_t {
    none,
    busy,
    timeout,
    bus,
    arbitration,
    overrun,
    nack,
    invalid_request
};

[[nodiscard]] constexpr const char* error_message(const I2cError error) noexcept {
    switch (error) {
    case I2cError::none:
        return nullptr;
    case I2cError::busy:
        return ui::tr::bus_busy;
    case I2cError::timeout:
        return ui::tr::timeout;
    case I2cError::bus:
        return ui::tr::bus_error;
    case I2cError::arbitration:
        return ui::tr::arbitration;
    case I2cError::overrun:
        return ui::tr::overrun;
    case I2cError::nack:
        return ui::tr::no_ack;
    case I2cError::invalid_request:
        return ui::tr::bad_request;
    }
    return ui::tr::unknown;
}

struct StorageProbeResult {
    inline static constexpr std::uint8_t first_address = 0x50;
    inline static constexpr std::uint8_t last_address = 0x57;
    StorageProbeState state{};
    I2cError error{};
    std::uint8_t addresses{};
};

} // namespace coretx::firmware
