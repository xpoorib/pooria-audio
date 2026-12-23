# AudioView: draws sound in POORIA UI and shows the recording controls.
#   use "AudioView.por".
use "../../third_party/pooria-ui/src/ui".
use Analyzer.
use Clip.
use Collections.
use Conversion.
use Math.
use Recorder.
use Track.

# Draws a clip's waveform on a canvas; `at` (0.0 to 1.0) is a position marker.
function waveform(canvas as Int, clip as Clip, width as Num, height as Num, color as Text, at as Num) as Void
  let columns as Int be Math.round(Math.max(width / 3.0, 1.0)).
  let tops as List[Num] be Analyzer.outline(clip, columns).
  let ops as List[Any] be [].
  let i as Int be 0.
  while i < columns do
    let x as Num be i * 3.
    let h as Num be Math.max(tops[i] * height, 1.0).
    Collections.push(ops, { "op": "rect", "x": x, "y": (height - h) / 2.0, "w": 2.0, "h": h, "fill": color }).
    set i to i + 1.
  end
  Collections.push(ops, { "op": "line", "x": at * width, "y": 0.0, "x2": at * width, "y2": height, "stroke": "#ff5577", "lw": 1.0 }).
  ui.canvas(canvas, ops).
end

# Draws what a track sounds like right now. Call it once per frame.
function spectrum(canvas as Int, track as Track, width as Num, height as Num, color as Text) as Void
  bands(canvas, Analyzer.spectrum(track, 48), width, height, color).
end

function bands(canvas as Int, values as List[Num], width as Num, height as Num, color as Text) as Void
  let ops as List[Any] be [].
  let count as Num be len(values).
  let step as Num be width / count.
  let i as Int be 0.
  while i < len(values) do
    let x as Num be i.
    let h as Num be Math.max(values[i] * height, 1.0).
    Collections.push(ops, { "op": "rect", "x": x * step, "y": height - h, "w": step - 2.0, "h": h, "fill": color }).
    set i to i + 1.
  end
  ui.canvas(canvas, ops).
end

type RecordBar { button as Int, label as Int, meter as Int, path as Text, done as Func }

# The recording controls: a button that starts and stops, a red line of text
# with the time while the microphone is on, and its level. Call `refresh` once
# per frame. `done(path)` is called with every finished recording.
function record_bar(parent as Int, path as Text, done as Func) as RecordBar
  let row as Int be ui.view(parent, { "kind": "hbox", "props": { "gap": 10.0 } }).
  let bar as RecordBar be RecordBar {
    button: ui.view(row, { "kind": "button", "props": { "text": "Record" } }),
    label: ui.view(row, { "kind": "label", "props": { "text": "microphone off", "grow": 1 } }),
    meter: ui.view(row, { "kind": "progress", "props": { "value": 0.0, "width": 160.0 } }),
    path: path,
    done: done
  }.
  ui.on(bar.button, "click", function(ev as Map[Any, Any]) as Void
    toggle(bar).
  end).
  return bar.
end

function toggle(bar as RecordBar) as Void
  attempt
    if Recorder.is_open() then
      let saved as Text be Recorder.stop().
      Recorder.close().
      let done as Func be bar.done.
      done(saved).
    else
      Recorder.open().
      Recorder.start(bar.path).
    end
    refresh(bar).
  rescue problem as Error
    Recorder.close().
    refresh(bar).
    ui.set_prop(bar.label, "text", problem.message).
  end
end

function refresh(bar as RecordBar) as Void
  if Recorder.is_open() then
    let tenths as Num be Math.round(Recorder.seconds() * 10.0).
    ui.set_prop(bar.button, "text", "Stop").
    ui.set_prop(bar.label, "text", "● microphone on   " + to_text(tenths / 10.0) + " s").
    ui.set_prop(bar.label, "color", "#ff4455").
    ui.set_prop(bar.meter, "value", Math.min(Recorder.level(), 1.0)).
  else if Conversion.expect_text(ui.get_prop(bar.button, "text")) == "Stop" then
    ui.set_prop(bar.button, "text", "Record").
    ui.set_prop(bar.label, "text", "microphone off").
    ui.set_prop(bar.label, "color", "#888888").
    ui.set_prop(bar.meter, "value", 0.0).
  end
end
