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
#define AUDIO_I2S_DIN  11
#define AUDIO_PA_EN    20

#define AUDIO_SAMPLE_RATE 16000
#define AUDIO_AMPLITUDE   32700

#define ES8311_ADDR_0 0x18
#define ES8311_ADDR_1 0x19

extern "C" {
extern i2c_master_bus_handle_t i2c_handle;
}

static I2SClass speaker_i2s;
static bool audio_ready = false;
static bool microphone_ready = false;
static i2c_master_dev_handle_t es8311_dev = NULL;
static SemaphoreHandle_t audio_bus_mutex = nullptr;
static uint8_t speaker_volume = 40;
static uint8_t speaker_last_nonzero_volume = 40;
static bool speaker_muted = false;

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

static uint8_t es8311_volume_register(uint8_t percent) {
    if (percent > 100) percent = 100;
    // ES8311 DAC volume is ascending: 0x00=-95.5 dB, 0xBF=0 dB.
    // Keep the UI range between roughly -48 dB and 0 dB; hard mute also
    // disables the external PA.
    return (uint8_t)(0x5FU + ((uint16_t)percent * 0x60U) / 100U);
}

static void es8311_dump_regs() {
    const uint8_t regs[] = {
        0x00, 0x01, 0x02, 0x03, 0x09, 0x0A, 0x0D, 0x0E,
        0x12, 0x14, 0x15, 0x16, 0x17, 0x1B, 0x1C,
        0x31, 0x32, 0x37, 0x44, 0x45
    };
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

    // Espressif ES8311 ADC+DAC reference sequence for 16 kHz, standard I2S,
    // 16-bit stereo slots and MCLK=256*Fs (4.096 MHz).
    ok &= es8311_write(0x44, 0x08);
    ok &= es8311_write(0x44, 0x08);
    ok &= es8311_write(0x01, 0x30);
    ok &= es8311_write(0x02, 0x00);
    ok &= es8311_write(0x03, 0x10);
    ok &= es8311_write(0x16, 0x24);
    ok &= es8311_write(0x04, 0x10);
    ok &= es8311_write(0x05, 0x00);
    ok &= es8311_write(0x0B, 0x00);
    ok &= es8311_write(0x0C, 0x00);
    ok &= es8311_write(0x10, 0x1F);
    ok &= es8311_write(0x11, 0x7F);
    ok &= es8311_write(0x00, 0x80); // codec slave mode
    ok &= es8311_write(0x01, 0x3F); // external MCLK source
    ok &= es8311_write(0x02, 0x00); // pre-divider 1
    ok &= es8311_write(0x03, 0x10); // ADC OSR for 16 kHz
    ok &= es8311_write(0x04, 0x20); // DAC OSR for 16 kHz
    ok &= es8311_write(0x05, 0x00); // ADC/DAC clock dividers 1
    ok &= es8311_write(0x06, 0x03); // BCLK divider 4
    ok &= es8311_write(0x07, 0x00);
    ok &= es8311_write(0x08, 0xFF);
    ok &= es8311_write(0x13, 0x10);
    ok &= es8311_write(0x1B, 0x0A);
    ok &= es8311_write(0x1C, 0x6A);

    // ADC/DAC serial data format: standard I2S, 16-bit.
    ok &= es8311_write(0x09, 0x0C);
    ok &= es8311_write(0x0A, 0x0C);

    // Start both ADC and DAC. The board schematic routes ADC_MICI_P/N directly
    // to ES8311 MIC1P/MIC1N; no separate ES7210 is required for this microphone.
    ok &= es8311_write(0x0D, 0x01);
    ok &= es8311_write(0x0E, 0x02);
    ok &= es8311_write(0x12, 0x00);
    ok &= es8311_write(0x14, 0x1A);
    ok &= es8311_write(0x15, 0x40); // ADC soft-ramp/start
    ok &= es8311_write(0x17, 0xBF); // ADC digital volume 0 dB
    ok &= es8311_write(0x31, 0x00);
    // DAC digital volume: 0x00 = 0 dB, 0xFF = mute/minimum volume.
    // The previous 0xFF value kept the complete speaker path silent even
    // though I2S, the codec and the external amplifier were initialized.
    ok &= es8311_write(0x32, es8311_volume_register(speaker_volume));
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
    // 厂商 BSP 使用一个标准 Philips-I2S 单声道全双工通道：
    // DOUT=GPIO9 -> ES8311 DSDIN，DIN=GPIO11 <- ES8311 ASDOUT。
    speaker_i2s.setPins(AUDIO_I2S_BCLK, AUDIO_I2S_WS,
                        AUDIO_I2S_DOUT, AUDIO_I2S_DIN, AUDIO_I2S_MCLK);

    bool i2s_ok = speaker_i2s.begin(I2S_MODE_STD,
                                    AUDIO_SAMPLE_RATE,
                                    I2S_DATA_BIT_WIDTH_16BIT,
                                    I2S_SLOT_MODE_MONO,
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

    if (!audio_bus_mutex) audio_bus_mutex = xSemaphoreCreateMutex();
    // ES8311 supplies ASDOUT on GPIO11 from its analogue MIC1 differential ADC.
    microphone_ready = codec_ok;
    audio_player_set_muted(speaker_muted);

    Serial.printf("[Audio] Full-duplex audio initialized. MCLK=%d BCLK=%d WS=%d DOUT=%d DIN=%d PA=%d rate=%d mic=%s\n",
                  AUDIO_I2S_MCLK, AUDIO_I2S_BCLK, AUDIO_I2S_WS,
                  AUDIO_I2S_DOUT, AUDIO_I2S_DIN, AUDIO_PA_EN, AUDIO_SAMPLE_RATE,
                  microphone_ready ? "ES8311 ADC ready" : "unavailable");
    return true;
}

bool audio_player_is_ready() {
    return audio_ready;
}

bool audio_player_microphone_is_ready() {
    return microphone_ready;
}

size_t audio_player_read_microphone(int16_t* samples, size_t max_samples) {
    if (!samples || max_samples == 0 || !audio_player_init() || !microphone_ready) return 0;

    constexpr size_t CHUNK_SAMPLES = 512;
    const size_t wanted = min(max_samples, CHUNK_SAMPLES);
    if (audio_bus_mutex && xSemaphoreTake(audio_bus_mutex, pdMS_TO_TICKS(1200)) != pdTRUE) return 0;
    const size_t bytes = speaker_i2s.readBytes((char*)samples,
                                               wanted * sizeof(int16_t));
    if (audio_bus_mutex) xSemaphoreGive(audio_bus_mutex);
    return bytes / sizeof(int16_t);
}

size_t audio_player_write_pcm_mono(const int16_t* samples, size_t sample_count) {
    if (!samples || sample_count == 0 || !audio_player_init() || speaker_muted) return 0;
    if (audio_bus_mutex && xSemaphoreTake(audio_bus_mutex, pdMS_TO_TICKS(1500)) != pdTRUE) return 0;
    size_t written_frames = 0;
    while (written_frames < sample_count) {
        size_t frames = min((size_t)256, sample_count - written_frames);
        size_t bytes = speaker_i2s.write(
            reinterpret_cast<const uint8_t*>(samples + written_frames),
            frames * sizeof(int16_t));
        written_frames += bytes / sizeof(int16_t);
        if (bytes == 0) break;
    }
    if (audio_bus_mutex) xSemaphoreGive(audio_bus_mutex);
    return written_frames;
}

void audio_player_play_test_tone(uint16_t frequency_hz, uint16_t duration_ms) {
    if (!audio_player_init()) return;
    if (frequency_hz == 0 || duration_ms == 0 || speaker_muted) return;

    const uint32_t total_frames = (uint32_t)AUDIO_SAMPLE_RATE * duration_ms / 1000;
    uint32_t half_period = AUDIO_SAMPLE_RATE / ((uint32_t)frequency_hz * 2);
    if (half_period == 0) half_period = 1;

    int16_t sample = AUDIO_AMPLITUDE;
    uint32_t phase = 0;
    int16_t mono[256];
    size_t mono_count = 0;

    for (uint32_t i = 0; i < total_frames; ++i) {
        if (++phase >= half_period) {
            phase = 0;
            sample = -sample;
        }
        mono[mono_count++] = sample;
        if (mono_count == 256) {
            audio_player_write_pcm_mono(mono, mono_count);
            mono_count = 0;
        }
    }
    if (mono_count) audio_player_write_pcm_mono(mono, mono_count);
    memset(mono, 0, sizeof(mono));
    audio_player_write_pcm_mono(mono, 256);

    Serial.printf("[Audio] Test tone played: %u Hz, %u ms\n", frequency_hz, duration_ms);
}

void audio_player_set_volume(uint8_t percent) {
    if (percent > 100) percent = 100;
    speaker_volume = percent;
    if (percent == 0) {
        audio_player_set_muted(true);
        return;
    }
    speaker_last_nonzero_volume = percent;
    if (!audio_ready || speaker_muted) return;
    es8311_write(0x32, es8311_volume_register(speaker_volume));
    Serial.printf("[Audio] Speaker volume: %u%%\n", speaker_volume);
}

uint8_t audio_player_get_volume() {
    return speaker_volume;
}

void audio_player_set_muted(bool muted) {
    speaker_muted = muted;
    if (!audio_ready) return;
    if (muted) {
        es8311_write(0x32, 0x00);
        digitalWrite(AUDIO_PA_EN, LOW);
    } else {
        if (speaker_volume == 0) speaker_volume = speaker_last_nonzero_volume;
        digitalWrite(AUDIO_PA_EN, HIGH);
        delay(5);
        es8311_write(0x32, es8311_volume_register(speaker_volume));
    }
    Serial.printf("[Audio] Speaker %s\n", muted ? "muted" : "unmuted");
}

bool audio_player_is_muted() {
    return speaker_muted;
}

bool audio_player_toggle_muted() {
    audio_player_set_muted(!speaker_muted);
    return speaker_muted;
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
