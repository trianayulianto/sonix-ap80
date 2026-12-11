#include "dacfilter.h"

// The two mappings, as measured off the stock firmware (see dacfilter.h).
const int dacfilter_es9219_alsa[DACFILTER_ES9219_CHOICES] = {0, 6, 6};
const int dacfilter_cs_alsa[DACFILTER_CS_CHOICES] = {0, 1, 2, 3};

void dacfilter_init(dacfilter_t *f, const dacfilter_ops_t *ops, int choices, const int *alsa_value) {
	f->ops = ops;
	f->choices = choices;
	f->alsa_value = alsa_value;
	f->choice = -1;
	f->written = -1;
}

int dacfilter_set(dacfilter_t *f, int index) {
	if (index < 0 || index >= f->choices) {
		return 1; // out of range: nothing was asked of the hardware
	}
	if (index == f->choice) {
		return 0; // already in effect
	}
	int value = f->alsa_value[index];
	if (value != f->written) {
		int err = f->ops->write(f->ops->user, value);
		if (err < 0) {
			return err; // not remembered: the next set tries again
		}
		f->written = value;
	}
	// The choice moves even when the value was already on the chip: on the
	// ES9219 the last two options share value 6, and the check mark and the
	// stored preference must follow the finger, not the register.
	f->choice = index;
	return 0;
}

int dacfilter_get(const dacfilter_t *f) { return f->choice < 0 ? 0 : f->choice; }

int dacfilter_sanitize(const dacfilter_t *f, int index) {
	return (index >= 0 && index < f->choices) ? index : 0;
}

void dacfilter_reset(dacfilter_t *f) {
	f->choice = -1;
	f->written = -1;
}
