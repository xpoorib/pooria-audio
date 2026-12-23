# Studio: the sound output, its clock, waiting, and rendering to a file.
# The output opens by itself when the first sound plays.

use Collections.
use Conversion.
use Math.

type Device { name as Text, output as Bool, is_default as Bool, channels as Int, rate as Int }

native studio_open(device as Text, latency_ms as Num, rate as Int) as Void.
native studio_close() as Void.
native studio_is_open() as Bool.
native studio_is_rendering() as Bool.
native studio_devices() as List[Any].
native studio_info(what as Int) as Text.
native studio_now() as Num.
native studio_rate() as Int.
native studio_wait(seconds as Num) as Void.
native studio_playing() as Int.
native studio_render(path as Text) as Void.
native studio_finish(tail as Num) as Void.
native studio_stats() as List[Num].
native studio_listener(x as Num, y as Num, z as Num, turn as Num) as Void.
native studio_args() as List[Text].

# Opens the default output now, to find out early whether sound works.
function open() as Void
  studio_open("", 0.0, 0).
end

# Opens the output whose name contains `device`; "" is the default one. A
# shorter latency reacts faster but needs a faster computer; 0 keeps 60 ms.
# `rate` is the sample rate, 0 for 48000; choose it before anything else.
function open_with(device as Text, latency_ms as Num, rate as Int) as Void
  studio_open(device, latency_ms, rate).
end

# Closes the output. Sounds stay where they are and go on when it opens again.
function close() as Void
  studio_close().
end

function is_open() as Bool
  return studio_is_open().
end

function listed(output as Bool) as List[Device]
  let raw as List[Any] be studio_devices().
  let found as List[Device] be [].
  let i as Int be 0.
  while i < len(raw) do
    let d as Device be Device { name: Conversion.expect_text(raw[i]), output: Conversion.expect_bool(raw[i + 1]), is_default: Conversion.expect_bool(raw[i + 2]), channels: Conversion.expect_int(raw[i + 3]), rate: Conversion.expect_int(raw[i + 4]) }.
    if d.output == output then
      Collections.push(found, d).
    end
    set i to i + 5.
  end
  return found.
end

# Speakers and headphones.
function outputs() as List[Device]
  return listed(true).
end

# Microphones and other inputs. Listing them does not record anything.
function inputs() as List[Device]
  return listed(false).
end

# The name of the open output, or "".
function device() as Text
  return studio_info(0).
end

# The audio system in use, for example "WASAPI", "Core Audio" or "ALSA".
function backend() as Text
  return studio_info(1).
end

# Seconds of sound produced so far. Use it to start sounds at an exact time:
# `Clip.play_at(clip, Track.main(), Studio.now() + 0.5)`.
function now() as Num
  return studio_now().
end

# Samples per second.
function rate() as Int
  return studio_rate().
end

# Lets the program wait while sounds play. Rendering writes this much sound.
function wait(seconds as Num) as Void
  studio_wait(seconds).
end

# How many sounds are playing or waiting to start. Synth notes do not count.
function playing() as Int
  return studio_playing().
end

# Waits until every sound has ended. A looping sound never ends by itself.
function wait_all() as Void
  while studio_playing() > 0 do
    studio_wait(0.02).
  end
  studio_wait(0.1).
end

# From here on, writes what would be heard to a WAV file instead of playing
# it, as fast as possible and without a sound card. Call it before anything
# plays, then let time pass with `Studio.wait` and end with `Studio.finish`.
function render(path as Text) as Void
  studio_render(path).
end

function is_rendering() as Bool
  return studio_is_rendering().
end

# Ends `Studio.render`: lets notes, echoes and reverb die away for at most
# `tail` seconds, then completes the file.
function finish(tail as Num) as Void
  studio_finish(tail).
end

# Where the listener is, for sounds placed with `Playback.place`, and how many
# degrees they have turned to the right.
function listener(x as Num, y as Num, z as Num, turn as Num) as Void
  studio_listener(x, y, z, turn).
end

# The factor for a change in decibels: 0 is 1.0, -6 about 0.5.
function db(decibels as Num) as Num
  return Math.pow(10.0, decibels / 20.0).
end

# How well playback keeps up: "callbacks", "late" ones, "underruns" (files
# read too slowly), "limited" (blocks the output limiter turned down),
# "faults" (effects that had to be reset), "load" and "load_max" (1.0 is all
# the time there is) and "latency" in seconds.
function stats() as Map[Text, Num]
  let v as List[Num] be studio_stats().
  return {"callbacks": v[0], "late": v[1], "underruns": v[2], "limited": v[3], "faults": v[4], "load": v[5], "load_max": v[6], "latency": v[7]}.
end

# What was typed after the program's name on the command line.
function arguments() as List[Text]
  return studio_args().
end
