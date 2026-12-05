// Message mode: shown instead of the game when it cannot start (assets
// missing, still in DS byte order, wrong version). The text goes to the sub
// screen console and is presented by the GX2 renderer on the GamePad and the
// TV, so this screen also proves that GX2 and the shaders work on the
// console. If GX2 fails, gx2be::fail() falls back to the OSScreen message.
#include <nds.h>

#include <stdio.h>
#include <stdlib.h>

#include <whb/proc.h>

#include "platform/wiiu/wiiu_boot.h"
#include "platform/wiiu/wiiu_platform.h"
#include "render/gx2/gx2_backend.h"

namespace wiiu {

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
