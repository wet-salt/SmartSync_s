#include "nfc_reader.h"

#include <SPI.h>
#include <MFRC522.h>

static MFRC522 _mfrc522(NFC_SS_PIN, NFC_RST_PIN);
static nfc_uid_callback_t _uid_callback = nullptr;
static String _last_uid = "";
static unsigned long _last_read_ms = 0;
static unsigned long _last_scan_ms = 0;
static unsigned long _last_scan_log_ms = 0;
static uint8_t _uid_fail_count = 0;

static bool is_supported_version(uint8_t version) {
    return version == 0x88 || version == 0x90 || version == 0x91 || version == 0x92;
}

bool nfc_reader_begin(nfc_uid_callback_t on_card_read) {
    _uid_callback = on_card_read;

    Serial.println("[NFC] RC522 init start");
    pinMode(NFC_SS_PIN, OUTPUT);
    digitalWrite(NFC_SS_PIN, HIGH);

    SPI.begin(NFC_SCK_PIN, NFC_MISO_PIN, NFC_MOSI_PIN, NFC_SS_PIN);
    delay(10);
    _mfrc522.PCD_Init();
    delay(50);

    uint8_t ver = _mfrc522.PCD_ReadRegister(MFRC522::VersionReg);
    Serial.printf("[NFC] VersionReg = 0x%02X%s\n",
                  ver,
                  is_supported_version(ver) ? "" : " (unexpected, will keep scanning)");

    _mfrc522.PCD_SetAntennaGain(_mfrc522.RxGain_max);
    Serial.println("[NFC] Antenna gain set to maximum");

    return is_supported_version(ver);
}

void nfc_reader_loop() {
    unsigned long now = millis();
    if (now - _last_scan_ms < NFC_SCAN_INTERVAL_MS) return;
    _last_scan_ms = now;

    if (now - _last_scan_log_ms >= NFC_SCAN_LOG_INTERVAL_MS) {
        _last_scan_log_ms = now;
        Serial.println("[NFC] scanning...");
    }

    if (!_mfrc522.PICC_IsNewCardPresent()) return;
    Serial.println("[NFC] card present");

    bool uid_read = false;
    for (uint8_t attempt = 0; attempt < NFC_UID_READ_RETRIES; attempt++) {
        if (_mfrc522.PICC_ReadCardSerial()) {
            uid_read = true;
            break;
        }
        delay(5);
    }
    if (!uid_read) {
        Serial.println("[NFC] read UID failed after retries");
        _mfrc522.PICC_HaltA();
        _mfrc522.PCD_StopCrypto1();

        _uid_fail_count++;
        if (_uid_fail_count >= NFC_RESET_AFTER_UID_FAILS) {
            Serial.println("[NFC] resetting RC522 after repeated UID failures");
            _mfrc522.PCD_Init();
            _mfrc522.PCD_SetAntennaGain(_mfrc522.RxGain_max);
            _uid_fail_count = 0;
        }
        return;
    }
    _uid_fail_count = 0;

    String uid = "";
    for (byte i = 0; i < _mfrc522.uid.size; i++) {
        if (_mfrc522.uid.uidByte[i] < 0x10) uid += "0";
        uid += String(_mfrc522.uid.uidByte[i], HEX);
    }
    uid.toUpperCase();

    _mfrc522.PICC_HaltA();
    _mfrc522.PCD_StopCrypto1();

    if (uid == _last_uid && (now - _last_read_ms) < NFC_DEBOUNCE_MS) {
        return;
    }

    _last_uid = uid;
    _last_read_ms = now;

    Serial.printf("[NFC] Card read OK | UID: %s\n", uid.c_str());

    if (_uid_callback) {
        _uid_callback(uid);
    }
}

uint8_t nfc_reader_firmware_version() {
    return _mfrc522.PCD_ReadRegister(MFRC522::VersionReg);
}
