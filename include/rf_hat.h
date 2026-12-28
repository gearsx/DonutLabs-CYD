// Donut Attack -- NM-RF-HAT nRF24L01+ driver (2.4 GHz)
//
// The NM-RF-HAT brings its SPI radios out on the CYD's VSPI/SD header:
//   SCK = GPIO18, MISO = GPIO19, MOSI = GPIO23, shared CS (TF_CS) = GPIO5.
// That is a different SPI peripheral from the HSPI display bus, so the two
// never contend. The hat selects the active radio with a physical DIP switch
// (position 2 = nRF24) and a 74HC4051 mux, so the nRF24 CE/CSN lines are not
// fixed in the published pinout -- they are configurable here and confirmed
// on the real board (RF HAT > nRF24 pins). SCK/MISO/MOSI are fixed by the hat.
//
// This module is compiled only in the DONUT_ATTACK build. It never assumes the
// hat is present: begin() reports whether the chip actually answered, and every
// call is safe when it did not.
#pragma once
#include <stdint.h>

namespace RfHat {

// Fixed hat SPI bus pins (VSPI header on the CYD).
static const int SCK_PIN = 18;
static const int MISO_PIN = 19;
static const int MOSI_PIN = 23;

// Configurable control pins. Defaults: CSN on the hat's shared TF_CS (GPIO5),
// CE on GPIO22 (freed from I2C when the DIP selects nRF24) -- a starting point
// to confirm on hardware, not a guarantee.
static const int DEFAULT_CSN = 5;
static const int DEFAULT_CE = 22;

void setPins(int ce, int csn); // in RAM; persistence is the caller's job
int cePin();
int csnPin();

// (Re)initialise VSPI + the radio on the current pins. Returns true only when
// the chip is actually present and answered. Safe to call repeatedly.
bool begin();
bool present(); // last-known chip-present state
void end();

// 2.4 GHz spectrum sweep: for each of the 126 channels (2400..2525 MHz), take
// `samplesPerChan` short listens and count how many saw a carrier (RPD). Fills
// out[0..125] with those counts (0..samplesPerChan). No-op-safe if not present.
void scanSpectrum(uint8_t out[126], uint8_t samplesPerChan = 60);

// Sample a single channel (0..125): how many of `samples` short listens saw a
// carrier. Lets the UI sweep a few channels per frame and stay responsive.
// Returns 0 when the radio is not present.
uint8_t sampleChannel(int ch, uint8_t samples = 40);

// Channel -> MHz helper (2400 + ch).
static inline int channelMHz(int ch) { return 2400 + ch; }

} // namespace RfHat
