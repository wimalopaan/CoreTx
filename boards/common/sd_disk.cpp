// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/sd_spi_disk.hpp"

#if defined(CORETX_T12)
#include "platform/stm32f2/native_io.hpp"
using SdIo = coretx::stm32f2::NativeIo;
#elif defined(CORETX_STM32F407)
#include "platform/stm32f4/native_io.hpp"
using SdIo = coretx::stm32f4::NativeIo;
#else
#error "Select a platform for the SD disk"
#endif

#include "platform/stm32/spi2_sd.hpp"

namespace {
using Bus = coretx::stm32::Spi2SdBus<SdIo, coretx::stm32::apb1_clock_hz>;
using Disk = coretx::firmware::SdSpiDisk<Bus>;
} // namespace

extern "C" DSTATUS disk_status(const BYTE drive) { return Disk::status(drive); }
extern "C" DSTATUS disk_initialize(const BYTE drive) { return Disk::initialize(drive); }
extern "C" DRESULT disk_read(const BYTE drive, BYTE* buffer, LBA_t sector, UINT count) {
    return Disk::read(drive, buffer, sector, count);
}
extern "C" DRESULT disk_write(const BYTE drive, const BYTE* buffer, LBA_t sector, UINT count) {
    return Disk::write(drive, buffer, sector, count);
}
extern "C" DRESULT disk_ioctl(const BYTE drive, const BYTE operation, void*) {
    return Disk::ioctl(drive, operation);
}
extern "C" DWORD get_fattime() { return (1U << 21) | (1U << 16); }
