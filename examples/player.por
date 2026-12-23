# A music player for the terminal.
#   pooria-audio run examples/player.por song.mp3 other.flac
# Plays WAV, FLAC, MP3 and Ogg Vorbis; without files it plays a short tune.
use Analyzer.
use Keys.
use Math.
use Playback.
use Strings.
use Studio.
use Track.
use "tune.por".

function clock(seconds as Num) as Text
  let whole as Int be Math.floor(seconds).
  let rest as Text be to_text(whole % 60).
  if Strings.length(rest) < 2 then
    set rest to "0" + rest.
  end
  return to_text(whole / 60) + ":" + rest.
end

# Plays one file; returns how many files to move on, or 0 to quit.
function listen(path as Text, number as Int, count as Int) as Int
  let song be Playback.stream(path).
  let volume as Num be 1.0.
  print(to_text(number + 1) + "/" + to_text(count) + "  " + path).
  while Playback.is_playing(song) do
    let mark as Text be "▶ ".
    if Playback.is_paused(song) then
      set mark to "‖ ".
    end
    let at be Playback.position(song).
    Keys.status(mark + clock(at) + " / " + clock(Playback.length(song)) + "  " + Analyzer.bars(Analyzer.spectrum(Track.main(), 32)) + "  volume " + to_text(Math.round(volume * 100.0)) + "%").
    let key be Keys.wait(0.05).
    if key == "space" then
      if Playback.is_paused(song) then
        Playback.resume(song).
      else
        Playback.pause(song).
      end
    else if key == "right" then
      Playback.seek(song, at + 5.0).
    else if key == "left" then
      Playback.seek(song, at - 5.0).
    else if key == "up" or key == "down" then
      if key == "up" then
        set volume to Math.min(volume + 0.05, 1.5).
      else
        set volume to Math.max(volume - 0.05, 0.0).
      end
      Playback.volume(song, volume).
    else if key == "n" or key == "p" or key == "q" then
      Playback.fade_out(song, 0.15).
      Studio.wait(0.15).
      if key == "q" then
        return 0.
      end
      if key == "p" then
        return -1.
      end
      return 1.
    else if key == "end" then
      Studio.wait_all().
    end
  end
  return 1.
end

let files be Studio.arguments().
if len(files) == 0 then
  print("no files given, so here is a tune (see the comment in this file)").
  Studio.wait(tune.play()).
else
  print("space pause   left/right seek   up/down volume   n next   p previous   q quit").
  let i as Int be 0.
  while i >= 0 and i < len(files) do
    let step as Int be 1.
    attempt
      set step to listen(files[i], i, len(files)).
    rescue problem as Error
      print("skipped: " + problem.message).
    end
    if step == 0 then
      break.
    end
    set i to i + step.
    if i < 0 then
      set i to 0.
    end
  end
  Keys.status("").
end
