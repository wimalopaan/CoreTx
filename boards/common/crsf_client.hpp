// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/features.hpp"
#include "coretx/radio/crsf_config.hpp"

namespace coretx::firmware {

inline constexpr auto crsf_discovered_devices =
    (features::pocket || features::x9e || features::t12) ? 64U : 4U;

#if defined(CORETX_MULTI_CRSF) && CORETX_MULTI_CRSF
inline constexpr auto crsf_cache_devices = features::x9e ? 12U : 4U;
#else
inline constexpr auto crsf_cache_devices = features::web_input_help ? 4U : 1U;
#endif

inline constexpr crsf::config::Limits crsf_client_limits{
    tuning::crsf_parameter_ids, tuning::crsf_cache_bytes, tuning::crsf_remote_timeout_ms,
    tuning::crsf_remote_retries,
#ifndef CORETX_LEGACY_RADIO
    features::x9e ? 256U : crsf::config::Limits{}.cache_slots, crsf_cache_devices,
#endif
    crsf_discovered_devices};

// Discovery never selects parameters; non-legacy clients need only one cache slot.
using CrsfDiscoveryClient = crsf::config::BasicClient<crsf::config::Limits{
    2, 256, tuning::crsf_remote_timeout_ms, tuning::crsf_remote_retries,
#ifndef CORETX_LEGACY_RADIO
    1, 1,
#endif
    crsf_discovered_devices}>;

#if defined(CORETX_STM32F407) && CORETX_STM32F407 && CORETX_CRSF
inline constinit std::array<std::uint8_t, crsf_client_limits.cache_bytes>
    crsf_parameter_pool [[gnu::section(".ccm_bss.crsf_parameters")]] {};
using CrsfClient = crsf::config::BasicClient<crsf_client_limits, &crsf_parameter_pool>;
#else
using CrsfClient = crsf::config::BasicClient<crsf_client_limits>;
#endif

} // namespace coretx::firmware
