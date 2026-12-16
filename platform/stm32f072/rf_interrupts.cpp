// SPDX-License-Identifier: GPL-2.0-or-later
#include "platform/stm32f072/board.hpp"
#include "coretx/features.hpp"
#include "platform/stm32f072/native_io.hpp"

namespace {
static_assert(coretx::firmware::features::a7105);
using Board = coretx::firmware::stm32f072::Board<coretx::firmware::stm32f072::Mmio>;
static_assert(Board::Hardware::clock_timer == 2);
static_assert(coretx::firmware::stm32f072::ExtiTraits<Board::Hardware::radio.status>::irq ==
              EXTI2_3_IRQn);
} // namespace

extern "C" void TIM2_IRQHandler() noexcept { Board::RadioTimer::interrupt(); }
extern "C" void EXTI2_3_IRQHandler() noexcept { Board::RadioTimer::gio2_interrupt(); }
