// fs:: on Wii U (src/platform/fs.h). As on the DS SD build, a read-only
// "game:" device maps "game:/x" to the real folder, so every fopen() call
// site of the engine stays unchanged. The real folder is on the SD card
// through WUT's own "fs:" device (fs:/vol/external01/wiiu/apps/gtasads).
#include "platform/fs.h"
#include "platform/wiiu/wiiu_platform.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/iosupport.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fs {

static bool s_ready;

static void resolve(const char* path, char* out, size_t size) {
	const char* rel = strchr(path, ':');
	rel = rel ? rel + 1 : path;
	while (*rel == '/') ++rel;
	snprintf(out, size, "%s/%s", wiiu::kGameRoot, rel);
}

struct GameFile {
	int fd;
};

static int gameOpen(struct _reent* r, void* fileStruct, const char* path, int flags, int) {
	if ((flags & O_ACCMODE) != O_RDONLY) {
		r->_errno = EROFS;
		return -1;
	}
	char real[256];
	resolve(path, real, sizeof real);
	const int fd = open(real, O_RDONLY);
	// the first opens are logged: a hang while loading shows its last file
	static unsigned s_opens;
	if (s_opens < 400) {
		s_opens++;
		wiiu::log("fs: abrir %s -> %s", path, fd < 0 ? "NO EXISTE" : "ok");
		if (s_opens == 400) wiiu::log("fs: (no se registran mas aperturas)");
	}
	if (fd < 0) {
		r->_errno = errno;
		return -1;
	}
	static_cast<GameFile*>(fileStruct)->fd = fd;
	return 0;
}
static int gameClose(struct _reent* r, void* fileStruct) {
	if (close(static_cast<GameFile*>(fileStruct)->fd) < 0) {
		r->_errno = errno;
		return -1;
	}
	return 0;
}
static ssize_t gameWrite(struct _reent* r, void*, const char*, size_t) {
	r->_errno = EROFS;
	return -1;
}
static ssize_t gameRead(struct _reent* r, void* fileStruct, char* ptr, size_t len) {
	const ssize_t n = read(static_cast<GameFile*>(fileStruct)->fd, ptr, len);
	if (n < 0) r->_errno = errno;
	return n;
}
static off_t gameSeek(struct _reent* r, void* fileStruct, off_t pos, int whence) {
	const off_t o = lseek(static_cast<GameFile*>(fileStruct)->fd, pos, whence);
	if (o < 0) r->_errno = errno;
	return o;
}
static int gameFstat(struct _reent* r, void* fileStruct, struct stat* st) {
	if (fstat(static_cast<GameFile*>(fileStruct)->fd, st) < 0) {
		r->_errno = errno;
		return -1;
	}
	return 0;
}
static int gameStat(struct _reent* r, const char* path, struct stat* st) {
	char real[256];
	resolve(path, real, sizeof real);
	if (stat(real, st) < 0) {
		r->_errno = errno;
		return -1;
	}
	return 0;
}

static devoptab_t s_device = {};

bool init() {
	if (s_ready) return true;
	s_device.name = "game";
	s_device.structSize = sizeof(GameFile);
	s_device.open_r = gameOpen;
	s_device.close_r = gameClose;
	s_device.write_r = gameWrite;
	s_device.read_r = gameRead;
	s_device.seek_r = gameSeek;
	s_device.fstat_r = gameFstat;
	s_device.stat_r = gameStat;
	if (AddDevice(&s_device) < 0) {
		wiiu::log("fs: AddDevice(game) failed");
		return false;
	}
	struct stat st;
	if (stat(wiiu::kGameRoot, &st) != 0) {
		wiiu::log("fs: %s not found (copy the converted assets there)", wiiu::kGameRoot);
		// The device works anyway: every missing file is reported where it is opened.
	}
	s_ready = true;
	// Boot probe, as the DS DEBUG build does: which key files are there.
	static const char* probe[] = {
		"text/american.gxt", "movies/logo.dvid", "audio/sfx/genrl.dsfx",
		"models/txd/loadscs.txd", "models/gta3.dspk", "anim/ped.ifp",
	};
	for (const char* p : probe) {
		char path[96];
		snprintf(path, sizeof path, "game:/%s", p);
		FILE* f = fopen(path, "rb");
		long size = -1;
		if (f) {
			fseek(f, 0, SEEK_END);
			size = ftell(f);
			fclose(f);
		}
		wiiu::log("fs: %-24s %s (%ld bytes)", p, f ? "ok" : "MISSING", size);
	}
	return true;
}

bool ready() { return s_ready; }
const char* backend() { return s_ready ? wiiu::kGameRoot : "none"; }

// The SD on Wii U is read through the OS file system: no FAT lookup cache to
// set up (the DS needs one to seek fast in big packs). -1 = "not available":
// the callers fall back to normal reads.
int initLookupCache(FILE*, uint32_t) { return -1; }

const char* radioRoot() {
	if (!s_ready) return nullptr;
	static char root[128];
	char path[160];
	snprintf(root, sizeof root, "%s/audio/streams", wiiu::kGameRoot);
	snprintf(path, sizeof path, "%s/ch.dsst", root);
	FILE* f = fopen(path, "rb");
	if (!f) return nullptr;
	fclose(f);
	return root;
}

long readText(const char* path, char* buf, size_t cap) {
	char full[256];
	snprintf(full, sizeof full, "game:/%s", path);
	FILE* f = fopen(full, "rb");
	if (!f) return -1;
	size_t n = fread(buf, 1, cap - 1, f);
	buf[n] = 0;
	fclose(f);
	return (long)n;
}

}
