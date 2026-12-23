# Recording and privacy

## Permission

`Recorder.open()` is the only way to the microphone, and it needs the permission of whoever runs
the program:

| | |
| --- | --- |
| nothing given | the program asks in the terminal, once per run; anything but "y" means no |
| `--allow microphone` | allowed without a question |
| `--deny microphone` | never allowed; wins over everything else |
| `--no-prompt` | no question; recording fails unless it was allowed |
| `POORIA_AUDIO_ALLOW=microphone` | the same as `--allow`, for programs without that option |

The variable is read before the program starts, so a program cannot allow itself to record by
setting it. A refusal raises an `Error` of the kind `permission`, which a program should handle:

```
attempt
  Recorder.open().
rescue problem as Error
  print("no recording: " + problem.message).
end
```

The operating system has its own rule on top. macOS asks for the terminal you use; on Windows,
"Let desktop apps access your microphone" must be on. If the system refuses, some systems
deliver silence instead of an error, so look at the level.

This protects against a program that records when you did not expect it. It is not a sandbox:
a POORIA program can still read and write your files like any other program.

## What is shown

While the microphone is open, a line on standard error shows `● REC` with the time, the level and
the file, `‖ PAUSED`, or `○ MICROPHONE ON` when nothing is being written. When standard error is
not a terminal, every change is written as a line starting with `[microphone]`. There is no
function to hide it. `Keys.status` puts a program's own text behind it.

In a window, show the state there too: [`AudioView.record_bar`](INTEGRATIONS.md#pooria-ui) has the
button, the red line, the time and the level.

## Controls

`Recorder.session(path)` is a complete recording with keys: space pauses and enter finishes. To
build your own, use `start`, `pause`, `resume`, `stop`, `seconds` and `level`. `start_for` ends by
itself.

Ctrl+C completes the file before the program ends. `Recorder.lost()` tells how much was lost
because the disk was too slow; it should be 0. `Recorder.listen(track)` lets you hear yourself: use
headphones, or the microphone picks up the speakers and it howls.

## Where the sound goes

Into the file you name, and nowhere else. Nothing is uploaded. `SoundAI` sends measurements of a
clip, not the sound, and only when you call it.
