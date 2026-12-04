#pragma once

#include <nds/ndstypes.h>

namespace input {

struct State {
	u32 held, down, up;
	bool touching;
	bool tapped;          // touch went down this frame (survives consumeEdges, for UI)
	int touchX, touchY;   // bottom-screen coordinates (256x192; Wii U: scaled from the GamePad)
	// Analog sticks, -1..1, dead zone already applied (Wii U; always 0 on DS).
	float leftX, leftY, rightX, rightY;
	bool proController;   // Wii U: a Pro Controller is connected and was read
};

void init();   // Wii U: controllers (KPAD); DS: nothing to do
void poll();
const State& get();
// Clears this frame's down/up edges (fixed-step loops: edges fire once).
void consumeEdges();
#ifdef GTASADS_DEBUG
// Headless tests: these keys read as held (edges included) until changed.
void debugHold(u32 keys);
#endif

}
