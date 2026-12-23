# A voice note app for POORIA Mobile: record, see that it records, play back.
#   pooria-mobile new notes --template blank
#   cp integrations/mobile/main.por notes/src/main.por
#
# On a phone each tap runs the program once, so sound is recorded and played by
# the phone's own services instead of a mixer inside the program. The phone asks
# for the microphone, and Android shows its own recording sign.
use "../lib/Mobile".
use Collections.

fix SECONDS be 10.
fix MICROPHONE be "android.permission.RECORD_AUDIO".

function page(st as Map[Any, Any]) as Map[Any, Any]
  let step as Text be Mobile.state_text(st, "step", "idle").
  let path as Text be Mobile.state_text(st, "path", "").
  let children as List[Any] be [Mobile.text("Voice note"), Mobile.spacer(8), Mobile.text(Mobile.state_text(st, "line", "Nothing recorded yet."))].
  if step == "recording" then
    Collections.push(children, Mobile.text("● RECORDING, " + to_text(SECONDS) + " seconds")).
  else
    Collections.push(children, Mobile.button("record", "Record " + to_text(SECONDS) + " seconds")).
    if path != "" then
      Collections.push(children, Mobile.button("play", "Play")).
    end
  end
  return Mobile.screen("notes", "Voice note", Mobile.scroll(Mobile.column(children))).
end

let st as Map[Any, Any] be Mobile.state().
let event as Text be Mobile.event_type().
let id as Text be Mobile.event_id().

if event == "tap" and id == "record" then
  set st["step"] to "asking".
  Mobile.respond(page(st), st, [Mobile.fx_permissions("permission", [MICROPHONE])]).
else if event == "tap" and id == "play" then
  Mobile.respond(page(st), st, [Mobile.fx_media_play("player", Mobile.state_text(st, "path", ""))]).
else if event == "effects_result" and Mobile.state_text(st, "step", "") == "asking" then
  if Mobile.service_error("permission") == "" then
    set st["step"] to "recording".
    Mobile.respond(page(st), st, [Mobile.fx_microphone("take", SECONDS)]).
  else
    set st["step"] to "idle".
    set st["line"] to "The microphone was not allowed.".
    Mobile.show(page(st), st).
  end
else if event == "effects_result" and Mobile.state_text(st, "step", "") == "recording" then
  set st["step"] to "idle".
  if Mobile.service_error("take") == "" and Mobile.service_has("take") then
    let take as Map[Any, Any] be Mobile.service("take").
    set st["path"] to Mobile.state_text(take, "path", "").
    set st["line"] to "Recorded " + to_text(Mobile.state_int(take, "duration_ms", 0) / 1000) + " seconds.".
  else
    set st["line"] to "Could not record: " + Mobile.service_error("take").
  end
  Mobile.show(page(st), st).
else
  Mobile.show(page(st), st).
end
