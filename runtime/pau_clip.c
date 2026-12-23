/* Audio in memory: generated waveforms, offline processing, pitch detection.
 * Runs on the script thread only. */
#include "pau.h"

PauClip *pau_clip_new(int64_t frames, int ch, int rate) {
  PauClip *c = calloc(1, sizeof *c);
  if (!c) return NULL;
  c->data = calloc((size_t)(frames > 0 ? frames : 1) * (size_t)ch, sizeof *c->data);
  if (!c->data) { free(c); return NULL; }
  c->frames = frames;
  c->ch = ch;
  c->rate = rate;
  return c;
}
void pau_clip_free(PauClip *c) {
  if (!c) return;
  c->released = true;
  if (c->users) return; /* the last voice using it frees it */
  free(c->data);
  free(c);
}

PauClip *pau_clip_tone(int wave, double hz, double hz_end, double seconds, int rate) {
  pau_dsp_init();
  int64_t n = (int64_t)(seconds * rate + 0.5);
  PauClip *c = pau_clip_new(n, 1, rate);
  if (!c) return NULL;
  uint32_t rng = 0x1234567u;
  double ph = 0;
  for (int64_t i = 0; i < n; i++) {
    /* sweeps are exponential: equal time per octave */
    double f = hz == hz_end ? hz : hz * pow(hz_end / hz, (double)i / n), dt = fmin(f / rate, 0.5);
    c->data[i] = pau_osc(wave, ph, dt, 0.5f, &rng);
    ph += dt;
    ph -= (int)ph;
  }
  return c;
}

/* Small synthesized drum kit, so that programs can make beats without files. */
PauClip *pau_clip_drum(const char *kind, int rate) {
  static const struct { const char *name; float len, f0, f1, drop, tone, tone_decay, noise, noise_decay, hp, lp; } K[] = {
      /*           sec   start end  sweep tone decay noise decay highpass lowpass */
      {"kick",     0.45f, 160,  48, 0.035f, 1.0f, 0.13f, 0.12f, 0.004f, 20,   4000},
      {"snare",    0.30f, 240, 175, 0.020f, 0.5f, 0.06f, 0.65f, 0.075f, 900,  9000},
      {"hat",      0.09f, 0,     0, 1,      0,    1,     0.60f, 0.018f, 7000, 18000},
      {"open_hat", 0.55f, 0,     0, 1,      0,    1,     0.55f, 0.130f, 6500, 18000},
      {"clap",     0.35f, 0,     0, 1,      0,    1,     0.90f, 0.070f, 900,  5000},
      {"tom",      0.40f, 190, 105, 0.060f, 0.9f, 0.12f, 0.05f, 0.010f, 60,   6000},
      {"rim",      0.08f, 1700, 1650, 0.01f, 0.7f, 0.010f, 0.25f, 0.004f, 700, 9000},
  };
  pau_dsp_init();
  for (size_t k = 0; k < sizeof K / sizeof *K; k++) {
    if (strcmp(K[k].name, kind)) continue;
    int64_t n = (int64_t)(K[k].len * rate);
    PauClip *c = pau_clip_new(n, 1, rate);
    if (!c) return NULL;
    uint32_t rng = 0xC0FFEEu + (uint32_t)k;
    double ph = 0;
    PauSvf hs = {0, 0}, ls = {0, 0};
    PauSvfK hp = pau_svf(K[k].hp, 0.8f, rate), lp = pau_svf(K[k].lp, 0.7f, rate);
    bool clap = !strcmp(kind, "clap");
    for (int64_t i = 0; i < n; i++) {
      float t = (float)i / rate, band, x = pau_noise(&rng);
      float e = expf(-t / K[k].noise_decay);
      if (clap && t < 0.03f) e = expf(-fmodf(t, 0.01f) / 0.003f); /* several hands */
      float low = pau_svf_low(&hs, &hp, x, &band);
      x = pau_svf_low(&ls, &lp, x - hp.k * band - low, &band) * K[k].noise * e;
      if (K[k].tone > 0) {
        double f = K[k].f1 + (K[k].f0 - K[k].f1) * expf(-t / K[k].drop);
        x += pau_sin01(ph) * K[k].tone * expf(-t / K[k].tone_decay);
        ph += f / rate;
        ph -= (int)ph;
      }
      float edge = fminf(1, (float)(n - i) / (0.005f * rate)); /* ends at zero */
      c->data[i] = pau_clampf(x * edge, -1, 1);
    }
    return c;
  }
  return NULL;
}

/* New sample rate and/or speed, through the same filter the mixer uses. */
PauClip *pau_clip_resample(const PauClip *c, int rate, double speed) {
  pau_dsp_init();
  double step = (double)c->rate / rate * speed;
  int64_t n = (int64_t)ceil(c->frames / step);
  PauClip *o = pau_clip_new(n, c->ch, rate);
  if (!o) return NULL;
  float in[(PAU_TAPS + PAU_CHUNK + 2) * 2], out[PAU_CHUNK * 2];
  int lead = PAU_TAPS / 2 - 1;
  int block = step > 1 ? (int)(PAU_CHUNK / step) : PAU_CHUNK;
  if (block < 1) block = 1;
  for (int64_t at = 0; at < n; at += block) {
    int m = (int)(n - at < block ? n - at : block);
    double pos = at * step;
    int64_t base = (int64_t)pos;
    int need = PAU_TAPS + (int)(pos - base + m * step) + 1;
    for (int i = 0; i < need; i++) {
      int64_t f = base - lead + i;
      bool ok = f >= 0 && f < c->frames;
      in[2 * i] = ok ? c->data[f * c->ch] : 0;
      in[2 * i + 1] = ok ? c->data[f * c->ch + c->ch - 1] : 0;
    }
    pau_interpolate(in, pos - base, step, out, m);
    for (int i = 0; i < m; i++) {
      o->data[(at + i) * o->ch] = out[2 * i];
      if (o->ch == 2) o->data[(at + i) * 2 + 1] = out[2 * i + 1];
    }
  }
  return o;
}

/* Runs a clip through an effect; `tail` keeps that many seconds of ringing. */
PauClip *pau_clip_effect(const PauClip *c, PauFx *fx, double tail) {
  int64_t n = c->frames + (int64_t)(tail * c->rate);
  PauClip *o = pau_clip_new(n, 2, c->rate);
  if (!o) return NULL;
  for (int64_t i = 0; i < c->frames; i++) {
    o->data[2 * i] = c->data[i * c->ch];
    o->data[2 * i + 1] = c->data[i * c->ch + c->ch - 1];
  }
  for (int64_t i = 0; i < n; i += PAU_CHUNK) pau_fx_run(fx, o->data + 2 * i, (int)(n - i < PAU_CHUNK ? n - i : PAU_CHUNK));
  return o;
}

/* The YIN method: how well the signal matches itself, shifted by one period.
 * 0 when there is no clear pitch. */
double pau_pitch(const float *x, int n, int rate, double lo, double hi) {
  int max = (int)(rate / lo) + 2, min = (int)(rate / hi);
  if (min < 2) min = 2;
  if (max > n / 2) max = n / 2;
  if (max <= min + 2) return 0;
  double *d = malloc((size_t)(max + 1) * sizeof *d), sum = 0, power = 0, found = 0;
  if (!d) return 0;
  int w = n - max;
  for (int i = 0; i < w; i++) power += x[i] * x[i];
  d[0] = 1;
  for (int t = 1; t <= max; t++) {
    double e = 0;
    for (int i = 0; i < w; i++) { double q = x[i] - x[i + t]; e += q * q; }
    sum += e;
    d[t] = sum > 0 ? e * t / sum : 1;
  }
  if (power / w > 1e-8)
    for (int t = min; t < max; t++) {
      if (d[t] > 0.15) continue;
      while (t + 1 < max && d[t + 1] < d[t]) t++;
      double a = d[t - 1], b = d[t], c = d[t + 1], q = a - 2 * b + c;
      found = rate / (t + (q > 1e-12 ? 0.5 * (a - c) / q : 0));
      break;
    }
  free(d);
  return found;
}
