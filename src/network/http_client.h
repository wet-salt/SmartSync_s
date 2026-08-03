#pragma once

#include <Arduino.h>

struct BackendHttpResponse {
    int status = 0;
    String body;
    String transport_error;
};

class BackendHttpClient {
public:
    static constexpr size_t MAX_RESPONSE_BYTES = 64 * 1024;

    BackendHttpResponse request(const String& method,
                                const String& path,
                                const String& json_body,
                                const String& bearer_token = "");
};

String backend_generate_uuid();
