// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdint>

#if !defined(CORETX_A7105) || !defined(CORETX_CRSF) || !defined(CORETX_I6S) ||                     \
    !defined(CORETX_EXTENDED_INPUTS) || !defined(CORETX_MULTISWITCH) ||                            \
    !defined(CORETX_SECURE_UI) || !defined(CORETX_I2C_FAST_MODE) ||                                \
    !defined(CORETX_CRSF_REMOTE_TIMEOUT_MS) || !defined(CORETX_CRSF_REMOTE_RETRIES) ||             \
    !defined(CORETX_CRSF_PARAMETER_IDS) || !defined(CORETX_CRSF_CACHE_BYTES) ||                    \
    !defined(CORETX_I6S_TOUCH_THRESHOLD) || !defined(CORETX_MODUL_TANKMIX) ||                      \
    !defined(CORETX_STORAGE_CONVERTER) || !defined(CORETX_BLUETOOTH) ||                           \
    !defined(CORETX_FULL_MODEL_SCAN_ON_STARTUP) || !defined(CORETX_CRSF_FULL_SENSOR_CATALOG)
#error "Define firmware features through the coretx CMake target"
#endif

namespace coretx::firmware {
struct DisabledFeature {};
} // namespace coretx::firmware

namespace coretx::firmware::features {
inline constexpr bool a7105 = CORETX_A7105 != 0;
inline constexpr bool crsf = CORETX_CRSF != 0;
inline constexpr bool elrs_bind_manager = CORETX_ELRS_BIND_MANAGER != 0;
#if defined(CORETX_LOCAL_MULTISWITCH) && CORETX_LOCAL_MULTISWITCH
inline constexpr bool local_multiswitch = true;
#else
inline constexpr bool local_multiswitch = false;
#endif
inline constexpr bool multiswitch = local_multiswitch || (crsf && (CORETX_MULTISWITCH != 0));
inline constexpr bool bluetooth = CORETX_BLUETOOTH != 0;
inline constexpr bool tankmix = CORETX_MODUL_TANKMIX != 0;
inline constexpr bool storage_converter = CORETX_STORAGE_CONVERTER != 0;
inline constexpr bool i6s = CORETX_I6S != 0;
#if defined(CORETX_X9E) && CORETX_X9E
inline constexpr bool x9e = true;
#else
inline constexpr bool x9e = false;
#endif
#if defined(CORETX_T12) && CORETX_T12
inline constexpr bool t12 = true;
#else
inline constexpr bool t12 = false;
#endif
#if defined(CORETX_POCKET) && CORETX_POCKET
inline constexpr bool pocket = true;
#else
inline constexpr bool pocket = false;
#endif
#if (defined(CORETX_X9E) && CORETX_X9E) || (defined(CORETX_T12) && CORETX_T12) || \
    (defined(CORETX_POCKET) && CORETX_POCKET)
#define CORETX_HAS_OUTPUT_NAMES 1
#else
#define CORETX_HAS_OUTPUT_NAMES 0
#endif
inline constexpr bool output_names = CORETX_HAS_OUTPUT_NAMES != 0;
#if defined(CORETX_SD_STORAGE) && CORETX_SD_STORAGE
inline constexpr bool sd_storage = true;
#else
inline constexpr bool sd_storage = false;
#endif
inline constexpr bool extended_inputs = CORETX_EXTENDED_INPUTS != 0;
inline constexpr bool secure_ui = CORETX_SECURE_UI != 0;
inline constexpr bool i2c_fast_mode = CORETX_I2C_FAST_MODE != 0;
inline constexpr bool full_model_scan_on_startup = CORETX_FULL_MODEL_SCAN_ON_STARTUP != 0;
#if defined(CORETX_MINIMAL_SENDER_UI) && CORETX_MINIMAL_SENDER_UI
inline constexpr bool minimal_sender_ui = true;
#else
inline constexpr bool minimal_sender_ui = false;
#endif
#if defined(CORETX_I6_SWITCH_LABELS) && CORETX_I6_SWITCH_LABELS
inline constexpr bool i6_switch_labels = true;
#else
inline constexpr bool i6_switch_labels = false;
#endif
inline constexpr bool switch_labels = x9e || t12 || pocket || i6_switch_labels;
inline constexpr bool switch_label_text_editor = x9e || pocket;
inline constexpr bool crsf_cells = crsf && !minimal_sender_ui;
inline constexpr bool telemetry_dashboard = !minimal_sender_ui && (a7105 || crsf);
inline constexpr bool crsf_sensor_catalog = crsf_cells && CORETX_CRSF_FULL_SENSOR_CATALOG != 0;
inline constexpr bool crsf_basic_battery_details = crsf && telemetry_dashboard && !crsf_sensor_catalog;
#if defined(CORETX_SINGLE_MODEL_STORAGE) && CORETX_SINGLE_MODEL_STORAGE
inline constexpr bool single_model_storage = true;
#else
inline constexpr bool single_model_storage = false;
#endif
#if defined(CORETX_I6S_TOUCH_TRACE) && CORETX_I6S_TOUCH_TRACE
inline constexpr bool i6s_touch_trace = true;
#else
inline constexpr bool i6s_touch_trace = false;
#endif
#if defined(CORETX_MODEL_TRANSFER) && CORETX_MODEL_TRANSFER
inline constexpr bool model_transfer = true;
#else
inline constexpr bool model_transfer = false;
#endif
#if defined(CORETX_I6_UART_TRANSFER) && CORETX_I6_UART_TRANSFER
inline constexpr bool i6_uart_transfer = model_transfer;
#else
inline constexpr bool i6_uart_transfer = false;
#endif
inline constexpr bool usb_live_model = model_transfer && (x9e || t12 || pocket);
#if defined(CORETX_I6_SWD_SWITCHES) && CORETX_I6_SWD_SWITCHES
inline constexpr bool i6_swd_switches = true;
#else
inline constexpr bool i6_swd_switches = false;
#endif
#if defined(CORETX_RAW_SERIAL) && CORETX_RAW_SERIAL
inline constexpr bool raw_serial = true;
#else
inline constexpr bool raw_serial = false;
#endif
#if defined(CORETX_WEB_INPUT_HELP) && CORETX_WEB_INPUT_HELP
inline constexpr bool web_input_help = true;
#else
inline constexpr bool web_input_help = false;
#endif
#if defined(CORETX_ADC_COHERENT_SNAPSHOTS) && CORETX_ADC_COHERENT_SNAPSHOTS
inline constexpr bool coherent_adc_snapshots = true;
#else
inline constexpr bool coherent_adc_snapshots = false;
#endif
} // namespace coretx::firmware::features

// Tuning values set through CMake cache variables; see BUILDING.adoc.
namespace coretx::firmware::tuning {
inline constexpr std::uint32_t crsf_remote_timeout_ms = CORETX_CRSF_REMOTE_TIMEOUT_MS;
inline constexpr std::uint8_t crsf_remote_retries = CORETX_CRSF_REMOTE_RETRIES;
// IDs 0..crsf_parameter_ids-1 fit the CRSF tree tables; devices with higher IDs report a
// capacity error. Each ID costs five bytes of RAM, the cache one byte per byte.
inline constexpr std::uint16_t crsf_parameter_ids = CORETX_CRSF_PARAMETER_IDS;
inline constexpr std::uint32_t crsf_cache_bytes = CORETX_CRSF_CACHE_BYTES;
inline constexpr std::uint8_t i6s_touch_threshold = CORETX_I6S_TOUCH_THRESHOLD;
static_assert((crsf_remote_timeout_ms >= 100) && (crsf_remote_timeout_ms <= 10'000));
static_assert(crsf_remote_retries <= 50);
static_assert((crsf_parameter_ids >= 32) && (crsf_parameter_ids <= 256));
static_assert((crsf_cache_bytes >= 512) && (crsf_cache_bytes <= (features::x9e ? 62'296U : 4096U)));
static_assert((i6s_touch_threshold >= 10) && (i6s_touch_threshold <= 60));
} // namespace coretx::firmware::tuning
