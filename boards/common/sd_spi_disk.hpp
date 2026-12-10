// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "ff.h"

#include "diskio.h"

#include <array>
#include <cstdint>

namespace coretx::firmware {

template <typename Bus> class SdSpiDisk {
    inline static constexpr std::size_t sector_size = 512;
    inline static bool initialized{}, transfer_ok{}, removed{};

    [[nodiscard]] static constexpr std::uint8_t
    command_crc(const std::array<std::uint8_t, 5>& packet) noexcept {
        std::uint8_t crc{};
        for (auto byte : packet) {
            for (unsigned i = 0; i < 8; ++i) {
                crc = static_cast<std::uint8_t>(static_cast<unsigned>(crc) << 1U);
                if ((byte ^ crc) & 0x80) {
                    crc ^= 0x09;
                }
                byte = static_cast<std::uint8_t>(static_cast<unsigned>(byte) << 1U);
            }
        }
        return static_cast<std::uint8_t>((static_cast<unsigned>(crc) << 1U) | 1U);
    }
    [[nodiscard]] static std::uint16_t crc16(std::uint16_t crc, const std::uint8_t byte) noexcept {
        crc ^= static_cast<std::uint16_t>(static_cast<unsigned>(byte) << 8U);
        for (unsigned i = 0; i < 8; ++i) {
            crc = static_cast<std::uint16_t>((static_cast<unsigned>(crc) << 1U) ^
                                             ((crc & 0x8000U) ? 0x1021U : 0U));
        }
        return crc;
    }

    static std::uint8_t exchange(const std::uint8_t byte = 0xFF) noexcept {
        std::uint8_t answer{};
        transfer_ok = transfer_ok && Bus::exchange(byte, answer);
        return transfer_ok ? answer : std::uint8_t{0xFF};
    }

    static void deselect() noexcept {
        Bus::select(false);
        exchange();
    }

    [[nodiscard]] static bool wait_byte(const std::uint8_t expected,
                                        const std::uint32_t timeout) noexcept {
        const auto started = Bus::now_us();
        do {
            if (!Bus::present()) {
                removed = true;
                return false;
            }
            if (exchange() == expected && transfer_ok) {
                return true;
            }
        } while (transfer_ok && Bus::now_us() - started < timeout);
        return false;
    }

    static std::uint8_t command(const unsigned number, const std::uint32_t argument = 0) noexcept {
        deselect();
        Bus::select(true);
        if (!wait_byte(0xFF, 500'000)) {
            return 0xFF;
        }
        const std::array packet{
            static_cast<std::uint8_t>(0x40U | number), static_cast<std::uint8_t>(argument >> 24U),
            static_cast<std::uint8_t>(argument >> 16U), static_cast<std::uint8_t>(argument >> 8U),
            static_cast<std::uint8_t>(argument)};
        for (const auto byte : packet) {
            exchange(byte);
        }
        exchange(command_crc(packet));
        for (unsigned i = 0; i < 10; ++i) {
            const auto response = exchange();
            if ((response & 0x80) == 0) {
                return response;
            }
        }
        return 0xFF;
    }

    [[nodiscard]] static bool initialize_card() noexcept {
        static_assert(command_crc({0x40, 0, 0, 0, 0}) == 0x95);
        static_assert(command_crc({0x48, 0, 0, 1, 0xAA}) == 0x87);
        for (unsigned i = 0; i < 10; ++i) {
            exchange();
        }
        if (command(0) != 1 || command(8, 0x1AA) != 1) {
            return false;
        }
        exchange();
        exchange();
        if (exchange() != 1 || exchange() != 0xAA) {
            return false;
        }
        const auto start = Bus::now_us();
        do {
            if (command(55) != 1) {
                return false;
            }
            const auto response = command(41, 1U << 30);
            if (response == 0) {
                if (command(58) != 0) {
                    return false;
                }
                const auto ocr = exchange();
                exchange();
                exchange();
                exchange();
                return transfer_ok && (ocr & 0xC0U) == 0xC0U && command(59, 1) == 0;
            }
            if (response != 1) {
                return false;
            }
        } while (Bus::now_us() - start < 1'000'000U);
        return false;
    }

  public:
    static DSTATUS status(const BYTE drive) noexcept {
        if (drive != 0) {
            return STA_NOINIT;
        }
        removed = removed || !Bus::present();
        if (removed) {
            initialized = false;
            return STA_NOINIT | STA_NODISK;
        }
        return initialized ? 0 : STA_NOINIT;
    }

    static DSTATUS initialize(const BYTE drive) noexcept {
        if (drive != 0) {
            return STA_NOINIT;
        }
        if (!initialized && !removed) {
            Bus::initialize();
            transfer_ok = true;
            initialized = Bus::present() && initialize_card();
            deselect();
            if (initialized) {
                Bus::fast();
            }
        }
        return status(drive);
    }

    static DRESULT read(const BYTE drive, BYTE* buffer, LBA_t sector, UINT count) noexcept {
        if (status(drive) != 0) {
            return RES_NOTRDY;
        }
        for (; count != 0; --count, ++sector, buffer += sector_size) {
            bool received = false;
            if (command(17, sector) == 0 && wait_byte(0xFE, 200'000)) {
                std::uint16_t crc{};
                for (std::size_t i = 0; i < sector_size; ++i) {
                    buffer[i] = exchange();
                    crc = crc16(crc, buffer[i]);
                }
                const auto high = exchange();
                const auto low = exchange();
                received = crc == ((static_cast<unsigned>(high) << 8U) | low);
            }
            deselect();
            if (!received || !transfer_ok || status(drive) != 0) {
                return RES_ERROR;
            }
        }
        return RES_OK;
    }

    static DRESULT write(const BYTE drive, const BYTE* buffer, LBA_t sector, UINT count) noexcept {
        if (status(drive) != 0) {
            return RES_NOTRDY;
        }
        for (; count != 0; --count, ++sector, buffer += sector_size) {
            bool written = false;
            if (command(24, sector) == 0) {
                exchange();
                exchange(0xFE);
                std::uint16_t crc{};
                for (std::size_t i = 0; i < sector_size; ++i) {
                    exchange(buffer[i]);
                    crc = crc16(crc, buffer[i]);
                }
                exchange(static_cast<std::uint8_t>(crc >> 8U));
                exchange(static_cast<std::uint8_t>(crc));
                const auto response = exchange();
                written = (response & 0x1FU) == 5 && wait_byte(0xFF, 500'000);
            }
            deselect();
            if (!written || !transfer_ok || status(drive) != 0) {
                return RES_ERROR;
            }
        }
        return RES_OK;
    }

    static DRESULT ioctl(const BYTE drive, const BYTE operation) noexcept {
        if (operation != CTRL_SYNC) {
            return RES_PARERR;
        }
        return status(drive) == 0 && transfer_ok ? RES_OK : RES_NOTRDY;
    }
};
} // namespace coretx::firmware
