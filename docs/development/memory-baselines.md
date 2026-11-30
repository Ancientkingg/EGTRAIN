# Peak-memory baselines

`tools/memory/measure_peak_rss.py` records reproducible peak resident-set-size
(RSS) observations for the canonical Copenhagen and Milano-Brescia native runs.
It is a macOS-only, dependency-free measurement tool, not a benchmark or a
memory ceiling.

## Protocol

Configure and build one Release executable, then run the collector while no
other heavy workload is active. Add the macOS prefix path of
[Configure](build.md#configure) to the first line:

```bash
cmake -S . -B build -DEGTRAIN_BUILD_TESTS=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build
python3 tools/memory/measure_peak_rss.py \
  --app build/QEGTRAIN.app/Contents/MacOS/QEGTRAIN \
  --output-dir build/memory-measurements/issue-62
```

The tool runs Copenhagen first and Milano-Brescia second. Both use the same
executable and the native full headless scenario:

```text
/usr/bin/time -l <app> --scene <absolute-scene-directory> -g 0
```

The source metric is macOS `/usr/bin/time -l`'s `maximum resident set size`,
reported in bytes. It is distinct from the tool's `peak memory footprint`
statistic. Elapsed time is wall time observed around that command and is
context only, not a pass/fail threshold.

The generated `peak-rss.json` records the platform and macOS version,
measurement tool, exact command argv, case, scenario, run order, peak RSS in
bytes and derived MiB, elapsed seconds, output paths, executable, and build
type. Raw stdout and stderr are retained beside the record. Runtime output is
routed below the selected output directory. A path inside the checkout is
accepted only below ignored `build/`; source-tree output and symlinked
collector-owned paths are rejected. A usable CMake cache containing the
executable is authoritative for build type, and a conflicting `--build-type`
is rejected. The option supplies fallback metadata only when no containing
cache provides a build type.

A timeout terminates and waits for the native measurement process group. A
timeout, non-zero native run, or malformed `/usr/bin/time` output leaves the raw
logs but no successful JSON record. Review both raw logs and confirm both runs
exited with zero before citing a baseline.

## Baseline recorded 2026-08-29

The protocol above was run alone on macOS 26.6.2 (Darwin 25.6.0, arm64) using
a locally built Release executable, built with Qt 5. The collector invocation was:

```bash
python3 tools/memory/measure_peak_rss.py \
  --app build/QEGTRAIN.app/Contents/MacOS/QEGTRAIN \
  --output-dir build/memory-measurements/issue-62
```

| Order | Case | Peak RSS (bytes) | Peak RSS (MiB) | Elapsed (s) | Exit |
| ---: | --- | ---: | ---: | ---: | ---: |
| 1 | Copenhagen | 2,157,969,408 | 2,058.0 | 278.430165 | 0 |
| 2 | Milano-Brescia (`Milano_Brescia`) | 2,238,185,472 | 2,134.5 | 7.760147 | 0 |

The generated record and raw logs are under
`build/memory-measurements/issue-62`; runtime results are below its `runtime/`
directory rather than a source directory. `peak-rss.json` contains the exact
absolute native command argv and output path for each row.

Both cases peaked at almost the same value although Milano-Brescia is the much
smaller network: fixed-size arrays that were allocated for every run, whatever
the scene, dominated both. The next baseline was recorded after they were
replaced.

## Baseline recorded 2026-10-09

The runtime arrays are sized from the scene since #463 and #486. The protocol
was run twice on macOS 27.0.1 (Darwin 27.0.0, arm64) with a Release executable
built from `main` at `10cf22c`. Other builds were running on the machine at the
time, so the elapsed times are not those of an idle machine. The peak RSS of
the two runs differs by 1.6 percent for Copenhagen and 0.9 percent for
Milano-Brescia.

| Run | Case | Peak RSS (bytes) | Peak RSS (MiB) | Elapsed (s) | Exit |
| ---: | --- | ---: | ---: | ---: | ---: |
| 1 | Copenhagen | 334,839,808 | 319.3 | 42.293266 | 0 |
| 1 | Milano-Brescia (`Milano_Brescia`) | 95,256,576 | 90.8 | 2.939590 | 0 |
| 2 | Copenhagen | 329,695,232 | 314.4 | 48.098261 | 0 |
| 2 | Milano-Brescia (`Milano_Brescia`) | 96,124,928 | 91.7 | 2.122596 | 0 |

Against the baseline of 2026-08-29 the peak RSS fell from 2,058.0 MiB to about
319 MiB for Copenhagen and from 2,134.5 MiB to about 91 MiB for Milano-Brescia.

### Idle memory after startup

The idle memory is what the process holds before it has loaded a network. It is
measured by starting the executable with a scene path that does not exist: the
process initialises, reports the missing scene and exits.

```text
/usr/bin/time -l <app> --scene <path-that-does-not-exist> -g 0
```

Three runs of the same executable gave a `maximum resident set size` of
16,662,528, 16,662,528 and 16,695,296 bytes (15.9 MiB) and a
`peak memory footprint` of 5,341,712, 5,341,712 and 5,374,480 bytes (5.1 MiB).
Release v1.0.2 reached about 1.7 GB of resident memory in the same start,
because static constructors touched the fixed arrays before any scene was
loaded (#463).

## Result windows after a window run, recorded 2026-10-31

The route and blocking-time windows used to keep a preformatted CSV row for each
sample they draw, and the simulation kept the samples of every train and step
after the run had been copied into `CompletedRunData`. These numbers compare a
Release executable (Qt 6.8.3, macOS 27.0, arm64) built from `main` at
`d0bb18097` with one that makes the CSV rows only on export and frees the
samples of the trains when the run ends. Each pair ran one after the other at a
load average of about 2 to 3, so the elapsed times are not compared.

The scripted window runs of [build.md](build.md) open the windows and write their
CSV files. Both run from `EGTRAIN/QEGTRAIN`:

```text
QT_QPA_PLATFORM=offscreen QEGTRAIN_AUTOSTART=1 QEGTRAIN_E2E_ROUTE_DIAGRAM=<dir> \
  /usr/bin/time -l <app> --scene Scenes/<case> -g 1 -pax 0
QT_QPA_PLATFORM=offscreen QEGTRAIN_AUTOSTART=1 QEGTRAIN_E2E_EXPORT_DIR=<dir> \
  /usr/bin/time -l <app> --scene Scenes/<case> -g 1 -pax 0
```

`QEGTRAIN_E2E_ROUTE_DIAGRAM` opens Train paths and Timetable graph for every route
that trains use; `QEGTRAIN_E2E_EXPORT_DIR` opens the blocking-time window and the
other result views. Both write their files before the run has finished in the
window, so they show what the windows hold, not the freed samples. The CSV files of
both executables were the same byte for byte.

| Case | Hook | Peak RSS before (MiB) | Peak RSS after (MiB) | Peak footprint before (MiB) | Peak footprint after (MiB) |
| --- | --- | ---: | ---: | ---: | ---: |
| Copenhagen | route diagram | 1,982.6 | 1,411.6 | 1,466.0 | 1,001.4 |
| Copenhagen | export | 2,378.6 | 2,180.3 | 1,827.3 | 1,676.8 |
| Netherlands | route diagram | 500.0 | 457.2 | 403.5 | 357.6 |
| Netherlands | export | 536.1 | 520.3 | 426.5 | 409.0 |
| Paimpol | route diagram | 189.6 | 187.7 | 147.0 | 145.0 |
| Paimpol | export | 207.6 | 203.2 | 165.1 | 160.5 |

The Netherlands route diagram run exits with 2 in both executables, because its
timetable graph has no planned series; it has written its files by then.

After a run with only `QEGTRAIN_AUTOSTART=1`, `vmmap --summary <pid>` 30 s after
the Run Results table appeared gave these allocated bytes of the default malloc
zone:

| Case | Allocated before (MB) | Allocated after (MB) |
| --- | ---: | ---: |
| Copenhagen | 532.3 | 391.2 |
| Netherlands | 304.1 | 275.1 |

`footprint <pid>` did not fall with them: malloc keeps the freed pages of its
small regions for the next allocations of the process, such as the result
windows and the next run.

## Train step vectors, recorded 2026-11-06

Every train kept ten vectors with one entry for each step of the run: eight
doubles, a `std::string` and an `int`, 92 bytes per step. It now keeps five
doubles and a 32-bit section index, 44 bytes per step. The braking target
(`Xob`, `Vob`) is kept for the previous and the current step only, the branch
of the step (`Eq`) for the current step only, and the occupied section is an
index into the route of the train. `BX` is kept only in a run that exports
detailed trajectories, which adds 8 bytes per step.

These numbers compare a Release executable (Qt 6.8.3, macOS 27.0.1, arm64,
`EGTRAIN_IPO=OFF`) built from `main` after #1211 with one that has these
changes. Each scene ran headless and alone, three times for each executable,
with `OMP_NUM_THREADS=4` and `QT_QPA_PLATFORM=offscreen`, at a one-minute load
average of 2.0 to 3.6:

```text
/usr/bin/time -l <app> --scene <absolute-scene-directory> -g 0
```

| Case | Peak RSS before (MiB) | Peak RSS after (MiB) | Peak footprint before (MiB) | Peak footprint after (MiB) | Elapsed before (s) | Elapsed after (s) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Copenhagen | 316.5 | 241.9 | 302.4 | 227.8 | 7.15 | 6.97 |
| Netherlands | 215.0 | 201.1 | 200.9 | 187.0 | 1.61 | 1.58 |

Each value is the median of three runs. The peak RSS fell by 74.6 MiB
(24 percent) for Copenhagen and by 13.9 MiB (6 percent) for Netherlands. That
is close to the 48 bytes per step that the vectors no longer take: 71.8 MiB for
the 196 trains of Copenhagen and 14.7 MiB for the 40 trains of Netherlands,
both over 8000 steps. The instructions retired fell by less than 0.3 percent,
so these runs show no change in run time. Every output file and the standard
output of every committed scene stayed the same byte for byte, also with
detailed trajectories.

## Section arcs, recorded 2026-11-06

Every block section (`Section` in `simulation/Signalling.h`) held room for
20 arcs inside itself, 13,920 of its 14,944 bytes, while the sections of the
committed scenes have 1.0 to 4.2 arcs on average (Copenhagen 3.8 in the
infrastructure and 4.2 in the routes, Netherlands 2.8 and 2.7). The run keeps
sections in `RunInfrastructure::sections`, in each route
(`sequence_of_block_sections`) and in each train (`Train::Bs`). The arcs are
now a vector that holds exactly the arcs of the section, so a section takes
1,048 bytes plus 696 bytes for each arc. The limit of 20 arcs for a scene
section stays, with the same diagnostics.

These numbers compare a Release executable (Qt 6.8.3, macOS 27.0.1, arm64,
`EGTRAIN_IPO=OFF`) with the train step vectors of the previous section with
one that also has this change. The two ran in turns, each scene headless and
alone, three times for each executable, with `OMP_NUM_THREADS=4` and
`QT_QPA_PLATFORM=offscreen`, at a one-minute load average of 3.2 to 4.0:

```text
/usr/bin/time -l <app> --scene <absolute-scene-directory> -g 0
```

| Case | Peak RSS before (MiB) | Peak RSS after (MiB) | Peak footprint before (MiB) | Peak footprint after (MiB) | Elapsed before (s) | Elapsed after (s) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Copenhagen | 239.3 | 180.5 | 225.2 | 166.3 | 7.19 | 7.14 |
| Netherlands | 199.6 | 101.7 | 185.4 | 87.4 | 1.60 | 1.42 |

Each value is the median of three runs. The peak RSS fell by 58.8 MiB
(25 percent) for Copenhagen and by 97.9 MiB (49 percent) for Netherlands. The
instructions retired fell by 1.7 percent for Copenhagen and by 5.7 percent for
Netherlands, so the copy of the section that a train takes in each step does
not slow the run. Every output file and the standard output of every
committed scene stayed the same byte for byte, also with detailed
trajectories.

## Replay history, recorded 2026-11-08

The window kept a complete picture of the run every fifth simulated second for the
replay: 78.5 MiB of accounted payload for Copenhagen, 30.7 MiB for Netherlands. It now
keeps, for every second, the values that changed against the second before, with a full
copy every 300 seconds, and takes the positions and speeds of the trains from the samples
that the completed run holds (`CompletedRunData`), without a copy of them. Copenhagen
owns 3.68 MiB of replay payload and shares 6.68 MiB of samples with the completed run;
Netherlands owns 1.16 MiB and shares 0.61 MiB.

These numbers compare a Release executable (Qt 6.8.3, macOS 27.0.1, arm64,
`EGTRAIN_IPO=OFF`) built from `main` after #1335 with one that has this change. The two
ran in turns, three times each, with `OMP_NUM_THREADS=4` and `QT_QPA_PLATFORM=offscreen`,
at a one-minute load average of 12.1 to 16.8. Both ran from `EGTRAIN/QEGTRAIN` a window run
with the whole-run replay hook, which runs the scene to its end and exits:

```text
QT_QPA_PLATFORM=offscreen QEGTRAIN_AUTOSTART=1 QEGTRAIN_E2E_REPLAY_WHOLE_RUN=1 \
  /usr/bin/time -l <app> --scene Scenes/<case> -g 1 -pax 0
```

| Case | Peak RSS before (MiB) | Peak RSS after (MiB) | Peak footprint before (MiB) | Peak footprint after (MiB) | Elapsed before (s) | Elapsed after (s) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Copenhagen | 488.5 | 397.3 | 364.6 | 271.6 | 26.25 | 24.05 |
| Netherlands | 275.9 | 240.0 | 174.3 | 142.8 | 13.47 | 8.55 |

Each value is the median of three runs. The peak RSS fell by 91.2 MiB (19 percent) for
Copenhagen and by 35.9 MiB (13 percent) for Netherlands, and the peak footprint by 93.0 and
31.5 MiB. The machine was busy with other jobs, and the elapsed time of one executable
varied between 15.6 and 37.3 s for Copenhagen, so the elapsed times are not compared. The
simulation output of every committed scene stayed the same byte for byte.

## Passenger history, recorded 2026-11-28

A run records what each passenger does (`simulation/PassengerHistory.h`) and writes
it to `PassengerEvents.txt`, unless `simulation_settings.passenger_history` is `off` or
the run starts with `--passenger-history off`. An event takes 32 bytes and a leg of a
plan 28 bytes; both are kept in blocks (`std::deque`), so the history has no spare
capacity and never copies itself while it grows. A passenger also costs 4 bytes for
the link to its latest event.

These numbers come from one Release executable (Qt 6.12.1, macOS 27.2.1, arm64,
`EGTRAIN_IPO=OFF`) built from the branch of #1492, run headless with the history on
and off. The passengers are those of `tools/performance/passenger_scale.py` (seed 1):
on Paimpol, N passengers with one given leg on the all-stops service from Guingamp;
on Milano-Brescia, 20,000 passengers from Ospitaletto Travagliato for service 10714
to its stops up to Treviglio (`--service 10714 --window 23300 24150`), once with the
legs given and once as live journeys. Each case ran twice, on and off in turns, at a
one-minute load average of 21 to 42 from other jobs:

```text
/usr/bin/time -l <app> --scene <copy of the case with passengers.json> -g 0 --passenger-history on|off
```

The train has seats for 1,800 of them, so in the larger Paimpol runs most passengers
are refused, plan again and are refused again until no train is left. That gives
about 9 events per passenger; a journey that goes as planned has 5 (entered, planned,
waiting, boarded, arrived).

| Case | Passengers | Events | Legs | Peak footprint on (MiB) | Peak footprint off (MiB) | Peak RSS on (MiB) | Peak RSS off (MiB) | Elapsed on (s) | Elapsed off (s) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Paimpol | 1,000 | 6,200 | 1,400 | 27.3 / 27.3 | 27.3 / 27.0 | 45.5 / 45.5 | 45.5 / 45.2 | 4.81 / 4.37 | 4.32 / 4.24 |
| Paimpol | 100,000 | 916,592 | 238,864 | 426.6 / 432.8 | 415.1 / 415.3 | 565.8 / 540.9 | 529.8 / 506.6 | 9.95 / 10.57 | 8.75 / 9.06 |
| Paimpol | 1,000,000 | 9,196,634 | 2,398,878 | 3,981.1 / 3,931.6 | 3,687.6 / 3,672.0 | 2,095.9 / 1,876.8 | 1,384.8 / 1,725.6 | 75.35 / 83.18 | 77.39 / 69.58 |
| Milano-Brescia, live | 20,000 | 162,714 | 50,443 | 98.8 / 98.9 | 93.0 / 91.6 | 135.6 / 136.9 | 132.7 / 129.5 | 4.40 / 3.63 | 3.72 / 3.61 |
| Milano-Brescia, given legs | 20,000 | 165,980 | 52,076 | 122.4 / 121.8 | 115.3 / 115.8 | 160.8 / 159.7 | 148.4 / 153.7 | 4.44 / 3.93 | 4.22 / 3.81 |

Each cell gives the first and the second run. The events and legs are the rows and
legs of `PassengerEvents.txt` of a separate run with the same passengers. The records
of 1,000,000 passengers take 345 MiB (9.2 million events and 2.4 million legs), and
the peak footprint rose by 260 to 294 MiB; for 100,000 passengers they take 34 MiB
and it rose by 12 to 18 MiB, for 20,000 on Milano-Brescia by 6 to 7 MiB. The rise is
smaller than the records because the peak of the run comes before the history is
complete. The peak RSS of two runs with the same setting differed by up to 341 MiB
at 1,000,000 passengers, because the busy machine compressed memory, so the footprint
is the measure to compare. The elapsed times varied as much between two runs of the
same setting as between on and off, and are not compared; writing `PassengerEvents.txt`
(945 MB at 1,000,000 passengers) adds to the end of the run. Vectors, which grow by doubling,
would have reserved 628 MiB for the same 345 MiB of records at 1,000,000 passengers and
briefly held the old and the new copy while growing.

In the window, the completed run copies the history for the details of a passenger,
and the run frees its own copy as soon as that copy is made, so a finished run keeps
one copy until the next run. The figures above are of headless runs, which make no
such copy.
