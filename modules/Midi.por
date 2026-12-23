# Midi: keyboards, controllers and other instruments.
#
# Port names: "" is the first port, part of a name is enough, and "loopback"
# connects outputs to inputs inside the program. On Linux and macOS,
# "virtual:Name" makes a port that other programs can connect to.

use Collections.
use Math.
use Synth.

type MidiInput { id as Int }
type MidiOutput { id as Int }
# kind: "note_on", "note_off", "control", "program", "bend", "pressure" or
# "system". For notes, `number` is the key and `value` the velocity; for
# controls, the controller and its value; for "bend", `value` is -1.0 to 1.0.
type MidiEvent { kind as Text, channel as Int, number as Int, value as Num, age as Num }

native midi_ports(input as Bool) as List[Text].
native midi_open(name as Text, input as Bool) as Int.
native midi_close(port as Int) as Void.
native midi_send(port as Int, status as Int, first as Int, second as Int, delay as Num) as Void.
native midi_read(port as Int) as List[Num].
native midi_route(port as Int, synth as Int, channel as Int) as Void.

function inputs() as List[Text]
  return midi_ports(true).
end

function outputs() as List[Text]
  return midi_ports(false).
end

function open_input(name as Text) as MidiInput
  return MidiInput { id: midi_open(name, true) }.
end

function open_output(name as Text) as MidiOutput
  return MidiOutput { id: midi_open(name, false) }.
end

function close_input(port as MidiInput) as Void
  midi_close(port.id).
end

function close_output(port as MidiOutput) as Void
  midi_close(port.id).
end

# Lets a synth be played from this input, within milliseconds and also while
# the program does something else. Listens to every channel.
function play(port as MidiInput, synth as Synth) as Void
  midi_route(port.id, synth.id, 0).
end

# The same for one channel from 1 to 16.
function play_channel(port as MidiInput, synth as Synth, channel as Int) as Void
  midi_route(port.id, synth.id, channel).
end

# Ends `Midi.play`.
function stop(port as MidiInput) as Void
  midi_route(port.id, 0, 0).
end

# What arrived since the last call. `age` says how many seconds ago.
function read(port as MidiInput) as List[MidiEvent]
  let raw as List[Num] be midi_read(port.id).
  let events as List[MidiEvent] be [].
  let i as Int be 0.
  while i < len(raw) do
    let status as Int be Math.round(raw[i]).
    let group as Int be status / 16.
    let kind as Text be "system".
    let number as Int be Math.round(raw[i + 1]).
    let value as Num be raw[i + 2].
    if group == 9 and value > 0.0 then
      set kind to "note_on".
    else if group == 8 or group == 9 then
      set kind to "note_off".
    else if group == 11 then
      set kind to "control".
    else if group == 12 then
      set kind to "program".
    else if group == 14 then
      set kind to "bend".
      set value to (raw[i + 1] + 128.0 * value - 8192.0) / 8192.0.
    else if group == 10 or group == 13 then
      set kind to "pressure".
    end
    Collections.push(events, MidiEvent { kind: kind, channel: status - group * 16 + 1, number: number, value: value, age: raw[i + 3] }).
    set i to i + 4.
  end
  return events.
end

function send(port as MidiOutput, command as Int, channel as Int, first as Int, second as Int, delay as Num) as Void
  if channel < 1 or channel > 16 then
    raise "a MIDI channel must be 1 to 16".
  end
  midi_send(port.id, command + channel - 1, first, second, delay).
end

# Channels are 1 to 16, keys 0 to 127 (60 is C4), velocities 1 to 127.
function note_on(port as MidiOutput, channel as Int, key as Int, velocity as Int) as Void
  send(port, 144, channel, key, velocity, 0.0).
end

function note_off(port as MidiOutput, channel as Int, key as Int) as Void
  send(port, 128, channel, key, 0, 0.0).
end

# A note that ends by itself after this many seconds.
function note(port as MidiOutput, channel as Int, key as Int, velocity as Int, seconds as Num) as Void
  send(port, 144, channel, key, velocity, 0.0).
  send(port, 128, channel, key, 0, seconds).
end

# A controller such as 1 (modulation), 7 (volume), 10 (pan) or 64 (pedal).
function control(port as MidiOutput, channel as Int, controller as Int, value as Int) as Void
  send(port, 176, channel, controller, value, 0.0).
end

# Chooses an instrument, 0 to 127.
function program(port as MidiOutput, channel as Int, number as Int) as Void
  send(port, 192, channel, number, 0, 0.0).
end
