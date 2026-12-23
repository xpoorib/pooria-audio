# POORIA Audio

Sound and music for the [POORIA](https://github.com/xpoorib/pooria-language) language: play,
record, mix, shape, generate and analyse sound with a few lines of code.

```
use Clip.
use Studio.
use Synth.

Clip.play(Clip.drum("kick")).
Synth.chord(Synth.new("pluck"), ["C4", "E4", "G4"], 1.0).
Studio.wait(2.0).
```

- **Play and record** WAV, FLAC, MP3 and Ogg Vorbis; long files are streamed. Recordings and
  rendered mixes are written as WAV (16-bit, 24-bit or float).
- **Mix** any number of sounds on tracks with volume, pan, mute, solo, sends and groups.
- **Effects:** equalizers, filters, reverb, delay, chorus, distortion, compressor, limiter.
- **Make music:** synthesizers with ADSR envelopes, generated drums, a beat clock that is exact
  to the sample, MIDI input and output.
- **See sound:** spectrum, waveform, level and pitch, live or from a file.
- **Offline:** the same program can write its sound to a file, faster than it plays and without
  a sound card.
- **Place sounds in space** around the listener, for headphones.

The mixer never allocates memory, waits or reads files while a sound card is asking for sound.
Everything it is built on is free ([list](THIRD_PARTY.md)).

## Start

Download the archive for your system from the
[releases](https://github.com/xpoorib/pooria-audio/releases), unpack it and run:

```sh
./pooria-audio run examples/hello.por
./pooria-audio play song.mp3
./pooria-audio devices
```

Or build it. This needs a C compiler, make, git and Python 3, and no audio packages:

```sh
git clone https://github.com/xpoorib/pooria-audio && cd pooria-audio
make && ./pooria-audio run examples/hello.por
```

On Windows, build in an [MSYS2](https://www.msys2.org) UCRT64 shell with
`pacman -S git make mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-python`.

## A few things to try

Play a file on a track with an echo:

```
use Playback.
use Studio.
use Track.

let track be Track.new().
Track.effect(track, "delay", {"time": 0.3, "mix": 0.4}).
let song be Playback.stream_on("song.ogg", track, 0.0).
Playback.volume(song, 0.8).
Playback.pan(song, -0.3).
Studio.wait_all().
```

Record your voice. The program asks first, and a red line shows that the microphone is on:

```
use Recorder.
Recorder.session("voice.wav").
```

A beat and a melody:

```
use Beat.
use Clip.
use Studio.
use Synth.
use Track.

let tempo be Beat.start(120.0).
Beat.pattern(Clip.drum("kick"), Track.main(), tempo, 0.0, 0.5, "x... x... x... x...").
Beat.pattern(Clip.drum("hat"), Track.main(), tempo, 0.0, 0.5, "..x. ..x. ..x. ..x.").
Beat.melody(Synth.new("bass"), tempo, 0.0, 1.0, "C2 C2 G2 - A1 A1 E2 -").
Studio.wait(Beat.seconds(tempo, 8.0)).
```

Any program can be written to a file instead: `pooria-audio --render beat.wav run beat.por`.

## Examples

| Program | Shows |
| --- | --- |
| [`player.por`](examples/player.por) | music player: pause, seek, volume, next, live spectrum |
| [`synthesizer.por`](examples/synthesizer.por) | instrument for the computer keyboard and MIDI keyboards |
| [`drum_machine.por`](examples/drum_machine.por) | sixteen steps, tempo and mute while it plays |
| [`visualizer.por`](examples/visualizer.por) | spectrum, level and pitch of a file or the microphone |
| [`voice_recorder.por`](examples/voice_recorder.por) | record, clean up, save a waveform picture |
| [`song.por`](examples/song.por) | a multitrack mix written to a file |
| [`spatial.por`](examples/spatial.por) | a sound flying around your head |

Games, windows, phones and language models: [Integrations](docs/INTEGRATIONS.md).

## The microphone

A program cannot record by itself. The person running it allows it, either by answering the
question that appears or with `--allow microphone`. `--deny microphone` always wins. While the
microphone is open, the terminal shows it together with the time and level, and a program cannot
turn that off. Details: [Recording and privacy](docs/RECORDING.md).

## Documentation

- [API reference](docs/API.md), [effects and synthesizer settings](docs/EFFECTS.md)
- [Real time and speed](docs/REALTIME.md): latency, what may crackle and why, benchmarks
- [Recording and privacy](docs/RECORDING.md)
- [Integrations](docs/INTEGRATIONS.md) with POORIA Game, UI, Mobile and AI
- [Development](docs/DEVELOPMENT.md)

## Limits

- Linux (x86-64), macOS and Windows. In a phone app, sound goes through POORIA Mobile's own
  services instead.
- MP3, FLAC and Ogg Vorbis can be read but not written.
- A program is compiled together with this runtime: use `pooria-audio` in place of `por`.
- There is no plug-in support (VST, AU) and no speech recognition.

MIT license.
