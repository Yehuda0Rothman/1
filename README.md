# V32 Native Engine

Independent C++20 chess-engine core for V32. The native search is an alpha-beta engine with independently implemented techniques commonly used in strong engines.

## Search mechanisms

- Principal-variation search, iterative deepening, aspiration windows and a transposition table.
- Null-move pruning, static exchange evaluation (SEE), quiescence search and check extensions.
- Quiet-move learning: butterfly history, piece-to history, low-ply history, countermoves and gravity updates with maluses for failed alternatives.
- Tactical learning: capture history keyed by moving piece, destination, target safety and captured piece.
- Sequence learning: continuation histories for the previous move and for two- and four-ply contexts.
- Position-dependent learning: pawn-structure history and correction history.
- Pruning: history-aware late-move reductions, reverse futility pruning, razoring and late-move pruning.

External puzzle-move priors and ProbCut were tested in paired matches and removed after they scored worse than the corresponding versions without them. The engine does not load an external move database.

## Build and test

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DV32_BUILD_TESTS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

The native suite has three test targets: perft/state restoration, search and SEE.

## Strength measurements

The candidate without external move data and without ProbCut beat the archived V32 baseline in two independent 40-game matches, each using 20 paired-color openings and 250 ms per move:

- First match: **26–14 (65%)**; 14 wins, 24 draws, 2 losses.
- Clean repeat after removing the rejected integrations: **24–16 (60%)**; 13 wins, 22 draws, 5 losses.

These results support an improvement over the tested baseline under these conditions, but are not calibrated Elo estimates. The [repeat match and PGN/CSV artifact](https://github.com/Yehuda0Rothman/-/actions/runs/47986204653) and [search improvement report](V32-SEARCH-IMPROVEMENT-REPORT.md) retain the details.

## Development rules

- Keep V32 native independent from the existing V31 browser game.
- Test changes against the same baseline, time controls and opening suite.
- Count reductions in nodes as search efficiency, not proof of playing-strength improvement.
- Promote changes only after head-to-head matches show an improvement; do not claim Elo from a small sample.
- Do not embed Stockfish code or NNUE weights.

## Integration status

The native C++ engine remains separate from the browser chess version.

## Paired-match runner

The included `tools/run_match.py` runs a paired-color match and writes PGN and CSV results.

```bash
python -m pip install python-chess==1.999
python tools/run_match.py \
  --engine-a build-release/v32-engine \
  --engine-b path/to/baseline/v32-engine \
  --name-a "V32 candidate" \
  --name-b "V32 baseline" \
  --opening-limit 20 --movetime-ms 250 \
  --output-prefix results/v32-match
```
