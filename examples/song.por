# Offline processing: a multitrack mix written to a file, without a sound
# card and much faster than it plays.
#   pooria-audio run examples/song.por [song.wav]
use Analyzer.
use Clip.
use Conversion.
use Playback.
use Studio.
use Track.
use "tune.por".

let args be Studio.arguments().
let path as Text be "song.wav".
if len(args) > 0 then
  set path to args[0].
end

Studio.render(path).
Track.effect(Track.main(), "compressor", {"threshold": -14, "ratio": 2, "makeup": 3}).
Track.effect(Track.main(), "eq", {"low": 1.5, "high": 2}).
Track.effect(Track.main(), "limiter", {"ceiling": -1}).
Studio.wait(tune.play()).
Studio.finish(4.0).

let song be Clip.load(path).
print("wrote " + path + ": " + to_text(Clip.length(song)) + " seconds, highest sample " + to_text(Clip.peak(song))).
print(Analyzer.bars(Analyzer.outline(song, 60))).
