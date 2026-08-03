#pragma once

#include <Arduino.h>
#include "network/backend_models.h"

enum class NavigationState {
    IDLE,
    REQUESTING,
    NAVIGATING,
    ARRIVED,
    COMPLETED,
    REQUEST_FAILED,
    CANCELLED,
    EXPIRED,
    FAILED,
};

enum class NavigationAdvanceResult {
    NO_ACTIVE_SESSION,
    UNKNOWN_NODE,
    DUPLICATE_NODE,
    STEP_ADVANCED,
    ARRIVED,
};

class NavigationManager {
public:
    void begin_request(const String& request_id);
    bool start(const NavigationSession& session);
    void fail();
    void cancel();
    void complete();
    void expire();
    void mark_failed();
    NavigationAdvanceResult observe_node(const String& node_code);
    NavigationAdvanceResult observe_nfc(const String& nfc_uid);

    NavigationState state() const;
    const NavigationSession& session() const;
    const NavigationStep* current_step() const;
    size_t current_step_index() const;
    const String& current_node_code() const;
    const String& last_nfc_uid() const;
    void set_last_nfc_uid(const String& uid);

private:
    NavigationState state_ = NavigationState::IDLE;
    NavigationSession session_;
    size_t current_step_index_ = 0;
    String current_node_code_;
    String last_nfc_uid_;
};

extern NavigationManager navigation_manager;
