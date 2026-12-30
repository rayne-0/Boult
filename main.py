"""Entry point for the Boult local voice & terminal command assistant."""

from __future__ import annotations

import argparse
import json
import sys

from actions import (
    ACTION_HANDLERS,
    CODE_TO_ACTION,
    COMMAND_CODES,
    COMMAND_LABELS,
    DESTRUCTIVE_ACTIONS,
)
from llm import MODEL_NAME, ensure_ollama_running, parse_command


def _format_call(name: str, args: dict) -> str:
    code = COMMAND_CODES.get(name, "??")
    label = COMMAND_LABELS.get(name, name)
    args_str = f" {json.dumps(args)}" if args else ""
    return f"{code} {label}{args_str}"


def execute_plan(tool_calls: list[dict], dry_run: bool, auto_yes: bool) -> None:
    """Confirm destructive actions if needed, then execute each tool call in order."""
    has_destructive = any(call["name"] in DESTRUCTIVE_ACTIONS for call in tool_calls)

    print("Planned actions:")
    for idx, call in enumerate(tool_calls, start=1):
        print(f"  {idx}. {_format_call(call['name'], call['arguments'])}")

    if has_destructive and not dry_run and not auto_yes:
        answer = input("Proceed with these actions? [y/N]: ").strip().lower()
        if answer not in {"y", "yes"}:
            print("Cancelled.")
            return

    for call in tool_calls:
        name = call["name"]
        args = call["arguments"]
        handler = ACTION_HANDLERS.get(name)
        if not handler:
            print(f"Unknown action: {name}")
            continue
        try:
            result = handler(**args, dry_run=dry_run)
            print(f"-> {result}")
        except TypeError as exc:
            print(f"-> Invalid arguments for {name}: {exc}")
        except Exception as exc:
            print(f"-> Error running {name}: {exc}")


def _parse_direct_code(text: str) -> list[dict] | None:
    """Allow direct command execution by code, e.g. 'L1', 'O1 chrome', 'V1 mute'."""
    parts = text.strip().split(maxsplit=1)
    if not parts:
        return None
    code = parts[0].upper()
    action_name = CODE_TO_ACTION.get(code)
    if not action_name:
        return None

    arg_str = parts[1].strip() if len(parts) > 1 else ""
    args: dict = {}
    if action_name == "open_target" and arg_str:
        args = {"target": arg_str}
    elif action_name == "close_apps" and arg_str:
        args = {"app_names": [a.strip() for a in arg_str.split(",") if a.strip()]}
    elif action_name == "control_volume" and arg_str:
        args = {"action": arg_str}
    elif action_name in {"shutdown_pc", "restart_pc"} and arg_str.isdigit():
        args = {"delay_seconds": int(arg_str)}
    return [{"name": action_name, "arguments": args}]


def handle_input(text: str, dry_run: bool, auto_yes: bool) -> None:
    """Route a single conversational input through Qwen 2.5 and run resulting actions."""
    direct_calls = _parse_direct_code(text)
    if direct_calls is not None:
        execute_plan(direct_calls, dry_run=dry_run, auto_yes=auto_yes)
        return

    tool_calls, reply = parse_command(text)
    if tool_calls:
        execute_plan(tool_calls, dry_run=dry_run, auto_yes=auto_yes)
    elif reply:
        print(reply)
    else:
        print("No matching command found.")


def main() -> int:
    parser = argparse.ArgumentParser(description="Boult local command assistant (Qwen 2.5 3B)")
    parser.add_argument("--voice", action="store_true", help="Default to microphone input each turn")
    parser.add_argument("--dry-run", action="store_true", help="Preview actions without executing them")
    parser.add_argument("--yes", action="store_true", help="Skip y/n confirmation for destructive actions")
    parser.add_argument("-c", "--command", type=str, help="Run a single command and exit")
    args = parser.parse_args()

    ensure_ollama_running()

    if args.command:
        handle_input(args.command, dry_run=args.dry_run, auto_yes=args.yes)
        return 0

    dry_run = args.dry_run
    voice_mode = args.voice

    print(f"Boult Assistant ready (model: {MODEL_NAME}, dry_run={dry_run})")
    print("Type a command, '/voice' to speak, '/dry' to toggle dry-run, or 'exit' to quit.")

    while True:
        try:
            if voice_mode:
                prompt_text = input("\nPress Enter to speak (or type a command / 'exit'): ").strip()
                if not prompt_text:
                    from voice import listen_once

                    spoken = listen_once()
                    if not spoken:
                        continue
                    user_text = spoken
                else:
                    user_text = prompt_text
            else:
                user_text = input("\n> ").strip()
        except (EOFError, KeyboardInterrupt):
            print("\nBye.")
            return 0

        if not user_text:
            continue
        low = user_text.lower()
        if low in {"exit", "quit", "/exit", "/quit"}:
            print("Bye.")
            return 0
        if low in {"/dry", "/dry-run"}:
            dry_run = not dry_run
            print(f"dry_run is now {dry_run}")
            continue
        if low in {"/voice", "v"}:
            from voice import listen_once

            spoken = listen_once()
            if spoken:
                handle_input(spoken, dry_run=dry_run, auto_yes=args.yes)
            continue
        if low == "/help":
            print("Commands: /voice (speak), /dry (toggle dry-run), exit")
            print("Codes:")
            for code, name in sorted(CODE_TO_ACTION.items()):
                print(f"  {code} {COMMAND_LABELS[name]}")
            print("Examples: 'open chrome', 'V1 mute', 'close everything and shut down'")
            continue

        handle_input(user_text, dry_run=dry_run, auto_yes=args.yes)


if __name__ == "__main__":
    sys.exit(main())

