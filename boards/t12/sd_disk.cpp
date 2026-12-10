// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform/stm32f2/native_io.hpp"

#include "ff.h"

#include "diskio.h"

#include <array>
#include <cstdint>

namespace {
using namespace coretx::stm32f2;
using Io = NativeIo;
using enum Port;

constexpr Pin detect{d, 9}, select{b, 12};
constexpr std::array<Pin, 3> spi_pins{{{b, 13}, {b, 14}, {b, 15}}};
constexpr std::uintptr_t spi = 0x40003800U;
constexpr auto spi_status = spi + 8U;
constexpr auto spi_data = spi + 12U;
constexpr std::size_t sector_size = 512;
bool initialized{}, transfer_ok{}, removed{};

[[nodiscard]] bool present() noexcept { return !level<Io>(detect); }

[[nodiscard]] constexpr std::uint8_t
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
static_assert(command_crc({0x40, 0, 0, 0, 0}) == 0x95);
static_assert(command_crc({0x48, 0, 0, 1, 0xAA}) == 0x87);

[[nodiscard]] std::uint16_t crc16(std::uint16_t crc, const std::uint8_t byte) noexcept {
    crc ^= static_cast<std::uint16_t>(static_cast<unsigned>(byte) << 8U);
    for (unsigned i = 0; i < 8; ++i) {
        crc = static_cast<std::uint16_t>((static_cast<unsigned>(crc) << 1U) ^
                                         ((crc & 0x8000U) ? 0x1021U : 0U));
    }
    return crc;
}

[[nodiscard]] bool wait_spi(const std::uint32_t mask) noexcept {
    const auto start = Io::now_us();
    do {
        if (Io::read32(spi_status) & mask) {
            return true;
        }
    } while (Io::now_us() - start < 2'000U);
    transfer_ok = false;
    return false;
}

std::uint8_t exchange(const std::uint8_t byte = 0xFF) noexcept {
    if (!transfer_ok || !wait_spi(2)) {
        return 0xFF;
    }
    auto& data = *reinterpret_cast<volatile std::uint8_t*>(spi_data);
    data = byte;
    return wait_spi(1) ? data : std::uint8_t{0xFF};
}

void speed(const unsigned divider) noexcept {
    Io::write32(spi, 0);
    Io::write32(spi, (1U << 9) | (1U << 8) | (1U << 6) | (divider << 3) | (1U << 2));
}

void initialize_pins() noexcept {
    input<Io>(detect);
    output<Io>(select, true);
    for (const auto pin : spi_pins) {
        modify<Io>(gpio(pin) + 4U, 1U << pin.number, 0);
        modify<Io>(gpio(pin) + 8U, 3U << (pin.number * 2U), 2U << (pin.number * 2U));
        modify<Io>(gpio(pin) + 0xCU, 3U << (pin.number * 2U), 1U << (pin.number * 2U));
        const auto shift = (pin.number % 8U) * 4U;
        modify<Io>(gpio(pin) + 0x24U, 15U << shift, 5U << shift);
        mode<Io>(pin, 2);
    }
    modify<Io>(registers::rcc + 0x40U, 0, 1U << 14);
    static_cast<void>(Io::read32(registers::rcc + 0x40U));
    speed(5); // 16 MHz / 64 for card initialization.
}

void deselect() noexcept {
    drive<Io>(select, true);
    exchange();
}

[[nodiscard]] bool wait_byte(const std::uint8_t expected, const std::uint32_t timeout) noexcept {
    const auto started = Io::now_us();
    do {
        if (!present()) {
            removed = true;
            return false;
        }
        if (exchange() == expected && transfer_ok) {
            return true;
        }
    } while (transfer_ok && Io::now_us() - started < timeout);
    return false;
}

std::uint8_t command(const unsigned number, const std::uint32_t argument = 0) noexcept {
    deselect();
    drive<Io>(select, false);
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

[[nodiscard]] bool initialize_card() noexcept {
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
    const auto start = Io::now_us();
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
    } while (Io::now_us() - start < 1'000'000U);
    return false;
}
} // namespace

extern "C" DSTATUS disk_status(const BYTE drive) {
    if (drive != 0) {
        return STA_NOINIT;
    }
    removed = removed || !present();
    if (removed) {
        initialized = false;
        return STA_NOINIT | STA_NODISK;
    }
    return initialized ? 0 : STA_NOINIT;
}

extern "C" DSTATUS disk_initialize(const BYTE drive) {
    if (drive != 0) {
        return STA_NOINIT;
    }
    if (!initialized && !removed) {
        initialize_pins();
        transfer_ok = true;
        initialized = present() && initialize_card();
        deselect();
        if (initialized) {
            speed(2); // 2 MHz data transfers.
        }
    }
    return disk_status(drive);
}

extern "C" DRESULT disk_read(const BYTE drive, BYTE* buffer, LBA_t sector, UINT count) {
    if (disk_status(drive) != 0) {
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
        if (!received || !transfer_ok || disk_status(drive) != 0) {
            return RES_ERROR;
        }
    }
    return RES_OK;
}

extern "C" DRESULT disk_write(const BYTE drive, const BYTE* buffer, LBA_t sector, UINT count) {
    if (disk_status(drive) != 0) {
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
        if (!written || !transfer_ok || disk_status(drive) != 0) {
            return RES_ERROR;
        }
    }
    return RES_OK;
}

extern "C" DRESULT disk_ioctl(const BYTE drive, const BYTE operation, void*) {
    if (operation != CTRL_SYNC) {
        return RES_PARERR;
    }
    return disk_status(drive) == 0 && transfer_ok ? RES_OK : RES_NOTRDY;
}

extern "C" DWORD get_fattime() { return (1U << 21) | (1U << 16); }
