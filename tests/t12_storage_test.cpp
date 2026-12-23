// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/storage_set.hpp"
#include "boards/common/eeprom24xx.hpp"
#include "boards/common/elrs_bind_history.hpp"
#include "boards/common/sd_storage.hpp"
#include "boards/t12/hardware.hpp"
#include "coretx/ui/translation.hpp"

#include "ff.h"

#include "diskio.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace {
constexpr std::size_t sectors = 8192;
constexpr std::size_t sector_size = 512;
std::vector<std::uint8_t> media(sectors* sector_size);
bool present = true;
bool fail_writes{};
FATFS host_fs{};

void check(const bool condition, const char* expression, const int line) {
    if (!condition) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
        std::exit(EXIT_FAILURE);
    }
}
#define CHECK(expression) check((expression), #expression, __LINE__)

void format_test_volume() {
    media.assign(sectors * sector_size, 0);
    const auto put16 = [](const std::size_t offset, const std::uint16_t value) {
        media[offset] = static_cast<std::uint8_t>(value);
        media[offset + 1] = static_cast<std::uint8_t>(value >> 8U);
    };
    media[0] = 0xEB;
    put16(11, 512);
    media[13] = 1;
    put16(14, 1);
    media[16] = 1;
    put16(17, 512);
    put16(19, sectors);
    media[21] = 0xF8;
    put16(22, 32);
    std::memcpy(media.data() + 54, "FAT16   ", 8);
    put16(510, 0xAA55);
    put16(512, 0xFFF8);
    put16(514, 0xFFFF);
}

void host_write(const char* path, const std::string_view data) {
    CHECK(f_mount(&host_fs, "0:", 1) == FR_OK);
    FIL file{};
    CHECK(f_open(&file, path, FA_CREATE_NEW | FA_WRITE) == FR_OK);
    UINT done{};
    CHECK(f_write(&file, data.data(), static_cast<UINT>(data.size()), &done) == FR_OK);
    CHECK(done == data.size());
    CHECK(f_close(&file) == FR_OK);
}

using namespace coretx;
using namespace coretx::firmware;
constexpr afhds2a::TxId transmitter{0x38234567};

struct TestEepromBus {
    inline static std::array<std::uint8_t, 32'768> bytes{};
    inline static std::uint32_t time{}, ready_at{};
    inline static std::uint16_t location{};
    inline static unsigned received{}, sent{};
    inline static bool protected_{}, active{}, reading{}, write_data{}, last_nack{};
    inline static bool missing{}, stuck_busy{};

    static void initialize() {
        protected_ = true;
        active = false;
    }
    static void protect(const bool enable) { protected_ = enable; }
    static std::uint32_t now_us() { return time; }
    static I2cError start() {
        if (active) {
            CHECK(sent == 3 && !write_data);
        }
        active = true;
        sent = received = 0;
        reading = last_nack = write_data = false;
        return I2cError::none;
    }
    static I2cError stop() {
        CHECK(active);
        CHECK(received == 0 || last_nack);
        active = false;
        if (write_data) {
            ready_at = time + 2'000U;
        }
        return I2cError::none;
    }
    static I2cError send(const std::uint8_t byte) {
        CHECK(active);
        switch (sent++) {
        case 0:
            CHECK(byte == 0xA2 || byte == 0xA3);
            reading = byte == 0xA3;
            return missing || stuck_busy || time < ready_at ? I2cError::nack : I2cError::none;
        case 1:
            location = static_cast<std::uint16_t>(byte << 8U);
            break;
        case 2:
            location |= byte;
            break;
        default:
            CHECK(!protected_ && !reading);
            bytes.at(location++) = byte;
            write_data = true;
            break;
        }
        return I2cError::none;
    }
    static I2cError receive(std::uint8_t& byte, const bool ack) {
        CHECK(active && reading && !last_nack);
        byte = bytes.at(location++);
        ++received;
        last_nack = !ack;
        return I2cError::none;
    }
};
using Eeprom = Eeprom24xx<TestEepromBus, t12::eeprom_address, t12::eeprom_capacity>;
using EepromStore = StorageSet<Eeprom, FixedEepromProbe<Eeprom>>;

template <typename Store> void step(Store& store, Diagnostics& diagnostics, const unsigned i) {
    TestEepromBus::time += 5'000U;
    const TimestampUs now{i * 5000U};
    store.service_inputs(now, diagnostics);
    if (store.input.loaded()) {
        store.service_models(now, store.models.data().model, RadioSettings{transmitter});
    }
}

template <typename Store> void run_until_ready(Store& store, Diagnostics& diagnostics) {
    for (unsigned i = 0; i < 8000; ++i) {
        step(store, diagnostics, i);
        if (store.models.editable() && store.shutdown_ready()) {
            return;
        }
    }
    CHECK(false);
}

template <typename Store> void model_and_calibration_survive_restart() {
    Store first{true};
    Diagnostics diagnostics{true};
    first.initialize(transmitter);
    run_until_ready(first, diagnostics);
    ControlSetup setup = diagnostics.setup();
    setup.calibration.fill({100, 2000, 3900});
    CHECK(first.calibration.save(setup));
    CHECK(first.models.rename(first.models.active(), models::Name{"Test model"}));
    run_until_ready(first, diagnostics);

    Store after_restart{true};
    Diagnostics restored{true};
    after_restart.initialize(transmitter);
    run_until_ready(after_restart, restored);
    CHECK(restored.calibrated());
    for (const auto& axis : restored.setup().calibration) {
        CHECK(axis.minimum == 100 && axis.center == 2000 && axis.maximum == 3900);
    }
    CHECK(std::string_view(after_restart.models.data().name.data()) == "Test model");
}

void model_and_calibration_survive_remount() {
    format_test_volume();
    host_write("0:/RADIO.YML", "Original EdgeTX settings");
    model_and_calibration_survive_restart<StorageSet<SdStorage, SdProbe>>();
    CHECK(f_mount(&host_fs, "0:", 1) == FR_OK);
    CHECK(f_stat("0:/CORETX.DAT", nullptr) == FR_OK);
    FIL original{};
    CHECK(f_open(&original, "0:/RADIO.YML", FA_READ) == FR_OK);
    std::array<char, 24> data{};
    UINT done{};
    CHECK(f_read(&original, data.data(), data.size(), &done) == FR_OK);
    CHECK(std::string_view(data.data(), done) == "Original EdgeTX settings");
    CHECK(f_close(&original) == FR_OK);

    SdStorage::initialize();
    SdStorage::probe({});
    CHECK(SdStorage::state() == StorageProbeState::found);
    present = false;
    SdStorage::probe({});
    CHECK(SdStorage::state() == StorageProbeState::failed);
    CHECK(!SdStorage::unavailable_since_startup());
    present = true;
    SdStorage::probe({});
    CHECK(SdStorage::state() == StorageProbeState::failed);
}

void eeprom_probe_and_write_failures() {
    TestEepromBus::missing = true;
    Eeprom::initialize();
    Eeprom::probe();
    CHECK(Eeprom::state() == StorageProbeState::not_found);
    CHECK(Eeprom::unavailable_since_startup());
    CHECK(TestEepromBus::protected_);

    TestEepromBus::missing = false;
    Eeprom::initialize();
    Eeprom::probe();
    CHECK(Eeprom::state() == StorageProbeState::found && Eeprom::acknowledged() == 2);
    constexpr std::array<std::uint8_t, 2> data{0x12, 0x34};
    CHECK(!Eeprom::write(63, data));
    CHECK(!Eeprom::write(Eeprom::capacity, data));
    CHECK(Eeprom::error() == I2cError::invalid_request && TestEepromBus::protected_);

    CHECK(Eeprom::write(Eeprom::capacity - data.size(), data));
    CHECK(Eeprom::busy() && !TestEepromBus::protected_);
    TestEepromBus::time += 500;
    Eeprom::service({});
    CHECK(Eeprom::busy() && Eeprom::error() == I2cError::none);
    TestEepromBus::time += 2'000;
    Eeprom::service({});
    CHECK(!Eeprom::busy() && Eeprom::error() == I2cError::none && TestEepromBus::protected_);
    std::array<std::uint8_t, data.size()> readback{};
    CHECK(Eeprom::read(Eeprom::capacity - data.size(), readback) && readback == data);

    CHECK(Eeprom::write(0, data));
    TestEepromBus::stuck_busy = true;
    TestEepromBus::time += 15'000;
    Eeprom::service({});
    CHECK(!Eeprom::busy() && Eeprom::error() == I2cError::timeout);
    CHECK(TestEepromBus::protected_ && !Eeprom::unavailable_since_startup());
    TestEepromBus::stuck_busy = false;
}

void occupied_eeprom_uses_model_recovery() {
    TestEepromBus::bytes.fill(0x42);
    Diagnostics diagnostics{true};
    EepromStore store{true};
    store.initialize(transmitter);
    for (unsigned i = 0; i < 1000; ++i) {
        step(store, diagnostics, i);
    }
    CHECK(store.models.recovery_required());
    CHECK(std::ranges::all_of(TestEepromBus::bytes, [](auto byte) { return byte == 0x42; }));
    CHECK(store.models.initialize_models());
    run_until_ready(store, diagnostics);
}

void require_manual_rename() {
    format_test_volume();
    const auto size = (1 + models::memory_size / SdStorage::page_size) * sector_size;
    std::string file(size, '\xFF');
    std::memcpy(file.data(), SdStorage::signature.data(), SdStorage::signature.size());
    file[sector_size] = 0x42;
    host_write("0:/CORETX.BIN", file);
    const auto before = media;
    SdStorage::initialize();
    SdStorage::probe({});
    CHECK(SdStorage::state() == StorageProbeState::failed);
    CHECK(SdStorage::unavailable_since_startup());
    const auto message = SdStorage::message();
    CHECK(message && std::string_view(message) == ui::tr::storage_sd_rename_required);
    CHECK(f_stat("0:/CORETX.DAT", nullptr) == FR_NO_FILE);
    CHECK(media == before);

    CHECK(f_rename("0:/CORETX.BIN", "0:/CORETX.DAT") == FR_OK);
    SdStorage::initialize();
    SdStorage::probe({});
    CHECK(SdStorage::state() == StorageProbeState::found);
    std::array<std::uint8_t, 1> data{};
    CHECK(SdStorage::read(0, data) && data[0] == 0x42);
}

void reject_unknown_file_and_stop_on_media_error() {
    format_test_volume();
    host_write("0:/CORETX.DAT", "not a CoreTX storage file");
    const auto before = media;
    SdStorage::initialize();
    SdStorage::probe({});
    CHECK(SdStorage::state() == StorageProbeState::failed);
    CHECK(SdStorage::unavailable_since_startup());
    CHECK(!SdStorage::write(0, std::array<std::uint8_t, 1>{0}));
    CHECK(media == before);

    format_test_volume();
    SdStorage::initialize();
    for (unsigned i = 0; i < 600 && SdStorage::state() == StorageProbeState::scanning; ++i) {
        SdStorage::probe({});
    }
    CHECK(SdStorage::state() == StorageProbeState::found);
    fail_writes = true;
    CHECK(!SdStorage::write(64, std::array<std::uint8_t, 1>{0}));
    CHECK(SdStorage::state() == StorageProbeState::failed);
    CHECK(!SdStorage::unavailable_since_startup());
    fail_writes = false;
    present = false;
    SdStorage::initialize();
    SdStorage::probe({});
    CHECK(SdStorage::state() == StorageProbeState::not_found);
}

void reject_foreign_signature() {
    format_test_volume();
    const auto size = (1 + models::memory_size / SdStorage::page_size) * sector_size;
    std::string file(size, '\0');
    constexpr auto foreign = features::t12 ? std::string_view{"CTXX9E\2\0", 8}
                                           : std::string_view{"CTXT12\2\0", 8};
    file.replace(0, foreign.size(), foreign);
    host_write("0:/CORETX.DAT", file);
    const auto before = media;
    SdStorage::initialize();
    SdStorage::probe({});
    CHECK(SdStorage::state() == StorageProbeState::failed);
    CHECK(media == before);
}

void bind_history_uses_a_separate_file() {
    format_test_volume();
    host_write("0:/ELRSBIND.DAT", "interrupted allocation");
    SdStorage::initialize();
    for (unsigned i = 0; i < 600 && SdStorage::state() == StorageProbeState::scanning; ++i) {
        SdStorage::probe({});
    }
    CHECK(SdStorage::state() == StorageProbeState::found);
    constexpr std::array<std::uint8_t, 1> sentinel{0xA5};
    CHECK(SdStorage::write(0, sentinel));
    CHECK(SdStorage::write(1472, sentinel));

    using History = ElrsBindHistory<SdStorage>;
    const auto service = [](History& history) {
        for (unsigned i = 0; i < 40; ++i) {
            history.service({}, SdStorage::result());
            if (!history.busy()) {
                return;
            }
        }
        CHECK(!history.busy());
    };
    History history{};
    service(history);
    CHECK(history.count() == 0 && !history.error());
    for (const auto text : {"one", "two", "three", "four", "five", "six"}) {
        CHECK(history.add(text));
        service(history);
        CHECK(!history.error());
    }
    CHECK(history.count() == 5);
    CHECK(f_stat("0:/ELRSBIND.DAT", nullptr) == FR_OK);
    std::array<std::uint8_t, 1> unchanged{};
    CHECK(SdStorage::read(0, unchanged) && unchanged == sentinel);
    CHECK(SdStorage::read(1472, unchanged) && unchanged == sentinel);

    SdStorage::initialize();
    SdStorage::probe({});
    History remounted{};
    service(remounted);
    CHECK(remounted.count() == 5);
    std::array<char, 53> text{};
    CHECK(!remounted.read(4, text));
    service(remounted);
    CHECK(remounted.read(4, text) && std::string_view{text.data()} == "two");

    fail_writes = true;
    CHECK(remounted.add("unsaved"));
    service(remounted);
    fail_writes = false;
    CHECK(remounted.error());
    CHECK(SdStorage::state() == StorageProbeState::found);
    CHECK(SdStorage::read(0, unchanged) && unchanged == sentinel);
    CHECK(SdStorage::read(1472, unchanged) && unchanged == sentinel);
}
} // namespace

extern "C" DSTATUS disk_status(const BYTE drive) {
    return drive == 0 && present ? 0 : STA_NODISK | STA_NOINIT;
}
extern "C" DSTATUS disk_initialize(const BYTE drive) { return disk_status(drive); }
extern "C" DRESULT disk_read(const BYTE drive, BYTE* buffer, const LBA_t sector, const UINT count) {
    if (disk_status(drive) != 0 || sector >= sectors || count > sectors - sector) {
        return RES_ERROR;
    }
    std::memcpy(buffer, media.data() + sector * sector_size, count * sector_size);
    return RES_OK;
}
extern "C" DRESULT disk_write(const BYTE drive, const BYTE* buffer, const LBA_t sector,
                              const UINT count) {
    if (disk_status(drive) != 0 || fail_writes || sector >= sectors || count > sectors - sector) {
        return RES_ERROR;
    }
    std::memcpy(media.data() + sector * sector_size, buffer, count * sector_size);
    return RES_OK;
}
extern "C" DRESULT disk_ioctl(const BYTE drive, const BYTE command, void*) {
    return disk_status(drive) == 0 && command == CTRL_SYNC ? RES_OK : RES_PARERR;
}
extern "C" DWORD get_fattime() { return 0x00210000; }

int main() {
    if constexpr (features::t12) {
        TestEepromBus::bytes.fill(0xFF);
        model_and_calibration_survive_restart<EepromStore>();
        eeprom_probe_and_write_failures();
        occupied_eeprom_uses_model_recovery();
    }
    model_and_calibration_survive_remount();
    bind_history_uses_a_separate_file();
    require_manual_rename();
    reject_foreign_signature();
    reject_unknown_file_and_stop_on_media_error();
}
