import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from zlib import crc32

from server import Collector, acquire, fnv1a


class FakeUART:
    def __init__(self, audio, corrupt=False):
        self.audio = audio
        payload = b"42,LIVEPCM,START,2340,32000"
        self.lines = [
            f"@{payload.decode()}*{crc32(payload):08x}\r\n".encode(),
            b"LIVEPCM DATA 2340 64000 0\r\n",
            f"LIVEPCM END {fnv1a(audio) ^ corrupt:08x}\r\n".encode(),
        ]
        self.commands = []

    def __enter__(self):
        return self

    def __exit__(self, *_):
        pass

    def reset_input_buffer(self):
        pass

    def write(self, command):
        self.commands.append(command)

    def readline(self):
        return self.lines.pop(0)

    def read(self, count):
        length = min(count, 1024)
        chunk, self.audio = self.audio[:length], self.audio[length:]
        return chunk


class CollectorTest(unittest.TestCase):
    def test_board_packet_checksums_and_partial_reads(self):
        audio = b"\x01\x02" * 32000
        fake = FakeUART(audio)
        with patch("server.serial.Serial", return_value=fake), patch("server.time.sleep"):
            pcm, metadata = acquire("COM6", lambda **_: None)
        self.assertEqual(pcm, audio)
        self.assertEqual(metadata["origin"], 2340)
        self.assertEqual(fake.commands, [b"L", b"G"])
        with patch("server.serial.Serial", return_value=FakeUART(audio, True)), patch("server.time.sleep"):
            with self.assertRaisesRegex(ValueError, "PCM 校验失败"):
                acquire("COM6", lambda **_: None)

    def test_record_then_confirm_preserves_split(self):
        audio = b"\0\0" * 32000
        with tempfile.TemporaryDirectory() as directory:
            app = Collector("COM6", Path(directory))
            with patch("server.acquire", return_value=(audio, dict(adc_overruns=0))):
                app.record("上", "fast", "heldout")
            ident = app.state["id"]
            app.annotate(dict(id=ident, accepted=True, onset=.2, end=.4))
            row = json.loads(app.path(ident).read_text(encoding="utf-8"))
            self.assertTrue(row["content_confirmed"])
            self.assertEqual(row["planned_split"], "heldout")
            self.assertEqual(row["pcm_sha256"], hashlib.sha256(audio).hexdigest())


if __name__ == "__main__":
    unittest.main()
