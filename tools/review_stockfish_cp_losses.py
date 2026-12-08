#!/usr/bin/env python3
"""Depth-20 review of the largest ordinary centipawn losses from the V32 match."""
from __future__ import annotations
import argparse
from pathlib import Path
from review_stockfish_transitions import read_csv, review_candidates, write_csv

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--input-dir",type=Path,required=True)
    p.add_argument("--engine",type=Path,required=True)
    p.add_argument("--output",type=Path,required=True)
    p.add_argument("--threshold-cp",type=int,default=500)
    p.add_argument("--depth",type=int,default=20)
    p.add_argument("--threads",type=int,default=2)
    p.add_argument("--hash",type=int,default=512)
    a=p.parse_args()
    moves=read_csv(a.input_dir/"moves.csv")
    prior=read_csv(a.input_dir/"critical-move-review.csv")
    seen={(int(r["game"]),int(r["ply"])) for r in prior}
    candidates=[
        r for r in moves
        if r["eval_loss_cp"]!="" and int(r["eval_loss_cp"])>=a.threshold_cp
        and (int(r["game"]),int(r["ply"])) not in seen
    ]
    candidates.sort(key=lambda r:int(r["eval_loss_cp"]),reverse=True)
    a.output.mkdir(parents=True,exist_ok=True)
    engine_name, results = review_candidates(
        a.engine, candidates, a.depth, a.threads, a.hash,
        progress_field="ply",
        start_message=(
            f"reviewing {len(candidates)} unreviewed losses "
            f">= {a.threshold_cp} cp at depth {a.depth}"
        ),
    )
    write_csv(a.output/"large-cp-loss-review.csv",results)
    counts={}
    for row in results: counts[row["assessment"]]=counts.get(row["assessment"],0)+1
    with (a.output/"summary.md").open("w",encoding="utf-8") as f:
        f.write("# Remaining large CP-loss review\n\n")
        f.write(f"- Engine: {engine_name}\n- Depth: {a.depth}\n- Threshold: {a.threshold_cp} cp\n- Positions reviewed: {len(results)}\n\n")
        f.write("| Assessment | Count |\n|---|---:|\n")
        for name,count in sorted(counts.items()): f.write(f"| {name} | {count} |\n")
        f.write("\nA played move that matches Stockfish's unrestricted best move is assigned zero loss, avoiding independent-search noise. Mate distances are not converted into centipawns.\n")
    print(f"Completed {len(results)} reviews.",flush=True)
    return 0

if __name__=="__main__": raise SystemExit(main())
