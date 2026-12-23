/* What protects the person at the computer: microphone permission, the
 * recording indicator, and clean endings on Ctrl+C. Also keyboard input.
 *
 * Only the operator can grant the microphone: --allow microphone, the
 * POORIA_AUDIO_ALLOW variable as it was before any script ran, or the answer
 * to a question on the terminal. No native lets a script grant it. */
#ifndef _WIN32
#define _GNU_SOURCE
#endif
#include "pau.h"

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#ifdef _WIN32
#include <conio.h>
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>
#endif

/* ---- permission ------------------------------------------------------------------ */
static enum { UNDECIDED, ALLOWED, DENIED } decision;
static bool no_prompt;
int (*pau_ask_hook)(const char *question);

bool pau_mic_grant(const char *list, bool allow) {
  if (strcmp(list, "microphone")) return false;
  /* a denial always wins */
  if (!allow) decision = DENIED;
  else if (decision != DENIED) decision = ALLOWED;
  return true;
}
void pau_no_prompt(void) { no_prompt = true; }

/* POORIA programs can change environment variables, so this is read before
 * main(), when no program has run yet. */
__attribute__((constructor)) static void read_environment(void) {
  const char *v = getenv("POORIA_AUDIO_ALLOW");
  if (v) pau_mic_grant(v, true);
}

static int ask_terminal(const char *question) {
#ifdef _WIN32
  FILE *in = fopen("CONIN$", "r"), *out = fopen("CONOUT$", "w");
#else
  FILE *in = fopen("/dev/tty", "r"), *out = fopen("/dev/tty", "w");
#endif
  int answer = -1;
  char line[64] = "";
  if (in && out) {
    fprintf(out, "%s [y/N] ", question);
    fflush(out);
    answer = fgets(line, sizeof line, in) && (line[0] == 'y' || line[0] == 'Y');
  }
  if (in) fclose(in);
  if (out) fclose(out);
  return answer;
}

bool pau_mic_allowed(char *err, size_t n) {
  if (decision == UNDECIDED && !no_prompt) {
    static const char *Q = "This program wants to use the microphone. Allow it until the program ends?";
    int a = pau_ask_hook ? pau_ask_hook(Q) : -1;
    if (a < 0) a = ask_terminal(Q);
    if (a >= 0) decision = a ? ALLOWED : DENIED;
  }
  if (decision == ALLOWED) return true;
  snprintf(err, n, decision == DENIED ? "the microphone was not allowed" : "the microphone needs permission: run with --allow microphone");
  return false;
}

/* ---- recording indicator ----------------------------------------------------------------- */
static bool to_terminal(void) {
  static int known = -1;
#ifdef _WIN32
  if (known < 0) known = _isatty(2);
#else
  if (known < 0) known = isatty(2);
#endif
  return known;
}

/* The program's own status line shares the indicator's line. */
static pthread_mutex_t line_lock = PTHREAD_MUTEX_INITIALIZER;
static char status[512];
static bool mic_shown;

void pau_status(const char *line) {
  if (!to_terminal()) return;
  pthread_mutex_lock(&line_lock);
  snprintf(status, sizeof status, "%s", line);
  for (char *c = status; *c; c++) if ((unsigned char)*c < 32) *c = ' ';
  if (!mic_shown) { fprintf(stderr, "\r\033[K%s", status); fflush(stderr); }
  pthread_mutex_unlock(&line_lock);
}

static void show(const PauRecState *s, int what);
/* Always on standard error; a script cannot turn it off. On a terminal it is
 * one live line, elsewhere one line per change. */
void pau_indicator(const PauRecState *s, int what) {
  pthread_mutex_lock(&line_lock);
  mic_shown = what != IND_CLOSE;
  show(s, what);
  pthread_mutex_unlock(&line_lock);
}
static void show(const PauRecState *s, int what) {
  int min = (int)s->seconds / 60, sec = (int)s->seconds % 60;
  if (!to_terminal()) {
    switch (what) {
      case IND_OPEN: fprintf(stderr, "[microphone] on: %s\n", s->device); break;
      case IND_START: fprintf(stderr, "[microphone] recording to %s\n", s->path); break;
      case IND_PAUSE: fprintf(stderr, "[microphone] recording paused at %d:%02d\n", min, sec); break;
      case IND_RESUME: fprintf(stderr, "[microphone] recording again\n"); break;
      case IND_STOP: fprintf(stderr, "[microphone] recording stopped: %s, %.1f seconds\n", s->path, s->seconds); break;
      case IND_CLOSE: fprintf(stderr, "[microphone] off\n"); break;
    }
    fflush(stderr);
    return;
  }
  if (what == IND_CLOSE) { fprintf(stderr, "\r\033[K"); fflush(stderr); return; }
  if (what == IND_STOP) { fprintf(stderr, "\r\033[K%s: %.1f seconds\n", s->path, s->seconds); fflush(stderr); return; }
  char bar[16 * 3 + 1] = "";
  float db = 20 * log10f(s->level + 1e-6f);
  int filled = (int)pau_clampf((db + 48) / 3, 0, 16);
  for (int i = 0; i < 16; i++) strcat(bar, i < filled ? "\xE2\x96\x88" : "\xE2\x96\x91");
  if (s->recording || s->paused)
    fprintf(stderr, "\r\033[K%s %d:%02d %s %s  %s", s->paused ? "\033[33m\xE2\x80\x96 PAUSED\033[0m" : "\033[31m\xE2\x97\x8F REC\033[0m", min, sec, bar, s->path, status);
  else fprintf(stderr, "\r\033[K\033[31m\xE2\x97\x8B MICROPHONE ON\033[0m %s %.40s  %s", bar, s->device, status);
  fflush(stderr);
}

/* ---- Ctrl+C: finish the recording and restore the terminal first --------------------------- */
atomic_int pau_interrupted, pau_closing;
static void on_signal(int sig) {
  atomic_store(&pau_interrupted, 1);
  signal(sig, SIG_DFL); /* the second one ends the program at once */
}
/* Waiting natives notice the flag and end the program. One that never waits,
 * such as a game drawing frames, is ended from here after a second. */
static void *watch(void *arg) {
  (void)arg;
  while (!atomic_load(&pau_interrupted)) pau_nap(0.1);
  for (int i = 0; i < 10 && !atomic_load(&pau_closing); i++) pau_nap(0.1);
  if (atomic_load(&pau_closing)) pau_nap(10);
  pau_rec_rescue();
  pau_keys_close();
  _exit(130);
}
void pau_catch_interrupt(void) {
  static bool done;
  if (done) return;
  done = true;
  signal(SIGINT, on_signal);
  signal(SIGTERM, on_signal);
  pthread_t t;
  if (pthread_create(&t, NULL, watch, NULL) == 0) pthread_detach(t);
}

/* ---- keyboard --------------------------------------------------------------------------------- */
#ifdef _WIN32
static HANDLE key_in;
static DWORD key_mode;
static bool keys_open, keys_piped;
bool pau_keys_open(void) {
  if (keys_open) return true;
  key_in = GetStdHandle(STD_INPUT_HANDLE);
  keys_piped = !GetConsoleMode(key_in, &key_mode);
  return keys_open = true;
}
void pau_keys_close(void) { keys_open = false; }
static int next_byte(double seconds) {
  if (keys_piped) {
    unsigned char c;
    return _read(0, &c, 1) == 1 ? c : -1;
  }
  for (double end = pau_clock() + seconds;;) {
    if (_kbhit()) {
      int c = _getch();
      if (c != 0 && c != 0xE0) return c;
      switch (_getch()) { case 72: return 0x100; case 80: return 0x101; case 77: return 0x102; case 75: return 0x103; default: return -2; }
    }
    if (pau_clock() >= end || atomic_load(&pau_interrupted)) return -2;
    pau_nap(0.005);
  }
}
#else
static struct termios key_mode;
static bool keys_open, keys_changed;
bool pau_keys_open(void) {
  if (keys_open) return true;
  if (isatty(0) && tcgetattr(0, &key_mode) == 0) {
    struct termios t = key_mode;
    t.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    keys_changed = tcsetattr(0, TCSANOW, &t) == 0;
  }
  return keys_open = true;
}
void pau_keys_close(void) {
  if (keys_changed) tcsetattr(0, TCSANOW, &key_mode);
  keys_open = keys_changed = false;
}
/* a byte, -1 at the end of input, -2 when nothing was typed in time */
static int next_byte(double seconds) {
  for (double end = pau_clock() + seconds;;) {
    double left = end - pau_clock();
    struct pollfd p = {0, POLLIN, 0};
    int r = poll(&p, 1, left > 0.05 ? 50 : left > 0 ? (int)(left * 1000) + 1 : 0);
    if (r > 0) { unsigned char c; return read(0, &c, 1) == 1 ? c : -1; }
    if ((r < 0 && errno != EINTR) || atomic_load(&pau_interrupted) || pau_clock() >= end) return -2;
  }
}
#endif

/* Writes a character or a name ("up", "enter", "escape", ...). */
int pau_key(double seconds, char *buf, size_t n) {
  int c = next_byte(seconds);
  *buf = 0;
  if (c == -1) return -1;
  if (c == -2) return 0;
  const char *name = c == 0x100 ? "up" : c == 0x101 ? "down" : c == 0x102 ? "right" : c == 0x103 ? "left"
                   : c == '\r' || c == '\n' ? "enter" : c == ' ' ? "space" : c == '\t' ? "tab" : c == 127 || c == 8 ? "backspace" : NULL;
  if (c == 27) {
    name = "escape";
    int d = next_byte(0.02);
    if (d == '[' || d == 'O') {
      d = next_byte(0.02);
      name = d == 'A' ? "up" : d == 'B' ? "down" : d == 'C' ? "right" : d == 'D' ? "left" : "";
      while (d >= '0' && d <= '9') d = next_byte(0.02); /* keys such as Delete */
    }
  }
  if (name) { snprintf(buf, n, "%s", name); return (int)strlen(buf); }
  int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0, len = 0;
  if (c >= 0x80 && !more) return 0; /* not the start of a UTF-8 character */
  buf[len++] = (char)c;
  while (more-- && (size_t)len + 1 < n) {
    if ((c = next_byte(0.02)) < 0x80 || c > 0xBF) { *buf = 0; return 0; }
    buf[len++] = (char)c;
  }
  buf[len] = 0;
  return len;
}
