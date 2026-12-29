// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/controls.hpp"
#include "boards/common/crsf_ui.hpp"
#include "boards/common/input_storage.hpp"
#include "boards/common/model_codec.hpp"
#include "boards/pocket/board.hpp"
#include "platform/stm32f4/crsf_irq.hpp"

#include <cstdio>
#include <cstdlib>
#include <map>

namespace {
using namespace coretx;
using namespace coretx::stm32f4;

void check(bool result, const char* expression, int line) {
    if (!result) {
        std::fprintf(stderr, "line %d: %s\n", line, expression);
        std::exit(EXIT_FAILURE);
    }
}
#define CHECK(x) check(static_cast<bool>(x), #x, __LINE__)

struct Io {
    static constexpr auto scl = 1U << pocket::Hardware::eeprom_scl.number;
    static constexpr auto sda = 1U << pocket::Hardware::eeprom_sda.number;
    inline static std::map<std::uintptr_t, std::uintptr_t> regs{};
    inline static std::uint32_t time{};
    inline static bool eeprom_ack{}, clock_held{}, i2c_active{}, i2c_stopped{};
    inline static unsigned clocks{}, address_byte{};
    static std::uint32_t read32(std::uintptr_t address) {
        if (address == GPIOB_BASE + offsetof(GPIO_TypeDef, IDR)) {
            auto input = static_cast<std::uint32_t>(regs[GPIOB_BASE + offsetof(GPIO_TypeDef, ODR)]);
            if (clock_held) input &= ~scl;
            if (i2c_active && eeprom_ack && clocks == 9) input &= ~sda;
            return input;
        }
        return static_cast<std::uint32_t>(regs[address]);
    }
    static void write32(std::uintptr_t address, std::uintptr_t value) {
        regs[address] = value;
        if (address == DMA1_BASE + offsetof(DMA_TypeDef, HIFCR) ||
            address == DMA2_BASE + offsetof(DMA_TypeDef, HIFCR) ||
            address == DMA2_BASE + offsetof(DMA_TypeDef, LIFCR)) {
            regs[address - 8] &= ~value;
        }
        for (const auto port : {Port::a, Port::b, Port::c, Port::d}) {
            const auto base = gpio({port, 0});
            if (address == base + offsetof(GPIO_TypeDef, BSRR)) {
                auto& odr = regs[base + offsetof(GPIO_TypeDef, ODR)];
                const auto previous = odr;
                odr = (odr & ~(value >> 16U)) | (value & 0xFFFFU);
                if (port == Port::b && (odr & scl) != 0) {
                    if ((previous & scl) == 0 && i2c_active) {
                        if (++clocks <= 8) {
                            address_byte = (address_byte << 1U) | ((odr & sda) != 0);
                        }
                    } else if ((previous & scl) != 0 && ((previous ^ odr) & sda) != 0) {
                        i2c_active = (odr & sda) == 0;
                        i2c_stopped = !i2c_active;
                    }
                }
            }
        }
    }
    static void disable_irq(IRQn_Type) {}
    static void enable_irq(IRQn_Type) {}
    static void clear_pending_irq(IRQn_Type) {}
    static void dma_barrier() {}
    static std::uint32_t now_us() { return clock_held ? time++ : time; }
    static void delay_us(std::uint32_t us) { time += us; }
    static void write8(std::uintptr_t address, std::uint8_t value) { write32(address, value); }
};

using Board = pocket::Board<Io>;
using Pins = Board::Hardware;
using Bay = Board::ExternalRFModule;
using Internal = Board::InternalCrsfModule;
using Modules = firmware::ActiveCrsfModules<Board>;
static_assert(std::tuple_size_v<Modules> == 2);
static_assert(crsf_irq_handler<USART1_IRQn, Modules>() == &Internal::usart_interrupt);
static_assert(crsf_irq_handler<DMA2_Stream2_IRQn, Modules>() == &Internal::rx_interrupt);
static_assert(crsf_irq_handler<DMA2_Stream7_IRQn, Modules>() == &Internal::tx_interrupt);
static_assert(crsf_irq_handler<USART2_IRQn, Modules>() == &Bay::usart_interrupt);
static_assert(crsf_irq_handler<USART6_IRQn, Modules>() == nullptr);

constexpr auto dma_cr = offsetof(DMA_Stream_TypeDef, CR);
constexpr auto dma_ndtr = offsetof(DMA_Stream_TypeDef, NDTR);
constexpr auto usart_cr1 = offsetof(USART_TypeDef, CR1);
constexpr auto usart_cr3 = offsetof(USART_TypeDef, CR3);
constexpr auto dma1_status = DMA1_BASE + offsetof(DMA_TypeDef, HISR);
constexpr auto dma2_rx_status = DMA2_BASE + offsetof(DMA_TypeDef, LISR);

bool high(const Pin pin) {
    return (Io::read32(gpio(pin) + offsetof(GPIO_TypeDef, ODR)) & (1U << pin.number)) != 0;
}

void lcd_enables_pocket_backlight_at_startup() {
    Io::regs.clear();
    Io::regs[SPI3_BASE + offsetof(SPI_TypeDef, SR)] = SPI_SR_TXE;
    CHECK(Board::Display::initialize() == firmware::LcdError::none);
    CHECK(high(Pins::backlights.front()));
    Board::Display::power_off();
    CHECK(!high(Pins::backlights.front()));
}

void inject_link_stats(const std::uintptr_t stream, const std::uint8_t quality) {
    std::array<std::uint8_t, 14> reply{crsf::CRSF_ADDRESS_RADIO_TRANSMITTER, 12,
                                      crsf::CRSF_FRAMETYPE_LINK_STATISTICS, 51, 57, quality};
    reply.back() = crsf::crc8(std::span{reply}.subspan(2, reply.size() - 3));
    auto* buffer = reinterpret_cast<std::uint8_t*>(
        Io::regs[stream + offsetof(DMA_Stream_TypeDef, M0AR)]);
    std::ranges::copy(reply, buffer);
    Io::regs[stream + dma_ndtr] -= reply.size();
}

void independent_links() {
    using firmware::CrsfError;
    constexpr auto int_rx = DMA2_Stream2_BASE, int_tx = DMA2_Stream7_BASE;
    constexpr auto ext_rx = DMA1_Stream5_BASE, ext_tx = DMA1_Stream6_BASE;
    Io::regs[gpio(Pins::internal_module_boot) + offsetof(GPIO_TypeDef, ODR)] =
        1U << Pins::internal_module_boot.number;
    Board::power_off();
    CHECK(!high(Pins::module_external_power) && !high(Pins::internal_module_power));
    CHECK(!high(Pins::internal_module_boot));
    Bay::initialize(TimestampUs{0});
    CHECK(high(Pins::module_external_power) && !high(Pins::internal_module_power));
    Internal::initialize(TimestampUs{0});
    CHECK(high(Pins::module_external_power) && high(Pins::internal_module_power));
    CHECK(!high(Pins::internal_module_boot) && !high(Pins::module_direction));
    CHECK((Io::regs[int_rx + dma_cr] & (DMA_SxCR_CHSEL | DMA_SxCR_CIRC | DMA_SxCR_EN)) ==
          (DMA_SxCR_CHSEL_2 | DMA_SxCR_CIRC | DMA_SxCR_EN));
    CHECK((Io::regs[GPIOB_BASE + offsetof(GPIO_TypeDef, AFR)] >> 24) == 0x77);

    const crsf::Channels channels{};
    Io::time = 299'600;
    const TimestampUs configure_at{Io::time};
    CHECK(Bay::set_baud(6, configure_at) && Internal::set_baud(6, configure_at));
    CHECK(Bay::service(configure_at, channels, false, configure_at, nullptr) == CrsfError::none);
    CHECK(Internal::service(configure_at, channels, false, configure_at, nullptr) == CrsfError::none);
    CHECK((Io::regs[USART2_BASE + usart_cr1] & USART_CR1_OVER8) != 0);
    CHECK((Io::regs[USART1_BASE + usart_cr1] & USART_CR1_OVER8) == 0);
    Io::time = 300'000;
    const TimestampUs sent{Io::time};
    CHECK(Bay::service(sent, channels, true, sent, nullptr, false) == CrsfError::none);
    CHECK(Internal::service(sent, channels, true, sent, nullptr, true) == CrsfError::none);
    CHECK((Io::regs[int_tx + dma_cr] & (DMA_SxCR_CHSEL | DMA_SxCR_DIR | DMA_SxCR_EN)) ==
          (DMA_SxCR_CHSEL_2 | DMA_SxCR_DIR_0 | DMA_SxCR_EN));
    for (const auto& [stream, armed] : {std::pair{int_tx, true}, std::pair{ext_tx, false}}) {
        const auto packet = crsf::encode(channels, armed);
        const auto* data = reinterpret_cast<const std::uint8_t*>(
            Io::regs[stream + offsetof(DMA_Stream_TypeDef, M0AR)]);
        CHECK(Io::regs[stream + dma_ndtr] == packet.size);
        CHECK(std::equal(packet.bytes().begin(), packet.bytes().end(), data));
    }
    CHECK((Io::regs[USART1_BASE + usart_cr3] & (USART_CR3_DMAR | USART_CR3_DMAT)) ==
          (USART_CR3_DMAR | USART_CR3_DMAT));
    CHECK((Io::regs[USART1_BASE + usart_cr1] & USART_CR1_RE) != 0);
    CHECK(high(Pins::module_direction));

    inject_link_stats(int_rx, 93);
    Io::time += 100;
    CHECK(Internal::service(TimestampUs{Io::time}, channels, false, sent, nullptr) == CrsfError::none);
    CHECK(Internal::telemetry().link().quality == 93 && Bay::telemetry().link().quality != 93);

    Io::regs[dma1_status] = DMA_HISR_TCIF6;
    Bay::tx_interrupt();
    CHECK(high(Pins::module_direction));
    Io::regs[USART2_BASE + offsetof(USART_TypeDef, SR)] = USART_SR_TC;
    Bay::usart_interrupt();
    CHECK(!high(Pins::module_direction));
    CHECK((Io::regs[USART2_BASE + usart_cr1] & USART_CR1_OVER8) != 0);
    inject_link_stats(ext_rx, 97);
    CHECK(Bay::service(TimestampUs{Io::time}, channels, false, sent, nullptr) == CrsfError::none);
    CHECK(Bay::telemetry().link().quality == 97 && Internal::telemetry().link().quality == 93);

    Io::regs[dma2_rx_status] = DMA_LISR_TEIF2;
    Internal::rx_interrupt();
    CHECK(Internal::service(TimestampUs{Io::time}, channels, false, sent, nullptr) == CrsfError::dma);
    CHECK(!high(Pins::internal_module_power) && high(Pins::module_external_power));
    Board::power_off();
    CHECK(!high(Pins::internal_module_power) && !high(Pins::module_external_power));
}

void internal_setting_round_trips() {
    auto setup = Board::input_defaults();
    CHECK(!setup.crsf2_enabled && !setup.external_module);
    setup.crsf2_enabled = true;
    setup.crsf2_baud = 3;
    namespace store = firmware::input_storage;
    const auto record = store::decode(store::encode(setup, 1));
    CHECK(record.valid() && record.setup == setup);
}

void dedicated_keys_report_page_and_shortcut_events() {
    using Keys = Board::Keys;
    using firmware::Key;
    Io::regs.clear();
    const auto input_reg = [](const Pin pin) {
        return gpio(pin) + (pin.port == Port::b ? offsetof(GPIO_TypeDef, ODR)
                                               : offsetof(GPIO_TypeDef, IDR));
    };
    Keys::initialize();
    for (const auto port : {Port::a, Port::b, Port::c, Port::d, Port::e}) {
        Io::regs[input_reg({port, 0})] = 0xffff;
    }
    constexpr std::array pins{Pin{Port::d, 3}, Pin{Port::d, 7}, Pin{Port::b, 4},
                              Pin{Port::e, 11}, Pin{Port::d, 2}};
    constexpr std::array expected{Key::page_back, Key::page, Key::radio_setup,
                                  Key::model_setup, Key::telemetry};
    std::uint32_t time = 0;
    for (std::size_t i = 0; i < pins.size(); ++i, time += 1'200'000) {
        const auto pin = pins[i];
        auto& input = Io::regs[input_reg(pin)];
        const auto bit = std::uintptr_t{1} << pin.number;
        input &= ~bit;
        CHECK(Keys::service(TimestampUs{time}) == Key::none);
        CHECK(Keys::service(TimestampUs{time + 19'999}) == Key::none);
        CHECK(Keys::service(TimestampUs{time + 20'000}) == expected[i]);
        CHECK(Keys::service(TimestampUs{time + 1'000'000}) ==
              (i < 2 ? expected[i] : Key::none));
        input |= bit;
        CHECK(Keys::service(TimestampUs{time + 1'100'000}) == Key::none);
        CHECK(Keys::service(TimestampUs{time + 1'120'000}) == Key::none);
    }
}

void multiswitch_is_active_without_an_initial_press() {
    using firmware::Key;
    firmware::crsf_ui_detail::MultiSwitchState<2> state{};
    const char* message{};
    CHECK(!state.handle(Key::none, false, message) && !state.selection());
    CHECK(state.handle(Key::none, true, message) && state.selection() == 0 && !state.tapped);
    CHECK(state.handle(Key::down, true, message) && state.selection() == 1 && !state.tapped);
    CHECK(state.handle(Key::ok, true, message) && state.tapped == 1);
}

void telemetry_shortcut_restores_dashboard_page() {
    auto model = firmware::diagnostic_model;
    model.telemetry_dashboard.enabled = false;
    firmware::Diagnostics diagnostics{false, model};
    std::size_t return_page{};
    diagnostics.handle(firmware::Key::down);
    CHECK(diagnostics.on_system_page());
    CHECK(!diagnostics.toggle_telemetry_page(return_page) && diagnostics.on_system_page());
    model.telemetry_dashboard.enabled = true;
    diagnostics.handle(firmware::Key::down);
    CHECK(diagnostics.on_system_page());
    CHECK(diagnostics.toggle_telemetry_page(return_page) && diagnostics.on_telemetry_page());
    CHECK(diagnostics.toggle_telemetry_page(return_page) && diagnostics.on_system_page());
    CHECK(model.telemetry_dashboard.enabled);
}

void startup_eeprom_probe_is_address_only() {
    using firmware::I2cError;
    using firmware::StorageProbeState;
    using Probe = Board::Probe;
    static_assert(std::same_as<Board::Memory, Board::EepromMemory>);
    static_assert(std::same_as<Probe, firmware::FixedEepromProbe<Board::Memory>>);
    for (const bool acknowledge : {true, false}) {
        Io::regs.clear();
        Io::eeprom_ack = acknowledge;
        Io::i2c_active = Io::i2c_stopped = false;
        Io::clocks = Io::address_byte = 0;
        Probe::initialize();
        Probe::service(TimestampUs{});
        CHECK(Io::address_byte == 0xA2 && Io::clocks == 10 && Io::i2c_stopped);
        CHECK(high(Pins::eeprom_wp));
        CHECK(Probe::state() == (acknowledge ? StorageProbeState::found : StorageProbeState::not_found));
        CHECK(Probe::error() == (acknowledge ? I2cError::none : I2cError::nack));
        CHECK(Probe::acknowledged() == (acknowledge ? 2 : 0));
    }
    Io::regs.clear();
    Io::clock_held = true;
    Probe::initialize();
    Probe::service(TimestampUs{});
    CHECK(Probe::state() == StorageProbeState::failed && Probe::error() == I2cError::timeout);
    Io::clock_held = false;
}
void output_names_round_trip() {
    namespace models = firmware::models;
    constexpr auto transmitter = afhds2a::TxId{0x12345678};
    models::Data data{models::empty_model};
    data.radio.transmitter = transmitter;
    models::four_channel_model(data.model);
    models::Record before{}, after{};
    CHECK((models::encode_native<false, false, 20>(data, 0, true, 1, before)));
    data.model.output_names.fill({'S', 'e', 'r', 'v', 'o'});
    data.model.set_output_dashboard_enabled(true);
    data.model.elrs_bind_dashboard = true;
    CHECK(models::encode(data, 0, true, 2, after));
    CHECK(after[4] == models::format_version);
    models::Data read{models::empty_model};
    models::Info info{};
    CHECK(models::decode(after, 0, transmitter, read, info) == 1);
    CHECK(read.model.output_names == data.model.output_names);
    CHECK(read.model.output_dashboard_enabled());
    CHECK(read.model.elrs_bind_dashboard);
    CHECK(models::decode(before, 0, transmitter, read, info) == 3);
    CHECK(models::decode<true>(before, 0, transmitter, read, info) == 1);
    CHECK(!has_output_names(read.model) && !read.model.output_dashboard_enabled() &&
          !read.model.elrs_bind_dashboard);
}
} // namespace

int main() {
    lcd_enables_pocket_backlight_at_startup();
    independent_links();
    internal_setting_round_trips();
    dedicated_keys_report_page_and_shortcut_events();
    multiswitch_is_active_without_an_initial_press();
    telemetry_shortcut_restores_dashboard_page();
    startup_eeprom_probe_is_address_only();
    output_names_round_trip();
}
