// Donut Attack -- NM-RF-HAT CC1101 sub-GHz driver (300-928 MHz).
//
// Bit-banged SPI on the shared hat bus (SCK18/MISO19/MOSI23), chip-select on
// GPIO27 and GDO0 on GPIO22 -- the pins Bruce documents for this CYD + hat,
// reached when the hat's DIP switch selects the CC1101. Bit-bang, not the stock
// SmartRC library, for the same reason as the nRF24: this board's two hardware
// SPI hosts are taken by the display (VSPI) and touch (HSPI), so a hardware-SPI
// radio driver re-points one of those buses and breaks the screen or touch.
// The bus is released to high-Z between transactions so touch keeps working.
//
// Compiled only in the DONUT_ATTACK build. begin() reports whether the chip
// actually answered; every call is safe when it did not.
#pragma once
#if defined(DONUT_ATTACK)
#include <stdint.h>

namespace Cc1101 {

// Fixed hat SPI bus pins (shared with the nRF24; the DIP/mux selects the chip).
static const int SCK_PIN = 18;
static const int MISO_PIN = 19;
static const int MOSI_PIN = 23;
static const int DEFAULT_CS = 27;
static const int DEFAULT_GDO0 = 22;

void setPins(int cs, int gdo0);
int csPin();
int gdo0Pin();

// Reset + probe. Returns true only when the CC1101 VERSION register answers
// with a plausible value. Safe to call repeatedly.
bool begin();
bool present();
uint8_t version(); // last VERSION register read (0x14/0x04/0x17 on real parts)

// Tune to `mhz` and read the received signal strength once, in dBm
// (approx, -138..0). Used to sweep a band into a spectrum. Returns -200 if
// the chip is not present.
int readRssiAt(float mhz);

// ---- OOK capture / replay (the user's own remotes) ----------------------
// Capture raw OOK edge timings at `mhz` into durs[] (microseconds, alternating
// mark/space), up to maxDurs. Blocks up to timeoutMs waiting for activity.
// Returns the number of edges captured (0 = nothing heard).
int captureOok(float mhz, uint16_t *durs, int maxDurs, uint32_t timeoutMs);

// Replay a captured OOK edge train at `mhz`. Transmits the user's own signal
// back. `count` is the number of entries in durs[].
void replayOok(float mhz, const uint16_t *durs, int count);

// Power the chip down (IDLE) and release the shared bus.
void idle();

} // namespace Cc1101
#endif // DONUT_ATTACK
