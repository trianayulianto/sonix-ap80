// Host test for the DAC filter menu decisions (dacfilter.c).
//
// The production module runs against a mixer-call recorder instead of a
// card: every value the decisions ask the hardware to receive is written
// down. The scenarios are the ones the AP80 Pro Max work has to prove
// (docs/task/task-04): the stock 0/6/6 mapping from a cold start, the choice
// moving 1 -> 2 without a redundant write and surviving a restart, an old
// index 3 defaulting on the ES9219 while staying valid on the CS boards,
// and a refused write being logged-by-caller and retried, never skipped as
// if it had worked.

#include <stdio.h>

#include "src/system/audio/dacfilter.h"

static int failures;

#define CHECK(cond)                                                                                                    \
	do {                                                                                                           \
		if (!(cond)) {                                                                                             \
			fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                        \
			failures++;                                                                                            \
		}                                                                                                          \
	} while (0)

#define MAX_CALLS 16

typedef struct {
	long value[MAX_CALLS]; // every value the decisions asked the mixer for
	int count;
	long fail_with; // refuse writes of this value (-1: never refuse)
} recorder_t;

static int fake_write(void *user, long value) {
	recorder_t *r = user;
	if (r->count < MAX_CALLS) {
		r->value[r->count] = value;
	}
	r->count++;
	return value == r->fail_with ? -5 : 0; // an ALSA error, as alsa_set_control returns
}

static void rec_reset(recorder_t *r) {
	r->count = 0;
	r->fail_with = -1;
	for (int i = 0; i < MAX_CALLS; i++) {
		r->value[i] = -1;
	}
}

// The tables the production boards are configured with, as measured off the
// stock firmware (hiby_player system_if_set_digital_filter: 0/6/6).
static void test_stock_tables(void) {
	CHECK(DACFILTER_ES9219_CHOICES == 3);
	CHECK(DACFILTER_CS_CHOICES == 4);
	CHECK(dacfilter_es9219_alsa[0] == 0);
	CHECK(dacfilter_es9219_alsa[1] == 6);
	CHECK(dacfilter_es9219_alsa[2] == 6);
	CHECK(dacfilter_cs_alsa[0] == 0);
	CHECK(dacfilter_cs_alsa[1] == 1);
	CHECK(dacfilter_cs_alsa[2] == 2);
	CHECK(dacfilter_cs_alsa[3] == 3);
}

// Each of the three ES9219 choices, from a cold start, writes its stock
// value: 0, 6, 6.
static void test_es9219_from_cold(void) {
	for (int choice = 0; choice < DACFILTER_ES9219_CHOICES; choice++) {
		recorder_t r;
		rec_reset(&r);
		dacfilter_ops_t ops = {.write = fake_write, .user = &r};
		dacfilter_t f;
		dacfilter_init(&f, &ops, DACFILTER_ES9219_CHOICES, dacfilter_es9219_alsa);
		CHECK(dacfilter_get(&f) == 0); // nothing set yet: the default choice
		CHECK(dacfilter_set(&f, choice) == 0);
		CHECK(r.count == 1);
		CHECK(r.value[0] == (choice == 0 ? 0 : 6));
		CHECK(dacfilter_get(&f) == choice);
	}
}

// 1 -> 2 -> restart: the second choice shares value 6 with the first, so
// moving onto it writes nothing but must still move the choice; after the
// restart the stored choice 2 is applied and sends 6 again.
static void test_es9219_choice_move_and_restart(void) {
	recorder_t r;
	rec_reset(&r);
	dacfilter_ops_t ops = {.write = fake_write, .user = &r};
	dacfilter_t f;
	dacfilter_init(&f, &ops, DACFILTER_ES9219_CHOICES, dacfilter_es9219_alsa);

	CHECK(dacfilter_set(&f, 1) == 0);
	CHECK(r.count == 1 && r.value[0] == 6);

	CHECK(dacfilter_set(&f, 2) == 0);
	CHECK(r.count == 1);	 // 6 is already on the chip: no redundant write
	CHECK(dacfilter_get(&f) == 2); // ...but the choice moved

	dacfilter_init(&f, &ops, DACFILTER_ES9219_CHOICES, dacfilter_es9219_alsa); // restart: the module forgets, the stored preference (2) does not
	CHECK(dacfilter_set(&f, 2) == 0);										 // the initial apply re-sends the stored choice
	CHECK(r.count == 2 && r.value[1] == 6);									 // ...and it sends 6
	CHECK(dacfilter_get(&f) == 2);

	// The resume path: reset forgets the hardware, so the next set writes.
	dacfilter_reset(&f);
	CHECK(dacfilter_set(&f, 2) == 0);
	CHECK(r.count == 3 && r.value[2] == 6);
}

// An index outside the board's menu is ignored, and a stored preference is
// sanitized to 0 -- on the ES9219 index 3 (valid on the CS boards) is not.
static void test_ranges_and_sanitize(void) {
	recorder_t r;
	rec_reset(&r);
	dacfilter_ops_t ops = {.write = fake_write, .user = &r};
	dacfilter_t f;
	dacfilter_init(&f, &ops, DACFILTER_ES9219_CHOICES, dacfilter_es9219_alsa);

	CHECK(dacfilter_set(&f, 3) == 1);
	CHECK(dacfilter_set(&f, -1) == 1);
	CHECK(r.count == 0);
	CHECK(dacfilter_get(&f) == 0);

	CHECK(dacfilter_sanitize(&f, 3) == 0);
	CHECK(dacfilter_sanitize(&f, -2) == 0);
	CHECK(dacfilter_sanitize(&f, 2) == 2);

	// Index 3 stays valid on the CS boards and writes 3.
	dacfilter_init(&f, &ops, DACFILTER_CS_CHOICES, dacfilter_cs_alsa);
	CHECK(dacfilter_sanitize(&f, 3) == 3);
	CHECK(dacfilter_set(&f, 3) == 0);
	CHECK(r.count == 1 && r.value[0] == 3);
	CHECK(dacfilter_set(&f, 4) == 1);
	CHECK(r.count == 1);
}

// A refused write is not remembered: the same choice is tried again instead
// of being skipped, and only once it lands does the shared-value skip apply.
static void test_failed_write_retried(void) {
	recorder_t r;
	rec_reset(&r);
	r.fail_with = 6;
	dacfilter_ops_t ops = {.write = fake_write, .user = &r};
	dacfilter_t f;
	dacfilter_init(&f, &ops, DACFILTER_ES9219_CHOICES, dacfilter_es9219_alsa);

	CHECK(dacfilter_set(&f, 1) < 0); // the mixer refused 6
	CHECK(r.count == 1);
	CHECK(dacfilter_get(&f) == 0); // the choice is not in effect

	CHECK(dacfilter_set(&f, 1) < 0); // tried again, not skipped
	CHECK(r.count == 2 && r.value[1] == 6);

	r.fail_with = -1; // the card answers again
	CHECK(dacfilter_set(&f, 1) == 0);
	CHECK(r.count == 3 && r.value[2] == 6);
	CHECK(dacfilter_get(&f) == 1);

	CHECK(dacfilter_set(&f, 2) == 0); // 6 is on the chip now: no write
	CHECK(r.count == 3);
	CHECK(dacfilter_get(&f) == 2);
}

int main(void) {
	test_stock_tables();
	test_es9219_from_cold();
	test_es9219_choice_move_and_restart();
	test_ranges_and_sanitize();
	test_failed_write_retried();

	if (failures) {
		fprintf(stderr, "test_dacfilter: %d failure(s)\n", failures);
		return 1;
	}
	printf("test_dacfilter: ok\n");
	return 0;
}
