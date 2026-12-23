# A synthesizer played with the computer keyboard, and with a MIDI keyboard
# when one is connected.
#   pooria-audio --latency 25 run examples/synthesizer.por
use Analyzer.
use Collections.
use Effect.
use Keys.
use Math.
use Midi.
use Strings.
use Studio.
use Synth.
use Track.

let row as Text be "awsedftgyhujkolp".
let sounds be ["pluck", "lead", "pad", "organ", "bell", "bass", "retro"].
let track be Track.new().
let echo be Track.effect(track, "delay", {"time": 0.3, "feedback": 0.35, "mix": 0.0}).
Track.effect(track, "chorus", {"mix": 0.25}).
Track.effect(track, "reverb", {"mix": 0.2}).

let sound as Int be 0.
let synth be Synth.new_on(track, sounds[0]).
let octave as Int be 4.
let echoing as Bool be false.
let last as Text be "".

let keyboards be Midi.inputs().
if len(keyboards) > 0 then
  Midi.play(Midi.open_input(keyboards[0]), synth).
  print("MIDI: " + keyboards[0]).
end

print("  w e   t y u   o p      black keys").
print(" a s d f g h j k l       white keys, from C").
print("z/x octave   1-7 sound   c echo   , . darker/brighter   q quit").

while true do
  Keys.status(sounds[sound] + "  octave " + to_text(octave) + "  " + last + "  " + Analyzer.bars(Analyzer.spectrum(track, 40))).
  let key be Keys.wait(0.04).
  let place as Int be -1.
  if key != "" and Strings.length(key) == 1 then
    set place to Strings.find(row, key).
  end
  if key == "q" or key == "escape" or key == "end" then
    break.
  else if place >= 0 then
    let number as Num be 12 * (octave + 1) + place.
    Synth.play_at(synth, number, 0.8, 0.0, 0.35).
    set last to Analyzer.note_name(440.0 * Math.pow(2.0, (number - 69.0) / 12.0)).
  else if key == "z" then
    set octave to Math.round(Math.max(octave - 1, 1.0)).
  else if key == "x" then
    set octave to Math.round(Math.min(octave + 1, 7.0)).
  else if key == "c" then
    set echoing to not echoing.
    if echoing then
      Effect.set_to(echo, "mix", 0.35).
    else
      Effect.set_to(echo, "mix", 0.0).
    end
  else if key == "," then
    Synth.change(synth, {"cutoff": Math.max(Synth.value(synth, "cutoff") * 0.8, 100.0)}).
  else if key == "." then
    Synth.change(synth, {"cutoff": Math.min(Synth.value(synth, "cutoff") * 1.25, 20000.0)}).
  else if key != "" and Strings.contains("1234567", key) then
    set sound to to_int(key) - 1.
    Synth.apply(synth, sounds[sound]).
  end
end
Keys.status("").
# let the last notes end
Studio.wait(0.7).
