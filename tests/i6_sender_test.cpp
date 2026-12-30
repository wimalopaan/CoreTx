// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/i6/board.hpp"
#include "boards/i6/driver.hpp"
#include "platform/kl16/uart2.hpp"
#include "platform/kl16/watchdog.hpp"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <utility>
#include <vector>

namespace {

void check(const bool condition, const char *expression, const int line) {
    if (!condition) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
        std::exit(EXIT_FAILURE);
    }
}
#define CHECK(expression) check(static_cast<bool>(expression), #expression, __LINE__)

using namespace coretx::kl16;
using namespace coretx::kl16::registers;

struct FakeIo {
    inline static std::map<std::uintptr_t, std::uint32_t> values{};
    inline static std::map<std::uintptr_t, std::uintptr_t> dma_addresses{};
    inline static std::vector<std::pair<std::uintptr_t, std::uint32_t>> writes{};
    inline static std::vector<std::pair<bool, std::uint8_t>> lcd_bytes{};
    inline static std::array<std::uint8_t, 3> matrix{};
    inline static std::uint32_t time{};
    inline static bool clock_stuck{};
    inline static bool calibration_stuck{};
    inline static bool calibration_failed{};
    inline static bool conversion_stuck{};
    inline static bool invalid_sample{};
    inline static std::optional<unsigned> eeprom_ack_after{};

    static void reset() {
        values.clear();
        dma_addresses.clear();
        writes.clear();
        lcd_bytes.clear();
        matrix = {};
        time = 0;
        clock_stuck = calibration_stuck = calibration_failed = conversion_stuck = invalid_sample =
            false;
        eeprom_ack_after.reset();
        values[spi0] = 0xA0; // SPTEF and SPRF for serialized byte transfers.
        for (std::uintptr_t offset = 0; offset < 24; offset += 4) {
            values[adc + 0x38U + offset] = 10;
            values[adc + 0x58U + offset] = 20;
        }
    }

    static std::uint32_t read32(const std::uintptr_t address) {
        if (address == gpio(Port::e) + 0x10U && eeprom_ack_after && (*eeprom_ack_after)-- == 0) {
            eeprom_ack_after.reset();
            return values[address] & ~(1U << 25);
        }
        if (address == adc + 0x24U && !calibration_stuck)
            return (values[address] & ~0xC0U) | (calibration_failed ? 0x40U : 0U);
        if (address == adc)
            return values[address] | (conversion_stuck ? 0U : 0x80U);
        if (address == gpio(Port::b) + 0x10U) {
            std::uint32_t pressed{};
            for (std::size_t row = 0; row < matrix.size(); ++row) {
                if (!(values[gpio(Port::b)] & mask(coretx::i6::matrix_drives[row])))
                    pressed |= matrix[row];
            }
            return (~pressed & 0xFU) << 16;
        }
        return values[address];
    }

    static void write32(const std::uintptr_t address, const std::uint32_t value) {
        writes.emplace_back(address, value);
        values[address] = value;
        if (address >= dma::channels && address < dma::channels + 64U &&
            (address - dma::channels) % 16U == 8U && value == dma::done) {
            values[address] = 0;
        }
        for (const auto port : {Port::a, Port::b, Port::c, Port::d, Port::e}) {
            if (address == gpio(port) + 4U)
                values[gpio(port)] |= value;
            if (address == gpio(port) + 8U)
                values[gpio(port)] &= ~value;
        }
        if (address == adc) {
            values[adc + 0x10U] =
                invalid_sample ? 4096U : value * 100U + ((values[adc + 0xCU] & 16U) ? 0U : 1000U);
        }
        if (address == gpio(Port::e) + 4U && (value & (1U << 30)) &&
            !(values[gpio(Port::a)] & (1U << 4))) {
            const auto data =
                ((values[gpio(Port::e)] >> 18) & 15U) | ((values[gpio(Port::c)] >> 8) << 4 & 0xF0U);
            lcd_bytes.emplace_back((values[gpio(Port::a)] & (1U << 13)) != 0,
                                   static_cast<std::uint8_t>(data));
        }
    }

    static std::uint8_t read8(const std::uintptr_t address) {
        if (address == spi0 && (values[spi0 + 2U] & 8U) != 0)
            return static_cast<std::uint8_t>(values[address] & ~0x80U);
        if (address == 0x4006C007) {
            values[0x4006C004] &= ~0x2FU;
        }
        if (address != mcg + 6U)
            return static_cast<std::uint8_t>(values[address]);
        if (clock_stuck)
            return 0;
        const auto clks = (values[mcg] >> 6) & 3U;
        const bool pll = (values[mcg + 5U] & 0x40U) != 0;
        return static_cast<std::uint8_t>(2U | (pll ? 0x60U : 0U) |
                                         ((clks == 0 && pll) ? 12U : clks << 2) |
                                         ((values[mcg] & 4U) ? 16U : 0U));
    }
    static void write8(const std::uintptr_t address, const std::uint8_t value) {
        write32(address, value);
    }
    static void write_address(const std::uintptr_t address, const std::uintptr_t value) {
        dma_addresses[address] = value;
    }
    static std::uint32_t now_us() { return time += 1000; }
    static void delay_us(const std::uint32_t delay) { time += delay; }
};

using Board = coretx::i6::Driver<FakeIo>;

template <typename Rx, typename Channel> void dma_receive(const std::uint8_t byte) {
    constexpr auto channel = Channel::base;
    const auto remaining = FakeIo::values[channel + 8U];
    CHECK(remaining != 0 && (remaining & ~dma::count_mask) == 0);
    if (remaining >= 0x100000U) {
        FakeIo::values[channel + 8U] = remaining | dma::done | (1U << 30);
        return;
    }
    auto* const ring =
        reinterpret_cast<volatile std::uint8_t*>(FakeIo::dma_addresses[channel + 4U]);
    ring[(Rx::block - remaining) & (Rx::capacity - 1U)] = byte;
    FakeIo::values[channel + 8U] = remaining == 1 ? dma::done : remaining - 1U;
}

void a7105_releases_sdio_and_leaves_rf_off_on_missing_chip() {
    using Radio = coretx::i6::A7105<FakeIo>;
    using coretx::TimestampUs;
    namespace fw = coretx::firmware;
    constexpr auto port = gpio(Port::c);
    constexpr std::uint32_t cs = 1U << 4;

    FakeIo::reset();
    Board::hold_rf_off();
    Radio::initialize(TimestampUs{});
    CHECK(Radio::info().state == fw::A7105State::starting);
    FakeIo::writes.clear();
    Radio::service(TimestampUs{999});
    CHECK(FakeIo::writes.empty());
    Radio::service(TimestampUs{1000});
    CHECK(Radio::info().error == fw::A7105Error::signature);
    CHECK(!Radio::command(fw::a7105::transmit, {}, 0, TimestampUs{1000}));
    CHECK((FakeIo::values[gpio(Port::e)] & 3U) == 3U);
    CHECK((FakeIo::values[port] & cs) != 0);

    bool driving{};
    bool selected{};
    std::vector<std::pair<bool, std::uint32_t>> bytes;
    for (const auto& [address, value] : FakeIo::writes) {
        if (address == spi0 + 2U) {
            driving = (value & 8U) != 0;
        } else if (address == port + 4U && value == cs) {
            selected = false;
        } else if (address == port + 8U && value == cs) {
            selected = true;
        } else if (address == spi0 + 6U) {
            CHECK(selected);
            bytes.emplace_back(driving, value);
        }
    }
    CHECK(bytes.size() == 2);
    CHECK(bytes[0] == std::pair(true, std::uint32_t{fw::a7105::read | fw::a7105::pll_ii}));
    CHECK(bytes[1] == std::pair(false, 0U));

    FakeIo::values[spi0] = 0;
    Radio::initialize(TimestampUs{});
    CHECK(Radio::info().error == fw::A7105Error::spi);
    CHECK((FakeIo::values[port] & cs) != 0 && (FakeIo::values[gpio(Port::e)] & 3U) == 3U);
}

void uart0_sends_fresh_crsf_frames_and_receives_during_tx() {
    namespace crsf = coretx::crsf;
    namespace fw = coretx::firmware;
    using coretx::TimestampUs;
    using coretx::firmware::CrsfError;
    constexpr auto power = coretx::i6::elrs_enable;
    using Module = CrsfUart0<FakeIo, power>;
    constexpr std::uintptr_t base = 0x4006A000, status = base + 4, data = base + 7;
    using RxChannel = DmaChannel<FakeIo, 0, 2>;
    using Rx = UartDmaRx<FakeIo, RxChannel, data, 4>;
    using Tx = DmaChannel<FakeIo, 1, 3>;
    constexpr std::uint8_t idle = 0xC0;
    const auto powered = [&] { return (FakeIo::values[gpio(Port::d)] & mask(power)) != 0; };
    FakeIo::reset();
    CHECK(coretx::i6::Board<FakeIo>::initialize() == fw::BoardInitResult::ok);
    if constexpr (fw::features::crsf) {
        CHECK(FakeIo::values[pcr(Module::rx)] == 0x103);
    }
    dma::stop_all<FakeIo>();
    Module::initialize(TimestampUs{1000});
    CHECK(powered());
    CHECK(FakeIo::values[base + 1] == 12 && FakeIo::values[base + 0xA] == 9);
    CHECK(FakeIo::values[base + 2] == 0);
    CHECK(FakeIo::values[base + 0xB] == 0xA0);
    CHECK(FakeIo::values[dma::mux] == 0x82 && FakeIo::dma_addresses[RxChannel::base] == data);
    CHECK(FakeIo::dma_addresses[RxChannel::base + 4U] % 128U == 0);
    CHECK(FakeIo::values[pcr(Module::tx)] == 0x200);
    CHECK(FakeIo::values[pcr(Module::rx)] == 0x203);

    crsf::Channels channels{};
    channels[0] = 123;
    const auto service = [&](const std::uint32_t now, const bool valid, const std::uint32_t sampled) {
        return Module::service(TimestampUs{now}, channels, valid, TimestampUs{sampled}, nullptr);
    };
    FakeIo::values[status] = idle;
    CHECK(service(5000, false, 5000) == CrsfError::none && Tx::state() == 0);
    CHECK(service(15000, true, 5000) == CrsfError::none && Tx::state() == 0);
    CHECK(service(15000, true, 15000) == CrsfError::none && Tx::state() != 0);

    std::array<std::uint8_t, 14> reply{crsf::CRSF_ADDRESS_RADIO_TRANSMITTER, 12,
                                       crsf::CRSF_FRAMETYPE_LINK_STATISTICS, 51, 57, 99};
    reply.back() = crsf::crc8(std::span{reply}.subspan(2, reply.size() - 3));
    const auto frame = crsf::encode(channels);
    CHECK(FakeIo::values[dma::mux + 1] == 0x83);
    CHECK(FakeIo::dma_addresses[Tx::base + 4] == data && Tx::state() == frame.size());
    const auto* const tx = reinterpret_cast<const std::uint8_t*>(FakeIo::dma_addresses[Tx::base]);
    CHECK(std::ranges::equal(frame, std::span{tx, frame.size()}));
    for (const auto byte : reply) {
        dma_receive<Rx, RxChannel>(byte);
    }
    FakeIo::values[status] = 0;
    CHECK(service(16000, true, 16000) == CrsfError::none &&
          Module::telemetry().fresh(TimestampUs{16000}) && Module::telemetry().link().quality == 99);
    FakeIo::values[Tx::status] = dma::done;
    FakeIo::values[status] = 8U;
    CHECK(service(19000, true, 19000) == CrsfError::none && Tx::state() == dma::done);
    CHECK(!Module::telemetry().fresh(TimestampUs{19000}));
    FakeIo::values[status] = idle;
    const auto extended = crsf::encode(channels, true);
    CHECK(Module::service(TimestampUs{19000}, channels, true, TimestampUs{19000}, nullptr, true) ==
          CrsfError::none && Tx::state() == extended.size);
    CHECK(std::ranges::equal(extended.bytes(), std::span{tx, extended.size}));
    CHECK(service(35000, true, 35000) == CrsfError::timeout);
    CHECK(!powered());
    CHECK(FakeIo::values[dma::mux] == 0 && FakeIo::values[dma::mux + 1] == 0);
    CHECK(FakeIo::values[base + 3] == 0);
    CHECK(FakeIo::values[pcr(Module::tx)] == 0x100 && FakeIo::values[pcr(Module::rx)] == 0x103);
    Module::initialize(TimestampUs{36000});
    FakeIo::values[RxChannel::status] = dma::errors;
    Module::dma_rx_interrupt();
    CHECK(service(36000, true, 36000) == CrsfError::dma && !powered());

    Module::set_power_inverted(true);
    CHECK(powered()); // Pin high is now the inactive level.
    CHECK(!Module::set_baud(coretx::firmware::i6_crsf_baud_count) && Module::set_baud(0));
    Module::initialize(TimestampUs{40000});
    CHECK(!powered());
    CHECK(FakeIo::values[base + 1] == 26 && FakeIo::values[base + 0xA] == 15);
    CHECK(!Module::set_baud(1));
    FakeIo::values[status] = idle;
    CHECK(service(55999, true, 55999) == CrsfError::none && Tx::state() == 0);
    CHECK(service(56000, true, 56000) == CrsfError::none && Tx::state() == frame.size());
    Module::power_off();
    CHECK(powered());
    CHECK(FakeIo::values[pcr(Module::tx)] == 0x100 && FakeIo::values[pcr(Module::rx)] == 0x103);
    Module::set_power_inverted(false);
    CHECK(!powered() && Module::set_baud(1));
}

void uart0_supports_high_crsf_baudrates() {
    using coretx::TimestampUs;
    using coretx::firmware::CrsfError;
    using Module = CrsfUart0<FakeIo, coretx::i6::elrs_enable>;
    using Tx = DmaChannel<FakeIo, 1, 3>;
    constexpr std::uintptr_t base = 0x4006A000;
    struct Case {
        std::size_t index;
        std::uint8_t divider, osr;
    };
    const auto service = [](const std::uint32_t now) {
        return Module::service(TimestampUs{now}, {}, true, TimestampUs{now}, nullptr);
    };
    for (const auto [index, divider, osr] :
         {Case{4, 2, 25}, Case{5, 1, 25}, Case{6, 1, 12}, Case{7, 1, 8}}) {
        FakeIo::reset();
        CHECK(Module::set_baud(index));
        Module::initialize(TimestampUs{});
        CHECK(FakeIo::values[base + 1] == divider && FakeIo::values[base + 0xA] == osr);
        FakeIo::values[base + 4] = 0xC0;
        CHECK(service(1999) == CrsfError::none && Tx::state() == 0);
        CHECK(service(2000) == CrsfError::none &&
              Tx::state() == coretx::crsf::ChannelsFrame{}.size());
        Module::power_off();
    }
    CHECK(Module::set_baud(coretx::firmware::crsf_default_baudrate_index));
}

void uart0_keeps_channel_slots_with_multiswitch_and_configuration_pending() {
    namespace crsf = coretx::crsf;
    using coretx::TimestampUs;
    using coretx::firmware::CrsfError;
    using Module = CrsfUart0<FakeIo, coretx::i6::elrs_enable>;
    using Tx = DmaChannel<FakeIo, 1, 3>;
    constexpr auto status = 0x4006A004U;
    FakeIo::reset();
    coretx::Model model{};
    model.multiswitch[0].address = 10;
    coretx::multiswitch::Pages pages{};
    (void)pages.configure(model);
    CHECK(pages.update(0, std::nullopt, 0));
    const auto service = [&](const std::uint32_t now) {
        return Module::service(TimestampUs{now}, {}, true, TimestampUs{now}, &pages);
    };
    const auto finish = [&] {
        FakeIo::values[Tx::status] = dma::done;
        FakeIo::values[status] = 0xC0;
    };
    const auto transmitted = [] {
        return reinterpret_cast<const std::uint8_t*>(FakeIo::dma_addresses[Tx::base]);
    };
    Module::initialize(TimestampUs{});
    finish();
    Module::config().open(TimestampUs{});
    CHECK(service(4000) == CrsfError::none && Tx::state() == crsf::ChannelsFrame{}.size());
    CHECK(transmitted()[2] == crsf::CRSF_FRAMETYPE_RC_CHANNELS_PACKED);
    finish();
    CHECK(service(4800) == CrsfError::none);
    if constexpr (coretx::firmware::features::multiswitch) {
        CHECK(Tx::state() == coretx::multiswitch::Frame{}.size());
        CHECK(std::ranges::equal(pages.frame(0), std::span{transmitted(), Tx::state()}));
        finish();
        // Measured frame preparation consumes the remaining gap: the ping stays queued.
        CHECK(service(7000) == CrsfError::none && Tx::state() == dma::done);
        CHECK(Module::config().next_frame_size() == 6);
        CHECK(service(8000) == CrsfError::none && Tx::state() == crsf::ChannelsFrame{}.size());
        finish();
        CHECK(service(8800) == CrsfError::none && Tx::state() == 6);
    }
    CHECK(transmitted()[2] == crsf::CRSF_FRAMETYPE_DEVICE_PING);
    Module::power_off();
}

void uart2_keeps_frames_across_main_loop_delays_and_reports_errors() {
    using Uart = Uart2<FakeIo>;
    constexpr std::uintptr_t base = 0x4006C000;
    constexpr std::uintptr_t status = base + 4;
    constexpr std::uintptr_t data = base + 7;
    using RxChannel = DmaChannel<FakeIo, 2, 6>;
    using Rx = UartDmaRx<FakeIo, RxChannel, data, 3>;
    using Tx = DmaChannel<FakeIo, 3, 7>;
    FakeIo::reset();
    dma::stop_all<FakeIo>();
    Uart::initialize();
    CHECK(!Uart::connected());
    CHECK(FakeIo::values[base + 1] == 13);
    CHECK(FakeIo::values[pcr(Uart::tx)] == 0x100);
    CHECK(FakeIo::values[pcr(Uart::rx)] == 0x100);

    Uart::set_enabled(true);
    CHECK(Uart::connected());
    CHECK(FakeIo::values[pcr(Uart::tx)] == 0x300);
    CHECK(FakeIo::values[pcr(Uart::rx)] == 0x303);
    CHECK(FakeIo::values[base + 8] == 0xA0 && FakeIo::values[dma::mux + 2] == 0x86);
    CHECK(FakeIo::dma_addresses[RxChannel::base + 4U] % 64U == 0);
    std::array<std::uint8_t, 44> frame{};
    for (unsigned round = 0; round < 2; ++round) {
        for (std::size_t i = 0; i < frame.size(); ++i)
            dma_receive<Rx, RxChannel>(static_cast<std::uint8_t>(i + round));
        CHECK(!Uart::take_error());
        CHECK(Uart::read(frame.data(), frame.size()) == frame.size());
        for (std::size_t i = 0; i < frame.size(); ++i)
            CHECK(frame[i] == i + round);
    }

    dma_receive<Rx, RxChannel>(0x10);
    FakeIo::values[status] = 0x02; // Framing error discards the partial frame.
    CHECK(Uart::take_error());
    CHECK(Uart::read(frame.data(), frame.size()) == 0);
    for (unsigned i = 0; i < 64; ++i)
        dma_receive<Rx, RxChannel>(0);
    CHECK(Uart::take_error());
    CHECK(!Uart::take_error());
    CHECK(Uart::read(frame.data(), frame.size()) == 0);
    FakeIo::values[RxChannel::status] = dma::done;
    Uart::dma_rx_interrupt();
    CHECK(RxChannel::state() == Rx::block);
    dma_receive<Rx, RxChannel>(0x55);
    CHECK(Uart::take_error()); // Counter reload cannot hide unread data from the preceding block.
    dma_receive<Rx, RxChannel>(0xA5);
    CHECK(Uart::read(frame.data(), frame.size()) == 1 && frame[0] == 0xA5);

    FakeIo::values[status] = 0x40;
    frame[1] = 0x5A;
    FakeIo::writes.clear();
    CHECK(Uart::write(frame.data(), frame.size()) == frame.size());
    CHECK(FakeIo::values[dma::mux + 3] == 0x87 && FakeIo::dma_addresses[Tx::base + 4] == data);
    CHECK((FakeIo::writes.front() == std::pair{base + 3, 0x2CU}));
    CHECK((FakeIo::writes[FakeIo::writes.size() - 2] == std::pair{data, 0xA5U}));
    CHECK((FakeIo::writes.back() == std::pair{base + 3, 0xACU}));
    CHECK(Tx::state() == frame.size() - 1);
    frame[1] = 0;
    CHECK(*reinterpret_cast<const std::uint8_t*>(FakeIo::dma_addresses[Tx::base]) == 0x5A);
    CHECK(Uart::write(frame.data(), frame.size()) == 0);
    FakeIo::values[Tx::status] = dma::errors;
    CHECK(Uart::take_error() && Tx::state() == 0);
    FakeIo::values[status] = 0x40;
    CHECK(Uart::write(frame.data(), 1) == 1);
    CHECK(FakeIo::values[data] == 0xA5 && Tx::state() == 0);
    Uart::set_enabled(false);
    CHECK(!Uart::connected());
    CHECK(FakeIo::values[base + 3] == 0);
    CHECK(FakeIo::values[pcr(Uart::tx)] == 0x100);
}

void rf_off_precedes_output_enable() {
    FakeIo::reset();
    FakeIo::values[scgc4] = FakeIo::values[scgc6] = 0xFFFFFFFF;
    Board::hold_rf_off();
    CHECK((FakeIo::values[gpio(Port::e)] & 3U) == 3U);
    CHECK((FakeIo::values[gpio(Port::c)] & 0x10U) != 0);
    CHECK((FakeIo::values[scgc4] & 0x00401CC0U) == 0);
    CHECK((FakeIo::values[scgc6] & 0x07800000U) == 0);
    std::uint32_t latched{};
    for (const auto &[address, value] : FakeIo::writes) {
        if (address == gpio(Port::e) + 4U)
            latched |= value;
        if (address == gpio(Port::e) + 0x14U)
            CHECK((value & 3U & ~latched) == 0);
        if (address == pcr({Port::e, 0}))
            CHECK((latched & 1U) != 0);
        if (address == pcr({Port::e, 1}))
            CHECK((latched & 2U) != 0);
    }
}

void buzzer_click_stops_after_25_ms() {
    using Inputs = coretx::i6::Board<FakeIo>::Inputs;
    using coretx::TimestampUs;
    constexpr auto mux = pcr(coretx::i6::buzzer);
    FakeIo::reset();
    Board::hold_rf_off();
    Inputs::initialize();
    CHECK(FakeIo::values[mux] == 0x100);
    Inputs::trim_click(TimestampUs{1000});
    Inputs::service(TimestampUs{25999}, false);
    CHECK(FakeIo::values[mux] == 0x300);
    Inputs::service(TimestampUs{26000}, false);
    CHECK(FakeIo::values[mux] == 0x100);
    Inputs::trim_click(TimestampUs{26001});
    Inputs::stop();
    CHECK(FakeIo::values[mux] == 0x100);
}

void clock_and_adc_errors_are_reported() {
    FakeIo::reset();
    CHECK(Board::initialize_clock());
    CHECK(FakeIo::values[clkdiv1] == 0x10010000);
    FakeIo::clock_stuck = true;
    CHECK(!Board::initialize_clock());
    FakeIo::reset();
    CHECK(Board::initialize_adc());
    CHECK(FakeIo::values[adc + 0x2CU] == (0x8000 | 30));
    CHECK(FakeIo::values[adc + 0x30U] == (0x8000 | 60));
    FakeIo::calibration_failed = true;
    CHECK(!Board::initialize_adc());
    FakeIo::reset();
    FakeIo::calibration_stuck = true;
    CHECK(!Board::initialize_adc());
}

void inputs_preserve_adc_banks_and_scan_rows() {
    FakeIo::reset();
    Board::initialize_inputs();
    CHECK(Board::initialize_adc());
    FakeIo::matrix = {1, 8, 2};
    FakeIo::values[gpio(Port::d) + 0x10U] = 0x11;
    FakeIo::values[gpio(Port::a) + 0x10U] = 0x20;
    coretx::i6::Snapshot snapshot{};
    CHECK(Board::sample(snapshot));
    CHECK(snapshot.adc[0] == 700);
    CHECK(snapshot.adc[1] == 600);
    CHECK(snapshot.adc[2] == 500);
    CHECK(snapshot.adc[5] == 1700);
    CHECK(snapshot.adc[6] == 400);
    CHECK(snapshot.adc[7] == 1400);
    CHECK((FakeIo::values[adc + 0xCU] & 16U) != 0);
    CHECK(snapshot.pressed == FakeIo::matrix);
    CHECK(snapshot.switch_levels == 5);
    CHECK((FakeIo::values[gpio(Port::b)] & 0xEU) == 0xEU);
    FakeIo::conversion_stuck = true;
    CHECK(!Board::sample(snapshot));
    FakeIo::conversion_stuck = false;
    FakeIo::invalid_sample = true;
    CHECK(!Board::sample(snapshot));
}

void sender_reaches_eeprom_without_bind_at_boot() {
    using Sender = coretx::i6::Board<FakeIo>;
    using Error = coretx::firmware::I2cError;
    FakeIo::reset();
    FakeIo::values[gpio(Port::a) + 0x10U] = mask(coretx::i6::bind);
    CHECK(Sender::initialize() == coretx::firmware::BoardInitResult::ok);
    Sender::Memory::initialize();
    FakeIo::values[gpio(Port::e) + 0x10U] = (1U << 24) | (1U << 25);
    // ACK the probe's address byte, but not the following write transaction.
    // Start samples both lines once, then each bit samples SCL and SDA.
    FakeIo::eeprom_ack_after = 2U + 8U * 2U + 1U;
    Sender::Memory::probe();
    CHECK(Sender::Memory::state() == coretx::firmware::StorageProbeState::found);
    CHECK(!Sender::Memory::write(0, std::array<std::uint8_t, 1>{0x42}));
    CHECK(Sender::Memory::error() == Error::nack);

    Sender::Hardware::initialize_inputs();
    CHECK(Sender::Hardware::initialize_adc());
    FakeIo::values[gpio(Port::a) + 0x10U] = 0;
    coretx::i6::Snapshot snapshot{};
    CHECK(Sender::Hardware::sample(snapshot));
    CHECK(!FakeIo::values.contains(pcr(coretx::i6::bind)));
}

void lcd_uses_split_bus_without_changing_rf_or_storage() {
    using Display = coretx::i6::Board<FakeIo>::Display;
    FakeIo::reset();
    Board::hold_rf_off();
    CHECK(Display::initialize() == coretx::firmware::LcdError::none);
    CHECK(!FakeIo::lcd_bytes.empty());
    CHECK(FakeIo::lcd_bytes.front() == std::pair(false, std::uint8_t{0xE2}));
    FakeIo::lcd_bytes.clear();
    auto& display = Display::framebuffer();
    Display::begin_frame();
    for (unsigned page = 0; page < 8; ++page) {
        CHECK(Display::busy());
        Display::begin_page();
        display.clear();
        display.pixel(0, 0);
        display.pixel(127, 63);
        Display::send_page();
    }
    CHECK(!Display::busy());
    CHECK(FakeIo::lcd_bytes.size() == 8 * 131 + 1);
    CHECK(FakeIo::lcd_bytes[0] == std::pair(false, std::uint8_t{0xB0}));
    CHECK(FakeIo::lcd_bytes[1] == std::pair(false, std::uint8_t{4}));
    CHECK(FakeIo::lcd_bytes[3] == std::pair(true, std::uint8_t{1}));
    CHECK(FakeIo::lcd_bytes[131 + 3] == std::pair(true, std::uint8_t{0}));
    CHECK(FakeIo::lcd_bytes[7 * 131 + 130] == std::pair(true, std::uint8_t{128}));
    CHECK((FakeIo::values[gpio(Port::e)] & 3U) == 3U);
    CHECK((FakeIo::values[gpio(Port::c)] & 0x10U) != 0);
    for (const auto &[address, value] : FakeIo::writes) {
        CHECK(!(address >= 0x40066000 && address < 0x40067000));
        CHECK(!(address >= 0x40076000 && address < 0x40077000));
        if (address == gpio(Port::e) + 8U)
            CHECK((value & 3U) == 0);
    }
}

void sender_preserves_switch_c() {
    coretx::i6::Snapshot inputs{};
    inputs.adc = {111, 222, 333, 444, 555, 666, 777, 888};
    inputs.switch_levels = 5;
    coretx::i6::Samples samples{};
    coretx::i6::stock_samples(inputs, samples);
    CHECK((samples == decltype(samples){111, 222, 333, 444, 4095, 0,
                                        555, 666, 888, 4095, 777}));
}

void sender_key_matrix_keeps_trim_and_long_ok_independent() {
    using Board = coretx::i6::Board<FakeIo>;
    using coretx::firmware::Key;
    FakeIo::reset();
    CHECK(Board::Adc::initialize() == coretx::firmware::AdcError::none);
    Board::Keys::initialize();
    const auto scan = [](std::uint32_t elapsed) {
        const auto now = coretx::TimestampUs{1'000'000U + elapsed};
        CHECK(Board::Adc::service(now) == coretx::firmware::ScanEvent::complete);
        return Board::Keys::service(now);
    };
    FakeIo::matrix = {1, 0, 4};
    CHECK(scan(0) == Key::none);
    CHECK(!Board::Keys::ok_held() && Board::Keys::trim_buttons() == 0);
    CHECK(scan(20'000) == Key::none);
    CHECK(Board::Keys::ok_held() && Board::Keys::trim_buttons() == 1);
    FakeIo::matrix[1] = 2;
    CHECK(scan(795'000) == Key::none);
    CHECK(scan(820'000) == Key::ok_long);
    CHECK(Board::Keys::trim_buttons() == 0x21);
    FakeIo::matrix[2] = 0;
    CHECK(scan(825'000) == Key::none);
    CHECK(!Board::Keys::ok_held());
    CHECK(scan(845'000) == Key::none);
}

void swd_switches_use_i6x_sources_and_debounce() {
    using Inputs = coretx::i6::Board<FakeIo>::Inputs;
    namespace fw = coretx::firmware;
    using coretx::SwitchPosition;
    using coretx::TimestampUs;
    constexpr auto port = gpio(Port::a) + 0x10U;
    constexpr auto se = coretx::i6::se;
    constexpr auto sf = coretx::i6::sf;
    FakeIo::reset();
    Inputs::initialize();
    CHECK((FakeIo::values[pcr(se)] & 0x703U) == 0x103U);
    CHECK((FakeIo::values[pcr(sf)] & 0x703U) == 0x103U);
    fw::Diagnostics diagnostics{};
    CHECK((diagnostics.switch_mask() & (3U << 11U)) == (3U << 11U));
    FakeIo::values[port] = mask(se) | mask(sf);
    diagnostics.observe_digital(Inputs::read(), TimestampUs{0});
    CHECK(diagnostics.raw().switches[11] == SwitchPosition::up);
    CHECK(diagnostics.raw().switches[12] == SwitchPosition::up);

    FakeIo::values[port] = mask(sf);
    diagnostics.observe_digital(Inputs::read(), TimestampUs{1'000});
    CHECK(diagnostics.raw().switches[11] == SwitchPosition::up);
    diagnostics.observe_digital(Inputs::read(), TimestampUs{21'000});
    CHECK(diagnostics.raw().switches[11] == SwitchPosition::down);
    CHECK(diagnostics.raw().switches[12] == SwitchPosition::up);

    FakeIo::values[port] = mask(se);
    diagnostics.observe_digital(Inputs::read(), TimestampUs{22'000});
    diagnostics.observe_digital(Inputs::read(), TimestampUs{42'000});
    CHECK(diagnostics.raw().switches[11] == SwitchPosition::up);
    CHECK(diagnostics.raw().switches[12] == SwitchPosition::down);
}

void rf_off_menu_keeps_dashboard_logical_switches_and_backlight() {
    namespace fw = coretx::firmware;
    if constexpr (fw::features::a7105 || fw::features::crsf)
        return;
    using fw::Key;
    using fw::MenuScreen;
    fw::ModelStorage<coretx::i6::Board<FakeIo>::Memory> models{};
    models.initialize({});
    models.service({}, {fw::StorageProbeState::not_found, fw::I2cError::nack, 0},
                   models.data().model, {});
    CHECK(!models.busy());
    fw::Diagnostics diagnostics{false, models.data().model};
    fw::Menu menu{};
    const auto press = [&](Key key) {
        return menu.handle(key, models, diagnostics, fw::RadioOutput::off);
    };
    menu.open();
    press(Key::down);
    press(Key::ok);
    CHECK(menu.screen() == MenuScreen::setup);
    for (int i = 0; i < 3; ++i)
        press(Key::down);
    press(Key::ok);
    CHECK(menu.screen() == MenuScreen::dashboard_channels);
    press(Key::cancel);
    for (int i = 0; i < 4; ++i)
        press(Key::down);
    press(Key::ok);
    CHECK(menu.screen() == MenuScreen::logical_switches);

    menu.open();
    press(Key::down);
    press(Key::down);
    press(Key::ok);
    CHECK(menu.screen() == MenuScreen::radio);
    for (int i = 0; i < 4; ++i)
        press(Key::down);
    press(Key::ok);
    CHECK(menu.editing());
    CHECK(press(Key::ok) == fw::MenuCommand::backlight_timeout);
}

void calibration_without_lcd_pages_retries_a_bad_range() {
    namespace fw = coretx::firmware;
    fw::Diagnostics diagnostics{};
    fw::StockSamples samples{};
    samples.fill(2048);
    diagnostics.observe(samples, {});
    diagnostics.begin_calibration();
    diagnostics.handle(fw::Key::ok);
    CHECK(diagnostics.phase() == fw::CalibrationPhase::range);

    diagnostics.handle(fw::Key::ok);
    CHECK(diagnostics.phase() == fw::CalibrationPhase::range);
    CHECK(diagnostics.calibration_error() == fw::CalibrationError::range);
    CHECK(diagnostics.bad_axis() == 0);

    samples.fill(0);
    diagnostics.observe(samples, coretx::TimestampUs{5'000});
    samples.fill(4095);
    diagnostics.observe(samples, coretx::TimestampUs{10'000});
    diagnostics.handle(fw::Key::ok);
    CHECK(diagnostics.phase() == fw::CalibrationPhase::idle && diagnostics.calibrated());
    CHECK(diagnostics.calibration_error() == fw::CalibrationError::none);
    CHECK(diagnostics.setup().calibration[0].minimum == 0);
    CHECK(diagnostics.setup().calibration[0].maximum == 4095);
}

void minimal_dashboard_reports_model_and_calibration() {
    namespace fw = coretx::firmware;
    fw::Diagnostics diagnostics{};
    coretx::ui::Framebuffer actual{};
    fw::render_dashboard(diagnostics, nullptr, actual, {}, coretx::telemetry::Pool{},
                         fw::RadioOutput::off, nullptr, {}, "MODEL 2");
    coretx::ui::Framebuffer expected{};
    expected.compact();
    expected.text(0, 7, coretx::ui::tr::output_channels);
    expected.text(100, 7, "MODEL 2");
    expected.text(0, 32, coretx::ui::tr::need_cal);
    for (int y = 7; y < 48; ++y) {
        for (int x = 0; x < coretx::ui::Framebuffer::width; ++x) {
            CHECK(actual.pixel_at(x, y) == expected.pixel_at(x, y));
        }
    }
    auto marked = actual;
    marked.small_text(68, 7, "W");
    fw::render_dashboard(diagnostics, nullptr, actual, {.watchdog_resets = 1},
                         coretx::telemetry::Pool{}, fw::RadioOutput::off, nullptr, {}, "MODEL 2");
    for (std::size_t page = 0; page < 8; ++page) {
        CHECK(std::ranges::equal(actual.page_bytes(page), marked.page_bytes(page)));
    }

    auto setup = diagnostics.setup();
    setup.calibration.fill({0, 2048, 4095});
    CHECK(diagnostics.restore_calibration(setup));
    std::array<std::uint16_t, fw::stock_input_count> samples{};
    samples.fill(2048);
    samples[0] = 0;
    samples[1] = 4095;
    samples[fw::switch_indices[0]] = 0;
    samples[fw::switch_indices[1]] = 4095;
    samples[fw::switch_indices[3]] = 0;
    diagnostics.observe(samples, {});
    CHECK(diagnostics.output_valid());
    fw::render_dashboard(diagnostics, nullptr, actual,
                         {.calibration_label = coretx::ui::tr::ok_cal},
                         coretx::telemetry::Pool{}, fw::RadioOutput::off);
    for (int channel = 0; channel < 8; ++channel) {
        CHECK(actual.pixel_at(channel * 16 + 6, 30));
        CHECK(!actual.pixel_at(channel * 16 + 15, 30));
    }
    CHECK(actual.pixel_at(6, 24) && !actual.pixel_at(6, 40));
    CHECK(!actual.pixel_at(22, 24) && actual.pixel_at(22, 40));
    coretx::Model trimmed{fw::diagnostic_model};
    trimmed.trims[0] = coretx::TrimSteps::constant<-64>();
    trimmed.mixes[1].carry_trim = false;
    trimmed.logical_switches[0].function = coretx::LogicalFunction::greater;
    trimmed.logical_switches[0].threshold = -1;
    trimmed.logical_switches[1].function = coretx::LogicalFunction::less;
    trimmed.logical_switches[1].threshold = -1;
    trimmed.dashboard_channels[7] = 0;
    diagnostics.use_model(trimmed);
    fw::render_dashboard(diagnostics, nullptr, actual,
                         {.calibration_label = coretx::ui::tr::ok_cal},
                         coretx::telemetry::Pool{}, fw::RadioOutput::off);
    expected.clear();
    expected.text(0, 52, "A^ Bv C- D^");
    expected.text(0, 58, "V11");
    expected.text(16, 58, "V20");
    for (int x = 0; x < 32; ++x) {
        for (int y = 52; y < 64; ++y) {
            CHECK(actual.pixel_at(x, y) == expected.pixel_at(x, y));
        }
    }
    CHECK(actual.pixel_at(2, 36) && actual.pixel_at(12, 36));
    CHECK(!actual.pixel_at(2, 30) && !actual.pixel_at(18, 30));
    CHECK(!actual.pixel_at(118, 30));
    if constexpr (fw::features::single_model_storage) {
        diagnostics.set_model_available(false);
        diagnostics.observe(samples, coretx::TimestampUs{1});
        CHECK(!diagnostics.output_valid());
        diagnostics.set_model_available(true);
        CHECK(diagnostics.output_valid());
    }
}

void minimal_menu_uses_uart_for_configuration_and_offers_recovery() {
    namespace fw = coretx::firmware;
    namespace tr = coretx::ui::tr;
    using fw::Key;
    using fw::MenuCommand;
    struct Store {
        fw::models::Data model{};
        std::array<fw::models::Info, fw::models::count> catalog{};
        bool ready{};
        std::size_t active_slot{1};
        bool busy() const { return false; }
        bool editable() const { return true; }
        auto& data() { return model; }
        const auto& data() const { return model; }
        const auto& entries() const { return catalog; }
        bool catalog_loaded() const { return ready; }
        std::size_t active() const { return active_slot; }
        const char* message() const { return coretx::ui::tr::models_loading; }
        bool save() { return true; }
        bool select(const std::size_t slot) {
            active_slot = slot;
            return true;
        }
    } store;
    fw::Diagnostics diagnostics{};
    fw::MinimalMenu menu{};
    bool review_required = false;
    const auto press = [&](const Key key, const fw::RadioOutput output = fw::RadioOutput::off) {
        return menu.handle(key, store, diagnostics, output, review_required);
    };
    const auto check_label = [&](const std::size_t row, const char* label,
                                 const fw::RadioOutput output = fw::RadioOutput::off) {
        coretx::ui::Framebuffer actual{}, expected{};
        menu.render(store, diagnostics, output, actual, false, review_required);
        fw::menu_detail::row(expected, row, 0, 0, label);
        const auto y = fw::menu_detail::list_y + static_cast<int>(row) * fw::menu_detail::row_height;
        for (int x = 0; x < coretx::ui::Framebuffer::width; ++x) {
            for (int dy = -1; dy < fw::menu_detail::row_height - 1; ++dy) {
                CHECK(actual.pixel_at(x, y + dy) == expected.pixel_at(x, y + dy));
            }
        }
    };
    menu.open();
    CHECK(press(Key::ok, fw::RadioOutput::external) == MenuCommand::none);
    CHECK(menu.screen() == fw::MenuScreen::root);
    press(Key::ok);
    CHECK(menu.screen() == fw::MenuScreen::models);
    press(Key::down);
    press(Key::ok);
    CHECK(store.active() == 1);
    store.ready = true;
    press(Key::ok);
    CHECK(store.active() == 2);

    press(Key::cancel);
    press(Key::down);
    CHECK(press(Key::ok) == MenuCommand::serial_model_transfer);
    if constexpr (fw::features::crsf || fw::features::a7105) {
        menu.open();
        review_required = true;
        check_label(2, tr::model_review_question);
        press(Key::down);
        press(Key::down);
        CHECK(press(Key::ok) == MenuCommand::model_review);
        review_required = false;
        CHECK(press(Key::ok) == MenuCommand::output);
        for (const auto output : {fw::RadioOutput::internal, fw::RadioOutput::external,
                                  fw::RadioOutput::off}) {
            const bool bind = fw::features::a7105 && output == fw::RadioOutput::internal;
            const bool crsf = fw::features::crsf && output == fw::RadioOutput::external;
            const auto last = bind ? MenuCommand::bind
                            : crsf ? MenuCommand::crsf_config : MenuCommand::output;
            store.model.radio.output = output;
            menu.offer_input_recovery(false);
            menu.open();
            check_label(2, output == fw::RadioOutput::off ? tr::uart_rf_on : tr::uart_rf_off,
                        output);
            check_label(3, bind ? tr::menu_bind : crsf ? tr::menu_crsf_config : "", output);
            press(Key::down);
            press(Key::down);
            CHECK(press(Key::ok, output) == MenuCommand::output);
            press(Key::down);
            CHECK(press(Key::ok, output) == last);
            press(Key::down);
            CHECK(press(Key::ok, output) == (crsf ? MenuCommand::none : last));
        }
    }
    menu.offer_input_recovery(true);
    press(Key::down);
    CHECK(press(Key::ok) == MenuCommand::input_setup);
    press(Key::cancel_long);
    CHECK(!menu.visible());
    if constexpr (fw::features::crsf) {
        store.model.radio.output = fw::RadioOutput::external;
        menu.offer_input_recovery(false);
        menu.open();
        constexpr auto arm_row = 4U + (fw::features::a7105 && fw::features::web_input_help);
        for (std::size_t i{}; i < arm_row; ++i) press(Key::down);
        press(Key::ok);
        CHECK(menu.screen() == fw::MenuScreen::rf);
        press(Key::ok);
        press(Key::up);
        press(Key::cancel);
        CHECK(!store.model.model.elrs_arming.switch_mode);
        press(Key::ok);
        press(Key::up);
        press(Key::ok);
        CHECK(store.model.model.elrs_arming.switch_mode);
        press(Key::down);
        press(Key::ok);
        press(Key::up);
        press(Key::ok);
        CHECK(store.model.model.elrs_arming.condition.enabled());
        press(Key::cancel);
        CHECK(menu.screen() == fw::MenuScreen::root);
    }
}

void watchdog_only_recovers_a_single_reset_with_rf_active() {
    constexpr auto reset0 = RCM_BASE + offsetof(RCM_Type, SRS0);
    constexpr auto reset1 = RCM_BASE + offsetof(RCM_Type, SRS1);
    constexpr auto service = SIM_BASE + offsetof(SIM_Type, SRVCOP);
    FakeIo::reset();
    FakeIo::values[reset0] = RCM_SRS0_POR_MASK | RCM_SRS0_WDOG_MASK;
    CHECK(!Cop<FakeIo>::start());
    CHECK(FakeIo::values[copc] == SIM_COPC_COPT(3));
    Cop<FakeIo>::feed();
    CHECK(FakeIo::writes[1] == std::pair(service, 0x55U));
    CHECK(FakeIo::writes[2] == std::pair(service, 0xaaU));
    FakeIo::values[reset0] = RCM_SRS0_WDOG_MASK;
    FakeIo::values[reset1] = RCM_SRS1_SW_MASK;
    CHECK(!Cop<FakeIo>::start());
    FakeIo::values[reset1] = 0;
    CHECK(Cop<FakeIo>::start());

    std::uint32_t retained{};
    RfRestart recovery{};
    recovery.boot(true, retained);
    CHECK(!recovery.resume_pending(0));
    recovery.completed_cycle(true, retained);
    const auto armed = retained;
    recovery.boot(false, retained);
    CHECK(!recovery.resume_pending(0) && retained == 0);

    retained = armed;
    recovery.boot(true, retained);
    CHECK(recovery.resume_pending(100) && retained == 0);
    recovery.consume();
    CHECK(!recovery.resume_pending(4'999'999));
    recovery.completed_cycle(true, retained);
    CHECK(retained == 0);
    recovery.boot(true, retained);
    CHECK(!recovery.resume_pending(0));

    retained = armed;
    recovery.boot(true, retained);
    CHECK(!recovery.resume_pending(5'000'000));
    recovery.completed_cycle(true, retained);
    recovery.boot(true, retained);
    CHECK(recovery.resume_pending(0));
}

#if CORETX_CRSF && CORETX_MULTISWITCH
namespace fw = coretx::firmware;

struct DashboardSender : coretx::i6::Board<FakeIo> {
    struct Memory {
        static constexpr std::size_t page_size = 64;
        inline static std::array<std::uint8_t, fw::models::memory_size> bytes{};
        static void select(std::uint8_t) {}
        static void service(coretx::TimestampUs) {}
        static bool busy() { return false; }
        static fw::I2cError error() { return fw::I2cError::none; }
        static bool read(std::uint16_t address, std::span<std::uint8_t> data) {
            std::ranges::copy(std::span{bytes}.subspan(address, data.size()), data.begin());
            return true;
        }
        static bool write(std::uint16_t address, std::span<const std::uint8_t> data) {
            std::ranges::copy(data, std::span{bytes}.subspan(address, data.size()).begin());
            return true;
        }
    };
    struct Probe {
        static void initialize() {}
        static void service(coretx::TimestampUs) {}
        static fw::StorageProbeState state() { return fw::StorageProbeState::found; }
        static fw::I2cError error() { return fw::I2cError::none; }
        static std::uint8_t acknowledged() { return 1; }
        static fw::StorageProbeResult result() { return {state(), error(), acknowledged()}; }
    };
    struct Display {
        inline static coretx::ui::Framebuffer frame{};
        static fw::LcdError initialize() { return fw::LcdError::none; }
        static fw::LcdError service() { return fw::LcdError::none; }
        static coretx::ui::Framebuffer& framebuffer() { return frame; }
        static void begin_frame() {}
        static bool busy() { return false; }
    };
    static bool stack_intact() { return true; }
};

void seed_sender(const fw::models::Data& model) {
    FakeIo::reset();
    auto& eeprom = DashboardSender::Memory::bytes;
    eeprom.fill(0xFF);
    coretx::ControlSetup setup{};
    setup.calibration.fill({0, 2048, 4095});
    setup.mapping[0].reversed = setup.mapping[1].reversed = true;
    const auto calibration = fw::calibration_storage::encode(setup, 0);
    std::ranges::copy(calibration, eeprom.begin() + fw::calibration_storage::base_address);
    fw::models::Record record{};
    CHECK(fw::models::encode(model, 0, true, 0, record));
    std::ranges::copy(record, eeprom.begin() + fw::models::base);
    auto directory = std::span{eeprom}.subspan(fw::models::directory_base,
                                               DashboardSender::Memory::page_size);
    coretx::storage::detail::Writer header{directory};
    header.word(fw::models::directory_magic);
    header.field(std::uint8_t{1});
    header.field(std::uint8_t{0});
    header.word(1);
    coretx::storage::detail::Writer crc{directory.last(4)};
    crc.word(coretx::storage::crc32(directory.first(directory.size() - 4)));
}

struct KeyedSender : DashboardSender {
    struct Keys : DashboardSender::Keys {
        inline static fw::Key next{};
        static fw::Key service(coretx::TimestampUs) { return std::exchange(next, fw::Key::none); }
    };
    struct Watchdog : DashboardSender::Watchdog {
        static void forget_rf() noexcept {}
    };
};

template <typename Board>
void long_cancel_preserves_rf(const fw::RadioOutput output) {
    using Key = fw::Key;
    fw::models::Data model{};
    model.radio.transmitter = Board::transmitter_id();
    model.radio.output = output;
    seed_sender(model);

    fw::Application<Board> sender{};
    CHECK(sender.initialize() != fw::ApplicationState::fatal);
    CHECK(!sender.resume_rf_after_watchdog(Board::now_us()));
    const auto tick = [&] {
        if (output == fw::RadioOutput::external) {
            using Tx = DmaChannel<FakeIo, 1, 3>;
            if ((Tx::state() & dma::count_mask) != 0) {
                FakeIo::values[Tx::status] = dma::done;
            }
            FakeIo::values[0x4006A004] = UART0_S1_TDRE_MASK | UART0_S1_TC_MASK;
        }
        (void)sender.service(Board::now_us());
    };
    for (int i = 0; i < 300; ++i) {
        tick();
    }
    const auto press = [&](const Key key) {
        Board::Keys::next = key;
        tick();
    };
    const auto open_rf_menu = [&] {
        for (const auto key : {Key::ok_long, Key::down, Key::down}) {
            press(key);
        }
        CHECK(sender.menu().screen() == fw::MenuScreen::root);
    };
    open_rf_menu();
    press(Key::ok);
    CHECK(sender.output() == output);
    press(Key::cancel_long);
    CHECK(!sender.menu().visible() && sender.output() == output);
    press(Key::cancel_long);
    CHECK(!sender.menu().visible() && sender.output() == output);
    open_rf_menu();
    press(Key::ok);
    CHECK(sender.output() == fw::RadioOutput::off);
    press(Key::cancel);
    CHECK(sender.resume_rf_after_watchdog(Board::now_us()));
    CHECK(sender.output() == output);
}

#if CORETX_A7105
struct BindingSender : KeyedSender {
    struct InternalRFModule : DashboardSender::InternalRFModule {
        inline static constexpr coretx::afhds2a::RxId receiver{0x10203040};
        inline static bool active{}, complete{};
        inline static coretx::afhds2a::ReceiverOutput initialized_output{};
        coretx::afhds2a::Session link{};
        bool changed{};

        void initialize(coretx::afhds2a::TxId tx, coretx::afhds2a::RxId rx, coretx::TimestampUs,
                        coretx::afhds2a::ChannelMode mode, coretx::afhds2a::ReceiverOutput output) {
            initialized_output = output;
            CHECK(link.initialize(tx, rx, mode, output));
        }
        void activate() { active = true; }
        void deactivate() { active = false; }
        bool bind(coretx::TimestampUs now) {
            CHECK(active);
            link.start_bind(now);
            return true;
        }
        const auto& session() const { return link; }
        void service(coretx::TimestampUs, const coretx::afhds2a::Channels&, bool, coretx::TimestampUs) {
            if (link.binding() && std::exchange(complete, false)) {
                CHECK(link.initialize(DashboardSender::transmitter_id(), receiver));
                changed = true;
            }
        }
        bool take_receiver_changed() { return std::exchange(changed, false); }
    };
};

void successful_bind_keeps_rf_on_and_saves_receiver() {
    using Key = fw::Key;
    fw::models::Data model{};
    model.radio.transmitter = BindingSender::transmitter_id();
    model.radio.output = fw::RadioOutput::internal;
    model.radio.receiver_output = coretx::afhds2a::ReceiverOutput::sbus;
    seed_sender(model);

    fw::Application<BindingSender> sender{};
    CHECK(sender.initialize() != fw::ApplicationState::fatal);
    const auto tick = [&] { (void)sender.service(BindingSender::now_us()); };
    for (int i = 0; i < 300; ++i) {
        tick();
    }
    CHECK(!sender.model_review_required());
    CHECK(BindingSender::InternalRFModule::initialized_output == model.radio.receiver_output);
    const auto press = [&](const Key key) {
        BindingSender::Keys::next = key;
        tick();
    };
    for (const auto key : {Key::ok_long, Key::down, Key::down}) {
        press(key);
    }
    for (const auto output : {fw::RadioOutput::internal, fw::RadioOutput::off,
                              fw::RadioOutput::internal}) {
        press(Key::ok);
        CHECK(sender.output() == output);
        CHECK(sender.menu().screen() == fw::MenuScreen::root);
        CHECK(!sender.transfer_ready(sender.models().active()));
    }
    press(Key::down);
    press(Key::ok);
    BindingSender::InternalRFModule::complete = true;
    for (int i = 0; i < 300; ++i) {
        tick();
        CHECK(sender.output() == fw::RadioOutput::internal &&
              BindingSender::InternalRFModule::active);
    }
    fw::ModelStorage<BindingSender::Memory> restored{};
    restored.initialize(BindingSender::transmitter_id());
    for (int i = 0; i < 300; ++i) {
        restored.service(BindingSender::now_us(), BindingSender::Probe::result(), model.model,
                         model.radio);
    }
    CHECK(restored.loaded() &&
          restored.data().radio.receiver == BindingSender::InternalRFModule::receiver);
}
#endif

void minimal_dashboard_navigates_to_saved_multiswitch_pages() {
    fw::models::Data model{};
    model.radio.transmitter = DashboardSender::transmitter_id();
    auto& page = model.model.multiswitch[1];
    page.address = 42;
    page.layout = coretx::MultiSwitchLayout::rows2_columns2;
    page.labels[0] = {'L', 'i', 'g', 'h', 't'};
    page.momentary = 1U;
    CHECK(page.controls[1].set_condition({true, 0, coretx::SwitchPosition::up}));
    seed_sender(model);

    fw::Application<DashboardSender> sender{};
    CHECK(sender.initialize() != fw::ApplicationState::fatal);
    const auto tick = [&] { (void)sender.service(DashboardSender::now_us()); };
    for (int i = 0; i < 300; ++i) {
        tick();
    }
    CHECK(sender.models().editable());
    CHECK(sender.diagnostics().output_valid());
    CHECK(sender.diagnostics().dashboard_pages() ==
          2 + static_cast<std::size_t>(fw::features::telemetry_dashboard));
    const auto press = [&](std::uint8_t mask) {
        for (auto held : {mask, std::uint8_t{0}}) {
            FakeIo::matrix[2] = held;
            for (int i = 0; i < 30; ++i) {
                tick();
            }
        }
    };
    const auto check_tiles = [&](std::optional<std::size_t> selected) {
        coretx::ui::Framebuffer expected{};
        const auto switches = sender.diagnostics().raw().switches[0] == coretx::SwitchPosition::up
                                  ? std::uint8_t{2}
                                  : std::uint8_t{0};
        fw::render_multiswitch(page, 1, switches, selected, expected);
        const auto& actual = DashboardSender::Display::framebuffer();
        for (std::size_t row = 0; row < 6; ++row) {
            CHECK(std::ranges::equal(actual.page_bytes(row), expected.page_bytes(row)));
        }
    };
    CHECK(sender.diagnostics().page() == 0);
    press(1);
    if constexpr (fw::features::telemetry_dashboard) {
        CHECK(sender.diagnostics().on_telemetry_page());
        press(1);
    }
    const auto multiswitch_page = 1 + static_cast<std::size_t>(fw::features::telemetry_dashboard);
    CHECK(sender.diagnostics().page() == multiswitch_page);
    check_tiles(std::nullopt);
    press(4); // OK selects a MultiSwitch button.
    check_tiles(0);
    press(2); // Up moves the selection, not the dashboard.
    CHECK(sender.diagnostics().page() == multiswitch_page);
    check_tiles(3);
    press(8); // Back exits button selection.
    press(2);
    if constexpr (fw::features::telemetry_dashboard) {
        CHECK(sender.diagnostics().on_telemetry_page());
        press(2);
    }
    CHECK(sender.diagnostics().page() == 0);
}
#endif

} // namespace

int main() {
    a7105_releases_sdio_and_leaves_rf_off_on_missing_chip();
    uart0_sends_fresh_crsf_frames_and_receives_during_tx();
    uart0_supports_high_crsf_baudrates();
    uart0_keeps_channel_slots_with_multiswitch_and_configuration_pending();
    uart2_keeps_frames_across_main_loop_delays_and_reports_errors();
    rf_off_precedes_output_enable();
    buzzer_click_stops_after_25_ms();
    clock_and_adc_errors_are_reported();
    inputs_preserve_adc_banks_and_scan_rows();
    sender_reaches_eeprom_without_bind_at_boot();
    lcd_uses_split_bus_without_changing_rf_or_storage();
    sender_preserves_switch_c();
    sender_key_matrix_keeps_trim_and_long_ok_independent();
    swd_switches_use_i6x_sources_and_debounce();
    rf_off_menu_keeps_dashboard_logical_switches_and_backlight();
    calibration_without_lcd_pages_retries_a_bad_range();
    minimal_dashboard_reports_model_and_calibration();
    minimal_menu_uses_uart_for_configuration_and_offers_recovery();
    watchdog_only_recovers_a_single_reset_with_rf_active();
#if CORETX_CRSF && CORETX_MULTISWITCH
    long_cancel_preserves_rf<KeyedSender>(fw::RadioOutput::external);
#if CORETX_A7105
    long_cancel_preserves_rf<BindingSender>(fw::RadioOutput::internal);
    successful_bind_keeps_rf_on_and_saves_receiver();
#endif
    minimal_dashboard_navigates_to_saved_multiswitch_pages();
#endif
}
