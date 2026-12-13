// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/kl16/registers.hpp"

namespace coretx::kl16 {

template <typename Io> struct Cop {
    static bool start() noexcept {
        const auto reset = Io::read8(RCM_BASE + offsetof(RCM_Type, SRS0));
        Io::write32(registers::copc, SIM_COPC_COPT(3)); // 1024 ticks of the 1 kHz LPO.
        return reset == RCM_SRS0_WDOG_MASK &&
               Io::read8(RCM_BASE + offsetof(RCM_Type, SRS1)) == 0;
    }

    static void feed() noexcept {
        constexpr auto service = SIM_BASE + offsetof(SIM_Type, SRVCOP);
        Io::write32(service, SIM_SRVCOP_SRVCOP(0x55));
        Io::write32(service, SIM_SRVCOP_SRVCOP(0xaa));
    }
};

class RfRestart {
  public:
    void boot(const bool watchdog_reset, volatile std::uint32_t& retained) noexcept {
        state_ = watchdog_reset && retained == armed ? State::pending : State::normal;
        retained = 0;
    }

    [[nodiscard]] bool resume_pending(const std::uint32_t uptime) noexcept {
        if (uptime >= probation_us) {
            state_ = State::normal;
        }
        return state_ == State::pending;
    }
    void consume() noexcept { state_ = State::probation; }

    void completed_cycle(const bool rf_on, volatile std::uint32_t& retained) const noexcept {
        if (state_ == State::normal && rf_on) {
            retained = armed;
        }
    }

  private:
    enum class State : std::uint8_t { normal, pending, probation };
    inline static constexpr auto probation_us = 5'000'000U;
    inline static constexpr std::uint32_t armed = 0x69524631;
    State state_{};
};

} // namespace coretx::kl16
