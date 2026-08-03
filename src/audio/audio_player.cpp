#include "audio_player.h"

#include <ESP_I2S.h>
#include <LittleFS.h>
#include <string.h>
#include "driver/i2c_master.h"
#include "esp_err.h"

// Custom ESP32-P4 board audio route:
// P4 I2S -> ES8311 -> NS4150B amplifier -> SPK connector.
#define AUDIO_I2S_BCLK 12
#define AUDIO_I2S_MCLK 13
#define AUDIO_I2S_WS   10
#define AUDIO_I2S_DOUT 9
#define AUDIO_I2S_DIN  11
#define AUDIO_PA_EN    53

#define AUDIO_SAMPLE_RATE 16000
#define AUDIO_AMPLITUDE   32700

#define ES8311_ADDR_0 0x18
#define ES8311_ADDR_1 0x19

extern "C" {
extern i2c_master_bus_handle_t i2c_handle;
}

static I2SClass speaker_i2s;
static bool audio_ready = false;
static volatile bool audio_enabled = true;
static volatile bool audio_playing = false;
static volatile bool audio_stop_requested = false;
static audio_playback_cb_t playback_callback = nullptr;
static i2c_master_dev_handle_t es8311_dev = NULL;

static bool es8311_write(uint8_t reg, uint8_t value) {
    if (!es8311_dev) return false;
    uint8_t data[2] = {reg, value};
    esp_err_t err = i2c_master_transmit(es8311_dev, data, sizeof(data), 100);
    if (err != ESP_OK) {
        Serial.printf("[Audio] ES8311 write failed reg=0x%02X val=0x%02X err=%s\n",
                      reg, value, esp_err_to_name(err));
        return false;
    }
    delay(1);
    return true;
}

static bool es8311_read(uint8_t reg, uint8_t* value) {
    if (!es8311_dev || !value) return false;
    esp_err_t err = i2c_master_transmit_receive(es8311_dev, &reg, 1, value, 1, 100);
    if (err != ESP_OK) {
        Serial.printf("[Audio] ES8311 read failed reg=0x%02X err=%s\n", reg, esp_err_to_name(err));
        return false;
    }
    return true;
}

static void es8311_dump_regs() {
    const uint8_t regs[] = {0x00, 0x01, 0x02, 0x03, 0x09, 0x0D, 0x0E, 0x12, 0x14, 0x15, 0x17, 0x31, 0x32, 0x37, 0x44, 0x45};
    Serial.print("[Audio] ES8311 regs:");
    for (uint8_t i = 0; i < sizeof(regs); ++i) {
        uint8_t v = 0;
        if (es8311_read(regs[i], &v)) {
            Serial.printf(" %02X=%02X", regs[i], v);
        }
    }
    Serial.println();
}
static bool es8311_init_dac() {
    if (!i2c_handle) {
        Serial.println("[Audio] ES8311 init failed: shared I2C bus is not ready.");
        return false;
    }

    uint8_t addr = 0;
    if (i2c_master_probe(i2c_handle, ES8311_ADDR_0, 100) == ESP_OK) {
        addr = ES8311_ADDR_0;
    } else if (i2c_master_probe(i2c_handle, ES8311_ADDR_1, 100) == ESP_OK) {
        addr = ES8311_ADDR_1;
    }

    if (!addr) {
        Serial.println("[Audio] ES8311 not found on I2C address 0x18/0x19.");
        return false;
    }

    if (!es8311_dev) {
        i2c_device_config_t dev_cfg = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = addr,
            .scl_speed_hz = 100000,
        };
        esp_err_t err = i2c_master_bus_add_device(i2c_handle, &dev_cfg, &es8311_dev);
        if (err != ESP_OK) {
            Serial.printf("[Audio] ES8311 add I2C device failed addr=0x%02X err=%s\n",
                          addr, esp_err_to_name(err));
            return false;
        }
    }

    Serial.printf("[Audio] ES8311 found at I2C address 0x%02X, configuring DAC...\n", addr);

    bool ok = true;

    // Codec reset and clock setup for 16 kHz, 16-bit I2S, MCLK = 256 * Fs.
    ok &= es8311_write(0x00, 0x1F);
    delay(10);
    ok &= es8311_write(0x00, 0x00);
    ok &= es8311_write(0x00, 0x80);
    ok &= es8311_write(0x01, 0x3F);
    ok &= es8311_write(0x02, 0x08);
    ok &= es8311_write(0x03, 0x10);
    ok &= es8311_write(0x04, 0x20);
    ok &= es8311_write(0x05, 0x00);
    ok &= es8311_write(0x06, 0x03);
    ok &= es8311_write(0x07, 0x00);
    ok &= es8311_write(0x08, 0xFF);

    // DAC serial data format: I2S, 16-bit.
    ok &= es8311_write(0x09, 0x0C);
    // ADC serial data format: I2S, 16-bit. The board microphone is emitted in
    // the left stereo slot.
    ok &= es8311_write(0x0A, 0x0C);

    // Power/output path and volume. These values follow the ES8311 DAC path used
    // by Espressif BSP/ADF examples, trimmed for playback-only use.
    ok &= es8311_write(0x0D, 0x01);
    ok &= es8311_write(0x0E, 0x02);
    ok &= es8311_write(0x12, 0x00);
    ok &= es8311_write(0x13, 0x10);
    ok &= es8311_write(0x14, 0x1A);
    ok &= es8311_write(0x15, 0x40);
    ok &= es8311_write(0x16, 0x04);
    ok &= es8311_write(0x17, 0xC8);
    ok &= es8311_write(0x1C, 0x6A);
    ok &= es8311_write(0x31, 0x00);
    // DAC digital volume: 0x00 = 0 dB, 0xFF = mute/minimum volume.
    // The previous 0xFF value kept the complete speaker path silent even
    // though I2S, the codec and the external amplifier were initialized.
    ok &= es8311_write(0x32, 0x00);
    ok &= es8311_write(0x37, 0x08);
    ok &= es8311_write(0x44, 0x58);
    ok &= es8311_write(0x45, 0x00);

    if (!ok) {
        Serial.println("[Audio] ES8311 DAC configuration failed.");
        return false;
    }

    es8311_dump_regs();
    Serial.println("[Audio] ES8311 DAC configured.");
    return true;
}

bool audio_player_init() {
    if (audio_ready) return true;

    pinMode(AUDIO_PA_EN, OUTPUT);
    // NS4150B/board PA power-up sequence: force a real low-to-high edge after
    // clocks and codec configuration instead of leaving EN high from reset.
    digitalWrite(AUDIO_PA_EN, LOW);
    delay(150);

    speaker_i2s.setTimeout(1000);
    speaker_i2s.setPins(AUDIO_I2S_BCLK, AUDIO_I2S_WS,
                        AUDIO_I2S_DOUT, AUDIO_I2S_DIN, AUDIO_I2S_MCLK);

    bool i2s_ok = speaker_i2s.begin(I2S_MODE_STD,
                                    AUDIO_SAMPLE_RATE,
                                    I2S_DATA_BIT_WIDTH_16BIT,
                                    I2S_SLOT_MODE_STEREO,
                                    I2S_STD_SLOT_BOTH);
    if (!i2s_ok) {
        Serial.printf("[Audio] I2S speaker init failed, lastError=%d\n", speaker_i2s.lastError());
        return false;
    }

    bool codec_ok = es8311_init_dac();
    audio_ready = codec_ok;
    if (!audio_ready) {
        Serial.println("[Audio] I2S is running, but ES8311 codec init failed.");
        return false;
    }

    digitalWrite(AUDIO_PA_EN, audio_enabled ? HIGH : LOW);
    delay(150);

    Serial.printf("[Audio] Speaker initialized. MCLK=%d BCLK=%d WS=%d DOUT=%d PA=%d rate=%d\n",
                  AUDIO_I2S_MCLK, AUDIO_I2S_BCLK, AUDIO_I2S_WS, AUDIO_I2S_DOUT,
                  AUDIO_PA_EN, AUDIO_SAMPLE_RATE);
    return true;
}

bool audio_player_is_ready() {
    return audio_ready;
}

bool audio_player_is_playing() {
    return audio_playing;
}

bool audio_player_is_enabled() {
    return audio_enabled;
}

void audio_player_set_enabled(bool enabled) {
    audio_enabled = enabled;
    if (!enabled) {
        audio_stop_requested = true;
    }
    if (audio_ready) {
        digitalWrite(AUDIO_PA_EN, enabled ? HIGH : LOW);
    }
    Serial.printf("[Audio] Sound %s\n", enabled ? "enabled" : "muted");
}

void audio_player_play_test_tone(uint16_t frequency_hz, uint16_t duration_ms) {
    if (!audio_enabled) return;
    if (!audio_player_init()) return;
    if (frequency_hz == 0 || duration_ms == 0) return;

    const uint32_t total_frames = (uint32_t)AUDIO_SAMPLE_RATE * duration_ms / 1000;
    uint32_t half_period = AUDIO_SAMPLE_RATE / ((uint32_t)frequency_hz * 2);
    if (half_period == 0) half_period = 1;

    int16_t sample = AUDIO_AMPLITUDE;
    uint32_t phase = 0;
    int16_t frame[2];

    for (uint32_t i = 0; i < total_frames && audio_enabled; ++i) {
        if (++phase >= half_period) {
            phase = 0;
            sample = -sample;
        }
        frame[0] = sample;
        frame[1] = sample;
        speaker_i2s.write((const uint8_t*)frame, sizeof(frame));
    }

    frame[0] = 0;
    frame[1] = 0;
    for (uint16_t i = 0; i < 320; ++i) {
        speaker_i2s.write((const uint8_t*)frame, sizeof(frame));
    }

    Serial.printf("[Audio] Test tone played: %u Hz, %u ms\n", frequency_hz, duration_ms);
}

void audio_player_play_prompt(const char* text) {
    if (!audio_enabled || !text || !*text) return;

    Serial.printf("[Audio] Prompt requested: %s\n", text);

    // First-stage fallback marker. Resource download/playback is implemented in
    // the second-stage audio workflow; no destination keyword drives behavior.
    audio_player_play_test_tone(880, 650);
}

static uint16_t read_u16_le(const uint8_t* value) {
    return static_cast<uint16_t>(value[0]) |
           (static_cast<uint16_t>(value[1]) << 8);
}

static uint32_t read_u32_le(const uint8_t* value) {
    return static_cast<uint32_t>(value[0]) |
           (static_cast<uint32_t>(value[1]) << 8) |
           (static_cast<uint32_t>(value[2]) << 16) |
           (static_cast<uint32_t>(value[3]) << 24);
}

static bool play_wav_stream(const String& path, String& error_code) {
    File file = LittleFS.open(path, FILE_READ);
    if (!file) {
        error_code = "AUDIO_FILE_OPEN_FAILED";
        return false;
    }

    uint8_t header[12];
    if (file.read(header, sizeof(header)) != sizeof(header) ||
        memcmp(header, "RIFF", 4) != 0 ||
        memcmp(header + 8, "WAVE", 4) != 0) {
        file.close();
        error_code = "INVALID_WAV_HEADER";
        return false;
    }

    uint16_t channels = 0;
    uint16_t bits_per_sample = 0;
    uint32_t sample_rate = 0;
    uint32_t data_offset = 0;
    uint32_t data_size = 0;
    bool pcm_format = false;

    while (file.available() >= 8) {
        uint8_t chunk_header[8];
        if (file.read(chunk_header, sizeof(chunk_header)) != sizeof(chunk_header)) break;
        uint32_t chunk_size = read_u32_le(chunk_header + 4);
        uint32_t chunk_start = file.position();
        if (memcmp(chunk_header, "fmt ", 4) == 0 && chunk_size >= 16) {
            uint8_t format[16];
            if (file.read(format, sizeof(format)) != sizeof(format)) break;
            pcm_format = read_u16_le(format) == 1;
            channels = read_u16_le(format + 2);
            sample_rate = read_u32_le(format + 4);
            bits_per_sample = read_u16_le(format + 14);
        } else if (memcmp(chunk_header, "data", 4) == 0) {
            data_offset = chunk_start;
            data_size = chunk_size;
            break;
        }
        file.seek(chunk_start + chunk_size + (chunk_size & 1));
    }

    if (!pcm_format || (channels != 1 && channels != 2) ||
        sample_rate != AUDIO_SAMPLE_RATE || bits_per_sample != 16 ||
        data_offset == 0 || data_size == 0) {
        file.close();
        error_code = "UNSUPPORTED_WAV_FORMAT";
        return false;
    }

    file.seek(data_offset);
    uint8_t input[1024];
    int16_t stereo[1024];
    uint32_t remaining = data_size;
    while (remaining > 0 && !audio_stop_requested) {
        size_t requested = min(static_cast<size_t>(remaining), sizeof(input));
        size_t count = file.read(input, requested);
        if (count == 0) break;
        remaining -= count;

        if (channels == 2) {
            speaker_i2s.write(input, count);
        } else {
            size_t samples = count / 2;
            const int16_t* mono = reinterpret_cast<const int16_t*>(input);
            for (size_t index = 0; index < samples; ++index) {
                stereo[index * 2] = mono[index];
                stereo[index * 2 + 1] = mono[index];
            }
            speaker_i2s.write(reinterpret_cast<const uint8_t*>(stereo),
                              samples * 4);
        }
    }
    file.close();
    if (audio_stop_requested) {
        error_code = "AUDIO_CANCELLED";
        return false;
    }
    if (remaining != 0) {
        error_code = "AUDIO_FILE_TRUNCATED";
        return false;
    }
    return true;
}

static void audio_file_task(void* parameter) {
    String* path = static_cast<String*>(parameter);
    String error_code;
    bool success = play_wav_stream(*path, error_code);
    delete path;
    audio_playing = false;
    audio_stop_requested = false;
    if (playback_callback) {
        playback_callback(success, error_code.c_str());
    }
    vTaskDelete(nullptr);
}

bool audio_player_play_file(const char* path, const char* format) {
    if (!audio_enabled || !path || !*path || !format || !*format || audio_playing) return false;
    String normalized_format = format;
    normalized_format.toLowerCase();
    if (normalized_format != "wav") {
        Serial.printf("[Audio] Unsupported decoded format: %s\n",
                      normalized_format.c_str());
        return false;
    }
    if (!audio_player_init()) return false;

    audio_stop_requested = false;
    audio_playing = true;
    String* task_path = new String(path);
    BaseType_t created = xTaskCreate(audio_file_task, "audio_file", 8192,
                                     task_path, 2, nullptr);
    if (created != pdPASS) {
        delete task_path;
        audio_playing = false;
        return false;
    }
    return true;
}

void audio_player_stop() {
    audio_stop_requested = true;
}

void audio_player_set_playback_callback(audio_playback_cb_t callback) {
    playback_callback = callback;
}

size_t audio_player_read_microphone(int16_t* samples, size_t max_samples) {
    if (!audio_ready || !samples || max_samples == 0 || audio_playing) return 0;

    // Read stereo frames and retain the ES8311 microphone's left slot.
    static int16_t stereo[1024];
    size_t requested_samples = min(max_samples, sizeof(stereo) / (2 * sizeof(int16_t)));
    size_t bytes = speaker_i2s.readBytes(reinterpret_cast<char*>(stereo),
                                         requested_samples * 2 * sizeof(int16_t));
    size_t frames = bytes / (2 * sizeof(int16_t));
    for (size_t index = 0; index < frames; ++index) {
        samples[index] = stereo[index * 2];
    }
    return frames;
}






