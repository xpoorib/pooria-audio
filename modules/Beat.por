# Beat: tempo, and patterns that start exactly on the beat.
#
# Times are worked out from the first beat and handed to the mixer in advance,
# so a slow moment of the program does not make the music stumble.

use Clip.
use Collections.
use Conversion.
use Math.
use Strings.
use Studio.
use Synth.
use Track.

type Tempo { bpm as Num, start as Num }

native play_clip(clip as Int, track as Int, start as Num, stop as Num, when as Num, volume as Num, pan as Num, looping as Bool) as Int.

# A tempo whose beat 0.0 is at this `Studio.now` time.
function starting(bpm as Num, when as Num) as Tempo
  if bpm <= 0.0 then
    raise "a tempo must be above 0 beats per minute".
  end
  return Tempo { bpm: bpm, start: when }.
end

# A tempo in beats per minute. Beat 0.0 is a tenth of a second from now.
function start(bpm as Num) as Tempo
  return starting(bpm, Studio.now() + 0.1).
end

# The time of a beat, for `Clip.play_at` and `Synth.play_at`. Halves and other
# fractions work: 2.5 is between beats 2.0 and 3.0.
function at(tempo as Tempo, beat as Num) as Num
  return tempo.start + beat * 60.0 / tempo.bpm.
end

# The beat that is playing now, with its fraction.
function now(tempo as Tempo) as Num
  return (Studio.now() - tempo.start) * tempo.bpm / 60.0.
end

# The same beat, faster or slower from now on.
function change(tempo as Tempo, bpm as Num) as Tempo
  let beat as Num be now(tempo).
  return starting(bpm, Studio.now() - beat * 60.0 / bpm).
end

# How many seconds this many beats take.
function seconds(tempo as Tempo, beats as Num) as Num
  return beats * 60.0 / tempo.bpm.
end

# Waits until a beat.
function wait(tempo as Tempo, beat as Num) as Void
  let left as Num be at(tempo, beat) - Studio.now().
  if left > 0.0 then
    Studio.wait(left).
  end
end

# Waits until a tenth of a second before a beat: the time to prepare what
# comes on it.
function ready(tempo as Tempo, beat as Num) as Void
  let left as Num be at(tempo, beat) - Studio.now() - 0.1.
  if left > 0.0 then
    Studio.wait(left).
  end
end

# Plays a clip in a rhythm, `step` beats per character, from a beat on: "x" is
# a hit, "X" a hard one, "o" a soft one and "." a pause. Spaces and "|" are
# only there for reading: "x... x... | x... x..x".
function pattern(clip as Clip, track as Track, tempo as Tempo, beat as Num, step as Num, steps as Text) as Void
  let place as Num be beat.
  for c in steps do
    if c == "x" or c == "X" or c == "o" then
      let volume as Num be 0.75.
      if c == "X" then
        set volume to 1.0.
      else if c == "o" then
        set volume to 0.4.
      end
      play_clip(clip.id, track.id, 0.0, 0.0, at(tempo, place), volume, 0.0, false).
    else if c != "." and c != " " and c != "|" then
      raise "a pattern is made of x, X, o, . and spaces, not '" + c + "'".
    end
    if c != " " and c != "|" then
      set place to place + step.
    end
  end
end

# Plays notes from a beat on, `step` beats each: names separated by spaces,
# "." for a pause, "-" to hold the last note longer, and "+" between the notes
# of a chord: "C4 E4 G4 - . C4+E4+G4 -".
function melody(synth as Synth, tempo as Tempo, beat as Num, step as Num, notes as Text) as Void
  let parts as List[Text] be [].
  for piece in Strings.split(notes, " ") do
    if piece != "" and piece != "|" then
      Collections.push(parts, Conversion.expect_text(piece)).
    end
  end
  let i as Int be 0.
  while i < len(parts) do
    let length as Int be 1.
    while i + length < len(parts) and parts[i + length] == "-" do
      set length to length + 1.
    end
    if parts[i] != "." and parts[i] != "-" then
      let first as Num be i.
      let steps as Num be length.
      for name in Strings.split(parts[i], "+") do
        Synth.play_at(synth, Synth.note(Conversion.expect_text(name)), 0.8, at(tempo, beat + step * first), seconds(tempo, step * steps) * 0.92).
      end
    end
    set i to i + length.
  end
end
