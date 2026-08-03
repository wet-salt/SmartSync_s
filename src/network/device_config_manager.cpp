#include "device_config_manager.h"

#include <ArduinoJson.h>
#include <Preferences.h>

#if __has_include("private_config.h")
#include "private_config.h"
#endif

#ifndef SMARTSYNC_SERVER_URL
#define SMARTSYNC_SERVER_URL ""
#endif
#ifndef SMARTSYNC_TERMINAL_CODE
#define SMARTSYNC_TERMINAL_CODE ""
#endif
#ifndef SMARTSYNC_PROVISIONING_SECRET
#define SMARTSYNC_PROVISIONING_SECRET ""
#endif
#ifndef SMARTSYNC_ROOT_CA
#define SMARTSYNC_ROOT_CA ""
#endif

static constexpr const char* NVS_NAMESPACE = "device_cfg";

DeviceConfigManager device_config_manager;

bool DeviceConfigManager::begin() {
    Preferences prefs;
    if (!prefs.begin(NVS_NAMESPACE, false)) {
        Serial.println("[Config] Unable to open NVS.");
        return false;
    }

    config_.server_url = SMARTSYNC_SERVER_URL;
    config_.terminal_code = SMARTSYNC_TERMINAL_CODE;

    String snapshot = prefs.isKey("snapshot")
                          ? prefs.getString("snapshot", "") : "";
    JsonDocument document;
    if (!snapshot.isEmpty() &&
        deserializeJson(document, snapshot) == DeserializationError::Ok) {
        config_.server_url = document["serverUrl"] | config_.server_url;
        config_.terminal_id = document["terminalId"] | "";
        config_.terminal_code =
            document["terminalCode"] | config_.terminal_code;
        config_.station_no =
            document["stationNo"] | SMARTSYNC_DEFAULT_STATION_NO;
        config_.node_code = document["nodeCode"] | "";
        config_.map_id = document["mapId"] | "";
        config_.map_version = document["mapVersion"] | 0;
        config_.config_version = document["configVersion"] | 0;
        config_.heartbeat_interval_sec =
            document["heartbeatIntervalSec"] | 30;
        config_.volume = document["volume"] | 70;
        config_.feature_voice_navigation =
            document["features"]["voiceNavigation"] | true;
        config_.feature_sos = document["features"]["sos"] | true;
        config_.feature_audio_prompt =
            document["features"]["audioPrompt"] | true;
        config_.minimum_firmware_version =
            document["minimumFirmwareVersion"] | "";
    } else {
        // One-time compatibility path for devices using the earlier key layout.
        config_.server_url = prefs.isKey("server")
                                 ? prefs.getString("server", config_.server_url)
                                 : config_.server_url;
        config_.terminal_id = prefs.isKey("terminalId")
                                  ? prefs.getString("terminalId", "") : "";
        config_.terminal_code =
            prefs.isKey("terminal")
                ? prefs.getString("terminal", config_.terminal_code)
                : config_.terminal_code;
        config_.station_no = prefs.isKey("stationNo")
                                 ? prefs.getUInt("stationNo", SMARTSYNC_DEFAULT_STATION_NO)
                                 : SMARTSYNC_DEFAULT_STATION_NO;
        config_.node_code = prefs.isKey("nodeCode")
                                ? prefs.getString("nodeCode", "") : "";
        config_.map_id = prefs.isKey("mapId")
                             ? prefs.getString("mapId", "") : "";
        config_.map_version = prefs.isKey("mapVer")
                                  ? prefs.getUInt("mapVer", 0) : 0;
        config_.config_version = prefs.isKey("configVer")
                                     ? prefs.getUInt("configVer", 0) : 0;
    }
    config_.provisioning_secret =
        prefs.isKey("secret")
            ? prefs.getString("secret", SMARTSYNC_PROVISIONING_SECRET)
            : SMARTSYNC_PROVISIONING_SECRET;
    config_.root_ca = prefs.isKey("rootCa")
                          ? prefs.getString("rootCa", SMARTSYNC_ROOT_CA)
                          : SMARTSYNC_ROOT_CA;
    prefs.end();

    // Keep unprovisioned and legacy devices usable as the default substation.
    if (config_.station_no == 0) {
        config_.station_no = SMARTSYNC_DEFAULT_STATION_NO;
    }
    Serial.printf("[Config] Effective station=%lu\n",
                  static_cast<unsigned long>(config_.station_no));

    config_.server_url.trim();
    while (config_.server_url.endsWith("/")) {
        config_.server_url.remove(config_.server_url.length() - 1);
    }

    if (!config_.has_login_config()) {
        Serial.println("[Config] Provisioning data is incomplete.");
        return false;
    }
    if (!config_.server_url.startsWith("https://")) {
        Serial.println("[Config] Production backend URL must use HTTPS.");
        return false;
    }
    if (config_.root_ca.isEmpty()) {
        Serial.println("[Config] HTTPS root CA is missing.");
        return false;
    }

    Serial.printf("[Config] Loaded terminal=%s station=%lu configVersion=%lu\n",
                  config_.terminal_code.c_str(),
                  static_cast<unsigned long>(config_.station_no),
                  static_cast<unsigned long>(config_.config_version));
    return true;
}

const DeviceConfig& DeviceConfigManager::get() const {
    return config_;
}

bool DeviceConfigManager::apply_terminal_identity(
    const TerminalIdentity& identity) {
    bool changed = false;
    if (!identity.terminal_id.isEmpty() &&
        identity.terminal_id != config_.terminal_id) {
        config_.terminal_id = identity.terminal_id;
        changed = true;
    }
    if (!identity.terminal_code.isEmpty() &&
        identity.terminal_code != config_.terminal_code) {
        config_.terminal_code = identity.terminal_code;
        changed = true;
    }
    if (identity.station_no != 0 && identity.station_no != config_.station_no) {
        config_.station_no = identity.station_no;
        changed = true;
    }
    if (!identity.node_code.isEmpty() &&
        identity.node_code != config_.node_code) {
        config_.node_code = identity.node_code;
        changed = true;
    }
    if (identity.config_version != 0 &&
        identity.config_version != config_.config_version) {
        config_.config_version = identity.config_version;
        changed = true;
    }
    return !changed || save();
}

bool DeviceConfigManager::apply_remote_config(const DeviceConfig& next) {
    String validation_error;
    if (!validate(next, validation_error)) {
        Serial.printf("[Config] Rejected remote configuration: %s\n",
                      validation_error.c_str());
        return false;
    }

    DeviceConfig merged = config_;
    merged.terminal_id = next.terminal_id.isEmpty()
                             ? merged.terminal_id : next.terminal_id;
    merged.terminal_code = next.terminal_code;
    merged.station_no = next.station_no;
    merged.node_code = next.node_code;
    merged.map_id = next.map_id;
    merged.map_version = next.map_version;
    merged.config_version = next.config_version;
    merged.heartbeat_interval_sec = next.heartbeat_interval_sec;
    merged.volume = next.volume;
    merged.feature_voice_navigation = next.feature_voice_navigation;
    merged.feature_sos = next.feature_sos;
    merged.feature_audio_prompt = next.feature_audio_prompt;
    merged.minimum_firmware_version = next.minimum_firmware_version;
    config_ = merged;
    return save();
}

bool DeviceConfigManager::validate(const DeviceConfig& config,
                                   String& error_code) const {
    if (config.terminal_code.isEmpty() || config.node_code.isEmpty()) {
        error_code = "CONFIG_IDENTITY_INCOMPLETE";
        return false;
    }
    if (config.heartbeat_interval_sec < 10 ||
        config.heartbeat_interval_sec > 3600) {
        error_code = "CONFIG_HEARTBEAT_INTERVAL_INVALID";
        return false;
    }
    if (config.volume > 100) {
        error_code = "CONFIG_VOLUME_INVALID";
        return false;
    }
    if (config.map_id.length() > 64 || config.node_code.length() > 64 ||
        config.terminal_code.length() > 64) {
        error_code = "CONFIG_STRING_TOO_LONG";
        return false;
    }
    error_code = "";
    return true;
}

bool DeviceConfigManager::save() {
    Preferences prefs;
    if (!prefs.begin(NVS_NAMESPACE, false)) {
        Serial.println("[Config] Unable to open NVS for update.");
        return false;
    }

    JsonDocument document;
    document["serverUrl"] = config_.server_url;
    document["terminalId"] = config_.terminal_id;
    document["terminalCode"] = config_.terminal_code;
    document["stationNo"] = config_.station_no;
    document["nodeCode"] = config_.node_code;
    document["mapId"] = config_.map_id;
    document["mapVersion"] = config_.map_version;
    document["configVersion"] = config_.config_version;
    document["heartbeatIntervalSec"] = config_.heartbeat_interval_sec;
    document["volume"] = config_.volume;
    document["features"]["voiceNavigation"] =
        config_.feature_voice_navigation;
    document["features"]["sos"] = config_.feature_sos;
    document["features"]["audioPrompt"] = config_.feature_audio_prompt;
    document["minimumFirmwareVersion"] =
        config_.minimum_firmware_version;
    String snapshot;
    serializeJson(document, snapshot);

    // A single NVS value replaces the complete last-known-good snapshot.
    bool ok = prefs.putString("snapshot", snapshot) == snapshot.length();
    prefs.end();

    Serial.printf("[Config] Cache update %s, version=%lu\n",
                  ok ? "OK" : "failed",
                  static_cast<unsigned long>(config_.config_version));
    return ok;
}
