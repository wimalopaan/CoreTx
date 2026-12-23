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
constexpr char bind_path[] = "0:/ELRSBIND.DAT";
constexpr auto signature = SdStorage::signature;
constexpr auto sector_size = SdStorage::sector_size;
constexpr std::size_t page_count = firmware::models::memory_size / SdStorage::page_size;
static_assert(firmware::models::memory_size % SdStorage::page_size == 0);
constexpr auto file_size = (page_count + 1U) * sector_size;
FATFS volume{};
FIL file{};
FIL bind_file{};
constexpr std::size_t bind_file_size =
    SdBindHistoryFile::capacity / SdBindHistoryFile::page_size * sector_size;
bool bind_open{};
I2cError bind_error{};
std::span<const std::uint8_t> bind_pending{};
std::uint16_t bind_address{};
FSIZE_t bind_created{};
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

[[nodiscard]] bool read_at(const FSIZE_t offset, const std::span<std::uint8_t> bytes,
                           FIL& handle = file) noexcept {
    const auto count = static_cast<UINT>(bytes.size());
    UINT read{};
    return f_lseek(&handle, offset) == FR_OK &&
           f_read(&handle, bytes.data(), count, &read) == FR_OK &&
           read == count;
}

[[nodiscard]] bool write_at(const FSIZE_t offset,
                            const std::span<const std::uint8_t> bytes,
                            FIL& handle = file) noexcept {
    const auto count = static_cast<UINT>(bytes.size());
    UINT written{};
    return f_lseek(&handle, offset) == FR_OK &&
           f_write(&handle, bytes.data(), count, &written) == FR_OK && written == count;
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

[[nodiscard]] bool bind_request(const std::size_t address, const std::size_t count,
                                const bool writing) noexcept {
    constexpr auto page = SdBindHistoryFile::page_size;
    bind_error = I2cError::none;
    if (count == 0 || address + count > SdBindHistoryFile::capacity ||
        address % page + count > page) {
        bind_error = I2cError::invalid_request;
    } else if (stage != Stage::ready || disk_status(0) != 0) {
        bind_error = I2cError::bus;
    } else if (!bind_open) {
        auto opened = f_open(&bind_file, bind_path, FA_READ | FA_WRITE | FA_OPEN_EXISTING);
        if (opened == FR_NO_FILE) {
            if (!writing) {
                return true;
            }
            opened = f_open(&bind_file, bind_path, FA_READ | FA_WRITE | FA_CREATE_NEW);
        }
        if (opened == FR_OK) {
            bind_open = true;
        } else {
            bind_error = I2cError::bus;
        }
    }
    if (bind_open && f_size(&bind_file) > bind_file_size) {
        bind_error = I2cError::invalid_request;
    }
    return bind_error == I2cError::none;
}

[[nodiscard]] bool bind_failure() noexcept {
    bind_error = I2cError::bus;
    bind_pending = {};
    if (bind_open) {
        (void)f_close(&bind_file);
        bind_open = false;
    }
    return false;
}

[[nodiscard]] bool write_bind_page(const std::uint16_t address,
                                   const std::span<const std::uint8_t> bytes) noexcept {
    constexpr auto page = SdBindHistoryFile::page_size;
    // Separate the two journal banks (and the spare entry) into different physical sectors.
    const auto offset = static_cast<FSIZE_t>((address / page) * sector_size);
    if (!read_at(offset, sector, bind_file)) {
        return bind_failure();
    }
    std::copy(bytes.begin(), bytes.end(), sector.begin() + address % page);
    return (write_at(offset, sector, bind_file) && f_sync(&bind_file) == FR_OK) || bind_failure();
}
} // namespace

void SdStorage::initialize() noexcept {
    created = 0;
    stage = Stage::mounting;
    was_ready = false;
    operation_error = I2cError::none;
    bind_open = false;
    bind_error = I2cError::none;
    bind_pending = {};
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

I2cError SdBindHistoryFile::error() noexcept { return bind_error; }
bool SdBindHistoryFile::busy() noexcept { return !bind_pending.empty(); }

void SdBindHistoryFile::service(TimestampUs) noexcept {
    if (!busy()) {
        return;
    }
    if (stage != Stage::ready || disk_status(0) != 0) {
        (void)bind_failure();
    } else if (bind_created < bind_file_size) {
        sector.fill(0xFF);
        if (!write_at(bind_created, sector, bind_file)) {
            (void)bind_failure();
            return;
        }
        bind_created += sector_size;
    } else if (f_sync(&bind_file) == FR_OK) {
        (void)write_bind_page(bind_address, bind_pending);
        bind_pending = {};
    } else {
        (void)bind_failure();
    }
}

bool SdBindHistoryFile::read(const std::uint16_t address,
                             const std::span<std::uint8_t> bytes) noexcept {
    if (!bind_request(address, bytes.size(), false)) {
        return false;
    }
    if (!bind_open || f_size(&bind_file) < bind_file_size) {
        // No history is committed until the fixed-size file has been allocated and synced.
        std::ranges::fill(bytes, 0xFF);
        return true;
    }
    const auto offset = (address / page_size) * sector_size + address % page_size;
    return read_at(static_cast<FSIZE_t>(offset), bytes, bind_file) || bind_failure();
}

bool SdBindHistoryFile::write(const std::uint16_t address,
                              const std::span<const std::uint8_t> bytes) noexcept {
    if (!bind_request(address, bytes.size(), true)) {
        return false;
    }
    if (f_size(&bind_file) < bind_file_size) {
        // SlotTransfer keeps the write buffer alive while the file grows, one sector per pass.
        bind_address = address;
        bind_pending = bytes;
        bind_created = 0;
        return true;
    }
    return write_bind_page(address, bytes);
}

} // namespace coretx::firmware
