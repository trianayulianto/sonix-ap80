#include "discname.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

// The words a disc part starts with. The longer ones are only taken inside
// brackets, where nothing else is likely: "Best of Disco 2" is an album name.
static const char *const DISC_WORDS[] = {"disc", "disk", "cd"};
static const char *const DISC_WORDS_BRACKETED[] = {"disque", "disco", "disc", "disk", "cd"};

static bool is_sep(unsigned char c) { return c == ' ' || c == '.' || c == '_' || c == '-' || c == '#'; }

// A disc word at s, followed by separators and a number. Returns how many
// bytes the word and the number took, 0 when there is no such thing; the
// number goes to *disc.
static size_t disc_head(const char *s, size_t len, bool bracketed, int *disc) {
	const char *const *words = bracketed ? DISC_WORDS_BRACKETED : DISC_WORDS;
	size_t word_count = bracketed ? sizeof(DISC_WORDS_BRACKETED) / sizeof(DISC_WORDS_BRACKETED[0]) : sizeof(DISC_WORDS) / sizeof(DISC_WORDS[0]);
	size_t i = 0;
	for (size_t w = 0; w < word_count; w++) {
		size_t wl = strlen(words[w]);
		if (len >= wl && strncasecmp(s, words[w], wl) == 0) {
			i = wl;
			break;
		}
	}
	if (i == 0) {
		return 0;
	}
	while (i < len && is_sep((unsigned char)s[i])) {
		i++;
	}
	size_t digits = 0;
	int number = 0;
	while (i < len && isdigit((unsigned char)s[i]) && digits < 3) {
		number = number * 10 + (s[i] - '0');
		i++;
		digits++;
	}
	if (digits == 0 || (i < len && isdigit((unsigned char)s[i])) || number < 1 || number > 99) {
		return 0;
	}
	*disc = number;
	return i;
}

// Whether s[0..len) is a disc part and nothing else: "CD1", "Disc 2 of 3",
// "CD 02/03". Returns the disc number or 0.
static int disc_whole(const char *s, size_t len, bool bracketed) {
	while (len > 0 && s[0] == ' ') {
		s++;
		len--;
	}
	while (len > 0 && s[len - 1] == ' ') {
		len--;
	}
	int disc = 0;
	size_t i = disc_head(s, len, bracketed, &disc);
	if (i == 0) {
		return 0;
	}
	// "of 3" or "/3" after the number.
	size_t j = i;
	while (j < len && s[j] == ' ') {
		j++;
	}
	if (j < len && s[j] == '/') {
		j++;
	} else if (j + 1 < len && strncasecmp(s + j, "of", 2) == 0 && j > i) {
		j += 2;
	} else {
		j = i;
	}
	if (j != i) {
		while (j < len && s[j] == ' ') {
			j++;
		}
		size_t start = j;
		while (j < len && isdigit((unsigned char)s[j])) {
			j++;
		}
		if (j == start) {
			return 0;
		}
	}
	return j == len ? disc : 0;
}

// The separators left between the name and a disc part once it is gone,
// " - " and the like, and the UTF-8 dashes.
static size_t trim_tail(const char *s, size_t len) {
	for (;;) {
		if (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '-' || s[len - 1] == '_' || s[len - 1] == ',' || s[len - 1] == ':' || s[len - 1] == '/')) {
			len--;
		} else if (len >= 3 && (unsigned char)s[len - 3] == 0xe2 && (unsigned char)s[len - 2] == 0x80 && ((unsigned char)s[len - 1] == 0x93 || (unsigned char)s[len - 1] == 0x94)) {
			len -= 3; // en dash, em dash
		} else {
			return len;
		}
	}
}

int discname_strip(const char *album, char *out, size_t size) {
	if (!out || size == 0) {
		return 0;
	}
	out[0] = '\0';
	if (!album) {
		return 0;
	}
	size_t len = strlen(album);
	while (len > 0 && album[len - 1] == ' ') {
		len--;
	}

	int disc = 0;
	size_t cut = 0;
	char close = len > 0 ? album[len - 1] : '\0';
	char open = close == ')' ? '(' : close == ']' ? '[' : close == '}' ? '{' : '\0';
	if (open) {
		for (size_t i = len - 1; i-- > 0;) {
			if (album[i] == open) {
				disc = disc_whole(album + i + 1, len - 2 - i, true);
				cut = i;
				break;
			}
		}
	} else {
		// A disc part after a separator: "Name CD1", "Name - Disc 2".
		for (size_t i = 1; i < len && !disc; i++) {
			unsigned char before = (unsigned char)album[i - 1];
			if ((before == ' ' || before == '-' || before == '_' || before == ',' || before == ':') && isalpha((unsigned char)album[i])) {
				disc = disc_whole(album + i, len - i, false);
				cut = i;
			}
		}
	}

	size_t keep = disc ? trim_tail(album, cut) : 0;
	if (!disc || keep == 0) {
		snprintf(out, size, "%s", album);
		return 0;
	}
	snprintf(out, size, "%.*s", (int)keep, album);
	return disc;
}

int discname_folder_number(const char *name, size_t len) {
	int disc = 0;
	size_t i = disc_head(name, len, false, &disc);
	if (i == 0) {
		return 0;
	}
	// Whatever follows has to start apart from the number: "CD2 - Bonus",
	// "Disc 1 (Live)", not "CD2x".
	if (i < len && isalnum((unsigned char)name[i])) {
		return 0;
	}
	return disc;
}

int discname_path(const char *path, size_t *record_len) {
	const char *slash = path ? strrchr(path, '/') : NULL;
	size_t folder_len = slash ? (size_t)(slash - path) : (path ? strlen(path) : 0);
	if (record_len) {
		*record_len = folder_len;
	}
	if (!slash || slash == path) {
		return 0;
	}
	const char *parent = slash;
	while (parent > path && parent[-1] != '/') {
		parent--;
	}
	if (parent - 1 <= path) {
		return 0; // no folder above it to be the record
	}
	int disc = discname_folder_number(parent, (size_t)(slash - parent));
	if (disc && record_len) {
		*record_len = (size_t)(parent - 1 - path);
	}
	return disc;
}
