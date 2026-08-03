#pragma once

#include <Arduino.h>
#include <vector>

struct BackendError {
    int http_status = 0;
    String code;
    String message;

    void clear() {
        http_status = 0;
        code = "";
        message = "";
    }
};

struct TerminalIdentity {
    String terminal_id;
    String terminal_code;
    uint32_t station_no = 0;
    String node_code;
    uint32_t config_version = 0;
};

struct NavigationAudio {
    String url;
    String sha256;
    size_t size = 0;
    String format;
    String expires_at;
};

struct RoutePoint {
    int16_t x = 0;
    int16_t y = 0;
};

struct NavigationStep {
    size_t index = 0;
    String from_node_code;
    String to_node_code;
    String node_name;
    String direction;
    String instruction;
    float distance = 0;
    String arrival_nfc_uid;
    NavigationAudio audio;
};

struct NavigationSession {
    String request_id;
    String session_id;
    String masked_user_name;
    String map_id;
    uint32_t map_version = 0;
    String from_node_code;
    String to_node_code;
    String destination_name;
    float total_distance = 0;
    uint16_t coordinate_width = 600;
    uint16_t coordinate_height = 600;
    std::vector<RoutePoint> polyline;
    std::vector<NavigationStep> steps;

    void clear() {
        *this = NavigationSession();
    }
};

struct NavigationEvent {
    String event_id;
    String session_id;
    String type;
    int step_index = -1;
    String node_code;
    String device_time;
    String error_code;
};

struct EmergencyReport {
    String request_id;
    String report_id;
    String status;
};

struct PendingEmergency {
    String request_id;
    String session_id;
    String device_time;
};

struct DeviceHealthSnapshot {
    String terminal_code;
    String node_code;
    String ip;
    String mac;
    int wifi_rssi = 0;
    String firmware_version;
    uint64_t uptime_ms = 0;
    uint32_t free_heap = 0;
    uint32_t minimum_free_heap = 0;
    uint32_t psram_size = 0;
    uint32_t free_psram = 0;
    size_t filesystem_total = 0;
    size_t filesystem_used = 0;
    bool nfc_ready = false;
    bool microphone_ready = false;
    bool speaker_ready = false;
    String navigation_state;
    String navigation_session_id;
    uint32_t config_version = 0;
    uint32_t map_version = 0;
    size_t navigation_events_pending = 0;
    size_t emergency_events_pending = 0;
    size_t fault_events_pending = 0;
    String reset_reason;
};

struct HeartbeatResponse {
    String server_time;
    uint32_t config_version = 0;
    uint32_t map_version = 0;
    String firmware_version;
    bool commands_pending = false;
};

struct FaultRecord {
    String event_id;
    String level;
    String module;
    String code;
    String message;
    String firmware_version;
    String device_time;
    uint64_t uptime_ms = 0;
    String navigation_session_id;
    uint32_t occurrence_count = 1;
};

struct FirmwareManifest {
    String version;
    String hardware_model;
    String minimum_version;
    String url;
    size_t size = 0;
    String sha256;
    String signature;
    bool mandatory = false;
};
