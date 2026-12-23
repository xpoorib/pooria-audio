# Development

```sh
make                # build ./pooria-audio
make test           # native tests, POORIA tests, end-to-end tests
make asan tsan      # the same with AddressSanitizer and UBSan; the mixer with ThreadSanitizer
make bench          # what the mixer costs
make docs           # regenerate docs/API.md and docs/EFFECTS.md
```

POORIA code here is formatted by hand: `pooria-audio fmt` removes blank lines and puts tables on one
line, which makes the examples harder to read.

The first build downloads pinned sources into `third_party/`. Nothing there is committed.

## Layout

| Path | Contents |
| --- | --- |
| `modules/*.por` | the public API, written in POORIA |
| `runtime/pau.h` | threading rules and all internal interfaces; start here |
| `runtime/pau_engine.c` | mixer, voices, tracks, scheduling |
| `runtime/pau_dsp.c`, `pau_synth.c` | effects, synthesizer |
| `runtime/pau_clip.c` | tones, drums, offline editing, pitch |
| `runtime/pau_io.c` | devices, files, streaming, recording |
| `runtime/pau_midi.c` | MIDI ports |
| `runtime/pau_guard.c` | microphone permission and display, Ctrl+C, keyboard |
| `runtime/pau_natives.c` | the functions POORIA code calls |
| `cli/main.c` | options and commands |
| `integrations/` | Game, UI and Mobile |

The language is linked unmodified. The build renames two of its functions (`native_find`, `main`) so that
this program can add its own, and embeds `modules/` next to the standard library. `POORIA_HOME=<folder>`
uses a local language checkout; to move to a newer version, change the commit in `scripts/fetch-deps.py`. On Windows, `runtime/pau_spawn.h` is included in front of
two of its files, because `_spawnvp` does not quote the arguments it passes to `curl`.

## Rules

1. Nothing reachable from `pau_render` may allocate, free, lock, wait, print or read a file.
2. Only the program's thread owns memory. The sound thread marks an object as finished and
   `pau_collect` frees it.
3. Only the person running a program can allow the microphone, and the display cannot be turned off.
4. Every number from a program is checked before the sound thread sees it.

## Adding an effect

Write `size`, `init` and `run` functions in `runtime/pau_dsp.c` and add a line with its settings to
`PAU_FX`. It is then available live and offline, checked, benchmarked and documented (`make docs`).

## Tests

`tests/native/rt_test.c` checks the mixer sample by sample and traps allocations and locks.
`tests/unit/*.por` tests the API from POORIA. `tests/run.py` runs those, then the program from the
outside: rendered files are measured, questions are answered in a real terminal, damaged files are
loaded. One group alone: `python3 tests/run.py Microphone`.

No test needs a sound card. `--backend null` keeps a sound card's timing without sound, `--render`
writes a file, and `--mic-file` stands in for the microphone. What only hardware can show (real
devices, latency, MIDI instruments) must be tried by hand before a release: play and record with
`examples/`, unplug the device while it plays, and connect a MIDI keyboard to `synthesizer.por`.

## Releasing

Update `VERSION` and `CHANGELOG.md`, then push the tag `v<version>`. The release workflow checks that they
match, runs the full CI on all systems, and publishes the archives with `SHA256SUMS`.
