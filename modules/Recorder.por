# Recorder: records the microphone to a WAV file.
#
# The person at the computer must allow it: with `--allow microphone`, or by
# answering when the program asks. While the microphone is open, a line in the
# terminal shows it, the time and the level; a program cannot hide that line.

use Keys.
use Playback.
use Track.

native mic_open(device as Text, channels as Int, rate as Int) as Void.
native mic_close() as Void.
native mic_start(path as Text, limit as Num) as Void.
native mic_pause(on as Bool) as Void.
native mic_stop() as Text.
native mic_get(what as Int) as Num.
native mic_name() as Text.
native mic_listen(track as Int) as Int.

# Opens the default microphone in mono at 48000 samples per second. Raises an
# Error of kind "permission" when it is not allowed.
function open() as Void
  mic_open("", 1, 48000).
end

# Opens the input whose name contains `device` ("" is the default) with 1 or 2
# channels. 16000 as the rate suits speech recognition.
function open_with(device as Text, channels as Int, rate as Int) as Void
  mic_open(device, channels, rate).
end

# Ends a recording that is still running and turns the microphone off.
function close() as Void
  mic_close().
end

function is_open() as Bool
  return mic_get(0) != 0.0.
end

# The name of the open microphone, or "".
function device() as Text
  return mic_name().
end

# Starts writing to a 16-bit WAV file. Open the microphone first.
function start(path as Text) as Void
  mic_start(path, 0.0).
end

# The same, but stops listening after this many seconds. `Recorder.stop` still
# completes the file.
function start_for(path as Text, seconds as Num) as Void
  mic_start(path, seconds).
end

function pause() as Void
  mic_pause(true).
end

function resume() as Void
  mic_pause(false).
end

# Completes the file and returns its path.
function stop() as Text
  return mic_stop().
end

function is_recording() as Bool
  return mic_get(1) != 0.0.
end

function is_paused() as Bool
  return mic_get(2) != 0.0.
end

# Seconds recorded so far, without pauses.
function seconds() as Num
  return mic_get(3).
end

# The highest sample of the last tenth of a second: 0.0 is silence, 1.0 too
# loud. Works while the microphone is open.
function level() as Num
  return mic_get(4).
end

# Samples lost because the disk was too slow; 0.0 is a perfect recording.
function lost() as Num
  return mic_get(5).
end

# Lets the microphone be heard on a track. Use headphones, or the sound goes
# round in circles.
function listen(track as Track) as Playback
  return Playback { id: mic_listen(track.id) }.
end

# A complete recording in the terminal, with its controls on the screen: space
# pauses and goes on, enter finishes. Returns the path.
function session(path as Text) as Text
  let was_open as Bool be is_open().
  if not was_open then
    open().
  end
  print("space = pause or go on     enter = finish").
  start(path).
  let key as Text be "".
  while key != "enter" and key != "escape" and key != "end" do
    set key to Keys.wait(0.1).
    if key == "space" then
      mic_pause(not is_paused()).
    end
  end
  let saved as Text be stop().
  if not was_open then
    close().
  end
  return saved.
end
