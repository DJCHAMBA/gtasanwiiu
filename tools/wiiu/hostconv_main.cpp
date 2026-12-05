// Host build of the on-console asset converter (src/platform/wiiu/wiiu_assetconv.cpp)
// so CI can compare it byte for byte with tools/wiiu/wiiu_assets.mjs:
//   g++ -std=gnu++17 -Isrc tools/wiiu/hostconv_main.cpp src/platform/wiiu/wiiu_assetconv.cpp -o build/hostconv
//   build/hostconv DIR      (converts DIR in place, like the Wii U does on the SD card)
#include <stdarg.h>
#include <stdio.h>

#include "platform/wiiu/wiiu_assetconv.h"

namespace wiiu {
void log(const char* fmt, ...) {
	va_list ap;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
	printf("\n");
}
}

int main(int argc, char** argv) {
	if (argc < 2) {
		fprintf(stderr, "uso: hostconv DIR\n");
		return 2;
	}
	return wiiu::assetconv::convertTree(argv[1], nullptr, nullptr).ok ? 0 : 1;
}
