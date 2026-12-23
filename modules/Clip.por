# Clip: a sound in memory. Load, generate, edit, save and play it. Editing
# returns a new clip and keeps the old one.

use Playback.
use Track.

type Clip { id as Int }

native clip_load(path as Text) as Int.
native clip_tone(wave as Text, from_hz as Num, to_hz as Num, seconds as Num) as Int.
native clip_drum(kind as Text) as Int.
native clip_silence(seconds as Num) as Int.
native clip_from(samples as List[Num], channels as Int, rate as Int) as Int.
native clip_info(clip as Int, what as Int) as Num.
native clip_count(clip as Int, what as Int) as Int.
native clip_samples(clip as Int, start as Num, stop as Num) as List[Num].
native clip_save(clip as Int, path as Text, format as Text) as Void.
native clip_wav(clip as Int) as List[Int].
native clip_unload(clip as Int) as Void.
native clip_cut(clip as Int, start as Num, stop as Num) as Int.
native clip_mix(first as Int, second as Int, at as Num, volume as Num) as Int.
native clip_gain(clip as Int, first as Num, last as Num, fade_in as Num, fade_out as Num) as Int.
native clip_reverse(clip as Int) as Int.
native clip_resample(clip as Int, rate as Int, speed as Num) as Int.
native clip_effect(clip as Int, kind as Text, settings as Map[Any, Any], tail as Num) as Int.
native play_clip(clip as Int, track as Int, start as Num, stop as Num, when as Num, volume as Num, pan as Num, looping as Bool) as Int.

# Reads a WAV, FLAC, MP3 or Ogg Vorbis file. Use `Playback.stream` for long
# music.
function load(path as Text) as Clip
  return Clip { id: clip_load(path) }.
end

# A steady tone that peaks at 0.5. wave: "sine", "triangle", "square", "saw"
# or "noise".
function tone(wave as Text, hz as Num, seconds as Num) as Clip
  return Clip { id: clip_tone(wave, hz, hz, seconds) }.
end

# A tone that slides from one frequency to another.
function sweep(wave as Text, from_hz as Num, to_hz as Num, seconds as Num) as Clip
  return Clip { id: clip_tone(wave, from_hz, to_hz, seconds) }.
end

# A generated drum: "kick", "snare", "hat", "open_hat", "clap", "tom", "rim".
function drum(kind as Text) as Clip
  return Clip { id: clip_drum(kind) }.
end

function silence(seconds as Num) as Clip
  return Clip { id: clip_silence(seconds) }.
end

# From samples of -1.0 to 1.0. With 2 channels, left and right take turns.
function from_samples(samples as List[Num], channels as Int, rate as Int) as Clip
  return Clip { id: clip_from(samples, channels, rate) }.
end

# The samples between two times in seconds; 0.0 as the second is the end.
function samples(clip as Clip, start as Num, stop as Num) as List[Num]
  return clip_samples(clip.id, start, stop).
end

# Seconds.
function length(clip as Clip) as Num
  return clip_info(clip.id, 0).
end

function rate(clip as Clip) as Int
  return clip_count(clip.id, 1).
end

function channels(clip as Clip) as Int
  return clip_count(clip.id, 2).
end

# The highest sample; above 1.0 a saved file is cut off.
function peak(clip as Clip) as Num
  return clip_info(clip.id, 4).
end

# The average level (RMS).
function level(clip as Clip) as Num
  return clip_info(clip.id, 5).
end

# Writes a 16-bit WAV file.
function save(clip as Clip, path as Text) as Void
  clip_save(clip.id, path, "pcm16").
end

# Writes a WAV file as "pcm16", "pcm24" or "float32".
function save_as(clip as Clip, path as Text, format as Text) as Void
  clip_save(clip.id, path, format).
end

# The bytes of a 16-bit WAV file, for sending somewhere.
function wav_bytes(clip as Clip) as List[Int]
  return clip_wav(clip.id).
end

# Frees the memory. Sounds that are still playing it finish normally.
function unload(clip as Clip) as Void
  clip_unload(clip.id).
end

# The part between two times in seconds; 0.0 as the second is the end.
function cut(clip as Clip, start as Num, stop as Num) as Clip
  return Clip { id: clip_cut(clip.id, start, stop) }.
end

# One after the other.
function join(first as Clip, second as Clip) as Clip
  return Clip { id: clip_mix(first.id, second.id, length(first), 1.0) }.
end

# Both together; the second starts after `at` seconds with this volume.
function mix(first as Clip, second as Clip, at as Num, volume as Num) as Clip
  return Clip { id: clip_mix(first.id, second.id, at, volume) }.
end

# Louder or quieter: 1.0 is unchanged.
function gain(clip as Clip, amount as Num) as Clip
  return Clip { id: clip_gain(clip.id, amount, amount, 0.0, 0.0) }.
end

# As loud as possible without cutting anything off.
function normalize(clip as Clip) as Clip
  let top as Num be peak(clip).
  if top == 0.0 then
    return gain(clip, 1.0).
  end
  return gain(clip, 0.98 / top).
end

# Fades in and out over this many seconds.
function fade(clip as Clip, fade_in as Num, fade_out as Num) as Clip
  return Clip { id: clip_gain(clip.id, 1.0, 1.0, fade_in, fade_out) }.
end

function reverse(clip as Clip) as Clip
  return Clip { id: clip_reverse(clip.id) }.
end

# 2.0 is twice as fast and an octave higher.
function speed(clip as Clip, factor as Num) as Clip
  return Clip { id: clip_resample(clip.id, 0, factor) }.
end

# Another sample rate, for example 16000 for speech recognition.
function resample(clip as Clip, rate as Int) as Clip
  return Clip { id: clip_resample(clip.id, rate, 1.0) }.
end

# Applies an effect; `Effect.kinds` lists them. `tail` keeps this many seconds
# of echo or reverb after the end.
function effect(clip as Clip, kind as Text, settings as Map[Any, Any], tail as Num) as Clip
  return Clip { id: clip_effect(clip.id, kind, settings, tail) }.
end

function play(clip as Clip) as Playback
  return Playback { id: play_clip(clip.id, 0, 0.0, 0.0, 0.0, 1.0, 0.0, false) }.
end

function play_on(clip as Clip, track as Track) as Playback
  return Playback { id: play_clip(clip.id, track.id, 0.0, 0.0, 0.0, 1.0, 0.0, false) }.
end

# volume 1.0 is unchanged; pan -1.0 is left and 1.0 right.
function play_with(clip as Clip, track as Track, volume as Num, pan as Num) as Playback
  return Playback { id: play_clip(clip.id, track.id, 0.0, 0.0, 0.0, volume, pan, false) }.
end

# Starts exactly at a `Studio.now` time. Several clips with the same time
# start together to the sample.
function play_at(clip as Clip, track as Track, when as Num) as Playback
  return Playback { id: play_clip(clip.id, track.id, 0.0, 0.0, when, 1.0, 0.0, false) }.
end

# Repeats until stopped.
function loop(clip as Clip, track as Track) as Playback
  return Playback { id: play_clip(clip.id, track.id, 0.0, 0.0, 0.0, 1.0, 0.0, true) }.
end

# Everything at once: the part `start` to `stop` (0.0 is the end), starting at
# the time `when` (0.0 is now), repeated or not.
function play_part(clip as Clip, track as Track, start as Num, stop as Num, when as Num, looping as Bool) as Playback
  return Playback { id: play_clip(clip.id, track.id, start, stop, when, 1.0, 0.0, looping) }.
end
