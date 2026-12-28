// Donut Attack -- RF HAT screens (nRF24 2.4 GHz for now).
//
// A self-contained Advanced-mode section: a small menu, a live 2.4 GHz
// spectrum scanner, and an nRF24 pin-config screen (CE/CSN) because the
// NM-RF-HAT routes those through a DIP/mux and they must be confirmed on the
// real board. Compiled only in the DONUT_ATTACK build. main.cpp enters this
// as one AppState and forwards draw + touch to it; it runs its own little
// internal screen stack and tells main.cpp when the user backs all the way out.
#pragma once
#include <stdint.h>
class TFT_eSPI;

namespace DonutRf {

// Enter the section (loads saved pins, probes the radio, shows the menu).
void init(TFT_eSPI &t);

// Draw the current RF screen. `now` is millis().
void tick(TFT_eSPI &t, uint32_t now);

// Handle a touch-down at (x,y) on a w*h screen. Returns true when the user has
// asked to leave the RF section entirely (back out to the home screen).
bool handleTouch(int x, int y, int w, int h, uint32_t now);

// Record the last raw tap so it can be shown on-screen -- a camera-free way to
// see where touches actually land versus where the buttons are drawn.
void noteTap(int x, int y);

} // namespace DonutRf
