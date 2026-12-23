# Shows sound: the spectrum, the level and the pitch, 25 times per second.
#   pooria-audio run examples/visualizer.por song.ogg
#   pooria-audio run examples/visualizer.por mic      (asks for permission)
use Analyzer.
use Keys.
use Math.
use Playback.
use Recorder.
use Strings.
use Studio.
use Track.
use "tune.por".

let args be Studio.arguments().
let live as Bool be false.
let until as Num be 1000000.0.
if len(args) == 0 then
  set until to Studio.now() + tune.play().
else if args[0] == "mic" then
  Recorder.open().
  set live to true.
else
  let song be Playback.stream(args[0]).
  set until to Studio.now() + Playback.length(song).
end
if not live then
  Studio.open().
end

print("40 Hz                                                      16 kHz    q quit").
let began as Num be Studio.now().
let frames as Int be 0.
while live or Studio.now() < until do
  let bands be [0.0].
  let hz as Num be 0.0.
  let level as Num be 0.0.
  if live then
    set bands to Analyzer.microphone_spectrum(56).
    set hz to Analyzer.microphone_pitch().
    set level to Recorder.level().
  else
    set bands to Analyzer.spectrum(Track.main(), 56).
    set hz to Analyzer.pitch(Track.main()).
    set level to Track.level(Track.main()).
  end
  Keys.status(Analyzer.bars(bands) + "  " + Strings.slice(Analyzer.note_name(hz) + "    ", 0, 4) + Analyzer.bars([level])).
  set frames to frames + 1.
  let key be Keys.wait(0.04).
  if key == "q" or key == "escape" then
    break.
  else if key == "end" then
    # nobody is watching a terminal: print a few pictures instead
    print(Analyzer.bars(bands) + "  " + Analyzer.note_name(hz)).
    Studio.wait(0.5).
  end
end
Keys.status("").
