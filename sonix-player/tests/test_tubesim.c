#include "src/system/audio/tubesim.h"
#include "src/system/core/config.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void check_pcm(int rate, bool unchanged) {
	enum { N = 1024 };
	short input[N], pcm[N];
	int32_t wide_input[N], wide[N];
	for (int i = 0; i < N; i++) {
		input[i] = (short)(16000 * sin(2 * M_PI * 440 * (i / 2) / rate));
		wide_input[i] = input[i] * 65536 + i;
	}
	memcpy(pcm, input, sizeof(pcm));
	memcpy(wide, wide_input, sizeof(wide));
	tubesim_process(pcm, N / 2, 2, rate);
	tubesim_process_s32(wide, N / 2, 2, rate);
	assert((memcmp(pcm, input, sizeof(pcm)) == 0) == unchanged);
	assert((memcmp(wide, wide_input, sizeof(wide)) == 0) == unchanged);
	if (!unchanged) {
		assert(tubesim_level() > 0.01f);
	}
}

int main(void) {
	char path[] = "/tmp/sonix-tubesim-XXXXXX";
	int fd = mkstemp(path);
	assert(fd >= 0);
	close(fd);
	assert(config_init(path));
	tubesim_init();
	assert(tubesim_get_mode() == TUBESIM_OFF);

	config_set_int("sound", "tube_mode", TUBESIM_BRIGHT);
	config_set_int("sound", "tube_drive", 35);
	assert(config_save() && config_init(path));
	tubesim_init();
	assert(tubesim_get_mode() == TUBESIM_OFF && tubesim_get_drive() == 35);
	check_pcm(44100, true);

	for (int m = TUBESIM_TUBE; m <= TUBESIM_BRIGHT; m++) {
		tubesim_set_mode(m);
		assert(config_save() && config_init(path));
		tubesim_init();
		assert(tubesim_get_mode() == m);
		check_pcm(48000, false);
		tubesim_set_bypass(true);
		check_pcm(48000, true);
		tubesim_set_bypass(false);
		assert(tubesim_get_mode() == m);
		check_pcm(96000, false);
	}
	tubesim_toggle();
	assert(config_save() && config_init(path));
	tubesim_init();
	assert(tubesim_get_mode() == TUBESIM_OFF);
	check_pcm(96000, true);
	unlink(path);
	puts("test_tubesim: ok");
}
