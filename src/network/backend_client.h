#pragma once

#include <Arduino.h>
#include "backend_models.h"

bool backend_client_initialize(BackendError* error = nullptr);
bool backend_client_login(BackendError* error = nullptr);
bool backend_client_refresh_config(BackendError* error = nullptr);

bool backend_client_navigate_nfc(const String& scanned_uid,
                                 NavigationSession& session,
                                 BackendError* error = nullptr);

bool backend_client_navigate_text(const String& text,
                                  const String& optional_nfc_uid,
                                  NavigationSession& session,
                                  BackendError* error = nullptr);

bool backend_client_report_emergency(const String& optional_nfc_uid,
                                     const String& optional_session_id,
                                     EmergencyReport& report,
                                     BackendError* error = nullptr,
                                     const String& stable_request_id = "",
                                     const String& stable_device_time = "");

bool backend_client_report_navigation_event(
    const NavigationEvent& event,
    BackendError* error = nullptr);

bool backend_client_send_heartbeat(
    const DeviceHealthSnapshot& health,
    HeartbeatResponse& heartbeat,
    BackendError* error = nullptr);

bool backend_client_report_fault(
    const FaultRecord& fault,
    BackendError* error = nullptr);

bool backend_client_is_authenticated();
