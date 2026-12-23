#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=common.sh
source "$SCRIPT_DIR/common.sh"

RESUME_RUN_ID="${RESUME_RUN_ID:-}"
RESUMING=0

require_release_id() {
  local name="$1"
  [[ -n "${!name}" ]] || die "$name is required"
  [[ "${!name}" =~ ^v[0-9]+\.[0-9]+\.[0-9]+$ ]] || die "$name must use the full vX.Y.Z form"
}

if [[ -n "$RESUME_RUN_ID" ]]; then
  SAFE_RUN_ID="${RESUME_RUN_ID//[^A-Za-z0-9_.-]/_}"
  [[ "$RESUME_RUN_ID" == "$SAFE_RUN_ID" ]] || \
    die "RESUME_RUN_ID may contain only letters, numbers, dots, underscores, and hyphens"
  RUN_ID="$RESUME_RUN_ID"
  WORK_ROOT="$(run_work_dir "$RUN_ID")"
  [[ -f "$WORK_ROOT/config.env" ]] || die "missing run configuration: $WORK_ROOT/config.env"
  # shellcheck disable=SC1090
  source "$WORK_ROOT/config.env"
  RESUMING=1
else
  require_release_id RELEASE_ID
  require_release_id PREV_RELEASE_ID
  [[ "$RELEASE_ID" != "$PREV_RELEASE_ID" ]] || die "PREV_RELEASE_ID must differ from RELEASE_ID"
  (( STALE_SECONDS >= 2 * HEARTBEAT_SECONDS )) || \
    die "STALE_SECONDS must be at least twice HEARTBEAT_SECONDS"
  RUN_ID="${RELEASE_ID}_$(date +%Y%m%d_%H%M%S)"
  WORK_ROOT="$(run_work_dir "$RUN_ID")"
fi

FINAL_ROOT="$OUTPUT_ROOT/$RELEASE_ID"
PUBLISH_ROOT="$WORK_ROOT/publish"
ENGINE_SUMS="$WORK_ROOT/state/engines.sha256"

require_file "$BOOK"
require_file "$ANCHORS"
require_exe "$PYTHON_BIN"
[[ -x "$ORDO" ]] || die "missing executable: $ORDO"

mapfile -t engine_file_list < <(engine_files)
for file in "${engine_file_list[@]}"; do
  (cd "$ENGINES_DIR" && [[ -f "$file" ]]) || die "missing engine file: $ENGINES_DIR/$file"
done

for pool in "${POOLS[@]}"; do
  games="$(pool_games_per_pair "$pool")"
  shard_games="$(pool_shard_pair_games "$pool")"
  (( games > 0 && games % 2 == 0 )) || die "$pool games per pair must be positive and even"
  (( shard_games > 0 && shard_games % 2 == 0 )) || \
    die "$pool shard games per pair must be positive and even"
  (( $(pool_concurrency "$pool") > 0 )) || die "CONCURRENCY=$CONCURRENCY is too low for $pool"
done

if (( ! RESUMING )) && [[ -e "$FINAL_ROOT" && "$OVERWRITE" != "1" ]]; then
  die "output already exists: $FINAL_ROOT; set OVERWRITE=1 to replace it"
fi

mkdir -p "$WORK_ROOT"/{working,done,failed,tmp,state,logs,workers} "$OUTPUT_ROOT"
for pool in "${POOLS[@]}"; do
  mkdir -p "$WORK_ROOT/games/$pool"
done

LOG="$WORK_ROOT/logs/master.log"
touch "$LOG"

log() {
  printf '%s %s\n' "$(date '+%Y-%m-%d %H:%M:%S')" "$*" | tee -a "$LOG"
}

write_config() {
  local key
  for key in PIN_ROOT SCRIPT_DIR RUN_ID WORK_ROOT ENGINES_DIR BOOK ANCHORS ORDO FASTCHESS \
    PYTHON_BIN OUTPUT_ROOT RELEASE_ID PREV_RELEASE_ID TIME_CONTROL HASH_MB TIMEMARGIN CONCURRENCY \
    RATING_INTERVAL POLL_SECONDS HEARTBEAT_SECONDS STALE_SECONDS MAX_FAILED_TRIES BASE_SEED \
    GAMES_PER_PAIR_1T GAMES_PER_PAIR_4T SHARD_PAIR_GAMES_1T SHARD_PAIR_GAMES_4T \
    NNUE_NAME PREV_NAME NET SHAYVERI_OPTIONS FIXED_OPPONENTS ORDO_FLAGS; do
    printf '%s=%q\n' "$key" "${!key}"
  done > "$WORK_ROOT/config.env"
}

create_pool_shards() {
  local pool="$1"
  local queue="$2"
  local remaining
  local pair_games
  local shard_index=0
  local shard_id

  remaining="$(pool_games_per_pair "$pool")"
  while (( remaining > 0 )); do
    pair_games="$(pool_shard_pair_games "$pool")"
    (( pair_games <= remaining )) || pair_games="$remaining"
    shard_index=$((shard_index + 1))
    printf -v shard_id '%s_%04d' "$pool" "$shard_index"
    {
      printf 'SHARD_ID=%q\n' "$shard_id"
      printf 'POOL=%q\n' "$pool"
      printf 'THREADS=%q\n' "$(pool_threads "$pool")"
      printf 'SHARD_CONCURRENCY=%q\n' "$(pool_concurrency "$pool")"
      printf 'PAIR_GAMES=%q\n' "$pair_games"
      printf 'ROUNDS=%q\n' "$((pair_games / 2))"
      printf 'SEED=%q\n' "$((BASE_SEED + $(pool_seed_offset "$pool") + shard_index))"
    } > "$queue/$shard_id.job"
    remaining=$((remaining - pair_games))
  done
}

# The queue appears in one step, so a worker never sees half of it.
create_queue() {
  local queue="$WORK_ROOT/queue.tmp"
  local pool

  rm -rf -- "$queue"
  mkdir "$queue"
  for pool in "${POOLS[@]}"; do
    create_pool_shards "$pool" "$queue"
  done
  count_files "$queue" '*.job' > "$WORK_ROOT/state/shard_count"
  mv "$queue" "$WORK_ROOT/queue"
}

if (( RESUMING )); then
  if [[ -f "$ENGINE_SUMS" ]]; then
    (cd "$ENGINES_DIR" && sha256sum -c --quiet "$ENGINE_SUMS") || \
      die "engine files changed since this run started"
  fi
  log "resuming run_id=$RUN_ID release=$RELEASE_ID"
else
  write_config
  log "run_id=$RUN_ID release=$RELEASE_ID previous=$PREV_RELEASE_ID"
fi
if [[ ! -d "$WORK_ROOT/queue" ]]; then
  (cd "$ENGINES_DIR" && sha256sum -- "${engine_file_list[@]}") > "$ENGINE_SUMS"
  create_queue
fi

TOTAL_SHARDS="$(< "$WORK_ROOT/state/shard_count")"
RUN_POINTER_TMP="$PIN_ROOT/current_run_id.tmp.$$"
printf '%s\n' "$RUN_ID" > "$RUN_POINTER_TMP"
mv "$RUN_POINTER_TMP" "$PIN_ROOT/current_run_id"
log "ready for workers shards=$TOTAL_SHARDS tc=$TIME_CONTROL hash=$HASH_MB"

stop_on_failure() {
  local marker
  for marker in "$WORK_ROOT/failed"/*.failed; do
    [[ -e "$marker" ]] || return 0
    printf '%s\n' "$marker"
    cat "$marker"
    die "illegal move; to replay the shard, delete the file above and resume run $RUN_ID"
  done
}

# Workers touch their shard file while they play. Only a change in its time
# counts, so clock differences between PCs do not matter.
declare -A last_beat=()
declare -A last_change=()

requeue_silent_shards() {
  local job
  local name
  local beat
  local shard_id

  for job in "$WORK_ROOT/working"/*.job; do
    [[ -e "$job" ]] || continue
    name="$(basename "$job")"
    beat="$(stat -c %Y "$job" 2>/dev/null)" || continue
    if [[ "${last_beat[$name]:-}" != "$beat" ]]; then
      last_beat[$name]="$beat"
      last_change[$name]="$SECONDS"
      continue
    fi
    (( SECONDS - ${last_change[$name]} >= STALE_SECONDS )) || continue

    shard_id="${name%%.*}"
    unset "last_beat[$name]" "last_change[$name]"
    mv "$job" "$WORK_ROOT/queue/$shard_id.job" 2>/dev/null || continue
    log "requeued shard=$shard_id reason=no_sign_of_life file=$name"
  done
}

wait_for_games() {
  local done_count
  local queued
  local working
  local status
  local last_status=""
  local idle_since="$SECONDS"
  local warned=0

  while true; do
    stop_on_failure
    requeue_silent_shards
    done_count="$(count_files "$WORK_ROOT/done" '*.done')"
    queued="$(count_files "$WORK_ROOT/queue" '*.job')"
    working="$(count_files "$WORK_ROOT/working" '*.job')"
    status="done=$done_count/$TOTAL_SHARDS queue=$queued working=$working"
    if [[ "$status" != "$last_status" ]]; then
      log "$status"
      last_status="$status"
    fi
    (( done_count < TOTAL_SHARDS )) || break

    if (( working > 0 || queued == 0 )); then
      idle_since="$SECONDS"
      warned=0
    elif (( ! warned && SECONDS - idle_since >= 60 )); then
      log "shards are waiting and no PC is playing; start a worker (logs: $WORK_ROOT/logs)"
      warned=1
    fi
    sleep "$POLL_SECONDS"
  done
}

write_losses() {
  local pool="$1"
  local output="$2"

  {
    pool_players
    printf -- '--\n'
    find "$WORK_ROOT/games/$pool" -maxdepth 1 -type f -name '*.losses' -exec cat {} +
  } | awk -F '\t' '
    !counts && $0 == "--" { counts = 1; next }
    !counts { players[++n] = $0; next }
    { time_losses[$1] += $2; crashes[$1] += $3 }
    END {
      printf "player\ttime_losses\tcrashes\n"
      for (i = 1; i <= n; i++)
        printf "%s\t%d\t%d\n", players[i], time_losses[players[i]], crashes[players[i]]
    }' > "$output"
}

analyze_pool() {
  local pool="$1"
  local publish="$PUBLISH_ROOT/$pool"
  local ordo_dir="$WORK_ROOT/tmp/ordo_$pool"
  local player
  local output
  local validation_args

  rm -rf -- "$publish" "$ordo_dir"
  mkdir -p "$publish" "$ordo_dir"
  find "$WORK_ROOT/games/$pool" -maxdepth 1 -type f -name '*.pgn' -print0 \
    | sort -z \
    | xargs -0 cat > "$publish/rating_pool.pgn"

  validation_args=(
    --pgn "$publish/rating_pool.pgn"
    --games-per-pair "$(pool_games_per_pair "$pool")"
  )
  while IFS= read -r player; do
    validation_args+=(--player "$player")
  done < <(pool_players)
  "$PYTHON_BIN" "$SCRIPT_DIR/validate_run.py" "${validation_args[@]}"

  write_losses "$pool" "$publish/losses.tsv"
  log "$pool time losses and crashes:"
  tee -a "$LOG" < "$publish/losses.tsv"

  log "$pool running Ordo"
  cp "$ANCHORS" "$ordo_dir/anchors"
  (
    cd "$ordo_dir"
    # shellcheck disable=SC2086
    "$ORDO" -p "$publish/rating_pool.pgn" $ORDO_FLAGS \
      -o results.txt -c results.csv
  ) | tee "$publish/ordo.stdout.txt"

  for output in results.txt h2h.txt results.csv cfs.csv err.csv; do
    [[ -f "$ordo_dir/$output" ]] || die "Ordo did not create $output for $pool"
    mv "$ordo_dir/$output" "$publish/$output"
  done
  "$PYTHON_BIN" "$SCRIPT_DIR/validate_run.py" "${validation_args[@]}" \
    --ordo-dir "$publish"
}

write_run_info() {
  local pool
  {
    printf 'run: %s\n' "$RUN_ID"
    printf 'release: %s (reports "%s")\n' "$RELEASE_ID" \
      "$(uci_output SHAYVERI | tr -d '\r' | sed -n 's/^id name //p')"
    printf 'previous release: %s\n' "$PREV_RELEASE_ID"
    printf 'net: %s\n' "${NET:-embedded}"
    printf 'time control: %s\n' "$TIME_CONTROL"
    printf 'time margin: %s ms\n' "$TIMEMARGIN"
    printf 'hash: %s MB\n' "$HASH_MB"
    printf 'shayveri options: %s\n' "$SHAYVERI_OPTIONS"
    printf 'book: %s\n' "$(basename "$BOOK")"
    printf 'base seed: %s\n' "$BASE_SEED"
    printf 'ordo flags: %s\n' "$ORDO_FLAGS"
    for pool in "${POOLS[@]}"; do
      printf 'pool %s: threads=%s concurrency=%s games_per_pair=%s\n' "$pool" \
        "$(pool_threads "$pool")" "$(pool_concurrency "$pool")" "$(pool_games_per_pair "$pool")"
    done
    printf '\nsha256:\n'
    cat "$ENGINE_SUMS"
  } > "$PUBLISH_ROOT/run_info.txt"
}

wait_for_games
log "all games are in; every worker PC is free"

for pool in "${POOLS[@]}"; do
  analyze_pool "$pool"
done
write_run_info

if [[ -e "$FINAL_ROOT" ]]; then
  [[ "$OVERWRITE" == "1" ]] || die "refusing to replace $FINAL_ROOT"
  rm -rf -- "$FINAL_ROOT"
fi
mv "$PUBLISH_ROOT" "$FINAL_ROOT"
rm -f "$PIN_ROOT/current_run_id"

case "$WORK_ROOT" in
  "$WORK_ROOT_BASE"/*) rm -rf -- "$WORK_ROOT" ;;
  *) die "refusing to clean unexpected work directory: $WORK_ROOT" ;;
esac

printf 'release pin complete: %s\n' "$FINAL_ROOT"
