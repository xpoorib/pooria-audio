/* Devices, audio files, read-ahead streaming and recording.
 *
 * miniaudio and stb_vorbis are compiled into this file with private symbols,
 * so the runtime can be linked next to other users of them (POORIA Game's
 * raylib carries its own copy). */
#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include "pau.h"

#include <pthread.h>
#include <stdio.h>
#include <time.h>

#define stb_vorbis_get_info pau_v_get_info
#define stb_vorbis_get_comment pau_v_get_comment
#define stb_vorbis_get_error pau_v_get_error
#define stb_vorbis_close pau_v_close
#define stb_vorbis_get_sample_offset pau_v_get_sample_offset
#define stb_vorbis_get_file_offset pau_v_get_file_offset
#define stb_vorbis_open_pushdata pau_v_open_pushdata
#define stb_vorbis_decode_frame_pushdata pau_v_decode_frame_pushdata
#define stb_vorbis_flush_pushdata pau_v_flush_pushdata
#define stb_vorbis_decode_memory pau_v_decode_memory
#define stb_vorbis_open_memory pau_v_open_memory
#define stb_vorbis_seek_frame pau_v_seek_frame
#define stb_vorbis_seek pau_v_seek
#define stb_vorbis_seek_start pau_v_seek_start
#define stb_vorbis_stream_length_in_samples pau_v_length_in_samples
#define stb_vorbis_stream_length_in_seconds pau_v_length_in_seconds
#define stb_vorbis_get_frame_float pau_v_get_frame_float
#define stb_vorbis_get_frame_short_interleaved pau_v_get_frame_short_interleaved
#define stb_vorbis_get_frame_short pau_v_get_frame_short
#define stb_vorbis_get_samples_float_interleaved pau_v_get_samples_float_interleaved
#define stb_vorbis_get_samples_float pau_v_get_samples_float
#define stb_vorbis_get_samples_short_interleaved pau_v_get_samples_short_interleaved
#define stb_vorbis_get_samples_short pau_v_get_samples_short
#define stb_vorbis_open_filename pau_v_open_filename
#define stb_vorbis_open_file pau_v_open_file
#define stb_vorbis_open_file_section pau_v_open_file_section
#define stb_vorbis_decode_filename pau_v_decode_filename
#define STB_VORBIS_HEADER_ONLY
#include "extras/stb_vorbis.c"

#define MA_API static
#define ma_atomic_global_lock pau_ma_atomic_lock
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#define MA_NO_GENERATION
#define MINIAUDIO_IMPLEMENTATION
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wpragmas"
#include "miniaudio.h"
#undef STB_VORBIS_HEADER_ONLY
#include "extras/stb_vorbis.c"
#pragma GCC diagnostic pop
#undef L
#undef C
#undef R

double pau_clock(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec + t.tv_nsec * 1e-9;
}
void pau_nap(double seconds) {
  if (seconds <= 0) return;
  struct timespec t = {(time_t)seconds, (long)((seconds - (double)(time_t)seconds) * 1e9)};
  nanosleep(&t, NULL);
}

/* Does `s` start with the first `n` letters of `part`, ignoring case? */
static bool starts(const char *s, const char *part, size_t n) {
  for (size_t i = 0; i < n; i++) {
    int a = (unsigned char)s[i], b = (unsigned char)part[i];
    if ((a >= 'A' && a <= 'Z' ? a + 32 : a) != (b >= 'A' && b <= 'Z' ? b + 32 : b)) return false;
  }
  return true;
}

static void explain(char *err, size_t n, const char *what, const char *path, ma_result r) {
  snprintf(err, n, "%s%s%s%s: %s", what, path ? " '" : "", path ? path : "", path ? "'" : "", ma_result_description(r));
}

/* ---- files ------------------------------------------------------------------- */
/* Opens WAV, FLAC, MP3 or Ogg Vorbis as float with one or two channels. */
static ma_result decoder_open(ma_decoder *d, const char *path, int *ch, int *rate) {
  ma_uint32 channels = 0, hz = 0;
  for (int pass = 0; pass < 2; pass++) {
    ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, pass ? 2 : 0, 0);
    ma_result r = ma_decoder_init_file(path, &cfg, d);
    if (r != MA_SUCCESS) return r;
    r = ma_decoder_get_data_format(d, NULL, &channels, &hz, NULL, 0);
    if (r != MA_SUCCESS || !channels || !hz) { ma_decoder_uninit(d); return r != MA_SUCCESS ? r : MA_INVALID_FILE; }
    if (channels <= 2) break;
    ma_decoder_uninit(d); /* surround: open again, mixed down to stereo */
  }
  *ch = (int)channels;
  *rate = (int)hz;
  return MA_SUCCESS;
}

PauClip *pau_clip_load(const char *path, char *err, size_t n) {
  ma_decoder d;
  int ch, rate;
  ma_result r = decoder_open(&d, path, &ch, &rate);
  if (r != MA_SUCCESS) {
    explain(err, n, "cannot read audio file", path, r == MA_NO_BACKEND || r == MA_INVALID_FILE ? MA_FORMAT_NOT_SUPPORTED : r);
    return NULL;
  }
  int64_t cap = 65536, len = 0;
  ma_uint64 known = 0;
  if (ma_decoder_get_length_in_pcm_frames(&d, &known) == MA_SUCCESS && known > 0 && known < (1ull << 33)) cap = (int64_t)known + 1;
  float *data = malloc((size_t)cap * ch * sizeof *data);
  while (data) {
    if (len == cap) {
      float *bigger = realloc(data, (size_t)(cap * 2) * ch * sizeof *data);
      if (!bigger) { free(data); data = NULL; break; }
      data = bigger;
      cap *= 2;
    }
    ma_uint64 got = 0;
    r = ma_decoder_read_pcm_frames(&d, data + len * ch, (ma_uint64)(cap - len), &got);
    len += (int64_t)got;
    if (r != MA_SUCCESS || !got) break;
  }
  ma_decoder_uninit(&d);
  PauClip *c = data ? calloc(1, sizeof *c) : NULL;
  if (!c) { free(data); snprintf(err, n, "not enough memory for '%s'", path); return NULL; }
  float *fit = realloc(data, (size_t)(len ? len : 1) * ch * sizeof *data);
  *c = (PauClip){.data = fit ? fit : data, .frames = len, .ch = ch, .rate = rate};
  return c;
}

struct PauWriter { ma_encoder e; ma_format format; int ch; bool failed; };

PauWriter *pau_writer_open(const char *path, const char *format, int ch, int rate, char *err, size_t n) {
  ma_format f = !strcmp(format, "pcm16") ? ma_format_s16 : !strcmp(format, "pcm24") ? ma_format_s24 : !strcmp(format, "float32") ? ma_format_f32 : ma_format_unknown;
  if (f == ma_format_unknown) { snprintf(err, n, "unknown sample format '%s' (pcm16, pcm24 or float32)", format); return NULL; }
  size_t len = strlen(path);
  if (len < 4 || (strcmp(path + len - 4, ".wav") && strcmp(path + len - 4, ".WAV"))) {
    snprintf(err, n, "cannot write '%s': only .wav files can be written", path);
    return NULL;
  }
  PauWriter *w = calloc(1, sizeof *w);
  if (!w) { snprintf(err, n, "out of memory"); return NULL; }
  ma_encoder_config cfg = ma_encoder_config_init(ma_encoding_format_wav, f, (ma_uint32)ch, (ma_uint32)rate);
  ma_result r = ma_encoder_init_file(path, &cfg, &w->e);
  if (r != MA_SUCCESS) { explain(err, n, "cannot write", path, r); free(w); return NULL; }
  w->format = f;
  w->ch = ch;
  return w;
}
bool pau_writer_write(PauWriter *w, const float *data, int64_t frames) {
  unsigned char buf[4096 * 4];
  int64_t step = (int64_t)(sizeof buf / (4 * (size_t)w->ch));
  for (int64_t i = 0; i < frames && !w->failed; i += step) {
    ma_uint64 m = (ma_uint64)(frames - i < step ? frames - i : step), wrote = 0;
    ma_convert_pcm_frames_format(buf, w->format, data + i * w->ch, ma_format_f32, m, (ma_uint32)w->ch, ma_dither_mode_none);
    w->failed = ma_encoder_write_pcm_frames(&w->e, buf, m, &wrote) != MA_SUCCESS || wrote != m;
  }
  return !w->failed;
}
bool pau_writer_close(PauWriter *w) {
  bool ok = !w->failed;
  ma_encoder_uninit(&w->e);
  free(w);
  return ok;
}

bool pau_clip_save(const PauClip *c, const char *path, const char *format, char *err, size_t n) {
  PauWriter *w = pau_writer_open(path, format, c->ch, c->rate, err, n);
  if (!w) return false;
  bool ok = pau_writer_write(w, c->data, c->frames);
  ok = pau_writer_close(w) && ok;
  if (!ok) snprintf(err, n, "could not write all of '%s' (disk full?)", path);
  return ok;
}

unsigned char *pau_clip_wav(const PauClip *c, size_t *size) {
  size_t bytes = (size_t)c->frames * c->ch * 2;
  unsigned char *b = malloc(44 + bytes);
  if (!b || bytes > 0x7FFFFFFFu) { free(b); return NULL; }
  uint32_t head[11] = {0x46464952, (uint32_t)(36 + bytes), 0x45564157, 0x20746D66, 16, 1u | (uint32_t)c->ch << 16,
                       (uint32_t)c->rate, (uint32_t)(c->rate * c->ch * 2), (uint32_t)(c->ch * 2) | 16u << 16, 0x61746164, (uint32_t)bytes};
  for (int i = 0; i < 44; i++) b[i] = (unsigned char)(head[i / 4] >> (8 * (i % 4)));
  ma_convert_pcm_frames_format(b + 44, ma_format_s16, c->data, ma_format_f32, (ma_uint64)c->frames, (ma_uint32)c->ch, ma_dither_mode_none);
  *size = 44 + bytes;
  return b;
}

/* ---- the io thread ----------------------------------------------------------------- */
static pthread_mutex_t io_lock = PTHREAD_MUTEX_INITIALIZER; /* never taken by callbacks */
static pthread_t io_thread;
static bool io_running;
static atomic_int io_quit;

struct PauStream { ma_decoder d; int ch; PauVoice *v; bool finished; PauStream *next; };
static PauStream *streams;

/* Decodes ahead until the ring is full. */
static bool stream_fill(PauStream *s) {
  float raw[2048 * 2], two[2048 * 2];
  bool worked = false;
  int empty = 0;
  while (!s->finished && pau_ring_space(s->v->ring) >= 2048) {
    ma_uint64 got = 0;
    ma_decoder_read_pcm_frames(&s->d, raw, 2048, &got);
    const float *src = raw;
    if (s->ch == 1) {
      for (ma_uint64 i = 0; i < got; i++) two[2 * i] = two[2 * i + 1] = raw[i];
      src = two;
    }
    if (got) { pau_ring_write(s->v->ring, src, (uint32_t)got); worked = true; empty = 0; }
    if (got == 2048) continue;
    if (got == 0) empty++;
    if (!A_GET(s->v->loop) || empty > 1 || ma_decoder_seek_to_pcm_frame(&s->d, 0) != MA_SUCCESS) {
      s->finished = true;
      A_STORE(s->v->eof, 1);
    }
  }
  return worked;
}

bool pau_streams_pump(void) {
  bool any = false;
  pthread_mutex_lock(&io_lock);
  for (PauStream *s = streams; s; s = s->next) any |= stream_fill(s);
  pthread_mutex_unlock(&io_lock);
  return any;
}

static void rec_drain(void);
static void rec_tick(void);

static void *io_main(void *arg) {
  (void)arg;
  while (!A_LOAD(io_quit)) {
    pthread_mutex_lock(&io_lock);
    for (PauStream *s = streams; s; s = s->next) stream_fill(s);
    rec_drain();
    rec_tick();
    pthread_mutex_unlock(&io_lock);
    pau_nap(0.005);
  }
  return NULL;
}
static bool io_start(void) {
  if (io_running) return true;
  A_STORE(io_quit, 0);
  io_running = pthread_create(&io_thread, NULL, io_main, NULL) == 0;
  return io_running;
}

PauStream *pau_stream_open(const char *path, double from, int *rate, int64_t *total, char *err, size_t n) {
  PauStream *s = calloc(1, sizeof *s);
  if (!s) { snprintf(err, n, "out of memory"); return NULL; }
  ma_result r = decoder_open(&s->d, path, &s->ch, rate);
  if (r != MA_SUCCESS) {
    explain(err, n, "cannot read audio file", path, r == MA_NO_BACKEND || r == MA_INVALID_FILE ? MA_FORMAT_NOT_SUPPORTED : r);
    free(s);
    return NULL;
  }
  ma_uint64 len = 0;
  ma_decoder_get_length_in_pcm_frames(&s->d, &len);
  *total = (int64_t)len;
  if (from > 0) ma_decoder_seek_to_pcm_frame(&s->d, (ma_uint64)(from * *rate));
  return s;
}
void pau_stream_attach(PauStream *s, PauVoice *v) {
  s->v = v;
  v->stream = s;
  stream_fill(s); /* the first second is ready before the voice starts */
  pthread_mutex_lock(&io_lock);
  s->next = streams;
  streams = s;
  pthread_mutex_unlock(&io_lock);
  io_start();
}
void pau_stream_close(PauStream *s) {
  pthread_mutex_lock(&io_lock);
  for (PauStream **p = &streams; *p; p = &(*p)->next) if (*p == s) { *p = s->next; break; }
  pthread_mutex_unlock(&io_lock);
  ma_decoder_uninit(&s->d);
  free(s);
}

/* ---- devices ------------------------------------------------------------------------------- */
static ma_context ctx;
static bool ctx_ready;
static ma_backend chosen = ma_backend_null;
static bool backend_set;
static ma_device play_dev;
static bool play_open;
static double last_call, buffer_time;

bool pau_backend_select(const char *name) {
  if (ctx_ready) return false;
  if (!strcmp(name, "auto")) { backend_set = false; return true; }
  for (int b = 0; b <= (int)ma_backend_null; b++) {
    const char *full = ma_get_backend_name((ma_backend)b);
    if (full && starts(full, name, strlen(name)) && ma_is_backend_enabled((ma_backend)b)) { chosen = (ma_backend)b; backend_set = true; return true; }
  }
  return false;
}

static bool context(char *err, size_t n) {
  if (ctx_ready) return true;
  /* for programs without a --backend option, such as games */
  const char *wanted = backend_set ? NULL : getenv("POORIA_AUDIO_BACKEND");
  if (wanted && *wanted && !pau_backend_select(wanted)) { snprintf(err, n, "POORIA_AUDIO_BACKEND: the audio system '%.40s' does not exist here", wanted); return false; }
  ma_backend list[MA_BACKEND_COUNT];
  ma_uint32 count = 0;
  /* never fall back to the silent null backend without being asked to */
  if (backend_set) list[count++] = chosen;
  else for (int b = 0; b < (int)ma_backend_null; b++) if (ma_is_backend_enabled((ma_backend)b)) list[count++] = (ma_backend)b;
  ma_context_config cfg = ma_context_config_init();
  cfg.threadPriority = ma_thread_priority_realtime;
  ma_result r = ma_context_init(list, count, &cfg, &ctx);
  if (r != MA_SUCCESS) { snprintf(err, n, "no audio system found on this computer (%s)", ma_result_description(r)); return false; }
  return ctx_ready = true;
}

int pau_devices(PauDevice **out, char *err, size_t n) {
  if (!context(err, n)) return -1;
  ma_device_info *p, *c;
  ma_uint32 np, nc;
  ma_result r = ma_context_get_devices(&ctx, &p, &np, &c, &nc);
  if (r != MA_SUCCESS) { explain(err, n, "cannot list audio devices", NULL, r); return -1; }
  PauDevice *d = calloc(np + nc + 1, sizeof *d);
  if (!d) { snprintf(err, n, "out of memory"); return -1; }
  for (ma_uint32 i = 0; i < np + nc; i++) {
    bool play = i < np;
    ma_device_info *q = play ? &p[i] : &c[i - np], full;
    snprintf(d[i].name, sizeof d[i].name, "%s", q->name);
    d[i].output = play;
    d[i].is_default = q->isDefault;
    if (ma_context_get_device_info(&ctx, play ? ma_device_type_playback : ma_device_type_capture, &q->id, &full) == MA_SUCCESS && full.nativeDataFormatCount) {
      d[i].channels = (int)full.nativeDataFormats[0].channels;
      d[i].rate = (int)full.nativeDataFormats[0].sampleRate;
    }
  }
  *out = d;
  return (int)(np + nc);
}

/* "" is the default device; otherwise part of a name, ignoring case. */
static bool find_device(const char *name, bool output, ma_device_id *id, char *err, size_t n) {
  ma_device_info *p, *c;
  ma_uint32 np, nc;
  ma_result r = ma_context_get_devices(&ctx, &p, &np, &c, &nc);
  if (r != MA_SUCCESS) { explain(err, n, "cannot list audio devices", NULL, r); return false; }
  ma_device_info *list = output ? p : c;
  ma_uint32 count = output ? np : nc;
  size_t len = strlen(name);
  for (int exact = 1; exact >= 0; exact--)
    for (ma_uint32 i = 0; i < count; i++) {
      const char *q = list[i].name;
      bool hit = exact && !strcmp(q, name);
      for (; !exact && *q && !hit; q++) hit = starts(q, name, len);
      if (hit) { *id = list[i].id; return true; }
    }
  snprintf(err, n, "no %s device matches '%s'", output ? "output" : "input", name);
  return false;
}

/* THE PLAYBACK CALLBACK. */
static void on_play(ma_device *dev, void *out, const void *in, ma_uint32 frames) {
  (void)in;
  double t = pau_clock();
  if (last_call > 0 && t - last_call > buffer_time) atomic_fetch_add_explicit(&pau.late, 1, memory_order_relaxed);
  last_call = t;
  pau_render(out, (int)frames);
  float load = (float)((pau_clock() - t) * dev->sampleRate / frames);
  A_SET(pau.load, A_GET(pau.load) * 0.95f + load * 0.05f);
  if (load > A_GET(pau.load_max)) A_SET(pau.load_max, load);
  atomic_fetch_add_explicit(&pau.callbacks, 1, memory_order_relaxed);
}

bool pau_device_start(const char *name, int latency_ms, char *err, size_t n) {
  if (!context(err, n)) return false;
  ma_device_id id;
  if (*name && !find_device(name, true, &id, err, n)) return false;
  ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
  cfg.playback.format = ma_format_f32;
  cfg.playback.channels = 2;
  cfg.playback.pDeviceID = *name ? &id : NULL;
  cfg.sampleRate = (ma_uint32)pau.rate;
  cfg.periods = 3;
  cfg.periodSizeInFrames = (ma_uint32)(pau.rate * (latency_ms < 6 ? 6 : latency_ms) / 1000 / 3);
  cfg.noPreSilencedOutputBuffer = MA_TRUE;
  cfg.noClip = MA_TRUE;
  cfg.dataCallback = on_play;
  ma_result r = ma_device_init(&ctx, &cfg, &play_dev);
  if (r != MA_SUCCESS) { explain(err, n, "cannot open an audio output", NULL, r); return false; }
  buffer_time = (double)play_dev.playback.internalPeriodSizeInFrames * play_dev.playback.internalPeriods / play_dev.playback.internalSampleRate;
  last_call = 0;
  pau_sync();
  A_STORE(pau.live, 1);
  r = ma_device_start(&play_dev);
  if (r != MA_SUCCESS) {
    ma_device_uninit(&play_dev);
    A_STORE(pau.live, 0);
    explain(err, n, "cannot start the audio output", NULL, r);
    return false;
  }
  return play_open = true;
}
void pau_device_stop(void) {
  if (!play_open) return;
  ma_device_uninit(&play_dev); /* returns after the last callback */
  play_open = false;
  A_STORE(pau.live, 0);
  pau_sync();
}
void pau_device_info(char *name, size_t n, char *backend, size_t bn, double *latency_ms) {
  snprintf(name, n, "%s", play_open ? play_dev.playback.name : "");
  snprintf(backend, bn, "%s", ctx_ready ? ma_get_backend_name(ctx.backend) : "");
  *latency_ms = play_open ? buffer_time * 1000 : 0;
}

/* ---- microphone --------------------------------------------------------------------------------- */
static struct {
  ma_device dev;
  bool open;
  int ch, rate;
  char name[288], path[1024];
  PauRing ring;             /* callback -> io thread */
  PauTap *tap;
  PauClip *fake;            /* --mic-file */
  int64_t fake_at;
  PauWriter *writer;        /* io_lock */
  double limit;
  int ticks;
  _Atomic(PauRing *) monitor;
  atomic_int recording, paused, failed;
  _Atomic int64_t frames, lost, calls;
  AFloat peak, level;
} mic;

/* THE CAPTURE CALLBACK. */
static void on_capture(ma_device *dev, void *out, const void *in, ma_uint32 frames) {
  (void)dev;
  (void)out;
  const float *x = in;
  bool save = A_LOAD(mic.recording) && !A_GET(mic.paused);
  PauRing *mon = A_LOAD(mic.monitor);
  float peak = A_GET(mic.peak);
  while (frames) {
    float tmp[PAU_CHUNK * 2];
    int n = frames < PAU_CHUNK ? (int)frames : PAU_CHUNK;
    if (mic.fake) {
      for (int i = 0; i < n; i++, mic.fake_at++) {
        const float *s = mic.fake->data + (mic.fake_at % mic.fake->frames) * mic.fake->ch;
        for (int c = 0; c < mic.ch; c++) tmp[i * mic.ch + c] = s[c < mic.fake->ch ? c : mic.fake->ch - 1];
      }
      x = tmp;
    }
    for (int i = 0; i < n * mic.ch; i++) peak = fmaxf(peak, fabsf(x[i]));
    if (save) {
      uint32_t done = pau_ring_write(&mic.ring, x, (uint32_t)n);
      atomic_fetch_add_explicit(&mic.frames, done, memory_order_relaxed);
      if (done < (uint32_t)n) atomic_fetch_add_explicit(&mic.lost, n - done, memory_order_relaxed);
    }
    pau_tap_write(mic.tap, x, n, mic.ch);
    if (mon) {
      float two[PAU_CHUNK * 2];
      for (int i = 0; i < n; i++) { two[2 * i] = x[i * mic.ch]; two[2 * i + 1] = x[i * mic.ch + mic.ch - 1]; }
      pau_ring_write(mon, two, (uint32_t)n);
    }
    if (!mic.fake) x += n * mic.ch;
    frames -= (ma_uint32)n;
  }
  A_SET(mic.peak, peak);
  atomic_fetch_add_explicit(&mic.calls, 1, memory_order_release);
}

/* Waits until a callback that may still use an old value has returned. */
static void capture_settle(void) {
  if (!mic.open) return;
  int64_t from = atomic_load(&mic.calls);
  for (int i = 0; i < 250 && atomic_load(&mic.calls) < from + 2; i++) pau_nap(0.002);
}

bool pau_mic_from_file(const char *path, char *err, size_t n) {
  PauClip *c = pau_clip_load(path, err, n);
  if (!c) return false;
  if (!c->frames) { pau_clip_free(c); snprintf(err, n, "'%s' is empty", path); return false; }
  mic.fake = c;
  return true;
}

bool pau_mic_open(const char *device, int channels, int rate, char *err, size_t n) {
  if (mic.open) return true;
  if (!pau_mic_allowed(err, n)) return false;
  if (!context(err, n)) return false;
  ma_device_id id;
  if (*device && !find_device(device, false, &id, err, n)) return false;
  mic.ch = channels;
  mic.rate = rate;
  if (!mic.tap) mic.tap = calloc(1, sizeof *mic.tap);
  if (!mic.tap || !pau_ring_init(&mic.ring, (uint32_t)rate * 2, channels)) { snprintf(err, n, "out of memory"); return false; }
  if (mic.fake && mic.fake->rate != rate) {
    PauClip *c = pau_clip_resample(mic.fake, rate, 1);
    if (c) { pau_clip_free(mic.fake); mic.fake = c; }
  }
  mic.fake_at = 0;
  ma_device_config cfg = ma_device_config_init(ma_device_type_capture);
  cfg.capture.format = ma_format_f32;
  cfg.capture.channels = (ma_uint32)channels;
  cfg.capture.pDeviceID = *device ? &id : NULL;
  cfg.sampleRate = (ma_uint32)rate;
  cfg.periodSizeInMilliseconds = 10;
  cfg.dataCallback = on_capture;
  ma_result r = ma_device_init(&ctx, &cfg, &mic.dev);
  if (r == MA_SUCCESS && (r = ma_device_start(&mic.dev)) != MA_SUCCESS) ma_device_uninit(&mic.dev);
  if (r != MA_SUCCESS || !io_start()) { pau_ring_free(&mic.ring); explain(err, n, "cannot open the microphone", NULL, r); return false; }
  snprintf(mic.name, sizeof mic.name, "%s%s", mic.fake ? "file instead of " : "", mic.dev.capture.name);
  A_SET(mic.peak, 0);
  PauRecState s;
  pthread_mutex_lock(&io_lock);
  mic.open = true;
  pau_rec_state(&s);
  pau_indicator(&s, IND_OPEN);
  pthread_mutex_unlock(&io_lock);
  return true;
}

void pau_mic_close(void) {
  if (!mic.open) return;
  char err[64];
  pau_rec_stop(err, sizeof err);
  A_STORE(mic.monitor, NULL);
  ma_device_uninit(&mic.dev);
  PauRecState s;
  pau_rec_state(&s);
  pthread_mutex_lock(&io_lock);
  mic.open = false;
  pau_ring_free(&mic.ring);
  pau_indicator(&s, IND_CLOSE);
  pthread_mutex_unlock(&io_lock);
}

/* io_lock is held */
static void rec_drain(void) {
  if (!mic.writer) return;
  float buf[2048];
  uint32_t got, step = (uint32_t)(2048 / mic.ch);
  while ((got = pau_ring_read(&mic.ring, buf, step)))
    if (!pau_writer_write(mic.writer, buf, got)) { A_SET(mic.failed, 1); A_STORE(mic.recording, 0); }
  if (mic.limit > 0 && (double)A_GET(mic.frames) / mic.rate >= mic.limit) A_STORE(mic.recording, 0);
}
static void rec_tick(void) {
  if (!mic.open || ++mic.ticks < 20) return; /* ten times per second */
  mic.ticks = 0;
  A_SET(mic.level, atomic_exchange_explicit(&mic.peak, 0, memory_order_relaxed));
  PauRecState s;
  pau_rec_state(&s);
  pau_indicator(&s, IND_TICK);
}

bool pau_rec_start(const char *path, double limit, char *err, size_t n) {
  if (mic.writer) { snprintf(err, n, "already recording to '%s'", mic.path); return false; }
  PauWriter *w = pau_writer_open(path, "pcm16", mic.ch, mic.rate, err, n);
  if (!w) return false;
  pthread_mutex_lock(&io_lock);
  snprintf(mic.path, sizeof mic.path, "%s", path);
  mic.writer = w;
  mic.limit = limit;
  A_SET(mic.frames, 0);
  A_SET(mic.lost, 0);
  A_SET(mic.paused, 0);
  A_SET(mic.failed, 0);
  A_STORE(mic.recording, 1);
  PauRecState s;
  pau_rec_state(&s);
  pau_indicator(&s, IND_START);
  pthread_mutex_unlock(&io_lock);
  return true;
}
void pau_rec_pause(bool paused) {
  if (!mic.writer || (bool)A_GET(mic.paused) == paused) return;
  A_SET(mic.paused, paused);
  PauRecState s;
  pau_rec_state(&s);
  pthread_mutex_lock(&io_lock);
  pau_indicator(&s, paused ? IND_PAUSE : IND_RESUME);
  pthread_mutex_unlock(&io_lock);
}
bool pau_rec_stop(char *err, size_t n) {
  if (!mic.writer) { snprintf(err, n, "nothing is being recorded"); return false; }
  A_STORE(mic.recording, 0);
  capture_settle();
  PauRecState s;
  pau_rec_state(&s);
  pthread_mutex_lock(&io_lock);
  rec_drain();
  bool ok = pau_writer_close(mic.writer) && !A_GET(mic.failed);
  mic.writer = NULL;
  A_SET(mic.paused, 0);
  pau_indicator(&s, IND_STOP);
  pthread_mutex_unlock(&io_lock);
  if (!ok) snprintf(err, n, "could not write all of '%s' (disk full?)", mic.path);
  return ok;
}
/* The program does not react and is about to be ended from another thread:
 * complete the file. The lock is kept, so that nothing else touches it. */
void pau_rec_rescue(void) {
  pthread_mutex_lock(&io_lock);
  PauRecState s;
  pau_rec_state(&s);
  if (mic.writer) {
    A_STORE(mic.recording, 0);
    rec_drain();
    pau_writer_close(mic.writer);
    pau_indicator(&s, IND_STOP);
  }
  if (mic.open) pau_indicator(&s, IND_CLOSE);
}
void pau_rec_state(PauRecState *s) {
  *s = (PauRecState){.open = mic.open, .recording = A_LOAD(mic.recording), .paused = A_GET(mic.paused), .failed = A_GET(mic.failed),
                     .seconds = mic.rate ? (double)A_GET(mic.frames) / mic.rate : 0, .lost = A_GET(mic.lost), .channels = mic.ch, .rate = mic.rate};
  s->level = fmaxf(A_GET(mic.level), A_GET(mic.peak));
  snprintf(s->path, sizeof s->path, "%s", mic.path);
  snprintf(s->device, sizeof s->device, "%s", mic.name);
}
PauTap *pau_mic_tap(void) { return mic.open ? mic.tap : NULL; }
bool pau_mic_monitor(PauRing *ring) {
  if (!mic.open) return false;
  A_STORE(mic.monitor, ring);
  if (!ring) capture_settle();
  return true;
}

void pau_io_shutdown(void) {
  pau_mic_close();
  pau_device_stop();
  if (io_running) {
    A_STORE(io_quit, 1);
    pthread_join(io_thread, NULL);
    io_running = false;
  }
  if (ctx_ready) ma_context_uninit(&ctx);
  ctx_ready = false;
  if (mic.fake) { pau_clip_free(mic.fake); mic.fake = NULL; }
  free(mic.tap);
  mic.tap = NULL;
}
