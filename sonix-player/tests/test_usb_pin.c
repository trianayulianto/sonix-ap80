#include "src/system/device/usb_pin.h"

#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

// Simulate the AP80's maps, not the workstation's memory or lock limits.
static unsigned available = 14000;
static bool fail_data;
static bool cached;
static bool sparse;
static int attempts, locks;
static size_t program, fonts;

FILE *__wrap_fopen(const char *path, const char *mode) {
	assert(strcmp(mode, "r") == 0);
	FILE *f = tmpfile();
	assert(f);
	if (!strcmp(path, "/proc/meminfo")) {
		fprintf(f, "MemFree: 900 kB\nMemAvailable: %u kB\n", available);
	} else {
		assert(!strcmp(path, "/proc/self/maps"));
		struct stat st;
		assert(stat(".", &st) == 0);
		unsigned a = major(st.st_dev), b = minor(st.st_dev);
		// Same device under both AP80 path aliases; READ_IMPLIES_EXEC also marks fonts executable.
		fprintf(f, "00400000-00900000 r-xp 00000000 %x:%x 1 /sonix/sonix_player\n", a, b);
		fprintf(f, "00900000-00e00000 r-xp 00500000 %x:%x 1 /sonix/sonix_player\n", a, b);
		fprintf(f, "00e00000-00e40000 rwxp 00a00000 %x:%x 1 /sonix/sonix_player\n", a, b);
		fprintf(f, "02000000-02600000 r-xp 00000000 %x:%x 2 /usr/data/mnt/sd_0/sonix/resource/fonts/default.otf\n", a, b);
		fprintf(f, "03000000-03600000 r--p 00000000 %x:%x 3 /mnt/sd_0/sonix/resource/fonts/custom/My Font.TTF\n", a, b);
		fprintf(f, "04000000-04600000 r-xp 00000000 %x:%x 4 /lib/libc.so\n", a + 1, b);
		fprintf(f, "05000000-05100000 ---p 00000000 %x:%x 1 /sonix/sonix_player\n", a, b);
	}
	rewind(f);
	return f;
}

int __wrap_mincore(void *addr, size_t len, unsigned char *vec) {
	assert((uintptr_t)addr >= 0x2000000);
	size_t pages = len / sysconf(_SC_PAGESIZE);
	for (size_t i = 0; i < pages; i++) {
		vec[i] = sparse ? i % 2 : cached;
	}
	return 0;
}

int __wrap_mlock(const void *addr, size_t len) {
	uintptr_t start = (uintptr_t)addr;
	assert(start >= 0x900000 && start < 0x4000000);
	attempts++;
	if (fail_data && start == 0xe00000) {
		errno = ENOMEM;
		return -1;
	}
	if (start >= 0x2000000) {
		assert(cached);
		if (sparse) {
			size_t page = sysconf(_SC_PAGESIZE);
			assert(len == page && (start / page) % 2);
		}
		fonts += len;
	} else {
		program += len;
	}
	locks++;
	return 0;
}

int __wrap_munlock(const void *addr, size_t len) {
	assert((uintptr_t)addr >= 0x900000 && locks > 0);
	if ((uintptr_t)addr >= 0x2000000) {
		fonts -= len;
	} else {
		program -= len;
	}
	locks--;
	return 0;
}

int main(void) {
	usb_pin_keep_code((void *)0x400000, 0x500000);
	for (int i = 0; i < 2; i++) {
		cached = i;
		assert(usb_pin_card("."));
		assert(program == 0x540000);
		assert(cached ? fonts > 0 && fonts <= 2 * 1024 * 1024 : fonts == 0);
		usb_unpin_card();
		assert(!locks && !program && !fonts);
	}

	sparse = true;
	assert(usb_pin_card("."));
	assert(fonts && locks <= 96);
	usb_unpin_card();
	assert(!locks && !program && !fonts);
	sparse = false;

	available = 4096 + 5376 + 256;
	assert(usb_pin_card("."));
	assert(fonts == 256 * 1024);
	usb_unpin_card();
	assert(!locks && !program && !fonts);

	fail_data = true;
	assert(!usb_pin_card("."));
	assert(!locks && !program && !fonts);
	fail_data = false;
	attempts = 0;
	available = 6000; // enough to fit the program, but not the kernel reserve
	assert(!usb_pin_card("."));
	available = 0;
	assert(!usb_pin_card("."));
	assert(!attempts);
	puts("usb_pin: OK");
}
