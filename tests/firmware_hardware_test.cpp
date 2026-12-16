// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform/stm32f072/board.hpp"
#include "boards/i6s/power.hpp"
#include "platform/stm32f072/bluetooth.hpp"
#include "platform/stack_usage.hpp"
#include "platform/stm32f072/raw_serial.hpp"
#include "static_fixture.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace {

namespace chip = coretx::firmware::stm32f072;

namespace hw = coretx::firmware::i6s;

struct FakeRegisters {
    hw::HardwareError failure{};
    static constexpr std::array addresses{chip::Rcc::apb2enr,
                                          chip::Rcc::cr,
                                          chip::Rcc::cfgr,
                                          chip::Rcc::apb1rstr,
                                          chip::Rcc::ahbenr,
                                          chip::Rcc::apb1enr,
                                          chip::Rcc::cfgr2,
                                          chip::Flash::acr,
                                          chip::Gpio::moder(GPIOB_BASE),
                                          chip::Gpio::otyper(GPIOB_BASE),
                                          chip::Gpio::bsrr(GPIOB_BASE),
                                          chip::TimerRegisters<TIM2_BASE>::cr1,
                                          chip::TimerRegisters<TIM2_BASE>::sr,
                                          chip::TimerRegisters<TIM2_BASE>::egr,
                                          chip::TimerRegisters<TIM2_BASE>::cnt,
                                          chip::TimerRegisters<TIM2_BASE>::psc,
                                          chip::TimerRegisters<TIM2_BASE>::arr,
                                          chip::DbgMcu::apb1fz,
                                          chip::TimerRegisters<TIM2_BASE>::dier,
                                          chip::Systick::ctrl,
                                          chip::Scb::icsr,
                                          chip::Gpio::pupdr(GPIOB_BASE),
                                          chip::Gpio::idr(GPIOB_BASE),
                                          chip::Rcc::csr,
                                          chip::Gpio::bsrr(GPIOD_BASE)};
    std::array<std::uint32_t, addresses.size()> values{};
    std::array<std::pair<std::uintptr_t, std::uint32_t>, 32> writes{};
    std::size_t write_count{};

    constexpr FakeRegisters() {
        cell(chip::Rcc::cr) = RCC_CR_HSION | RCC_CR_HSIRDY | RCC_CR_HSEON | RCC_CR_HSERDY |
                              RCC_CR_PLLON | RCC_CR_PLLRDY;
        cell(chip::Rcc::cfgr) = RCC_CFGR_SW_PLL | RCC_CFGR_SWS_PLL | RCC_CFGR_HPRE | RCC_CFGR_PPRE;
        cell(chip::Gpio::moder(GPIOB_BASE)) = 0x2AAAAAAAU;
        cell(chip::Gpio::otyper(GPIOB_BASE)) = 0xFFFFFFFFU;
        cell(chip::Rcc::ahbenr) = RCC_AHBENR_GPIOAEN;
        cell(chip::Rcc::apb1enr) = RCC_APB1ENR_TIM6EN;
        cell(chip::Rcc::apb2enr) = RCC_APB2ENR_SYSCFGEN;
        cell(chip::Systick::ctrl) = SysTick_CTRL_ENABLE_Msk | SysTick_CTRL_TICKINT_Msk;
        cell(chip::TimerRegisters<TIM2_BASE>::dier) = TIM_DIER_UIE;
    }

    constexpr std::uint32_t& cell(const std::uintptr_t address) {
        for (std::size_t i{0}; i < addresses.size(); ++i) {
            if (addresses[i] == address) {
                return values[i];
            }
        }
        std::abort();
    }

    constexpr std::uint32_t read(const std::uintptr_t address) {
        if ((address == chip::TimerRegisters<TIM2_BASE>::cnt) &&
            ((cell(chip::TimerRegisters<TIM2_BASE>::cr1) & TIM_CR1_CEN) != 0) &&
            (failure != hw::HardwareError::timer_stopped)) {
            ++cell(address);
        }
        return cell(address);
    }

    constexpr void write(const std::uintptr_t address, const std::uint32_t value) {
        if (write_count == writes.size()) {
            std::abort();
        }
        writes[write_count++] = {address, value};
        if ((address == chip::DbgMcu::apb1fz) &&
            ((cell(chip::Rcc::apb2enr) & RCC_APB2ENR_DBGMCUEN) == 0)) {
            return;
        }
        const auto previous = cell(address);
        cell(address) = value;
        if (address == chip::Rcc::cr) {
            constexpr std::uint32_t ready_bits = RCC_CR_HSIRDY | RCC_CR_HSERDY | RCC_CR_PLLRDY;
            auto& cr = cell(address);
            cr &= ~ready_bits;
            if (((value & RCC_CR_HSION) != 0) && (failure != hw::HardwareError::hsi_ready)) {
                cr |= RCC_CR_HSIRDY;
            }
            if (((value & RCC_CR_HSEON) != 0) && (failure != hw::HardwareError::hse_ready)) {
                cr |= RCC_CR_HSERDY;
            }
            if (((value & RCC_CR_PLLON) != 0) && (failure != hw::HardwareError::pll_ready)) {
                cr |= RCC_CR_PLLRDY;
            }
            if (failure == hw::HardwareError::oscillators_off) {
                cr |= RCC_CR_PLLRDY;
            }
        } else if (address == chip::Rcc::cfgr) {
            const auto source = value & std::uint32_t{RCC_CFGR_SW};
            const bool blocked =
                ((source == RCC_CFGR_SW_HSI) && (failure == hw::HardwareError::hsi_switch)) ||
                ((source == RCC_CFGR_SW_PLL) && (failure == hw::HardwareError::pll_switch));
            cell(address) =
                (value & ~std::uint32_t{RCC_CFGR_SWS}) |
                (blocked ? previous & std::uint32_t{RCC_CFGR_SWS} : source << RCC_CFGR_SWS_Pos);
        } else if ((address == chip::Flash::acr) && (failure == hw::HardwareError::flash_latency)) {
            cell(address) &= ~std::uint32_t{FLASH_ACR_LATENCY};
        }
    }
};

struct BoardInitialization {};
struct HardwareFailures {};
struct PowerPreparation {};
struct PowerPins {};
struct FirstTimebase {};
struct SecondTimebase {};
template <typename Scenario> using Fixture = coretx::test::RegisterFixture<Scenario, FakeRegisters>;

bool board_initialization() {
    using Test = Fixture<BoardInitialization>;
    Test::reset_registers();
    auto& io = Test::registers;
    if ((hw::initialize<Test::Io>(4) != hw::HardwareError::none) ||
        (io.cell(chip::Gpio::moder(GPIOB_BASE)) != 0x6AAAAAAAU) ||
        (io.cell(chip::Gpio::otyper(GPIOB_BASE)) != 0xFFFF7FFFU) ||
        (io.cell(chip::Rcc::ahbenr) != (RCC_AHBENR_GPIOAEN | RCC_AHBENR_GPIOBEN)) ||
        (io.cell(chip::Rcc::apb1enr) != (RCC_APB1ENR_TIM6EN | RCC_APB1ENR_TIM2EN)) ||
        ((io.cell(chip::Rcc::cfgr) &
          (RCC_CFGR_PLLSRC | RCC_CFGR_PLLXTPRE | RCC_CFGR_PLLMUL | RCC_CFGR_HPRE | RCC_CFGR_PPRE |
           RCC_CFGR_SW | RCC_CFGR_SWS)) !=
         (RCC_CFGR_PLLSRC_HSE_PREDIV | RCC_CFGR_PLLMUL6 | RCC_CFGR_SW_PLL | RCC_CFGR_SWS_PLL)) ||
        (io.cell(chip::Rcc::cfgr2) != 0) || (io.cell(chip::TimerRegisters<TIM2_BASE>::psc) != 47) ||
        (io.cell(chip::TimerRegisters<TIM2_BASE>::arr) != TIM_ARR_ARR) ||
        (io.cell(chip::TimerRegisters<TIM2_BASE>::cr1) != TIM_CR1_CEN) ||
        (io.cell(chip::TimerRegisters<TIM2_BASE>::dier) != 0) ||
        (io.cell(chip::Systick::ctrl) != 0) ||
        (io.cell(chip::Scb::icsr) != SCB_ICSR_PENDSTCLR_Msk) ||
        (io.cell(chip::Rcc::apb2enr) != (RCC_APB2ENR_SYSCFGEN | RCC_APB2ENR_DBGMCUEN)) ||
        ((io.cell(chip::DbgMcu::apb1fz) & DBGMCU_APB1_FZ_DBG_TIM2_STOP) == 0)) {
        return false;
    }
    std::size_t latch_high = io.write_count;
    std::size_t latch_output = io.write_count;
    std::size_t latency = io.write_count;
    std::size_t pll_switch = io.write_count;
    for (std::size_t i{0}; i < io.write_count; ++i) {
        const auto& [address, value] = io.writes[i];
        if ((address == chip::Gpio::bsrr(GPIOB_BASE)) && (value == GPIO_BSRR_BS_15)) {
            latch_high = i;
        } else if (address == chip::Gpio::moder(GPIOB_BASE)) {
            latch_output = i;
        } else if ((address == chip::Flash::acr) && ((value & FLASH_ACR_LATENCY) != 0)) {
            latency = i;
        } else if ((address == chip::Rcc::cfgr) && ((value & RCC_CFGR_SW) == RCC_CFGR_SW_PLL)) {
            pll_switch = i;
        }
    }
    return (latch_high < latch_output) && (latency < pll_switch);
}

bool hardware_failures() {
    using Test = Fixture<HardwareFailures>;
    using Board = chip::Board<Test::Io>;
    using coretx::firmware::BoardInitResult;
    for (const auto failure : {hw::HardwareError::hsi_ready, hw::HardwareError::hsi_switch,
                               hw::HardwareError::oscillators_off, hw::HardwareError::hse_ready,
                               hw::HardwareError::flash_latency, hw::HardwareError::pll_ready,
                               hw::HardwareError::pll_switch, hw::HardwareError::timer_stopped}) {
        Test::reset_registers();
        auto& io = Test::registers;
        io.failure = failure;
        if (hw::initialize<Test::Io>(4) != failure) {
            return false;
        }
    }
    Test::reset_registers();
    Test::registers.failure = hw::HardwareError::pll_ready;
    if (Board::initialize() != BoardInitResult::failed) {
        return false;
    }
    Test::reset_registers();
    return Board::initialize() == BoardInitResult::ok;
}

bool sender_power_preparation() {
    using Test = Fixture<PowerPreparation>;
    Test::reset_registers();
    auto& io = Test::registers;
    chip::Board<Test::Io>::prepare_power();
    if constexpr (!coretx::firmware::features::i6s) {
        return io.write_count == 0;
    }
    return (io.write_count == 4) && (io.writes[0].first == chip::Rcc::ahbenr) &&
           (io.writes[1] ==
            std::pair{chip::Gpio::bsrr(GPIOB_BASE), std::uint32_t{GPIO_BSRR_BS_15}}) &&
           (io.writes[2].first == chip::Gpio::otyper(GPIOB_BASE)) &&
           (io.writes[3].first == chip::Gpio::moder(GPIOB_BASE)) &&
           (io.cell(chip::Gpio::moder(GPIOB_BASE)) == 0x6AAAAAAAU) &&
           (io.cell(chip::Gpio::otyper(GPIOB_BASE)) == 0xFFFF7FFFU);
}

constexpr bool power_button_sequence() {
    for (const std::uint32_t base : {0U, 0xFFD80000U}) {
        hw::PowerButton button{};
        if (button.update(coretx::TimestampUs{base}, true) ||
            button.update(coretx::TimestampUs{base + 2'000'000U}, true)) {
            return false;
        }
        (void)button.update(coretx::TimestampUs{base + 2'000'001U}, false);
        (void)button.update(coretx::TimestampUs{base + 2'000'002U}, true);
        (void)button.update(coretx::TimestampUs{base + 2'000'003U}, false);
        (void)button.update(coretx::TimestampUs{base + 2'030'003U}, false);
        auto pressed_at = coretx::TimestampUs{base + 2'030'004U};
        if (button.update(pressed_at, true) ||
            button.update(pressed_at + coretx::DurationUs{1'499'999}, true)) {
            return false;
        }
        if (button.update(pressed_at + coretx::DurationUs{1'500'000}, false)) {
            return false;
        }
        pressed_at = pressed_at + coretx::DurationUs{1'500'001};
        if (button.update(pressed_at, true) ||
            !button.update(pressed_at + hw::PowerButton::hold_duration, true) ||
            !button.requested() ||
            button.update(pressed_at + hw::PowerButton::hold_duration, true) ||
            button.update(pressed_at + hw::PowerButton::hold_duration, false) ||
            !button.requested()) {
            return false;
        }
    }
    return true;
}

bool power_pins() {
    using Test = Fixture<PowerPins>;
    Test::reset_registers();
    auto& io = Test::registers;
    hw::hold_power<Test::Io>();
    hw::initialize_power_button<Test::Io>();
    const auto mode = io.cell(chip::Gpio::moder(GPIOB_BASE));
    if (((mode >> 28) & 15U) != 4U) {
        return false;
    }
    if (((io.cell(chip::Gpio::pupdr(GPIOB_BASE)) >> 28) & 3U) != 1U) {
        return false;
    }
    io.cell(chip::Gpio::idr(GPIOB_BASE)) = 1U << 14;
    if (hw::power_button_pressed<Test::Io>()) {
        return false;
    }
    io.cell(chip::Gpio::idr(GPIOB_BASE)) = 0;
    if (!hw::power_button_pressed<Test::Io>()) {
        return false;
    }
    hw::release_power<Test::Io>();
    return io.writes[1] ==
               std::pair{chip::Gpio::bsrr(GPIOB_BASE), std::uint32_t{GPIO_BSRR_BS_15}} &&
           io.writes[io.write_count - 1] ==
               std::pair{chip::Gpio::bsrr(GPIOB_BASE), std::uint32_t{GPIO_BSRR_BR_15}};
}

bool shared_timebase() {
    using First = Fixture<FirstTimebase>;
    using Second = Fixture<SecondTimebase>;
    using Clock = coretx::firmware::Clock<First::Io>;
    First::reset_registers();
    Second::reset_registers();
    auto& io = First::registers;
    if (Clock::initialize(4) != hw::HardwareError::none) {
        return false;
    }
    const auto writes = io.write_count;
    io.cell(chip::TimerRegisters<TIM2_BASE>::cnt) = 0xFFFF'FFFEU;
    const auto before_wrap = Clock::sample();
    const auto after_wrap = Clock::sample();
    auto& other = Second::registers;
    other.cell(chip::TimerRegisters<TIM2_BASE>::cnt) = 123U;
    return (before_wrap == coretx::TimestampUs{0xFFFF'FFFFU}) &&
           (after_wrap == coretx::TimestampUs{}) &&
           ((after_wrap - before_wrap) == coretx::DurationUs{1U}) &&
           (coretx::firmware::Clock<Second::Io>::sample() == coretx::TimestampUs{123U}) &&
           (Clock::sample() == coretx::TimestampUs{1U}) && (io.write_count == writes) &&
           (other.write_count == 0);
}

struct BootRegisters {
    static constexpr std::array addresses{chip::Rcc::cr,
                                          chip::Rcc::cfgr,
                                          chip::Rcc::cfgr2,
                                          chip::Rcc::ahbenr,
                                          chip::Rcc::apb1enr,
                                          chip::Rcc::apb1rstr,
                                          chip::Rcc::apb2enr,
                                          chip::Flash::acr,
                                          chip::Flash::obr,
                                          chip::Pwr::cr,
                                          chip::Rtc::bkp4r,
                                          chip::Systick::ctrl,
                                          chip::Scb::icsr,
                                          chip::TimerRegisters<TIM2_BASE>::cr1,
                                          chip::TimerRegisters<TIM2_BASE>::sr,
                                          chip::TimerRegisters<TIM2_BASE>::egr,
                                          chip::TimerRegisters<TIM2_BASE>::cnt,
                                          chip::TimerRegisters<TIM2_BASE>::psc,
                                          chip::TimerRegisters<TIM2_BASE>::arr,
                                          chip::TimerRegisters<TIM2_BASE>::dier,
                                          chip::DbgMcu::apb1fz,
                                          chip::Rcc::csr,
                                          chip::Rcc::cir,
                                          chip::Rcc::ahbrstr,
                                          chip::Systick::load,
                                          chip::Systick::val,
                                          chip::Gpio::moder(GPIOA_BASE),
                                          chip::Gpio::pupdr(GPIOA_BASE),
                                          chip::Gpio::moder(GPIOB_BASE),
                                          chip::Gpio::otyper(GPIOB_BASE),
                                          chip::Gpio::ospeedr(GPIOB_BASE),
                                          chip::Gpio::odr(GPIOB_BASE),
                                          chip::Gpio::pupdr(GPIOB_BASE),
                                          chip::Gpio::moder(GPIOC_BASE),
                                          chip::Gpio::otyper(GPIOC_BASE),
                                          chip::Gpio::ospeedr(GPIOC_BASE),
                                          chip::Gpio::pupdr(GPIOC_BASE),
                                          chip::Gpio::odr(GPIOC_BASE),
                                          chip::Gpio::moder(GPIOD_BASE),
                                          chip::Gpio::otyper(GPIOD_BASE),
                                          chip::Gpio::ospeedr(GPIOD_BASE),
                                          chip::Gpio::pupdr(GPIOD_BASE),
                                          chip::Gpio::odr(GPIOD_BASE),
                                          chip::Gpio::moder(GPIOE_BASE),
                                          chip::Gpio::otyper(GPIOE_BASE),
                                          chip::Gpio::ospeedr(GPIOE_BASE),
                                          chip::Gpio::pupdr(GPIOE_BASE),
                                          chip::Gpio::odr(GPIOE_BASE),
                                          chip::Gpio::moder(GPIOF_BASE),
                                          chip::Gpio::otyper(GPIOF_BASE),
                                          chip::Gpio::ospeedr(GPIOF_BASE),
                                          chip::Gpio::pupdr(GPIOF_BASE),
                                          chip::Gpio::odr(GPIOF_BASE),
                                          chip::Nvic::icer,
                                          chip::Gpio::otyper(GPIOA_BASE),
                                          chip::Gpio::ospeedr(GPIOA_BASE),
                                          chip::Gpio::afr(GPIOA_BASE),
                                          chip::Gpio::afr(GPIOA_BASE, 1),
                                          chip::TimerRegisters<TIM1_BASE>::cr1,
                                          chip::TimerRegisters<TIM1_BASE>::dier,
                                          chip::TimerRegisters<TIM1_BASE>::psc,
                                          chip::TimerRegisters<TIM1_BASE>::arr,
                                          chip::TimerRegisters<TIM1_BASE>::ccmr1,
                                          chip::TimerRegisters<TIM1_BASE>::ccer,
                                          chip::TimerRegisters<TIM1_BASE>::ccr1,
                                          chip::TimerRegisters<TIM1_BASE>::cnt,
                                          chip::TimerRegisters<TIM1_BASE>::egr,
                                          chip::TimerRegisters<TIM1_BASE>::bdtr,
                                          chip::Nvic::icpr,
                                          chip::Syscfg::cfgr1,
                                          std::uintptr_t{0x1FFFC800},
                                          std::uintptr_t{0x1FFFC804}};
    std::array<std::uint32_t, addresses.size()> values{};
    std::array<std::pair<std::uintptr_t, std::uint32_t>, 256> writes{};
    std::size_t write_count{};
    std::uint16_t keys{};
    std::uint32_t milliseconds{}, press_from{}, release_at{100};
    std::uint32_t power_press_from{}, power_release_at{UINT32_MAX}, power_repress_at{UINT32_MAX},
        power_latched_at{UINT32_MAX}, tick_stop_at{UINT32_MAX};
    hw::HardwareError failure{};
    bool tick_stopped{}, barrier_called{};
    struct Frame {
        std::array<std::uint8_t, 1024> bytes{};
        std::uint32_t at{};
    };
    std::array<Frame, 128> frames{};
    std::size_t frame_count{}, frame_byte{};

    constexpr BootRegisters() {
        cell(chip::Rcc::cr) = RCC_CR_HSION | RCC_CR_HSIRDY;
        cell(chip::Rcc::csr) = RCC_CSR_PORRSTF;
        cell(0x1FFFC800) = 0x20004000;
        cell(0x1FFFC804) = 0x1FFFC901;
    }
    constexpr std::uint32_t& cell(const std::uintptr_t address) {
        for (std::size_t i{0}; i < addresses.size(); ++i) {
            if (addresses[i] == address) {
                return values[i];
            }
        }
        std::abort();
    }
    std::uint32_t read(const std::uintptr_t address) {
        if ((address == chip::TimerRegisters<TIM2_BASE>::cnt) &&
            ((cell(chip::TimerRegisters<TIM2_BASE>::cr1) & TIM_CR1_CEN) != 0) &&
            (failure != hw::HardwareError::timer_stopped)) {
            ++cell(address);
        }
        const auto pressed =
            (milliseconds >= press_from) && (milliseconds < release_at) ? keys : 0U;
        if (address == chip::Gpio::idr(GPIOA_BASE)) {
            return 0xFFFFU & ~(pressed << 9);
        }
        if (address == chip::Gpio::idr(GPIOB_BASE)) {
            return (milliseconds >= power_press_from) &&
                           ((milliseconds < power_release_at) || (milliseconds >= power_repress_at))
                       ? 0xFFFFU & ~std::uint32_t{GPIO_IDR_14}
                       : 0xFFFFU;
        }
        if (address == chip::Gpio::idr(GPIOD_BASE)) {
            std::uint32_t rows{};
            for (unsigned column{0}; column < 3; ++column) {
                if ((cell(chip::Gpio::odr(GPIOC_BASE)) & (1U << (6U + column))) == 0) {
                    rows |= (pressed >> (column * 4U)) & 0xFU;
                }
            }
            return 0xFFFFU & ~(rows << 12);
        }
        if ((address == chip::Systick::ctrl) && ((cell(address) & SysTick_CTRL_ENABLE_Msk) != 0) &&
            !tick_stopped && (milliseconds < tick_stop_at)) {
            ++milliseconds;
            cell(chip::TimerRegisters<TIM2_BASE>::cnt) = milliseconds * 1'000U;
            return cell(address) | SysTick_CTRL_COUNTFLAG_Msk;
        }
        return cell(address);
    }
    std::uint32_t now_us() { return read(chip::TimerRegisters<TIM2_BASE>::cnt); }
    void write(const std::uintptr_t address, const std::uint32_t value) {
        const auto& lcd = coretx::firmware::i6s::Hardware::lcd;
        const bool lcd_write =
            (address == chip::Gpio::bsrr(lcd.data_port)) ||
            ((address == chip::Gpio::bsrr(GPIOB_BASE)) &&
             (((value & 0xFFFFU) | (value >> 16)) &
              ~(GPIO_BSRR_BS_3 | GPIO_BSRR_BS_4 | GPIO_BSRR_BS_5)) == 0) ||
            ((address == chip::Gpio::bsrr(GPIOD_BASE)) &&
             (((value & 0xFFFFU) | (value >> 16)) & ~(GPIO_BSRR_BS_2 | GPIO_BSRR_BS_7)) == 0) ||
            (address == chip::Gpio::bsrr(GPIOF_BASE)) ||
            ((address == chip::Gpio::bsrr(GPIOC_BASE)) &&
             (((value & 0xFFFFU) | (value >> 16)) & ~GPIO_BSRR_BS_9) == 0);
        if (!lcd_write) {
            if (write_count == writes.size()) {
                std::abort();
            }
            writes[write_count++] = {address, value};
        }
        for (const auto port : {GPIOB_BASE, GPIOC_BASE, GPIOD_BASE, GPIOE_BASE, GPIOF_BASE}) {
            if (address == chip::Gpio::bsrr(port)) {
                if ((port == GPIOD_BASE) && ((value & GPIO_BSRR_BS_7) != 0) &&
                    ((cell(chip::Gpio::odr(GPIOB_BASE)) & GPIO_ODR_3) != 0)) {
                    if (frame_count == frames.size()) {
                        std::abort();
                    }
                    auto& frame = frames[frame_count];
                    frame.bytes[frame_byte++] =
                        static_cast<std::uint8_t>(cell(chip::Gpio::odr(GPIOE_BASE)));
                    if (frame_byte == frame.bytes.size()) {
                        frame.at = milliseconds;
                        ++frame_count;
                        frame_byte = 0;
                    }
                }
                if ((port == GPIOB_BASE) && ((value & GPIO_BSRR_BS_15) != 0)) {
                    power_latched_at = milliseconds;
                }
                auto& output = cell(chip::Gpio::odr(port));
                output = (output | (value & 0xFFFFU)) & ~(value >> 16);
                return;
            }
        }
        cell(address) = value;
        if (address == chip::Rcc::cr) {
            auto& cr = cell(address);
            cr &= ~std::uint32_t{RCC_CR_HSIRDY | RCC_CR_HSERDY | RCC_CR_PLLRDY};
            if (((value & RCC_CR_HSION) != 0) && (failure != hw::HardwareError::hsi_ready)) {
                cr |= RCC_CR_HSIRDY;
            }
            if (failure == hw::HardwareError::oscillators_off) {
                cr |= RCC_CR_PLLRDY;
            }
        } else if (address == chip::Rcc::cfgr) {
            cell(address) &= ~std::uint32_t{RCC_CFGR_SWS};
            if (failure == hw::HardwareError::hsi_switch) {
                cell(address) |= RCC_CFGR_SWS_PLL;
            }
        } else if ((address == chip::Rcc::ahbrstr) && ((value & RCC_AHBRSTR_GPIOARST) != 0)) {
            cell(chip::Gpio::moder(GPIOA_BASE)) = 0x28000000U;
            cell(chip::Gpio::pupdr(GPIOA_BASE)) = 0x24000000U;
        }
    }
    void barrier() { barrier_called = true; }
};

struct BootKeys {};
struct BootPreparation {};
struct PowerStartup {};

bool power_on_startup() {
    using Test = coretx::test::RegisterFixture<PowerStartup, BootRegisters>;
    using I6S = chip::Board<Test::Io, coretx::firmware::i6s::Hardware>;
    using I6X = chip::Board<Test::Io, coretx::firmware::i6x::Hardware>;
    struct Timing {
        std::uint32_t press, release, repress, ready;
    };
    for (const auto timing :
         {Timing{0, UINT32_MAX, UINT32_MAX, 3'000}, Timing{100, UINT32_MAX, UINT32_MAX, 3'100},
          Timing{0, 2'999, 3'010, 6'010}, Timing{0, 3'000, 3'010, 6'010}}) {
        Test::reset_registers();
        auto& io = Test::registers;
        io.power_press_from = timing.press;
        io.power_release_at = timing.release;
        io.power_repress_at = timing.repress;
        auto& shared = I6S::Display::framebuffer();
        shared.reset_clip();
        shared.rectangle(0, 0, 128, 64);
        shared.compact();
        shared.clip_page(3);
        I6S::prepare_power();
        if ((io.cell(chip::Gpio::odr(GPIOB_BASE)) & GPIO_ODR_15) != 0) {
            return false;
        }
        const bool started = I6S::power_on_startup();
        if (!started || (io.milliseconds != timing.ready) ||
            (io.power_latched_at != timing.ready) || (io.cell(chip::Systick::ctrl) != 0) ||
            (io.frame_count < 3) || (io.frames[0].at >= 200) || I6S::Display::busy() ||
            (io.cell(chip::TimerRegisters<TIM2_BASE>::psc) != 7) ||
            ((io.cell(chip::Rcc::cr) & (RCC_CR_HSEON | RCC_CR_PLLON)) != 0) ||
            (io.cell(chip::TimerRegisters<TIM1_BASE>::psc) != 7) ||
            ((io.cell(chip::TimerRegisters<TIM1_BASE>::cr1) & TIM_CR1_CEN) != 0)) {
            return false;
        }
        bool beeped{};
        for (std::size_t i{0}; i < io.write_count; ++i) {
            beeped |= (io.writes[i].first == chip::TimerRegisters<TIM1_BASE>::cr1) &&
                      ((io.writes[i].second & TIM_CR1_CEN) != 0);
        }
        if (!beeped) {
            return false;
        }
        coretx::ui::Framebuffer expected{};
        expected.text(46, 8, "CoreTX");
        const std::string_view action{coretx::ui::tr::power_on_action};
        const std::string_view hold{coretx::ui::tr::power_on_hold};
        expected.text((128 - static_cast<int>(action.size()) * 6) / 2, 26, action);
        expected.text((128 - static_cast<int>(hold.size()) * 6) / 2, 36, hold);
        expected.rectangle(12, 52, 104, 8);
        expected.rectangle(13, 53, 102, 6, false);
        if (io.frames[0].bytes != expected.bytes()) {
            return false;
        }
        const auto bar_width = [](const BootRegisters::Frame& frame) {
            unsigned width{};
            for (std::size_t x{14}; x < 114; ++x) {
                if ((frame.bytes[6 * 128 + x] & (1U << 6)) != 0) {
                    ++width;
                }
            }
            return width;
        };
        if ((bar_width(io.frames[0]) != 0) || (bar_width(io.frames[io.frame_count - 1]) != 100)) {
            return false;
        }
        bool progressing{}, reset{};
        unsigned previous{};
        for (std::size_t i{0}; i < io.frame_count; ++i) {
            const auto width = bar_width(io.frames[i]);
            progressing |=
                (width >= 30) && (width <= 70) && (io.frames[i].at < io.power_latched_at);
            reset |= (width < previous);
            previous = width;
            for (std::size_t byte{0}; byte < 6 * 128; ++byte) {
                if (io.frames[i].bytes[byte] != io.frames[0].bytes[byte]) {
                    return false;
                }
            }
        }
        if (!progressing || (reset != (timing.release != UINT32_MAX))) {
            return false;
        }
    }
    for (const auto flags :
         {std::uint32_t{RCC_CSR_PINRSTF}, std::uint32_t{RCC_CSR_PORRSTF | RCC_CSR_IWDGRSTF},
          std::uint32_t{RCC_CSR_PORRSTF | RCC_CSR_WWDGRSTF},
          std::uint32_t{RCC_CSR_PORRSTF | RCC_CSR_SFTRSTF}}) {
        Test::reset_registers();
        auto& io = Test::registers;
        io.cell(chip::Rcc::csr) = flags;
        I6S::prepare_power();
        if (!I6S::power_on_startup() || (io.milliseconds != 0) || (io.power_latched_at != 0) ||
            (io.frame_count != 0) || ((io.cell(chip::Rcc::apb1enr) & RCC_APB1ENR_TIM2EN) != 0)) {
            return false;
        }
    }
    Test::reset_registers();
    I6X::prepare_power();
    if (!I6X::power_on_startup() || (Test::registers.write_count != 0)) {
        return false;
    }
    for (const auto press_from : {0U, 4'000U}) {
        Test::reset_registers();
        auto& io = Test::registers;
        io.power_press_from = press_from;
        io.tick_stop_at = press_from == 0 ? 2'999U : 3'500U;
        I6S::prepare_power();
        if (I6S::power_on_startup() || (io.power_latched_at != UINT32_MAX) ||
            (io.cell(chip::Systick::ctrl) != 0)) {
            return false;
        }
    }
    Test::reset_registers();
    auto& io = Test::registers;
    io.failure = hw::HardwareError::timer_stopped;
    I6S::prepare_power();
    if (I6S::power_on_startup() || (io.power_latched_at != UINT32_MAX) || (io.frame_count != 0) ||
        (io.cell(chip::Systick::ctrl) != 0)) {
        return false;
    }
    return true;
}

bool bootloader_keys() {
    using Test = coretx::test::RegisterFixture<BootKeys, BootRegisters>;
    using I6X = chip::Board<Test::Io, coretx::firmware::i6x::Hardware>;
    using I6S = chip::Board<Test::Io, coretx::firmware::i6s::Hardware>;
    using Request = coretx::firmware::stm32f072::BootloaderRequest;
    for (const auto keys : std::array<std::uint16_t, 7>{0, 0x2, 0x40, 0x81, 0x24, 0x66, 0x42}) {
        Test::reset_registers();
        auto& io = Test::registers;
        io.keys = keys;
        if (I6X::bootloader_request() != (keys == 0x42 ? Request::requested : Request::none)) {
            return false;
        }
        if ((io.milliseconds != 30) || (io.cell(chip::Systick::ctrl) != 0) ||
            ((io.cell(chip::Gpio::odr(GPIOC_BASE)) & 0x1C0U) != 0x1C0U)) {
            return false;
        }
    }
    for (const auto keys : std::array<std::uint16_t, 4>{0, 1, 2, 3}) {
        Test::reset_registers();
        Test::registers.keys = keys;
        if (I6S::bootloader_request() != (keys == 3 ? Request::requested : Request::none)) {
            return false;
        }
    }
    for (const bool touch : {false, true}) {
        const auto request = [touch] {
            return touch ? I6S::bootloader_request() : I6X::bootloader_request();
        };
        for (const bool late_press : {false, true}) {
            Test::reset_registers();
            auto& io = Test::registers;
            io.keys = touch ? 3 : 0x42;
            io.press_from = late_press ? 15 : 0;
            io.release_at = late_press ? 100 : 27;
            if (request() != Request::none) {
                return false;
            }
        }
        Test::reset_registers();
        Test::registers.tick_stopped = true;
        if ((request() != Request::error) || (Test::registers.cell(chip::Systick::ctrl) != 0)) {
            return false;
        }
        for (const auto flags :
             {std::uint32_t{RCC_CSR_PINRSTF}, std::uint32_t{RCC_CSR_PORRSTF | RCC_CSR_IWDGRSTF},
              std::uint32_t{RCC_CSR_PORRSTF | RCC_CSR_WWDGRSTF},
              std::uint32_t{RCC_CSR_PORRSTF | RCC_CSR_SFTRSTF}}) {
            Test::reset_registers();
            auto& io = Test::registers;
            io.keys = touch ? 3 : 0x42;
            io.cell(chip::Rcc::csr) = flags;
            if ((request() != Request::none) || (io.write_count != 0)) {
                return false;
            }
        }
    }
    return true;
}

bool bootloader_software_request() {
    using Test = coretx::test::RegisterFixture<BootPreparation, BootRegisters>;
    using Bootloader = chip::Bootloader<Test::Io>;
    using Request = chip::BootloaderRequest;
    Test::reset_registers();
    auto& io = Test::registers;
    if (Bootloader::request_software_dfu() || (Bootloader::take_software_dfu() != Request::none)) {
        return false;
    }
    io.cell(chip::Flash::obr) = FLASH_OBR_IWDG_SW;
    for (const auto flags : {std::uint32_t{RCC_CSR_SFTRSTF}, std::uint32_t{RCC_CSR_PORRSTF},
                             std::uint32_t{RCC_CSR_IWDGRSTF | RCC_CSR_SFTRSTF}}) {
        io.cell(chip::Rcc::csr) = flags;
        if (!Bootloader::request_software_dfu() ||
            (Bootloader::take_software_dfu() !=
             (flags == RCC_CSR_SFTRSTF ? Request::requested : Request::none)) ||
            (Bootloader::take_software_dfu() != Request::none) ||
            ((io.cell(chip::Pwr::cr) & PWR_CR_DBP) != 0)) {
            return false;
        }
    }
    return true;
}

bool bootloader_preparation() {
    using Test = coretx::test::RegisterFixture<BootPreparation, BootRegisters>;
    using Board = chip::Board<Test::Io, coretx::firmware::i6s::Hardware>;
    Test::reset_registers();
    auto& io = Test::registers;
    hw::hold_power<Test::Io>();
    io.cell(chip::Rcc::cr) |= RCC_CR_HSEON | RCC_CR_PLLON | RCC_CR_CSSON | RCC_CR_HSEBYP;
    io.cell(chip::Rcc::cfgr) = RCC_CFGR_SW_PLL | RCC_CFGR_SWS_PLL;
    io.cell(chip::Rcc::apb1enr) = RCC_APB1ENR_TIM2EN;
    io.cell(chip::Flash::acr) = FLASH_ACR_LATENCY | FLASH_ACR_PRFTBE;
    if (!Board::Bootloader::prepare() || !io.barrier_called ||
        (io.cell(chip::Systick::ctrl) != 0) || (io.cell(chip::Rcc::cfgr) != 0) ||
        (io.cell(chip::Rcc::apb1enr) != 0) ||
        (io.cell(chip::Rcc::apb2enr) != RCC_APB2ENR_SYSCFGEN) ||
        ((io.cell(chip::Syscfg::cfgr1) & SYSCFG_CFGR1_MEM_MODE) != 1) ||
        (io.cell(chip::Nvic::icer) != 0xFFFFFFFFU) || (io.cell(chip::Nvic::icpr) != 0xFFFFFFFFU) ||
        ((io.cell(chip::Gpio::odr(GPIOB_BASE)) & GPIO_ODR_15) == 0) ||
        ((io.cell(chip::Gpio::moder(GPIOB_BASE)) & GPIO_MODER_MODER15) != GPIO_MODER_MODER15_0) ||
        ((io.cell(chip::Rcc::ahbenr) & RCC_AHBENR_GPIOBEN) == 0)) {
        return false;
    }
    for (const auto& [address, value] : io.writes) {
        if ((address == chip::Rcc::ahbrstr) && ((value & RCC_AHBRSTR_GPIOBRST) != 0)) {
            return false;
        }
    }
    for (const auto failure : {hw::HardwareError::hsi_ready, hw::HardwareError::hsi_switch,
                               hw::HardwareError::oscillators_off}) {
        Test::reset_registers();
        io.failure = failure;
        if (Board::Bootloader::prepare() || io.barrier_called) {
            return false;
        }
    }
    for (const auto& [address, value] :
         {std::pair{0x1FFFC800U, 0x20004008U}, std::pair{0x1FFFC800U, 0x20000000U},
          std::pair{0x1FFFC800U, 0x20003FFCU}, std::pair{0x1FFFC804U, 0x1FFFC900U},
          std::pair{0x1FFFC804U, 0x08000101U}}) {
        Test::reset_registers();
        io.cell(address) = value;
        if (Board::Bootloader::prepare() || (io.write_count != 0)) {
            return false;
        }
    }
    return true;
}

constexpr bool stack_watermark() {
    std::array<std::uint32_t, 8> stack{};
    stack.fill(RC_STACK_PATTERN);
    auto usage = coretx::firmware::inspect_stack(stack.data(), 8);
    if ((usage.used_bytes != 0) || !usage.guard_intact) {
        return false;
    }
    stack[6] = 0;
    usage = coretx::firmware::inspect_stack(stack.data(), 8);
    if ((usage.used_bytes != 8) || !usage.guard_intact) {
        return false;
    }
    stack[3] = 0;
    usage = coretx::firmware::inspect_stack(stack.data(), 8);
    if ((usage.used_bytes != 20) || usage.guard_intact) {
        return false;
    }
    stack[0] = 0;
    usage = coretx::firmware::inspect_stack(stack.data(), 8);
    return (usage.used_bytes == 32) && !usage.guard_intact &&
           !coretx::firmware::inspect_stack(stack.data(), 0).guard_intact;
}

static_assert(stack_watermark());

template <typename Assignment> struct BluetoothRegisters {
    using Uart = coretx::firmware::stm32f072::UartTraits<Assignment::bluetooth.peripheral>;
    using Rx = coretx::firmware::stm32f072::DmaTraits<Assignment::bluetooth_rx_dma>;
    using Tx = coretx::firmware::stm32f072::DmaTraits<Assignment::bluetooth_tx_dma>;
    static constexpr auto status = Uart::isr;
    std::array<std::pair<std::uintptr_t, std::uint32_t>, 96> cells{};
    std::size_t cells_size{};
    std::uint8_t* receive{};
    std::uint8_t* transmit{};
    std::uint32_t time{};
    bool receive_during_sample{};

    constexpr std::uint32_t& cell(const std::uintptr_t address) {
        for (std::size_t i{0}; i < cells_size; ++i) {
            if (cells[i].first == address) {
                return cells[i].second;
            }
        }
        if (cells_size == cells.size()) {
            std::abort();
        }
        cells[cells_size].first = address;
        return cells[cells_size++].second;
    }
    std::uint32_t read(const std::uintptr_t address) {
        if (address == Rx::cndtr && receive_during_sample) {
            receive_during_sample = false;
            push(42);
        }
        return cell(address);
    }
    void write(const std::uintptr_t address, const std::uint32_t value) {
        cell(address) = value;
        if (address == Rx::ifcr) {
            for (unsigned channel{0}; channel < 7; ++channel) {
                const auto shift = channel * 4U;
                const auto mask =
                    (value & (1U << shift)) != 0 ? 15U << shift : value & (14U << shift);
                cell(Rx::isr) &= ~mask;
            }
        } else if (address == Uart::icr) {
            cell(status) &= ~value;
        }
    }
    void write_address(const std::uintptr_t address, std::uint8_t* const pointer) {
        if (address == Rx::cmar) {
            receive = pointer;
        } else if (address == Tx::cmar) {
            transmit = pointer;
        } else {
            std::abort();
        }
    }
    std::uint8_t read8(const std::uint8_t* const pointer) { return *pointer; }
    void barrier() {}
    std::uint32_t now_us() const { return time; }
    void acknowledge() { cell(status) = USART_ISR_TEACK | USART_ISR_REACK; }
    void push(const std::uint8_t byte) {
        if ((cell(Rx::ccr) & DMA_CCR_EN) == 0) {
            std::abort();
        }
        const auto position = 128U - cell(Rx::cndtr);
        receive[position] = byte;
        auto& remaining = cell(Rx::cndtr);
        --remaining;
        if (remaining == 64U) {
            cell(Rx::isr) |= Rx::half;
        }
        if (remaining == 0U) {
            cell(Rx::isr) |= Rx::complete;
            remaining = 128U;
        }
        time += 87U;
    }
    void complete() {
        cell(Tx::isr) |= Tx::complete;
        cell(Tx::cndtr) = 0;
        cell(status) |= USART_ISR_TC;
        time += 1'000U;
    }
};

struct BluetoothTransport {};
template <typename Assignment> bool bluetooth_transport() {
    using Test = coretx::test::RegisterFixture<BluetoothTransport, BluetoothRegisters<Assignment>>;
    using Registers = BluetoothRegisters<Assignment>;
    using Uart = typename Registers::Uart;
    using Rx = typename Registers::Rx;
    using Tx = typename Registers::Tx;
    using Error = coretx::firmware::BluetoothError;
    using Driver = coretx::firmware::BluetoothUart<typename Test::Io, Assignment>;
    Test::reset_registers();
    auto& io = Test::registers;
    Driver driver{};
    const auto now = [&] { return coretx::TimestampUs{io.time}; };
    const auto service = [&] { return driver.service(now()); };
    constexpr auto mapping = chip::Syscfg::cfgr1;
    constexpr auto clock = chip::Rcc::cfgr3;
    constexpr auto port = Assignment::bluetooth.tx.port;
    constexpr auto moder = chip::Gpio::moder(port);
    constexpr auto afr = chip::Gpio::afr(port);
    constexpr auto pin_mask = (3U << (2U * Assignment::bluetooth.tx.index)) |
                              (3U << (2U * Assignment::bluetooth.rx.index));
    constexpr auto alternate_mode = (2U << (2U * Assignment::bluetooth.tx.index)) |
                                    (2U << (2U * Assignment::bluetooth.rx.index));
    constexpr auto af_mask = (15U << (4U * Assignment::bluetooth.tx.index)) |
                             (15U << (4U * Assignment::bluetooth.rx.index));
    const auto other_uart = Assignment::bluetooth.peripheral == 1 ? USART2_BASE : USART1_BASE;
    const auto other_cr1 = chip::UartRegisters<other_uart>::cr1;
    const auto other_ccr = coretx::firmware::stm32f072::DmaTraits<Assignment::crsf_rx_dma>::ccr;
    const auto other_error = coretx::firmware::stm32f072::DmaTraits<Assignment::crsf_rx_dma>::error;
    io.cell(mapping) = 0xFFFFFFFFU;
    io.cell(clock) = 0xFFFFFFFFU;
    io.cell(moder) = 0x55555555U;
    io.cell(afr) = 0xFFFFFFFFU;
    io.cell(other_cr1) = 0x1234U;
    io.cell(other_ccr) = 0x4321U;
    io.cell(Rx::isr) = other_error;
    if (driver.write({}) || driver.service(now()) || driver.initialize(0, now()) ||
        driver.error() != Error::invalid_baud || !driver.initialize(115'200, now()) ||
        driver.error() != Error::none ||
        io.cell(mapping) != ((0xFFFFFFFFU & ~Uart::dma_clear) | Uart::dma_set) ||
        io.cell(clock) != (0xFFFFFFFFU & ~Uart::clock_mask) ||
        io.cell(moder) != ((0x55555555U & ~pin_mask) | alternate_mode) ||
        io.cell(afr) != (0xFFFFFFFFU & ~af_mask) || io.cell(Uart::brr) != 417U ||
        io.cell(other_cr1) != 0x1234U || io.cell(other_ccr) != 0x4321U ||
        (io.cell(Rx::isr) & other_error) == 0) {
        return false;
    }
    io.acknowledge();
    if (!service()) {
        return false;
    }
    for (unsigned i{0}; i < 100; ++i) {
        io.push(static_cast<std::uint8_t>(i));
    }
    if (!service()) {
        return false;
    }
    std::uint8_t byte{255};
    for (unsigned i{0}; i < 80; ++i) {
        if (!driver.read(byte) || byte != i) {
            return false;
        }
    }
    for (unsigned i{100}; i < 160; ++i) {
        io.push(static_cast<std::uint8_t>(i));
    }
    for (unsigned i{80}; i < 160; ++i) {
        if (!driver.read(byte) || byte != i) {
            return false;
        }
    }
    if (driver.read(byte)) {
        return false;
    }
    // Both DMA boundary flags can be legitimate without a full lap.
    for (unsigned i{0}; i < 80; ++i) {
        io.push(static_cast<std::uint8_t>(i));
    }
    if (!service()) {
        return false;
    }
    for (unsigned i{0}; i < 80; ++i) {
        if (!driver.read(byte) || byte != i) {
            return false;
        }
    }
    for (unsigned i{0}; i < 118; ++i) {
        io.push(static_cast<std::uint8_t>(i));
    }
    if (!service()) {
        return false;
    }
    for (unsigned i{0}; i < 118; ++i) {
        if (!driver.read(byte) || byte != i) {
            return false;
        }
    }

    std::array<std::uint8_t, 256> response{};
    for (std::size_t i{0}; i < response.size(); ++i) {
        response[i] = static_cast<std::uint8_t>(i);
    }
    const std::array<std::uint8_t, 1> extra{42};
    if (!driver.write(response) || driver.write(extra) || driver.error() != Error::none) {
        return false;
    }
    response.fill(0);
    if (!service() || io.cell(Tx::cndtr) != 256U || io.transmit[127] != 127U ||
        io.transmit[255] != 255U || driver.write(extra)) {
        return false;
    }
    io.complete();
    if (!service() || !driver.write(std::span{response}.first(128)) || !service()) {
        return false;
    }
    io.complete();
    if (!service() || !driver.write(std::span{response}.first(200)) || !service() ||
        io.cell(Tx::cndtr) != 128U) {
        return false;
    }
    io.complete();
    if (!service() || io.cell(Tx::cndtr) != 72U) {
        return false;
    }
    io.complete();
    if (!service() || driver.error() != Error::none) {
        return false;
    }
    driver.stop();
    if (driver.error() != Error::not_initialized || io.cell(Rx::ccr) != 0 ||
        io.cell(Tx::ccr) != 0 || io.cell(other_cr1) != 0x1234U || io.cell(other_ccr) != 0x4321U ||
        (io.cell(Rx::isr) & other_error) == 0 ||
        io.cell(moder) != ((0x55555555U & ~pin_mask) | pin_mask)) {
        return false;
    }

    if (!driver.initialize(115'200, now())) {
        return false;
    }
    io.acknowledge();
    for (unsigned i{0}; i < 63; ++i) {
        io.push(42);
    }
    if (!service()) {
        return false;
    }
    for (unsigned i{0}; i < 63; ++i) {
        if (!driver.read(byte) || byte != 42) {
            return false;
        }
    }
    // DMA crossing a boundary while sampling must not duplicate or drop a byte.
    io.receive_during_sample = true;
    if (!driver.read(byte) || byte != 42 || driver.read(byte) || driver.error() != Error::none) {
        return false;
    }

    // Unread data cannot silently be overwritten, including an exact DMA lap.
    for (const unsigned count : {128U, 133U, 260U}) {
        if (!driver.initialize(115'200, now())) {
            return false;
        }
        io.acknowledge();
        for (unsigned i{0}; i < count; ++i) {
            io.push(42);
        }
        byte = 255;
        if (driver.read(byte) || byte != 255 || driver.error() != Error::receive_overrun ||
            service() || driver.write(extra) || io.cell(Rx::ccr) != 0) {
            return false;
        }
    }
    if (!driver.initialize(115'200, now())) {
        return false;
    }
    io.acknowledge();
    for (unsigned i{0}; i < 100; ++i) {
        io.push(42);
    }
    if (!service()) {
        return false;
    }
    for (unsigned i{0}; i < 30; ++i) {
        io.push(42);
    }
    if (service() || driver.error() != Error::receive_overrun) {
        return false;
    }

    for (const auto flag : {std::uint32_t{USART_ISR_FE}, std::uint32_t{USART_ISR_ORE},
                            std::uint32_t{Rx::error}, std::uint32_t{Tx::error}}) {
        if (!driver.initialize(115'200, now())) {
            return false;
        }
        io.acknowledge();
        const bool uart = flag == USART_ISR_FE || flag == USART_ISR_ORE;
        io.cell(uart ? Registers::status : Rx::isr) |= flag;
        if (service() || driver.error() != (uart ? Error::uart : Error::dma) ||
            io.cell(Rx::ccr) != 0 || io.cell(Tx::ccr) != 0) {
            return false;
        }
    }
    io.time = 0xFFFFF000U;
    if (!driver.initialize(115'200, now())) {
        return false;
    }
    io.cell(Registers::status) = 0;
    if (!service()) {
        return false;
    }
    io.time += 10'000U;
    if (service() || driver.error() != Error::ready) {
        return false;
    }
    if (!driver.initialize(115'200, now())) {
        return false;
    }
    io.acknowledge();
    if (!driver.write(extra) || !service()) {
        return false;
    }
    io.time += 11'000U;
    return !service() && driver.error() == Error::timeout;
}

struct SerialRegisters {
    static constexpr auto counter = chip::TimerRegisters<TIM3_BASE>::cnt;
    static constexpr auto status = chip::TimerRegisters<TIM3_BASE>::sr;
    static constexpr auto interrupts = chip::TimerRegisters<TIM3_BASE>::dier;
    static constexpr auto rx_compare = chip::TimerRegisters<TIM3_BASE>::ccr1;
    static constexpr auto tx_compare = chip::TimerRegisters<TIM3_BASE>::ccr2;
    static constexpr auto input = chip::Gpio::idr(GPIOA_BASE);
    static constexpr auto mask = chip::Exti::imr;
    static constexpr auto pending = chip::Exti::pr;
    static constexpr auto route = chip::Syscfg::exticr(2);
    static constexpr std::array addresses{chip::Rcc::ahbenr,
                                          chip::Rcc::apb1enr,
                                          chip::Rcc::apb2enr,
                                          chip::Rcc::apb1rstr,
                                          chip::Gpio::moder(GPIOA_BASE),
                                          chip::Gpio::otyper(GPIOA_BASE),
                                          chip::Gpio::ospeedr(GPIOA_BASE),
                                          chip::Gpio::pupdr(GPIOA_BASE),
                                          chip::Gpio::bsrr(GPIOA_BASE),
                                          input,
                                          chip::TimerRegisters<TIM3_BASE>::cr1,
                                          chip::TimerRegisters<TIM3_BASE>::psc,
                                          chip::TimerRegisters<TIM3_BASE>::arr,
                                          chip::TimerRegisters<TIM3_BASE>::egr,
                                          counter,
                                          status,
                                          interrupts,
                                          rx_compare,
                                          tx_compare,
                                          route,
                                          mask,
                                          pending,
                                          chip::Exti::emr,
                                          chip::Exti::rtsr,
                                          chip::Exti::ftsr,
                                          chip::Nvic::iser,
                                          chip::Nvic::icpr,
                                          chip::Nvic::ip(unsigned{EXTI4_15_IRQn} / 4),
                                          chip::Nvic::ip(unsigned{TIM3_IRQn} / 4)};
    std::array<std::uint32_t, addresses.size()> values{};
    bool tx{true};

    constexpr SerialRegisters() {
        cell(input) = 1U << 11;
        cell(pending) = 1U << 12;
        cell(route) = 0x12345678;
        cell(chip::Rcc::apb1enr) = RCC_APB1ENR_TIM2EN;
        cell(chip::Nvic::iser) = 1U << TIM2_IRQn;
    }
    constexpr std::uint32_t& cell(const std::uintptr_t address) {
        for (std::size_t i{0}; i < addresses.size(); ++i) {
            if (addresses[i] == address) {
                return values[i];
            }
        }
        std::abort();
    }
    std::uint32_t read(const std::uintptr_t address) { return cell(address); }
    void write(const std::uintptr_t address, const std::uint32_t value) {
        if (address == pending) {
            cell(address) &= ~value;
        } else if (address == status) {
            cell(address) &= value;
        } else if (address == chip::Nvic::iser) {
            cell(address) |= value;
        } else {
            cell(address) = value;
        }
        if (address == chip::Gpio::bsrr(GPIOA_BASE)) {
            if ((value & (1U << 12)) != 0) {
                tx = true;
            }
            if ((value & (1U << 28)) != 0) {
                tx = false;
            }
        }
        if (address == chip::Rcc::apb1rstr && (value & RCC_APB1RSTR_TIM3RST) != 0) {
            for (const auto reg_address : addresses) {
                if (reg_address >= TIM3_BASE && reg_address < TIM3_BASE + sizeof(TIM_TypeDef)) {
                    cell(reg_address) = 0;
                }
            }
        }
    }
    unsigned distance(const std::uintptr_t compare) {
        const auto distance = static_cast<std::uint16_t>(cell(compare) - cell(counter));
        return distance == 0 ? 65'536U : distance;
    }
    void advance_counter(const unsigned ticks) {
        if ((cell(chip::TimerRegisters<TIM3_BASE>::cr1) & TIM_CR1_CEN) == 0) {
            return;
        }
        if (ticks >= distance(rx_compare)) {
            cell(status) |= TIM_SR_CC1IF;
        }
        if (ticks >= distance(tx_compare)) {
            cell(status) |= TIM_SR_CC2IF;
        }
        cell(counter) = static_cast<std::uint16_t>(cell(counter) + ticks);
    }
};

struct SerialSingle {};
template <typename Scenario = SerialSingle> struct SerialPort {
    using Test = coretx::test::RegisterFixture<Scenario, SerialRegisters>;
    using Uart = coretx::firmware::raw_serial::Uart<typename Test::Io>;
    Uart uart{};
    unsigned timer_irqs{}, edge_irqs{};

    SerialPort() {
        Test::reset_registers();
        uart.initialize();
    }
    SerialRegisters& io() { return Test::registers; }
    void level(const bool high) {
        const bool previous = (io().cell(SerialRegisters::input) & (1U << 11)) != 0;
        io().cell(SerialRegisters::input) = high ? 1U << 11 : 0;
        const auto trigger = previous && !high ? chip::Exti::ftsr : chip::Exti::rtsr;
        if (previous != high && (io().cell(trigger) & (1U << 11)) != 0) {
            io().cell(SerialRegisters::pending) |= 1U << 11;
        }
        if ((io().cell(SerialRegisters::pending) & io().cell(SerialRegisters::mask) & (1U << 11)) !=
            0) {
            ++edge_irqs;
            uart.edge_interrupt();
        }
    }
    void advance(unsigned ticks) {
        for (;;) {
            if ((io().cell(SerialRegisters::status) & io().cell(SerialRegisters::interrupts)) !=
                0) {
                ++timer_irqs;
                uart.timer_interrupt();
                continue;
            }
            if (ticks == 0) {
                return;
            }
            auto step = ticks;
            if ((io().cell(SerialRegisters::interrupts) & TIM_DIER_CC1IE) != 0) {
                step = std::min(step, io().distance(SerialRegisters::rx_compare));
            }
            if ((io().cell(SerialRegisters::interrupts) & TIM_DIER_CC2IE) != 0) {
                step = std::min(step, io().distance(SerialRegisters::tx_compare));
            }
            io().advance_counter(step);
            ticks -= step;
        }
    }
    void receive(const std::uint8_t byte, const bool stop = true,
                 const unsigned bit_length = Uart::bit_ticks) {
        level(false);
        advance(bit_length);
        for (unsigned bit{0}; bit < 8; ++bit) {
            level(((unsigned{byte} >> bit) & 1U) != 0);
            advance(bit_length);
        }
        level(stop);
        advance(bit_length);
    }
};

bool serial_configuration() {
    SerialPort port{};
    auto& io = port.io();
    port.advance(200'000);
    return port.timer_irqs == 0 && port.edge_irqs == 0 && io.tx &&
           io.cell(SerialRegisters::interrupts) == 0 &&
           io.cell(SerialRegisters::pending) == (1U << 12) &&
           io.cell(SerialRegisters::route) == (0x12345678U & ~(15U << 12)) &&
           io.cell(chip::Rcc::apb1enr) == (RCC_APB1ENR_TIM2EN | RCC_APB1ENR_TIM3EN) &&
           (io.cell(chip::Nvic::iser) &
            ((1U << TIM2_IRQn) | (1U << TIM3_IRQn) | (1U << EXTI4_15_IRQn))) ==
               ((1U << TIM2_IRQn) | (1U << TIM3_IRQn) | (1U << EXTI4_15_IRQn));
}

bool serial_receive() {
    constexpr std::array<std::uint8_t, 6> bytes{0, 0xFF, 0x55, 0xAA, 0x80, 1};
    for (const unsigned bit_length : {9'700U, 10'000U, 10'300U}) {
        SerialPort port{};
        port.advance(60'000);
        for (const auto byte : bytes) {
            port.receive(byte, true, bit_length);
        }
        std::array<std::uint8_t, bytes.size()> received{};
        if (port.uart.take_error() || port.uart.read(received) != bytes.size() ||
            received != bytes || port.timer_irqs != bytes.size() * 10 ||
            port.edge_irqs != bytes.size() ||
            port.io().cell(SerialRegisters::pending) != (1U << 12)) {
            return false;
        }
    }
    return true;
}

bool serial_transmit() {
    SerialPort port{};
    constexpr std::array<std::uint8_t, 2> bytes{0xA6, 0};
    port.advance(60'000);
    if (port.uart.write(bytes) != bytes.size()) {
        return false;
    }
    for (const auto byte : bytes) {
        const auto word = 0x200U | (unsigned{byte} << 1U);
        for (unsigned bit{0}; bit < 10; ++bit) {
            if (port.io().tx != (((word >> bit) & 1U) != 0)) {
                return false;
            }
            port.advance(SerialPort<>::Uart::bit_ticks);
        }
    }
    const auto interrupts = port.timer_irqs;
    port.advance(200'000);
    return port.io().tx && !port.uart.take_error() && port.timer_irqs == interrupts &&
           interrupts == bytes.size() * 10 && port.io().cell(SerialRegisters::interrupts) == 0;
}

bool serial_errors() {
    SerialPort port{};
    constexpr auto bit_ticks = SerialPort<>::Uart::bit_ticks;
    port.level(false);
    port.advance(bit_ticks / 4);
    port.level(true);
    port.advance(bit_ticks);
    std::array<std::uint8_t, 64> received{};
    if (port.uart.take_error() || port.uart.read(received) != 0) {
        return false;
    }
    port.receive(0, false);
    if (!port.uart.take_error()) {
        return false;
    }
    const auto interrupts = port.timer_irqs;
    port.advance(200'000);
    if (port.uart.take_error() || port.timer_irqs != interrupts) {
        return false;
    }
    port.level(true);
    port.receive(0x5A);
    if (port.uart.take_error() || port.uart.read(received) != 1 || received[0] != 0x5A) {
        return false;
    }
    for (unsigned i{0}; i < 64; ++i) {
        port.receive(static_cast<std::uint8_t>(i));
    }
    if (!port.uart.take_error() || port.uart.read(received) != 0 || port.uart.take_error()) {
        return false;
    }
    port.receive(0xC3);
    if (port.uart.take_error() || port.uart.read(received) != 1 || received[0] != 0xC3) {
        return false;
    }
    port.level(false);
    port.io().advance_counter(bit_ticks);
    port.uart.timer_interrupt();
    if (!port.uart.take_error()) {
        return false;
    }
    port.level(true);
    const std::array<std::uint8_t, 1> tx{0xFF};
    if (port.uart.write(tx) != tx.size()) {
        return false;
    }
    port.io().advance_counter(bit_ticks + bit_ticks / 2);
    port.uart.timer_interrupt();
    if (!port.uart.take_error() || !port.io().tx ||
        port.io().cell(SerialRegisters::interrupts) != 0) {
        return false;
    }
    if (port.uart.write(tx) != tx.size()) {
        return false;
    }
    port.advance(10 * bit_ticks);
    return !port.uart.take_error() && port.io().tx;
}

bool serial_full_duplex() {
    struct Left {};
    struct Right {};
    SerialPort<Left> left{};
    SerialPort<Right> right{};
    std::array<std::uint8_t, 256> bytes{}, left_rx{}, right_rx{};
    for (std::size_t i{0}; i < bytes.size(); ++i) {
        bytes[i] = static_cast<std::uint8_t>(i);
    }
    std::size_t left_sent{}, right_sent{}, left_count{}, right_count{};
    for (unsigned step{0}; step < 45'000; ++step) {
        if ((step % 100U) == 0) {
            left_sent += left.uart.write(std::span{bytes}.subspan(left_sent));
            left_count += left.uart.read(std::span{left_rx}.subspan(left_count));
        }
        if ((step % 100U) == 3) {
            right_sent += right.uart.write(std::span{bytes}.subspan(right_sent));
            right_count += right.uart.read(std::span{right_rx}.subspan(right_count));
        }
        left.level(right.io().tx);
        right.level(left.io().tx);
        left.advance(SerialPort<Left>::Uart::bit_ticks / 16);
        right.advance(SerialPort<Right>::Uart::bit_ticks / 16);
    }
    return !left.uart.take_error() && !right.uart.take_error() && left_count == bytes.size() &&
           right_count == bytes.size() && left_rx == bytes && right_rx == bytes;
}

} // namespace

int main() {
    if (!serial_configuration() || !serial_receive() || !serial_transmit() || !serial_errors() ||
        !serial_full_duplex()) {
        std::fputs("FAIL: raw serial timing/buffering/error checks\n", stderr);
        return EXIT_FAILURE;
    }
    if (!bluetooth_transport<coretx::firmware::i6x::Hardware>() ||
        !bluetooth_transport<coretx::firmware::i6s::Hardware>()) {
        std::fputs("FAIL: Bluetooth UART transport checks\n", stderr);
        return EXIT_FAILURE;
    }
    if (!power_on_startup()) {
        std::fputs("FAIL: i6S power-on delay checks\n", stderr);
        return EXIT_FAILURE;
    }
    if (!bootloader_keys() || !bootloader_preparation() || !bootloader_software_request()) {
        std::fputs("FAIL: bootloader keys/handoff checks\n", stderr);
        return EXIT_FAILURE;
    }
    if (!board_initialization() || !hardware_failures() || !sender_power_preparation() ||
        !power_button_sequence() || !power_pins() || !shared_timebase() || !stack_watermark()) {
        std::fputs("FAIL: firmware board/measurement checks\n", stderr);
        return EXIT_FAILURE;
    }
    std::puts("Firmware board/measurement checks passed");
}
