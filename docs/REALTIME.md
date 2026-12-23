# Real time and speed

A sound card asks for the next few milliseconds of sound at fixed moments. An answer that comes too
late is heard as a crackle. So the part that answers only does arithmetic.

## How it is built

| Thread | Does | Never does |
| --- | --- | --- |
| program | runs POORIA code; owns all memory; sends commands | touch what the sound thread is using |
| sound | mixes, runs effects and synths | allocate, free, lock, read files, print, run POORIA code |
| files | reads ahead for streams, writes recordings, shows the microphone line | |
| MIDI | reads ports every millisecond and plays synths | |

They talk through queues without locks. A sound that has ended goes back to the program, which frees
it. Because POORIA code never runs in the sound thread, a slow program delays what it does next, not
what is already playing. Notes and patterns are handed over in advance and start on the exact sample.

This is tested, not only intended: `tests/native/rt_test.c` replaces `malloc`, `free` and the lock
function and fails when the mixer calls one of them, and ThreadSanitizer runs over the same code.

If an effect ever produces an invalid number, it is reset and the event is counted. A limiter at the end
keeps the output from clipping.

## Latency

The output buffer is 60 ms long by default, which is safe on a busy computer. For playing live, make it
shorter: `--latency 15` or `Studio.open_with("", 15.0, 0)`. How short it can be depends on the computer
and its audio system. When it crackles, look at `Studio.stats()`:

| | |
| --- | --- |
| `late` rises | the latency is too short, or the computer too busy |
| `underruns` rises | files cannot be read fast enough |
| `load_max` near 1.0 | too many sounds or effects at once |
| `limited` rises | the mix is too loud; turn tracks down |

Notes from a MIDI keyboard go straight to the synth. What a program plays after a key press also waits
for the program, so keep its loop short.

## Limits

Nothing can grow while sound is playing, so there are fixed numbers: 512 sounds playing or waiting to
start, 64 tracks with 8 effects and 4 sends each, 32 synths with 16 notes each, and 8192 notes scheduled
ahead. A sound can be played up to 16 times faster than normal. Reaching a limit raises an error.

## Benchmarks

`make bench` renders blocks as a sound card would ask for them. "load" is the share of one processor core;
at 1%, a hundred of the same would be the limit. 99.9% of the blocks were faster than "slowest"; "worst"
is the slowest of all, including interruptions by other programs. Measured on a shared virtual machine (Intel
Xeon, 2.6 GHz), where such interruptions are common:

| what                                 | load, each | slowest     | worst       |
|---|---:|---:|---:|
| nothing playing                      |    0.040% |     28.7 us |     48.4 us |
| sound (64 at once)                   |    0.012% |    132.6 us |   3320.6 us |
| sound at another rate (64)           |    0.134% |    636.0 us |   3484.2 us |
| sound placed in space (64)           |    0.054% |    413.8 us |   4107.0 us |
| track (32)                           |    0.019% |     92.5 us |    117.8 us |
| synthesizer, one note                |    0.024% |     25.1 us |    113.5 us |
| synthesizer note (16)                |    0.023% |     70.6 us |    193.4 us |
|   with a moving filter (16)          |    0.040% |     91.3 us |    136.5 us |
|   with two oscillators (16)          |    0.028% |     99.6 us |   2944.7 us |
| effect: eq                           |    0.107% |     29.8 us |    132.5 us |
| effect: band                         |    0.044% |     27.3 us |     28.1 us |
| effect: graphic                      |    0.327% |     54.5 us |     66.0 us |
| effect: lowpass                      |    0.043% |     26.6 us |     31.1 us |
| effect: highpass                     |    0.044% |     26.1 us |     34.1 us |
| effect: bandpass                     |    0.046% |     29.0 us |     36.3 us |
| effect: notch                        |    0.044% |     27.1 us |     31.8 us |
| effect: reverb                       |    0.148% |     38.6 us |     41.8 us |
| effect: delay                        |    0.098% |     41.5 us |     71.8 us |
| effect: chorus                       |    0.279% |     79.4 us |     95.4 us |
| effect: distortion                   |    0.171% |     41.4 us |     70.8 us |
| effect: compressor                   |    0.103% |     36.7 us |    135.2 us |
| effect: limiter                      |    0.026% |     21.3 us |     31.2 us |

pitch detection: 1.90 ms per call (220.0 Hz)
resampling a clip: 749 times faster than it plays
