#include "game/pad.h"

#include <nds.h>

namespace pad {

static Pad s_pad;
static const Pad* s_override;
static uint32_t s_lFrames;    // frames L has been held
static bool s_lMoved;         // a direction was used while L was held (walk, not a tap)

// L doubles as walk (held with a direction) and weapon switch (a tap): the
// switch fires on release, only if the press was short and nothing moved.
static constexpr uint32_t TAP_FRAMES = 15;

void update(const input::State& in, bool driving) {
	Pad& p = s_pad;
	const bool l = in.held & KEY_L;
	const int dx = (in.held & KEY_RIGHT ? 1 : 0) - (in.held & KEY_LEFT ? 1 : 0);
	const int dy = (in.held & KEY_UP ? 1 : 0) - (in.held & KEY_DOWN ? 1 : 0);
	p.walkLR = (int16_t)(dx * 128);
	p.walkUD = (int16_t)(dy * 128);

	p.nextWeaponJustDown = false;
	if (l) {
		s_lFrames++;
		if (!driving && (dx || dy)) s_lMoved = true;
	} else {
		if (s_lFrames && s_lFrames <= TAP_FRAMES && !s_lMoved) p.nextWeaponJustDown = true;
		s_lFrames = 0;
		s_lMoved = false;
	}
	p.pedWalk = l && (dx || dy);

#ifdef __WIIU__
	// Wii U (GamePad / Pro Controller, same layout): analog left stick, and
	//   A jump, B attack / action, X enter / exit, Y sprint,
	//   L / ZL aim (target), R / ZR fire, d-pad right = next weapon.
	// The stick keeps the PC game's analog range (+-128 -> walk / jog / run
	// by deflection, PlayerControlZelda); the d-pad still works digitally.
	if (in.leftX != 0.0f || in.leftY != 0.0f) {
		p.walkLR = (int16_t)(in.leftX * 128.0f);
		p.walkUD = (int16_t)(in.leftY * 128.0f);
	}
	p.pedWalk = false;
	p.nextWeaponJustDown = (in.down & KEY_RIGHT) && !(in.held & (KEY_UP | KEY_DOWN | KEY_LEFT)) &&
	                       in.leftX == 0.0f && in.leftY == 0.0f && !driving;
	p.sprint = in.held & KEY_Y;
	p.sprintJustDown = in.down & KEY_Y;
	p.jumpJustDown = in.down & KEY_A;
	p.attack = in.held & (KEY_B | KEY_R | KEY_ZR);
	p.attackJustDown = in.down & (KEY_B | KEY_R | KEY_ZR);
	p.target = in.held & (KEY_L | KEY_ZL);
	p.enterExitJustDown = in.down & KEY_X;
#else
	p.sprint = in.held & KEY_B;
	p.sprintJustDown = in.down & KEY_B;
	p.jumpJustDown = in.down & KEY_X;
	p.attack = in.held & KEY_A;
	p.attackJustDown = in.down & KEY_A;
	p.target = in.held & KEY_R;
	p.enterExitJustDown = in.down & KEY_Y;
#endif
}

const Pad& get() { return s_override ? *s_override : s_pad; }
const Pad& raw() { return s_pad; }
#ifdef __WIIU__
bool hornHeld() { return input::get().held & KEY_STICK_L; }   // click the left stick
#else
bool hornHeld() { return s_lFrames > TAP_FRAMES; }
#endif
void setOverride(const Pad* p) { s_override = p; }

void consumeEdges() {
	s_pad.sprintJustDown = s_pad.jumpJustDown = s_pad.attackJustDown = false;
	s_pad.enterExitJustDown = s_pad.nextWeaponJustDown = false;
}

}
