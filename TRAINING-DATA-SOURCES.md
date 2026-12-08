# V32 — tested and potential data sources

This file records data sources considered during V32 experiments. No external puzzle database or evaluation dataset is part of the current engine runtime.

## 1. Lichess puzzle database — tested and rejected as a move-ordering prior

- Official source: https://database.lichess.org/#puzzles
- Dataset card: https://huggingface.co/datasets/Lichess/chess-puzzles
- Direct export: https://database.lichess.org/lichess_db_puzzle.csv.zst
- The dataset declares a CC0-1.0 licence.
- The experiment built exact-position/move priors from the puzzle solutions and used them only for move ordering.
- Paired-color A/B result: the candidate with the Lichess prior scored **14.5/40**, while the same candidate without it scored **25.5/40**, over 40 games from 20 openings at 250 ms per move.
- Decision: the prior was removed from the V32 search path. The builder, runtime file loader and related tests were also removed. The dataset is not included in V32.

The result does not establish that every possible use of puzzle data is harmful; it shows that this particular move-ordering prior weakened the measured candidate under the tested settings.

## 2. Lichess position evaluations — possible future evaluation research

- Source: https://huggingface.co/datasets/Lichess/chess-position-evaluations
- Check the current dataset card and exact file licence before any future use.
- This is a possible supervised corpus for training an evaluation network, not a source of move-ordering data.
- It is not imported into V32. Any future pipeline must filter by depth/nodes, normalize score perspective, treat mate labels separately, deduplicate positions and split train/validation/test by games or source partitions.
- Teacher labels transfer some Stockfish evaluation preferences; V32 must still be evaluated through independent self-play and engine matches.

## 3. Incipit self-play positions — possible future auxiliary corpus

- Source: https://huggingface.co/datasets/adamtwiss/incipit-data
- The dataset card declares CC BY 4.0. Required credit: `Incipit self-play data (Adam Twiss)`.
- This dataset is not imported into V32. Its evaluation scale and format would need validation before mixing it with any other labels.

## Independence and reproducibility

- Do not copy source code, binaries, private material or undocumented network weights from other engines.
- Reuse algorithmic ideas such as capture history, continuation history, countermoves and correction history in an independent implementation.
- Any future external dataset must be kept separate from runtime source and recorded with its original URL, retrieval date, licence, SHA-256, pipeline version, filters and record counts.
