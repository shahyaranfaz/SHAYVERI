#!/usr/bin/env python3
"""Drive a ThreadSanitizer build through the paths where threads overlap.

Run it with `make -C debug tsan`. A race makes the engine exit, which fails the
next wait. The commands are sent without pausing so they land mid-search.
"""

import os
from pathlib import Path
import random
import sys
import time

from time_control_integration import EngineSession, initialize

SECONDS = float(os.environ.get("SHAYVERI_RACE_SECONDS", "20"))
SYZYGY = str(Path(__file__).resolve().parent / "fixtures" / "syzygy")
FENS = [
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
    "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10",
    "8/8/4kpp1/3p1b2/p6P/2B5/6P1/6K1 b - - 0 47",
    "8/8/3k4/8/1p6/8/PPK5/8 w - - 0 1",
]
SETTINGS = [
    "ucinewgame", "position startpos moves e2e4", "setoption name ClearHash",
    "setoption name Hash value 4", "setoption name Hash value 16",
    "setoption name Threads value 2", "setoption name Threads value 6",
    "setoption name EvalFile value <embedded>",
    "setoption name SyzygyPath value <empty>", f"setoption name SyzygyPath value {SYZYGY}",
]


def stress(engine: EngineSession) -> int:
    rng = random.Random(1)
    initialize(engine)
    engine.send("setoption name Threads value 4")
    engine.send(f"setoption name SyzygyPath value {SYZYGY}")
    searches = 0
    end = time.monotonic() + SECONDS
    while time.monotonic() < end:
        engine.send(f"position fen {rng.choice(FENS)}")
        kind = searches % 4
        if kind == 0:
            engine.send("go movetime 150")
        elif kind == 1:
            engine.send("go infinite")
            time.sleep(rng.choice([0, 0.002, 0.05]))
            engine.send("isready")
            engine.send("stop")
        elif kind == 2:
            engine.send("go ponder wtime 2000 btime 2000 winc 50 binc 50")
            time.sleep(rng.choice([0, 0.01, 0.1]))
            engine.send(rng.choice(["ponderhit", "stop"]))
        else:
            engine.send("go infinite")
            time.sleep(rng.choice([0, 0.02]))
            engine.send(rng.choice(SETTINGS))
        engine.wait_for_prefix("bestmove ", 30)
        searches += 1
    return searches


def main() -> int:
    engine = EngineSession()
    try:
        searches = stress(engine)
        engine.close()
        if engine.proc.returncode != 0:
            raise AssertionError(f"exit code {engine.proc.returncode}: {engine.tail()}")
    except (AssertionError, OSError) as error:
        engine.close()
        print(f"[FAIL] Race check: {error}\n{engine.tail(40)}", file=sys.stderr)
        return 1
    print(f"[PASS] Race check: {searches} overlapping searches")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
