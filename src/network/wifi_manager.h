#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <Preferences.h>

#if __has_include("private_config.h")
#include "private_config.h"
#endif

#ifndef WIFI_STA_SSID
#define WIFI_STA_SSID ""
#endif
#ifndef WIFI_STA_PASSWORD
#define WIFI_STA_PASSWORD ""
#endif

#define WIFI_CONNECT_TIMEOUT_MS       15000
#define WIFI_RECONNECT_INTERVAL_MS    10000

// Connect once at startup. Failure is non-fatal; wifi_manager_loop() keeps retrying.
bool wifi_manager_begin();

// Maintain the STA link and retry with the saved credentials.
void wifi_manager_loop();

bool wifi_manager_is_connected();
String wifi_manager_local_ip();

// Clear credentials stored in NVS.
void wifi_manager_clear_credentials();
