# Release Elo pin

## Purpose

Rate a release on SHAYVERI's anchored scale with one search thread and with
four, next to the previous release, using exact and reproducible game quotas.

## Motivation

A full pin is 43,200 games. Splitting them into deterministic shards lets
several machines share the work, and faster machines simply play more shards.
At the standard settings, ten 24-thread PCs need up to about four hours.

The previous release plays in the same pool, so every pin compares the two
releases directly and rates both from the same games. The 4-thread pool shows
whether changes to parallel search pay off.

## Method

The pool has nine engines and 36 pairings: the release, the previous release,
Alexandria 9, Berserk 13, Ethereal 14, PlentyChess 7, Weiss 2, and Stockfish 18
limited to 2850 and 3000 Elo. The two Stockfish entries anchor the ratings.

| Pool | Threads | Time control | Games per pairing | Total games | Games at once |
|-----:|--------:|-------------:|------------------:|------------:|--------------:|
| `1t` |       1 |     `10+0.1` |               800 |      28,800 |            23 |
| `4t` |       4 |     `10+0.1` |               400 |      14,400 |             5 |

Every engine gets 64 MB of hash. Every opening is played with both colors.
Seeds derive from `BASE_SEED`, the pool, and the shard number, so the openings
do not depend on which machine plays a shard.

A run goes through these steps:

1. The master puts the shards of both pools in one queue, `1t` first.
2. Each worker checks its engines, then plays one shard at a time. Workers can
   join or leave at any time.
3. When the queue is empty, each worker finishes its shard and exits.
4. When every shard is in, the master validates the games and runs Ordo for
   each pool.

The two pools are separate scales. Limited Stockfish chooses its move at a
fixed depth, so it gains little from extra threads. The gap between an engine's
two ratings therefore roughly shows what it gains from four threads.

### Failures

- **An engine crashes or loses on time:** the game counts as a loss, and
  `losses.tsv` lists the totals for each engine.
- **Fastchess fails or a shard is incomplete:** the shard returns to the queue.
  A worker stops after three failed tries in a row.
- **A worker goes silent:** the master requeues its shard after five minutes.
- **An engine plays an illegal move:** the run stops, and nothing is published.
  Warnings about illegal moves in a printed line do not count.

## Usage

Place these files in `engines/`:

- `SHAYVERI`: the release
- `SHAYVERI_v2.10.1`: the previous release, named after `PREV_RELEASE_ID` and
  built from its tag with the same compiler
- `Alexandria9`, `Berserk13`, `Ethereal14`, `PlentyChess7`, `Weiss2`, and
  `Stockfish18`

Start the master on the shared filesystem:

```bash
cd ~/elo_pin
PIN_ROOT="$PWD" \
RELEASE_ID=v3.0.0 \
PREV_RELEASE_ID=v2.10.1 \
NET= \
./master.sh
```

An empty `NET` tests the network embedded in the release. To test another
network, place it in `engines/` and set `NET` to its filename. The previous
release always uses its embedded network.

When the master reports `ready for workers`, start one worker on each machine:

```bash
cd ~/elo_pin
PIN_ROOT="$PWD" ./worker.sh
```

Monitor the run:

```bash
cd ~/elo_pin
PIN_ROOT="$PWD" ./watch.sh
```

If a machine dies after the other workers have left, the master reports that
shards are waiting. Start a worker on any machine to finish them.

### Trial run

Play one shard of each pool before a full pin, or after changing an engine:

```bash
cd ~/elo_pin
PIN_ROOT="$PWD" \
RELEASE_ID=v0.0.1 \
PREV_RELEASE_ID=v2.10.1 \
NET= \
GAMES_PER_PAIR_1T=20 \
GAMES_PER_PAIR_4T=4 \
./master.sh
```

Add `OVERWRITE=1` to repeat it.

### Resuming

If the master stops, resume the run with its original settings and shards:

```bash
cd ~/elo_pin
PIN_ROOT="$PWD" \
RESUME_RUN_ID=v3.0.0_YYYYMMDD_HHMMSS \
./master.sh
```

Workers keep playing while the master is down. If only Ordo failed, resuming
repeats the analysis without replaying any games. The engine files must not
change during a run.

After an illegal move, the master prints the path of a `.failed` file with the
details. Delete that file before resuming to replay the shard, then restart the
workers.

### Checks

Run the orchestration check after changing the harness. It uses mock engines
and takes about half a minute:

```bash
bash scripts/elo_pin/check.sh
```

The master validates each pool before and after Ordo. To validate a finished
pool by hand:

```bash
python3 scripts/elo_pin/validate_run.py \
  --pgn outputs/v3.0.0/1t/rating_pool.pgn \
  --games-per-pair 800 \
  --player "SHAYVERI v3.0.0" --player "SHAYVERI v2.10.1 / NNUE" \
  --player Alexandria9 --player Berserk13 --player Ethereal14 \
  --player PlentyChess7 --player Weiss2 --player SF2850 --player SF3000 \
  --ordo-dir outputs/v3.0.0/1t
```

## Layout and outputs

The book, anchors, and Ordo default to `books/`, `anchors`, and `ordo`.
Temporary state lives under `.work/`.

A successful run publishes `outputs/<release>/`:

- `1t/` and `4t/`: the combined `rating_pool.pgn`, every Ordo output, and
  `losses.tsv`
- `run_info.txt`: the settings and the SHA-256 checksum of every engine and
  external network

The work directory is then removed. Failed runs keep it for diagnosis, with the
logs of the master and every worker in `logs/`.

## Main controls

- `RELEASE_ID` and `PREV_RELEASE_ID`: full public versions, such as `v3.0.0`
- `NET`: network filename under `engines/`, or empty for the embedded network
- `TIME_CONTROL`: time control of both pools, default `10+0.1`
- `HASH_MB`: hash for every engine, default 64
- `GAMES_PER_PAIR_1T` and `GAMES_PER_PAIR_4T`: exact quotas
- `SHARD_PAIR_GAMES_1T` and `SHARD_PAIR_GAMES_4T`: shard sizes, default 20
  and 4
- `CONCURRENCY`: search threads used on each machine, default 23
- `BASE_SEED`: deterministic seed sequence
- `STALE_SECONDS`: silence before a shard is requeued, default 300
- `MAX_FAILED_TRIES`: failed tries in a row before a worker stops, default 3
- `PYTHON_BIN`: Python 3 executable used for validation, default `python3`
- `SHAYVERI_OPTIONS`: options shared by both SHAYVERI entries
- `OVERWRITE=1`: replace an existing release output
- `RESUME_RUN_ID`: continue an interrupted run from its work directory

Game and shard quotas must be positive even numbers because openings are
color-paired. Set the controls on the master. Workers read them from the run.

## Earlier pins

Pins up to v2.10.1 used an STC pool at `10+0.1` and an LTC pool at `90+0.5`,
both with one thread and each engine's default hash. From v2.7.0, SHAYVERI's
HCE configuration held the slot that the previous release has now. The `1t`
pool keeps the anchors, time control, and seeds of the STC pool, but its hash
and one of its engines differ. Compare releases within one pin where possible.
