#!/usr/bin/env python3
"""Integration checks for transactional UCI position commands."""
from __future__ import annotations

import subprocess
import sys
from pathlib import Path

AFTER_E4_FEN = "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1"
AFTER_E4_E5_FEN = "rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2"


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: check_uci_position.py PATH_TO_V32_ENGINE", file=sys.stderr)
        return 2

    executable = Path(sys.argv[1]).resolve()
    if not executable.is_file():
        print(f"engine executable not found: {executable}", file=sys.stderr)
        return 2

    commands = "\n".join([
        "uci",
        "position startpos moves e2e4",
        "position startpos moves e2e4 e7e5 not-a-move",
        "d",
        "position nonsense moves e7e5",
        "d",
        "position startpos unexpected",
        "d",
        "position fen 4k3",
        "d",
        "position startpos moves e2e4 e7e5",
        "d",
        "quit",
        "",
    ])
    try:
        result = subprocess.run(
            [str(executable)],
            input=commands,
            text=True,
            capture_output=True,
            timeout=20,
            check=False,
        )
    except subprocess.TimeoutExpired:
        print("FAIL UCI engine did not finish the position-command test", file=sys.stderr)
        return 1

    if result.returncode != 0:
        print(f"FAIL UCI engine exited with {result.returncode}", file=sys.stderr)
        print(result.stderr, file=sys.stderr)
        return 1

    if "id name V32 Native C++" not in result.stdout:
        print("FAIL UCI engine name changed", file=sys.stderr)
        print(result.stdout, file=sys.stderr)
        return 1

    if "option name Hash type spin default 64 min 1 max 2048" not in result.stdout:
        print("FAIL UCI Hash option defaults or limits changed", file=sys.stderr)
        print(result.stdout, file=sys.stderr)
        return 1

    fen_lines = [
        line.removeprefix("info string fen ")
        for line in result.stdout.splitlines()
        if line.startswith("info string fen ")
    ]
    expected = [AFTER_E4_FEN] * 4 + [AFTER_E4_E5_FEN]
    if fen_lines != expected:
        print("FAIL UCI position command was not transactional", file=sys.stderr)
        print(f"expected FEN lines: {expected}", file=sys.stderr)
        print(f"actual FEN lines:   {fen_lines}", file=sys.stderr)
        print(result.stdout, file=sys.stderr)
        return 1

    required_errors = (
        "illegal move in position command: not-a-move",
        "invalid position mode: nonsense",
        "unexpected position argument: unexpected",
        "invalid FEN: expected six fields",
    )
    missing = [message for message in required_errors if message not in result.stdout]
    if missing:
        print(f"FAIL missing UCI error messages: {missing}", file=sys.stderr)
        print(result.stdout, file=sys.stderr)
        return 1

    print("PASS UCI position commands commit only complete valid positions")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
