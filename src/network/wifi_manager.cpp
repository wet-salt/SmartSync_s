/**
 * @file wifi_manager.cpp
 * @brief Fixed 2.4 GHz hotspot connection with persistent credentials and retry.
 */

#include "wifi_manager.h"

static Preferences _prefs;
static bool _sta_connected = false;
static unsigned long _last_check_ms = 0;

static void _save_fixed_credentials() {
    _prefs.begin("wifi", false);
    String old_ssid = _prefs.getString("ssid", "");
    String old_pass = _prefs.getString("pass", "");
    if (old_ssid != WIFI_STA_SSID || old_pass != WIFI_STA_PASSWORD) {
        _prefs.clear();
        _prefs.putString("ssid", WIFI_STA_SSID);
        _prefs.putString("pass", WIFI_STA_PASSWORD);
        Serial.printf("[WiFi] Fixed credentials saved: SSID=%s\n", WIFI_STA_SSID);
    } else {
        Serial.printf("[WiFi] Fixed credentials already saved: SSID=%s\n", WIFI_STA_SSID);
    }
    _prefs.end();
}

static bool _connect_sta() {
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(WIFI_STA_SSID, WIFI_STA_PASSWORD);
    Serial.printf("[WiFi] Connecting to fixed 2.4 GHz hotspot: %s ", WIFI_STA_SSID);

    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED) {
        if (millis() - start >= WIFI_CONNECT_TIMEOUT_MS) {
            Serial.printf("\n[WiFi] Connect timeout, status=%d. Credentials kept; retry later.\n",
                          (int)WiFi.status());
            return false;
        }
        delay(250);
        Serial.print('.');
    }

    Serial.printf("\n[WiFi] Connected. SSID=%s IP=%s RSSI=%d dBm\n",
                  WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(), WiFi.RSSI());
    return true;
}

bool wifi_manager_begin() {
    _save_fixed_credentials();
    _sta_connected = _connect_sta();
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
    if (now - _last_check_ms < WIFI_RECONNECT_INTERVAL_MS) return;
    _last_check_ms = now;

    Serial.printf("[WiFi] Disconnected, status=%d; retrying saved hotspot %s...\n",
                  (int)WiFi.status(), WIFI_STA_SSID);
    WiFi.disconnect(false, false);
    _connect_sta();
}

bool wifi_manager_is_connected() {
    return WiFi.status() == WL_CONNECTED;
}

String wifi_manager_local_ip() {
    return wifi_manager_is_connected() ? WiFi.localIP().toString() : String();
}

void wifi_manager_clear_credentials() {
    // This build intentionally keeps only the fixed hotspot credentials.
    _save_fixed_credentials();
    Serial.println("[WiFi] Clear ignored: fixed credentials remain active.");
}
