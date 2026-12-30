"""Ollama client for mapping conversational requests to tool calls."""

from __future__ import annotations

import os
import subprocess
import time
from typing import Any

import requests

from actions import TOOLS

OLLAMA_URL = os.environ.get("OLLAMA_HOST", "http://localhost:11434")
MODEL_NAME = "qwen2.5:3b"

SYSTEM_PROMPT = (
    "You are a fast, precise desktop command router on Windows. "
    "Your job is to map the user's conversational request to one or more tool calls in the exact order they should run. "
    "For example, 'Ok we are done, close it all up and shut down' must call close_all_apps first, then shutdown_pc. "
    "Only use the provided tools. Do not invent tools or arguments. "
    "If the user's request does not correspond to any tool, reply briefly in plain text."
)


def ensure_ollama_running() -> None:
    """Ensure the local Ollama server is reachable, starting it if installed."""
    try:
        resp = requests.get(f"{OLLAMA_URL}/api/tags", timeout=2)
        if resp.ok:
            return
    except requests.RequestException:
        pass

    ollama_exe = os.path.expandvars(r"%LOCALAPPDATA%\Programs\Ollama\ollama.exe")
    cmd = ollama_exe if os.path.exists(ollama_exe) else "ollama"
    subprocess.Popen(
        [cmd, "serve"],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )

    for _ in range(15):
        time.sleep(0.5)
        try:
            if requests.get(f"{OLLAMA_URL}/api/tags", timeout=2).ok:
                return
        except requests.RequestException:
            continue

    raise RuntimeError("Could not connect to or start Ollama at http://localhost:11434.")


def parse_command(user_text: str) -> tuple[list[dict[str, Any]], str]:
    """Send user text to qwen2.5:3b and return (tool_calls, assistant_text)."""
    payload = {
        "model": MODEL_NAME,
        "stream": False,
        "messages": [
            {"role": "system", "content": SYSTEM_PROMPT},
            {"role": "user", "content": user_text},
        ],
        "tools": TOOLS,
        "options": {
            "temperature": 0.1,
            "num_ctx": 2048,
        },
    }

    resp = requests.post(f"{OLLAMA_URL}/api/chat", json=payload, timeout=60)
    resp.raise_for_status()
    message = resp.json().get("message", {})

    raw_calls = message.get("tool_calls") or []
    tool_calls: list[dict[str, Any]] = []
    for call in raw_calls:
        fn = call.get("function") or {}
        name = fn.get("name")
        args = fn.get("arguments") or {}
        if name:
            tool_calls.append({"name": name, "arguments": args})

    return tool_calls, (message.get("content") or "").strip()

