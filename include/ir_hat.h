// Donut Attack -- NM-RF-HAT infrared capture + transmit.
//
// IR is not on the SPI bus: the hat wires an IR LED on GPIO22 (TX) and a
// demodulating receiver (TSOP-style, active-low) on GPIO27 (RX) -- the pins
// Bruce documents for this CYD, reached when the DIP switch selects IR. Capture
// records raw edge timings (works with any remote); transmit re-modulates a
// ~38 kHz carrier. Compiled only in the DONUT_ATTACK build.
#pragma once
#if defined(DONUT_ATTACK)
#include <stdint.h>

namespace IrHat {

static const int DEFAULT_TX = 22;
static const int DEFAULT_RX = 27;

void setPins(int tx, int rx);
int txPin();
int rxPin();

// Capture a raw IR burst: edge durations in microseconds, alternating
// mark/space and starting with a mark. Blocks up to timeoutMs for activity.
// Returns the number of edges (0 = nothing seen).
int captureRaw(uint16_t *durs, int maxDurs, uint32_t timeoutMs);

// Re-transmit a raw burst (durs alternate mark/space from a mark) at ~38 kHz.
void sendRaw(const uint16_t *durs, int count);

// Send a 32-bit NEC code (LSB-first, standard 9ms/4.5ms header).
void sendNec(uint32_t code);

// Fire a short sweep of common TV power codes (NEC-family brands). Returns the
// number of codes sent. For turning off nearby TVs you are authorized to.
int tvBGone();

} // namespace IrHat
#endif // DONUT_ATTACK
