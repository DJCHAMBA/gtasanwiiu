#pragma once

// Converts the DS-order assets on the SD card to Wii U byte order, on the
// console (no PC needed). Same rules as tools/wiiu/wiiu_assets.mjs: every
// 16/32-bit field is byte-swapped format by format, and every byte of a
// binary must be accounted for or the file is left untouched.
//
// Files are rewritten one by one through a temporary file + rename, and each
// file's byte order is detected first, so an interrupted run can simply be
// started again. wiiu_assets.txt is written when everything succeeded.

#include <stdint.h>

namespace wiiu::assetconv {

struct Progress {
	uint32_t filesDone, filesTotal;
	uint64_t bytesDone, bytesTotal;
	const char* current;   // relative path of the file being converted
};

// Called often (at least every few MB); return false to stop (HOME pressed).
typedef bool (*ProgressFn)(const Progress& p, void* user);

struct Result {
	bool ok;
	uint32_t converted, alreadyWiiU, copied, failed;
	char error[192];   // first error, if any
};

Result convertTree(const char* root, ProgressFn progress, void* user);

}
