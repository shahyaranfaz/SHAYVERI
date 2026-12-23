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

echo "run_id:   $RUN_ID"
echo "release:  $RELEASE_ID (previous $PREV_RELEASE_ID)"
echo "stopped:  $(count_files "$WORK_ROOT/failed" '*.failed') illegal-move shards"
echo

printf '%-8s %8s %8s %8s\n' pool queue working done
for pool in "${POOLS[@]}"; do
  printf '%-8s %8s %8s %8s\n' "$pool" \
    "$(count_files "$WORK_ROOT/queue" "${pool}_*.job")" \
    "$(count_files "$WORK_ROOT/working" "${pool}_*.job")" \
    "$(count_files "$WORK_ROOT/done" "${pool}_*.done")"
done

echo
echo "playing now:"
find "$WORK_ROOT/working" -maxdepth 1 -type f -name '*.job' -printf '%f\n' 2>/dev/null \
  | sed -E 's/^([^.]+)\.(.*)\.job$/  \2  \1/' \
  | sort
