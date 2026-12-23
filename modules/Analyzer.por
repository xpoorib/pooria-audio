# Analyzer: loudness, frequencies, pitch and waveforms, as numbers to draw or
# as text and SVG. Live functions look at a track; use `Track.main()` for
# everything that is heard. Other tracks are watched from the first call on.

use Clip.
use Collections.
use Files.
use Math.
use Strings.
use Track.

native analyze_fft(samples as List[Num]) as List[Num].
native analyze_bands(source as Int, bands as Int) as List[Num].
native analyze_clip_bands(clip as Int, at as Num, bands as Int) as List[Num].
native analyze_wave(source as Int, points as Int) as List[Num].
native analyze_peaks(clip as Int, columns as Int) as List[Num].
native analyze_pitch(source as Int) as Num.
native analyze_clip_pitch(clip as Int, at as Num) as Num.

# How loud the frequencies of a track are right now, from 40 Hz to 16 kHz in
# steps that sound equal: 0.0 is -70 dB or less, 1.0 full scale.
function spectrum(track as Track, bands as Int) as List[Num]
  return analyze_bands(track.id, bands).
end

# The same for the open microphone.
function microphone_spectrum(bands as Int) as List[Num]
  return analyze_bands(-1, bands).
end

# The same for a clip, `at` seconds into it.
function clip_spectrum(clip as Clip, at as Num, bands as Int) as List[Num]
  return analyze_clip_bands(clip.id, at, bands).
end

# The frequency in the middle of a band of `spectrum`.
function band_hz(band as Int, bands as Int) as Num
  let place as Num be band.
  let count as Num be bands.
  return 40.0 * Math.pow(400.0, (place + 0.5) / count).
end

# The newest samples of a track, for drawing its wave. They start where the
# wave rises through zero, which keeps the picture still.
function wave(track as Track, points as Int) as List[Num]
  return analyze_wave(track.id, points).
end

function microphone_wave(points as Int) as List[Num]
  return analyze_wave(-1, points).
end

# The pitch of a single voice or instrument in Hz; 0.0 when there is none.
function pitch(track as Track) as Num
  return analyze_pitch(track.id).
end

function microphone_pitch() as Num
  return analyze_pitch(-1).
end

function clip_pitch(clip as Clip, at as Num) as Num
  return analyze_clip_pitch(clip.id, at).
end

# The Fourier transform of up to about a million samples, filled up to a power
# of two. Value `i` of the result is the amplitude at
# `i * rate / (2 * (len(result) - 1))` Hz; a sine of amplitude 1.0 reads 1.0.
# The samples are faded at both ends first (a Hann window), so a tone also
# shows in the values right next to its own.
function fft(samples as List[Num]) as List[Num]
  return analyze_fft(samples).
end

# The name of the nearest note: 440.0 is "A4". "" for 0.0.
function note_name(hz as Num) as Text
  if hz <= 0.0 then
    return "".
  end
  let number as Int be Math.round(69.0 + 12.0 * Math.log(hz / 440.0) / Math.log(2.0)).
  if number < 12 then
    return "".
  end
  let names as List[Text] be ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"].
  return names[number % 12] + to_text(number / 12 - 1).
end

# The lowest and highest sample of each of `columns` equal parts of a clip, in
# turn: what a waveform display draws.
function waveform(clip as Clip, columns as Int) as List[Num]
  return analyze_peaks(clip.id, columns).
end

# How high the clip reaches in each of `columns` equal parts, 0.0 to 1.0; for
# a small picture: `Analyzer.bars(Analyzer.outline(clip, 40))`.
function outline(clip as Clip, columns as Int) as List[Num]
  let peaks as List[Num] be waveform(clip, columns).
  let tops as List[Num] be [].
  let i as Int be 0.
  while i < columns do
    Collections.push(tops, Math.max(peaks[2 * i + 1], 0.0 - peaks[2 * i])).
    set i to i + 1.
  end
  return tops.
end

# One line of blocks for values of 0.0 to 1.0, for example a spectrum.
function bars(values as List[Num]) as Text
  let blocks as List[Any] be [" ", "▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"].
  let line as List[Any] be [].
  for v in values do
    Collections.push(line, blocks[Math.round(Math.clamp(v, 0.0, 1.0) * 8.0)]).
  end
  return Strings.join(line, "").
end

function rounded(x as Num) as Num
  let tenths as Num be Math.round(x * 10.0).
  return tenths / 10.0.
end

# Writes the waveform of a clip as an SVG picture.
function save_svg(clip as Clip, path as Text, width as Int, height as Int) as Void
  let peaks as List[Num] be waveform(clip, width).
  let full as Num be height.
  let middle as Num be full / 2.0.
  let parts as List[Any] be ["<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 " + to_text(width) + " " + to_text(height) + "\"><path stroke=\"#2563eb\" d=\""].
  let i as Int be 0.
  while i < width do
    let top as Num be middle - peaks[2 * i + 1] * middle.
    let bottom as Num be Math.max(middle - peaks[2 * i] * middle, top + 1.0).
    Collections.push(parts, "M" + to_text(i) + ".5 " + to_text(rounded(top)) + "V" + to_text(rounded(bottom))).
    set i to i + 1.
  end
  Collections.push(parts, "\"/></svg>\n").
  Files.write(path, Strings.join(parts, "")).
end
