# Track: a mixer channel with its own volume, pan, effects and meter. Tracks
# end in the main track, which ends in the speakers.

use Effect.

type Track { id as Int }

native track_new(inside as Int) as Int.
native track_remove(track as Int) as Void.
native track_set(track as Int, what as Int, value as Num) as Void.
native track_get(track as Int, what as Int) as Num.
native track_send(track as Int, target as Int, amount as Num) as Void.
native track_effect(track as Int, kind as Text, settings as Map[Any, Any]) as Int.

# Everything goes through this track.
function main() as Track
  return Track { id: 0 }.
end

function new() as Track
  return Track { id: track_new(0) }.
end

# A track that goes into another one, to control several together.
function inside(group as Track) as Track
  return Track { id: track_new(group.id) }.
end

# Removes the track, its effects and the sounds playing on it.
function remove(track as Track) as Void
  track_remove(track.id).
end

# 0.0 is silent, 1.0 unchanged.
function volume(track as Track, amount as Num) as Void
  track_set(track.id, 0, amount).
end

function volume_of(track as Track) as Num
  return track_get(track.id, 0).
end

# -1.0 is left, 0.0 the middle, 1.0 right.
function pan(track as Track, position as Num) as Void
  track_set(track.id, 1, position).
end

function mute(track as Track, on as Bool) as Void
  if on then
    track_set(track.id, 2, 1.0).
  else
    track_set(track.id, 2, 0.0).
  end
end

# While any track is solo, only solo tracks are heard.
function solo(track as Track, on as Bool) as Void
  if on then
    track_set(track.id, 3, 1.0).
  else
    track_set(track.id, 3, 0.0).
  end
end

# Adds an effect behind those already there, for example
# `Track.effect(track, "reverb", {"size": 0.8, "mix": 0.3})`. `Effect.kinds`
# lists them; what is not given keeps its usual setting.
function effect(track as Track, kind as Text, settings as Map[Any, Any]) as Effect
  return Effect { id: track_effect(track.id, kind, settings) }.
end

# Also sends some of this track to another one, usually a shared reverb.
# Create the target first.
function send(track as Track, target as Track, amount as Num) as Void
  track_send(track.id, target.id, amount).
end

# The highest sample since the last call.
function peak(track as Track) as Num
  return track_get(track.id, 4).
end

# The average level (RMS) of about the last eighth of a second.
function level(track as Track) as Num
  return track_get(track.id, 5).
end
