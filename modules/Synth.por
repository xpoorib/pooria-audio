# Synth: a playable instrument with two oscillators, an ADSR envelope and a
# filter. Up to 16 notes sound together.

use Collections.
use Strings.
use Track.

type Synth { id as Int }

native synth_new(track as Int) as Int.
native synth_remove(synth as Int) as Void.
native synth_set(synth as Int, settings as Map[Any, Any]) as Void.
native synth_reset(synth as Int) as Void.
native synth_get(synth as Int, name as Text) as Num.
native synth_note(synth as Int, note as Num, velocity as Num, when as Num, seconds as Num) as Void.
native synth_off(synth as Int, note as Num, when as Num) as Void.
native synth_bend(synth as Int, semitones as Num) as Void.
native synth_pedal(synth as Int, down as Bool) as Void.

fix SOUNDS as Map[Text, Map[Any, Any]] be {
  "lead": {"wave": "saw", "wave2": "saw", "blend": 0.5, "detune": 12, "attack": 0.01, "decay": 0.3, "sustain": 0.7, "release": 0.2, "cutoff": 2500, "resonance": 1.2, "sweep": 1.5, "vibrato": 12, "volume": 0.4},
  "bass": {"wave": "saw", "wave2": "square", "blend": 0.4, "octave2": -1, "attack": 0.004, "decay": 0.25, "sustain": 0.35, "release": 0.08, "cutoff": 350, "resonance": 2.5, "sweep": 2.5, "volume": 0.7},
  "pad": {"wave": "saw", "wave2": "triangle", "blend": 0.5, "detune": 9, "attack": 0.7, "decay": 1.0, "sustain": 0.8, "release": 1.5, "cutoff": 1400, "vibrato": 8, "vibrato_hz": 4, "volume": 0.3},
  "organ": {"wave": "sine", "wave2": "sine", "blend": 0.4, "detune": 0, "octave2": 1, "attack": 0.006, "decay": 0.1, "sustain": 1, "release": 0.05, "volume": 0.4},
  "pluck": {"wave": "triangle", "wave2": "saw", "blend": 0.35, "attack": 0.002, "decay": 0.5, "sustain": 0, "release": 0.3, "cutoff": 900, "sweep": 3, "volume": 0.7},
  "bell": {"wave": "sine", "wave2": "sine", "blend": 0.3, "detune": 60, "octave2": 1, "attack": 0.002, "decay": 1.8, "sustain": 0, "release": 1.5, "volume": 0.5},
  "retro": {"wave": "square", "width": 0.25, "attack": 0.002, "decay": 0.1, "sustain": 0.6, "release": 0.05, "volume": 0.25}
}.

# The names `Synth.new` knows.
function sounds() as List[Any]
  return Collections.keys(SOUNDS).
end

function known(sound as Text) as Void
  if not Collections.has(SOUNDS, sound) then
    raise "unknown sound '" + sound + "' (there are: " + Strings.join(sounds(), ", ") + ")".
  end
end

# Turns a synth into another of these sounds. Settings the sound does not
# mention go back to normal.
function apply(synth as Synth, sound as Text) as Void
  known(sound).
  synth_reset(synth.id).
  synth_set(synth.id, SOUNDS[sound]).
end

# `Synth.new` on another track.
function new_on(track as Track, sound as Text) as Synth
  if sound != "" then
    known(sound).
  end
  let made as Synth be Synth { id: synth_new(track.id) }.
  if sound != "" then
    apply(made, sound).
  end
  return made.
end

# An instrument on the main track: "lead", "bass", "pad", "organ", "pluck",
# "bell" or "retro". "" is a plain saw wave.
function new(sound as Text) as Synth
  return new_on(Track.main(), sound).
end

function remove(synth as Synth) as Void
  synth_remove(synth.id).
end

# Changes settings, also while notes sound: `Synth.change(s, {"wave": "saw",
# "cutoff": 900})`. `Effect.settings("synth")` lists them all.
function change(synth as Synth, settings as Map[Any, Any]) as Void
  synth_set(synth.id, settings).
end

# The value of a setting.
function value(synth as Synth, name as Text) as Num
  return synth_get(synth.id, name).
end

# The ADSR envelope: seconds to full level, seconds down to the `sustain`
# level (0.0 to 1.0) that lasts while the key is held, and seconds to silence.
function envelope(synth as Synth, attack as Num, decay as Num, sustain as Num, release as Num) as Void
  synth_set(synth.id, {"attack": attack, "decay": decay, "sustain": sustain, "release": release}).
end

# The number of a note: "C4" is 60.0, "A4" 69.0 (440 Hz), "F#3" 54.0 and "Bb2"
# 46.0.
function note(name as Text) as Num
  let letters as Text be "C.D.EF.G.A.B".
  let letter as Text be Strings.upper(Strings.slice(name, 0, 1)).
  let place as Int be Strings.find(letters, letter).
  let rest as Text be Strings.slice(name, 1, Strings.length(name)).
  if Strings.starts_with(rest, "#") then
    set place to place + 1.
    set rest to Strings.slice(rest, 1, Strings.length(rest)).
  else if Strings.starts_with(rest, "b") then
    set place to place - 1.
    set rest to Strings.slice(rest, 1, Strings.length(rest)).
  end
  let octave as Int be Strings.find("0123456789", rest).
  if letter == "." or letter == "" or not Strings.contains(letters, letter) or Strings.length(rest) != 1 or octave < 0 then
    raise "'" + name + "' is not a note; write one like C4, F#3 or Bb2".
  end
  let number as Num be 12 * (octave + 1) + place.
  return number.
end

# Plays a note such as "C4" for this many seconds, without waiting for it.
function play(synth as Synth, name as Text, seconds as Num) as Void
  synth_note(synth.id, note(name), 0.8, 0.0, seconds).
end

# Several notes together: `Synth.chord(s, ["C4", "E4", "G4"], 1.0)`.
function chord(synth as Synth, names as List[Text], seconds as Num) as Void
  for name in names do
    synth_note(synth.id, note(name), 0.7, 0.0, seconds).
  end
end

# Everything at once: a note number (which may be between two keys), how hard
# it is struck (0.0 to 1.0), the `Studio.now` time (0.0 is now) and seconds.
function play_at(synth as Synth, number as Num, velocity as Num, when as Num, seconds as Num) as Void
  synth_note(synth.id, number, velocity, when, seconds).
end

# Presses a key and holds it until `Synth.note_off`.
function note_on(synth as Synth, number as Num, velocity as Num) as Void
  synth_note(synth.id, number, velocity, 0.0, -1.0).
end

function note_off(synth as Synth, number as Num) as Void
  synth_off(synth.id, number, 0.0).
end

# Lets go of every key.
function all_off(synth as Synth) as Void
  synth_off(synth.id, -1.0, 0.0).
end

# Shifts all notes by this many semitones.
function bend(synth as Synth, semitones as Num) as Void
  synth_bend(synth.id, semitones).
end

# While the pedal is down, notes go on after `Synth.note_off`.
function pedal(synth as Synth, down as Bool) as Void
  synth_pedal(synth.id, down).
end
