#pragma once

#include <Arduino.h>
#include "backend_models.h"

class ResourceDownloader {
public:
    static constexpr size_t MAX_AUDIO_BYTES = 512 * 1024;
    static constexpr size_t MAX_CACHE_BYTES = 2 * 1024 * 1024;

    bool begin();
    bool ensure_audio_cached(const NavigationAudio& audio,
                             String& local_path,
                             BackendError* error = nullptr);

private:
    String cache_path(const NavigationAudio& audio) const;
    bool verify_file(const String& path,
                     const NavigationAudio& audio,
                     BackendError* error) const;
    bool prune_cache(size_t required_bytes,
                     const String& protected_path = "") const;
};

extern ResourceDownloader resource_downloader;
