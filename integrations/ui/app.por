# A small sound studio in a window: open, play, see and record sound.
#   python3 integrations/build.py ui
#   ./por-pui-audio run integrations/ui/app.por
use "../../third_party/pooria-ui/src/ui".
use "AudioView.por".
use Clip.
use Conversion.
use Playback.
use Studio.
use Track.

let app be ui.app("POORIA Studio", 720, 420).
let page be ui.view(app, { "kind": "vbox", "props": { "grow": 1, "padding": 14.0, "gap": 12.0 } }).
let bar be ui.view(page, { "kind": "hbox", "props": { "gap": 10.0 } }).
let open_button be ui.view(bar, { "kind": "button", "props": { "text": "Open" } }).
let play_button be ui.view(bar, { "kind": "button", "props": { "text": "Play" } }).
let title be ui.view(bar, { "kind": "label", "props": { "text": "a drum", "grow": 1 } }).
let volume be ui.view(bar, { "kind": "slider", "props": { "value": 80.0, "width": 160.0 } }).
let wave be ui.view(page, { "kind": "canvas", "props": { "width": 690.0, "height": 120.0 } }).
let live be ui.view(page, { "kind": "canvas", "props": { "width": 690.0, "height": 130.0 } }).

let clip be Clip.drum("open_hat").
let sound be Clip.play_at(clip, Track.main(), 0.0).
Playback.stop(sound).

function show(new_clip as Clip, name as Text) as Void
  Playback.stop(sound).
  set clip to new_clip.
  ui.set_prop(title, "text", name).
  AudioView.waveform(wave, clip, 690.0, 120.0, "#66aaff", 0.0).
end

function load(path as Text) as Void
  attempt
    show(Clip.load(path), path).
  rescue problem as Error
    ui.message(app, "Sound", problem.message, ["OK"]).
  end
end

let recorder be AudioView.record_bar(page, "recording.wav", load).
show(clip, "a drum").

ui.on(open_button, "click", function(ev as Map[Any, Any]) as Void
  let path as Text be ui.file_dialog(app, "open", "Open a sound", ".", []).
  if path != "" then
    load(path).
  end
end).
ui.on(play_button, "click", function(ev as Map[Any, Any]) as Void
  if Playback.is_playing(sound) then
    Playback.fade_out(sound, 0.05).
  else
    set sound to Clip.play(clip).
  end
end).
ui.on(volume, "change", function(ev as Map[Any, Any]) as Void
  Track.volume(Track.main(), Conversion.expect_num(ui.get_prop(volume, "value")) / 100.0).
end).
Track.volume(Track.main(), 0.8).

while ui.running(app) do
  for ev in ui.pump(app) do
    ui.dispatch(ev).
  end
  AudioView.spectrum(live, Track.main(), 690.0, 130.0, "#77dd99").
  if Playback.is_playing(sound) then
    ui.set_prop(play_button, "text", "Stop").
    AudioView.waveform(wave, clip, 690.0, 120.0, "#66aaff", Playback.position(sound) / Clip.length(clip)).
  else
    ui.set_prop(play_button, "text", "Play").
  end
  AudioView.refresh(recorder).
  ui.render(app).
end
