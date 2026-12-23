#!/usr/bin/env python3
"""Build POORIA Game or POORIA UI together with POORIA Audio.

  python3 integrations/build.py game     -> ./pooria-game-audio
  python3 integrations/build.py ui       -> ./por-pui-audio

Uses the pinned releases from scripts/fetch-deps.py and their own build
systems; needs what those need (see docs/INTEGRATIONS.md). Extra arguments go
to Game's CMake, for example -DPG_NULL_WINDOW=ON.
"""
import os
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT = ROOT / "build"
EXE = ".exe" if os.name == "nt" else ""
os.environ["PATH"] = os.pathsep.join([os.environ["PATH"], os.path.expanduser("~/.local/bin")])


def sh(*args, cwd=ROOT, **env):
    print("+", " ".join(map(str, args)), flush=True)
    subprocess.run([str(a) for a in args], cwd=cwd, check=True, env={**os.environ, **env})


def checkout(name):
    """A copy to build in; what is already built there is kept."""
    sh(sys.executable, "scripts/fetch-deps.py", name)
    copy = OUT / f"{name}-src"
    shutil.copytree(ROOT / "third_party" / f"pooria-{name}", copy, dirs_exist_ok=True, ignore=shutil.ignore_patterns(".git"))
    return copy


def modules(target):
    for f in [*(ROOT / "modules").glob("*.por"), ROOT / "third_party/pooria-ai/src/AI.por"]:
        shutil.copy(f, target)


def game(extra):
    src = checkout("game")
    modules(src / "modules")
    build = OUT / "game"
    generator = ["-G", "Ninja"] if shutil.which("ninja") else []
    sh("cmake", "-S", src, "-B", build, *generator, f"-DPAU_ROOT={ROOT.as_posix()}", f"-DPAU_LIB={(OUT / 'libpooria-audio.a').as_posix()}",
       f"-DCMAKE_PROJECT_pooria_game_INCLUDE={(ROOT / 'integrations/game/game.cmake').as_posix()}", *extra)
    sh("cmake", "--build", build, "--parallel", os.cpu_count() or 2)
    return build / f"pooria-game{EXE}", ROOT / f"pooria-game-audio{EXE}"


def ui(extra):
    src = checkout("ui")
    sh("bash", "tools/build.sh", cwd=src)
    language = src / ".build/pooria-language"
    show = 'PUI_PREFIX="$PWD/.deps/prefix"; . .deps/prefix/pui-link-flags.sh; printf "%s\\n" "$PUI_DES_INCLUDES" "$PUI_DES_LIBS"'
    includes, ui_libs = subprocess.run(["bash", "-c", show], cwd=src, check=True, capture_output=True, text=True).stdout.splitlines()[:2]
    # The same kind of change UI's own tools/patch_language.py makes: its hook
    # in native_find() is followed by ours.
    natives = language / "src/natives.c"
    text = natives.read_text()
    hook = "  if (pui) return pui;\n"
    if text.count(hook) != 1:
        sys.exit("unexpected natives.c: POORIA UI changed how it adds its natives")
    text = text.replace('#include "pui.h"', '#include "pui.h"\n#include "pau_natives.h"', 1)
    natives.write_text(text.replace(hook, hook + "  const NativeEntry *pau = pau_native_find(name);\n  if (pau) return pau;\n"))
    modules(language / "lib")
    permission = language / "src/pui_audio_permission.c"
    shutil.copy(ROOT / "integrations/ui/permission.c", permission)
    makefile = language / "Makefile"
    makefile.write_text(makefile.read_text().replace("CORE_SRC = ", "CORE_SRC = src/pui_audio_permission.c ", 1))
    libs = {"darwin": "-framework CoreFoundation -framework CoreAudio -framework AudioToolbox -framework CoreMIDI -framework CoreServices",
            "linux": "-ldl -lpthread -lm"}.get(sys.platform, "-lwinmm -lole32 -lshell32 -lws2_32 -lm")
    sh("make", "por", f"CFLAGS=-std=c11 -w -O2 -g -Isrc -I{(ROOT / 'runtime').as_posix()} {includes} -DSDL_MAIN_HANDLED",
       f"PUI_NATIVE_LIBS={(OUT / 'libpooria-audio.a').as_posix()} {ui_libs} {libs}", cwd=language)
    return language / f"por{EXE}", ROOT / f"por-pui-audio{EXE}"


if len(sys.argv) < 2 or sys.argv[1] not in ("game", "ui"):
    sys.exit(__doc__)
sh("make", "runtime")
made, target = {"game": game, "ui": ui}[sys.argv[1]](sys.argv[2:])
shutil.copy(made, target)
print(f"built {target.name}")
