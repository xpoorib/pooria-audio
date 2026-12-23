# Keys: single key presses in the terminal, without waiting for enter, and one
# line of text that is replaced instead of added.

native keys_wait(seconds as Num) as Text.
native keys_close() as Void.
native keys_status(line as Text) as Void.

# Waits at most this long for a key. Returns the character, or one of "up",
# "down", "left", "right", "enter", "space", "tab", "backspace" and "escape";
# "" when nothing was pressed and "end" when there will be no more input. A
# terminal does not tell when a key is let go.
function wait(seconds as Num) as Text
  return keys_wait(seconds).
end

# Gives the terminal back to normal typing. Also happens at the end.
function close() as Void
  keys_close().
end

# Shows one line that the next call replaces; "" clears it. Does nothing when
# there is no terminal. While the microphone is open, the recording line stays
# visible in front of it.
function status(line as Text) as Void
  keys_status(line).
end
