#pragma once

// GX2 presentation of the emulated DS screens (render/gx2).
//
//   TV       : the 3D frame of the DS main engine (dsgx), 4:3 in the middle
//              of the TV image (no stretching), scaled from 256x192.
//   GamePad  : the DS sub screen (HUD bitmap / debug console, 256x192) at
//              640x480 in the middle of the 854x480 GamePad screen.
//
// One GX2SwapScanBuffers per frame presents both (WHB gfx), at most one
// frame per vsync (60 Hz).

#include <stdint.h>

namespace gx2be {

bool init();
void shutdown();

// Draws the last frame closed by SWAP_BUFFERS (glFlush) plus the sub screen
// and presents them; returns after the swap is queued and the GPU finished.
void present();

// Master brightness per screen (DS setBrightness): -16 black .. 0 .. 16 white.
void setBrightness(int screenMask, int level);

// Source of the sub screen picture: 256x192 RGB15 (bit 15 = opaque pixel,
// stride 256), and whether it changed since the last call.
typedef const uint16_t* (*SubScreenFn)(bool* changed);
void setSubScreenSource(SubScreenFn fn);

// GPU time of the last presented frame (microseconds), for honest FPS logs.
uint32_t lastPresentUs();

}
