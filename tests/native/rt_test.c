/* Native tests: the real-time rule, the exact output of the mixer, and the
 * hand-over between threads. Needs no sound hardware. */
#include "../../runtime/pau_io.c"
#undef CHECK

/* ---- the trap: allocation or locking while `inside` a callback ------------------- */
static _Thread_local volatile int inside;
static atomic_int violations;
#if defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#define SANITIZED
#endif
#endif
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#define SANITIZED
#endif
#if defined(__GLIBC__) && !defined(SANITIZED)
#define TRAPPED 1
#include <dlfcn.h>
extern void *__libc_malloc(size_t), *__libc_calloc(size_t, size_t), *__libc_realloc(void *, size_t);
extern void __libc_free(void *);
#define TRAP do { if (inside) atomic_fetch_add(&violations, 1); } while (0)
void *malloc(size_t n) { TRAP; return __libc_malloc(n); }
void *calloc(size_t n, size_t m) { TRAP; return __libc_calloc(n, m); }
void *realloc(void *p, size_t n) { TRAP; return __libc_realloc(p, n); }
void free(void *p) { TRAP; __libc_free(p); }
static int (*real_lock)(pthread_mutex_t *);
int pthread_mutex_lock(pthread_mutex_t *m) {
  TRAP;
  if (!real_lock) real_lock = (int (*)(pthread_mutex_t *))dlsym(RTLD_NEXT, "pthread_mutex_lock");
  return real_lock(m);
}
#else
#define TRAPPED 0
#endif
static void render(float *out, int frames) { inside = 1; pau_render(out, frames); inside = 0; }

static int checks, failures;
#define CHECK(x) do { checks++; if (!(x)) { failures++; printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #x); } } while (0)
#define CLOSE(a, b, e) do { double p_ = (a), q_ = (b); checks++; if (!(fabs(p_ - q_) <= (e))) { failures++; printf("%s:%d: %s is %g, expected %g\n", __FILE__, __LINE__, #a, p_, q_); } } while (0)

enum { RATE = 48000 };
static float out[RATE * 2 * 4];

static PauVoice *play(PauClip *c, PauBus *b, int64_t at) {
  PauVoice *v = pau_voice_new(b);
  v->clip = c;
  v->hi = v->total = c->frames;
  v->src_rate = c->rate;
  v->step = (double)c->rate / pau.rate;
  A_SET(v->start_at, at);
  CHECK(pau_voice_start(v));
  return v;
}
static PauClip *steady(float value, int frames) {
  PauClip *c = pau_clip_new(frames, 1, RATE);
  for (int i = 0; i < frames; i++) c->data[i] = value;
  return c;
}
static double rms(const float *x, int n, int step) {
  double s = 0;
  for (int i = 0; i < n; i++) s += x[i * step] * x[i * step];
  return sqrt(s / n);
}
static void reset(void) { pau_engine_shutdown(); pau_collect(); pau_engine_init(RATE); }

/* ---- mixing ---------------------------------------------------------------------- */
static void test_mix(void) {
  reset();
  PauClip *a = steady(0.25f, 4000), *b = steady(0.5f, 4000);
  PauVoice *va = play(a, pau.master, 0), *vb = play(b, pau.master, 1000);
  A_SET(vb->volume, 0.5f);
  render(out, 6000);
  CLOSE(out[2 * 500], 0.25, 1e-4);
  CLOSE(out[2 * 980], 0.25, 1e-4);          /* b starts exactly at 1000 */
  CLOSE(out[2 * 1050], 0.5, 1e-4);
  CLOSE(out[2 * 1050 + 1], 0.5, 1e-4);
  CLOSE(out[2 * 4500], 0.25, 1e-4);
  CLOSE(out[2 * 5500], 0, 1e-6);
  CHECK(A_LOAD(va->o.dead) && A_LOAD(vb->o.dead));
  CHECK(a->users == 1);
  pau_voice_release(va);
  pau_voice_release(vb);
  pau_collect();
  CHECK(a->users == 0);

  /* a copy at the same rate is the same samples, delayed by nothing */
  PauClip *t = pau_clip_tone(PAU_SINE, 1000, 1000, 0.1, RATE);
  int64_t now = A_GET(pau.now);
  PauVoice *v = play(t, pau.master, now + 7);
  render(out, 4000);
  double worst = 0;
  for (int i = 100; i < 3900; i++) worst = fmax(worst, fabs(out[2 * (i + 7)] - t->data[i]));
  CLOSE(worst, 0, 2e-3);
  pau_voice_stop(v, 0);
  render(out, 2000);
  CHECK(A_LOAD(v->o.dead));
  CLOSE(out[2 * 1999], 0, 1e-9);
  pau_voice_release(v);

  /* pan, mute, solo, sends */
  PauBus *x = pau_bus_new(pau.master), *y = pau_bus_new(pau.master);
  PauClip *lng = steady(0.25f, RATE * 10);
  PauVoice *vx = play(lng, x, 0), *vy = play(lng, y, 0);
  A_SET(x->pan, 1);
  render(out, 4000);
  CLOSE(out[2 * 3999], 0.25, 1e-3);         /* only y on the left */
  CLOSE(out[2 * 3999 + 1], 0.5, 1e-3);
  x->solo = true;
  pau_bus_gates();
  render(out, 4000);
  CLOSE(out[2 * 3999], 0, 1e-4);
  CLOSE(out[2 * 3999 + 1], 0.25, 1e-3);
  x->solo = false;
  x->mute = true;
  pau_bus_gates();
  render(out, 4000);
  CLOSE(out[2 * 3999 + 1], 0.25, 1e-3);
  CHECK(pau_bus_send(x, y, 1) == -1);
  CHECK(pau_bus_send(y, x, 1) == 0);
  x->mute = false;
  pau_bus_gates();
  A_SET(x->pan, 0);
  render(out, 6000);
  CLOSE(out[2 * 5999], 0.75, 1e-3);
  /* the output limiter keeps loud mixes below full scale */
  A_SET(x->volume, 8);
  render(out, 6000);
  double top = 0;
  for (int i = 0; i < 12000; i++) top = fmax(top, fabs(out[i]));
  CHECK(top <= 1.0001);
  pau_bus_remove(x);                       /* takes its sounds with it */
  CHECK(A_LOAD(vx->o.dead) || pau.live);
  pau_voice_release(vx);
  pau_voice_stop(vy, 0.1);
  pau_voice_release(vy);
  pau_bus_remove(y);
  render(out, 9600);
  pau_collect();
  CHECK(lng->users == 0);
  pau_clip_free(a); pau_clip_free(b); pau_clip_free(t); pau_clip_free(lng);
}

static void test_scheduling(void) {
  reset();
  PauSynth *s = pau_synth_new(pau.master);
  A_SET(s->p[SP_ATTACK], 0.0005f);
  A_SET(s->p[SP_RELEASE], 0.005f);
  /* sent out of order; must sound in order and on the exact frame */
  CHECK(pau_note(s, 69, 1, 3000, 0.02));
  CHECK(pau_note(s, 69, 1, 1000, 0.02));
  render(out, 5000);
  int first = -1, second = -1;
  for (int i = 0; i < 5000; i++) {
    if (first < 0 && fabsf(out[2 * i]) > 1e-6f) first = i;
    if (i >= 2990 && second < 0 && fabsf(out[2 * i]) > 1e-3f) second = i;
  }
  CHECK(first >= 1000 && first <= 1002);
  CHECK(second >= 3000 && second < 3012);
  pau_synth_remove(s);
  render(out, 256);
  CHECK(!pau_busy() || A_GET(pau.master->rms) > 0);

  /* every waiting note is accounted for, and too many are refused */
  s = pau_synth_new(pau.master);
  int64_t later = A_GET(pau.now) + 1000000;
  int n = 0;
  while (pau_note(s, 60, 1, later + n, 0.01)) n++;
  CHECK(n >= PAU_EVENTS / 2 - 2 && n <= PAU_EVENTS / 2);
  pau_synth_remove(s);
  CHECK(!pau_busy() || A_GET(pau.master->rms) > 0);
}

/* ---- the real-time rule ------------------------------------------------------------------ */
static void test_no_allocation(void) {
  reset();
  inside = 1;
  void *volatile p = malloc(1); /* volatile, or the compiler removes both */
  free(p);
  inside = 0;
  CHECK(!TRAPPED || atomic_exchange(&violations, 0) == 2); /* the trap itself works */
  PauBus *t[4];
  for (int i = 0; i < 4; i++) t[i] = pau_bus_new(pau.master);
  for (int i = 0; PAU_FX[i].name; i++) CHECK(pau_fx_add(t[i % 4], pau_fx_new(&PAU_FX[i], RATE)));
  PauClip *c = pau_clip_tone(PAU_SAW, 220, 440, 1, 44100);
  char err[256];
  CHECK(pau_clip_save(c, "build/rt_test.wav", "pcm16", err, sizeof err));
  PauVoice *v[24];
  for (int i = 0; i < 24; i++) {
    v[i] = pau_voice_new(t[i % 4]);
    if (i % 6 == 5) { /* streamed */
      int rate;
      int64_t total;
      PauStream *s = pau_stream_open("build/rt_test.wav", 0, &rate, &total, err, sizeof err);
      CHECK(s && rate == 44100 && total == c->frames);
      v[i]->ring = calloc(1, sizeof *v[i]->ring);
      CHECK(pau_ring_init(v[i]->ring, (uint32_t)rate, 2));
      pau_stream_attach(s, v[i]);
    } else { v[i]->clip = c; v[i]->hi = c->frames; }
    v[i]->step = 44100.0 / RATE;
    A_SET(v[i]->loop, i & 1);
    A_SET(v[i]->pitch, 0.5f + 0.1f * i);
    if (i % 3 == 0) { v[i]->distance = 1; v[i]->x = (float)i; pau_voice_place(v[i]); }
    CHECK(pau_voice_start(v[i]));
  }
  PauSynth *s = pau_synth_new(t[0]);
  for (int i = 0; i < 200; i++) CHECK(pau_note(s, 40 + i % 40, 0.8f, i * 400, 0.1));
  CHECK(pau_bus_tap(t[1]) && pau_bus_send(t[1], t[0], 0.5f) == 0);
  bool finite = true;
  for (int i = 0; i < 400; i++) {
    int n = 1 + (i * 37) % 700;
    if (i == 200) { pau_voice_stop(v[1], 0.1); pau_bus_remove(t[2]); pau_synth_remove(s); }
    render(out, n);
    for (int k = 0; k < 2 * n; k++) finite &= isfinite(out[k]) && fabsf(out[k]) <= 1.0001f;
  }
  CHECK(finite);
  CHECK(atomic_load(&violations) == 0);
  CHECK(atomic_load(&pau.faults) == 0);
  for (int i = 0; i < 24; i++) pau_voice_release(v[i]);
  pau_engine_shutdown();
  pau_collect();
  CHECK(c->users == 0);
  pau_clip_free(c);
}

/* ---- threads: one renders without pause, the other builds and tears down ---------------------- */
static atomic_int stop_audio;
static void *audio_thread(void *arg) {
  (void)arg;
  static float buf[512 * 2];
  while (!atomic_load(&stop_audio)) { render(buf, 480); pau_nap(0.0002); }
  return NULL;
}
static void test_threads(void) {
  reset();
  A_STORE(pau.live, 1);
  pthread_t th;
  CHECK(pthread_create(&th, NULL, audio_thread, NULL) == 0);
  PauClip *c = pau_clip_tone(PAU_SINE, 300, 300, 0.05, RATE);
  float bands[2048];
  for (int round = 0; round < 60; round++) {
    PauBus *b = pau_bus_new(pau.master), *k = pau_bus_new(b);
    PauFx *fx = pau_fx_new(&PAU_FX[round % 13], RATE);
    CHECK(b && k && fx && pau_fx_add(k, fx));
    PauSynth *s = pau_synth_new(b);
    PauVoice *v[8];
    for (int i = 0; i < 8; i++) { v[i] = play(c, i & 1 ? b : k, A_GET(pau.now) + i * 100); A_SET(v[i]->volume, 0.1f); }
    for (int i = 0; i < 30; i++) pau_note(s, 60 + i % 12, 0.5f, A_GET(pau.now) + i * 50, 0.01);
    PauTap *t = pau_bus_tap(k);
    pau_nap(0.002);
    pau_tap_read(t, bands, 2048);
    A_SET(fx->p[0], fx->def->params[0].lo);
    pau_voice_stop(v[0], 0.001);
    if (round & 1) pau_fx_remove(fx);
    for (int i = 0; i < 8; i++) pau_voice_release(v[i]);
    pau_synth_remove(s);
    pau_bus_remove(k);
    pau_bus_remove(b);
    pau_collect();
  }
  for (int i = 0; i < 500 && c->users; i++) { pau_nap(0.002); pau_collect(); }
  CHECK(c->users == 0);                  /* everything came back */
  atomic_store(&stop_audio, 1);
  pthread_join(th, NULL);
  A_STORE(pau.live, 0);
  CHECK(atomic_load(&violations) == 0);
  pau_clip_free(c);
}

/* ---- recording: callback -> ring -> io thread -> file ---------------------------------------------- */
static void test_recording(void) {
  char err[512];
  pau_no_prompt();
  CHECK(!pau_mic_open("", 1, RATE, err, sizeof err) && strstr(err, "--allow microphone")); /* refused by default */
  CHECK(!pau_mic_grant("camera", true));
  CHECK(pau_mic_grant("microphone", true));
  CHECK(pau_backend_select("null"));
  CHECK(pau_mic_open("", 1, RATE, err, sizeof err));
  ma_device_stop(&mic.dev);              /* from here the test is the microphone */
  static float in[480];
  CHECK(pau_rec_start("build/rec_test.wav", 0, err, sizeof err));
  CHECK(!pau_rec_start("build/other.wav", 0, err, sizeof err));
  for (int i = 0; i < 100; i++) {
    for (int k = 0; k < 480; k++) in[k] = pau_sin01(fmod((i * 480 + k) * 440.0 / RATE, 1)) * 0.5f;
    inside = 1;
    on_capture(&mic.dev, NULL, in, 480);
    inside = 0;
    pau_nap(0.001);
  }
  CHECK(atomic_load(&violations) == 0);
  PauRecState s;
  pau_rec_state(&s);
  CHECK(s.recording && !s.lost);
  CLOSE(s.seconds, 1, 1e-9);
  CLOSE(s.level, 0.5, 1e-3);
  pau_rec_pause(true);
  inside = 1;
  on_capture(&mic.dev, NULL, in, 480);
  inside = 0;
  CHECK(pau_rec_stop(err, sizeof err));
  CHECK(!pau_rec_stop(err, sizeof err));
  PauClip *c = pau_clip_load("build/rec_test.wav", err, sizeof err);
  CHECK(c && c->frames == 48000 && c->ch == 1 && c->rate == RATE);
  if (c) { CLOSE(rms(c->data, 48000, 1), 0.5 / sqrt(2), 1e-3); CLOSE(pau_pitch(c->data, 4096, RATE, 50, 2000), 440, 1); }
  pau_clip_free(c);
  pau_mic_close();
}

static void test_files(void) {
  char err[512];
  PauClip *c = pau_clip_tone(PAU_SINE, 500, 500, 0.5, RATE);
  static const struct { const char *format; double error; } F[] = {{"pcm16", 1e-4}, {"pcm24", 1e-6}, {"float32", 0}};
  for (int i = 0; i < 3; i++) {
    CHECK(pau_clip_save(c, "build/file_test.wav", F[i].format, err, sizeof err));
    PauClip *d = pau_clip_load("build/file_test.wav", err, sizeof err);
    CHECK(d && d->frames == c->frames);
    double worst = 0;
    for (int64_t k = 0; d && k < d->frames; k++) worst = fmax(worst, fabs(d->data[k] - c->data[k]));
    CLOSE(worst, 0, F[i].error);
    pau_clip_free(d);
  }
  CHECK(!pau_clip_save(c, "build/x.mp3", "pcm16", err, sizeof err) && strstr(err, ".wav"));
  CHECK(!pau_clip_save(c, "build/none/x.wav", "pcm16", err, sizeof err));
  CHECK(!pau_clip_load("build/none.wav", err, sizeof err));
  CHECK(!pau_clip_load("Makefile", err, sizeof err));
  size_t n;
  unsigned char *w = pau_clip_wav(c, &n);
  CHECK(w && n == 44 + 48000 && !memcmp(w, "RIFF", 4));
  free(w);
  /* half the rate and back again: still the same tone */
  PauClip *half = pau_clip_resample(c, 24000, 1), *back = pau_clip_resample(half, RATE, 1);
  double worst = 0;
  for (int i = 200; i < 23000; i++) worst = fmax(worst, fabs(back->data[i] - c->data[i]));
  CLOSE(worst, 0, 5e-3);
  pau_clip_free(c); pau_clip_free(half); pau_clip_free(back);
}

/* ---- effects do what they say -------------------------------------------------------------------------- */
static double through(const char *kind, const char *param, float value, double hz) {
  const PauFxDef *d = pau_fx_find(kind);
  PauFx *fx = pau_fx_new(d, RATE);
  if (param) A_SET(fx->p[pau_param_index(d->params, param)], value);
  static float x[RATE * 2];
  for (int i = 0; i < RATE; i++) x[2 * i] = x[2 * i + 1] = 0.25f * pau_sin01(fmod(i * hz / RATE, 1));
  for (int i = 0; i < RATE; i += 250) CHECK(pau_fx_run(fx, x + 2 * i, 250));
  pau_fx_free(fx);
  return 20 * log10(rms(x + RATE, RATE / 2, 2) / (0.25 / sqrt(2)) + 1e-9);
}
static void test_effects(void) {
  pau_dsp_init();
  CLOSE(through("eq", "low", 12, 50), 12, 0.6);
  CLOSE(through("eq", "low", 12, 5000), 0, 0.3);
  CLOSE(through("eq", "high", -12, 15000), -12, 0.6);
  CLOSE(through("band", "gain", 9, 1000), 9, 0.1);
  CLOSE(through("graphic", "hz1k", 6, 1000), 6, 0.2);
  CHECK(through("lowpass", "hz", 500, 5000) < -35);
  CLOSE(through("lowpass", "hz", 5000, 100), 0, 0.1);
  CHECK(through("highpass", "hz", 2000, 100) < -45);
  CHECK(through("notch", "hz", 1000, 1000) < -40);
  CLOSE(through("bandpass", "hz", 1000, 1000), 0, 0.1);
  /* -12 dB in, threshold -24, ratio 4: 12 dB over becomes 3 dB over */
  CLOSE(through("compressor", "threshold", -24, 1000), -9, 0.8);
  CHECK(through("limiter", "ceiling", -20, 1000) < -7.5);
  for (int i = 0; PAU_FX[i].name; i++) CHECK(through(PAU_FX[i].name, NULL, 0, 440) > -30);
}

int main(void) {
  test_mix();
  test_scheduling();
  test_files();
  test_effects();
  test_no_allocation();
  test_threads();
  test_recording();
  pau_io_shutdown();
  pau_engine_shutdown();
  printf("%d checks, %d failed%s\n", checks, failures, TRAPPED ? "" : " (allocation trap not available here)");
  return failures != 0;
}
