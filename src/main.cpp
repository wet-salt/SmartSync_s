/**
 * @file main.cpp
 * @brief SmartSync 智环引诊终端 —— 主程序
 * @version 3.0
 *
 * 功能模块：
 *   ① Wi-Fi  ：从 NVS 或私有引导配置读取凭据，断线自动重连（wifi_manager）
 *   ② NFC 刷卡：RC522 非阻塞轮询，内置防抖，刷卡后回调切换导航状态（nfc_reader）
 *   ③ 语音识别：点击「语音咨询」按钮开始录音，点击「停止识别」上传讯飞 ASR（voice_asr）
 *   ④ LVGL UI ：三态切换（待机 / 导航 / 语音咨询）
 *
 * 引脚定义（如需修改，请编辑各模块头文件中的宏）：
 *   RC522  : RST=28  SS=29  SCK=32  MOSI=33  MISO=34  → nfc_reader.h
 *   麦克风 : ES8311 I2S DIN=11（左声道，16 kHz）       → voice_asr.cpp
 *   触摸屏 : 见 pins_config.h
 *   屏幕   : MIPI-DSI（由 lvgl_sw_rotation() 驱动）
 *
 * 本地开发配置：
 *   复制 src/private_config.example.h 为 src/private_config.h 并填写引导值。
 *   正式设备应通过受控烧录流程写入 NVS，并启用 NVS/Flash Encryption。
 */

#include <Arduino.h>
#include "lvgl.h"
#include "pins_config.h"
#include "lvgl_port_v9.h"
#include "ui/ui.h"
#include "network/wifi_manager.h"
#include "network/backend_client.h"
#include "network/device_config_manager.h"
#include "network/http_client.h"
#include "network/resource_downloader.h"
#include "ESP_HostedOTA.h"
#include "network/nfc_reader.h"
#include "navigation/navigation_manager.h"
#include "storage/persistent_event_queue.h"
#include "voice/voice_asr.h"
#include "audio/audio_player.h"
#include "diagnostics/device_health.h"
#include "diagnostics/fault_manager.h"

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

static volatile bool audio_result_pending = false;
static volatile bool audio_result_success = false;
static char audio_result_error[48] = "";
static bool play_step_audio_pending = false;
static unsigned long last_event_sync_ms = 0;
static unsigned long event_sync_interval_ms = 5000;
static unsigned long last_fault_sync_ms = 0;
static unsigned long fault_sync_interval_ms = 5000;
static unsigned long last_heartbeat_ms = 0;

static String navigation_device_time() {
    time_t now = time(nullptr);
    if (now < 1700000000) return "";
    struct tm local_time;
    localtime_r(&now, &local_time);
    char output[40];
    strftime(output, sizeof(output), "%Y-%m-%dT%H:%M:%S%z", &local_time);
    return String(output);
}

static void enqueue_navigation_event(const char* type,
                                     int step_index = -1,
                                     const String& node_code = "",
                                     const String& error_code = "") {
    const NavigationSession& session = navigation_manager.session();
    if (session.session_id.isEmpty() || !type || !*type) return;

    NavigationEvent event;
    event.event_id = backend_generate_uuid();
    event.session_id = session.session_id;
    event.type = type;
    event.step_index = step_index;
    event.node_code = node_code;
    event.device_time = navigation_device_time();
    event.error_code = error_code;
    if (!navigation_event_queue.enqueue(event)) {
        Serial.printf("[Navigation] Failed to persist event type=%s\n", type);
    }
}

static void on_audio_playback_finished(bool success, const char* error_code) {
    audio_result_success = success;
    snprintf(audio_result_error, sizeof(audio_result_error), "%s",
             error_code ? error_code : "");
    audio_result_pending = true;
}

static void on_sound_enabled_changed(bool enabled) {
    play_step_audio_pending = false;
    audio_player_set_enabled(enabled);
}

static void play_current_step_audio() {
    if (!audio_player_is_enabled()) return;
    if (audio_player_is_playing()) {
        play_step_audio_pending = true;
        audio_player_stop();
        return;
    }
    play_step_audio_pending = false;
    const NavigationStep* step = navigation_manager.current_step();
    if (!step) return;
    if (step->audio.url.isEmpty() || step->audio.sha256.isEmpty()) {
        audio_player_play_prompt(step->instruction.c_str());
        return;
    }

    String local_path;
    BackendError error;
    if (!resource_downloader.ensure_audio_cached(
            step->audio, local_path, &error) ||
        !audio_player_play_file(local_path.c_str(),
                                step->audio.format.c_str())) {
        Serial.printf("[Audio] Resource fallback: code=%s format=%s\n",
                      error.code.c_str(), step->audio.format.c_str());
        audio_player_play_prompt(step->instruction.c_str());
    }
}

static bool activate_navigation(const NavigationSession& session) {
    if (!navigation_manager.start(session)) return false;
    const NavigationStep* step = navigation_manager.current_step();

    std::vector<int16_t> route_xy;
    route_xy.reserve(session.polyline.size() * 2);
    for (const RoutePoint& point : session.polyline) {
        route_xy.push_back(point.x);
        route_xy.push_back(point.y);
    }

    if (lvgl_port_lock(-1)) {
        ui_show_navigation(
            session.masked_user_name.c_str(),
            step ? step->instruction.c_str() : "",
            step ? step->direction.c_str() : "向前",
            session.destination_name.c_str());
        ui_load_route(route_xy.empty() ? nullptr : route_xy.data(),
                      session.polyline.size(),
                      session.coordinate_width,
                      session.coordinate_height);
        lvgl_port_unlock();
    }
    enqueue_navigation_event(
        "STARTED",
        step ? static_cast<int>(step->index) : -1,
        session.from_node_code);
    play_current_step_audio();
    return true;
}

static void handle_navigation_advance(NavigationAdvanceResult result) {
    if (result != NavigationAdvanceResult::STEP_ADVANCED &&
        result != NavigationAdvanceResult::ARRIVED) {
        return;
    }

    size_t current_index = navigation_manager.current_step_index();
    size_t reached_position =
        result == NavigationAdvanceResult::STEP_ADVANCED
            ? current_index - 1 : current_index;
    int event_step_index = static_cast<int>(
        navigation_manager.session().steps[reached_position].index);
    enqueue_navigation_event("STEP_REACHED", event_step_index,
                             navigation_manager.current_node_code());

    if (result == NavigationAdvanceResult::ARRIVED) {
        play_step_audio_pending = false;
        audio_player_stop();
        enqueue_navigation_event("ARRIVED", event_step_index,
                                 navigation_manager.current_node_code());
        navigation_manager.complete();
        enqueue_navigation_event("COMPLETED", event_step_index,
                                 navigation_manager.current_node_code());
        if (lvgl_port_lock(-1)) {
            ui_show_arrived(
                navigation_manager.session().destination_name.c_str());
            lvgl_port_unlock();
        }
        return;
    }

    const NavigationStep* step = navigation_manager.current_step();
    if (lvgl_port_lock(-1)) {
        ui_update_navigation_step(
            current_index,
            navigation_manager.session().steps.size(),
            step ? step->instruction.c_str() : "",
            step ? step->direction.c_str() : "向前",
            navigation_manager.session().destination_name.c_str());
        lvgl_port_unlock();
    }
    audio_player_stop();
    play_current_step_audio();
}

// ======================================================
//  NFC 刷卡回调
//  nfc_reader 检测到卡片后调用此函数（已内置防抖）
// ======================================================
static void on_card_read(const String& uid) {
    if (navigation_manager.state() == NavigationState::NAVIGATING) {
        NavigationAdvanceResult result =
            navigation_manager.observe_nfc(uid);
        if (result == NavigationAdvanceResult::UNKNOWN_NODE) {
            Serial.println("[NFC] Tag is not mapped to the current route.");
        }
        handle_navigation_advance(result);
        return;
    }

    navigation_manager.set_last_nfc_uid(uid);
    String masked_uid = uid.length() > 4
                            ? String("****") + uid.substring(uid.length() - 4)
                            : String("****");
    const bool online = wifi_manager_is_connected();
    if (lvgl_port_lock(-1)) {
        ui_show_nfc_detected(masked_uid.c_str(), online);
        lvgl_port_unlock();
    }
    if (!online) {
        Serial.println("[NFC] UID accepted locally; backend navigation skipped while offline.");
        audio_player_play_test_tone(1040, 120);
        return;
    }

    navigation_manager.begin_request("");
    if (lvgl_port_lock(-1)) {
        ui_show_navigation_requesting();
        lvgl_port_unlock();
    }

    NavigationSession session;
    BackendError error;
    if (!backend_client_navigate_nfc(uid, session, &error)) {
        navigation_manager.fail();
        Serial.printf("[NFC] Navigation failed: code=%s http=%d\n",
                      error.code.c_str(), error.http_status);
        if (lvgl_port_lock(-1)) {
            ui_show_navigation_error(error.code.c_str());
            lvgl_port_unlock();
        }
        return;
    }

    if (!activate_navigation(session)) {
        if (lvgl_port_lock(-1)) {
            ui_show_navigation_error("INVALID_NAVIGATION_SESSION");
            lvgl_port_unlock();
        }
        return;
    }

}
// ======================================================
//  语音识别回调
//  ASR 识别完成后调用此函数
// ======================================================
static void on_asr_result(const String& text) {
    Serial.printf("[ASR 回调] 识别结果: \"%s\"\n", text.c_str());

    if (lvgl_port_lock(-1)) {
        ui_set_asr_result(text.length() > 0
                          ? text.c_str()
                          : "（未识别到内容，请重试）");
        lvgl_port_unlock();
    }
    if (text.isEmpty()) return;

    navigation_manager.begin_request("");
    if (lvgl_port_lock(-1)) {
        ui_show_navigation_requesting();
        lvgl_port_unlock();
    }

    NavigationSession session;
    BackendError error;
    if (!backend_client_navigate_text(
            text, navigation_manager.last_nfc_uid(), session, &error)) {
        navigation_manager.fail();
        Serial.printf("[ASR] Text navigation failed: code=%s http=%d\n",
                      error.code.c_str(), error.http_status);
        if (lvgl_port_lock(-1)) {
            ui_show_navigation_error(error.code.c_str());
            lvgl_port_unlock();
        }
        return;
    }

    if (!activate_navigation(session)) {
        if (lvgl_port_lock(-1)) {
            ui_show_navigation_error("INVALID_NAVIGATION_SESSION");
            lvgl_port_unlock();
        }
        return;
    }

}

static void on_asr_partial(const String& text) {
    Serial.printf("[ASR 实时] %s\n", text.c_str());
    if (lvgl_port_lock(-1)) {
        ui_set_asr_partial(text.c_str());
        lvgl_port_unlock();
    }
}

// ======================================================
//  setup()
// ======================================================
static bool network_services_started = false;
static bool hosted_ota_checked = false;
static unsigned long last_backend_start_attempt_ms = 0;
static volatile bool sos_request_pending = false;
static bool sos_request_in_flight = false;
static volatile bool reset_request_pending = false;

static void on_sos_requested() {
    if (!sos_request_in_flight) sos_request_pending = true;
}

static void on_reset_requested() {
    reset_request_pending = true;
}

static void process_reset_request() {
    if (!reset_request_pending) return;
    reset_request_pending = false;
    NavigationState previous_state = navigation_manager.state();
    if (previous_state == NavigationState::NAVIGATING ||
        previous_state == NavigationState::ARRIVED) {
        const NavigationStep* current = navigation_manager.current_step();
        enqueue_navigation_event(
            "CANCELLED",
            current ? static_cast<int>(current->index) : -1,
            navigation_manager.current_node_code());
    }
    navigation_manager.cancel();
    play_step_audio_pending = false;
    audio_player_stop();
    if (lvgl_port_lock(-1)) {
        ui_set_state_idle();
        lvgl_port_unlock();
    }
}

static void process_navigation_event_sync() {
    if (!network_services_started || !wifi_manager_is_connected() ||
        millis() - last_event_sync_ms < event_sync_interval_ms) {
        return;
    }
    last_event_sync_ms = millis();

    PendingEmergency emergency;
    if (emergency_event_queue.peek(emergency)) {
        EmergencyReport report;
        BackendError error;
        if (backend_client_report_emergency(
                "", emergency.session_id, report, &error,
                emergency.request_id, emergency.device_time)) {
            emergency_event_queue.remove(emergency.request_id);
            event_sync_interval_ms = 5000;
        } else {
            Serial.printf("[Queue] SOS sync deferred: code=%s http=%d\n",
                          error.code.c_str(), error.http_status);
            event_sync_interval_ms =
                min(event_sync_interval_ms * 2, 60000UL);
        }
        return;
    }

    NavigationEvent event;
    if (!navigation_event_queue.peek(event)) return;
    BackendError error;
    if (backend_client_report_navigation_event(event, &error)) {
        navigation_event_queue.remove(event.event_id);
        event_sync_interval_ms = 5000;
    } else {
        Serial.printf("[Queue] Event sync deferred: code=%s http=%d\n",
                      error.code.c_str(), error.http_status);
        event_sync_interval_ms =
            min(event_sync_interval_ms * 2, 60000UL);
    }
    if (lvgl_port_lock(-1)) {
        ui_show_sync_pending(navigation_event_queue.size() +
                             emergency_event_queue.size());
        lvgl_port_unlock();
    }
}

static void process_fault_sync() {
    if (!network_services_started || !wifi_manager_is_connected() ||
        millis() - last_fault_sync_ms < fault_sync_interval_ms) {
        return;
    }
    last_fault_sync_ms = millis();
    FaultRecord fault;
    if (!fault_manager.peek(fault)) return;
    BackendError error;
    if (backend_client_report_fault(fault, &error)) {
        fault_manager.remove(fault.event_id);
        fault_sync_interval_ms = 5000;
    } else {
        Serial.printf("[Fault] Sync deferred: code=%s http=%d\n",
                      error.code.c_str(), error.http_status);
        fault_sync_interval_ms = min(fault_sync_interval_ms * 2, 60000UL);
    }
}

static void process_heartbeat() {
    if (!network_services_started || !wifi_manager_is_connected()) return;
    uint32_t interval_ms =
        device_config_manager.get().heartbeat_interval_sec * 1000UL;
    if (last_heartbeat_ms != 0 &&
        millis() - last_heartbeat_ms < interval_ms) {
        return;
    }
    last_heartbeat_ms = millis();
    HeartbeatResponse response;
    BackendError error;
    DeviceHealthSnapshot health = device_health_collector.collect();
    if (!backend_client_send_heartbeat(health, response, &error)) {
        Serial.printf("[Health] Heartbeat failed: code=%s http=%d\n",
                      error.code.c_str(), error.http_status);
        return;
    }
    const DeviceConfig& config = device_config_manager.get();
    if (response.config_version > config.config_version) {
        BackendError config_error;
        if (!backend_client_refresh_config(&config_error)) {
            Serial.printf("[Health] Config refresh failed: code=%s http=%d\n",
                          config_error.code.c_str(),
                          config_error.http_status);
        }
    }
    if (response.map_version > config.map_version) {
        Serial.printf("[Health] New map version advertised: %lu\n",
                      static_cast<unsigned long>(response.map_version));
    }
    if (!response.firmware_version.isEmpty()) {
        Serial.printf("[Health] Firmware version advertised: %s\n",
                      response.firmware_version.c_str());
    }
}

static void process_audio_result() {
    if (!audio_result_pending) return;
    audio_result_pending = false;
    Serial.printf("[Audio] Playback %s code=%s\n",
                  audio_result_success ? "complete" : "failed",
                  audio_result_error);
    if (play_step_audio_pending &&
        navigation_manager.state() == NavigationState::NAVIGATING) {
        play_current_step_audio();
    }
}

static void process_sos_request() {
    if (!sos_request_pending || sos_request_in_flight) return;
    sos_request_pending = false;
    sos_request_in_flight = true;

    String session_id;
    if (navigation_manager.state() == NavigationState::NAVIGATING) {
        session_id = navigation_manager.session().session_id;
    }

    EmergencyReport report;
    BackendError error;
    PendingEmergency pending;
    pending.request_id = backend_generate_uuid();
    pending.session_id = session_id;
    pending.device_time = navigation_device_time();
    if (!emergency_event_queue.enqueue(pending)) {
        if (lvgl_port_lock(-1)) {
            ui_show_sos_error("SOS_QUEUE_FULL");
            lvgl_port_unlock();
        }
        sos_request_in_flight = false;
        return;
    }
    bool ok = backend_client_report_emergency(
        navigation_manager.last_nfc_uid(), session_id, report, &error,
        pending.request_id, pending.device_time);
    if (ok) emergency_event_queue.remove(pending.request_id);

    if (lvgl_port_lock(-1)) {
        if (ok) {
            ui_show_sos_success(report.report_id.c_str());
        } else {
            ui_show_sos_queued(pending.request_id.c_str());
        }
        lvgl_port_unlock();
    }
    Serial.printf("[SOS] Report %s code=%s http=%d\n",
                  ok ? "accepted" : "failed",
                  error.code.c_str(), error.http_status);
    sos_request_in_flight = false;
}

static void start_network_services_once() {
    if (network_services_started || !wifi_manager_is_connected()) return;
    if (last_backend_start_attempt_ms != 0 &&
        millis() - last_backend_start_attempt_ms < 10000) {
        return;
    }
    last_backend_start_attempt_ms = millis();

    if (!hosted_ota_checked) {
        hosted_ota_checked = true;
        Serial.println("[INIT] Checking ESP-Hosted C6 firmware...");
        if (updateEspHostedSlave()) {
            Serial.println("[INIT] ESP-Hosted C6 update complete. Restarting...");
            delay(500);
            ESP.restart();
        }
    }

    configTime(8 * 3600, 0, "pool.ntp.org", "time.aliyun.com");
    Serial.println("[INIT] NTP 时间同步已启动");

    BackendError error;
    network_services_started = backend_client_initialize(&error);
    if (!network_services_started) {
        Serial.printf("[INIT] Backend unavailable: code=%s http=%d\n",
                      error.code.c_str(), error.http_status);
        return;
    }

    if (lvgl_port_lock(-1)) {
        ui_set_terminal_station(device_config_manager.get().station_no);
        lvgl_port_unlock();
    }
}
void setup() {
    Serial.begin(115200);
    Serial.setDebugOutput(true);
    delay(2000);

    Serial.println("\n\n=======================================");
    Serial.println("SmartSync 智环引诊终端 v3.0 启动...");
    Serial.printf("PSRAM: %d Bytes / 空闲堆: %d Bytes\n",
                  ESP.getPsramSize(), ESP.getFreeHeap());
    Serial.println("=======================================");

    // ── ① 初始化屏幕 + LVGL ──────────────────────────────
    Serial.println("[INIT] ① 初始化屏幕驱动...");
    lvgl_sw_rotation();

    Serial.println("[INIT] ② 绘制 UI...");
    if (lvgl_port_lock(-1)) {
        ui_init();
        ui_set_sound_callback(on_sound_enabled_changed);
        lvgl_port_unlock();
    }

    bool device_config_ok = device_config_manager.begin();
    if (lvgl_port_lock(-1)) {
        ui_set_terminal_station(device_config_manager.get().station_no);
        lvgl_port_unlock();
    }
    if (!device_config_ok) {
        Serial.println("[INIT] Device requires HTTPS terminal provisioning.");
    }
    bool queue_ready = navigation_event_queue.begin();
    bool sos_queue_ready = queue_ready && emergency_event_queue.begin();
    bool resource_cache_ready = queue_ready && resource_downloader.begin();
    bool fault_queue_ready = queue_ready && fault_manager.begin();
    Serial.printf("[INIT] Persistent storage navQueue=%s sosQueue=%s audioCache=%s faultQueue=%s\n",
                  queue_ready ? "OK" : "failed",
                  sos_queue_ready ? "OK" : "failed",
                  resource_cache_ready ? "OK" : "failed",
                  fault_queue_ready ? "OK" : "failed");
    if (fault_queue_ready) {
        if (!device_config_ok) {
            fault_manager.report("ERROR", "CONFIG",
                                 "DEVICE_PROVISIONING_INVALID");
        }
        if (!sos_queue_ready || !resource_cache_ready) {
            fault_manager.report("ERROR", "STORAGE",
                                 "PERSISTENT_STORAGE_INIT_FAILED");
        }
    }

    // ── ② 喇叭 / 语音播报诊断 ────────────────────────────
    // PA_CTRL 使用独立的 GPIO53，不与 ESP-Hosted SDIO 引脚冲突。
    // 功放保持可用，供启动诊断音和后续语音播报共用。
    Serial.println("[INIT] ③ 初始化喇叭...");
    bool speaker_ready = audio_player_init();
    if (speaker_ready) {
        audio_player_set_playback_callback(on_audio_playback_finished);
        audio_player_play_test_tone(740, 700);
        delay(160);
        audio_player_play_test_tone(980, 700);
        delay(160);
        audio_player_play_test_tone(1220, 700);
        Serial.println("[INIT] 喇叭诊断音播放完成");
    } else {
        Serial.println("[INIT] ⚠ 喇叭初始化失败，播报功能不可用");
        if (fault_queue_ready) {
            fault_manager.report("ERROR", "AUDIO",
                                 "SPEAKER_INIT_FAILED");
        }
    }

    // ── ③ Wi-Fi 配网 / 连接 ──────────────────────────────
    // 有凭据时尝试 STA 连接；无凭据或连接失败均非致命，
    // loop() 中的 wifi_manager_loop() 会继续维护连接。
    Serial.println("[INIT] ④ 初始化 Wi-Fi...");
    bool wifi_ok = wifi_manager_begin();
    if (wifi_ok) {
        start_network_services_once();
    } else {
        Serial.println("[INIT] Wi-Fi 尚未连接；主循环将继续等待有效凭据或网络。");
    }
    // ── ④ NFC 读卡器 ─────────────────────────────────────
    Serial.println("[INIT] ⑤ 初始化 NFC 读卡器...");
    bool nfc_ready = nfc_reader_begin(on_card_read);
    if (!nfc_ready && fault_queue_ready) {
        fault_manager.report("ERROR", "NFC", "NFC_READER_INIT_FAILED");
    }
    if (!nfc_ready && lvgl_port_lock(-1)) {
        ui_show_nfc_hardware_error();
        lvgl_port_unlock();
    }
    // 初始化失败不致命，loop 中继续轮询（接线修正后自动恢复）

    // ── ⑤ 麦克风 / 语音识别 ──────────────────────────────
    Serial.println("[INIT] ⑥ 初始化麦克风...");
    bool microphone_ready = asr_init();
    device_health_collector.set_microphone_ready(microphone_ready);
    if (microphone_ready) {
        asr_set_result_callback(on_asr_result);
        asr_set_partial_result_callback(on_asr_partial);
        ui_set_voice_callbacks(asr_start_recording,
                               asr_stop_and_recognize,
                               asr_is_recording);
        ui_set_sos_callback(on_sos_requested);
        ui_set_reset_callback(on_reset_requested);
        Serial.println("[INIT] 麦克风初始化成功");
    } else {
        Serial.println("[INIT] ⚠ 麦克风初始化失败，语音功能不可用");
        if (fault_queue_ready) {
            fault_manager.report("ERROR", "MICROPHONE",
                                 "MICROPHONE_INIT_FAILED");
        }
        ui_set_sos_callback(on_sos_requested);
        ui_set_reset_callback(on_reset_requested);
    }

    Serial.println("[INIT] ★ 所有模块初始化完毕，进入主循环！★");
}

// ======================================================
//  loop()
// ======================================================
void loop() {
    // USB-UART diagnostics: send 'r' to start recording and 's' to stop and
    // upload it. This keeps microphone/cloud testing independent of touch UI.
    while (Serial.available()) {
        const char command = static_cast<char>(Serial.read());
        if (command == 'r' || command == 'R') {
            Serial.println("[DIAG] Serial command: start ASR recording.");
            asr_start_recording();
        } else if (command == 's' || command == 'S') {
            Serial.println("[DIAG] Serial command: stop and recognize.");
            asr_stop_and_recognize();
        } else if (command == 't' || command == 'T') {
            Serial.println("[DIAG] Serial command: unmute and play speaker tone.");
            audio_player_set_enabled(true);
            audio_player_play_test_tone(880, 1200);
        }
    }

    // ① Wi-Fi 维护 / AP 配网 HTTP 服务（必须每帧调用）
    wifi_manager_loop();
    start_network_services_once();

    // ② NFC 轮询（内部含防抖，可高频调用）
    nfc_reader_loop();

    // ③ ASR 状态机（录音采集 + 识别请求）
    asr_loop();

    // ④ SOS 网络请求在主循环执行，避免阻塞 LVGL 事件线程。
    process_sos_request();
    process_reset_request();
    process_navigation_event_sync();
    process_fault_sync();
    process_heartbeat();
    process_audio_result();

    delay(10);
}
