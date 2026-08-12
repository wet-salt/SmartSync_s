#include "ui.h"
#include <stdio.h>
#include "voice/voice_asr.h"
#include <stdlib.h>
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

// Production builds must require a real RC522 read. Set to 1 only for a
// deliberate touch-screen demonstration build.
#ifndef SMARTSYNC_ENABLE_TOUCH_NFC_SIMULATION
#define SMARTSYNC_ENABLE_TOUCH_NFC_SIMULATION 0
#endif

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
static lv_obj_t * map_cont = nullptr;   // 左侧地图容器
static lv_obj_t * map_layer = nullptr;  // 动态地图绘制层（后端数据重建）
static lv_obj_t * nav_arrow_canvas = nullptr;
static bool voice_demo_waiting = false;
static int voice_demo_step = 0;
static lv_point_precise_t route_default_line_pts[] = { {275, 395}, {275, 240}, {560, 240} };
static lv_point_precise_t route_default_head_pts[] = { {530, 210}, {570, 240}, {530, 270} };
static lv_point_precise_t route_washroom_line_pts[] = { {275, 395}, {275, 240}, {130, 240}, {130, 200} };
static lv_point_precise_t route_washroom_head_pts[] = { {100, 225}, {130, 185}, {160, 225} };
// lv_line_set_points() retains the pointer; dynamic edge points must therefore
// outlive ui_set_local_map() instead of being allocated on its stack.
static lv_point_precise_t map_edge_points[MAP_MAX_EDGES][2];
static lv_point_precise_t map_decor_edge_points[2];
static lv_point_precise_t map_nav_points[4];

// footer 固定按钮：复位常驻中下，语音按钮识别用户后出现，紧急求助常驻右下
static lv_obj_t * btn_reset_footer = nullptr;
static lv_obj_t * btn_voice_footer = nullptr;
static lv_obj_t * lbl_voice_footer = nullptr;
static lv_obj_t * btn_speaker_footer = nullptr;
static lv_obj_t * lbl_speaker_footer = nullptr;
static lv_obj_t * btn_large_text_footer = nullptr;
static lv_obj_t * lbl_large_text_footer = nullptr;
static lv_obj_t * volume_overlay = nullptr;
static lv_obj_t * lbl_volume_value = nullptr;

// 导航大箭头 canvas 缓冲区（PSRAM 分配，持久存在）
// 分辨率 360×180，RGB565 = 360*180*2 = 129600 字节
#define NAV_ARROW_W 360
#define NAV_ARROW_H 180
static uint8_t * _s_arrow_buf = nullptr;

// 导航界面专用控件
static lv_obj_t * lbl_nav_direction = nullptr;  // 导航方向标签（如"请向右走"）
static lv_obj_t * lbl_nav_guidance = nullptr;   // 分步导航说明（含虚拟距离）
static lv_obj_t * lbl_nav_destination = nullptr; // 目的地标签（如"目的地：心电图室"）
static lv_obj_t * nav_guidance_row = nullptr;
static lv_obj_t * lbl_nav_replay = nullptr;

// 语音界面专用控件
static lv_obj_t * lbl_asr_result = nullptr;   // 对话框中显示 ASR 文本
static lv_obj_t * lbl_rec_hint = nullptr;     // 录音状态提示（录音中.../识别中...）
static lv_obj_t * btn_voice_toggle = nullptr; // 「开始/停止录音」切换按钮
static lv_obj_t * lbl_voice_btn = nullptr;    // 按钮文字标签
static lv_obj_t * voice_wave = nullptr;       // 板端轻量波形提示
static lv_obj_t * nav_exit_overlay = nullptr; // 导航超时确认遮罩
static lv_timer_t * nav_exit_timer = nullptr; // 进入导航后的退出提醒计时器
static bool nav_exit_waiting_for_tts = false;

// 麦克风控制回调（由 main.cpp 注入）
static voice_start_fn   _voice_start_cb  = nullptr;
static voice_stop_fn    _voice_stop_cb   = nullptr;
static voice_is_rec_fn  _voice_is_rec_cb = nullptr;
static audio_prompt_fn  _audio_prompt_cb = nullptr;
static audio_volume_get_fn _audio_volume_get_cb = nullptr;
static audio_volume_set_fn _audio_volume_set_cb = nullptr;
static audio_mute_toggle_fn _audio_mute_toggle_cb = nullptr;
static audio_is_muted_fn _audio_is_muted_cb = nullptr;
static bool speaker_long_press_handled = false;

typedef enum {
    UI_STATE_IDLE = 0,
    UI_STATE_NAVIGATING,
    UI_STATE_VOICE,
    UI_STATE_SOS,
} ui_state_t;

static ui_state_t _ui_state = UI_STATE_IDLE;
static bool _user_identified = false;
static bool _ui_english = false;
static bool _ui_large_text = false;
static char _nav_direction_cn[32] = "向右";
static char _nav_destination_cn[64] = "心电图室";
static char _nav_guidance_cn[256] = "";
static char _nav_guidance_en[256] = "";
static char _patient_name_cn[32] = "演示用户";
static char _patient_name_en[32] = "Demo User";

static const char* ui_txt(const char* cn, const char* en);
static const lv_font_t* ui_content_font(void) {
    return _ui_large_text ? &ui_font_source_han_32 : &ui_font_source_han_20;
}

static void ui_apply_map_content_font(void) {
    if (!map_layer) return;
    // Child 0 is the compact map title/legend bar. Keep it at 20 px so the
    // legend remains on one line; enlarge room/current-position labels below it.
    uint32_t count = lv_obj_get_child_count(map_layer);
    for (uint32_t i = 1; i < count; ++i) {
        lv_obj_t* child = lv_obj_get_child(map_layer, i);
        if (lv_obj_check_type(child, &lv_label_class)) {
            lv_obj_set_style_text_font(child, ui_content_font(), 0);
        }
        uint32_t nested_count = lv_obj_get_child_count(child);
        for (uint32_t j = 0; j < nested_count; ++j) {
            lv_obj_t* nested = lv_obj_get_child(child, j);
            if (lv_obj_check_type(nested, &lv_label_class)) {
                lv_obj_set_style_text_font(nested, ui_content_font(), 0);
            }
        }
    }
}

static void ui_cancel_nav_exit_prompt(void) {
    if (nav_exit_timer) {
        lv_timer_delete(nav_exit_timer);
        nav_exit_timer = nullptr;
    }
    if (nav_exit_overlay) {
        lv_obj_delete_async(nav_exit_overlay);
        nav_exit_overlay = nullptr;
    }
    nav_exit_waiting_for_tts = false;
}

static void ui_start_nav_exit_timer(void);

static void ui_event_nav_exit_agree(lv_event_t * e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    ui_cancel_nav_exit_prompt();
    ui_set_state_idle();
}

static void ui_event_nav_exit_wait(lv_event_t * e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    ui_cancel_nav_exit_prompt();
    // “稍等”代表继续查看导航；10 秒后再次礼貌提醒。
    ui_start_nav_exit_timer();
}

static void ui_show_nav_exit_prompt(void) {
    if (_ui_state != UI_STATE_NAVIGATING || nav_exit_overlay || !scr_common) return;

    // Use LVGL's top layer so the modal is not affected by the screen's flex
    // layout and always covers both the map and navigation panel.
    nav_exit_overlay = lv_obj_create(lv_layer_top());
    lv_obj_set_size(nav_exit_overlay, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(nav_exit_overlay, 0, 0);
    lv_obj_set_style_bg_color(nav_exit_overlay, COLOR_BLACK, 0);
    lv_obj_set_style_bg_opa(nav_exit_overlay, LV_OPA_40, 0);
    lv_obj_set_style_border_width(nav_exit_overlay, 0, 0);
    lv_obj_set_style_radius(nav_exit_overlay, 0, 0);
    lv_obj_set_style_pad_all(nav_exit_overlay, 0, 0);
    lv_obj_clear_flag(nav_exit_overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(nav_exit_overlay, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t * dialog = lv_obj_create(nav_exit_overlay);
    lv_obj_set_size(dialog, 520, 270);
    lv_obj_center(dialog);
    lv_obj_set_style_bg_color(dialog, COLOR_WHITE, 0);
    lv_obj_set_style_bg_opa(dialog, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(dialog, lv_color_hex(0xC9DCE8), 0);
    lv_obj_set_style_border_width(dialog, 2, 0);
    lv_obj_set_style_radius(dialog, 24, 0);
    lv_obj_set_style_pad_all(dialog, 28, 0);
    lv_obj_set_layout(dialog, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(dialog, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(dialog, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(dialog, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t * title = lv_label_create(dialog);
    lv_label_set_text(title, ui_txt("即将退出导航", "Navigation will close soon"));
    lv_obj_set_style_text_color(title, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_text_font(title, &ui_font_source_han_32, 0);

    lv_obj_t * hint = lv_label_create(dialog);
    lv_label_set_text(hint, ui_txt("是否结束本次导航？", "End the current navigation?"));
    lv_obj_set_style_text_color(hint, COLOR_BLACK, 0);
    lv_obj_set_style_text_font(hint, &ui_font_source_han_20, 0);

    lv_obj_t * actions = lv_obj_create(dialog);
    lv_obj_set_size(actions, LV_PCT(100), 68);
    lv_obj_set_style_bg_opa(actions, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(actions, 0, 0);
    lv_obj_set_style_pad_all(actions, 0, 0);
    lv_obj_set_layout(actions, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(actions, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(actions, LV_FLEX_ALIGN_SPACE_EVENLY,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t * agree = lv_btn_create(actions);
    lv_obj_set_size(agree, 180, 60);
    lv_obj_set_style_bg_color(agree, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_radius(agree, 30, 0);
    lv_obj_add_event_cb(agree, ui_event_nav_exit_agree, LV_EVENT_CLICKED, NULL);
    lv_obj_t * agree_label = lv_label_create(agree);
    lv_label_set_text(agree_label, ui_txt("同意", "Confirm"));
    lv_obj_set_style_text_color(agree_label, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(agree_label, &ui_font_source_han_20, 0);
    lv_obj_center(agree_label);

    lv_obj_t * wait = lv_btn_create(actions);
    lv_obj_set_size(wait, 180, 60);
    lv_obj_set_style_bg_color(wait, lv_color_hex(0xEAF3F8), 0);
    lv_obj_set_style_border_color(wait, lv_color_hex(0xB8CEDC), 0);
    lv_obj_set_style_border_width(wait, 2, 0);
    lv_obj_set_style_radius(wait, 30, 0);
    lv_obj_add_event_cb(wait, ui_event_nav_exit_wait, LV_EVENT_CLICKED, NULL);
    lv_obj_t * wait_label = lv_label_create(wait);
    lv_label_set_text(wait_label, ui_txt("稍等", "Not yet"));
    lv_obj_set_style_text_color(wait_label, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_text_font(wait_label, &ui_font_source_han_20, 0);
    lv_obj_center(wait_label);

    lv_obj_move_foreground(nav_exit_overlay);
}

static void ui_nav_exit_timer_cb(lv_timer_t * timer) {
    if (_ui_state != UI_STATE_NAVIGATING) {
        nav_exit_timer = nullptr;
        lv_timer_delete(timer);
        return;
    }
    if (voice_tts_is_busy()) {
        nav_exit_waiting_for_tts = true;
        lv_timer_set_period(timer, 500);
        lv_timer_reset(timer);
        return;
    }
    if (nav_exit_waiting_for_tts) {
        nav_exit_waiting_for_tts = false;
        lv_timer_set_period(timer, 10000);
        lv_timer_reset(timer);
        return;
    }
    nav_exit_timer = nullptr;
    lv_timer_delete(timer);
    ui_show_nav_exit_prompt();
}

static void ui_start_nav_exit_timer(void) {
    if (_ui_state != UI_STATE_NAVIGATING) return;
    if (nav_exit_timer) lv_timer_delete(nav_exit_timer);
    nav_exit_waiting_for_tts = false;
    nav_exit_timer = lv_timer_create(ui_nav_exit_timer_cb, 10000, nullptr);
}

static void ui_update_patient_status(void) {
    if (!lbl_status_text) return;
    char text[80];
    snprintf(text, sizeof(text),
             _ui_english ? "User identified: %s" : "已识别用户：%s",
             _ui_english ? _patient_name_en : _patient_name_cn);
    lv_label_set_text(lbl_status_text, text);
}

static void ui_go_default_navigation(void) {
    ui_set_nav_info("向右", "心电图室");
    ui_set_state_navigating();
}

static void ui_draw_nav_arrow(const char* direction) {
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

    const bool forward = direction && strcmp(direction, "向前") == 0;
    const bool left = direction && strcmp(direction, "向左") == 0;

    if (forward) {
        lv_area_t shaft = {150, 70, 209, 179};
        lv_draw_rect(&layer, &rdsc, &shaft);
        tdsc.p[0].x = 180; tdsc.p[0].y = 0;
        tdsc.p[1].x = 270; tdsc.p[1].y = 90;
        tdsc.p[2].x = 90;  tdsc.p[2].y = 90;
    } else if (left) {
        lv_area_t shaft = {100, 60, 359, 119};
        lv_draw_rect(&layer, &rdsc, &shaft);
        tdsc.p[0].x = 100; tdsc.p[0].y = 0;
        tdsc.p[1].x = 0;   tdsc.p[1].y = 90;
        tdsc.p[2].x = 100; tdsc.p[2].y = 180;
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
    if (strcmp(destination, "挂号收费处") == 0) return "Registration";
    if (strcmp(destination, "门诊药房") == 0) return "Pharmacy";
    if (strcmp(destination, "1楼大厅入口") == 0) return "Lobby Entrance";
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

static const char* ui_nav_heading(const char* direction) {
    if (_ui_english) {
        if (direction && strcmp(direction, "向左") == 0) return "Turn left first";
        if (direction && strcmp(direction, "向右") == 0) return "Turn right";
        if (direction && strcmp(direction, "向前") == 0) return "Proceed straight";
        if (direction && strcmp(direction, "向后") == 0) return "Turn around";
        return "Follow the route";
    }
    if (direction && strcmp(direction, "向左") == 0) return "请先向左转";
    if (direction && strcmp(direction, "向右") == 0) return "请向右转";
    if (direction && strcmp(direction, "向前") == 0) return "请直行";
    if (direction && strcmp(direction, "向后") == 0) return "请掉头";
    return "请按路线前行";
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
            else if (strcmp(text, "1F 导诊地图") == 0) lv_label_set_text(child, "1F Guide Map");
            else if (strcmp(text, "B级节点") == 0) lv_label_set_text(child, "Node");
            else if (strcmp(text, "目的地") == 0) lv_label_set_text(child, "Destination");
            else if (strcmp(text, "当前位置") == 0) lv_label_set_text(child, "You are here");
            else if (strcmp(text, "挂号收费处") == 0) lv_label_set_text(child, "Registration");
            else if (strcmp(text, "洗手间") == 0) lv_label_set_text(child, "Restroom");
            else if (strcmp(text, "心电图室") == 0) lv_label_set_text(child, "ECG Room");
            else if (strcmp(text, "门诊药房") == 0) lv_label_set_text(child, "Pharmacy");
            else if (strcmp(text, "内科诊室") == 0) lv_label_set_text(child, "Internal Medicine");
            else if (strcmp(text, "1楼大厅入口") == 0) lv_label_set_text(child, "Lobby Entrance");
            else if (strcmp(text, "大厅入口") == 0) lv_label_set_text(child, "Lobby Entrance");
            else if (strcmp(text, "入口") == 0) lv_label_set_text(child, "Entrance");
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
            else if (strcmp(text, "1F Guide Map") == 0) lv_label_set_text(child, "1F 导诊地图");
            else if (strcmp(text, "Node") == 0) lv_label_set_text(child, "B级节点");
            else if (strcmp(text, "Destination") == 0) lv_label_set_text(child, "目的地");
            else if (strcmp(text, "You are here") == 0) lv_label_set_text(child, "当前位置");
            else if (strcmp(text, "Registration") == 0) lv_label_set_text(child, "挂号收费处");
            else if (strcmp(text, "Restroom") == 0) lv_label_set_text(child, "洗手间");
            else if (strcmp(text, "ECG Room") == 0) lv_label_set_text(child, "心电图室");
            else if (strcmp(text, "Pharmacy") == 0) lv_label_set_text(child, "门诊药房");
            else if (strcmp(text, "Internal Medicine") == 0) lv_label_set_text(child, "内科诊室");
            else if (strcmp(text, "Lobby Entrance") == 0) lv_label_set_text(child, "大厅入口");
            else if (strcmp(text, "Entrance") == 0) lv_label_set_text(child, "入口");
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
        ui_set_nav_info(_nav_direction_cn, _nav_destination_cn,
                        _nav_guidance_cn, _nav_guidance_en);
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

static void ui_event_btn_large_text(lv_event_t * e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    _ui_large_text = !_ui_large_text;

    if (btn_large_text_footer) {
        lv_obj_set_style_bg_color(btn_large_text_footer,
                                  _ui_large_text ? lv_color_hex(0xD7ECF8) : COLOR_WHITE, 0);
        lv_obj_set_style_border_color(btn_large_text_footer,
                                      _ui_large_text ? COLOR_TEXT_NAVY : lv_color_hex(0xC0C0C0), 0);
    }
    if (lbl_large_text_footer) {
        lv_obj_set_style_text_color(lbl_large_text_footer,
                                    _ui_large_text ? lv_color_hex(0xB01C1C) : COLOR_TEXT_NAVY, 0);
    }

    if (lbl_nav_guidance) lv_obj_set_style_text_font(lbl_nav_guidance, ui_content_font(), 0);
    if (lbl_nav_destination) lv_obj_set_style_text_font(lbl_nav_destination, ui_content_font(), 0);
    if (lbl_asr_result) lv_obj_set_style_text_font(lbl_asr_result, ui_content_font(), 0);
    if (lbl_rec_hint) lv_obj_set_style_text_font(lbl_rec_hint, ui_content_font(), 0);
    if (lbl_voice_btn) lv_obj_set_style_text_font(lbl_voice_btn, ui_content_font(), 0);
    // 底栏高度固定为 100px，状态文字始终保持 20px；大字模式只放大
    // 主内容区，避免用户名向按钮区域溢出。
    if (lbl_status_text) lv_obj_set_style_text_font(lbl_status_text, &ui_font_source_han_20, 0);
    ui_apply_map_content_font();
    lv_obj_update_layout(scr_common);
    Serial.printf("[UI] Large text mode: %s\n", _ui_large_text ? "ON" : "OFF");
}

static void ui_event_btn_nav_replay(lv_event_t * e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED || !_audio_prompt_cb) return;
    const char* guidance = _ui_english ? _nav_guidance_en : _nav_guidance_cn;
    if (guidance && *guidance) {
        _audio_prompt_cb(guidance);
    } else {
        _audio_prompt_cb(ui_nav_heading(_nav_direction_cn));
    }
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

static void ui_update_speaker_icon(void) {
    if (!lbl_speaker_footer) return;
    bool muted = _audio_is_muted_cb ? _audio_is_muted_cb() : false;
    lv_label_set_text(lbl_speaker_footer, muted ? LV_SYMBOL_MUTE : LV_SYMBOL_VOLUME_MAX);
    lv_obj_set_style_text_color(lbl_speaker_footer,
                                muted ? lv_color_hex(0xB01C1C) : COLOR_TEXT_NAVY, 0);
}

static void ui_event_volume_slider(lv_event_t* e) {
    if (lv_event_get_code(e) != LV_EVENT_VALUE_CHANGED) return;
    lv_obj_t* slider = lv_event_get_target_obj(e);
    int value = lv_slider_get_value(slider);
    if (_audio_is_muted_cb && _audio_is_muted_cb() && _audio_mute_toggle_cb) {
        _audio_mute_toggle_cb();
    }
    if (_audio_volume_set_cb) _audio_volume_set_cb((uint8_t)value);
    if (lbl_volume_value) {
        char text[32];
        snprintf(text, sizeof(text), _ui_english ? "Volume %d%%" : "音量 %d%%", value);
        lv_label_set_text(lbl_volume_value, text);
    }
    ui_update_speaker_icon();
}

static void ui_close_volume_overlay(lv_event_t* e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED || !volume_overlay) return;
    lv_obj_delete_async(volume_overlay);
    volume_overlay = nullptr;
    lbl_volume_value = nullptr;
}

static void ui_show_volume_overlay(void) {
    if (volume_overlay) return;
    volume_overlay = lv_obj_create(lv_layer_top());
    lv_obj_set_size(volume_overlay, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(volume_overlay, COLOR_BLACK, 0);
    lv_obj_set_style_bg_opa(volume_overlay, LV_OPA_40, 0);
    lv_obj_set_style_border_width(volume_overlay, 0, 0);
    lv_obj_set_style_pad_all(volume_overlay, 0, 0);
    lv_obj_clear_flag(volume_overlay, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* panel = lv_obj_create(volume_overlay);
    lv_obj_set_size(panel, 540, 300);
    lv_obj_center(panel);
    lv_obj_set_style_bg_color(panel, COLOR_WHITE, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(0xC9DCE8), 0);
    lv_obj_set_style_border_width(panel, 2, 0);
    lv_obj_set_style_radius(panel, 24, 0);
    lv_obj_set_style_pad_all(panel, 32, 0);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    lbl_volume_value = lv_label_create(panel);
    int volume = _audio_volume_get_cb ? _audio_volume_get_cb() : 80;
    char title[32];
    snprintf(title, sizeof(title), _ui_english ? "Volume %d%%" : "音量 %d%%", volume);
    lv_label_set_text(lbl_volume_value, title);
    lv_obj_set_style_text_font(lbl_volume_value, &ui_font_source_han_32, 0);
    lv_obj_set_style_text_color(lbl_volume_value, COLOR_TEXT_NAVY, 0);
    lv_obj_align(lbl_volume_value, LV_ALIGN_TOP_MID, 0, 4);

    lv_obj_t* slider = lv_slider_create(panel);
    lv_obj_set_size(slider, 420, 24);
    lv_slider_set_range(slider, 0, 100);
    lv_slider_set_value(slider, volume, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(slider, lv_color_hex(0xD8E7F0), LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, lv_color_hex(0x3EB5D8), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(slider, COLOR_TEXT_NAVY, LV_PART_KNOB);
    lv_obj_align(slider, LV_ALIGN_CENTER, 0, 5);
    lv_obj_add_event_cb(slider, ui_event_volume_slider, LV_EVENT_VALUE_CHANGED, nullptr);

    lv_obj_t* done = lv_btn_create(panel);
    lv_obj_set_size(done, 180, 58);
    lv_obj_set_style_bg_color(done, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_radius(done, 29, 0);
    lv_obj_align(done, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_event_cb(done, ui_close_volume_overlay, LV_EVENT_CLICKED, nullptr);
    lv_obj_t* done_label = lv_label_create(done);
    lv_label_set_text(done_label, ui_txt("完成", "Done"));
    lv_obj_set_style_text_font(done_label, &ui_font_source_han_20, 0);
    lv_obj_set_style_text_color(done_label, COLOR_WHITE, 0);
    lv_obj_center(done_label);
}

// 扬声器按钮：短按静音切换，长按进入音量控制。
static void ui_event_btn_speaker(lv_event_t * e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        speaker_long_press_handled = false;
    } else if (code == LV_EVENT_LONG_PRESSED) {
        speaker_long_press_handled = true;
        ui_show_volume_overlay();
    } else if (code == LV_EVENT_CLICKED) {
        if (speaker_long_press_handled) {
            speaker_long_press_handled = false;
            return;
        }
        if (_audio_mute_toggle_cb) {
            _audio_mute_toggle_cb();
            ui_update_speaker_icon();
        } else if (_audio_prompt_cb) {
            _audio_prompt_cb(_ui_english ? "Speaker test" : "扬声器测试");
        }
    }
}

static void ui_event_sim_nfc(lv_event_t * e) {
#if SMARTSYNC_ENABLE_TOUCH_NFC_SIMULATION
    if(lv_event_get_code(e) == LV_EVENT_CLICKED) {
        if (_ui_state == UI_STATE_IDLE) {
            ui_go_default_navigation();
        } else if (_ui_state == UI_STATE_VOICE) {
            ui_advance_voice_demo();
        }
    }
#else
    (void)e;
#endif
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
        // 先更新并强制刷新界面，再通知音频模块停止。这样即使后续
        // DMA/任务调度稍慢，用户也会立即看到“正在识别”。
        if (lbl_rec_hint) lv_label_set_text(lbl_rec_hint, ui_txt("识别中……", "Recognizing..."));
        if (lbl_voice_btn) lv_label_set_text(lbl_voice_btn, ui_txt("重新录音", "Record Again"));
        ui_set_footer_voice_text(ui_txt("正在识别", "Recognizing"));
        ui_set_voice_recording_visual(false);
        if (lbl_asr_result) lv_label_set_text(lbl_asr_result, ui_txt("正在识别，请稍候……", "Recognizing, please wait..."));
        // A real ASR callback is configured on hardware. Keep controls disabled
        // until its worker task returns so the PCM buffer cannot be overwritten.
        if (_voice_stop_cb) {
            lv_obj_add_state(btn_voice_toggle, LV_STATE_DISABLED);
            lv_obj_add_state(btn_voice_footer, LV_STATE_DISABLED);
        } else {
            ui_start_voice_demo_route();
        }
        lv_refr_now(nullptr);
        if (_voice_stop_cb) _voice_stop_cb();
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

// 地图绘制：将后端逻辑坐标（bounds）缩放进绘制层
typedef struct {
    int32_t min_x, min_y, max_x, max_y;
    float scale;
    lv_coord_t off_x, off_y;
} map_proj_t;

static map_proj_t active_map_proj;
static bool active_map_proj_valid = false;
static lv_obj_t* map_nav_line = nullptr;
static lv_obj_t* map_block_register = nullptr;
static lv_obj_t* map_block_washroom = nullptr;
static lv_obj_t* map_block_lobby = nullptr;
static lv_obj_t* map_block_pharmacy = nullptr;
static lv_obj_t* map_block_ecg = nullptr;

static bool map_proj_init(map_proj_t& p, const int32_t b[4],
                          lv_coord_t area_w, lv_coord_t area_h,
                          lv_coord_t pad, lv_coord_t header_h) {
    int32_t span_x = b[2] - b[0];
    int32_t span_y = b[3] - b[1];
    if (span_x <= 0 || span_y <= 0) return false;

    lv_coord_t usable_w = area_w - 2 * pad;
    lv_coord_t usable_h = area_h - 2 * pad - header_h;
    if (usable_w <= 0 || usable_h <= 0) return false;

    // 保持纵横比：按较小比例统一缩放，居中显示
    float sx = static_cast<float>(usable_w) / static_cast<float>(span_x);
    float sy = static_cast<float>(usable_h) / static_cast<float>(span_y);
    float s = sx < sy ? sx : sy;
    if (s <= 0.0f) return false;

    p.min_x = b[0];
    p.min_y = b[1];
    p.max_x = b[2];
    p.max_y = b[3];
    p.scale = s;

    lv_coord_t drawn_w = static_cast<lv_coord_t>(span_x * s);
    lv_coord_t drawn_h = static_cast<lv_coord_t>(span_y * s);
    p.off_x = pad + (usable_w - drawn_w) / 2;
    p.off_y = pad + header_h + (usable_h - drawn_h) / 2 - 18;
    return true;
}

static void map_proj_xy(const map_proj_t& p, int32_t x, int32_t y,
                        lv_coord_t& out_x, lv_coord_t& out_y) {
    out_x = p.off_x + static_cast<lv_coord_t>((x - p.min_x) * p.scale);
    out_y = p.off_y + static_cast<lv_coord_t>((y - p.min_y) * p.scale);
}

// Convert backend graph nodes to a tidy floor-plan layout. Junctions stay in
// the corridor; leaf nodes sit inside their related room blocks.
static void map_visual_node_xy(const MapNode& node, int32_t& x, int32_t& y) {
    x = node.x;
    y = node.y;
    if (strcmp(node.id, "B_1F_01") == 0)      { x = 400; y = 290; }
    else if (strcmp(node.id, "B_1F_02") == 0) { x = 250; y = 290; }
    else if (strcmp(node.id, "B_1F_03") == 0) { x = 550; y = 290; }
    else if (strcmp(node.id, "B_1F_04") == 0) { x = 110; y = 170; }
    else if (strcmp(node.id, "B_1F_05") == 0) { x = 690; y = 170; }
    else if (strcmp(node.id, "B_1F_06") == 0) { x = 140; y = 435; }
    else if (strcmp(node.id, "B_1F_07") == 0) { x = 660; y = 435; }
    else if (strcmp(node.id, "LOBBY_1F") == 0){ x = 400; y = 435; }
}

static void map_reset_block_highlights() {
    lv_obj_t* blocks[] = {map_block_register, map_block_washroom,
                          map_block_lobby, map_block_pharmacy, map_block_ecg};
    for (lv_obj_t* block : blocks) {
        if (!block) continue;
        lv_obj_set_style_border_color(block, COLOR_WHITE, 0);
        lv_obj_set_style_border_width(block, 2, 0);
    }
}

static void map_update_navigation_highlight(bool visible) {
    if (map_nav_line) {
        lv_obj_delete(map_nav_line);
        map_nav_line = nullptr;
    }
    map_reset_block_highlights();
    if (!visible || !active_map_proj_valid || !map_layer) return;

    int32_t logical[4][2] = {{400,290}, {400,290}, {400,290}, {400,290}};
    int point_count = 0;
    lv_obj_t* target = nullptr;
    if (strcmp(_nav_destination_cn, "挂号收费处") == 0) {
        logical[0][0]=400; logical[0][1]=290;
        logical[1][0]=250; logical[1][1]=290;
        logical[2][0]=110; logical[2][1]=170;
        point_count=3; target=map_block_register;
    } else if (strcmp(_nav_destination_cn, "门诊药房") == 0) {
        logical[0][0]=400; logical[0][1]=290;
        logical[1][0]=550; logical[1][1]=290;
        logical[2][0]=690; logical[2][1]=170;
        point_count=3; target=map_block_pharmacy;
    } else if (strcmp(_nav_destination_cn, "洗手间") == 0) {
        logical[0][0]=400; logical[0][1]=290;
        logical[1][0]=250; logical[1][1]=290;
        logical[2][0]=270; logical[2][1]=170;
        point_count=3; target=map_block_washroom;
    } else if (strcmp(_nav_destination_cn, "1楼大厅入口") == 0) {
        logical[0][0]=400; logical[0][1]=290;
        logical[1][0]=400; logical[1][1]=435;
        point_count=2; target=map_block_lobby;
    } else {
        logical[0][0]=400; logical[0][1]=290;
        logical[1][0]=400; logical[1][1]=170;
        point_count=2; target=map_block_ecg;
    }

    for (int i = 0; i < point_count; ++i) {
        lv_coord_t x, y;
        map_proj_xy(active_map_proj, logical[i][0], logical[i][1], x, y);
        map_nav_points[i] = {x, y};
    }
    map_nav_line = lv_line_create(map_layer);
    lv_line_set_points(map_nav_line, map_nav_points, point_count);
    lv_obj_set_style_line_width(map_nav_line, 10, 0);
    lv_obj_set_style_line_color(map_nav_line, ARROW_YELLOW, 0);
    lv_obj_set_style_line_rounded(map_nav_line, true, 0);
    lv_obj_set_style_line_dash_width(map_nav_line, 18, 0);
    lv_obj_set_style_line_dash_gap(map_nav_line, 10, 0);
    lv_obj_move_foreground(map_nav_line);
    if (target) {
        lv_obj_set_style_border_color(target, ARROW_YELLOW, 0);
        lv_obj_set_style_border_width(target, 5, 0);
    }
}

// 将 "#rrggbb" 转为 lv_color_t
static lv_color_t map_css_color(const char* hex) {
    if (!hex || hex[0] != '#') return MAP_GRAY;
    unsigned long v = strtoul(hex + 1, nullptr, 16);
    return lv_color_hex((uint32_t)(v & 0xFFFFFF));
}

// 节点类型 → 填充色
static lv_color_t map_node_color(const char* type) {
    if (!type) return lv_color_hex(0xF44336);           // 默认红 = device
    if (strcmp(type, "destination") == 0) return lv_color_hex(0x43AD51); // 绿
    if (strcmp(type, "elevator") == 0)   return lv_color_hex(0x9C27B0); // 紫
    if (strcmp(type, "stairs") == 0)     return lv_color_hex(0x795548); // 棕
    return lv_color_hex(0xF44336);                       // device 红
}

static void map_add_legend_item(lv_obj_t* parent, lv_color_t color,
                                const char* text) {
    lv_obj_t* item = lv_obj_create(parent);
    lv_obj_set_size(item, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(item, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(item, 0, 0);
    lv_obj_set_style_pad_all(item, 0, 0);
    lv_obj_set_layout(item, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(item, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(item, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(item, 5, 0);

    lv_obj_t* dot = lv_obj_create(item);
    lv_obj_set_size(dot, 12, 12);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, color, 0);
    lv_obj_set_style_border_width(dot, 0, 0);
    lv_obj_clear_flag(dot, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* label = lv_label_create(item);
    lv_label_set_text(label, text);
    lv_obj_set_style_text_font(label, &ui_font_source_han_20, 0);
    lv_obj_set_style_text_color(label, COLOR_TEXT_NAVY, 0);
}

static void map_add_header(lv_obj_t* parent, lv_coord_t area_w) {
    lv_obj_t* header = lv_obj_create(parent);
    lv_obj_set_pos(header, 8, 4);
    lv_obj_set_size(header, area_w - 16, 44);
    lv_obj_set_style_bg_color(header, COLOR_WHITE, 0);
    lv_obj_set_style_bg_opa(header, LV_OPA_90, 0);
    lv_obj_set_style_border_color(header, lv_color_hex(0xD8E7F0), 0);
    lv_obj_set_style_border_width(header, 1, 0);
    lv_obj_set_style_radius(header, 16, 0);
    lv_obj_set_style_pad_hor(header, 12, 0);
    lv_obj_set_style_pad_ver(header, 6, 0);
    lv_obj_set_layout(header, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(header, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* title = lv_label_create(header);
    lv_label_set_text(title, ui_txt("1F 导诊地图", "1F Guide Map"));
    lv_obj_set_style_text_font(title, &ui_font_source_han_20, 0);
    lv_obj_set_style_text_color(title, COLOR_TEXT_NAVY, 0);

    lv_obj_t* legend = lv_obj_create(header);
    lv_obj_set_size(legend, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(legend, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(legend, 0, 0);
    lv_obj_set_style_pad_all(legend, 0, 0);
    lv_obj_set_layout(legend, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(legend, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(legend, 10, 0);
    map_add_legend_item(legend, lv_color_hex(0xF04B43),
                        ui_txt("B级节点", "Node"));
    map_add_legend_item(legend, lv_color_hex(0x43AD51),
                        ui_txt("目的地", "Destination"));
    map_add_legend_item(legend, lv_color_hex(0xF5B51B),
                        ui_txt("当前位置", "You"));
}

static lv_obj_t* map_add_logical_block(lv_obj_t* parent,
                                       const map_proj_t& proj,
                                       int32_t x, int32_t y,
                                       int32_t w, int32_t h,
                                       lv_color_t color,
                                       const char* text,
                                       lv_color_t text_color,
                                       bool corridor = false) {
    lv_coord_t x0, y0, x1, y1;
    map_proj_xy(proj, x, y, x0, y0);
    map_proj_xy(proj, x + w, y + h, x1, y1);
    lv_obj_t* block = lv_obj_create(parent);
    lv_obj_set_pos(block, x0, y0);
    lv_obj_set_size(block, LV_MAX(2, x1 - x0), LV_MAX(2, y1 - y0));
    lv_obj_set_style_bg_color(block, color, 0);
    lv_obj_set_style_bg_opa(block, corridor ? LV_OPA_70 : LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(block,
                                  corridor ? lv_color_hex(0xD4E2EA)
                                           : lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_width(block, corridor ? 1 : 2, 0);
    lv_obj_set_style_radius(block, corridor ? 18 : 14, 0);
    lv_obj_set_style_pad_all(block, 4, 0);
    lv_obj_clear_flag(block, LV_OBJ_FLAG_SCROLLABLE);

    if (text && *text) {
        lv_obj_t* label = lv_label_create(block);
        lv_label_set_text(label, text);
        // Labels retain the room width after language switching. Long English
        // names wrap and stay centered instead of extending outside the tile.
        lv_obj_set_width(label, LV_MAX(24, (x1 - x0) - 12));
        lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(label, ui_content_font(), 0);
        lv_obj_set_style_text_color(label, text_color, 0);
        lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(label);
    }
    return block;
}

static void map_add_visual_node(lv_obj_t* parent, const map_proj_t& proj,
                                int32_t logical_x, int32_t logical_y) {
    lv_coord_t x, y;
    map_proj_xy(proj, logical_x, logical_y, x, y);
    lv_obj_t* dot = lv_obj_create(parent);
    lv_obj_set_size(dot, 18, 18);
    lv_obj_set_pos(dot, x - 9, y - 9);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(0xF04B43), 0);
    lv_obj_set_style_border_color(dot, COLOR_WHITE, 0);
    lv_obj_set_style_border_width(dot, 2, 0);
    lv_obj_set_style_pad_all(dot, 0, 0);
    lv_obj_clear_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
}

static void create_left_map(lv_obj_t * parent) {
    map_cont = lv_obj_create(parent);
    lv_obj_set_size(map_cont, 0, LV_PCT(100));
    lv_obj_set_flex_grow(map_cont, 1);
    lv_obj_set_style_bg_opa(map_cont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(map_cont, 0, 0);
    lv_obj_set_style_pad_all(map_cont, 0, 0);
    lv_obj_add_flag(map_cont, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(map_cont, ui_event_sim_nfc, LV_EVENT_CLICKED, NULL);

    // 动态地图绘制层：所有节点/边/房间都挂到这里，ui_set_local_map 重建
    map_layer = lv_obj_create(map_cont);
    lv_obj_set_size(map_layer, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(map_layer, lv_color_hex(0xF8FBFD), 0);
    lv_obj_set_style_bg_opa(map_layer, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(map_layer, lv_color_hex(0xD8E7F0), 0);
    lv_obj_set_style_border_width(map_layer, 2, 0);
    lv_obj_set_style_radius(map_layer, 22, 0);
    lv_obj_set_style_pad_all(map_layer, 0, 0);
    lv_obj_clear_flag(map_layer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(map_layer, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t* loading = lv_label_create(map_layer);
    lv_label_set_text(loading, "地图加载中……");
    lv_obj_set_style_text_font(loading, &ui_font_source_han_20, 0);
    lv_obj_set_style_text_color(loading, COLOR_TEXT_NAVY, 0);
    lv_obj_center(loading);

    // Route line (hidden by default) —— 覆盖在地图之上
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

// 用后端局部地图数据重建左侧地图
void ui_set_local_map(const BackendLocalMap& map) {
    if (!map_layer) return;

    // 清空旧绘制
    map_nav_line = nullptr;
    lv_obj_clean(map_layer);
    active_map_proj_valid = false;
    map_block_register = nullptr;
    map_block_washroom = nullptr;
    map_block_lobby = nullptr;
    map_block_pharmacy = nullptr;
    map_block_ecg = nullptr;
    if (map.node_count == 0) {
        lv_obj_t* empty = lv_label_create(map_layer);
        lv_label_set_text(empty, "地图暂无数据");
        lv_obj_set_style_text_font(empty, &ui_font_source_han_20, 0);
        lv_obj_set_style_text_color(empty, COLOR_TEXT_NAVY, 0);
        lv_obj_center(empty);
        return;
    }

    lv_coord_t area_w = lv_obj_get_width(map_layer);
    lv_coord_t area_h = lv_obj_get_height(map_layer);
    if (area_w <= 0) area_w = 600;
    if (area_h <= 0) area_h = 600;
    const lv_coord_t pad = 16;
    const lv_coord_t map_header_h = 44;
    // The backend bounds describe the source data, while this UI uses a
    // proportional 800x620 symbolic floor-plan so the map fills and centers in
    // the available panel instead of being compressed into a shallow strip.
    const int32_t layout_bounds[4] = {0, 0, 800, 620};

    map_proj_t proj;
    if (!map_proj_init(proj, layout_bounds, area_w, area_h, pad, map_header_h)) {
        Serial.println("[UI] map bounds invalid, skip drawing");
        return;
    }
    active_map_proj = proj;
    active_map_proj_valid = true;

    // Header and legend preserve the original visual language while keeping
    // them outside the projected floor-plan content.
    map_add_header(map_layer, area_w);

    // Wide corridor shapes represent the reduced floor-plan road footprint,
    // rather than thin button-to-button connector lines.
    map_add_logical_block(map_layer, proj, 90, 240, 620, 100,
                          lv_color_hex(0xEAF2F6), nullptr, COLOR_TEXT_NAVY, true);
    // Vertical corridors stop before the room boundaries (top rooms end at
    // y=175, lower rooms start at y=400), leaving a visible separation gap.
    map_add_logical_block(map_layer, proj, 205, 182, 90, 210,
                          lv_color_hex(0xEAF2F6), nullptr, COLOR_TEXT_NAVY, true);
    map_add_logical_block(map_layer, proj, 355, 182, 90, 210,
                          lv_color_hex(0xEAF2F6), nullptr, COLOR_TEXT_NAVY, true);
    map_add_logical_block(map_layer, proj, 505, 182, 90, 210,
                          lv_color_hex(0xEAF2F6), nullptr, COLOR_TEXT_NAVY, true);

    // Large rooms sit along the corridor edges like a compact floor plan.
    map_add_logical_block(map_layer, proj, 30, 400, 220, 135,
                          lv_color_hex(0x5B9BD5),
                          ui_txt("内科诊室", "Internal Medicine"), COLOR_WHITE);
    map_add_logical_block(map_layer, proj, 550, 400, 220, 135,
                          lv_color_hex(0x6E9BC8),
                          ui_txt("候诊区", "Waiting Area"), COLOR_WHITE);

    // ECG moves to the top center; the green lobby entrance moves to the lower
    // center through the backend room override below.
    map_block_ecg = map_add_logical_block(map_layer, proj, 320, 40, 160, 135,
                          lv_color_hex(0x2D8FE6),
                          ui_txt("心电图室", "ECG Room"), COLOR_WHITE);

    // ECG is a local demo destination not present in the current backend graph.
    // Give it a persistent neutral branch so it participates in the layout.
    lv_coord_t ecg_x0, ecg_y0, ecg_x1, ecg_y1;
    map_proj_xy(proj, 400, 290, ecg_x0, ecg_y0);
    map_proj_xy(proj, 400, 170, ecg_x1, ecg_y1);
    map_decor_edge_points[0] = {ecg_x0, ecg_y0};
    map_decor_edge_points[1] = {ecg_x1, ecg_y1};
    lv_obj_t* ecg_edge = lv_line_create(map_layer);
    lv_line_set_points(ecg_edge, map_decor_edge_points, 2);
    lv_obj_set_style_line_width(ecg_edge, 6, 0);
    lv_obj_set_style_line_color(ecg_edge, lv_color_hex(0x9AA7B0), 0);
    lv_obj_set_style_line_rounded(ecg_edge, true, 0);

    // ── ① 房间 / 文字特性 ────────────────────────────────
    for (int i = 0; i < map.feature_count; i++) {
        const MapFeature& f = map.features[i];
        if (strcmp(f.type, "room") == 0) {
            int32_t x=f.x, y=f.y, w=f.w, h=f.h;
            if (strcmp(f.id, "ROOM_1F_REGISTER") == 0) { x=20;  y=40;  w=180; h=135; }
            if (strcmp(f.id, "ROOM_1F_LOBBY") == 0)    { x=310; y=400; w=180; h=135; }
            if (strcmp(f.id, "ROOM_1F_PHARMACY") == 0) { x=600; y=40;  w=180; h=135; }
            lv_obj_t* room = map_add_logical_block(map_layer, proj, x, y, w, h,
                                  map_css_color(f.fill), f.name,
                                  map_css_color(f.text_color));
            if (strcmp(f.id, "ROOM_1F_REGISTER") == 0) map_block_register=room;
            if (strcmp(f.id, "ROOM_1F_LOBBY") == 0) map_block_lobby=room;
            if (strcmp(f.id, "ROOM_1F_PHARMACY") == 0) map_block_pharmacy=room;
        } else if (strcmp(f.type, "label") == 0) {
            if (strcmp(f.id, "ROOM_1F_WASH") == 0) {
                map_block_washroom = map_add_logical_block(
                    map_layer, proj, 210, 40, 100, 135,
                    lv_color_hex(0x3EB5D8), f.name, COLOR_WHITE);
                continue;
            }
            lv_coord_t x, y;
            map_proj_xy(proj, f.x, f.y, x, y);
            lv_obj_t* lbl = lv_label_create(map_layer);
            lv_label_set_text(lbl, f.name);
            lv_obj_set_style_text_font(lbl, ui_content_font(), 0);
            lv_obj_set_style_text_color(lbl, map_css_color(f.fill), 0);
            lv_obj_set_pos(lbl, x, y);
        }
    }

    // ── ② 边（连线）──────────────────────────────────────
    for (int i = 0; i < map.edge_count; i++) {
        const MapEdge& e = map.edges[i];
        // 查找起止节点坐标
        const MapNode* from = nullptr;
        const MapNode* to = nullptr;
        for (int j = 0; j < map.node_count; j++) {
            if (strcmp(map.nodes[j].id, e.from) == 0) from = &map.nodes[j];
            if (strcmp(map.nodes[j].id, e.to) == 0) to = &map.nodes[j];
        }
        if (!from || !to) continue;

        lv_coord_t x0, y0, x1, y1;
        int32_t from_x, from_y, to_x, to_y;
        map_visual_node_xy(*from, from_x, from_y);
        map_visual_node_xy(*to, to_x, to_y);
        map_proj_xy(proj, from_x, from_y, x0, y0);
        map_proj_xy(proj, to_x, to_y, x1, y1);

        // 跨楼层边用电梯/楼梯色，同层用灰
        lv_color_t line_color = lv_color_hex(0x9AA7B0);
        if (e.floor_change[0]) {
            line_color = (strcmp(e.floor_change, "elevator") == 0)
                         ? lv_color_hex(0x9C27B0)
                         : lv_color_hex(0x795548);
        }

        map_edge_points[i][0] = {x0, y0};
        map_edge_points[i][1] = {x1, y1};
        lv_obj_t* line = lv_line_create(map_layer);
        lv_line_set_points(line, map_edge_points[i], 2);
        lv_obj_set_style_line_width(line, 6, 0);
        lv_obj_set_style_line_color(line, line_color, 0);
        lv_obj_set_style_line_rounded(line, true, 0);
    }

    // ── ③ 节点（圆点 + 名称）─────────────────────────────
    for (int i = 0; i < map.node_count; i++) {
        const MapNode& n = map.nodes[i];
        lv_coord_t x, y;
        int32_t visual_x, visual_y;
        map_visual_node_xy(n, visual_x, visual_y);
        map_proj_xy(proj, visual_x, visual_y, x, y);

        bool is_center = (strcmp(n.id, map.center) == 0);
        lv_coord_t r = is_center ? 13 : 10;

        lv_obj_t* dot = lv_obj_create(map_layer);
        lv_obj_set_size(dot, r * 2, r * 2);
        lv_obj_set_pos(dot, x - r, y - r);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot,
                                  is_center ? lv_color_hex(0xF5B51B)
                                            : map_node_color(n.type), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(dot, is_center ? 3 : 2, 0);
        lv_obj_set_style_border_color(dot, COLOR_WHITE, 0);
        lv_obj_set_style_pad_all(dot, 0, 0);

        // 中心节点 = 当前位置标记
        if (is_center) {
            lv_obj_set_style_shadow_width(dot, 14, 0);
            lv_obj_set_style_shadow_color(dot, COLOR_RED, 0);
            lv_obj_set_style_shadow_opa(dot, LV_OPA_60, 0);
        }

        // Intermediate device names are long and densely spaced. Drawing all of
        // them makes the map unreadable; rooms already carry destination labels.
        // Only mark this terminal's current position on the node layer.
        if (is_center) {
            lv_obj_t* lbl = lv_label_create(map_layer);
            lv_label_set_text(lbl, ui_txt("当前位置", "You are here"));
            lv_obj_set_style_text_font(lbl, ui_content_font(), 0);
            lv_obj_set_style_text_color(lbl, COLOR_RED, 0);
            lv_obj_set_pos(lbl, x - 55, y + r + 4);
            lv_obj_set_width(lbl, 110);
            lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
        }
    }

    // Local demo destinations that are not yet represented by backend nodes.
    map_add_visual_node(map_layer, proj, 270, 170); // washroom
    map_add_visual_node(map_layer, proj, 400, 170); // ECG room

    Serial.printf("[UI] local map drawn: %d nodes, %d edges, %d features\n",
                  map.node_count, map.edge_count, map.feature_count);
    map_update_navigation_highlight(_ui_state == UI_STATE_NAVIGATING ||
                                    _ui_state == UI_STATE_VOICE);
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
    lv_obj_set_style_pad_row(cont_right_nav, 14, 0);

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
    ui_draw_nav_arrow("向右");



    // ── 「请向右走」—— 40px 粗体 ────────────────────────────
    lbl_nav_direction = lv_label_create(cont_right_nav);
    lv_label_set_text(lbl_nav_direction, ui_txt("请向右转", "Turn right"));
    lv_obj_set_style_text_color(lbl_nav_direction, COLOR_BLACK, 0);
    lv_obj_set_style_text_font(lbl_nav_direction, &ui_font_source_han_40, 0);

    // ── 分步导引：正式描述行进距离与后续转向 ─────────────────
    nav_guidance_row = lv_obj_create(cont_right_nav);
    lv_obj_set_width(nav_guidance_row, LV_PCT(92));
    lv_obj_set_height(nav_guidance_row, LV_SIZE_CONTENT);
    lv_obj_set_style_bg_opa(nav_guidance_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(nav_guidance_row, 0, 0);
    lv_obj_set_style_pad_all(nav_guidance_row, 0, 0);
    lv_obj_set_style_pad_column(nav_guidance_row, 14, 0);
    lv_obj_set_layout(nav_guidance_row, LV_LAYOUT_FLEX);
    lv_obj_set_flex_flow(nav_guidance_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(nav_guidance_row, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lbl_nav_guidance = lv_label_create(nav_guidance_row);
    lv_obj_set_width(lbl_nav_guidance, 0);
    lv_obj_set_flex_grow(lbl_nav_guidance, 1);
    lv_label_set_long_mode(lbl_nav_guidance, LV_LABEL_LONG_WRAP);
    lv_label_set_text(lbl_nav_guidance, "");
    lv_obj_set_style_text_align(lbl_nav_guidance, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(lbl_nav_guidance, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_text_font(lbl_nav_guidance, ui_content_font(), 0);

    lv_obj_t * btn_nav_replay = lv_btn_create(nav_guidance_row);
    lv_obj_set_size(btn_nav_replay, 118, 58);
    lv_obj_set_style_radius(btn_nav_replay, 29, 0);
    lv_obj_set_style_bg_color(btn_nav_replay, lv_color_hex(0x2479A8), 0);
    lv_obj_set_style_bg_color(btn_nav_replay, lv_color_hex(0x185C82), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(btn_nav_replay, 0, 0);
    lv_obj_add_event_cb(btn_nav_replay, ui_event_btn_nav_replay, LV_EVENT_CLICKED, nullptr);
    lbl_nav_replay = lv_label_create(btn_nav_replay);
    lv_label_set_text(lbl_nav_replay, ui_txt("播报", "Replay"));
    lv_obj_set_style_text_color(lbl_nav_replay, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(lbl_nav_replay, &ui_font_source_han_20, 0);
    lv_obj_center(lbl_nav_replay);
    lv_obj_add_flag(nav_guidance_row, LV_OBJ_FLAG_HIDDEN);

    // ── 「目的地：心电图室」—— 20px ─────────────────────────
    lbl_nav_destination = lv_label_create(cont_right_nav);
    lv_label_set_text(lbl_nav_destination, ui_txt("目的地：心电图室", "Destination: ECG Room"));
    lv_obj_set_style_text_color(lbl_nav_destination, COLOR_BLACK, 0);
    lv_obj_set_style_text_font(lbl_nav_destination, ui_content_font(), 0);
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
    lv_obj_set_style_pad_hor(footer, 24, 0);

    static lv_coord_t footer_cols[] = {
        220, 64, 64, 64, 210, 220, 220, LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST
    };
    static lv_coord_t footer_rows[] = { 100, LV_GRID_TEMPLATE_LAST };
    lv_obj_set_layout(footer, LV_LAYOUT_GRID);
    lv_obj_set_grid_dsc_array(footer, footer_cols, footer_rows);
    lv_obj_set_style_pad_column(footer, 10, 0);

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
    lv_obj_set_width(lbl_status_text, 188);
    lv_label_set_long_mode(lbl_status_text, LV_LABEL_LONG_DOT);
    lv_label_set_text(lbl_status_text, ui_txt("待机中……", "Standby..."));
    lv_obj_set_style_text_color(lbl_status_text, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_text_font(lbl_status_text, &ui_font_source_han_20, 0);

    // ── 固定按钮区：播报 / 翻译 / 复位 / 语音 / 紧急求助 ─────────────
    btn_speaker_footer = lv_btn_create(footer);
    lv_obj_set_size(btn_speaker_footer, 64, 64);
    lv_obj_set_style_bg_color(btn_speaker_footer, COLOR_WHITE, 0);
    lv_obj_set_style_bg_color(btn_speaker_footer, lv_color_hex(0xD7ECF8), LV_STATE_PRESSED);
    lv_obj_set_style_radius(btn_speaker_footer, 32, 0);
    lv_obj_set_style_border_width(btn_speaker_footer, 2, 0);
    lv_obj_set_style_border_color(btn_speaker_footer, lv_color_hex(0xC0C0C0), 0);
    lv_obj_set_style_shadow_width(btn_speaker_footer, 0, 0);
    lv_obj_add_event_cb(btn_speaker_footer, ui_event_btn_speaker, LV_EVENT_ALL, NULL);
    lv_obj_set_grid_cell(btn_speaker_footer,
                         LV_GRID_ALIGN_CENTER, 1, 1,
                         LV_GRID_ALIGN_CENTER, 0, 1);
    lbl_speaker_footer = lv_label_create(btn_speaker_footer);
    lv_label_set_text(lbl_speaker_footer, LV_SYMBOL_VOLUME_MAX);
    lv_obj_set_style_text_color(lbl_speaker_footer, COLOR_TEXT_NAVY, 0);
    lv_obj_set_align(lbl_speaker_footer, LV_ALIGN_CENTER);

    // 大字模式放在声音与中/英切换之间。只放大内容区的重要文字，地图
    // 图块依靠换行自适应，避免按固定比例缩放整屏造成裁切。
    btn_large_text_footer = lv_btn_create(footer);
    lv_obj_set_size(btn_large_text_footer, 64, 64);
    lv_obj_set_style_bg_color(btn_large_text_footer, COLOR_WHITE, 0);
    lv_obj_set_style_bg_color(btn_large_text_footer, lv_color_hex(0xD7ECF8), LV_STATE_PRESSED);
    lv_obj_set_style_radius(btn_large_text_footer, 32, 0);
    lv_obj_set_style_border_width(btn_large_text_footer, 2, 0);
    lv_obj_set_style_border_color(btn_large_text_footer, lv_color_hex(0xC0C0C0), 0);
    lv_obj_set_style_shadow_width(btn_large_text_footer, 0, 0);
    lv_obj_add_event_cb(btn_large_text_footer, ui_event_btn_large_text, LV_EVENT_CLICKED, NULL);
    lv_obj_set_grid_cell(btn_large_text_footer,
                         LV_GRID_ALIGN_CENTER, 2, 1,
                         LV_GRID_ALIGN_CENTER, 0, 1);
    lbl_large_text_footer = lv_label_create(btn_large_text_footer);
    lv_label_set_text(lbl_large_text_footer, "大");
    lv_obj_set_style_text_color(lbl_large_text_footer, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_text_font(lbl_large_text_footer, &ui_font_source_han_32, 0);
    lv_obj_center(lbl_large_text_footer);

    lv_obj_t * btn_translate = lv_btn_create(footer);
    lv_obj_set_size(btn_translate, 64, 64);
    lv_obj_set_style_bg_color(btn_translate, COLOR_WHITE, 0);
    lv_obj_set_style_bg_color(btn_translate, lv_color_hex(0xE0E0E0), LV_STATE_PRESSED);
    lv_obj_set_style_radius(btn_translate, 32, 0);
    lv_obj_set_style_border_width(btn_translate, 2, 0);
    lv_obj_set_style_border_color(btn_translate, lv_color_hex(0xC0C0C0), 0);
    lv_obj_set_style_shadow_width(btn_translate, 0, 0);
    lv_obj_add_event_cb(btn_translate, ui_event_btn_translate, LV_EVENT_CLICKED, NULL);
    lv_obj_set_grid_cell(btn_translate,
                         LV_GRID_ALIGN_CENTER, 3, 1,
                         LV_GRID_ALIGN_CENTER, 0, 1);
    lv_obj_t * translate_lbl = lv_label_create(btn_translate);
    lv_label_set_text(translate_lbl, "中/A");
    lv_obj_set_style_text_color(translate_lbl, COLOR_TEXT_NAVY, 0);
    lv_obj_set_style_text_font(translate_lbl, &ui_font_source_han_20, 0);
    lv_obj_set_align(translate_lbl, LV_ALIGN_CENTER);

    btn_reset_footer = lv_btn_create(footer);
    lv_obj_set_size(btn_reset_footer, 210, 72);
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
                         LV_GRID_ALIGN_CENTER, 4, 1,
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
    lv_obj_set_size(btn_voice_footer, 220, 72);
    lv_obj_set_style_bg_color(btn_voice_footer, lv_color_hex(0x3EB5D8), 0);
    lv_obj_set_style_bg_color(btn_voice_footer, lv_color_hex(0x2A9AB8), LV_STATE_PRESSED);
    lv_obj_set_style_radius(btn_voice_footer, 36, 0);
    lv_obj_set_style_border_width(btn_voice_footer, 0, 0);
    lv_obj_set_style_shadow_width(btn_voice_footer, 0, 0);
    lv_obj_add_event_cb(btn_voice_footer, ui_event_btn_voice, LV_EVENT_CLICKED, NULL);
    lv_obj_set_grid_cell(btn_voice_footer,
                         LV_GRID_ALIGN_CENTER, 5, 1,
                         LV_GRID_ALIGN_CENTER, 0, 1);
    lbl_voice_footer = lv_label_create(btn_voice_footer);
    lv_label_set_text(lbl_voice_footer, ui_txt("语音咨询", "Voice"));
    lv_obj_set_style_text_color(lbl_voice_footer, COLOR_WHITE, 0);
    lv_obj_set_style_text_font(lbl_voice_footer, &ui_font_source_han_32, 0);
    lv_obj_set_align(lbl_voice_footer, LV_ALIGN_CENTER);
    lv_obj_add_flag(btn_voice_footer, LV_OBJ_FLAG_HIDDEN);

    // ── 右：深红「紧急求助」按钮 ──────────────────────────────
    lv_obj_t * btn_sos = lv_btn_create(footer);
    lv_obj_set_size(btn_sos, 220, 72);
    lv_obj_set_style_bg_color(btn_sos, lv_color_hex(0xB01C1C), 0);
    lv_obj_set_style_bg_color(btn_sos, lv_color_hex(0x8A1414), LV_STATE_PRESSED);
    lv_obj_set_style_radius(btn_sos, 36, 0);
    lv_obj_set_style_border_width(btn_sos, 0, 0);
    lv_obj_set_style_shadow_width(btn_sos, 0, 0);
    lv_obj_add_event_cb(btn_sos, ui_event_btn_sos, LV_EVENT_CLICKED, NULL);
    lv_obj_set_grid_cell(btn_sos,
                         LV_GRID_ALIGN_END, 6, 1,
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
    ui_cancel_nav_exit_prompt();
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
    ui_draw_nav_arrow("向右");
    map_update_navigation_highlight(false);

    lv_label_set_text(lbl_status_text, ui_txt("待机中……", "Standby..."));

    // footer：复位与紧急求助常驻，语音按钮待识别用户后出现
    lv_obj_clear_flag(btn_reset_footer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(btn_voice_footer,   LV_OBJ_FLAG_HIDDEN);
    ui_set_footer_voice_text(ui_txt("语音咨询", "Voice"));
    ui_set_voice_recording_visual(false);
}

void ui_set_state_navigating(void) {
    ui_cancel_nav_exit_prompt();
    _ui_state = UI_STATE_NAVIGATING;
    _user_identified = true;

    lv_obj_add_flag(cont_right_idle,  LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(cont_right_voice, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(cont_right_sos,   LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(cont_right_nav,  LV_OBJ_FLAG_HIDDEN);

    // The old fixed L-shaped route was unrelated to backend map coordinates and
    // obscured the actual map. Keep it hidden until a real step geometry is used.
    lv_obj_add_flag(map_route_line, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(map_route_head, LV_OBJ_FLAG_HIDDEN);
    map_update_navigation_highlight(true);

    ui_update_patient_status();

    // footer：显示语音咨询，位置在复位和紧急求助之间
    lv_obj_clear_flag(btn_reset_footer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(btn_voice_footer, LV_OBJ_FLAG_HIDDEN);
    ui_set_footer_voice_text(ui_txt("语音咨询", "Voice"));
    ui_set_voice_recording_visual(false);
    ui_start_nav_exit_timer();
}

void ui_set_state_voice(void) {
    ui_cancel_nav_exit_prompt();
    ui_reset_voice_demo();
    _ui_state = UI_STATE_VOICE;
    _user_identified = true;

    lv_obj_add_flag(cont_right_idle, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(cont_right_nav,  LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(cont_right_sos,  LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(cont_right_voice, LV_OBJ_FLAG_HIDDEN);

    lv_obj_add_flag(map_route_line, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(map_route_head, LV_OBJ_FLAG_HIDDEN);
    map_update_navigation_highlight(true);

    ui_update_patient_status();

    // footer：同一个语音按钮与右侧语音按钮同步
    lv_obj_clear_flag(btn_reset_footer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(btn_voice_footer, LV_OBJ_FLAG_HIDDEN);
    ui_set_footer_voice_text(ui_txt("停止识别", "Stop"));
    ui_set_voice_recording_visual(true);
}

void ui_set_state_sos(void) {
    ui_cancel_nav_exit_prompt();
    _ui_state = UI_STATE_SOS;

    lv_obj_add_flag(cont_right_idle,  LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(cont_right_nav,   LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(cont_right_voice, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(cont_right_sos, LV_OBJ_FLAG_HIDDEN);

    lv_obj_add_flag(map_route_line, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(map_route_head, LV_OBJ_FLAG_HIDDEN);
    map_update_navigation_highlight(false);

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

void ui_set_nav_info(const char* direction, const char* destination,
                     const char* guidance_cn, const char* guidance_en) {
    if (direction && direction != _nav_direction_cn) {
        snprintf(_nav_direction_cn, sizeof(_nav_direction_cn), "%s", direction);
    }
    if (destination && destination != _nav_destination_cn) {
        snprintf(_nav_destination_cn, sizeof(_nav_destination_cn), "%s", destination);
    }
    if (guidance_cn && guidance_cn != _nav_guidance_cn) {
        snprintf(_nav_guidance_cn, sizeof(_nav_guidance_cn), "%s", guidance_cn);
    } else if (!guidance_cn) {
        _nav_guidance_cn[0] = '\0';
    }
    if (guidance_en && guidance_en != _nav_guidance_en) {
        snprintf(_nav_guidance_en, sizeof(_nav_guidance_en), "%s", guidance_en);
    } else if (!guidance_en) {
        _nav_guidance_en[0] = '\0';
    }
    const bool washroom = destination && strcmp(destination, "洗手间") == 0;
    ui_set_map_route(washroom);
    ui_draw_nav_arrow(direction);

    if (lbl_nav_direction && direction) {
        lv_label_set_text(lbl_nav_direction, ui_nav_heading(direction));
    }
    if (lbl_nav_guidance) {
        const char* guidance = _ui_english ? _nav_guidance_en : _nav_guidance_cn;
        if (guidance && *guidance) {
            lv_label_set_text(lbl_nav_guidance, guidance);
            if (nav_guidance_row) lv_obj_clear_flag(nav_guidance_row, LV_OBJ_FLAG_HIDDEN);
        } else {
            if (nav_guidance_row) lv_obj_add_flag(nav_guidance_row, LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (lbl_nav_replay) lv_label_set_text(lbl_nav_replay, ui_txt("播报", "Replay"));
    if (lbl_nav_destination && destination) {
        // 格式化目的地显示
        char dest_text[64];
        snprintf(dest_text, sizeof(dest_text), _ui_english ? "Destination: %s" : "目的地：%s", ui_dest_text(destination));
        lv_label_set_text(lbl_nav_destination, dest_text);
    }
    if (_ui_state == UI_STATE_NAVIGATING || _ui_state == UI_STATE_VOICE) {
        map_update_navigation_highlight(true);
    }
}

void ui_set_patient_info(const char* name_cn, const char* name_en) {
    snprintf(_patient_name_cn, sizeof(_patient_name_cn), "%s",
             (name_cn && *name_cn) ? name_cn : "演示用户");
    snprintf(_patient_name_en, sizeof(_patient_name_en), "%s",
             (name_en && *name_en) ? name_en : "Demo User");
    if (_user_identified) ui_update_patient_status();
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
    if (btn_voice_toggle) lv_obj_remove_state(btn_voice_toggle, LV_STATE_DISABLED);
    if (btn_voice_footer) lv_obj_remove_state(btn_voice_footer, LV_STATE_DISABLED);
}

void ui_set_voice_callbacks(voice_start_fn start_cb,
                             voice_stop_fn  stop_cb,
                             voice_is_rec_fn is_rec_cb) {
    _voice_start_cb  = start_cb;
    _voice_stop_cb   = stop_cb;
    _voice_is_rec_cb = is_rec_cb;
}

void ui_set_audio_prompt_callback(audio_prompt_fn prompt_cb) {
    _audio_prompt_cb = prompt_cb;
}

void ui_set_audio_volume_callbacks(audio_volume_get_fn get_volume_cb,
                                   audio_volume_set_fn set_volume_cb,
                                   audio_mute_toggle_fn toggle_mute_cb,
                                   audio_is_muted_fn is_muted_cb) {
    _audio_volume_get_cb = get_volume_cb;
    _audio_volume_set_cb = set_volume_cb;
    _audio_mute_toggle_cb = toggle_mute_cb;
    _audio_is_muted_cb = is_muted_cb;
    ui_update_speaker_icon();
}

void ui_refresh_audio_state(void) {
    ui_update_speaker_icon();
}
