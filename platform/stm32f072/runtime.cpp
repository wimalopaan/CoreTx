// SPDX-License-Identifier: GPL-2.0-or-later
#include <cstdint>

extern "C" {
// Exception number (IPSR) saved by startup's Default_Handler before halting.
constinit volatile std::uint32_t coretx_fault{};
}
