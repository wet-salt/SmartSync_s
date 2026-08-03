#pragma once

#include <Arduino.h>
#include "backend_models.h"

static constexpr uint32_t SMARTSYNC_DEFAULT_STATION_NO = 12;

struct DeviceConfig {
    String server_url;
    String terminal_id;
    String terminal_code;
    uint32_t station_no = SMARTSYNC_DEFAULT_STATION_NO;
    String node_code;
    String map_id;
    uint32_t map_version = 0;
    uint32_t config_version = 0;
    uint32_t heartbeat_interval_sec = 30;
    uint8_t volume = 70;
    bool feature_voice_navigation = true;
    bool feature_sos = true;
    bool feature_audio_prompt = true;
    String minimum_firmware_version;
    String provisioning_secret;
    String root_ca;

    bool has_login_config() const {
        return !server_url.isEmpty() &&
               !terminal_code.isEmpty() &&
               !provisioning_secret.isEmpty();
    }
};

class DeviceConfigManager {
public:
    bool begin();
    const DeviceConfig& get() const;
    bool apply_terminal_identity(const TerminalIdentity& identity);
    bool apply_remote_config(const DeviceConfig& config);
    bool validate(const DeviceConfig& config, String& error_code) const;

private:
    bool save();
    DeviceConfig config_;
};

extern DeviceConfigManager device_config_manager;
