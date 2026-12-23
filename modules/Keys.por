# Keys: single key presses in the terminal, without waiting for enter.

native keys_wait(seconds as Num) as Text.
native keys_close() as Void.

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
