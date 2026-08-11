#include "backend_client.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>

static String jwt_token;

static bool parse_success(const String& payload, JsonDocument& doc) {
    DeserializationError error = deserializeJson(doc, payload);
    if (error) {
        Serial.printf("[Backend] JSON parse failed: %s\n", error.c_str());
        return false;
    }
    int code = doc["code"] | 0;
    if (code != 200) {
        const char* message = doc["message"] | "unknown error";
        Serial.printf("[Backend] API failed: code=%d message=%s\n", code, message);
        return false;
    }
    return true;
}

bool backend_client_login() {
    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("[Backend] Login skipped: Wi-Fi is not connected.");
        return false;
    }

    JsonDocument request;
    request["terminalCode"] = BACKEND_TERMINAL_CODE;
    request["secretKey"] = BACKEND_TERMINAL_SECRET;
    String body;
    serializeJson(request, body);

    HTTPClient http;
    http.setConnectTimeout(5000);
    http.setTimeout(8000);
    if (!http.begin(String(BACKEND_BASE_URL) + "/api/auth/login")) {
        Serial.println("[Backend] Login HTTP begin failed.");
        return false;
    }
    http.addHeader("Content-Type", "application/json");
    int status = http.POST(body);
    String payload = http.getString();
    http.end();

    if (status != HTTP_CODE_OK) {
        Serial.printf("[Backend] Login HTTP status=%d payload=%s\n", status, payload.c_str());
        return false;
    }

    JsonDocument response;
    if (!parse_success(payload, response)) return false;
    jwt_token = response["data"]["token"] | "";
    if (jwt_token.isEmpty()) {
        Serial.println("[Backend] Login response has no data.token.");
        return false;
    }
    Serial.printf("[Backend] Terminal login OK: %s\n", BACKEND_TERMINAL_CODE);
    return true;
}

static String ui_direction(const char* direction) {
    if (!direction) return "向前";
    if (!strcmp(direction, "left")) return "向左";
    if (!strcmp(direction, "right")) return "向右";
    if (!strcmp(direction, "back") || !strcmp(direction, "backward")) return "向后";
    return "向前";
}

static bool navigate_once(const String& nfc_uid,
                          BackendNavigationResult& result,
                          int& http_status) {
    JsonDocument request;
    request["nodeId"] = BACKEND_NODE_ID;
    request["nfcUid"] = nfc_uid;
    String body;
    serializeJson(request, body);

    HTTPClient http;
    http.setConnectTimeout(5000);
    http.setTimeout(10000);
    if (!http.begin(String(BACKEND_BASE_URL) + "/api/map/nfc-navigate")) {
        Serial.println("[Backend] Navigation HTTP begin failed.");
        http_status = -1;
        return false;
    }
    http.addHeader("Content-Type", "application/json");
    http.addHeader("Authorization", String("Bearer ") + jwt_token);
    http_status = http.POST(body);
    String payload = http.getString();
    http.end();

    if (http_status != HTTP_CODE_OK) {
        Serial.printf("[Backend] Navigation HTTP status=%d payload=%s\n",
                      http_status, payload.c_str());
        return false;
    }

    JsonDocument response;
    if (!parse_success(payload, response)) return false;
    JsonObject data = response["data"];
    JsonArray steps = data["steps"];
    if (steps.isNull() || steps.size() == 0) {
        Serial.println("[Backend] Navigation response has no steps.");
        return false;
    }

    result.from_node_code = data["fromNodeCode"] | "";
    result.to_node_code = data["toNodeCode"] | "";
    result.total_distance = data["totalDistance"] | 0;

    JsonObject first = steps[0];
    JsonObject last = steps[steps.size() - 1];
    result.direction = ui_direction(first["direction"] | nullptr);
    result.destination = last["nodeName"] | result.to_node_code;
    result.audio_file = first["audioFile"] | "";

    Serial.printf("[Backend] Navigation OK: %s -> %s, %dm, direction=%s\n",
                  result.from_node_code.c_str(), result.to_node_code.c_str(),
                  result.total_distance, result.direction.c_str());
    return true;
}

bool backend_client_navigate_nfc(const String& scanned_uid,
                                 BackendNavigationResult& result) {
    if (WiFi.status() != WL_CONNECTED) {
        Serial.println("[Backend] Navigation skipped: Wi-Fi is not connected.");
        return false;
    }

    String uid = strlen(BACKEND_TEST_NFC_UID) ? BACKEND_TEST_NFC_UID : scanned_uid;
    if (uid != scanned_uid) {
        Serial.printf("[Backend] Fixture NFC override: %s -> %s\n",
                      scanned_uid.c_str(), uid.c_str());
    }
    if (jwt_token.isEmpty() && !backend_client_login()) return false;

    int status = 0;
    if (navigate_once(uid, result, status)) return true;
    if (status == HTTP_CODE_UNAUTHORIZED) {
        jwt_token = "";
        if (backend_client_login()) return navigate_once(uid, result, status);
    }
    return false;
}
