/**
 * @file main.cpp
 * @brief SmartSync 智环引诊终端 —— 主程序
 * @version 3.0
 *
 * 功能模块：
 *   ① Wi-Fi  ：首次上电启动 AP 配网热点，手机扫码填写凭据后自动保存并重连；
 *               已有凭据时直接连接，断线自动重连（wifi_manager）
 *   ② NFC 刷卡：RC522 非阻塞轮询，内置防抖，刷卡后回调切换导航状态（nfc_reader）
 *   ③ 语音识别：点击「语音咨询」按钮开始录音，点击「停止识别」上传讯飞 ASR（voice_asr）
 *   ④ LVGL UI ：三态切换（待机 / 导航 / 语音咨询）
 *
 * 引脚定义（如需修改，请编辑各模块头文件中的宏）：
 *   RC522  : RST=28  SS=29  SCK=32  MOSI=33  MISO=34  → nfc_reader.h
 *   音频   : ES8311 标准 I2S（MCLK=13/BCLK=12/LRCK=10/DIN=11/DOUT=9）
 *   触摸屏 : 见 pins_config.h
 *   屏幕   : MIPI-DSI（由 lvgl_sw_rotation() 驱动）
 *
 * Wi-Fi 配网说明：
 *   首次上电（或凭据被清除后）：
 *     → 设备启动 AP 热点 "SmartGuide_Config"（密码 12345678）
 *     → 手机连接热点后，浏览器访问 http://192.168.4.1/
 *     → 填写目标 Wi-Fi SSID 和密码，提交后设备自动重启连接
 *   换网络：
 *     → 连接设备 IP 访问 http://<设备IP>/reset 清除凭据，重新配网
 */

#include <Arduino.h>
#include "lvgl.h"
#include "pins_config.h"
#include "lvgl/lvgl_port_v9.h"
#include "ui/ui.h"
#include "network/wifi_manager.h"
#include "network/backend_client.h"
#include "network/map_cache.h"
#include "ESP_HostedOTA.h"
#include "network/nfc_reader.h"
#include "voice/voice_asr.h"
#include "audio_player.h"

// ======================================================
//  外部 C 函数声明（由厂商驱动提供）
// ======================================================
#ifdef __cplusplus
extern "C" {
#endif
void lvgl_sw_rotation(void);
void my_trace(const char* msg);
#ifdef __cplusplus
}
#endif

void my_trace(const char* msg) {
    Serial.println(msg);
    Serial.flush();
}

// ======================================================
//  NFC 刷卡回调
//  nfc_reader 检测到卡片后调用此函数（已内置防抖）
// ======================================================
static SemaphoreHandle_t backend_mutex = nullptr;
static volatile bool navigation_task_running = false;
static BackendLocalMap network_local_map;
static String pending_navigation_uid;

// 音量开关属于当前刷卡用户，不再是所有患者共享的全局偏好。
// 仅保存本次开机期间最近使用的卡，既避免保存完整 UID 到 Flash，
// 也防止某位用户静音后影响下一位用户的自动播报。
struct UserAudioPreference {
    String uid;
    bool muted = false;
};
static constexpr size_t USER_AUDIO_PREF_COUNT = 12;
static UserAudioPreference user_audio_prefs[USER_AUDIO_PREF_COUNT];
static int current_audio_pref = -1;
static size_t next_audio_pref_slot = 0;

static void select_user_audio_preference(const String& identity_key,
                                         const String& display_name) {
    current_audio_pref = -1;
    for (size_t i = 0; i < USER_AUDIO_PREF_COUNT; ++i) {
        if (user_audio_prefs[i].uid == identity_key) {
            current_audio_pref = (int)i;
            break;
        }
    }
    if (current_audio_pref < 0) {
        current_audio_pref = (int)next_audio_pref_slot;
        next_audio_pref_slot = (next_audio_pref_slot + 1) % USER_AUDIO_PREF_COUNT;
        user_audio_prefs[current_audio_pref].uid = identity_key;
        user_audio_prefs[current_audio_pref].muted = false; // 新用户默认自动播报
    }
    audio_player_set_muted(user_audio_prefs[current_audio_pref].muted);
    Serial.printf("[Audio] User %s preference: %s\n",
                  display_name.c_str(),
                  user_audio_prefs[current_audio_pref].muted ? "muted" : "auto-play");
}

static bool toggle_current_user_audio(void) {
    bool muted = audio_player_toggle_muted();
    if (current_audio_pref >= 0) {
        user_audio_prefs[current_audio_pref].muted = muted;
    }
    return muted;
}

static void navigation_task(void* arg) {
    (void)arg;
    String uid = pending_navigation_uid;
    BackendNavigationResult nav;
    bool ok = false;
    if (backend_mutex && xSemaphoreTake(backend_mutex, portMAX_DELAY) == pdTRUE) {
        ok = backend_client_navigate_nfc(uid, nav);
        xSemaphoreGive(backend_mutex);
    }
    if (!ok) {
        Serial.printf("[NFC 回调] UID=%s -> 后端导航失败\n", uid.c_str());
    } else {
        // In demo mode one physical card may generate different virtual users;
        // include the displayed identity so their mute choices remain separate.
        select_user_audio_preference(uid + "|" + nav.display_name,
                                     nav.display_name);
        Serial.printf("[NFC 回调] UID=%s -> 目的地: %s\n",
                      uid.c_str(), nav.destination.c_str());
        if (lvgl_port_lock(-1)) {
            ui_set_patient_info(nav.display_name.c_str(), nav.display_name_en.c_str());
            ui_set_nav_info(nav.direction.c_str(), nav.destination.c_str(),
                            nav.guidance_cn.c_str(), nav.guidance_en.c_str());
            ui_set_state_navigating();
            ui_refresh_audio_state();
            lvgl_port_unlock();
        }
        const char* spoken_instruction = nav.guidance_cn.c_str();
        if (!spoken_instruction || !*spoken_instruction) {
            spoken_instruction = "请按路线前行";
            if (nav.direction == "向左") spoken_instruction = "请向左走";
            else if (nav.direction == "向右") spoken_instruction = "请向右走";
            else if (nav.direction == "向前") spoken_instruction = "请直行";
            else if (nav.direction == "向后") spoken_instruction = "请掉头";
        }
        voice_tts_speak(spoken_instruction);
    }
    navigation_task_running = false;
    vTaskDelete(nullptr);
}

static void on_card_read(const String& uid) {
    if (navigation_task_running) {
        Serial.println("[NFC] Navigation request already running; card ignored.");
        return;
    }
    pending_navigation_uid = uid;
    navigation_task_running = true;
    BaseType_t created = xTaskCreate(navigation_task, "nfc_nav", 16384,
                                     nullptr, 4, nullptr);
    if (created != pdPASS) {
        navigation_task_running = false;
        Serial.println("[NFC] Cannot create navigation task.");
    }
}
// ======================================================
//  语音识别回调
//  ASR 识别完成后调用此函数
// ======================================================
static void on_asr_result(const String& text) {
    Serial.printf("[ASR 回调] 识别结果: \"%s\"\n", text.c_str());
    if (text.length() > 0) audio_player_play_prompt(text.c_str());

    if (lvgl_port_lock(-1)) {
        ui_set_asr_result(text.length() > 0
                          ? text.c_str()
                          : "（未识别到内容，请重试）");
        lvgl_port_unlock();
    }
}

// ======================================================
//  setup()
// ======================================================
static volatile bool network_services_started = false;
static volatile bool network_services_task_running = false;
static unsigned long last_network_attempt_ms = 0;
static constexpr unsigned long NETWORK_RETRY_INTERVAL_MS = 30000;

// ESP-Hosted C6 协处理器 OTA 更新开关。
// 默认关闭：C6 当前固件（2.12.3）已能正常驱动 Wi-Fi，而 OTA 更新源
// espressif.github.io 在无 VPN 的现场网络不可达，会卡住启动并导致
// Wi-Fi 反复断连、屏幕闪烁/黑屏。如确需升级 C6 固件，置 1 并在有网络环境下使用。
#ifndef SMARTSYNC_ENABLE_HOSTED_OTA
#define SMARTSYNC_ENABLE_HOSTED_OTA 0
#endif

// 独立联网任务：在 16KB 栈上执行 HTTPS 登录/拉图/OTA，
// 避免在 Arduino loopTask（默认 8KB）中跑 TLS 导致栈溢出。
static void network_services_task(void* arg) {
    (void)arg;

#if SMARTSYNC_ENABLE_HOSTED_OTA
    Serial.println("[NET] Checking ESP-Hosted C6 firmware...");
    if (updateEspHostedSlave()) {
        Serial.println("[NET] ESP-Hosted C6 update complete. Restarting...");
        vTaskDelay(pdMS_TO_TICKS(500));
        ESP.restart();
    }
#else
    Serial.println("[NET] ESP-Hosted C6 OTA disabled (SMARTSYNC_ENABLE_HOSTED_OTA=0)");
#endif

    configTime(8 * 3600, 0, "pool.ntp.org", "time.aliyun.com");
    Serial.println("[NET] NTP 时间同步已启动");
    bool login_ok = false;
    bool map_ok = false;
    if (backend_mutex && xSemaphoreTake(backend_mutex, portMAX_DELAY) == pdTRUE) {
        login_ok = backend_client_login();
        xSemaphoreGive(backend_mutex);
    }
    if (!login_ok) {
        Serial.println("[NET] ⚠ 终端登录失败，稍后重试");
    }

    // 拉取局部地图（以本子站注册的 B 级节点为中心），并重建左侧地图
    if (login_ok && backend_mutex &&
        xSemaphoreTake(backend_mutex, portMAX_DELAY) == pdTRUE) {
        map_ok = backend_client_fetch_local_map(2, network_local_map);
        xSemaphoreGive(backend_mutex);
    }
    if (map_ok) {
        Serial.printf("[NET] 局部地图 v%d 拉取成功，中心节点: %s (%s)\n",
                      network_local_map.version, network_local_map.center,
                      network_local_map.station);
        if (lvgl_port_lock(-1)) {
            ui_set_local_map(network_local_map);
            lvgl_port_unlock();
        }
    } else {
        Serial.println("[NET] ⚠ 局部地图拉取失败（保留当前本地地图，稍后重试）");
    }
    network_services_started = login_ok && map_ok;
    network_services_task_running = false;
    vTaskDelete(nullptr);
}

static void start_network_services_once() {
    if (network_services_started || network_services_task_running ||
        !wifi_manager_is_connected() ||
        xTaskGetSchedulerState() != taskSCHEDULER_RUNNING) return;

    unsigned long now = millis();
    if (last_network_attempt_ms != 0 &&
        now - last_network_attempt_ms < NETWORK_RETRY_INTERVAL_MS) return;

    network_services_task_running = true;
    last_network_attempt_ms = now;
    BaseType_t ok = xTaskCreate(network_services_task,
                                "net_svc",
                                16384,
                                nullptr,
                                4,
                                nullptr);
    if (ok != pdPASS) {
        network_services_task_running = false;
        Serial.println("[NET] ⚠ 创建联网任务失败");
    }
}
void setup() {
    Serial.begin(115200);
    Serial.setDebugOutput(true);
    // 仅留少量上电稳定时间；原 2 秒延时只方便打开串口监视器，
    // 会让用户误以为屏幕或地图仍在加载。
    delay(300);

    Serial.println("\n\n=======================================");
    Serial.println("SmartSync 智环引诊终端 v3.0 启动...");
    Serial.printf("PSRAM: %d Bytes / 空闲堆: %d Bytes\n",
                  ESP.getPsramSize(), ESP.getFreeHeap());
    Serial.println("=======================================");

    // NFC 回归二分诊断：在屏幕、触摸、地图、音频和 Wi-Fi 之前初始化 RC522。
    // 只调整初始化位置，不改变引脚、SPI 参数或读卡时序。由最早 VersionReg
    // 判断故障是否由屏幕/触摸初始化链路引入。
    Serial.println("[INIT] ⓪ 屏幕前初始化 NFC 读卡器...");
    bool nfc_ok = nfc_reader_begin(on_card_read);
    Serial.printf("[INIT] NFC 屏幕前初始化%s，VersionReg=0x%02X\n",
                  nfc_ok ? "成功" : "失败",
                  nfc_reader_firmware_version());

    // ── ① 初始化屏幕 + LVGL ──────────────────────────────
    Serial.println("[INIT] ① 初始化屏幕驱动...");
    lvgl_sw_rotation();

    // 地图首屏不等待 Wi-Fi/登录/HTTP：优先加载上次缓存，没有缓存时
    // 使用固件内置底图。后续联网任务仍会在后台拉取并覆盖新版本。
    bool startup_map_from_cache = false;
    bool startup_map_ok = map_load_startup(network_local_map,
                                           startup_map_from_cache);

    Serial.println("[INIT] ② 绘制 UI...");
    if (lvgl_port_lock(-1)) {
        ui_init();
        if (startup_map_ok) {
            // ui_set_local_map 依赖实际容器尺寸，先完成一次布局计算。
            lv_obj_update_layout(lv_screen_active());
            ui_set_local_map(network_local_map);
            Serial.printf("[INIT] 地图首屏就绪（%s）\n",
                          startup_map_from_cache ? "缓存" : "内置底图");
        }
        lvgl_port_unlock();
    }

    backend_mutex = xSemaphoreCreateMutex();
    if (!backend_mutex) {
        Serial.println("[INIT] ⚠ 后端互斥锁创建失败，联网业务不可用");
    }

    // ── ③ 喇叭 / 语音播报诊断 ────────────────────────────
    // 本定制子站原理图的 PA_CTRL 接 GPIO20（与通用 Waveshare 开发板不同）。
    // 功放保持可用，供启动诊断音和后续语音播报共用。
    Serial.println("[INIT] ④ 初始化 ES8311 全双工音频...");
    if (audio_player_init()) {
        // 回调注册会立即刷新音量图标；LVGL 后台任务已启动，需持有 UI 锁。
        if (lvgl_port_lock(-1)) {
            ui_set_audio_prompt_callback(voice_tts_speak);
            ui_set_audio_volume_callbacks(audio_player_get_volume,
                                          audio_player_set_volume,
                                          toggle_current_user_audio,
                                          audio_player_is_muted);
            lvgl_port_unlock();
        } else {
            Serial.println("[Audio] Failed to lock LVGL while registering UI callbacks");
        }
        audio_player_play_test_tone(740, 700);
        delay(160);
        audio_player_play_test_tone(980, 700);
        delay(160);
        audio_player_play_test_tone(1220, 700);
        Serial.println("[INIT] 喇叭诊断音播放完成");
    } else {
        Serial.println("[INIT] ⚠ 喇叭初始化失败，播报功能不可用");
    }

    // ── ③ Wi-Fi 配网 / 连接 ──────────────────────────────
    // wifi_manager_begin() 内部逻辑：
    //   有凭据 → 尝试 STA 连接 → 成功返回 true
    //   无凭据 / 连接失败 → 启动 AP 配网热点 → 返回 false
    // 无论成功与否，loop() 中都需调用 wifi_manager_loop()
    // ES8311 与扬声器共用同一标准 I2S 总线，必须在音频模块之后接线。
    Serial.println("[INIT] ⑤ 初始化板载麦克风...");
    if (asr_init()) {
        asr_set_result_callback(on_asr_result);
        ui_set_voice_callbacks(asr_start_recording,
                               asr_stop_and_recognize,
                               asr_is_recording);
        Serial.println("[INIT] 麦克风初始化成功");
    } else {
        Serial.println("[INIT] ⚠ 麦克风初始化失败，语音听写不可用");
    }

    Serial.println("[INIT] ⑥ 初始化 Wi-Fi...");
    bool wifi_ok = wifi_manager_begin();
    if (wifi_ok) {
        start_network_services_once();
    } else {
        Serial.println("[INIT] Wi-Fi 尚未连接；固定凭据已保留，主循环将自动重试。");
    }
    Serial.println("[INIT] ★ 所有模块初始化完毕，进入主循环！★");
}

// ======================================================
//  loop()
// ======================================================
void loop() {
    // ① Wi-Fi 维护 / AP 配网 HTTP 服务（必须每帧调用）
    wifi_manager_loop();
    static bool was_connected = false;
    bool connected = wifi_manager_is_connected();
    if (!connected && was_connected) {
        network_services_started = false;
        last_network_attempt_ms = 0;
        Serial.println("[NET] Wi-Fi disconnected; backend initialization will run after reconnect.");
    }
    was_connected = connected;
    start_network_services_once();

    // ② NFC 轮询（内部含防抖，可高频调用）
    nfc_reader_loop();

    // ③ ASR 状态机（录音采集 + 识别请求）
    asr_loop();

    delay(10);
}
