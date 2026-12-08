#!/usr/bin/env python3
"""Deep-review mate-score transitions not included in the first Stockfish D20 sample."""
from __future__ import annotations
import argparse, csv
from pathlib import Path
import chess, chess.engine
from analyze_stockfish import format_eval, pv_san, split_score

MATE_CLASSES = {"possible_mate_blunder", "missed_forced_mate", "mate_swing", "mate_found_after_best_move"}

def comparison_cp_loss(best_cp, played_cp, same_move):
    if same_move:
        return 0
    if best_cp is None or played_cp is None:
        return None
    return best_cp - played_cp

def assess(best_cp, best_mate, played_cp, played_mate, same_move, cp_loss):
    if same_move: return "same_as_stockfish_best"
    if cp_loss is not None:
        if cp_loss >= 200: return "confirmed_blunder"
        if cp_loss >= 100: return "confirmed_mistake"
        if cp_loss >= 50: return "confirmed_inaccuracy"
        if cp_loss <= -50: return "played_move_scores_better"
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

def write_csv(path, rows):
    if not rows:
        path.write_text("", encoding="utf-8"); return
    with path.open("w", newline="", encoding="utf-8") as f:
        w=csv.DictWriter(f,fieldnames=list(rows[0])); w.writeheader(); w.writerows(rows)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--input-dir",type=Path,required=True)
    p.add_argument("--engine",type=Path,required=True)
    p.add_argument("--output",type=Path,required=True)
    p.add_argument("--depth",type=int,default=20)
    p.add_argument("--threads",type=int,default=2)
    p.add_argument("--hash",type=int,default=512)
    a=p.parse_args()
    moves=read_csv(a.input_dir/"moves.csv")
    prior=read_csv(a.input_dir/"critical-move-review.csv")
    seen={(int(r["game"]),int(r["ply"])) for r in prior}
    candidates=[r for r in moves if r["classification"] in MATE_CLASSES and (int(r["game"]),int(r["ply"])) not in seen]
    a.output.mkdir(parents=True,exist_ok=True)
    engine=chess.engine.SimpleEngine.popen_uci(str(a.engine.resolve()),timeout=600)
    results=[]
    try:
        engine.configure({"Threads":a.threads,"Hash":a.hash})
        engine_name=engine.id.get("name","Stockfish")
        print(f"{engine_name}: {len(candidates)} remaining positions at depth {a.depth}",flush=True)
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
                "depth15_classification":r["classification"],"depth15_eval_before":r["eval_before"],
                "depth15_eval_after":r["eval_after"],"review_depth":a.depth,
                "review_best_move":board.san(best_move) if best_move else "",
                "review_best_move_played":int(same),
                "review_best_eval":format_eval(best_cp,best_mate),
                "review_played_eval":format_eval(actual_cp,actual_mate),
                "review_loss_cp":"" if cp_loss is None else cp_loss,
                "assessment":assess(best_cp,best_mate,actual_cp,actual_mate,same,cp_loss),
                "review_best_pv":pv_san(board,best.get("pv",[])),
                "review_played_pv":pv_san(board,actual.get("pv",[]))
            })
            print(f"Reviewed {i}/{len(candidates)}: game {r['game']} ply {r['ply']}",flush=True)
    finally:
        engine.quit()
    write_csv(a.output/"remaining-mate-transition-review.csv",results)
    counts={}
    for r in results: counts[r["assessment"]]=counts.get(r["assessment"],0)+1
    with (a.output/"summary.md").open("w",encoding="utf-8") as f:
        f.write(f"# Remaining Stockfish mate-transition review\n\n- Engine: {engine_name}\n- Search depth: {a.depth}\n- Remaining positions checked: {len(results)}\n\n")
        f.write("| Assessment | Count |\n|---|---:|\n")
        for name,count in sorted(counts.items()): f.write(f"| {name} | {count} |\n")
        f.write("\nSame-root comparison: when the unrestricted best move is the played move, CP loss is set to zero to avoid independent-search noise. Mate distances remain separate from centipawns.\n")
    print(f"Completed review of {len(results)} positions.",flush=True)
    return 0

if __name__=="__main__": raise SystemExit(main())
