#pragma once

#include <Arduino.h>
#include <vector>
#include "network/backend_models.h"

class PersistentEventQueue {
public:
    static constexpr size_t MAX_EVENTS = 128;
    static constexpr size_t MAX_FILE_BYTES = 64 * 1024;

    bool begin();
    bool enqueue(const NavigationEvent& event);
    bool peek(NavigationEvent& event) const;
    bool remove(const String& event_id);
    size_t size() const;

private:
    bool load();
    bool persist() const;
    std::vector<NavigationEvent> events_;
};

extern PersistentEventQueue navigation_event_queue;

class PersistentEmergencyQueue {
public:
    static constexpr size_t MAX_EVENTS = 32;

    bool begin();
    bool enqueue(const PendingEmergency& emergency);
    bool peek(PendingEmergency& emergency) const;
    bool remove(const String& request_id);
    size_t size() const;

private:
    bool load();
    bool persist() const;
    std::vector<PendingEmergency> events_;
};

extern PersistentEmergencyQueue emergency_event_queue;
