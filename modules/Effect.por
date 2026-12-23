# Effect: changes an effect made with `Track.effect` while it runs.

use Collections.
use Conversion.

type Effect { id as Int }
type Setting { name as Text, about as Text, usual as Num, lowest as Num, highest as Num }

native effect_set(effect as Int, settings as Map[Any, Any]) as Void.
native effect_get(effect as Int, name as Text) as Num.
native effect_on(effect as Int, on as Bool) as Void.
native effect_remove(effect as Int) as Void.
native effect_list(kind as Text) as List[Any].

# Changes one setting; the sound glides there without clicking.
function set_to(effect as Effect, name as Text, value as Num) as Void
  effect_set(effect.id, {name: value}).
end

# Changes several settings together.
function change(effect as Effect, settings as Map[Any, Any]) as Void
  effect_set(effect.id, settings).
end

# The value of a setting. "reduction" of a compressor or limiter is how many
# decibels it is turning down right now.
function value(effect as Effect, name as Text) as Num
  return effect_get(effect.id, name).
end

# Off lets the sound pass unchanged.
function enable(effect as Effect, on as Bool) as Void
  effect_on(effect.id, on).
end

function remove(effect as Effect) as Void
  effect_remove(effect.id).
end

# The names of all effects and what they do.
function kinds() as Map[Text, Text]
  let raw as List[Any] be effect_list("").
  let all as Map[Text, Text] be {}.
  let i as Int be 0.
  while i < len(raw) do
    set all[Conversion.expect_text(raw[i])] to Conversion.expect_text(raw[i + 1]).
    set i to i + 2.
  end
  return all.
end

# The settings of an effect, or of "synth".
function settings(kind as Text) as List[Setting]
  let raw as List[Any] be effect_list(kind).
  let all as List[Setting] be [].
  let i as Int be 0.
  while i < len(raw) do
    Collections.push(all, Setting { name: Conversion.expect_text(raw[i]), about: Conversion.expect_text(raw[i + 1]), usual: Conversion.expect_num(raw[i + 2]), lowest: Conversion.expect_num(raw[i + 3]), highest: Conversion.expect_num(raw[i + 4]) }).
    set i to i + 5.
  end
  return all.
end
