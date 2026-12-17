// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/core/input_setup.hpp"
#include "coretx/features.hpp"
#include <string_view>
#include <tuple>
#include <type_traits>

namespace coretx::firmware {
template <typename Transport, auto Enabled, auto Baud, const char* Label = nullptr> struct CrsfModule {
    using Module = Transport;
    static constexpr auto enabled = Enabled;
    static constexpr auto baud = Baud;
    static constexpr std::string_view label = [] {
        if constexpr (Label == nullptr) return std::string_view{};
        else return std::string_view{Label};
    }();
};

template <typename Board, typename = void> struct BoardCrsfModules {
    using Type = std::conditional_t<std::is_void_v<typename Board::ExternalRFModule>, std::tuple<>,
        std::tuple<CrsfModule<typename Board::ExternalRFModule, &InputSetup::external_module,
                              &InputSetup::crsf_baud>>>;
};
template <typename Board> struct BoardCrsfModules<Board, std::void_t<typename Board::CrsfModules>> {
    using Type = typename Board::CrsfModules;
};

namespace crsf_modules_detail {
template <typename Modules> struct FirstModule;
template <> struct FirstModule<std::tuple<>> {
    using Type = std::tuple<>;
};
template <typename First, typename... Rest> struct FirstModule<std::tuple<First, Rest...>> {
    using Type = std::tuple<First>;
};
} // namespace crsf_modules_detail

template <typename Board, typename Modules = typename BoardCrsfModules<Board>::Type>
using ActiveCrsfModules = std::conditional_t<!features::crsf, std::tuple<>,
    std::conditional_t<(CORETX_MULTI_CRSF != 0), Modules,
                       typename crsf_modules_detail::FirstModule<Modules>::Type>>;

template <typename Modules> void power_off_crsf_modules() noexcept {
    std::apply([]<typename... Entries>(Entries...) {
        (Entries::Module::power_off(), ...);
    }, Modules{});
}
} // namespace coretx::firmware
