// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/features.hpp"
#include "coretx/radio/crsf_config.hpp"

namespace coretx::firmware {

#if defined(CORETX_MULTI_CRSF) && CORETX_MULTI_CRSF
inline constexpr auto crsf_cache_devices = features::x9e ? 12U : 4U;
#else
inline constexpr auto crsf_cache_devices = features::web_input_help ? 4U : 1U;
#endif

inline constexpr crsf::config::Limits crsf_client_limits{
    tuning::crsf_parameter_ids, tuning::crsf_cache_bytes, tuning::crsf_remote_timeout_ms,
#ifdef CORETX_LEGACY_RADIO
    tuning::crsf_remote_retries};
#else
    tuning::crsf_remote_retries, features::x9e ? 256U : crsf::config::Limits{}.cache_slots,
    crsf_cache_devices};
#endif

#if defined(CORETX_STM32F407) && CORETX_STM32F407 && CORETX_CRSF
inline constinit std::array<std::uint8_t, crsf_client_limits.cache_bytes>
    crsf_parameter_pool [[gnu::section(".ccm_bss.crsf_parameters")]] {};
using CrsfClient = crsf::config::BasicClient<crsf_client_limits, &crsf_parameter_pool>;
#else
using CrsfClient = crsf::config::BasicClient<crsf_client_limits>;
#endif

} // namespace coretx::firmware
