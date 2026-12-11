// Checks how multi-disc album names and disc folders are recognised.
#include "src/system/library/discname.h"

#include <stdio.h>
#include <string.h>

static int failures;

static void name(const char *album, const char *want, int want_disc) {
	char out[256];
	int disc = discname_strip(album, out, sizeof(out));
	if (disc != want_disc || strcmp(out, want) != 0) {
		printf("FAIL %s -> [%s] %d, want [%s] %d\n", album, out, disc, want, want_disc);
		failures++;
	}
}

static void folder(const char *path, int want_disc, const char *want_record) {
	size_t len = 0;
	int disc = discname_path(path, &len);
	if (disc != want_disc || len != strlen(want_record) || strncmp(path, want_record, len) != 0) {
		printf("FAIL %s -> %d [%.*s]\n", path, disc, (int)len, path);
		failures++;
	}
}

int main(void) {
	name("Hammersmith Odeon (CD1)", "Hammersmith Odeon", 1);
	name("Hammersmith Odeon (CD2)", "Hammersmith Odeon", 2);
	name("The Wall [Disc 2]", "The Wall", 2);
	name("Live - CD 3", "Live", 3);
	name("Live CD02", "Live", 2);
	name("Live, Disc 1 of 2", "Live", 1);
	name("Live (Disc 2/3)", "Live", 2);
	name("Live (Disque 2)", "Live", 2);
	name("CD 1", "CD 1", 0);
	name("Best of Disco 2", "Best of Disco 2", 0);
	name("Album (Remastered)", "Album (Remastered)", 0);
	name("Ten (CD Single)", "Ten (CD Single)", 0);
	name("Greatest Hits Vol. 2", "Greatest Hits Vol. 2", 0);
	name("Abcd1", "Abcd1", 0);

	folder("/mnt/sd_0/Halloween 78/CD01/01.flac", 1, "/mnt/sd_0/Halloween 78");
	folder("/mnt/sd_0/Halloween 78/Disc 2 - Bonus/01.flac", 2, "/mnt/sd_0/Halloween 78");
	folder("/mnt/sd_0/Artist/Album/01.flac", 0, "/mnt/sd_0/Artist/Album");
	folder("/mnt/sd_0/Artist/CDs/01.flac", 0, "/mnt/sd_0/Artist/CDs");

	if (failures == 0) {
		printf("disc name tests passed\n");
	}
	return failures ? 1 : 0;
}
