<h1 align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/logo/logo-dark.svg">
    <source media="(prefers-color-scheme: light)" srcset="assets/logo/logo-light.svg">
    <img alt="SHAYVERI — Super Heuristic Adaptive Yield Variation Engine for Rook Intelligence" src="assets/logo/logo-light.svg" width="1100">
  </picture>
</h1>

[Website](https://shahyaranfaz.github.io/SHAYVERI/) | [Download v3.0.0](https://github.com/shahyaranfaz/SHAYVERI/releases/tag/v3.0.0)

SHAYVERI is a UCI-compliant C++20 chess engine with a classical search core,
embedded NNUE evaluation, its own opening book, multithreading, and Syzygy
tablebase support.

The current release is `SHAYVERI v3.0.0`, which embeds `SHAYVERI3_0_7.nnue`
as its default network. 

## Documentation

| Document                                     | Contents                                                    |
|----------------------------------------------|-------------------------------------------------------------|
| [`TESTERS.md`](docs/TESTERS.md)              | Recommended settings for engine matches and rating lists    |
| [`ELO.md`](docs/ELO.md)                      | Published ratings, engine pool, and head-to-head results    |
| [`CHANGELOG.md`](docs/CHANGELOG.md)          | Changes in each engine release                              |
| [`VERSIONING.md`](docs/VERSIONING.md)        | Versioning scheme for source releases                       |
| [`NNUE.md`](docs/NNUE.md)                    | NNUE architectures, binary formats, and compatibility       |
| [`NNUE_HISTORY.md`](docs/NNUE_HISTORY.md)    | Training-data provenance of every NNUE experiment           |
| [`DATAGEN.MD`](docs/DATAGEN.MD)              | Training-data generation, filters, and output formats       |

## Elo results

|           Engine | Threads | Time control | Rating | Error |
|-----------------:|--------:|-------------:|-------:|------:|
|  SHAYVERI v3.0.0 |       1 |       10+0.1 |    TBD |   TBD |
|  SHAYVERI v3.0.0 |       4 |       10+0.1 |    TBD |   TBD |
| SHAYVERI v2.10.1 |       1 |       10+0.1 |    TBD |   TBD |
| SHAYVERI v2.10.1 |       4 |       10+0.1 |    TBD |   TBD |

These numbers come from controlled multi-engine round-robin gauntlets analyzed
with Ordo. They are pool-relative and anchored to fixed-strength `SF2850`and
`SF3000`, not universal CCRL ratings.

## Architecture

The diagram below follows a search from the UCI session through the search
threads to move generation and NNUE evaluation. Select it to open the
full-resolution version.

<p align="center">
  <a href="docs/architecture.png">
    <img src="docs/architecture.png" alt="SHAYVERI v3.0.0 architecture: the UCI session starts search threads, which use the time manager, transposition table, Syzygy tablebases, chess position code, and NNUE evaluation" width="900">
  </a>
</p>

## How to build

Requires a C++ compiler with C++20 support and a modern x86-64 CPU with
BMI/BMI2, LZCNT, and POPCNT support. SHAYVERI can then be loaded into any
UCI-compatible GUI such as Arena, Cutechess, or Lichess via the
[Lichess bot API](https://lichess.org/api#tag/Bot). Build targets are provided
for Linux, Windows, and Intel macOS.

```bash
make
make windows
make macos
make pgo
make clean
```

The default net, `SHAYVERI3_0_7.nnue`, is automatically embedded into the
binary while building. Hence, the `.nnue` file must be at root-level only
while building. At runtime, the UCI option `EvalFile` can be used to load
a compatible external network instead.

On Linux, the `pgo` target builds the profile-guided `SHAYVERI_pgo` binary. It
trains the engine on representative fixed and timed single-thread and Lazy SMP
searches, then rebuilds it using the collected profile. This machine-native
build takes longer but provides the best local performance. Release binaries
remain portable non-PGO builds.

## How to use

SHAYVERI implements the UCI protocol. Load it as an engine in any UCI-compatible
GUI (CuteChess, Arena, etc.) or run it directly and communicate via stdin/stdout:

```
uci
isready
position startpos moves e2e4 e7e5
go movetime 1000
```

## Search

- Negamax with alpha-beta pruning and Principal Variation Search
- Iterative deepening with aspiration windows
- Fail-soft scores in the main search and quiescence search
- Quiescence search with legal check evasions at the depth floor
- Mate-distance pruning and transposition-table cutoffs with reusable static
  evaluations
- Null move pruning with verification at high depth
- Capture-only ProbCut searches
- Internal iterative reductions (IIR)
- Late move reductions (LMR), including improving and cut-node-aware reductions
- Late move pruning (LMP)
- Singular extensions and multi-cut pruning from excluded-move verification
- Futility pruning and reverse futility pruning
- Delta pruning in quiescence search
- SEE (Static Exchange Evaluation) for capture ordering and for pruning losing
  captures
- Staged TT, capture, promotion, killer, countermove, quiet, and losing-capture
  move ordering, with the TT move tried before moves are generated
- Gravity-based main, continuation, follow-up, and capture histories
- Pawn-keyed static-evaluation correction history, used in the main search and
  quiescence search and persisted between searches
- Lockless four-way cache-line transposition table with Zobrist hashing
- Syzygy tablebase probing through Fathom, with DTZ at the root and WDL inside
  the search
- Repetition detection (2-fold during search, 3-fold draw claim)
- Terminal, fifty-move, and insufficient-material handling inside search
- Lazy SMP with a shared TT, histories kept per thread, and a vote on the final
  move, for timed multi-threaded search
- Soft and hard time limits based on clock, increment, moves to go, minimum
  thinking time, and move overhead
- Soft-limit scaling from best-move stability, score drops, root node share,
  and multi-depth evaluation stability
- Short searches for forced moves
- Hard timer enforcement, low-clock sudden-death protection, fixed move time,
  and ponder integration

## Evaluation

A valid network is required for search and datagen. The default is embedded;
`EvalFile` selects a compatible external network. Failed loads preserve the
active network. `UseNNUE` and `EvalFile=<hce>` are no longer supported.

The supported NNUE architectures, binary formats, embedding behavior, and
compatibility policy are documented in [`docs/NNUE.md`](docs/NNUE.md).

The embedded default, `SHAYVERI3_0_7.nnue`, is a `KB16x512` network: Chess768
features split across 16 mirrored king buckets, a 512-wide hidden layer, and
SCReLU activation. Search keeps both perspectives in accumulators, which are
updated incrementally and only when a position needs them.

Scalar and AVX2 inference paths evaluate the same network format.

The runtime also accepts compatible external classic Chess768 and KB8/KB16
networks with 256 or 512 hidden units. Select one through the UCI option
`EvalFile`. Changing the network clears the transposition table and persistent
search histories.

The current network was produced through two continuation stages, both on
external data only. Net1 was warm-started from the v2.10 network,
`SHAYVERI2_10_4.nnue`, on a mix of T80 and Stockfish-oriented data. Net7 was then
warm-started from Net1 on the Stockfish-oriented data alone. The full lineage is
recorded in [`docs/NNUE_HISTORY.md`](docs/NNUE_HISTORY.md). The training data are
not included in this repository.

## Opening book

The self-built embedded book uses standard-chess games from The Week in Chess
(TWIC) where both players are rated at least 2600. Its reproducible pipeline
keeps the first 24 plies, aggregates observed moves for positions with at least
five weighted plays, and compiles the majority move without evaluator-specific
metadata.

The UCI option `BookInfoDepth` controls optional search output for book hits.
Its default value of `8` searches only the selected book move and reports
SHAYVERI's own depth-by-depth score and PV information. Set it to `0` for the
immediate book-only fast path.

The generation method and helper tools are documented in
[`scripts/opening_book/README.md`](scripts/opening_book/README.md):

```bash
make -C scripts/opening_book run_all
```

## UCI options

### Resources

- `Hash`: set the transposition-table allocation, in MB.
- `ClearHash`: clear the transposition table and all persistent search
  histories.
- `Threads`: set the requested search-thread count, bounded by detected
  hardware capacity.

### Evaluation

- `EvalFile`: specify the path to a compatible external NNUE network. The
  embedded default is used when left unchanged.

### Endgame tablebases

- `SyzygyPath`: set the folder holding the Syzygy tables. Separate several
  folders with `;` on Windows and `:` elsewhere. Probing is off by default.

### Opening book

- `OwnBook`: toggle use of SHAYVERI's built-in opening book.
- `BookInfoDepth`: set the search depth used to report SHAYVERI's own book-move
  information. A value of `0` disables the search.

### Search timing

- `Ponder`: toggle ponder-move output so a chess GUI can start a `go ponder`
  search during the opponent's turn.
- `MinimumThinkingTime`: set the minimum time, in milliseconds, allocated to
  dynamically timed moves.
- `MoveOverhead`: reserve time for chess GUI and network delay, in
  milliseconds, before calculating the search limits.

## Verification

The debug harness lives in `debug/`, and the root Makefile forwards to it.

```bash
make test
```

`make test` runs:

- Warning-clean strict compilation across the production, embed-tool, and debug
  sources.
- High-signal `clang-tidy` checks, with every diagnostic treated as an error.
- Perft regression positions from Chessprogramming Wiki, including startpos,
  Kiwipete, and Position 3.
- FEN state validation for side to move, castling rights, en-passant square,
  counters, and key piece placement.
- Make/unmake roundtrip checks for board state, hash, castling, en-passant,
  side, and counters.
- En-passant legality edge cases adapted from `niklasf/python-chess`.
- SEE regression checks.
- NNUE symmetry checks on vertically mirrored, colour-swapped positions.
- NNUE accumulator checks against full refreshes, including long random games,
  and scalar against AVX2 inference checks.
- Attack-table and transposition-table safety checks.
- Time-manager policy checks covering adaptive scaling, safe clock ceilings,
  forced moves, and no-increment survival.
- Search regression checks covering terminal positions, draw rules, checked
  qsearch, `searchmoves`, fixed-node limits, root node-share callbacks, pruning,
  correction history, and thread voting.
- Syzygy checks on bundled three-piece tables, covering root moves, in-search
  scores, the fifty-move rule, and `SyzygyPath` changes.
- Datagen checks covering CLI execution, summaries, completion markers, and
  plain/Bullet record integrity.
- UCI checks covering handshake, fixed-depth search, the mandatory bench node
  signature, opening-book on/off behavior, and deterministic `Threads=1`
  search.
- Timed Lazy SMP and ponder integration checks covering `ponderhit`, `stop`,
  repeating time controls, and nearly expired clocks.
- Tactical mate-in-1 regression positions adapted from
  `StuartRiffle/JaglavakTestData`.
