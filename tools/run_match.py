#!/usr/bin/env python3
"""Run a paired-color UCI match over a fixed 20-opening suite."""
from __future__ import annotations

import argparse
import csv
import os
import select
import subprocess
import time
from pathlib import Path

import chess
import chess.pgn

OPENINGS = [
    ("Ruy Lopez", ["e2e4", "e7e5", "g1f3", "b8c6", "f1b5", "a7a6", "b5a4", "g8f6"]),
    ("Italian", ["e2e4", "e7e5", "g1f3", "b8c6", "f1c4", "f8c5", "c2c3", "g8f6"]),
    ("Scotch", ["e2e4", "e7e5", "g1f3", "b8c6", "d2d4", "e5d4", "f3d4", "f8c5"]),
    ("Petrov", ["e2e4", "e7e5", "g1f3", "g8f6", "f3e5", "d7d6", "e5f3", "f6e4"]),
    ("Sicilian", ["e2e4", "c7c5", "g1f3", "d7d6", "d2d4", "c5d4", "f3d4", "g8f6"]),
    ("Sicilian Alapin", ["e2e4", "c7c5", "c2c3", "g8f6", "e4e5", "f6d5", "d2d4", "c5d4"]),
    ("Caro-Kann", ["e2e4", "c7c6", "d2d4", "d7d5", "b1c3", "d5e4", "c3e4", "c8f5"]),
    ("French", ["e2e4", "e7e6", "d2d4", "d7d5", "b1c3", "g8f6", "e4e5", "f6d7"]),
    ("Scandinavian", ["e2e4", "d7d5", "e4d5", "d8d5", "b1c3", "d5a5", "d2d4", "g8f6"]),
    ("Pirc", ["e2e4", "d7d6", "d2d4", "g8f6", "b1c3", "g7g6", "c1e3", "f8g7"]),
    ("Queen's Gambit Declined", ["d2d4", "d7d5", "c2c4", "e7e6", "b1c3", "g8f6", "c1g5", "f8e7"]),
    ("Slav", ["d2d4", "d7d5", "c2c4", "c7c6", "g1f3", "g8f6", "b1c3", "d5c4"]),
    ("King's Indian", ["d2d4", "g8f6", "c2c4", "g7g6", "b1c3", "f8g7", "e2e4", "d7d6"]),
    ("Nimzo-Indian", ["d2d4", "g8f6", "c2c4", "e7e6", "b1c3", "f8b4", "e2e3", "e8g8"]),
    ("English Symmetrical", ["c2c4", "c7c5", "b1c3", "b8c6", "g2g3", "g7g6", "f1g2", "f8g7"]),
    ("English Reversed Sicilian", ["c2c4", "e7e5", "b1c3", "b8c6", "g2g3", "g7g6", "f1g2", "f8g7"]),
    ("Reti", ["g1f3", "d7d5", "g2g3", "g8f6", "f1g2", "e7e6", "d2d3", "f8e7"]),
    ("Benoni", ["d2d4", "g8f6", "c2c4", "c7c5", "d4d5", "e7e6", "b1c3", "e6d5"]),
    ("Dutch", ["d2d4", "f7f5", "g2g3", "g8f6", "f1g2", "e7e6", "g1f3", "f8e7"]),
    ("King's Gambit", ["e2e4", "e7e5", "f2f4", "e5f4", "g1f3", "g7g5", "f1c4", "g5g4"]),
]


class UciEngine:
    def __init__(self, executable: str, name: str, hash_mb: int,
                 options: list[str], cwd: str | None):
        self.name = name
        self.process = subprocess.Popen(
            [executable], cwd=cwd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL, bufsize=0,
        )
        self.pending = b""
        try:
            self.send("uci")
            self.wait_for("uciok", 20)
            self.send(f"setoption name Hash value {hash_mb}")
            for item in options:
                option_name, separator, option_value = item.partition("=")
                if not separator or not option_name:
                    raise ValueError(f"invalid UCI option {item!r}; expected name=value")
                self.send(f"setoption name {option_name} value {option_value}")
            self.send("isready")
            self.wait_for("readyok", 20)
        except BaseException:
            # Do not orphan a subprocess when its UCI handshake or options fail.
            self.close()
            raise

    def send(self, command: str) -> None:
        if self.process.poll() is not None:
            raise RuntimeError(f"{self.name} exited with code {self.process.returncode}")
        assert self.process.stdin is not None
        self.process.stdin.write((command + "\n").encode("ascii"))
        self.process.stdin.flush()

    def read_line(self, timeout: float) -> str:
        assert self.process.stdout is not None
        deadline = time.monotonic() + timeout
        while b"\n" not in self.pending:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise TimeoutError(f"timed out waiting for {self.name}")
            ready, _, _ = select.select([self.process.stdout], [], [], remaining)
            if not ready:
                raise TimeoutError(f"timed out waiting for {self.name}")
            chunk = os.read(self.process.stdout.fileno(), 4096)
            if not chunk:
                raise RuntimeError(f"{self.name} closed stdout (exit={self.process.poll()})")
            self.pending += chunk
        line, self.pending = self.pending.split(b"\n", 1)
        return line.decode("utf-8", "replace").rstrip("\r")

    def wait_for(self, expected: str, timeout: float) -> None:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            line = self.read_line(max(0.01, deadline - time.monotonic()))
            if line.strip() == expected:
                return
        raise TimeoutError(f"{self.name} did not send {expected}")

    def new_game(self) -> None:
        self.send("ucinewgame")
        self.send("isready")
        self.wait_for("readyok", 15)

    def best_move(self, board: chess.Board, movetime_ms: int, nodes_per_move: int = 0) -> chess.Move | None:
        moves = " ".join(move.uci() for move in board.move_stack)
        self.send("position startpos" + ((" moves " + moves) if moves else ""))
        if nodes_per_move > 0:
            self.send(f"go nodes {nodes_per_move}")
            timeout_seconds = 60.0
        else:
            self.send(f"go movetime {movetime_ms}")
            timeout_seconds = max(15.0, movetime_ms / 1000 * 20)
        deadline = time.monotonic() + timeout_seconds
        while time.monotonic() < deadline:
            line = self.read_line(max(0.01, deadline - time.monotonic()))
            if line.startswith("bestmove "):
                token = line.split()[1]
                return None if token == "0000" else chess.Move.from_uci(token)
        self.send("stop")
        raise TimeoutError(f"{self.name} did not return bestmove")

    def close(self) -> None:
        if self.process.poll() is None:
            try:
                self.send("quit")
                self.process.wait(timeout=5)
            except Exception:
                self.process.terminate()
                try:
                    self.process.wait(timeout=2)
                except Exception:
                    self.process.kill()
                    self.process.wait()


def opening_position(name: str, moves: list[str]) -> chess.Board:
    board = chess.Board()
    for uci in moves:
        move = board.parse_uci(uci)
        # parse_uci already enforces legality; keep only its special null-move rejection.
        if not move:
            raise RuntimeError(f"illegal opening move {uci} in {name}: {board.fen()}")
        board.push(move)
    if board.turn != chess.WHITE:
        raise RuntimeError(f"opening {name} must leave White to move")
    return board


def result_at_ply_limit(board: chess.Board) -> tuple[str, str]:
    """Use the final board outcome before adjudicating a max-plies draw."""
    outcome = board.outcome(claim_draw=True)
    if outcome is not None:
        return outcome.result(), outcome.termination.name
    return "1/2-1/2", "max_plies"


def play(args) -> dict:
    prefix = Path(args.output_prefix)
    prefix.parent.mkdir(parents=True, exist_ok=True)
    pgn_path = prefix.with_suffix(".pgn")
    csv_path = prefix.with_suffix(".csv")
    for path in (pgn_path, csv_path):
        if path.exists():
            path.unlink()

    engine_a = UciEngine(args.engine_a, args.name_a, args.hash_mb, args.option_a, args.cwd_a)
    engine_b: UciEngine | None = None
    rows: list[dict] = []
    score_a = score_b = 0.0
    game_number = 0

    try:
        engine_b = UciEngine(args.engine_b, args.name_b, args.hash_mb, args.option_b, args.cwd_b)
        engines = (engine_a, engine_b)
        started = time.monotonic()
        nodes_per_move = getattr(args, "nodes_per_move", 0)
        budget_label = f"{nodes_per_move} nodes/move" if nodes_per_move > 0 else f"{args.movetime_ms}ms/move"
        print(f"{args.name_a} vs {args.name_b}: {len(OPENINGS)} paired openings, {budget_label}", flush=True)
        for opening_name, opening_moves in OPENINGS[:args.opening_limit]:
            for a_white in (True, False):
                game_number += 1
                board = opening_position(opening_name, opening_moves)
                for engine in engines:
                    engine.new_game()

                game = chess.pgn.Game()
                game.headers["Event"] = f"{args.name_a} vs {args.name_b}"
                game.headers["Site"] = "GitHub Actions"
                game.headers["Round"] = str(game_number)
                game.headers["Opening"] = opening_name
                game.headers["TimeControl"] = budget_label
                game.headers["White"] = args.name_a if a_white else args.name_b
                game.headers["Black"] = args.name_b if a_white else args.name_a
                node = game
                pgn_board = chess.Board()
                for uci in opening_moves:
                    move = pgn_board.parse_uci(uci)
                    node = node.add_variation(move)
                    pgn_board.push(move)

                result: str
                termination = "max_plies"
                for _ in range(args.max_plies):
                    outcome = board.outcome(claim_draw=True)
                    if outcome is not None:
                        result = outcome.result()
                        termination = outcome.termination.name
                        break
                    a_turn = (board.turn == chess.WHITE) == a_white
                    current = engine_a if a_turn else engine_b
                    try:
                        move = current.best_move(board, args.movetime_ms, nodes_per_move)
                    except Exception as exc:
                        result = ("0-1" if a_white else "1-0") if a_turn else ("1-0" if a_white else "0-1")
                        termination = f"engine_error:{type(exc).__name__}:{exc}"
                        break
                    if move is None or move not in board.legal_moves:
                        result = ("0-1" if a_white else "1-0") if a_turn else ("1-0" if a_white else "0-1")
                        termination = "illegal_or_missing_move"
                        break
                    board.push(move)
                    node = node.add_variation(move)
                else:
                    result, termination = result_at_ply_limit(board)

                game.headers["Result"] = result
                game.headers["Termination"] = termination

                if result == "1/2-1/2":
                    points_a = points_b = 0.5
                else:
                    a_won = (result == "1-0") == a_white
                    points_a, points_b = (1.0, 0.0) if a_won else (0.0, 1.0)
                score_a += points_a
                score_b += points_b
                rows.append({
                    "game": game_number,
                    "opening": opening_name,
                    "engine_a_color": "White" if a_white else "Black",
                    "result": result,
                    "engine_a_points": points_a,
                    "engine_a_total": score_a,
                    "engine_b_total": score_b,
                    "termination": termination,
                    "plies": len(board.move_stack),
                })
                with pgn_path.open("a", encoding="utf-8") as output:
                    exporter = chess.pgn.StringExporter(headers=True, variations=False, comments=False)
                    output.write(game.accept(exporter) + "\n\n")
                print(f"{game_number:02d}/{args.opening_limit*2} {opening_name:24s} {result:7s} ({score_a:.1f}-{score_b:.1f}) {termination}", flush=True)
    finally:
        engine_a.close()
        if engine_b is not None:
            engine_b.close()

    if rows:
        with csv_path.open("w", newline="", encoding="utf-8") as output:
            writer = csv.DictWriter(output, fieldnames=list(rows[0]))
            writer.writeheader()
            writer.writerows(rows)
    games = len(rows)
    total = score_a + score_b
    summary = {
        "games": games,
        "engine_a": args.name_a,
        "engine_b": args.name_b,
        "nodes_per_move": nodes_per_move,
        "movetime_ms": args.movetime_ms if nodes_per_move <= 0 else None,
        "engine_a_score": score_a,
        "engine_b_score": score_b,
        "engine_a_percent": (100.0 * score_a / total) if total else 0.0,
        "engine_a_wins": sum(row["engine_a_points"] == 1 for row in rows),
        "draws": sum(row["engine_a_points"] == 0.5 for row in rows),
        "engine_a_losses": sum(row["engine_a_points"] == 0 for row in rows),
        "elapsed_minutes": (time.monotonic() - started) / 60.0,
        "pgn": str(pgn_path),
        "csv": str(csv_path),
    }
    print("FINAL " + str(summary), flush=True)
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine-a", required=True)
    parser.add_argument("--engine-b", required=True)
    parser.add_argument("--name-a", default="Engine A")
    parser.add_argument("--name-b", default="Engine B")
    parser.add_argument("--hash-mb", type=int, default=64)
    parser.add_argument("--movetime-ms", type=int, default=250)
    parser.add_argument("--nodes-per-move", type=int, default=0,
                        help="Use a fixed UCI node budget per move instead of wall-clock time")
    parser.add_argument("--max-plies", type=int, default=240)
    parser.add_argument("--opening-limit", type=int, default=20)
    parser.add_argument("--option-a", action="append", default=[])
    parser.add_argument("--option-b", action="append", default=[])
    parser.add_argument("--cwd-a")
    parser.add_argument("--cwd-b")
    parser.add_argument("--output-prefix", default="results/match")
    args = parser.parse_args()
    if not 1 <= args.opening_limit <= len(OPENINGS):
        parser.error(f"--opening-limit must be between 1 and {len(OPENINGS)}")
    if args.movetime_ms < 1:
        parser.error("--movetime-ms must be positive")
    if args.nodes_per_move < 0:
        parser.error("--nodes-per-move cannot be negative")
    play(args)


if __name__ == "__main__":
    main()
