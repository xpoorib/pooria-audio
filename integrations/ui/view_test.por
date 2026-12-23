# Runs without a display (SDL_VIDEODRIVER=dummy) and without a sound card
# (POORIA_AUDIO_BACKEND=null); recording needs POORIA_AUDIO_ALLOW=microphone.
use "../../third_party/pooria-ui/src/ui".
use "AudioView.por".
use Clip.
use Collections.
use Conversion.
use Playback.
use Recorder.
use Studio.
use Track.

let app be ui.app("test", 400, 300).
let page be ui.view(app, { "kind": "vbox", "props": { "grow": 1 } }).
let canvas be ui.view(page, { "kind": "canvas", "props": { "width": 300.0, "height": 80.0 } }).
let tone be Clip.tone("sine", 440.0, 1.0).
AudioView.waveform(canvas, tone, 300.0, 80.0, "#66aaff", 0.5).
let finished as List[Any] be [].
let bar be AudioView.record_bar(page, "ui-take.wav", function(path as Text) as Void
  Collections.push(finished, path).
end).
Clip.play(tone).

function frames(count as Int) as Void
  let i as Int be 0.
  while i < count do
    for ev in ui.pump(app) do
      ui.dispatch(ev).
    end
    AudioView.spectrum(canvas, Track.main(), 300.0, 80.0, "#77dd99").
    AudioView.refresh(bar).
    ui.render(app).
    Studio.wait(0.01).
    set i to i + 1.
  end
end

frames(10).
assert(Track.level(Track.main()) > 0.0, "the tone plays while the window is drawn").
AudioView.toggle(bar).
frames(10).
assert(Recorder.is_recording(), "recording").
assert(Conversion.expect_text(ui.get_prop(bar.button, "text")) == "Stop", "the button says Stop").
AudioView.toggle(bar).
frames(2).
assert(not Recorder.is_open(), "the microphone is off").
assert(Conversion.expect_text(ui.get_prop(bar.button, "text")) == "Record", "the button says Record").
assert(len(finished) == 1, "the recording was handed over").
assert(Clip.length(Clip.load("ui-take.wav")) > 0.05, "the file has sound in it").
ui.screenshot(app, "ui-audio.png").
ui.quit(app).
print("view_test: ok").
