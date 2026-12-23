# A rhythm game: press D, F, J or K when a note reaches the line.
#   integrations/build.py game
#   ./pooria-game-audio run integrations/game/rhythm.por
# POORIA Game draws and reads the keys, POORIA Audio plays. Positions come from
# `Beat.now`, the clock of the music, so picture and sound cannot drift apart.
use Analyzer.
use Beat.
use Clip.
use Collections.
use Color.
use Draw.
use Game.
use Input.
use Math.
use Playback.
use Strings.
use Studio.
use Synth.
use Track.

type Note { beat as Num, lane as Int, done as Bool }

fix KEYS be ["d", "f", "j", "k"].
fix COLORS be [Color.rgb(255, 99, 132), Color.rgb(255, 205, 86), Color.rgb(75, 192, 192), Color.rgb(100, 149, 237)].
fix LINE be 380.0.
fix SPEED be 150.0.
fix BARS be 8.

let music be Track.new().
Track.effect(music, "compressor", { "threshold": -14, "ratio": 2 }).
let lead be Synth.new_on(music, "pluck").
let kick be Clip.drum("kick").
let snare be Clip.drum("snare").
let hit be Clip.gain(Clip.drum("rim"), 0.6).
let miss be Clip.gain(Clip.tone("saw", 90.0, 0.12), 0.4).

let chart be ["d...f...j...k...", "d.f.j.k.k.j.f.d.", "d...j...f...k...", "k.j.f.d.d.f.j.k."].
let notes as List[Note] be [].
let points be 0.
let flash be [0.0, 0.0, 0.0, 0.0].

Game.open("Rhythm", 480, 440).
Studio.open().
# one bar of silence first, so that the first notes can be seen coming
let tempo be Beat.starting(112.0, Studio.now() + 60.0 / 112.0 * 4.0).

function place_music() as Void
  let bar as Int be 0.
  while bar < BARS do
    let first as Num be bar * 4.
    Beat.pattern(kick, music, tempo, first, 1.0, "X.x.").
    Beat.pattern(snare, music, tempo, first, 1.0, ".x.x").
    let step as Int be 0.
    for c in chart[bar % len(chart)] do
      let lane as Int be Collections.index_of(KEYS, c).
      if lane >= 0 then
        let beat as Num be step.
        Collections.push(notes, Note { beat: first + beat * 0.25, lane: lane, done: false }).
        Synth.play_at(lead, Synth.note(["A3", "C4", "E4", "G4"][lane]), 0.5, Beat.at(tempo, first + beat * 0.25), 0.25).
      end
      set step to step + 1.
    end
    set bar to bar + 1.
  end
end
place_music().

function update(seconds as Num) as Void
  let now as Num be Beat.now(tempo).
  let lane as Int be 0.
  while lane < 4 do
    set flash[lane] to Math.max(flash[lane] - seconds * 4.0, 0.0).
    if Input.pressed(KEYS[lane]) then
      set flash[lane] to 1.0.
      let good as Bool be false.
      for n in notes do
        if not n.done and n.lane == lane and Math.abs(n.beat - now) < 0.3 and not good then
          set n.done to true.
          set good to true.
          set points to points + 100 - Math.round(Math.abs(n.beat - now) * 200.0).
        end
      end
      if good then
        Clip.play(hit).
      else
        Clip.play(miss).
      end
    end
    set lane to lane + 1.
  end
  if Input.pressed("escape") or now > 35.0 then
    Game.quit().
  end
end

function draw() as Void
  Draw.clear(Color.rgb(18, 18, 28)).
  let now as Num be Beat.now(tempo).
  let bars be Analyzer.spectrum(Track.main(), 24).
  let i as Int be 0.
  while i < 24 do
    let x as Num be i * 20.
    Draw.rect(x, 440.0 - bars[i] * 300.0, 18.0, bars[i] * 300.0, Color.rgba(90, 90, 160, 70)).
    set i to i + 1.
  end
  let lane as Int be 0.
  while lane < 4 do
    let x as Num be 90 + lane * 80.
    Draw.rect_round(x, LINE, 60.0, 14.0, 7.0, Color.fade(COLORS[lane], 0.35 + 0.65 * flash[lane])).
    Draw.text_center(Strings.upper(KEYS[lane]), x + 30.0, LINE + 22.0, 20.0, COLORS[lane]).
    set lane to lane + 1.
  end
  for n in notes do
    let y as Num be LINE - (n.beat - now) * SPEED.
    if not n.done and y > -20.0 and y < 440.0 then
      let x as Num be 90 + n.lane * 80.
      Draw.rect_round(x, y, 60.0, 14.0, 7.0, COLORS[n.lane]).
    end
  end
  Draw.text(to_text(points), 14.0, 10.0, 28.0, Color.rgb(240, 240, 250)).
end

Game.run(update, draw).
print("points: " + to_text(points)).
