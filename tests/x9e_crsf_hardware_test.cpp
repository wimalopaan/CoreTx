// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform/stm32f4/crsf.hpp"
#include "platform/stm32f4/crsf_full_duplex.hpp"
#include "platform/stm32f4/crsf_irq.hpp"
#include "boards/x9e/hardware.hpp"
#include "boards/x9e/top_lcd.hpp"
#include "platform/stm32/lcd.hpp"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>

namespace {
using namespace coretx;
using namespace coretx::stm32f4;

void check(bool value, const char* text, int line) {
    if (!value) {
        std::fprintf(stderr, "line %d: %s\n", line, text);
        std::exit(1);
    }
}
#define CHECK(x) check(static_cast<bool>(x), #x, __LINE__)

struct Io {
    inline static std::map<std::uintptr_t, std::uintptr_t> regs{};
    inline static std::vector<std::pair<std::uintptr_t, std::uintptr_t>> writes{};
    inline static std::vector<std::uint8_t> lcd_commands{};
    inline static std::uint32_t time{};
    static std::uint32_t read32(std::uintptr_t address) {
        return static_cast<std::uint32_t>(regs[address]);
    }
    static void write32(std::uintptr_t address, std::uintptr_t value) {
        regs[address] = value;
        writes.emplace_back(address, value);
    }
    static void disable_irq(IRQn_Type) {}
    static void enable_irq(IRQn_Type) {}
    static void clear_pending_irq(IRQn_Type) {}
    static void dma_barrier() {}
    static std::uint32_t now_us() { return time; }
    static void delay_us(std::uint32_t us) { time += us; }
    static void write8(std::uintptr_t address, std::uint8_t value) {
        CHECK(address == SPI3_BASE + offsetof(SPI_TypeDef, DR));
        lcd_commands.push_back(value);
    }
};

void lcd_refreshes_only_changed_pixel_pairs() {
    using Display = stm32::SpiLcd<Io, x9e::Hardware>;
    using Error = firmware::LcdError;
    constexpr auto stream = DMA1_Stream7_BASE;
    constexpr auto status = DMA1_BASE + offsetof(DMA_TypeDef, HISR);
    constexpr auto count = stream + offsetof(DMA_Stream_TypeDef, NDTR);
    constexpr auto source = stream + offsetof(DMA_Stream_TypeDef, M0AR);
    const auto complete = [&] {
        CHECK(Io::regs[count] == 212);
        Io::regs[stream + offsetof(DMA_Stream_TypeDef, CR)] = 0;
        Io::regs[status] = DMA_HISR_TCIF7;
        CHECK(Display::service() == Error::none);
        Io::regs[status] = 0;
    };
    Io::regs.clear();
    Io::writes.clear();
    Io::regs[SPI3_BASE + offsetof(SPI_TypeDef, SR)] = SPI_SR_TXE;
    CHECK(Display::initialize() == Error::none);
    auto& frame = Display::framebuffer();
    frame.clear();
    Display::begin_frame();
    for (unsigned row = 0; row < 32; ++row) {
        CHECK(Display::busy() && Display::service() == Error::none);
        complete();
    }
    Io::time += 20'000;
    CHECK(Display::service() == Error::none && !Display::busy());
    Io::lcd_commands.clear();
    frame.pixel(3, 34);
    frame.pixel(4, 35);
    Display::begin_frame();
    CHECK(Display::service() == Error::none);
    CHECK((Io::lcd_commands == std::vector<std::uint8_t>{0, 0x10, 0x61, 0x71}));
    const auto* data = reinterpret_cast<const std::uint8_t*>(Io::regs[source]);
    CHECK(data[2] == 0 && data[3] == 0x0F && data[4] == 0xF0);
    complete();
    CHECK(!Display::busy());
    Display::begin_frame();
    CHECK(!Display::busy());
}

void top_lcd_writes_addressed_segment_data() {
    using Top = x9e::TopLcd<Io, x9e::Hardware>;
    using Bits = std::vector<unsigned>;
    const auto transactions = [] {
        std::vector<std::pair<int, Bits>> captured;
        bool active{}, data{};
        for (const auto& [address, value] : Io::writes) {
            if (address != GPIOG_BASE + offsetof(GPIO_TypeDef, BSRR)) continue;
            if (value == (1U << 19) || value == (1U << 31)) {
                CHECK(!active);
                active = true;
                captured.emplace_back(value == (1U << 19) ? 1 : 2, Bits{});
            } else if (value == (1U << 3) || value == (1U << 15)) {
                active = false;
            } else if (value == (1U << 5) || value == (1U << 21)) {
                data = value == (1U << 5);
            } else if (active && value == (1U << 4)) {
                captured.back().second.push_back(data);
            }
        }
        CHECK(!active);
        return captured;
    };
    const auto field = [](const Bits& bits, unsigned start, unsigned count) {
        unsigned value{};
        for (unsigned i = start; i < start + count; ++i) value = value * 2 + bits.at(i);
        return value;
    };
    Io::writes.clear();
    Top::initialize();
    const auto init = transactions();
    CHECK(init.size() == 8);
    CHECK(init[0].first == 1 && init[3].first == 2 && init[0].second.size() == 12);
    CHECK(field(init[0].second, 0, 3) == 4 && field(init[0].second, 3, 8) == 0x03 &&
          field(init[2].second, 3, 8) == 0x29);
    Io::writes.clear();
    Top::show(754, 10, {84, 5}, std::nullopt);
    const auto update = transactions();
    CHECK(update.size() == 2 && update[0].first == 1 && update[1].first == 2);
    CHECK(update[0].second.size() == 97 && update[1].second.size() == 65);
    CHECK(field(update[0].second, 0, 9) == 0b101000000 &&
          field(update[1].second, 0, 9) == 0b101000000);
    CHECK(field(update[0].second, 9, 8) == 0x06 && field(update[0].second, 17, 8) == 0x6D);
    CHECK(field(update[1].second, 49, 8) == 0xF7 && field(update[1].second, 57, 8) == 0x60);
    Io::writes.clear();
    Top::show(754, 10, {84, 5}, std::nullopt);
    CHECK(Io::writes.empty());
    Top::show(755, 10, {84, 5}, std::nullopt);
    CHECK(transactions().size() == 1 && transactions()[0].first == 1);
}

struct Pins {
    inline static constexpr Pin second_module_tx{Port::g, 14}, second_module_rx{Port::g, 9};
    inline static constexpr Pin third_module_tx{Port::b, 10}, third_module_rx{Port::b, 11};
    inline static constexpr Pin module_tx{Port::d, 5}, module_rx{Port::d, 6};
    inline static constexpr Pin module_external_power{Port::d, 8}, module_direction{Port::d, 4};
};

struct Client {
    int received{}, serviced{}, lost{};
    bool read_pending{};
    void close() {}
    void transport_lost() { ++lost; }
    void service(TimestampUs) { ++serviced; }
    void reset_stream() {}
    void on_frame(std::span<const std::uint8_t>, TimestampUs) { ++received; }
    std::size_t next_frame_size() const { return read_pending ? 8 : 0; }
    std::size_t next_frame(TimestampUs, crsf::config::Frame& frame) {
        if (!read_pending) return 0;
        read_pending = false;
        frame[2] = crsf::CRSF_FRAMETYPE_PARAMETER_READ;
        return 8;
    }
    void defer_frame() { read_pending = true; }
};

using Full = CrsfFullDuplex<Io, Pins, Client, Client>;
using Aux = CrsfFullDuplex<Io, Pins, Client, Client, CrsfUsart3>;
using Half = Crsf<Io, Pins, Client, true>;

template <typename Transport> struct ModuleEntry { using Module = Transport; };
using TwoLinks = std::tuple<ModuleEntry<Half>, ModuleEntry<Full>>;
using ThreeLinks = std::tuple<ModuleEntry<Half>, ModuleEntry<Aux>, ModuleEntry<Full>>;
static_assert(crsf_irq_handler<DMA1_Stream5_IRQn, TwoLinks>() == &Half::rx_interrupt);
static_assert(crsf_irq_handler<DMA2_Stream6_IRQn, TwoLinks>() == &Full::tx_interrupt);
static_assert(crsf_irq_handler<USART6_IRQn, TwoLinks>() == &Full::usart_interrupt);
static_assert(crsf_irq_handler<DMA1_Stream1_IRQn, TwoLinks>() == nullptr);
static_assert(crsf_irq_handler<DMA1_Stream3_IRQn, TwoLinks>() == nullptr);
static_assert(crsf_irq_handler<USART3_IRQn, TwoLinks>() == nullptr);
static_assert(crsf_irq_handler<USART3_IRQn, ThreeLinks>() == &Aux::usart_interrupt);
static_assert(crsf_irq_handler<USART6_IRQn, ThreeLinks>() == &Full::usart_interrupt);

constexpr auto rx = DMA2_Stream1_BASE;
constexpr auto tx = DMA2_Stream6_BASE;
constexpr auto aux_rx = DMA1_Stream1_BASE;
constexpr auto aux_tx = DMA1_Stream3_BASE;
constexpr auto cr1 = USART6_BASE + offsetof(USART_TypeDef, CR1);
constexpr auto cr3 = USART6_BASE + offsetof(USART_TypeDef, CR3);
constexpr auto aux_cr1 = USART3_BASE + offsetof(USART_TypeDef, CR1);
constexpr auto aux_cr3 = USART3_BASE + offsetof(USART_TypeDef, CR3);

void inject(std::uintptr_t stream, const std::size_t offset = 0) {
    const auto address = Io::regs[stream + offsetof(DMA_Stream_TypeDef, M0AR)];
    auto* ring = reinterpret_cast<volatile std::uint8_t*>(address);
    const std::uint8_t type = crsf::CRSF_FRAMETYPE_DEVICE_INFO;
    ring[offset] = crsf::CRSF_ADDRESS_RADIO_TRANSMITTER;
    ring[offset + 1] = 2;
    ring[offset + 2] = type;
    ring[offset + 3] = crsf::crc8_byte(0, type);
    Io::regs[stream + offsetof(DMA_Stream_TypeDef, NDTR)] = 508 - offset;
}

void full_duplex_and_independence() {
    Io::regs.clear();
    Io::writes.clear();
    Io::time = 0;
    Io::regs[DMA2_Stream0_BASE + offsetof(DMA_Stream_TypeDef, CR)] = 0x1234;
    Io::regs[DMA2_Stream4_BASE + offsetof(DMA_Stream_TypeDef, CR)] = 0x5678;
    Io::regs[GPIOG_BASE + offsetof(GPIO_TypeDef, MODER)] = 2U << 22;
    Client shared;
    Full::bind_config(&shared);
    Full::initialize(TimestampUs{0});
    CHECK(Full::error() == firmware::CrsfError::none);
    CHECK(Io::regs[DMA2_Stream0_BASE + offsetof(DMA_Stream_TypeDef, CR)] == 0x1234);
    CHECK(Io::regs[DMA2_Stream4_BASE + offsetof(DMA_Stream_TypeDef, CR)] == 0x5678);
    CHECK((Io::regs[GPIOG_BASE + offsetof(GPIO_TypeDef, MODER)] & (3U << 22)) == (2U << 22));
    CHECK((Io::regs[GPIOG_BASE + offsetof(GPIO_TypeDef, AFR) + 4] >> 24 & 15U) == 8);
    CHECK((Io::regs[GPIOG_BASE + offsetof(GPIO_TypeDef, AFR) + 4] >> 4 & 15U) == 8);
    CHECK((Io::regs[rx + offsetof(DMA_Stream_TypeDef, CR)] & DMA_SxCR_CIRC) != 0);
    CHECK((Io::regs[rx + offsetof(DMA_Stream_TypeDef, CR)] & DMA_SxCR_CHSEL) ==
          (DMA_SxCR_CHSEL_2 | DMA_SxCR_CHSEL_0));
    for (const auto& [address, value] : Io::writes) {
        (void)value;
        CHECK(address != GPIOG_BASE + offsetof(GPIO_TypeDef, BSRR));
    }
    Io::time = 300'000;
    crsf::Channels channels{};
    CHECK(Full::service(TimestampUs{Io::time}, channels, true, TimestampUs{Io::time}, nullptr) ==
          firmware::CrsfError::none);
    CHECK((Io::regs[tx + offsetof(DMA_Stream_TypeDef, CR)] & DMA_SxCR_CIRC) == 0);
    CHECK((Io::regs[cr3] & (USART_CR3_DMAR | USART_CR3_DMAT)) ==
          (USART_CR3_DMAR | USART_CR3_DMAT));
    CHECK((Io::regs[cr1] & USART_CR1_RE) != 0);
    inject(rx);
    Io::time += 100;
    Full::service(TimestampUs{Io::time}, channels, true, TimestampUs{Io::time}, nullptr);
    CHECK(Full::config().received == 1 && shared.received == 1);
    CHECK((Io::regs[cr1] & USART_CR1_RE) != 0);
    Io::regs[DMA2_BASE + offsetof(DMA_TypeDef, HISR)] = DMA_HISR_TCIF6;
    Io::regs[tx + offsetof(DMA_Stream_TypeDef, CR)] = 0;
    Full::tx_interrupt();
    CHECK((Io::regs[cr3] & USART_CR3_DMAR) != 0);
    CHECK((Io::regs[cr1] & (USART_CR1_RE | USART_CR1_TCIE)) ==
          (USART_CR1_RE | USART_CR1_TCIE));
    Io::regs[USART6_BASE + offsetof(USART_TypeDef, SR)] = USART_SR_TC;
    Full::usart_interrupt();
    inject(rx, 4);
    Io::regs[rx + offsetof(DMA_Stream_TypeDef, NDTR)] = 506;
    Full::service(TimestampUs{Io::time}, channels, false, TimestampUs{Io::time}, nullptr);
    CHECK(shared.received == 1);
    Io::regs[rx + offsetof(DMA_Stream_TypeDef, NDTR)] = 504;
    Io::time += 11'000;
    Full::service(TimestampUs{Io::time}, channels, false, TimestampUs{Io::time}, nullptr);
    CHECK(Full::config().received == 2 && shared.received == 2);
    CHECK(Full::set_baud(0, TimestampUs{Io::time}));
    Full::service(TimestampUs{Io::time}, channels, true, TimestampUs{Io::time}, nullptr);
    CHECK(Io::regs[USART6_BASE + offsetof(USART_TypeDef, BRR)] == 521);
    CHECK((Io::regs[cr1] & USART_CR1_RE) != 0);
    Io::regs[DMA2_BASE + offsetof(DMA_TypeDef, LISR)] = DMA_LISR_TEIF1;
    Full::rx_interrupt();
    CHECK(Full::service(TimestampUs{Io::time}, channels, true, TimestampUs{Io::time}, nullptr) ==
          firmware::CrsfError::dma);
    CHECK(shared.lost == 1 && Full::config().lost == 1);
    Full::bind_config(nullptr);
    Full::power_off();
}

void full_duplex_config_uses_gap_unavailable_to_multiswitch() {
    Io::regs.clear();
    Io::time = 0;
    Client shared;
    Full::initialize(TimestampUs{0});
    Full::bind_config(&shared);
    Model model{};
    model.multiswitch[0].address = 42;
    multiswitch::Pages pages{};
    pages.configure(model);
    const auto service = [&](const std::uint32_t time, const std::uint32_t sampled_at) {
        Io::time = time;
        CHECK(Full::service(TimestampUs{time}, {}, true, TimestampUs{sampled_at}, &pages) ==
              firmware::CrsfError::none);
    };
    const auto finish_tx = [] {
        Io::regs[DMA2_BASE + offsetof(DMA_TypeDef, HISR)] = DMA_HISR_TCIF6;
        Io::regs[tx + offsetof(DMA_Stream_TypeDef, CR)] = 0;
        Full::tx_interrupt();
        Io::regs[DMA2_BASE + offsetof(DMA_TypeDef, HISR)] = 0;
        Io::regs[USART6_BASE + offsetof(USART_TypeDef, SR)] = USART_SR_TC;
        Full::usart_interrupt();
    };
    service(300'000, 291'650);
    CHECK(Io::regs[tx + offsetof(DMA_Stream_TypeDef, NDTR)] == crsf::ChannelsFrame{}.size());
    finish_tx();

    Full::config().read_pending = true;
    shared.read_pending = true;
    service(301'500, 291'650);
    CHECK(Full::config().read_pending && !shared.read_pending);
    CHECK(Io::regs[tx + offsetof(DMA_Stream_TypeDef, NDTR)] == 8);
    finish_tx();

    service(302'000, 292'150);
    CHECK(!Full::config().read_pending);
    CHECK(Io::regs[tx + offsetof(DMA_Stream_TypeDef, NDTR)] == 8);
    CHECK(pages.due(TimestampUs{302'000}).has_value());
    finish_tx();

    service(302'500, 302'500);
    CHECK(Io::regs[tx + offsetof(DMA_Stream_TypeDef, NDTR)] == multiswitch::Frame{}.size());
    CHECK(!pages.due(TimestampUs{302'500}).has_value());
    finish_tx();
    Full::bind_config(nullptr);
    Full::power_off();
}

void shared_client_exclusive_on_usart2() {
    Io::regs.clear();
    Io::writes.clear();
    Io::time = 0;
    Half::bind_config(false);
    Half::initialize(TimestampUs{0});
    inject(DMA1_Stream5_BASE);
    crsf::Channels channels{};
    Half::service(TimestampUs{0}, channels, false, TimestampUs{0}, nullptr);
    CHECK(Half::config().received == 0 && Half::config().serviced == 0);
    Half::bind_config(true);
    inject(DMA1_Stream5_BASE, 4);
    Half::service(TimestampUs{0}, channels, false, TimestampUs{0}, nullptr);
    CHECK(Half::config().received == 1 && Half::config().serviced == 1);
    Io::regs[DMA1_BASE + offsetof(DMA_TypeDef, HISR)] = DMA_HISR_TEIF5;
    Half::rx_interrupt();
    CHECK(Half::service(TimestampUs{0}, channels, false, TimestampUs{0}, nullptr) ==
          firmware::CrsfError::dma);
    CHECK(Half::config().lost == 1);
    Io::regs[DMA1_BASE + offsetof(DMA_TypeDef, HISR)] = 0;
    Half::bind_config(false);
    Half::initialize(TimestampUs{0});
    Io::regs[DMA1_BASE + offsetof(DMA_TypeDef, HISR)] = DMA_HISR_TEIF5;
    Half::rx_interrupt();
    CHECK(Half::service(TimestampUs{0}, channels, false, TimestampUs{0}, nullptr) ==
          firmware::CrsfError::dma);
    CHECK(Half::config().lost == 1);
    Half::power_off();
}

void buffered_parameter_reply_survives_service_gap() {
    constexpr auto bay_rx = DMA1_Stream5_BASE;
    constexpr auto ndtr = bay_rx + offsetof(DMA_Stream_TypeDef, NDTR);
    Io::regs.clear();
    Half::initialize(TimestampUs{0});
    Half::bind_config(true);
    const auto received = Half::config().received;
    const auto ring_size = Io::regs[ndtr];
    auto* ring = reinterpret_cast<volatile std::uint8_t*>(
        Io::regs[bay_rx + offsetof(DMA_Stream_TypeDef, M0AR)]);
    std::array<std::uint8_t, 16> reply{crsf::CRSF_ADDRESS_FLIGHT_CONTROLLER, 14,
                                      crsf::CRSF_FRAMETYPE_PARAMETER_SETTINGS_ENTRY,
                                      crsf::CRSF_ADDRESS_RADIO_TRANSMITTER,
                                      crsf::CRSF_ADDRESS_CRSF_RECEIVER, 1, 0};
    for (const auto byte : std::span{reply}.subspan(2, reply.size() - 3)) {
        reply.back() = crsf::crc8_byte(reply.back(), byte);
    }
    const auto service = [](const std::uint32_t time) {
        Io::time = time;
        CHECK(Half::service(TimestampUs{time}, {}, false, TimestampUs{time}, nullptr) ==
              firmware::CrsfError::none);
    };
    for (std::size_t i{}; i < reply.size(); ++i) {
        ring[i] = reply[i];
    }
    Io::regs[ndtr] = ring_size - 8;
    service(1'000);
    CHECK(Half::config().received == received);
    Io::regs[ndtr] = ring_size - reply.size();
    service(12'000);
    CHECK(Half::config().received == received + 1);

    // With no new DMA bytes, a genuinely incomplete frame still expires.
    for (std::size_t i{}; i < reply.size(); ++i) {
        ring[reply.size() + i] = reply[i];
    }
    Io::regs[ndtr] = ring_size - reply.size() - 8;
    service(13'000);
    service(24'000);
    Io::regs[ndtr] = ring_size - 2 * reply.size();
    service(25'000);
    CHECK(Half::config().received == received + 1);
    Half::bind_config(false);
    Half::power_off();
}

void elrs_uid_reply_reaches_bind_manager() {
    auto& bind = firmware::elrs_bind_transport;
    const auto check_port = [&]<typename Module>(const std::uintptr_t stream) {
        Io::regs.clear();
        Io::time = 0;
        Module::initialize(TimestampUs{0});
        const auto endpoint = &Module::config();
        CHECK(bind.read_uid(endpoint, firmware::ElrsBindTarget::tx));
        bind.frame_sent(endpoint, TimestampUs{1'000});

        // ExpressLRS MSPv1 reply: TX to handset, UID subcommand, six bytes, MSP XOR and CRSF CRC.
        std::array<std::uint8_t, 17> reply{
            0xC8, 15, 0x7B, 0xEA, 0xEE, 0x30, 7, 0x2D, 0, 1, 2, 3, 4, 5, 6, 0x2D, 0};
        reply.back() = crsf::crc8(std::span{reply}.subspan(2, 14));
        auto* ring = reinterpret_cast<volatile std::uint8_t*>(
            Io::regs[stream + offsetof(DMA_Stream_TypeDef, M0AR)]);
        for (std::size_t i{}; i < reply.size(); ++i) ring[i] = reply[i];
        Io::regs[stream + offsetof(DMA_Stream_TypeDef, NDTR)] -= reply.size();
        Io::time = 1'500;
        CHECK(Module::service(TimestampUs{Io::time}, {}, false, TimestampUs{Io::time}, nullptr) ==
              firmware::CrsfError::none);
        CHECK(bind.status() == firmware::ElrsBindStatus::confirmed);
        constexpr firmware::ElrsBindTransport::Uid expected{1, 2, 3, 4, 5, 6};
        CHECK(bind.uid(firmware::ElrsBindTarget::tx) == expected);
        Module::power_off();
    };
    check_port.operator()<Half>(DMA1_Stream5_BASE);
    check_port.operator()<Full>(rx);
    check_port.operator()<Aux>(aux_rx);
}

void parameter_read_uses_gap_unavailable_to_multiswitch() {
    constexpr auto bay_tx = DMA1_Stream6_BASE;
    constexpr auto bay_status = USART2_BASE + offsetof(USART_TypeDef, SR);
    Io::regs.clear();
    Io::time = 0;
    Half::initialize(TimestampUs{0});
    Half::bind_config(true);
    coretx::Model model{};
    model.multiswitch[0].address = 42;
    multiswitch::Pages pages{};
    pages.configure(model);
    crsf::Channels channels{};
    const auto service = [&](const std::uint32_t now, const std::uint32_t sample) {
        Io::time = now;
        CHECK(Half::service(TimestampUs{now}, channels, true, TimestampUs{sample}, &pages) ==
              firmware::CrsfError::none);
    };
    const auto finish_tx = [&] {
        Io::regs[bay_tx + offsetof(DMA_Stream_TypeDef, CR)] = 0;
        Io::regs[DMA1_BASE + offsetof(DMA_TypeDef, HISR)] = DMA_HISR_TCIF6;
        Half::tx_interrupt();
        Io::regs[DMA1_BASE + offsetof(DMA_TypeDef, HISR)] = 0;
        Io::regs[bay_status] = USART_SR_TC;
        Half::usart_interrupt();
        Io::regs[bay_status] = 0;
    };
    service(300'000, 291'650);
    CHECK(Io::regs[bay_tx + offsetof(DMA_Stream_TypeDef, NDTR)] == crsf::ChannelsFrame{}.size());
    finish_tx();
    Half::config().read_pending = true;
    CHECK(pages.due(TimestampUs{301'500}).has_value());
    service(301'500, 291'650);
    CHECK(!Half::config().read_pending);
    CHECK(Io::regs[bay_tx + offsetof(DMA_Stream_TypeDef, NDTR)] == 8);
    CHECK(pages.due(TimestampUs{301'500}).has_value());
    finish_tx();

    service(302'000, 302'000);
    CHECK(Io::regs[bay_tx + offsetof(DMA_Stream_TypeDef, NDTR)] == multiswitch::Frame{}.size());
    CHECK(!pages.due(TimestampUs{302'000}).has_value());
    finish_tx();
    Half::power_off();
}

void aux_usart3_full_duplex_dma() {
    Io::regs.clear();
    Io::writes.clear();
    Io::time = 0;
    Io::regs[DMA1_Stream0_BASE + offsetof(DMA_Stream_TypeDef, CR)] = 0x1234;
    Io::regs[DMA1_Stream2_BASE + offsetof(DMA_Stream_TypeDef, CR)] = 0x5678;
    Io::regs[DMA1_Stream5_BASE + offsetof(DMA_Stream_TypeDef, CR)] = 0x9ABC;
    Io::regs[DMA1_Stream6_BASE + offsetof(DMA_Stream_TypeDef, CR)] = 0xDEF0;
    Aux::initialize(TimestampUs{0});
    CHECK(Aux::error() == firmware::CrsfError::none);
    CHECK((Io::regs[RCC_BASE + offsetof(RCC_TypeDef, APB1ENR)] & RCC_APB1ENR_USART3EN) != 0);
    CHECK((Io::regs[GPIOB_BASE + offsetof(GPIO_TypeDef, AFR) + 4] >> 8 & 15U) == 7);
    CHECK((Io::regs[GPIOB_BASE + offsetof(GPIO_TypeDef, AFR) + 4] >> 12 & 15U) == 7);
    CHECK((Io::regs[GPIOB_BASE + offsetof(GPIO_TypeDef, MODER)] & (15U << 20)) ==
          (10U << 20));
    CHECK((Io::regs[aux_rx + offsetof(DMA_Stream_TypeDef, CR)] & DMA_SxCR_CIRC) != 0);
    CHECK((Io::regs[aux_rx + offsetof(DMA_Stream_TypeDef, CR)] & DMA_SxCR_CHSEL) ==
          DMA_SxCR_CHSEL_2);
    CHECK(Io::regs[DMA1_Stream0_BASE + offsetof(DMA_Stream_TypeDef, CR)] == 0x1234);
    CHECK(Io::regs[DMA1_Stream2_BASE + offsetof(DMA_Stream_TypeDef, CR)] == 0x5678);
    CHECK(Io::regs[DMA1_Stream5_BASE + offsetof(DMA_Stream_TypeDef, CR)] == 0x9ABC);
    CHECK(Io::regs[DMA1_Stream6_BASE + offsetof(DMA_Stream_TypeDef, CR)] == 0xDEF0);
    Io::time = 300'000;
    crsf::Channels channels{};
    CHECK(Aux::set_baud(6U, TimestampUs{Io::time}));
    CHECK(Aux::service(TimestampUs{Io::time}, channels, true, TimestampUs{Io::time}, nullptr) ==
          firmware::CrsfError::none);
    CHECK(Aux::service(TimestampUs{Io::time}, channels, true, TimestampUs{Io::time}, nullptr) ==
          firmware::CrsfError::none);
    CHECK((Io::regs[aux_tx + offsetof(DMA_Stream_TypeDef, CR)] & DMA_SxCR_EN) != 0);
    CHECK((Io::regs[aux_tx + offsetof(DMA_Stream_TypeDef, CR)] & DMA_SxCR_CHSEL) ==
          DMA_SxCR_CHSEL_2);
    CHECK((Io::regs[aux_cr3] & (USART_CR3_DMAR | USART_CR3_DMAT)) ==
          (USART_CR3_DMAR | USART_CR3_DMAT));
    inject(aux_rx);
    ++Io::time;
    CHECK(Aux::service(TimestampUs{Io::time}, channels, true, TimestampUs{Io::time}, nullptr) ==
          firmware::CrsfError::none);
    CHECK(Aux::config().received == 1);
    Io::regs[DMA1_BASE + offsetof(DMA_TypeDef, LISR)] = DMA_LISR_TCIF3;
    Io::regs[aux_tx + offsetof(DMA_Stream_TypeDef, CR)] = 0;
    Aux::tx_interrupt();
    CHECK((Io::regs[aux_cr1] & (USART_CR1_RE | USART_CR1_TCIE | USART_CR1_OVER8)) ==
          (USART_CR1_RE | USART_CR1_TCIE | USART_CR1_OVER8));
    Io::regs[USART3_BASE + offsetof(USART_TypeDef, SR)] = USART_SR_TC;
    Aux::usart_interrupt();
    CHECK((Io::regs[aux_cr1] & USART_CR1_OVER8) != 0);
    Aux::power_off();
}

void high_baudrates_on_all_x9e_ports() {
    const auto check_port = []<typename Module>(const std::uintptr_t base, const bool apb2) {
        Io::regs.clear();
        Io::time = 300'000;
        const auto control = base + offsetof(USART_TypeDef, CR1);
        const auto brr = base + offsetof(USART_TypeDef, BRR);
        Module::initialize(TimestampUs{0});
        for (const auto index : {4U, 5U, 6U, 1U}) {
            const auto select = TimestampUs{Io::time};
            CHECK(Module::set_baud(index, select));
            CHECK(Module::service(select, {}, false, select, nullptr) == firmware::CrsfError::none);
            constexpr std::array apb1_divisors{33U, 16U, 0x10U, 75U};
            constexpr std::array apb2_divisors{65U, 32U, 16U, 150U};
            const auto row = index == 1U ? 3U : index - 4U;
            CHECK(Io::regs[brr] == (apb2 ? apb2_divisors[row] : apb1_divisors[row]));
            CHECK(((Io::regs[control] & USART_CR1_OVER8) != 0) == (!apb2 && index == 6U));
            CHECK((Io::regs[control] & USART_CR1_RE) != 0);
        }
        CHECK(!Module::set_baud(7U, TimestampUs{Io::time}));
        Module::power_off();
    };
    check_port.operator()<Half>(USART2_BASE, false);
    check_port.operator()<Full>(USART6_BASE, true);
    check_port.operator()<Aux>(USART3_BASE, false);
}

void receive_overflow_stops_transmission() {
    Io::regs.clear();
    Io::writes.clear();
    Io::time = 300'000;
    Client shared;
    Full::bind_config(&shared);
    Full::initialize(TimestampUs{0});
    const auto lost = Full::config().lost;
    Io::regs[DMA2_BASE + offsetof(DMA_TypeDef, LISR)] = DMA_LISR_TCIF1;
    Full::rx_interrupt();
    Io::regs[DMA2_BASE + offsetof(DMA_TypeDef, LISR)] = 0;
    Io::writes.clear();
    crsf::Channels channels{};
    CHECK(Full::service(TimestampUs{Io::time}, channels, true, TimestampUs{Io::time}, nullptr) ==
          firmware::CrsfError::sequence);
    CHECK(Full::config().lost == lost + 1 && shared.lost == 1);
    for (const auto& [address, value] : Io::writes) {
        CHECK(address != cr3 || (value & USART_CR3_DMAT) == 0);
        CHECK(address != tx + offsetof(DMA_Stream_TypeDef, CR) || (value & DMA_SxCR_EN) == 0);
    }
    Full::bind_config(nullptr);
}
} // namespace

int main() {
    lcd_refreshes_only_changed_pixel_pairs();
    top_lcd_writes_addressed_segment_data();
    full_duplex_and_independence();
    full_duplex_config_uses_gap_unavailable_to_multiswitch();
    shared_client_exclusive_on_usart2();
    buffered_parameter_reply_survives_service_gap();
    elrs_uid_reply_reaches_bind_manager();
    parameter_read_uses_gap_unavailable_to_multiswitch();
    aux_usart3_full_duplex_dma();
    high_baudrates_on_all_x9e_ports();
    receive_overflow_stops_transmission();
}
