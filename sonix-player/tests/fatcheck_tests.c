// fatcheck on real images: made by the host's mkfs.fat / mkfs.exfat, given a
// file and some lost clusters by hand, checked and repaired, and then handed
// to the host's fsck to agree. Skipped (exit 0) when those tools are missing.

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "src/system/device/fatcheck.h"

static int failures;

#define EXPECT(cond, ...)                                                                                              \
	do {                                                                                                               \
		if (!(cond)) {                                                                                                 \
			failures++;                                                                                                \
			fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);                                                     \
			fprintf(stderr, __VA_ARGS__);                                                                              \
			fprintf(stderr, "\n");                                                                                     \
		}                                                                                                              \
	} while (0)

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }
static void put16(uint8_t *p, uint32_t v) {
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}
static void put32(uint8_t *p, uint32_t v) {
	put16(p, v);
	put16(p + 2, v >> 16);
}

static bool rw(FILE *f, void *buf, size_t n, long off, bool write) {
	if (fseek(f, off, SEEK_SET) != 0) {
		return false;
	}
	return write ? fwrite(buf, 1, n, f) == n : fread(buf, 1, n, f) == n;
}

static bool have(const char *tool) {
	char cmd[128];
	snprintf(cmd, sizeof(cmd), "command -v %s >/dev/null 2>&1 || test -x /usr/sbin/%s || test -x /sbin/%s", tool, tool, tool);
	return system(cmd) == 0;
}

static int run(const char *cmd) {
	char full[800];
	snprintf(full, sizeof(full), "PATH=\"$PATH:/usr/sbin:/sbin\" %s >/dev/null 2>&1", cmd);
	int rc = system(full);
	return WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
}

// ---------------------------------------------------------------------------
// FAT32
// ---------------------------------------------------------------------------

typedef struct {
	uint32_t reserved, fats, fat_sectors, root;
} fat32_t;

static fat32_t fat32_layout(FILE *f) {
	uint8_t boot[512];
	rw(f, boot, sizeof(boot), 0, false);
	fat32_t l = {le16(boot + 14), boot[16], le32(boot + 36), le32(boot + 44)};
	return l;
}

static void fat32_set(FILE *f, const fat32_t *l, uint32_t c, uint32_t v) {
	uint8_t e[4];
	put32(e, v);
	for (uint32_t k = 0; k < l->fats; k++) {
		rw(f, e, 4, (long)(l->reserved + k * l->fat_sectors) * 512 + (long)c * 4, true);
	}
}

static uint32_t fat32_get(FILE *f, const fat32_t *l, uint32_t copy, uint32_t c) {
	uint8_t e[4] = {0};
	rw(f, e, 4, (long)(l->reserved + copy * l->fat_sectors) * 512 + (long)c * 4, false);
	return le32(e) & 0x0FFFFFFFu;
}

// A fresh 40 MiB FAT32 volume of 512-byte clusters with KEEP.TXT on clusters
// 10-11 and three lost clusters: a chain 20 -> 21 and a lone 30.
static bool fat32_image(const char *path) {
	unlink(path);
	char cmd[700];
	snprintf(cmd, sizeof(cmd), "mkfs.fat -F 32 -s 1 -S 512 -n TEST -C %s 40960", path);
	if (run(cmd) != 0) {
		return false;
	}
	FILE *f = fopen(path, "r+b");
	if (!f) {
		return false;
	}
	fat32_t l = fat32_layout(f);
	long root_at = (long)(l.reserved + l.fats * l.fat_sectors + (l.root - 2)) * 512;
	uint8_t dir[512];
	rw(f, dir, sizeof(dir), root_at, false);
	int slot = -1;
	for (int i = 0; i < 16; i++) {
		if (dir[i * 32] == 0x00) {
			slot = i;
			break;
		}
	}
	if (slot < 0) {
		fclose(f);
		return false;
	}
	uint8_t *e = dir + slot * 32;
	memset(e, 0, 32);
	memcpy(e, "KEEP    TXT", 11);
	e[11] = 0x20;
	put16(e + 20, 0);
	put16(e + 26, 10);
	put32(e + 28, 1000);
	rw(f, dir, sizeof(dir), root_at, true);

	fat32_set(f, &l, 10, 11);
	fat32_set(f, &l, 11, 0x0FFFFFFF);
	fat32_set(f, &l, 20, 21);
	fat32_set(f, &l, 21, 0x0FFFFFFF);
	fat32_set(f, &l, 30, 0x0FFFFFFF);
	fclose(f);
	return true;
}

static void test_fat32(const char *dir) {
	char img[256];
	snprintf(img, sizeof(img), "%s/fat32.img", dir);
	EXPECT(fat32_image(img), "cannot make the FAT32 image");

	fatcheck_result_t r;
	EXPECT(fatcheck_run(img, false, false, -1, -1, &r), "FAT32 check did not run: %s", r.problem);
	EXPECT(r.status == FATCHECK_LOST && r.lost_clusters == 3 && !r.repaired, "FAT32 check: status %d, %u lost", r.status,
		   (unsigned)r.lost_clusters);
	EXPECT(r.files == 1 && r.folders == 0, "FAT32 tree: %u files, %u folders", (unsigned)r.files, (unsigned)r.folders);

	// The tree the "kernel" counted differs: nothing may be freed.
	EXPECT(fatcheck_run(img, true, false, 2, 0, &r), "FAT32 mismatch run failed");
	EXPECT(r.status == FATCHECK_MISMATCH && !r.repaired, "FAT32 mismatch: status %d", r.status);
	FILE *f = fopen(img, "rb");
	fat32_t l = fat32_layout(f);
	EXPECT(fat32_get(f, &l, 0, 20) == 21, "FAT32 mismatch freed a cluster");
	fclose(f);

	EXPECT(fatcheck_run(img, true, false, 1, 0, &r), "FAT32 repair failed: %s", r.problem);
	EXPECT(r.status == FATCHECK_LOST && r.repaired && r.lost_clusters == 3, "FAT32 repair: status %d", r.status);
	f = fopen(img, "rb");
	for (uint32_t k = 0; k < l.fats; k++) {
		EXPECT(fat32_get(f, &l, k, 20) == 0 && fat32_get(f, &l, k, 21) == 0 && fat32_get(f, &l, k, 30) == 0,
			   "FAT32 copy %u still holds lost clusters", (unsigned)k);
		EXPECT(fat32_get(f, &l, k, 10) == 11 && fat32_get(f, &l, k, 11) == 0x0FFFFFFF,
			   "FAT32 copy %u lost KEEP.TXT's chain", (unsigned)k);
	}
	fclose(f);

	EXPECT(fatcheck_run(img, false, false, -1, -1, &r) && r.status == FATCHECK_CLEAN, "FAT32 not clean after repair");
	char cmd[700];
	snprintf(cmd, sizeof(cmd), "fsck.fat -n %s", img);
	EXPECT(run(cmd) == 0, "fsck.fat disagrees with the repaired FAT32 image");
	unlink(img);
}

// ---------------------------------------------------------------------------
// exFAT
// ---------------------------------------------------------------------------

static void test_exfat(const char *dir) {
	char img[256], cmd[700];
	snprintf(img, sizeof(img), "%s/exfat.img", dir);
	unlink(img);
	snprintf(cmd, sizeof(cmd), "truncate -s 64M %s && mkfs.exfat -c 4096 %s", img, img);
	if (run(cmd) != 0) {
		fprintf(stderr, "skip: mkfs.exfat failed\n");
		return;
	}
	FILE *f = fopen(img, "r+b");
	uint8_t boot[512];
	rw(f, boot, sizeof(boot), 0, false);
	uint32_t heap = le32(boot + 88), clusters = le32(boot + 92), root = le32(boot + 96);
	uint32_t sector = 1u << boot[108], cluster = sector << boot[109];
	long heap_at = (long)heap * sector;
	uint8_t *rootdir = malloc(cluster);
	rw(f, rootdir, cluster, heap_at + (long)(root - 2) * cluster, false);
	uint32_t bitmap_first = 0;
	for (uint32_t i = 0; i < cluster; i += 32) {
		if (rootdir[i] == 0x81) {
			bitmap_first = le32(rootdir + i + 20);
			break;
		}
	}
	free(rootdir);
	EXPECT(bitmap_first >= 2, "no exFAT bitmap in the root");
	long bitmap_at = heap_at + (long)(bitmap_first - 2) * cluster;
	// Three clusters near the end marked taken with nothing owning them.
	uint32_t lost[3] = {clusters - 5, clusters - 4, clusters - 2};
	for (int i = 0; i < 3; i++) {
		uint32_t bit = lost[i];
		uint8_t byte;
		rw(f, &byte, 1, bitmap_at + bit / 8, false);
		byte |= (uint8_t)(1u << (bit % 8));
		rw(f, &byte, 1, bitmap_at + bit / 8, true);
	}
	fclose(f);

	fatcheck_result_t r;
	EXPECT(fatcheck_run(img, false, false, -1, -1, &r) && r.status == FATCHECK_LOST && r.lost_clusters == 3,
		   "exFAT check: status %d, %u lost (%s)", r.status, (unsigned)r.lost_clusters, r.problem);
	EXPECT(fatcheck_run(img, true, false, 0, 0, &r) && r.repaired, "exFAT repair: status %d (%s)", r.status, r.problem);
	EXPECT(fatcheck_run(img, false, false, -1, -1, &r) && r.status == FATCHECK_CLEAN, "exFAT not clean after repair");
	snprintf(cmd, sizeof(cmd), "fsck.exfat -n %s", img);
	EXPECT(run(cmd) == 0, "fsck.exfat disagrees with the repaired exFAT image");
	unlink(img);
}

int main(void) {
	if (!have("mkfs.fat") || !have("fsck.fat")) {
		printf("fatcheck tests skipped: no mkfs.fat / fsck.fat on this host\n");
		return 0;
	}
	char dir[] = "/tmp/fatcheck-XXXXXX";
	if (!mkdtemp(dir)) {
		perror("mkdtemp");
		return 1;
	}
	test_fat32(dir);
	if (have("mkfs.exfat") && have("fsck.exfat")) {
		test_exfat(dir);
	} else {
		printf("exFAT part skipped: no mkfs.exfat / fsck.exfat\n");
	}
	rmdir(dir);
	if (failures) {
		fprintf(stderr, "%d fatcheck failure(s)\n", failures);
		return 1;
	}
	printf("fatcheck: FAT32 and exFAT lost-cluster check, guard and repair passed.\n");
	return 0;
}
