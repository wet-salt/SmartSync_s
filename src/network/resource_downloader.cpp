#include "resource_downloader.h"

#include <HTTPClient.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <mbedtls/sha256.h>
#include <climits>

#include "device_config_manager.h"

ResourceDownloader resource_downloader;

static void resource_error(BackendError* error,
                           int status,
                           const String& code,
                           const String& message) {
    if (!error) return;
    error->http_status = status;
    error->code = code;
    error->message = message;
}

static String sha256_hex(const uint8_t hash[32]) {
    char output[65];
    for (size_t index = 0; index < 32; ++index) {
        snprintf(output + index * 2, 3, "%02x", hash[index]);
    }
    output[64] = '\0';
    return String(output);
}

static bool sha256_file(const String& path, String& result) {
    File file = LittleFS.open(path, FILE_READ);
    if (!file) return false;

    mbedtls_sha256_context context;
    mbedtls_sha256_init(&context);
    if (mbedtls_sha256_starts(&context, 0) != 0) {
        mbedtls_sha256_free(&context);
        file.close();
        return false;
    }

    uint8_t buffer[2048];
    while (file.available()) {
        size_t count = file.read(buffer, sizeof(buffer));
        if (count == 0) break;
        if (mbedtls_sha256_update(&context, buffer, count) != 0) {
            mbedtls_sha256_free(&context);
            file.close();
            return false;
        }
    }
    uint8_t hash[32];
    bool ok = mbedtls_sha256_finish(&context, hash) == 0;
    mbedtls_sha256_free(&context);
    file.close();
    if (ok) result = sha256_hex(hash);
    return ok;
}

bool ResourceDownloader::begin() {
    if (!LittleFS.exists("/audio")) {
        if (!LittleFS.mkdir("/audio")) return false;
    }
    return prune_cache(0);
}

String ResourceDownloader::cache_path(const NavigationAudio& audio) const {
    String extension = audio.format;
    extension.toLowerCase();
    if (extension != "wav" && extension != "mp3") extension = "bin";
    String key = audio.sha256;
    key.toLowerCase();
    if (key.length() > 24) key = key.substring(0, 24);
    return "/audio/" + key + "." + extension;
}

bool ResourceDownloader::verify_file(const String& path,
                                     const NavigationAudio& audio,
                                     BackendError* error) const {
    File file = LittleFS.open(path, FILE_READ);
    if (!file) {
        resource_error(error, 0, "AUDIO_CACHE_MISSING",
                       "Cached audio file is missing");
        return false;
    }
    size_t actual_size = file.size();
    file.close();
    if (actual_size == 0 || actual_size > MAX_AUDIO_BYTES ||
        (audio.size > 0 && actual_size != audio.size)) {
        resource_error(error, 0, "AUDIO_SIZE_MISMATCH",
                       "Audio file size is invalid");
        return false;
    }

    String actual_hash;
    if (!sha256_file(path, actual_hash)) {
        resource_error(error, 0, "AUDIO_HASH_FAILED",
                       "Unable to hash audio file");
        return false;
    }
    String expected_hash = audio.sha256;
    expected_hash.toLowerCase();
    if (actual_hash != expected_hash) {
        resource_error(error, 0, "AUDIO_HASH_MISMATCH",
                       "Audio SHA-256 does not match");
        return false;
    }
    return true;
}

bool ResourceDownloader::prune_cache(
    size_t required_bytes,
    const String& protected_path) const {
    size_t cache_bytes = 0;
    File directory = LittleFS.open("/audio");
    if (!directory || !directory.isDirectory()) return false;
    for (File file = directory.openNextFile(); file;
         file = directory.openNextFile()) {
        if (!file.isDirectory()) cache_bytes += file.size();
    }
    directory.close();

    while (cache_bytes + required_bytes > MAX_CACHE_BYTES) {
        String oldest_path;
        time_t oldest_time = LONG_MAX;
        size_t oldest_size = 0;
        File scan = LittleFS.open("/audio");
        if (!scan || !scan.isDirectory()) return false;
        for (File file = scan.openNextFile(); file;
             file = scan.openNextFile()) {
            String path = file.path();
            if (file.isDirectory() || path == protected_path ||
                path.endsWith(".tmp")) {
                continue;
            }
            time_t modified = file.getLastWrite();
            if (oldest_path.isEmpty() || modified < oldest_time) {
                oldest_path = path;
                oldest_time = modified;
                oldest_size = file.size();
            }
        }
        scan.close();
        if (oldest_path.isEmpty() || !LittleFS.remove(oldest_path)) {
            return false;
        }
        cache_bytes = cache_bytes > oldest_size
                          ? cache_bytes - oldest_size : 0;
    }
    return true;
}

bool ResourceDownloader::ensure_audio_cached(const NavigationAudio& audio,
                                             String& local_path,
                                             BackendError* error) {
    if (error) error->clear();
    local_path = "";
    String format = audio.format;
    format.toLowerCase();
    if (!audio.url.startsWith("https://") ||
        audio.sha256.length() != 64 || audio.size == 0 ||
        (format != "wav" && format != "mp3") ||
        audio.size > MAX_AUDIO_BYTES) {
        resource_error(error, 0, "INVALID_AUDIO_RESOURCE",
                       "Audio metadata is incomplete or unsupported");
        return false;
    }

    local_path = cache_path(audio);
    if (LittleFS.exists(local_path)) {
        if (verify_file(local_path, audio, error)) return true;
        LittleFS.remove(local_path);
    }
    if (WiFi.status() != WL_CONNECTED) {
        resource_error(error, 0, "WIFI_DISCONNECTED",
                       "Audio download requires Wi-Fi");
        return false;
    }
    if (!prune_cache(audio.size, local_path)) {
        resource_error(error, 0, "AUDIO_CACHE_FULL",
                       "Unable to free audio cache space");
        return false;
    }

    const DeviceConfig& config = device_config_manager.get();
    if (config.root_ca.isEmpty()) {
        resource_error(error, 0, "TLS_CONFIG_REQUIRED",
                       "Audio download root CA is missing");
        return false;
    }

    String temporary_path = local_path + ".tmp";
    LittleFS.remove(temporary_path);
    File output = LittleFS.open(temporary_path, FILE_WRITE);
    if (!output) {
        resource_error(error, 0, "AUDIO_CACHE_OPEN_FAILED",
                       "Unable to create audio cache file");
        return false;
    }

    WiFiClientSecure tls;
    tls.setCACert(config.root_ca.c_str());
    HTTPClient http;
    http.setConnectTimeout(5000);
    http.setTimeout(12000);
    http.useHTTP10(true);
    if (!http.begin(tls, audio.url)) {
        output.close();
        LittleFS.remove(temporary_path);
        resource_error(error, 0, "AUDIO_HTTP_BEGIN_FAILED",
                       "Unable to initialize audio download");
        return false;
    }

    int status = http.GET();
    int announced_size = http.getSize();
    if (status != HTTP_CODE_OK || announced_size > static_cast<int>(MAX_AUDIO_BYTES)) {
        http.end();
        output.close();
        LittleFS.remove(temporary_path);
        resource_error(error, status,
                       status == HTTP_CODE_OK ? "AUDIO_TOO_LARGE"
                                              : "AUDIO_DOWNLOAD_FAILED",
                       "Audio server rejected the download");
        return false;
    }

    NetworkClient& stream = http.getStream();
    uint8_t buffer[2048];
    size_t total = 0;
    uint32_t last_data_ms = millis();
    bool download_ok = true;
    while (http.connected() || stream.available()) {
        int available = stream.available();
        if (available <= 0) {
            if (millis() - last_data_ms > 12000) {
                download_ok = false;
                break;
            }
            delay(1);
            continue;
        }
        size_t count = stream.readBytes(
            buffer, min(static_cast<size_t>(available), sizeof(buffer)));
        if (count == 0) continue;
        total += count;
        if (total > MAX_AUDIO_BYTES || output.write(buffer, count) != count) {
            download_ok = false;
            break;
        }
        last_data_ms = millis();
        if (announced_size >= 0 &&
            total >= static_cast<size_t>(announced_size)) {
            break;
        }
    }
    output.flush();
    output.close();
    http.end();

    if (!download_ok || total == 0 ||
        (audio.size > 0 && total != audio.size) ||
        !verify_file(temporary_path, audio, error)) {
        LittleFS.remove(temporary_path);
        if (error && error->code.isEmpty()) {
            resource_error(error, status, "AUDIO_DOWNLOAD_INCOMPLETE",
                           "Audio download is incomplete");
        }
        return false;
    }

    LittleFS.remove(local_path);
    if (!LittleFS.rename(temporary_path, local_path)) {
        LittleFS.remove(temporary_path);
        resource_error(error, 0, "AUDIO_CACHE_COMMIT_FAILED",
                       "Unable to commit downloaded audio");
        return false;
    }
    return true;
}
