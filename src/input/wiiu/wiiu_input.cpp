// Wii U input (GamePad via VPAD, Pro Controller via KPAD) behind the engine's
// input:: API (src/platform/input.h). One sample per frame; the edges
// (down = pressed this frame, up = released this frame) are computed here
// from the merged held state, so two controllers or several samples never
// fire one press twice.
#include "platform/input.h"
#include "platform/wiiu/wiiu_platform.h"

#include <math.h>
#include <padscore/kpad.h>
#include <padscore/wpad.h>
#include <vpad/input.h>

namespace input {

static State s;
static u32 s_prevHeld;
#ifdef GTASADS_DEBUG
static u32 s_fake, s_fakePrev;
void debugHold(u32 keys) { s_fake = keys; }
#endif

// Radial dead zone, then rescaled so a stick at the edge reads 1.
static void deadZone(float& x, float& y) {
	const float dz = 0.15f;
	const float m = sqrtf(x * x + y * y);
	if (m < dz) {
		x = y = 0;
		return;
	}
	const float clamped = m > 1.0f ? 1.0f : m;
	const float k = (clamped - dz) / (1.0f - dz) / m; // new magnitude / old magnitude
	x *= k;
	y *= k;
}

static u32 fromVpad(u32 b) {
	u32 k = 0;
	if (b & VPAD_BUTTON_A) k |= KEY_A;
	if (b & VPAD_BUTTON_B) k |= KEY_B;
	if (b & VPAD_BUTTON_X) k |= KEY_X;
	if (b & VPAD_BUTTON_Y) k |= KEY_Y;
	if (b & VPAD_BUTTON_L) k |= KEY_L;
	if (b & VPAD_BUTTON_R) k |= KEY_R;
	if (b & VPAD_BUTTON_ZL) k |= KEY_ZL;
	if (b & VPAD_BUTTON_ZR) k |= KEY_ZR;
	if (b & VPAD_BUTTON_PLUS) k |= KEY_START;
	if (b & VPAD_BUTTON_MINUS) k |= KEY_SELECT;
	if (b & VPAD_BUTTON_UP) k |= KEY_UP;
	if (b & VPAD_BUTTON_DOWN) k |= KEY_DOWN;
	if (b & VPAD_BUTTON_LEFT) k |= KEY_LEFT;
	if (b & VPAD_BUTTON_RIGHT) k |= KEY_RIGHT;
	if (b & VPAD_BUTTON_STICK_L) k |= KEY_STICK_L;
	if (b & VPAD_BUTTON_STICK_R) k |= KEY_STICK_R;
	return k;
}

static u32 fromPro(u32 b) {
	u32 k = 0;
	if (b & WPAD_PRO_BUTTON_A) k |= KEY_A;
	if (b & WPAD_PRO_BUTTON_B) k |= KEY_B;
	if (b & WPAD_PRO_BUTTON_X) k |= KEY_X;
	if (b & WPAD_PRO_BUTTON_Y) k |= KEY_Y;
	if (b & WPAD_PRO_BUTTON_L) k |= KEY_L;
	if (b & WPAD_PRO_BUTTON_R) k |= KEY_R;
	if (b & WPAD_PRO_BUTTON_ZL) k |= KEY_ZL;
	if (b & WPAD_PRO_BUTTON_ZR) k |= KEY_ZR;
	if (b & WPAD_PRO_BUTTON_PLUS) k |= KEY_START;
	if (b & WPAD_PRO_BUTTON_MINUS) k |= KEY_SELECT;
	if (b & WPAD_PRO_BUTTON_UP) k |= KEY_UP;
	if (b & WPAD_PRO_BUTTON_DOWN) k |= KEY_DOWN;
	if (b & WPAD_PRO_BUTTON_LEFT) k |= KEY_LEFT;
	if (b & WPAD_PRO_BUTTON_RIGHT) k |= KEY_RIGHT;
	if (b & WPAD_PRO_BUTTON_STICK_L) k |= KEY_STICK_L;
	if (b & WPAD_PRO_BUTTON_STICK_R) k |= KEY_STICK_R;
	return k;
}

void init() {
	KPADInit();
	WPADEnableURCC(TRUE); // Pro Controller
}

void poll() {
	u32 held = 0;
	float lx = 0, ly = 0, rx = 0, ry = 0;
	bool touching = false;
	int tx = s.touchX, ty = s.touchY;

	VPADStatus vs;
	VPADReadError verr = VPAD_READ_SUCCESS;
	if (VPADRead(VPAD_CHAN_0, &vs, 1, &verr) == 1 && verr == VPAD_READ_SUCCESS) {
		held |= fromVpad(vs.hold);
		lx = vs.leftStick.x;
		ly = vs.leftStick.y;
		rx = vs.rightStick.x;
		ry = vs.rightStick.y;
		VPADTouchData tp;
		VPADGetTPCalibratedPointEx(VPAD_CHAN_0, VPAD_TP_854X480, &tp, &vs.tpNormal);
		if (tp.touched && tp.validity == 0) {
			// The bottom screen is shown 4:3 in the middle of the GamePad
			// (wiiu::kSubRect): map back to its 256x192 coordinates.
			const int x = (int)tp.x - wiiu::kSubRectX, y = (int)tp.y - wiiu::kSubRectY;
			tx = x * 256 / wiiu::kSubRectW;
			ty = y * 192 / wiiu::kSubRectH;
			tx = tx < 0 ? 0 : tx > 255 ? 255 : tx;
			ty = ty < 0 ? 0 : ty > 191 ? 191 : ty;
			touching = true;
		}
	}

	s.proController = false;
	for (int ch = 0; ch < 4; ch++) {
		KPADStatus ks;
		KPADError kerr = KPAD_ERROR_OK;
		if (KPADReadEx((KPADChan)ch, &ks, 1, &kerr) < 1 || kerr != KPAD_ERROR_OK) continue;
		if (ks.extensionType != WPAD_EXT_PRO_CONTROLLER) continue;
		s.proController = true;
		held |= fromPro(ks.pro.hold);
		// The stick that moves more wins (GamePad and Pro used together).
		if (fabsf(ks.pro.leftStick.x) + fabsf(ks.pro.leftStick.y) > fabsf(lx) + fabsf(ly)) {
			lx = ks.pro.leftStick.x;
			ly = ks.pro.leftStick.y;
		}
		if (fabsf(ks.pro.rightStick.x) + fabsf(ks.pro.rightStick.y) > fabsf(rx) + fabsf(ry)) {
			rx = ks.pro.rightStick.x;
			ry = ks.pro.rightStick.y;
		}
		break; // one Pro Controller
	}

	deadZone(lx, ly);
	deadZone(rx, ry);
	// Menus and the DS game code read the d-pad bits: the left stick also
	// presses them past half way (only when the d-pad itself is free).
	if (!(held & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT))) {
		if (ly > 0.5f) held |= KEY_UP;
		if (ly < -0.5f) held |= KEY_DOWN;
		if (lx < -0.5f) held |= KEY_LEFT;
		if (lx > 0.5f) held |= KEY_RIGHT;
	}
	if (touching) held |= KEY_TOUCH;

#ifdef GTASADS_DEBUG
	held |= s_fake;
#endif
	s.held = held;
	s.down = held & ~s_prevHeld;
	s.up = s_prevHeld & ~held;
	s_prevHeld = held;
#ifdef GTASADS_DEBUG
	s_fakePrev = s_fake;
#endif
	s.touching = touching;
	s.tapped = s.down & KEY_TOUCH;
	s.touchX = tx;
	s.touchY = ty;
	s.leftX = lx;
	s.leftY = ly;
	s.rightX = rx;
	s.rightY = ry;
}

const State& get() { return s; }

void consumeEdges() {
	s.down = 0;
	s.up = 0;
}

}
