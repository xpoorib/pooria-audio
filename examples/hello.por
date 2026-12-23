# The smallest useful program: a drum, a tone and a chord.
use Clip.
use Studio.
use Synth.

Clip.play(Clip.drum("kick")).
Studio.wait(0.5).

Clip.play(Clip.tone("sine", 440.0, 0.4)).
Studio.wait(0.6).

let piano be Synth.new("pluck").
Synth.chord(piano, ["C4", "E4", "G4"], 1.0).
Studio.wait(2.0).
