#ifndef DACFILTER_H
#define DACFILTER_H

// The DAC's digital filter menu as decisions, not as ALSA.
//
// Every board writes the ALSA "Digital Filter" control, but the menu behind
// it is not the same everywhere:
//
//   - The CS43198 and CS43131 boards offer the chip's four interpolation
//     filters and write the menu index straight through (0..3).
//   - The AP80 Pro Max's ES9219 offers the three stock choices and writes
//     0/6/6 for them (dacfilter_es9219_alsa). Two of the three land on the
//     same value; the choices stay separate because the preference the menu
//     keeps is the listener's, not the register's.
//
// The instance holds two numbers: the choice in effect and the value that
// last reached the hardware. Choosing an option whose value is already on
// the chip only moves the choice -- no redundant write. A write the mixer
// refused is not remembered, so the same option is tried again next time
// instead of being skipped as if it had worked.
//
// Pure: the mixer write arrives through the ops table, and the host test
// (tests/test_dacfilter.c) drives this with a call recorder. alsa-controls.c
// owns the one instance and the board it is configured for.

#define DACFILTER_ES9219_CHOICES 3
#define DACFILTER_CS_CHOICES 4

// The ES9219 mapping in stock menu order (Apodizing fast roll-off, Linear
// phase fast roll-off, Minimum-phase). Evidence: the stock player's
// system_if_set_digital_filter writes 0/6/6 for the three (hiby_player
// 0x480b40-0x480bdc), and codec_es9219_v2.ko's put handler keeps only 0 and
// 6 in the driver.
extern const int dacfilter_es9219_alsa[DACFILTER_ES9219_CHOICES];

// The CS boards: four filters, the index is the value.
extern const int dacfilter_cs_alsa[DACFILTER_CS_CHOICES];

typedef struct {
	// Writes the mixer control: 0 when the value reached the card, negative
	// (an ALSA error, as alsa_set_control returns) when it did not.
	int (*write)(void *user, long value);
	void *user;
} dacfilter_ops_t;

typedef struct {
	const dacfilter_ops_t *ops;
	int choices;
	const int *alsa_value;
	int choice;	 // the choice in effect, -1 before the first set
	int written; // the value last reached, -1 for none or lost
} dacfilter_t;

void dacfilter_init(dacfilter_t *f, const dacfilter_ops_t *ops, int choices, const int *alsa_value);

// Applies a user choice. Returns 0 when the choice is in effect -- written
// now, or already on the hardware -- 1 when the index was out of range and
// ignored, or the negative error when the mixer refused the write; a refused
// choice is not remembered and is tried again by the next set.
int dacfilter_set(dacfilter_t *f, int index);

// The choice in effect; 0 before anything was set, the default choice and
// the same reading an unset or invalid stored preference gets.
int dacfilter_get(const dacfilter_t *f);

// A stored preference turned into a valid choice: anything outside
// 0..choices-1 becomes 0. Reading the config uses this, so an index from a
// board with more filters (3 on the ES9219) lands on the default instead of
// being rejected, and the file is never rewritten here.
int dacfilter_sanitize(const dacfilter_t *f, int index);

// Forgets that anything reached the hardware -- a resume may have cost the
// chip its registers -- and the choice with it, so the next set writes again.
void dacfilter_reset(dacfilter_t *f);

#endif /* DACFILTER_H */
