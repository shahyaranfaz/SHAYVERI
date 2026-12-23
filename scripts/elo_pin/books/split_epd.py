#!/usr/bin/env python3
from pathlib import Path
import sys

inp = Path(sys.argv[1])
n = int(sys.argv[2])

lines = [line for line in inp.read_text().splitlines() if line.strip()]

outdir = Path("book_splits")
outdir.mkdir(exist_ok=True)

for i in range(n):
    chunk = lines[i::n]  # interleaved split
    out = outdir / f"{inp.stem}_split_{i+1:02}.epd"
    out.write_text("\n".join(chunk) + "\n")
    print(f"{out}: {len(chunk)} openings")

print(f"\nTotal: {len(lines)} openings split into {n} files")
