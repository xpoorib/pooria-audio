/* The mixer. The script thread builds the graph and sends commands; the audio
 * thread runs pau_render(). See the notes on threads in pau.h. */
#include "pau.h"

#include <time.h>

PauEngine pau;

/* ---- rings ------------------------------------------------------------------- */
bool pau_ring_init(PauRing *q, uint32_t min_frames, int ch) {
  uint32_t cap = 256;
  while (cap < min_frames) cap *= 2;
  q->buf = calloc((size_t)cap * ch, sizeof *q->buf);
  q->cap = cap;
  q->ch = ch;
  atomic_init(&q->r, 0);
  atomic_init(&q->w, 0);
  return q->buf != NULL;
}
void pau_ring_free(PauRing *q) { free(q->buf); q->buf = NULL; }
uint32_t pau_ring_used(PauRing *q) { return A_LOAD(q->w) - A_LOAD(q->r); }
uint32_t pau_ring_space(PauRing *q) { return q->cap - pau_ring_used(q); }

uint32_t pau_ring_write(PauRing *q, const float *src, uint32_t frames) {
  uint32_t w = A_GET(q->w), room = q->cap - (w - A_LOAD(q->r));
  if (frames > room) frames = room;
  uint32_t at = w & (q->cap - 1), first = q->cap - at < frames ? q->cap - at : frames;
  size_t f = sizeof(float) * q->ch;
  memcpy(q->buf + (size_t)at * q->ch, src, first * f);
  memcpy(q->buf, src + (size_t)first * q->ch, (frames - first) * f);
  A_STORE(q->w, w + frames);
  return frames;
}
uint32_t pau_ring_read(PauRing *q, float *dst, uint32_t frames) {
  uint32_t r = A_GET(q->r), have = A_LOAD(q->w) - r;
  if (frames > have) frames = have;
  uint32_t at = r & (q->cap - 1), first = q->cap - at < frames ? q->cap - at : frames;
  size_t f = sizeof(float) * q->ch;
  memcpy(dst, q->buf + (size_t)at * q->ch, first * f);
  memcpy(dst + (size_t)first * q->ch, q->buf, (frames - first) * f);
  A_STORE(q->r, r + frames);
  return frames;
}

void pau_tap_write(PauTap *t, const float *src, int frames, int ch) {
  int64_t w = A_GET(t->w);
  for (int i = 0; i < frames; i++) {
    size_t at = (size_t)((w + i) % PAU_TAP_FRAMES) * 2;
    A_SET(t->buf[at], src[i * ch]);
    A_SET(t->buf[at + 1], src[i * ch + ch - 1]);
  }
  A_STORE(t->w, w + frames);
}
int pau_tap_read(PauTap *t, float *mono, int frames) {
  int64_t w = A_LOAD(t->w);
  int have = (int)(w < frames ? w : frames);
  for (int i = 0; i < frames - have; i++) mono[i] = 0;
  for (int i = 0; i < have; i++) {
    size_t at = (size_t)((w - have + i) % PAU_TAP_FRAMES) * 2;
    mono[frames - have + i] = (A_GET(t->buf[at]) + A_GET(t->buf[at + 1])) * 0.5f;
  }
  return have;
}

/* ---- commands --------------------------------------------------------------------- */
enum { C_VOICE, C_BUS, C_BUS_REMOVE, C_FX, C_FX_REMOVE, C_SYNTH, C_SYNTH_REMOVE, C_SEND, C_TAP, C_NOTE, C_NOTE_OFF };
typedef struct { int type, i; void *a, *b; float x, y; int64_t at; } Cmd;
typedef struct { Cmd q[PAU_COMMANDS]; _Atomic uint32_t r, w; } CmdRing;
typedef struct { Cmd c; uint64_t seq; } Event;

static CmdRing from_script, from_midi;

/* audio thread */
static Event heap[PAU_EVENTS];
static int heap_len;
static atomic_int heap_used;
static uint64_t heap_seq;
static PauVoice *voices[PAU_VOICES];
static int n_voices;
static PauBus *buses[PAU_BUSES]; /* parents before children */
static int n_buses;
static PauSynth *synths[PAU_SYNTHS];
static int n_synths;
static float limiter_gain;
static float scratch[(PAU_TAPS + PAU_CHUNK * PAU_MAX_STEP + 2) * 2];

/* script thread */
enum { T_VOICE, T_BUS, T_FX, T_SYNTH };
typedef struct { int type; PauObj *obj; } Trash;
static Trash *trash;
static int n_trash, cap_trash;
static int count_voices, count_buses, count_synths, bus_order;
static PauBus *bus_list[PAU_BUSES];
static float ear_x, ear_y, ear_z, ear_yaw;

static bool cmd_push(CmdRing *q, const Cmd *c) {
  uint32_t w = A_GET(q->w);
  if (w - A_LOAD(q->r) >= PAU_COMMANDS) return false;
  q->q[w % PAU_COMMANDS] = *c;
  A_STORE(q->w, w + 1);
  return true;
}

/* Without a running device the script thread plays the audio thread's part. */
void pau_sync(void) {
  if (!A_LOAD(pau.live)) pau_render(NULL, 0);
}

static bool send(Cmd c) {
  for (int tries = 0; !cmd_push(&from_script, &c); tries++) {
    if (tries > 1000) return false; /* the device stopped calling back */
    if (A_LOAD(pau.live)) pau_nap(0.002);
    else pau_sync();
  }
  if (!A_LOAD(pau.live)) pau_sync();
  return true;
}

static void discard(int type, PauObj *obj) {
  if (n_trash == cap_trash) {
    int cap = cap_trash ? cap_trash * 2 : 64;
    Trash *t = realloc(trash, (size_t)cap * sizeof *t);
    if (!t) return; /* leaks one object rather than freeing it too early */
    trash = t;
    cap_trash = cap;
  }
  trash[n_trash++] = (Trash){type, obj};
}

static void voice_free(PauVoice *v) {
  if (v->stream) pau_stream_close(v->stream);
  if (v->clip) {
    v->clip->users--;
    if (v->clip->released && !v->clip->users) pau_clip_free(v->clip);
  }
  if (v->ring) { pau_ring_free(v->ring); free(v->ring); }
  free(v);
  count_voices--;
}

void pau_collect(void) {
  int kept = 0;
  for (int i = 0; i < n_trash; i++) {
    PauObj *o = trash[i].obj;
    if (!A_LOAD(o->dead)) { trash[kept++] = trash[i]; continue; }
    switch (trash[i].type) {
      case T_VOICE: voice_free((PauVoice *)o); break;
      case T_BUS: free(atomic_load(&((PauBus *)o)->tap)); free(o); count_buses--; break;
      case T_FX: pau_fx_free((PauFx *)o); break;
      case T_SYNTH: free(o); count_synths--; break;
    }
  }
  n_trash = kept;
}

/* ---- audio thread: event queue ------------------------------------------------------- */
static bool before(const Event *a, const Event *b) { return a->c.at != b->c.at ? a->c.at < b->c.at : a->seq < b->seq; }
static void heap_push(const Cmd *c) {
  if (heap_len == PAU_EVENTS) return; /* pau_note() refuses before this happens */
  int i = heap_len++;
  Event e = {*c, heap_seq++};
  for (; i && before(&e, &heap[(i - 1) / 2]); i = (i - 1) / 2) heap[i] = heap[(i - 1) / 2];
  heap[i] = e;
}
static void heap_sink(int i) {
  Event e = heap[i];
  for (int k; (k = 2 * i + 1) < heap_len; i = k) {
    if (k + 1 < heap_len && before(&heap[k + 1], &heap[k])) k++;
    if (!before(&heap[k], &e)) break;
    heap[i] = heap[k];
  }
  heap[i] = e;
}
static void heap_pop(void) {
  heap[0] = heap[--heap_len];
  if (heap_len) heap_sink(0);
}
static void heap_forget(const void *obj) {
  int kept = 0;
  for (int i = 0; i < heap_len; i++) if (heap[i].c.a != obj) heap[kept++] = heap[i];
  heap_len = kept;
  for (int i = heap_len / 2 - 1; i >= 0; i--) heap_sink(i);
}

static void retire(PauObj *o) { A_STORE(o->dead, 1); }

static void apply(const Cmd *c) {
  switch (c->type) {
    case C_VOICE: voices[n_voices++] = c->a; break;
    case C_BUS: buses[n_buses++] = c->a; break;
    case C_BUS_REMOVE: {
      PauBus *b = c->a;
      for (int i = 0; i < n_voices;) {
        if (voices[i]->bus != b) { i++; continue; }
        PauVoice *v = voices[i];
        voices[i] = voices[--n_voices];
        retire(&v->o);
      }
      for (int i = 0; i < n_synths; i++) if (synths[i]->bus == b) synths[i]->bus = b->parent;
      int kept = 0;
      for (int i = 0; i < n_buses; i++) {
        if (buses[i]->parent == b) buses[i]->parent = b->parent;
        for (int s = 0; s < PAU_SENDS; s++) if (buses[i]->send[s].to == b) buses[i]->send[s].to = NULL;
        if (buses[i] != b) buses[kept++] = buses[i];
      }
      n_buses = kept;
      for (int i = 0; i < b->nfx; i++) retire(&b->fx[i]->o);
      retire(&b->o);
      break;
    }
    case C_FX: {
      PauBus *b = c->b;
      b->fx[b->nfx++] = c->a;
      break;
    }
    case C_FX_REMOVE: {
      PauBus *b = c->b;
      int kept = 0;
      for (int i = 0; i < b->nfx; i++) if (b->fx[i] != c->a) b->fx[kept++] = b->fx[i];
      b->nfx = kept;
      retire(&((PauFx *)c->a)->o);
      break;
    }
    case C_SYNTH: synths[n_synths++] = c->a; break;
    case C_SYNTH_REMOVE: {
      int kept = 0;
      for (int i = 0; i < n_synths; i++) if (synths[i] != c->a) synths[kept++] = synths[i];
      n_synths = kept;
      heap_forget(c->a);
      retire(&((PauSynth *)c->a)->o);
      break;
    }
    case C_SEND: ((PauBus *)c->a)->send[c->i].to = c->b; break;
    case C_TAP: A_STORE(((PauBus *)c->a)->tap, c->b); break;
    case C_NOTE: pau_synth_on(c->a, c->x, c->y); break;
    case C_NOTE_OFF: pau_synth_off(c->a, c->i); break;
  }
}

static void take(CmdRing *q, uint32_t until, int64_t now) {
  uint32_t r = A_GET(q->r);
  for (; r != until; r++) {
    Cmd *c = &q->q[r % PAU_COMMANDS];
    if (c->at > now) heap_push(c);
    else apply(c);
  }
  A_SET(heap_used, heap_len); /* before r: the script adds both up */
  A_STORE(q->r, r);
}

/* ---- audio thread: voices ------------------------------------------------------------------ */
/* Next `n` source frames as stereo; returns how many were real. */
static int fetch(PauVoice *v, float *out, int n) {
  int got = 0;
  if (v->ring) {
    got = (int)pau_ring_read(v->ring, out, (uint32_t)n);
    if (got < n && !A_LOAD(v->eof) && !v->waits) atomic_fetch_add_explicit(&pau.underruns, 1, memory_order_relaxed);
  } else {
    const PauClip *c = v->clip;
    bool loop = A_GET(v->loop);
    while (got < n) {
      if (v->pos >= v->hi) {
        if (!loop || v->hi <= v->lo) break;
        v->pos = v->lo;
      }
      int m = (int)(v->hi - v->pos < n - got ? v->hi - v->pos : n - got);
      const float *s = c->data + v->pos * c->ch;
      float *d = out + 2 * got;
      if (c->ch == 2) memcpy(d, s, (size_t)m * 2 * sizeof *d);
      else for (int i = 0; i < m; i++) d[2 * i] = d[2 * i + 1] = s[i];
      v->pos += m;
      got += m;
    }
  }
  atomic_fetch_add_explicit(&v->played, got, memory_order_relaxed);
  memset(out + 2 * got, 0, (size_t)(n - got) * 2 * sizeof *out);
  return got;
}

static float approach(float from, float to, float step) { return fabsf(to - from) <= step ? to : from + (to > from ? step : -step); }

static void run_space(PauVoice *v, float *x, int n) {
  PauSpace *s = &v->sp;
  float gl = A_GET(s->gl), gr = A_GET(s->gr), dl = A_GET(s->dl), dr = A_GET(s->dr), sl = A_GET(s->sl), sr = A_GET(s->sr);
  for (int i = 0; i < n; i++) {
    s->line[s->at] = (x[2 * i] + x[2 * i + 1]) * 0.5f;
    s->cdl += (dl - s->cdl) * 0.002f;
    s->cdr += (dr - s->cdr) * 0.002f;
    s->cgl += (gl - s->cgl) * 0.004f;
    s->cgr += (gr - s->cgr) * 0.004f;
    float a = s->at + 128 - s->cdl, b = s->at + 128 - s->cdr;
    int ia = (int)a, ib = (int)b;
    float l = s->line[ia & 127] + (a - ia) * (s->line[(ia + 1) & 127] - s->line[ia & 127]);
    float r = s->line[ib & 127] + (b - ib) * (s->line[(ib + 1) & 127] - s->line[ib & 127]);
    s->yl += sl * (l - s->yl);
    s->yr += sr * (r - s->yr);
    x[2 * i] = s->yl * s->cgl;
    x[2 * i + 1] = s->yr * s->cgr;
    s->at = (s->at + 1) & 127;
  }
}

/* Mixes one voice into its track; false once it has ended. */
static bool run_voice(PauVoice *v, int64_t now, int n) {
  int64_t start = A_GET(v->start_at), stop = A_GET(v->stop_at);
  int off = 0;
  if (start >= now + n) return !A_GET(v->stopping);
  if (start > now) off = (int)(start - now);
  uint32_t fade = A_LOAD(v->fade_id);
  if (fade != v->fade_seen) {
    v->fade_seen = fade;
    v->env_to = A_GET(v->fade_to);
    v->env_step = A_GET(v->fade_step);
  }
  bool stopping = A_LOAD(v->stopping), paused = A_GET(v->paused);
  int stop_in = stop > 0 && stop < now + n ? (int)(stop > now ? stop - now : 0) : n;
  if (paused && v->hold == 0) return !stopping;

  float out[PAU_CHUNK * 2];
  int m = n - off;
  double step = v->step * pau_clampf(A_GET(v->pitch), 0.01f, 16);
  if (step > PAU_MAX_STEP) step = PAU_MAX_STEP;
  if (!v->primed) { /* line the first source frame up with the filter's centre */
    int lead = PAU_TAPS / 2 - 1;
    memset(v->hist, 0, sizeof v->hist);
    int got = fetch(v, v->hist + 2 * lead, PAU_TAPS - lead);
    if (v->ring && !got && !A_LOAD(v->eof)) return !stopping; /* nothing arrived yet */
    if (got < PAU_TAPS - lead && (!v->ring || A_LOAD(v->eof))) v->drained += PAU_TAPS - lead - got;
    v->primed = true;
  }
  double end = v->frac + m * step;
  int adv = (int)end;
  memcpy(scratch, v->hist, sizeof v->hist);
  bool eof = !v->ring || A_LOAD(v->eof);
  int got = fetch(v, scratch + 2 * PAU_TAPS, adv);
  if (got < adv && eof) v->drained += adv - got;
  pau_interpolate(scratch, v->frac, step, out, m);
  memcpy(v->hist, scratch + 2 * adv, sizeof v->hist);
  v->frac = end - adv;

  if (v->spatial) run_space(v, out, m);
  float volume = A_GET(v->volume), pan = v->spatial ? 0 : pau_clampf(A_GET(v->pan), -1, 1);
  float tl = volume * (pan > 0 ? cosf(pan * (float)M_PI_2) : 1), tr = volume * (pan < 0 ? cosf(pan * (float)M_PI_2) : 1);
  /* gain changes are spread over at least 5 ms so they never click */
  float slew = 1 / (0.005f * pau.rate), gl = v->gl, gr = v->gr;
  if (gl < 0) { gl = tl; gr = tr; }
  float dl = pau_clampf((tl - gl) / m, -slew, slew), dr = pau_clampf((tr - gr) / m, -slew, slew);
  float *mix = v->bus->buf + 2 * off, env = v->env, hold = v->hold;
  for (int i = 0; i < m; i++) {
    if (off + i >= stop_in && v->env_to != 0) { v->env_to = 0; v->env_step = slew; }
    gl += dl;
    gr += dr;
    env = approach(env, v->env_to, v->env_step);
    hold = approach(hold, paused ? 0 : 1, slew);
    mix[2 * i] += out[2 * i] * gl * env * hold;
    mix[2 * i + 1] += out[2 * i + 1] * gr * env * hold;
  }
  if (dl != slew && dl != -slew) gl = tl;
  if (dr != slew && dr != -slew) gr = tr;
  v->gl = gl;
  v->gr = gr;
  v->env = env;
  v->hold = hold;
  if (env == 0 && v->env_to == 0 && (stopping || stop_in < n)) return false;
  return v->drained < PAU_TAPS;
}

/* ---- audio thread: tracks -------------------------------------------------------------------- */
static void run_bus(PauBus *b, int n) {
  float *x = b->buf;
  for (int i = 0; i < b->nfx; i++)
    if (!pau_fx_run(b->fx[i], x, n)) atomic_fetch_add_explicit(&pau.faults, 1, memory_order_relaxed);
  float volume = A_GET(b->gate) ? A_GET(b->volume) : 0, pan = pau_clampf(A_GET(b->pan), -1, 1);
  float tl = volume * (pan > 0 ? cosf(pan * (float)M_PI_2) : 1), tr = volume * (pan < 0 ? cosf(pan * (float)M_PI_2) : 1);
  float slew = 1 / (0.005f * pau.rate), lim = slew * n;
  float el = b->gl + pau_clampf(tl - b->gl, -lim, lim), er = b->gr + pau_clampf(tr - b->gr, -lim, lim);
  float dl = (el - b->gl) / n, dr = (er - b->gr) / n, gl = b->gl, gr = b->gr, pl = 0, pr = 0, sum = 0;
  for (int i = 0; i < n; i++) {
    float l = x[2 * i] *= gl += dl, r = x[2 * i + 1] *= gr += dr;
    pl = fmaxf(pl, fabsf(l));
    pr = fmaxf(pr, fabsf(r));
    sum += l * l + r * r;
  }
  b->gl = el;
  b->gr = er;
  if (pl > A_GET(b->peak_l)) A_SET(b->peak_l, pl);
  if (pr > A_GET(b->peak_r)) A_SET(b->peak_r, pr);
  b->power += (sum / (2 * n) - b->power) * (1 - expf(-n / (0.12f * pau.rate)));
  A_SET(b->rms, sqrtf(b->power));
  PauTap *tap = A_LOAD(b->tap);
  if (tap) pau_tap_write(tap, x, n, 2);
  for (int s = 0; s < PAU_SENDS; s++) {
    if (!b->send[s].to) continue;
    float *d = b->send[s].to->buf, a = b->send[s].now, da = (A_GET(b->send[s].amount) - a) / n;
    for (int i = 0; i < n; i++) { a += da; d[2 * i] += x[2 * i] * a; d[2 * i + 1] += x[2 * i + 1] * a; }
    b->send[s].now = A_GET(b->send[s].amount);
  }
  if (b->parent) for (int i = 0; i < 2 * n; i++) b->parent->buf[i] += x[i];
}

/* Fills `out` with interleaved stereo. frames == 0 only takes commands. */
void pau_render(float *out, int frames) {
  int64_t now = A_GET(pau.now);
  uint64_t fp = pau_fp_enter();
  for (;;) {
    /* Notes from the midi thread that precede a removal must be taken first. */
    uint32_t script = A_LOAD(from_script.w), midi = A_LOAD(from_midi.w);
    take(&from_midi, midi, now);
    take(&from_script, script, now);
    while (heap_len && heap[0].c.at <= now) { Cmd c = heap[0].c; heap_pop(); apply(&c); }
    A_SET(heap_used, heap_len);
    if (frames <= 0) break;

    int n = frames < PAU_CHUNK ? frames : PAU_CHUNK;
    if (heap_len && heap[0].c.at - now < n) n = (int)(heap[0].c.at - now);
    for (int i = 0; i < n_buses; i++) memset(buses[i]->buf, 0, (size_t)n * 2 * sizeof(float));
    for (int i = 0; i < n_voices;) {
      PauVoice *v = voices[i];
      if (run_voice(v, now, n)) { i++; continue; }
      voices[i] = voices[--n_voices];
      retire(&v->o);
    }
    for (int i = 0; i < n_synths; i++) pau_synth_run(synths[i], synths[i]->bus->buf, n);
    for (int i = n_buses - 1; i >= 0; i--) run_bus(buses[i], n);
    if (pau_limit(pau.master->buf, n, &limiter_gain, 1.0f, 0.0002f) < 1) atomic_fetch_add_explicit(&pau.limited, 1, memory_order_relaxed);
    memcpy(out, pau.master->buf, (size_t)n * 2 * sizeof *out);
    out += 2 * n;
    frames -= n;
    now += n;
    A_STORE(pau.now, now);
  }
  pau_fp_leave(fp);
}

/* ---- script thread: engine ----------------------------------------------------------------------- */
bool pau_engine_init(int rate) {
  if (pau.master) return true;
  pau_dsp_init();
  pau.rate = rate;
  limiter_gain = 1;
  pau.master = pau_bus_new(NULL);
  return pau.master && pau_bus_tap(pau.master); /* always ready for visualizers */
}

void pau_engine_set_rate(int rate) { pau.rate = rate; }

/* The device must be stopped. */
void pau_engine_shutdown(void) {
  if (!pau.master) return;
  pau_sync();
  for (int i = 0; i < n_voices; i++) retire(&voices[i]->o);
  for (int i = 0; i < n_synths; i++) retire(&synths[i]->o);
  for (int i = 0; i < n_buses; i++) {
    for (int k = 0; k < buses[i]->nfx; k++) { retire(&buses[i]->fx[k]->o); discard(T_FX, &buses[i]->fx[k]->o); }
    retire(&buses[i]->o);
    discard(T_BUS, &buses[i]->o);
  }
  n_voices = n_synths = n_buses = heap_len = 0;
  pau_collect();
  free(trash);
  trash = NULL;
  n_trash = cap_trash = bus_order = 0;
  memset(bus_list, 0, sizeof bus_list);
  pau.master = NULL;
  A_SET(pau.now, 0);
}

int pau_active_voices(void) { pau_collect(); return count_voices; }

/* Only meaningful when no device runs: is there anything left to render? */
bool pau_busy(void) {
  if (n_voices || heap_len) return true;
  for (int i = 0; i < n_synths; i++)
    for (int k = 0; k < PAU_POLY; k++) if (synths[i]->notes[k].stage) return true;
  return A_GET(pau.master->rms) > 1e-5f;
}

/* ---- script thread: tracks -------------------------------------------------------------------------- */
PauBus *pau_bus_new(PauBus *parent) {
  pau_collect();
  if (count_buses >= PAU_BUSES) return NULL;
  PauBus *b = calloc(1, sizeof *b);
  if (!b) return NULL;
  b->parent = b->up = parent;
  A_SET(b->volume, 1);
  A_SET(b->gate, 1);
  b->gl = b->gr = 1;
  b->order = bus_order++;
  if (!send((Cmd){.type = C_BUS, .a = b})) { free(b); return NULL; }
  count_buses++;
  for (int i = 0; i < PAU_BUSES; i++) if (!bus_list[i]) { bus_list[i] = b; break; }
  return b;
}

void pau_bus_remove(PauBus *b) {
  if (b == pau.master || !send((Cmd){.type = C_BUS_REMOVE, .a = b})) return;
  for (int i = 0; i < b->fx_count; i++) discard(T_FX, &b->fx_list[i]->o);
  discard(T_BUS, &b->o);
  for (int i = 0; i < PAU_BUSES; i++) {
    PauBus *o = bus_list[i];
    if (o == b) { bus_list[i] = NULL; continue; }
    if (!o) continue;
    if (o->up == b) o->up = b->up;
    for (int k = 0; k < PAU_SENDS; k++) if (o->send_to[k] == b) o->send_to[k] = NULL;
  }
  pau_bus_gates();
}

static bool inside(PauBus *b, PauBus *top) {
  for (; b; b = b->up) if (b == top) return true;
  return false;
}
/* Muted tracks are silent. Once any track is solo, only solo tracks, what is
 * inside them and the tracks they are inside of can be heard. */
void pau_bus_gates(void) {
  bool any = false;
  for (int i = 0; i < PAU_BUSES; i++) any |= bus_list[i] && bus_list[i]->solo;
  for (int i = 0; i < PAU_BUSES; i++) {
    PauBus *b = bus_list[i];
    if (!b) continue;
    bool heard = !any || b == pau.master;
    for (int k = 0; !heard && k < PAU_BUSES; k++) {
      PauBus *s = bus_list[k];
      if (!s || !s->solo) continue;
      heard = inside(b, s) || inside(s, b);
      for (int j = 0; !heard && j < PAU_SENDS; j++) heard = s->send_to[j] == b; /* its reverb */
    }
    A_SET(b->gate, heard && !b->mute);
  }
}

PauTap *pau_bus_tap(PauBus *b) {
  PauTap *t = A_LOAD(b->tap);
  if (t) return t;
  t = calloc(1, sizeof *t);
  if (t && !send((Cmd){.type = C_TAP, .a = b, .b = t})) { free(t); return NULL; }
  return t;
}

int pau_bus_send(PauBus *from, PauBus *to, float amount) {
  if (to->order >= from->order) return -1; /* mixed later than its target */
  int slot = -1;
  for (int i = PAU_SENDS - 1; i >= 0; i--) {
    if (from->send_to[i] == to) { A_SET(from->send[i].amount, amount); return 0; }
    if (!from->send_to[i]) slot = i;
  }
  if (slot < 0) return -2;
  A_SET(from->send[slot].amount, amount);
  from->send_to[slot] = to;
  send((Cmd){.type = C_SEND, .a = from, .b = to, .i = slot});
  return 0;
}

bool pau_fx_add(PauBus *b, PauFx *fx) {
  if (b->fx_count >= PAU_FX_SLOTS) return false;
  fx->bus = b;
  if (!send((Cmd){.type = C_FX, .a = fx, .b = b})) return false;
  b->fx_list[b->fx_count++] = fx;
  return true;
}
void pau_fx_remove(PauFx *fx) {
  PauBus *b = fx->bus;
  int kept = 0;
  for (int i = 0; i < b->fx_count; i++) if (b->fx_list[i] != fx) b->fx_list[kept++] = b->fx_list[i];
  b->fx_count = kept;
  if (send((Cmd){.type = C_FX_REMOVE, .a = fx, .b = b})) discard(T_FX, &fx->o);
}

/* ---- script thread: voices ------------------------------------------------------------------------------ */
PauVoice *pau_voice_new(PauBus *b) {
  pau_collect();
  if (count_voices >= PAU_VOICES) return NULL;
  PauVoice *v = calloc(1, sizeof *v);
  if (!v) return NULL;
  v->bus = b;
  v->step = 1;
  A_SET(v->volume, 1);
  A_SET(v->pitch, 1);
  v->env = v->env_to = v->hold = 1;
  v->env_step = 1;
  v->gl = v->gr = -1; /* start at the target instead of fading in */
  count_voices++;
  return v;
}
bool pau_voice_start(PauVoice *v) {
  if (v->clip) v->clip->users++;
  if (send((Cmd){.type = C_VOICE, .a = v})) return true;
  voice_free(v);
  return false;
}
void pau_voice_fade(PauVoice *v, float to, double seconds) {
  double frames = seconds * pau.rate;
  A_SET(v->fade_to, to);
  A_SET(v->fade_step, frames < 1 ? 2.0f : (float)(1 / frames));
  atomic_fetch_add_explicit(&v->fade_id, 1, memory_order_release);
}
void pau_voice_stop(PauVoice *v, double seconds) {
  pau_voice_fade(v, 0, seconds < 0.005 ? 0.005 : seconds);
  A_STORE(v->stopping, 1);
}
void pau_voice_release(PauVoice *v) { discard(T_VOICE, &v->o); }

/* Position of a sound relative to the listener: distance sets the level, the
 * direction sets level, arrival time and brightness at each ear. */
void pau_voice_place(PauVoice *v) {
  float dx = v->x - ear_x, dy = v->y - ear_y, dz = v->z - ear_z;
  float c = cosf(ear_yaw), s = sinf(ear_yaw), right = dx * c + dz * s, front = dx * s - dz * c;
  float dist = sqrtf(dx * dx + dy * dy + dz * dz), near = fmaxf(v->distance, 0.001f);
  float level = near / fmaxf(dist, near); /* half as loud at twice the distance */
  float side = dist > 1e-4f ? right / dist : 0, behind = dist > 1e-4f ? fmaxf(0, -front / dist) : 0;
  float angle = (side + 1) * (float)M_PI_4;
  PauSpace *p = &v->sp;
  A_SET(p->gl, level * cosf(angle));
  A_SET(p->gr, level * sinf(angle));
  float itd = 0.00066f * pau.rate; /* sound needs up to 0.66 ms around the head */
  if (itd > 120) itd = 120;
  A_SET(p->dl, 1 + fmaxf(0, side) * itd);
  A_SET(p->dr, 1 + fmaxf(0, -side) * itd);
  float hl = 18000 * powf(0.12f, fmaxf(0, side)) * (1 - 0.6f * behind), hr = 18000 * powf(0.12f, fmaxf(0, -side)) * (1 - 0.6f * behind);
  A_SET(p->sl, 1 - expf(-2 * (float)M_PI * hl / pau.rate));
  A_SET(p->sr, 1 - expf(-2 * (float)M_PI * hr / pau.rate));
  if (!v->spatial) {
    v->spatial = true;
    p->cgl = A_GET(p->gl);
    p->cgr = A_GET(p->gr);
    p->cdl = A_GET(p->dl);
    p->cdr = A_GET(p->dr);
  }
}
void pau_listener(float x, float y, float z, float yaw) { ear_x = x; ear_y = y; ear_z = z; ear_yaw = yaw; }

/* ---- script thread: synths ----------------------------------------------------------------------------------- */
PauSynth *pau_synth_new(PauBus *b) {
  pau_collect();
  if (count_synths >= PAU_SYNTHS) return NULL;
  PauSynth *s = calloc(1, sizeof *s);
  if (!s) return NULL;
  pau_synth_init(s, pau.rate);
  s->bus = b;
  if (!send((Cmd){.type = C_SYNTH, .a = s})) { free(s); return NULL; }
  count_synths++;
  return s;
}
void pau_synth_remove(PauSynth *s) {
  pau_midi_forget(s);
  if (send((Cmd){.type = C_SYNTH_REMOVE, .a = s})) discard(T_SYNTH, &s->o);
}

static bool room_for_events(int n) {
  uint32_t waiting = A_GET(from_script.w) - A_LOAD(from_script.r); /* read before heap_used */
  return A_GET(heap_used) + (int)waiting + n <= PAU_EVENTS;
}
bool pau_note(PauSynth *s, float note, float velocity, int64_t at, double seconds) {
  if (!room_for_events(2)) return false;
  if (!send((Cmd){.type = C_NOTE, .a = s, .x = note, .y = velocity, .at = at})) return false;
  if (seconds < 0) return true;
  int64_t from = at > A_GET(pau.now) ? at : A_GET(pau.now);
  return pau_note_off(s, (int)lroundf(note), from + (int64_t)(seconds * pau.rate));
}
bool pau_note_off(PauSynth *s, int note, int64_t at) {
  return room_for_events(1) && send((Cmd){.type = C_NOTE_OFF, .a = s, .i = note, .at = at});
}
bool pau_midi_note(PauSynth *s, int note, float velocity) {
  Cmd c = {.type = velocity > 0 ? C_NOTE : C_NOTE_OFF, .a = s, .i = note, .x = (float)note, .y = velocity};
  return cmd_push(&from_midi, &c);
}
