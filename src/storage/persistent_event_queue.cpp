#include "persistent_event_queue.h"

#include <ArduinoJson.h>
#include <LittleFS.h>

static constexpr const char* QUEUE_PATH = "/navigation-events.json";
static constexpr const char* QUEUE_TEMP_PATH = "/navigation-events.tmp";
static constexpr const char* QUEUE_BACKUP_PATH = "/navigation-events.bak";

PersistentEventQueue navigation_event_queue;
PersistentEmergencyQueue emergency_event_queue;

static void event_to_json(const NavigationEvent& event, JsonObject object) {
    object["eventId"] = event.event_id;
    object["navigationSessionId"] = event.session_id;
    object["type"] = event.type;
    object["stepIndex"] = event.step_index;
    object["nodeCode"] = event.node_code;
    object["deviceTime"] = event.device_time;
    object["errorCode"] = event.error_code;
}

static NavigationEvent event_from_json(JsonObjectConst object) {
    NavigationEvent event;
    event.event_id = object["eventId"] | "";
    event.session_id = object["navigationSessionId"] | "";
    event.type = object["type"] | "";
    event.step_index = object["stepIndex"] | -1;
    event.node_code = object["nodeCode"] | "";
    event.device_time = object["deviceTime"] | "";
    event.error_code = object["errorCode"] | "";
    return event;
}

bool PersistentEventQueue::begin() {
    if (!LittleFS.begin(false)) {
        Serial.println("[Queue] LittleFS mount failed; attempting first-use format.");
        if (!LittleFS.begin(true)) {
            Serial.println("[Queue] LittleFS unavailable.");
            return false;
        }
    }

    if (!LittleFS.exists(QUEUE_PATH) &&
        LittleFS.exists(QUEUE_BACKUP_PATH)) {
        LittleFS.rename(QUEUE_BACKUP_PATH, QUEUE_PATH);
    }
    bool ok = load();
    Serial.printf("[Queue] Navigation event queue: %u item(s), status=%s\n",
                  static_cast<unsigned>(events_.size()), ok ? "OK" : "failed");
    return ok;
}

bool PersistentEventQueue::load() {
    events_.clear();
    if (!LittleFS.exists(QUEUE_PATH)) return true;

    File file = LittleFS.open(QUEUE_PATH, FILE_READ);
    if (!file) return false;
    if (file.size() > MAX_FILE_BYTES) {
        file.close();
        LittleFS.rename(QUEUE_PATH, "/navigation-events.corrupt");
        return false;
    }

    JsonDocument document;
    DeserializationError error = deserializeJson(document, file);
    file.close();
    if (error) {
        LittleFS.rename(QUEUE_PATH, "/navigation-events.corrupt");
        return false;
    }

    JsonArrayConst array = document.as<JsonArrayConst>();
    for (JsonObjectConst object : array) {
        NavigationEvent event = event_from_json(object);
        if (event.event_id.isEmpty() || event.session_id.isEmpty() ||
            event.type.isEmpty()) {
            continue;
        }
        events_.push_back(event);
        if (events_.size() >= MAX_EVENTS) break;
    }
    return true;
}

bool PersistentEventQueue::persist() const {
    JsonDocument document;
    JsonArray array = document.to<JsonArray>();
    for (const NavigationEvent& event : events_) {
        event_to_json(event, array.add<JsonObject>());
    }

    File temporary = LittleFS.open(QUEUE_TEMP_PATH, FILE_WRITE);
    if (!temporary) return false;
    size_t written = serializeJson(document, temporary);
    temporary.flush();
    temporary.close();
    if (written == 0 || written > MAX_FILE_BYTES) {
        LittleFS.remove(QUEUE_TEMP_PATH);
        return false;
    }

    LittleFS.remove(QUEUE_BACKUP_PATH);
    if (LittleFS.exists(QUEUE_PATH) &&
        !LittleFS.rename(QUEUE_PATH, QUEUE_BACKUP_PATH)) {
        LittleFS.remove(QUEUE_TEMP_PATH);
        return false;
    }
    if (!LittleFS.rename(QUEUE_TEMP_PATH, QUEUE_PATH)) {
        if (LittleFS.exists(QUEUE_BACKUP_PATH)) {
            LittleFS.rename(QUEUE_BACKUP_PATH, QUEUE_PATH);
        }
        return false;
    }
    LittleFS.remove(QUEUE_BACKUP_PATH);
    return true;
}

bool PersistentEventQueue::enqueue(const NavigationEvent& event) {
    if (event.event_id.isEmpty() || event.session_id.isEmpty() ||
        event.type.isEmpty()) {
        return false;
    }
    for (const NavigationEvent& existing : events_) {
        if (existing.event_id == event.event_id) return true;
    }
    if (events_.size() >= MAX_EVENTS) {
        Serial.println("[Queue] Navigation event queue is full.");
        return false;
    }
    events_.push_back(event);
    if (persist()) return true;
    events_.pop_back();
    return false;
}

bool PersistentEventQueue::peek(NavigationEvent& event) const {
    if (events_.empty()) return false;
    event = events_.front();
    return true;
}

bool PersistentEventQueue::remove(const String& event_id) {
    for (auto iterator = events_.begin(); iterator != events_.end(); ++iterator) {
        if (iterator->event_id != event_id) continue;
        NavigationEvent removed = *iterator;
        size_t index = static_cast<size_t>(iterator - events_.begin());
        events_.erase(iterator);
        if (persist()) return true;
        events_.insert(events_.begin() + index, removed);
        return false;
    }
    return true;
}

size_t PersistentEventQueue::size() const {
    return events_.size();
}

static constexpr const char* SOS_PATH = "/sos-events.json";
static constexpr const char* SOS_TEMP_PATH = "/sos-events.tmp";
static constexpr const char* SOS_BACKUP_PATH = "/sos-events.bak";

bool PersistentEmergencyQueue::begin() {
    if (!LittleFS.exists(SOS_PATH) &&
        LittleFS.exists(SOS_BACKUP_PATH)) {
        LittleFS.rename(SOS_BACKUP_PATH, SOS_PATH);
    }
    return load();
}

bool PersistentEmergencyQueue::load() {
    events_.clear();
    if (!LittleFS.exists(SOS_PATH)) return true;
    File file = LittleFS.open(SOS_PATH, FILE_READ);
    if (!file || file.size() > 16 * 1024) {
        if (file) file.close();
        return false;
    }
    JsonDocument document;
    DeserializationError error = deserializeJson(document, file);
    file.close();
    if (error) return false;
    for (JsonObjectConst object : document.as<JsonArrayConst>()) {
        PendingEmergency emergency;
        emergency.request_id = object["requestId"] | "";
        emergency.session_id = object["navigationSessionId"] | "";
        emergency.device_time = object["deviceTime"] | "";
        if (!emergency.request_id.isEmpty()) events_.push_back(emergency);
        if (events_.size() >= MAX_EVENTS) break;
    }
    return true;
}

bool PersistentEmergencyQueue::persist() const {
    JsonDocument document;
    JsonArray array = document.to<JsonArray>();
    for (const PendingEmergency& emergency : events_) {
        JsonObject object = array.add<JsonObject>();
        object["requestId"] = emergency.request_id;
        object["navigationSessionId"] = emergency.session_id;
        object["deviceTime"] = emergency.device_time;
    }
    File file = LittleFS.open(SOS_TEMP_PATH, FILE_WRITE);
    if (!file) return false;
    size_t written = serializeJson(document, file);
    file.flush();
    file.close();
    if (written == 0 || written > 16 * 1024) {
        LittleFS.remove(SOS_TEMP_PATH);
        return false;
    }
    LittleFS.remove(SOS_BACKUP_PATH);
    if (LittleFS.exists(SOS_PATH) &&
        !LittleFS.rename(SOS_PATH, SOS_BACKUP_PATH)) {
        LittleFS.remove(SOS_TEMP_PATH);
        return false;
    }
    if (!LittleFS.rename(SOS_TEMP_PATH, SOS_PATH)) {
        if (LittleFS.exists(SOS_BACKUP_PATH)) {
            LittleFS.rename(SOS_BACKUP_PATH, SOS_PATH);
        }
        return false;
    }
    LittleFS.remove(SOS_BACKUP_PATH);
    return true;
}

bool PersistentEmergencyQueue::enqueue(
    const PendingEmergency& emergency) {
    if (emergency.request_id.isEmpty()) return false;
    for (const PendingEmergency& existing : events_) {
        if (existing.request_id == emergency.request_id) return true;
    }
    if (events_.size() >= MAX_EVENTS) return false;
    events_.push_back(emergency);
    if (persist()) return true;
    events_.pop_back();
    return false;
}

bool PersistentEmergencyQueue::peek(PendingEmergency& emergency) const {
    if (events_.empty()) return false;
    emergency = events_.front();
    return true;
}

bool PersistentEmergencyQueue::remove(const String& request_id) {
    for (auto iterator = events_.begin(); iterator != events_.end(); ++iterator) {
        if (iterator->request_id != request_id) continue;
        PendingEmergency removed = *iterator;
        size_t index = static_cast<size_t>(iterator - events_.begin());
        events_.erase(iterator);
        if (persist()) return true;
        events_.insert(events_.begin() + index, removed);
        return false;
    }
    return true;
}

size_t PersistentEmergencyQueue::size() const {
    return events_.size();
}
