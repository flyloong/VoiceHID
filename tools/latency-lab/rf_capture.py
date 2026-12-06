"""Collect timestamped, CRC-checked board diagnostics alongside a browser recording."""
import threading
import time
import uuid
import zlib

import serial
from profiles import validate_port


class RFCapture:
    def __init__(self):
        self.lock = threading.Lock()
        self.active = None

    def start(self, device):
        validate_port(device)
        with self.lock:
            if self.active and self.active["thread"].is_alive():
                raise ValueError("调试串口已在采集，请先结束另一页的录制。")
            port = serial.Serial(baudrate=921600, timeout=.1)
            port.port = device
            port.dtr = port.rts = False
            port.open()
            job = {"id": uuid.uuid4().hex, "stop": threading.Event(), "rows": [],
                   "bad_crc": 0, "discarded": 0, "error": ""}
            job["thread"] = threading.Thread(target=self.read, args=(port, job), daemon=True)
            self.active = job
            job["thread"].start()
            return job["id"]

    def finish(self, ident):
        with self.lock:
            job = self.active
            if not job or job["id"] != ident:
                raise ValueError("找不到本轮串口采集。")
            job["stop"].set()
            job["thread"].join(timeout=1)
            if job["thread"].is_alive():
                raise ValueError("调试串口尚未释放。")
            self.active = None
            return {key: job[key] for key in ("rows", "bad_crc", "discarded", "error")}

    def read(self, port, job):
        deadline = time.monotonic() + 310
        pending = bytearray()
        try:
            with port:
                while not job["stop"].is_set() and time.monotonic() < deadline:
                    pending.extend(port.read(min(port.in_waiting or 1, 2048)))
                    while (end := pending.find(b"\n")) >= 0:
                        line = bytes(pending[:end]).strip()
                        del pending[:end+1]
                        if not line.startswith(b"@"):
                            continue
                        try:
                            body, crc = line[1:].rsplit(b"*", 1)
                            if len(crc) != 8 or zlib.crc32(body) != int(crc, 16):
                                raise ValueError("CRC")
                            seq, message = body.decode("ascii").split(",", 1)
                            row = [round(time.time_ns()/1e6, 3), int(seq), message]
                        except ValueError:
                            job["bad_crc"] += 1
                            continue
                        if len(job["rows"]) < 50000:
                            job["rows"].append(row)
                        else:
                            job["discarded"] += 1
                    if len(pending) > 4096:
                        pending.clear()
        except OSError as exc:
            job["error"] = str(exc)
        finally:
            if not job["stop"].is_set() and not job["error"]:
                job["error"] = "串口采样已到时限"


monitor = RFCapture()
