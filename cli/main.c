/* pooria-audio: the POORIA compiler and VM with the audio natives.
 *
 * The options below belong to the person running the program, not to the
 * program: they are read here, before any script runs. All language commands
 * (run, check, test, fmt, ...) go to the upstream command line unchanged. */
#include <stdio.h>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <locale.h>
#include <windows.h>
#include <shellapi.h>
#endif

#include "pau_natives.h"

int por_cli_main(int argc, char **argv);

static const char *USAGE =
    "POORIA Audio " PAU_VERSION "\n"
    "\n"
    "usage: pooria-audio [options] <command> [arguments]\n"
    "\n"
    "  run <file.por> [args...]   run a program\n"
    "  play <file>                play a WAV, FLAC, MP3 or Ogg Vorbis file\n"
    "  devices                    list audio devices and MIDI ports\n"
    "  check, test, fmt, lint, build, dis, repl, init, install, ...\n"
    "                             the POORIA language tools\n"
    "\n"
    "options\n"
    "  --allow microphone         let the program record without asking\n"
    "  --deny microphone          never let it record\n"
    "  --no-prompt                do not ask; recording fails unless allowed\n"
    "  --device NAME              play through the device whose name contains NAME\n"
    "  --latency MS               output buffer length (default 60)\n"
    "  --backend NAME             audio system to use: wasapi, coreaudio, alsa,\n"
    "                             pulseaudio, jack, ... or null for no sound\n"
    "  --render FILE.wav          write what would be heard to a file, without\n"
    "                             a sound card and as fast as possible\n"
    "  --seconds N                with --render: stop after N seconds\n"
    "  --mic-file FILE            use a sound file in place of the microphone\n";

static int fail(const char *msg) { fprintf(stderr, "pooria-audio: %s\n", msg); return 2; }

static int play(const char *path) {
  char err[1200];
  int rate;
  int64_t total;
  PauStream *s = pau_stream_open(path, 0, &rate, &total, err, sizeof err);
  if (!s) return fail(err);
  if (!pau_engine_init(rate)) return fail("out of memory");
  PauVoice *v = pau_voice_new(pau.master);
  v->ring = calloc(1, sizeof *v->ring);
  if (!v->ring || !pau_ring_init(v->ring, (uint32_t)rate, 2)) return fail("out of memory");
  pau_stream_attach(s, v);
  pau_catch_interrupt();
  if (!pau_device_start("", 100, err, sizeof err)) return fail(err);
  if (!pau_voice_start(v)) return fail("the audio output stopped responding");
  while (!A_LOAD(v->o.dead) && !atomic_load(&pau_interrupted)) pau_nap(0.05);
  if (!atomic_load(&pau_interrupted)) pau_nap(0.15); /* what the device still holds */
  bool cut = atomic_load(&pau_interrupted);
  if (cut) { pau_voice_stop(v, 0.03); pau_nap(0.05); }
  pau_voice_release(v);
  pau_io_shutdown();
  pau_engine_shutdown();
  return cut ? 130 : 0;
}

static int devices(void) {
  char err[512];
  PauDevice *d = NULL;
  int n = pau_devices(&d, err, sizeof err);
  if (n < 0) printf("%s\n", err);
  for (int out = 1; out >= 0 && n >= 0; out--) {
    printf("%s\n", out ? "outputs" : "inputs");
    int k = 0;
    for (int i = 0; i < n; i++)
      if (d[i].output == out && ++k) printf("  %s%s\n", d[i].name, d[i].is_default ? "  (default)" : "");
    if (!k) printf("  none\n");
  }
  free(d);
  PauMidiPort p[64];
  int m = pau_midi_ports(p, 64);
  printf("MIDI ports%s\n", m ? "" : "\n  none");
  for (int i = 0; i < m; i++) printf("  %s  (%s)\n", p[i].name, p[i].input ? "input" : "output");
  pau_midi_shutdown();
  pau_io_shutdown();
  return n < 0;
}

static int real_main(int argc, char **argv) {
  char msg[1300], err[1200];
  int i = 1;
  const char *render = NULL, *backend = NULL, *micfile = NULL;
  double seconds = 0;
  for (; i < argc && argv[i][0] == '-'; i++) {
    char *a = argv[i];
    if (!strcmp(a, "-h") || !strcmp(a, "--help")) { fputs(USAGE, stdout); return 0; }
    if (!strcmp(a, "-v") || !strcmp(a, "--version")) { printf("pooria-audio %s (pooria %s)\n", PAU_VERSION, POR_VERSION); return 0; }
    if (!strcmp(a, "--no-prompt")) { pau_no_prompt(); continue; }
    static const char *TAKES[] = {"--allow", "--deny", "--device", "--latency", "--backend", "--render", "--seconds", "--mic-file", NULL};
    int k = 0;
    const char *v = NULL;
    for (; TAKES[k]; k++) {
      size_t n = strlen(TAKES[k]);
      if (!strncmp(a, TAKES[k], n) && a[n] == '=') { v = a + n + 1; break; }
      if (!strcmp(a, TAKES[k])) { v = i + 1 < argc ? argv[++i] : NULL; break; }
    }
    if (!TAKES[k]) { snprintf(msg, sizeof msg, "unknown option '%s' (see --help)", a); return fail(msg); }
    if (!v) { snprintf(msg, sizeof msg, "%s needs a value", a); return fail(msg); }
    char *end = NULL;
    double x = k == 3 || k == 6 ? strtod(v, &end) : 0;
    if ((k == 3 || k == 6) && (end == v || *end || !(x > 0))) { snprintf(msg, sizeof msg, "%s needs a number above 0", TAKES[k]); return fail(msg); }
    switch (k) {
      case 0: case 1: if (!pau_mic_grant(v, k == 0)) { snprintf(msg, sizeof msg, "unknown permission '%s' (there is: microphone)", v); return fail(msg); } break;
      case 2: pau_set_output(v, 0); break;
      case 3: pau_set_output(NULL, (int)fmin(fmax(x, 6), 1000)); break;
      case 4: backend = v; break;
      case 5: render = v; break;
      case 6: seconds = x; break;
      case 7: micfile = v; break;
    }
  }
  if (backend && !pau_backend_select(backend)) { snprintf(msg, sizeof msg, "the audio system '%s' does not exist here", backend); return fail(msg); }
  if (micfile && !pau_mic_from_file(micfile, err, sizeof err)) return fail(err);
  if (render) pau_set_render(render, seconds);

  int n = argc - i;
  char **rest = argv + i;
  const char *cmd = n ? rest[0] : "help";
  if (!strcmp(cmd, "help")) { fputs(USAGE, stdout); return 0; }
  if (!strcmp(cmd, "version")) { printf("pooria-audio %s (pooria %s)\n", PAU_VERSION, POR_VERSION); return 0; }
  if (!strcmp(cmd, "play")) return n == 2 ? play(rest[1]) : fail("play needs one file");
  if (!strcmp(cmd, "devices")) return devices();
#ifdef _WIN32
  /* the compiler looks for modules next to the program, after the last '/' */
  for (int k = 1; k < (strcmp(cmd, "run") ? n : n > 1 ? 2 : 1); k++)
    for (char *p = rest[k]; *p; p++) if (*p == '\\') *p = '/';
#endif
  int code;
  if (!strcmp(cmd, "run") && n >= 2) {
    pau_set_args(n - 2, rest + 2);
    char *v[] = {argv[0], (char *)"run", rest[1], NULL};
    code = por_cli_main(3, v);
  } else {
    char **v = calloc((size_t)n + 2, sizeof *v);
    if (!v) return fail("out of memory");
    v[0] = argv[0];
    memcpy(v + 1, rest, (size_t)n * sizeof *v);
    code = por_cli_main(n + 1, v);
    free(v);
  }
  pau_shutdown();
  return code;
}

int main(int argc, char **argv) {
#ifdef _WIN32
  /* UTF-8 everywhere: arguments, file names and console output */
  setlocale(LC_CTYPE, ".UTF-8");
  SetConsoleOutputCP(CP_UTF8);
  DWORD mode;
  HANDLE e = GetStdHandle(STD_ERROR_HANDLE);
  if (GetConsoleMode(e, &mode)) SetConsoleMode(e, mode | 4 /* ENABLE_VIRTUAL_TERMINAL_PROCESSING */);
  if (!_isatty(_fileno(stdout))) _setmode(_fileno(stdout), _O_BINARY);
  if (!_isatty(_fileno(stderr))) _setmode(_fileno(stderr), _O_BINARY);
  int wc = 0;
  LPWSTR *wv = CommandLineToArgvW(GetCommandLineW(), &wc);
  if (wv) {
    char **u = calloc((size_t)wc + 1, sizeof *u);
    for (int i = 0; u && i < wc; i++) {
      int m = WideCharToMultiByte(CP_UTF8, 0, wv[i], -1, NULL, 0, NULL, NULL);
      u[i] = malloc((size_t)m);
      if (u[i]) WideCharToMultiByte(CP_UTF8, 0, wv[i], -1, u[i], m, NULL, NULL);
    }
    if (u) { argc = wc; argv = u; }
    LocalFree(wv);
  }
#endif
  return real_main(argc, argv);
}
