#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="${SCRIPT_DIR:-$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)}"
PIN_ROOT="${PIN_ROOT:-$SCRIPT_DIR}"
RUN_ID="${RUN_ID:-}"

ENGINES_DIR="${ENGINES_DIR:-$PIN_ROOT/engines}"
BOOK="${BOOK:-$PIN_ROOT/books/UHO_2024_8mvs.epd}"
ANCHORS="${ANCHORS:-$PIN_ROOT/anchors}"
ORDO="${ORDO:-$PIN_ROOT/ordo}"
FASTCHESS="${FASTCHESS:-fastchess}"
PYTHON_BIN="${PYTHON_BIN:-python3}"
OUTPUT_ROOT="${OUTPUT_ROOT:-$PIN_ROOT/outputs}"
WORK_ROOT_BASE="${WORK_ROOT_BASE:-$PIN_ROOT/.work}"

RELEASE_ID="${RELEASE_ID:-}"
PREV_RELEASE_ID="${PREV_RELEASE_ID:-}"
TIME_CONTROL="${TIME_CONTROL:-10+0.1}"
HASH_MB="${HASH_MB:-64}"
TIMEMARGIN="${TIMEMARGIN:-1000}"
CONCURRENCY="${CONCURRENCY:-23}"
RATING_INTERVAL="${RATING_INTERVAL:-0}"
POLL_SECONDS="${POLL_SECONDS:-5}"
HEARTBEAT_SECONDS="${HEARTBEAT_SECONDS:-30}"
STALE_SECONDS="${STALE_SECONDS:-300}"
MAX_FAILED_TRIES="${MAX_FAILED_TRIES:-3}"
BASE_SEED="${BASE_SEED:-270000}"
OVERWRITE="${OVERWRITE:-0}"

# A pool is named after its thread count. Shards are claimed in this order.
POOLS=(1t 4t)
GAMES_PER_PAIR_1T="${GAMES_PER_PAIR_1T:-800}"
GAMES_PER_PAIR_4T="${GAMES_PER_PAIR_4T:-400}"
SHARD_PAIR_GAMES_1T="${SHARD_PAIR_GAMES_1T:-20}"
SHARD_PAIR_GAMES_4T="${SHARD_PAIR_GAMES_4T:-4}"

# v2 releases also shipped HCE, so their names carry the evaluator.
release_name() {
  case "$1" in
    v2.*) printf 'SHAYVERI %s / NNUE' "$1" ;;
    *) printf 'SHAYVERI %s' "$1" ;;
  esac
}

NNUE_NAME="${NNUE_NAME:-$(release_name "$RELEASE_ID")}"
PREV_NAME="${PREV_NAME:-$(release_name "$PREV_RELEASE_ID")}"
NET="${NET:-}"
SHAYVERI_OPTIONS="${SHAYVERI_OPTIONS:-option.OwnBook=false option.BookInfoDepth=0}"

# historical_pin plays this list too, so the previous release is added separately.
FIXED_OPPONENTS="Alexandria9,Berserk13,Ethereal14,PlentyChess7,Weiss2,SF2850,SF3000"
PAIR_COUNT=36
ORDO_FLAGS="${ORDO_FLAGS:--m anchors -W -D -s 5000 -n 23 -J -j h2h.txt -C cfs.csv -e err.csv -F 99}"

die() {
  echo "error: $*" >&2
  exit 1
}

require_file() {
  [[ -f "$1" ]] || die "missing file: $1"
}

require_exe() {
  command -v "$1" >/dev/null 2>&1 || [[ -x "$1" ]] || die "missing executable: $1"
}

current_run_id() {
  [[ -f "$PIN_ROOT/current_run_id" ]] || die "no current run id at $PIN_ROOT/current_run_id"
  tr -d '\r\n' < "$PIN_ROOT/current_run_id"
}

run_work_dir() {
  local run_id="$1"
  printf '%s/%s' "$WORK_ROOT_BASE" "$run_id"
}

pool_threads() {
  printf '%s' "${1%t}"
}

pool_concurrency() {
  printf '%s' "$((CONCURRENCY / $(pool_threads "$1")))"
}

pool_games_per_pair() {
  case "$1" in
    1t) printf '%s' "$GAMES_PER_PAIR_1T" ;;
    4t) printf '%s' "$GAMES_PER_PAIR_4T" ;;
    *) die "unknown pool: $1" ;;
  esac
}

pool_shard_pair_games() {
  case "$1" in
    1t) printf '%s' "$SHARD_PAIR_GAMES_1T" ;;
    4t) printf '%s' "$SHARD_PAIR_GAMES_4T" ;;
    *) die "unknown pool: $1" ;;
  esac
}

pool_seed_offset() {
  case "$1" in
    1t) printf '0' ;;
    4t) printf '100000' ;;
    *) die "unknown pool: $1" ;;
  esac
}

count_files() {
  local dir="$1"
  local glob="$2"
  find "$dir" -maxdepth 1 -type f -name "$glob" 2>/dev/null | wc -l
}

engine_dir_arg() {
  local dir="$1"
  if [[ "$dir" == "$PIN_ROOT/"* ]]; then
    printf '%s' "${dir#$PIN_ROOT/}"
  else
    printf '%s' "$dir"
  fi
}

shayveri_common_options() {
  [[ -z "$SHAYVERI_OPTIONS" ]] && return 0
  # shellcheck disable=SC2206
  local parts=( $SHAYVERI_OPTIONS )
  printf '%s\n' "${parts[@]}"
}

shayveri_nnue_engine_args() {
  printf '%s\n' -engine "name=$NNUE_NAME" "cmd=./SHAYVERI" \
    "dir=$(engine_dir_arg "$ENGINES_DIR")"
  [[ -z "$NET" ]] || printf '%s\n' "option.EvalFile=$NET"
  shayveri_common_options
}

shayveri_prev_engine_args() {
  printf '%s\n' -engine "name=$PREV_NAME" "cmd=./SHAYVERI_$PREV_RELEASE_ID" \
    "dir=$(engine_dir_arg "$ENGINES_DIR")"
  shayveri_common_options
}

opponent_engine_args() {
  local opponent="$1"
  case "$opponent" in
    sf2850|SF2850)
      printf '%s\n' -engine "name=SF2850" "cmd=./Stockfish18" \
        "dir=$(engine_dir_arg "$ENGINES_DIR")" "option.UCI_LimitStrength=true" "option.UCI_Elo=2850"
      ;;
    sf3000|SF3000)
      printf '%s\n' -engine "name=SF3000" "cmd=./Stockfish18" \
        "dir=$(engine_dir_arg "$ENGINES_DIR")" "option.UCI_LimitStrength=true" "option.UCI_Elo=3000"
      ;;
    Alexandria9|Berserk13|Ethereal14|PlentyChess7|Weiss2)
      printf '%s\n' -engine "name=$opponent" "cmd=./$opponent" \
        "dir=$(engine_dir_arg "$ENGINES_DIR")"
      ;;
    *)
      die "unknown opponent '$opponent'"
      ;;
  esac
}

tournament_engine_args() {
  shayveri_nnue_engine_args
  shayveri_prev_engine_args

  IFS=',' read -ra opponent_list <<< "$FIXED_OPPONENTS"
  for opponent in "${opponent_list[@]}"; do
    [[ -n "$opponent" ]] || continue
    opponent_engine_args "$opponent"
  done
}

pool_players() {
  printf '%s\n' "$NNUE_NAME" "$PREV_NAME"
  tr ',' '\n' <<< "$FIXED_OPPONENTS"
}

engine_binaries() {
  tournament_engine_args | sed -n 's|^cmd=\./||p' | sort -u
}

# The binaries and the external net, relative to ENGINES_DIR.
engine_files() {
  engine_binaries
  [[ -z "$NET" ]] || printf '%s\n' "$NET"
}

uci_output() {
  (cd "$ENGINES_DIR" && printf 'uci\nisready\nquit\n' | timeout 60 "./$1") 2>/dev/null || true
}
