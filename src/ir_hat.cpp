// Donut Attack -- infrared capture + transmit (see ir_hat.h).
#if defined(DONUT_ATTACK)
#include "ir_hat.h"
#include <Arduino.h>

namespace IrHat {

static int s_tx = DEFAULT_TX;
static int s_rx = DEFAULT_RX;

void setPins(int tx, int rx) {
    s_tx = tx;
    s_rx = rx;
}
int txPin() { return s_tx; }
int rxPin() { return s_rx; }

// delayMicroseconds is unreliable past ~16 ms; chunk long waits.
static void delayUsLong(uint32_t us) {
    while (us > 16000) {
        delayMicroseconds(16000);
        us -= 16000;
    }
    if (us) delayMicroseconds(us);
}

// ~38 kHz carrier for `us` microseconds (50% duty, bit-banged).
static void mark(uint32_t us) {
    uint32_t end = micros() + us;
    while ((int32_t)(end - micros()) > 0) {
        digitalWrite(s_tx, HIGH);
        delayMicroseconds(13);
        digitalWrite(s_tx, LOW);
        delayMicroseconds(13);
    }
    digitalWrite(s_tx, LOW);
}
static void space(uint32_t us) {
    digitalWrite(s_tx, LOW);
    delayUsLong(us);
}

int captureRaw(uint16_t *durs, int maxDurs, uint32_t timeoutMs) {
    if (!durs || maxDurs <= 0) return 0;
    pinMode(s_rx, INPUT_PULLUP); // TSOP output idles HIGH, pulls LOW on carrier
    uint32_t deadline = millis() + timeoutMs;
    while (digitalRead(s_rx) == HIGH) { // wait for a carrier (mark)
        if (millis() >= deadline) return 0;
    }
    int n = 0;
    uint32_t tPrev = micros();
    int last = digitalRead(s_rx);
    uint32_t idleStart = micros();
    while (n < maxDurs) {
        int cur = digitalRead(s_rx);
        if (cur != last) {
            uint32_t now = micros();
            uint32_t d = now - tPrev;
            if (d > 65535) d = 65535;
            durs[n++] = (uint16_t)d;
            tPrev = now;
            last = cur;
            idleStart = now;
        } else if (micros() - idleStart > 15000) {
            break; // 15 ms gap ends the burst
        }
        if (millis() >= deadline) break;
    }
    return n;
}

void sendRaw(const uint16_t *durs, int count) {
    if (!durs || count <= 0) return;
    pinMode(s_tx, OUTPUT);
    digitalWrite(s_tx, LOW);
    for (int i = 0; i < count; i++) {
        if (i & 1) space(durs[i]);
        else mark(durs[i]);
    }
    digitalWrite(s_tx, LOW);
}

void sendNec(uint32_t code) {
    pinMode(s_tx, OUTPUT);
    digitalWrite(s_tx, LOW);
    mark(9000);
    space(4500);
    for (int i = 0; i < 32; i++) {
        mark(560);
        space((code & 1) ? 1690 : 560); // LSB-first
        code >>= 1;
    }
    mark(560);
    digitalWrite(s_tx, LOW);
}

// A few common NEC-family TV power codes (address/command -> 32-bit NEC frame).
// Covers a number of TVs; not exhaustive (Sony SIRC / RC5 use other carriers).
static uint32_t necFrame(uint8_t addr, uint8_t cmd) {
    return (uint32_t)addr | ((uint32_t)(uint8_t)~addr << 8) | ((uint32_t)cmd << 16) |
           ((uint32_t)(uint8_t)~cmd << 24);
}

int tvBGone() {
    // {address, command} power-toggle codes for several NEC-based brands.
    static const uint8_t CODES[][2] = {
        {0x04, 0x08}, // common
        {0x00, 0x0C}, // many NEC TVs power
        {0x40, 0x0C}, // Samsung-style (E0E0 handled below separately)
        {0x04, 0x0B}, {0x08, 0x0C}, {0x10, 0x0C}, {0x20, 0x10}, {0x00, 0x48},
    };
    int sent = 0;
    for (unsigned i = 0; i < sizeof(CODES) / sizeof(CODES[0]); i++) {
        sendNec(necFrame(CODES[i][0], CODES[i][1]));
        delay(120);
        sent++;
    }
    // Samsung power (addr 0x07, cmd 0x02 -> 0xE0E040BF style) as an extra.
    sendNec(necFrame(0x07, 0x02));
    delay(120);
    sent++;
    digitalWrite(s_tx, LOW);
    return sent;
}

} // namespace IrHat
#endif // DONUT_ATTACK
