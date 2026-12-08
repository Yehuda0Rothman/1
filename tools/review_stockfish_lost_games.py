#!/usr/bin/env python3
"""Depth-20 review of V32 pawn-structure moves in games it ultimately lost."""
from __future__ import annotations
import argparse
from pathlib import Path
import chess.pgn
from review_stockfish_transitions import read_csv, review_candidates, write_csv

def candidate_lost_games(pgn_path):
    lost=set()
    with pgn_path.open(encoding="utf-8") as f:
        game_number=0
        while game:=chess.pgn.read_game(f):
            game_number+=1
            white=game.headers.get("White","")
            black=game.headers.get("Black","")
            result=game.headers.get("Result","*")
            candidate_color="White" if white=="V32 pawn-structure" else "Black" if black=="V32 pawn-structure" else None
            if candidate_color=="White" and result=="0-1":
                lost.add(game_number)
            elif candidate_color=="Black" and result=="1-0":
                lost.add(game_number)
    return lost

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--input-dir",type=Path,required=True)
    p.add_argument("--pgn",type=Path,required=True)
    p.add_argument("--engine",type=Path,required=True)
    p.add_argument("--output",type=Path,required=True)
    p.add_argument("--threshold-cp",type=int,default=200)
    p.add_argument("--depth",type=int,default=20)
    p.add_argument("--threads",type=int,default=2)
    p.add_argument("--hash",type=int,default=512)
    a=p.parse_args()
    moves=read_csv(a.input_dir/"moves.csv")
    prior=read_csv(a.input_dir/"critical-move-review.csv")
    seen={(int(r["game"]),int(r["ply"])) for r in prior}
    lost_games=candidate_lost_games(a.pgn)
    candidates=[
        r for r in moves
        if r["player"]=="V32 pawn-structure"
        and int(r["game"]) in lost_games
        and r["eval_loss_cp"]!=""
        and int(r["eval_loss_cp"])>=a.threshold_cp
        and (int(r["game"]),int(r["ply"])) not in seen
    ]
    candidates.sort(key=lambda r:int(r["eval_loss_cp"]),reverse=True)
    a.output.mkdir(parents=True,exist_ok=True)
    engine_name, results = review_candidates(
        a.engine, candidates, a.depth, a.threads, a.hash,
        progress_field="move_number",
        start_message=(
            f"{len(candidates)} candidate moves in lost games, "
            f"threshold {a.threshold_cp} cp, depth {a.depth}"
        ),
    )
    write_csv(a.output/"candidate-lost-game-review.csv",results)
    counts={}
    for row in results: counts[row["assessment"]]=counts.get(row["assessment"],0)+1
    with (a.output/"summary.md").open("w",encoding="utf-8") as f:
        f.write("# V32 candidate: D20 review of moves in lost games\n\n")
        f.write(f"- Engine: {engine_name}\n- Depth: {a.depth}\n- Candidate losses: {len(lost_games)} games\n")
        f.write(f"- D15 threshold: {a.threshold_cp} cp\n- Positions reviewed: {len(results)}\n\n")
        f.write("| Assessment | Count |\n|---|---:|\n")
        for name,count in sorted(counts.items()): f.write(f"| {name} | {count} |\n")
        f.write("\nThe review compares the best move and the played move from the same position. If the played move is also Stockfish's depth-20 best move, the loss is forced to zero to avoid independent-search noise. Mate scores remain separate from centipawns.\n")
    print(f"Completed {len(results)} positions in {len(lost_games)} lost games.",flush=True)
    return 0

if __name__=="__main__": raise SystemExit(main())
