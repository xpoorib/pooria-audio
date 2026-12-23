# Playback: control of one sound while it plays. `Clip.play` and
# `Playback.stream` return one. Using a sound that has already ended does
# nothing.

use Track.

type Playback { id as Int }

native play_stream(path as Text, track as Int, start as Num, looping as Bool) as Int.
native play_live(track as Int) as Int.
native play_push(sound as Int, samples as List[Num]) as Int.
native play_room(sound as Int) as Int.
native play_finish(sound as Int) as Void.
native play_set(sound as Int, what as Int, value as Num) as Void.
native play_get(sound as Int, what as Int) as Num.
native play_fade(sound as Int, volume as Num, seconds as Num) as Void.
native play_stop(sound as Int, seconds as Num) as Void.
native play_stop_at(sound as Int, when as Num) as Void.
native play_seek(sound as Int, at as Num) as Void.
native play_place(sound as Int, x as Num, y as Num, z as Num, near as Num) as Void.

# Plays a file while reading it, which suits long music: only about a second
# of it is in memory. WAV, FLAC, MP3 and Ogg Vorbis.
function stream(path as Text) as Playback
  return Playback { id: play_stream(path, 0, 0.0, false) }.
end

# The same on a track, starting `start` seconds into the file.
function stream_on(path as Text, track as Track, start as Num) as Playback
  return Playback { id: play_stream(path, track.id, start, false) }.
end

function pause(sound as Playback) as Void
  play_set(sound.id, 3, 1.0).
end

function resume(sound as Playback) as Void
  play_set(sound.id, 3, 0.0).
end

function is_paused(sound as Playback) as Bool
  return play_get(sound.id, 1) != 0.0.
end

# True until the sound has ended or was stopped, also while it is paused.
function is_playing(sound as Playback) as Bool
  return play_get(sound.id, 0) != 0.0.
end

function stop(sound as Playback) as Void
  play_stop(sound.id, 0.0).
end

# Gets quieter for this many seconds, then stops.
function fade_out(sound as Playback, seconds as Num) as Void
  play_stop(sound.id, seconds).
end

# Stops at an exact `Studio.now` time.
function stop_at(sound as Playback, when as Num) as Void
  play_stop_at(sound.id, when).
end

# 0.0 is silent, 1.0 unchanged, 2.0 twice the amplitude.
function volume(sound as Playback, amount as Num) as Void
  play_set(sound.id, 0, amount).
end

# Moves to a part of the volume over some seconds: 0.0 to 1.0.
function fade(sound as Playback, amount as Num, seconds as Num) as Void
  play_fade(sound.id, amount, seconds).
end

# -1.0 is left, 0.0 the middle, 1.0 right.
function pan(sound as Playback, position as Num) as Void
  play_set(sound.id, 1, position).
end

# Speed and pitch together: 2.0 is an octave higher and twice as fast.
function pitch(sound as Playback, factor as Num) as Void
  play_set(sound.id, 2, factor).
end

function loop(sound as Playback, on as Bool) as Void
  if on then
    play_set(sound.id, 4, 1.0).
  else
    play_set(sound.id, 4, 0.0).
  end
end

# Seconds from the start of the sound.
function position(sound as Playback) as Num
  return play_get(sound.id, 2).
end

# Continues at this many seconds from the start.
function seek(sound as Playback, seconds as Num) as Void
  play_seek(sound.id, seconds).
end

# Seconds in total; 0.0 when unknown.
function length(sound as Playback) as Num
  return play_get(sound.id, 3).
end

# Puts the sound at a point around `Studio.listener`: x is right, y up and z
# towards the back, so a sound in front has a negative z. It is at full volume
# up to `near` and half as loud at twice that distance. Works best with
# headphones and mono sounds.
function place(sound as Playback, x as Num, y as Num, z as Num, near as Num) as Void
  play_place(sound.id, x, y, z, near).
end

# A sound whose samples the program makes while it plays. Add them with
# `Playback.push`, at `Studio.rate` samples per second.
function live(track as Track) as Playback
  return Playback { id: play_live(track.id) }.
end

# Adds samples, left and right in turn, and returns how many pairs fitted.
function push(sound as Playback, samples as List[Num]) as Int
  return play_push(sound.id, samples).
end

# How many pairs of samples `Playback.push` would take now.
function room(sound as Playback) as Int
  return play_room(sound.id).
end

# No more samples will come: the sound ends after the last one.
function finish(sound as Playback) as Void
  play_finish(sound.id).
end
