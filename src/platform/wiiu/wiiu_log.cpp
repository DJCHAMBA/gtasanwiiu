// Log file on the SD card + the console's own log (OSReport, visible with a
// log plugin). Errors are never hidden: a failed open is reported once.
#include "platform/wiiu/wiiu_platform.h"

#include <coreinit/debug.h>
#include <coreinit/mutex.h>
#include <coreinit/time.h>
#include <stdio.h>
#include <sys/stat.h>

namespace wiiu {

static FILE* s_log;
static OSMutex s_mutex;   // the watchdog thread logs too

void logInit() {
	OSInitMutex(&s_mutex);
	mkdir("fs:/vol/external01/wiiu", 0777);
	mkdir("fs:/vol/external01/wiiu/apps", 0777);
	mkdir(kGameRoot, 0777);
	s_log = fopen(kLogPath, "w");
	if (!s_log) OSReport("gtasads: cannot write %s\n", kLogPath);
}

void log(const char* fmt, ...) {
	char line[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	const double t = (double)OSTicksToMicroseconds(OSGetSystemTime()) / 1e6;
	OSReport("gtasads [%9.3f] %s\n", t, line);
	OSLockMutex(&s_mutex);
	if (s_log) {
		fprintf(s_log, "[%9.3f] %s\n", t, line);
		fflush(s_log);
	}
	OSUnlockMutex(&s_mutex);
}

void logShutdown() {
	if (s_log) fclose(s_log);
	s_log = nullptr;
}

}
