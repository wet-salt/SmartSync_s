#include "http_client.h"

#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_system.h>

#include "device_config_manager.h"

static bool read_bounded_response(HTTPClient& http,
                                  BackendHttpResponse& response) {
    int announced_size = http.getSize();
    if (announced_size > static_cast<int>(BackendHttpClient::MAX_RESPONSE_BYTES)) {
        response.transport_error = "RESPONSE_TOO_LARGE";
        return false;
    }
    if (announced_size == 0) return true;

    NetworkClient& stream = http.getStream();
    response.body = "";
    if (announced_size > 0) {
        response.body.reserve(
            min(static_cast<size_t>(announced_size),
                BackendHttpClient::MAX_RESPONSE_BYTES));
    }

    uint32_t last_data_ms = millis();
    while (http.connected() || stream.available()) {
        int available = stream.available();
        if (available <= 0) {
            if (millis() - last_data_ms > 8000) {
                response.transport_error = "RESPONSE_TIMEOUT";
                return false;
            }
            delay(1);
            continue;
        }

        while (available-- > 0) {
            int value = stream.read();
            if (value < 0) break;
            if (response.body.length() >= BackendHttpClient::MAX_RESPONSE_BYTES) {
                response.transport_error = "RESPONSE_TOO_LARGE";
                return false;
            }
            response.body += static_cast<char>(value);
            last_data_ms = millis();
        }

        if (announced_size >= 0 &&
            response.body.length() >= static_cast<size_t>(announced_size)) {
            break;
        }
    }
    return true;
}

BackendHttpResponse BackendHttpClient::request(
    const String& method,
    const String& path,
    const String& json_body,
    const String& bearer_token) {
    BackendHttpResponse response;
    const DeviceConfig& config = device_config_manager.get();

    if (WiFi.status() != WL_CONNECTED) {
        response.transport_error = "WIFI_DISCONNECTED";
        return response;
    }
    if (!config.server_url.startsWith("https://") || config.root_ca.isEmpty()) {
        response.transport_error = "TLS_CONFIG_REQUIRED";
        return response;
    }

    WiFiClientSecure tls;
    tls.setCACert(config.root_ca.c_str());

    HTTPClient http;
    http.setConnectTimeout(5000);
    http.setTimeout(10000);
    http.useHTTP10(true);
    http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);

    String url = config.server_url + path;
    if (!http.begin(tls, url)) {
        response.transport_error = "HTTP_BEGIN_FAILED";
        return response;
    }

    http.addHeader("Accept", "application/json");
    if (!json_body.isEmpty()) {
        http.addHeader("Content-Type", "application/json");
    }
    if (!bearer_token.isEmpty()) {
        http.addHeader("Authorization", "Bearer " + bearer_token);
    }

    if (method == "GET") {
        response.status = http.GET();
    } else if (method == "POST") {
        response.status = http.POST(json_body);
    } else {
        response.status = -1;
        response.transport_error = "UNSUPPORTED_METHOD";
    }

    if (response.status > 0 && response.transport_error.isEmpty()) {
        read_bounded_response(http, response);
    } else if (response.transport_error.isEmpty()) {
        response.transport_error = HTTPClient::errorToString(response.status);
    }
    http.end();
    return response;
}

String backend_generate_uuid() {
    uint8_t bytes[16];
    esp_fill_random(bytes, sizeof(bytes));
    bytes[6] = (bytes[6] & 0x0F) | 0x40;
    bytes[8] = (bytes[8] & 0x3F) | 0x80;

    char output[37];
    snprintf(output, sizeof(output),
             "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-"
             "%02x%02x%02x%02x%02x%02x",
             bytes[0], bytes[1], bytes[2], bytes[3],
             bytes[4], bytes[5], bytes[6], bytes[7],
             bytes[8], bytes[9], bytes[10], bytes[11],
             bytes[12], bytes[13], bytes[14], bytes[15]);
    return String(output);
}
