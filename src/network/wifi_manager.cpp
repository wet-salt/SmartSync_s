/**
 * @file wifi_manager.cpp
 * @brief Fixed 2.4 GHz hotspot connection with persistent credentials and retry.
 */

#include "wifi_manager.h"

static Preferences _prefs;
static bool _sta_connected = false;
static unsigned long _last_check_ms = 0;
static String _wifi_ssid;
static String _wifi_password;

static bool _load_credentials() {
    _prefs.begin("wifi", false);
    _wifi_ssid = _prefs.getString("ssid", "");
    _wifi_password = _prefs.getString("pass", "");

    String bootstrap_ssid = WIFI_STA_SSID;
    if (!bootstrap_ssid.isEmpty()) {
        _wifi_ssid = bootstrap_ssid;
        _wifi_password = WIFI_STA_PASSWORD;
        _prefs.putString("ssid", _wifi_ssid);
        _prefs.putString("pass", _wifi_password);
    }
    _prefs.end();

    if (_wifi_ssid.isEmpty()) {
        Serial.println("[WiFi] No saved or bootstrap credentials.");
        return false;
    }
    Serial.printf("[WiFi] Credentials loaded: SSID=%s\n", _wifi_ssid.c_str());
    return true;
}

static void _start_sta_connect() {
    if (_wifi_ssid.isEmpty()) return;
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(_wifi_ssid.c_str(), _wifi_password.c_str());
    _last_check_ms = millis();
    Serial.printf("[WiFi] Connecting in background to 2.4 GHz network: %s\n",
                  _wifi_ssid.c_str());
}

bool wifi_manager_begin() {
    if (!_load_credentials()) return false;
    _start_sta_connect();
    _sta_connected = WiFi.status() == WL_CONNECTED;
    return _sta_connected;
}

void wifi_manager_loop() {
    unsigned long now = millis();
    bool connected = WiFi.status() == WL_CONNECTED;
    if (connected) {
        if (!_sta_connected) {
            _sta_connected = true;
            Serial.printf("[WiFi] Reconnected. IP=%s RSSI=%d dBm\n",
                          WiFi.localIP().toString().c_str(), WiFi.RSSI());
        }
        return;
    }

    _sta_connected = false;
    if (_wifi_ssid.isEmpty()) return;
    if (now - _last_check_ms < WIFI_RECONNECT_INTERVAL_MS) return;
    Serial.printf("[WiFi] Disconnected, status=%d; scheduling retry for %s.\n",
                  (int)WiFi.status(), _wifi_ssid.c_str());
    WiFi.disconnect(false, false);
    _start_sta_connect();
}

bool wifi_manager_is_connected() {
    return WiFi.status() == WL_CONNECTED;
}

String wifi_manager_local_ip() {
    return wifi_manager_is_connected() ? WiFi.localIP().toString() : String();
}

void wifi_manager_clear_credentials() {
    Preferences prefs;
    prefs.begin("wifi", false);
    prefs.clear();
    prefs.end();
    _wifi_ssid = "";
    _wifi_password = "";
    WiFi.disconnect(true, true);
    Serial.println("[WiFi] Saved credentials cleared.");
}
