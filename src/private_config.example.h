#pragma once

// Copy this file to src/private_config.h for local development.
// Never commit the real file. Production devices should receive these values
// through a controlled provisioning process with NVS/flash encryption enabled.

#define WIFI_STA_SSID ""
#define WIFI_STA_PASSWORD ""

#define SMARTSYNC_SERVER_URL "https://backend.example.com"
#define SMARTSYNC_TERMINAL_CODE ""
#define SMARTSYNC_PROVISIONING_SECRET ""
#define SMARTSYNC_ROOT_CA R"PEM(
-----BEGIN CERTIFICATE-----
Replace with the backend root CA certificate.
-----END CERTIFICATE-----
)PEM"

#define SMARTSYNC_FIRMWARE_VERSION "3.0.0"
#define SMARTSYNC_HARDWARE_MODEL "ESP32-P4-SMARTSYNC"
// PEM-encoded public key used to verify the backend firmware manifest/image.
// Leave empty to keep OTA fail-closed.
#define SMARTSYNC_OTA_PUBLIC_KEY ""

#define ASR_APPID ""
#define ASR_API_KEY ""
#define ASR_API_SEC ""
