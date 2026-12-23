# Small assertion helpers shared by the unit tests.
use JSON.
use Math.
use Strings.

function that(what as Text, holds as Bool) as Void
  if not holds then
    raise what.
  end
end

function equal(what as Text, actual as Any, wanted as Any) as Void
  if JSON.stringify(actual) != JSON.stringify(wanted) then
    raise what + ": expected " + JSON.stringify(wanted) + ", got " + JSON.stringify(actual).
  end
end

function near(what as Text, actual as Num, wanted as Num, tolerance as Num) as Void
  if Math.abs(actual - wanted) > tolerance then
    raise what + ": expected about " + to_text(wanted) + ", got " + to_text(actual).
  end
end

# `work` must raise an Error of the given kind whose message has `part`.
function raises(what as Text, kind as Text, part as Text, work as Func) as Void
  let seen as Text be "nothing".
  attempt
    work().
  rescue e as Error
    set seen to e.kind + ": " + e.message.
  end
  if not (Strings.starts_with(seen, kind + ": ") and Strings.contains(seen, part)) then
    raise what + ": expected " + kind + " '" + part + "', got " + seen.
  end
end
