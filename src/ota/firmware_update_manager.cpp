#include "firmware_update_manager.h"

#include <ArduinoJson.h>

#include "diagnostics/runtime_identity.h"

FirmwareUpdateManager firmware_update_manager;

static bool is_hex_sha256(const String& value) {
    if (value.length() != 64) return false;
    for (size_t i = 0; i < value.length(); ++i) {
        if (!isxdigit(static_cast<unsigned char>(value[i]))) return false;
    }
    return true;
}

bool FirmwareUpdateManager::parse_manifest(const String& json,
                                           FirmwareManifest& manifest,
                                           String& error_code) const {
    JsonDocument document;
    if (deserializeJson(document, json)) {
        error_code = "OTA_MANIFEST_INVALID_JSON";
        return false;
    }
    JsonObjectConst data = document["data"];
    if (data.isNull()) data = document.as<JsonObjectConst>();
    manifest.version = data["version"] | "";
    manifest.hardware_model = data["hardwareModel"] | "";
    manifest.minimum_version = data["minimumVersion"] | "";
    manifest.url = data["url"] | "";
    manifest.size = data["size"] | 0;
    manifest.sha256 = data["sha256"] | "";
    manifest.signature = data["signature"] | "";
    manifest.mandatory = data["mandatory"] | false;
    return validate_manifest(manifest, error_code);
}

bool FirmwareUpdateManager::validate_manifest(
    const FirmwareManifest& manifest,
    String& error_code) const {
    if (manifest.version.isEmpty() ||
        manifest.hardware_model != SMARTSYNC_HARDWARE_MODEL) {
        error_code = "OTA_MANIFEST_TARGET_MISMATCH";
        return false;
    }
    if (!manifest.url.startsWith("https://")) {
        error_code = "OTA_URL_NOT_HTTPS";
        return false;
    }
    if (manifest.size == 0 || manifest.size > 8U * 1024U * 1024U) {
        error_code = "OTA_IMAGE_SIZE_INVALID";
        return false;
    }
    if (!is_hex_sha256(manifest.sha256)) {
        error_code = "OTA_SHA256_INVALID";
        return false;
    }
    if (manifest.signature.isEmpty()) {
        error_code = "OTA_SIGNATURE_MISSING";
        return false;
    }
    if (String(SMARTSYNC_OTA_PUBLIC_KEY).isEmpty()) {
        error_code = "OTA_PUBLIC_KEY_MISSING";
        return false;
    }
    error_code = "";
    return true;
}

int FirmwareUpdateManager::compare_versions(const String& left,
                                            const String& right) {
    size_t left_start = 0;
    size_t right_start = 0;
    for (uint8_t part = 0; part < 4; ++part) {
        size_t left_end = left.indexOf('.', left_start);
        size_t right_end = right.indexOf('.', right_start);
        String left_part = left_end == static_cast<size_t>(-1)
                               ? left.substring(left_start)
                               : left.substring(left_start, left_end);
        String right_part = right_end == static_cast<size_t>(-1)
                                ? right.substring(right_start)
                                : right.substring(right_start, right_end);
        long left_value = left_part.toInt();
        long right_value = right_part.toInt();
        if (left_value != right_value) return left_value < right_value ? -1 : 1;
        if (left_end == static_cast<size_t>(-1) &&
            right_end == static_cast<size_t>(-1)) {
            return 0;
        }
        left_start = left_end == static_cast<size_t>(-1)
                         ? left.length() : left_end + 1;
        right_start = right_end == static_cast<size_t>(-1)
                          ? right.length() : right_end + 1;
    }
    return 0;
}

bool FirmwareUpdateManager::update_required(
    const FirmwareManifest& manifest) const {
    return compare_versions(SMARTSYNC_FIRMWARE_VERSION, manifest.version) < 0;
}
