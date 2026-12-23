// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/storage_probe.hpp"

#include <array>
#include <span>

namespace coretx::firmware {

struct SdStorage {
    inline static constexpr std::size_t page_size = 64;
    inline static constexpr std::size_t sector_size = 512;
#if defined(CORETX_X9E) && CORETX_X9E
    inline static constexpr std::array<std::uint8_t, 8> signature{'C', 'T', 'X', 'X', '9', 'E', 2, 0};
#elif defined(CORETX_POCKET) && CORETX_POCKET
    inline static constexpr std::array<std::uint8_t, 8> signature{'C', 'T', 'X', 'P', 'K', 'T', 2, 0};
#else
    inline static constexpr std::array<std::uint8_t, 8> signature{'C', 'T', 'X', 'T', '1', '2', 2, 0};
#endif
    static void initialize() noexcept;
    static void probe(TimestampUs now) noexcept;
    static firmware::StorageProbeResult result() noexcept;
    static firmware::StorageProbeState state() noexcept;
    static const char* message() noexcept;
    static bool unavailable_since_startup() noexcept;

    static void select(std::uint8_t) noexcept {}
    static void service(TimestampUs) noexcept {}
    static bool busy() noexcept;
    static firmware::I2cError error() noexcept;
    static bool read(std::uint16_t address, std::span<std::uint8_t> bytes) noexcept;
    static bool write(std::uint16_t address, std::span<const std::uint8_t> bytes) noexcept;
};

struct SdProbe : SdStorage {
    static void service(const TimestampUs now) noexcept { probe(now); }
    static std::uint8_t acknowledged() noexcept { return result().addresses; }
};

struct SdBindHistoryFile {
    inline static constexpr auto page_size = SdStorage::page_size;
    inline static constexpr std::size_t capacity = 8 * page_size;

    static void select(std::uint8_t) noexcept {}
    static void service(TimestampUs) noexcept;
    static bool busy() noexcept;
    static I2cError error() noexcept;
    static bool read(std::uint16_t address, std::span<std::uint8_t> bytes) noexcept;
    static bool write(std::uint16_t address, std::span<const std::uint8_t> bytes) noexcept;
};

} // namespace coretx::firmware
