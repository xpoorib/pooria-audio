/* Polyphonic subtractive synthesizer: two oscillators, ADSR, low-pass filter. */
#include "pau.h"

const PauParam PAU_SYNTH_PARAMS[] = {
    [SP_WAVE] = {"wave", PAU_SAW, 0, PAU_WAVES - 1, "first oscillator"},
    [SP_WAVE2] = {"wave2", PAU_SAW, 0, PAU_WAVES - 1, "second oscillator"},
    [SP_BLEND] = {"blend", 0, 0, 1, "0 plays only the first oscillator, 1 only the second"},
    [SP_DETUNE] = {"detune", 7, -100, 100, "second oscillator, in hundredths of a semitone"},
    [SP_OCTAVE2] = {"octave2", 0, -3, 3, "second oscillator, octaves up or down"},
    [SP_WIDTH] = {"width", 0.5f, 0.05f, 0.95f, "pulse width of square waves"},
    [SP_ATTACK] = {"attack", 0.01f, 0.0005f, 20, "seconds until full level"},
    [SP_DECAY] = {"decay", 0.2f, 0.001f, 20, "seconds until the sustain level"},
    [SP_SUSTAIN] = {"sustain", 0.7f, 0, 1, "level while the key is held"},
    [SP_RELEASE] = {"release", 0.25f, 0.001f, 30, "seconds until silence after the key is up"},
    [SP_CUTOFF] = {"cutoff", 20000, 20, 20000, "low-pass filter in Hz; 20000 is off"},
    [SP_RESONANCE] = {"resonance", 0.7f, 0.5f, 15, "emphasis at the cutoff"},
    [SP_SWEEP] = {"sweep", 0, -8, 8, "octaves the envelope moves the cutoff"},
    [SP_VIBRATO] = {"vibrato", 0, 0, 200, "depth in hundredths of a semitone"},
    [SP_VIBRATO_HZ] = {"vibrato_hz", 5, 0.05f, 20, "vibrato speed"},
    [SP_VOLUME] = {"volume", 0.5f, 0, 2, "output level"},
    {0}};

void pau_synth_init(PauSynth *s, int rate) {
  pau_dsp_init();
  s->rate = rate;
  s->rng = 0x9E3779B9u;
  for (int i = 0; i < SP_COUNT; i++) A_SET(s->p[i], PAU_SYNTH_PARAMS[i].def);
  s->vol = PAU_SYNTH_PARAMS[SP_VOLUME].def;
}

void pau_synth_on(PauSynth *s, float note, float velocity) {
  PauNote *best = &s->notes[0];
  int key = (int)lroundf(note);
  float score = 1e30f;
  for (int i = 0; i < PAU_POLY; i++) {
    PauNote *v = &s->notes[i];
    /* reuse: the same key, else a free note, else the quietest old one */
    float f = v->stage && v->note == key ? -2 : !v->stage ? -1 : v->level + (v->stage == ENV_RELEASE ? 0 : 2) - (s->clock - v->age) * 1e-4f;
    if (f < score) { score = f; best = v; }
  }
  if (!best->stage) { best->level = 0; best->ph1 = best->ph2 = 0; best->svf = (PauSvf){0, 0}; }
  best->note = key;
  best->freq = 440.0f * exp2f((note - 69) / 12);
  best->velocity = velocity;
  best->stage = ENV_ATTACK;
  best->held = false;
  best->age = ++s->clock;
}

void pau_synth_off(PauSynth *s, int note) {
  bool pedal = note >= 0 && A_GET(s->pedal);
  for (int i = 0; i < PAU_POLY; i++) {
    PauNote *v = &s->notes[i];
    if (!v->stage || v->stage == ENV_RELEASE || (note >= 0 && v->note != note)) continue;
    if (pedal) v->held = true;
    else v->stage = ENV_RELEASE;
  }
}

bool pau_synth_run(PauSynth *s, float *buf, int n) {
  int active = 0;
  bool pedal = A_GET(s->pedal);
  for (int i = 0; i < PAU_POLY; i++) {
    if (s->notes[i].held && !pedal && s->notes[i].stage) { s->notes[i].stage = ENV_RELEASE; s->notes[i].held = false; }
    active += s->notes[i].stage != ENV_OFF;
  }
  float volume = A_GET(s->p[SP_VOLUME]);
  double lfo_step = A_GET(s->p[SP_VIBRATO_HZ]) / s->rate * n;
  if (!active) {
    s->vol = volume;
    s->lfo += lfo_step;
    s->lfo -= (int)s->lfo;
    return false;
  }
  int w1 = (int)A_GET(s->p[SP_WAVE]), w2 = (int)A_GET(s->p[SP_WAVE2]);
  float blend = A_GET(s->p[SP_BLEND]), width = A_GET(s->p[SP_WIDTH]), sustain = A_GET(s->p[SP_SUSTAIN]);
  float bend = exp2f((A_GET(s->bend) + pau_sin01(s->lfo) * A_GET(s->p[SP_VIBRATO]) / 100) / 12);
  float ratio2 = exp2f(A_GET(s->p[SP_OCTAVE2]) + A_GET(s->p[SP_DETUNE]) / 1200);
  float up = 1 / (A_GET(s->p[SP_ATTACK]) * s->rate);
  /* exponential segments that cover 99.9 % of the way in the given time */
  float down = 1 - expf(-6.9f / (A_GET(s->p[SP_DECAY]) * s->rate)), out = 1 - expf(-6.9f / (A_GET(s->p[SP_RELEASE]) * s->rate));
  float cutoff = A_GET(s->p[SP_CUTOFF]), q = A_GET(s->p[SP_RESONANCE]), sweep = A_GET(s->p[SP_SWEEP]);
  bool filter = cutoff < 19999 || sweep != 0;
  s->lfo += lfo_step;
  s->lfo -= (int)s->lfo;

  float mono[PAU_CHUNK];
  memset(mono, 0, (size_t)n * sizeof *mono);
  for (int k = 0; k < PAU_POLY; k++) {
    PauNote *v = &s->notes[k];
    if (!v->stage) continue;
    double d1 = fmin(v->freq * bend / s->rate, 0.45), d2 = fmin(d1 * ratio2, 0.45);
    PauSvfK fk = {0, 0, 0, 0};
    for (int i = 0; i < n; i++) {
      if (v->stage == ENV_ATTACK) {
        if ((v->level += up) >= 1) { v->level = 1; v->stage = ENV_DECAY; }
      } else if (v->stage == ENV_DECAY) {
        v->level += (sustain - v->level) * down;
        if (sustain == 0 && v->level < 1e-4f) { v->stage = ENV_OFF; break; }
      } else {
        v->level -= v->level * out;
        if (v->level < 1e-4f) { v->stage = ENV_OFF; v->level = 0; break; }
      }
      float x = 0;
      if (blend < 1) x += (1 - blend) * pau_osc(w1, v->ph1, d1, width, &s->rng);
      if (blend > 0) x += blend * pau_osc(w2, v->ph2, d2, width, &s->rng);
      if ((v->ph1 += d1) >= 1) v->ph1 -= 1;
      if ((v->ph2 += d2) >= 1) v->ph2 -= 1;
      if (filter) {
        if (i % 16 == 0) fk = pau_svf(cutoff * exp2f(sweep * v->level), q, s->rate);
        float band;
        x = pau_svf_low(&v->svf, &fk, x, &band);
      }
      mono[i] += x * v->level * v->velocity;
    }
  }
  float g = s->vol, dg = (volume - g) / n;
  for (int i = 0; i < n; i++) {
    g += dg;
    buf[2 * i] += mono[i] * g;
    buf[2 * i + 1] += mono[i] * g;
  }
  s->vol = volume;
  return true;
}
