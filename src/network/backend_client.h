#pragma once

#include <Arduino.h>

struct BackendNavigationResult {
    String from_node_code;
    String to_node_code;
    String destination;
    String direction;
    String audio_file;
    int total_distance = 0;
};

#define BACKEND_BASE_URL        "http://20.196.218.72:10138"
#define BACKEND_TERMINAL_CODE   "T001"
#define BACKEND_TERMINAL_SECRET "SmartSync-T001-2026!"
#define BACKEND_NODE_ID         "ENTRY"

// Test fixture override. Clear this string after binding a physical RC522 UID.
#define BACKEND_TEST_NFC_UID     "TEST-CONSOLE-NFC-01"

bool backend_client_login();
bool backend_client_navigate_nfc(const String& scanned_uid,
                                 BackendNavigationResult& result);
