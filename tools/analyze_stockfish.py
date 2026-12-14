#!/usr/bin/env python3
"""Stockfish analysis of played positions; mate scores stay separate from centipawns."""
from __future__ import annotations
import argparse, csv, statistics
from contextlib import contextmanager
from collections import defaultdict
from pathlib import Path
import chess, chess.engine, chess.pgn

INACCURACY_THRESHOLD_CP = 50
MISTAKE_THRESHOLD_CP = 100
BLUNDER_THRESHOLD_CP = 200
BETTER_MOVE_THRESHOLD_CP = 50

MATE_REVIEW_CLASSES = frozenset({
    "possible_mate_blunder",
    "missed_forced_mate",
    "mate_swing",
    "mate_found_after_best_move",
})


@contextmanager
def configured_stockfish_engine(engine_path, threads, hash_mb):
    """Open Stockfish with the shared settings and always close the process."""
    engine = chess.engine.SimpleEngine.popen_uci(str(engine_path.resolve()), timeout=600)
    try:
        engine.configure({"Threads": threads, "Hash": hash_mb})
        yield engine
    finally:
        engine.quit()


def split_score(pov_score, color):
    score = pov_score.pov(color)
    mate = score.mate()
    return (None, int(mate)) if mate is not None else (score.score(), None)

def format_eval(cp, mate):
    return f"M{mate:+d}" if mate is not None else ("n/a" if cp is None else f"{cp / 100:+.2f}")

def classify(loss, before_mate, after_mate, best_played):
    if loss is not None:
        if loss >= BLUNDER_THRESHOLD_CP: return "blunder"
        if loss >= MISTAKE_THRESHOLD_CP: return "mistake"
        if loss >= INACCURACY_THRESHOLD_CP: return "inaccuracy"
        if loss <= -BETTER_MOVE_THRESHOLD_CP: return "good"
        return "best_or_close"
    if before_mate is not None:
        if before_mate > 0 and after_mate is None: return "missed_forced_mate"
        if before_mate > 0 and after_mate is not None and after_mate < 0: return "mate_swing"
        if before_mate < 0 and after_mate is not None and after_mate < 0: return "already_mated_position"
        if before_mate < 0: return "escaped_mate"
        if before_mate > 0 and after_mate is not None and after_mate > 0: return "mate_still_forced"
    if after_mate is not None and after_mate < 0:
        return "mate_found_after_best_move" if best_played else "possible_mate_blunder"
    if after_mate is not None and after_mate > 0: return "forced_mate_found"
    return "mate_transition_unclassified"

def pv_san(board, pv, n=14):
    b, out = board.copy(), []
    for move in pv[:n]:
        if move not in b.legal_moves: break
        out.append(b.san(move)); b.push(move)
    return " ".join(out)

def write_csv(path, rows):
    if not rows:
        path.write_text("", encoding="utf-8"); return
    with path.open("w", newline="", encoding="utf-8") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0])); w.writeheader(); w.writerows(rows)

def comparison_cp_loss(best_cp, played_cp, same_move):
    if same_move:
        return 0
    if best_cp is None or played_cp is None:
        return None
    return best_cp - played_cp


def review_position(engine, board, played_move, depth):
    """Compare the unrestricted best move with the move actually played."""
    limit = chess.engine.Limit(depth=depth)
    best = engine.analyse(board, limit)
    played = engine.analyse(board, limit, root_moves=[played_move])
    best_cp, best_mate = split_score(best["score"], board.turn)
    played_cp, played_mate = split_score(played["score"], board.turn)
    best_move = best.get("pv", [None])[0]
    same_move = best_move == played_move
    return {
        "best": best,
        "played": played,
        "best_move": best_move,
        "best_cp": best_cp,
        "best_mate": best_mate,
        "played_cp": played_cp,
        "played_mate": played_mate,
        "same_move": same_move,
        "cp_loss": comparison_cp_loss(best_cp, played_cp, same_move),
    }


def summarize_player_rows(rows):
    cp_rows = [row for row in rows if row["loss_cp"] is not None]
    positive_losses = [max(0, row["loss_cp"]) for row in cp_rows]
    move_count = len(rows)
    return {
        "moves": move_count,
        "cp_scored": len(cp_rows),
        "mean_positive_loss_cp": round(statistics.mean(positive_losses), 1) if positive_losses else 0,
        "best_move_rate_pct": round(100 * sum(row["best"] for row in rows) / move_count, 1) if move_count else 0,
        "inaccuracies": sum(row["class"] == "inaccuracy" for row in rows),
        "mistakes": sum(row["class"] == "mistake" for row in rows),
        "blunders": sum(row["class"] == "blunder" for row in rows),
        "mate_transitions": sum(row["loss_cp"] is None for row in rows),
        "possible_mate_blunders": sum(row["class"] == "possible_mate_blunder" for row in rows),
    }


def deep_review(engine, rows, depth, top):
    cp = [r for r in rows if r["eval_loss_cp"] != "" and int(r["eval_loss_cp"]) >= 100]
    cp.sort(key=lambda r: int(r["eval_loss_cp"]), reverse=True)
    mates = [r for r in rows if r["classification"] in MATE_REVIEW_CLASSES]
    chosen = cp[:top]; seen = {(r["game"],r["ply"]) for r in chosen}
    for r in mates:
        if (r["game"],r["ply"]) not in seen:
            chosen.append(r); seen.add((r["game"],r["ply"]))
    out = []
    for i, r in enumerate(chosen, 1):
        b = chess.Board(r["fen_before"]); move = chess.Move.from_uci(r["uci"])
        review = review_position(engine, b, move, depth)
        best, played = review["best"], review["played"]
        bc, bm = review["best_cp"], review["best_mate"]
        pc, pm = review["played_cp"], review["played_mate"]
        bestmove = review["best_move"]
        same_move = review["same_move"]
        review_loss = review["cp_loss"]
        out.append({
            "game":r["game"],"opening":r["opening"],"ply":r["ply"],"move_number":r["move_number"],
            "player":r["player"],"color":r["color"],"played_move":r["move"],
            "depth15_best":r["stockfish_best"],"depth15_loss_cp":r["eval_loss_cp"],
            "depth15_classification":r["classification"],"review_depth":depth,
            "review_best_move":b.san(bestmove) if bestmove else "",
            "review_best_move_played":int(same_move),
            "review_best_eval":format_eval(bc,bm),"review_played_eval":format_eval(pc,pm),
            "review_loss_cp":"" if review_loss is None else review_loss,
            "review_best_pv":pv_san(b,best.get("pv",[])),
            "review_played_pv":pv_san(b,played.get("pv",[]))
        })
        print(f"Deep review {i}/{len(chosen)}: game {r['game']} ply {r['ply']}",flush=True)
    return out

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--pgn",type=Path,required=True); p.add_argument("--engine",type=Path,required=True)
    p.add_argument("--output",type=Path,default=Path("stockfish-depth15"))
    p.add_argument("--depth",type=int,default=15); p.add_argument("--threads",type=int,default=2)
    p.add_argument("--hash",type=int,default=512); p.add_argument("--review-depth",type=int,default=20)
    p.add_argument("--review-top",type=int,default=30); a=p.parse_args()
    a.output.mkdir(parents=True,exist_ok=True)
    moves=[]; game_rows=[]; player_rows=defaultdict(list); games=0
    with configured_stockfish_engine(a.engine, a.threads, a.hash) as engine:
        # Save metadata before leaving the context, otherwise engine.id raises EngineTerminatedError.
        engine_name=engine.id.get("name","Stockfish")
        print(f"Engine: {engine_name}; depth={a.depth}; threads={a.threads}; hash={a.hash} MB",flush=True)
        with a.pgn.open(encoding="utf-8") as f:
            while game:=chess.pgn.read_game(f):
                games+=1; white=game.headers.get("White","White"); black=game.headers.get("Black","Black")
                opening=game.headers.get("Opening","Unknown"); board=game.board()
                pre=engine.analyse(board,chess.engine.Limit(depth=a.depth))
                per_game=defaultdict(list); ply=0
                for move in game.mainline_moves():
                    ply+=1; color=board.turn; player=white if color else black
                    san=board.san(move); fen=board.fen()
                    bcp,bmate=split_score(pre["score"],color); bestmove=pre.get("pv",[None])[0]
                    bestsan=board.san(bestmove) if bestmove and bestmove in board.legal_moves else ""
                    bestplayed=move==bestmove; db=int(pre.get("depth",0))
                    pv_before = pv_san(board, pre.get("pv", []))
                    board.push(move); post=engine.analyse(board,chess.engine.Limit(depth=a.depth))
                    acp,amate=split_score(post["score"],color); da=int(post.get("depth",0))
                    loss=bcp-acp if bcp is not None and acp is not None else None
                    cls=classify(loss,bmate,amate,bestplayed)
                    row={"loss_cp":loss,"best":bestplayed,"class":cls}
                    per_game[player].append(row); player_rows[player].append(row)
                    moves.append({
                        "game":games,"opening":opening,"ply":ply,"move_number":(ply+1)//2,
                        "color":"White" if color else "Black","player":player,"move":san,"uci":move.uci(),
                        "stockfish_best":bestsan,"stockfish_best_uci":bestmove.uci() if bestmove else "",
                        "best_move_played":int(bestplayed),"eval_before":format_eval(bcp,bmate),
                        "eval_after":format_eval(acp,amate),"eval_before_cp":"" if bcp is None else bcp,
                        "eval_after_cp":"" if acp is None else acp,"eval_before_mate":"" if bmate is None else bmate,
                        "eval_after_mate":"" if amate is None else amate,"eval_loss_cp":"" if loss is None else loss,
                        "classification":cls,"depth_before":db,"depth_after":da,
                        "pv_before":pv_before,
                        "pv_after":pv_san(board,post.get("pv",[])),"fen_before":fen,"fen_after":board.fen()
                    })
                    pre=post
                for player, rows in per_game.items():
                    summary = summarize_player_rows(rows)
                    game_rows.append({
                        "game": games,
                        "opening": opening,
                        "player": player,
                        "moves": summary["moves"],
                        "cp_scored_moves": summary["cp_scored"],
                        "mean_positive_loss_cp": summary["mean_positive_loss_cp"],
                        "inaccuracies": summary["inaccuracies"],
                        "mistakes": summary["mistakes"],
                        "blunders": summary["blunders"],
                        "mate_transitions": summary["mate_transitions"],
                        "best_move_rate_pct": summary["best_move_rate_pct"],
                    })
                if games%5==0: print(f"Analyzed {games}/40 games ({len(moves)} plies)",flush=True)
        reviewed=deep_review(engine,moves,a.review_depth,a.review_top)
    write_csv(a.output/"moves.csv",moves); write_csv(a.output/"game-player-summary.csv",game_rows)
    write_csv(a.output/"critical-move-review.csv",reviewed)
    agg = [
        {"player": player, **summarize_player_rows(rows)}
        for player, rows in sorted(player_rows.items())
    ]
    with (a.output/"summary.md").open("w",encoding="utf-8") as f:
        f.write(f"# Stockfish 19 analysis at depth {a.depth} of V32 paired match\n\n- Games: {games}\n- Analyzed plies: {len(moves)}\n- Engine: {engine_name}\n- Deep review depth: {a.review_depth} ({len(reviewed)} positions)\n\n")
        f.write("Mate scores are shown as M+n/M-n, never converted to centipawns. CP-loss classes are counted only when both evaluations are ordinary CP scores.\n\n")
        f.write("| Player | Moves | CP scored | Mean positive loss (cp) | Best-move rate | Inaccuracies | Mistakes | Blunders | Mate transitions |\n|---|---:|---:|---:|---:|---:|---:|---:|---:|\n")
        for r in agg: f.write(f"| {r['player']} | {r['moves']} | {r['cp_scored']} | {r['mean_positive_loss_cp']} | {r['best_move_rate_pct']}% | {r['inaccuracies']} | {r['mistakes']} | {r['blunders']} | {r['mate_transitions']} |\n")
        top=[r for r in moves if r["eval_loss_cp"]!="" and int(r["eval_loss_cp"])>=100]
        top.sort(key=lambda r:int(r["eval_loss_cp"]),reverse=True)
        f.write("\n## Largest centipawn losses\n\n| Game | Opening | Player | Move | Best move | Loss | Best played? |\n|---:|---|---|---|---|---:|---|\n")
        for r in top[:40]: f.write(f"| {r['game']} | {r['opening']} | {r['player']} | {r['move']} | {r['stockfish_best']} | {r['eval_loss_cp']} cp | {'yes' if r['best_move_played']==1 else 'no'} |\n")
        f.write("\n## Deeper review\n\nSee critical-move-review.csv for same-root depth-20 comparisons and SAN variations. Large losses are confirmed only when the deeper search still shows a substantial gap.\n\n")
        f.write("Thresholds: inaccuracy 50–99 cp; mistake 100–199 cp; blunder 200+ cp. Mate transitions are separate. Depth-limited evaluations can have horizon effects.\n")
    print(f"Completed {games} games / {len(moves)} plies; report: {a.output/'summary.md'}",flush=True)
    for r in agg: print(r,flush=True)
    return 0

if __name__=="__main__": raise SystemExit(main())
