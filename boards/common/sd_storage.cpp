// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/sd_storage.hpp"

#include "boards/common/model_format.hpp"
#include "coretx/ui/translation.hpp"

#include "ff.h"

#include "diskio.h"

#include <algorithm>
#include <array>

namespace coretx::firmware {
namespace {
using firmware::I2cError;
using firmware::StorageProbeState;
constexpr char path[] = "0:/CORETX.DAT";
constexpr char old_path[] = "0:/CORETX.BIN";
constexpr auto signature = SdStorage::signature;
constexpr auto sector_size = SdStorage::sector_size;
constexpr std::size_t page_count = firmware::models::memory_size / SdStorage::page_size;
static_assert(firmware::models::memory_size % SdStorage::page_size == 0);
constexpr auto file_size = (page_count + 1U) * sector_size;
FATFS volume{};
FIL file{};
std::array<std::uint8_t, sector_size> sector{};
std::size_t created{};
enum class Stage : std::uint8_t { mounting, creating, ready, missing, rename_required, invalid, failed };
Stage stage{};
bool was_ready{};
I2cError operation_error{};

void failure(const Stage cause = Stage::failed) noexcept {
    operation_error = I2cError::bus;
    stage = cause;
}

[[nodiscard]] bool read_at(const FSIZE_t offset, const std::span<std::uint8_t> bytes) noexcept {
    const auto count = static_cast<UINT>(bytes.size());
    UINT read{};
    return f_lseek(&file, offset) == FR_OK && f_read(&file, bytes.data(), count, &read) == FR_OK &&
           read == count;
}

[[nodiscard]] bool write_at(const FSIZE_t offset,
                            const std::span<const std::uint8_t> bytes) noexcept {
    const auto count = static_cast<UINT>(bytes.size());
    UINT written{};
    return f_lseek(&file, offset) == FR_OK &&
           f_write(&file, bytes.data(), count, &written) == FR_OK && written == count;
}

void ready() noexcept {
    was_ready = true;
    stage = Stage::ready;
}

[[nodiscard]] bool valid_request(const std::size_t address, const std::size_t count) noexcept {
    return count != 0 && address + count <= firmware::models::memory_size &&
           address % SdStorage::page_size + count <= SdStorage::page_size;
}

[[nodiscard]] FSIZE_t sector_offset(const std::size_t address) noexcept {
    // Keep journal pages in separate SD sectors, including adjacent A/B settings copies.
    return static_cast<FSIZE_t>((1U + address / SdStorage::page_size) * sector_size);
}
} // namespace

void SdStorage::initialize() noexcept {
    created = 0;
    stage = Stage::mounting;
    was_ready = false;
    operation_error = I2cError::none;
}

void SdStorage::probe(TimestampUs) noexcept {
    if (stage == Stage::mounting) {
        if (const auto mounted = f_mount(&volume, "0:", 1); mounted != FR_OK) {
            failure((disk_status(0) & STA_NODISK) != 0 ? Stage::missing : Stage::invalid);
            return;
        }
        switch (f_open(&file, path, FA_READ | FA_WRITE | FA_OPEN_EXISTING)) {
        case FR_OK: {
            std::array<std::uint8_t, signature.size()> header{};
            if (f_size(&file) != file_size || !read_at(0, header) || header != signature) {
                failure(Stage::invalid);
                return;
            }
            ready();
            return;
        }
        case FR_NO_FILE: {
            const auto old_file = f_stat(old_path, nullptr);
            if (old_file != FR_NO_FILE) {
                failure(old_file == FR_OK ? Stage::rename_required : Stage::failed);
                return;
            }
            if (f_open(&file, path, FA_READ | FA_WRITE | FA_CREATE_NEW) == FR_OK) {
                stage = Stage::creating;
            } else {
                failure();
            }
            return;
        }
        default:
            failure();
            return;
        }
    }
    if (stage == Stage::creating) {
        sector.fill(0xFF);
        if (created < file_size) {
            if (!write_at(static_cast<FSIZE_t>(created), sector)) {
                failure();
                return;
            }
            created += sector_size;
        } else {
            std::copy(signature.begin(), signature.end(), sector.begin());
            if (!write_at(0, sector) || f_sync(&file) != FR_OK) {
                failure();
                return;
            }
            ready();
        }
    } else if (stage == Stage::ready && disk_status(0) != 0) {
        failure();
    }
}

firmware::StorageProbeResult SdStorage::result() noexcept {
    return {state(), operation_error, static_cast<std::uint8_t>(stage == Stage::ready)};
}

StorageProbeState SdStorage::state() noexcept {
    switch (stage) {
    case Stage::mounting:
    case Stage::creating:
        return StorageProbeState::scanning;
    case Stage::ready:
        return StorageProbeState::found;
    case Stage::missing:
        return StorageProbeState::not_found;
    default:
        return StorageProbeState::failed;
    }
}

const char* SdStorage::message() noexcept {
    switch (stage) {
    case Stage::mounting:
        return ui::tr::storage_sd_checking;
    case Stage::creating:
        return ui::tr::storage_sd_creating;
    case Stage::missing:
        return ui::tr::storage_sd_missing;
    case Stage::rename_required:
        return ui::tr::storage_sd_rename_required;
    case Stage::invalid:
        return ui::tr::storage_sd_invalid;
    case Stage::failed:
        return ui::tr::storage_sd_error;
    default:
        return nullptr;
    }
}

bool SdStorage::unavailable_since_startup() noexcept {
    return !was_ready &&
           (state() == StorageProbeState::failed || state() == StorageProbeState::not_found);
}

bool SdStorage::busy() noexcept { return stage == Stage::creating; }
I2cError SdStorage::error() noexcept { return operation_error; }

bool SdStorage::read(const std::uint16_t address, const std::span<std::uint8_t> bytes) noexcept {
    if (stage != Stage::ready) {
        return false;
    }
    if (!valid_request(address, bytes.size())) {
        operation_error = I2cError::invalid_request;
        return false;
    }
    const auto offset = sector_offset(address) + static_cast<FSIZE_t>(address % page_size);
    if (disk_status(0) != 0 || !read_at(offset, bytes)) {
        failure();
        return false;
    }
    operation_error = I2cError::none;
    return true;
}

bool SdStorage::write(const std::uint16_t address,
                      const std::span<const std::uint8_t> bytes) noexcept {
    if (stage != Stage::ready) {
        return false;
    }
    if (!valid_request(address, bytes.size())) {
        operation_error = I2cError::invalid_request;
        return false;
    }
    const auto offset = sector_offset(address);
    if (disk_status(0) != 0 || !read_at(offset, sector)) {
        failure();
        return false;
    }
    std::copy(bytes.begin(), bytes.end(), sector.begin() + address % page_size);
    if (!write_at(offset, sector) || f_sync(&file) != FR_OK) {
        failure();
        return false;
    }
    operation_error = I2cError::none;
    return true;
}

} // namespace coretx::firmware
