/* What POORIA programs see: checks arguments, turns handles into objects and
 * errors into POORIA errors. Runs on the script thread only.
 *
 * A Func value can call a native without the compiler's type checks, so every
 * argument is validated here. Objects are Int handles made of a slot and a
 * generation: using something that was removed raises an error instead of
 * touching freed memory. */
#include "pau_natives.h"

#include <stdio.h>

#include "kiss_fftr.h"

#define FN(name) static Value name(VM *vm, Value *a, int argc)
#define NUM(i) arg_num(vm, a, i, argc)
#define INT(i) arg_int(vm, a, i, argc)
#define BOOL(i) arg_bool(vm, a, i, argc)
#define TEXT(i) arg_text(vm, a, i, argc)
#define LIST(i) arg_list(vm, a, i, argc)
#define MAP(i) arg_map(vm, a, i, argc)
#define CHECK do { if (vm->has_error) return val_nil(); } while (0)
#define FAIL(kind, ...) do { vm_raise_msg(vm, kind, __VA_ARGS__); return val_nil(); } while (0)
#define VOID (void)a; (void)argc; return val_nil()

/* ---- arguments ----------------------------------------------------------------- */
static void bad(VM *vm, int i, const char *want) {
  if (!vm->has_error) vm_raise_msg(vm, "type", "argument %d must be %s", i + 1, want);
}
static double arg_num(VM *vm, Value *a, int i, int argc) {
  double x = i < argc && a[i].tag == VAL_NUM ? a[i].n : i < argc && a[i].tag == VAL_INT ? (double)a[i].i : NAN;
  if (isfinite(x)) return x;
  bad(vm, i, "a finite number");
  return 0;
}
static int64_t arg_int(VM *vm, Value *a, int i, int argc) {
  if (i < argc && a[i].tag == VAL_INT) return a[i].i;
  bad(vm, i, "an Int");
  return 0;
}
static bool arg_bool(VM *vm, Value *a, int i, int argc) {
  if (i < argc && a[i].tag == VAL_BOOL) return a[i].b;
  bad(vm, i, "a Bool");
  return false;
}
static const char *arg_text(VM *vm, Value *a, int i, int argc) {
  if (i < argc && is_obj(a[i], OBJ_STR)) {
    Str *s = (Str *)a[i].o;
    if (strlen(s->bytes) == (size_t)s->len) return s->bytes;
  }
  bad(vm, i, "a Text without zero bytes");
  return "";
}
static List *arg_list(VM *vm, Value *a, int i, int argc) {
  if (i < argc && is_obj(a[i], OBJ_LIST)) return (List *)a[i].o;
  bad(vm, i, "a List");
  return NULL;
}
static Map *arg_map(VM *vm, Value *a, int i, int argc) {
  if (i < argc && is_obj(a[i], OBJ_MAP)) return (Map *)a[i].o;
  bad(vm, i, "a Map");
  return NULL;
}
static float *arg_samples(VM *vm, Value *a, int i, int argc, int extra) {
  List *l = LIST(i);
  if (!l) return NULL;
  float *x = calloc((size_t)(l->len + extra + 1), sizeof *x);
  if (!x) { vm_raise_msg(vm, "audio", "out of memory"); return NULL; }
  for (int k = 0; k < l->len; k++) {
    Value v = l->items[k];
    double d = v.tag == VAL_NUM ? v.n : v.tag == VAL_INT ? (double)v.i : NAN;
    if (!isfinite(d)) { free(x); bad(vm, i, "a list of finite numbers"); return NULL; }
    x[k] = (float)d;
  }
  return x;
}

static Value text(VM *vm, const char *s) { return val_obj(str_new(vm, s, (int)strlen(s))); }
static List *list(VM *vm, int cap) {
  List *l = list_new(vm, cap);
  vm->tmp_roots[vm->n_tmp_roots++] = val_obj(l);
  return l;
}
static Value finish(VM *vm, List *l) { vm->n_tmp_roots--; return val_obj(l); }
static void add_text(VM *vm, List *l, const char *s) {
  Value v = text(vm, s);
  vm->tmp_roots[vm->n_tmp_roots++] = v;
  list_push_value(vm, l, v);
  vm->n_tmp_roots--;
}
static Value numbers(VM *vm, const float *x, int n) {
  List *l = list(vm, n);
  for (int i = 0; i < n; i++) list_push_value(vm, l, val_num(x[i]));
  return finish(vm, l);
}

/* ---- handles --------------------------------------------------------------------- */
enum { H_CLIP, H_VOICE, H_BUS, H_FX, H_SYNTH, H_MIDI, H_KINDS };
static const char *H_NAME[] = {"clip", "sound", "track", "effect", "synth", "MIDI port"};
typedef struct { void *p; uint32_t gen; } Slot;
static struct { Slot *s; int cap; } pool[H_KINDS];

static int64_t handle_of(int kind, int slot) { return ((int64_t)(pool[kind].s[slot].gen & 0x7FFFFFFF) << 24) | (slot + 1); }
static int64_t handle_new(int kind, void *p) {
  int i = 0;
  while (i < pool[kind].cap && pool[kind].s[i].p) i++;
  if (i == pool[kind].cap) {
    int cap = i ? i * 2 : 64;
    Slot *s = cap < 1 << 24 ? realloc(pool[kind].s, (size_t)cap * sizeof *s) : NULL;
    if (!s) return 0;
    memset(s + i, 0, (size_t)(cap - i) * sizeof *s);
    pool[kind].s = s;
    pool[kind].cap = cap;
  }
  pool[kind].s[i].p = p;
  return handle_of(kind, i);
}
static Slot *handle_slot(int kind, int64_t h) {
  int i = (int)(h & 0xFFFFFF) - 1;
  if (i < 0 || i >= pool[kind].cap || !pool[kind].s[i].p || handle_of(kind, i) != h) return NULL;
  return &pool[kind].s[i];
}
static void handle_drop(Slot *s) { s->p = NULL; s->gen++; }
static void *need(VM *vm, int kind, int64_t h) {
  if (vm->has_error) return NULL;
  Slot *s = handle_slot(kind, h);
  if (!s) vm_raise_msg(vm, "audio", "this %s was removed or never existed", H_NAME[kind]);
  return s ? s->p : NULL;
}
#define CLIP(i) ((PauClip *)need(vm, H_CLIP, INT(i)))
#define FX(i) ((PauFx *)need(vm, H_FX, INT(i)))
#define SYNTH(i) ((PauSynth *)need(vm, H_SYNTH, INT(i)))
#define MIDI(i) ((PauMidi *)need(vm, H_MIDI, INT(i)))
#define BUS(i) bus_arg(vm, INT(i))

/* What a sound was started from, so that it can start again elsewhere. */
typedef struct {
  PauVoice *v;
  char *path;               /* streamed file */
  PauClip *clip;            /* its handle may be dropped while the voice plays */
  bool monitor;
} Sound;

/* ---- engine ------------------------------------------------------------------------- */
static struct {
  bool tried, offline, forced, in_shutdown;
  char device[256];
  int latency, rate;
  PauWriter *out;
  char out_path[1024];
  double limit;
  int argc;
  char **argv;
} g = {.latency = 60, .rate = 48000};

static char cli_render[1024];
static double cli_seconds;

static bool engine(VM *vm) {
  if (vm->has_error) return false;
  static bool hooked;
  if (!hooked) { hooked = true; atexit(pau_shutdown); pau_catch_interrupt(); }
  if (!pau.master && !pau_engine_init(g.rate)) { vm_raise_msg(vm, "audio", "out of memory"); return false; }
  if (*cli_render && !g.offline) {
    char err[512];
    g.forced = true;
    if (!pau_render_to(cli_render, g.rate, cli_seconds, err, sizeof err)) { vm_raise_msg(vm, "file", "%s", err); return false; }
  }
  return true;
}
/* Something is about to sound: opens the output the first time. */
static bool sounding(VM *vm) {
  if (!engine(vm)) return false;
  if (g.offline || A_LOAD(pau.live)) return true;
  char err[512];
  if (pau_device_start(g.device, g.latency, err, sizeof err)) return true;
  vm_raise_msg(vm, "device", "%s", err);
  return false;
}
static PauBus *bus_arg(VM *vm, int64_t h) {
  if (!engine(vm)) return NULL;
  return h ? need(vm, H_BUS, h) : pau.master;
}

/* 1: rendering instead of playing */
int pau_render_to(const char *path, int rate, double seconds, char *err, size_t n) {
  if (g.offline) { snprintf(err, n, "already rendering to '%s'", g.out_path); return 0; }
  if (A_LOAD(pau.live)) { snprintf(err, n, "rendering must be chosen before anything plays"); return 0; }
  if (!pau.master && !pau_engine_init(rate)) { snprintf(err, n, "out of memory"); return 0; }
  g.out = pau_writer_open(path, "pcm16", 2, pau.rate, err, n);
  if (!g.out) return 0;
  snprintf(g.out_path, sizeof g.out_path, "%s", path);
  g.offline = true;
  g.limit = seconds;
  return 1;
}
/* false: the file could not be written, or the time limit was reached */
static bool render(int64_t frames) {
  float buf[PAU_CHUNK * 2];
  while (frames > 0) {
    if (g.limit > 0 && (double)A_GET(pau.now) / pau.rate >= g.limit) return false;
    int n = frames < PAU_CHUNK ? (int)frames : PAU_CHUNK;
    pau_streams_pump();
    pau_render(buf, n);
    if (g.out && !pau_writer_write(g.out, buf, n)) return false;
    frames -= n;
    if (atomic_load(&pau_interrupted)) return false;
  }
  return true;
}
int pau_render_finish(double tail, char *err, size_t n) {
  if (!g.offline) { snprintf(err, n, "nothing is being rendered"); return 0; }
  int64_t most = (int64_t)(tail * pau.rate);
  /* echoes may still come after a silence, so silence is only written once
   * something follows it */
  float buf[PAU_CHUNK * 2];
  static const float nothing[PAU_CHUNK * 2];
  int64_t silent = 0;
  for (; most > 0 && pau_busy() && !atomic_load(&pau_interrupted); most -= PAU_CHUNK) {
    if (g.limit > 0 && (double)A_GET(pau.now) / pau.rate >= g.limit) break;
    pau_streams_pump();
    pau_render(buf, PAU_CHUNK);
    float top = 0;
    for (int i = 0; i < PAU_CHUNK * 2; i++) top = fmaxf(top, fabsf(buf[i]));
    if (top < 2e-5f) { silent++; continue; }
    for (; silent; silent--) pau_writer_write(g.out, nothing, PAU_CHUNK);
    pau_writer_write(g.out, buf, PAU_CHUNK);
  }
  bool ok = pau_writer_close(g.out);
  g.out = NULL;
  g.offline = false;
  if (!ok) snprintf(err, n, "could not write all of '%s' (disk full?)", g.out_path);
  return ok;
}

/* Ends the program from inside a wait when Ctrl+C was pressed. */
static bool interrupted(VM *vm) {
  if (!atomic_load(&pau_interrupted)) return false;
  vm->exit_requested = 1;
  vm->exit_code = 130;
  return true;
}
static void pass_time(VM *vm, double seconds) {
  if (seconds <= 0) return;
  if (g.offline) {
    int64_t n = (int64_t)(seconds * pau.rate + 0.5);
    /* always at least one frame, so that waiting for a time does reach it */
    if (!render(n ? n : 1) && !interrupted(vm)) {
      if (g.limit > 0) { vm->exit_requested = 1; vm->exit_code = 0; }
      else vm_raise_msg(vm, "file", "could not write '%s' (disk full?)", g.out_path);
    }
    return;
  }
  for (double end = pau_clock() + seconds, left; (left = end - pau_clock()) > 0 && !interrupted(vm);) pau_nap(left < 0.02 ? left : 0.02);
}

static void sound_forget(Sound *s) {
  if (s->monitor) pau_mic_monitor(NULL);
  pau_voice_release(s->v);
  free(s->path);
  free(s);
}
/* Finished sounds give their memory back. */
static void sweep(void) {
  for (int i = 0; i < pool[H_VOICE].cap; i++) {
    Sound *s = pool[H_VOICE].s[i].p;
    if (s && A_LOAD(s->v->o.dead)) { sound_forget(s); handle_drop(&pool[H_VOICE].s[i]); }
  }
  pau_collect();
}
/* A sound that has ended is not an error: it simply is not there any more. */
static Sound *sound(VM *vm, int64_t h) {
  if (vm->has_error) return NULL;
  sweep();
  Slot *s = handle_slot(H_VOICE, h);
  return s ? s->p : NULL;
}

void pau_shutdown(void) {
  if (g.in_shutdown) return;
  g.in_shutdown = true;
  atomic_store(&pau_closing, 1);
  pau_keys_close();
  if (g.offline) {
    char err[512] = "";
    if (!pau_render_finish(g.forced && !atomic_load(&pau_interrupted) ? 30 : 0, err, sizeof err)) fprintf(stderr, "%s\n", err);
  }
  pau_midi_shutdown();
  if (pool[H_VOICE].cap && A_LOAD(pau.live) && !atomic_load(&pau_interrupted)) {
    /* a short fade instead of a click */
    for (int i = 0; i < pool[H_VOICE].cap; i++) if (pool[H_VOICE].s[i].p) pau_voice_stop(((Sound *)pool[H_VOICE].s[i].p)->v, 0.02);
    pau_nap(0.05);
  }
  pau_io_shutdown();
  for (int i = 0; i < pool[H_VOICE].cap; i++) if (pool[H_VOICE].s[i].p) sound_forget(pool[H_VOICE].s[i].p);
  pau_engine_shutdown();
  for (int i = 0; i < pool[H_CLIP].cap; i++) pau_clip_free(pool[H_CLIP].s[i].p);
  for (int i = 0; i < H_KINDS; i++) { free(pool[i].s); pool[i].s = NULL; pool[i].cap = 0; }
}

/* ---- Studio ------------------------------------------------------------------------------ */
FN(studio_open) {
  const char *device = TEXT(0);
  double ms = NUM(1);
  int64_t rate = INT(2);
  CHECK;
  if (A_LOAD(pau.live)) FAIL("audio", "the audio output is already open");
  if (rate && (rate < 8000 || rate > 192000)) FAIL("value", "the sample rate must be 8000 to 192000");
  if (rate && pau.master && rate != pau.rate) FAIL("audio", "choose the sample rate before creating sounds and tracks");
  snprintf(g.device, sizeof g.device, "%s", device);
  if (ms > 0) g.latency = (int)(ms < 6 ? 6 : ms > 1000 ? 1000 : ms);
  if (rate) g.rate = (int)rate;
  sounding(vm);
  VOID;
}
FN(studio_close) { pau_device_stop(); (void)vm; VOID; }
FN(studio_is_open) { (void)vm; (void)a; (void)argc; return val_bool(A_LOAD(pau.live)); }
FN(studio_is_rendering) { (void)a; (void)argc; engine(vm); return val_bool(g.offline); }
FN(studio_devices) {
  (void)a; (void)argc;
  PauDevice *d = NULL;
  char err[512];
  int n = pau_devices(&d, err, sizeof err);
  if (n < 0) FAIL("device", "%s", err);
  List *l = list(vm, n * 5);
  for (int i = 0; i < n; i++) {
    add_text(vm, l, d[i].name);
    list_push_value(vm, l, val_bool(d[i].output));
    list_push_value(vm, l, val_bool(d[i].is_default));
    list_push_value(vm, l, val_int(d[i].channels));
    list_push_value(vm, l, val_int(d[i].rate));
  }
  free(d);
  return finish(vm, l);
}
FN(studio_info) {
  int64_t what = INT(0);
  CHECK;
  char name[256], backend[64];
  double ms;
  pau_device_info(name, sizeof name, backend, sizeof backend, &ms);
  return text(vm, what ? backend : name);
}
FN(studio_now) { (void)a; (void)argc; if (!engine(vm)) return val_nil(); return val_num((double)A_LOAD(pau.now) / pau.rate); }
FN(studio_rate) { (void)a; (void)argc; if (!engine(vm)) return val_nil(); return val_int(pau.rate); }
FN(studio_wait) { double s = NUM(0); CHECK; if (engine(vm)) pass_time(vm, s); VOID; }
FN(studio_playing) { (void)a; (void)argc; (void)vm; sweep(); return val_int(pau_active_voices()); }
FN(studio_render) {
  const char *path = TEXT(0);
  CHECK;
  char err[512];
  if (!engine(vm)) return val_nil();
  if (!g.forced && !pau_render_to(path, g.rate, 0, err, sizeof err)) FAIL("file", "%s", err);
  VOID;
}
FN(studio_finish) {
  double tail = NUM(0);
  CHECK;
  char err[512];
  if (!g.forced && !pau_render_finish(tail, err, sizeof err)) FAIL("file", "%s", err);
  VOID;
}
/* callbacks, late, underruns, limited, faults, load, highest load, latency */
FN(studio_stats) {
  (void)a; (void)argc;
  char x[4], y[4];
  double ms;
  pau_device_info(x, sizeof x, y, sizeof y, &ms);
  float v[] = {(float)A_GET(pau.callbacks), (float)A_GET(pau.late), (float)A_GET(pau.underruns), (float)A_GET(pau.limited),
               (float)A_GET(pau.faults), A_GET(pau.load), A_GET(pau.load_max), (float)(ms / 1000)};
  return numbers(vm, v, 8);
}
FN(studio_listener) {
  double x = NUM(0), y = NUM(1), z = NUM(2), yaw = NUM(3);
  CHECK;
  pau_listener((float)x, (float)y, (float)z, (float)(yaw * M_PI / 180));
  sweep();
  for (int i = 0; i < pool[H_VOICE].cap; i++) {
    Sound *s = pool[H_VOICE].s[i].p;
    if (s && s->v->spatial) pau_voice_place(s->v);
  }
  VOID;
}
FN(studio_args) {
  (void)a; (void)argc;
  List *l = list(vm, g.argc);
  for (int i = 0; i < g.argc; i++) add_text(vm, l, g.argv[i]);
  return finish(vm, l);
}
void pau_set_args(int argc, char **argv) { g.argc = argc; g.argv = argv; }
void pau_set_render(const char *path, double seconds) { snprintf(cli_render, sizeof cli_render, "%s", path); cli_seconds = seconds; }
void pau_set_output(const char *device, int latency) {
  if (device) snprintf(g.device, sizeof g.device, "%s", device);
  if (latency) g.latency = latency;
}

/* ---- clips ----------------------------------------------------------------------------------- */
static Value new_clip(VM *vm, PauClip *c) {
  int64_t h = c ? handle_new(H_CLIP, c) : 0;
  if (!h) { pau_clip_free(c); FAIL("audio", "not enough memory for this sound"); }
  return val_int(h);
}
static bool good_length(VM *vm, double seconds, double most) {
  if (!vm->has_error && !(seconds > 0 && seconds <= most)) vm_raise_msg(vm, "value", "the length must be above 0 and at most %g seconds", most);
  return !vm->has_error;
}
FN(clip_load) {
  const char *path = TEXT(0);
  CHECK;
  char err[1200];
  PauClip *c = pau_clip_load(path, err, sizeof err);
  if (!c) FAIL("file", "%s", err);
  return new_clip(vm, c);
}
FN(clip_tone) {
  const char *wave = TEXT(0);
  double from = NUM(1), to = NUM(2), seconds = NUM(3);
  if (!good_length(vm, seconds, 3600) || !engine(vm)) return val_nil();
  int w = pau_wave_index(wave);
  if (w < 0) FAIL("value", "unknown wave '%s' (sine, triangle, square, saw or noise)", wave);
  if (from <= 0 || to <= 0) FAIL("value", "the frequency must be above 0");
  PauClip *c = pau_clip_tone(w, from, to, seconds, pau.rate);
  /* a full-scale tone is unpleasantly loud, so these are half as high */
  for (int64_t i = 0; c && i < c->frames; i++) c->data[i] *= 0.5f;
  return new_clip(vm, c);
}
FN(clip_drum) {
  const char *kind = TEXT(0);
  CHECK;
  if (!engine(vm)) return val_nil();
  PauClip *c = pau_clip_drum(kind, pau.rate);
  if (!c) FAIL("value", "unknown drum '%s' (kick, snare, hat, open_hat, clap, tom or rim)", kind);
  return new_clip(vm, c);
}
FN(clip_silence) {
  double seconds = NUM(0);
  if (!good_length(vm, seconds, 3600) || !engine(vm)) return val_nil();
  return new_clip(vm, pau_clip_new((int64_t)(seconds * pau.rate), 2, pau.rate));
}
FN(clip_from) {
  int64_t channels = INT(1), rate = INT(2);
  CHECK;
  if (channels < 1 || channels > 2) FAIL("value", "channels must be 1 or 2");
  if (rate < 1000 || rate > 384000) FAIL("value", "the sample rate must be 1000 to 384000");
  float *x = arg_samples(vm, a, 0, argc, 0);
  if (!x) return val_nil();
  PauClip *c = pau_clip_new(((List *)a[0].o)->len / channels, (int)channels, (int)rate);
  if (c) memcpy(c->data, x, (size_t)c->frames * channels * sizeof *x);
  free(x);
  return new_clip(vm, c);
}
FN(clip_count) { /* 1 rate, 2 channels, 3 frames */
  PauClip *c = CLIP(0);
  int64_t what = INT(1);
  CHECK;
  return val_int(what == 1 ? c->rate : what == 2 ? c->ch : c->frames);
}
FN(clip_info) { /* 0 seconds, 4 peak, 5 rms */
  PauClip *c = CLIP(0);
  int64_t what = INT(1);
  CHECK;
  double peak = 0, sum = 0;
  if (what >= 4)
    for (int64_t i = 0; i < c->frames * c->ch; i++) { peak = fmax(peak, fabs(c->data[i])); sum += (double)c->data[i] * c->data[i]; }
  switch (what) {
    case 0: return val_num((double)c->frames / c->rate);
    case 4: return val_num(peak);
    default: return val_num(c->frames ? sqrt(sum / (double)(c->frames * c->ch)) : 0);
  }
}
/* seconds -> frames inside the clip; to <= 0 is the end */
static void range(const PauClip *c, double from, double to, int64_t *lo, int64_t *hi) {
  double end = (double)c->frames / c->rate;
  if (to <= 0 || to > end) to = end;
  if (from < 0) from = 0;
  *hi = to >= end ? c->frames : (int64_t)(to * c->rate + 0.5);
  *lo = from >= to ? *hi : (int64_t)(from * c->rate + 0.5);
}
FN(clip_samples) {
  PauClip *c = CLIP(0);
  double from = NUM(1), to = NUM(2);
  CHECK;
  int64_t lo, hi;
  range(c, from, to, &lo, &hi);
  if ((hi - lo) * c->ch > 20000000) FAIL("value", "ask for a shorter part: this would be more than 20 million numbers");
  return numbers(vm, c->data + lo * c->ch, (int)((hi - lo) * c->ch));
}
FN(clip_save) {
  PauClip *c = CLIP(0);
  const char *path = TEXT(1), *format = TEXT(2);
  CHECK;
  char err[1200];
  if (!pau_clip_save(c, path, format, err, sizeof err)) FAIL("file", "%s", err);
  VOID;
}
FN(clip_wav) {
  PauClip *c = CLIP(0);
  CHECK;
  size_t n = 0;
  unsigned char *b = pau_clip_wav(c, &n);
  if (!b) FAIL("audio", "this sound is too long for a WAV in memory");
  if (n > 64u << 20) { free(b); FAIL("audio", "a WAV in memory can have at most 64 MB"); }
  List *l = list(vm, (int)n);
  for (size_t i = 0; i < n; i++) list_push_value(vm, l, val_int(b[i]));
  free(b);
  return finish(vm, l);
}
FN(clip_unload) {
  int64_t h = INT(0);
  PauClip *c = need(vm, H_CLIP, h);
  CHECK;
  handle_drop(handle_slot(H_CLIP, h));
  pau_clip_free(c);
  VOID;
}
FN(clip_cut) {
  PauClip *c = CLIP(0);
  double from = NUM(1), to = NUM(2);
  CHECK;
  int64_t lo, hi;
  range(c, from, to, &lo, &hi);
  PauClip *o = pau_clip_new(hi - lo, c->ch, c->rate);
  if (o) memcpy(o->data, c->data + lo * c->ch, (size_t)(hi - lo) * c->ch * sizeof *o->data);
  return new_clip(vm, o);
}
/* `b` starts `at` seconds into `a`; both are kept. */
FN(clip_mix) {
  PauClip *x = CLIP(0), *y = CLIP(1), *other = NULL;
  double at = NUM(2), level = NUM(3);
  CHECK;
  if (at < 0 || at > 36000) FAIL("value", "the position must be 0 to 36000 seconds");
  if (y->rate != x->rate && !(other = y = pau_clip_resample(y, x->rate, 1))) FAIL("audio", "out of memory");
  int64_t off = (int64_t)(at * x->rate + 0.5), n = off + y->frames > x->frames ? off + y->frames : x->frames;
  int ch = x->ch > y->ch ? x->ch : y->ch;
  PauClip *o = pau_clip_new(n, ch, x->rate);
  if (o) {
    for (int64_t i = 0; i < x->frames; i++) for (int c = 0; c < ch; c++) o->data[i * ch + c] = x->data[i * x->ch + (c < x->ch ? c : 0)];
    for (int64_t i = 0; i < y->frames; i++) for (int c = 0; c < ch; c++) o->data[(i + off) * ch + c] += (float)level * y->data[i * y->ch + (c < y->ch ? c : 0)];
  }
  pau_clip_free(other);
  return new_clip(vm, o);
}
/* gain from `from` at the start of the range to `to` at its end */
FN(clip_gain) {
  PauClip *c = CLIP(0);
  double g0 = NUM(1), g1 = NUM(2), in = NUM(3), out = NUM(4);
  CHECK;
  PauClip *o = pau_clip_new(c->frames, c->ch, c->rate);
  if (!o) FAIL("audio", "out of memory");
  double ni = in * c->rate, no = out * c->rate;
  for (int64_t i = 0; i < c->frames; i++) {
    double k = g0 + (g1 - g0) * (c->frames > 1 ? (double)i / (double)(c->frames - 1) : 0);
    if (i < ni) k *= i / ni;
    if (c->frames - 1 - i < no) k *= (c->frames - 1 - i) / no;
    for (int q = 0; q < c->ch; q++) o->data[i * c->ch + q] = (float)(c->data[i * c->ch + q] * k);
  }
  return new_clip(vm, o);
}
FN(clip_reverse) {
  PauClip *c = CLIP(0);
  CHECK;
  PauClip *o = pau_clip_new(c->frames, c->ch, c->rate);
  if (o) for (int64_t i = 0; i < c->frames; i++) memcpy(o->data + i * c->ch, c->data + (c->frames - 1 - i) * c->ch, (size_t)c->ch * sizeof *o->data);
  return new_clip(vm, o);
}
FN(clip_resample) {
  PauClip *c = CLIP(0);
  int64_t rate = INT(1);
  double speed = NUM(2);
  CHECK;
  if (!rate) rate = c->rate;
  if (rate < 1000 || rate > 384000) FAIL("value", "the sample rate must be 1000 to 384000");
  if (speed < 0.01 || speed > 100) FAIL("value", "the speed must be 0.01 to 100");
  return new_clip(vm, pau_clip_resample(c, (int)rate, speed));
}
/* {"name": number} pairs; the wave settings of a synth also take wave names. */
static bool settings(VM *vm, const PauParam *params, AFloat *p, Map *m, const char *what) {
  for (int i = 0; m && i < m->cap; i++) {
    if (m->state[i] != 1) continue;
    const char *name = arg_text(vm, m->keys, i, m->cap);
    if (vm->has_error) return false;
    int k = pau_param_index(params, name);
    if (k < 0) {
      char all[512] = "";
      for (int q = 0; params[q].name; q++) snprintf(all + strlen(all), sizeof all - strlen(all), "%s%s", q ? ", " : "", params[q].name);
      vm_raise_msg(vm, "value", "'%s' has no setting '%s' (it has: %s)", what, name, all);
      return false;
    }
    Value v = m->vals[i];
    double x = v.tag == VAL_NUM ? v.n : v.tag == VAL_INT ? (double)v.i : NAN;
    if (is_obj(v, OBJ_STR) && params == PAU_SYNTH_PARAMS && k <= SP_WAVE2) {
      const char *w = ((Str *)v.o)->bytes;
      if (pau_wave_index(w) < 0) { vm_raise_msg(vm, "value", "unknown wave '%s' (sine, triangle, square, saw or noise)", w); return false; }
      x = pau_wave_index(w);
    }
    if (!(x >= params[k].lo && x <= params[k].hi)) {
      vm_raise_msg(vm, "value", "%s.%s must be a number from %g to %g", what, name, params[k].lo, params[k].hi);
      return false;
    }
    A_SET(p[k], (float)x);
  }
  return !vm->has_error;
}
static PauFx *make_fx(VM *vm, const char *kind, Map *m, int rate) {
  if (vm->has_error) return NULL;
  const PauFxDef *d = pau_fx_find(kind);
  if (!d) {
    char all[512] = "";
    for (int q = 0; PAU_FX[q].name; q++) snprintf(all + strlen(all), sizeof all - strlen(all), "%s%s", q ? ", " : "", PAU_FX[q].name);
    vm_raise_msg(vm, "value", "unknown effect '%s' (there are: %s)", kind, all);
    return NULL;
  }
  PauFx *fx = pau_fx_new(d, rate);
  if (!fx) { vm_raise_msg(vm, "audio", "out of memory"); return NULL; }
  if (!settings(vm, d->params, fx->p, m, kind)) { pau_fx_free(fx); return NULL; }
  /* start with these settings rather than gliding towards them */
  memset(fx->state, 0, fx->state_size);
  if (d->init) d->init(fx);
  return fx;
}
FN(clip_effect) {
  PauClip *c = CLIP(0);
  const char *kind = TEXT(1);
  Map *m = MAP(2);
  double tail = NUM(3);
  PauFx *fx = c ? make_fx(vm, kind, m, c->rate) : NULL;
  CHECK;
  if (tail < 0 || tail > 60) { pau_fx_free(fx); FAIL("value", "the tail must be 0 to 60 seconds"); }
  PauClip *o = pau_clip_effect(c, fx, tail);
  pau_fx_free(fx);
  return new_clip(vm, o);
}

/* ---- playing --------------------------------------------------------------------------------- */
static Value new_sound(VM *vm, PauVoice *v, Sound like) {
  Sound *s = malloc(sizeof *s);
  int64_t h = 0;
  if (s) { *s = like; s->v = v; h = handle_new(H_VOICE, s); }
  if (!h) { free(s); free(like.path); pau_voice_stop(v, 0); pau_voice_release(v); FAIL("audio", "out of memory"); }
  return val_int(h);
}
static PauVoice *new_voice(VM *vm, PauBus *b) {
  sweep();
  PauVoice *v = pau_voice_new(b);
  if (!v) vm_raise_msg(vm, "audio", "too many sounds at once (%d)", PAU_VOICES);
  return v;
}
static PauVoice *clip_voice(VM *vm, PauClip *c, PauBus *b, double from, double to, int64_t at) {
  PauVoice *v = new_voice(vm, b);
  if (!v) return NULL;
  v->clip = c;
  range(c, from, to, &v->lo, &v->hi);
  v->pos = v->lo;
  v->base = v->lo;
  v->total = v->hi;
  v->src_rate = c->rate;
  v->step = (double)c->rate / pau.rate;
  A_SET(v->start_at, at);
  return v;
}
/* clip, track, from, to, when (0 = now), volume, pan, loop */
FN(play_clip) {
  PauClip *c = CLIP(0);
  PauBus *b = c ? BUS(1) : NULL;
  double from = NUM(2), to = NUM(3), when = NUM(4), volume = NUM(5), pan = NUM(6);
  bool loop = BOOL(7);
  if (!sounding(vm)) return val_nil();
  PauVoice *v = clip_voice(vm, c, b, from, to, when > 0 ? (int64_t)(when * pau.rate + 0.5) : 0);
  if (!v) return val_nil();
  A_SET(v->volume, pau_clampf((float)volume, 0, 16));
  A_SET(v->pan, pau_clampf((float)pan, -1, 1));
  A_SET(v->loop, loop);
  if (!pau_voice_start(v)) FAIL("device", "the audio output stopped responding");
  return new_sound(vm, v, (Sound){.clip = c});
}
static PauVoice *ring_voice(VM *vm, PauBus *b, int rate, double seconds, bool waits) {
  PauVoice *v = new_voice(vm, b);
  if (!v) return NULL;
  v->ring = calloc(1, sizeof *v->ring);
  if (!v->ring || !pau_ring_init(v->ring, (uint32_t)(rate * seconds), 2)) {
    free(v->ring);
    v->ring = NULL;
    A_STORE(v->o.dead, 1);
    pau_voice_release(v);
    vm_raise_msg(vm, "audio", "out of memory");
    return NULL;
  }
  v->waits = waits;
  v->src_rate = rate;
  v->step = (double)rate / pau.rate;
  return v;
}
static PauVoice *stream_voice(VM *vm, const char *path, PauBus *b, double from, bool loop) {
  int rate = 0;
  int64_t total = 0;
  char err[1200];
  PauStream *st = pau_stream_open(path, from, &rate, &total, err, sizeof err);
  if (!st) { vm_raise_msg(vm, "file", "%s", err); return NULL; }
  PauVoice *v = ring_voice(vm, b, rate, 1, false);
  if (!v) { pau_stream_close(st); return NULL; }
  v->total = total;
  v->base = (int64_t)(from * rate);
  A_SET(v->loop, loop);
  pau_stream_attach(st, v);
  return v;
}
static char *copy(const char *s) { size_t n = strlen(s) + 1; char *c = malloc(n); if (c) memcpy(c, s, n); return c; }
FN(play_stream) {
  const char *path = TEXT(0);
  PauBus *b = BUS(1);
  double from = NUM(2);
  bool loop = BOOL(3);
  if (!sounding(vm)) return val_nil();
  PauVoice *v = stream_voice(vm, path, b, from > 0 ? from : 0, loop);
  if (!v) return val_nil();
  if (!pau_voice_start(v)) FAIL("device", "the audio output stopped responding");
  return new_sound(vm, v, (Sound){.path = copy(path)});
}
FN(play_live) {
  PauBus *b = BUS(0);
  if (!sounding(vm)) return val_nil();
  PauVoice *v = ring_voice(vm, b, pau.rate, 2, true);
  if (!v) return val_nil();
  if (!pau_voice_start(v)) FAIL("device", "the audio output stopped responding");
  return new_sound(vm, v, (Sound){0});
}
FN(play_push) {
  Sound *s = sound(vm, INT(0));
  List *l = LIST(1);
  CHECK;
  if (!s) return val_int(0);
  if (!s->v->ring || s->v->stream || s->monitor || A_GET(s->v->eof)) FAIL("audio", "samples can only be added to an unfinished live sound");
  float *x = arg_samples(vm, a, 1, argc, 0);
  if (!x) return val_nil();
  uint32_t done = pau_ring_write(s->v->ring, x, (uint32_t)(l->len / 2));
  free(x);
  return val_int(done);
}
FN(play_room) {
  Sound *s = sound(vm, INT(0));
  CHECK;
  return val_int(s && s->v->ring && !s->v->stream && !s->monitor ? pau_ring_space(s->v->ring) : 0);
}
FN(play_finish) {
  Sound *s = sound(vm, INT(0));
  CHECK;
  if (s && s->v->ring && !s->v->stream) A_STORE(s->v->eof, 1);
  VOID;
}
/* 0 volume, 1 pan, 2 pitch, 3 paused, 4 loop */
FN(play_set) {
  Sound *s = sound(vm, INT(0));
  int64_t what = INT(1);
  double x = NUM(2);
  CHECK;
  if (!s) return val_nil();
  PauVoice *v = s->v;
  switch (what) {
    case 0: A_SET(v->volume, pau_clampf((float)x, 0, 16)); break;
    case 1: A_SET(v->pan, pau_clampf((float)x, -1, 1)); break;
    case 2: A_SET(v->pitch, pau_clampf((float)x, 0.01f, 16)); break;
    case 3: A_SET(v->paused, x != 0); break;
    case 4: A_SET(v->loop, x != 0); break;
  }
  if (!A_LOAD(pau.live) && !g.offline && what == 3 && x == 0) sounding(vm);
  VOID;
}
static double position(const PauVoice *v) {
  int64_t at = A_GET(((PauVoice *)v)->played) - PAU_TAPS / 2; /* the filter reads slightly ahead */
  at = v->base + (at > 0 ? at : 0);
  if (v->total > 0) {
    int64_t lo = v->clip ? v->lo : 0, span = v->total - lo;
    if (at >= v->total) at = A_GET(((PauVoice *)v)->loop) && span > 0 ? lo + (at - lo) % span : v->total;
  }
  return (double)at / v->src_rate;
}
/* 0 playing?, 1 paused?, 2 position, 3 length, 4 volume, 5 frames waiting in a live sound */
FN(play_get) {
  Sound *s = sound(vm, INT(0));
  int64_t what = INT(1);
  CHECK;
  if (!s) return val_num(0);
  PauVoice *v = s->v;
  switch (what) {
    case 0: return val_num(!A_GET(v->stopping));
    case 1: return val_num(A_GET(v->paused));
    case 2: return val_num(position(v));
    case 3: return val_num(v->total > 0 ? (double)v->total / v->src_rate : 0);
    case 4: return val_num(A_GET(v->volume));
    default: return val_num(v->ring ? pau_ring_used(v->ring) : 0);
  }
}
FN(play_fade) {
  Sound *s = sound(vm, INT(0));
  double to = NUM(1), seconds = NUM(2);
  CHECK;
  if (s) pau_voice_fade(s->v, pau_clampf((float)to, 0, 16), seconds);
  VOID;
}
FN(play_stop) {
  Sound *s = sound(vm, INT(0));
  double seconds = NUM(1);
  CHECK;
  if (s) pau_voice_stop(s->v, seconds);
  VOID;
}
FN(play_stop_at) {
  Sound *s = sound(vm, INT(0));
  double when = NUM(1);
  CHECK;
  if (s) A_SET(s->v->stop_at, (int64_t)(when * pau.rate + 0.5));
  VOID;
}
/* A new voice continues at the new place while the old one fades out. */
FN(play_seek) {
  Sound *s = sound(vm, INT(0));
  double at = NUM(1);
  CHECK;
  if (!s) return val_nil();
  PauVoice *o = s->v, *v;
  if (at < 0) at = 0;
  if (s->path) v = stream_voice(vm, s->path, o->bus, at, A_GET(o->loop));
  else if (s->clip) {
    v = clip_voice(vm, s->clip, o->bus, (double)o->lo / o->src_rate, (double)o->hi / o->src_rate, 0);
    if (v) { int64_t p = (int64_t)(at * o->src_rate); v->pos = v->base = p < v->lo ? v->lo : p > v->hi ? v->hi : p; }
  } else FAIL("audio", "a live sound cannot be moved");
  if (!v) return val_nil();
  A_SET(v->volume, A_GET(o->volume));
  A_SET(v->pan, A_GET(o->pan));
  A_SET(v->pitch, A_GET(o->pitch));
  A_SET(v->loop, A_GET(o->loop));
  A_SET(v->paused, A_GET(o->paused));
  if (A_GET(o->paused)) v->hold = 0;
  if (o->spatial) { v->x = o->x; v->y = o->y; v->z = o->z; v->distance = o->distance; pau_voice_place(v); }
  if (!pau_voice_start(v)) FAIL("device", "the audio output stopped responding");
  pau_voice_stop(o, 0);
  pau_voice_release(o);
  s->v = v;
  VOID;
}
FN(play_place) {
  Sound *s = sound(vm, INT(0));
  double x = NUM(1), y = NUM(2), z = NUM(3), near = NUM(4);
  CHECK;
  if (!s) return val_nil();
  if (near <= 0) FAIL("value", "the distance must be above 0");
  s->v->x = (float)x;
  s->v->y = (float)y;
  s->v->z = (float)z;
  s->v->distance = (float)near;
  pau_voice_place(s->v);
  VOID;
}

/* ---- tracks and effects -------------------------------------------------------------------------- */
FN(track_new) {
  PauBus *parent = BUS(0);
  CHECK;
  PauBus *b = pau_bus_new(parent);
  if (!b) FAIL("audio", "too many tracks (%d)", PAU_BUSES);
  b->handle = handle_new(H_BUS, b);
  return val_int(b->handle);
}
FN(track_remove) {
  int64_t h = INT(0);
  if (!vm->has_error && !h) FAIL("value", "the main track cannot be removed");
  PauBus *b = BUS(0);
  CHECK;
  for (int i = 0; i < pool[H_SYNTH].cap; i++) { PauSynth *s = pool[H_SYNTH].s[i].p; if (s && s->bus == b) FAIL("audio", "remove the synths on this track first"); }
  for (int i = 0; i < pool[H_FX].cap; i++) { PauFx *f = pool[H_FX].s[i].p; if (f && f->bus == b) handle_drop(&pool[H_FX].s[i]); }
  handle_drop(handle_slot(H_BUS, h));
  pau_bus_remove(b);
  VOID;
}
/* 0 volume, 1 pan, 2 mute, 3 solo */
FN(track_set) {
  PauBus *b = BUS(0);
  int64_t what = INT(1);
  double x = NUM(2);
  CHECK;
  switch (what) {
    case 0: A_SET(b->volume, pau_clampf((float)x, 0, 16)); break;
    case 1: A_SET(b->pan, pau_clampf((float)x, -1, 1)); break;
    case 2: b->mute = x != 0; pau_bus_gates(); break;
    case 3: b->solo = x != 0; pau_bus_gates(); break;
  }
  VOID;
}
/* 0 volume, 1 pan, 2 mute, 3 solo, 4 peak since last asked, 5 rms */
FN(track_get) {
  PauBus *b = BUS(0);
  int64_t what = INT(1);
  CHECK;
  switch (what) {
    case 0: return val_num(A_GET(b->volume));
    case 1: return val_num(A_GET(b->pan));
    case 2: return val_num(b->mute);
    case 3: return val_num(b->solo);
    case 4: {
      float l = atomic_exchange(&b->peak_l, 0), r = atomic_exchange(&b->peak_r, 0);
      return val_num(fmaxf(l, r));
    }
    default: return val_num(A_GET(b->rms));
  }
}
FN(track_send) {
  PauBus *b = BUS(0), *to = b ? BUS(1) : NULL;
  double x = NUM(2);
  CHECK;
  int r = pau_bus_send(b, to, pau_clampf((float)x, 0, 16));
  if (r == -1) FAIL("audio", "create the track that receives the send before the track that sends to it");
  if (r) FAIL("audio", "a track can send to at most %d others", PAU_SENDS);
  VOID;
}
FN(track_effect) {
  PauBus *b = BUS(0);
  const char *kind = TEXT(1);
  Map *m = MAP(2);
  CHECK;
  PauFx *fx = make_fx(vm, kind, m, pau.rate);
  if (!fx) return val_nil();
  if (!pau_fx_add(b, fx)) { pau_fx_free(fx); FAIL("audio", "a track can have at most %d effects", PAU_FX_SLOTS); }
  return val_int(handle_new(H_FX, fx));
}
FN(effect_set) {
  PauFx *fx = FX(0);
  Map *m = MAP(1);
  CHECK;
  settings(vm, fx->def->params, fx->p, m, fx->def->name);
  VOID;
}
FN(effect_get) {
  PauFx *fx = FX(0);
  const char *name = TEXT(1);
  CHECK;
  if (!strcmp(name, "reduction")) return val_num(A_GET(fx->meter));
  int k = pau_param_index(fx->def->params, name);
  if (k < 0) FAIL("value", "'%s' has no setting '%s'", fx->def->name, name);
  return val_num(A_GET(fx->p[k]));
}
FN(effect_on) { PauFx *fx = FX(0); bool on = BOOL(1); CHECK; A_SET(fx->on, on); VOID; }
FN(effect_remove) {
  int64_t h = INT(0);
  PauFx *fx = need(vm, H_FX, h);
  CHECK;
  handle_drop(handle_slot(H_FX, h));
  pau_fx_remove(fx);
  VOID;
}
/* "" lists the effects; a name lists that effect's settings, five values each */
FN(effect_list) {
  const char *kind = TEXT(0);
  CHECK;
  const PauParam *p = !strcmp(kind, "synth") ? PAU_SYNTH_PARAMS : NULL;
  if (*kind && !p) {
    const PauFxDef *d = pau_fx_find(kind);
    if (!d) FAIL("value", "unknown effect '%s'", kind);
    p = d->params;
  }
  List *l = list(vm, 64);
  if (!*kind) for (int i = 0; PAU_FX[i].name; i++) { add_text(vm, l, PAU_FX[i].name); add_text(vm, l, PAU_FX[i].what); }
  else for (int i = 0; p[i].name; i++) {
    add_text(vm, l, p[i].name);
    add_text(vm, l, p[i].what);
    list_push_value(vm, l, val_num(p[i].def));
    list_push_value(vm, l, val_num(p[i].lo));
    list_push_value(vm, l, val_num(p[i].hi));
  }
  return finish(vm, l);
}

/* ---- synthesizer ------------------------------------------------------------------------------------ */
FN(synth_new) {
  PauBus *b = BUS(0);
  CHECK;
  PauSynth *s = pau_synth_new(b);
  if (!s) FAIL("audio", "too many synths (%d)", PAU_SYNTHS);
  return val_int(handle_new(H_SYNTH, s));
}
FN(synth_remove) {
  int64_t h = INT(0);
  PauSynth *s = need(vm, H_SYNTH, h);
  CHECK;
  handle_drop(handle_slot(H_SYNTH, h));
  pau_synth_remove(s);
  VOID;
}
FN(synth_set) {
  PauSynth *s = SYNTH(0);
  Map *m = MAP(1);
  CHECK;
  settings(vm, PAU_SYNTH_PARAMS, s->p, m, "synth");
  VOID;
}
FN(synth_reset) { PauSynth *s = SYNTH(0); CHECK; for (int i = 0; i < SP_COUNT; i++) A_SET(s->p[i], PAU_SYNTH_PARAMS[i].def); VOID; }
FN(synth_get) {
  PauSynth *s = SYNTH(0);
  const char *name = TEXT(1);
  CHECK;
  int k = pau_param_index(PAU_SYNTH_PARAMS, name);
  if (k < 0) FAIL("value", "a synth has no setting '%s'", name);
  return val_num(A_GET(s->p[k]));
}
/* synth, note, velocity, when (0 = now), seconds (below 0 = until note_off) */
FN(synth_note) {
  PauSynth *s = SYNTH(0);
  double note = NUM(1), velocity = NUM(2), when = NUM(3), seconds = NUM(4);
  if (!sounding(vm)) return val_nil();
  if (note < 0 || note > 127) FAIL("value", "a note must be 0 to 127");
  if (!pau_note(s, (float)note, pau_clampf((float)velocity, 0, 1), when > 0 ? (int64_t)(when * pau.rate + 0.5) : 0, seconds))
    FAIL("audio", "too many notes are waiting to be played (%d)", PAU_EVENTS);
  VOID;
}
FN(synth_off) { /* note -1: all */
  PauSynth *s = SYNTH(0);
  double note = NUM(1), when = NUM(2);
  CHECK;
  if (!pau_note_off(s, note < 0 ? -1 : (int)lround(note), when > 0 ? (int64_t)(when * pau.rate + 0.5) : 0)) FAIL("audio", "too many notes are waiting");
  VOID;
}
FN(synth_bend) { PauSynth *s = SYNTH(0); double x = NUM(1); CHECK; A_SET(s->bend, pau_clampf((float)x, -24, 24)); VOID; }
FN(synth_pedal) { PauSynth *s = SYNTH(0); bool on = BOOL(1); CHECK; A_SET(s->pedal, on); VOID; }

/* ---- analysis ------------------------------------------------------------------------------------------ */
/* Hann window; a full-scale sine reads 1. `n` is even; writes n/2+1 values. */
static bool magnitudes(const float *x, int n, float *out) {
  static kiss_fftr_cfg cfg;
  static int size;
  if (size != n) { kiss_fftr_free(cfg); cfg = kiss_fftr_alloc(n, 0, NULL, NULL); size = cfg ? n : 0; }
  kiss_fft_cpx *f = malloc((size_t)(n / 2 + 1) * sizeof *f);
  float *w = malloc((size_t)n * sizeof *w);
  bool ok = cfg && f && w;
  if (ok) {
    double sum = 0;
    for (int i = 0; i < n; i++) { double h = 0.5 - 0.5 * cos(2 * M_PI * i / n); w[i] = (float)(x[i] * h); sum += h; }
    kiss_fftr(cfg, w, f);
    for (int i = 0; i <= n / 2; i++) out[i] = (float)(sqrt((double)f[i].r * f[i].r + (double)f[i].i * f[i].i) * (i && i < n / 2 ? 2 : 1) / sum);
  }
  free(f);
  free(w);
  return ok;
}
static PauTap *tap_arg(VM *vm, int64_t source) {
  if (source == -1) {
    PauTap *t = pau_mic_tap();
    if (!t && !vm->has_error) vm_raise_msg(vm, "audio", "the microphone is not open");
    return t;
  }
  PauBus *b = bus_arg(vm, source);
  PauTap *t = b ? pau_bus_tap(b) : NULL;
  if (b && !t) vm_raise_msg(vm, "audio", "out of memory");
  return t;
}
static int tap_rate(int64_t source) {
  if (source != -1) return pau.rate;
  PauRecState s;
  pau_rec_state(&s);
  return s.rate;
}
FN(analyze_fft) {
  List *l = LIST(0);
  CHECK;
  int n = 2;
  while (n < l->len && n < 1 << 20) n *= 2; /* padded with zeros to a power of two */
  if (l->len > n) FAIL("value", "at most %d samples can be analysed at once", 1 << 20);
  float *x = arg_samples(vm, a, 0, argc, n - l->len);
  float *out = x ? malloc((size_t)(n / 2 + 1) * sizeof *out) : NULL;
  if (x && (!out || !magnitudes(x, n, out))) vm_raise_msg(vm, "audio", "out of memory");
  Value v = vm->has_error ? val_nil() : numbers(vm, out, n / 2 + 1);
  free(x);
  free(out);
  return v;
}
enum { FFT_SIZE = 4096 };
/* `bands` loudness values, evenly spaced to the ear from 40 Hz to 16 kHz:
 * 0 is -70 dB or less, 1 is full scale. */
static void bands_of(const float *mag, int size, int rate, float *out, int bands) {
  double hi = fmin(16000, rate * 0.45), lo = 40;
  for (int b = 0; b < bands; b++) {
    double f0 = lo * pow(hi / lo, (double)b / bands), f1 = lo * pow(hi / lo, (double)(b + 1) / bands);
    double p0 = f0 * size / rate, p1 = f1 * size / rate;
    int i0 = (int)ceil(p0), i1 = (int)floor(p1);
    float m = 0;
    if (i1 < i0) { /* narrower than one bin */
      double at = (p0 + p1) / 2;
      int i = (int)at;
      m = (float)(mag[i] + (mag[i + 1] - mag[i]) * (at - i));
    }
    for (int i = i0; i <= i1 && i <= size / 2; i++) m = fmaxf(m, mag[i]);
    out[b] = pau_clampf(1 + 20 * log10f(m + 1e-9f) / 70, 0, 1);
  }
}
FN(analyze_bands) {
  int64_t source = INT(0), bands = INT(1);
  CHECK;
  if (bands < 1 || bands > 512) FAIL("value", "bands must be 1 to 512");
  PauTap *t = tap_arg(vm, source);
  if (!t) return val_nil();
  float x[FFT_SIZE], mag[FFT_SIZE / 2 + 2] = {0}, out[512];
  pau_tap_read(t, x, FFT_SIZE);
  if (!magnitudes(x, FFT_SIZE, mag)) FAIL("audio", "out of memory");
  bands_of(mag, FFT_SIZE, tap_rate(source), out, (int)bands);
  return numbers(vm, out, (int)bands);
}
FN(analyze_clip_bands) {
  PauClip *c = CLIP(0);
  double at = NUM(1);
  int64_t bands = INT(2);
  CHECK;
  if (bands < 1 || bands > 512) FAIL("value", "bands must be 1 to 512");
  float x[FFT_SIZE], mag[FFT_SIZE / 2 + 2] = {0}, out[512];
  int64_t from = (int64_t)(at * c->rate);
  for (int i = 0; i < FFT_SIZE; i++) {
    int64_t f = from + i;
    x[i] = f >= 0 && f < c->frames ? (c->data[f * c->ch] + c->data[f * c->ch + c->ch - 1]) * 0.5f : 0;
  }
  if (!magnitudes(x, FFT_SIZE, mag)) FAIL("audio", "out of memory");
  bands_of(mag, FFT_SIZE, c->rate, out, (int)bands);
  return numbers(vm, out, (int)bands);
}
FN(analyze_wave) { /* the newest samples, starting at an upward zero crossing */
  int64_t source = INT(0), points = INT(1);
  CHECK;
  if (points < 2 || points > 8192) FAIL("value", "points must be 2 to 8192");
  PauTap *t = tap_arg(vm, source);
  if (!t) return val_nil();
  float *x = malloc(16384 * sizeof *x);
  if (!x) FAIL("audio", "out of memory");
  int spare = 16384 - (int)points > 2048 ? 2048 : 16384 - (int)points, off = 0;
  pau_tap_read(t, x, (int)points + spare);
  for (int i = 1; i < spare; i++) if (x[i - 1] < 0 && x[i] >= 0) { off = i; break; }
  Value v = numbers(vm, x + off, (int)points);
  free(x);
  return v;
}
/* lowest and highest sample of `columns` equal parts, in turn */
FN(analyze_peaks) {
  PauClip *c = CLIP(0);
  int64_t columns = INT(1);
  CHECK;
  if (columns < 1 || columns > 100000) FAIL("value", "columns must be 1 to 100000");
  float *out = calloc((size_t)columns * 2, sizeof *out);
  if (!out) FAIL("audio", "out of memory");
  for (int64_t k = 0; k < columns; k++) {
    int64_t from = c->frames * k / columns, to = c->frames * (k + 1) / columns;
    if (to == from && from < c->frames) to++;
    float lo = 0, hi = 0;
    for (int64_t i = from * c->ch; i < to * c->ch; i++) {
      if (i == from * c->ch) lo = hi = c->data[i];
      lo = fminf(lo, c->data[i]);
      hi = fmaxf(hi, c->data[i]);
    }
    out[2 * k] = lo;
    out[2 * k + 1] = hi;
  }
  Value v = numbers(vm, out, (int)columns * 2);
  free(out);
  return v;
}
FN(analyze_pitch) {
  int64_t source = INT(0);
  CHECK;
  PauTap *t = tap_arg(vm, source);
  if (!t) return val_nil();
  float x[4096];
  if (pau_tap_read(t, x, 4096) < 4096) return val_num(0);
  return val_num(pau_pitch(x, 4096, tap_rate(source), 50, 2000));
}
FN(analyze_clip_pitch) {
  PauClip *c = CLIP(0);
  double at = NUM(1);
  CHECK;
  int64_t from = (int64_t)(fmax(at, 0) * c->rate), n = c->frames - from;
  int want = c->rate / 10;
  if (n > want) n = want;
  if (n < 64) return val_num(0);
  float *x = malloc((size_t)n * sizeof *x);
  if (!x) FAIL("audio", "out of memory");
  for (int64_t i = 0; i < n; i++) x[i] = (c->data[(from + i) * c->ch] + c->data[(from + i) * c->ch + c->ch - 1]) * 0.5f;
  double hz = pau_pitch(x, (int)n, c->rate, 40, 4000);
  free(x);
  return val_num(hz);
}

/* ---- microphone ------------------------------------------------------------------------------------------- */
FN(mic_open) {
  const char *device = TEXT(0);
  int64_t channels = INT(1), rate = INT(2);
  if (!engine(vm)) return val_nil();
  if (channels < 1 || channels > 2) FAIL("value", "channels must be 1 or 2");
  if (rate < 8000 || rate > 192000) FAIL("value", "the sample rate must be 8000 to 192000");
  char err[512];
  if (!pau_mic_allowed(err, sizeof err)) FAIL("permission", "%s", err);
  if (!pau_mic_open(device, (int)channels, (int)rate, err, sizeof err)) FAIL("device", "%s", err);
  VOID;
}
FN(mic_close) { pau_mic_close(); (void)vm; VOID; }
FN(mic_start) {
  const char *path = TEXT(0);
  double limit = NUM(1);
  CHECK;
  PauRecState s;
  pau_rec_state(&s);
  if (!s.open) FAIL("audio", "the microphone is not open");
  char err[1200];
  if (!pau_rec_start(path, limit, err, sizeof err)) FAIL("file", "%s", err);
  VOID;
}
FN(mic_pause) { bool on = BOOL(0); CHECK; pau_rec_pause(on); VOID; }
FN(mic_stop) {
  (void)a; (void)argc;
  char err[1200];
  PauRecState s;
  if (!pau_rec_stop(err, sizeof err)) FAIL("file", "%s", err);
  pau_rec_state(&s);
  return text(vm, s.path);
}
/* 0 open, 1 recording, 2 paused, 3 seconds, 4 level, 5 lost frames */
FN(mic_get) {
  int64_t what = INT(0);
  CHECK;
  PauRecState s;
  pau_rec_state(&s);
  double v[] = {s.open, s.recording, s.paused, s.seconds, s.open ? s.level : 0, (double)s.lost};
  return val_num(what >= 0 && what < 6 ? v[what] : 0);
}
FN(mic_name) { (void)a; (void)argc; PauRecState s; pau_rec_state(&s); return text(vm, s.open ? s.device : ""); }
FN(mic_listen) {
  PauBus *b = BUS(0);
  if (!sounding(vm)) return val_nil();
  PauRecState s;
  pau_rec_state(&s);
  if (!s.open) FAIL("audio", "the microphone is not open");
  sweep();
  for (int i = 0; i < pool[H_VOICE].cap; i++) if (pool[H_VOICE].s[i].p && ((Sound *)pool[H_VOICE].s[i].p)->monitor) FAIL("audio", "the microphone can already be heard");
  PauVoice *v = ring_voice(vm, b, s.rate, 0.1, true);
  if (!v) return val_nil();
  pau_mic_monitor(v->ring);
  if (!pau_voice_start(v)) FAIL("device", "the audio output stopped responding");
  return new_sound(vm, v, (Sound){.monitor = true});
}

/* ---- MIDI --------------------------------------------------------------------------------------------------- */
FN(midi_ports) {
  bool input = BOOL(0);
  CHECK;
  PauMidiPort p[128];
  int n = pau_midi_ports(p, 128);
  List *l = list(vm, n);
  for (int i = 0; i < n; i++) if (p[i].input == input) add_text(vm, l, p[i].name);
  return finish(vm, l);
}
FN(midi_open) {
  const char *name = TEXT(0);
  bool input = BOOL(1);
  if (!engine(vm)) return val_nil();
  char err[512];
  PauMidi *m = pau_midi_open(name, input, err, sizeof err);
  if (!m) FAIL("device", "%s", err);
  return val_int(handle_new(H_MIDI, m) << 1 | input);
}
static PauMidi *port(VM *vm, int64_t h, int input) {
  PauMidi *m = need(vm, H_MIDI, h >> 1);
  if (m && input >= 0 && (h & 1) != input) { vm_raise_msg(vm, "value", "this MIDI port is an %s", h & 1 ? "input" : "output"); return NULL; }
  return m;
}
FN(midi_close) {
  int64_t h = INT(0);
  PauMidi *m = port(vm, h, -1);
  CHECK;
  handle_drop(handle_slot(H_MIDI, h >> 1));
  pau_midi_close(m);
  VOID;
}
FN(midi_send) {
  PauMidi *m = port(vm, INT(0), 0);
  int64_t status = INT(1), d1 = INT(2), d2 = INT(3);
  double delay = NUM(4);
  CHECK;
  if (status < 0x80 || status > 0xFF || status == 0xF0 || status == 0xF7 || d1 < 0 || d1 > 127 || d2 < 0 || d2 > 127)
    FAIL("value", "a MIDI message is a status of 128 to 255 and two values of 0 to 127");
  char err[256];
  if (!pau_midi_send(m, (int)status, (int)d1, (int)d2, delay, err, sizeof err)) FAIL("device", "%s", err);
  VOID;
}
FN(midi_read) { /* status, data 1, data 2, age in seconds */
  PauMidi *m = port(vm, INT(0), 1);
  CHECK;
  List *l = list(vm, 16);
  unsigned char b[3];
  double t, now = pau_clock();
  for (int n = 0; n < 1024 && pau_midi_next(m, b, &t); n++) {
    for (int i = 0; i < 3; i++) list_push_value(vm, l, val_num(b[i]));
    list_push_value(vm, l, val_num(now - t));
  }
  return finish(vm, l);
}
FN(midi_route) { /* synth 0 disconnects; channel 0 is every channel */
  PauMidi *m = port(vm, INT(0), 1);
  int64_t h = INT(1), channel = INT(2);
  PauSynth *s = h && !vm->has_error ? need(vm, H_SYNTH, h) : NULL;
  if (vm->has_error || (s && !sounding(vm))) return val_nil();
  if (channel < 0 || channel > 16) FAIL("value", "a MIDI channel is 1 to 16, or 0 for all");
  pau_midi_route(m, s, (int)channel);
  VOID;
}

/* ---- keyboard ------------------------------------------------------------------------------------------------- */
FN(keys_wait) {
  double seconds = NUM(0);
  if (!engine(vm)) return val_nil();
  char b[32];
  pau_keys_open();
  int n = pau_key(g.offline ? 0 : seconds, b, sizeof b);
  if (interrupted(vm)) return text(vm, "end");
  if (n == 0 && g.offline) pass_time(vm, seconds);
  return text(vm, n < 0 ? "end" : b);
}
FN(keys_status) { const char *t = TEXT(0); CHECK; pau_status(t); VOID; }
FN(keys_close) { pau_keys_close(); (void)vm; VOID; }

static const NativeEntry TABLE[] = {
#define E(name, n) {#name, name, n},
    E(studio_open, 3) E(studio_close, 0) E(studio_is_open, 0) E(studio_is_rendering, 0) E(studio_devices, 0) E(studio_info, 1)
    E(studio_now, 0) E(studio_rate, 0) E(studio_wait, 1) E(studio_playing, 0) E(studio_render, 1) E(studio_finish, 1)
    E(studio_stats, 0) E(studio_listener, 4) E(studio_args, 0)
    E(clip_load, 1) E(clip_tone, 4) E(clip_drum, 1) E(clip_silence, 1) E(clip_from, 3) E(clip_info, 2) E(clip_count, 2) E(clip_samples, 3)
    E(clip_save, 3) E(clip_wav, 1) E(clip_unload, 1) E(clip_cut, 3) E(clip_mix, 4) E(clip_gain, 5) E(clip_reverse, 1)
    E(clip_resample, 3) E(clip_effect, 4)
    E(play_clip, 8) E(play_stream, 4) E(play_live, 1) E(play_push, 2) E(play_room, 1) E(play_finish, 1) E(play_set, 3)
    E(play_get, 2) E(play_fade, 3) E(play_stop, 2) E(play_stop_at, 2) E(play_seek, 2) E(play_place, 5)
    E(track_new, 1) E(track_remove, 1) E(track_set, 3) E(track_get, 2) E(track_send, 3) E(track_effect, 3)
    E(effect_set, 2) E(effect_get, 2) E(effect_on, 2) E(effect_remove, 1) E(effect_list, 1)
    E(synth_new, 1) E(synth_remove, 1) E(synth_set, 2) E(synth_get, 2) E(synth_reset, 1) E(synth_note, 5) E(synth_off, 3)
    E(synth_bend, 2) E(synth_pedal, 2)
    E(analyze_fft, 1) E(analyze_bands, 2) E(analyze_clip_bands, 3) E(analyze_wave, 2) E(analyze_peaks, 2) E(analyze_pitch, 1)
    E(analyze_clip_pitch, 2)
    E(mic_open, 3) E(mic_close, 0) E(mic_start, 2) E(mic_pause, 1) E(mic_stop, 0) E(mic_get, 1) E(mic_name, 0) E(mic_listen, 1)
    E(midi_ports, 1) E(midi_open, 2) E(midi_close, 1) E(midi_send, 5) E(midi_read, 1) E(midi_route, 3)
    E(keys_wait, 1) E(keys_close, 0) E(keys_status, 1)
#undef E
};

const NativeEntry *pau_native_find(const char *name) {
  for (size_t i = 0; i < sizeof TABLE / sizeof *TABLE; i++) if (!strcmp(TABLE[i].name, name)) return &TABLE[i];
  return NULL;
}
