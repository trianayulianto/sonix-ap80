// See miniz.h for what this file stands in for.

#include "miniz.h"

// The zlib CRC32, polynomial 0xEDB88320. The table is built on first use.
mz_ulong mz_crc32(mz_ulong crc, const unsigned char *ptr, size_t buf_len) {
	static unsigned long table[256];
	static int built;

	if (!built) {
		for (unsigned i = 0; i < 256; i++) {
			unsigned long c = i;
			for (int k = 0; k < 8; k++) {
				c = (c & 1) ? (0xEDB88320UL ^ (c >> 1)) : (c >> 1);
			}
			table[i] = c;
		}
		built = 1;
	}

	if (!ptr) {
		return 0;
	}

	unsigned long c = (unsigned long)crc ^ 0xFFFFFFFFUL;
	for (size_t i = 0; i < buf_len; i++) {
		c = table[(c ^ ptr[i]) & 0xFF] ^ (c >> 8);
	}
	return (mz_ulong)((c ^ 0xFFFFFFFFUL) & 0xFFFFFFFFUL);
}

// --- the zip reader -------------------------------------------------------------
//
// Cartridge::LoadFromZipFile is reached only when the file name ends in .zip:
// it reads the whole file into memory, lists the entries and extracts the
// first one with a ROM extension. That is all this has to do. Stored (0) and
// deflate (8) entries; anything else, encryption or ZIP64 is refused.
//
// The inflate is the one already in the binary: png_scaled.c compiles miniz's
// tinfl_impl.inc for the PNG covers and its symbols are global (epub_zip.c
// links against it the same way). A second copy here would not link.

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern size_t tinfl_decompress_mem_to_mem(void *pOut_buf, size_t out_buf_len, const void *pSrc_buf,
										  size_t src_buf_len, int flags);

// Larger than any cartridge (8 MB); a bigger entry is not a ROM.
#define ZIP_ENTRY_MAX (16u * 1024 * 1024)

static uint16_t rd16(const unsigned char *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const unsigned char *p) {
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

mz_bool mz_zip_reader_init_mem(mz_zip_archive *zip, const void *mem, size_t size, mz_uint flags) {
	(void)flags;
	if (!zip || !mem || size < 22) {
		return 0;
	}
	const unsigned char *m = mem;
	// The end-of-central-directory record: the last 22 bytes, unless a
	// comment (up to 65535 bytes) follows it.
	size_t lowest = size > 22 + 65535 ? size - 22 - 65535 : 0;
	for (size_t at = size - 22 + 1; at-- > lowest;) {
		if (rd32(m + at) != 0x06054b50) {
			continue;
		}
		uint16_t count = rd16(m + at + 10);
		uint32_t cd_size = rd32(m + at + 12);
		uint32_t cd_off = rd32(m + at + 16);
		if ((size_t)cd_off + cd_size > at) {
			return 0;
		}
		zip->mem = m;
		zip->size = size;
		zip->cd_offset = cd_off;
		zip->count = count;
		return 1;
	}
	return 0;
}

mz_uint mz_zip_reader_get_num_files(mz_zip_archive *zip) { return zip && zip->mem ? zip->count : 0; }

// The central directory entry `index`, or NULL.
static const unsigned char *cd_entry(const mz_zip_archive *zip, mz_uint index) {
	if (!zip || !zip->mem || index >= zip->count) {
		return NULL;
	}
	size_t at = zip->cd_offset;
	for (mz_uint i = 0;; i++) {
		if (at + 46 > zip->size || rd32(zip->mem + at) != 0x02014b50) {
			return NULL;
		}
		if (i == index) {
			return zip->mem + at;
		}
		at += 46 + (size_t)rd16(zip->mem + at + 28) + rd16(zip->mem + at + 30) + rd16(zip->mem + at + 32);
	}
}

mz_bool mz_zip_reader_file_stat(mz_zip_archive *zip, mz_uint index, mz_zip_archive_file_stat *stat) {
	const unsigned char *e = cd_entry(zip, index);
	if (!e || !stat) {
		return 0;
	}
	size_t name_len = rd16(e + 28);
	if ((size_t)(e - zip->mem) + 46 + name_len > zip->size) {
		return 0;
	}
	memset(stat, 0, sizeof(*stat));
	stat->m_file_index = index;
	stat->m_comp_size = rd32(e + 20);
	stat->m_uncomp_size = rd32(e + 24);
	if (name_len >= sizeof(stat->m_filename)) {
		name_len = sizeof(stat->m_filename) - 1;
	}
	memcpy(stat->m_filename, e + 46, name_len);
	stat->m_filename[name_len] = '\0';
	return 1;
}

void *mz_zip_reader_extract_file_to_heap(mz_zip_archive *zip, const char *name, size_t *size, mz_uint flags) {
	(void)flags;
	if (size) {
		*size = 0;
	}
	if (!zip || !zip->mem || !name) {
		return NULL;
	}
	for (mz_uint i = 0; i < zip->count; i++) {
		mz_zip_archive_file_stat st;
		const unsigned char *e = cd_entry(zip, i);
		if (!e || !mz_zip_reader_file_stat(zip, i, &st) || strcmp(st.m_filename, name) != 0) {
			continue;
		}
		uint16_t gp_flags = rd16(e + 8);
		uint16_t method = rd16(e + 10);
		uint32_t comp = rd32(e + 20);
		uint32_t uncomp = rd32(e + 24);
		uint32_t local = rd32(e + 42);
		if ((gp_flags & 1) || (method != 0 && method != 8) || uncomp == 0 || uncomp > ZIP_ENTRY_MAX) {
			return NULL; // encrypted, an unknown method, or not a cartridge
		}
		if ((size_t)local + 30 > zip->size || rd32(zip->mem + local) != 0x04034b50) {
			return NULL;
		}
		size_t data = (size_t)local + 30 + rd16(zip->mem + local + 26) + rd16(zip->mem + local + 28);
		if (data + comp > zip->size) {
			return NULL;
		}
		void *out = malloc(uncomp);
		if (!out) {
			return NULL;
		}
		if (method == 0) {
			if (comp != uncomp) {
				free(out);
				return NULL;
			}
			memcpy(out, zip->mem + data, uncomp);
		} else if (tinfl_decompress_mem_to_mem(out, uncomp, zip->mem + data, comp, 0) != uncomp) {
			free(out);
			return NULL;
		}
		if (size) {
			*size = uncomp;
		}
		return out;
	}
	return NULL;
}

mz_bool mz_zip_reader_end(mz_zip_archive *zip) {
	if (zip) {
		memset(zip, 0, sizeof(*zip));
	}
	return 1;
}
