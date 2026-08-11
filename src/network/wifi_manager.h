#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>

// Only this 2.4 GHz phone hotspot is used by this firmware build.
#define WIFI_STA_SSID     "shazilian"
#define WIFI_STA_PASSWORD "fqaq2224"

#define WIFI_CONNECT_TIMEOUT_MS       15000
#define WIFI_RECONNECT_INTERVAL_MS    10000

// Connect once at startup. Failure is non-fatal; wifi_manager_loop() keeps retrying.
bool wifi_manager_begin();

// Maintain the STA link and retry without deleting the fixed credentials.
void wifi_manager_loop();

bool wifi_manager_is_connected();
String wifi_manager_local_ip();

// Kept for API compatibility. Fixed credentials are never removed in this build.
void wifi_manager_clear_credentials();
