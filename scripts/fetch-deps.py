#!/usr/bin/env python3
"""Fetch the pinned sources this project builds against into third_party/.

  python3 scripts/fetch-deps.py                 # everything needed to build
  python3 scripts/fetch-deps.py game ui mobile  # optional integrations

Sources are identified by commit, so what is built cannot change underneath a
release. Nothing in third_party/ is committed. POORIA_HOME=<checkout> uses a
local pooria-language tree instead of the pinned one.
"""
import os
import pathlib
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent / "third_party"
POORIA = "https://github.com/xpoorib/pooria-%s.git"
PINS = {
    # name: (directory, repository, commit)
    "language": ("pooria-language", POORIA % "language", "b52ee819d0db11346a1edef8ec707cb721896152"),
    "ai": ("pooria-ai", POORIA % "ai", "4210ae644bd83eebb37e0b8420d1058ff3f6da1d"),
    "game": ("pooria-game", POORIA % "game", "d12de3d9e1eeee6eec93c7adcaa83b7de07daf5e"),
    "ui": ("pooria-ui", POORIA % "ui", "253eb572decdaa815ead8455b4deee88498a21d0"),
    "mobile": ("pooria-mobile", POORIA % "mobile", "e716c2f1ae21b5c8c551233be890183079472ba8"),
    "miniaudio": ("miniaudio", "https://github.com/mackron/miniaudio.git", "877ea4a7c2601c7b0f2a44e83dfac42e6470fea6"),
    "portmidi": ("portmidi", "https://github.com/PortMidi/portmidi.git", "101dac9455e2718512c94e24cbcae6a6f34b908b"),
    "kissfft": ("kissfft", "https://github.com/mborgerding/kissfft.git", "0bfa4d538f80253b8fd44656ee973442e9a7d6b2"),
    # Headers only: PortMidi's Linux backend is compiled against them and finds
    # libasound at run time (runtime/pau_alsa.h), so no system package is needed.
    "alsa": ("alsa-lib", "https://github.com/alsa-project/alsa-lib.git", "904f0f7e7a29244c05e5874bc36486638d1f7e7f"),
}
DEFAULT = ["language", "ai", "miniaudio", "portmidi", "kissfft"] + (["alsa"] if sys.platform.startswith("linux") else [])


def git(dest, *args):
    subprocess.run(["git", *args], cwd=dest, check=True, stdout=subprocess.DEVNULL)


def alsa_headers(dest):
    """What alsa-lib's configure step would generate for its public headers."""
    inc = dest / "gen" / "alsa"
    shutil.copytree(dest / "include", inc)
    parts = "asoundef version global input output error conf pcm rawmidi timer hwdep control mixer seq_event seq seqmid seq_midi_event".split()
    (inc / "version.h").write_text('#define SND_LIB_MAJOR 1\n#define SND_LIB_MINOR 2\n#define SND_LIB_SUBMINOR 9\n#define SND_LIB_VERSION_STR "1.2.9"\n#define SND_LIB_VERSION 0x10209\n')
    system = "unistd stdio stdlib string fcntl assert poll errno stdarg endian".split()
    (inc / "asoundlib.h").write_text(
        "#ifndef __ASOUNDLIB_H\n#define __ASOUNDLIB_H\n"
        + "".join(f"#include <{h}.h>\n" for h in system)
        + "".join(f"#include <alsa/{h}.h>\n" for h in parts)
        + "#endif\n")


def fetch(name):
    directory, url, commit = PINS[name]
    dest = ROOT / directory
    stamp = dest / ".fetched"
    local = os.environ.get("POORIA_HOME") if name == "language" else None
    want = f"local:{os.path.abspath(local)}" if local else commit
    if stamp.exists() and stamp.read_text() == want:
        return
    shutil.rmtree(dest, ignore_errors=True)
    if local:
        shutil.copytree(local, dest, ignore=shutil.ignore_patterns(".git", "build", "*.o"))
    else:
        dest.mkdir(parents=True)
        git(dest, "init", "-q")
        git(dest, "fetch", "-q", "--depth", "1", url, commit)
        git(dest, "checkout", "-q", "--detach", "FETCH_HEAD")
    if name == "alsa":
        alsa_headers(dest)
    stamp.write_text(want)
    print(f"fetched {directory} ({want})")


for item in sys.argv[1:] or DEFAULT:
    if item not in PINS:
        sys.exit(f"unknown dependency '{item}' (choose from {', '.join(PINS)})")
    fetch(item)
