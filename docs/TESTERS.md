# Testing SHAYVERI

Notes for rating lists and anyone running engine matches.

## Which build

| Package              | System                                 |
|----------------------|----------------------------------------|
| `windows-x64-v3`     | 64-bit Windows                         |
| `linux-x64-v3`       | 64-bit Linux with glibc 2.35 or newer  |
| `macos-intel-x64-v3` | Intel macOS                            |

Every build needs an x86-64-v3 CPU: Intel Haswell (2013), AMD Excavator, or
newer, with AVX2 and BMI2. On an older CPU the engine exits with an
illegal-instruction error. There is no separate build for older CPUs.

The network is inside the binary. No extra files are needed.

## Settings

| Option         | Default   | For matches                                       |
|----------------|-----------|---------------------------------------------------|
| `OwnBook`      | `true`    | **Set to `false`** when the GUI supplies openings |
| `Hash`         | `64`      | Any size from 1 to 32768 MB                       |
| `Threads`      | `1`       | Limited to the number of hardware threads         |
| `Ponder`       | `false`   | Leave off unless the match uses pondering         |
| `SyzygyPath`   | `<empty>` | Folder holding the Syzygy tables, if used         |
| `MoveOverhead` | `10`      | Milliseconds kept back per move for GUI delay     |
| `EvalFile`     | embedded  | Leave alone                                       |

`OwnBook` is on by default for casual use, so it is the one setting that must be
changed for a fair match. With it off, the internal book is never consulted.

Raise `MoveOverhead` to 50 or more when playing over a network or on a loaded
machine.

## Syzygy tablebases

Point `SyzygyPath` at one folder, or several joined with `;` on Windows and `:`
elsewhere. The engine replies with `info string Syzygy cardinality N`, where N is
the largest piece count it found, or with a load error. Both WDL (`.rtbw`) and
DTZ (`.rtbz`) files should be present.

## Time controls

Increment, sudden death, repeating controls such as 40 moves in 15 minutes,
fixed time, fixed depth, and fixed node limits are supported.

## Known limits

- Standard chess only. Chess960 is not supported.
- One line of play is reported. `MultiPV` is not supported.
- With one thread, a fixed depth or node limit, and a cleared hash, results
  repeat exactly. With more threads they do not.

## Reporting a problem

Please include the version (the `id name` line), the build, the engine settings,
the time control, and the PGN or UCI log.
<https://github.com/shahyaranfaz/SHAYVERI/issues>
