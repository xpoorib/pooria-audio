/* Signal processing: interpolation, filters, effects. Everything here runs on
 * the audio thread; memory is reserved by pau_fx_new() on the script thread. */
#include "pau.h"

#include <stdio.h>
#if defined(__SSE__) || defined(__x86_64__)
#include <xmmintrin.h>
#endif

/* ---- tables ----------------------------------------------------------------- */
enum { PHASES = 256, BANKS = 6 };
/* Band-limit used by each bank, as a fraction of the source rate. Faster
 * playback needs a lower limit, or high frequencies would fold back. */
static const double LIMIT[BANKS] = {0.92, 0.70, 0.47, 0.31, 0.2, 0.12};
static float bank[BANKS][PHASES + 1][PAU_TAPS];
float pau_sine_table[2049];
static bool tables_ready;

static double bessel0(double x) {
  double sum = 1, term = 1;
  for (int k = 1; k < 30; k++) { term *= (x / (2 * k)) * (x / (2 * k)); sum += term; }
  return sum;
}

void pau_dsp_init(void) {
  if (tables_ready) return;
  for (int i = 0; i <= 2048; i++) pau_sine_table[i] = (float)sin(2 * M_PI * i / 2048);
  for (int b = 0; b < BANKS; b++)
    for (int p = 0; p <= PHASES; p++) {
      double sum = 0, c[PAU_TAPS];
      for (int k = 0; k < PAU_TAPS; k++) {
        double t = k - (PAU_TAPS / 2 - 1) - (double)p / PHASES, u = t / (PAU_TAPS / 2);
        double x = M_PI * t * LIMIT[b];
        double window = fabs(u) >= 1 ? 0 : bessel0(7.0 * sqrt(1 - u * u)) / bessel0(7.0);
        c[k] = (fabs(x) < 1e-9 ? 1 : sin(x) / x) * window;
        sum += c[k];
      }
      for (int k = 0; k < PAU_TAPS; k++) bank[b][p][k] = (float)(c[k] / sum);
    }
  tables_ready = true;
}

/* Decaying tails reach denormal numbers, which are ~100 times slower. */
uint64_t pau_fp_enter(void) {
#if defined(__SSE__) || defined(__x86_64__)
  uint64_t old = _mm_getcsr();
  _mm_setcsr((unsigned)old | 0x8040);
  return old;
#elif defined(__aarch64__)
  uint64_t old;
  __asm__ __volatile__("mrs %0, fpcr" : "=r"(old));
  __asm__ __volatile__("msr fpcr, %0" : : "r"(old | (1u << 24)));
  return old;
#else
  return 0;
#endif
}
void pau_fp_leave(uint64_t saved) {
#if defined(__SSE__) || defined(__x86_64__)
  _mm_setcsr((unsigned)saved);
#elif defined(__aarch64__)
  __asm__ __volatile__("msr fpcr, %0" : : "r"(saved));
#else
  (void)saved;
#endif
}

void pau_interpolate(const float *in, double frac, double step, float *out, int n) {
  if (step == 1.0 && frac == 0.0) { /* bit-exact when no resampling is needed */
    memcpy(out, in + 2 * (PAU_TAPS / 2 - 1), (size_t)n * 2 * sizeof *out);
    return;
  }
  int b = 0;
  while (b < BANKS - 1 && LIMIT[b] * step > 1.02) b++;
  for (int i = 0; i < n; i++) {
    double at = frac + i * step;
    int idx = (int)at;
    double ph = (at - idx) * PHASES;
    int p = (int)ph;
    float mix = (float)(ph - p), l = 0, r = 0;
    const float *a = bank[b][p], *c = bank[b][p + 1], *s = in + 2 * idx;
    for (int k = 0; k < PAU_TAPS; k++) {
      float w = a[k] + mix * (c[k] - a[k]);
      l += w * s[2 * k];
      r += w * s[2 * k + 1];
    }
    out[2 * i] = l;
    out[2 * i + 1] = r;
  }
}

/* Peak limiter without delay: gain drops at once and recovers slowly. Audio
 * below the ceiling passes unchanged. Returns the lowest gain used. */
float pau_limit(float *buf, int n, float *gain, float ceiling, float release) {
  float g = *gain, low = 1;
  for (int i = 0; i < n; i++) {
    float l = buf[2 * i], r = buf[2 * i + 1], peak = fmaxf(fabsf(l), fabsf(r));
    g = g >= 1 ? 1 : g + (1 - g) * release;
    if (g > 0.99999f) g = 1;
    if (peak * g > ceiling) g = ceiling / peak;
    if (g < low) low = g;
    buf[2 * i] = l * g;
    buf[2 * i + 1] = r * g;
  }
  *gain = g;
  return low;
}

int pau_wave_index(const char *name) {
  static const char *N[] = {"sine", "triangle", "square", "saw", "noise"};
  for (int i = 0; i < PAU_WAVES; i++) if (!strcmp(N[i], name)) return i;
  return -1;
}

PauSvfK pau_svf(float hz, float q, int rate) {
  float g = tanf((float)M_PI * pau_clampf(hz, 10, rate * 0.49f) / rate), k = 1 / fmaxf(q, 0.3f);
  float a1 = 1 / (1 + g * (g + k));
  return (PauSvfK){a1, g * a1, g * g * a1, k};
}

/* ---- effect plumbing ----------------------------------------------------------- */
#define P(i) A_GET(fx->p[i])

int pau_param_index(const PauParam *params, const char *name) {
  for (int i = 0; params[i].name; i++) if (!strcmp(params[i].name, name)) return i;
  return -1;
}
const PauFxDef *pau_fx_find(const char *name) {
  for (int i = 0; PAU_FX[i].name; i++) if (!strcmp(PAU_FX[i].name, name)) return &PAU_FX[i];
  return NULL;
}

PauFx *pau_fx_new(const PauFxDef *def, int rate) {
  pau_dsp_init();
  PauFx *fx = calloc(1, sizeof *fx);
  if (!fx) return NULL;
  fx->def = def;
  fx->rate = rate;
  fx->state_size = def->size(rate);
  fx->state = calloc(1, fx->state_size);
  if (!fx->state) { free(fx); return NULL; }
  for (int i = 0; def->params[i].name; i++) A_SET(fx->p[i], def->params[i].def);
  A_SET(fx->on, 1);
  fx->on_now = 1;
  if (def->init) def->init(fx);
  return fx;
}
void pau_fx_free(PauFx *fx) {
  if (fx) { free(fx->state); free(fx); }
}

bool pau_fx_run(PauFx *fx, float *buf, int n) {
  float on = A_GET(fx->on), from = fx->on_now;
  if (on == 0 && from == 0) return true;
  float dry[PAU_CHUNK * 2];
  bool blend = on != 1 || from != 1;
  if (blend) memcpy(dry, buf, (size_t)n * 2 * sizeof *buf);
  fx->def->run(fx, buf, n);
  if (blend) { /* switching on and off is a short crossfade, not a click */
    float to = from + pau_clampf(on - from, -n / 480.0f, n / 480.0f), d = (to - from) / n;
    for (int i = 0; i < n; i++) {
      float m = from + d * (i + 1);
      buf[2 * i] = dry[2 * i] + (buf[2 * i] - dry[2 * i]) * m;
      buf[2 * i + 1] = dry[2 * i + 1] + (buf[2 * i + 1] - dry[2 * i + 1]) * m;
    }
    fx->on_now = to;
  }
  float sum = 0;
  for (int i = 0; i < 2 * n; i++) sum += buf[i] * 0.0f; /* NaN or Inf survives */
  if (sum == 0) return true;
  memset(buf, 0, (size_t)n * 2 * sizeof *buf);
  memset(fx->state, 0, fx->state_size);
  if (fx->def->init) fx->def->init(fx);
  return false;
}

/* ---- equalizers ------------------------------------------------------------------- */
typedef struct { double b0, b1, b2, a1, a2, z[2][2]; } Biquad;
typedef struct { Biquad b[10]; float seen[PAU_MAX_PARAMS]; bool ready; } Eq;
static size_t eq_size(int rate) { (void)rate; return sizeof(Eq); }

enum { LOW_SHELF, PEAK, HIGH_SHELF };
/* Robert Bristow-Johnson's equalizer formulas. */
static void biquad(Biquad *f, int type, double hz, double db, double q, int rate) {
  double A = pow(10, db / 40), w = 2 * M_PI * fmin(hz, rate * 0.47) / rate, c = cos(w), al = sin(w) / (2 * q);
  double b0, b1, b2, a0, a1, a2;
  if (type == PEAK) {
    b0 = 1 + al * A; b1 = -2 * c; b2 = 1 - al * A;
    a0 = 1 + al / A; a1 = -2 * c; a2 = 1 - al / A;
  } else {
    double s = type == LOW_SHELF ? 1 : -1, r = 2 * sqrt(A) * al;
    b0 = A * ((A + 1) - s * (A - 1) * c + r);
    b1 = s * 2 * A * ((A - 1) - s * (A + 1) * c);
    b2 = A * ((A + 1) - s * (A - 1) * c - r);
    a0 = (A + 1) + s * (A - 1) * c + r;
    a1 = s * -2 * ((A - 1) + s * (A + 1) * c);
    a2 = (A + 1) + s * (A - 1) * c - r;
  }
  f->b0 = b0 / a0; f->b1 = b1 / a0; f->b2 = b2 / a0; f->a1 = a1 / a0; f->a2 = a2 / a0;
}
static void biquad_run(Biquad *f, float *buf, int n) {
  for (int c = 0; c < 2; c++) {
    double z1 = f->z[c][0], z2 = f->z[c][1];
    for (int i = c; i < 2 * n; i += 2) {
      double x = buf[i], y = f->b0 * x + z1;
      z1 = f->b1 * x - f->a1 * y + z2;
      z2 = f->b2 * x - f->a2 * y;
      buf[i] = (float)y;
    }
    f->z[c][0] = z1;
    f->z[c][1] = z2;
  }
}
/* Parameters glide towards their new value; true while they still move. */
static bool glide(PauFx *fx, float *seen, bool *ready, int count) {
  bool moved = !*ready;
  for (int i = 0; i < count; i++) {
    float to = P(i);
    if (!*ready) { seen[i] = to; continue; }
    if (seen[i] == to) continue;
    moved = true;
    float next = seen[i] + (to - seen[i]) * 0.35f;
    seen[i] = fabsf(to - next) <= 1e-4f * (1 + fabsf(to)) ? to : next;
  }
  *ready = true;
  return moved;
}

static const PauParam EQ_P[] = {
    {"low", 0, -24, 24, "bass gain in dB"}, {"mid", 0, -24, 24, "middle gain in dB"}, {"high", 0, -24, 24, "treble gain in dB"},
    {"low_hz", 200, 20, 2000, "below this is bass"}, {"mid_hz", 1000, 100, 10000, "centre of the middle"},
    {"high_hz", 4000, 500, 20000, "above this is treble"}, {0}};
static void eq_run(PauFx *fx, float *buf, int n) {
  Eq *s = fx->state;
  float *v = s->seen;
  if (glide(fx, v, &s->ready, 6)) {
    biquad(&s->b[0], LOW_SHELF, v[3], v[0], 0.707, fx->rate);
    biquad(&s->b[1], PEAK, v[4], v[1], 0.7, fx->rate);
    biquad(&s->b[2], HIGH_SHELF, v[5], v[2], 0.707, fx->rate);
  }
  for (int i = 0; i < 3; i++) biquad_run(&s->b[i], buf, n);
}

static const PauParam BAND_P[] = {
    {"hz", 1000, 20, 20000, "centre frequency"}, {"gain", 0, -30, 30, "gain in dB"}, {"q", 1, 0.1f, 20, "narrowness"}, {0}};
static void band_run(PauFx *fx, float *buf, int n) {
  Eq *s = fx->state;
  if (glide(fx, s->seen, &s->ready, 3)) biquad(&s->b[0], PEAK, s->seen[0], s->seen[1], s->seen[2], fx->rate);
  biquad_run(&s->b[0], buf, n);
}

static const PauParam GRAPHIC_P[] = {
    {"hz31", 0, -15, 15, "gain in dB at 31 Hz"}, {"hz62", 0, -15, 15, "at 62 Hz"}, {"hz125", 0, -15, 15, "at 125 Hz"},
    {"hz250", 0, -15, 15, "at 250 Hz"}, {"hz500", 0, -15, 15, "at 500 Hz"}, {"hz1k", 0, -15, 15, "at 1 kHz"},
    {"hz2k", 0, -15, 15, "at 2 kHz"}, {"hz4k", 0, -15, 15, "at 4 kHz"}, {"hz8k", 0, -15, 15, "at 8 kHz"},
    {"hz16k", 0, -15, 15, "at 16 kHz"}, {0}};
static void graphic_run(PauFx *fx, float *buf, int n) {
  Eq *s = fx->state;
  bool moved = glide(fx, s->seen, &s->ready, 10);
  for (int i = 0; i < 10; i++) {
    if (moved) biquad(&s->b[i], PEAK, 31.25 * (1 << i), s->seen[i], 1.41, fx->rate);
    if (s->seen[i] != 0) biquad_run(&s->b[i], buf, n);
  }
}

/* ---- filters ------------------------------------------------------------------------ */
typedef struct { PauSvf f[2]; PauSvfK k; float seen[2]; bool ready; } Filter;
static size_t filter_size(int rate) { (void)rate; return sizeof(Filter); }
static const PauParam LOW_P[] = {{"hz", 1000, 10, 20000, "cutoff frequency"}, {"q", 0.707f, 0.3f, 20, "resonance"}, {0}};
static void filter_run(PauFx *fx, float *buf, int n, int kind) {
  Filter *s = fx->state;
  if (glide(fx, s->seen, &s->ready, 2)) s->k = pau_svf(s->seen[0], s->seen[1], fx->rate);
  for (int i = 0; i < 2 * n; i++) {
    float x = buf[i], band, low = pau_svf_low(&s->f[i & 1], &s->k, x, &band);
    buf[i] = kind == 0 ? low : kind == 1 ? x - s->k.k * band - low : kind == 2 ? s->k.k * band : x - s->k.k * band;
  }
}
static void lowpass_run(PauFx *fx, float *b, int n) { filter_run(fx, b, n, 0); }
static void highpass_run(PauFx *fx, float *b, int n) { filter_run(fx, b, n, 1); }
static void bandpass_run(PauFx *fx, float *b, int n) { filter_run(fx, b, n, 2); }
static void notch_run(PauFx *fx, float *b, int n) { filter_run(fx, b, n, 3); }

/* ---- reverb: Jezar's public-domain Freeverb --------------------------------------------- */
enum { COMBS = 8, ALLPASSES = 4, SPREAD = 23 };
typedef struct { float *buf; int len, at; float store; } Line;
typedef struct { Line comb[2][COMBS], all[2][ALLPASSES]; float mix; float mem[]; } Reverb;
static const int COMB_LEN[COMBS] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
static const int ALL_LEN[ALLPASSES] = {556, 441, 341, 225};
static int scaled(int len, int rate) { return (int)((int64_t)len * rate / 44100) + 1; }
static size_t reverb_size(int rate) {
  size_t total = 0;
  for (int c = 0; c < 2; c++) {
    for (int i = 0; i < COMBS; i++) total += (size_t)scaled(COMB_LEN[i] + c * SPREAD, rate);
    for (int i = 0; i < ALLPASSES; i++) total += (size_t)scaled(ALL_LEN[i] + c * SPREAD, rate);
  }
  return sizeof(Reverb) + total * sizeof(float);
}
static void reverb_init(PauFx *fx) {
  Reverb *s = fx->state;
  float *m = s->mem;
  for (int c = 0; c < 2; c++) {
    for (int i = 0; i < COMBS; i++) { s->comb[c][i].buf = m; m += s->comb[c][i].len = scaled(COMB_LEN[i] + c * SPREAD, fx->rate); }
    for (int i = 0; i < ALLPASSES; i++) { s->all[c][i].buf = m; m += s->all[c][i].len = scaled(ALL_LEN[i] + c * SPREAD, fx->rate); }
  }
  s->mix = P(3);
}
static const PauParam REVERB_P[] = {
    {"size", 0.6f, 0, 1, "0 is a small room, 1 a cathedral"}, {"damping", 0.5f, 0, 1, "how fast treble dies away"},
    {"width", 1, 0, 1, "stereo width"}, {"mix", 0.3f, 0, 1, "0 is dry, 1 only reverb"}, {0}};
static void reverb_run(PauFx *fx, float *buf, int n) {
  Reverb *s = fx->state;
  float feedback = 0.7f + 0.28f * P(0), damp = 0.4f * P(1), width = P(2), mix = s->mix, dm = (P(3) - mix) / n;
  for (int i = 0; i < n; i++) {
    float in = (buf[2 * i] + buf[2 * i + 1]) * 0.015f, wet[2];
    for (int c = 0; c < 2; c++) {
      float out = 0;
      for (int k = 0; k < COMBS; k++) {
        Line *l = &s->comb[c][k];
        float y = l->buf[l->at];
        l->store = y * (1 - damp) + l->store * damp;
        l->buf[l->at] = in + l->store * feedback;
        if (++l->at == l->len) l->at = 0;
        out += y;
      }
      for (int k = 0; k < ALLPASSES; k++) {
        Line *l = &s->all[c][k];
        float y = l->buf[l->at];
        l->buf[l->at] = out + y * 0.5f;
        if (++l->at == l->len) l->at = 0;
        out = y - out;
      }
      wet[c] = out * 3;
    }
    mix += dm;
    float near = 0.5f + width / 2, far = 0.5f - width / 2;
    buf[2 * i] = buf[2 * i] * (1 - mix) + (wet[0] * near + wet[1] * far) * mix;
    buf[2 * i + 1] = buf[2 * i + 1] * (1 - mix) + (wet[1] * near + wet[0] * far) * mix;
  }
  s->mix = P(3);
}

/* ---- delay ------------------------------------------------------------------------------- */
typedef struct { int len, at; float time, tone[2], mix; float mem[]; } Delay;
enum { DELAY_MAX = 3 };
static size_t delay_size(int rate) { return sizeof(Delay) + (size_t)(rate * DELAY_MAX + 4) * 2 * sizeof(float); }
static void delay_init(PauFx *fx) {
  Delay *s = fx->state;
  s->len = fx->rate * DELAY_MAX + 4;
  s->time = -1;
}
static const PauParam DELAY_P[] = {
    {"time", 0.35f, 0.001f, DELAY_MAX - 0.01f, "seconds between echoes"}, {"feedback", 0.4f, 0, 0.95f, "how many echoes follow"},
    {"mix", 0.35f, 0, 1, "0 is dry, 1 only echoes"}, {"ping_pong", 0, 0, 1, "1 lets echoes jump left and right"},
    {"tone", 6000, 200, 20000, "echoes lose what is above this, in Hz"}, {0}};
static float read_line(const float *mem, int len, int at, float back, int c) {
  float pos = (float)at - back;
  int i = (int)floorf(pos);
  float f = pos - i;
  i = (i % len + len) % len;
  int j = i + 1 == len ? 0 : i + 1;
  return mem[2 * i + c] + f * (mem[2 * j + c] - mem[2 * i + c]);
}
static void delay_run(PauFx *fx, float *buf, int n) {
  Delay *s = fx->state;
  float want = P(0) * fx->rate, fb = P(1), cross = P(3), lp = 1 - expf(-2 * (float)M_PI * P(4) / fx->rate);
  if (s->time < 0) { s->time = want; s->mix = P(2); }
  float mix = s->mix, dm = (P(2) - mix) / n;
  for (int i = 0; i < n; i++) {
    s->time += (want - s->time) * 0.0005f;
    if (fabsf(want - s->time) < 0.01f) s->time = want;
    float e[2];
    for (int c = 0; c < 2; c++) {
      e[c] = read_line(s->mem, s->len, s->at, s->time, c);
      s->tone[c] += lp * (e[c] - s->tone[c]);
    }
    float l = buf[2 * i], r = buf[2 * i + 1], m = (l + r) * 0.5f;
    s->mem[2 * s->at] = l + (m - l) * cross + fb * (s->tone[0] + (s->tone[1] - s->tone[0]) * cross);
    s->mem[2 * s->at + 1] = r * (1 - cross) + fb * (s->tone[1] + (s->tone[0] - s->tone[1]) * cross);
    if (++s->at == s->len) s->at = 0;
    mix += dm;
    buf[2 * i] = l * (1 - mix) + e[0] * mix;
    buf[2 * i + 1] = r * (1 - mix) + e[1] * mix;
  }
  s->mix = P(2);
}

/* ---- chorus --------------------------------------------------------------------------------- */
typedef struct { int len, at; double ph; float depth; float mem[]; } Chorus;
static int chorus_len(int rate) { return rate / 20 + 8; }
static size_t chorus_size(int rate) { return sizeof(Chorus) + (size_t)chorus_len(rate) * 2 * sizeof(float); }
static void chorus_init(PauFx *fx) {
  Chorus *s = fx->state;
  s->len = chorus_len(fx->rate);
  s->depth = P(1);
}
static const PauParam CHORUS_P[] = {
    {"rate", 0.8f, 0.01f, 10, "movements per second"}, {"depth", 3, 0, 12, "movement in milliseconds"}, {"mix", 0.5f, 0, 1, "0 is dry"}, {0}};
static void chorus_run(PauFx *fx, float *buf, int n) {
  Chorus *s = fx->state;
  double dp = P(0) / fx->rate;
  float mix = P(2), ms = fx->rate / 1000.0f;
  for (int i = 0; i < n; i++) {
    s->depth += (P(1) - s->depth) * 0.001f;
    s->mem[2 * s->at] = buf[2 * i];
    s->mem[2 * s->at + 1] = buf[2 * i + 1];
    for (int c = 0; c < 2; c++) {
      double q = s->ph + c * 0.25, q2 = q + 0.5;
      float a = read_line(s->mem, s->len, s->at, ms * (16 + s->depth * pau_sin01(q - (int)q)), c);
      float b = read_line(s->mem, s->len, s->at, ms * (21 + s->depth * pau_sin01(q2 - (int)q2)), c);
      buf[2 * i + c] = buf[2 * i + c] * (1 - mix * 0.5f) + (a + b) * 0.5f * mix;
    }
    if (++s->at == s->len) s->at = 0;
    if ((s->ph += dp) >= 1) s->ph -= 1;
  }
}

/* ---- distortion --------------------------------------------------------------------------------- */
typedef struct { double x[2], f[2]; float tone[2], drive; } Dist;
static size_t dist_size(int rate) { (void)rate; return sizeof(Dist); }
static const PauParam DIST_P[] = {
    {"drive", 18, 0, 48, "amount in dB"}, {"tone", 8000, 200, 20000, "treble limit in Hz"}, {"level", 0.7f, 0, 1, "output level"},
    {"mix", 1, 0, 1, "0 is dry"}, {0}};
static double log_cosh(double x) { x = fabs(x); return x + log1p(exp(-2 * x)) - 0.6931471805599453; }
static void dist_run(PauFx *fx, float *buf, int n) {
  Dist *s = fx->state;
  float want = powf(10, P(0) / 20), lp = 1 - expf(-2 * (float)M_PI * P(1) / fx->rate), level = P(2), mix = P(3);
  if (s->drive == 0) s->drive = want;
  for (int i = 0; i < n; i++) {
    s->drive += (want - s->drive) * 0.002f;
    for (int c = 0; c < 2; c++) {
      /* tanh averaged between two samples (antiderivative antialiasing), so
       * the new overtones do not fold back into audible junk */
      double x = (double)buf[2 * i + c] * s->drive, f = log_cosh(x), d = x - s->x[c];
      double y = fabs(d) < 1e-4 ? tanh((x + s->x[c]) / 2) : (f - s->f[c]) / d;
      s->x[c] = x;
      s->f[c] = f;
      s->tone[c] += lp * ((float)y - s->tone[c]);
      buf[2 * i + c] = buf[2 * i + c] * (1 - mix) + s->tone[c] * level * mix;
    }
  }
}

/* ---- dynamics --------------------------------------------------------------------------------------- */
typedef struct { float reduction, gain; } Comp;
static size_t comp_size(int rate) { (void)rate; return sizeof(Comp); }
static void comp_init(PauFx *fx) { ((Comp *)fx->state)->gain = 1; }
static const PauParam COMP_P[] = {
    {"threshold", -18, -60, 0, "level in dB above which it works"}, {"ratio", 4, 1, 50, "4 means 4 dB over becomes 1 dB over"},
    {"attack", 0.005f, 0.0001f, 1, "seconds to react"}, {"release", 0.12f, 0.005f, 3, "seconds to recover"},
    {"knee", 6, 0, 24, "softness of the threshold in dB"}, {"makeup", 0, -24, 36, "gain afterwards in dB"}, {0}};
static void comp_run(PauFx *fx, float *buf, int n) {
  Comp *s = fx->state;
  float th = P(0), slope = 1 / P(1) - 1, knee = P(4);
  float at = 1 - expf(-1 / (P(2) * fx->rate)), re = 1 - expf(-1 / (P(3) * fx->rate)), makeup = P(5), g = s->reduction;
  for (int i = 0; i < n; i++) {
    float peak = fmaxf(fabsf(buf[2 * i]), fabsf(buf[2 * i + 1]));
    float over = 20 * log10f(peak + 1e-9f) - th, want;
    if (over <= -knee / 2) want = 0;
    else if (over >= knee / 2) want = slope * over;
    else want = slope * (over + knee / 2) * (over + knee / 2) / (2 * knee);
    g += (want - g) * (want < g ? at : re);
    float k = powf(10, (g + makeup) / 20);
    buf[2 * i] *= k;
    buf[2 * i + 1] *= k;
  }
  s->reduction = g;
  A_SET(fx->meter, g);
}

static const PauParam LIMIT_P[] = {{"ceiling", -1, -30, 0, "highest level in dB"}, {"release", 0.1f, 0.005f, 2, "seconds to recover"}, {0}};
static void limiter_run(PauFx *fx, float *buf, int n) {
  Comp *s = fx->state;
  float low = pau_limit(buf, n, &s->gain, powf(10, P(0) / 20), 1 - expf(-1 / (P(1) * fx->rate)));
  A_SET(fx->meter, 20 * log10f(low));
}

const PauFxDef PAU_FX[] = {
    {"eq", "three-band equalizer", EQ_P, eq_size, NULL, eq_run},
    {"band", "one adjustable equalizer band", BAND_P, eq_size, NULL, band_run},
    {"graphic", "ten-band graphic equalizer", GRAPHIC_P, eq_size, NULL, graphic_run},
    {"lowpass", "keeps what is below a frequency", LOW_P, filter_size, NULL, lowpass_run},
    {"highpass", "keeps what is above a frequency", LOW_P, filter_size, NULL, highpass_run},
    {"bandpass", "keeps what is around a frequency", LOW_P, filter_size, NULL, bandpass_run},
    {"notch", "removes what is around a frequency", LOW_P, filter_size, NULL, notch_run},
    {"reverb", "the sound of a room", REVERB_P, reverb_size, reverb_init, reverb_run},
    {"delay", "echoes", DELAY_P, delay_size, delay_init, delay_run},
    {"chorus", "several slightly detuned copies", CHORUS_P, chorus_size, chorus_init, chorus_run},
    {"distortion", "soft-clipping overdrive", DIST_P, dist_size, NULL, dist_run},
    {"compressor", "evens out loud and quiet parts", COMP_P, comp_size, comp_init, comp_run},
    {"limiter", "never louder than a ceiling", LIMIT_P, comp_size, comp_init, limiter_run},
    {0}};
