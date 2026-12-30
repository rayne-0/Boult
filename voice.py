"""Microphone capture and speech-to-text without requiring PyAudio."""

from __future__ import annotations

import io
import wave

import numpy as np
import sounddevice as sd
import speech_recognition as sr


def listen_once(
    sample_rate: int = 16000,
    max_seconds: float = 10.0,
    silence_seconds: float = 1.4,
    threshold: float = 0.015,
) -> str | None:
    """Record from the default microphone until silence and transcribe via Google STT."""
    chunk_duration = 0.1
    chunk_samples = int(sample_rate * chunk_duration)
    max_chunks = int(max_seconds / chunk_duration)
    silence_limit = int(silence_seconds / chunk_duration)

    frames: list[np.ndarray] = []
    heard_speech = False
    silent_chunks = 0

    print("Listening... (speak now)")
    with sd.InputStream(samplerate=sample_rate, channels=1, dtype="int16") as stream:
        for _ in range(max_chunks):
            data, _ = stream.read(chunk_samples)
            frames.append(data.copy())

            rms = float(np.sqrt(np.mean(np.square(data.astype(np.float32) / 32768.0))))
            if rms > threshold:
                heard_speech = True
                silent_chunks = 0
            elif heard_speech:
                silent_chunks += 1
                if silent_chunks >= silence_limit:
                    break

    if not heard_speech or not frames:
        print("No speech detected.")
        return None

    audio_np = np.concatenate(frames, axis=0)
    wav_buf = io.BytesIO()
    with wave.open(wav_buf, "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(sample_rate)
        wf.writeframes(audio_np.tobytes())

    recognizer = sr.Recognizer()
    audio_data = sr.AudioData(wav_buf.getvalue(), sample_rate, 2)
    try:
        text = recognizer.recognize_google(audio_data)
        print(f"Heard: {text}")
        return text
    except sr.UnknownValueError:
        print("Could not understand audio.")
        return None
    except sr.RequestError as exc:
        print(f"Speech recognition error: {exc}")
        return None

