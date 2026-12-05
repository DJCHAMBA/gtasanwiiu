// Message mode: shown instead of the game when it cannot start (assets
// missing, still in DS byte order, wrong version). The text goes to the sub
// screen console and is presented by the GX2 renderer on the GamePad and the
// TV, so this screen also proves that GX2 and the shaders work on the
// console. If GX2 fails, gx2be::fail() falls back to the OSScreen message.
#include <nds.h>

#include <stdio.h>
#include <stdlib.h>

#include <coreinit/time.h>
#include <whb/proc.h>

#include "platform/input.h"
#include "platform/wiiu/wiiu_assetconv.h"
#include "platform/wiiu/wiiu_boot.h"
#include "platform/wiiu/wiiu_platform.h"
#include "render/gx2/gx2_backend.h"

namespace wiiu {

namespace {

struct ConvUi {
	OSTime lastDraw;
};

bool convProgress(const assetconv::Progress& p, void* user) {
	ConvUi* ui = (ConvUi*)user;
	const OSTime now = OSGetSystemTime();
	if (OSTicksToMilliseconds(now - ui->lastDraw) < 200 && p.bytesDone != p.bytesTotal) return true;
	ui->lastDraw = now;
	const unsigned pct = p.bytesTotal ? (unsigned)(p.bytesDone * 100 / p.bytesTotal) : 100;
	printf("\x1b[2J\x1b[33mGTA SA DS (Wii U)\x1b[39m\n\n");
	printf("Convirtiendo los assets al\nformato Wii U...\n\n");
	printf("\x1b[32m%3u %%\x1b[39m  (%u/%u archivos)\n", pct, (unsigned)p.filesDone, (unsigned)p.filesTotal);
	printf("%u / %u MB\n\n", (unsigned)(p.bytesDone >> 20), (unsigned)(p.bytesTotal >> 20));
	char cur[33];
	snprintf(cur, sizeof cur, "%s", p.current ? p.current : "");
	printf("%s\n\n", cur);
	printf("No apagues la consola.\nHOME: detener (se puede\ncontinuar despues).");
	if (!WHBProcIsRunning()) return false;
	gx2be::present();
	return true;
}

}   // namespace

// The DS-order assets can be converted right here: A starts it, the
// progress is shown on both screens; on success the game boots normally.
bool convertScreen() {
	log("modo conversion: esperando A");
	stage("conversion: GX2");
	if (!gx2be::init()) gx2be::fail(gx2be::lastError());
	consoleInit(nullptr, 0, BgType_Text4bpp, BgSize_T_256x256, 31, 0, false, true);
	gx2be::setSubOnTv(true);
	auto intro = [] {
		printf("\x1b[2J\x1b[33mGTA SA DS (Wii U)\x1b[39m\n\n");
		printf("\x1b[31mAssets en formato DS\x1b[39m\n\n");
		printf("Los archivos del juego de\nsd:/wiiu/apps/gtasads/ estan\nen el formato de Nintendo DS.\n\n");
		printf("Se pueden convertir aqui\nmismo al formato Wii U (tarda\nunos minutos).\n\n");
		printf("\x1b[32mA\x1b[39m: convertir ahora\n");
		printf("\x1b[36mHOME\x1b[39m: salir");
	};
	intro();
	stage("conversion: esperando A");
	while (WHBProcIsRunning()) {
		input::poll();
		if (input::get().down & KEY_A) {
			stage("conversion: en curso");
			ConvUi ui = {};
			const assetconv::Result r = assetconv::convertTree(kGameRoot, convProgress, &ui);
			if (r.ok) {
				log("conversion completa: el juego arranca");
				printf("\x1b[2J\x1b[32mConversion completa.\x1b[39m\n\nArrancando el juego...");
				gx2be::present();
				gx2be::setSubOnTv(false);
				return true;
			}
			printf("\x1b[2J\x1b[31mLa conversion no termino.\x1b[39m\n\n");
			char e[200];
			snprintf(e, sizeof e, "%s", r.error);
			for (size_t i = 0; e[i]; i += 31) printf("%.31s\n", e + i);
			printf("\nConvertidos: %u  errores: %u\n\n", (unsigned)r.converted, (unsigned)r.failed);
			printf("\x1b[32mA\x1b[39m: reintentar  \x1b[36mHOME\x1b[39m: salir");
			if (!WHBProcIsRunning()) break;
		}
		gx2be::present();
	}
	log("modo conversion: salida");
	gx2be::shutdown();
	logShutdown();
	WHBProcShutdown();
	exit(0);
}

[[noreturn]] void messageMode(const char* title, const char* const* lines, int count) {
	log("modo mensaje: %s", title);
	stage("mensaje: GX2");
	if (!gx2be::init()) gx2be::fail(gx2be::lastError());
	consoleInit(nullptr, 0, BgType_Text4bpp, BgSize_T_256x256, 31, 0, false, true);
	printf("\x1b[33mGTA SA DS (Wii U)\x1b[39m\n\n");
	printf("\x1b[31m%s\x1b[39m\n\n", title);
	for (int i = 0; i < count; i++) printf("%s\n", lines[i]);
	printf("\nRegistro:\nsd:/wiiu/apps/gtasads/\n  gtasads_wiiu.log\n\n");
	printf("\x1b[36mPulsa HOME para salir.\x1b[39m");
	gx2be::setSubOnTv(true);
	stage("mensaje: bucle");
	while (WHBProcIsRunning()) gx2be::present();
	log("modo mensaje: salida (%u fotogramas)", (unsigned)frames());
	gx2be::shutdown();
	logShutdown();
	WHBProcShutdown();
	exit(0);
}

}
