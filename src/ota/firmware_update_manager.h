#pragma once

#include <Arduino.h>

#include "network/backend_models.h"

class FirmwareUpdateManager {
public:
    bool parse_manifest(const String& json,
                        FirmwareManifest& manifest,
                        String& error_code) const;
    bool validate_manifest(const FirmwareManifest& manifest,
                           String& error_code) const;
    bool update_required(const FirmwareManifest& manifest) const;
    static int compare_versions(const String& left, const String& right);
};

extern FirmwareUpdateManager firmware_update_manager;
