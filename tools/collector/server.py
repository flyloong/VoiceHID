"""Record and annotate MAX78000 board-microphone clips on localhost."""
import argparse
import hashlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import re
from threading import Lock, Thread
import time
from urllib.parse import parse_qs, urlparse
from uuid import uuid4
import wave
from zlib import crc32

import serial
from serial.tools import list_ports


HERE = Path(__file__).resolve().parent
LABELS = dict(zip(("上", "下", "左", "右", "普通讲话", "静音", "防", "闪"),
                  ("shang", "xia", "zuo", "you", "unknown", "blank", "fang", "shan")))
RATE = 16000
SAMPLES = 2 * RATE


def fnv1a(data):
    value = 2166136261
    for byte in data:
        value = ((value ^ byte) * 16777619) & 0xffffffff
    return value


def acquire(port, notify):
    uart = serial.Serial(port=None, baudrate=921600, timeout=.08, write_timeout=.5)
    uart.dtr = uart.rts = False
    uart.port = port

    def line(prefix, seconds):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            reply = uart.readline().strip()
            if reply.startswith(prefix):
                return reply
        raise TimeoutError(f"{port} 未返回 {prefix.decode().strip()}，请检查接线及采集固件。")

    def wait_start():
        deadline = time.monotonic() + 2
        while time.monotonic() < deadline:
            data = uart.readline().strip()
            match = re.fullmatch(rb"@(\d+,LIVEPCM,START,(\d+),32000)\*([0-9a-fA-F]{8})", data)
            if match and crc32(match[1]) == int(match[3], 16):
                return int(match[2])
        raise TimeoutError(f"{port} 未确认录音开始，请确认已烧录 VoiceHID 固件。")

    with uart:
        uart.reset_input_buffer()
        uart.write(b"L")
        origin = wait_start()
        notify(phase="recording", message="现在发音。静音样本请保持安静。", started=time.monotonic())
        time.sleep(2.10)
        notify(phase="transfer", message="正在接收录音并校验。", started=None)
        uart.write(b"G")
        header = line(b"LIVEPCM DATA ", 1.5)
        fields = re.fullmatch(rb"LIVEPCM DATA (\d+) 64000 (\d+)", header)
        if not fields or int(fields[1]) != origin:
            raise ValueError("录音样本编号或长度不匹配。")
        audio = bytearray()
        deadline = time.monotonic() + 4
        while len(audio) < SAMPLES * 2 and time.monotonic() < deadline:
            audio.extend(uart.read(SAMPLES * 2 - len(audio)))
        checksum = int(line(b"LIVEPCM END ", 1.5).split()[-1], 16)
        if len(audio) != SAMPLES * 2 or fnv1a(audio) != checksum:
            raise ValueError("PCM 校验失败，请重录。")
        if int(fields[2]):
            raise ValueError("板端音频溢出，请重录。")
    return bytes(audio), dict(adc_overruns=0, origin=origin, fnv1a=f"{checksum:08x}")


class Collector:
    def __init__(self, port, root):
        self.port = port
        self.root = root
        self.root.mkdir(parents=True, exist_ok=True)
        self.lock = Lock()
        self.state = dict(phase="idle", message="", busy=False, id=None, started=None)

    def update(self, **changes):
        with self.lock:
            self.state.update(changes)

    def path(self, ident):
        if not isinstance(ident, str) or not re.fullmatch(r"[0-9a-f]{32}", ident):
            raise ValueError("无效的录音编号。")
        result = self.root / ident / "trace.json"
        if not result.is_file():
            raise ValueError("找不到录音。")
        return result

    @staticmethod
    def save(path, row):
        temporary = path.with_suffix(".tmp")
        temporary.write_text(json.dumps(row, ensure_ascii=False, indent=2), encoding="utf-8")
        temporary.replace(path)

    def record(self, utterance, speed, split):
        try:
            pcm, integrity = acquire(self.port, self.update)
            ident = uuid4().hex
            folder = self.root / ident
            folder.mkdir()
            with wave.open(str(folder / "audio.wav"), "wb") as output:
                output.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
                output.writeframes(pcm)
            self.save(folder / "trace.json", dict(
                id=ident, utterance=utterance, label=LABELS[utterance], speed=speed,
                planned_split=split, content_confirmed=False, rejected=False,
                sample_rate=RATE, samples=SAMPLES, pcm_sha256=hashlib.sha256(pcm).hexdigest(),
                integrity=integrity, analysis=dict(onset_s=None), speech_end_s=None,
                recorded_at=time.time(),
            ))
            self.update(phase="review", id=ident, message="试听并确认后才纳入数据集。")
        except (OSError, ValueError) as error:
            self.update(phase="error", message=str(error), id=None)
        finally:
            self.update(busy=False, started=None)

    def annotate(self, request):
        path = self.path(request.get("id"))
        row = json.loads(path.read_text(encoding="utf-8"))
        accept = request.get("accepted")
        if type(accept) is not bool:
            raise ValueError("请选择确认或丢弃。")
        start, end = request.get("onset"), request.get("end")
        if accept:
            if type(start) not in (int, float) or type(end) not in (int, float) or not (
                .05 <= start <= end - .0799 and end <= 1.95
            ):
                raise ValueError("起止需在 0.05–1.95 秒内，时长至少 80 ms。")
            row["analysis"]["onset_s"] = start
            row["speech_end_s"] = end
        row.update(content_confirmed=accept, rejected=not accept)
        self.save(path, row)


class Handler(BaseHTTPRequestHandler):
    def send(self, status, data, kind="application/json; charset=utf-8"):
        body = data if isinstance(data, bytes) else json.dumps(data, ensure_ascii=False).encode()
        self.send_response(status)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        app = self.server.collector
        url = urlparse(self.path)
        try:
            if url.path == "/":
                return self.send(200, (HERE / "index.html").read_bytes(), "text/html; charset=utf-8")
            if url.path == "/status":
                with app.lock:
                    state = app.state.copy()
                state["elapsed"] = time.monotonic() - state["started"] if state["started"] else 0
                return self.send(200, state)
            if url.path == "/device":
                available = app.port in {item.device for item in list_ports.comports()}
                return self.send(200, dict(port=app.port, available=available))
            if url.path == "/history":
                rows = [json.loads(path.read_text(encoding="utf-8"))
                        for path in app.root.glob("*/trace.json")]
                return self.send(200, [dict(row, confirmed=row["content_confirmed"])
                                       for row in sorted(rows, key=lambda r: r["recorded_at"], reverse=True)])
            if url.path in ("/session", "/audio"):
                path = app.path(parse_qs(url.query).get("id", [""])[0])
                if url.path == "/audio":
                    return self.send(200, (path.parent / "audio.wav").read_bytes(), "audio/wav")
                return self.send(200, path.read_bytes())
            return self.send(404, {})
        except (ValueError, OSError) as error:
            self.send(400, dict(error=str(error)))

    def do_POST(self):
        app = self.server.collector
        try:
            size = int(self.headers.get("Content-Length", "0"))
            if self.headers.get_content_type() != "application/json" or not 0 < size <= 4096:
                raise ValueError("无效请求。")
            request = json.loads(self.rfile.read(size))
            if not isinstance(request, dict):
                raise ValueError("无效请求。")
            with app.lock:
                if app.state["busy"]:
                    return self.send(409, dict(error="正在录音。"))
                if self.path == "/record":
                    word, speed, split = (request.get(k) for k in ("utterance", "speed", "split"))
                    if word not in LABELS or speed not in ("fast", "natural", "slow") or split not in ("train", "heldout"):
                        raise ValueError("请选择口令、速度和数据集。")
                    app.state.update(busy=True, phase="starting", message="正在连接板载麦克风。", id=None)
                    Thread(target=app.record, args=(word, speed, split), daemon=True).start()
                elif self.path == "/annotate":
                    app.annotate(request)
                else:
                    return self.send(404, {})
            return self.send(200, dict(ok=True))
        except (ValueError, OSError, TypeError) as error:
            self.send(400, dict(error=str(error)))

    def log_message(self, *_):
        pass


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--serial-port", required=True, help="Windows COM port of the 3.3 V USB-UART adapter")
    parser.add_argument("--port", type=int, default=8784)
    parser.add_argument("--output", type=Path, default=HERE / "recordings")
    args = parser.parse_args()
    with ThreadingHTTPServer(("127.0.0.1", args.port), Handler) as server:
        server.collector = Collector(args.serial_port.upper(), args.output.resolve())
        print(f"http://127.0.0.1:{server.server_port}/ · {args.serial_port} · {server.collector.root}", flush=True)
        server.serve_forever()
