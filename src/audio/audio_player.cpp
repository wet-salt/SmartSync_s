#include "audio_player.h"

#include <ESP_I2S.h>
#include <string.h>
#include "driver/i2c_master.h"
#include "esp_err.h"

// Custom ESP32-P4 board audio route:
// P4 I2S -> ES8311 -> NS4150B amplifier -> SPK connector.
#define AUDIO_I2S_BCLK 12
#define AUDIO_I2S_MCLK 13
#define AUDIO_I2S_WS   10
#define AUDIO_I2S_DOUT 9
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
    ok &= es8311_write(0x01, 0x30);
    ok &= es8311_write(0x02, 0x00);
    ok &= es8311_write(0x03, 0x10);
    ok &= es8311_write(0x04, 0x20);
    ok &= es8311_write(0x05, 0x00);
    ok &= es8311_write(0x06, 0x03);
    ok &= es8311_write(0x07, 0x00);
    ok &= es8311_write(0x08, 0xFF);

    // DAC serial data format: I2S, 16-bit.
    ok &= es8311_write(0x09, 0x0C);

    // Power/output path and volume. These values follow the ES8311 DAC path used
    // by Espressif BSP/ADF examples, trimmed for playback-only use.
    ok &= es8311_write(0x0D, 0x01);
    ok &= es8311_write(0x0E, 0x02);
    ok &= es8311_write(0x12, 0x00);
    ok &= es8311_write(0x14, 0x1A);
    ok &= es8311_write(0x15, 0x40);
    ok &= es8311_write(0x17, 0xBF);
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
    digitalWrite(AUDIO_PA_EN, HIGH);
    delay(20);

    speaker_i2s.setTimeout(1000);
    speaker_i2s.setPins(AUDIO_I2S_BCLK, AUDIO_I2S_WS, AUDIO_I2S_DOUT, -1, AUDIO_I2S_MCLK);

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

    Serial.printf("[Audio] Speaker initialized. MCLK=%d BCLK=%d WS=%d DOUT=%d PA=%d rate=%d\n",
                  AUDIO_I2S_MCLK, AUDIO_I2S_BCLK, AUDIO_I2S_WS, AUDIO_I2S_DOUT,
                  AUDIO_PA_EN, AUDIO_SAMPLE_RATE);
    return true;
}

bool audio_player_is_ready() {
    return audio_ready;
}

void audio_player_play_test_tone(uint16_t frequency_hz, uint16_t duration_ms) {
    if (!audio_player_init()) return;
    if (frequency_hz == 0 || duration_ms == 0) return;

    const uint32_t total_frames = (uint32_t)AUDIO_SAMPLE_RATE * duration_ms / 1000;
    uint32_t half_period = AUDIO_SAMPLE_RATE / ((uint32_t)frequency_hz * 2);
    if (half_period == 0) half_period = 1;

    int16_t sample = AUDIO_AMPLITUDE;
    uint32_t phase = 0;
    int16_t frame[2];

    for (uint32_t i = 0; i < total_frames; ++i) {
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
    if (!text || !*text) return;

    Serial.printf("[Audio] Prompt requested: %s\n", text);

    // Temporary audible marker. After the speaker chain is verified, replace this
    // with embedded WAV/MP3 prompts for the fixed demo sentences.
    if (strstr(text, "厕所") || strstr(text, "洗手间")) {
        audio_player_play_test_tone(740, 650);
        delay(160);
        audio_player_play_test_tone(980, 650);
    } else {
        audio_player_play_test_tone(880, 650);
    }
}






