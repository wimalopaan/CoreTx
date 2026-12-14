// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "coretx/features.hpp"
#include "coretx/radio/crsf_config.hpp"

namespace coretx::firmware {

// The CRSF configuration client sized and timed by the CMake options.
using CrsfClient = crsf::config::BasicClient<crsf::config::Limits{
    tuning::crsf_parameter_ids, tuning::crsf_cache_bytes, tuning::crsf_remote_timeout_ms,
#ifdef CORETX_LEGACY_SENDER
    tuning::crsf_remote_retries}>;
#else
    tuning::crsf_remote_retries, features::x9e ? 256U : crsf::config::Limits{}.cache_slots}>;
#endif

} // namespace coretx::firmware
