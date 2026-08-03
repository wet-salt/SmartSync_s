#include "fault_manager.h"

#include <ArduinoJson.h>
#include <LittleFS.h>
#include <time.h>

#include "diagnostics/runtime_identity.h"
#include "network/http_client.h"

static constexpr const char* FAULT_PATH = "/fault-events.json";
static constexpr const char* FAULT_TEMP_PATH = "/fault-events.tmp";
static constexpr const char* FAULT_BACKUP_PATH = "/fault-events.bak";
static constexpr size_t MAX_FAULT_FILE_BYTES = 48 * 1024;

FaultManager fault_manager;

static String fault_device_time() {
    time_t now = time(nullptr);
    if (now < 1700000000) return "";
    struct tm value;
    gmtime_r(&now, &value);
    char output[32];
    strftime(output, sizeof(output), "%Y-%m-%dT%H:%M:%SZ", &value);
    return String(output);
}

static void fault_to_json(const FaultRecord& fault, JsonObject object) {
    object["eventId"] = fault.event_id;
    object["level"] = fault.level;
    object["module"] = fault.module;
    object["code"] = fault.code;
    object["message"] = fault.message;
    object["firmwareVersion"] = fault.firmware_version;
    object["deviceTime"] = fault.device_time;
    object["uptimeMs"] = fault.uptime_ms;
    object["navigationSessionId"] = fault.navigation_session_id;
    object["occurrenceCount"] = fault.occurrence_count;
}

bool FaultManager::begin() {
    if (LittleFS.totalBytes() == 0 && !LittleFS.begin(false)) return false;
    if (!LittleFS.exists(FAULT_PATH) && LittleFS.exists(FAULT_BACKUP_PATH)) {
        LittleFS.rename(FAULT_BACKUP_PATH, FAULT_PATH);
    }
    return load();
}

bool FaultManager::load() {
    faults_.clear();
    if (!LittleFS.exists(FAULT_PATH)) return true;
    File file = LittleFS.open(FAULT_PATH, FILE_READ);
    if (!file || file.size() > MAX_FAULT_FILE_BYTES) {
        if (file) file.close();
        return false;
    }
    JsonDocument document;
    DeserializationError error = deserializeJson(document, file);
    file.close();
    if (error) return false;
    for (JsonObjectConst object : document.as<JsonArrayConst>()) {
        FaultRecord fault;
        fault.event_id = object["eventId"] | "";
        fault.level = object["level"] | "";
        fault.module = object["module"] | "";
        fault.code = object["code"] | "";
        fault.message = object["message"] | "";
        fault.firmware_version = object["firmwareVersion"] | "";
        fault.device_time = object["deviceTime"] | "";
        fault.uptime_ms = object["uptimeMs"] | 0;
        fault.navigation_session_id = object["navigationSessionId"] | "";
        fault.occurrence_count = object["occurrenceCount"] | 1;
        if (!fault.event_id.isEmpty() && !fault.module.isEmpty() &&
            !fault.code.isEmpty()) {
            faults_.push_back(fault);
        }
        if (faults_.size() >= MAX_FAULTS) break;
    }
    return true;
}

bool FaultManager::persist() const {
    JsonDocument document;
    JsonArray array = document.to<JsonArray>();
    for (const FaultRecord& fault : faults_) {
        fault_to_json(fault, array.add<JsonObject>());
    }
    File file = LittleFS.open(FAULT_TEMP_PATH, FILE_WRITE);
    if (!file) return false;
    size_t written = serializeJson(document, file);
    file.flush();
    file.close();
    if (written == 0 || written > MAX_FAULT_FILE_BYTES) {
        LittleFS.remove(FAULT_TEMP_PATH);
        return false;
    }
    LittleFS.remove(FAULT_BACKUP_PATH);
    if (LittleFS.exists(FAULT_PATH) &&
        !LittleFS.rename(FAULT_PATH, FAULT_BACKUP_PATH)) {
        LittleFS.remove(FAULT_TEMP_PATH);
        return false;
    }
    if (!LittleFS.rename(FAULT_TEMP_PATH, FAULT_PATH)) {
        if (LittleFS.exists(FAULT_BACKUP_PATH)) {
            LittleFS.rename(FAULT_BACKUP_PATH, FAULT_PATH);
        }
        return false;
    }
    LittleFS.remove(FAULT_BACKUP_PATH);
    return true;
}

bool FaultManager::report(const String& level,
                          const String& module,
                          const String& code,
                          const String& message,
                          const String& navigation_session_id) {
    if (level.isEmpty() || module.isEmpty() || code.isEmpty()) return false;
    for (FaultRecord& existing : faults_) {
        if (existing.module == module && existing.code == code) {
            ++existing.occurrence_count;
            existing.uptime_ms = millis();
            existing.device_time = fault_device_time();
            return persist();
        }
    }
    if (faults_.size() >= MAX_FAULTS) return false;
    FaultRecord fault;
    fault.event_id = backend_generate_uuid();
    fault.level = level.substring(0, 16);
    fault.module = module.substring(0, 32);
    fault.code = code.substring(0, 64);
    fault.message = message.substring(0, 160);
    fault.firmware_version = SMARTSYNC_FIRMWARE_VERSION;
    fault.device_time = fault_device_time();
    fault.uptime_ms = millis();
    fault.navigation_session_id = navigation_session_id.substring(0, 64);
    faults_.push_back(fault);
    if (persist()) return true;
    faults_.pop_back();
    return false;
}

bool FaultManager::peek(FaultRecord& fault) const {
    if (faults_.empty()) return false;
    fault = faults_.front();
    return true;
}

bool FaultManager::remove(const String& event_id) {
    for (auto iterator = faults_.begin(); iterator != faults_.end(); ++iterator) {
        if (iterator->event_id != event_id) continue;
        FaultRecord removed = *iterator;
        size_t index = static_cast<size_t>(iterator - faults_.begin());
        faults_.erase(iterator);
        if (persist()) return true;
        faults_.insert(faults_.begin() + index, removed);
        return false;
    }
    return true;
}

size_t FaultManager::size() const {
    return faults_.size();
}
