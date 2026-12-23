# Integrations

POORIA programs are linked together with their native parts, so a program that uses both windows
and this mixer needs one binary with both. `integrations/build.py` makes it from the pinned,
unchanged sources of the other project and that project's own build.

| | How | Checked in CI |
| --- | --- | --- |
| POORIA Game | one binary, `pooria-game-audio` | builds on Linux, runs the example |
| POORIA UI | one binary, `por-pui-audio` | builds on Linux, runs the widget test |
| POORIA Mobile | the phone's own recorder and player | runs in the desktop simulator |
| POORIA AI | included in `pooria-audio` as `SoundAI` | against a local test server |

## POORIA Game

```sh
sudo apt-get install cmake ninja-build xorg-dev libgl1-mesa-dev   # Linux
python3 integrations/build.py game
./pooria-game-audio run integrations/game/rhythm.por
```

Game's own `Sound` and `Music` are enough for effects and background music. Use POORIA Audio when
the game needs tracks and effects, music made while it plays, or a beat it can rely on.
[`rhythm.por`](../integrations/game/rhythm.por) moves its notes by `Beat.now(tempo)`, the clock of
the sound itself, so they cannot drift apart. In a game loop:

- load clips before the loop; `Clip.play` during it costs almost nothing;
- schedule music ahead with `Beat.pattern` and `Beat.melody` instead of playing it frame by frame;
- do not call `Studio.wait`, which would stop the picture.

Both can be used in one program. They open the output separately and the system mixes them.

## POORIA UI

```sh
pip install cmake ninja meson      # for UI's own libraries; takes some minutes the first time
python3 integrations/build.py ui
./por-pui-audio run integrations/ui/app.por
```

[`AudioView.por`](../integrations/ui/AudioView.por) draws `waveform` and `spectrum` on a canvas and
has `record_bar`, the recording controls. [`app.por`](../integrations/ui/app.por) is a small player
and recorder made with them. In this binary the question for the microphone is a window that comes
from the runtime, not from the program.

For the live picture, write the main loop yourself (`ui.pump`, `ui.dispatch`, draw, `ui.render`), as
`app.por` does; `ui.run` only redraws.

## POORIA Mobile

An app for POORIA Mobile runs once per event and ends, so there is no place for a mixer in it. The
phone records and plays: [`main.por`](../integrations/mobile/main.por) is a voice note app with the
permission question, a recording state and playback.

```sh
pooria-mobile new notes --template blank
cp integrations/mobile/main.por notes/src/main.por
cd notes && pooria-mobile run        # simulator: tap record / tap play
```

Android writes 3GP files, which POORIA Audio does not read; convert them to WAV first if you want to
work on them. In the other direction, make sounds here with `--render` and let the app play them
from a web address.

## POORIA AI

```
use AI.
use Clip.
use SoundAI.

let model be AI.configure("ollama", "llama3.2").
print(SoundAI.ask(model, Clip.load("voice.wav"), "Is this recording too quiet?")).
```

`SoundAI.facts(clip)` measures length, loudness, notes over time and frequency bands. That is all a
model gets, because POORIA AI has no audio input: it cannot hear, or tell what is said.
`SoundAI.melody` lets a model write notes for `Beat.melody` and checks them first.

## Options for these programs

The other programs do not know the options of `pooria-audio`. Use `POORIA_AUDIO_ALLOW=microphone`
and `POORIA_AUDIO_BACKEND=null` (or `alsa`, `wasapi`, ...) instead.
