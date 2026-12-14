// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "boards/pocket/hardware.hpp"

namespace coretx::f4_sender {
using Hardware = pocket::Hardware;
template <typename Io> using Board = firmware::f4::Board<Io, Hardware>;
} // namespace coretx::f4_sender
