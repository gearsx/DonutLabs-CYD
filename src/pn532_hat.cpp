// Donut Attack -- PN532 NFC reader over bit-banged I2C (see pn532_hat.h).
//
// Why bit-bang: on this board the ESP32 hardware I2C master mishandles the
// PN532's clock stretching after the write address -- a real bus scan showed
// reads ACK at 0x24 but every write returns address-NACK (endTx=2). That is the
// known ESP32 stretch-on-write bug. Every radio on this board is bit-banged for
// the same reason (both hardware SPI hosts are taken by display + touch), so the
// NFC I2C is bit-banged too, fully honoring clock stretch. GPIO27 (SDA) is a
// LEDC backlight pad, so we ledcDetach it first and release both lines to high-Z
// when idle, exactly like the shared bit-bang SPI bus the radios use.
#if defined(DONUT_ATTACK)
#include "pn532_hat.h"
#include <Arduino.h>
#include <string.h>

namespace Pn532 {

static int s_sda = DEFAULT_SDA;
static int s_scl = DEFAULT_SCL;
static bool s_present = false;
static bool s_busUp = false;
static uint32_t s_fw = 0;
static char s_diag[64] = "";

static const uint8_t HOSTTOPN532 = 0xD4;
static const uint8_t PN532TOHOST = 0xD5;
static const uint8_t I2C_READY = 0x01;

bool g_pnTrace = false;

// ---- bit-bang I2C primitives (open-drain: release = let pull-ups raise the
// line, drive0 = pull it low). Clock release waits out the slave's stretch. ----
static const int HALF = 5; // microseconds per half bit (~100 kHz, slower in practice)

static inline void sdaRelease() { pinMode(s_sda, INPUT_PULLUP); }
static inline void sdaDrive0()  { pinMode(s_sda, OUTPUT); digitalWrite(s_sda, LOW); }
static inline void sclRelease() { pinMode(s_scl, INPUT_PULLUP); }
static inline void sclDrive0()  { pinMode(s_scl, OUTPUT); digitalWrite(s_scl, LOW); }
static inline int  sdaRead()    { return digitalRead(s_sda); }

// Release SCL and wait for it to actually rise -- the PN532 holds SCL low
// (clock-stretch) until it is ready. Returns false if it never releases.
static bool sclHighWait() {
    sclRelease();
    uint32_t t0 = micros();
    while (digitalRead(s_scl) == LOW) {
        if (micros() - t0 > 100000UL) return false; // 100 ms stretch cap
    }
    return true;
}

static void i2cStart() {
    sdaRelease();
    sclHighWait();
    delayMicroseconds(HALF);
    sdaDrive0();
    delayMicroseconds(HALF);
    sclDrive0();
    delayMicroseconds(HALF);
}

static void i2cStop() {
    sdaDrive0();
    delayMicroseconds(HALF);
    sclHighWait();
    delayMicroseconds(HALF);
    sdaRelease();
    delayMicroseconds(HALF);
}

// Clock out one byte. Returns true if the bus clocked cleanly (SCL never stuck);
// *acked, if given, receives the ACK bit (true = slave pulled SDA low). We do
// NOT abort on a missing ACK: the PN532 stretches SCL during the write-address
// ACK while its oscillator wakes from power-down, and both the ESP32 hardware
// I2C and a naive bit-bang misread that as a NACK. Delivering the whole frame
// anyway is what actually completes the wake; the checksum-validated response is
// the real success gate.
static bool i2cWriteByte(uint8_t b, bool *acked = nullptr) {
    for (int i = 0; i < 8; i++) {
        if (b & 0x80) sdaRelease(); else sdaDrive0();
        b <<= 1;
        delayMicroseconds(HALF);
        if (!sclHighWait()) return false; // SCL truly stuck -> dead bus
        delayMicroseconds(HALF);
        sclDrive0();
        delayMicroseconds(1);
    }
    // 9th clock: sample ACK (SDA pulled low by slave == ACK).
    sdaRelease();
    delayMicroseconds(HALF);
    if (!sclHighWait()) return false;
    delayMicroseconds(2);
    if (acked) *acked = (sdaRead() == 0);
    delayMicroseconds(HALF);
    sclDrive0();
    delayMicroseconds(HALF);
    return true;
}

// Read a byte; send ACK after it if more bytes follow, else NACK.
static uint8_t i2cReadByte(bool ackAfter) {
    uint8_t v = 0;
    sdaRelease();
    for (int i = 0; i < 8; i++) {
        delayMicroseconds(HALF);
        sclHighWait();
        delayMicroseconds(2);
        v = (uint8_t)((v << 1) | (sdaRead() ? 1 : 0));
        delayMicroseconds(HALF);
        sclDrive0();
        delayMicroseconds(1);
    }
    if (ackAfter) sdaDrive0(); else sdaRelease();
    delayMicroseconds(HALF);
    sclHighWait();
    delayMicroseconds(HALF);
    sclDrive0();
    delayMicroseconds(HALF);
    sdaRelease();
    return v;
}

// Full write transaction. Delivers every byte regardless of ACK (to push the
// PN532 through its wake stretch); returns false only if the bus is physically
// stuck. *addrAck, if given, reports whether the write address was ACKed.
static bool i2cWrite(const uint8_t *buf, uint8_t n, bool *addrAck = nullptr) {
    i2cStart();
    bool a = false;
    bool busOk = i2cWriteByte((uint8_t)(I2C_ADDR << 1), &a);
    if (addrAck) *addrAck = a;
    for (uint8_t i = 0; i < n && busOk; i++) busOk = i2cWriteByte(buf[i], nullptr);
    i2cStop();
    return busOk;
}

// Full read transaction: read n bytes (NACK the last). Clocks the bytes in even
// if the read address did not ACK (so a diagnostic can see what the bus returns);
// *rdAck, if given, reports the read-address ACK bit.
static bool i2cRead(uint8_t *buf, uint8_t n, bool *rdAck = nullptr) {
    i2cStart();
    bool a = false;
    if (!i2cWriteByte((uint8_t)((I2C_ADDR << 1) | 1), &a)) { i2cStop(); if (rdAck) *rdAck = false; return false; }
    if (rdAck) *rdAck = a;
    for (uint8_t i = 0; i < n; i++) buf[i] = i2cReadByte(i < (uint8_t)(n - 1));
    i2cStop();
    return a; // true only if the slave actually ACKed the read address
}

// ---- bus lifecycle (detach LEDC from the pads, release to high-Z when idle) --
static void busBegin() {
    if (s_busUp) return;
    ledcDetachPin(s_sda); // GPIO27 is a LEDC backlight pad
    ledcDetachPin(s_scl);
    sdaRelease();
    sclRelease();
    delayMicroseconds(20);
    // Recover a bus a prior slave left wedged (SDA stuck low): clock it out.
    for (int i = 0; i < 9 && sdaRead() == LOW; i++) {
        sclDrive0();
        delayMicroseconds(HALF);
        sclHighWait();
        delayMicroseconds(HALF);
    }
    i2cStop();
    s_busUp = true;
}

static void busEnd() {
    // High-Z both lines so the touchscreen bus and anything else stays free.
    pinMode(s_sda, INPUT);
    pinMode(s_scl, INPUT);
    s_busUp = false;
}

// ---- PN532 framing ----------------------------------------------------------
static const uint8_t ACK[6] = {0x00, 0x00, 0xFF, 0x00, 0xFF, 0x00};

// Read n PN532 data bytes; the first I2C byte is the ready/status byte, dropped.
static bool readData(uint8_t *buf, uint8_t n) {
    uint8_t tmp[48];
    uint8_t want = n + 1;
    if (want > sizeof(tmp)) want = sizeof(tmp);
    if (!i2cRead(tmp, want)) return false;
    for (uint8_t i = 0; i < (uint8_t)(want - 1); i++) buf[i] = tmp[i + 1];
    return true;
}

static bool isReady() {
    uint8_t b = 0;
    if (!i2cRead(&b, 1)) return false;
    return b == I2C_READY;
}
static bool waitReady(uint32_t timeoutMs) {
    uint32_t t0 = millis();
    while (!isReady()) {
        if (millis() - t0 > timeoutMs) return false;
        delay(1);
    }
    return true;
}

// Build and send a command frame (TFI=D4, cmd, data...).
static bool writeCommand(uint8_t cmd, const uint8_t *data, uint8_t dlen) {
    uint8_t len = (uint8_t)(dlen + 2); // TFI + cmd + data
    uint8_t frame[48];
    uint8_t p = 0;
    frame[p++] = 0x00;        // preamble
    frame[p++] = 0x00;        // start 1
    frame[p++] = 0xFF;        // start 2
    frame[p++] = len;
    frame[p++] = (uint8_t)(~len + 1); // LCS
    frame[p++] = HOSTTOPN532;
    uint8_t sum = HOSTTOPN532 + cmd;
    frame[p++] = cmd;
    for (uint8_t i = 0; i < dlen; i++) { frame[p++] = data[i]; sum += data[i]; }
    frame[p++] = (uint8_t)(~sum + 1); // DCS
    frame[p++] = 0x00;                // postamble
    bool addrAck = false;
    bool busOk = i2cWrite(frame, p, &addrAck);
    if (g_pnTrace) Serial.printf("[pn532]   cmd=%02X delivered=%d addrAck=%d\n", cmd, (int)busOk, (int)addrAck);
    return busOk; // delivered unless the bus is physically stuck
}

static bool sendAndReceive(
    uint8_t cmd, const uint8_t *data, uint8_t dlen, uint8_t *resp, uint8_t maxResp, int *respLen,
    uint32_t timeoutMs
) {
    if (!writeCommand(cmd, data, dlen)) return false;
    delay(5); // let the oscillator start after the wake-stretch before polling
    if (!waitReady(timeoutMs)) { if (g_pnTrace) Serial.printf("[pn532]   ack not ready\n"); return false; }
    uint8_t ab[6];
    if (!readData(ab, 6) || memcmp(ab, ACK, 6) != 0) {
        if (g_pnTrace)
            Serial.printf("[pn532]   bad ACK: %02X %02X %02X %02X %02X %02X\n",
                          ab[0], ab[1], ab[2], ab[3], ab[4], ab[5]);
        return false;
    }
    if (!waitReady(timeoutMs)) { if (g_pnTrace) Serial.printf("[pn532]   resp not ready\n"); return false; }
    uint8_t tmp[48];
    uint8_t want = (uint8_t)(maxResp + 7);
    if (want > sizeof(tmp)) want = sizeof(tmp);
    if (!readData(tmp, want)) return false;
    // tmp: 00 00 FF LEN LCS TFI ... DATA ... DCS 00
    if (g_pnTrace) {
        Serial.printf("[pn532]   resp:");
        for (int i = 0; i < 16; i++) Serial.printf(" %02X", tmp[i]);
        Serial.printf("\n");
    }
    if (tmp[0] != 0x00 || tmp[1] != 0x00 || tmp[2] != 0xFF) return false;
    uint8_t len = tmp[3];
    if ((uint8_t)(tmp[3] + tmp[4]) != 0x00) return false; // LEN+LCS == 0
    if (len > maxResp) len = maxResp;
    for (uint8_t i = 0; i < len; i++) resp[i] = tmp[5 + i]; // from TFI
    if (respLen) *respLen = len;
    return true;
}

// ---- public API -------------------------------------------------------------
void setPins(int sda, int scl) {
    if (sda != s_sda || scl != s_scl) {
        busEnd();
        s_sda = sda;
        s_scl = scl;
    }
}
int sdaPin() { return s_sda; }
int sclPin() { return s_scl; }
bool present() { return s_present; }
uint32_t firmware() { return s_fw; }
const char *diag() { return s_diag; }

bool begin() {
    g_pnTrace = true; // bit-bang verification build: trace over serial
    Serial.printf("\n[pn532] === DETECT (bit-bang) ===\n");
    busBegin();
    s_present = false;
    uint8_t resp[24];
    int n = 0;
    if (g_pnTrace) {
        // Probe several candidate SDA/SCL pairs. Different sources give different
        // pins for this hat (manual: 27/22; Bruce hat code: 26/25; a C5 map:
        // 22/27). For each: wake with SAMConfig, then raw-read; a real PN532
        // drives a 0x00/0x01 status byte, an empty bus floats to 0xFF.
        static const int pairs[][2] = {{27, 22}, {26, 25}, {25, 26}, {21, 22}, {22, 21}, {4, 22}, {22, 4}};
        int saveS = s_sda, saveC = s_scl;
        for (auto &pr : pairs) {
            s_sda = pr[0]; s_scl = pr[1];
            s_busUp = false;
            busBegin();
            uint8_t sam[3] = {0x01, 0x14, 0x01};
            bool ad = false;
            writeCommand(0x14, sam, 3);
            delay(20);
            uint8_t raw[8];
            i2cRead(raw, 8, &ad);
            Serial.printf("[pn532] pins SDA=%2d SCL=%2d rdAck=%d raw: %02X %02X %02X %02X %02X %02X %02X %02X\n",
                          pr[0], pr[1], (int)ad, raw[0], raw[1], raw[2], raw[3], raw[4], raw[5], raw[6], raw[7]);
            busEnd();
            delay(5);
        }
        s_sda = saveS; s_scl = saveC;
        s_busUp = false;
        busBegin();
    }
    // Wake: SAMConfiguration first (the chip clock-stretches to wake), then ask
    // GetFirmwareVersion. Retry for a dropped cold-boot wake.
    for (int attempt = 0; attempt < 4 && !s_present; attempt++) {
        uint8_t sam[3] = {0x01, 0x14, 0x01}; // normal mode, no timeout, no IRQ
        sendAndReceive(0x14, sam, 3, resp, sizeof(resp), &n, 300);
        bool ok = sendAndReceive(0x02, nullptr, 0, resp, sizeof(resp), &n, 300);
        if (ok && n >= 6 && resp[0] == PN532TOHOST && resp[1] == 0x03) {
            s_fw = ((uint32_t)resp[2] << 24) | ((uint32_t)resp[3] << 16) |
                   ((uint32_t)resp[4] << 8) | resp[5];
            s_present = true;
        } else {
            delay(10);
        }
    }
    busEnd(); // release 27/22 so touch keeps working
    Serial.printf("[pn532] === present=%d fw=0x%08X ===\n", (int)s_present, s_fw);
    g_pnTrace = false;
    return s_present;
}

const char *probeAll() {
    if (begin()) {
        snprintf(s_diag, sizeof s_diag, "PN532 OK fw %u.%u on 27/22",
                 (unsigned)((s_fw >> 16) & 0xFF), (unsigned)((s_fw >> 8) & 0xFF));
        return s_diag;
    }
    // See whether the chip answers reads at all (bit-bang, so this is truthful).
    busBegin();
    uint8_t b = 0;
    bool reads = i2cRead(&b, 1);
    busEnd();
    if (reads)
        snprintf(s_diag, sizeof s_diag, "0x24 answers but no wake - retry DETECT");
    else
        snprintf(s_diag, sizeof s_diag, "No NFC on 27/22 - set DIP to pos 3 (RFID)");
    return s_diag;
}

bool readTag(uint8_t uid[7], uint8_t *uidLen, uint8_t *sak, uint16_t *atqa, uint32_t timeoutMs) {
    if (!s_present) return false;
    busBegin();
    uint8_t params[2] = {0x01, 0x00}; // InListPassiveTarget: 1 target, 106k ISO14443A
    uint8_t resp[32];
    int n = 0;
    bool ok = sendAndReceive(0x4A, params, 2, resp, sizeof(resp), &n, timeoutMs);
    busEnd();
    // Body: D5 4B NbTg Tg SENS_RES(2) SEL_RES NFCIDLen NFCID...
    if (!ok || n < 3 || resp[0] != PN532TOHOST || resp[1] != 0x4B) return false;
    if (resp[2] < 1 || n < 8) return false;
    if (atqa) *atqa = ((uint16_t)resp[4] << 8) | resp[5];
    if (sak) *sak = resp[6];
    uint8_t idLen = resp[7];
    if (idLen > 7) idLen = 7;
    if (n < 8 + idLen) return false;
    for (int i = 0; i < idLen; i++) uid[i] = resp[8 + i];
    if (uidLen) *uidLen = idLen;
    return true;
}

void stop() { busEnd(); }

} // namespace Pn532
#endif // DONUT_ATTACK
