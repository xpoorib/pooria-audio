/* Windows only, included before the language's http.c and publish.c. _spawnvp joins the
 * arguments with spaces and does not quote them, so a header such as
 * "Content-Type: application/json" reaches curl as two arguments, and text
 * from outside could add options. This quotes them the way the C runtime of
 * the started program takes them apart again. */
#include <process.h>
#include <stdlib.h>
#include <string.h>

static char *pau_quote(const char *a) {
  char *out = malloc(2 * strlen(a) + 3), *o = out;
  if (!out) return NULL;
  *o++ = '"';
  for (;; a++) {
    size_t slashes = 0;
    for (; *a == '\\'; a++) slashes++;
    /* backslashes only count as escapes in front of a quote */
    for (size_t n = !*a ? 2 * slashes : *a == '"' ? 2 * slashes + 1 : slashes; n; n--) *o++ = '\\';
    if (!*a) break;
    *o++ = *a;
  }
  *o++ = '"';
  *o = 0;
  return out;
}

static intptr_t pau_spawnvp(int mode, const char *file, const char *const *argv) {
  int n = 0;
  while (argv[n]) n++;
  char **q = calloc((size_t)n + 1, sizeof *q);
  intptr_t r = -1;
  int k = 0;
  if (q) while (k < n && (q[k] = pau_quote(argv[k]))) k++;
  if (q && k == n) r = _spawnvp(mode, file, (const char *const *)q);
  while (k > 0) free(q[--k]);
  free(q);
  return r;
}
#define _spawnvp pau_spawnvp
