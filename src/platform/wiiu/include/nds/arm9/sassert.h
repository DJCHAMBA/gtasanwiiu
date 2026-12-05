#pragma once
// Wii U replacement for libnds <nds/arm9/sassert.h>: compiled out like a
// release (NDEBUG) libnds build; the engine does not rely on its side effects.
#define sassert(e, ...) ((void)0)
