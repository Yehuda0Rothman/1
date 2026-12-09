#!/usr/bin/env python3
"""Deep-review mate-score transitions not included in the first Stockfish D20 sample."""
from __future__ import annotations
import argparse, csv
from pathlib import Path
import chess, chess.engine
from analyze_stockfish import (
    BETTER_MOVE_THRESHOLD_CP, BLUNDER_THRESHOLD_CP, INACCURACY_THRESHOLD_CP,
    MATE_REVIEW_CLASSES, MISTAKE_THRESHOLD_CP, format_eval, pv_san,
    review_position, write_csv,
)


def assess(best_cp, best_mate, played_cp, played_mate, same_move, cp_loss):
    if same_move: return "same_as_stockfish_best"
    if cp_loss is not None:
        if cp_loss >= BLUNDER_THRESHOLD_CP: return "confirmed_blunder"
        if cp_loss >= MISTAKE_THRESHOLD_CP: return "confirmed_mistake"
        if cp_loss >= INACCURACY_THRESHOLD_CP: return "confirmed_inaccuracy"
        if cp_loss <= -BETTER_MOVE_THRESHOLD_CP: return "played_move_scores_better"
        return "small_or_no_cp_loss"
    if best_cp is not None and played_mate is not None:
        if played_mate < 0: return "played_move_allows_forced_mate"
        if played_mate > 0: return "played_move_still_winning_by_mate"
    if best_mate is not None and played_cp is not None:
        if best_mate > 0: return "missed_forced_mate_but_position_still_cp_winning"
        return "avoided_forced_mate"
    if best_mate is not None and played_mate is not None:
        if best_mate > 0 and played_mate > 0: return "mate_still_forced_after_move"
        if best_mate < 0 and played_mate < 0: return "position_still_lost_to_mate"
        if best_mate > 0 and played_mate < 0: return "turned_mate_win_into_mate_loss"
        if best_mate < 0 and played_mate > 0: return "escaped_forced_mate"
    return "mate_transition_needs_manual_review"

def read_csv(path):
    with path.open(newline="", encoding="utf-8") as f: return list(csv.DictReader(f))


def add_review_arguments(parser: argparse.ArgumentParser) -> None:
    parser.add_argument("--input-dir", type=Path, required=True)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--depth", type=int, default=20)
    parser.add_argument("--threads", type=int, default=2)
    parser.add_argument("--hash", type=int, default=512)


def load_review_inputs(input_dir: Path) -> tuple[list[dict[str, str]], set[tuple[int, int]]]:
    moves = read_csv(input_dir / "moves.csv")
    prior = read_csv(input_dir / "critical-move-review.csv")
    seen = {(int(row["game"]), int(row["ply"])) for row in prior}
    return moves, seen


def select_unreviewed_cp_losses(moves: list[dict[str, str]], seen: set[tuple[int, int]],
                                threshold_cp: int) -> list[dict[str, str]]:
    candidates = [
        row for row in moves
        if row["eval_loss_cp"] != ""
        and int(row["eval_loss_cp"]) >= threshold_cp
        and (int(row["game"]), int(row["ply"])) not in seen
    ]
    candidates.sort(key=lambda row: int(row["eval_loss_cp"]), reverse=True)
    return candidates


def write_assessment_table(output, results):
    counts = {}
    for row in results:
        assessment = row["assessment"]
        counts[assessment] = counts.get(assessment, 0) + 1
    output.write("| Assessment | Count |\n|---|---:|\n")
    for name, count in sorted(counts.items()):
        output.write(f"| {name} | {count} |\n")


def review_candidates(engine_path, candidates, depth, threads, hash_mb,
                      progress_field="ply", start_message=""):
    engine = chess.engine.SimpleEngine.popen_uci(str(engine_path.resolve()), timeout=600)
    results = []
    try:
        engine.configure({"Threads": threads, "Hash": hash_mb})
        engine_name = engine.id.get("name", "Stockfish")
        print(f"{engine_name}: {start_message}", flush=True)
        for index, row in enumerate(candidates, 1):
            board = chess.Board(row["fen_before"])
            played = chess.Move.from_uci(row["uci"])
            review = review_position(engine, board, played, depth)
            best = review["best"]
            actual = review["played"]
            best_cp, best_mate = review["best_cp"], review["best_mate"]
            actual_cp, actual_mate = review["played_cp"], review["played_mate"]
            best_move = review["best_move"]
            same_move = review["same_move"]
            cp_loss = review["cp_loss"]

            results.append({
                "game": row["game"],
                "opening": row["opening"],
                "ply": row["ply"],
                "move_number": row["move_number"],
                "player": row["player"],
                "color": row["color"],
                "played_move": row["move"],
                "depth15_best_move": row["stockfish_best"],
                "depth15_loss_cp": row.get("eval_loss_cp", ""),
                "depth15_classification": row.get("classification", ""),
                "depth15_eval_before": row["eval_before"],
                "depth15_eval_after": row["eval_after"],
                "review_depth": depth,
                "review_best_move": board.san(best_move) if best_move else "",
                "review_best_move_played": int(same_move),
                "review_best_eval": format_eval(best_cp, best_mate),
                "review_played_eval": format_eval(actual_cp, actual_mate),
                "review_loss_cp": "" if cp_loss is None else cp_loss,
                "assessment": assess(best_cp, best_mate, actual_cp, actual_mate, same_move, cp_loss),
                "review_best_pv": pv_san(board, best.get("pv", [])),
                "review_played_pv": pv_san(board, actual.get("pv", [])),
            })
            print(
                f"Reviewed {index}/{len(candidates)}: game {row['game']} "
                f"{progress_field} {row[progress_field]} -> {results[-1]['assessment']}",
                flush=True,
            )
    finally:
        engine.quit()
    return engine_name, results


def main():
    p=argparse.ArgumentParser(description=__doc__)
    add_review_arguments(p)
    a=p.parse_args()
    moves, seen = load_review_inputs(a.input_dir)
    candidates=[r for r in moves if r["classification"] in MATE_REVIEW_CLASSES and (int(r["game"]),int(r["ply"])) not in seen]
    a.output.mkdir(parents=True,exist_ok=True)
    engine_name, results = review_candidates(
        a.engine, candidates, a.depth, a.threads, a.hash,
        progress_field="ply",
        start_message=f"{len(candidates)} remaining positions at depth {a.depth}",
    )
    write_csv(a.output/"remaining-mate-transition-review.csv",results)
    with (a.output/"summary.md").open("w",encoding="utf-8") as f:
        f.write(f"# Remaining Stockfish mate-transition review\n\n- Engine: {engine_name}\n- Search depth: {a.depth}\n- Remaining positions checked: {len(results)}\n\n")
        write_assessment_table(f, results)
        f.write("\nSame-root comparison: when the unrestricted best move is the played move, CP loss is set to zero to avoid independent-search noise. Mate distances remain separate from centipawns.\n")
    print(f"Completed review of {len(results)} positions.",flush=True)
    return 0

if __name__=="__main__": raise SystemExit(main())
