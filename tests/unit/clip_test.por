# Offline processing: everything here works without opening a device.
use Analyzer.
use Clip.
use Effect.
use Files.
use Math.
use Studio.
use Synth.
use "check.por".

let folder as Text be Files.env("PAU_TMP").

# ---- making and measuring ----
let tone be Clip.tone("sine", 440.0, 0.5).
check.near("tone length", Clip.length(tone), 0.5, 0.001).
check.near("tone peak", Clip.peak(tone), 0.5, 0.01).
check.near("sine level is peak / sqrt 2", Clip.level(tone), 0.3535, 0.02).
check.near("tone pitch", Analyzer.clip_pitch(tone, 0.2), 440.0, 0.5).
for wave in ["triangle", "saw", "square"] do
  check.near(wave + " pitch", Analyzer.clip_pitch(Clip.tone(wave, 220.0, 0.5), 0.2), 220.0, 1.0).
end
for kind in ["kick", "snare", "hat", "open_hat", "clap", "tom", "rim"] do
  let drum be Clip.drum(kind).
  check.that(kind + " is audible and not clipped", Clip.peak(drum) > 0.2 and Clip.peak(drum) <= 1.0).
end
check.equal("silence is silent", Clip.peak(Clip.silence(0.2)), 0.0).

let made be Clip.from_samples([0.0, 0.5, -0.5, 0.25], 1, 48000).
check.equal("samples come back", Clip.samples(made, 0.0, 0.0), [0.0, 0.5, -0.5, 0.25]).
check.equal("channels", Clip.channels(Clip.from_samples([0.1, 0.2], 2, 44100)), 2).
check.equal("rate", Clip.rate(Clip.from_samples([0.1, 0.2], 2, 44100)), 44100).

# ---- editing ----
check.near("cut", Clip.length(Clip.cut(tone, 0.1, 0.3)), 0.2, 0.001).
check.near("join", Clip.length(Clip.join(tone, Clip.silence(0.25))), 0.75, 0.001).
check.near("mix is as long as its end", Clip.length(Clip.mix(tone, tone, 0.4, 1.0)), 0.9, 0.001).
check.near("two equal sounds are twice as high", Clip.peak(Clip.mix(tone, tone, 0.0, 1.0)), 1.0, 0.01).
check.near("gain", Clip.peak(Clip.gain(tone, 0.5)), 0.25, 0.01).
check.that("normalize", Clip.peak(Clip.normalize(Clip.gain(tone, 0.1))) > 0.85).
check.equal("reverse", Clip.samples(Clip.reverse(made), 0.0, 0.0), [0.25, -0.5, 0.5, 0.0]).
check.near("speed changes the length", Clip.length(Clip.speed(tone, 2.0)), 0.25, 0.002).
check.near("speed changes the pitch", Analyzer.clip_pitch(Clip.speed(tone, 2.0), 0.05), 880.0, 2.0).
let slow be Clip.resample(tone, 16000).
check.equal("resample changes the rate", Clip.rate(slow), 16000).
check.near("resample keeps the pitch", Analyzer.clip_pitch(slow, 0.2), 440.0, 0.5).
let faded be Clip.fade(tone, 0.2, 0.2).
check.that("fade in starts low", Clip.peak(Clip.cut(faded, 0.0, 0.01)) < 0.05).
check.that("the middle keeps its level", Clip.peak(Clip.cut(faded, 0.24, 0.26)) > 0.45).
check.near("the original is unchanged", Clip.peak(Clip.cut(tone, 0.0, 0.01)), 0.5, 0.01).

# ---- effects ----
let low be Clip.tone("sine", 100.0, 0.5).
let high be Clip.tone("sine", 8000.0, 0.5).
check.that("lowpass keeps lows", Clip.level(Clip.effect(low, "lowpass", { "hz": 1000 }, 0.0)) > 0.3).
check.that("lowpass removes highs", Clip.level(Clip.effect(high, "lowpass", { "hz": 1000 }, 0.0)) < 0.02).
check.that("highpass removes lows", Clip.level(Clip.effect(low, "highpass", { "hz": 1000 }, 0.0)) < 0.02).
let louder be Clip.effect(Clip.gain(low, 0.2), "eq", { "low": 6 }, 0.0).
check.near("6 dB more bass is about twice as loud", Clip.level(louder) / (Clip.level(low) * 0.2), 2.0, 0.25).
let click be Clip.from_samples([0.8, 0.8, 0.8, 0.8], 1, 48000).
let echo be Clip.effect(click, "delay", { "time": 0.25, "feedback": 0.5, "mix": 0.5 }, 1.0).
check.that("the echo comes on time", Clip.peak(Clip.cut(echo, 0.24, 0.26)) > 0.1).
check.that("and nothing before it", Clip.peak(Clip.cut(echo, 0.05, 0.2)) < 0.01).
check.that("reverb rings on", Clip.level(Clip.effect(Clip.drum("snare"), "reverb", { "mix": 0.5 }, 1.0)) > 0.0).
let squeezed be Clip.effect(tone, "compressor", { "threshold": -30, "ratio": 8 }, 0.0).
check.that("the compressor turns loud sound down", Clip.level(squeezed) < Clip.level(tone) * 0.6).
let bent be Clip.effect(tone, "distortion", { "drive": 24, "mix": 1 }, 0.0).
let third be Analyzer.clip_spectrum(bent, 0.2, 48).
let plain be Analyzer.clip_spectrum(tone, 0.2, 48).
let band as Int be 0.
while Analyzer.band_hz(band, 48) < 1300.0 do
  set band to band + 1.
end
check.that("distortion adds the third harmonic", third[band] > plain[band] + 0.1).
for kind in ["eq", "reverb", "delay", "chorus", "distortion", "compressor", "limiter"] do
  check.that(kind + " has described settings", len(Effect.settings(kind)) > 0).
  let out be Clip.effect(tone, kind, {}, 0.0).
  check.that(kind + " keeps the sound", Clip.level(out) > 0.05 and Clip.peak(out) < 4.0).
end

# ---- files ----
for format in ["pcm16", "pcm24", "float32"] do
  let path as Text be folder + "/" + format + ".wav".
  Clip.save_as(tone, path, format).
  let back be Clip.load(path).
  check.near(format + " length", Clip.length(back), 0.5, 0.001).
  check.near(format + " peak", Clip.peak(back), 0.5, 0.01).
  check.near(format + " pitch", Analyzer.clip_pitch(back, 0.2), 440.0, 0.5).
end
check.equal("a WAV file starts with RIFF", Clip.wav_bytes(made)[0], 82).
check.raises("missing file", "file", "nowhere.wav", function() as Any
  return Clip.load(folder + "/nowhere.wav").
end).
Files.write_file(folder + "/text.wav", "this is not audio at all").
check.raises("not audio", "file", "text.wav", function() as Any
  return Clip.load(folder + "/text.wav").
end).
check.raises("only WAV is written", "file", ".wav", function() as Any
  Clip.save(tone, folder + "/a.mp3").
  return 0.
end).
Analyzer.save_svg(tone, folder + "/tone.svg", 300, 80).
check.that("svg", len(Files.read_file(folder + "/tone.svg")) > 1000).

# ---- analysis ----
let parts be Analyzer.fft([1.0, 0.0, -1.0, 0.0, 1.0, 0.0, -1.0, 0.0, 1.0, 0.0, -1.0, 0.0, 1.0, 0.0, -1.0, 0.0]).
check.equal("fft size", len(parts), 9).
check.near("fft finds the quarter wave", parts[4], 1.0, 0.01).
check.near("and nothing away from it", parts[1], 0.0, 0.01).
check.equal("note name", Analyzer.note_name(440.0), "A4").
check.equal("no note", Analyzer.note_name(0.0), "").
check.equal("bars", Analyzer.bars([0.0, 1.0]), " █").
check.equal("outline", len(Analyzer.outline(tone, 20)), 20).
let noise be Clip.tone("noise", 440.0, 0.5).
check.equal("noise has no pitch", Analyzer.clip_pitch(noise, 0.2), 0.0).

# ---- mistakes are explained ----
check.raises("unknown wave", "value", "wave", function() as Any
  return Clip.tone("round", 440.0, 1.0).
end).
check.raises("unknown drum", "value", "drum", function() as Any
  return Clip.drum("gong").
end).
check.raises("unknown effect", "value", "effect", function() as Any
  return Clip.effect(tone, "magic", {}, 0.0).
end).
check.raises("unknown setting", "value", "sise", function() as Any
  return Clip.effect(tone, "reverb", { "sise": 1 }, 0.0).
end).
check.raises("setting out of range", "value", "mix", function() as Any
  return Clip.effect(tone, "reverb", { "mix": 7 }, 0.0).
end).
Clip.unload(high).
check.raises("a removed clip", "audio", "clip", function() as Any
  return Clip.length(high).
end).
check.equal("notes", Synth.note("C4"), 60.0).
check.equal("sharp", Synth.note("F#3"), 54.0).
check.equal("flat", Synth.note("Bb2"), 46.0).
check.raises("not a note", "error", "is not a note", function() as Any
  return Synth.note("H4").
end).
check.near("db", Studio.db(-6.0), 0.501, 0.001).
print("clip_test: ok").
