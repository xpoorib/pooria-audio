#!/usr/bin/env python3
"""End-to-end tests of the pooria-audio program, without sound hardware:
rendered files are measured here, and real-time parts use the "null" device,
which has a sound card's timing. Usage: tests/run.py [program] [group or -k name]
"""
import array
import http.server
import json
import math
import os
import pathlib
import re
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import wave

ROOT = pathlib.Path(__file__).resolve().parent.parent
WINDOWS = os.name == "nt"
BIN = str((ROOT / ("pooria-audio.exe" if WINDOWS else "pooria-audio")).resolve())
if len(sys.argv) > 1 and os.path.isfile(sys.argv[1]):
    BIN = os.path.abspath(sys.argv.pop(1))
EXAMPLES = ROOT / "examples"


def tone(path, hz, seconds, rate=48000, channels=1, amplitude=0.5):
    with wave.open(str(path), "wb") as w:
        w.setparams((channels, 2, rate, 0, "NONE", ""))
        data = array.array("h")
        for i in range(int(rate * seconds)):
            data.extend([int(32767 * amplitude * math.sin(2 * math.pi * hz * i / rate))] * channels)
        if sys.byteorder == "big":
            data.byteswap()
        w.writeframes(data.tobytes())


def read(path):
    with wave.open(str(path), "rb") as w:
        assert w.getsampwidth() == 2
        data = array.array("h", w.readframes(w.getnframes()))
        n = w.getnchannels()
        return w.getframerate(), [[x / 32768 for x in data[c::n]] for c in range(n)]


def level(x):
    return math.sqrt(sum(v * v for v in x) / max(len(x), 1))


class Case(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory(prefix="pau-", ignore_cleanup_errors=True)
        self.tmp = pathlib.Path(self.dir.name)
        self.addCleanup(self.dir.cleanup)

    def run_audio(self, *args, code=0, keys="", timeout=120, env=None, session=False):
        full = {k: v for k, v in os.environ.items() if k != "POORIA_AUDIO_ALLOW"}
        full.update(PAU_TMP=str(self.tmp).replace("\\", "/"), **(env or {}))
        r = subprocess.run([BIN, *map(str, args)], input=keys.encode(), capture_output=True, timeout=timeout,
                           cwd=self.tmp, env=full, start_new_session=session)
        out, err = r.stdout.decode("utf-8").replace("\r\n", "\n"), r.stderr.decode("utf-8").replace("\r\n", "\n")
        self.assertEqual(r.returncode, code, f"{args}\n{out}\n{err}")
        return out, err

    def program(self, text, name="main.por"):
        (self.tmp / name).write_text(text, encoding="utf-8")
        return self.tmp / name


class Units(Case):
    def test_clip(self):
        self.assertIn("clip_test: ok", self.run_audio("run", ROOT / "tests/unit/clip_test.por")[0])

    def test_mix(self):
        self.assertIn("mix_test: ok", self.run_audio("--backend", "null", "run", ROOT / "tests/unit/mix_test.por")[0])

    def test_live(self):
        tone(self.tmp / "voice.wav", 440, 10)
        # timing on a busy shared machine is not exact: one retry
        for attempt in range(2):
            try:
                out, err = self.run_audio("--backend", "null", "--allow", "microphone", "--mic-file", "voice.wav",
                                          "run", ROOT / "tests/unit/live_test.por")
                break
            except AssertionError:
                if attempt:
                    raise
        self.assertIn("live_test: ok", out)
        self.assertIn("[microphone] on", err)
        self.assertIn("[microphone] off", err)


class CommandLine(Case):
    def test_help_version_and_mistakes(self):
        version = (ROOT / "VERSION").read_text().strip()
        self.assertIn(version, self.run_audio("--version")[0])
        self.assertIn("--render", self.run_audio("--help")[0])
        self.assertIn("unknown option", self.run_audio("--loud", "run", "x.por", code=2)[1])
        self.assertIn("needs a number", self.run_audio("--latency", "soon", "devices", code=2)[1])
        self.assertIn("unknown permission", self.run_audio("--allow", "camera", "devices", code=2)[1])
        self.assertIn("does not exist here", self.run_audio("--backend", "gramophone", "devices", code=2)[1])

    def test_devices(self):
        out, _ = self.run_audio("--backend", "null", "devices")
        self.assertIn("outputs\n", out)
        self.assertIn("inputs\n", out)
        self.assertIn("MIDI ports", out)

    def test_play(self):
        tone(self.tmp / "short.wav", 440, 0.3, rate=22050, channels=2)
        began = time.monotonic()
        self.run_audio("--backend", "null", "play", "short.wav")
        self.assertGreater(time.monotonic() - began, 0.3)
        self.assertIn("nothing.wav", self.run_audio("--backend", "null", "play", "nothing.wav", code=2)[1])

    def test_language_tools(self):
        self.program("function double(x as Int) as Int\n  return x * 2.\nend\nif double(2) != 4 then\n  raise \"no\".\nend\n", "a_test.por")
        self.run_audio("test", ".")
        self.run_audio("check", "a_test.por")

    def test_render_stops_after_seconds(self):
        p = self.program('use Clip.\nuse Studio.\nuse Track.\nClip.loop(Clip.tone("sine", 440.0, 0.5), Track.main()).\nStudio.wait_all().\n')
        self.run_audio("--render", "out.wav", "--seconds", "1.5", "run", p)
        rate, sides = read(self.tmp / "out.wav")
        self.assertAlmostEqual(len(sides[0]) / rate, 1.5, delta=0.02)

    def test_no_sound_card(self):
        """Without a device, the first sound explains what is wrong."""
        if sys.platform != "linux" or os.path.exists("/dev/snd"):
            self.skipTest("this machine may have a sound card")
        p = self.program('use Clip.\nattempt\n  Clip.play(Clip.drum("kick")).\nrescue e as Error\n  print(e.kind).\nend\n')
        self.assertEqual(self.run_audio("run", p)[0], "device\n")


RECORD = 'use Recorder.\nuse Studio.\nattempt\n  Recorder.open().\n  Recorder.start("take.wav").\n  Studio.wait(0.3).\n  print(Recorder.stop()).\nrescue e as Error\n  print(e.kind + ": " + e.message).\nend\n'


class Microphone(Case):
    def setUp(self):
        super().setUp()
        tone(self.tmp / "voice.wav", 440, 2)
        self.file = self.program(RECORD)
        self.options = ["--backend", "null", "--mic-file", "voice.wav"]

    def test_needs_permission(self):
        out, err = self.run_audio(*self.options, "--no-prompt", "run", self.file)
        self.assertIn("permission: the microphone needs permission", out)
        self.assertFalse((self.tmp / "take.wav").exists())
        self.assertNotIn("[microphone] on", err)

    def test_denial_wins(self):
        for order in (["--allow", "microphone", "--deny", "microphone"], ["--deny", "microphone", "--allow", "microphone"]):
            out, _ = self.run_audio(*self.options, *order, "run", self.file, env={"POORIA_AUDIO_ALLOW": "microphone"})
            self.assertIn("permission: the microphone was not allowed", out)

    def test_allowed(self):
        for extra, env in ((["--allow", "microphone"], {}), ([], {"POORIA_AUDIO_ALLOW": "microphone"})):
            out, err = self.run_audio(*self.options, *extra, "run", self.file, env=env)
            self.assertEqual(out, "take.wav\n")
            self.assertRegex(err, r"(?s)\[microphone\] on.*recording to take.wav.*stopped.*\[microphone\] off")

    def test_a_program_cannot_allow_itself(self):
        text = 'native fs_env_set(name as Text, value as Text) as Void.\nfs_env_set("POORIA_AUDIO_ALLOW", "microphone").\nprint("set").\n' + RECORD
        out, _ = self.run_audio(*self.options, "--no-prompt", "run", self.program(text, "sneaky.por"))
        self.assertIn("set\npermission: ", out)

    def terminal(self, answer, program=None, wait_for=b"[y/N]"):
        """Runs in a real terminal and types `answer` when asked."""
        import pty
        import select
        pid, fd = pty.fork()
        if pid == 0:
            os.chdir(self.tmp)
            os.environ.pop("POORIA_AUDIO_ALLOW", None)
            os.execv(BIN, [BIN, *self.options, "run", str(program or self.file)])
        seen, end, sent = b"", time.monotonic() + 30, 0
        try:
            while time.monotonic() < end:
                if select.select([fd], [], [], 0.2)[0]:
                    try:
                        part = os.read(fd, 65536)
                    except OSError:
                        break
                    if not part:
                        break
                    seen += part
                for mark, keys in answer[sent:sent + 1]:
                    if mark in seen:
                        time.sleep(0.3)
                        os.write(fd, keys)
                        sent += 1
        finally:
            os.close(fd)
            os.waitpid(pid, 0)
        return seen.decode("utf-8", "replace")

    @unittest.skipIf(WINDOWS, "needs a pseudo terminal")
    def test_asks_in_the_terminal(self):
        seen = self.terminal([(b"[y/N]", b"n\n")])
        self.assertIn("wants to use the microphone", seen)
        self.assertIn("permission: the microphone was not allowed", seen)
        seen = self.terminal([(b"[y/N]", b"y\n")])
        self.assertIn("take.wav", seen)
        self.assertIn("REC", seen)

    @unittest.skipIf(WINDOWS, "needs a pseudo terminal")
    def test_session_controls(self):
        p = self.program('use Recorder.\nprint("saved " + Recorder.session("talk.wav")).\n', "talk.por")
        seen = self.terminal([(b"[y/N]", b"y\n"), (b"REC", b" "), (b"PAUSED", b"\r")], p)
        self.assertIn("space = pause", seen)
        self.assertIn("saved talk.wav", seen)
        self.assertTrue((self.tmp / "talk.wav").exists())

    @unittest.skipIf(WINDOWS, "needs POSIX signals")
    def test_interrupt_keeps_the_recording(self):
        import signal
        p = self.program('use Recorder.\nuse Studio.\nRecorder.open().\nRecorder.start("cut.wav").\nprint("go").\nStudio.wait(30.0).\n', "cut.por")
        with subprocess.Popen([BIN, *self.options, "--allow", "microphone", "run", str(p)], cwd=self.tmp, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as r:
            time.sleep(1)
            r.send_signal(signal.SIGINT)
            r.communicate(timeout=20)
            self.assertEqual(r.returncode, 130)
        rate, sides = read(self.tmp / "cut.wav")
        self.assertGreater(len(sides[0]) / rate, 0.3)

    @unittest.skipIf(WINDOWS, "needs POSIX signals")
    def test_interrupt_ends_a_program_that_never_waits(self):
        import signal
        p = self.program('use Recorder.\nRecorder.open().\nRecorder.start("busy.wav").\nlet n as Int be 0.\nwhile true do\n  set n to 1 - n.\nend\n', "busy.por")
        with subprocess.Popen([BIN, *self.options, "--allow", "microphone", "run", str(p)], cwd=self.tmp, stdout=subprocess.PIPE, stderr=subprocess.PIPE) as r:
            time.sleep(1)
            r.send_signal(signal.SIGINT)
            r.communicate(timeout=20)
            self.assertEqual(r.returncode, 130)
        rate, sides = read(self.tmp / "busy.wav")
        self.assertGreater(len(sides[0]) / rate, 0.3)


class Documentation(Case):
    def test_programs_in_the_docs_compile(self):
        count = 0
        for f in [ROOT / "README.md", *sorted((ROOT / "docs").glob("*.md"))]:
            for language, block in re.findall(r"^```(\w*)\n(.*?)^```$", f.read_text(encoding="utf-8"), re.S | re.M):
                if language:
                    continue
                if "use Recorder" not in block and "Recorder." in block:
                    block = "use Recorder.\n" + block
                self.run_audio("check", self.program(block, f"doc{count}.por"))
                count += 1
        self.assertGreater(count, 5)


class Examples(Case):
    def render(self, name, *args, keys="", loud=0.01):
        out, _ = self.run_audio("--render", "out.wav", "run", EXAMPLES / f"{name}.por", *args, keys=keys)
        rate, sides = read(self.tmp / "out.wav")
        self.assertGreater(level(sides[0]), loud)
        self.assertLessEqual(max(map(abs, sides[0] + sides[1])), 1.0)
        return out, len(sides[0]) / rate, rate, sides

    def test_hello(self):
        self.assertGreater(self.render("hello")[1], 2)

    def test_player(self):
        tone(self.tmp / "a.wav", 440, 0.5)
        tone(self.tmp / "b.wav", 660, 0.5, rate=44100, channels=2)
        out, length, _, _ = self.render("player", "a.wav", "missing.wav", "b.wav")
        self.assertIn("1/3  a.wav", out)
        self.assertIn("skipped: cannot read audio file 'missing.wav'", out)
        self.assertGreater(length, 1.0)

    def test_player_without_files(self):
        self.assertGreater(self.render("player")[1], 8)

    def test_synthesizer(self):
        self.render("synthesizer", keys="asdf5ghxcadgq")

    def test_drum_machine(self):
        self.assertAlmostEqual(self.render("drum_machine", 4)[1], 4 * 4 * 60 / 118, delta=1.5)

    def test_visualizer(self):
        out, _, _, _ = self.render("visualizer")
        self.assertIn("▅", out)

    def test_spatial(self):
        _, _, rate, (left, right) = self.render("spatial")
        turn = 2 * math.pi / 0.025 * 0.02
        near = lambda x, part: level(x[int((part * turn - 0.1) * rate):int((part * turn + 0.1) * rate)])
        self.assertGreater(near(right, 0.25), 1.5 * near(left, 0.25))
        self.assertGreater(near(left, 0.75), 1.5 * near(right, 0.75))

    def test_song(self):
        out, _ = self.run_audio("run", EXAMPLES / "song.por", "song.wav")
        self.assertIn("wrote song.wav", out)
        _, sides = read(self.tmp / "song.wav")
        self.assertLess(max(map(abs, sides[0])), 0.9)

    def test_voice_recorder(self):
        tone(self.tmp / "voice.wav", 200, 3, amplitude=0.2)
        out, _ = self.run_audio("--backend", "null", "--allow", "microphone", "--mic-file", "voice.wav",
                                "run", EXAMPLES / "voice_recorder.por", "note.wav", "1")
        self.assertIn("saved note-clean.wav", out)
        self.assertGreater(level(read(self.tmp / "note-clean.wav")[1][0]), 2 * level(read(self.tmp / "note.wav")[1][0]))
        self.assertTrue((self.tmp / "note.svg").read_text().startswith("<svg"))


class Model(http.server.BaseHTTPRequestHandler):
    """Stands in for a language model with an OpenAI-compatible interface."""

    seen = []

    def log_message(self, *args):
        pass

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        Model.seen.append(body["messages"])
        wish = body["messages"][-1]["content"]
        text = "too quiet" if "Measurements" in wish else "Sure! Here is a tune" if "chatty" in wish else "A4 C5 - E5+A5 . A4\n"
        reply = json.dumps({"choices": [{"message": {"role": "assistant", "content": text}}]}).encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(reply)))
        self.end_headers()
        self.wfile.write(reply)


class Assistant(Case):
    def test_sound_ai(self):
        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Model)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        p = self.program(f"""use AI.
use Beat.
use Clip.
use SoundAI.
use Studio.
use Synth.
let model be AI.custom("local", "test", "http://127.0.0.1:{server.server_port}/v1", "", 5000, 0).
print(SoundAI.ask(model, Clip.gain(Clip.tone("sine", 440.0, 1.0), 0.02), "Is it loud enough?")).
let tune be SoundAI.melody(model, "something calm").
print(tune).
Beat.melody(Synth.new("pluck"), Beat.start(120.0), 0.0, 0.5, tune).
Studio.wait(1.0).
attempt
  SoundAI.melody(model, "be chatty").
rescue e as Error
  print(e.message).
end
""")
        out, _ = self.run_audio("--render", "tune.wav", "run", p)
        self.assertIn("too quiet\nA4 C5 - E5+A5 . A4\nthe model did not write a melody: 'Sure!' is not a note", out)
        self.assertGreater(level(read(self.tmp / "tune.wav")[1][0]), 0.01)
        facts = json.loads(Model.seen[0][-1]["content"].split("Measurements: ")[1])
        self.assertEqual(facts["notes_over_time"][3], "A4")
        self.assertAlmostEqual(facts["peak_db"], -40, delta=0.5)
        self.assertEqual(max(facts["band_loudness_percent"], key=facts["band_loudness_percent"].get), "380-800 Hz")


class HostileFiles(Case):
    """Damaged files must give an error or some sound, never a crash."""

    def test_damaged_wav(self):
        import random
        tone(self.tmp / "good.wav", 440, 0.05)
        good = (self.tmp / "good.wav").read_bytes()
        dice = random.Random(7)
        names = []
        for i in range(60):
            bad = bytearray(good[: dice.randrange(4, len(good))])
            for _ in range(dice.randrange(1, 12)):
                bad[dice.randrange(min(len(bad), 60))] = dice.randrange(256)
            (self.tmp / f"{i}.wav").write_bytes(bad)
            names.append(f'"{i}.wav"')
        big = bytearray(good)
        big[40:44] = struct.pack("<I", 0xFFFFFFF0)
        (self.tmp / "big.wav").write_bytes(big)
        names.append('"big.wav"')
        p = self.program("use Clip.\nfor f in [" + ", ".join(names) + "] do\n  attempt\n    Clip.load(f).\n  rescue e as Error\n    if e.kind != \"file\" and e.kind != \"value\" then\n      raise e.kind + e.message.\n    end\n  end\nend\nprint(\"alive\").\n")
        self.assertEqual(self.run_audio("run", p)[0], "alive\n")


if __name__ == "__main__":
    unittest.main(verbosity=1)
