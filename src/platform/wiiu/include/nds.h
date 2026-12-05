#pragma once

// Wii U replacement for libnds' <nds.h> (only on the Wii U include path, see
// Makefile.wiiu). It declares the part of libnds the engine uses, with Wii U
// implementations in src/platform/wiiu:
//   3D (videoGL, GFX_* / MATRIX_* registers) -> software DS geometry engine +
//      GX2 (render/gx2, wiiu_videogl.cpp, wiiu_video.cpp)
//   sub screen BG bitmap / text console    -> GamePad (wiiu_sub.cpp)
//   sound channels                         -> AX voices (wiiu_sound.cpp)
//   timers, cache, DMA copies, maths       -> coreinit / C (this file)
// DS-only display hardware switches (VRAM banks, LCD swap, power bits) have no
// Wii U counterpart: the GX2 backend always presents both screens. They are
// accepted and ignored, which is noted next to each of them.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <nds/ndstypes.h>
#include <nds/arm9/math.h>
#include <nds/arm9/trig_lut.h>
#include <nds/arm9/videoGL.h>

#include <coreinit/cache.h>
#include <coreinit/time.h>

// --- colours -----------------------------------------------------------------
#ifndef RGB15
#define RGB15(r, g, b) ((u16)((r) | ((g) << 5) | ((b) << 10)))
#endif
#define RGB5(r, g, b) RGB15(r, g, b)
#define ARGB16(a, r, g, b) ((u16)(((a) << 15) | (r) | ((g) << 5) | ((b) << 10)))
#define SCREEN_WIDTH 256
#define SCREEN_HEIGHT 192

// --- cache / DMA -------------------------------------------------------------
static inline void DC_FlushRange(const void* base, u32 size) { DCFlushRange((void*)base, size); }
static inline void DC_InvalidateRange(const void* base, u32 size) { DCInvalidateRange((void*)base, size); }
static inline void DC_FlushAll(void) {}
// The DS copies with its DMA unit; the Wii U CPU copies (coherent RAM).
static inline void dmaCopy(const void* src, void* dst, u32 size) { memcpy(dst, src, size); }
static inline void dmaCopyWords(u8 ch, const void* src, void* dst, u32 size) { (void)ch; memcpy(dst, src, size); }
static inline void dmaCopyHalfWords(u8 ch, const void* src, void* dst, u32 size) { (void)ch; memcpy(dst, src, size); }

// --- timers ------------------------------------------------------------------
// cpuStartTiming/cpuGetTiming count at the DS bus clock (33.513982 MHz) so
// timerTicks2usec() and every tick-based statistic keep their units; the
// counter itself is the Wii U system tick.
#define BUS_CLOCK 33513982
void cpuStartTiming(int timer);
u32 cpuGetTiming(void);
u32 cpuEndTiming(void);
static inline u32 timerTicks2usec(u32 ticks) { return (u32)(((u64)ticks * 1000000u) / BUS_CLOCK); }
static inline u32 timerTicks2msec(u32 ticks) { return (u32)(((u64)ticks * 1000u) / BUS_CLOCK); }

// --- interrupts / system -------------------------------------------------------
// Presents the frame closed by glFlush() and waits for the next vsync
// (wiiu_video.cpp).
void swiWaitForVBlank(void);
static inline int enterCriticalSection(void) { return 0; }
static inline void leaveCriticalSection(int) {}
static inline bool isDSiMode(void) { return false; }
static inline bool setCpuClock(bool) { return false; }
static inline void defaultExceptionHandler(void) {}   // Wii U: the system crash handler

// power bits: the GX2 backend always drives the TV and the GamePad
enum { POWER_LCD = 1, POWER_2D_A = 2, POWER_MATRIX = 4, POWER_3D_CORE = 8, POWER_2D_B = 0x200, POWER_SWAP_LCDS = 0x8000 };
#define POWER_ALL_2D (POWER_LCD | POWER_2D_A | POWER_2D_B)
#define POWER_ALL (POWER_ALL_2D | POWER_3D_CORE | POWER_MATRIX)
static inline void powerOn(int) {}
// powerOff(POWER_ALL) = the frontend's "Quit": leaves to the Wii U menu.
void powerOff(int bits);
static inline void lcdMainOnTop(void) {}
static inline void lcdMainOnBottom(void) {}
// Master brightness, -16 (black) .. 16 (white); screen 1 main, 2 sub, 3 both.
void setBrightness(int screen, int level);

// --- display modes / VRAM (DS display hardware: accepted, no effect) ------------
enum VideoMode { MODE_0_2D = 0x10000, MODE_5_2D = 0x10005, MODE_0_3D = 0x10108 };
static inline void videoSetMode(u32) {}
static inline void videoSetModeSub(u32) {}
typedef enum { VRAM_A_LCD = 0, VRAM_A_TEXTURE = 3 } VRAM_A_TYPE;
typedef enum { VRAM_B_LCD = 0, VRAM_B_TEXTURE = 3 } VRAM_B_TYPE;
typedef enum { VRAM_C_LCD = 0, VRAM_C_SUB_BG = 4 } VRAM_C_TYPE;
typedef enum { VRAM_D_LCD = 0, VRAM_D_TEXTURE = 3 } VRAM_D_TYPE;
typedef enum { VRAM_E_LCD = 0, VRAM_E_TEX_PALETTE = 3 } VRAM_E_TYPE;
static inline u32 vramSetBankA(VRAM_A_TYPE) { return 0; }
static inline u32 vramSetBankB(VRAM_B_TYPE) { return 0; }
static inline u32 vramSetBankC(VRAM_C_TYPE) { return 0; }
static inline u32 vramSetBankD(VRAM_D_TYPE) { return 0; }
static inline u32 vramSetBankE(VRAM_E_TYPE) { return 0; }

// --- sub screen backgrounds (wiiu_sub.cpp: shown on the GamePad) ----------------
typedef enum { BgType_Text8bpp, BgType_Text4bpp, BgType_Rotation, BgType_ExRotation, BgType_Bmp8, BgType_Bmp16 } BgType;
typedef enum {
	BgSize_R_128x128, BgSize_R_256x256, BgSize_R_512x512, BgSize_R_1024x1024,
	BgSize_T_256x256, BgSize_T_512x256, BgSize_T_256x512, BgSize_T_512x512,
	BgSize_ER_128x128, BgSize_ER_256x256, BgSize_ER_512x512, BgSize_ER_1024x1024,
	BgSize_B8_128x128, BgSize_B8_256x256, BgSize_B8_512x256, BgSize_B8_512x512, BgSize_B8_1024x512, BgSize_B8_512x1024,
	BgSize_B16_128x128, BgSize_B16_256x256, BgSize_B16_512x256, BgSize_B16_512x512
} BgSize;
int bgInitSub(int layer, BgType type, BgSize size, int mapBase, int tileBase);
void bgSetPriority(int id, unsigned priority);
u16* bgGetGfxPtr(int id);

// --- text console (wiiu_sub.cpp: drawn into the sub screen) ---------------------
typedef struct PrintConsole {
	int windowX, windowY, windowWidth, windowHeight;
	int cursorX, cursorY;
	int bgLayer;
	bool active;
} PrintConsole;
PrintConsole* consoleInit(PrintConsole* console, int layer, BgType type, BgSize size, int mapBase, int tileBase,
                          bool mainDisplay, bool loadGraphics);
PrintConsole* consoleSelect(PrintConsole* console);
void consoleSetWindow(PrintConsole* console, int x, int y, int width, int height);
void consoleClear(void);

// --- sound (wiiu_sound.cpp: AX voices) -----------------------------------------
typedef enum { SoundFormat_16Bit = 1, SoundFormat_8Bit = 0, SoundFormat_PSG = 3, SoundFormat_ADPCM = 2 } SoundFormat;
typedef enum { SoundCaptureFormat_16Bit = 0, SoundCaptureFormat_8Bit = 1 } SoundCaptureFormat;
void soundEnable(void);
void soundDisable(void);
void soundSetMasterVolume(u8 volume);
int soundPlaySample(const void* data, SoundFormat format, u32 dataSize, u16 freq, u8 volume, u8 pan, bool loop,
                    u16 loopPoint);
int soundPlaySampleChannel(int channel, const void* data, SoundFormat format, u32 dataSize, u16 freq, u8 volume,
                           u8 pan, bool loop, u16 loopPoint);
void soundSetVolume(int soundId, u8 volume);
void soundSetPan(int soundId, u8 pan);
void soundSetFreq(int soundId, u16 freq);
void soundKill(int soundId);
void soundPause(int soundId);
void soundResume(int soundId);
// Mixer capture (DEBUG audio tests): records the AX output of the TV device.
int soundCaptureStart(void* buffer, u16 length, int sndcapChannel, bool addCapToChannel, bool sourceIsMixer,
                      bool repeat, SoundCaptureFormat format);
void soundCaptureStop(int sndcapChannel);

// --- touch -----------------------------------------------------------------------
typedef struct touchPosition {
	u16 rawx, rawy, px, py, z1, z2;
} touchPosition;
