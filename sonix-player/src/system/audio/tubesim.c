/*
 * Sound character for Sonix: a valve-amplifier voicing, a bright voicing and
 * an optional analog noise floor (hiss and mains hum). See tubesim.h.
 *
 * The Tube mode is a physical model rather than a guessed curve:
 *
 * - One common-cathode 12AX7 triode stage, B+ 250 V, 100 kOhm plate load,
 *   grid biased at -1.5 V. The plate current follows N. Koren's triode
 *   equation ("Improved vacuum tube models for SPICE simulations", Glass
 *   Audio 1996) with his published 12AX7 constants. The stage's transfer
 *   curve (grid voltage to plate voltage on the load line) is solved once and
 *   kept as a table, so its harmonics come out as a real triode's do: second
 *   strongest, then a monotonically decaying series.
 * - Grid current above 0 V through the 2 kOhm grid-cathode resistance of the
 *   same model, against a 10 kOhm source, softens positive peaks the way a
 *   driven triode does.
 * - The nonlinearity runs at twice the sample rate, with half-band filters
 *   on the way up and down, so that harmonics above Nyquist do not fold back
 *   (J. Pakarinen and D. T. Yeh, "A review of digital techniques for modeling
 *   vacuum-tube guitar amplifiers", Computer Music Journal 33(2), 2009).
 * - An output transformer: core flux is the integral of the voltage, so its
 *   saturation adds odd harmonics that grow towards the lowest notes and
 *   with level (after J. Paiva, J. Pakarinen et al., "Real-time audio
 *   transformer emulation for virtual tube amplifiers", EURASIP JASP 2011).
 * - Bright drives a symmetric soft clipper (odd harmonics only, the peaks
 *   pressed down), through the same twice-the-rate filters.
 * - The stage is normalised to unity small-signal gain, so switching it on
 *   does not simply make the music louder.
 *
 * Everything runs in float on blocks of PASS frames, in the same place of the
 * chain as the Rockbox effects (after the equalisers, before the stereo
 * effects and the balance).
 */
#include "src/system/audio/tubesim.h"

#include "src/system/core/config.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef HOST_BUILD
#include <time.h>
#endif

#define MAXCH 2
#define PASS 512
#define NFILT 3

#ifndef DEF_DRIVE
#define DEF_DRIVE 50
#endif
#define DEF_TONE 60

typedef struct {
	float b0, b1, b2, a1, a2;
	float z1[MAXCH], z2[MAXCH];
} bq_t;

static volatile int mode, drive = DEF_DRIVE, tone = DEF_TONE, hiss, hum;
static volatile bool bypass;
static volatile int settings_version = 1;
static int built_version, built_rate, built_mode = -1;

static bq_t filt[NFILT];
static int nfilt;
static float precut = 1.0f;
static float bright_w;					 // Bright: share of the soft clipper in the output
static float dc_r, dc_x[MAXCH], dc_y[MAXCH]; // DC blocker after the even curve
static float hiss_amp, hiss_lp, hiss_z[MAXCH];
static float hum_amp, hum_c = 1.0f, hum_s, hum_cw, hum_sw;
static uint32_t rng = 0x2545F491u;
static volatile float level_now;
static float buf[PASS * MAXCH];

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// --- the triode stage --------------------------------------------------------
// Koren's constants for each valve (normankoren.com, Table 1 of the SPICE
// models article; the 12AT7 set as published with the same model). Each runs
// as a common-cathode stage on a resistive load line from a supply Vs; the
// 12AX7 at its classic -1.5 V, the others biased so the plate rests at 60 %
// of the supply.
typedef struct {
	double mu, ex, kg1, kp, kvb;
	double vs, ra, bias; // bias 0: found from the 60 % rule
} valve_t;

static const valve_t valves[TUBESIM_VALVES] = {
	{100.0, 1.4, 1060.0, 600.0, 300.0, 250.0, 100000.0, -1.5}, // 12AX7 / ECC83
	{60.0, 1.35, 460.0, 300.0, 300.0, 250.0, 47000.0, 0.0},	   // 12AT7 / ECC81
	{21.5, 1.3, 1180.0, 84.0, 300.0, 250.0, 22000.0, 0.0},	   // 12AU7 / ECC82
	{28.0, 1.3, 330.0, 320.0, 300.0, 150.0, 10000.0, 0.0},	   // 6DJ8 / ECC88 / 6922
};

#define T_RGI 2000.0  // grid-cathode resistance while the grid conducts (Koren's RGI)
#define T_RSRC 10000.0 // what drives the grid
#define TAB_N 1024
// Drive 100 % swings the grid this share of its bias either way at full
// scale. Kept low on purpose: past it the bass starts to modulate the treble
// (intermodulation), which on mastered music sounds harsh long before the
// harmonics alone would. At 100 % a full-scale 60 Hz + 7 kHz pair still stays
// under about 6 % SMPTE intermodulation.
#ifndef DRIVE_SPAN
#define DRIVE_SPAN 0.3
#endif
#ifndef BRIGHT_SPAN
#define BRIGHT_SPAN 0.5
#endif

typedef struct {
	float v[TAB_N + 1]; // plate volts against the grid volts the music asks for
	float lo, hi;		// that range (grid current already folded in)
	float bias, q, gain; // grid bias, quiescent plate volts, small-signal gain (V/V)
} vtable_t;

static vtable_t vtab[2];
static volatile int vtab_live = -1; // which of the two the audio thread reads
static volatile int valve = 0;
static float swing;					// grid volts per unit of input
static float tri_norm;				// 1 / (gain * swing)
static float xf_k, xf_a, xf_phi[MAXCH]; // output transformer
static const vtable_t *vt;			// the table in use for this block

static double koren_ip(const valve_t *t, double vg, double vp) {
	if (vp <= 0) return 0;
	double z = t->kp * (1.0 / t->mu + vg / sqrt(t->kvb + vp * vp));
	double e1 = vp / t->kp * (z > 30 ? z : log1p(exp(z)));
	return e1 > 0 ? 2.0 * pow(e1, t->ex) / t->kg1 : 0.0;
}

// The plate voltage where the valve's current meets the load line.
static double plate_volts(const valve_t *t, double vg) {
	double lo = 0.0, hi = t->vs;
	for (int i = 0; i < 48; i++) {
		double vp = 0.5 * (lo + hi);
		if (vp - t->vs + t->ra * koren_ip(t, vg, vp) > 0) hi = vp; else lo = vp;
	}
	return 0.5 * (lo + hi);
}

// Grid volts once grid current flows: above 0 V the source and the
// grid-cathode resistance divide the drive, with a soft knee.
static double grid_volts(double vg) {
	const double w = 0.15, cut = T_RSRC / (T_RSRC + T_RGI);
	double t = vg / w;
	double soft = t > 30.0 ? vg : w * log1p(exp(t));
	return vg - cut * soft;
}

// Solved on the caller's thread into the table the audio thread is not
// reading, then handed over.
static void build_table(int which) {
	const valve_t *t = &valves[which];
	int slot = vtab_live == 0 ? 1 : 0;
	vtable_t *o = &vtab[slot];
	double bias = t->bias;
	if (bias == 0.0) {
		double lo = -60.0, hi = 0.0; // plate volts fall as the grid rises
		for (int i = 0; i < 48; i++) {
			double g = 0.5 * (lo + hi);
			if (plate_volts(t, g) > 0.6 * t->vs) lo = g; else hi = g;
		}
		bias = 0.5 * (lo + hi);
	}
	o->bias = (float)bias;
	// Room for the full swing at drive 100 % either side, and a margin.
	o->lo = (float)((1.0 + 1.1 * DRIVE_SPAN) * bias);
	o->hi = (float)(-1.1 * DRIVE_SPAN * bias);
	for (int i = 0; i <= TAB_N; i++) o->v[i] = (float)plate_volts(t, grid_volts(o->lo + (o->hi - o->lo) * i / TAB_N));
	o->q = (float)plate_volts(t, bias);
	const double h = fabs(bias) * 0.005;
	o->gain = (float)((plate_volts(t, bias - h) - plate_volts(t, bias + h)) / (2 * h));
	vtab_live = slot;
}

// Bright's curve: a share of a symmetric soft clipper (a rational tanh)
// blended into the dry signal, so only odd harmonics, growing with the share,
// and the loudest peaks pressed down a little. Unity gain for small signals.
static inline float bright_curve(float x) {
	float u = x;
	if (u > 3.0f) u = 3.0f;
	if (u < -3.0f) u = -3.0f;
	float u2 = u * u;
	return x + bright_w * (u * (27.0f + u2) / (27.0f + 9.0f * u2) - x);
}

static inline float triode(float x) {
	const vtable_t *t = vt;
	float vg = t->bias + x * swing;
	float pos = (vg - t->lo) * ((float)TAB_N / (t->hi - t->lo));
	if (pos < 0) pos = 0;
	if (pos > TAB_N - 0.001f) pos = TAB_N - 0.001f;
	int i = (int)pos;
	float f = pos - i, vp = t->v[i] + f * (t->v[i + 1] - t->v[i]);
	return (t->q - vp) * tri_norm; // the stage inverts: turned back
}

// --- 2x oversampling: 63-tap half-band (Kaiser, beta 8), polyphase --------
// Only the taps at odd distances from the centre are non-zero, plus the
// centre (exactly 0.5). Up: the even output is the odd taps over the input
// history, the odd output the input delayed to the centre. Down: the odd taps
// over the even outputs of the triode plus the centre over the odd ones.
#define HB_HALF 32							// non-zero taps besides the centre
#define HB_DELAY 15							// (centre - 1) / 2
static float hb_g[HB_HALF];
static float os_x[MAXCH][2 * HB_HALF], os_we[MAXCH][2 * HB_HALF], os_wo[MAXCH][2 * HB_HALF];
static int os_pos[MAXCH];

static double bessel_i0(double x) {
	double s = 1, t = 1;
	for (int k = 1; k < 30; k++) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; }
	return s;
}

static void build_halfband(void) {
	const int c = HB_HALF - 1; // centre of the 63 taps
	const double beta = 8.0;
	double sum = 0;
	for (int i = 0; i < HB_HALF; i++) {
		int k = 2 * i - c; // odd
		double r = (double)k / c;
		double w = bessel_i0(beta * sqrt(1 - r * r)) / bessel_i0(beta);
		double v = sin(M_PI * k / 2.0) / (M_PI * k) * w;
		hb_g[i] = (float)v;
		sum += v;
	}
	for (int i = 0; i < HB_HALF; i++) hb_g[i] = (float)(hb_g[i] * 0.5 / sum);
}

// Writes x at the head of a doubled ring so the last HB_HALF values are
// always contiguous: h[0] is the newest.
static inline const float *ring_push(float *h, int pos, float x) {
	h[pos] = x;
	h[pos + HB_HALF] = x;
	return h + pos;
}

static inline float dot_rev(const float *newest_first_base, int pos) {
	// newest at index pos + HB_HALF - 0 going back: element j back is at
	// pos + HB_HALF - j in the doubled ring.
	const float *h = newest_first_base + pos + HB_HALF;
	float acc = 0;
	for (int j = 0; j < HB_HALF; j++) acc += hb_g[j] * h[-j];
	return acc;
}

static inline float shape(float x, bool tube) { return tube ? triode(x) : bright_curve(x); }

// One input sample through the curve at twice the rate.
static inline float shape_os(int c, float x, bool tube) {
	int p = os_pos[c];
	ring_push(os_x[c], p, x);
	float ve = 2.0f * dot_rev(os_x[c], p);
	float vo = os_x[c][p + HB_HALF - HB_DELAY];
	ring_push(os_we[c], p, shape(ve, tube));
	ring_push(os_wo[c], p, shape(vo, tube));
	float y = dot_rev(os_we[c], p) + 0.5f * os_wo[c][p + HB_HALF - (HB_DELAY + 1)];
	os_pos[c] = p + 1 == HB_HALF ? 0 : p + 1;
	return y;
}

void tubesim_init(void) {
	valve = clampi((int)config_get_int("sound", "tube_valve", 0), 0, TUBESIM_VALVES - 1);
	build_halfband();
	build_table(valve);
	// Ignore the old preview's tube_mode: restoring that key on upgrade would
	// change the sound before the listener opts in. Keep their valve and tuning.
	mode = clampi((int)config_get_int("sound", "sound_character_mode", TUBESIM_OFF), 0, TUBESIM_MODES - 1);
	if (!TUBESIM_AVAILABLE) {
		mode = TUBESIM_OFF; // not offered in this build: see tubesim.h
	}
	drive = clampi((int)config_get_int("sound", "tube_drive", DEF_DRIVE), 0, 100);
	tone = clampi((int)config_get_int("sound", "tube_tone", DEF_TONE), 0, 100);
	hiss = clampi((int)config_get_int("sound", "tube_hiss", 0), 0, 100);
	hum = clampi((int)config_get_int("sound", "tube_hum", 0), 0, 100);
	settings_version++;
}

void tubesim_set_mode(int m) {
	if (!TUBESIM_AVAILABLE) {
		return;
	}
	mode = clampi(m, 0, TUBESIM_MODES - 1);
	config_set_int("sound", "sound_character_mode", mode);
	if (mode != TUBESIM_OFF) config_set_int("sound", "tube_last", mode);
	settings_version++;
}
int tubesim_get_mode(void) { return mode; }
void tubesim_set_bypass(bool on) { bypass = on; }

void tubesim_toggle(void) {
	if (mode != TUBESIM_OFF) {
		tubesim_set_mode(TUBESIM_OFF);
	} else {
		int last = (int)config_get_int("sound", "tube_last", TUBESIM_TUBE);
		tubesim_set_mode(last == TUBESIM_BRIGHT ? TUBESIM_BRIGHT : TUBESIM_TUBE);
	}
}
void tubesim_set_drive(int v) { drive = clampi(v, 0, 100); config_set_int("sound", "tube_drive", drive); settings_version++; }
int tubesim_get_drive(void) { return drive; }
void tubesim_set_tone(int v) { tone = clampi(v, 0, 100); config_set_int("sound", "tube_tone", tone); settings_version++; }
int tubesim_get_tone(void) { return tone; }
void tubesim_set_hiss(int v) { hiss = clampi(v, 0, 100); config_set_int("sound", "tube_hiss", hiss); settings_version++; }
int tubesim_get_hiss(void) { return hiss; }
void tubesim_set_hum(int v) { hum = clampi(v, 0, 100); config_set_int("sound", "tube_hum", hum); settings_version++; }
int tubesim_get_hum(void) { return hum; }

void tubesim_set_valve(int v) {
	v = clampi(v, 0, TUBESIM_VALVES - 1);
	config_set_int("sound", "tube_valve", v);
	if (v != valve || vtab_live < 0) {
		build_table(v);
		valve = v;
	}
	settings_version++;
}
int tubesim_get_valve(void) { return valve; }

const char *tubesim_valve_name(int v) {
	static const char *const names[TUBESIM_VALVES] = {"12AX7", "12AT7", "12AU7", "6DJ8"};
	return names[clampi(v, 0, TUBESIM_VALVES - 1)];
}

const char *tubesim_valve_alias(int v) {
	static const char *const names[TUBESIM_VALVES] = {"ECC83", "ECC81", "ECC82", "ECC88"};
	return names[clampi(v, 0, TUBESIM_VALVES - 1)];
}

void tubesim_reset(void) {
	tubesim_set_mode(TUBESIM_TUBE);
	tubesim_set_valve(0);
	tubesim_set_drive(DEF_DRIVE);
	tubesim_set_tone(DEF_TONE);
	tubesim_set_hiss(0);
	tubesim_set_hum(0);
}

float tubesim_level(void) {
#ifdef HOST_BUILD
	// Simulator: no sound card, so a fixed level can be asked for.
	const char *fake = getenv("SONIX_TEST_TUBE_LEVEL");
	if (fake && strcmp(fake, "anim") == 0) {
		// A beat-like envelope, for recording the page.
		struct timespec ts;
		clock_gettime(CLOCK_MONOTONIC, &ts);
		double t = ts.tv_sec + ts.tv_nsec * 1e-9, beat = fmod(t * 2.0, 1.0);
		return (float)(0.25 + 0.6 * exp(-beat * 5.0) * (0.7 + 0.3 * sin(t * 0.9)));
	}
	if (fake) return (float)atof(fake);
#endif
	return level_now;
}

// RBJ cookbook biquads.
static void peak(bq_t *f, double fc, double q, double db, double fs) {
	double A = pow(10.0, db / 40.0), w = 2 * M_PI * fc / fs, cs = cos(w), al = sin(w) / (2 * q);
	double a0 = 1 + al / A;
	f->b0 = (float)((1 + al * A) / a0);
	f->b1 = (float)((-2 * cs) / a0);
	f->b2 = (float)((1 - al * A) / a0);
	f->a1 = (float)((-2 * cs) / a0);
	f->a2 = (float)((1 - al / A) / a0);
}

static void shelf(bq_t *f, bool high, double fc, double db, double fs) {
	double A = pow(10.0, db / 40.0), w = 2 * M_PI * fc / fs, cs = cos(w), sn = sin(w);
	double al = sn / 2 * sqrt(2.0); // shelf slope 1
	double sa = 2 * sqrt(A) * al, b0, b1, b2, a0, a1, a2;
	if (high) {
		b0 = A * ((A + 1) + (A - 1) * cs + sa);
		b1 = -2 * A * ((A - 1) + (A + 1) * cs);
		b2 = A * ((A + 1) + (A - 1) * cs - sa);
		a0 = (A + 1) - (A - 1) * cs + sa;
		a1 = 2 * ((A - 1) - (A + 1) * cs);
		a2 = (A + 1) - (A - 1) * cs - sa;
	} else {
		b0 = A * ((A + 1) - (A - 1) * cs + sa);
		b1 = 2 * A * ((A - 1) - (A + 1) * cs);
		b2 = A * ((A + 1) - (A - 1) * cs - sa);
		a0 = (A + 1) + (A - 1) * cs + sa;
		a1 = -2 * ((A - 1) + (A + 1) * cs);
		a2 = (A + 1) + (A - 1) * cs - sa;
	}
	f->b0 = (float)(b0 / a0);
	f->b1 = (float)(b1 / a0);
	f->b2 = (float)(b2 / a0);
	f->a1 = (float)(a1 / a0);
	f->a2 = (float)(a2 / a0);
}

// Percent of a noise slider to a linear amplitude (full scale = 1), 0.5 dB a
// step. Taking a -10 dBFS sine as the amplifier's 1 W, measured single-ended
// triode amplifiers sit 73-90 dB below 1 W (Stereophile), that is about 20 %
// (a quiet one) to 50 % (a typical one) here; 100 % is a poor one.
static float noise_amp(int percent, float floor_db) {
	if (percent <= 0) return 0.0f;
	return powf(10.0f, (floor_db + 0.5f * (float)percent) / 20.0f);
}

static void rebuild(int rate) {
	double fs = rate, a = tone / 100.0, d = drive / 100.0;
	nfilt = 0;
	if (mode == TUBESIM_TUBE) {
		// Fuller mid-bass and lower mids, a softer top.
		peak(&filt[nfilt++], 120, 0.7, 4.0 * a, fs);
		peak(&filt[nfilt++], 450, 0.9, 2.0 * a, fs);
		shelf(&filt[nfilt++], true, 5000, -6.0 * a, fs);
		precut = (float)pow(10.0, (-4.0 * a) / 20.0);
		// Drive sets how far the music swings the grid around its bias.
		if (vtab_live < 0) build_table(valve);
		vt = &vtab[vtab_live];
		swing = (float)(-vt->bias * DRIVE_SPAN * d);
		tri_norm = swing > 0 ? 1.0f / (vt->gain * swing) : 0.0f;
		// Transformer: flux from a leaky integrator at 20 Hz; its cubic
		// magnetising current grows with level and towards the bass.
		xf_a = (float)exp(-2 * M_PI * 20.0 / fs);
		xf_k = (float)(0.6 * d);
	} else if (mode == TUBESIM_BRIGHT) {
		// A little low punch, presence for the vocals, more air.
		shelf(&filt[nfilt++], false, 100, 2.0 * a, fs);
		peak(&filt[nfilt++], 3000, 0.8, 4.0 * a, fs);
		shelf(&filt[nfilt++], true, 6000, 5.0 * a, fs);
		precut = (float)pow(10.0, (-5.5 * a) / 20.0);
		bright_w = (float)(BRIGHT_SPAN * d);
	}
	dc_r = (float)(1.0 - 2 * M_PI * 8.0 / fs); // 8 Hz
	hiss_amp = noise_amp(hiss, -100.0f);
	hiss_lp = (float)(1.0 - exp(-2 * M_PI * 7000.0 / fs)); // a slightly dark hiss
	hum_amp = noise_amp(hum, -100.0f);
	hum_cw = (float)cos(2 * M_PI * 50.0 / fs);
	hum_sw = (float)sin(2 * M_PI * 50.0 / fs);
	if (rate != built_rate || mode != built_mode) {
		memset(os_x, 0, sizeof(os_x));
		memset(os_we, 0, sizeof(os_we));
		memset(os_wo, 0, sizeof(os_wo));
		memset(xf_phi, 0, sizeof(xf_phi));
		for (int i = 0; i < NFILT; i++) memset(filt[i].z1, 0, sizeof(filt[i].z1)), memset(filt[i].z2, 0, sizeof(filt[i].z2));
		memset(dc_x, 0, sizeof(dc_x));
		memset(dc_y, 0, sizeof(dc_y));
	}
	built_rate = rate;
	built_mode = mode;
}

static void biquad(bq_t *f, int n, int ch) {
	for (int c = 0; c < ch; c++) {
		float z1 = f->z1[c], z2 = f->z2[c];
		for (int i = 0; i < n; i++) {
			float x = buf[i * ch + c];
			float y = f->b0 * x + z1;
			z1 = f->b1 * x - f->a1 * y + z2;
			z2 = f->b2 * x - f->a2 * y;
			buf[i * ch + c] = y;
		}
		f->z1[c] = z1;
		f->z2[c] = z2;
	}
}

static inline float white(void) {
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return (float)(int32_t)rng * (1.0f / 2147483648.0f);
}

// Above the knee the curve bends smoothly towards full scale instead of
// clipping.
static inline float knee(float y, float k) {
	const float room = 1.0f - k;
	float m = y < 0 ? -y : y;
	if (m <= k) return y;
	float over = (m - k) / room;
	m = k + room * (over / (1.0f + over));
	return y < 0 ? -m : m;
}

static void run(int n, int ch) {
	float pc = precut;
	for (int i = 0; i < n * ch; i++) buf[i] *= pc;
	for (int k = 0; k < nfilt; k++) biquad(&filt[k], n, ch);

	float r = dc_r, peakv = 0.0f;
	for (int c = 0; c < ch; c++) {
		float px = dc_x[c], py = dc_y[c];
		bool tube = mode == TUBESIM_TUBE && swing > 0.0f;
		bool shaped = tube || (mode == TUBESIM_BRIGHT && bright_w > 0.0f);
		float phi = xf_phi[c], xa = xf_a, xk = xf_k;
		for (int i = 0; i < n; i++) {
			float x = buf[i * ch + c], y;
			y = shaped ? shape_os(c, x, tube) : x;
			if (tube) {
				phi = xa * phi + (1.0f - xa) * y;
				y -= xk * phi * phi * phi;
			}
			if (tube) {
				// The even term shifts the average with the loudness: take it out.
				float o = y - px + r * py;
				px = y;
				py = o;
				y = o;
			}
			y = knee(y, 0.95f); // a safety net: the triode already rounds its own peaks
			float m = y < 0 ? -y : y;
			if (m > peakv) peakv = m;
			buf[i * ch + c] = y;
		}
		dc_x[c] = px;
		dc_y[c] = py;
		xf_phi[c] = phi;
	}

	if (hiss_amp > 0.0f) {
		float lp = hiss_lp, amp = hiss_amp * 1.7f; // the low-pass takes some level away
		for (int c = 0; c < ch; c++) {
			float z = hiss_z[c];
			for (int i = 0; i < n; i++) {
				z += lp * (white() - z);
				buf[i * ch + c] += z * amp;
			}
			hiss_z[c] = z;
		}
	}
	if (hum_amp > 0.0f) {
		float hc = hum_c, hs = hum_s, cw = hum_cw, sw = hum_sw, amp = hum_amp;
		for (int i = 0; i < n; i++) {
			// 50 Hz from a rotating phasor; 100 and 150 Hz from it by Chebyshev.
			// A full-wave rectified supply ripples at twice the mains, so
			// 100 Hz leads; 50 Hz is the heaters and the earth loop.
			float h1 = hc, h2 = 2 * hc * hc - 1, h3 = (4 * hc * hc - 3) * hc;
			float v = amp * (0.30f * h1 + 0.60f * h2 + 0.10f * h3);
			for (int c = 0; c < ch; c++) buf[i * ch + c] += v;
			float nc = hc * cw - hs * sw;
			hs = hs * cw + hc * sw;
			hc = nc;
		}
		// Keep the phasor on the unit circle.
		float g = 1.0f / sqrtf(hc * hc + hs * hs);
		hum_c = hc * g;
		hum_s = hs * g;
	}

	float l = level_now;
	level_now = peakv > l ? peakv : l * 0.92f + peakv * 0.08f;
}

static bool prepare(int frames, int ch, int rate) {
	if (bypass || mode == TUBESIM_OFF || frames <= 0 || rate <= 0 || ch < 1 || ch > MAXCH) {
		built_mode = -1; // Don't resume with filter history from before the bypass.
		level_now = 0.0f;
		return false;
	}
	if (built_version != settings_version || built_rate != rate || built_mode != mode) {
		built_version = settings_version;
		rebuild(rate);
	}
	return true;
}

void tubesim_process(short *frames, int frame_count, int channels, int sample_rate) {
	if (!prepare(frame_count, channels, sample_rate)) return;
	const float in_scale = 1.0f / 32768.0f;
	for (int done = 0; done < frame_count; done += PASS) {
		int n = frame_count - done < PASS ? frame_count - done : PASS;
		short *in = frames + (size_t)done * channels;
		for (int i = 0; i < n * channels; i++) buf[i] = in[i] * in_scale;
		run(n, channels);
		for (int i = 0; i < n * channels; i++) {
			float x = buf[i] * 32768.0f;
			if (x > 32767.0f) x = 32767.0f;
			if (x < -32768.0f) x = -32768.0f;
			in[i] = (short)(x >= 0 ? x + 0.5f : x - 0.5f);
		}
	}
}

void tubesim_process_s32(int32_t *frames, int frame_count, int channels, int sample_rate) {
	if (!prepare(frame_count, channels, sample_rate)) return;
	const float in_scale = 1.0f / 2147483648.0f;
	for (int done = 0; done < frame_count; done += PASS) {
		int n = frame_count - done < PASS ? frame_count - done : PASS;
		int32_t *in = frames + (size_t)done * channels;
		for (int i = 0; i < n * channels; i++) buf[i] = (float)in[i] * in_scale;
		run(n, channels);
		for (int i = 0; i < n * channels; i++) {
			float x = buf[i];
			if (x > 0.99999994f) x = 0.99999994f;
			if (x < -1.0f) x = -1.0f;
			in[i] = (int32_t)(x * 2147483648.0f);
		}
	}
}
