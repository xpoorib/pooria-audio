#ifndef PAU_H
#define PAU_H
/* POORIA Audio runtime: internal interface shared by the native sources.
 *
 * THREADS
 *   script  the POORIA VM. Owns all memory: it creates and frees every object
 *           and is the only thread that may block, allocate or raise errors.
 *   audio   the device callback. Runs pau_render() and nothing else.
 *   io      reads music files ahead, writes recordings, shows the recording
 *           indicator.
 *   midi    polls MIDI inputs once per millisecond.
 *
 * THE REAL-TIME RULE
 *   Nothing reachable from pau_render() or the capture callback allocates,
 *   frees, locks, waits, or touches a file. Other threads talk to it through
 *   single-producer single-consumer rings and relaxed atomics. Objects are
 *   handed over with a command and handed back by setting `dead`; only then
 *   does the script thread free them. tests/native/rt_test.c enforces this by
 *   trapping malloc, free and mutex calls made inside pau_render(). */

#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifndef M_PI_2
#define M_PI_2 (M_PI / 2)
#define M_PI_4 (M_PI / 4)
#endif

#ifndef PAU_VERSION
#define PAU_VERSION "0.0.0"
#endif

enum {
  PAU_CHUNK = 256,      /* frames processed at once (5.3 ms at 48 kHz) */
  PAU_VOICES = 512,     /* sounds playing or waiting to start */
  PAU_BUSES = 64,
  PAU_FX_SLOTS = 8,     /* effects per track */
  PAU_SENDS = 4,
  PAU_SYNTHS = 32,
  PAU_POLY = 16,        /* notes per synth */
  PAU_EVENTS = 8192,    /* scheduled notes waiting for their time */
  PAU_COMMANDS = 4096,
  PAU_TAPS = 16,        /* interpolation filter length */
  PAU_MAX_STEP = 16,    /* fastest playback, in source frames per output frame */
  PAU_TAP_FRAMES = 32768,
  PAU_MAX_PARAMS = 16
};

typedef _Atomic float AFloat;
#define A_GET(x) atomic_load_explicit(&(x), memory_order_relaxed)
#define A_SET(x, v) atomic_store_explicit(&(x), (v), memory_order_relaxed)
#define A_LOAD(x) atomic_load_explicit(&(x), memory_order_acquire)
#define A_STORE(x, v) atomic_store_explicit(&(x), (v), memory_order_release)

static inline float pau_clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

/* Every object given to the audio thread starts with this. */
typedef struct { atomic_int dead; } PauObj;

/* ---- clips: audio in memory, never changed after creation ---------------- */
typedef struct {
  float *data;      /* interleaved */
  int64_t frames;
  int ch, rate;
  int users;        /* voices still reading it (script thread only) */
  bool released;
} PauClip;

/* ---- lock-free single-producer single-consumer frame ring ----------------- */
typedef struct {
  float *buf;
  uint32_t cap;     /* frames, power of two */
  int ch;
  _Atomic uint32_t r, w;
} PauRing;

bool pau_ring_init(PauRing *q, uint32_t min_frames, int ch);
void pau_ring_free(PauRing *q);
uint32_t pau_ring_used(PauRing *q);
uint32_t pau_ring_space(PauRing *q);
uint32_t pau_ring_write(PauRing *q, const float *src, uint32_t frames);
uint32_t pau_ring_read(PauRing *q, float *dst, uint32_t frames);

/* The newest audio of a track or the microphone, for meters and visualizers. */
typedef struct { AFloat buf[PAU_TAP_FRAMES * 2]; _Atomic int64_t w; } PauTap;
void pau_tap_write(PauTap *t, const float *src, int frames, int ch);
int pau_tap_read(PauTap *t, float *mono, int frames); /* newest `frames`; 0 padded */

/* ---- effects ---------------------------------------------------------------- */
typedef struct { const char *name; float def, lo, hi; const char *what; } PauParam;
typedef struct PauFx PauFx;
typedef struct {
  const char *name, *what;
  const PauParam *params;
  size_t (*size)(int rate);
  void (*init)(PauFx *fx);
  void (*run)(PauFx *fx, float *buf, int n); /* stereo, in place */
} PauFxDef;

struct PauFx {
  PauObj o;
  const PauFxDef *def;
  int rate;
  struct PauBus *bus;            /* script thread only; NULL when offline */
  AFloat p[PAU_MAX_PARAMS], on, meter;
  float on_now;
  void *state;
  size_t state_size;
};

extern const PauFxDef PAU_FX[];
const PauFxDef *pau_fx_find(const char *name);
int pau_param_index(const PauParam *params, const char *name);
PauFx *pau_fx_new(const PauFxDef *def, int rate);
void pau_fx_free(PauFx *fx);
bool pau_fx_run(PauFx *fx, float *buf, int n); /* false: state was reset */

/* ---- dsp -------------------------------------------------------------------- */
enum { PAU_SINE, PAU_TRIANGLE, PAU_SQUARE, PAU_SAW, PAU_NOISE, PAU_WAVES };
int pau_wave_index(const char *name);

void pau_dsp_init(void);
uint64_t pau_fp_enter(void);              /* flush denormals to zero */
void pau_fp_leave(uint64_t saved);
/* `in` holds PAU_TAPS frames of history followed by new frames. */
void pau_interpolate(const float *in, double frac, double step, float *out, int n);
float pau_limit(float *buf, int n, float *gain, float ceiling, float release);

extern float pau_sine_table[2049];
static inline float pau_sin01(double phase) { /* phase in [0,1) */
  double x = phase * 2048.0;
  int i = (int)x;
  return pau_sine_table[i] + (float)(x - i) * (pau_sine_table[i + 1] - pau_sine_table[i]);
}
static inline float pau_noise(uint32_t *s) {
  uint32_t x = *s;
  x ^= x << 13; x ^= x >> 17; x ^= x << 5;
  *s = x;
  return (float)(int32_t)x * (1.0f / 2147483648.0f);
}
static inline float pau_blep(double t, double dt) {
  if (t < dt) { t /= dt; return (float)(t + t - t * t - 1.0); }
  if (t > 1.0 - dt) { t = (t - 1.0) / dt; return (float)(t * t + t + t + 1.0); }
  return 0.0f;
}
/* Band-limited (PolyBLEP) oscillator; dt = frequency / sample rate. */
static inline float pau_osc(int wave, double ph, double dt, float width, uint32_t *rng) {
  switch (wave) {
    case PAU_SINE: return pau_sin01(ph);
    case PAU_TRIANGLE: return (float)(ph < 0.25 ? 4 * ph : ph < 0.75 ? 2 - 4 * ph : 4 * ph - 4);
    case PAU_SQUARE: {
      double q = ph + 1.0 - width;
      if (q >= 1.0) q -= 1.0;
      return (ph < width ? 1.0f : -1.0f) + pau_blep(ph, dt) - pau_blep(q, dt);
    }
    case PAU_SAW: {
      double q = ph + 0.5;
      if (q >= 1.0) q -= 1.0;
      return (float)(2 * q - 1) - pau_blep(q, dt);
    }
    default: return pau_noise(rng);
  }
}

typedef struct { float ic1, ic2; } PauSvf; /* state-variable filter state */
typedef struct { float a1, a2, a3, k; } PauSvfK;
PauSvfK pau_svf(float hz, float q, int rate);
static inline float pau_svf_low(PauSvf *s, const PauSvfK *c, float x, float *band) {
  float v3 = x - s->ic2, v1 = c->a1 * s->ic1 + c->a2 * v3, v2 = s->ic2 + c->a2 * s->ic1 + c->a3 * v3;
  s->ic1 = 2 * v1 - s->ic1;
  s->ic2 = 2 * v2 - s->ic2;
  *band = v1;
  return v2;
}

/* ---- synthesizer -------------------------------------------------------------- */
enum {
  SP_WAVE, SP_WAVE2, SP_BLEND, SP_DETUNE, SP_OCTAVE2, SP_WIDTH, SP_ATTACK, SP_DECAY, SP_SUSTAIN, SP_RELEASE,
  SP_CUTOFF, SP_RESONANCE, SP_SWEEP, SP_VIBRATO, SP_VIBRATO_HZ, SP_VOLUME, SP_COUNT
};
extern const PauParam PAU_SYNTH_PARAMS[];

enum { ENV_OFF, ENV_ATTACK, ENV_DECAY, ENV_RELEASE };
typedef struct {
  int stage, note;       /* note: MIDI number used to match note-off */
  float level, velocity, freq;
  double ph1, ph2;
  PauSvf svf;
  bool held;             /* key released while the pedal is down */
  uint32_t age;
} PauNote;

typedef struct {
  PauObj o;
  struct PauBus *bus;
  int rate;
  AFloat p[SP_COUNT], bend;    /* bend in semitones */
  atomic_int pedal;
  PauNote notes[PAU_POLY];
  double lfo;
  uint32_t clock, rng;
  float vol;
} PauSynth;

void pau_synth_init(PauSynth *s, int rate);
void pau_synth_on(PauSynth *s, float note, float velocity);
void pau_synth_off(PauSynth *s, int note);         /* -1: every note */
bool pau_synth_run(PauSynth *s, float *buf, int n); /* adds; false: silent */

/* ---- voices ---------------------------------------------------------------------- */
typedef struct {
  AFloat gl, gr, dl, dr, sl, sr;   /* gains, delays in samples, head shadow */
  float cgl, cgr, cdl, cdr, yl, yr;
  float line[128];
  int at;
} PauSpace;

typedef struct PauVoice {
  PauObj o;                 /* dead = finished */
  struct PauBus *bus;
  /* source: a clip region, or a ring filled by another thread */
  PauClip *clip;
  int64_t pos, lo, hi;
  PauRing *ring;
  atomic_int eof, loop;
  bool waits;               /* a ring that may run empty without it being a fault */
  double step;              /* source rate / engine rate */
  AFloat volume, pan, pitch;
  atomic_int paused, stopping;
  _Atomic int64_t start_at, stop_at, played;
  _Atomic uint32_t fade_id;
  AFloat fade_to, fade_step;
  /* audio thread */
  bool primed;
  int drained;
  uint32_t fade_seen;
  float env, env_to, env_step, hold, gl, gr;
  double frac;
  float hist[PAU_TAPS * 2];
  bool spatial;
  PauSpace sp;
  /* script thread */
  void *stream;             /* decoder feeding `ring` */
  float x, y, z, distance;
  int64_t base, total;      /* where `played` counts from; source length */
  int src_rate;
  int64_t handle;
} PauVoice;

/* ---- tracks (buses) ------------------------------------------------------------------ */
typedef struct PauBus {
  PauObj o;
  struct PauBus *parent;
  AFloat volume, pan;
  atomic_int gate;          /* 0 = silenced by mute or solo */
  PauFx *fx[PAU_FX_SLOTS];
  int nfx;
  struct { struct PauBus *to; AFloat amount; float now; } send[PAU_SENDS];
  _Atomic(PauTap *) tap;
  AFloat peak_l, peak_r, rms;
  float gl, gr, power;
  float buf[PAU_CHUNK * 2];
  /* script thread */
  struct PauBus *up, *send_to[PAU_SENDS]; /* its own copy of the graph */
  bool mute, solo;
  int order, fx_count;
  PauFx *fx_list[PAU_FX_SLOTS];
  int64_t handle;
} PauBus;

/* ---- engine ------------------------------------------------------------------------------ */
typedef struct {
  int rate;
  atomic_int live;          /* the device callback is running */
  _Atomic int64_t now;      /* frames rendered so far */
  PauBus *master;
  /* statistics */
  _Atomic int64_t callbacks, late, underruns, limited, faults;
  AFloat load, load_max;
} PauEngine;
extern PauEngine pau;

bool pau_engine_init(int rate);                 /* idempotent */
void pau_engine_shutdown(void);
void pau_engine_set_rate(int rate);             /* only while nothing plays */
void pau_render(float *out, int frames);        /* THE real-time entry point */
void pau_collect(void);                         /* free what the audio thread gave back */
void pau_sync(void);                            /* no device: take commands now */
bool pau_busy(void);                            /* anything still sounding? */
int pau_active_voices(void);

PauBus *pau_bus_new(PauBus *parent);            /* NULL: too many */
void pau_bus_remove(PauBus *b);
void pau_bus_gates(void);
PauTap *pau_bus_tap(PauBus *b);
int pau_bus_send(PauBus *from, PauBus *to, float amount); /* -1 order, -2 full */
bool pau_fx_add(PauBus *b, PauFx *fx);
void pau_fx_remove(PauFx *fx);

PauVoice *pau_voice_new(PauBus *b);             /* NULL: too many */
bool pau_voice_start(PauVoice *v);
void pau_voice_fade(PauVoice *v, float to, double seconds);
void pau_voice_stop(PauVoice *v, double seconds);
void pau_voice_place(PauVoice *v);
void pau_voice_release(PauVoice *v);            /* forget it once it has ended */
void pau_listener(float x, float y, float z, float yaw);

PauSynth *pau_synth_new(PauBus *b);
void pau_synth_remove(PauSynth *s);
/* at: engine frame, 0 = now. seconds < 0 leaves the note on. */
bool pau_note(PauSynth *s, float note, float velocity, int64_t at, double seconds);
bool pau_note_off(PauSynth *s, int note, int64_t at);
/* the only entry point for the midi thread */
bool pau_midi_note(PauSynth *s, int note, float velocity);

/* ---- clips (pau_clip.c) -------------------------------------------------------------------- */
PauClip *pau_clip_new(int64_t frames, int ch, int rate);
void pau_clip_free(PauClip *c);                 /* waits for voices */
PauClip *pau_clip_tone(int wave, double hz, double hz_end, double seconds, int rate);
PauClip *pau_clip_drum(const char *kind, int rate);
PauClip *pau_clip_resample(const PauClip *c, int rate, double speed);
PauClip *pau_clip_effect(const PauClip *c, PauFx *fx, double tail);
double pau_pitch(const float *x, int n, int rate, double lo, double hi);

/* ---- files, devices, recording (pau_io.c) ------------------------------------------------------ */
typedef struct { char name[256]; bool output, is_default; int channels, rate; } PauDevice;
int pau_devices(PauDevice **out, char *err, size_t n);       /* count or -1 */
bool pau_device_start(const char *name, int latency_ms, char *err, size_t n);
void pau_device_stop(void);
void pau_device_info(char *name, size_t n, char *backend, size_t bn, double *latency_ms);
bool pau_backend_select(const char *name);                   /* "auto", "null", "alsa", ... */

PauClip *pau_clip_load(const char *path, char *err, size_t n);
bool pau_clip_save(const PauClip *c, const char *path, const char *format, char *err, size_t n);
unsigned char *pau_clip_wav(const PauClip *c, size_t *size); /* 16-bit WAV in memory */

typedef struct PauWriter PauWriter;
PauWriter *pau_writer_open(const char *path, const char *format, int ch, int rate, char *err, size_t n);
bool pau_writer_write(PauWriter *w, const float *data, int64_t frames);
bool pau_writer_close(PauWriter *w);

typedef struct PauStream PauStream;
PauStream *pau_stream_open(const char *path, double from, int *rate, int64_t *total, char *err, size_t n);
void pau_stream_attach(PauStream *s, PauVoice *v);  /* starts reading ahead */
void pau_stream_close(PauStream *s);
bool pau_streams_pump(void);                        /* offline: read now; false: nothing to do */

typedef struct {
  bool open, recording, paused, failed;
  double seconds;
  float level;      /* highest sample of the last tenth of a second */
  int64_t lost;
  int channels, rate;
  char path[1024], device[288];
} PauRecState;
bool pau_mic_open(const char *device, int channels, int rate, char *err, size_t n);
void pau_mic_close(void);
bool pau_rec_start(const char *path, double limit, char *err, size_t n);
void pau_rec_pause(bool paused);
bool pau_rec_stop(char *err, size_t n);
void pau_rec_state(PauRecState *s);
void pau_rec_rescue(void);                          /* any thread, right before _exit */
PauTap *pau_mic_tap(void);
bool pau_mic_from_file(const char *path, char *err, size_t n); /* operator: a file instead of a microphone */
bool pau_mic_monitor(PauRing *ring);                /* NULL detaches */
void pau_io_shutdown(void);
double pau_clock(void);
void pau_nap(double seconds);

/* ---- midi (pau_midi.c) ---------------------------------------------------------------------------- */
typedef struct { char name[256], system[64]; bool input; int id; } PauMidiPort;
typedef struct PauMidi PauMidi;
int pau_midi_ports(PauMidiPort *out, int max);
PauMidi *pau_midi_open(const char *name, bool input, char *err, size_t n);
void pau_midi_close(PauMidi *m);
bool pau_midi_send(PauMidi *m, int status, int d1, int d2, double delay, char *err, size_t n);
bool pau_midi_next(PauMidi *m, unsigned char msg[3], double *time);
void pau_midi_route(PauMidi *m, PauSynth *s, int channel);
void pau_midi_forget(PauSynth *s);                  /* call before removing a synth */
bool pau_midi_feed(PauMidi *m, int status, int d1, int d2);
void pau_midi_shutdown(void);
bool pau_midi_available(void);

/* ---- terminal and permission (pau_guard.c) ------------------------------------------------------------ */
bool pau_mic_allowed(char *err, size_t n);          /* asks at most once per run */
bool pau_mic_grant(const char *list, bool allow);   /* operator only; false: unknown name */
void pau_no_prompt(void);
extern int (*pau_ask_hook)(const char *question);   /* 1 yes, 0 no, -1 cannot ask */
extern atomic_int pau_interrupted, pau_closing;     /* Ctrl+C was pressed; pau_shutdown has begun */
void pau_catch_interrupt(void);
int pau_key(double seconds, char *buf, size_t n);   /* bytes read; 0 = none, -1 = no keyboard */
bool pau_keys_open(void);
void pau_keys_close(void);
void pau_status(const char *line);           /* the program's text next to it */
void pau_indicator(const PauRecState *s, int what); /* io thread */
enum { IND_OPEN, IND_START, IND_TICK, IND_PAUSE, IND_RESUME, IND_STOP, IND_CLOSE };

/* ---- POORIA binding (pau_natives.c) --------------------------------------------------------------------- */
void pau_set_args(int argc, char **argv);
void pau_shutdown(void);
int pau_render_to(const char *path, int rate, double seconds, char *err, size_t n); /* arm offline mode */
int pau_render_finish(double tail, char *err, size_t n);
#endif
