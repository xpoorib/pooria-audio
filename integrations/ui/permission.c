/* Lets a window ask for the microphone. The question comes from the runtime,
 * not from the program, and the program cannot answer it. Without a display
 * the terminal is asked instead. */
#include <SDL.h>
#include <stddef.h>

extern int (*pau_ask_hook)(const char *question);

static int ask(const char *question) {
  const SDL_MessageBoxButtonData buttons[] = {
    {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Do not allow"},
    {0, 1, "Allow"},
  };
  const SDL_MessageBoxData box = {SDL_MESSAGEBOX_WARNING, NULL, "Microphone", question, 2, buttons, NULL};
  int answer = 0;
  if (SDL_ShowMessageBox(&box, &answer) != 0) return -1;
  return answer == 1;
}

__attribute__((constructor)) static void install(void) { pau_ask_hook = ask; }
