#pragma once

#include "lvgl.h"
#include "network/map_model.h"

LV_FONT_DECLARE(ui_font_source_han_20);
LV_FONT_DECLARE(ui_font_source_han_32);
LV_FONT_DECLARE(ui_font_source_han_40);

// ── 初始化 ──────────────────────────────────────────────────
// 在此函数内完成所有屏幕和组件的初始化及样式设置。
void ui_init();

// ── 动态地图 ────────────────────────────────────────────────
// 用后端拉取的局部地图数据重建左侧地图（替换手绘地图）。
// 传入 version 为 0 / 空地图时可清除地图仅保留容器。
void ui_set_local_map(const BackendLocalMap& map);

// ── 状态切换 ────────────────────────────────────────────────
void ui_set_state_idle(void);
void ui_set_state_navigating(void);
void ui_set_state_voice(void);
void ui_set_state_sos(void);

// ── 数据更新接口 ─────────────────────────────────────────────
// 更新左侧地图导航路线与右侧导航信息（方向/目的地）
void ui_set_nav_info(const char* direction, const char* destination,
                     const char* guidance_cn = nullptr,
                     const char* guidance_en = nullptr);

// Set the patient shown in the footer for the current navigation session.
void ui_set_patient_info(const char* name_cn, const char* name_en);

// 更新语音界面对话框中显示的 ASR 识别结果文本
void ui_set_asr_result(const char* text);

// ── 语音功能回调注册 ─────────────────────────────────────────
// 由 main.cpp 在 setup() 中调用，将麦克风控制函数注入到 UI 按钮事件
typedef void     (*voice_start_fn)(void);
typedef void     (*voice_stop_fn)(void);
typedef bool     (*voice_is_rec_fn)(void);
void ui_set_voice_callbacks(voice_start_fn start_cb,
                             voice_stop_fn  stop_cb,
                             voice_is_rec_fn is_rec_cb);

// ── 扬声器播报回调注册 ───────────────────────────────────────
typedef void (*audio_prompt_fn)(const char* text);
void ui_set_audio_prompt_callback(audio_prompt_fn prompt_cb);

typedef uint8_t (*audio_volume_get_fn)(void);
typedef void    (*audio_volume_set_fn)(uint8_t percent);
typedef bool    (*audio_mute_toggle_fn)(void);
typedef bool    (*audio_is_muted_fn)(void);
void ui_set_audio_volume_callbacks(audio_volume_get_fn get_volume_cb,
                                   audio_volume_set_fn set_volume_cb,
                                   audio_mute_toggle_fn toggle_mute_cb,
                                   audio_is_muted_fn is_muted_cb);
// 在切换到另一位刷卡用户的独立音量偏好后刷新页脚图标。
void ui_refresh_audio_state(void);
