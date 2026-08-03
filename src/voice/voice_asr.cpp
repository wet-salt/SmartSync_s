/**
 * @file voice_asr.cpp
 * @brief ASR module for ESP32-P4: PDM/I2S recording + iFlytek IAT WebSocket upload.
 */

#include "voice_asr.h"
#include "wifi_manager.h"
#include "audio/audio_player.h"
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <mbedtls/md.h>
#include <mbedtls/base64.h>
#include <time.h>
#include <math.h>

static bool             _is_recording   = false;
static int16_t*         _pcm_buf        = nullptr;
static size_t           _pcm_samples    = 0;
static asr_result_cb_t  _result_cb      = nullptr;
static asr_partial_cb_t _partial_cb     = nullptr;
static bool             _need_recognize = false;
static uint32_t         _last_read_log_ms = 0;
static WiFiClientSecure _stream_client;
static bool             _stream_connect_pending = false;
static bool             _stream_ready = false;
static bool             _stream_first_frame = true;
static bool             _stream_failed = false;
static String           _stream_result;
static uint32_t         _stream_final_wait_start = 0;

static void log_pcm_stats() {
    if (!_pcm_buf || _pcm_samples == 0) {
        Serial.println("[ASR] Audio stats: no PCM samples.");
        return;
    }

    int16_t min_sample = 32767;
    int16_t max_sample = -32768;
    uint32_t zero_count = 0;
    uint32_t clipped_count = 0;
    uint64_t abs_sum = 0;
    double square_sum = 0.0;

    for (size_t i = 0; i < _pcm_samples; ++i) {
        int16_t s = _pcm_buf[i];
        if (s < min_sample) min_sample = s;
        if (s > max_sample) max_sample = s;
        int32_t a = s < 0 ? -(int32_t)s : (int32_t)s;
        abs_sum += (uint32_t)a;
        square_sum += (double)s * (double)s;
        if (s == 0) ++zero_count;
        if (s <= -32760 || s >= 32760) ++clipped_count;
    }

    float avg_abs = (float)abs_sum / (float)_pcm_samples;
    float rms = sqrt(square_sum / (double)_pcm_samples);
    float zero_pct = 100.0f * (float)zero_count / (float)_pcm_samples;
    float clipped_pct = 100.0f * (float)clipped_count / (float)_pcm_samples;

    Serial.printf("[ASR] Audio stats: min=%d max=%d avgAbs=%.1f rms=%.1f zero=%.1f%% clipped=%.1f%%\n",
                  min_sample, max_sample, avg_abs, rms, zero_pct, clipped_pct);
    Serial.printf("[ASR] Audio first samples: %d,%d,%d,%d,%d,%d,%d,%d\n",
                  _pcm_samples > 0 ? _pcm_buf[0] : 0,
                  _pcm_samples > 1 ? _pcm_buf[1] : 0,
                  _pcm_samples > 2 ? _pcm_buf[2] : 0,
                  _pcm_samples > 3 ? _pcm_buf[3] : 0,
                  _pcm_samples > 4 ? _pcm_buf[4] : 0,
                  _pcm_samples > 5 ? _pcm_buf[5] : 0,
                  _pcm_samples > 6 ? _pcm_buf[6] : 0,
                  _pcm_samples > 7 ? _pcm_buf[7] : 0);

    if (rms < 80.0f) {
        Serial.println("[ASR] Audio warning: PCM level is very low; microphone may be silent, disconnected, or using wrong pins.");
    } else if (clipped_pct > 20.0f) {
        Serial.println("[ASR] Audio warning: PCM is heavily clipped; check microphone format/pins/gain.");
    }
}


static String base64_encode_buf(const uint8_t* data, size_t len) {
    size_t out_len = 0;
    mbedtls_base64_encode(nullptr, 0, &out_len, data, len);

    uint8_t* buf = (uint8_t*)malloc(out_len + 1);
    if (!buf) return "";

    if (mbedtls_base64_encode(buf, out_len + 1, &out_len, data, len) != 0) {
        free(buf);
        return "";
    }

    buf[out_len] = '\0';
    String result = String((char*)buf);
    free(buf);
    return result;
}

static String hmac_sha256_base64(const String& key, const String& msg) {
    uint8_t digest[32];
    mbedtls_md_context_t ctx;
    const mbedtls_md_info_t* info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);

    mbedtls_md_init(&ctx);
    if (mbedtls_md_setup(&ctx, info, 1) != 0) {
        mbedtls_md_free(&ctx);
        return "";
    }
    mbedtls_md_hmac_starts(&ctx, (const uint8_t*)key.c_str(), key.length());
    mbedtls_md_hmac_update(&ctx, (const uint8_t*)msg.c_str(), msg.length());
    mbedtls_md_hmac_finish(&ctx, digest);
    mbedtls_md_free(&ctx);

    return base64_encode_buf(digest, sizeof(digest));
}

static String url_encode(const String& s) {
    const char* hex = "0123456789ABCDEF";
    String out;
    out.reserve(s.length() * 3);

    for (size_t i = 0; i < s.length(); ++i) {
        uint8_t c = (uint8_t)s[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 0x0F];
        }
    }
    return out;
}

static bool sync_time_if_needed() {
    time_t now = time(nullptr);
    if (now > 1700000000) return true;

    Serial.println("[ASR] Syncing network time for iFlytek auth...");
    configTime(0, 0, "ntp.aliyun.com", "pool.ntp.org", "time.windows.com");

    uint32_t start = millis();
    while (millis() - start < 5000) {
        now = time(nullptr);
        if (now > 1700000000) return true;
        delay(100);
    }

    Serial.println("[ASR] Time sync failed; iFlytek may reject auth date.");
    return false;
}

static String rfc1123_date() {
    time_t ts = time(nullptr);
    char date_buf[64] = {0};
    struct tm* t = gmtime(&ts);
    strftime(date_buf, sizeof(date_buf), "%a, %d %b %Y %H:%M:%S GMT", t);
    return String(date_buf);
}

static String make_websocket_path(const char* host, const char* path, const String& date) {
    String sign_origin = "host: ";
    sign_origin += host;
    sign_origin += "\ndate: ";
    sign_origin += date;
    sign_origin += "\nGET ";
    sign_origin += path;
    sign_origin += " HTTP/1.1";

    String signature = hmac_sha256_base64(ASR_API_SEC, sign_origin);

    String auth_origin = "api_key=\"";
    auth_origin += ASR_API_KEY;
    auth_origin += "\", algorithm=\"hmac-sha256\", headers=\"host date request-line\", signature=\"";
    auth_origin += signature;
    auth_origin += "\"";

    String authorization = base64_encode_buf((const uint8_t*)auth_origin.c_str(), auth_origin.length());

    String full_path = String(path) + "?authorization=" + url_encode(authorization) +
                       "&date=" + url_encode(date) +
                       "&host=" + url_encode(host);
    return full_path;
}

static bool read_exact(WiFiClientSecure& client, uint8_t* buf, size_t len, uint32_t timeout_ms) {
    size_t got = 0;
    uint32_t start = millis();
    while (got < len && millis() - start < timeout_ms) {
        int n = client.read(buf + got, len - got);
        if (n > 0) {
            got += (size_t)n;
            start = millis();
        } else {
            delay(1);
        }
    }
    return got == len;
}

static bool websocket_send_text(WiFiClientSecure& client, const String& payload) {
    size_t len = payload.length();
    uint8_t header[14];
    size_t header_len = 0;

    header[header_len++] = 0x81; // FIN + text frame
    if (len <= 125) {
        header[header_len++] = 0x80 | (uint8_t)len;
    } else if (len <= 0xFFFF) {
        header[header_len++] = 0x80 | 126;
        header[header_len++] = (len >> 8) & 0xFF;
        header[header_len++] = len & 0xFF;
    } else {
        header[header_len++] = 0x80 | 127;
        uint64_t l = (uint64_t)len;
        for (int i = 7; i >= 0; --i) header[header_len++] = (l >> (8 * i)) & 0xFF;
    }

    uint8_t mask[4];
    uint32_t r = esp_random();
    mask[0] = (r >> 24) & 0xFF;
    mask[1] = (r >> 16) & 0xFF;
    mask[2] = (r >> 8) & 0xFF;
    mask[3] = r & 0xFF;

    if (client.write(header, header_len) != header_len) return false;
    if (client.write(mask, sizeof(mask)) != sizeof(mask)) return false;

    uint8_t chunk[512];
    size_t offset = 0;
    while (offset < len) {
        size_t n = min(sizeof(chunk), len - offset);
        for (size_t i = 0; i < n; ++i) {
            chunk[i] = ((uint8_t)payload[offset + i]) ^ mask[(offset + i) & 3];
        }
        if (client.write(chunk, n) != n) return false;
        offset += n;
    }
    return true;
}

static bool websocket_read_text(WiFiClientSecure& client, String& out, uint32_t timeout_ms) {
    out = "";
    uint8_t h[2];
    if (!read_exact(client, h, 2, timeout_ms)) return false;

    uint8_t opcode = h[0] & 0x0F;
    bool masked = (h[1] & 0x80) != 0;
    uint64_t len = h[1] & 0x7F;

    if (len == 126) {
        uint8_t ext[2];
        if (!read_exact(client, ext, 2, timeout_ms)) return false;
        len = ((uint16_t)ext[0] << 8) | ext[1];
    } else if (len == 127) {
        uint8_t ext[8];
        if (!read_exact(client, ext, 8, timeout_ms)) return false;
        len = 0;
        for (int i = 0; i < 8; ++i) len = (len << 8) | ext[i];
    }

    uint8_t mask[4] = {0};
    if (masked && !read_exact(client, mask, 4, timeout_ms)) return false;

    if (opcode == 0x8) {
        Serial.println("[ASR] WebSocket closed by server.");
        return false;
    }

    out.reserve((size_t)min<uint64_t>(len, 4096));
    uint8_t buf[512];
    uint64_t offset = 0;
    while (offset < len) {
        size_t n = (size_t)min<uint64_t>(sizeof(buf), len - offset);
        if (!read_exact(client, buf, n, timeout_ms)) return false;
        for (size_t i = 0; i < n; ++i) {
            uint8_t c = buf[i];
            if (masked) c ^= mask[(offset + i) & 3];
            if (opcode == 0x1 || opcode == 0x0) out += (char)c;
        }
        offset += n;
    }

    return opcode == 0x1 || opcode == 0x0;
}

static bool websocket_handshake(WiFiClientSecure& client, const char* host, const String& path) {
    uint8_t random_key[16];
    for (uint8_t& b : random_key) b = esp_random() & 0xFF;
    String ws_key = base64_encode_buf(random_key, sizeof(random_key));

    client.printf("GET %s HTTP/1.1\r\n", path.c_str());
    client.printf("Host: %s\r\n", host);
    client.print("Upgrade: websocket\r\n");
    client.print("Connection: Upgrade\r\n");
    client.printf("Sec-WebSocket-Key: %s\r\n", ws_key.c_str());
    client.print("Sec-WebSocket-Version: 13\r\n\r\n");

    String status = client.readStringUntil('\n');
    status.trim();
    Serial.printf("[ASR] WebSocket handshake: %s\n", status.c_str());
    if (!status.startsWith("HTTP/1.1 101") && !status.startsWith("HTTP/1.0 101")) {
        while (client.available()) Serial.write(client.read());
        return false;
    }

    while (client.connected()) {
        String line = client.readStringUntil('\n');
        line.trim();
        if (line.length() == 0) break;
    }
    return true;
}

static String make_iat_frame(int status, const uint8_t* audio, size_t audio_len) {
    JsonDocument doc;
    doc["common"]["app_id"] = ASR_APPID;
    doc["business"]["language"] = "zh_cn";
    doc["business"]["domain"] = "iat";
    doc["business"]["accent"] = "mandarin";
    doc["business"]["vad_eos"] = 5000;
    doc["data"]["status"] = status;
    doc["data"]["format"] = "audio/L16;rate=16000";
    doc["data"]["encoding"] = "raw";
    doc["data"]["audio"] = audio_len ? base64_encode_buf(audio, audio_len) : "";

    String frame;
    serializeJson(doc, frame);
    return frame;
}

static bool process_iat_response(const String& resp, String& result_text, bool& final_status) {
    Serial.printf("[ASR] IAT response: %s\n", resp.c_str());

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, resp);
    if (err) {
        Serial.printf("[ASR] JSON parse failed: %s\n", err.c_str());
        return false;
    }

    int code = doc["code"].as<int>();
    if (code != 0) {
        Serial.printf("[ASR] iFlytek error code=%d message=%s\n",
                      code, doc["message"].as<const char*>() ?: "");
        return false;
    }

    int status = doc["data"]["status"].as<int>();
    final_status = (status == 2);

    JsonArray ws = doc["data"]["result"]["ws"].as<JsonArray>();
    for (JsonObject word_obj : ws) {
        JsonArray cw = word_obj["cw"].as<JsonArray>();
        if (!cw.isNull() && cw.size() > 0) {
            const char* w = cw[0]["w"] | "";
            result_text += w;
        }
    }
    return true;
}

bool asr_init() {
    _pcm_buf = (int16_t*)ps_malloc(ASR_BUF_SIZE);
    if (!_pcm_buf) {
        Serial.println("[ASR] PSRAM allocation failed.");
        return false;
    }
    memset(_pcm_buf, 0, ASR_BUF_SIZE);

    if (!audio_player_is_ready()) {
        Serial.println("[ASR] ES8311 full-duplex audio bus is not ready.");
        free(_pcm_buf);
        _pcm_buf = nullptr;
        return false;
    }

    Serial.printf("[ASR] ES8311 microphone initialized. DIN=11 rate=%d left-slot mono\n",
                  ASR_SAMPLE_RATE);
    return true;
}

void asr_set_result_callback(asr_result_cb_t callback) {
    _result_cb = callback;
}

void asr_set_partial_result_callback(asr_partial_cb_t callback) {
    _partial_cb = callback;
}

static bool start_iat_stream() {
    if (!wifi_manager_is_connected()) {
        Serial.println("[ASR] Cannot start stream: Wi-Fi is not connected.");
        return false;
    }

    sync_time_if_needed();
    const char* host = "iat-api.xfyun.cn";
    const char* api_path = "/v2/iat";
    String ws_path = make_websocket_path(host, api_path, rfc1123_date());

    _stream_client.stop();
    _stream_client.setInsecure();
    _stream_client.setTimeout(8000);
    Serial.println("[ASR] Opening streaming iFlytek WebSocket...");
    if (!_stream_client.connect(host, 443) ||
        !websocket_handshake(_stream_client, host, ws_path)) {
        Serial.println("[ASR] Streaming WebSocket connection failed.");
        _stream_client.stop();
        return false;
    }

    _stream_ready = true;
    _stream_first_frame = true;
    _stream_failed = false;
    _stream_result = "";
    Serial.println("[ASR] Streaming upload ready; recording begins now.");
    return true;
}

static bool drain_stream_responses(uint32_t timeout_ms, bool& got_final) {
    uint32_t started = millis();
    bool handled = false;
    do {
        if (!_stream_client.available()) {
            if (handled || timeout_ms == 0) break;
            delay(2);
            continue;
        }
        String response;
        if (!websocket_read_text(_stream_client, response, 1000) || response.isEmpty()) {
            break;
        }
        handled = true;
        bool final_status = false;
        const size_t before = _stream_result.length();
        if (!process_iat_response(response, _stream_result, final_status)) return false;
        if (_partial_cb && _stream_result.length() != before) {
            _partial_cb(_stream_result);
        }
        if (final_status) {
            got_final = true;
            break;
        }
    } while (millis() - started < timeout_ms);
    return true;
}

void asr_start_recording() {
    if (_is_recording || !_pcm_buf) return;
    _pcm_samples = 0;
    memset(_pcm_buf, 0, ASR_BUF_SIZE);
    _last_read_log_ms = millis();
    _is_recording   = true;
    _need_recognize = false;
    _stream_connect_pending = true;
    _stream_ready = false;
    _stream_failed = false;
    _stream_result = "";
    Serial.println("[ASR] Streaming recording requested.");
}

void asr_stop_and_recognize() {
    if (!_is_recording) return;
    _is_recording   = false;
    _stream_connect_pending = false;
    _need_recognize = _stream_ready && !_stream_failed;
    Serial.printf("[ASR] Recording stopped: %u samples, %.2f sec.\n",
                  (unsigned)_pcm_samples,
                  (float)_pcm_samples / ASR_SAMPLE_RATE);
    log_pcm_stats();

    if (_need_recognize) {
        String final_frame = make_iat_frame(2, nullptr, 0);
        if (!websocket_send_text(_stream_client, final_frame)) {
            Serial.println("[ASR] Failed to send final streaming frame.");
            _stream_failed = true;
        }
        _stream_final_wait_start = millis();
    } else {
        _stream_client.stop();
        if (_result_cb) _result_cb("");
    }
}

bool asr_is_recording() {
    return _is_recording;
}

static void _do_recognize() {
    if (!wifi_manager_is_connected()) {
        Serial.println("[ASR] Wi-Fi is not connected.");
        if (_result_cb) _result_cb("");
        return;
    }

    if (_pcm_samples < ASR_SAMPLE_RATE / 5) {
        Serial.printf("[ASR] Audio too short or empty: %u samples.\n", (unsigned)_pcm_samples);
        if (_result_cb) _result_cb("");
        return;
    }

    sync_time_if_needed();

    const char* host = "iat-api.xfyun.cn";
    const char* api_path = "/v2/iat";
    String date = rfc1123_date();
    String ws_path = make_websocket_path(host, api_path, date);

    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(8000);

    Serial.printf("[ASR] Connecting to iFlytek IAT WebSocket, samples=%u.\n", (unsigned)_pcm_samples);
    if (!client.connect(host, 443)) {
        Serial.println("[ASR] TLS connect failed.");
        if (_result_cb) _result_cb("");
        return;
    }

    if (!websocket_handshake(client, host, ws_path)) {
        Serial.println("[ASR] WebSocket handshake failed.");
        client.stop();
        if (_result_cb) _result_cb("");
        return;
    }

    const size_t pcm_bytes = _pcm_samples * sizeof(int16_t);
    const uint8_t* pcm = (const uint8_t*)_pcm_buf;
    const size_t frame_bytes = 1280; // 40 ms at 16 kHz/16-bit/mono.
    size_t offset = 0;
    bool ok = true;
    bool got_final = false;
    String result_text;

    while (offset < pcm_bytes && ok) {
        size_t n = min(frame_bytes, pcm_bytes - offset);
        int status;
        if (offset == 0) status = 0;
        else if (offset + n >= pcm_bytes) status = 2;
        else status = 1;

        // If there is only one frame, still mark it as first frame; send an empty final frame after it.
        String frame = make_iat_frame(status, pcm + offset, n);
        ok = websocket_send_text(client, frame);
        offset += n;

        uint32_t drain_start = millis();
        while (client.connected() && millis() - drain_start < 20) {
            if (!client.available()) break;
            String resp;
            if (websocket_read_text(client, resp, 50) && resp.length()) {
                bool final_status = false;
                if (!process_iat_response(resp, result_text, final_status)) ok = false;
                if (final_status) got_final = true;
            }
        }

        delay(40);
    }

    if (ok && pcm_bytes <= frame_bytes) {
        String last = make_iat_frame(2, nullptr, 0);
        ok = websocket_send_text(client, last);
    }

    uint32_t wait_start = millis();
    while (ok && client.connected() && !got_final && millis() - wait_start < 12000) {
        String resp;
        if (websocket_read_text(client, resp, 1000) && resp.length()) {
            bool final_status = false;
            if (!process_iat_response(resp, result_text, final_status)) ok = false;
            if (final_status) got_final = true;
        }
    }

    client.stop();

    if (!ok) {
        Serial.println("[ASR] Recognition failed. See previous iFlytek/WebSocket log.");
        if (_result_cb) _result_cb("");
        return;
    }

    result_text.trim();
    Serial.printf("[ASR] Recognition result: %s\n", result_text.c_str());
    if (_result_cb) _result_cb(result_text);
}

void asr_loop() {
    if (_is_recording) {
        if (_stream_connect_pending) {
            _stream_connect_pending = false;
            if (!start_iat_stream()) {
                _stream_failed = true;
                _is_recording = false;
                if (_result_cb) _result_cb("");
                return;
            }
        }

        size_t max_samples = ASR_BUF_SIZE / sizeof(int16_t);
        if (_pcm_samples < max_samples) {
            size_t to_read = min((size_t)512, max_samples - _pcm_samples);
            size_t sample_offset = _pcm_samples;
            size_t samples_read = audio_player_read_microphone(
                _pcm_buf + _pcm_samples, to_read);
            _pcm_samples += samples_read;

            if (samples_read && _stream_ready && !_stream_failed) {
                const int status = _stream_first_frame ? 0 : 1;
                String frame = make_iat_frame(
                    status,
                    reinterpret_cast<const uint8_t*>(_pcm_buf + sample_offset),
                    samples_read * sizeof(int16_t));
                if (!websocket_send_text(_stream_client, frame)) {
                    Serial.println("[ASR] Streaming audio frame send failed.");
                    _stream_failed = true;
                } else {
                    _stream_first_frame = false;
                    bool got_final = false;
                    if (!drain_stream_responses(0, got_final)) {
                        _stream_failed = true;
                    }
                }
            }

            uint32_t now = millis();
            if (now - _last_read_log_ms >= 1000) {
                _last_read_log_ms = now;
                Serial.printf("[ASR] ES8311 read samples=%u total_samples=%u\n",
                              (unsigned)samples_read,
                              (unsigned)_pcm_samples);
            }
        } else {
            Serial.println("[ASR] Max record duration reached; stopping.");
            asr_stop_and_recognize();
        }
        return;
    }

    if (_need_recognize) {
        bool got_final = false;
        bool ok = !_stream_failed && drain_stream_responses(0, got_final);
        if (got_final || !ok || millis() - _stream_final_wait_start > 5000) {
            _need_recognize = false;
            _stream_client.stop();
            _stream_ready = false;
            _stream_result.trim();
            if (!got_final || !ok) {
                Serial.println("[ASR] Streaming recognition did not return a final result.");
                if (_result_cb) _result_cb("");
            } else {
                Serial.printf("[ASR] Recognition result: %s\n", _stream_result.c_str());
                if (_result_cb) _result_cb(_stream_result);
            }
        }
    }
}







