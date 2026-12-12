#include "usb_pin.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

// The kernel can invoke the OOM killer *during* mlock, before it returns
// ENOMEM. Leave room for the gadget, the unmount helpers and the boot menu.
#define RESERVE_KB 4096
#define FONT_LIMIT_KB 2048
#define PIN_MAX 96

typedef struct {
	void *start;
	size_t len;
} region_t;

static region_t code, pinned[PIN_MAX];
static int pinned_count;

void usb_pin_keep_code(void *start, size_t len) { code = (region_t){start, len}; }

void usb_unpin_card(void) {
	while (pinned_count) {
		region_t r = pinned[--pinned_count];
		munlock(r.start, r.len);
	}
}

static bool pin(region_t r) {
	if (mlock(r.start, r.len) != 0) {
		fprintf(stderr, "usb: cannot lock %zu KB: %s\n", r.len / 1024, strerror(errno));
		return false;
	}
	pinned[pinned_count++] = r;
	return true;
}

static size_t pin_budget_kb(void) {
	FILE *f = fopen("/proc/meminfo", "r");
	if (!f) {
		return 0;
	}
	char line[128];
	size_t available = 0;
	while (fgets(line, sizeof(line), f)) {
		if (sscanf(line, "MemAvailable: %zu kB", &available) == 1) {
			break;
		}
	}
	fclose(f);
	return available > RESERVE_KB ? available - RESERVE_KB : 0;
}

// FreeType maps entire faces, including CJK ranges the UI has never touched.
// Keep only warm runs, with a hard cap even if the whole file is cached.
// Cold glyphs remain demand-paged; never replace live fonts over USB.
static size_t pin_warm_font(region_t font, size_t budget, size_t page) {
	unsigned char resident[256];
	size_t used = 0;
	for (size_t offset = 0; offset < font.len && budget >= page;) {
		char *base = (char *)font.start + offset;
		size_t pages = (font.len - offset) / page;
		if (pages > sizeof(resident)) {
			pages = sizeof(resident);
		}
		if (!pages || mincore(base, pages * page, resident) != 0) {
			break;
		}
		for (size_t i = 0; i < pages && budget >= page;) {
			if (!(resident[i] & 1)) {
				i++;
				continue;
			}
			size_t first = i;
			while (i < pages && (resident[i] & 1) && (i - first) < budget / page) {
				i++;
			}
			region_t run = {base + first * page, (i - first) * page};
			if (pinned_count == PIN_MAX || !pin(run)) {
				return used;
			}
			budget -= run.len;
			used += run.len;
		}
		offset += pages * page;
	}
	return used;
}

bool usb_pin_card(const char *mount_point) {
	usb_unpin_card();
	struct stat card;
	if (stat(mount_point, &card) != 0) {
		return false;
	}
	FILE *maps = fopen("/proc/self/maps", "r");
	if (!maps) {
		return false;
	}

	// Match the filesystem rather than the mount spelling: the AP80 can
	// report even the running binary as just /sonix/sonix_player. Collect
	// first: mlock itself can split VMAs while /proc/self/maps is being read.
	region_t regions[PIN_MAX];
	int required = 0, fonts = 0;
	size_t need = 0;
	char line[1024];
	bool ok = true;
	while (fgets(line, sizeof(line), maps)) {
		unsigned long from, to;
		unsigned maj, min;
		unsigned long long inode;
		char perms[5];
		int at = 0;
		if (sscanf(line, "%lx-%lx %4s %*s %x:%x %llu %n", &from, &to, perms, &maj, &min, &inode, &at) != 6 ||
			!inode || maj != major(card.st_dev) || min != minor(card.st_dev) || !strncmp(perms, "---", 3)) {
			continue;
		}
		// mlock doesn't stack: unlocking an overlapping range at eject
		// would also undo the startup lock that protects playback.
		if (from == (uintptr_t)code.start) {
			from += code.len;
		}
		if (to <= from) {
			continue;
		}
		if (required + fonts == PIN_MAX) {
			ok = false;
			break;
		}
		region_t r = {(void *)from, to - from};
		char *path = line + at;
		path[strcspn(path, "\n")] = '\0';
		const char *ext = strrchr(path, '.');
		if (strstr(path, "/fonts/") && ext && (!strcasecmp(ext, ".ttf") || !strcasecmp(ext, ".otf"))) {
			regions[PIN_MAX - 1 - fonts++] = r;
		} else {
			regions[required++] = r;
			need += r.len / 1024;
		}
	}
	ok = ok && !ferror(maps);
	fclose(maps);
	size_t budget = pin_budget_kb();
	if (!ok || need > budget) {
		fprintf(stderr, "usb: cannot protect card mappings (need %zu KB, budget %zu KB)\n", need, budget);
		return false;
	}
	for (int i = 0; i < required; i++) {
		if (!pin(regions[i])) {
			usb_unpin_card();
			return false;
		}
	}
	size_t spare = budget - need;
	size_t limit = (spare < FONT_LIMIT_KB ? spare : FONT_LIMIT_KB) * 1024;
	size_t warm = 0;
	long page = sysconf(_SC_PAGESIZE);
	for (int i = 0; page > 0 && i < fonts && warm < limit && pinned_count < PIN_MAX; i++) {
		warm += pin_warm_font(regions[PIN_MAX - 1 - i], limit - warm, page);
	}
	fprintf(stderr, "usb: locked %zu KB from card + %zu KB warm fonts (budget %zu KB)\n", need, warm / 1024, budget);
	return true;
}
