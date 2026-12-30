"""Local Kokoro-82M ONNX HTTP server with async speech queue."""

from __future__ import annotations

import json
import os
import queue
import re
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import sounddevice as sd
from kokoro_onnx import Kokoro

HOST = "127.0.0.1"
PORT = int(os.environ.get("BOULT_TTS_PORT", "5050"))
ROOT_DIR = os.path.dirname(os.path.abspath(__file__))
MODEL_PATH = os.path.join(ROOT_DIR, "models", "kokoro-v1.0.onnx")
VOICES_PATH = os.path.join(ROOT_DIR, "models", "voices-v1.0.bin")
DEFAULT_VOICE = os.environ.get("BOULT_VOICE", "am_michael")
DEFAULT_SPEED = float(os.environ.get("BOULT_TTS_SPEED", "1.05"))

_kokoro: Kokoro | None = None
_speech_queue: queue.Queue[tuple[str, str, float]] = queue.Queue()


def get_tts() -> Kokoro:
    global _kokoro
    if _kokoro is None:
        print("Loading Kokoro-82M (ONNX)...")
        _kokoro = Kokoro(MODEL_PATH, VOICES_PATH)
        print("Kokoro-82M ready.")
    return _kokoro


def clean_for_speech(text: str) -> str:
    """Make text sound natural when spoken aloud."""
    text = re.sub(r"\.(exe|lnk|bat|cmd|url)\b", "", text, flags=re.IGNORECASE)
    text = text.replace("->", "").strip()
    return text


def _speech_worker() -> None:
    while True:
        text, voice, speed = _speech_queue.get()
        try:
            spoken = clean_for_speech(text)
            if not spoken:
                continue
            tts = get_tts()
            samples, sample_rate = tts.create(spoken, voice=voice, speed=speed, lang="en-us")
            sd.play(samples, samplerate=sample_rate)
            sd.wait()
        except Exception as exc:
            print(f"TTS error: {exc}")
        finally:
            _speech_queue.task_done()


class TTSHandler(BaseHTTPRequestHandler):
    def log_message(self, format: str, *args) -> None:  # noqa: A002
        return

    def _send_json(self, code: int, payload: dict) -> None:
        body = json.dumps(payload).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self) -> None:  # noqa: N802
        if self.path == "/health":
            self._send_json(200, {"status": "ok", "engine": "kokoro-82m", "voice": DEFAULT_VOICE})
            return
        self._send_json(404, {"error": "not found"})

    def do_POST(self) -> None:  # noqa: N802
        if self.path != "/speak":
            self._send_json(404, {"error": "not found"})
            return

        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length) if length > 0 else b"{}"
        try:
            data = json.loads(raw.decode("utf-8"))
        except json.JSONDecodeError:
            self._send_json(400, {"error": "invalid json"})
            return

        text = str(data.get("text", "")).strip()
        if not text:
            self._send_json(400, {"error": "empty text"})
            return

        voice = str(data.get("voice") or DEFAULT_VOICE)
        speed = float(data.get("speed") or DEFAULT_SPEED)
        _speech_queue.put((text, voice, speed))
        self._send_json(200, {"status": "queued"})


def main() -> None:
    get_tts()
    threading.Thread(target=_speech_worker, daemon=True).start()
    server = ThreadingHTTPServer((HOST, PORT), TTSHandler)
    print(f"Boult Kokoro-82M server listening on http://{HOST}:{PORT} (voice={DEFAULT_VOICE})")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nTTS server stopped.")


if __name__ == "__main__":
    main()
