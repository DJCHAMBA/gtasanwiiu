#pragma once

// Boot safety of the Wii U port: stage markers, a watchdog that reports
// hangs in the SD log, the asset check (DS byte order vs Wii U byte order)
// and a fallback message screen on OSScreen (the path confirmed on hardware
// in phase 2) for when GX2 cannot be used.

#include <stdint.h>

namespace wiiu {

// What the program is doing now (kept as a pointer to a string literal).
// The watchdog prints it when the main thread stops making progress.
void stage(const char* what);
const char* currentStage();
// One frame finished (called by the GX2 present).
void heartbeat();
uint32_t frames();

// Starts the watchdog thread (core 2): if no heartbeat and no stage change
// happen for 5 s it writes "BLOQUEO" + the current stage to the log, once
// per stall, so a black screen always leaves a trace.
void startWatchdog();

// System memory report in the log (MEM2 default heap, MEM1).
void logMemory(const char* when);

enum class Assets { OK, MISSING, DS_BYTE_ORDER, BAD_VERSION, UNREADABLE };
// Checks the converted assets on the SD card: the pack header magic tells the
// byte order apart, and wiiu_assets.txt (written by the converter) its version.
Assets checkAssets(char* detail, int detailSize);
const char* assetsText(Assets a);

// Shows a full-screen message on the TV and the GamePad with OSScreen
// (GX2 must not be running) until HOME closes the program, then exits.
[[noreturn]] void fatalScreen(const char* title, const char* const* lines, int count);

// Same message drawn by the GX2 renderer (GamePad + TV); falls back to
// fatalScreen() if GX2 fails. Lines are shown on a 32-column console.
[[noreturn]] void messageMode(const char* title, const char* const* lines, int count);

// DS-order assets: offers the conversion on the console (A), shows the
// progress; returns true when the assets are Wii U assets now.
bool convertScreen();

// Called by main() before the engine boots: log, watchdog, memory report and
// the asset check (message mode when the game cannot run).
void preflight();

}
