/**
 * @file wifi_manager.cpp
 * @brief Persistent STA credentials with a fallback AP configuration portal.
 */

#include "wifi_manager.h"

#include <WebServer.h>

static Preferences _prefs;
static WebServer _server(80);
static String _ssid;
static String _password;
static bool _sta_connected = false;
static bool _sta_connecting = false;
static bool _server_started = false;
static bool _config_ap_started = false;
static unsigned long _connect_started_ms = 0;
static unsigned long _last_retry_ms = 0;

static const char CONFIG_PAGE[] PROGMEM = R"HTML(
<!doctype html><html lang="zh-CN"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>SmartGuide Wi-Fi 配网</title></head><body>
<h2>SmartGuide Wi-Fi 配网</h2>
<form method="post" action="/save">
<p><label>Wi-Fi 名称<br><input name="ssid" maxlength="32" required></label></p>
<p><label>Wi-Fi 密码<br><input name="password" type="password" maxlength="64"></label></p>
<button type="submit">保存并重启</button></form>
</body></html>)HTML";

static void save_credentials(const String& ssid, const String& password) {
    if (!_prefs.begin("wifi", false)) return;
    _prefs.putString("ssid", ssid);
    _prefs.putString("pass", password);
    _prefs.putBool("force_ap", false);
    _prefs.end();
}

static bool load_credentials() {
    if (!_prefs.begin("wifi", true)) return false;
    bool force_ap = _prefs.getBool("force_ap", false);
    _ssid = force_ap ? String() : _prefs.getString("ssid", "");
    _password = force_ap ? String() : _prefs.getString("pass", "");
    _prefs.end();

    // Optional local defaults make factory/development images immediately usable.
    if (_ssid.isEmpty() && !force_ap && strlen(SMARTSYNC_WIFI_SSID) > 0) {
        _ssid = SMARTSYNC_WIFI_SSID;
        _password = SMARTSYNC_WIFI_PASSWORD;
        save_credentials(_ssid, _password);
    }
    return !_ssid.isEmpty();
}

static void start_sta_attempt() {
    if (_ssid.isEmpty() || _sta_connecting) return;
    WiFi.setAutoReconnect(true);
    WiFi.begin(_ssid.c_str(), _password.c_str());
    _sta_connecting = true;
    _connect_started_ms = millis();
    _last_retry_ms = _connect_started_ms;
    Serial.printf("[WiFi] Connecting to %s...\n", _ssid.c_str());
}

static void start_config_portal() {
    if (!_config_ap_started) {
        WiFi.mode(WIFI_AP_STA);
        if (!WiFi.softAP(WIFI_CONFIG_AP_SSID, WIFI_CONFIG_AP_PASSWORD)) {
            Serial.println("[WiFi] Failed to start configuration AP.");
            return;
        }
        _config_ap_started = true;
    }

    if (!_server_started) {
      _server.on("/", HTTP_GET, []() {
        _server.send_P(200, "text/html; charset=utf-8", CONFIG_PAGE);
      });
      _server.on("/save", HTTP_POST, []() {
        String ssid = _server.arg("ssid");
        String password = _server.arg("password");
        ssid.trim();
        if (ssid.isEmpty()) {
            _server.send(400, "text/plain; charset=utf-8", "Wi-Fi 名称不能为空");
            return;
        }
        save_credentials(ssid, password);
        _server.send(200, "text/plain; charset=utf-8", "已保存，设备即将重启。");
        delay(300);
        ESP.restart();
      });
      _server.on("/reset", HTTP_GET, []() {
        _server.send(200, "text/plain; charset=utf-8", "凭据已清除，设备即将重启。");
        delay(300);
        wifi_manager_clear_credentials();
        ESP.restart();
      });
      _server.onNotFound([]() {
        _server.sendHeader("Location", "/", true);
        _server.send(302, "text/plain", "");
      });
      _server.begin();
      _server_started = true;
    }
    Serial.printf("[WiFi] Configuration AP ready: %s, open http://%s/\n",
                  WIFI_CONFIG_AP_SSID, WiFi.softAPIP().toString().c_str());
}

bool wifi_manager_begin() {
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    bool have_credentials = load_credentials();
    // Start the HTTP service immediately. The AP is removed after STA connects,
    // while /reset remains reachable through the device's STA address.
    start_config_portal();
    if (!have_credentials) return false;
    start_sta_attempt();
    return WiFi.status() == WL_CONNECTED;
}

void wifi_manager_loop() {
    if (_server_started) _server.handleClient();

    unsigned long now = millis();
    bool connected = WiFi.status() == WL_CONNECTED;
    if (connected) {
        _sta_connecting = false;
        if (!_sta_connected) {
            _sta_connected = true;
            Serial.printf("[WiFi] Connected. SSID=%s IP=%s RSSI=%d dBm\n",
                          WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(), WiFi.RSSI());
            if (_config_ap_started) {
                WiFi.softAPdisconnect(true);
                WiFi.mode(WIFI_STA);
                _config_ap_started = false;
            }
        }
        return;
    }

    _sta_connected = false;
    if (_sta_connecting) {
        if (now - _connect_started_ms < WIFI_CONNECT_TIMEOUT_MS) return;
        _sta_connecting = false;
        WiFi.disconnect(false, false);
        Serial.printf("[WiFi] Connect timeout, status=%d.\n", (int)WiFi.status());
        start_config_portal();
    }

    if (!_ssid.isEmpty() && now - _last_retry_ms >= WIFI_RECONNECT_INTERVAL_MS) {
        start_sta_attempt();
    }
}

bool wifi_manager_is_connected() {
    return WiFi.status() == WL_CONNECTED;
}

String wifi_manager_local_ip() {
    return wifi_manager_is_connected() ? WiFi.localIP().toString() : String();
}

void wifi_manager_clear_credentials() {
    if (_prefs.begin("wifi", false)) {
        _prefs.clear();
        _prefs.putBool("force_ap", true);
        _prefs.end();
    }
    _ssid = "";
    _password = "";
    WiFi.disconnect(true, true);
    Serial.println("[WiFi] Saved credentials cleared.");
}
