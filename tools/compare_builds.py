#!/usr/bin/env python3
"""Compare two V32 UCI builds using identical node-limited searches."""
from __future__ import annotations

import argparse
import re
import statistics
import subprocess
import sys
import threading
from queue import Empty, Queue
from pathlib import Path

POSITIONS = [
    ("start", "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"),
    ("kiwipete", "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1"),
    ("perft-3", "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1"),
    ("perft-4", "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1"),
    ("perft-5", "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8"),
    ("perft-6", "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10"),
]

INFO = re.compile(
    r"\bdepth (\d+) nodes (\d+) time (\d+) score (cp|mate) (-?\d+)\b"
)


def read_line(lines: Queue[str | None], timeout: float = 180.0) -> str:
    try:
        line = lines.get(timeout=timeout)
    except Empty as error:
        raise TimeoutError("Timed out waiting for the engine") from error
    if line is None:
        raise RuntimeError("Engine closed its output unexpectedly")
    return line


def run_search(engine: Path, fen: str, node_limit: int) -> dict[str, int | str]:
    process = subprocess.Popen(
        [str(engine.resolve())],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        bufsize=1,
    )
    try:
        assert process.stdin is not None and process.stdout is not None
        lines: Queue[str | None] = Queue()

        def collect_output() -> None:
            for output_line in process.stdout:
                lines.put(output_line.rstrip("\r\n"))
            lines.put(None)

        threading.Thread(target=collect_output, daemon=True).start()
        process.stdin.write("uci\n")
        process.stdin.flush()
        while read_line(lines) != "uciok":
            pass
        process.stdin.write("isready\n")
        process.stdin.flush()
        while read_line(lines) != "readyok":
            pass

        process.stdin.write(f"position fen {fen}\ngo nodes {node_limit}\n")
        process.stdin.flush()
        info: dict[str, int | str] | None = None
        best_move = ""
        while True:
            line = read_line(lines)
            match = INFO.search(line)
            if match:
                info = {
                    "depth": int(match.group(1)),
                    "nodes": int(match.group(2)),
                    "time_ms": int(match.group(3)),
                    "score_type": match.group(4),
                    "score": int(match.group(5)),
                }
            if line.startswith("bestmove "):
                best_move = line.split()[1]
                break
        if info is None:
            raise RuntimeError(f"No final search info from {engine}: {best_move}")
        info["best_move"] = best_move
        return info
    finally:
        if process.poll() is None:
            assert process.stdin is not None
            process.stdin.write("quit\n")
            process.stdin.flush()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def outcome(result: dict[str, int | str]) -> tuple[int | str, ...]:
    return tuple(result[key] for key in ("depth", "nodes", "score_type", "score", "best_move"))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--baseline", type=Path, required=True)
    parser.add_argument("--candidate", type=Path, required=True)
    parser.add_argument("--nodes", type=int, default=500_000)
    parser.add_argument("--runs", type=int, default=5)
    args = parser.parse_args()

    if args.nodes < 100_000 or args.runs < 3:
        parser.error("Use at least 100,000 nodes and 3 paired runs")

    baseline_times: dict[str, list[int]] = {name: [] for name, _ in POSITIONS}
    candidate_times: dict[str, list[int]] = {name: [] for name, _ in POSITIONS}
    round_totals: list[tuple[int, int]] = []

    print(f"Node budget per search: {args.nodes:,}; paired runs: {args.runs}")
    print("Search output equivalence is checked for every position and run.", flush=True)

    for run_index in range(args.runs):
        base_total = 0
        candidate_total = 0
        for position_index, (name, fen) in enumerate(POSITIONS):
            order = ("baseline", "candidate")
            if (run_index + position_index) % 2:
                order = ("candidate", "baseline")
            results: dict[str, dict[str, int | str]] = {}
            for build in order:
                engine = args.baseline if build == "baseline" else args.candidate
                results[build] = run_search(engine, fen, args.nodes)

            base = results["baseline"]
            candidate = results["candidate"]
            if outcome(base) != outcome(candidate):
                print(
                    f"FAIL {name}, run {run_index + 1}: search results differ\n"
                    f"  baseline:  {base}\n  candidate: {candidate}",
                    file=sys.stderr,
                )
                return 1

            base_ms = int(base["time_ms"])
            candidate_ms = int(candidate["time_ms"])
            baseline_times[name].append(base_ms)
            candidate_times[name].append(candidate_ms)
            base_total += base_ms
            candidate_total += candidate_ms
        round_totals.append((base_total, candidate_total))
        print(
            f"Run {run_index + 1}/{args.runs}: baseline {base_total} ms; "
            f"candidate {candidate_total} ms",
            flush=True,
        )

    print("\nPer-position median search time:")
    for name, _ in POSITIONS:
        base_ms = statistics.median(baseline_times[name])
        candidate_ms = statistics.median(candidate_times[name])
        speedup = (base_ms / candidate_ms - 1.0) * 100.0 if candidate_ms else 0.0
        print(
            f"  {name:10s} baseline={base_ms:6.1f} ms "
            f"candidate={candidate_ms:6.1f} ms speedup={speedup:+.2f}%"
        )

    paired_speedups = [
        (base / candidate - 1.0) * 100.0
        for base, candidate in round_totals
        if candidate > 0
    ]
    print("\nOverall paired-run speedup (median): "
          f"{statistics.median(paired_speedups):+.2f}%")
    print("PASS: every search returned identical depth, nodes, score and best move.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
