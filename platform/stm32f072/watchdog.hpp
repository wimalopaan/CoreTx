// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/common/driver_types.hpp"
#include "platform/stm32f072/registers.hpp"

#include <limits>

namespace coretx::firmware {

enum class WatchdogError : std::uint8_t {
    none,
    not_initialized,
    update_timeout,
    backup_access,
    backup_verify
};

namespace detail {

// BKP0/1: reset marker/count; BKP2/3: fault stage/code and marker.
template <typename Io> class WatchdogState {
  public:
    inline static constexpr auto refresh_interval = 50_ms;
    // At nominal 40 kHz LSI with /64: 2 s startup, 500.8 ms runtime.
    inline static constexpr std::uint32_t startup_reload = 1'249;
    inline static constexpr std::uint32_t runtime_reload = 312;
    [[nodiscard]] constexpr WatchdogError
    initialize(const std::uint32_t attempts = stm32f072::ready_timeout) noexcept {
        *this = {};
        Io::write(stm32f072::Rcc::apb2enr,
                  Io::read(stm32f072::Rcc::apb2enr) | RCC_APB2ENR_DBGMCUEN);
        (void)Io::read(stm32f072::Rcc::apb2enr);
        Io::write(stm32f072::DbgMcu::apb1fz,
                  Io::read(stm32f072::DbgMcu::apb1fz) | DBGMCU_APB1_FZ_DBG_IWDG_STOP);
        // Starting the IWDG also starts LSI; it cannot be stopped until reset.
        Io::write(stm32f072::Iwdg::kr, 0xCCCC);
        if (!configure(startup_reload, attempts)) {
            return fail(WatchdogError::update_timeout);
        }
        if (!record_reset(attempts)) {
            return error_;
        }
        initialized_ = true;
        error_ = WatchdogError::none;
        return error_;
    }
    [[nodiscard]] constexpr WatchdogError
    start_runtime(const TimestampUs now,
                  const std::uint32_t attempts = stm32f072::ready_timeout) noexcept {
        if (!initialized_ || (error_ != WatchdogError::none)) {
            return error_;
        }
        if (!configure(runtime_reload, attempts)) {
            return fail(WatchdogError::update_timeout);
        }
        refreshed_at_ = now;
        runtime_ = true;
        return error_;
    }
    [[nodiscard]] constexpr WatchdogError service(const TimestampUs now) noexcept {
        if (error_ != WatchdogError::none) {
            return error_;
        }
        if (!runtime_) {
            return fail(WatchdogError::not_initialized);
        }
        if ((now - refreshed_at_) >= refresh_interval) {
            Io::write(stm32f072::Iwdg::kr, 0xAAAA);
            refreshed_at_ = now;
        }
        return error_;
    }

    [[nodiscard]] constexpr std::uint32_t resets() const noexcept { return resets_; }
    [[nodiscard]] constexpr std::uint32_t last_fault() const noexcept { return last_fault_; }
    static void mark(const std::uint8_t stage) noexcept {
        if ((stage == 0) && (Io::read(stm32f072::Rtc::bkp2r) == 0)) {
            return;
        }
        const auto power = Io::read(stm32f072::Pwr::cr);
        Io::write(stm32f072::Pwr::cr, power | PWR_CR_DBP);
        (void)Io::read(stm32f072::Pwr::cr);
        Io::write(stm32f072::Rtc::bkp2r, stage);
        Io::write(stm32f072::Pwr::cr, power);
    }
    static void record_failure(const std::uint8_t failure) noexcept {
        const auto stage = Io::read(stm32f072::Rtc::bkp2r) & 0xFFU;
        const auto power = Io::read(stm32f072::Pwr::cr);
        Io::write(stm32f072::Pwr::cr, power | PWR_CR_DBP);
        (void)Io::read(stm32f072::Pwr::cr);
        Io::write(stm32f072::Rtc::bkp2r, (static_cast<std::uint32_t>(failure) << 8) | stage);
        Io::write(stm32f072::Pwr::cr, power);
    }
    [[nodiscard]] constexpr WatchdogError error() const noexcept { return error_; }

  private:
    [[nodiscard]] constexpr bool ready(const std::uint32_t attempts) noexcept {
        return stm32f072::wait_for<Io>(stm32f072::Iwdg::sr, IWDG_SR_PVU | IWDG_SR_RVU | IWDG_SR_WVU,
                                       0, attempts);
    }
    [[nodiscard]] constexpr bool configure(const std::uint32_t reload_value,
                                           const std::uint32_t attempts) noexcept {
        Io::write(stm32f072::Iwdg::kr, 0x5555);
        Io::write(stm32f072::Iwdg::pr, IWDG_PR_PR_2);
        Io::write(stm32f072::Iwdg::rlr, reload_value);
        if (!ready(attempts)) {
            return false;
        }
        if (Io::read(stm32f072::Iwdg::winr) != IWDG_WINR_WIN) {
            Io::write(stm32f072::Iwdg::winr, IWDG_WINR_WIN);
            if (!ready(attempts)) {
                return false;
            }
        }
        Io::write(stm32f072::Iwdg::kr, 0xAAAA);
        Io::write(stm32f072::Iwdg::kr, 0);
        return true;
    }
    [[nodiscard]] constexpr bool record_reset(const std::uint32_t attempts) noexcept {
        const auto flags = Io::read(stm32f072::Rcc::csr);
        Io::write(stm32f072::Rcc::apb1enr, Io::read(stm32f072::Rcc::apb1enr) | RCC_APB1ENR_PWREN);
        (void)Io::read(stm32f072::Rcc::apb1enr);
        const auto power = Io::read(stm32f072::Pwr::cr);
        Io::write(stm32f072::Pwr::cr, power | PWR_CR_DBP);
        if (!stm32f072::wait_for<Io>(stm32f072::Pwr::cr, PWR_CR_DBP, PWR_CR_DBP, attempts)) {
            Io::write(stm32f072::Pwr::cr, power);
            (void)fail(WatchdogError::backup_access);
            return false;
        }
        // Backup registers survive MCU resets, including when VBAT outlives VDD.
        constexpr std::uint32_t magic = 0x57444731;
        constexpr std::uint32_t fault_magic = 0x464C5431;
        const bool power_on = (flags & RCC_CSR_PORRSTF) != 0;
        if (!power_on && (Io::read(stm32f072::Rtc::bkp0r) == magic)) {
            resets_ = Io::read(stm32f072::Rtc::bkp1r);
            if (((flags & RCC_CSR_IWDGRSTF) != 0) &&
                (Io::read(stm32f072::Rtc::bkp3r) == fault_magic)) {
                last_fault_ = Io::read(stm32f072::Rtc::bkp2r);
            }
        }
        if (!power_on && ((flags & RCC_CSR_IWDGRSTF) != 0) &&
            (resets_ != std::numeric_limits<std::uint32_t>::max())) {
            ++resets_;
        }
        Io::write(stm32f072::Rtc::bkp1r, resets_);
        Io::write(stm32f072::Rtc::bkp0r, magic);
        Io::write(stm32f072::Rtc::bkp2r, 0);
        Io::write(stm32f072::Rtc::bkp3r, fault_magic);
        const bool verified = (Io::read(stm32f072::Rtc::bkp1r) == resets_) &&
                              (Io::read(stm32f072::Rtc::bkp0r) == magic);
        if ((power & PWR_CR_DBP) == 0) {
            Io::write(stm32f072::Pwr::cr,
                      Io::read(stm32f072::Pwr::cr) & ~std::uint32_t{PWR_CR_DBP});
        }
        if (!verified) {
            (void)fail(WatchdogError::backup_verify);
            return false;
        }
        Io::write(stm32f072::Rcc::csr, Io::read(stm32f072::Rcc::csr) | RCC_CSR_RMVF);
        return true;
    }

    constexpr WatchdogError fail(const WatchdogError error) noexcept {
        error_ = error;
        return error_;
    }

    TimestampUs refreshed_at_{};
    std::uint32_t resets_{};
    std::uint32_t last_fault_{};
    WatchdogError error_{WatchdogError::not_initialized};
    bool initialized_{};
    bool runtime_{};
};

} // namespace detail

template <typename Io> class Watchdog {
  public:
    Watchdog() = delete;

    [[nodiscard]] static WatchdogError initialize() noexcept { return state_.initialize(); }
    [[nodiscard]] static WatchdogError start_runtime(const TimestampUs now) noexcept {
        return state_.start_runtime(now);
    }
    [[nodiscard]] static WatchdogError service(const TimestampUs now) noexcept {
        return state_.service(now);
    }
    [[nodiscard]] static std::uint32_t resets() noexcept { return state_.resets(); }
    [[nodiscard]] static std::uint32_t last_fault() noexcept { return state_.last_fault(); }
    static void mark(const std::uint8_t stage) noexcept { state_.mark(stage); }
    static void record_failure(const std::uint8_t failure) noexcept {
        state_.record_failure(failure);
    }
    [[nodiscard]] static WatchdogError error() noexcept { return state_.error(); }

  private:
    inline static constinit detail::WatchdogState<Io> state_{};
};

} // namespace coretx::firmware
