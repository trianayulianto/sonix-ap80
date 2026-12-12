#define _GNU_SOURCE 1 // strcasestr
#include "gbdb.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

// Where ROMs are looked for: the WHOLE card, every folder (see walk_dir).
// Games/GB and Games/GBC are not required, so a ROM copied anywhere is found,
// but a file in a folder called GBC still counts as a colour title.
#define DIR_GBC_NAME "GBC"

// How deep the walk goes. Music libraries are Artist/Album/CD deep; eight is
// well past any real collection and stops a symlink loop.
#define WALK_MAX_DEPTH 8

// Where what a game produces ends up: battery-backed RAM (.sav) and save
// states (.state1). One directory for all of them, beside the ROMs rather than
// inside their folders, so saves can be copied off in one go and the same
// cartridge present in both GB and GBC does not collide on a file name.
#define DIR_SAVES "Games/Saves"

#define CACHE_DIR ".local/gearboy-cache"
#define CACHE_FILE "index.tsv"

// A Game Boy cartridge is between 32 KB and 8 MB. Anything outside that is not
// a ROM, and it is worth finding out before reading the whole file for its CRC.
#define ROM_MIN_SIZE (32 * 1024)
#define ROM_MAX_SIZE (8 * 1024 * 1024)

// Read size while computing the CRC. 32 KB is large enough to avoid constant
// syscalls and small enough not to matter on a 64 MB device (it is heap
// allocated in any case).
#define CRC_CHUNK (32 * 1024)

static char root_path[GBROM_PATH_MAX];
static pthread_mutex_t root_lock = PTHREAD_MUTEX_INITIALIZER;

void gbdb_set_root(const char *sd_root) {
	pthread_mutex_lock(&root_lock);
	snprintf(root_path, sizeof(root_path), "%s", sd_root ? sd_root : "");
	pthread_mutex_unlock(&root_lock);
}

// The boot ROMs found by the last scan; "" when none.
static char bios_dmg[GBROM_PATH_MAX];
static char bios_cgb[GBROM_PATH_MAX];

// See gbdb.h.
void gbdb_bios_paths(char *dmg, char *cgb, size_t size) {
	pthread_mutex_lock(&root_lock);
	snprintf(dmg, size, "%s", bios_dmg);
	snprintf(cgb, size, "%s", bios_cgb);
	pthread_mutex_unlock(&root_lock);
}

const char *gbdb_saves_dir(void) {
	// Deliberately wider than a root path: the root may itself be as long as a
	// full path, and "/Games/Saves" still has to fit after it.
	static char path[GBROM_PATH_MAX + 32];
	pthread_mutex_lock(&root_lock);
	if (root_path[0]) {
		snprintf(path, sizeof(path), "%s/%s", root_path, DIR_SAVES);
	} else {
		path[0] = '\0';
	}
	pthread_mutex_unlock(&root_lock);
	return path;
}

static bool card_root(char *out, size_t size) {
	pthread_mutex_lock(&root_lock);
	bool have = root_path[0] != '\0';
	if (have) {
		snprintf(out, size, "%s", root_path);
	}
	pthread_mutex_unlock(&root_lock);
	return have;
}

// ---------------------------------------------------------------------------
// CRC32
// ---------------------------------------------------------------------------
//
// The PKZIP/PNG variant, reflected polynomial 0xEDB88320, which is what the
// clrmamepro databases carry. The table is built once on first use: one
// kilobyte, against sixteen shift steps per byte without it.

static uint32_t crc_table[256];
static bool crc_table_ready;
static pthread_once_t crc_once = PTHREAD_ONCE_INIT;

static void crc_build_table(void) {
	for (uint32_t i = 0; i < 256; i++) {
		uint32_t c = i;
		for (int k = 0; k < 8; k++) {
			c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
		}
		crc_table[i] = c;
	}
	crc_table_ready = true;
}

static uint32_t crc_update(uint32_t crc, const uint8_t *data, size_t len) {
	crc = ~crc;
	for (size_t i = 0; i < len; i++) {
		crc = crc_table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
	}
	return ~crc;
}

uint32_t gbdb_crc32_file(const char *path) {
	pthread_once(&crc_once, crc_build_table);
	if (!crc_table_ready) {
		return 0;
	}

	FILE *f = fopen(path, "rb");
	if (!f) {
		return 0;
	}

	uint8_t *buf = malloc(CRC_CHUNK);
	if (!buf) {
		fclose(f);
		return 0;
	}

	uint32_t crc = 0;
	size_t got;
	while ((got = fread(buf, 1, CRC_CHUNK, f)) > 0) {
		crc = crc_update(crc, buf, got);
	}

	free(buf);
	fclose(f);
	return crc;
}

// ---------------------------------------------------------------------------
// The cache
// ---------------------------------------------------------------------------
//
// One file, one line per ROM, tab-separated fields:
//
//     crc <TAB> size <TAB> mtime <TAB> path <TAB> name
//
// Path and name come last because they are the only two that can contain
// spaces; tabs separate them either way, but this keeps the file readable by
// eye when something is wrong. Size and mtime are the proof that the line still
// describes the file on disk: if either differs, that ROM is read again.

typedef struct {
	uint32_t crc;
	long long size;
	long long mtime;
	char path[GBROM_PATH_MAX];
	char name[GBROM_NAME_MAX];
} cache_entry_t;

typedef struct {
	cache_entry_t *items;
	int count;
	int cap;
} cache_t;

static void cache_free(cache_t *c) {
	free(c->items);
	c->items = NULL;
	c->count = c->cap = 0;
}

static bool cache_push(cache_t *c, const cache_entry_t *e) {
	if (c->count == c->cap) {
		int cap = c->cap ? c->cap * 2 : 32;
		cache_entry_t *grown = realloc(c->items, (size_t)cap * sizeof(*grown));
		if (!grown) {
			return false;
		}
		c->items = grown;
		c->cap = cap;
	}
	c->items[c->count++] = *e;
	return true;
}

// Working paths are deliberately wider than a ROM path: a root already as long
// as GBROM_PATH_MAX gets a subdirectory and a file name appended, which a
// same-sized buffer could not hold. gcc warns about it, correctly.
#define WORK_PATH_MAX (GBROM_PATH_MAX + 64)

static void cache_path(char *out, size_t size, const char *root) {
	snprintf(out, size, "%s/%s/%s", root, CACHE_DIR, CACHE_FILE);
}

static void cache_load(cache_t *c, const char *root) {
	char path[WORK_PATH_MAX];
	cache_path(path, sizeof(path), root);

	FILE *f = fopen(path, "r");
	if (!f) {
		return;
	}

	// Twice GBROM_PATH_MAX plus a name covers any line cache_save() can have
	// written; a longer line did not come from here.
	char line[GBROM_PATH_MAX * 2 + GBROM_NAME_MAX];
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = '\0';
		if (!line[0]) {
			continue;
		}

		// Five fields, split by hand rather than with strtok_r: strtok_r
		// collapses an empty field (a name that was never resolved) instead of
		// keeping it, which would shift every following field.
		char *field[5];
		int n = 0;
		char *p = line;
		while (n < 5) {
			field[n++] = p;
			char *tab = strchr(p, '\t');
			if (!tab) {
				break;
			}
			*tab = '\0';
			p = tab + 1;
		}
		if (n < 5) {
			continue;
		}

		cache_entry_t e;
		memset(&e, 0, sizeof(e));
		e.crc = (uint32_t)strtoul(field[0], NULL, 16);
		e.size = strtoll(field[1], NULL, 10);
		e.mtime = strtoll(field[2], NULL, 10);
		snprintf(e.path, sizeof(e.path), "%s", field[3]);
		snprintf(e.name, sizeof(e.name), "%s", field[4]);

		if (e.path[0]) {
			cache_push(c, &e);
		}
	}

	fclose(f);
}

// mkdir -p for the two levels needed: .local almost always exists already (the
// log lives there), gearboy-cache almost never does on the first run.
static void ensure_cache_dir(const char *root) {
	char path[WORK_PATH_MAX];
	snprintf(path, sizeof(path), "%s/.local", root);
	mkdir(path, 0777);
	snprintf(path, sizeof(path), "%s/%s", root, CACHE_DIR);
	mkdir(path, 0777);
}

// Written to a temporary file and renamed, never written in place: if power is
// lost halfway through -- which happens on a battery device that shuts itself
// down -- the old file survives intact instead of becoming half a new one.
static void cache_save(const cache_t *c, const char *root) {
	ensure_cache_dir(root);

	char path[WORK_PATH_MAX];
	char tmp[WORK_PATH_MAX + 8];
	cache_path(path, sizeof(path), root);
	snprintf(tmp, sizeof(tmp), "%s.new", path);

	FILE *f = fopen(tmp, "w");
	if (!f) {
		fprintf(stderr, "gbdb: the cache cannot be written (%s): %s\n", tmp, strerror(errno));
		return;
	}

	for (int i = 0; i < c->count; i++) {
		const cache_entry_t *e = &c->items[i];
		fprintf(f, "%08X\t%lld\t%lld\t%s\t%s\n", e->crc, e->size, e->mtime, e->path, e->name);
	}

	fflush(f);
	fclose(f);

	if (rename(tmp, path) != 0) {
		fprintf(stderr, "gbdb: the cache cannot be renamed: %s\n", strerror(errno));
		remove(tmp);
	}
}

static const cache_entry_t *cache_find(const cache_t *c, const char *path, long long size, long long mtime) {
	for (int i = 0; i < c->count; i++) {
		const cache_entry_t *e = &c->items[i];
		if (e->size == size && e->mtime == mtime && strcmp(e->path, path) == 0) {
			return e;
		}
	}
	return NULL;
}

// ---------------------------------------------------------------------------
// The databases
// ---------------------------------------------------------------------------
//
// clrmamepro format. Only two lines per game matter:
//
//     game (
//         name "007 - The World Is Not Enough (USA, Europe)"
//         ...
//         rom ( name "....gbc" size 2097152 crc E038E666 md5 ... )
//     )
//
// No index is built. The two files together are about a megabyte and nearly
// five thousand games, and holding that in memory to resolve three names is the
// most expensive option on a 64 MB device. Instead the list of missing CRCs is
// collected first, then the files are read once looking for exactly those: one
// pass per scan rather than one per ROM, and later scans make no pass at all
// because the cache answers on its own.

typedef struct {
	uint32_t crc;
	char name[GBROM_NAME_MAX];
	bool found;
} wanted_t;

// Extracts the quoted value of `name "..."`. Returns false if the line is not
// a name line.
static bool parse_quoted_name(const char *line, char *out, size_t out_size) {
	const char *p = line;
	while (*p == ' ' || *p == '\t') {
		p++;
	}
	if (strncmp(p, "name ", 5) != 0) {
		return false;
	}
	p = strchr(p, '"');
	if (!p) {
		return false;
	}
	p++;

	const char *end = strrchr(p, '"');
	if (!end || end <= p) {
		return false;
	}

	size_t len = (size_t)(end - p);
	if (len >= out_size) {
		len = out_size - 1;
	}
	memcpy(out, p, len);
	out[len] = '\0';
	return true;
}

// One pass over a .dat, filling in the names of the CRCs being looked for.
static void scan_dat(const char *dat_path, wanted_t *wanted, int wanted_count) {
	FILE *f = fopen(dat_path, "r");
	if (!f) {
		return;
	}

	char line[1024];
	char game_name[GBROM_NAME_MAX] = "";

	while (fgets(line, sizeof(line), f)) {
		// The game's name line always precedes its rom() line, so remembering
		// the last one seen is enough. The `rom ( name "..." ` line also holds
		// a `name`, but it starts with "rom", so parse_quoted_name rejects it.
		if (parse_quoted_name(line, game_name, sizeof(game_name))) {
			continue;
		}

		const char *crc_at = strstr(line, " crc ");
		if (!crc_at || !game_name[0]) {
			continue;
		}

		uint32_t crc = (uint32_t)strtoul(crc_at + 5, NULL, 16);
		for (int i = 0; i < wanted_count; i++) {
			if (!wanted[i].found && wanted[i].crc == crc) {
				snprintf(wanted[i].name, sizeof(wanted[i].name), "%s", game_name);
				wanted[i].found = true;
			}
		}
	}

	fclose(f);
}

static void resolve_names(wanted_t *wanted, int count) {
	if (count <= 0) {
		return;
	}

	const char *dir = getenv("SONIX_GBDB_DIR");
	if (!dir || !dir[0]) {
		dir = GBDB_DIR;
	}

	// Both spellings, hyphenated and not: collections ship the files under
	// either. A name that is not there costs one failed open.
	static const char *const NAMES[] = {"GB-Database.dat", "GBDatabase.dat", "GBC-Database.dat", "GBCDatabase.dat"};

	char path[WORK_PATH_MAX];
	for (size_t i = 0; i < sizeof(NAMES) / sizeof(NAMES[0]); i++) {
		snprintf(path, sizeof(path), "%s/%s", dir, NAMES[i]);
		scan_dat(path, wanted, count);
	}
}

// ---------------------------------------------------------------------------
// Fallback name
// ---------------------------------------------------------------------------

// Built from the file name when the database knows nothing: extension dropped,
// underscores and dots turned back into spaces. `pkmn_red-uv.gb` becomes
// `pkmn red-uv`. Not the real title, only something readable.
static void name_from_file(const char *file, char *out, size_t out_size) {
	snprintf(out, out_size, "%s", file);

	char *dot = strrchr(out, '.');
	if (dot && dot != out) {
		*dot = '\0';
	}

	for (char *p = out; *p; p++) {
		if (*p == '_' || *p == '.') {
			*p = ' ';
		}
	}
}

// ---------------------------------------------------------------------------
// The scan
// ---------------------------------------------------------------------------

static bool has_ext(const char *name, const char *ext) {
	size_t n = strlen(name), e = strlen(ext);
	if (n <= e) {
		return false;
	}
	return strcasecmp(name + n - e, ext) == 0;
}

typedef struct {
	gbrom_t *items;
	int count;
	int cap;
} romlist_t;

static bool romlist_push(romlist_t *l, const gbrom_t *r) {
	if (l->count == l->cap) {
		int cap = l->cap ? l->cap * 2 : 32;
		gbrom_t *grown = realloc(l->items, (size_t)cap * sizeof(*grown));
		if (!grown) {
			return false;
		}
		l->items = grown;
		l->cap = cap;
	}
	l->items[l->count++] = *r;
	return true;
}

// The boot ROM file names in circulation. The size settles it: the Game Boy's
// is exactly 256 bytes, the Color's 2304 (2048 in some dumps without the
// unused hole).
static const char *const BIOS_DMG_NAMES[] = {"dmg_boot.bin", "dmg_rom.bin", "dmg0_rom.bin", "dmg0_boot.bin",
											 "gb_bios.bin", "dmg_bios.bin", "bios.gb", "gb_boot.bin"};
static const char *const BIOS_CGB_NAMES[] = {"cgb_boot.bin", "cgb_rom.bin", "cgb0_boot.bin", "gbc_bios.bin",
											 "cgb_bios.bin", "bios.gbc", "gbc_boot.bin", "cgb_agb_boot.bin"};

static bool name_in(const char *name, const char *const *list, size_t n) {
	for (size_t i = 0; i < n; i++) {
		if (strcasecmp(name, list[i]) == 0) {
			return true;
		}
	}
	return false;
}

// Colour or not, from the file itself. The cartridge header's CGB flag (0x143)
// is 0x80 for "colour, also runs on the original" and 0xC0 for "colour only".
static bool rom_header_is_color(const char *path) {
	FILE *f = fopen(path, "rb");
	if (!f) {
		return false;
	}
	unsigned char flag = 0;
	bool ok = fseek(f, 0x143, SEEK_SET) == 0 && fread(&flag, 1, 1, f) == 1;
	fclose(f);
	return ok && (flag & 0x80);
}

// A zip counts when its first entry is a .gb or .gbc (the core unpacks it,
// see Cartridge.cpp). Read from the first local file header: name length at
// offset 26, the name at 30. Any other zip on the card is left alone.
static bool zip_rom_entry(const char *path, bool *color) {
	FILE *f = fopen(path, "rb");
	if (!f) {
		return false;
	}
	unsigned char h[30 + 256];
	size_t got = fread(h, 1, sizeof(h), f);
	fclose(f);
	if (got < 30 || h[0] != 'P' || h[1] != 'K' || h[2] != 3 || h[3] != 4) {
		return false;
	}
	size_t len = (size_t)h[26] | ((size_t)h[27] << 8);
	if (len == 0 || len > 255 || 30 + len > got) {
		return false;
	}
	char name[256];
	memcpy(name, h + 30, len);
	name[len] = '\0';
	bool gbc = has_ext(name, ".gbc");
	if (!gbc && !has_ext(name, ".gb")) {
		return false;
	}
	*color = gbc;
	return true;
}

// Folders that never hold games and can be large: the system's, Rockbox's and
// Sonix's own. Names starting with a dot are skipped as well.
static bool skip_dir(const char *name) {
	static const char *const SKIP[] = {"System Volume Information", "$RECYCLE.BIN", "LOST.DIR", "sonix"};
	return name_in(name, SKIP, sizeof(SKIP) / sizeof(SKIP[0]));
}

typedef struct {
	romlist_t *list;
	char dmg[GBROM_PATH_MAX];
	char cgb[GBROM_PATH_MAX];
	int dirs;
} walk_t;

static void consider_file(walk_t *w, const char *path, const char *name, bool in_gbc_dir) {
	bool gb = has_ext(name, ".gb");
	bool gbc = has_ext(name, ".gbc");
	bool zip = has_ext(name, ".zip");
	bool bin = has_ext(name, ".bin");
	if (!gb && !gbc && !zip && !bin) {
		return;
	}

	struct stat st;
	if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
		return;
	}

	// Boot ROMs first: bios.gb would otherwise be taken for a game (it is far
	// too small anyway, but say what it is). The first one found is kept, and
	// one in a folder called Bios wins over any other.
	bool is_dmg = name_in(name, BIOS_DMG_NAMES, sizeof(BIOS_DMG_NAMES) / sizeof(BIOS_DMG_NAMES[0]));
	bool is_cgb = name_in(name, BIOS_CGB_NAMES, sizeof(BIOS_CGB_NAMES) / sizeof(BIOS_CGB_NAMES[0]));
	if (is_dmg && st.st_size == 256) {
		if (!w->dmg[0] || strcasestr(path, "/bios/")) {
			snprintf(w->dmg, sizeof(w->dmg), "%s", path);
		}
		return;
	}
	if (is_cgb && (st.st_size == 2304 || st.st_size == 2048)) {
		if (!w->cgb[0] || strcasestr(path, "/bios/")) {
			snprintf(w->cgb, sizeof(w->cgb), "%s", path);
		}
		return;
	}
	if (bin) {
		return;
	}

	gbrom_t r;
	memset(&r, 0, sizeof(r));
	snprintf(r.path, sizeof(r.path), "%s", path);
	snprintf(r.file, sizeof(r.file), "%.*s", (int)sizeof(r.file) - 1, name);

	if (zip) {
		// A compressed cartridge is smaller than its 32 KB minimum.
		bool zcolor = false;
		if (st.st_size < 64 || st.st_size > ROM_MAX_SIZE || !zip_rom_entry(path, &zcolor)) {
			return;
		}
		r.color = zcolor || in_gbc_dir;
	} else {
		// Reject an impossible size now, before reading eight megabytes only
		// to discover the file was never a cartridge.
		if (st.st_size < ROM_MIN_SIZE || st.st_size > ROM_MAX_SIZE) {
			return;
		}
		r.color = gbc || in_gbc_dir || rom_header_is_color(path);
	}

	romlist_push(w->list, &r);
}

static void walk_dir(walk_t *w, const char *dir, int depth, bool in_gbc_dir) {
	if (depth > WALK_MAX_DEPTH) {
		return;
	}
	DIR *d = opendir(dir);
	if (!d) {
		return;
	}
	w->dirs++;

	struct dirent *de;
	while ((de = readdir(d)) != NULL) {
		if (de->d_name[0] == '.') {
			continue;
		}
		char path[GBROM_PATH_MAX];
		int n = snprintf(path, sizeof(path), "%s/%s", dir, de->d_name);
		if (n < 0 || n >= (int)sizeof(path)) {
			continue; // a path longer than this is not a ROM worth keeping
		}

		bool is_dir;
		if (de->d_type == DT_DIR) {
			is_dir = true;
		} else if (de->d_type == DT_REG) {
			is_dir = false;
		} else {
			struct stat st;
			if (stat(path, &st) != 0) {
				continue;
			}
			is_dir = S_ISDIR(st.st_mode);
		}

		if (is_dir) {
			if (skip_dir(de->d_name)) {
				continue;
			}
			walk_dir(w, path, depth + 1, in_gbc_dir || strcasecmp(de->d_name, DIR_GBC_NAME) == 0);
		} else {
			consider_file(w, path, de->d_name, in_gbc_dir);
		}
	}

	closedir(d);
}

// ---------------------------------------------------------------------------
// The list from the last search
// ---------------------------------------------------------------------------
//
// The walk above reads every folder on the card, which on a full card takes
// seconds. Its result is kept in list.tsv beside the CRC cache, and the page
// shows that until the user asks for a new search or the Games folder changes.
//
//     #games <TAB> stamp
//     #bios <TAB> dmg path <TAB> cgb path
//     colour <TAB> crc <TAB> from_db <TAB> path <TAB> file <TAB> name

#define LIST_FILE "list.tsv"

// FNV-1a over a string, folded into `h`.
static uint64_t fnv_str(uint64_t h, const char *s) {
	for (; *s; s++) {
		h ^= (uint8_t)tolower((unsigned char)*s);
		h *= 1099511628211ULL;
	}
	return h;
}

static uint64_t fnv_num(uint64_t h, long long v) {
	char buf[32];
	snprintf(buf, sizeof(buf), "%lld;", v);
	return fnv_str(h, buf);
}

// What the Games folder looks like: its own entries and those of every folder
// directly in it (Games/GB, Games/GBC, ...), told by their modification times,
// which change when a file is copied in or deleted. Games/Saves is left out, as
// playing writes there. 0 when the card has no Games folder.
static uint64_t games_stamp(const char *root) {
	DIR *d = opendir(root);
	if (!d) {
		return 0;
	}
	char games[GBROM_PATH_MAX] = "";
	struct dirent *de;
	while ((de = readdir(d)) != NULL) {
		if (strcasecmp(de->d_name, "Games") == 0) {
			snprintf(games, sizeof(games), "%s/%s", root, de->d_name);
			break;
		}
	}
	closedir(d);
	struct stat st;
	if (!games[0] || stat(games, &st) != 0 || !S_ISDIR(st.st_mode)) {
		return 0;
	}
	uint64_t h = fnv_num(1469598103934665603ULL, (long long)st.st_mtime);
	d = opendir(games);
	if (!d) {
		return h;
	}
	while ((de = readdir(d)) != NULL) {
		if (de->d_name[0] == '.' || strcasecmp(de->d_name, "Saves") == 0) {
			continue;
		}
		char path[WORK_PATH_MAX];
		if (snprintf(path, sizeof(path), "%s/%s", games, de->d_name) >= (int)sizeof(path)) {
			continue;
		}
		if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
			h ^= fnv_num(fnv_str(1469598103934665603ULL, de->d_name), (long long)st.st_mtime);
		}
	}
	closedir(d);
	return h ? h : 1;
}

static void list_path(char *out, size_t size, const char *root) {
	snprintf(out, size, "%s/%s/%s", root, CACHE_DIR, LIST_FILE);
}

static void list_save(const gbrom_t *items, int count, const char *root, const char *dmg, const char *cgb) {
	ensure_cache_dir(root);
	char path[WORK_PATH_MAX];
	char tmp[WORK_PATH_MAX + 8];
	list_path(path, sizeof(path), root);
	snprintf(tmp, sizeof(tmp), "%s.new", path);
	FILE *f = fopen(tmp, "w");
	if (!f) {
		fprintf(stderr, "gbdb: the game list cannot be written (%s): %s\n", tmp, strerror(errno));
		return;
	}
	fprintf(f, "#games\t%016llx\n", (unsigned long long)games_stamp(root));
	fprintf(f, "#bios\t%s\t%s\n", dmg, cgb);
	for (int i = 0; i < count; i++) {
		const gbrom_t *r = &items[i];
		fprintf(f, "%d\t%08X\t%d\t%s\t%s\t%s\n", r->color ? 1 : 0, r->crc, r->from_db ? 1 : 0, r->path, r->file,
				r->name);
	}
	bool ok = fflush(f) == 0;
	ok = fclose(f) == 0 && ok;
	if (!ok || rename(tmp, path) != 0) {
		fprintf(stderr, "gbdb: the game list cannot be saved\n");
		remove(tmp);
	}
}

// Splits `line` at tabs in place, keeping empty fields. Returns how many.
static int split_tabs(char *line, char **field, int max) {
	int n = 0;
	char *p = line;
	while (n < max) {
		field[n++] = p;
		char *tab = strchr(p, '\t');
		if (!tab) {
			break;
		}
		*tab = '\0';
		p = tab + 1;
	}
	return n;
}

int gbdb_saved_list(gbrom_t **out) {
	*out = NULL;
	char root[GBROM_PATH_MAX];
	if (!card_root(root, sizeof(root))) {
		return -1;
	}
	char path[WORK_PATH_MAX];
	list_path(path, sizeof(path), root);
	FILE *f = fopen(path, "r");
	if (!f) {
		return -1;
	}

	romlist_t list = {0};
	char dmg[GBROM_PATH_MAX] = "", cgb[GBROM_PATH_MAX] = "";
	bool stamp_ok = false, gone = false;
	char line[GBROM_PATH_MAX * 2 + GBROM_NAME_MAX * 2 + 64];
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = '\0';
		char *field[6];
		int n = split_tabs(line, field, 6);
		if (strcmp(field[0], "#games") == 0 && n >= 2) {
			stamp_ok = strtoull(field[1], NULL, 16) == (unsigned long long)games_stamp(root);
			if (!stamp_ok) {
				break;
			}
			continue;
		}
		if (strcmp(field[0], "#bios") == 0 && n >= 3) {
			snprintf(dmg, sizeof(dmg), "%s", field[1]);
			snprintf(cgb, sizeof(cgb), "%s", field[2]);
			continue;
		}
		if (n < 6 || !field[3][0]) {
			continue;
		}
		// A game deleted since is left out, not shown and failing on a tap.
		if (access(field[3], R_OK) != 0) {
			gone = true;
			continue;
		}
		gbrom_t r;
		memset(&r, 0, sizeof(r));
		r.color = field[0][0] == '1';
		r.crc = (uint32_t)strtoul(field[1], NULL, 16);
		r.from_db = field[2][0] == '1';
		snprintf(r.path, sizeof(r.path), "%s", field[3]);
		snprintf(r.file, sizeof(r.file), "%s", field[4]);
		snprintf(r.name, sizeof(r.name), "%s", field[5]);
		if (!romlist_push(&list, &r)) {
			break;
		}
	}
	fclose(f);

	if (!stamp_ok) {
		free(list.items);
		fprintf(stderr, "gbdb: the Games folder changed since the last search\n");
		return -1;
	}
	if (dmg[0] && access(dmg, R_OK) != 0) {
		dmg[0] = '\0';
	}
	if (cgb[0] && access(cgb, R_OK) != 0) {
		cgb[0] = '\0';
	}
	pthread_mutex_lock(&root_lock);
	snprintf(bios_dmg, sizeof(bios_dmg), "%s", dmg);
	snprintf(bios_cgb, sizeof(bios_cgb), "%s", cgb);
	pthread_mutex_unlock(&root_lock);
	if (gone) {
		list_save(list.items, list.count, root, dmg, cgb);
	}
	fprintf(stderr, "gbdb: %d ROM from the saved list\n", list.count);
	*out = list.items;
	return list.count;
}

static int compare_by_name(const void *a, const void *b) {
	const gbrom_t *x = a, *y = b;
	int c = strcasecmp(x->name, y->name);
	return c ? c : strcmp(x->path, y->path);
}

int gbdb_scan(gbrom_t **out, bool (*progress)(int done, int total, void *user), void *user) {
	if (out) {
		*out = NULL;
	}

	char root[GBROM_PATH_MAX];
	if (!card_root(root, sizeof(root))) {
		return -1;
	}

	romlist_t list = {0};
	walk_t walk;
	memset(&walk, 0, sizeof(walk));
	walk.list = &list;
	walk_dir(&walk, root, 0, false);

	pthread_mutex_lock(&root_lock);
	snprintf(bios_dmg, sizeof(bios_dmg), "%s", walk.dmg);
	snprintf(bios_cgb, sizeof(bios_cgb), "%s", walk.cgb);
	pthread_mutex_unlock(&root_lock);

	// Logged on every scan, not only on failure: "nothing found" and "looking
	// in the wrong place" are the same empty screen, and without this line they
	// can only be told apart by guessing.
	fprintf(stderr, "gbdb: %s, %d folders -> %d ROM; boot rom dmg '%s' cgb '%s'\n", root, walk.dirs, list.count,
			walk.dmg, walk.cgb);

	if (list.count == 0) {
		list_save(NULL, 0, root, walk.dmg, walk.cgb);
		free(list.items);
		return 0;
	}

	cache_t cache = {0};
	cache_load(&cache, root);

	// First pass: entries answered by the cache are done; the rest are read
	// through to compute their CRC. This is the only expensive part, and the
	// one `progress` reports on.
	wanted_t *wanted = calloc((size_t)list.count, sizeof(*wanted));
	int wanted_count = 0;
	bool stopped = false;

	for (int i = 0; i < list.count; i++) {
		gbrom_t *r = &list.items[i];

		struct stat st;
		if (stat(r->path, &st) != 0) {
			continue;
		}

		const cache_entry_t *hit = cache_find(&cache, r->path, (long long)st.st_size, (long long)st.st_mtime);
		if (hit) {
			r->crc = hit->crc;
			if (hit->name[0]) {
				snprintf(r->name, sizeof(r->name), "%s", hit->name);
				r->from_db = true;
			}
			continue;
		}

		if (progress && !progress(i, list.count, user)) {
			stopped = true;
			break;
		}

		r->crc = gbdb_crc32_file(r->path);
		if (r->crc && wanted) {
			wanted[wanted_count].crc = r->crc;
			wanted_count++;
		}
	}

	// Second pass: one sweep of the two databases for all new CRCs together.
	// With none of them -- the normal case from the second launch on -- the
	// database files are not even opened.
	if (wanted && wanted_count > 0) {
		resolve_names(wanted, wanted_count);

		for (int i = 0; i < list.count; i++) {
			gbrom_t *r = &list.items[i];
			if (r->from_db || !r->crc) {
				continue;
			}
			for (int w = 0; w < wanted_count; w++) {
				if (wanted[w].found && wanted[w].crc == r->crc) {
					snprintf(r->name, sizeof(r->name), "%s", wanted[w].name);
					r->from_db = true;
					break;
				}
			}
		}
	}
	free(wanted);

	// Anything still unnamed is not in the databases and falls back to its file
	// name. This also covers ROMs skipped by an interrupted scan: better listed
	// under a file name than missing.
	for (int i = 0; i < list.count; i++) {
		if (!list.items[i].name[0]) {
			name_from_file(list.items[i].file, list.items[i].name, sizeof(list.items[i].name));
		}
	}

	// The cache is rewritten from the fresh list rather than patched into the
	// old one, so lines for deleted ROMs disappear instead of lingering
	// forever. ROMs skipped by an interruption have no CRC and are not written,
	// so the next scan picks them up.
	{
		cache_t fresh = {0};
		for (int i = 0; i < list.count; i++) {
			const gbrom_t *r = &list.items[i];
			if (!r->crc) {
				continue;
			}
			struct stat st;
			if (stat(r->path, &st) != 0) {
				continue;
			}
			cache_entry_t e;
			memset(&e, 0, sizeof(e));
			e.crc = r->crc;
			e.size = (long long)st.st_size;
			e.mtime = (long long)st.st_mtime;
			snprintf(e.path, sizeof(e.path), "%s", r->path);
			snprintf(e.name, sizeof(e.name), "%s", r->from_db ? r->name : "");
			cache_push(&fresh, &e);
		}
		cache_save(&fresh, root);
		cache_free(&fresh);
	}

	cache_free(&cache);

	qsort(list.items, (size_t)list.count, sizeof(gbrom_t), compare_by_name);
	if (!stopped) {
		list_save(list.items, list.count, root, walk.dmg, walk.cgb);
	}

	if (progress && !stopped) {
		progress(list.count, list.count, user);
	}

	if (out) {
		*out = list.items;
	} else {
		free(list.items);
	}
	return list.count;
}
