// The DS sub screen on the Wii U GamePad.
//
// The engine uses the sub engine in two modes (hud.cpp):
//   game  : BG3 as a 256x256 RGB15 bitmap (game/hud/subfb.cpp DMA-copies its
//           RAM backbuffer into bgGetGfxPtr() inside vblank);
//   debug : BG0 as the libnds text console (printf with VT escapes, debugui).
// Both keep their API: bgGetGfxPtr() returns a RAM bitmap and printf() goes
// to a 32x24 character grid drawn with the libnds 8x8 font. The GX2 backend
// shows the result on the GamePad (gx2_backend.cpp, 4:3, no stretching).

#include <nds.h>

#include <stdio.h>
#include <string.h>
#include <sys/iosupport.h>

#include "platform/wiiu/wiiu_font8x8.h"
#include "render/gx2/gx2_backend.h"

namespace {

constexpr int COLS = 32, ROWS = 24;

uint16_t s_bitmap[256 * 256] __attribute__((aligned(64)));   // BG3 Bmp16 (VRAM C on the DS)
uint16_t s_screen[256 * 192] __attribute__((aligned(64)));   // composed picture for the backend
char s_cell[ROWS][COLS];
uint8_t s_color[ROWS][COLS];
bool s_consoleMode;    // last initialised sub layer: console (true) or bitmap
bool s_consoleDirty = true;
PrintConsole* s_console;
uint8_t s_curColor = 7;   // ANSI 0..7, 7 = white (default)

// ANSI colours of the libnds console palette
const uint16_t k_ansi[8] = { RGB15(0, 0, 0),   RGB15(31, 0, 0),  RGB15(0, 31, 0),  RGB15(31, 31, 0),
                             RGB15(0, 0, 31),  RGB15(31, 0, 31), RGB15(0, 31, 31), RGB15(31, 31, 31) };

void clearGrid() {
	memset(s_cell, ' ', sizeof s_cell);
	memset(s_color, 7, sizeof s_color);
	if (s_console) s_console->cursorX = s_console->cursorY = 0;
	s_consoleDirty = true;
}

void newRow(PrintConsole* c) {
	c->cursorY++;
	if (c->cursorY >= c->windowHeight) {
		// scroll the window up by one row
		for (int r = c->windowY; r < c->windowY + c->windowHeight - 1; r++) {
			memcpy(&s_cell[r][c->windowX], &s_cell[r + 1][c->windowX], c->windowWidth);
			memcpy(&s_color[r][c->windowX], &s_color[r + 1][c->windowX], c->windowWidth);
		}
		const int last = c->windowY + c->windowHeight - 1;
		memset(&s_cell[last][c->windowX], ' ', c->windowWidth);
		c->cursorY = c->windowHeight - 1;
	}
}

void putChar(char ch) {
	PrintConsole* c = s_console;
	if (!c) return;
	if (c->cursorX >= c->windowWidth) {
		c->cursorX = 0;
		newRow(c);
	}
	switch (ch) {
	case '\n': newRow(c); c->cursorX = 0; return;
	case '\r': c->cursorX = 0; return;
	case '\t': c->cursorX += 3 - (c->cursorX % 3); return;
	case '\b': if (c->cursorX > 0) c->cursorX--; return;
	default: break;
	}
	const int r = c->windowY + c->cursorY, k = c->windowX + c->cursorX;
	if (r >= 0 && r < ROWS && k >= 0 && k < COLS) {
		s_cell[r][k] = (ch < 32 || ch > 127) ? ' ' : ch;
		s_color[r][k] = s_curColor;
	}
	c->cursorX++;
	s_consoleDirty = true;
}

// VT sequences the libnds console understands and the engine uses:
// ESC[y;xH (0-based), ESC[2J, ESC[<n>m (30..37, 39), ESC[K.
size_t consoleWrite(const char* p, size_t len) {
	size_t i = 0;
	while (i < len) {
		if (p[i] == 0x1b && i + 1 < len && p[i + 1] == '[') {
			size_t j = i + 2;
			int params[4] = { 0, 0, 0, 0 }, np = 0;
			bool have = false;
			while (j < len) {
				const char ch = p[j];
				if (ch >= '0' && ch <= '9') {
					params[np] = params[np] * 10 + (ch - '0');
					have = true;
				} else if (ch == ';') {
					if (np < 3) np++;
				} else {
					break;
				}
				j++;
			}
			if (j >= len) break;
			const int count = have ? np + 1 : 0;
			const char cmd = p[j];
			PrintConsole* c = s_console;
			if (c) {
				if ((cmd == 'H' || cmd == 'f') && count == 2) {
					c->cursorY = params[0] < c->windowHeight ? params[0] : c->windowHeight - 1;
					c->cursorX = params[1] < c->windowWidth ? params[1] : c->windowWidth - 1;
				} else if (cmd == 'J' && params[0] == 2) {
					clearGrid();
				} else if (cmd == 'K') {
					const int r = c->windowY + c->cursorY;
					for (int k = c->windowX + c->cursorX; k < c->windowX + c->windowWidth && k < COLS; k++)
						if (r >= 0 && r < ROWS) s_cell[r][k] = ' ';
					s_consoleDirty = true;
				} else if (cmd == 'm') {
					for (int q = 0; q < (count ? count : 1); q++) {
						const int v = params[q];
						if (v >= 30 && v <= 37) s_curColor = (uint8_t)(v - 30);
						else if (v == 39 || v == 0) s_curColor = 7;
					}
				}
			}
			i = j + 1;
			continue;
		}
		putChar(p[i]);
		i++;
	}
	return len;
}

ssize_t stdoutWrite(struct _reent* r, void* fd, const char* ptr, size_t len) {
	(void)r;
	(void)fd;
	return (ssize_t)consoleWrite(ptr, len);
}

devoptab_t s_consoleDevoptab;   // stdout -> console grid (filled in consoleInit)

void renderConsole() {
	for (int r = 0; r < ROWS; r++)
		for (int k = 0; k < COLS; k++) {
			const unsigned char ch = (unsigned char)s_cell[r][k];
			const uint8_t* glyph = &k_font8x8[((ch >= 32 && ch < 128) ? ch - 32 : 0) * 8];
			const uint16_t fg = k_ansi[s_color[r][k] & 7] | 0x8000;
			for (int y = 0; y < 8; y++) {
				uint16_t* out = &s_screen[(r * 8 + y) * 256 + k * 8];
				const uint8_t bits = glyph[y];
				for (int x = 0; x < 8; x++) out[x] = (bits & (0x80 >> x)) ? fg : 0;
			}
		}
}

const uint16_t* subScreen(bool* changed) {
	if (s_consoleMode) {
		*changed = s_consoleDirty;
		if (s_consoleDirty) renderConsole();
		s_consoleDirty = false;
		return s_screen;
	}
	// game mode: the bitmap's first 192 rows (written by subfb::present)
	*changed = true;
	return s_bitmap;
}

bool s_hooked;
void hookBackend() {
	if (s_hooked) return;
	gx2be::setSubScreenSource(subScreen);
	s_hooked = true;
}

}   // namespace

int bgInitSub(int layer, BgType type, BgSize size, int mapBase, int tileBase) {
	(void)size;
	(void)mapBase;
	(void)tileBase;
	hookBackend();
	if (type == BgType_Bmp16 || type == BgType_Bmp8) s_consoleMode = false;
	return layer + 4;   // libnds numbers sub backgrounds 4..7
}

void bgSetPriority(int id, unsigned priority) {
	(void)id;
	(void)priority;   // one layer per mode on the GamePad: priority has no effect
}

u16* bgGetGfxPtr(int id) {
	(void)id;
	return s_bitmap;
}

PrintConsole* consoleInit(PrintConsole* console, int layer, BgType type, BgSize size, int mapBase, int tileBase,
                          bool mainDisplay, bool loadGraphics) {
	(void)type;
	(void)size;
	(void)mapBase;
	(void)tileBase;
	(void)mainDisplay;
	(void)loadGraphics;
	static PrintConsole s_default;
	if (!console) console = &s_default;
	memset(console, 0, sizeof *console);
	console->windowWidth = COLS;
	console->windowHeight = ROWS;
	console->bgLayer = layer;
	console->active = true;
	s_console = console;
	s_consoleMode = true;
	hookBackend();
	clearGrid();
	memset(&s_consoleDevoptab, 0, sizeof s_consoleDevoptab);
	s_consoleDevoptab.name = "con";
	s_consoleDevoptab.write_r = stdoutWrite;
	devoptab_list[STD_OUT] = &s_consoleDevoptab;
	setvbuf(stdout, nullptr, _IONBF, 0);
	return console;
}

PrintConsole* consoleSelect(PrintConsole* console) {
	PrintConsole* old = s_console;
	s_console = console;
	return old;
}

void consoleSetWindow(PrintConsole* console, int x, int y, int width, int height) {
	if (!console) console = s_console;
	if (!console) return;
	console->windowX = x;
	console->windowY = y;
	console->windowWidth = width;
	console->windowHeight = height;
	console->cursorX = console->cursorY = 0;
}

void consoleClear(void) { clearGrid(); }
