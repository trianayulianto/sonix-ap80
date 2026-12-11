#ifndef DISCNAME_H
#define DISCNAME_H

#include <stdbool.h>
#include <stddef.h>

// Multi-disc records, as they are commonly found on a card: each disc tagged
// as an album of its own ("Live at the Odeon (CD1)", "Live at the Odeon
// [Disc 2]", "Live at the Odeon - CD 3") or ripped into subfolders named
// CD01, CD02, "Disc 1", ... The library files these as one album: the name
// with the disc part taken off, and the disc number from that part (or the
// subfolder) when the file has no disc tag of its own.

// The album name without a trailing disc part, into `out`. Returns the disc
// number the part named (1-999), or 0 when the name has none -- then `out` is
// the name unchanged. A name that is nothing but a disc part ("CD 1") is kept
// as it is.
int discname_strip(const char *album, char *out, size_t size);

// The disc number of a folder named like a disc of its parent: "CD1", "CD 02",
// "Disc 3", "disk_1", "CD2 - Bonus". 0 for any other name.
int discname_folder_number(const char *name, size_t len);

// The disc folder holding the file at `path`, when its folder is one:
// fills the length of the parent folder (the record's own folder) into
// *record_len and returns the disc number. Returns 0, with *record_len the
// length of the file's own folder, when it is not.
int discname_path(const char *path, size_t *record_len);

#endif
