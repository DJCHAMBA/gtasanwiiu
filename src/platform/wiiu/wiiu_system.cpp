// libnds system calls the engine uses, on the Wii U.
#include <nds.h>

#include <coreinit/time.h>
#include <sysapp/launch.h>

#include "platform/wiiu/wiiu_platform.h"
#include "render/gx2/gx2_backend.h"

static OSTime s_timingStart;

// cpuStartTiming / cpuGetTiming: a free-running counter in DS bus clock units
// (33.513982 MHz), so timerTicks2usec() and the engine's tick statistics keep
// their meaning. Source: the Wii U system tick.
void cpuStartTiming(int timer) {
	(void)timer;
	s_timingStart = OSGetSystemTime();
}

u32 cpuGetTiming(void) {
	// 64-bit system time: the u32 result wraps like the DS timer pair (~128 s)
	const uint64_t us = (uint64_t)OSTicksToMicroseconds(OSGetSystemTime() - s_timingStart);
	return (u32)(us * BUS_CLOCK / 1000000u);
}

u32 cpuEndTiming(void) { return cpuGetTiming(); }

// The DS loop is: build the frame, glFlush() (SWAP_BUFFERS), wait for vblank.
// Here the wait presents the frame closed by glFlush on the TV and the sub
// screen on the GamePad (one GX2 swap) and returns after the vsync.
void swiWaitForVBlank(void) { gx2be::present(); }

void setBrightness(int screen, int level) { gx2be::setBrightness(screen, level); }

void powerOff(int bits) {
	static bool s_leaving;
	if ((bits & POWER_ALL) != POWER_ALL || s_leaving) return;
	// frontend "Quit": back to the Wii U menu; ProcUI ends the main loop
	s_leaving = true;
	wiiu::log("quit requested: SYSLaunchMenu");
	SYSLaunchMenu();
}
