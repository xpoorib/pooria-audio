# SoundAI: sound and language models, with the `AI` module of POORIA AI. The
# model never gets the sound itself, only the measurements from `facts`, and
# what it writes is checked before it is played. Configure the provider with
# `AI.configure`; nothing is sent before `ask` or `melody` is called.

use AI.
use Analyzer.
use Clip.
use Collections.
use Conversion.
use JSON.
use Math.
use Strings.
use Synth.

function decibels(x as Num) as Num
  return Math.round(200.0 * Math.log(Math.max(x, 0.00001)) / Math.log(10.0)) / 10.
end

# What can be measured in a clip: its length, loudness, pitch, the loudness of
# twelve equal parts and of eight frequency bands. This is all a model is told.
function facts(clip as Clip) as Map[Any, Any]
  let length as Num be Clip.length(clip).
  let notes as List[Any] be [].
  let names as List[Text] be ["below 85 Hz", "85-180 Hz", "180-380 Hz", "380-800 Hz", "800-1700 Hz", "1.7-3.6 kHz", "3.6-7.6 kHz", "above 7.6 kHz"].
  let bands as Map[Any, Any] be {}.
  let sums as List[Num] be [0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0].
  let i as Int be 0.
  while i < 12 do
    let part as Num be i.
    let at as Num be length * (part + 0.25) / 12.0.
    Collections.push(notes, Analyzer.note_name(Analyzer.clip_pitch(clip, at))).
    let here as List[Num] be Analyzer.clip_spectrum(clip, at, 8).
    let k as Int be 0.
    while k < 8 do
      set sums[k] to sums[k] + here[k] / 12.0.
      set k to k + 1.
    end
    set i to i + 1.
  end
  let k as Int be 0.
  while k < 8 do
    set bands[names[k]] to Math.round(sums[k] * 100.0).
    set k to k + 1.
  end
  let outline as List[Any] be [].
  for top in Analyzer.outline(clip, 12) do
    Collections.push(outline, Math.round(top * 100.0)).
  end
  return {
    "seconds": length, "channels": Clip.channels(clip), "sample_rate": Clip.rate(clip),
    "peak_db": decibels(Clip.peak(clip)), "average_db": decibels(Clip.level(clip)),
    "notes_over_time": notes, "peak_percent_over_time": outline, "band_loudness_percent": bands
  }.
end

function answer(config as Map[Any, Any], system as Text, request as Text) as Text
  let reply as Map[Any, Any] be AI.chat(config, [AI.message("system", system), AI.message("user", request)]).
  if not Conversion.expect_bool(reply["ok"]) then
    raise "the model did not answer: " + Conversion.expect_text(reply["message"]).
  end
  return Strings.trim(Conversion.expect_text(reply["content"])).
end

# Asks a model a question about a clip, such as "is this recording too quiet?".
# It only knows `facts`, so it cannot tell which words are spoken.
function ask(config as Map[Any, Any], clip as Clip, question as Text) as Text
  return answer(config, "You are an audio engineer. You cannot hear the sound; you are given measurements of it as JSON. Answer briefly and say when the measurements are not enough.", question + "\n\nMeasurements: " + JSON.stringify(facts(clip))).
end

# Lets a model write a melody for `Beat.melody`, for example from "eight calm
# notes in A minor". Raises an error if the answer is not a playable melody.
function melody(config as Map[Any, Any], wish as Text) as Text
  let line as Text be answer(config, "Write a melody as one line of notes separated by single spaces, all equally long: names such as C4, F#3 or Bb4, a dot for a rest, - to hold the last note, + between the notes of a chord. Reply with that line only.", wish).
  let count as Int be 0.
  for piece in Strings.split(line, " ") do
    let one as Text be Conversion.expect_text(piece).
    if one != "." and one != "-" and one != "" then
      for name in Strings.split(one, "+") do
        attempt
          Synth.note(Conversion.expect_text(name)).
        rescue e as Error
          raise "the model did not write a melody: " + e.message.
        end
      end
    end
    set count to count + 1.
  end
  if count > 256 then
    raise "the model wrote more than 256 notes".
  end
  return line.
end
