# Mixing, scheduling, synthesis: rendered to a file and measured there.
use Analyzer.
use Beat.
use Clip.
use Collections.
use Effect.
use Files.
use Playback.
use Studio.
use Synth.
use Track.
use "check.por".

let path as Text be Files.env("PAU_TMP") + "/mix.wav".
let tone be Clip.tone("sine", 500.0, 1.0).
Studio.render(path).
check.equal("rendering", Studio.is_rendering(), true).

# 0-1 s: left only; 1-2 s: muted; 2-3 s: volume; 3-4 s: solo
let left be Track.new().
Track.pan(left, -1.0).
Clip.play_on(tone, left).
Studio.wait(1.0).

let quiet be Track.new().
Track.mute(quiet, true).
let unheard be Clip.play_on(tone, quiet).
Studio.wait(0.5).
check.that("a muted sound still plays", Playback.is_playing(unheard)).
Studio.wait(0.5).
Track.mute(quiet, false).

Track.volume(quiet, 0.5).
check.near("volume_of", Track.volume_of(quiet), 0.5, 0.001).
Clip.play_on(tone, quiet).
Studio.wait(1.0).

Track.solo(left, true).
Clip.play_on(tone, quiet).
Studio.wait(0.99).
Track.solo(left, false).
Studio.wait(0.01).

# 4-5 s: scheduled to the sample; 5-6 s: melody
let one be Clip.from_samples([1.0, 1.0], 1, Studio.rate()).
Clip.play_at(one, Track.main(), 4.25).
Clip.play_at(one, Track.main(), 4.75).
Studio.wait(1.0).
let synth be Synth.new("organ").
let tempo be Beat.starting(120.0, 5.0).
check.near("a beat at 120 bpm", Beat.at(tempo, 1.0), 5.5, 0.0001).
Beat.melody(synth, tempo, 0.0, 1.0, "A4 A3").
Studio.wait(1.0).

# 6-7 s: MIDI-style notes with pedal and bend; 7-8 s: a send
Synth.note_on(synth, 69.0, 0.9).
Synth.bend(synth, 12.0).
Studio.wait(1.0).
Synth.bend(synth, 0.0).
Synth.pedal(synth, true).
Synth.note_off(synth, 69.0).
Studio.wait(0.5).
check.that("the pedal holds the note", Track.level(Track.main()) > 0.01).
Synth.pedal(synth, false).
Studio.wait(1.5).
check.that("and lets it go", Track.level(Track.main()) < 0.01).

# 9 s: samples the program makes
let own be Playback.live(Track.main()).
let block as List[Num] be [].
let i as Int be 0.
while i < 1000 do
  Collections.push(block, 0.25).
  set i to i + 1.
end
check.equal("push", Playback.push(own, block), len(block) / 2).
Playback.finish(own).
Studio.wait(1.0).
Studio.finish(1.0).
check.equal("rendering ended", Studio.is_rendering(), false).

let song be Clip.load(path).
check.equal("stereo", Clip.channels(song), 2).

function side(start as Num, right as Int) as Num
  let samples be Clip.samples(song, start, start + 0.1).
  let top as Num be 0.0.
  let k as Int be right.
  while k < len(samples) do
    if samples[k] > top then
      set top to samples[k].
    end
    set k to k + 2.
  end
  return top.
end

check.that("left is heard", side(0.4, 0) > 0.3).
check.that("right is not", side(0.4, 1) < 0.001).
check.that("muted", side(1.4, 0) < 0.001).
check.near("half volume", side(2.4, 0), 0.25, 0.11).
check.that("solo silences the others", side(3.4, 0) < 0.001).
let edge be Clip.samples(song, 4.2499, 4.2501).
let first as Int be 0.
while first < len(edge) and edge[first] < 0.05 do
  set first to first + 1.
end
let late as Num be first / 2.
check.near("scheduled to the sample", 4.2499 + late / 48000.0, 4.25, 0.00005).
check.near("melody, first note", Analyzer.clip_pitch(song, 5.15), 440.0, 2.0).
check.near("melody, second note", Analyzer.clip_pitch(song, 5.7), 220.0, 1.0).
check.near("bend by an octave", Analyzer.clip_pitch(song, 6.6), 880.0, 4.0).

# ---- mistakes are explained ----
check.raises("synth sound", "error", "unknown sound", function() as Any
  return Synth.new("tuba").
end).
check.raises("pattern", "error", "a pattern is made of", function() as Any
  Beat.pattern(one, Track.main(), tempo, 0.0, 1.0, "x?").
  return 0.
end).
print("mix_test: ok").
