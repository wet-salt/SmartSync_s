/**
 * @file wifi_manager.cpp
 * @brief Wi-Fi manager: AP captive-style config page + NVS credentials + reconnect.
 */

#include "wifi_manager.h"

static Preferences   _prefs;
static WebServer     _server(80);
static bool          _ap_mode        = false;
static bool          _sta_connected  = false;
static unsigned long _last_check_ms  = 0;

static const char PROV_HTML[] PROGMEM = R"rawhtml(
<!DOCTYPE html>
<html>
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width,initial-scale=1">
  <title>SmartGuide WiFi Config</title>
  <style>
    body{font-family:Arial,sans-serif;background:#f0f4ff;display:flex;justify-content:center;align-items:center;min-height:100vh;margin:0}
    .card{background:#fff;border-radius:16px;padding:32px 28px;width:320px;box-shadow:0 4px 24px rgba(0,0,0,.12)}
    h2{color:#1a4f8b;margin-bottom:24px;font-size:1.3em;text-align:center}
    label{display:block;font-size:.85em;color:#555;margin-bottom:4px}
    input{width:100%;box-sizing:border-box;padding:10px 12px;border:1.5px solid #c9e4f5;border-radius:8px;font-size:1em;margin-bottom:16px;outline:none}
    input:focus{border-color:#1a4f8b}
    button{width:100%;padding:12px;background:#1a4f8b;color:#fff;border:none;border-radius:8px;font-size:1em;cursor:pointer}
    button:active{background:#0f3360}
    .tip{font-size:.78em;color:#888;text-align:center;margin-top:16px;line-height:1.5}
  </style>
</head>
<body>
  <div class="card">
    <h2>SmartGuide<br>WiFi Config</h2>
    <form action="/connect" method="POST">
      <label>Wi-Fi Name (SSID)</label>
      <input type="text" name="ssid" placeholder="Example: SCU_Makers" required>
      <label>Password</label>
      <input type="password" name="pass" placeholder="Wi-Fi password">
      <button type="submit">Save and Connect</button>
    </form>
    <p class="tip">After saving, the device will restart and connect to the target Wi-Fi.</p>
  </div>
</body>
</html>
)rawhtml";

static void _save_credentials(const String& ssid, const String& password) {
    _prefs.begin("wifi", false);
    _prefs.putString("ssid", ssid);
    _prefs.putString("pass", password);
    _prefs.end();
    Serial.println("[WiFi] Credentials saved to NVS.");
}

static bool _load_credentials(String& ssid, String& password) {
    _prefs.begin("wifi", true);
    ssid = _prefs.getString("ssid", "");
    password = _prefs.getString("pass", "");
    _prefs.end();
    return ssid.length() > 0;
}

void wifi_manager_clear_credentials() {
    _prefs.begin("wifi", false);
    _prefs.clear();
    _prefs.end();
    Serial.println("[WiFi] Credentials cleared. Device will enter AP config mode after restart.");
}

static void _setup_ap_server() {
    _server.on("/", HTTP_GET, []() {
        _server.send_P(200, "text/html; charset=utf-8", PROV_HTML);
    });

    _server.on("/connect", HTTP_POST, []() {
        String ssid = _server.arg("ssid");
        String pass = _server.arg("pass");
        ssid.trim();

        if (ssid.length() == 0) {
            _server.send(400, "text/html; charset=utf-8",
                         "<p style='font-family:Arial;color:red'>SSID cannot be empty.<br><a href='/'>Back</a></p>");
            return;
        }

        Serial.printf("[WiFi] Provisioning target SSID: %s\n", ssid.c_str());
        _save_credentials(ssid, pass);
        _server.send(200, "text/html; charset=utf-8",
                     "<p style='font-family:Arial;color:green;text-align:center'>Saved. Device is restarting...</p>");
        delay(1200);
        ESP.restart();
    });

    _server.on("/reset", HTTP_GET, []() {
        wifi_manager_clear_credentials();
        _server.send(200, "text/html; charset=utf-8",
                     "<p style='font-family:Arial;text-align:center'>Credentials cleared. Restarting...</p>");
        delay(1200);
        ESP.restart();
    });

    _server.onNotFound([]() {
        _server.send(404, "text/plain", "Not Found");
    });

    _server.begin();
}

static bool _connect_sta(const String& ssid, const String& password) {
    _ap_mode = false;
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid.c_str(), password.c_str());
    Serial.printf("[WiFi] Connecting to SSID: %s ", ssid.c_str());

    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED) {
        if (millis() - start > WIFI_CONNECT_TIMEOUT_MS) {
            Serial.println("\n[WiFi] Connect timeout.");
            return false;
        }
        delay(200);
        Serial.print(".");
    }

    Serial.printf("\n[WiFi] Connected. IP: %s\n", WiFi.localIP().toString().c_str());
    return true;
}

static void _start_ap_mode() {
    _ap_mode = true;
    _sta_connected = false;

    WiFi.persistent(false);
    WiFi.disconnect(true, true);
    delay(200);
    WiFi.mode(WIFI_AP);
    delay(100);

    bool ap_ok = WiFi.softAP(WIFI_AP_SSID, WIFI_AP_PASSWORD, 6, 0, 4);
    delay(300);

    String actual_ssid = WiFi.softAPSSID();
    IPAddress ap_ip = WiFi.softAPIP();

    Serial.println("[WiFi] AP config mode started.");
    Serial.printf("[WiFi]   requested SSID: %s\n", WIFI_AP_SSID);
    Serial.printf("[WiFi]   actual SSID   : %s\n", actual_ssid.c_str());
    Serial.printf("[WiFi]   password      : %s\n", WIFI_AP_PASSWORD);
    Serial.printf("[WiFi]   softAP result : %s\n", ap_ok ? "OK" : "FAILED");
    Serial.printf("[WiFi]   AP MAC        : %s\n", WiFi.softAPmacAddress().c_str());
    Serial.printf("[WiFi]   config page   : http://%s/\n", ap_ip.toString().c_str());

    _setup_ap_server();
}

bool wifi_manager_begin() {
    String ssid, password;
    if (_load_credentials(ssid, password)) {
        Serial.printf("[WiFi] Saved credentials found, trying SSID: %s\n", ssid.c_str());
        if (_connect_sta(ssid, password)) {
            _sta_connected = true;
            _setup_ap_server();
            return true;
        }

        Serial.println("[WiFi] Saved Wi-Fi failed. Clearing credentials and entering AP config mode.");
        wifi_manager_clear_credentials();
    } else {
        Serial.println("[WiFi] No saved credentials. Entering AP config mode.");
    }

    _start_ap_mode();
    return false;
}

void wifi_manager_loop() {
    _server.handleClient();

    if (_ap_mode) return;

    unsigned long now = millis();
    if (now - _last_check_ms < 5000) return;
    _last_check_ms = now;

    if (WiFi.status() != WL_CONNECTED) {
        _sta_connected = false;
        Serial.println("[WiFi] Disconnected, trying reconnect...");
        String ssid, password;
        if (_load_credentials(ssid, password) && _connect_sta(ssid, password)) {
            _sta_connected = true;
        }
    }
}

bool wifi_manager_is_connected() {
    return (!_ap_mode) && (WiFi.status() == WL_CONNECTED);
}

String wifi_manager_local_ip() {
    if (!wifi_manager_is_connected()) return "";
    return WiFi.localIP().toString();
}
