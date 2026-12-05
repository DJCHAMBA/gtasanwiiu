#include "platform/wiiu/wiiu_boot.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <coreinit/cache.h>
#include <coreinit/memdefaultheap.h>
#include <coreinit/memexpheap.h>
#include <coreinit/memfrmheap.h>
#include <coreinit/memheap.h>
#include <coreinit/screen.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <proc_ui/procui.h>
#include <whb/proc.h>

#include "platform/wiiu/wiiu_platform.h"

namespace wiiu {

namespace {

volatile const char* s_stage = "inicio";
volatile uint32_t s_stageSeq;
volatile uint32_t s_frames;
OSTime s_stageSince;

OSThread s_wdThread;
alignas(16) uint8_t s_wdStack[16 * 1024];

int watchdogMain(int, void*) {
	uint32_t lastFrames = s_frames, lastSeq = s_stageSeq;
	int still = 0;
	bool reported = false;
	while (true) {
		OSSleepTicks(OSMillisecondsToTicks(1000));
		const uint32_t f = s_frames, q = s_stageSeq;
		if (f != lastFrames || q != lastSeq) {
			if (reported) log("watchdog: el programa sigue (fotograma %u, etapa '%s')", f, (const char*)s_stage);
			lastFrames = f;
			lastSeq = q;
			still = 0;
			reported = false;
			continue;
		}
		if (++still >= 5 && !reported) {
			log("watchdog: BLOQUEO - sin progreso durante %d s; etapa actual: '%s' (desde hace %u ms), fotogramas "
			    "presentados: %u",
			    still, (const char*)s_stage, (unsigned)OSTicksToMilliseconds(OSGetSystemTime() - s_stageSince), f);
			reported = true;
		}
	}
	return 0;
}

}   // namespace

void stage(const char* what) {
	s_stage = what;
	s_stageSince = OSGetSystemTime();
	s_stageSeq = s_stageSeq + 1;
}

const char* currentStage() { return (const char*)s_stage; }
void heartbeat() { s_frames = s_frames + 1; }
uint32_t frames() { return s_frames; }

void startWatchdog() {
	if (!OSCreateThread(&s_wdThread, watchdogMain, 0, nullptr, s_wdStack + sizeof s_wdStack, sizeof s_wdStack, 30,
	                    OS_THREAD_ATTRIB_AFFINITY_CPU2)) {
		log("watchdog: no se pudo crear el hilo");
		return;
	}
	OSSetThreadName(&s_wdThread, "gtasads watchdog");
	OSResumeThread(&s_wdThread);
	log("watchdog: activo (aviso tras 5 s sin progreso)");
}

void logMemory(const char* when) {
	MEMHeapHandle mem2 = MEMGetBaseHeapHandle(MEM_BASE_HEAP_MEM2);
	const uint32_t free2 = MEMGetTotalFreeSizeForExpHeap(mem2);
	const uint32_t big2 = MEMGetAllocatableSizeForExpHeapEx(mem2, 4);
	log("memoria (%s): MEM2 libre %u KB, bloque mayor %u KB", when, (unsigned)(free2 >> 10), (unsigned)(big2 >> 10));
}

// --- assets ----------------------------------------------------------------

static constexpr uint32_t k_dspk = 'D' | 'S' << 8 | 'P' << 16 | (uint32_t)'K' << 24;   // DS_FOURCC('D','S','P','K')
static constexpr int k_assetVersion = 1;   // tools/wiiu/convert_assets.mjs FORMAT_VERSION

Assets checkAssets(char* detail, int n) {
	char path[256];
	snprintf(path, sizeof path, "%s/models/gta3.dspk", kGameRoot);
	FILE* f = fopen(path, "rb");
	if (!f) {
		snprintf(detail, n, "no existe %s", path);
		return Assets::MISSING;
	}
	uint32_t magic = 0;
	const bool ok = fread(&magic, 4, 1, f) == 1;
	fclose(f);
	if (!ok) {
		snprintf(detail, n, "no se pudo leer %s", path);
		return Assets::UNREADABLE;
	}
	if (magic == __builtin_bswap32(k_dspk)) {
		snprintf(detail, n, "gta3.dspk esta en el orden de bytes de Nintendo DS (little-endian)");
		return Assets::DS_BYTE_ORDER;
	}
	if (magic != k_dspk) {
		snprintf(detail, n, "gta3.dspk: cabecera desconocida %08X", (unsigned)magic);
		return Assets::UNREADABLE;
	}
	snprintf(path, sizeof path, "%s/wiiu_assets.txt", kGameRoot);
	f = fopen(path, "r");
	int version = 0;
	if (f) {
		char line[128] = "";
		if (fgets(line, sizeof line, f)) sscanf(line, "gtasads-wiiu-assets %d", &version);
		fclose(f);
	}
	if (version != k_assetVersion) {
		snprintf(detail, n, "wiiu_assets.txt: version %d, se necesita %d", version, k_assetVersion);
		return Assets::BAD_VERSION;
	}
	snprintf(detail, n, "assets Wii U version %d", version);
	return Assets::OK;
}

const char* assetsText(Assets a) {
	switch (a) {
	case Assets::OK: return "ok";
	case Assets::MISSING: return "faltan";
	case Assets::DS_BYTE_ORDER: return "formato DS sin convertir";
	case Assets::BAD_VERSION: return "version incorrecta";
	default: return "ilegibles";
	}
}

// --- fallback message screen (OSScreen) --------------------------------------

namespace {

constexpr uint32_t kHeapTag = 0x67544146;   // "gTAF"
void* s_bufTv;
void* s_bufDrc;
uint32_t s_sizeTv, s_sizeDrc;
bool s_fg;

uint32_t fatalAcquire(void*) {
	MEMHeapHandle heap = MEMGetBaseHeapHandle(MEM_BASE_HEAP_MEM1);
	MEMRecordStateForFrmHeap(heap, kHeapTag);
	s_bufTv = MEMAllocFromFrmHeapEx(heap, s_sizeTv, 0x100);
	s_bufDrc = MEMAllocFromFrmHeapEx(heap, s_sizeDrc, 0x100);
	if (s_bufTv) OSScreenSetBufferEx(SCREEN_TV, s_bufTv);
	if (s_bufDrc) OSScreenSetBufferEx(SCREEN_DRC, s_bufDrc);
	s_fg = s_bufTv && s_bufDrc;
	return 0;
}

uint32_t fatalRelease(void*) {
	MEMFreeByStateToFrmHeap(MEMGetBaseHeapHandle(MEM_BASE_HEAP_MEM1), kHeapTag);
	s_fg = false;
	return 0;
}

}   // namespace

void fatalScreen(const char* title, const char* const* lines, int count) {
	log("pantalla de error: %s", title);
	for (int i = 0; i < count; i++) log("  %s", lines[i]);
	OSScreenInit();
	s_sizeTv = OSScreenGetBufferSizeEx(SCREEN_TV);
	s_sizeDrc = OSScreenGetBufferSizeEx(SCREEN_DRC);
	fatalAcquire(nullptr);
	OSScreenEnableEx(SCREEN_TV, TRUE);
	OSScreenEnableEx(SCREEN_DRC, TRUE);
	ProcUIRegisterCallback(PROCUI_CALLBACK_ACQUIRE, fatalAcquire, nullptr, 100);
	ProcUIRegisterCallback(PROCUI_CALLBACK_RELEASE, fatalRelease, nullptr, 100);
	while (WHBProcIsRunning()) {
		if (s_fg) {
			for (int s = 0; s < 2; s++) {
				const OSScreenID id = s ? SCREEN_DRC : SCREEN_TV;
				OSScreenClearBufferEx(id, 0x401010FF);
				int row = 1;
				OSScreenPutFontEx(id, 0, (uint32_t)row++, "GTA SA DS (Wii U)");
				OSScreenPutFontEx(id, 0, (uint32_t)row++, title);
				row++;
				for (int i = 0; i < count && row < 16; i++) {
					// wrap at 60 columns (the GamePad shows ~65)
					const char* p = lines[i];
					do {
						char part[61];
						snprintf(part, sizeof part, "%s", p);
						OSScreenPutFontEx(id, 0, (uint32_t)row++, part);
						p += strlen(p) > 60 ? 60 : strlen(p);
					} while (*p && row < 16);
				}
				OSScreenPutFontEx(id, 0, 16, "Registro: sd:/wiiu/apps/gtasads/gtasads_wiiu.log");
				OSScreenPutFontEx(id, 0, 17, "Pulsa HOME para salir.");
				DCFlushRange(s ? s_bufDrc : s_bufTv, s ? s_sizeDrc : s_sizeTv);
				OSScreenFlipBuffersEx(id);
			}
		}
		OSSleepTicks(OSMillisecondsToTicks(100));
	}
	if (s_fg) {
		OSScreenShutdown();
		fatalRelease(nullptr);
	}
	log("salida desde la pantalla de error");
	logShutdown();
	WHBProcShutdown();
	exit(0);
}

}

namespace wiiu {

void preflight() {
	stage("arranque: comprobaciones");
	startWatchdog();
	logMemory("al iniciar");
	char detail[160];
	const Assets a = checkAssets(detail, sizeof detail);
	log("assets: %s (%s)", assetsText(a), detail);
	if (a == Assets::OK) return;
	if (a == Assets::DS_BYTE_ORDER) {
		const char* lines[] = {
			"Los archivos del juego en la",
			"SD estan en el formato de",
			"Nintendo DS. La Wii U necesita",
			"el formato Wii U:",
			"",
			"node tools/assets.mjs build",
			"  --target wiiu",
			"",
			"y copia el resultado a",
			"sd:/wiiu/apps/gtasads/",
		};
		messageMode("Assets sin convertir", lines, (int)(sizeof lines / sizeof *lines));
	}
	if (a == Assets::MISSING) {
		const char* lines[] = {
			"No se encontraron los archivos",
			"del juego en",
			"sd:/wiiu/apps/gtasads/",
			"",
			"Conviertelos desde tu copia de",
			"GTA San Andreas para PC con:",
			"node tools/assets.mjs build",
			"  --target wiiu",
		};
		messageMode("Faltan los assets", lines, (int)(sizeof lines / sizeof *lines));
	}
	const char* lines[] = { "Los assets de la SD no son", "validos para esta version.", "", detail, "",
		                    "Vuelve a convertirlos con", "--target wiiu." };
	messageMode("Assets no validos", lines, (int)(sizeof lines / sizeof *lines));
}

}
