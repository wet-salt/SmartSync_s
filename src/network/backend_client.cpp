#include "backend_client.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include "network/map_cache.h"

static String jwt_token;

#if SMARTSYNC_ENABLE_VIRTUAL_PATIENTS
struct VirtualPatient {
    const char* name;
    const char* name_en;
    const char* destination;
    const char* direction;
    const char* to_node;
    const char* guidance_cn;
    const char* guidance_en;
    int distance;
};

static const VirtualPatient VIRTUAL_PATIENTS[] = {
    {"用户01", "User 01", "心电图室", "向前", "ECG_1F",
     "请沿中央通道直行约12米，心电图室位于通道尽端。",
     "Proceed along the central corridor for about 12 m. The ECG room is at the end.", 12},
    {"用户02", "User 02", "门诊药房", "向右", "PHARMACY_1F",
     "请沿右侧主通道前行约15米，抵达路口后左转，门诊药房位于前方。",
     "Follow the right corridor for about 15 m, then turn left at the junction.", 15},
    {"用户03", "User 03", "挂号收费处", "向左", "REGISTER_1F",
     "请沿左侧主通道前行约14米，挂号收费处位于前方右侧。",
     "Follow the left corridor for about 14 m. Registration is ahead on the right.", 14},
    {"用户04", "User 04", "洗手间", "向左", "WASHROOM_1F",
     "请沿左侧通道前行约10米，至第一个路口右转，再前行约6米，洗手间位于通道右侧。",
     "Follow the left corridor for about 10 m, turn right at the first junction, then continue for 6 m.", 16},
    {"用户05", "User 05", "1楼大厅入口", "向前", "LOBBY_1F",
     "请沿中央通道直行约8米，1楼大厅入口位于通道尽端。",
     "Proceed along the central corridor for about 8 m. The lobby entrance is at the end.", 8},
};

static void make_virtual_navigation(const String& scanned_uid,
                                    BackendNavigationResult& result) {
    constexpr size_t count = sizeof(VIRTUAL_PATIENTS) / sizeof(VIRTUAL_PATIENTS[0]);
    static size_t last_index = count;
    size_t index = esp_random() % count;
    if (count > 1 && index == last_index) index = (index + 1) % count;
    last_index = index;

    const VirtualPatient& patient = VIRTUAL_PATIENTS[index];
    result.display_name = patient.name;
    result.display_name_en = patient.name_en;
    result.from_node_code = BACKEND_NODE_ID;
    result.to_node_code = patient.to_node;
    result.destination = patient.destination;
    result.direction = patient.direction;
    result.guidance_cn = patient.guidance_cn;
    result.guidance_en = patient.guidance_en;
    result.audio_file = "";
    result.total_distance = patient.distance;

    Serial.printf("[Backend] Virtual patient: card=%s patient=%s destination=%s direction=%s\n",
                  scanned_uid.c_str(), patient.name, patient.destination, patient.direction);
}
#endif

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
#if SMARTSYNC_ENABLE_VIRTUAL_PATIENTS
    make_virtual_navigation(scanned_uid, result);
    return true;
#endif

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

// ======================================================
//  局部地图拉取（带 Flash 缓存，按 v 版本比对）
// ======================================================
bool backend_client_fetch_local_map(int radius,
                                    BackendLocalMap& out_map) {
    // ── ① 尝试读缓存，避免每次启动重复请求 ──────────────
    int32_t cached_ver = 0;
    String cached_json;
    bool have_cache = map_cache_load(cached_ver, cached_json);
    auto fallback_to_cache = [&]() -> bool {
        if (have_cache && map_parse_payload(cached_json, out_map)) {
            Serial.println("[Backend] Local map: fallback to cached");
            return true;
        }
        return false;
    };

    // 离线时直接用缓存（如果有）
    if (WiFi.status() != WL_CONNECTED) {
        if (have_cache && map_parse_payload(cached_json, out_map)) {
            Serial.println("[Backend] Local map: using cached (offline)");
            return true;
        }
        Serial.println("[Backend] Local map skipped: Wi-Fi is not connected.");
        return false;
    }

    // ── ② 确保已登录（拿终端 JWT）───────────────────────
    if (jwt_token.isEmpty() && !backend_client_login()) return false;

    // ── ③ 请求 local-map ──────────────────────────────
    if (radius < 0) radius = 0;
    if (radius > 5) radius = 5;
    String url = String(BACKEND_BASE_URL) + "/api/substation/local-map?radius=" + radius;

    HTTPClient http;
    http.setConnectTimeout(5000);
    http.setTimeout(10000);
    if (!http.begin(url)) {
        Serial.println("[Backend] Local map HTTP begin failed.");
        return false;
    }
    http.addHeader("Authorization", String("Bearer ") + jwt_token);
    int status = http.GET();
    String payload = http.getString();
    http.end();

    if (status != HTTP_CODE_OK) {
        Serial.printf("[Backend] Local map HTTP status=%d payload=%s\n",
                      status, payload.c_str());
        // 401 令牌失效：重新登录再试一次
        if (status == HTTP_CODE_UNAUTHORIZED && backend_client_login()) {
            HTTPClient http2;
            http2.setConnectTimeout(5000);
            http2.setTimeout(10000);
            if (http2.begin(url)) {
                http2.addHeader("Authorization", String("Bearer ") + jwt_token);
                int status2 = http2.GET();
                payload = http2.getString();
                http2.end();
                if (status2 == HTTP_CODE_OK) status = status2;
            }
        }
        if (status != HTTP_CODE_OK) {
            // 网络失败时回退到缓存
            return fallback_to_cache();
        }
    }

    // ── ④ 解析响应 ────────────────────────────────────
    JsonDocument response;
    if (!parse_success(payload, response)) return fallback_to_cache();
    JsonObject data = response["data"];
    if (data.isNull()) {
        Serial.println("[Backend] Local map response has no data.");
        return fallback_to_cache();
    }

    String data_json;
    serializeJson(data, data_json);
    // BackendLocalMap is intentionally parsed directly into the caller-owned
    // buffer. A temporary instance is over 12 KB and can overflow the 16 KB
    // network task stack once HTTP/TLS call frames are included.
    if (!map_parse_payload(data_json, out_map)) return fallback_to_cache();

    // ── ⑤ 版本比对：变了才更新缓存 ────────────────────
    if (have_cache && out_map.version == cached_ver) {
        Serial.printf("[Backend] Local map v%d unchanged, using cached.\n",
                      out_map.version);
        return true;
    }

    // 新版本（或无缓存）→ 落盘并返回
    if (!have_cache || out_map.version != cached_ver) {
        map_cache_save(out_map.version, data_json);
    }
    return true;
}
