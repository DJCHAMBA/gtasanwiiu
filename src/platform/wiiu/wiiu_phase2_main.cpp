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

	u32 frames = 0, presses = 0, lastDown = 0;
	char held[160], down[160];
	while (WHBProcIsRunning()) {
		timing::frameStart();
		input::poll();
		const input::State& in = input::get();
		if (in.down) {
			presses++;
			lastDown = in.down;
			wiiu::log("input: down=%s", keyNames(in.down, down, sizeof down));
		}

		if (s_foreground) {
			OSScreenClearBufferEx(SCREEN_TV, kBg);
			OSScreenClearBufferEx(SCREEN_DRC, kBg);
			put(0, "gtasads Wii U - FASE 2: capa de plataforma");
			put(1, "------------------------------------------");
			put(2, "fps %u   fotograma %u   vblanks(60Hz) %u", timing::fps(), frames, timing::vblanks());
			put(3, "CPU del fotograma: %u us", timing::frameUs());
			put(5, "Mantenidos: %s", keyNames(in.held, held, sizeof held));
			put(6, "Ultima pulsacion: %s  (total %u)", keyNames(lastDown, down, sizeof down), presses);
			put(7, "Stick izq  x %+.2f  y %+.2f", in.leftX, in.leftY);
			put(8, "Stick der  x %+.2f  y %+.2f", in.rightX, in.rightY);
			put(9, "Tactil (pantalla DS 256x192): %s %3d,%3d", in.touching ? "SI" : "no", in.touchX, in.touchY);
			put(10, "Pro Controller: %s", in.proController ? "conectado" : "no");
			put(12, "Assets: %s", fs::backend());
			put(13, "Registro: %s", wiiu::kLogPath);
			put(15, "HOME: salir");
			DCFlushRange(s_bufTv, s_sizeTv);
			DCFlushRange(s_bufDrc, s_sizeDrc);
			OSScreenFlipBuffersEx(SCREEN_TV);
			OSScreenFlipBuffersEx(SCREEN_DRC);
		}
		frames++;
		timing::frameEnd();
		timing::waitNextFrame();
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
