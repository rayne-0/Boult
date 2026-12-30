"""Command registry and Windows system actions for the Boult assistant."""

from __future__ import annotations

import ctypes
import os
import subprocess
import webbrowser
from typing import Any, Callable

import psutil

# Actions that require explicit y/n confirmation before running
DESTRUCTIVE_ACTIONS = {
    "close_apps",
    "close_all_apps",
    "shutdown_pc",
    "restart_pc",
    "sleep_pc",
}

# Common friendly app aliases -> Windows executable / launch command
APP_ALIASES: dict[str, str] = {
    "chrome": "chrome.exe",
    "google chrome": "chrome.exe",
    "edge": "msedge.exe",
    "firefox": "firefox.exe",
    "notepad": "notepad.exe",
    "calculator": "calc.exe",
    "calc": "calc.exe",
    "explorer": "explorer.exe",
    "file explorer": "explorer.exe",
    "cmd": "cmd.exe",
    "terminal": "wt.exe",
    "powershell": "powershell.exe",
    "vscode": "code",
    "vs code": "code",
    "code": "code",
    "spotify": "spotify.exe",
    "discord": "discord.exe",
    "vlc": "vlc.exe",
    "paint": "mspaint.exe",
    "task manager": "taskmgr.exe",
}

# Processes to never terminate in close_all_apps
PROTECTED_PROCESSES = {
    "explorer.exe",
    "ollama.exe",
    "ollama app.exe",
    "cmd.exe",
    "powershell.exe",
    "pwsh.exe",
    "windowsterminal.exe",
    "wt.exe",
    "code.exe",
    "python.exe",
    "pythonw.exe",
    "conhost.exe",
    "dwm.exe",
    "csrss.exe",
    "winlogon.exe",
    "services.exe",
    "lsass.exe",
    "svchost.exe",
    "system",
    "system idle process",
}


def _get_visible_window_pids() -> set[int]:
    """Return PIDs that own at least one visible top-level window."""
    user32 = ctypes.windll.user32
    pids: set[int] = set()

    enum_proc = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)

    def callback(hwnd: int, _lparam: int) -> bool:
        if user32.IsWindowVisible(hwnd) and user32.GetWindowTextLengthW(hwnd) > 0:
            pid = ctypes.c_ulong()
            user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
            if pid.value:
                pids.add(pid.value)
        return True

    user32.EnumWindows(enum_proc(callback), 0)
    return pids


def open_target(target: str, dry_run: bool = False) -> str:
    """Open an application, URL, or local folder/file path."""
    cleaned = target.strip()
    lower = cleaned.lower()

    if lower.startswith(("http://", "https://")) or (
        "." in cleaned and " " not in cleaned and not os.path.exists(cleaned)
    ):
        url = cleaned if lower.startswith(("http://", "https://")) else f"https://{cleaned}"
        if dry_run:
            return f"[dry-run] Would open URL: {url}"
        webbrowser.open(url)
        return f"Opened URL: {url}"

    expanded = os.path.expandvars(os.path.expanduser(cleaned))
    if os.path.exists(expanded):
        if dry_run:
            return f"[dry-run] Would open path: {expanded}"
        os.startfile(expanded)  # type: ignore[attr-defined]
        return f"Opened path: {expanded}"

    cmd = APP_ALIASES.get(lower, cleaned)
    if dry_run:
        return f"[dry-run] Would launch app: {cmd}"
    subprocess.Popen(cmd, shell=True)
    return f"Launched: {cmd}"


def close_apps(app_names: list[str], dry_run: bool = False) -> str:
    """Close specific running applications matching the given names."""
    if not app_names:
        return "No application names provided."

    targets = [APP_ALIASES.get(name.lower().strip(), name.lower().strip()) for name in app_names]
    current_pid = os.getpid()
    matched: list[psutil.Process] = []

    for proc in psutil.process_iter(["pid", "name"]):
        try:
            pid = proc.info["pid"]
            pname = (proc.info["name"] or "").lower()
            if pid == current_pid or pname in PROTECTED_PROCESSES:
                continue
            if any(t in pname or pname.replace(".exe", "") == t.replace(".exe", "") for t in targets):
                matched.append(proc)
        except (psutil.NoSuchProcess, psutil.AccessDenied):
            continue

    if not matched:
        return f"No running apps matched: {', '.join(app_names)}"

    names = sorted({p.info["name"] for p in matched if p.info.get("name")})
    if dry_run:
        return f"[dry-run] Would close {len(matched)} process(es): {', '.join(names)}"

    closed = 0
    for proc in matched:
        try:
            proc.terminate()
            closed += 1
        except (psutil.NoSuchProcess, psutil.AccessDenied):
            continue
    return f"Closed {closed} process(es): {', '.join(names)}"


def close_all_apps(dry_run: bool = False) -> str:
    """Close all open user-facing GUI applications safely."""
    visible_pids = _get_visible_window_pids()
    current_pid = os.getpid()
    to_close: list[psutil.Process] = []

    for proc in psutil.process_iter(["pid", "name"]):
        try:
            pid = proc.info["pid"]
            pname = (proc.info["name"] or "").lower()
            if pid == current_pid or pid not in visible_pids or pname in PROTECTED_PROCESSES:
                continue
            to_close.append(proc)
        except (psutil.NoSuchProcess, psutil.AccessDenied):
            continue

    if not to_close:
        return "No open user applications found to close."

    names = sorted({p.info["name"] for p in to_close if p.info.get("name")})
    if dry_run:
        return f"[dry-run] Would close all open apps ({len(to_close)}): {', '.join(names)}"

    closed = 0
    for proc in to_close:
        try:
            proc.terminate()
            closed += 1
        except (psutil.NoSuchProcess, psutil.AccessDenied):
            continue
    return f"Closed {closed} app(s): {', '.join(names)}"


def shutdown_pc(delay_seconds: int = 5, dry_run: bool = False) -> str:
    """Shut down the Windows PC."""
    delay = max(0, int(delay_seconds))
    if dry_run:
        return f"[dry-run] Would shut down PC in {delay}s"
    subprocess.run(["shutdown", "/s", "/t", str(delay)], check=False)
    return f"Shutting down PC in {delay} seconds."


def restart_pc(delay_seconds: int = 5, dry_run: bool = False) -> str:
    """Restart the Windows PC."""
    delay = max(0, int(delay_seconds))
    if dry_run:
        return f"[dry-run] Would restart PC in {delay}s"
    subprocess.run(["shutdown", "/r", "/t", str(delay)], check=False)
    return f"Restarting PC in {delay} seconds."


def sleep_pc(dry_run: bool = False) -> str:
    """Put the Windows PC to sleep."""
    if dry_run:
        return "[dry-run] Would put PC to sleep"
    subprocess.Popen(["rundll32.exe", "powrprof.dll,SetSuspendState", "0,1,0"])
    return "Putting PC to sleep."


def lock_screen(dry_run: bool = False) -> str:
    """Lock the Windows workstation."""
    if dry_run:
        return "[dry-run] Would lock the screen"
    ctypes.windll.user32.LockWorkStation()
    return "Screen locked."


def control_volume(action: str, steps: int = 5, dry_run: bool = False) -> str:
    """Adjust or mute/unmute system volume using Windows media virtual keys."""
    act = action.lower().strip()
    vk_map = {
        "mute": 0xAD,
        "unmute": 0xAD,
        "toggle_mute": 0xAD,
        "down": 0xAE,
        "up": 0xAF,
    }
    if act not in vk_map:
        return f"Unknown volume action '{action}'. Use: up, down, mute, unmute."

    count = 1 if act in {"mute", "unmute", "toggle_mute"} else max(1, min(int(steps), 25))
    if dry_run:
        return f"[dry-run] Would adjust volume: {act} (x{count})"

    vk = vk_map[act]
    user32 = ctypes.windll.user32
    for _ in range(count):
        user32.keybd_event(vk, 0, 0, 0)
        user32.keybd_event(vk, 0, 2, 0)
    return f"Volume action executed: {act}" + (f" ({count} steps)" if count > 1 else "")


COMMAND_META: dict[str, tuple[str, str]] = {
    "open_target": ("O1", "Open"),
    "close_apps": ("C1", "Close Apps"),
    "close_all_apps": ("C2", "Close All"),
    "shutdown_pc": ("S1", "Shutdown"),
    "sleep_pc": ("S2", "Sleep"),
    "restart_pc": ("R1", "Restart"),
    "lock_screen": ("L1", "Lock"),
    "control_volume": ("V1", "Volume"),
}

COMMAND_CODES: dict[str, str] = {name: code for name, (code, _label) in COMMAND_META.items()}
COMMAND_LABELS: dict[str, str] = {name: label for name, (_code, label) in COMMAND_META.items()}
CODE_TO_ACTION: dict[str, str] = {code: name for name, (code, _label) in COMMAND_META.items()}

ACTION_HANDLERS: dict[str, Callable[..., str]] = {
    "open_target": open_target,
    "close_apps": close_apps,
    "close_all_apps": close_all_apps,
    "shutdown_pc": shutdown_pc,
    "restart_pc": restart_pc,
    "sleep_pc": sleep_pc,
    "lock_screen": lock_screen,
    "control_volume": control_volume,
}

TOOLS: list[dict[str, Any]] = [
    {
        "type": "function",
        "function": {
            "name": "open_target",
            "description": "[O1] Open an application (e.g. chrome, notepad, vscode, spotify), a website URL, or a local folder/file path.",
            "parameters": {
                "type": "object",
                "properties": {
                    "target": {
                        "type": "string",
                        "description": "App name, URL, or file/folder path to open.",
                    }
                },
                "required": ["target"],
            },
        },
    },
    {
        "type": "function",
        "function": {
            "name": "close_apps",
            "description": "[C1] Close one or more specific running applications by name.",
            "parameters": {
                "type": "object",
                "properties": {
                    "app_names": {
                        "type": "array",
                        "items": {"type": "string"},
                        "description": "List of application names to close (e.g. ['chrome', 'spotify']).",
                    }
                },
                "required": ["app_names"],
            },
        },
    },
    {
        "type": "function",
        "function": {
            "name": "close_all_apps",
            "description": "[C2] Close all currently open user applications.",
            "parameters": {"type": "object", "properties": {}},
        },
    },
    {
        "type": "function",
        "function": {
            "name": "shutdown_pc",
            "description": "[S1] Shut down the computer.",
            "parameters": {
                "type": "object",
                "properties": {
                    "delay_seconds": {
                        "type": "integer",
                        "description": "Seconds before shutdown (default 5).",
                    }
                },
            },
        },
    },
    {
        "type": "function",
        "function": {
            "name": "restart_pc",
            "description": "[R1] Restart the computer.",
            "parameters": {
                "type": "object",
                "properties": {
                    "delay_seconds": {
                        "type": "integer",
                        "description": "Seconds before restart (default 5).",
                    }
                },
            },
        },
    },
    {
        "type": "function",
        "function": {
            "name": "sleep_pc",
            "description": "[S2] Put the computer to sleep.",
            "parameters": {"type": "object", "properties": {}},
        },
    },
    {
        "type": "function",
        "function": {
            "name": "lock_screen",
            "description": "[L1] Lock the computer screen.",
            "parameters": {"type": "object", "properties": {}},
        },
    },
    {
        "type": "function",
        "function": {
            "name": "control_volume",
            "description": "[V1] Control system volume: up, down, mute, or unmute.",
            "parameters": {
                "type": "object",
                "properties": {
                    "action": {
                        "type": "string",
                        "enum": ["up", "down", "mute", "unmute"],
                        "description": "Volume action to perform.",
                    },
                    "steps": {
                        "type": "integer",
                        "description": "Number of volume steps for up/down (default 5).",
                    },
                },
                "required": ["action"],
            },
        },
    },
]

