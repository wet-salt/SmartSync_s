#include "ui.h"
#include <stdio.h>
#include <time.h>
#include <string.h>
#include <esp_heap_caps.h>   // heap_caps_malloc / MALLOC_CAP_SPIRAM

/*********************
 * DEFINES
 *********************/
#define COLOR_BG_MAIN           lv_color_hex(0xEBF5FF)
#define COLOR_TEXT_NAVY         lv_color_hex(0x1A4F8B)
#define COLOR_WHITE             lv_color_hex(0xFFFFFF)
#define COLOR_BLACK             lv_color_hex(0x000000)
#define COLOR_RED               lv_color_hex(0xCC0000)

#define COLOR_TILE_WASHROOM     lv_color_hex(0xD9F1FF)
#define COLOR_TILE_REGISTRATION lv_color_hex(0x5B9BD5)
#define COLOR_TILE_EXAM         lv_color_hex(0xA9D1F7)
#define COLOR_TILE_WAITING      lv_color_hex(0xFFFFFF)
#define COLOR_TILE_DEPT         lv_color_hex(0x3D85C6)
#define COLOR_TILE_SOS          lv_color_hex(0x2D64A8)

#define MAP_GRAY                lv_color_hex(0x808080)

#define ARROW_YELLOW            lv_color_hex(0xFFC000)

/**********************
 * STATIC VARIABLES
 **********************/
static lv_obj_t * scr_common = nullptr;
static lv_obj_t * cont_right_idle = nullptr;
static lv_obj_t * cont_right_nav = nullptr;
static lv_obj_t * cont_right_voice = nullptr;
static lv_obj_t * cont_right_sos = nullptr;

static lv_obj_t * lbl_time_header = nullptr;
static lv_obj_t * lbl_status_text = nullptr;
static lv_obj_t * btn_stop = nullptr;
static lv_obj_t * map_route_line = nullptr;
static lv_obj_t * map_route_head = nullptr;
static lv_obj_t * nav_arrow_canvas = nullptr;
static bool voice_demo_waiting = false;
static int voice_demo_step = 0;
static lv_point_precise_t route_default_line_pts[] = { {275, 395}, {275, 240}, {560, 240} };
static lv_point_precise_t route_default_head_pts[] = { {530, 210}, {570, 240}, {530, 270} };
static lv_point_precise_t route_washroom_line_pts[] = { {275, 395}, {275, 240}, {130, 240}, {130, 200} };
static lv_point_precise_t route_washroom_head_pts[] = { {100, 225}, {130, 185}, {160, 225} };

// footer 固定按钮：复位常驻中下，语音按钮识别用户后出现，紧急求助常驻右下
static lv_obj_t * btn_reset_footer = nullptr;
static lv_obj_t * btn_voice_footer = nullptr;
static lv_obj_t * lbl_voice_footer = nullptr;

// 导航大箭头 canvas 缓冲区（PSRAM 分配，持久存在）
// 分辨率 360×180，RGB565 = 360*180*2 = 129600 字节
#define NAV_ARROW_W 360
#define NAV_ARROW_H 180
static uint8_t * _s_arrow_buf = nullptr;

// 导航界面专用控件
static lv_obj_t * lbl_nav_direction = nullptr;  // 导航方向标签（如"请向右走"）
static lv_obj_t * lbl_nav_destination = nullptr; // 目的地标签（如"目的地：心电图室"）

// 语音界面专用控件
static lv_obj_t * lbl_asr_result = nullptr;   // 对话框中显示 ASR 文本
static lv_obj_t * lbl_rec_hint = nullptr;     // 录音状态提示（录音中.../识别中...）
static lv_obj_t * btn_voice_toggle = nullptr; // 「开始/停止录音」切换按钮
static lv_obj_t * lbl_voice_btn = nullptr;    // 按钮文字标签
static lv_obj_t * voice_wave = nullptr;       // 板端轻量波形提示

// 麦克风控制回调（由 main.cpp 注入）
static voice_start_fn   _voice_start_cb  = nullptr;
static voice_stop_fn    _voice_stop_cb   = nullptr;
static voice_is_rec_fn  _voice_is_rec_cb = nullptr;

typedef enum {
    UI_STATE_IDLE = 0,
    UI_STATE_NAVIGATING,
    UI_STATE_VOICE,
    UI_STATE_SOS,
} ui_state_t;

static ui_state_t _ui_state = UI_STATE_IDLE;
static bool _user_identified = false;
static bool _ui_english = false;
static char _nav_direction_cn[32] = "向右";
static char _nav_destination_cn[64] = "心电图室";

static void ui_go_default_navigation(void) {
    ui_set_nav_info("向右", "心电图室");
    ui_set_state_navigating();
}

static void ui_draw_nav_arrow(bool forward) {
    if (!nav_arrow_canvas || !_s_arrow_buf) return;

    lv_canvas_fill_bg(nav_arrow_canvas, COLOR_WHITE, LV_OPA_COVER);

    lv_layer_t layer;
    lv_canvas_init_layer(nav_arrow_canvas, &layer);

    lv_draw_rect_dsc_t rdsc;
    lv_draw_rect_dsc_init(&rdsc);
    rdsc.bg_color = ARROW_YELLOW;
    rdsc.bg_opa = LV_OPA_COVER;
    rdsc.radius = 0;
    rdsc.border_width = 0;

    lv_draw_triangle_dsc_t tdsc;
    lv_draw_triangle_dsc_init(&tdsc);
    tdsc.bg_color = ARROW_YELLOW;
    tdsc.bg_opa = LV_OPA_COVER;

    if (forward) {
        lv_area_t shaft = {150, 70, 209, 179};
        lv_draw_rect(&layer, &rdsc, &shaft);
        tdsc.p[0].x = 180; tdsc.p[0].y = 0;
        tdsc.p[1].x = 270; tdsc.p[1].y = 90;
        tdsc.p[2].x = 90;  tdsc.p[2].y = 90;
    } else {
        lv_area_t shaft = {0, 60, 259, 119};
        lv_draw_rect(&layer, &rdsc, &shaft);
        tdsc.p[0].x = 260; tdsc.p[0].y = 0;
        tdsc.p[1].x = 360; tdsc.p[1].y = 90;
        tdsc.p[2].x = 260; tdsc.p[2].y = 180;
    }

    lv_draw_triangle(&layer, &tdsc);
    lv_canvas_finish_layer(nav_arrow_canvas, &layer);
    lv_obj_invalidate(nav_arrow_canvas);
}

static void ui_set_map_route(bool washroom) {
    if (map_route_line) {
        lv_line_set_points(map_route_line,
                           washroom ? route_washroom_line_pts : route_default_line_pts,
                           washroom ? 4 : 3);
    }
    if (map_route_head) {
        lv_line_set_points(map_route_head,
                           washroom ? route_washroom_head_pts : route_default_head_pts,
                           3);
    }
}
static void ui_set_footer_voice_text(const char* text) {
    if (lbl_voice_footer && text) {
        lv_label_set_text(lbl_voice_footer, text);
    }
}

static const char* ui_txt(const char* cn, const char* en);

static void ui_set_voice_recording_visual(bool recording) {
    if (!voice_wave) return;
    lv_obj_set_style_bg_color(voice_wave,
                              recording ? lv_color_hex(0x3EB5D8) : lv_color_hex(0xBBDFF0),
                              0);
    lv_obj_set_style_bg_opa(voice_wave, recording ? LV_OPA_80 : LV_OPA_40, 0);
}

static void ui_reset_voice_demo(void) {
    voice_demo_waiting = false;
    voice_demo_step = 0;
}

static void ui_advance_voice_demo(void) {
    if (_ui_state != UI_STATE_VOICE || !voice_demo_waiting) return;

    if (voice_demo_step == 1) {
        if (lbl_rec_hint) lv_label_set_text(lbl_rec_hint, ui_txt("识别完成", "Recognition complete"));
        if (lbl_asr_result) lv_label_set_text(lbl_asr_result, ui_txt("我想先去厕所，你来帮我规划路线。", "I want to go to the restroom first. Please plan a route for me."));
        voice_demo_step = 2;
    } else if (voice_demo_step == 2) {
        if (lbl_rec_hint) lv_label_set_text(lbl_rec_hint, ui_txt("路线规划中……", "Planning route..."));
        if (lbl_asr_result) lv_label_set_text(lbl_asr_result, ui_txt("正在为您规划去洗手间的路线", "Planning a route to the restroom"));
        voice_demo_step = 3;
    } else {
        ui_reset_voice_demo();
        ui_set_nav_info("向前", "洗手间");
        ui_set_state_navigating();
    }
}

static void ui_start_voice_demo_route(void) {
    voice_demo_waiting = true;
    voice_demo_step = 1;
}
static void ui_update_beijing_time(lv_timer_t * timer) {
    (void)timer;
    if (!lbl_time_header) return;

    time_t now = time(nullptr);
    if (now < 1700000000) {
        return;
    }

    now += 8 * 3600;
    struct tm tm_now;
    gmtime_r(&now, &tm_now);

    char buf[40];
    if (_ui_english) {
        snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d",
                 tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
                 tm_now.tm_hour, tm_now.tm_min);
    } else {
        snprintf(buf, sizeof(buf), "%d年%d月%d日 %02d:%02d",
                 tm_now.tm_year + 1900, tm_now.tm_mon + 1, tm_now.tm_mday,
                 tm_now.tm_hour, tm_now.tm_min);
    }
    lv_label_set_text(lbl_time_header, buf);
}


static const char* ui_txt(const char* cn, const char* en) {
    return _ui_english ? en : cn;
}

static const char* ui_dest_text(const char* destination) {
    if (!_ui_english || !destination) return destination;
    if (strcmp(destination, "心电图室") == 0) return "ECG Room";
    if (strcmp(destination, "洗手间") == 0) return "Restroom";
    if (strcmp(destination, "内科诊室") == 0) return "Internal Medicine";
    if (strcmp(destination, "DEPT_INTERNAL") == 0) return "Internal Medicine";
    return destination;
}

static const char* ui_dir_text(const char* direction) {
    if (!_ui_english || !direction) return direction;
    if (strcmp(direction, "向右") == 0) return "turn right";
    if (strcmp(direction, "向前") == 0) return "go straight";
    if (strcmp(direction, "向左") == 0) return "turn left";
    if (strcmp(direction, "向后") == 0) return "turn around";
    return direction;
}

static void ui_translate_label_tree(lv_obj_t * obj) {
    if (!obj) return;
    uint32_t child_count = lv_obj_get_child_count(obj);
    for (uint32_t i = 0; i < child_count; ++i) {
        lv_obj_t * child = lv_obj_get_child(obj, i);
        if (lv_obj_check_type(child, &lv_label_class)) {
            const char* text = lv_label_get_text(child);
            if (_ui_english) {
            if (strcmp(text, "子站 no.12") == 0) lv_label_set_text(child, "Station no.12");
            else if (strcmp(text, "洗手间") == 0) lv_label_set_text(child, "Restroom");
            else if (strcmp(text, "登记|报告\n收费|打印") == 0) lv_label_set_text(child, "Check-in|Report\nPayment|Print");
            else if (strcmp(text, "总检室") == 0) lv_label_set_text(child, "General Exam");
            else if (strcmp(text, "候诊区") == 0) lv_label_set_text(child, "Waiting Area");
            else if (strcmp(text, "B2口腔") == 0) lv_label_set_text(child, "B2 Dental");
            else if (strcmp(text, "B5B超") == 0) lv_label_set_text(child, "B5 Ultrasound");
            else if (strcmp(text, "AI 语音咨询") == 0) lv_label_set_text(child, "AI Voice Consultation");
            else if (strcmp(text, "点击下方按钮开始") == 0) lv_label_set_text(child, "Tap the button below to start");
            else if (strcmp(text, "识别结果将显示在这里……") == 0) lv_label_set_text(child, "Recognition result will appear here...");
            else if (strcmp(text, "紧急求助已发起") == 0) lv_label_set_text(child, "Emergency Help Sent");
            else if (strcmp(text, "请保持在当前位置，工作人员正在赶来。") == 0) lv_label_set_text(child, "Please stay here. Staff are on the way.");
            else if (strcmp(text, "已通知护士站与导诊台\n当前位置：子站 no.12 附近") == 0) lv_label_set_text(child, "Nurse station and guide desk notified\nCurrent location: near Station no.12");
            else if (strcmp(text, "您所在位置") == 0) lv_label_set_text(child, "Your Location");
            else if (strcmp(text, "待机中……") == 0) lv_label_set_text(child, "Standby...");
            else if (strcmp(text, "复位") == 0) lv_label_set_text(child, "Reset");
            else if (strcmp(text, "语音咨询") == 0) lv_label_set_text(child, "Voice");
            else if (strcmp(text, "紧急求助") == 0) lv_label_set_text(child, "Emergency");
            else if (strcmp(text, "请向右走") == 0) lv_label_set_text(child, "Please turn right");
            else if (strcmp(text, "请向前走") == 0) lv_label_set_text(child, "Please go straight");
            else if (strcmp(text, "目的地：心电图室") == 0) lv_label_set_text(child, "Destination: ECG Room");
            else if (strcmp(text, "目的地：洗手间") == 0) lv_label_set_text(child, "Destination: Restroom");
            else if (strcmp(text, "录音中……") == 0) lv_label_set_text(child, "Recording...");
            else if (strcmp(text, "正在聆听，请说话……") == 0) lv_label_set_text(child, "Listening, please speak...");
            else if (strcmp(text, "停止识别") == 0) lv_label_set_text(child, "Stop Recognition");
            else if (strcmp(text, "识别中……") == 0) lv_label_set_text(child, "Recognizing...");
            else if (strcmp(text, "重新录音") == 0) lv_label_set_text(child, "Record Again");
            else if (strcmp(text, "正在识别") == 0) lv_label_set_text(child, "Recognizing");
            else if (strcmp(text, "正在识别，请稍候……") == 0) lv_label_set_text(child, "Recognizing, please wait...");
            else if (strcmp(text, "识别完成") == 0) lv_label_set_text(child, "Recognition complete");
            else if (strcmp(text, "我想先去厕所，你来帮我规划路线。") == 0) lv_label_set_text(child, "I want to go to the restroom first. Please plan a route for me.");
            else if (strcmp(text, "路线规划中……") == 0) lv_label_set_text(child, "Planning route...");
            else if (strcmp(text, "正在为您规划去洗手间的路线") == 0) lv_label_set_text(child, "Planning a route to the restroom");
            else if (strcmp(text, "已识别用户：张**") == 0) lv_label_set_text(child, "User identified: Zhang**");
            else if (strcmp(text, "紧急求助中") == 0) lv_label_set_text(child, "Emergency in progress");
            } else {
            if (strcmp(text, "Station no.12") == 0) lv_label_set_text(child, "子站 no.12");
            else if (strcmp(text, "Restroom") == 0) lv_label_set_text(child, "洗手间");
            else if (strcmp(text, "Check-in|Report\nPayment|Print") == 0) lv_label_set_text(child, "登记|报告\n收费|打印");
            else if (strcmp(text, "General Exam") == 0) lv_label_set_text(child, "总检室");
            else if (strcmp(text, "Waiting Area") == 0) lv_label_set_text(child, "候诊区");
            else if (strcmp(text, "B2 Dental") == 0) lv_label_set_text(child, "B2口腔");
            else if (strcmp(text, "B5 Ultrasound") == 0) lv_label_set_text(child, "B5B超");
            else if (strcmp(text, "AI Voice Consultation") == 0) lv_label_set_text(child, "AI 语音咨询");
            else if (strcmp(text, "Tap the button below to start") == 0) lv_label_set_text(child, "点击下方按钮开始");
            else if (strcmp(text, "Recognition result will appear here...") == 0) lv_label_set_text(child, "识别结果将显示在这里……");
            else if (strcmp(text, "Emergency Help Sent") == 0) lv_label_set_text(child, "紧急求助已发起");
            else if (strcmp(text, "Please stay here. Staff are on the way.") == 0) lv_label_set_text(child, "请保持在当前位置，工作人员正在赶来。");
            else if (strcmp(text, "Nurse station and guide desk notified\nCurrent location: near Station no.12") == 0) lv_label_set_text(child, "已通知护士站与导诊台\n当前位置：子站 no.12 附近");
            else if (strcmp(text, "Your Location") == 0) lv_label_set_text(child, "您所在位置");
            else if (strcmp(text, "Standby...") == 0) lv_label_set_text(child, "待机中……");
            else if (strcmp(text, "Reset") == 0) lv_label_set_text(child, "复位");
            else if (strcmp(text, "Voice") == 0) lv_label_set_text(child, "语音咨询");
            else if (strcmp(text, "Emergency") == 0) lv_label_set_text(child, "紧急求助");
            else if (strcmp(text, "Recording...") == 0) lv_label_set_text(child, "录音中……");
            else if (strcmp(text, "Listening, please speak...") == 0) lv_label_set_text(child, "正在聆听，请说话……");
            else if (strcmp(text, "Stop Recognition") == 0) lv_label_set_text(child, "停止识别");
            else if (strcmp(text, "Recognizing...") == 0) lv_label_set_text(child, "识别中……");
            else if (strcmp(text, "Record Again") == 0) lv_label_set_text(child, "重新录音");
            else if (strcmp(text, "Recognizing") == 0) lv_label_set_text(child, "正在识别");
            else if (strcmp(text, "Recognizing, please wait...") == 0) lv_label_set_text(child, "正在识别，请稍候……");
            else if (strcmp(text, "Recognition complete") == 0) lv_label_set_text(child, "识别完成");
            else if (strcmp(text, "I want to go to the restroom first. Please plan a route for me.") == 0) lv_label_set_text(child, "我想先去厕所，你来帮我规划路线。");
            else if (strcmp(text, "Planning route...") == 0) lv_label_set_text(child, "路线规划中……");
            else if (strcmp(text, "Planning a route to the restroom") == 0) lv_label_set_text(child, "正在为您规划去洗手间的路线");
            else if (strcmp(text, "User identified: Zhang**") == 0) lv_label_set_text(child, "已识别用户：张**");
            else if (strcmp(text, "Emergency in progress") == 0) lv_label_set_text(child, "紧急求助中");
            }
        }
        ui_translate_label_tree(child);
    }
}

static void ui_event_btn_translate(lv_event_t * e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;

    const ui_state_t current_state = _ui_state;
    const bool user_identified = _user_identified;
    const bool demo_waiting = voice_demo_waiting;
    const int demo_step = voice_demo_step;

    _ui_english = !_ui_english;

    if (current_state == UI_STATE_IDLE) {
        ui_set_state_idle();
    } else if (current_state == UI_STATE_NAVIGATING) {
        ui_set_nav_info(_nav_direction_cn, _nav_destination_cn);
        ui_set_state_navigating();
    } else if (current_state == UI_STATE_SOS) {
        _user_identified = user_identified;
        ui_set_state_sos();
    } else if (current_state == UI_STATE_VOICE) {
        ui_set_state_voice();
        voice_demo_waiting = demo_waiting;
        voice_demo_step = demo_step;
        if (!demo_waiting) {
            if (lbl_rec_hint) lv_label_set_text(lbl_rec_hint, ui_txt("录音中……", "Recording..."));
            if (lbl_voice_btn) lv_label_set_text(lbl_voice_btn, ui_txt("停止识别", "Stop Recognition"));
            ui_set_footer_voice_text(ui_txt("停止识别", "Stop"));
            if (lbl_asr_result) lv_label_set_text(lbl_asr_result, ui_txt("正在聆听，请说话……", "Listening, please speak..."));
        } else if (demo_step == 1) {
            if (lbl_rec_hint) lv_label_set_text(lbl_rec_hint, ui_txt("识别中……", "Recognizing..."));
            if (lbl_voice_btn) lv_label_set_text(lbl_voice_btn, ui_txt("重新录音", "Record Again"));
            ui_set_footer_voice_text(ui_txt("正在识别", "Recognizing"));
            if (lbl_asr_result) lv_label_set_text(lbl_asr_result, ui_txt("正在识别，请稍候……", "Recognizing, please wait..."));
        } else if (demo_step == 2) {
            if (lbl_rec_hint) lv_label_set_text(lbl_rec_hint, ui_txt("识别完成", "Recognition complete"));
            if (lbl_asr_result) lv_label_set_text(lbl_asr_result, ui_txt("我想先去厕所，你来帮我规划路线。", "I want to go to the restroom first. Please plan a route for me."));
        } else {
            if (lbl_rec_hint) lv_label_set_text(lbl_rec_hint, ui_txt("路线规划中……", "Planning route..."));
            if (lbl_asr_result) lv_label_set_text(lbl_asr_result, ui_txt("正在为您规划去洗手间的路线", "Planning a route to the restroom"));
        }
    }
    ui_translate_label_tree(lv_screen_active());
    ui_update_beijing_time(nullptr);
}

/**********************
 * EVENT HANDLERS
 **********************/
static void ui_event_btn_voice_toggle(lv_event_t * e);

static void ui_event_btn_stop(lv_event_t * e) {
    if(lv_event_get_code(e) == LV_EVENT_CLICKED) {
        ui_reset_voice_demo();
        ui_set_state_idle();
    }
}

static void ui_event_btn_sos(lv_event_t * e) {
    if(lv_event_get_code(e) == LV_EVENT_CLICKED) {
        printf("[SOS] 紧急求助按钮被点击\n");
        ui_set_state_sos();
    }
}

static void ui_event_sim_nfc(lv_event_t * e) {
    if(lv_event_get_code(e) == LV_EVENT_CLICKED) {
        if (_ui_state == UI_STATE_IDLE) {
            ui_go_default_navigation();
        } else if (_ui_state == UI_STATE_VOICE) {
            ui_advance_voice_demo();
        }
    }
}

// 「语音咨询」入口按钮 —— 切换到语音界面并自动开始录音
static void ui_event_btn_voice(lv_event_t * e) {
    if(lv_event_get_code(e) == LV_EVENT_CLICKED) {
        if (_ui_state == UI_STATE_VOICE) {
            if (voice_demo_waiting) {
                ui_advance_voice_demo();
            } else {
                ui_event_btn_voice_toggle(e);
            }
            return;
        }
        if (_ui_state != UI_STATE_NAVIGATING) {
            return;
        }

        ui_set_state_voice();
        // 进入语音界面后自动开始录音
        ui_reset_voice_demo();
        if (_voice_start_cb) _voice_start_cb();
        if (lbl_rec_hint) lv_label_set_text(lbl_rec_hint, ui_txt("录音中……", "Recording..."));
        if (lbl_voice_btn) lv_label_set_text(lbl_voice_btn, ui_txt("停止识别", "Stop Recognition"));
        ui_set_footer_voice_text(ui_txt("停止识别", "Stop"));
        ui_set_voice_recording_visual(true);
        if (lbl_asr_result) lv_label_set_text(lbl_asr_result, ui_txt("正在聆听，请说话……", "Listening, please speak..."));
    }
}

// 「停止识别/开始录音」切换按钮（在语音界面中）
static void ui_event_btn_voice_toggle(lv_event_t * e) {
    if(lv_event_get_code(e) != LV_EVENT_CLICKED) return;

    bool is_rec = _voice_is_rec_cb ? _voice_is_rec_cb() : false;
    if (is_rec) {
        // 当前正在录音 → 停止并触发识别
        if (_voice_stop_cb) _voice_stop_cb();
        if (lbl_rec_hint) lv_label_set_text(lbl_rec_hint, ui_txt("识别中……", "Recognizing..."));
        if (lbl_voice_btn) lv_label_set_text(lbl_voice_btn, ui_txt("重新录音", "Record Again"));
        ui_set_footer_voice_text(ui_txt("正在识别", "Recognizing"));
        ui_set_voice_recording_visual(false);
        if (lbl_asr_result) lv_label_set_text(lbl_asr_result, ui_txt("正在识别，请稍候……", "Recognizing, please wait..."));
        ui_start_voice_demo_route();
    } else {
        if (voice_demo_waiting) {
            ui_advance_voice_demo();
            return;
        }
        // 当前未在录音 → 开始新一轮录音
        ui_reset_voice_demo();
        if (_voice_start_cb) _voice_start_cb();
        if (lbl_rec_hint) lv_label_set_text(lbl_rec_hint, ui_txt("录音中……", "Recording..."));
        if (lbl_voice_btn) lv_label_set_text(lbl_voice_btn, ui_txt("停止识别", "Stop Recognition"));
        ui_set_footer_voice_text(ui_txt("停止识别", "Stop"));
        ui_set_voice_recording_visual(true);
        if (lbl_asr_result) lv_label_set_text(lbl_asr_result, ui_txt("正在聆听，请说话……", "Listening, please speak..."));
    }
}

/**********************
 * COMPONENT BUILDERS
 **********************/

static void create_header(lv_obj_t * parent) {
    lv_obj_t * header = lv_obj_create(parent);
    lv_obj_set_size(header, LV_PCT(100), 60);
    lv_obj_set_style_bg_opa(header, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(header, 0, 0);
    lv_obj_set_style_pad_all(header, 0, 0);
    lv_obj_set_style_pad_hor(header, 20, 0);
    
    lv_obj_set_layout(header, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lbl_time_header = lv_label_create(header);
    lv_label_set_text(lbl_time_header, "2026年6月10日 21:40");
    lv_obj_set_style_text_color(lbl_time_header, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_text_font(lbl_time_header, &ui_font_source_han_32, 0);

    lv_obj_t * lbl_terminal = lv_label_create(header);
    lv_label_set_text(lbl_terminal, "子站 no.12");
    lv_obj_set_style_text_color(lbl_terminal, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_text_font(lbl_terminal, &ui_font_source_han_32, 0);
}

static lv_obj_t* create_map_room(lv_obj_t * parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h, lv_color_t color, const char* name, const lv_font_t* font) {
    lv_obj_t * room = lv_obj_create(parent);
    lv_obj_set_pos(room, x, y);
    lv_obj_set_size(room, w, h);
    lv_obj_set_style_bg_color(room, color, 0);
    lv_obj_set_style_border_width(room, 0, 0);
    lv_obj_set_style_radius(room, 20, 0);
    lv_obj_set_style_shadow_width(room, 20, 0);
    lv_obj_set_style_shadow_opa(room, LV_OPA_10, 0);
    lv_obj_set_style_shadow_offset_y(room, 5, 0);
    lv_obj_set_style_pad_all(room, 15, 0);

    lv_obj_t * lbl = lv_label_create(room);
    lv_label_set_text(lbl, name);
    lv_obj_set_style_text_color(lbl, (lv_color_brightness(color) > 128) ? COLOR_TEXT_NAVY : COLOR_WHITE, 0);
    lv_obj_set_style_text_font(lbl, font, 0);
    lv_obj_align(lbl, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    
    return room;
}

static void create_left_map(lv_obj_t * parent) {
    lv_obj_t * map_cont = lv_obj_create(parent);
    lv_obj_set_size(map_cont, 0, LV_PCT(100));
    lv_obj_set_flex_grow(map_cont, 1);
    lv_obj_set_style_bg_opa(map_cont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(map_cont, 0, 0);
    lv_obj_set_style_pad_all(map_cont, 0, 0);
    lv_obj_add_flag(map_cont, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(map_cont, ui_event_sim_nfc, LV_EVENT_CLICKED, NULL);

    create_map_room(map_cont, 0, 0, 260, 200, COLOR_TILE_WASHROOM, "洗手间", &ui_font_source_han_20);
    create_map_room(map_cont, 440, 0, 160, 200, COLOR_TILE_REGISTRATION, "登记|报告\n收费|打印", &ui_font_source_han_20);
    create_map_room(map_cont, 0, 380, 260, 220, COLOR_TILE_EXAM, "总检室", &ui_font_source_han_20);

    lv_obj_t * waiting = create_map_room(map_cont, 260, 380, 180, 220, COLOR_TILE_WAITING, "候诊区", &ui_font_source_han_20);
    lv_obj_set_style_border_width(waiting, 2, 0);
    lv_obj_set_style_border_color(waiting, COLOR_TILE_REGISTRATION, 0);

    create_map_room(map_cont, 440, 380, 160, 105, COLOR_TILE_DEPT, "B2口腔", &ui_font_source_han_20);
    create_map_room(map_cont, 440, 495, 160, 105, COLOR_TILE_DEPT, "B5B超", &ui_font_source_han_20);

    // 当前位置标记：圆形红点
    lv_obj_t * loc_marker = lv_obj_create(map_cont);
    lv_obj_set_size(loc_marker, 22, 22);
    lv_obj_set_style_radius(loc_marker, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(loc_marker, COLOR_RED, 0);
    lv_obj_set_style_bg_opa(loc_marker, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(loc_marker, 3, 0);
    lv_obj_set_style_border_color(loc_marker, COLOR_WHITE, 0);
    lv_obj_set_style_shadow_width(loc_marker, 12, 0);
    lv_obj_set_style_shadow_color(loc_marker, COLOR_RED, 0);
    lv_obj_set_style_shadow_opa(loc_marker, LV_OPA_50, 0);
    lv_obj_set_style_pad_all(loc_marker, 0, 0);
    lv_obj_set_pos(loc_marker, 265, 385);

    // Route line (hidden by default)
    map_route_line = lv_line_create(map_cont);
    lv_line_set_points(map_route_line, route_default_line_pts, 3);
    lv_obj_set_style_line_width(map_route_line, 12, 0);
    lv_obj_set_style_line_color(map_route_line, ARROW_YELLOW, 0);
    lv_obj_set_style_line_rounded(map_route_line, true, 0);
    lv_obj_set_style_line_dash_width(map_route_line, 20, 0);
    lv_obj_set_style_line_dash_gap(map_route_line, 10, 0);
    lv_obj_add_flag(map_route_line, LV_OBJ_FLAG_HIDDEN);

    // Route arrow head (hidden by default)
    map_route_head = lv_line_create(map_cont);
    lv_line_set_points(map_route_head, route_default_head_pts, 3);
    lv_obj_set_style_line_width(map_route_head, 12, 0);
    lv_obj_set_style_line_color(map_route_head, ARROW_YELLOW, 0);
    lv_obj_set_style_line_rounded(map_route_head, true, 0);
    lv_obj_add_flag(map_route_head, LV_OBJ_FLAG_HIDDEN);
}

static void create_right_idle(lv_obj_t * parent) {
    cont_right_idle = lv_obj_create(parent);
    lv_obj_set_size(cont_right_idle, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_border_width(cont_right_idle, 0, 0);
    lv_obj_set_style_bg_opa(cont_right_idle, LV_OPA_TRANSP, 0);
    lv_obj_add_flag(cont_right_idle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(cont_right_idle, ui_event_sim_nfc, LV_EVENT_CLICKED, NULL);
    // 待机态右侧白框不显示任何提示文字，等待 NFC 刷卡
}

static void create_right_nav(lv_obj_t * parent) {
    cont_right_nav = lv_obj_create(parent);
    lv_obj_set_size(cont_right_nav, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_border_width(cont_right_nav, 0, 0);
    lv_obj_set_style_bg_color(cont_right_nav, COLOR_WHITE, 0);
    lv_obj_set_style_pad_all(cont_right_nav, 0, 0);

    lv_obj_set_layout(cont_right_nav, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(cont_right_nav, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(cont_right_nav, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(cont_right_nav, 24, 0);

    // ── 大箭头：用 canvas 绘制实心块箭头 ──────────────────────
    // 申请 PSRAM 缓冲区（只申请一次，后续复用）
    if (!_s_arrow_buf) {
        _s_arrow_buf = (uint8_t*)heap_caps_malloc(
            NAV_ARROW_W * NAV_ARROW_H * 2,   // RGB565 = 2 bytes/pixel
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!_s_arrow_buf) {
            // PSRAM 不足时降级到内部堆
            _s_arrow_buf = (uint8_t*)malloc(
                NAV_ARROW_W * NAV_ARROW_H * 2);
        }
    }

    nav_arrow_canvas = lv_canvas_create(cont_right_nav);
    lv_obj_set_size(nav_arrow_canvas, NAV_ARROW_W, NAV_ARROW_H);
    lv_canvas_set_buffer(nav_arrow_canvas, _s_arrow_buf,
                         NAV_ARROW_W, NAV_ARROW_H,
                         LV_COLOR_FORMAT_RGB565);
    ui_draw_nav_arrow(false);



    // ── 「请向右走」—— 40px 粗体 ────────────────────────────
    lbl_nav_direction = lv_label_create(cont_right_nav);
    lv_label_set_text(lbl_nav_direction, ui_txt("请向右走", "Please turn right"));
    lv_obj_set_style_text_color(lbl_nav_direction, COLOR_BLACK, 0);
    lv_obj_set_style_text_font(lbl_nav_direction, &ui_font_source_han_40, 0);

    // ── 「目的地：心电图室」—— 20px ─────────────────────────
    lbl_nav_destination = lv_label_create(cont_right_nav);
    lv_label_set_text(lbl_nav_destination, ui_txt("目的地：心电图室", "Destination: ECG Room"));
    lv_obj_set_style_text_color(lbl_nav_destination, COLOR_BLACK, 0);
    lv_obj_set_style_text_font(lbl_nav_destination, &ui_font_source_han_20, 0);
}

static void create_right_voice(lv_obj_t * parent) {
    cont_right_voice = lv_obj_create(parent);
    lv_obj_set_size(cont_right_voice, LV_PCT(100), LV_PCT(100));
    lv_obj_add_flag(cont_right_voice, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(cont_right_voice, ui_event_sim_nfc, LV_EVENT_CLICKED, NULL);
    lv_obj_set_style_border_width(cont_right_voice, 0, 0);
    lv_obj_set_style_bg_opa(cont_right_voice, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_all(cont_right_voice, 20, 0);
    lv_obj_set_layout(cont_right_voice, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(cont_right_voice, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(cont_right_voice, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(cont_right_voice, 16, 0);

    // ── 标题行 ──
    lv_obj_t * lbl_title = lv_label_create(cont_right_voice);
    lv_label_set_text(lbl_title, ui_txt("AI 语音咨询", "AI Voice Consultation"));
    lv_obj_set_style_text_color(lbl_title, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_text_font(lbl_title, &ui_font_source_han_32, 0);

    // ── 录音状态提示 ──
    lbl_rec_hint = lv_label_create(cont_right_voice);
    lv_label_set_text(lbl_rec_hint, ui_txt("点击下方按钮开始", "Tap the button below to start"));
    lv_obj_set_style_text_color(lbl_rec_hint, MAP_GRAY, 0);
    lv_obj_set_style_text_font(lbl_rec_hint, &ui_font_source_han_20, 0);

    // ── 麦克风图标：收音头 + 网格线 + 支架 + 底座 ──
    lv_obj_t * mic_cont = lv_obj_create(cont_right_voice);
    lv_obj_set_size(mic_cont, 112, 132);
    lv_obj_set_style_bg_opa(mic_cont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(mic_cont, 0, 0);
    lv_obj_set_style_pad_all(mic_cont, 0, 0);

    lv_obj_t * mic_head = lv_obj_create(mic_cont);
    lv_obj_set_size(mic_head, 50, 76);
    lv_obj_set_align(mic_head, LV_ALIGN_TOP_MID);
    lv_obj_set_style_bg_color(mic_head, COLOR_TILE_SOS, 0);
    lv_obj_set_style_border_width(mic_head, 0, 0);
    lv_obj_set_style_radius(mic_head, 25, 0);
    lv_obj_set_style_shadow_width(mic_head, 16, 0);
    lv_obj_set_style_shadow_opa(mic_head, LV_OPA_20, 0);

    for (int i = 0; i < 4; ++i) {
        lv_obj_t * grille = lv_obj_create(mic_cont);
        lv_obj_set_size(grille, 26, 3);
        lv_obj_set_pos(grille, 43, 16 + i * 12);
        lv_obj_set_style_bg_color(grille, lv_color_hex(0xBBDFF0), 0);
        lv_obj_set_style_bg_opa(grille, LV_OPA_80, 0);
        lv_obj_set_style_border_width(grille, 0, 0);
        lv_obj_set_style_radius(grille, 2, 0);
        lv_obj_set_style_pad_all(grille, 0, 0);
    }

    lv_obj_t * mic_left = lv_obj_create(mic_cont);
    lv_obj_set_size(mic_left, 8, 44);
    lv_obj_set_pos(mic_left, 19, 45);
    lv_obj_set_style_bg_color(mic_left, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_border_width(mic_left, 0, 0);
    lv_obj_set_style_radius(mic_left, 4, 0);
    lv_obj_set_style_pad_all(mic_left, 0, 0);

    lv_obj_t * mic_right = lv_obj_create(mic_cont);
    lv_obj_set_size(mic_right, 8, 44);
    lv_obj_set_pos(mic_right, 85, 45);
    lv_obj_set_style_bg_color(mic_right, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_border_width(mic_right, 0, 0);
    lv_obj_set_style_radius(mic_right, 4, 0);
    lv_obj_set_style_pad_all(mic_right, 0, 0);

    lv_obj_t * mic_bottom_arc = lv_obj_create(mic_cont);
    lv_obj_set_size(mic_bottom_arc, 58, 8);
    lv_obj_set_pos(mic_bottom_arc, 27, 88);
    lv_obj_set_style_bg_color(mic_bottom_arc, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_border_width(mic_bottom_arc, 0, 0);
    lv_obj_set_style_radius(mic_bottom_arc, 4, 0);
    lv_obj_set_style_pad_all(mic_bottom_arc, 0, 0);

    lv_obj_t * mic_stand = lv_obj_create(mic_cont);
    lv_obj_set_size(mic_stand, 8, 27);
    lv_obj_set_pos(mic_stand, 52, 96);
    lv_obj_set_style_bg_color(mic_stand, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_radius(mic_stand, 4, 0);
    lv_obj_set_style_border_width(mic_stand, 0, 0);
    lv_obj_set_style_pad_all(mic_stand, 0, 0);

    lv_obj_t * mic_base = lv_obj_create(mic_cont);
    lv_obj_set_size(mic_base, 48, 10);
    lv_obj_set_pos(mic_base, 32, 122);
    lv_obj_set_style_bg_color(mic_base, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_border_width(mic_base, 0, 0);
    lv_obj_set_style_radius(mic_base, 5, 0);
    lv_obj_set_style_pad_all(mic_base, 0, 0);

    voice_wave = lv_obj_create(cont_right_voice);
    lv_obj_set_size(voice_wave, 180, 10);
    lv_obj_set_style_bg_color(voice_wave, lv_color_hex(0xBBDFF0), 0);
    lv_obj_set_style_bg_opa(voice_wave, LV_OPA_40, 0);
    lv_obj_set_style_border_width(voice_wave, 0, 0);
    lv_obj_set_style_radius(voice_wave, 5, 0);
    lv_obj_set_style_pad_all(voice_wave, 0, 0);

    // ── 「停止识别 / 重新录音」切换按钮 ──
    btn_voice_toggle = lv_btn_create(cont_right_voice);
    lv_obj_set_size(btn_voice_toggle, LV_PCT(85), 56);
    lv_obj_set_style_bg_color(btn_voice_toggle, COLOR_TILE_SOS, 0);
    lv_obj_set_style_radius(btn_voice_toggle, 28, 0);
    lv_obj_set_style_shadow_width(btn_voice_toggle, 16, 0);
    lv_obj_set_style_shadow_opa(btn_voice_toggle, LV_OPA_30, 0);
    lv_obj_add_event_cb(btn_voice_toggle, ui_event_btn_voice_toggle, LV_EVENT_CLICKED, NULL);

    lbl_voice_btn = lv_label_create(btn_voice_toggle);
    lv_label_set_text(lbl_voice_btn, ui_txt("停止识别", "Stop Recognition"));
    lv_obj_set_style_text_color(lbl_voice_btn, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(lbl_voice_btn, &ui_font_source_han_20, 0);
    lv_obj_set_align(lbl_voice_btn, LV_ALIGN_CENTER);

    // ── ASR 结果对话框 ──
    lv_obj_t * dialog = lv_obj_create(cont_right_voice);
    lv_obj_set_size(dialog, LV_PCT(95), LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(dialog, 100, 0);
    lv_obj_set_style_bg_color(dialog, lv_color_hex(0xF0F4FF), 0);
    lv_obj_set_style_radius(dialog, 16, 0);
    lv_obj_set_style_border_color(dialog, lv_color_hex(0xC9E4F5), 0);
    lv_obj_set_style_border_width(dialog, 2, 0);
    lv_obj_set_style_pad_all(dialog, 14, 0);

    lbl_asr_result = lv_label_create(dialog);
    lv_label_set_text(lbl_asr_result, ui_txt("识别结果将显示在这里……", "Recognition result will appear here..."));
    lv_obj_set_style_text_color(lbl_asr_result, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_text_font(lbl_asr_result, &ui_font_source_han_20, 0);
    lv_label_set_long_mode(lbl_asr_result, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(lbl_asr_result, LV_PCT(100));
}

static void create_right_sos(lv_obj_t * parent) {
    cont_right_sos = lv_obj_create(parent);
    lv_obj_set_size(cont_right_sos, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_border_width(cont_right_sos, 0, 0);
    lv_obj_set_style_bg_color(cont_right_sos, lv_color_hex(0xFFE6E6), 0);
    lv_obj_set_style_pad_all(cont_right_sos, 34, 0);
    lv_obj_set_layout(cont_right_sos, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(cont_right_sos, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(cont_right_sos, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(cont_right_sos, 20, 0);

    lv_obj_t * sos_icon = lv_obj_create(cont_right_sos);
    lv_obj_set_size(sos_icon, 132, 132);
    lv_obj_set_style_radius(sos_icon, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(sos_icon, lv_color_hex(0xB01C1C), 0);
    lv_obj_set_style_border_width(sos_icon, 0, 0);
    lv_obj_set_style_shadow_width(sos_icon, 24, 0);
    lv_obj_set_style_shadow_color(sos_icon, lv_color_hex(0xB01C1C), 0);
    lv_obj_set_style_shadow_opa(sos_icon, LV_OPA_20, 0);

    lv_obj_t * icon_label = lv_label_create(sos_icon);
    lv_label_set_text(icon_label, "!");
    lv_obj_set_style_text_color(icon_label, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(icon_label, &lv_font_montserrat_32, 0);
    lv_obj_center(icon_label);

    lv_obj_t * title = lv_label_create(cont_right_sos);
    lv_label_set_text(title, ui_txt("紧急求助已发起", "Emergency Help Sent"));
    lv_obj_set_style_text_color(title, lv_color_hex(0xB01C1C), 0);
    lv_obj_set_style_text_font(title, &ui_font_source_han_40, 0);

    lv_obj_t * subtitle = lv_label_create(cont_right_sos);
    lv_label_set_text(subtitle, ui_txt("请保持在当前位置，工作人员正在赶来。", "Please stay here. Staff are on the way."));
    lv_obj_set_style_text_color(subtitle, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_text_font(subtitle, &ui_font_source_han_20, 0);
    lv_label_set_long_mode(subtitle, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(subtitle, LV_PCT(88));
    lv_obj_set_style_text_align(subtitle, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t * card = lv_obj_create(cont_right_sos);
    lv_obj_set_size(card, LV_PCT(78), LV_SIZE_CONTENT);
    lv_obj_set_style_min_height(card, 92, 0);
    lv_obj_set_style_bg_color(card, COLOR_WHITE, 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_80, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(0xE6A0A0), 0);
    lv_obj_set_style_border_width(card, 2, 0);
    lv_obj_set_style_radius(card, 20, 0);
    lv_obj_set_style_pad_all(card, 20, 0);

    lv_obj_t * card_text = lv_label_create(card);
    lv_label_set_text(card_text, "已通知护士站与导诊台\n当前位置：子站 no.12 附近");
    lv_obj_set_style_text_color(card_text, lv_color_hex(0x8A1414), 0);
    lv_obj_set_style_text_font(card_text, &ui_font_source_han_20, 0);
    lv_obj_set_style_text_align(card_text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(card_text);
}

static lv_obj_t* create_status_row(lv_obj_t * parent, const char* text) {
    lv_obj_t * row = lv_obj_create(parent);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row, 0, 0);
    lv_obj_set_style_pad_all(row, 0, 0);
    
    lv_obj_set_layout(row, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t * dot = lv_obj_create(row);
    lv_obj_set_size(dot, 16, 16);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, COLOR_RED, 0);
    lv_obj_set_style_border_width(dot, 0, 0);
    lv_obj_set_style_margin_right(dot, 10, 0);

    lv_obj_t * lbl = lv_label_create(row);
    lv_label_set_text(lbl, text);
    lv_obj_set_style_text_color(lbl, COLOR_BLACK, 0);
    lv_obj_set_style_text_font(lbl, &ui_font_source_han_20, 0);

    return lbl;
}

static void create_footer(lv_obj_t * parent) {
    lv_obj_t * footer = lv_obj_create(parent);
    lv_obj_set_size(footer, LV_PCT(100), 100);
    lv_obj_set_style_bg_color(footer, COLOR_BG_MAIN, 0);
    lv_obj_set_style_border_width(footer, 0, 0);
    lv_obj_set_style_pad_all(footer, 0, 0);
    lv_obj_set_style_pad_hor(footer, 32, 0);

    static lv_coord_t footer_cols[] = { LV_GRID_FR(1), 72, 260, 260, 260, LV_GRID_TEMPLATE_LAST };
    static lv_coord_t footer_rows[] = { 100, LV_GRID_TEMPLATE_LAST };
    lv_obj_set_layout(footer, LV_LAYOUT_GRID);
    lv_obj_set_grid_dsc_array(footer, footer_cols, footer_rows);
    lv_obj_set_style_pad_column(footer, 28, 0);

    // ── 左：状态文字区 ──────────────────────────────────────────
    lv_obj_t * status_cont = lv_obj_create(footer);
    lv_obj_set_size(status_cont, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(status_cont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(status_cont, 0, 0);
    lv_obj_set_style_pad_all(status_cont, 0, 0);
    lv_obj_set_layout(status_cont, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(status_cont, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(status_cont, 6, 0);
    lv_obj_set_grid_cell(status_cont,
                         LV_GRID_ALIGN_START, 0, 1,
                         LV_GRID_ALIGN_CENTER, 0, 1);

    // 第一行：● 您所在位置
    lv_obj_t * row1 = lv_obj_create(status_cont);
    lv_obj_set_size(row1, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row1, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row1, 0, 0);
    lv_obj_set_style_pad_all(row1, 0, 0);
    lv_obj_set_layout(row1, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(row1, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row1, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row1, 8, 0);
    lv_obj_t * dot1 = lv_obj_create(row1);
    lv_obj_set_size(dot1, 14, 14);
    lv_obj_set_style_radius(dot1, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot1, COLOR_RED, 0);
    lv_obj_set_style_border_width(dot1, 0, 0);
    lv_obj_t * lbl_loc = lv_label_create(row1);
    lv_label_set_text(lbl_loc, ui_txt("您所在位置", "Your Location"));
    lv_obj_set_style_text_color(lbl_loc, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_text_font(lbl_loc, &ui_font_source_han_20, 0);

    // 第二行：● 待机中…… / 已识别用户：张**
    lv_obj_t * row2 = lv_obj_create(status_cont);
    lv_obj_set_size(row2, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(row2, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(row2, 0, 0);
    lv_obj_set_style_pad_all(row2, 0, 0);
    lv_obj_set_layout(row2, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(row2, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row2, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row2, 8, 0);
    lv_obj_t * dot2 = lv_obj_create(row2);
    lv_obj_set_size(dot2, 14, 14);
    lv_obj_set_style_radius(dot2, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot2, COLOR_RED, 0);
    lv_obj_set_style_border_width(dot2, 0, 0);
    lbl_status_text = lv_label_create(row2);
    lv_label_set_text(lbl_status_text, ui_txt("待机中……", "Standby..."));
    lv_obj_set_style_text_color(lbl_status_text, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_text_font(lbl_status_text, &ui_font_source_han_20, 0);

    // ── 固定按钮区：翻译 / 复位 / 语音 / 紧急求助 ─────────────────────
    lv_obj_t * btn_translate = lv_btn_create(footer);
    lv_obj_set_size(btn_translate, 72, 72);
    lv_obj_set_style_bg_color(btn_translate, COLOR_WHITE, 0);
    lv_obj_set_style_bg_color(btn_translate, lv_color_hex(0xE0E0E0), LV_STATE_PRESSED);
    lv_obj_set_style_radius(btn_translate, 36, 0);
    lv_obj_set_style_border_width(btn_translate, 2, 0);
    lv_obj_set_style_border_color(btn_translate, lv_color_hex(0xC0C0C0), 0);
    lv_obj_set_style_shadow_width(btn_translate, 0, 0);
    lv_obj_add_event_cb(btn_translate, ui_event_btn_translate, LV_EVENT_CLICKED, NULL);
    lv_obj_set_grid_cell(btn_translate,
                         LV_GRID_ALIGN_CENTER, 1, 1,
                         LV_GRID_ALIGN_CENTER, 0, 1);
    lv_obj_t * translate_lbl = lv_label_create(btn_translate);
    lv_label_set_text(translate_lbl, "中/A");
    lv_obj_set_style_text_color(translate_lbl, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_text_font(translate_lbl, &ui_font_source_han_20, 0);
    lv_obj_set_align(translate_lbl, LV_ALIGN_CENTER);

    btn_reset_footer = lv_btn_create(footer);
    lv_obj_set_size(btn_reset_footer, 260, 72);
    lv_obj_set_style_bg_color(btn_reset_footer, COLOR_WHITE, 0);
    lv_obj_set_style_bg_color(btn_reset_footer, lv_color_hex(0xE0E0E0), LV_STATE_PRESSED);
    lv_obj_set_style_radius(btn_reset_footer, 36, 0);
    lv_obj_set_style_border_width(btn_reset_footer, 2, 0);
    lv_obj_set_style_border_color(btn_reset_footer, lv_color_hex(0xC0C0C0), 0);
    lv_obj_set_style_shadow_width(btn_reset_footer, 0, 0);
    lv_obj_add_event_cb(btn_reset_footer, [](lv_event_t*e){
        if(lv_event_get_code(e)==LV_EVENT_CLICKED) ui_set_state_idle();
    }, LV_EVENT_CLICKED, NULL);
    lv_obj_set_grid_cell(btn_reset_footer,
                         LV_GRID_ALIGN_CENTER, 2, 1,
                         LV_GRID_ALIGN_CENTER, 0, 1);
    lv_obj_t * reset_row = lv_obj_create(btn_reset_footer);
    lv_obj_set_size(reset_row, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_opa(reset_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(reset_row, 0, 0);
    lv_obj_set_style_pad_all(reset_row, 0, 0);
    lv_obj_set_layout(reset_row, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(reset_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(reset_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(reset_row, 10, 0);
    lv_obj_t * reset_icon = lv_label_create(reset_row);
    lv_label_set_text(reset_icon, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_color(reset_icon, COLOR_TEXT_NAVY, 0);
    lv_obj_t * reset_lbl = lv_label_create(reset_row);
    lv_label_set_text(reset_lbl, ui_txt("复位", "Reset"));
    lv_obj_set_style_text_color(reset_lbl, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_text_font(reset_lbl, &ui_font_source_han_32, 0);

    btn_voice_footer = lv_btn_create(footer);
    lv_obj_set_size(btn_voice_footer, 260, 72);
    lv_obj_set_style_bg_color(btn_voice_footer, lv_color_hex(0x3EB5D8), 0);
    lv_obj_set_style_bg_color(btn_voice_footer, lv_color_hex(0x2A9AB8), LV_STATE_PRESSED);
    lv_obj_set_style_radius(btn_voice_footer, 36, 0);
    lv_obj_set_style_border_width(btn_voice_footer, 0, 0);
    lv_obj_set_style_shadow_width(btn_voice_footer, 0, 0);
    lv_obj_add_event_cb(btn_voice_footer, ui_event_btn_voice, LV_EVENT_CLICKED, NULL);
    lv_obj_set_grid_cell(btn_voice_footer,
                         LV_GRID_ALIGN_CENTER, 3, 1,
                         LV_GRID_ALIGN_CENTER, 0, 1);
    lbl_voice_footer = lv_label_create(btn_voice_footer);
    lv_label_set_text(lbl_voice_footer, ui_txt("语音咨询", "Voice"));
    lv_obj_set_style_text_color(lbl_voice_footer, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(lbl_voice_footer, &ui_font_source_han_32, 0);
    lv_obj_set_align(lbl_voice_footer, LV_ALIGN_CENTER);
    lv_obj_add_flag(btn_voice_footer, LV_OBJ_FLAG_HIDDEN);

    // ── 右：深红「紧急求助」按钮 ──────────────────────────────
    lv_obj_t * btn_sos = lv_btn_create(footer);
    lv_obj_set_size(btn_sos, 260, 72);
    lv_obj_set_style_bg_color(btn_sos, lv_color_hex(0xB01C1C), 0);
    lv_obj_set_style_bg_color(btn_sos, lv_color_hex(0x8A1414), LV_STATE_PRESSED);
    lv_obj_set_style_radius(btn_sos, 36, 0);
    lv_obj_set_style_border_width(btn_sos, 0, 0);
    lv_obj_set_style_shadow_width(btn_sos, 0, 0);
    lv_obj_add_event_cb(btn_sos, ui_event_btn_sos, LV_EVENT_CLICKED, NULL);
    lv_obj_set_grid_cell(btn_sos,
                         LV_GRID_ALIGN_END, 4, 1,
                         LV_GRID_ALIGN_CENTER, 0, 1);
    lv_obj_t * lbl_sos = lv_label_create(btn_sos);
    lv_label_set_text(lbl_sos, ui_txt("紧急求助", "Emergency"));
    lv_obj_set_style_text_color(lbl_sos, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(lbl_sos, &ui_font_source_han_32, 0);
    lv_obj_set_align(lbl_sos, LV_ALIGN_CENTER);

    btn_stop = lv_btn_create(footer);
    lv_obj_add_flag(btn_stop, LV_OBJ_FLAG_HIDDEN);

}


/**********************
 * GLOBAL FUNCTIONS
 **********************/

void ui_init(void) {
    scr_common = lv_obj_create(NULL);
    lv_obj_set_size(scr_common, 1280, 800);
    lv_obj_set_style_bg_color(scr_common, COLOR_BG_MAIN, 0);
    lv_obj_set_layout(scr_common, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(scr_common, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_flag(scr_common, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(scr_common, ui_event_sim_nfc, LV_EVENT_CLICKED, NULL);

    create_header(scr_common);

    lv_obj_t * main_row = lv_obj_create(scr_common);
    lv_obj_set_size(main_row, LV_PCT(100), 0);
    lv_obj_set_flex_grow(main_row, 1);
    lv_obj_set_style_bg_opa(main_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(main_row, 0, 0);
    lv_obj_set_style_pad_all(main_row, 20, 0);
    lv_obj_set_style_pad_column(main_row, 20, 0);
    lv_obj_set_layout(main_row, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(main_row, LV_FLEX_FLOW_ROW);
    lv_obj_add_flag(main_row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(main_row, ui_event_sim_nfc, LV_EVENT_CLICKED, NULL);

    create_left_map(main_row);

    lv_obj_t * right_container = lv_obj_create(main_row);
    lv_obj_set_size(right_container, 0, LV_PCT(100));
    lv_obj_set_flex_grow(right_container, 1);
    lv_obj_set_style_bg_color(right_container, COLOR_WHITE, 0);
    lv_obj_set_style_border_width(right_container, 3, 0);
    lv_obj_set_style_border_color(right_container, lv_color_hex(0xC9E4F5), 0);
    lv_obj_set_style_radius(right_container, 25, 0);
    lv_obj_set_style_pad_all(right_container, 0, 0);

    create_right_idle(right_container);
    create_right_nav(right_container);
    create_right_voice(right_container);
    create_right_sos(right_container);

    create_footer(scr_common);

    lv_timer_create(ui_update_beijing_time, 1000, NULL);
    ui_update_beijing_time(NULL);

    ui_set_state_idle();

    lv_scr_load(scr_common);
}

void ui_set_state_idle(void) {
    ui_reset_voice_demo();
    _ui_state = UI_STATE_IDLE;
    _user_identified = false;

    lv_obj_add_flag(cont_right_nav,   LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(cont_right_voice, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(cont_right_sos,   LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(cont_right_idle, LV_OBJ_FLAG_HIDDEN);

    lv_obj_add_flag(map_route_line, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(map_route_head, LV_OBJ_FLAG_HIDDEN);
    ui_set_map_route(false);
    ui_draw_nav_arrow(false);

    lv_label_set_text(lbl_status_text, ui_txt("待机中……", "Standby..."));

    // footer：复位与紧急求助常驻，语音按钮待识别用户后出现
    lv_obj_clear_flag(btn_reset_footer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(btn_voice_footer,   LV_OBJ_FLAG_HIDDEN);
    ui_set_footer_voice_text(ui_txt("语音咨询", "Voice"));
    ui_set_voice_recording_visual(false);
}

void ui_set_state_navigating(void) {
    _ui_state = UI_STATE_NAVIGATING;
    _user_identified = true;

    lv_obj_add_flag(cont_right_idle,  LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(cont_right_voice, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(cont_right_sos,   LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(cont_right_nav,  LV_OBJ_FLAG_HIDDEN);

    lv_obj_clear_flag(map_route_line, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(map_route_head, LV_OBJ_FLAG_HIDDEN);

    lv_label_set_text(lbl_status_text, ui_txt("已识别用户：张**", "User identified: Zhang**"));

    // footer：显示语音咨询，位置在复位和紧急求助之间
    lv_obj_clear_flag(btn_reset_footer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(btn_voice_footer, LV_OBJ_FLAG_HIDDEN);
    ui_set_footer_voice_text(ui_txt("语音咨询", "Voice"));
    ui_set_voice_recording_visual(false);
}

void ui_set_state_voice(void) {
    ui_reset_voice_demo();
    _ui_state = UI_STATE_VOICE;
    _user_identified = true;

    lv_obj_add_flag(cont_right_idle, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(cont_right_nav,  LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(cont_right_sos,  LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(cont_right_voice, LV_OBJ_FLAG_HIDDEN);

    lv_obj_clear_flag(map_route_line, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(map_route_head, LV_OBJ_FLAG_HIDDEN);

    lv_label_set_text(lbl_status_text, ui_txt("已识别用户：张**", "User identified: Zhang**"));

    // footer：同一个语音按钮与右侧语音按钮同步
    lv_obj_clear_flag(btn_reset_footer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(btn_voice_footer, LV_OBJ_FLAG_HIDDEN);
    ui_set_footer_voice_text(ui_txt("停止识别", "Stop"));
    ui_set_voice_recording_visual(true);
}

void ui_set_state_sos(void) {
    _ui_state = UI_STATE_SOS;

    lv_obj_add_flag(cont_right_idle,  LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(cont_right_nav,   LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(cont_right_voice, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(cont_right_sos, LV_OBJ_FLAG_HIDDEN);

    lv_obj_clear_flag(map_route_line, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(map_route_head, LV_OBJ_FLAG_HIDDEN);

    lv_label_set_text(lbl_status_text, ui_txt("紧急求助中", "Emergency in progress"));

    lv_obj_clear_flag(btn_reset_footer, LV_OBJ_FLAG_HIDDEN);
    if (_user_identified) {
        lv_obj_clear_flag(btn_voice_footer, LV_OBJ_FLAG_HIDDEN);
        ui_set_footer_voice_text(ui_txt("语音咨询", "Voice"));
    } else {
        lv_obj_add_flag(btn_voice_footer, LV_OBJ_FLAG_HIDDEN);
    }
    ui_set_voice_recording_visual(false);
}

void ui_set_nav_info(const char* direction, const char* destination) {
    if (direction) snprintf(_nav_direction_cn, sizeof(_nav_direction_cn), "%s", direction);
    if (destination) snprintf(_nav_destination_cn, sizeof(_nav_destination_cn), "%s", destination);
    const bool washroom = destination && strcmp(destination, "洗手间") == 0;
    const bool forward = direction && strcmp(direction, "向前") == 0;
    ui_set_map_route(washroom);
    ui_draw_nav_arrow(forward);

    if (lbl_nav_direction && direction) {
        char dir_text[32];
        snprintf(dir_text, sizeof(dir_text), _ui_english ? "Please %s" : "请%s走", ui_dir_text(direction));
        lv_label_set_text(lbl_nav_direction, dir_text);
    }
    if (lbl_nav_destination && destination) {
        // 格式化目的地显示
        char dest_text[64];
        snprintf(dest_text, sizeof(dest_text), _ui_english ? "Destination: %s" : "目的地：%s", ui_dest_text(destination));
        lv_label_set_text(lbl_nav_destination, dest_text);
    }
}

void ui_set_asr_result(const char* text) {
    if (voice_demo_waiting) return;

    if (lbl_asr_result) {
        lv_label_set_text(lbl_asr_result, text);
    }
    // 识别完成后恢复录音提示状态
    if (lbl_rec_hint) {
        lv_label_set_text(lbl_rec_hint, ui_txt("识别完成", "Recognition complete"));
    }
    if (lbl_voice_btn) {
        lv_label_set_text(lbl_voice_btn, ui_txt("重新录音", "Record Again"));
    }
    ui_set_footer_voice_text(ui_txt("重新录音", "Record Again"));
    ui_set_voice_recording_visual(false);
}

void ui_set_voice_callbacks(voice_start_fn start_cb,
                             voice_stop_fn  stop_cb,
                             voice_is_rec_fn is_rec_cb) {
    _voice_start_cb  = start_cb;
    _voice_stop_cb   = stop_cb;
    _voice_is_rec_cb = is_rec_cb;
}
