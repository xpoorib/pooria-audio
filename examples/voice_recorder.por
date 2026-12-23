# Records your voice, cleans it up and plays it back.
#   pooria-audio run examples/voice_recorder.por [note.wav] [seconds]
# The program asks before it uses the microphone, and shows a red line for as
# long as it is on.
use Analyzer.
use Clip.
use Playback.
use Recorder.
use Strings.
use Studio.

let args be Studio.arguments().
let path as Text be "recording.wav".
if len(args) > 0 then
  set path to args[0].
end

attempt
  if len(args) > 1 then
    Recorder.open().
    Recorder.start(path).
    Studio.wait(to_num(args[1])).
    Recorder.stop().
    Recorder.close().
  else
    Recorder.session(path).
  end

  let raw be Clip.load(path).
  print("recorded " + to_text(Clip.length(raw)) + " seconds").
  print(Analyzer.bars(Analyzer.outline(raw, 60))).

  # less rumble, more even, as loud as possible
  let clean be Clip.effect(raw, "highpass", {"hz": 90}, 0.0).
  let even be Clip.effect(clean, "compressor", {"threshold": -26, "ratio": 3}, 0.0).
  let final be Clip.normalize(even).
  let better as Text be Strings.replace(path, ".wav", "-clean.wav").
  Clip.save(final, better).
  Analyzer.save_svg(final, Strings.replace(path, ".wav", ".svg"), 800, 160).
  print("saved " + better).
  Clip.play(final).
  Studio.wait_all().
rescue problem as Error
  print("could not record: " + problem.message).
end
