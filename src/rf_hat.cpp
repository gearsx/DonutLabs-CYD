// Donut Attack -- NM-RF-HAT nRF24L01+ driver implementation.
#if defined(DONUT_ATTACK)
#include "rf_hat.h"
#include <Arduino.h>
#include <SPI.h>
#include <RF24.h>
#include <string.h>

namespace RfHat {

// IMPORTANT: use the HSPI peripheral, not VSPI. On this CYD, TFT_eSPI drives
// the display AND reads the XPT2046 touch on the VSPI peripheral (no
// USE_HSPI_PORT in cyd_user_setup.h). Calling SPIClass(VSPI).begin(18,19,23,..)
// re-points VSPI's MISO input to GPIO19 and steals it from the touch's GPIO12,
// which froze all touch while the RF section was open. HSPI is the SD-slot bus
// the hat physically plugs into and is otherwise idle, so the nRF24 lives there
// and the display/touch VSPI bus is left completely alone.
static SPIClass s_spi(HSPI);
static RF24 *s_radio = nullptr;
static int s_ce = DEFAULT_CE;
static int s_csn = DEFAULT_CSN;
static bool s_present = false;
static bool s_spiStarted = false;

void setPins(int ce, int csn) {
    s_ce = ce;
    s_csn = csn;
}
int cePin() { return s_ce; }
int csnPin() { return s_csn; }
bool present() { return s_present; }

void end() {
    if (s_radio) {
        delete s_radio;
        s_radio = nullptr;
    }
    s_present = false;
}

bool begin() {
    end();
    // The hat radios live on VSPI; start it on the hat's fixed bus pins with
    // the configured CS. Starting the same bus twice is harmless.
    if (!s_spiStarted) {
        s_spi.begin(SCK_PIN, MISO_PIN, MOSI_PIN, s_csn);
        s_spiStarted = true;
    }
    s_radio = new RF24((uint16_t)s_ce, (uint16_t)s_csn);
    // begin(&bus) ties the radio to our VSPI instance rather than the default
    // SPI (which the display owns on HSPI).
    bool ok = s_radio->begin(&s_spi);
    if (ok && s_radio->isChipConnected()) {
        // Receiver-only spectrum setup: no auto-ack, widest data rate, CRC off
        // so stray energy still trips the RPD. Nothing is ever transmitted here.
        s_radio->setAutoAck(false);
        s_radio->setDataRate(RF24_2MBPS);
        s_radio->disableCRC();
        s_radio->setPALevel(RF24_PA_MIN);
        s_present = true;
    } else {
        s_present = false;
        end();
    }
    return s_present;
}

void scanSpectrum(uint8_t out[126], uint8_t samplesPerChan) {
    if (!out) return;
    if (!s_radio || !s_present) {
        memset(out, 0, 126);
        return;
    }
    s_radio->stopListening();
    for (int ch = 0; ch < 126; ch++) {
        uint8_t hits = 0;
        for (uint8_t i = 0; i < samplesPerChan; i++) {
            s_radio->setChannel(ch);
            s_radio->startListening();
            delayMicroseconds(130); // Tstby2a + a little dwell
            s_radio->stopListening();
            if (s_radio->testRPD()) hits++; // nRF24L01+ received-power detector
        }
        out[ch] = hits;
    }
}

uint8_t sampleChannel(int ch, uint8_t samples) {
    if (!s_radio || !s_present || ch < 0 || ch > 125) return 0;
    s_radio->stopListening();
    uint8_t hits = 0;
    for (uint8_t i = 0; i < samples; i++) {
        s_radio->setChannel(ch);
        s_radio->startListening();
        delayMicroseconds(130);
        s_radio->stopListening();
        if (s_radio->testRPD()) hits++;
    }
    return hits;
}

} // namespace RfHat
#endif // DONUT_ATTACK
