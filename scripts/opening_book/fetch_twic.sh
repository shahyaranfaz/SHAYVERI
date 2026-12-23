#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUTPUTS_DIR="${SCRIPT_DIR}/outputs"
ZIPDIR="${OUTPUTS_DIR}/zips"
IDFILE="${ZIPDIR}/.last_id"
ADDR="${ADDR:-https://theweekinchess.com/zips}"
WOPTS="--tries=3 --timeout=30"
JOBS="${JOBS:-8}" # downloads at the same time
PGNFILE="${OUTPUTS_DIR}/twic.pgn"
TEMPFILE="${OUTPUTS_DIR}/temp.pgn"

mkdir -p "$OUTPUTS_DIR"

if [ ! -d "$ZIPDIR" ]; then
	echo "Creating folder \"${ZIPDIR}/\""
	mkdir -p "$ZIPDIR"
fi
## the first known issue of TWIC
i=210
## a very high number which will not be reached
last_i=$((9999))

if [ "$#" -eq 0 ]; then
    if [ -f "$IDFILE" ]; then
	LAST_ID=$(cat "$IDFILE")
    else
    	LAST_ID=$(cd "$ZIPDIR"; ls * 2>/dev/null | sort | tail -1 || true)
    	LAST_ID=$(basename "$LAST_ID" .zip)
    fi
    if [ -n "$LAST_ID" ]; then
        echo "Last id: ${LAST_ID}"
        i=$((${LAST_ID} + 1))
    fi
else
    if [ "$1" == "--help" ]; then
        echo "Usage: $0 [<start_issue> [<end_issue> [ <pgnfile>] ] ]"
        exit 1
    elif [ "$#" -ge 2 ]; then
        last_i=$(($2))
    fi
    i=$1
fi

if ! [[ "$JOBS" =~ ^[1-9][0-9]*$ ]]; then
    echo "error: JOBS must be a positive integer" >&2
    exit 1
fi

REBUILD="false"
if [ "$#" -eq 3 ]; then
    PGNFILE=$3
    TEMPFILE="${PGNFILE}.temp"
    mkdir -p "$(dirname "$PGNFILE")"
    REBUILD="true"
fi
ISSUES_FILE="${PGNFILE}.issues"

# Leaves a valid archive in ZIPDIR, or nothing.
fetch_issue() {
    local zip_path="${ZIPDIR}/twic$1.zip"
    if [ -s "$zip_path" ] && unzip -tq "$zip_path" >/dev/null 2>&1; then
        return
    fi
    rm -f "$zip_path"
    wget -q $WOPTS "$ADDR/twic$1g.zip" -O "$zip_path.part" || true
    if unzip -tq "$zip_path.part" >/dev/null 2>&1; then
        mv "$zip_path.part" "$zip_path"
    else
        rm -f "$zip_path.part"
    fi
}

fetch_batch() {
    local issue
    for ((issue = $1; issue <= $2; issue++)); do
        fetch_issue "$issue" &
    done
    wait
}

echo "Downloading issues $i to $last_i, $JOBS at a time..."
DOWNLOADED=()
MISSING=""
while [ -z "$MISSING" ] && [ "$i" -le "$last_i" ]; do
    batch_end=$((i + JOBS - 1))
    if [ "$batch_end" -gt "$last_i" ]; then
        batch_end=$last_i
    fi
    fetch_batch "$i" "$batch_end"
    while [ "$i" -le "$batch_end" ]; do
        if [ ! -s "${ZIPDIR}/twic${i}.zip" ]; then
            MISSING=$i
            break
        fi
        DOWNLOADED+=("$i")
        i=$((i + 1))
    done
    echo "have issues up to $((i - 1))"
done

# A missing issue ends the archive only if the site says it does not exist
# (wget exit status 8) and no later issue does. Otherwise a download failed, and
# the corpus is left alone instead of being cut short.
if [ -n "$MISSING" ]; then
    status=0
    wget -q $WOPTS --spider "$ADDR/twic${MISSING}g.zip" || status=$?
    if [ "$status" -ne 8 ]; then
        echo "error: issue $MISSING failed to download (wget status $status); run again" >&2
        exit 1
    fi
    fetch_batch $((MISSING + 1)) $((MISSING + JOBS))
    for ((later = MISSING + 1; later <= MISSING + JOBS; later++)); do
        if [ -s "${ZIPDIR}/twic${later}.zip" ]; then
            echo "error: issue $MISSING is missing but issue $later exists; run again" >&2
            exit 1
        fi
    done
fi

if [ "$REBUILD" == "true" ]; then
    if [ "${#DOWNLOADED[@]}" -eq 0 ]; then
        echo "error: no issues found" >&2
        exit 1
    fi
    # Explicit ranges are full rebuilds, so never append duplicate games.
    : > "$PGNFILE"
fi

# The issues in the corpus, one per line, for the book's metadata. A corpus
# that predates this list keeps an unknown origin instead of a partial one.
if [ ! -s "$PGNFILE" ]; then
    : > "$ISSUES_FILE"
fi

echo
echo -e "\033[33m ---------------------------------"
echo
echo -en "\033[31m Updating PGN file \033[32m$PGNFILE\033[31m (filtering for 2600+ rated players)...."

for issue in "${DOWNLOADED[@]}"; do
    # Extract to temporary file
    unzip -c "$ZIPDIR/twic${issue}.zip" > "$TEMPFILE"

    # Filter games where both players are rated 2600+
    awk '
    BEGIN { game = ""; white_elo = 0; black_elo = 0; in_game = 0 }

    /^\[Event / {
        if (in_game && white_elo >= 2600 && black_elo >= 2600) {
            print game
        }
        game = $0 "\n"
        white_elo = 0
        black_elo = 0
        in_game = 1
        next
    }

    /^\[WhiteElo "([0-9]+)"\]/ {
        split($0, parts, "\"")
        white_elo = parts[2]
        game = game $0 "\n"
        next
    }

    /^\[BlackElo "([0-9]+)"\]/ {
        split($0, parts, "\"")
        black_elo = parts[2]
        game = game $0 "\n"
        next
    }

    in_game { game = game $0 "\n" }

    END {
        if (in_game && white_elo >= 2600 && black_elo >= 2600) {
            print game
        }
    }
    ' "$TEMPFILE" >> "$PGNFILE"

    if [ -f "$ISSUES_FILE" ]; then
        echo "$issue" >> "$ISSUES_FILE"
    fi

    # Clean up temp file
    rm -f "$TEMPFILE"
done
echo $((i - 1)) > "$IDFILE"

echo -e "\033[32m done! \033[0m"
echo
echo -e "\033[33m ---------------------------------"
echo
#echo -e "\033[31m Rebuilding SCID DB....\033[33m"
#pgnscid -f ${PGNFILE}
#echo
echo -e "\033[32m done! \033[0m"
echo
echo -e "\033[33m --------------------------------- \033[0m"
echo
