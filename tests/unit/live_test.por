# Real-time playback, recording and MIDI. tests/run.py starts this with the
# "null" device, which has the timing of a sound card but no sound, and with a
# 440 Hz tone in place of the microphone.
use Analyzer.
use Clip.
use Files.
use Midi.
use Playback.
use Recorder.
use Studio.
use Synth.
use Track.
use "check.por".

let folder as Text be Files.env("PAU_TMP").
let path as Text be folder + "/long.wav".
Clip.save(Clip.tone("sine", 330.0, 5.0), path).

# ---- devices ----
Studio.open().
check.that("open", Studio.is_open()).
check.that("a device is listed", len(Studio.outputs()) > 0).
check.that("the clock runs", Studio.rate() >= 8000).

# ---- streaming ----
let song be Playback.stream(path).
Studio.wait(0.4).
check.near("position", Playback.position(song), 0.4, 0.2).
check.near("length", Playback.length(song), 5.0, 0.01).
check.near("live pitch", Analyzer.pitch(Track.main()), 330.0, 1.0).
let bands be Analyzer.spectrum(Track.main(), 32).
let best as Int be 0.
let i as Int be 0.
while i < 32 do
  if bands[i] > bands[best] then
    set best to i.
  end
  set i to i + 1.
end
check.near("live spectrum", Analyzer.band_hz(best, 32), 330.0, 70.0).
check.equal("live wave", len(Analyzer.wave(Track.main(), 64)), 64).
check.that("live level", Track.level(Track.main()) > 0.1).
Playback.pause(song).
Studio.wait(0.1).
let held be Playback.position(song).
Studio.wait(0.2).
check.that("paused", Playback.is_paused(song)).
check.near("pause holds the place", Playback.position(song), held, 0.0001).
Playback.seek(song, 4.7).
Playback.resume(song).
Studio.wait(0.1).
check.near("seek", Playback.position(song), 4.8, 0.09).
Studio.wait_all().
check.equal("ended", Playback.is_playing(song), false).

let loop be Clip.loop(Clip.tone("sine", 100.0, 0.1), Track.main()).
Studio.wait(0.4).
check.that("a loop goes on", Playback.is_playing(loop)).
Playback.fade_out(loop, 0.05).
Studio.wait(0.2).
check.equal("a faded sound ends", Playback.is_playing(loop), false).

# ---- microphone ----
check.raises("record before open", "audio", "open", function() as Any
  Recorder.start(folder + "/no.wav").
  return 0.
end).
Recorder.open().
check.that("the microphone is on", Recorder.is_open()).
Studio.wait(0.4).
check.near("live microphone pitch", Analyzer.microphone_pitch(), 440.0, 1.0).
let ear be Recorder.listen(Track.main()).
let take as Text be folder + "/take.wav".
Recorder.start(take).
Studio.wait(0.5).
Recorder.pause().
check.that("recording is paused", Recorder.is_paused()).
let so_far be Recorder.seconds().
Studio.wait(0.3).
check.near("a pause records nothing", Recorder.seconds(), so_far, 0.03).
Recorder.resume().
Studio.wait(0.3).
check.that("level", Recorder.level() > 0.1).
check.equal("stop returns the path", Recorder.stop(), take).
check.equal("nothing was lost", Recorder.lost(), 0.0).
Playback.stop(ear).
Recorder.close().
check.equal("the microphone is off", Recorder.is_open(), false).
let taken be Clip.load(take).
check.near("recorded length", Clip.length(taken), 0.8, 0.15).
check.near("recorded pitch", Analyzer.clip_pitch(taken, 0.1), 440.0, 1.0).

# a recording in the terminal; the test's input is empty, so it ends at once
check.equal("session", Recorder.session(folder + "/session.wav"), folder + "/session.wav").
check.equal("session closes the microphone", Recorder.is_open(), false).

# ---- MIDI ----
let out be Midi.open_output("loopback").
let input be Midi.open_input("loopback").
Midi.note_on(out, 1, 60, 100).
Midi.control(out, 1, 7, 127).
Midi.note_off(out, 1, 60).
Studio.wait(0.1).
let events be Midi.read(input).
check.equal("three events", len(events), 3).
check.equal("note_on", events[0].kind, "note_on").
check.equal("number", events[0].number, 60).
check.equal("control", events[1].kind, "control").
check.equal("note_off", events[2].kind, "note_off").
Midi.play(input, Synth.new("organ")).
Midi.note_on(out, 1, 69, 120).
Studio.wait(0.4).
check.near("MIDI plays the synth", Analyzer.pitch(Track.main()), 440.0, 2.0).
Midi.note_off(out, 1, 69).
Studio.wait(1.0).
check.that("and stops it", Track.level(Track.main()) < 0.01).
Midi.close_input(input).
Midi.close_output(out).

let stats be Studio.stats().
check.equal("no faults", stats["faults"], 0.0).
check.equal("no underruns", stats["underruns"], 0.0).
Studio.close().
check.equal("closed", Studio.is_open(), false).
print("live_test: ok").
