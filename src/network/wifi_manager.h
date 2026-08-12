#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>
#include "config/smartsync_secrets.h"

#define WIFI_CONFIG_AP_SSID     "SmartGuide_Config"
#define WIFI_CONFIG_AP_PASSWORD "12345678"

#define WIFI_CONNECT_TIMEOUT_MS       15000
#define WIFI_RECONNECT_INTERVAL_MS    10000

// Starts STA when credentials exist; otherwise starts the configuration AP.
bool wifi_manager_begin();

// Maintain STA reconnects and service the configuration HTTP portal.
void wifi_manager_loop();

bool wifi_manager_is_connected();
String wifi_manager_local_ip();

// Clear saved credentials and return to configuration AP mode.
void wifi_manager_clear_credentials();
