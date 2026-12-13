// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "platform/kl16/gpio.hpp"

namespace coretx::kl16 {

template <typename Io, Pin Output> struct Buzzer {
    static void initialize() noexcept {
        using namespace registers;
        Io::write32(scgc6, Io::read32(scgc6) | SIM_SCGC6_TPM1_MASK);
        Io::write32(sopt2, (Io::read32(sopt2) & ~SIM_SOPT2_TPMSRC_MASK) |
                            SIM_SOPT2_TPMSRC(1) | SIM_SOPT2_PLLFLLSEL_MASK);
        Io::write32(TPM1_BASE + offsetof(TPM_Type, MOD), 23'999); // 48 MHz / 24,000.
        Io::write32(TPM1_BASE + offsetof(TPM_Type, CONTROLS[0].CnSC),
                    TPM_CnSC_MSB_MASK | TPM_CnSC_ELSB_MASK);
        Io::write32(TPM1_BASE + offsetof(TPM_Type, CONTROLS[0].CnV), 12'000);
        Io::write32(TPM1_BASE + offsetof(TPM_Type, SC), TPM_SC_CMOD(1));
    }

    static void start() noexcept { Io::write32(pcr(Output), PORT_PCR_MUX(3)); }
    static void stop() noexcept { Io::write32(pcr(Output), PORT_PCR_MUX(1)); }
};

} // namespace coretx::kl16
