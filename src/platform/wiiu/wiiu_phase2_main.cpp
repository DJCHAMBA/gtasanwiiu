// Phase 2 test program of the Wii U port (Makefile.wiiu, PHASE=2): boots the
// platform layer only (input, timing, game: device, log) and shows what it
// reads on the TV and the GamePad with the system text screen (OSScreen).
// Lets the port be checked on the console before any of the engine runs.
// HOME opens the HOME menu and closes the program (ProcUI via WHB).
#include "platform/fs.h"
#include "platform/input.h"
#include "platform/timing.h"
#include "platform/wiiu/wiiu_platform.h"

#include <coreinit/cache.h>
#include <coreinit/memfrmheap.h>
#include <coreinit/memheap.h>
#include <coreinit/screen.h>
#include <proc_ui/procui.h>
#include <stdio.h>
#include <string.h>
#include <whb/proc.h>

namespace {

constexpr uint32_t kHeapTag = 0x67544153; // "gTAS"
constexpr uint32_t kBg = 0x1A1033FF;      // dark violet, RGBX

void* s_bufTv;
void* s_bufDrc;
uint32_t s_sizeTv, s_sizeDrc;
bool s_foreground = true;

// OSScreen buffers live in MEM1 and must be given back when the HOME menu
// takes the foreground (same as WHB's console).
uint32_t onAcquire(void*) {
	MEMHeapHandle heap = MEMGetBaseHeapHandle(MEM_BASE_HEAP_MEM1);
	MEMRecordStateForFrmHeap(heap, kHeapTag);
	s_bufTv = MEMAllocFromFrmHeapEx(heap, s_sizeTv, 0x100);
	s_bufDrc = MEMAllocFromFrmHeapEx(heap, s_sizeDrc, 0x100);
	if (s_bufTv) OSScreenSetBufferEx(SCREEN_TV, s_bufTv);
	if (s_bufDrc) OSScreenSetBufferEx(SCREEN_DRC, s_bufDrc);
	s_foreground = s_bufTv && s_bufDrc;
	wiiu::log("foreground acquired (screen buffers %s)", s_foreground ? "ok" : "FAILED");
	return 0;
}

uint32_t onRelease(void*) {
	MEMFreeByStateToFrmHeap(MEMGetBaseHeapHandle(MEM_BASE_HEAP_MEM1), kHeapTag);
	s_foreground = false;
	wiiu::log("foreground released (HOME menu / exit)");
	return 0;
}

void put(int row, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
void put(int row, const char* fmt, ...) {
	char line[100];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	OSScreenPutFontEx(SCREEN_TV, 0, (uint32_t)row, line);
	OSScreenPutFontEx(SCREEN_DRC, 0, (uint32_t)row, line);
}

const char* keyNames(u32 k, char* out, size_t cap) {
	static const struct {
		u32 bit;
		const char* name;
	} names[] = {
		{ KEY_A, "A" }, { KEY_B, "B" }, { KEY_X, "X" }, { KEY_Y, "Y" }, { KEY_L, "L" }, { KEY_R, "R" },
		{ KEY_ZL, "ZL" }, { KEY_ZR, "ZR" }, { KEY_START, "+" }, { KEY_SELECT, "-" }, { KEY_UP, "ARRIBA" },
		{ KEY_DOWN, "ABAJO" }, { KEY_LEFT, "IZQ" }, { KEY_RIGHT, "DER" }, { KEY_STICK_L, "L3" },
		{ KEY_STICK_R, "R3" }, { KEY_TOUCH, "TACTIL" },
	};
	out[0] = 0;
	for (const auto& n : names) {
		if (!(k & n.bit)) continue;
		if (out[0]) strncat(out, " ", cap - strlen(out) - 1);
		strncat(out, n.name, cap - strlen(out) - 1);
	}
	if (!out[0]) snprintf(out, cap, "(ninguno)");
	return out;
}

// FPS diagnosis (hardware report: 31 fps, 32806 us per frame). Every step of
// the frame is timed separately and averaged over one second, so the screen
// shows where the time goes instead of a single number. R3 (click the right
// stick) cycles the presentation mode to compare them on the console:
//   0 TV+GamePad every frame, sleep to the next 1/60 s (as tested)
//   1 TV+GamePad every frame, no sleep (the flips set the pace)
//   2 one screen per frame, alternating (each screen 30 times/s)
//   3 redraw + flip only when the text changed (loop still 60/s)
enum Step { ST_POLL, ST_CLEAR, ST_TEXT, ST_FLUSH, ST_FLIP_TV, ST_FLIP_DRC, ST_WAIT, ST_COUNT };
const char* const kStepName[ST_COUNT] = { "entrada", "borrar", "texto", "cache", "flip TV", "flip GamePad", "espera" };
const char* const kModeName[4] = { "TV+GP cada fotograma + espera", "TV+GP sin espera",
	                                 "pantallas alternas", "solo si cambia el texto" };
uint32_t s_stepSum[ST_COUNT], s_stepAvg[ST_COUNT], s_stepMax[ST_COUNT], s_stepMaxShown[ST_COUNT];

inline uint32_t tickUs(OSTick a, OSTick b) { return (uint32_t)OSTicksToMicroseconds((uint32_t)(b - a)); }

} // namespace

int main() {
	WHBProcInit();
	wiiu::logInit();
	wiiu::log("gtasads Wii U - fase 2 (capa de plataforma)");
	timing::init();
	input::init();
	const bool fsOk = fs::init();
	wiiu::log("fs: %s (%s)", fsOk ? "ready" : "FAILED", fs::backend());

	OSScreenInit();
	s_sizeTv = OSScreenGetBufferSizeEx(SCREEN_TV);
	s_sizeDrc = OSScreenGetBufferSizeEx(SCREEN_DRC);
	onAcquire(nullptr);
	OSScreenEnableEx(SCREEN_TV, TRUE);
	OSScreenEnableEx(SCREEN_DRC, TRUE);
	ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, onAcquire, nullptr, 100);
	ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, onRelease, nullptr, 100);

	u32 frames = 0, presses = 0, lastDown = 0, mode = 0;
	u32 shownTv = 0, shownDrc = 0, shownTvPerSec = 0, shownDrcPerSec = 0, statFrames = 0;
	char held[160], down[160], last[1600] = "";
	OSTime statStart = OSGetSystemTime();
	wiiu::log("fps diag: mode %u (%s)", mode, kModeName[mode]);
	while (WHBProcIsRunning()) {
		uint32_t st[ST_COUNT] = {};
		timing::frameStart();
		OSTick t0 = OSGetTick();
		input::poll();
		const input::State& in = input::get();
		OSTick t1 = OSGetTick();
		st[ST_POLL] = tickUs(t0, t1);
		if (in.down) {
			presses++;
			lastDown = in.down;
			wiiu::log("input: down=%s", keyNames(in.down, down, sizeof down));
		}
		if (in.down & KEY_STICK_R) {
			mode = (mode + 1) % 4;
			last[0] = 0; // redraw at once in mode 3
			wiiu::log("fps diag: mode %u (%s)", mode, kModeName[mode]);
		}

		if (s_foreground) {
			// What would be written this frame (mode 3 compares it with the last one).
			char text[1600];
			int n = snprintf(text, sizeof text, "%u|%s|%u|%.2f%.2f%.2f%.2f|%d%d%d|%d|%u", in.held, keyNames(lastDown, down, sizeof down),
			                 presses, in.leftX, in.leftY, in.rightX, in.rightY, in.touching, in.touchX, in.touchY,
			                 in.proController, timing::fps());
			(void)n;
			bool drawTv = true, drawDrc = true;
			if (mode == 2) {
				drawTv = (frames & 1) == 0;
				drawDrc = !drawTv;
			} else if (mode == 3) {
				drawTv = drawDrc = strcmp(text, last) != 0;
			}
			if (drawTv || drawDrc) {
				snprintf(last, sizeof last, "%s", text);
				t0 = OSGetTick();
				if (drawTv) OSScreenClearBufferEx(SCREEN_TV, kBg);
				if (drawDrc) OSScreenClearBufferEx(SCREEN_DRC, kBg);
				t1 = OSGetTick();
				st[ST_CLEAR] = tickUs(t0, t1);
				put(0, "gtasads Wii U - FASE 2: plataforma + diagnostico de fps");
				put(1, "bucle %u/s  TV %u/s  GamePad %u/s  fotograma %u", timing::fps(), shownTvPerSec, shownDrcPerSec, frames);
				put(2, "Modo %u: %s  (R3 cambia)", mode, kModeName[mode]);
				put(3, "Tiempos medios/max por fotograma (us), 1 s:");
				for (int i = 0; i < ST_COUNT; i++)
					put(4 + i, "  %-13s %6u  max %6u", kStepName[i], s_stepAvg[i], s_stepMaxShown[i]);
				put(11, "Mantenidos: %s", keyNames(in.held, held, sizeof held));
				put(12, "Ultima: %s (total %u)", keyNames(lastDown, down, sizeof down), presses);
				put(13, "Sticks I %+.2f %+.2f  D %+.2f %+.2f", in.leftX, in.leftY, in.rightX, in.rightY);
				put(14, "Tactil %s %3d,%3d  Pro: %s", in.touching ? "SI" : "no", in.touchX, in.touchY,
				    in.proController ? "si" : "no");
				put(15, "Assets: %s", fs::backend());
				put(16, "HOME: salir");
				OSTick t2 = OSGetTick();
				st[ST_TEXT] = tickUs(t1, t2);
				if (drawTv) DCFlushRange(s_bufTv, s_sizeTv);
				if (drawDrc) DCFlushRange(s_bufDrc, s_sizeDrc);
				OSTick t3 = OSGetTick();
				st[ST_FLUSH] = tickUs(t2, t3);
				if (drawTv) {
					OSScreenFlipBuffersEx(SCREEN_TV);
					shownTv++;
				}
				OSTick t4 = OSGetTick();
				st[ST_FLIP_TV] = tickUs(t3, t4);
				if (drawDrc) {
					OSScreenFlipBuffersEx(SCREEN_DRC);
					shownDrc++;
				}
				st[ST_FLIP_DRC] = tickUs(t4, OSGetTick());
			}
		}
		frames++;
		timing::frameEnd();
		const OSTick tw = OSGetTick();
		if (mode != 1) timing::waitNextFrame();
		st[ST_WAIT] = tickUs(tw, OSGetTick());

		// One-second averages and maxima of every step (what the screen shows).
		statFrames++;
		for (int i = 0; i < ST_COUNT; i++) {
			s_stepSum[i] += st[i];
			if (st[i] > s_stepMax[i]) s_stepMax[i] = st[i];
		}
		const OSTime now = OSGetSystemTime();
		if (OSTicksToMilliseconds(now - statStart) >= 1000) {
			for (int i = 0; i < ST_COUNT; i++) {
				s_stepAvg[i] = s_stepSum[i] / statFrames;
				s_stepMaxShown[i] = s_stepMax[i];
				s_stepSum[i] = s_stepMax[i] = 0;
			}
			shownTvPerSec = shownTv;
			shownDrcPerSec = shownDrc;
			wiiu::log("fps diag mode %u: loop %u/s tv %u/s drc %u/s | poll %u clear %u text %u flush %u flipTV %u flipDRC %u wait %u",
			          mode, statFrames, shownTv, shownDrc, s_stepAvg[ST_POLL], s_stepAvg[ST_CLEAR], s_stepAvg[ST_TEXT],
			          s_stepAvg[ST_FLUSH], s_stepAvg[ST_FLIP_TV], s_stepAvg[ST_FLIP_DRC], s_stepAvg[ST_WAIT]);
			shownTv = shownDrc = statFrames = 0;
			statStart = now;
		}
	}

	wiiu::log("exit after %u frames", frames);
	if (s_foreground) {
		OSScreenShutdown();
		onRelease(nullptr);
	}
	wiiu::logShutdown();
	WHBProcShutdown();
	return 0;
}
