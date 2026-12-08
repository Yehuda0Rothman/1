#!/usr/bin/env python3
"""Depth-20 review of V32 pawn-structure moves in games it ultimately lost."""
from __future__ import annotations
import argparse
from pathlib import Path
import chess
import chess.engine
import chess.pgn
from analyze_stockfish import format_eval, pv_san, split_score
from review_stockfish_transitions import assess, comparison_cp_loss, read_csv, write_csv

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
    engine=chess.engine.SimpleEngine.popen_uci(str(a.engine.resolve()),timeout=600)
    results=[]
    try:
        engine.configure({"Threads":a.threads,"Hash":a.hash})
        engine_name=engine.id.get("name","Stockfish")
        print(f"{engine_name}: {len(candidates)} candidate moves in lost games, threshold {a.threshold_cp} cp, depth {a.depth}",flush=True)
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
            print(f"Reviewed {i}/{len(candidates)}: game {r['game']} move {r['move_number']} -> {results[-1]['assessment']}",flush=True)
    finally:
        engine.quit()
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
