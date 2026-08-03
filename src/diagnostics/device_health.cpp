#include "device_health.h"

#include <LittleFS.h>
#include <WiFi.h>
#include <esp_system.h>

#include "audio/audio_player.h"
#include "diagnostics/fault_manager.h"
#include "diagnostics/runtime_identity.h"
#include "navigation/navigation_manager.h"
#include "network/device_config_manager.h"
#include "network/nfc_reader.h"
#include "storage/persistent_event_queue.h"

DeviceHealthCollector device_health_collector;

static const char* navigation_state_name(NavigationState state) {
    switch (state) {
        case NavigationState::IDLE: return "IDLE";
        case NavigationState::REQUESTING: return "REQUESTING";
        case NavigationState::NAVIGATING: return "NAVIGATING";
        case NavigationState::ARRIVED: return "ARRIVED";
        case NavigationState::COMPLETED: return "COMPLETED";
        case NavigationState::REQUEST_FAILED: return "REQUEST_FAILED";
        case NavigationState::CANCELLED: return "CANCELLED";
        case NavigationState::EXPIRED: return "EXPIRED";
        case NavigationState::FAILED: return "FAILED";
    }
    return "UNKNOWN";
}

static const char* reset_reason_name(esp_reset_reason_t reason) {
    switch (reason) {
        case ESP_RST_POWERON: return "POWER_ON";
        case ESP_RST_EXT: return "EXTERNAL";
        case ESP_RST_SW: return "SOFTWARE";
        case ESP_RST_PANIC: return "PANIC";
        case ESP_RST_INT_WDT: return "INTERRUPT_WATCHDOG";
        case ESP_RST_TASK_WDT: return "TASK_WATCHDOG";
        case ESP_RST_WDT: return "WATCHDOG";
        case ESP_RST_DEEPSLEEP: return "DEEP_SLEEP";
        case ESP_RST_BROWNOUT: return "BROWNOUT";
        case ESP_RST_SDIO: return "SDIO";
        default: return "UNKNOWN";
    }
}

void DeviceHealthCollector::set_microphone_ready(bool ready) {
    microphone_ready_ = ready;
}

DeviceHealthSnapshot DeviceHealthCollector::collect() const {
    const DeviceConfig& config = device_config_manager.get();
    DeviceHealthSnapshot health;
    health.terminal_code = config.terminal_code;
    health.node_code = config.node_code;
    health.ip = WiFi.isConnected() ? WiFi.localIP().toString() : "";
    health.mac = WiFi.macAddress();
    health.wifi_rssi = WiFi.isConnected() ? WiFi.RSSI() : 0;
    health.firmware_version = SMARTSYNC_FIRMWARE_VERSION;
    health.uptime_ms = millis();
    health.free_heap = ESP.getFreeHeap();
    health.minimum_free_heap = ESP.getMinFreeHeap();
    health.psram_size = ESP.getPsramSize();
    health.free_psram = ESP.getFreePsram();
    health.filesystem_total = LittleFS.totalBytes();
    health.filesystem_used = LittleFS.usedBytes();
    health.nfc_ready = nfc_reader_firmware_version() != 0 &&
                       nfc_reader_firmware_version() != 0xFF;
    health.microphone_ready = microphone_ready_;
    health.speaker_ready = audio_player_is_ready();
    health.navigation_state = navigation_state_name(navigation_manager.state());
    health.navigation_session_id = navigation_manager.session().session_id;
    health.config_version = config.config_version;
    health.map_version = config.map_version;
    health.navigation_events_pending = navigation_event_queue.size();
    health.emergency_events_pending = emergency_event_queue.size();
    health.fault_events_pending = fault_manager.size();
    health.reset_reason = reset_reason_name(esp_reset_reason());
    return health;
}
