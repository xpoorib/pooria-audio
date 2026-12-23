# A short tune, made by the examples that need music but were given no file.
use Beat.
use Clip.
use Playback.
use Studio.
use Synth.
use Track.

# Puts four bars on the main track and returns how many seconds they take.
function play() as Num
  let tempo be Beat.start(104.0).
  let room be Track.new().
  Track.effect(room, "reverb", {"size": 0.7, "mix": 1}).
  let band be Track.new().
  let drums be Track.new().
  Track.send(band, room, 0.25).
  Track.send(drums, room, 0.08).
  let lead be Synth.new_on(band, "pluck").
  let pad be Synth.new_on(band, "pad").
  let bass be Synth.new_on(band, "bass").
  let kick be Clip.drum("kick").
  let snare be Clip.drum("snare").
  let hat be Clip.drum("hat").
  Beat.melody(lead, tempo, 0.0, 0.5, "E5 G5 A5 - G5 E5 D5 -  C5 D5 E5 - G5 - E5 -  A4 C5 D5 - E5 D5 C5 -  D5 - E5 - C5 - - -").
  Beat.melody(pad, tempo, 0.0, 4.0, "C4+E4+G4 A3+C4+E4 F3+A3+C4 G3+B3+D4").
  Beat.melody(bass, tempo, 0.0, 1.0, "C2 C2 G2 C2  A1 A1 E2 A1  F1 F1 C2 F1  G1 G1 D2 C2").
  let bar as Num be 0.0.
  while bar < 16.0 do
    Beat.pattern(kick, drums, tempo, bar, 0.5, "X..x X...").
    Beat.pattern(snare, drums, tempo, bar, 0.5, "..x. ..x.").
    Beat.pattern(hat, drums, tempo, bar, 0.5, "xoxo xoxo").
    set bar to bar + 4.0.
  end
  return Beat.seconds(tempo, 18.0).
end
