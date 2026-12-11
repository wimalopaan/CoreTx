// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/i6/board.hpp"
#include "boards/i6/diagnostic.hpp"
#include "boards/i6/driver.hpp"
#include "platform/kl16/uart2.hpp"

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
    constexpr std::uint32_t cs = 1U << 4, clock = 1U << 5, sdio = 1U << 6;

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

    std::uint32_t output{}, direction{};
    unsigned command{}, written{}, received{};
    bool selected{};
    for (const auto& [address, value] : FakeIo::writes) {
        if (address == port + 0x14U) {
            direction = value;
        } else if (address == port + 4U) {
            output |= value;
            if (value == cs) {
                selected = false;
            } else if (selected && value == clock) {
                if ((direction & sdio) != 0) {
                    command = (command << 1U) | static_cast<unsigned>((output & sdio) != 0);
                    ++written;
                } else {
                    ++received;
                }
            }
        } else if (address == port + 8U) {
            output &= ~value;
            if (value == cs) {
                selected = true;
            }
        }
    }
    CHECK(written == 8 && received == 8);
    CHECK(command == (fw::a7105::read | fw::a7105::pll_ii));
}

void uart0_sends_fresh_crsf_frames_and_receives_during_tx() {
    namespace crsf = coretx::crsf;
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
    CHECK(service(19000, true, 19000) == CrsfError::none && Tx::state() == frame.size());
    CHECK(service(35000, true, 35000) == CrsfError::timeout);
    CHECK(!powered());
    CHECK(FakeIo::values[dma::mux] == 0 && FakeIo::values[dma::mux + 1] == 0);
    CHECK(FakeIo::values[base + 3] == 0);
    CHECK(FakeIo::values[pcr(Module::tx)] == 0x100 && FakeIo::values[pcr(Module::rx)] == 0x100);
    Module::initialize(TimestampUs{36000});
    FakeIo::values[RxChannel::status] = dma::errors;
    Module::dma_rx_interrupt();
    CHECK(service(36000, true, 36000) == CrsfError::dma && !powered());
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
    CHECK(Uart::write(frame.data(), frame.size()) == frame.size());
    CHECK(FakeIo::values[dma::mux + 3] == 0x87 && FakeIo::dma_addresses[Tx::base + 4] == data);
    frame[0] = 0;
    CHECK(*reinterpret_cast<const std::uint8_t*>(FakeIo::dma_addresses[Tx::base]) == 0xA5);
    CHECK(Uart::write(frame.data(), frame.size()) == 0);
    FakeIo::values[Tx::status] = dma::errors;
    CHECK(Uart::take_error() && Tx::state() == 0);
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
    CHECK(!snapshot.bind_pressed);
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
    CHECK(Sender::initialize() == coretx::firmware::stm32f072::HardwareError::none);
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
    CHECK(Sender::Hardware::sample(snapshot) && !snapshot.bind_pressed);
    CHECK(Board::sample(snapshot) && snapshot.bind_pressed);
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

void diagnostic_calculation_and_debounced_pages() {
    coretx::i6::Diagnostic diagnostic{};
    coretx::i6::Snapshot snapshot{};
    snapshot.adc = {0, 2048, 4095, 2048, 2048, 2048, 3000, 2048};
    CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.evaluation().frame.channels[0] == -1024);
    CHECK(diagnostic.evaluation().frame.channels[1] == 0);
    CHECK(diagnostic.evaluation().frame.channels[2] == 1024);
    snapshot.pressed[2] = 1;
    CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.page() == 0);
    CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.page() == 1);
    CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.page() == 1);
    coretx::ui::Framebuffer display{};
    for (unsigned page = 0; page < 4; ++page) {
        snapshot.pressed[2] = 0;
        CHECK(diagnostic.update(snapshot));
        CHECK(diagnostic.update(snapshot));
        snapshot.pressed[2] = 4;
        CHECK(diagnostic.update(snapshot));
        CHECK(diagnostic.update(snapshot));
        diagnostic.render(display, snapshot);
        bool ink{};
        for (const auto byte : display.bytes())
            ink |= byte != 0;
        CHECK(ink);
        if (diagnostic.page() == 3) {
            CHECK(display.pixel_at(8, 25));
            CHECK(!display.pixel_at(9, 25));
            CHECK(display.pixel_at(127, 53));
        }
    }
    snapshot.pressed[2] = 8;
    CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.update(snapshot));
    CHECK(diagnostic.page() == 0);
}

void sender_preserves_switch_c() {
    coretx::i6::Snapshot inputs{};
    inputs.adc = {111, 222, 333, 444, 555, 666, 777, 888};
    inputs.switch_levels = 5;
    const auto samples = coretx::i6::stock_samples(inputs);
    CHECK((samples == decltype(samples){111, 222, 333, 444, 4095, 0,
                                        555, 666, 888, 4095, 777}));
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
    expected.text(0, 16, "MODEL 2");
    expected.text(0, 32, coretx::ui::tr::need_cal);
    for (int y = 16; y < 48; ++y) {
        for (int x = 0; x < coretx::ui::Framebuffer::width; ++x) {
            CHECK(actual.pixel_at(x, y) == expected.pixel_at(x, y));
        }
    }

    auto setup = diagnostics.setup();
    setup.calibration.fill({0, 2048, 4095});
    CHECK(diagnostics.restore_calibration(setup));
    std::array<std::uint16_t, fw::stock_inputs.size()> samples{};
    samples.fill(2048);
    diagnostics.observe(samples, {});
    CHECK(diagnostics.output_valid());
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
    using fw::Key;
    using fw::MenuCommand;
    struct Store {
        fw::models::Data model{};
        bool ready{};
        bool save_allowed{true};
        unsigned writes{};
        std::size_t active_slot{1};
        bool busy() const { return false; }
        bool editable() const { return true; }
        auto& data() { return model; }
        bool save() {
            writes += save_allowed;
            return save_allowed;
        }
        bool catalog_loaded() const { return ready; }
        std::size_t active() const { return active_slot; }
        const char* message() const { return coretx::ui::tr::models_loading; }
        bool select(const std::size_t slot) {
            active_slot = slot;
            return true;
        }
    } store;
    fw::Diagnostics diagnostics{};
    fw::MinimalMenu menu{};
    const auto press = [&](const Key key, const fw::RadioOutput output = fw::RadioOutput::off) {
        return menu.handle(key, store, diagnostics, output);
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
        press(Key::down);
        CHECK(press(Key::ok) == MenuCommand::model_review);
        press(Key::down);
        CHECK(press(Key::ok) == MenuCommand::output);
        CHECK(press(Key::ok, fw::RadioOutput::external) == MenuCommand::output);
    }
    if constexpr (fw::features::a7105) {
        press(Key::down);
        CHECK(press(Key::ok, fw::RadioOutput::internal) == MenuCommand::bind);
    }
    if constexpr (fw::features::multiswitch) {
        press(Key::down);
        CHECK(press(Key::ok, fw::RadioOutput::external) == MenuCommand::none);
        CHECK(press(Key::ok) == MenuCommand::multiswitch_setup);
        fw::CompactMultiSwitchMenu editor;
        diagnostics.use_model(store.data().model);
        CHECK(editor.handle(Key::ok, store, diagnostics)); // Page 1.
        CHECK(editor.handle(Key::ok, store, diagnostics)); // Edit its address.
        CHECK(editor.handle(Key::up, store, diagnostics));
        store.save_allowed = false;
        CHECK(editor.handle(Key::ok, store, diagnostics));
        CHECK(store.data().model.multiswitch[0].address == -1 && store.writes == 0);
        store.save_allowed = true;
        CHECK(editor.handle(Key::ok, store, diagnostics));
        CHECK(store.data().model.multiswitch[0].address == 0 && store.writes == 1);
    }
    if constexpr (fw::features::crsf) {
        press(Key::down);
        CHECK(press(Key::ok, fw::RadioOutput::external) == MenuCommand::crsf_config);
        if constexpr (fw::features::a7105) {
            press(Key::down);
            CHECK(press(Key::ok, fw::RadioOutput::internal) == MenuCommand::none);
            CHECK(press(Key::ok) == MenuCommand::crsf_output);
        }
    }
    menu.offer_input_recovery(true);
    press(Key::down);
    CHECK(press(Key::ok) == MenuCommand::input_setup);
    press(Key::cancel_long);
    CHECK(!menu.visible());
}

} // namespace

int main() {
    a7105_releases_sdio_and_leaves_rf_off_on_missing_chip();
    uart0_sends_fresh_crsf_frames_and_receives_during_tx();
    uart0_keeps_channel_slots_with_multiswitch_and_configuration_pending();
    uart2_keeps_frames_across_main_loop_delays_and_reports_errors();
    rf_off_precedes_output_enable();
    clock_and_adc_errors_are_reported();
    inputs_preserve_adc_banks_and_scan_rows();
    sender_reaches_eeprom_without_bind_at_boot();
    lcd_uses_split_bus_without_changing_rf_or_storage();
    diagnostic_calculation_and_debounced_pages();
    sender_preserves_switch_c();
    swd_switches_use_i6x_sources_and_debounce();
    rf_off_menu_keeps_dashboard_logical_switches_and_backlight();
    calibration_without_lcd_pages_retries_a_bad_range();
    minimal_dashboard_reports_model_and_calibration();
    minimal_menu_uses_uart_for_configuration_and_offers_recovery();
}
