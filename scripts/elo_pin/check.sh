#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
PYTHON_BIN="${PYTHON_BIN:-python3}"
CHECK_ROOT="$(mktemp -d)"

cleanup() {
  local pid
  for pid in $(jobs -p); do
    kill "$pid" 2>/dev/null || true
  done
  rm -rf "$CHECK_ROOT"
}
trap cleanup EXIT

fail() {
  echo "check failed: $*" >&2
  tail -n 30 "$CHECK_ROOT"/*.stdout >&2 || true
  exit 1
}

mkdir -p "$CHECK_ROOT"/{books,engines}
: > "$CHECK_ROOT/books/check.epd"
: > "$CHECK_ROOT/anchors"

for engine in SHAYVERI SHAYVERI_v2.0.1 Alexandria9 Berserk13 Ethereal14 PlentyChess7 Weiss2 \
  Stockfish18; do
  cat > "$CHECK_ROOT/engines/$engine" <<EOF
#!/usr/bin/env bash
[[ ! -e "$CHECK_ROOT/break_engine" ]] || exit 1
printf 'id name $engine\noption name Hash type spin\noption name Threads type spin\nuciok\n'
EOF
done

# Records its settings, then plays the full pool. A file named after a failure
# in CHECK_ROOT makes it fail that way.
cat > "$CHECK_ROOT/fastchess" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
pgn=""
rounds=0
engines=()
settings=()
while (( $# > 0 )); do
  case "$1" in
    -pgnout) shift; pgn="${1#file=}" ;;
    -rounds) shift; rounds="$1" ;;
    -srand | -concurrency) settings+=("${1#-}=$2"); shift ;;
    name=*) engines+=("${1#name=}") ;;
    tc=* | option.Threads=* | option.Hash=*) settings+=("$1") ;;
  esac
  shift
done
printf '%s\n' "${settings[*]}" >> "$root/fastchess_calls"
[[ ! -e "$root/break_fastchess" ]] || exit 1
if [[ -e "$root/illegal_move" ]]; then
  echo "Warning; Illegal move e1e3 played by ${engines[0]}"
fi
{
  for ((i = 0; i < ${#engines[@]}; i++)); do
    for ((j = i + 1; j < ${#engines[@]}; j++)); do
      for ((round = 0; round < rounds; round++)); do
        printf '[Event "check"]\n[White "%s"]\n[Black "%s"]\n[Result "1/2-1/2"]\n\n1. e4 e5 1/2-1/2\n\n' \
          "${engines[i]}" "${engines[j]}" "${engines[j]}" "${engines[i]}"
      done
    done
  done
} > "$pgn"
echo "Warning; Illegal PV move - move e1e3 from ${engines[0]}"
printf 'Player: %s\n  Timeouts: 2\n  Crashed: 1\n' "${engines[1]}"
EOF

cat > "$CHECK_ROOT/ordo" <<'EOF'
#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
echo ordo >> "$root/ordo_calls"
[[ ! -e "$root/break_ordo" ]] || exit 1
results=results.txt
csv=results.csv
h2h=h2h.txt
cfs=cfs.csv
err=err.csv
pgn=""
while (( $# > 0 )); do
  case "$1" in
    -p) shift; pgn="$1" ;;
    -o) shift; results="$1" ;;
    -c) shift; csv="$1" ;;
    -j) shift; h2h="$1" ;;
    -C) shift; cfs="$1" ;;
    -e) shift; err="$1" ;;
  esac
  shift
done
players="$(sed -n -E 's/^\[(White|Black) "(.*)"\]$/\2/p' "$pgn" | sort -u)"
printf 'results\n%s\n' "$players" > "$results"
printf 'player\n%s\n' "$players" > "$csv"
printf 'h2h\n%s\n' "$players" > "$h2h"
printf 'cfs\n' > "$cfs"
printf 'err\n' > "$err"
printf 'ordo complete\n'
EOF

chmod +x "$CHECK_ROOT"/engines/* "$CHECK_ROOT/fastchess" "$CHECK_ROOT/ordo"

run_master() {
  PIN_ROOT="$CHECK_ROOT" \
  BOOK="$CHECK_ROOT/books/check.epd" \
  FASTCHESS="$CHECK_ROOT/fastchess" \
  PYTHON_BIN="$PYTHON_BIN" \
  RELEASE_ID=v0.0.2 \
  PREV_RELEASE_ID=v2.0.1 \
  POLL_SECONDS=1 \
  HEARTBEAT_SECONDS=1 \
  STALE_SECONDS=4 \
  GAMES_PER_PAIR_1T=6 \
  GAMES_PER_PAIR_4T=4 \
  SHARD_PAIR_GAMES_1T=4 \
  SHARD_PAIR_GAMES_4T=2 \
  "$@" "$SCRIPT_DIR/master.sh"
}

run_worker() {
  PIN_ROOT="$CHECK_ROOT" WORKER_ID="$1" "$SCRIPT_DIR/worker.sh" > "$CHECK_ROOT/$1.stdout" 2>&1
}

wait_for() {
  local what="$1"
  shift
  for _ in {1..150}; do
    "$@" 2>/dev/null && return 0
    sleep 0.2
  done
  fail "timed out waiting for $what"
}

queued_shards() {
  find "$work/queue" -name '*.job' | wc -l
}

# The settings are checked before anything starts.
if run_master env PREV_RELEASE_ID= > "$CHECK_ROOT/bad_settings.stdout" 2>&1; then
  fail "master started without PREV_RELEASE_ID"
fi
grep -q 'PREV_RELEASE_ID is required' "$CHECK_ROOT/bad_settings.stdout" || \
  fail "wrong error for a missing PREV_RELEASE_ID"

touch "$CHECK_ROOT/break_ordo"
run_master > "$CHECK_ROOT/master1.stdout" 2>&1 &
master_pid=$!
wait_for "the queue" test -f "$CHECK_ROOT/current_run_id"
run_id="$(< "$CHECK_ROOT/current_run_id")"
work="$CHECK_ROOT/.work/$run_id"
[[ "$(queued_shards)" == 4 ]] || fail "expected 4 shards in one queue"

# A PC that takes a shard and dies: its shard comes back.
mv "$work/queue/1t_0001.job" "$work/working/1t_0001.dead.pc.job"

touch "$CHECK_ROOT/break_engine"
if run_worker broken_engine; then
  fail "worker joined with a broken engine"
fi
rm "$CHECK_ROOT/break_engine"
[[ ! -e "$work/workers/broken_engine.worker" ]] || fail "worker with a broken engine joined"

touch "$CHECK_ROOT/break_fastchess"
if run_worker broken_fastchess; then
  fail "worker kept going after repeated failures"
fi
rm "$CHECK_ROOT/break_fastchess"
[[ "$(wc -l < "$CHECK_ROOT/fastchess_calls")" == 3 ]] || fail "expected 3 failed tries"

wait_for "the dead PC's shard" test -f "$work/queue/1t_0001.job"
[[ "$(queued_shards)" == 4 ]] || fail "a failed worker kept a shard"

# An illegal move stops the run and keeps the shard for a replay.
touch "$CHECK_ROOT/illegal_move"
if run_worker illegal; then
  fail "worker accepted an illegal move"
fi
rm "$CHECK_ROOT/illegal_move"
if wait "$master_pid"; then
  fail "master ignored an illegal move"
fi
[[ "$(queued_shards)" == 4 ]] || fail "the illegal-move shard was lost"
rm "$work"/failed/*.failed

# Two PCs finish the run and leave while Ordo is still to come.
: > "$CHECK_ROOT/fastchess_calls"
run_master env RESUME_RUN_ID="$run_id" > "$CHECK_ROOT/master2.stdout" 2>&1 &
master_pid=$!
run_worker check1 &
worker1_pid=$!
run_worker check2 &
worker2_pid=$!
wait "$worker1_pid" || fail "worker 1 failed"
wait "$worker2_pid" || fail "worker 2 failed"
if wait "$master_pid"; then
  fail "master ignored an Ordo failure"
fi

conditions='tc=10+0.1 option.Threads=%s option.Hash=64 srand=%s concurrency=%s\n'
{
  # shellcheck disable=SC2059
  printf "$conditions" 1 270001 23 1 270002 23 4 370001 5 4 370002 5
} > "$CHECK_ROOT/expected_calls"
sort "$CHECK_ROOT/fastchess_calls" | diff "$CHECK_ROOT/expected_calls" - >&2 || \
  fail "fastchess was started with the wrong settings"

# Ordo is repeated without replaying any games.
rm "$CHECK_ROOT/break_ordo"
run_master env RESUME_RUN_ID="$run_id" > "$CHECK_ROOT/master3.stdout" 2>&1 || \
  fail "master could not repeat Ordo"
[[ "$(wc -l < "$CHECK_ROOT/fastchess_calls")" == 4 ]] || fail "games were replayed for Ordo"

for pool in 1t:216:4 4t:144:4; do
  IFS=: read -r pool expected_games expected_losses <<< "$pool"
  output_dir="$CHECK_ROOT/outputs/v0.0.2/$pool"
  for output in rating_pool.pgn losses.tsv results.txt h2h.txt results.csv cfs.csv err.csv \
    ordo.stdout.txt; do
    [[ -s "$output_dir/$output" ]] || fail "missing output: $pool/$output"
  done
  games="$(grep -c '^\[Event ' "$output_dir/rating_pool.pgn")"
  [[ "$games" == "$expected_games" ]] || fail "$pool has $games games, expected $expected_games"
  grep -Fxq "SHAYVERI v2.0.1 / NNUE"$'\t'"$expected_losses"$'\t2' "$output_dir/losses.tsv" || \
    fail "$pool has the wrong loss counts"
  grep -Fxq "SHAYVERI v0.0.2"$'\t0\t0' "$output_dir/losses.tsv" || \
    fail "$pool has the wrong name for the release"
  [[ "$(wc -l < "$output_dir/losses.tsv")" == 10 ]] || fail "$pool losses do not list 9 engines"
done
[[ "$(grep -cE '^[0-9a-f]{64} ' "$CHECK_ROOT/outputs/v0.0.2/run_info.txt")" == 8 ]] || \
  fail "run_info.txt does not list 8 engine checksums"

[[ ! -e "$CHECK_ROOT/current_run_id" ]] || fail "the finished run is still current"
[[ -z "$(find "$CHECK_ROOT/.work" -mindepth 1 -print -quit)" ]] || fail "work files were left behind"
echo "elo pin check passed"
