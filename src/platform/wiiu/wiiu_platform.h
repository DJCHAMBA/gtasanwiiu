#pragma once

// Wii U platform layer shared bits (Makefile.wiiu builds src/platform/wiiu).
#include <stdarg.h>
#include <stddef.h>

namespace wiiu {

// Where the converted assets live: the "game:" device maps here.
constexpr const char* kGameRoot = "fs:/vol/external01/wiiu/apps/gtasads";
// Writable files (log, settings, saves).
constexpr const char* kLogPath = "fs:/vol/external01/wiiu/apps/gtasads/gtasads_wiiu.log";

// The DS bottom screen (256x192, 4:3) is shown on the 854x480 GamePad at
// 640x480 in the middle: no stretching. Touch input maps back through it.
constexpr int kSubRectX = 107;
constexpr int kSubRectY = 0;
constexpr int kSubRectW = 640;
constexpr int kSubRectH = 480;

// Log to the SD card (one line per call, flushed) and to the system log.
void logInit();
void log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void logShutdown();

}
