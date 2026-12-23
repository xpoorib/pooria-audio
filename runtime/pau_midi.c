/* MIDI input and output through PortMidi. */
#define _GNU_SOURCE
#include "pau.h"

#include <pthread.h>
#include <stdio.h>
#ifndef PAU_NO_MIDI
#include "portmidi.h"
#include "porttime.h"
#endif

#if defined(__linux__) && !defined(PAU_NO_MIDI)
#include <dlfcn.h>
#define PAU_ALSA_NO_RENAME
#include "pau_alsa.h"
#define X(f) __typeof__(f) *pau_##f;
PAU_ALSA_FUNCTIONS(X)
#undef X
static void quiet(const char *file, int line, const char *function, int err, const char *fmt, ...) {
  (void)file; (void)line; (void)function; (void)err; (void)fmt;
}
static bool load_system(void) {
  static int state;
  if (state) return state > 0;
  state = -1;
  void *lib = dlopen("libasound.so.2", RTLD_NOW);
  if (!lib) return false;
#define X(f) if (!(pau_##f = (__typeof__(f) *)dlsym(lib, #f))) return false;
  PAU_ALSA_FUNCTIONS(X)
#undef X
  __typeof__(snd_lib_error_set_handler) *handler = (__typeof__(snd_lib_error_set_handler) *)dlsym(lib, "snd_lib_error_set_handler");
  if (handler) handler(quiet); /* problems are reported by our own messages */
  state = 1;
  return true;
}
#else
static bool load_system(void) { return true; }
#endif

enum { QUEUE = 1024 };
struct PauMidi {
#ifndef PAU_NO_MIDI
  PortMidiStream *stream;
#endif
  bool input, loop;
  int virtual_id;
  PauSynth *synth;          /* under lock */
  int channel;              /* 1-16; 0 = all */
  struct { unsigned char m[3]; double t; } q[QUEUE];
  _Atomic uint32_t r, w;    /* midi thread -> script */
  PauMidi *next;
};

/* Guards the list, the routes and PortMidi itself. Taken by the script and
 * midi threads, never by the audio thread. */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static PauMidi *list;
static pthread_t thread;
static bool running;
static atomic_int quit;

/* The caller holds the lock, which also makes both callers one producer for
 * the audio thread's note ring. */
static void receive(PauMidi *m, int status, int d1, int d2) {
  uint32_t w = A_GET(m->w);
  if (w - A_LOAD(m->r) < QUEUE) {
    m->q[w % QUEUE].m[0] = (unsigned char)status;
    m->q[w % QUEUE].m[1] = (unsigned char)d1;
    m->q[w % QUEUE].m[2] = (unsigned char)d2;
    m->q[w % QUEUE].t = pau_clock();
    A_STORE(m->w, w + 1);
  }
  PauSynth *s = m->synth;
  if (!s || status >= 0xF0 || (m->channel && (status & 15) + 1 != m->channel)) return;
  switch (status & 0xF0) {
    case 0x80: pau_midi_note(s, d1, 0); break;
    case 0x90: pau_midi_note(s, d1, d2 / 127.0f); break;
    case 0xB0:
      if (d1 == 64) A_SET(s->pedal, d2 >= 64);
      else if (d1 == 120 || d1 == 123) pau_midi_note(s, -1, 0);
      break;
    case 0xE0: A_SET(s->bend, ((d1 | d2 << 7) - 8192) / 4096.0f); break; /* two semitones */
  }
}

bool pau_midi_feed(PauMidi *m, int status, int d1, int d2) {
  pthread_mutex_lock(&lock);
  receive(m, status, d1, d2);
  pthread_mutex_unlock(&lock);
  return true;
}

bool pau_midi_next(PauMidi *m, unsigned char msg[3], double *time) {
  uint32_t r = A_GET(m->r);
  if (r == A_LOAD(m->w)) return false;
  memcpy(msg, m->q[r % QUEUE].m, 3);
  *time = m->q[r % QUEUE].t;
  A_STORE(m->r, r + 1);
  return true;
}
void pau_midi_route(PauMidi *m, PauSynth *s, int channel) {
  pthread_mutex_lock(&lock);
  m->synth = s;
  m->channel = channel;
  pthread_mutex_unlock(&lock);
}
void pau_midi_forget(PauSynth *s) {
  pthread_mutex_lock(&lock);
  for (PauMidi *m = list; m; m = m->next) if (m->synth == s) m->synth = NULL;
  pthread_mutex_unlock(&lock);
}

#ifndef PAU_NO_MIDI
static bool pm_ready;
static bool start(void) {
  if (pm_ready) return true;
  if (!load_system()) return false;
  return pm_ready = Pm_Initialize() == pmNoError;
}
bool pau_midi_available(void) { return start(); }

static void *poll_inputs(void *arg) {
  (void)arg;
  while (!A_LOAD(quit)) {
    pthread_mutex_lock(&lock);
    for (PauMidi *m = list; m; m = m->next) {
      PmEvent e[32];
      int n = m->input && m->stream ? Pm_Read(m->stream, e, 32) : 0;
      for (int i = 0; i < n; i++) {
        int status = Pm_MessageStatus(e[i].message);
        if (status & 0x80) receive(m, status, Pm_MessageData1(e[i].message) & 127, Pm_MessageData2(e[i].message) & 127);
      }
    }
    pthread_mutex_unlock(&lock);
    pau_nap(0.001);
  }
  return NULL;
}

int pau_midi_ports(PauMidiPort *out, int max) {
  int n = 0;
  pthread_mutex_lock(&lock);
  bool in_use = false;
  for (PauMidi *m = list; m; m = m->next) in_use |= m->stream != NULL;
  if (pm_ready && !in_use) { Pm_Terminate(); pm_ready = false; } /* sees newly connected devices */
  if (start())
    for (int i = 0; i < Pm_CountDevices() && n < max; i++) {
      const PmDeviceInfo *d = Pm_GetDeviceInfo(i);
      if (!d) continue;
      snprintf(out[n].name, sizeof out[n].name, "%s", d->name);
      snprintf(out[n].system, sizeof out[n].system, "%s", d->interf);
      out[n].input = d->input;
      out[n++].id = i;
    }
  pthread_mutex_unlock(&lock);
  return n;
}

/* "" is the first port, "loopback" an output wired to an input inside this
 * program, "virtual:Name" a new port other programs can connect to; anything
 * else is part of a port's name. */
PauMidi *pau_midi_open(const char *name, bool input, char *err, size_t n) {
  PauMidi *m = calloc(1, sizeof *m);
  if (!m) { snprintf(err, n, "out of memory"); return NULL; }
  m->input = input;
  m->virtual_id = -1;
  m->loop = !strcmp(name, "loopback");
  if (!m->loop) {
    PauMidiPort ports[128];
    int count = pau_midi_ports(ports, 128), id = -1;
    if (!pm_ready) { free(m); snprintf(err, n, "MIDI is not available on this computer"); return NULL; }
    pthread_mutex_lock(&lock);
    if (!strncmp(name, "virtual:", 8)) {
      id = input ? Pm_CreateVirtualInput(name + 8, NULL, NULL) : Pm_CreateVirtualOutput(name + 8, NULL, NULL);
      m->virtual_id = id;
    } else
      for (int i = 0; i < count && id < 0; i++) if (ports[i].input == input && strstr(ports[i].name, name)) id = ports[i].id;
    PmError e = id < 0 ? pmNoError : input ? Pm_OpenInput(&m->stream, id, NULL, 256, NULL, NULL) : Pm_OpenOutput(&m->stream, id, NULL, 256, NULL, NULL, 1);
    pthread_mutex_unlock(&lock);
    if (id < 0 || e != pmNoError) {
      if (id < 0 && m->virtual_id != -1) snprintf(err, n, "this system cannot create virtual MIDI ports");
      else if (id < 0) snprintf(err, n, "no MIDI %s matches '%s'", input ? "input" : "output", name);
      else snprintf(err, n, "cannot open MIDI port: %s", Pm_GetErrorText(e));
      free(m);
      return NULL;
    }
  }
  pthread_mutex_lock(&lock);
  m->next = list;
  list = m;
  pthread_mutex_unlock(&lock);
  if (m->input && m->stream && !running) running = pthread_create(&thread, NULL, poll_inputs, NULL) == 0;
  return m;
}
void pau_midi_close(PauMidi *m) {
  pthread_mutex_lock(&lock);
  for (PauMidi **p = &list; *p; p = &(*p)->next) if (*p == m) { *p = m->next; break; }
  if (m->stream) Pm_Close(m->stream);
  if (m->virtual_id >= 0) Pm_DeleteVirtualDevice(m->virtual_id);
  pthread_mutex_unlock(&lock);
  free(m);
}
bool pau_midi_send(PauMidi *m, int status, int d1, int d2, double delay, char *err, size_t n) {
  pthread_mutex_lock(&lock);
  if (m->loop) {
    for (PauMidi *i = list; i; i = i->next) if (i->loop && i->input) receive(i, status, d1, d2);
    pthread_mutex_unlock(&lock);
    return true;
  }
  PmError e = Pm_WriteShort(m->stream, Pt_Time() + (PtTimestamp)(delay > 0 ? delay * 1000 : 0), Pm_Message(status, d1, d2));
  pthread_mutex_unlock(&lock);
  if (e < 0) snprintf(err, n, "cannot send MIDI: %s", Pm_GetErrorText(e));
  return e >= 0;
}
void pau_midi_shutdown(void) {
  if (running) { A_STORE(quit, 1); pthread_join(thread, NULL); running = false; A_STORE(quit, 0); }
  while (list) pau_midi_close(list);
  if (pm_ready) Pm_Terminate();
  pm_ready = false;
}
#else /* no MIDI on this platform; "loopback" is all there is */
bool pau_midi_available(void) { (void)thread; (void)running; (void)quit; return load_system() && false; }
int pau_midi_ports(PauMidiPort *out, int max) { (void)out; (void)max; return 0; }
PauMidi *pau_midi_open(const char *name, bool input, char *err, size_t n) {
  PauMidi *m = strcmp(name, "loopback") ? NULL : calloc(1, sizeof *m);
  if (!m) { snprintf(err, n, "MIDI is not available on this platform"); return NULL; }
  m->input = input;
  m->loop = true;
  m->next = list;
  list = m;
  return m;
}
void pau_midi_close(PauMidi *m) {
  for (PauMidi **p = &list; *p; p = &(*p)->next) if (*p == m) { *p = m->next; break; }
  free(m);
}
bool pau_midi_send(PauMidi *m, int status, int d1, int d2, double delay, char *err, size_t n) {
  (void)m; (void)delay; (void)err; (void)n;
  for (PauMidi *i = list; i; i = i->next) if (i->input) receive(i, status, d1, d2);
  return true;
}
void pau_midi_shutdown(void) { while (list) pau_midi_close(list); }
#endif
