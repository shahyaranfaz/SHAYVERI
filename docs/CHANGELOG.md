# SHAYVERI Changelog

This changelog records SHAYVERI engine releases. Each entry describes changes
since the previous version. NNUE artifact names are recorded separately from
engine versions. See [VERSIONING.md](VERSIONING.md).

### Notes

The current versioning scheme was created with v2.5.0 and strengthened through
v2.6.0 and v2.7.0. Earlier version numbers were assigned to historical engine
snapshots for consistency, though those versions were never actually released.
This distinction concerns versioning and release organization and does not
necessarily reflect the rigour of testing performed on the engine.

Since v2.3.0, all releases were pinned against a broad collection of reputable
engines. Up to v2.10.1, these pins included 800 games per pairing at `10+0.1`
(STC) and 200 games per pairing at `90+0.5` (LTC). Since v3.0.0, they include
800 games per pairing with one thread and 400 with four, both at `10+0.1`, and
the previous release plays in the same pool. The current framework is described
in [`scripts/elo_pin/README.md`](../scripts/elo_pin/README.md).

Releases before v2.3.0 were retroactively pinned at the STC and LTC time
controls against the same pool, though with 200 games per pairing at STC and 100
games per pairing at LTC. The framework is described in
[`scripts/historical_pin`](https://github.com/shahyaranfaz/SHAYVERI/tree/v2.10.1/scripts/historical_pin)
as of v2.10.1.

## CCRL Contention Era

### v3.0.0 – Ship of Theseus

**Default network:** embedded `SHAYVERI3_0_7.nnue`.

- Removed the handcrafted evaluation and the `UseNNUE` UCI option.
- Promoted a new KB16x512 network trained on external data only: v3.0 Net1 was
  warm-started from `SHAYVERI2_10_4.nnue`, then Net7 was warm-started from Net1
  using five Stockfish-oriented files.
- Reworked Lazy SMP. The transposition table is now lockless, helper threads
  start immediately and keep their histories between moves, and every thread
  votes on the final move.
- Added Syzygy tablebase probing through Fathom and the UCI option
  `SyzygyPath`. DTZ tables choose the root move, and WDL tables score positions
  inside the search.
- Improved single-thread speed by `+62.7%` over v2.10.1 on the same machine,
  from `1,608` to `2,617`, counting nodes the same way. The hash move is now
  tried before generating moves, and moves are pruned without making them.
- Deferred NNUE accumulator updates until a position needs them and moved AVX2
  SCReLU inference to 16-bit lanes with identical scores.
- Stored quiescence results and static evaluations in the transposition table,
  returned fail-soft scores, and improved root move ordering and the handling of
  interrupted iterations.
- Fixed pawn correction history and extended it to quiescence search.
- Retuned eleven search parameters over 240,000 games at `10+0.1` and corrected
  the node type passed to ProbCut searches.
- Fixed false draw scores in null-move searches, false stalemates caused by
  pruning, and repetition detection after null moves and double pawn pushes.
- Fixed lost `stop` commands, `searchmoves` parsing, expired clocks, and delayed
  `bestmove` output. Forced moves are now played after a short search.
- Counted depth-zero nodes once instead of twice, so reported NPS is lower than
  in earlier versions for the same work.
- Rebuilt the opening book from 115,480 TWIC games up to December 2026, now
  covering 49,702 positions.
- Recorded `TBD` with one thread and `TBD` with four at `10+0.1`, improvements
  of TBD and TBD over v2.10.1 in the same pools.

## NNUE Evaluation Era

### v2.10.1 – Branding Overhaul

**Default network:** embedded `SHAYVERI2_10_4.nnue`.

- Created the official crowned-S icon, Syne/Michroma wordmark, full logo
  lockups, adaptive favicon, and light, dark, and monochrome variants.
- Retained the ratings of v2.10.0, which are `3261.4 +/-16.0` at STC and
  `3320.6 +/-30.3` at LTC in the fixed pool. These ratings are retained
  as the current patch does not affect engine behaviour.

### v2.10.0 – Corrected Self-Datagen NNUE

**Default network:** embedded `SHAYVERI2_10_4.nnue`.

- Promoted a new KB16x512 network through two continuation stages: Net1 was
  warm-started from `SHAYVERI2_5_0.nnue` on fully external data, then Net4 was
  warm-started from Net1 using a deterministic batch mix of 45% corrected
  SHAYVERI self-play data and 55% frozen Net1 external data.
- Fixed black-to-move score encoding in direct Bullet output and enforced the
  datagen contracts for duplicate exclusion, adjudication, per-game sample
  caps, opening-position selection, and reproducible shard metadata.
- Hardened distributed datagen against output and flush failures, stale
  completion markers, partial shards, mismatched engine or evaluator artifacts,
  and invalid shard metadata.
- Added loading and inference support for material-output-bucket NNUE networks
  while retaining the single-output-bucket v3 format for the embedded default.
- Hardened NNUE header validation and kept scalar and AVX2 evaluation
  consistent across supported network formats.
- Recorded `3261.4 +/-16.0` at STC and `3320.6 +/-30.3` at LTC, improvements
  of +67.0 STC and +50.3 LTC over v2.9.0 in the same pool.

### v2.9.1 – GUI Search Reporting Fixes

**Default network:** embedded `SHAYVERI2_5_0.nnue`.

- Added UCI selective-depth, transposition-table occupancy, and tablebase-hit
  reporting so chess GUIs can display complete search statistics. Tablebase
  hits are reported as zero because SHAYVERI does not probe tablebases.
- Made `bestmove` consistently include a legal predicted reply independently
  of whether pondering is enabled. The engine prefers the searched
  transposition-table continuation and uses a legal fallback when a short or
  opening-book search did not retain one.
- Retained the ratings of v2.9.0, which are `3194.4 +/-15.3` at STC and
  `3270.3 +/-30.0` at LTC in the fixed pool. These ratings are retained
  as the current patch does not affect engine behaviour.

### v2.9.0 – Fixing Design Debts

**Default network:** embedded `SHAYVERI2_5_0.nnue`.

- Packed exact-size PEXT sliding-attack tables, reducing their allocation from
  approximately 35.3 MiB to 0.82 MiB.
- Batched shared node publication and reused worker histories, scratch storage,
  and ply stacks across searches. Compacted history dimensions and stored
  history and correction entries as saturating signed 16-bit values.
- Replaced the bucket-locked transposition table with aligned, race-safe
  four-way cache-line clusters. Compact signed 16-bit scores and evaluations,
  a bounded mate-safe score range, full-key verification, and child-position
  prefetching are retained.
- Vectorized NNUE accumulator updates and refreshes with AVX2. Added an
  incremental pawn hash and restored saved hashes directly during unmake.
- Added staged move picking, direct legal move generation, trusted execution
  for generated moves, and faster threshold SEE. Removed Board copies from
  quiet SEE and removed quiet SEE pruning.
- Improved the normal fixed bench by `+43.44%` on the same machine, from
  `1,645,632` to `2,360,593` median NPS. The new bench signature is `94602`
  nodes.
- Replaced implicit global search state with explicit search contexts,
  requests, time managers, and worker storage. Fixed-node limits remain exact,
  concurrent searches are isolated, and ponder clock handoff is session-owned.
- Corrected SEE exchange back-propagation and later-recapture handling.
  Hardened FEN, castling, pawn, material, king, and en-passant validation.
- Consolidated check, repetition, and insufficient-material rules. Datagen now
  shares strict CLI parsing and recognizes same-colour bishop dead positions
  consistently with search.
- Moved generated opening-book data from a multiply-included header into one
  source file. Split move I/O, null-move mutation, datagen CLI handling, and
  shared parsing into focused modules.
- Recorded `3194.4 +/-15.3` at STC and `3270.3 +/-30.0` at LTC, improvements
  of +64.4 STC and +34.7 LTC over v2.8.0 in the same pool.

### v2.8.0 – Speed Overhaul

**Default network:** embedded `SHAYVERI2_5_0.nnue`.

- Optimized NNUE incremental updates, full refreshes, and AVX2 evaluation by
  eliminating redundant accumulator work and memory traffic.
- Reduced repeated work in hot piece decoding, move-legality queries, opening
  book access, UCI move handling, pondering, and fallback move selection.
  Simplified move generation, make and unmake, UCI, and transposition-table
  code, and removed dead and unused code.
- Improved the normal fixed bench by `+21.64%` on the same machine, from
  `1,358,562` to `1,652,587` median NPS, while retaining the `101863` node
  signature.
- Fixed asynchronous fixed-search lifecycle and output. Searches no longer
  block UCI commands, fixed-node limits exclude preliminary work, and
  concurrent messages are serialized.
- Fixed an optimized MinGW access violation during pondermove lookup.
- Fixed `go movetime` searches being shortened by adaptive clock management.
- Made FEN parsing transactional and rejected malformed positions, including
  overpopulated boards that could overflow NNUE refresh storage.
- Made NNUE file changes transactional so invalid `EvalFile` values preserve
  the active evaluator instead of terminating the engine or leaving partial
  state.
- Hardened UCI and datagen value validation so malformed input is rejected
  without changing active settings. Valid tuning changes now invalidate a stale
  search state.
- Recorded `3130.0 +/-15.0` at STC and `3235.6 +/-29.6` at LTC, changes of
  +35.3 STC and -0.1 LTC relative to v2.7.0 in the same pool.

### v2.7.0 – Search and Time Improvements

**Default network:** embedded `SHAYVERI2_5_0.nnue`.

- Reworked LMR with improving and cut-node awareness, PV and non-PV offsets,
  move-count and history adjustments, and consistent cut-node propagation.
- Added capture-only ProbCut, quiet PVS SEE pruning, expanded qsearch pruning,
  and singular-search multi-cut. Check, negative, double, and triple extensions
  and regressing pruning policies remain disabled after direct testing.
- Retuned aspiration, futility, LMR, qsearch, reverse futility, SEE, null-move,
  and singular-search parameters.
- Added root-node-share and multi-depth evaluation-stability time scaling,
  safe clock ceilings, emergency no-increment behavior, and deadline-aware
  hard-timer sleeps.
- Fixed correctness and lifecycle issues across search, qsearch, repetition
  history, rule handling, transposition-table concurrency, pondering, and UCI
  state changes.
- Delayed NNUE accumulator updates until moves pass legality and pruning,
  reused SEE results from move ordering, precomputed LMR logarithms, and
  removed redundant datagen move generation.
- Bounded active Lazy SMP workers by detected hardware capacity.
- Rebuilt the opening book from qualifying TWIC games using one deterministic
  weighted-majority move per position and no stored evaluator scores.
- Added the UCI option `BookInfoDepth` for SHAYVERI-generated scores on book
  moves, which now respect `searchmoves` and legality.
- Standardized public UCI option names to PascalCase.
- Made `bench` independent of prior search state and report microsecond timing.
- Recorded `3094.7 +/-14.9` at STC and `3235.7 +/-29.8` at LTC, improvements
  of +49.0 STC and +99.2 LTC over v2.6.0 in the same pool.

### v2.6.0 – Atomic Lazy SMP, Embedded NNUE, and Search Refinements

**Default network:** embedded `SHAYVERI2_5_0.nnue`.

- Reworked the shared transposition table into an atomic four-entry bucketed
  table and fixed timed Lazy SMP sharing. Fixed-depth, fixed-node, and datagen
  searches remained deterministic.
- Embedded the default NNUE in the executable while retaining the ability to
  load `.nnue` files passed through the UCI option `EvalFile`.
- Added pawn-structure correction history to adjust static evaluations from
  prior search results. Search histories now persist between moves and reset
  with the hash or evaluation state.
- Reworked null-move pruning with evaluation- and depth-based reductions,
  non-pawn-material gating, and verification at high depths.
- Replaced the fixed LMR table with a live formula and added PV, move-count,
  and quiet-history adjustments.
- Revised sudden-death time allocation with separate increment and no-increment
  horizons, a larger hard bound, and extra time after a root best-move change.
- Moved oversized search histories and stack state off the call stack, and
  stopped PV reconstruction at repetitions and the fifty-move boundary.
- Same-net comparisons against the previous search scored `199-52-149` at one
  thread and `102-3-45` at four threads.
- Recorded `3045.7 +/-14.8` at STC and `3136.5 +/-28.9` at LTC, improvements
  of +93.3 STC and +54.6 LTC over v2.5.0 in the same pool.

### v2.5.0 – KB16x512 Network and Expanded Training

**Default network:** external `SHAYVERI2_5_0.nnue`.

- Added KB16x512 inference and conversion support.
- Promoted `SHAYVERI2_5_0.nnue`, trained on larger and more diverse
  RobotMoon/Stockfish corpora.
- Implemented `go nodes N` limits through UCI and search.
- Fixed Lazy SMP issues discovered after v2.4.0.
- Recorded `2952.4 +/-14.7` at STC and `3081.9 +/-28.4` at LTC, improvements
  of +14.1 STC and +35.7 LTC over v2.4.0 in the same pool.

### v2.4.0 – Datagen Repair and External-Corpus Network

**Default network:** external `SHAYVERI2_2_0.nnue`.

- Reworked datagen with Stockfish-like quiet-position filters and added direct
  32-byte `bulletformat` output.
- Fixed KB8 SCReLU inference and Bullet conversion output.
- The repaired datagen and SHAYVERI-generated corpus failed to produce a
  strong network.
- Experiments with an external RobotMoon corpus, labeled with Stockfish
  evaluations, produced the strong `SHAYVERI2_2_0.nnue` network and improved
  with scale.
- Added the UCI option `UseNNUE` for easy selection between the NNUE and HCE
  evaluation paths.
- Recorded `2938.3 +/-14.9` at STC and `3046.2 +/-28.6` at LTC, improvements
  of +222.1 STC and +253.9 LTC over v2.3.0 in the same pool.

### v2.3.0 – Scaling King Buckets

**Default network:** external `net5_final.nnue`.

- Completed the net9-net11 KB8 continuation experiments and established that
  later continuation checkpoints drifted rather than producing a reliable
  promoted net.
- Fixed classic-versus-bucketed feature indexing and added KB16 inference,
  conversion, and trainer support.
- Ran the net12 KB16/256 experiment. It failed the HCE and net5 anchors and was
  stopped.
- Retained the known-good net5 engine path after the experimental net13 line
  also failed to produce a promotable replacement.
- Recorded `2716.2 +/-16.4` at STC and `2792.3 +/-41.5` at LTC, approximately
  +140.9 STC and +76.1 LTC higher than v2.2.0, though the results are not
  directly comparable due to different Elo-pinning strategies.

### v2.2.0 – King Buckets and Bullet

**Default network:** external `net8_final.nnue`.

- Added KB8 feature indexing and inference support.
- Trained and integrated the first working KB8/256 network, using Bullet
  for training.
- Established that the KB8 pipeline produced legal usable networks, although
  later comparisons showed that this line had not surpassed the HCE anchor.
- Fixed illegal-move behavior occurring with the NNUE evaluation.
- Fixed worker threads retaining references to moves from an earlier search.
- Recorded `2575.3 +/-43.7` at STC and `2716.2 +/-50.8` at LTC in historical
  pins, regressions of -164.7 STC and -123.0 LTC from v2.1.0 in the same pool.

### v2.1.0 – NNUE Self-Data-Loop

**Default network:** external `net5_final.nnue`.

- Trained the classic Chess768/256 net2-net7 sequence from SHAYVERI-generated
  data and kept net5 as the strongest network.
- Changed datagen to use NNUE evaluation where configured and fixed the
  parallel-search thread crash found during generation.
- Net5 used 1B positions, WDL 0.1, 10k-node labels, and mixed HCE/NNUE data.
- Identified arrival-order chunk consumption as the source of noisy,
  non-monotonic checkpoint strength. Net6 and net7 did not replace net5.
- Recorded `2740.0 +/-35.3` at STC and `2839.2 +/-45.8` at LTC in historical
  pins, improvements of +113.4 STC and +111.2 LTC over v2.0.0 in the same pool.

### v2.0.0 – First NNUE Engine

**Default network:** external `first_net.nnue`.

- Added the UCI option `EvalFile`, NNUE loading, scalar and AVX2 inference,
  accumulator refresh and incremental updates, and HCE fallback behavior.
- Added engine datagen for producing NNUE training positions.
- Integrated the first trained Chess768/256 network, trained using SHAYVERI
  data and Marlinflow.
- Recorded `2626.6 +/-41.1` at STC and `2728.0 +/-50.1` at LTC in historical
  pins, changes of -30.6 STC and +25.0 LTC relative to v1.3.0 in the same pool.

## Handcrafted Evaluation Era

### v1.3.0 – Final HCE Refinements

- Completed the final SPSA cycle and promoted the winning parameter set.
- Fixed previously unwired LMR, aspiration, and SEE-pruning parameters and
  retuned the affected search behavior.
- Improved search speed, quiet and capture move ordering, TT static-evaluation
  storage, qsearch TT use, capture history, countermoves, and continuation
  histories.
- Added Lichess-oriented engine support.
- Implemented fixed-depth `go depth N` searches.
- Hardened UCI option parsing with range checks and clamping, handled allocation
  failures, and rejected invalid search inputs safely.
- Recorded `2657.2 +/-39.5` at STC and `2703.0 +/-51.2` at LTC in historical
  pins, improvements of +94.7 STC and +33.7 LTC over v1.2.0 in the same pool.

### v1.2.0 – Tuned Search and Evaluation

- Completed four SPSA passes over the centralized HCE and search parameters.
- Replaced the initial hand-selected defaults with the final SPSA result.
- Adopted Texel-tuned material and PSTs, pawn/evaluation terms, king PSTs,
  king-safety and tactical terms, and a final refinement phase.
- Normalized piece values and PSTs.
- Recorded `2562.5 +/-44.8` at STC and `2669.3 +/-53.5` at LTC in historical
  pins, improvements of +115.0 STC and +92.8 LTC over v1.1.0 in the same pool.

### v1.1.0 – Improved HCE

- Added aspiration windows, PVS, LMP, singular extensions, internal iterative
  reduction, mate-distance pruning, and the completed handcrafted evaluation.
- Added BMI2/PEXT support, Lazy SMP, dynamic time management, `movestogo`,
  ponder, UCI options, PV/mate/nodes/NPS output, and GUI compatibility fixes.
- Rebuilt the compiled opening book with precomputed Stockfish evaluations for
  its positions, reported those stored scores on book moves, and corrected the
  engine-side book behavior.
- Centralized search and evaluation constants in `tune.h` and prepared the
  engine for SPSA.
- Recorded `2447.5 +/-55.0` at STC and `2576.5 +/-60.2` at LTC in historical
  pins, improvements of +131.9 STC and +154.5 LTC over v1.0.0 in the same pool.

### v1.0.0 – First Engine

- Added the C++20 board representation, FEN parser, attack generation, legal
  move generation, make/unmake, perft foundation, search, and the UCI loop.
- Added Zobrist hashing, a transposition table, repetition detection, SEE, and
  check extension support.
- Added the compiled opening book, piece-square tables, bishop-pair evaluation,
  square and move ordering, clock-based time allocation, and UCI compliance.
- Added a tapered HCE covering pawn structure, king safety, mobility,
  coordination, tactical pressure, threats, and outposts.
- Added futility pruning, delta pruning, reverse futility pruning, null-move
  pruning, and LMR.
- Recorded `2315.6 +/-74.1` at STC and `2422.0 +/-79.6` at LTC in historical
  pins.
