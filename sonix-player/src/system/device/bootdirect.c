#include "bootdirect.h"

#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "src/system/device/sonixpkg.h"

// The boot menu as the firmware installs it. SONIX_BOOTMENU names another
// file, for the simulator.
#define BOOTMENU_PATH "/usr/bin/bootloader.rb"
#define BOOTMENU_MAX (4 * 1024 * 1024)

static bool file_path(char *out, size_t size) {
	if (!sonixpkg_active()) {
		return false;
	}
	int n = snprintf(out, size, "%s/sonix/" BOOTDIRECT_FILE, sonixpkg_root());
	return n > 0 && (size_t)n < size;
}

bool bootdirect_applies(void) { return sonixpkg_active(); }

// A boot menu that reads the file has the file's name in it. Read in small
// pieces: one 4 MB block is a lot on a player with 64 MB, and a refused
// malloc would grey the switch out for good.
static bool menu_knows_file(void) {
	const char *path = getenv("SONIX_BOOTMENU");
	if (!path || !*path) {
		path = BOOTMENU_PATH;
	}
	FILE *f = fopen(path, "rb");
	if (!f) {
		printf("bootdirect: cannot open %s (%s)\n", path, strerror(errno));
		return false;
	}
	const char *needle = "sonix/" BOOTDIRECT_FILE;
	size_t nlen = strlen(needle);
	char buf[8192 + 64];
	size_t keep = 0, total = 0;
	bool found = false;
	while (!found && total < BOOTMENU_MAX) {
		size_t got = fread(buf + keep, 1, sizeof(buf) - keep, f);
		if (got == 0) {
			break;
		}
		total += got;
		size_t len = keep + got;
		for (size_t i = 0; i + nlen <= len; i++) {
			if (buf[i] == needle[0] && memcmp(buf + i, needle, nlen) == 0) {
				found = true;
				break;
			}
		}
		// The tail goes to the front, so a name split between two reads is found.
		keep = len < nlen - 1 ? len : nlen - 1;
		memmove(buf, buf + len - keep, keep);
	}
	fclose(f);
	return found;
}

bool bootdirect_supported(void) {
	static int known = -1;
	if (known < 0) {
		known = bootdirect_applies() && menu_knows_file() ? 1 : 0;
		printf("bootdirect: boot menu %s the switch\n", known ? "reads" : "does not read");
	}
	return known == 1;
}

static char last_error[160];

const char *bootdirect_last_error(void) { return last_error; }

static void note_error(const char *what, int err) {
	snprintf(last_error, sizeof(last_error), "%s: %s", what, strerror(err));
	printf("bootdirect: %s\n", last_error);
}

bool bootdirect_enabled(void) {
	char path[600];
	return file_path(path, sizeof(path)) && access(path, F_OK) == 0;
}

bool bootdirect_set(bool on) {
	char path[600];
	last_error[0] = '\0';
	if (!file_path(path, sizeof(path))) {
		snprintf(last_error, sizeof(last_error), "Sonix is not on the card");
		return false;
	}
	if (!on) {
		if (unlink(path) == 0 || access(path, F_OK) != 0) {
			sync();
			printf("bootdirect: off, %s removed\n", path);
			return true;
		}
		int first = errno;
		// A FAT file marked read-only refuses unlink: clear the mark and try
		// again, and as the last resort move the file out of the boot menu's way.
		chmod(path, 0666);
		char aside[640];
		snprintf(aside, sizeof(aside), "%s.off", path);
		bool ok = unlink(path) == 0 || rename(path, aside) == 0 || access(path, F_OK) != 0;
	if (!ok) {
		note_error(errno == EROFS ? "card is read-only" : "cannot remove the file", errno);
	}
		printf("bootdirect: off, unlink %s failed (%s), second try %s (%s)\n", path, strerror(first),
			   ok ? "worked" : "failed", ok ? "ok" : strerror(errno));
		if (ok) {
			sync();
		}
		return ok;
	}
	FILE *f = fopen(path, "w");
	if (!f) {
		int first = errno;
		// The folder may be missing after a tidy-up of the card: make it and
		// try once more before giving up.
		char dir[600];
		snprintf(dir, sizeof(dir), "%s/sonix", sonixpkg_root());
		mkdir(dir, 0777);
		f = fopen(path, "w");
		if (!f) {
			note_error(first == EROFS || errno == EROFS ? "card is read-only" : "cannot write the file",
					   errno ? errno : first);
			return false;
		}
	}
	// The text is for whoever finds the file on the card; the boot menu only
	// looks at whether it exists.
	bool ok = fputs("Sonix starts without the boot menu while this file is here.\r\n"
					"Hold a button other than Power while the player starts to see the menu,\r\n"
					"or delete this file.\r\n",
					f) >= 0;
	ok = fclose(f) == 0 && ok;
	if (!ok) {
		note_error("cannot write the file", errno);
		unlink(path); // half a file would still count as on
	}
	if (ok) {
		sync();
	}
	printf("bootdirect: on, %s %s\n", path, ok ? "written" : "not written");
	return ok;
}
