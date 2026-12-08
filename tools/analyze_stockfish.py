#!/usr/bin/env python3
"""Analyze every played position in the V32 paired match with Stockfish."""
from __future__ import annotations

import argparse
import csv
import statistics
from collections import defaultdict
from pathlib import Path

import chess
import chess.engine
import chess.pgn

MATE_SCORE = 30_000


def score_cp(pov_score: chess.engine.PovScore, color: chess.Color) -> int:
    value = pov_score.pov(color).score(mate_score=MATE_SCORE)
    return 0 if value is None else int(value)


def classify(loss: int, mate_related: bool) -> str:
    if mate_related and loss >= 100:
        return "blunder"
    if loss >= 200:
        return "blunder"
    if loss >= 100:
        return "mistake"
    if loss >= 50:
        return "inaccuracy"
    if loss <= -50:
        return "good"
    return "best_or_close"


def fmt_score(value: int) -> str:
    if value >= MATE_SCORE:
        return "mate+"
    if value <= -MATE_SCORE:
        return "mate-"
    return f"{value / 100:+.2f}"


def write_csv(path: Path, rows: list[dict]) -> None:
    if not rows:
        return
    with path.open("w", newline="", encoding="utf-8") as output:
        writer = csv.DictWriter(output, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pgn", type=Path, required=True)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--output", type=Path, default=Path("stockfish-depth15"))
    parser.add_argument("--depth", type=int, default=15)
    parser.add_argument("--threads", type=int, default=2)
    parser.add_argument("--hash", type=int, default=256)
    args = parser.parse_args()

    args.output.mkdir(parents=True, exist_ok=True)
    move_rows: list[dict] = []
    game_rows: list[dict] = []
    player_rows: dict[str, list[dict]] = defaultdict(list)
    game_count = 0

    engine = chess.engine.SimpleEngine.popen_uci(str(args.engine.resolve()), timeout=600)
    try:
        engine.configure({"Threads": args.threads, "Hash": args.hash})
        print(f"Engine: {engine.id.get('name', 'Stockfish')}", flush=True)
        print(f"Settings: depth={args.depth}, threads={args.threads}, hash={args.hash} MB", flush=True)

        with args.pgn.open("r", encoding="utf-8") as pgn_file:
            while game := chess.pgn.read_game(pgn_file):
                game_count += 1
                white = game.headers.get("White", "White")
                black = game.headers.get("Black", "Black")
                opening = game.headers.get("Opening", "Unknown")
                result = game.headers.get("Result", "*")
                termination = game.headers.get("Termination", "")
                board = game.board()
                pre_info = engine.analyse(board, chess.engine.Limit(depth=args.depth))
                depth_samples: list[int] = []
                loss_samples: dict[str, list[int]] = defaultdict(list)
                counts: dict[str, dict[str, int]] = defaultdict(lambda: defaultdict(int))
                ply_count = 0

                for move in game.mainline_moves():
                    ply_count += 1
                    mover = board.turn
                    player = white if mover == chess.WHITE else black
                    san = board.san(move)
                    before_cp = score_cp(pre_info["score"], mover)
                    best_move = pre_info.get("pv", [None])[0]
                    best_uci = best_move.uci() if best_move else ""
                    best_san = board.san(best_move) if best_move and best_move in board.legal_moves else ""
                    before_depth = int(pre_info.get("depth", 0))
                    depth_samples.append(before_depth)

                    board.push(move)
                    post_info = engine.analyse(board, chess.engine.Limit(depth=args.depth))
                    after_cp = score_cp(post_info["score"], mover)
                    after_depth = int(post_info.get("depth", 0))
                    depth_samples.append(after_depth)

                    loss = before_cp - after_cp
                    mate_related = abs(before_cp) >= MATE_SCORE or abs(after_cp) >= MATE_SCORE
                    severity = classify(loss, mate_related)
                    player_rows[player].append({
                        "loss_cp": loss,
                        "best_match": move == best_move,
                        "severity": severity,
                        "color": "White" if mover == chess.WHITE else "Black",
                    })
                    loss_samples[player].append(loss)
                    counts[player][severity] += 1
                    move_rows.append({
                        "game": game_count,
                        "opening": opening,
                        "ply": ply_count,
                        "move_number": (ply_count + 1) // 2,
                        "color": "White" if mover == chess.WHITE else "Black",
                        "player": player,
                        "move": san,
                        "uci": move.uci(),
                        "stockfish_best": best_san,
                        "stockfish_best_uci": best_uci,
                        "best_move_played": int(move == best_move),
                        "eval_before_pov_mover": fmt_score(before_cp),
                        "eval_after_pov_mover": fmt_score(after_cp),
                        "eval_loss_cp": loss,
                        "classification": severity,
                        "depth_before": before_depth,
                        "depth_after": after_depth,
                        "pv_before": " ".join(m.uci() for m in pre_info.get("pv", [])),
                        "pv_after": " ".join(m.uci() for m in post_info.get("pv", [])),
                    })
                    pre_info = post_info

                for player in (white, black):
                    samples = loss_samples[player]
                    if not samples:
                        continue
                    game_rows.append({
                        "game": game_count,
                        "opening": opening,
                        "player": player,
                        "color": "White" if player == white else "Black",
                        "result": result,
                        "termination": termination,
                        "moves": len(samples),
                        "mean_loss_cp": round(statistics.mean(max(0, x) for x in samples), 1),
                        "median_loss_cp": round(statistics.median(samples), 1),
                        "inaccuracies": counts[player]["inaccuracy"],
                        "mistakes": counts[player]["mistake"],
                        "blunders": counts[player]["blunder"],
                        "best_move_rate_pct": round(
                            100 * sum(1 for row in player_rows[player][-len(samples):] if row["best_match"]) / len(samples), 1
                        ),
                    })

                if game_count % 5 == 0:
                    print(f"Analyzed {game_count}/40 games ({len(move_rows)} plies)", flush=True)
    finally:
        engine.quit()

    write_csv(args.output / "moves.csv", move_rows)
    write_csv(args.output / "game-player-summary.csv", game_rows)

    aggregate = []
    for player, rows in sorted(player_rows.items()):
        losses = [max(0, row["loss_cp"]) for row in rows]
        raw_losses = [row["loss_cp"] for row in rows]
        aggregate.append({
            "player": player,
            "moves": len(rows),
            "mean_positive_loss_cp": round(statistics.mean(losses), 1) if losses else 0,
            "median_signed_loss_cp": round(statistics.median(raw_losses), 1) if raw_losses else 0,
            "best_move_rate_pct": round(100 * sum(row["best_match"] for row in rows) / len(rows), 1),
            "inaccuracies_50_99": sum(row["severity"] == "inaccuracy" for row in rows),
            "mistakes_100_199": sum(row["severity"] == "mistake" for row in rows),
            "blunders_200_plus": sum(row["severity"] == "blunder" for row in rows),
        })

    summary_path = args.output / "summary.md"
    with summary_path.open("w", encoding="utf-8") as output:
        output.write(f"# Stockfish {args.depth} analysis of V32 paired match\n\n")
        output.write(f"- Games: {game_count}\n- Analyzed plies: {len(move_rows)}\n")
        output.write(f"- Engine: {engine.id.get('name', 'Stockfish 19')}\n")
        output.write(f"- Search depth: {args.depth}\n- Threads: {args.threads}\n- Hash: {args.hash} MB\n\n")
        output.write("## Aggregate player statistics\n\n")
        output.write("| Player | Moves | Mean positive loss (cp) | Best move rate | Inaccuracies | Mistakes | Blunders |\n")
        output.write("|---|---:|---:|---:|---:|---:|---:|\n")
        for row in aggregate:
            output.write(
                f"| {row['player']} | {row['moves']} | {row['mean_positive_loss_cp']} | "
                f"{row['best_move_rate_pct']}% | {row['inaccuracies_50_99']} | "
                f"{row['mistakes_100_199']} | {row['blunders_200_plus']} |\n"
            )

        notable = [r for r in move_rows if r["eval_loss_cp"] >= 100]
        notable.sort(key=lambda r: r["eval_loss_cp"], reverse=True)
        output.write("\n## Largest evaluation losses\n\n")
        output.write("| Game | Opening | Player | Move | Stockfish best | Loss | Classification |\n")
        output.write("|---:|---|---|---|---|---:|---|\n")
        for row in notable[:40]:
            output.write(
                f"| {row['game']} | {row['opening']} | {row['player']} | "
                f"{row['move']} | {row['stockfish_best']} | {row['eval_loss_cp']} cp | "
                f"{row['classification']} |\n"
            )

        output.write("\n## Per-player notes\n\n")
        for row in aggregate:
            output.write(
                f"- **{row['player']}**: {row['moves']} moves, {row['mean_positive_loss_cp']} cp "
                f"average positive loss per move, {row['best_move_rate_pct']}% of Stockfish's "
                f"top choices played, {row['inaccuracies_50_99']} inaccuracies, "
                f"{row['mistakes_100_199']} mistakes and {row['blunders_200_plus']} blunders.\n"
            )

    print(f"Completed: {game_count} games, {len(move_rows)} plies", flush=True)
    for row in aggregate:
        print(row, flush=True)
    print(f"Report: {summary_path}", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
