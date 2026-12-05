// timing:: on Wii U (src/platform/timing.h). The DS counts vblank IRQs and a
// 33.5 MHz hardware timer; here the same API runs on the system tick
// (OSGetSystemTime / OSGetTick). vblanks() counts 1/60 s periods since boot,
// which is what the engine's fixed 60 Hz simulation steps use.
#include "platform/timing.h"

#include <nds.h>

#include "platform/wiiu/wiiu_boot.h"

#include <coreinit/thread.h>
#include <coreinit/time.h>

namespace timing {

static OSTime s_boot, s_frameStartTime, s_lastSecondTime;
static u32 s_frameUs, s_frames, s_fps;
static u32 s_section[SEC_COUNT];

static inline u64 usNow() { return OSTicksToMicroseconds(OSGetSystemTime() - s_boot); }

void init() {
	s_boot = OSGetSystemTime();
	cpuStartTiming(0);
	s_lastSecondTime = s_boot;
}

void frameStart() {
	wiiu::stage("bucle: logica del juego");
	s_frameStartTime = OSGetSystemTime();
	s_section[SEC_PLAYER] = s_section[SEC_AUDIO] = 0;
}

void frameEnd() {
	const OSTime now = OSGetSystemTime();
	s_frameUs = (u32)OSTicksToMicroseconds(now - s_frameStartTime);
	s_frames++;
	if (OSTicksToMilliseconds(now - s_lastSecondTime) >= 1000) {
		s_fps = s_frames;
		s_frames = 0;
		s_lastSecondTime = now;
	}
}

u32 frameUs() { return s_frameUs; }
u32 fps() { return s_fps; }
u32 vblanks() { return (u32)(usNow() * 60 / 1000000); }
void setSection(Section s, u32 us) { s_section[s] = us; }
u32 sectionUs(Section s) { return s_section[s]; }

// DS bus clock units (cpuGetTiming, wiiu_system.cpp): engine statistics that
// accumulate ticks and convert with timerTicks2usec() stay correct.
u32 ticks() { return cpuGetTiming(); }
u32 usSince(u32 startTicks) { return timerTicks2usec(cpuGetTiming() - startTicks); }

void waitNextFrame() {
	// Until the renderer presents with GX2 vsync (phase 5), pace the loop at
	// 60 Hz by sleeping to the next 1/60 s boundary.
	const u64 period = 1000000 / 60;
	const u64 now = usNow();
	const u64 next = (now / period + 1) * period;
	OSSleepTicks(OSMicrosecondsToTicks(next - now));
}

}
