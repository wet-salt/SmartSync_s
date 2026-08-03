#pragma once

#if __has_include("private_config.h")
#include "private_config.h"
#endif

#ifndef SMARTSYNC_FIRMWARE_VERSION
#define SMARTSYNC_FIRMWARE_VERSION "3.0.0"
#endif

#ifndef SMARTSYNC_HARDWARE_MODEL
#define SMARTSYNC_HARDWARE_MODEL "ESP32-P4-SMARTSYNC"
#endif

#ifndef SMARTSYNC_OTA_PUBLIC_KEY
#define SMARTSYNC_OTA_PUBLIC_KEY ""
#endif
