#include <Arduino.h>
#include <ESP_I2S.h>
#include <driver/i2c_master.h>
#include <math.h>

static constexpr int PIN_I2C_SDA = 7;
static constexpr int PIN_I2C_SCL = 8;
static constexpr int PIN_I2S_DOUT = 9;
static constexpr int PIN_I2S_WS = 10;
static constexpr int PIN_I2S_DIN = 11;
static constexpr int PIN_I2S_BCLK = 12;
static constexpr int PIN_I2S_MCLK = 13;
static constexpr int PIN_PA_ENABLE = 53;
static constexpr uint32_t SAMPLE_RATE = 16000;

static I2SClass audio_i2s;
static i2c_master_bus_handle_t i2c_bus = nullptr;
static i2c_master_dev_handle_t codec = nullptr;

static bool codec_write(uint8_t reg, uint8_t value) {
    uint8_t payload[2] = {reg, value};
    esp_err_t err = i2c_master_transmit(codec, payload, sizeof(payload), 100);
    if (err != ESP_OK) {
        Serial.printf("[CODEC] write reg=0x%02X value=0x%02X failed: %s\n",
                      reg, value, esp_err_to_name(err));
        return false;
    }
    delay(1);
    return true;
}

static bool codec_read(uint8_t reg, uint8_t &value) {
    return i2c_master_transmit_receive(codec, &reg, 1, &value, 1, 100) == ESP_OK;
}

static bool init_codec() {
    i2c_master_bus_config_t bus_cfg = {};
    bus_cfg.i2c_port = I2C_NUM_0;
    bus_cfg.sda_io_num = static_cast<gpio_num_t>(PIN_I2C_SDA);
    bus_cfg.scl_io_num = static_cast<gpio_num_t>(PIN_I2C_SCL);
    bus_cfg.clk_source = I2C_CLK_SRC_DEFAULT;
    bus_cfg.glitch_ignore_cnt = 7;
    bus_cfg.flags.enable_internal_pullup = true;
    if (i2c_new_master_bus(&bus_cfg, &i2c_bus) != ESP_OK) return false;

    uint8_t address = 0;
    if (i2c_master_probe(i2c_bus, 0x18, 100) == ESP_OK) address = 0x18;
    else if (i2c_master_probe(i2c_bus, 0x19, 100) == ESP_OK) address = 0x19;
    if (!address) {
        Serial.println("[CODEC] ES8311 not found at 0x18/0x19.");
        return false;
    }

    i2c_device_config_t dev_cfg = {};
    dev_cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    dev_cfg.device_address = address;
    dev_cfg.scl_speed_hz = 100000;
    if (i2c_master_bus_add_device(i2c_bus, &dev_cfg, &codec) != ESP_OK) return false;
    Serial.printf("[CODEC] ES8311 found at 0x%02X.\n", address);

    bool ok = true;
    ok &= codec_write(0x00, 0x1F);
    delay(20);
    ok &= codec_write(0x00, 0x00);
    // Release the ES8311 digital state machine after the software reset.
    ok &= codec_write(0x00, 0x80);
    // Enable MCLK/BCLK and ADC clocks. At 16 kHz ESP_I2S supplies a
    // 4.096 MHz MCLK (256 * Fs), so the pre-divider is 1.
    ok &= codec_write(0x01, 0x3F);
    ok &= codec_write(0x02, 0x08);
    ok &= codec_write(0x03, 0x10);
    ok &= codec_write(0x04, 0x20);
    ok &= codec_write(0x05, 0x00);
    ok &= codec_write(0x06, 0x03);
    ok &= codec_write(0x07, 0x00);
    ok &= codec_write(0x08, 0xFF);
    ok &= codec_write(0x09, 0x0C); // I2S input, 16-bit.
    ok &= codec_write(0x0A, 0x0C); // I2S output, 16-bit.
    ok &= codec_write(0x0D, 0x01);
    ok &= codec_write(0x0E, 0x02); // Enable PGA and ADC modulator.
    ok &= codec_write(0x12, 0x00);
    ok &= codec_write(0x13, 0x10); // Enable ADC high-pass/ramp path.
    ok &= codec_write(0x14, 0x1A); // Select analog microphone.
    ok &= codec_write(0x16, 0x04); // 24 dB microphone PGA gain.
    ok &= codec_write(0x17, 0xC8); // ADC digital gain.
    ok &= codec_write(0x1C, 0x6A); // Bypass ADC EQ.

    uint8_t reg00 = 0, reg01 = 0, reg02 = 0;
    uint8_t reg14 = 0, reg16 = 0, reg17 = 0;
    codec_read(0x00, reg00);
    codec_read(0x01, reg01);
    codec_read(0x02, reg02);
    codec_read(0x14, reg14);
    codec_read(0x16, reg16);
    codec_read(0x17, reg17);
    Serial.printf("[CODEC] clock regs: 00=%02X 01=%02X 02=%02X\n",
                  reg00, reg01, reg02);
    Serial.printf("[CODEC] microphone regs: 14=%02X 16=%02X 17=%02X\n",
                  reg14, reg16, reg17);
    return ok;
}

static void print_channel_stats(const char *name, const int16_t *samples,
                                size_t frames, size_t channel) {
    int16_t min_value = 32767;
    int16_t max_value = -32768;
    uint64_t abs_sum = 0;
    double square_sum = 0;
    size_t nonzero = 0;
    for (size_t frame = 0; frame < frames; ++frame) {
        int16_t value = samples[frame * 2 + channel];
        min_value = min(min_value, value);
        max_value = max(max_value, value);
        int32_t magnitude = value < 0 ? -(int32_t)value : value;
        abs_sum += magnitude;
        square_sum += (double)value * value;
        if (value != 0) ++nonzero;
    }
    const double rms = frames ? sqrt(square_sum / frames) : 0;
    const double dbfs = rms > 0.5 ? 20.0 * log10(rms / 32768.0) : -120.0;
    Serial.printf("[MIC] %s frames=%u min=%d max=%d avgAbs=%.1f rms=%.1f dBFS=%.1f nonzero=%.1f%%\n",
                  name, (unsigned)frames, min_value, max_value,
                  frames ? (double)abs_sum / frames : 0,
                  rms, dbfs, frames ? 100.0 * nonzero / frames : 0);
}

void setup() {
    Serial.begin(115200);
    delay(1200);
    Serial.println();
    Serial.println("========================================");
    Serial.println(" SmartSync ES8311 microphone test");
    Serial.println("========================================");
    Serial.printf("MCLK=%d BCLK=%d WS=%d DIN=%d rate=%u\n",
                  PIN_I2S_MCLK, PIN_I2S_BCLK, PIN_I2S_WS, PIN_I2S_DIN,
                  (unsigned)SAMPLE_RATE);

    pinMode(PIN_PA_ENABLE, OUTPUT);
    digitalWrite(PIN_PA_ENABLE, LOW); // Keep the speaker amplifier silent.

    audio_i2s.setTimeout(1200);
    audio_i2s.setPins(PIN_I2S_BCLK, PIN_I2S_WS,
                      PIN_I2S_DOUT, PIN_I2S_DIN, PIN_I2S_MCLK);
    if (!audio_i2s.begin(I2S_MODE_STD, SAMPLE_RATE,
                         I2S_DATA_BIT_WIDTH_16BIT,
                         I2S_SLOT_MODE_STEREO,
                         I2S_STD_SLOT_BOTH)) {
        Serial.printf("[I2S] begin failed, lastError=%d\n", audio_i2s.lastError());
        return;
    }
    Serial.println("[I2S] full-duplex standard I2S initialized.");

    if (!init_codec()) {
        Serial.println("[TEST] Codec initialization failed.");
        return;
    }
    Serial.println("[TEST] Speak or clap near the onboard microphone.");
}

void loop() {
    static int16_t buffer[2048]; // 1024 stereo frames.
    size_t bytes = audio_i2s.readBytes(reinterpret_cast<char *>(buffer), sizeof(buffer));
    if (!bytes) {
        Serial.printf("[MIC] no data, lastError=%d\n", audio_i2s.lastError());
        delay(200);
        return;
    }
    size_t frames = bytes / (sizeof(int16_t) * 2);
    print_channel_stats("LEFT ", buffer, frames, 0);
    print_channel_stats("RIGHT", buffer, frames, 1);
    delay(350);
}
