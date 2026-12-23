#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=common.sh
source "$SCRIPT_DIR/common.sh"

[[ -n "$RUN_ID" ]] || RUN_ID="$(current_run_id)"
WORK_ROOT="$(run_work_dir "$RUN_ID")"
[[ -f "$WORK_ROOT/config.env" ]] || die "missing run configuration: $WORK_ROOT/config.env"
# shellcheck disable=SC1090
source "$WORK_ROOT/config.env"
[[ -d "$WORK_ROOT/queue" ]] || die "run $RUN_ID has no shard queue yet; start the master first"

WORKER_ID="${WORKER_ID:-$(hostname -s 2>/dev/null || hostname)}"
WORKER_ID="${WORKER_ID//[^A-Za-z0-9_.-]/_}"
LOG="$WORK_ROOT/logs/$WORKER_ID.log"
CURRENT_JOB=""
HEARTBEAT_PID=""
FAILED_TRIES=0

log() {
  printf '%s %s\n' "$(date '+%Y-%m-%d %H:%M:%S')" "$*" | tee -a "$LOG" 2>/dev/null || true
}

# touch -c never recreates a shard file that the master has requeued.
start_heartbeat() {
  local job="$1"
  touch -c "$job"
  (
    while sleep "$HEARTBEAT_SECONDS" && kill -0 "$$"; do
      touch -c "$job"
    done
  ) > /dev/null 2>&1 &
  HEARTBEAT_PID=$!
}

stop_heartbeat() {
  [[ -n "$HEARTBEAT_PID" ]] || return 0
  kill "$HEARTBEAT_PID" 2>/dev/null || true
  wait "$HEARTBEAT_PID" 2>/dev/null || true
  HEARTBEAT_PID=""
}

return_claim() {
  local shard_id
  stop_heartbeat
  if [[ -n "$CURRENT_JOB" && -f "$CURRENT_JOB" ]]; then
    shard_id="$(basename "$CURRENT_JOB")"
    mv "$CURRENT_JOB" "$WORK_ROOT/queue/${shard_id%%.*}.job" 2>/dev/null || true
  fi
  CURRENT_JOB=""
}

trap return_claim EXIT
trap 'return_claim; exit 130' INT TERM HUP

check_engines() {
  local binary
  local output
  local option

  (cd "$ENGINES_DIR" && sha256sum -c --quiet "$WORK_ROOT/state/engines.sha256") || \
    die "engine files on $WORKER_ID differ from the master's"

  while IFS= read -r binary; do
    output="$(uci_output "$binary")"
    grep -q '^uciok' <<< "$output" || die "$binary does not start on $WORKER_ID"
    for option in Hash Threads; do
      grep -q "^option name $option " <<< "$output" || die "$binary has no $option option"
    done
  done < <(engine_binaries)
}

claim_job() {
  local queued
  local shard_id

  for queued in "$WORK_ROOT/queue"/*.job; do
    [[ -e "$queued" ]] || continue
    shard_id="$(basename "$queued" .job)"
    if mv "$queued" "$WORK_ROOT/working/$shard_id.$WORKER_ID.job" 2>/dev/null; then
      CURRENT_JOB="$WORK_ROOT/working/$shard_id.$WORKER_ID.job"
      return 0
    fi
  done
  return 1
}

fail_try() {
  local reason="$1"
  return_claim
  FAILED_TRIES=$((FAILED_TRIES + 1))
  log "returned shard=$SHARD_ID reason=$reason failed_tries=$FAILED_TRIES/$MAX_FAILED_TRIES"
  (( FAILED_TRIES < MAX_FAILED_TRIES )) || \
    die "$WORKER_ID stops after $FAILED_TRIES failed tries in a row; see $LOG"
  sleep "$POLL_SECONDS"
}

# Fastchess ends with a "Player: / Timeouts: / Crashed:" block per engine.
count_losses() {
  awk '
    /^Player: / { player = substr($0, 9); next }
    /^ *Timeouts: / { time_losses[player] += $2; next }
    /^ *Crashed: / { crashes[player] += $2; next }
    END {
      for (player in time_losses)
        printf "%s\t%d\t%d\n", player, time_losses[player], crashes[player]
    }' "$1"
}

run_shard() {
  local engine_args=()
  local expected_games
  local actual_games
  local tmp_base
  local final_base
  local pgn
  local shard_log
  local fastchess_status=0
  local illegal_moves

  # shellcheck disable=SC1090
  source "$CURRENT_JOB"
  start_heartbeat "$CURRENT_JOB"
  mapfile -t engine_args < <(tournament_engine_args)

  tmp_base="$WORK_ROOT/tmp/$SHARD_ID.$WORKER_ID"
  final_base="$WORK_ROOT/games/$POOL/$SHARD_ID"
  pgn="$tmp_base.pgn"
  shard_log="$tmp_base.log"
  expected_games=$((PAIR_COUNT * PAIR_GAMES))
  rm -f -- "$pgn" "$shard_log"

  log "start shard=$SHARD_ID threads=$THREADS concurrency=$SHARD_CONCURRENCY games=$expected_games seed=$SEED"
  (
    cd "$PIN_ROOT"
    "$FASTCHESS" \
      "${engine_args[@]}" \
      -each proto=uci "tc=$TIME_CONTROL" "timemargin=$TIMEMARGIN" \
        "option.Threads=$THREADS" "option.Hash=$HASH_MB" \
      -openings "file=$BOOK" format=epd order=random plies=16 \
      -srand "$SEED" \
      -games 2 -rounds "$ROUNDS" -repeat \
      -concurrency "$SHARD_CONCURRENCY" \
      -recover \
      -pgnout "file=$pgn" min=true \
      -scoreinterval "$expected_games" \
      -ratinginterval "$RATING_INTERVAL"
  ) > "$shard_log" 2>&1 || fastchess_status=$?
  cat "$shard_log" >> "$LOG"

  if (( fastchess_status != 0 )); then
    fail_try "fastchess_status_$fastchess_status"
    return 0
  fi

  # An illegal move in a printed line (PV) does not affect the game.
  illegal_moves="$(grep -i 'illegal' "$shard_log" | grep -iv 'illegal pv move' || true)"
  if [[ -n "$illegal_moves" ]]; then
    printf 'worker=%s\nshard=%s\nreason=illegal move\n%s\n' \
      "$WORKER_ID" "$SHARD_ID" "$illegal_moves" > "$WORK_ROOT/failed/$SHARD_ID.$WORKER_ID.failed"
    die "illegal move in $SHARD_ID"
  fi

  actual_games="$(grep -c '^\[Event ' "$pgn" 2>/dev/null || true)"
  if [[ "$actual_games" != "$expected_games" ]]; then
    fail_try "expected_${expected_games}_games_found_${actual_games:-0}"
    return 0
  fi
  FAILED_TRIES=0

  stop_heartbeat
  if [[ ! -f "$CURRENT_JOB" ]]; then
    log "discarded shard=$SHARD_ID reason=requeued_by_master"
    CURRENT_JOB=""
    return 0
  fi
  count_losses "$shard_log" > "$tmp_base.losses"
  mv "$tmp_base.losses" "$final_base.losses"
  mv "$pgn" "$final_base.pgn"
  mv "$CURRENT_JOB" "$WORK_ROOT/done/$SHARD_ID.done" 2>/dev/null || true
  CURRENT_JOB=""
  rm -f -- "$shard_log"
  log "finished shard=$SHARD_ID"
}

require_file "$BOOK"
require_exe "$FASTCHESS"
check_engines

printf 'worker=%s\nstarted=%s\n' "$WORKER_ID" "$(date '+%Y-%m-%d %H:%M:%S')" \
  > "$WORK_ROOT/workers/$WORKER_ID.worker"
log "joined run=$RUN_ID"

while true; do
  (( $(count_files "$WORK_ROOT/failed" '*.failed') == 0 )) || \
    die "the run stopped on an illegal move; see $WORK_ROOT/failed"
  claim_job || break
  run_shard
done

log "no shards left; $WORKER_ID is free"
