# A drum machine with sixteen steps.
#   pooria-audio run examples/drum_machine.por
# Give it a number of bars to stop by itself: ... drum_machine.por 4
use Beat.
use Clip.
use Collections.
use Keys.
use Math.
use Strings.
use Studio.
use Track.

type Part { name as Text, clip as Clip, track as Track, steps as Text }

let group be Track.new().
Track.effect(group, "compressor", {"threshold": -16, "ratio": 3, "makeup": 2}).

function part(name as Text, volume as Num, pan as Num, steps as Text) as Part
  let track be Track.inside(group).
  Track.volume(track, volume).
  Track.pan(track, pan).
  return Part { name: name, clip: Clip.drum(name), track: track, steps: steps }.
end

let parts be [
  part("kick", 1.0, 0.0, "X... x... X.x. x..."),
  part("snare", 0.8, 0.0, ".... X... .... X..o"),
  part("hat", 0.5, 0.25, "x.x. x.x. x.x. x.x."),
  part("open_hat", 0.35, 0.25, ".... .... .... ..x."),
  part("clap", 0.5, -0.2, ".... x... .... x..."),
  part("tom", 0.6, -0.4, ".... .... .... .ooX")
].
let muted be [false, false, false, false, false, false].

function show() as Text
  let line as List[Any] be [].
  let i as Int be 0.
  while i < len(parts) do
    let name as Text be to_text(i + 1) + " " + parts[i].name.
    if muted[i] then
      set name to to_text(i + 1) + " (" + parts[i].name + ")".
    end
    Collections.push(line, name).
    set i to i + 1.
  end
  return Strings.join(line, "  ").
end

let args be Studio.arguments().
let bars as Int be 0.
if len(args) > 0 then
  set bars to to_int(args[0]).
end

for p in parts do
  print(Strings.slice(p.name + "        ", 0, 9) + p.steps).
end
print("1-6 mute   + - tempo   q quit").

let bpm as Num be 118.0.
let tempo be Beat.start(bpm).
let bar as Int be 0.
let playing as Bool be true.
while playing and (bars == 0 or bar < bars) do
  # everything of this bar is handed over now and sounds exactly on time
  let first as Num be bar * 4.
  for p in parts do
    Beat.pattern(p.clip, p.track, tempo, first, 0.25, p.steps).
  end
  set bar to bar + 1.
  while playing and Beat.now(tempo) < first + 3.8 do
    Keys.status("bar " + to_text(bar) + "  " + to_text(Math.round(bpm)) + " bpm  " + show()).
    let key be Keys.wait(0.03).
    if key == "q" or key == "escape" then
      set playing to false.
    else if key == "end" then
      Beat.wait(tempo, first + 3.8).
    else if key == "+" or key == "-" then
      # takes effect with the next bar, whose steps are not placed yet
      if key == "+" then
        set bpm to Math.min(bpm + 2.0, 220.0).
      else
        set bpm to Math.max(bpm - 2.0, 40.0).
      end
      set tempo to Beat.starting(bpm, Beat.at(tempo, first + 4.0) - (first + 4.0) * 60.0 / bpm).
    else if key != "" and Strings.contains("123456", key) then
      let i as Int be to_int(key) - 1.
      set muted[i] to not muted[i].
      Track.mute(parts[i].track, muted[i]).
    end
  end
end
Keys.status("").
if playing then
  Studio.wait(1.0).
end
