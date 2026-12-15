// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform/stm32f4/crsf.hpp"
#include "platform/stm32f4/crsf_full_duplex.hpp"
#include "platform/stm32f4/crsf_irq.hpp"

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
};

struct Pins {
    inline static constexpr Pin second_module_tx{Port::g, 14}, second_module_rx{Port::g, 9};
    inline static constexpr Pin third_module_tx{Port::b, 10}, third_module_rx{Port::b, 11};
    inline static constexpr Pin module_tx{Port::d, 5}, module_rx{Port::d, 6};
    inline static constexpr Pin module_external_power{Port::d, 8}, module_direction{Port::d, 4};
};

struct Client {
    int received{}, serviced{}, lost{};
    void close() {}
    void transport_lost() { ++lost; }
    void service(TimestampUs) { ++serviced; }
    void reset_stream() {}
    void on_frame(std::span<const std::uint8_t>, TimestampUs) { ++received; }
    std::size_t next_frame_size() const { return 0; }
    std::size_t next_frame(TimestampUs, crsf::config::Frame&) { return 0; }
    void defer_frame() {}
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
    CHECK(Full::set_baud(0, TimestampUs{Io::time}));
    Full::service(TimestampUs{Io::time}, channels, true, TimestampUs{Io::time}, nullptr);
    CHECK(Io::regs[USART6_BASE + offsetof(USART_TypeDef, BRR)] == 139);
    CHECK((Io::regs[cr1] & USART_CR1_RE) != 0);
    Io::regs[DMA2_BASE + offsetof(DMA_TypeDef, LISR)] = DMA_LISR_TEIF1;
    Full::rx_interrupt();
    CHECK(Full::service(TimestampUs{Io::time}, channels, true, TimestampUs{Io::time}, nullptr) ==
          firmware::CrsfError::dma);
    CHECK(shared.lost == 1 && Full::config().lost == 1);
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
    CHECK((Io::regs[aux_cr1] & (USART_CR1_RE | USART_CR1_TCIE)) ==
          (USART_CR1_RE | USART_CR1_TCIE));
    Io::regs[USART3_BASE + offsetof(USART_TypeDef, SR)] = USART_SR_TC;
    Aux::usart_interrupt();
    Aux::power_off();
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
    full_duplex_and_independence();
    shared_client_exclusive_on_usart2();
    aux_usart3_full_duplex_dma();
    receive_overflow_stops_transmission();
}
