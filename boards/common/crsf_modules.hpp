// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/core/input_setup.hpp"
#include <tuple>
#include <type_traits>

namespace coretx::firmware {
template <typename Transport, auto Enabled, auto Baud> struct CrsfModule {
    using Module = Transport;
    static constexpr auto enabled = Enabled;
    static constexpr auto baud = Baud;
};

template <typename Board, typename = void> struct BoardCrsfModules {
    using Type = std::conditional_t<std::is_void_v<typename Board::ExternalRFModule>, std::tuple<>,
        std::tuple<CrsfModule<typename Board::ExternalRFModule, &InputSetup::external_module,
                              &InputSetup::crsf_baud>>>;
};
template <typename Board> struct BoardCrsfModules<Board, std::void_t<typename Board::CrsfModules>> {
    using Type = typename Board::CrsfModules;
};
} // namespace coretx::firmware
