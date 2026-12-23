# A bee flies around your head once. Use headphones.
use Clip.
use Math.
use Playback.
use Studio.
use Track.

let buzz be Clip.effect(Clip.tone("saw", 190.0, 1.0), "lowpass", {"hz": 2500}, 0.0).
let bee be Clip.loop(buzz, Track.main()).
Playback.volume(bee, 0.5).

let angle as Num be 0.0.
while angle < 2.0 * Math.PI do
  # x is right, z is behind; it starts in front and comes closer at the back
  let distance as Num be 2.0 + Math.cos(angle).
  Playback.place(bee, Math.sin(angle) * distance, 0.2, 0.0 - Math.cos(angle) * distance, 1.0).
  Playback.pitch(bee, 1.0 + 0.04 * Math.sin(angle * 9.0)).
  Studio.wait(0.02).
  set angle to angle + 0.025.
end
Playback.fade_out(bee, 0.5).
Studio.wait_all().
