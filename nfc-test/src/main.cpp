#include <Arduino.h>
#include <SPI.h>
#include <driver/gpio.h>

// Lower the RC522 SPI clock to improve compatibility with long traces,
// adapter boards and clone modules.
#define MFRC522_SPICLOCK 100000
#include <MFRC522.h>

static constexpr uint8_t NFC_RST_PIN = 28;
static constexpr uint8_t NFC_SS_PIN = 29;
static constexpr uint8_t NFC_SCK_PIN = 32;
static constexpr uint8_t NFC_MOSI_PIN = 33;
static constexpr uint8_t NFC_MISO_PIN = 34;

static MFRC522 reader(NFC_SS_PIN, NFC_RST_PIN);
static unsigned long last_diagnostic_ms = 0;
static bool reader_safe_hold = false;

static bool supported_version(uint8_t version) {
    return version == 0x88 || version == 0x90 ||
           version == 0x91 || version == 0x92;
}

static bool register_loopback_test() {
    constexpr uint8_t probe = 0x5A;
    uint8_t original = reader.PCD_ReadRegister(MFRC522::TxModeReg);
    reader.PCD_WriteRegister(MFRC522::TxModeReg, probe);
    uint8_t observed = reader.PCD_ReadRegister(MFRC522::TxModeReg);
    reader.PCD_WriteRegister(MFRC522::TxModeReg, original);

    Serial.printf("[TEST] Register write=0x%02X read=0x%02X -> %s\n",
                  probe, observed, observed == probe ? "OK" : "FAILED");
    return observed == probe;
}

static uint8_t read_version_with_miso_bias(gpio_pull_mode_t pull_mode) {
    gpio_set_pull_mode(static_cast<gpio_num_t>(NFC_MISO_PIN), pull_mode);
    delay(5);
    return reader.PCD_ReadRegister(MFRC522::VersionReg);
}

static void print_miso_electrical_test() {
    digitalWrite(NFC_SS_PIN, HIGH);
    digitalWrite(NFC_RST_PIN, HIGH);
    gpio_set_pull_mode(static_cast<gpio_num_t>(NFC_MISO_PIN), GPIO_PULLUP_ONLY);
    delay(10);
    const int direct_active = gpio_get_level(static_cast<gpio_num_t>(NFC_MISO_PIN));

    digitalWrite(NFC_RST_PIN, LOW);
    delay(20);
    const int direct_reset = gpio_get_level(static_cast<gpio_num_t>(NFC_MISO_PIN));
    digitalWrite(NFC_RST_PIN, HIGH);
    delay(50);

    const uint8_t floating = read_version_with_miso_bias(GPIO_FLOATING);
    const uint8_t pull_up = read_version_with_miso_bias(GPIO_PULLUP_ONLY);
    const uint8_t pull_down = read_version_with_miso_bias(GPIO_PULLDOWN_ONLY);
    gpio_set_pull_mode(static_cast<gpio_num_t>(NFC_MISO_PIN), GPIO_FLOATING);

    Serial.printf("[WIRE] Version no-pull=0x%02X pull-up=0x%02X pull-down=0x%02X\n",
                  floating, pull_up, pull_down);
    Serial.printf("[WIRE] Direct MISO with pull-up: active=%d reset=%d\n",
                  direct_active, direct_reset);
    if (pull_up == 0xFF && pull_down == 0x00) {
        Serial.println("[WIRE] MISO appears floating/disconnected or mapped to another pin.");
    } else if (pull_up == 0x00 && pull_down == 0x00) {
        Serial.println("[WIRE] MISO appears held LOW (short, wrong mapping, reset, or damaged reader).");
    }

    reader.PCD_Init();
}

static void print_reader_diagnostic() {
    uint8_t version = reader.PCD_ReadRegister(MFRC522::VersionReg);
    Serial.printf("[TEST] VersionReg=0x%02X -> %s\n",
                  version,
                  supported_version(version) ? "RC522 READY"
                                             : "RC522 NOT RESPONDING");
    register_loopback_test();

    if (version == 0x00) {
        Serial.println("[HINT] 0x00: check 3.3V/GND, SDA(SS), SCK, MOSI, MISO and RST wiring.");
    } else if (version == 0xFF) {
        Serial.println("[HINT] 0xFF: MISO is probably disconnected or floating.");
    }
}

void setup() {
    Serial.begin(115200);
    delay(1500);

    Serial.println();
    Serial.println("========================================");
    Serial.println(" SmartSync RC522 minimal hardware test");
    Serial.println("========================================");
    Serial.printf("RST=%u SS=%u SCK=%u MOSI=%u MISO=%u SPI=%u Hz\n",
                  NFC_RST_PIN, NFC_SS_PIN, NFC_SCK_PIN,
                  NFC_MOSI_PIN, NFC_MISO_PIN,
                  static_cast<unsigned>(MFRC522_SPICLOCK));

    pinMode(NFC_SS_PIN, OUTPUT);
    digitalWrite(NFC_SS_PIN, HIGH);
    SPI.begin(NFC_SCK_PIN, NFC_MISO_PIN, NFC_MOSI_PIN, NFC_SS_PIN);
    delay(20);
    reader.PCD_Init();
    delay(50);
    reader.PCD_SetAntennaGain(reader.RxGain_max);

    print_reader_diagnostic();
    print_miso_electrical_test();
    if (!supported_version(reader.PCD_ReadRegister(MFRC522::VersionReg))) {
        digitalWrite(NFC_SS_PIN, HIGH);
        digitalWrite(NFC_RST_PIN, LOW);
        reader_safe_hold = true;
        Serial.println("[SAFE] Reader held in reset; no repeated antenna initialization.");
        return;
    }
    Serial.println("[TEST] Hold a 13.56 MHz ISO14443A tag over the antenna.");
}

void loop() {
    unsigned long now = millis();
    if (reader_safe_hold) {
        if (now - last_diagnostic_ms >= 5000) {
            last_diagnostic_ms = now;
            Serial.println("[SAFE] RC522 communication failed; reader remains in reset.");
        }
        delay(20);
        return;
    }

    if (now - last_diagnostic_ms >= 3000) {
        last_diagnostic_ms = now;
        uint8_t version = reader.PCD_ReadRegister(MFRC522::VersionReg);
        Serial.printf("[TEST] Alive, VersionReg=0x%02X\n", version);
    }

    if (!reader.PICC_IsNewCardPresent()) {
        delay(10);
        return;
    }
    if (!reader.PICC_ReadCardSerial()) {
        Serial.println("[CARD] Card detected, but UID read failed.");
        delay(50);
        return;
    }

    Serial.print("[CARD] UID=");
    for (byte index = 0; index < reader.uid.size; ++index) {
        if (reader.uid.uidByte[index] < 0x10) Serial.print('0');
        Serial.print(reader.uid.uidByte[index], HEX);
        if (index + 1 < reader.uid.size) Serial.print(':');
    }
    Serial.print(" type=");
    Serial.println(reader.PICC_GetTypeName(
        reader.PICC_GetType(reader.uid.sak)));

    reader.PICC_HaltA();
    reader.PCD_StopCrypto1();
    delay(500);
}
