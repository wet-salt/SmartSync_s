#pragma once

#include "lvgl.h"

LV_FONT_DECLARE(ui_font_source_han_20);
LV_FONT_DECLARE(ui_font_source_han_32);
LV_FONT_DECLARE(ui_font_source_han_40);

void ui_init(void);

void ui_set_state_idle(void);
void ui_set_state_navigating(void);
void ui_set_state_voice(void);
void ui_set_state_sos(void);

void ui_set_nav_info(const char* direction, const char* destination);
void ui_set_terminal_station(unsigned long station_no);
void ui_show_navigation_requesting(void);
void ui_show_nfc_detected(const char* masked_uid, bool online);
void ui_show_nfc_hardware_error(void);
void ui_show_navigation(const char* masked_name,
                        const char* instruction,
                        const char* direction,
                        const char* destination);
void ui_load_route(const int16_t* xy_pairs,
                   size_t point_count,
                   uint16_t source_width,
                   uint16_t source_height);
void ui_update_navigation_step(size_t step_index,
                               size_t step_count,
                               const char* instruction,
                               const char* direction,
                               const char* destination);
void ui_clear_route(void);
void ui_show_arrived(const char* destination);
void ui_show_sync_pending(size_t pending_count);
void ui_show_navigation_error(const char* error_code);
void ui_show_sos_sending(void);
void ui_show_sos_success(const char* report_id);
void ui_show_sos_queued(const char* request_id);
void ui_show_sos_error(const char* error_code);
void ui_set_asr_result(const char* text);
void ui_set_asr_partial(const char* text);

typedef void (*voice_start_fn)(void);
typedef void (*voice_stop_fn)(void);
typedef bool (*voice_is_rec_fn)(void);
typedef void (*sos_request_fn)(void);
typedef void (*reset_request_fn)(void);
typedef void (*sound_enabled_fn)(bool enabled);

void ui_set_voice_callbacks(voice_start_fn start_cb,
                            voice_stop_fn stop_cb,
                            voice_is_rec_fn is_rec_cb);
void ui_set_sos_callback(sos_request_fn sos_cb);
void ui_set_reset_callback(reset_request_fn reset_cb);
void ui_set_sound_callback(sound_enabled_fn sound_cb);
