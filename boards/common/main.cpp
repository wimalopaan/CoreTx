// SPDX-License-Identifier: GPL-2.0-or-later
#include "boards/common/sender_loop.hpp"

#include CORETX_RUNTIME_HEADER

extern "C" [[noreturn]] int main() noexcept {
    coretx::firmware::run_sender<coretx::firmware::Runtime>();
}
