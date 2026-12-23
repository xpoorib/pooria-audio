/* What the mixer costs. Renders blocks of 256 frames (5.3 ms at 48 kHz) as a
 * sound card would ask for them. "load" is the share of the time available,
 * on one core: 1% means a hundred of these at once would be the limit.
 * "slowest" is the 99.9th percentile and "worst" the longest single block,
 * which includes whatever else the machine did in between. */
#include "pau.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { RATE = 48000, BLOCK = 256, SECONDS = 20, BLOCKS = RATE * SECONDS / BLOCK };
static double took[BLOCKS];
static float out[BLOCK * 2];

static int by_size(const void *a, const void *b) {
  double x = *(const double *)a, y = *(const double *)b;
  return (x > y) - (x < y);
}

static double empty;

static void measure(const char *name, int many) {
  for (int i = 0; i < 50; i++) pau_render(out, BLOCK); /* reach the steady state */
  double sum = 0;
  for (int i = 0; i < BLOCKS; i++) {
    double t = pau_clock();
    pau_render(out, BLOCK);
    took[i] = pau_clock() - t;
    sum += took[i];
  }
  qsort(took, BLOCKS, sizeof *took, by_size);
  double each = (double)BLOCK / RATE, load = 100 * sum / BLOCKS / each;
  if (!many) { empty = load; many = 1; } else load -= empty;
  printf("| %-36s | %8.3f%% | %8.1f us | %8.1f us |\n", name, load / many, took[(int)(BLOCKS * 0.999)] * 1e6, took[BLOCKS - 1] * 1e6);
}

static void fresh(void) { pau_engine_shutdown(); pau_collect(); pau_engine_init(RATE); }

static void need(bool ok) { if (!ok) { fprintf(stderr, "bench: could not set up\n"); exit(1); } }

static PauVoice *loop(PauClip *c, PauBus *b) {
  PauVoice *v = pau_voice_new(b);
  need(v != NULL);
  v->clip = c;
  c->users++;
  v->hi = c->frames;
  v->step = (double)c->rate / RATE;
  atomic_store(&v->loop, 1);
  A_SET(v->volume, 0.05f);
  return v;
}

int main(void) {
  char name[96];
  setvbuf(stdout, NULL, _IOLBF, 0);
  printf("POORIA Audio %s, blocks of %d frames at %d Hz (%.1f ms)\n\n", PAU_VERSION, BLOCK, RATE, 1000.0 * BLOCK / RATE);
  printf("| what                                 | load, each | slowest     | worst       |\n|---|---:|---:|---:|\n");
  need(pau_engine_init(RATE));
  measure("nothing playing", 0);

  PauClip *same = pau_clip_tone(PAU_SAW, 220, 220, 2, RATE), *other = pau_clip_tone(PAU_SAW, 220, 220, 2, 44100);
  need(same && other);
  for (int kind = 0; kind < 3; kind++) {
    fresh();
    PauVoice *v[64];
    for (int i = 0; i < 64; i++) {
      v[i] = loop(kind == 1 ? other : same, pau.master);
      if (kind == 2) { v[i]->spatial = true; v[i]->x = (float)(i % 8) - 4; v[i]->z = -2; v[i]->distance = 1; pau_voice_place(v[i]); }
      need(pau_voice_start(v[i]));
    }
    measure(kind == 0 ? "sound (64 at once)" : kind == 1 ? "sound at another rate (64)" : "sound placed in space (64)", 64);
    for (int i = 0; i < 64; i++) { pau_voice_stop(v[i], 0); pau_voice_release(v[i]); }
    for (int i = 0; i < 100; i++) pau_render(out, BLOCK);
    pau_collect();
  }

  fresh();
  for (int i = 0; i < 32; i++) need(pau_bus_new(pau.master) != NULL);
  measure("track (32)", 32);

  for (int s = 0; s < 4; s++) {
    static const int NOTES[] = {1, 16, 16, 16};
    fresh();
    PauSynth *y = pau_synth_new(pau.master);
    need(y != NULL);
    if (s == 2) { A_SET(y->p[SP_CUTOFF], 2000); A_SET(y->p[SP_SWEEP], 2); }
    if (s == 3) A_SET(y->p[SP_BLEND], 0.5f);
    for (int i = 0; i < NOTES[s]; i++) need(pau_note(y, 40.0f + i, 0.2f, 0, -1));
    static const char *WHAT[] = {"synthesizer, one note", "synthesizer note (16)", "  with a moving filter (16)", "  with two oscillators (16)"};
    measure(WHAT[s], NOTES[s]);
    pau_synth_remove(y);
    pau_render(out, BLOCK);
    pau_collect();
  }

  for (const PauFxDef *d = PAU_FX; d->name; d++) {
    fresh();
    PauVoice *v = loop(same, pau.master);
    A_SET(v->volume, 0.5f);
    need(pau_voice_start(v));
    double base = empty;
    PauFx *fx = pau_fx_new(d, RATE);
    need(fx != NULL);
    for (int k = 0; d->params[k].name; k++) /* an equalizer that changes nothing would do nothing */
      if (d->params[k].def == 0 && d->params[k].lo < 0) A_SET(fx->p[k], 3);
    need(pau_fx_add(pau.master, fx));
    snprintf(name, sizeof name, "effect: %s", d->name);
    measure(name, 1);
    empty = base;
    pau_voice_stop(v, 0);
    pau_voice_release(v);
    for (int i = 0; i < 20; i++) pau_render(out, BLOCK);
    pau_collect();
  }

  /* analysis happens in the program, not in the mixer */
  static float x[8192];
  for (int i = 0; i < 8192; i++) x[i] = sinf(2 * (float)M_PI * 220 * i / RATE);
  double t = pau_clock();
  double hz = 0;
  for (int i = 0; i < 100; i++) hz += pau_pitch(x, 4096, RATE, 50, 2000);
  printf("\npitch detection: %.2f ms per call (%.1f Hz)\n", (pau_clock() - t) * 10, hz / 100);
  t = pau_clock();
  PauClip *c = pau_clip_resample(other, RATE, 1);
  need(c != NULL);
  printf("resampling a clip: %.0f times faster than it plays\n", 2 / (pau_clock() - t));
  return 0;
}
