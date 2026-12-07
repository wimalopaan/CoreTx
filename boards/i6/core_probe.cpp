// SPDX-License-Identifier: GPL-2.0-or-later
#include "coretx/core/core.hpp"

#if !defined(__ARM_ARCH_6M__) || !defined(__thumb__) || __STDC_HOSTED__
#error "The FS-i6 core probe requires a freestanding ARMv6-M Thumb build"
#endif

namespace coretx::i6 {

// Mutable external inputs retain all evaluator paths and the full model RAM footprint.
constinit Model model{};
constinit Controls controls{};
constinit LogicalState logical_state{};
constinit Evaluation evaluation{};

} // namespace coretx::i6

// Link entry only: no vector table, reset handler, hardware initialization or RF.
extern "C" void coretx_i6_core_probe() noexcept {
    using namespace coretx::i6;
    evaluation = coretx::evaluate(model, controls, logical_state);
}
