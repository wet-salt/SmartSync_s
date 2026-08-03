#include "backend_client.h"

#include <ArduinoJson.h>
#include <WiFi.h>
#include <time.h>

#include "device_config_manager.h"
#include "http_client.h"

static BackendHttpClient http_client;
static String access_token;

static void set_error(BackendError* error,
                      int http_status,
                      const String& code,
                      const String& message) {
    if (!error) return;
    error->http_status = http_status;
    error->code = code;
    error->message = message;
}

static String json_scalar_to_string(JsonVariantConst value) {
    if (value.is<const char*>()) return String(value.as<const char*>());
    if (value.is<int>()) return String(value.as<int>());
    if (value.is<long>()) return String(value.as<long>());
    return "";
}

static bool parse_api_response(const BackendHttpResponse& response,
                               JsonDocument& document,
                               BackendError* error) {
    if (!response.transport_error.isEmpty()) {
        set_error(error, response.status, response.transport_error,
                  "Network request failed");
        return false;
    }
    if (response.body.isEmpty()) {
        set_error(error, response.status, "EMPTY_RESPONSE",
                  "Backend returned an empty response");
        return false;
    }

    DeserializationError parse_error =
        deserializeJson(document, response.body);
    if (parse_error) {
        set_error(error, response.status, "INVALID_JSON", parse_error.c_str());
        return false;
    }

    String api_code = json_scalar_to_string(document["code"]);
    bool api_success = api_code.isEmpty() ||
                       api_code == "200" ||
                       api_code == "OK";
    if (response.status < 200 || response.status >= 300 || !api_success) {
        String message = document["message"] | "Backend request failed";
        set_error(error, response.status,
                  api_code.isEmpty() ? "HTTP_ERROR" : api_code,
                  message);
        return false;
    }
    return true;
}

static BackendHttpResponse request_with_retry(
    const String& method,
    const String& path,
    const String& body,
    const String& token) {
    BackendHttpResponse response;
    for (uint8_t attempt = 0; attempt < 3; ++attempt) {
        response = http_client.request(method, path, body, token);
        bool retryable = !response.transport_error.isEmpty() ||
                         response.status == 408 ||
                         response.status == 429 ||
                         response.status >= 500;
        if (!retryable || attempt == 2) break;
        delay(250U << attempt);
    }
    return response;
}

static bool authorized_request(const String& method,
                               const String& path,
                               const String& body,
                               BackendHttpResponse& response,
                               BackendError* error) {
    if (access_token.isEmpty() && !backend_client_login(error)) return false;

    response = request_with_retry(method, path, body, access_token);
    if (response.status != 401) return true;

    access_token = "";
    if (!backend_client_login(error)) return false;
    response = request_with_retry(method, path, body, access_token);
    return true;
}

static String masked_uid_for_log(const String& uid) {
    if (uid.length() <= 4) return "****";
    return "****" + uid.substring(uid.length() - 4);
}

bool backend_client_login(BackendError* error) {
    if (error) error->clear();
    const DeviceConfig& config = device_config_manager.get();
    if (!config.has_login_config()) {
        set_error(error, 0, "DEVICE_NOT_PROVISIONED",
                  "Terminal provisioning data is incomplete");
        return false;
    }

    JsonDocument request;
    request["terminalCode"] = config.terminal_code;
    request["secretKey"] = config.provisioning_secret;
    String body;
    serializeJson(request, body);

    BackendHttpResponse response =
        request_with_retry("POST", "/api/auth/login", body, "");
    JsonDocument document;
    if (!parse_api_response(response, document, error)) return false;

    JsonObjectConst data = document["data"];
    access_token = data["accessToken"] | data["token"] | "";
    if (access_token.isEmpty()) {
        set_error(error, response.status, "TOKEN_MISSING",
                  "Login response has no access token");
        return false;
    }

    JsonObjectConst terminal = data["terminal"];
    TerminalIdentity identity;
    if (!terminal.isNull()) {
        identity.terminal_id = json_scalar_to_string(terminal["terminalId"]);
        identity.terminal_code = terminal["terminalCode"] | "";
        identity.station_no = terminal["stationNo"] | 0;
        identity.node_code = terminal["nodeCode"] | "";
        identity.config_version = terminal["configVersion"] | 0;
        device_config_manager.apply_terminal_identity(identity);
    }

    Serial.printf("[Backend] Login OK: terminal=%s\n",
                  device_config_manager.get().terminal_code.c_str());
    return true;
}

bool backend_client_refresh_config(BackendError* error) {
    if (error) error->clear();
    BackendHttpResponse response;
    if (!authorized_request("GET", "/api/terminal/config", "", response, error)) {
        return false;
    }

    JsonDocument document;
    if (!parse_api_response(response, document, error)) return false;

    JsonObjectConst data = document["data"];
    DeviceConfig next = device_config_manager.get();
    next.terminal_id = json_scalar_to_string(data["terminalId"]);
    next.terminal_code = data["terminalCode"] | next.terminal_code;
    next.station_no = data["stationNo"] | next.station_no;
    next.node_code = data["nodeCode"] | next.node_code;
    next.map_id = data["mapId"] | next.map_id;
    next.map_version = data["mapVersion"] | next.map_version;
    next.config_version = data["configVersion"] | next.config_version;
    next.heartbeat_interval_sec =
        data["heartbeatIntervalSec"] | next.heartbeat_interval_sec;
    next.volume = data["volume"] | next.volume;
    next.feature_voice_navigation =
        data["features"]["voiceNavigation"] | next.feature_voice_navigation;
    next.feature_sos = data["features"]["sos"] | next.feature_sos;
    next.feature_audio_prompt =
        data["features"]["audioPrompt"] | next.feature_audio_prompt;
    next.minimum_firmware_version =
        data["minimumFirmwareVersion"] | next.minimum_firmware_version;

    if (!device_config_manager.apply_remote_config(next)) {
        set_error(error, response.status, "CONFIG_CACHE_FAILED",
                  "Unable to cache terminal configuration");
        return false;
    }
    return true;
}

bool backend_client_initialize(BackendError* error) {
    if (!backend_client_login(error)) return false;

    BackendError config_error;
    if (!backend_client_refresh_config(&config_error)) {
        Serial.printf("[Backend] Config refresh skipped: code=%s http=%d\n",
                      config_error.code.c_str(), config_error.http_status);
    }
    return true;
}

static String normalized_direction(const String& direction) {
    String value = direction;
    value.toUpperCase();
    if (value == "LEFT" || value == "左" || value == "向左") return "向左";
    if (value == "RIGHT" || value == "右" || value == "向右") return "向右";
    if (value == "BACK" || value == "BACKWARD" ||
        value == "后" || value == "向后") return "向后";
    if (value == "ARRIVE" || value == "ARRIVED") return "到达";
    return "向前";
}

static bool parse_navigation(const BackendHttpResponse& response,
                             const String& request_id,
                             NavigationSession& session,
                             BackendError* error) {
    JsonDocument document;
    if (!parse_api_response(response, document, error)) return false;

    JsonObjectConst data = document["data"];
    JsonObjectConst route = data["route"];
    if (route.isNull()) route = data;

    session.clear();
    session.request_id = request_id;
    session.session_id =
        data["navigationSessionId"] | data["sessionId"] | "";
    JsonObjectConst user = data["user"];
    session.masked_user_name =
        user["maskedName"] | data["maskedName"] | "";
    session.map_id = route["mapId"] | "";
    session.map_version = route["mapVersion"] | 0;
    session.from_node_code = route["fromNodeCode"] | "";
    session.to_node_code = route["toNodeCode"] | "";
    session.destination_name =
        route["destinationName"] | route["toNodeName"] | "";
    session.total_distance = route["totalDistance"] | 0.0f;
    session.coordinate_width = route["coordinateWidth"] | 600;
    session.coordinate_height = route["coordinateHeight"] | 600;
    if (session.coordinate_width == 0 || session.coordinate_height == 0) {
        set_error(error, response.status, "INVALID_ROUTE_COORDINATE_SPACE",
                  "Route coordinate space is invalid");
        return false;
    }

    JsonArrayConst polyline = route["polyline"];
    if (polyline.size() > 256) {
        set_error(error, response.status, "ROUTE_POINT_LIMIT_EXCEEDED",
                  "Route has too many points");
        return false;
    }
    session.polyline.reserve(polyline.size());
    for (JsonObjectConst point_json : polyline) {
        int x = point_json["x"] | -1;
        int y = point_json["y"] | -1;
        if (x < 0 || y < 0 ||
            x > session.coordinate_width ||
            y > session.coordinate_height) {
            set_error(error, response.status, "INVALID_ROUTE_POINT",
                      "Route point is outside its coordinate space");
            return false;
        }
        session.polyline.push_back(
            {static_cast<int16_t>(x), static_cast<int16_t>(y)});
    }

    JsonArrayConst steps = route["steps"];
    if (steps.isNull() || steps.size() == 0) {
        set_error(error, response.status, "NAVIGATION_STEPS_MISSING",
                  "Navigation response has no steps");
        return false;
    }
    if (steps.size() > 128) {
        set_error(error, response.status, "NAVIGATION_STEP_LIMIT_EXCEEDED",
                  "Navigation response has too many steps");
        return false;
    }

    session.steps.reserve(steps.size());
    size_t fallback_index = 0;
    for (JsonObjectConst item : steps) {
        NavigationStep step;
        step.index = item["index"] | fallback_index;
        step.from_node_code = item["fromNodeCode"] | "";
        step.to_node_code = item["toNodeCode"] | "";
        step.node_name = item["nodeName"] | "";
        step.direction = normalized_direction(item["direction"] | "");
        step.instruction = item["instruction"] | "";
        step.distance = item["distance"] | 0.0f;
        step.arrival_nfc_uid = item["arrivalNfcUid"] | "";

        JsonObjectConst audio = item["audio"];
        if (!audio.isNull()) {
            step.audio.url = audio["url"] | "";
            step.audio.sha256 = audio["sha256"] | "";
            step.audio.size = audio["size"] | 0;
            step.audio.format = audio["format"] | "";
            step.audio.expires_at = audio["expiresAt"] | "";
        } else {
            step.audio.url = item["audioFile"] | "";
        }
        session.steps.push_back(step);
        ++fallback_index;
    }

    if (session.destination_name.isEmpty()) {
        const NavigationStep& last = session.steps.back();
        session.destination_name =
            last.node_name.isEmpty() ? session.to_node_code : last.node_name;
    }
    if (session.session_id.isEmpty()) {
        set_error(error, response.status, "NAVIGATION_SESSION_ID_MISSING",
                  "Backend must return navigationSessionId");
        return false;
    }
    return true;
}

static bool navigate(const String& path,
                     JsonDocument& request,
                     NavigationSession& session,
                     BackendError* error) {
    if (error) error->clear();
    String request_id = backend_generate_uuid();
    const DeviceConfig& config = device_config_manager.get();
    request["requestId"] = request_id;
    request["terminalCode"] = config.terminal_code;
    request["currentNodeCode"] = config.node_code;

    String body;
    serializeJson(request, body);
    BackendHttpResponse response;
    if (!authorized_request("POST", path, body, response, error)) return false;
    return parse_navigation(response, request_id, session, error);
}

bool backend_client_navigate_nfc(const String& scanned_uid,
                                 NavigationSession& session,
                                 BackendError* error) {
    if (scanned_uid.isEmpty()) {
        set_error(error, 0, "NFC_UID_EMPTY", "NFC UID is empty");
        return false;
    }
    JsonDocument request;
    request["nfcUid"] = scanned_uid;
    bool ok = navigate("/api/map/nfc-navigate", request, session, error);
    Serial.printf("[Backend] NFC navigation uid=%s result=%s\n",
                  masked_uid_for_log(scanned_uid).c_str(), ok ? "OK" : "failed");
    return ok;
}

bool backend_client_navigate_text(const String& text,
                                  const String& optional_nfc_uid,
                                  NavigationSession& session,
                                  BackendError* error) {
    if (text.isEmpty()) {
        set_error(error, 0, "NAVIGATION_TEXT_EMPTY",
                  "Recognized text is empty");
        return false;
    }
    JsonDocument request;
    request["text"] = text;
    if (!optional_nfc_uid.isEmpty()) {
        request["nfcUid"] = optional_nfc_uid;
    }
    return navigate("/api/map/text-navigate", request, session, error);
}

static String iso8601_device_time() {
    time_t now = time(nullptr);
    if (now < 1700000000) return "";
    struct tm local_time;
    localtime_r(&now, &local_time);
    char output[40];
    strftime(output, sizeof(output), "%Y-%m-%dT%H:%M:%S%z", &local_time);
    return String(output);
}

bool backend_client_report_emergency(const String& optional_nfc_uid,
                                     const String& optional_session_id,
                                     EmergencyReport& report,
                                     BackendError* error,
                                     const String& stable_request_id,
                                     const String& stable_device_time) {
    if (error) error->clear();
    const DeviceConfig& config = device_config_manager.get();
    report = EmergencyReport();
    report.request_id = stable_request_id.isEmpty()
                            ? backend_generate_uuid()
                            : stable_request_id;

    JsonDocument request;
    request["requestId"] = report.request_id;
    request["terminalCode"] = config.terminal_code;
    request["nodeCode"] = config.node_code;
    request["type"] = "SOS_BUTTON";
    String device_time = stable_device_time.isEmpty()
                             ? iso8601_device_time()
                             : stable_device_time;
    if (!device_time.isEmpty()) request["deviceTime"] = device_time;
    if (!optional_nfc_uid.isEmpty()) request["nfcUid"] = optional_nfc_uid;
    if (!optional_session_id.isEmpty()) {
        request["navigationSessionId"] = optional_session_id;
    }

    String body;
    serializeJson(request, body);
    BackendHttpResponse response;
    if (!authorized_request("POST", "/api/emergency/report",
                            body, response, error)) {
        return false;
    }

    JsonDocument document;
    if (!parse_api_response(response, document, error)) return false;
    JsonObjectConst data = document["data"];
    report.report_id =
        json_scalar_to_string(data["reportId"]);
    report.status = data["status"] | "REPORTED";
    if (report.report_id.isEmpty()) {
        set_error(error, response.status, "SOS_REPORT_ID_MISSING",
                  "Emergency response has no reportId");
        return false;
    }
    return true;
}

bool backend_client_report_navigation_event(
    const NavigationEvent& event,
    BackendError* error) {
    if (error) error->clear();
    if (event.event_id.isEmpty() || event.session_id.isEmpty() ||
        event.type.isEmpty()) {
        set_error(error, 0, "INVALID_NAVIGATION_EVENT",
                  "Navigation event is incomplete");
        return false;
    }

    JsonDocument request;
    request["eventId"] = event.event_id;
    request["navigationSessionId"] = event.session_id;
    request["type"] = event.type;
    if (event.step_index >= 0) request["stepIndex"] = event.step_index;
    if (!event.node_code.isEmpty()) request["nodeCode"] = event.node_code;
    if (!event.device_time.isEmpty()) request["deviceTime"] = event.device_time;
    if (!event.error_code.isEmpty()) request["errorCode"] = event.error_code;

    String body;
    serializeJson(request, body);
    BackendHttpResponse response;
    if (!authorized_request("POST", "/api/navigation/event",
                            body, response, error)) {
        return false;
    }
    JsonDocument document;
    return parse_api_response(response, document, error);
}

bool backend_client_send_heartbeat(
    const DeviceHealthSnapshot& health,
    HeartbeatResponse& heartbeat,
    BackendError* error) {
    if (error) error->clear();
    JsonDocument request;
    request["terminalCode"] = health.terminal_code;
    request["nodeCode"] = health.node_code;
    request["network"]["ip"] = health.ip;
    request["network"]["mac"] = health.mac;
    request["network"]["wifiRssi"] = health.wifi_rssi;
    request["firmwareVersion"] = health.firmware_version;
    request["uptimeMs"] = health.uptime_ms;
    request["memory"]["freeHeap"] = health.free_heap;
    request["memory"]["minimumFreeHeap"] = health.minimum_free_heap;
    request["memory"]["psramSize"] = health.psram_size;
    request["memory"]["freePsram"] = health.free_psram;
    request["filesystem"]["total"] = health.filesystem_total;
    request["filesystem"]["used"] = health.filesystem_used;
    request["hardware"]["nfcReady"] = health.nfc_ready;
    request["hardware"]["microphoneReady"] = health.microphone_ready;
    request["hardware"]["speakerReady"] = health.speaker_ready;
    request["navigation"]["state"] = health.navigation_state;
    request["navigation"]["sessionId"] = health.navigation_session_id;
    request["configVersion"] = health.config_version;
    request["mapVersion"] = health.map_version;
    request["queues"]["navigationEvents"] =
        health.navigation_events_pending;
    request["queues"]["emergencyEvents"] =
        health.emergency_events_pending;
    request["queues"]["faultEvents"] = health.fault_events_pending;
    request["resetReason"] = health.reset_reason;

    String body;
    serializeJson(request, body);
    BackendHttpResponse response;
    if (!authorized_request("POST", "/api/terminal/heartbeat",
                            body, response, error)) {
        return false;
    }
    JsonDocument document;
    if (!parse_api_response(response, document, error)) return false;
    JsonObjectConst data = document["data"];
    heartbeat.server_time = data["serverTime"] | "";
    heartbeat.config_version = data["configVersion"] | 0;
    heartbeat.map_version = data["mapVersion"] | 0;
    heartbeat.firmware_version = data["firmwareVersion"] | "";
    heartbeat.commands_pending = data["commandsPending"] | false;
    return true;
}

bool backend_client_report_fault(const FaultRecord& fault,
                                 BackendError* error) {
    if (error) error->clear();
    if (fault.event_id.isEmpty() || fault.module.isEmpty() ||
        fault.code.isEmpty()) {
        set_error(error, 0, "INVALID_FAULT_RECORD",
                  "Fault record is incomplete");
        return false;
    }
    JsonDocument request;
    request["eventId"] = fault.event_id;
    request["level"] = fault.level;
    request["module"] = fault.module;
    request["code"] = fault.code;
    request["message"] = fault.message;
    request["firmwareVersion"] = fault.firmware_version;
    if (!fault.device_time.isEmpty()) request["deviceTime"] = fault.device_time;
    request["uptimeMs"] = fault.uptime_ms;
    if (!fault.navigation_session_id.isEmpty()) {
        request["navigationSessionId"] = fault.navigation_session_id;
    }
    request["occurrenceCount"] = fault.occurrence_count;
    String body;
    serializeJson(request, body);
    BackendHttpResponse response;
    if (!authorized_request("POST", "/api/terminal/fault",
                            body, response, error)) {
        return false;
    }
    JsonDocument document;
    return parse_api_response(response, document, error);
}

bool backend_client_is_authenticated() {
    return !access_token.isEmpty();
}
