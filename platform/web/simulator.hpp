// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstdint>

// Each module contains one sender profile. EEPROM contents survive sim_init().
extern "C" {
int sim_version();
void sim_init();
int sim_step(int elapsed_ms);
int sim_analog_count();
void sim_set_analog(int index, int raw);
void sim_set_switch(int index, int position);
// Two bits per digital extension input: 0 off, 1 two-position, 2 three-position.
int sim_digital_inputs();
const char* sim_hardware_state();
std::int32_t* sim_hardware_buffer();
int sim_hardware_apply(std::uint32_t token, int length);
const char* sim_hardware_error();
int sim_set_auxiliary(int index, int raw);
void sim_key(int key, int down);
void sim_trim(int button, int down);
// down < 0 cancels a stroke without recognizing a tap or swipe.
void sim_touch(int x, int y, int down);
std::uint8_t* sim_eeprom();
std::uint8_t* sim_model_buffer();
int sim_model_slot();
int sim_model_export();
int sim_model_import();
int sim_model_convert_i6(int to_sender, int target_version);
// The editor stages changes independently of the live transmitter model.
const char* sim_editor_state();
const char* sim_editor_snapshot();
const char* sim_editor_error();
int sim_editor_begin();
int sim_model_review();
int sim_editor_review(std::uint32_t token, std::uint32_t stamp);
int sim_editor_set(std::uint32_t token, int section, int row, int field, double value);
int sim_editor_action(std::uint32_t token, int section, int row, int action);
int sim_editor_apply(std::uint32_t token);
int sim_editor_discard(std::uint32_t token);
std::int32_t* sim_template_buffer();
int sim_template_capacity();
int sim_template_export();
int sim_template_load(std::uint32_t token, std::uint32_t stamp, int length);
std::uint32_t sim_revision();
int sim_busy();
int sim_status();
const std::uint8_t* sim_lcd();
const std::int16_t* sim_channels();
const char* sim_error();
int sim_output();
// Shared staging buffer for synchronous CRSF transfers, at most 64 bytes.
std::uint8_t* sim_crsf_buffer();
int sim_crsf_connect(int baudrate);
void sim_crsf_web_config(int enabled);
int sim_crsf_receive(int size);
int sim_crsf_transmit(int channels_due);
std::uint32_t sim_crsf_received_frames();
std::uint32_t sim_crsf_receive_errors();
// Text metadata is a snapshot identified by a token; submissions reject stale fields.
std::uint32_t sim_text_token();
const char* sim_text_label();
const char* sim_text_value();
const char* sim_text_characters();
int sim_text_limit();
char* sim_text_buffer();
int sim_text_submit(std::uint32_t token, int size);
const char* sim_text_error();
std::uint32_t sim_input_token();
int sim_input_kind();
const char* sim_input_label();
const char* sim_value_unit();
double sim_value_current();
double sim_value_minimum();
double sim_value_maximum();
double sim_value_step();
int sim_value_decimals();
int sim_value_option_count();
const char* sim_value_option_label(int index);
double sim_value_option_value(int index);
int sim_value_submit(std::uint32_t token, double value);
}
