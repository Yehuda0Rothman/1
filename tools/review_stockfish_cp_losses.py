#!/usr/bin/env python3
"""Depth-20 review of the largest ordinary centipawn losses from the V32 match."""
from __future__ import annotations
import argparse
from pathlib import Path
import chess
import chess.engine
from analyze_stockfish import format_eval, pv_san, split_score
from review_stockfish_transitions import assess, comparison_cp_loss, read_csv, write_csv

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
    engine=chess.engine.SimpleEngine.popen_uci(str(a.engine.resolve()),timeout=600)
    results=[]
    try:
        engine.configure({"Threads":a.threads,"Hash":a.hash})
        engine_name=engine.id.get("name","Stockfish")
        print(f"{engine_name}: reviewing {len(candidates)} unreviewed losses >= {a.threshold_cp} cp at depth {a.depth}",flush=True)
        for i,r in enumerate(candidates,1):
            board=chess.Board(r["fen_before"])
            played=chess.Move.from_uci(r["uci"])
            limit=chess.engine.Limit(depth=a.depth)
            best=engine.analyse(board,limit)
            actual=engine.analyse(board,limit,root_moves=[played])
            best_cp,best_mate=split_score(best["score"],board.turn)
            actual_cp,actual_mate=split_score(actual["score"],board.turn)
            best_move=best.get("pv",[None])[0]
            same=best_move==played
            cp_loss=comparison_cp_loss(best_cp,actual_cp,same)
            results.append({
                "game":r["game"],"opening":r["opening"],"ply":r["ply"],
                "move_number":r["move_number"],"player":r["player"],"color":r["color"],
                "played_move":r["move"],"depth15_best_move":r["stockfish_best"],
                "depth15_loss_cp":r["eval_loss_cp"],"depth15_eval_before":r["eval_before"],
                "depth15_eval_after":r["eval_after"],"review_depth":a.depth,
                "review_best_move":board.san(best_move) if best_move else "",
                "review_best_move_played":int(same),
                "review_best_eval":format_eval(best_cp,best_mate),
                "review_played_eval":format_eval(actual_cp,actual_mate),
                "review_loss_cp":"" if cp_loss is None else cp_loss,
                "assessment":assess(best_cp,best_mate,actual_cp,actual_mate,same,cp_loss),
                "review_best_pv":pv_san(board,best.get("pv",[])),
                "review_played_pv":pv_san(board,actual.get("pv",[])),
            })
            print(f"Reviewed {i}/{len(candidates)}: game {r['game']} ply {r['ply']} -> {results[-1]['assessment']}",flush=True)
    finally:
        engine.quit()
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
