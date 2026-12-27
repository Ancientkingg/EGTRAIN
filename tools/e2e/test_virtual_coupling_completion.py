#!/usr/bin/env python3
"""Require baseline route completions at every requested signalling level.

Defaults to Netherlands at levels 0 and 4. For a supplied scene directory:
  python3 tools/e2e/test_virtual_coupling_completion.py --scene /path/to/Genoa --levels 5 0 4
The first level is the baseline. The level 3to4 runs every area at level 3 with --signalling-level-override 3to4.
Scene files and user settings are left untouched.
"""
import argparse
import json
import math
import shutil
import subprocess
import tempfile
from pathlib import Path

from headless_scene_smoke import headless_command
from headless_smoke import ROOT, find_executable, trajectory_end_times

# The levels that --levels accepts: an area level, or 3to4 for level 3 areas run with the override to level 4.
LEVELS = [str(level) for level in range(6)] + ["3to4"]


def completed_trains(timetable: str, trajectories: str, horizon: float) -> set[str]:
    """Count a final-stop arrival/departure only when the train also left the network."""
    lines = timetable.splitlines()
    if len(lines) % 6:
        raise ValueError("TimetablePoints.txt has an incomplete six-line train record")
    ends = trajectory_end_times(trajectories)
    completed = set()
    for index in range(0, len(lines), 6):
        train = lines[index].split()[0]
        stops = lines[index + 2].split()  # the positions, because the names in the line before may hold spaces
        arrivals = lines[index + 4].split()
        departures = lines[index + 5].split()
        if len(stops) != len(arrivals) or len(stops) != len(departures):
            raise ValueError(f"{train}: station and timetable counts differ")
        if not stops:
            continue
        arrival, departure = float(arrivals[-1]), float(departures[-1])
        if (math.isfinite(arrival) and math.isfinite(departure)
                and 0 <= arrival <= departure < horizon
                and train in ends and ends[train] < horizon - 1):
            completed.add(train)
    return completed


def check_completion_parser() -> None:
    timetable = "".join(f"{name} type\nA B C\n0 1\n0 1\n0 {arrival}\n0 {departure}\n"
                        for name, arrival, departure in (
                            ("finished", 2, 3), ("still_running", 2, 3),
                            ("no_arrival", -10000, 3), ("no_departure", 2, -10000),
                            ("backward_time", 3, 2), ("nonfinite", 2, "nan")))
    trajectories = "".join(f"{name}\t-1\t0\t0\t\t1\t2\t\t\n"
                           for name in ("finished", "no_arrival", "no_departure", "backward_time", "nonfinite"))
    trajectories += "still_running\t-1\t0\t0\t\t1\t2\t3\t\n"
    assert completed_trains(timetable, trajectories, 4) == {"finished"}
    try:
        completed_trains("incomplete\n", trajectories, 4)
    except ValueError:
        pass
    else:
        raise AssertionError("incomplete timetable was accepted")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--app", type=Path, help="QEGTRAIN executable")
    parser.add_argument("--scene", type=Path, default=ROOT / "EGTRAIN/QEGTRAIN/Scenes/Netherlands")
    parser.add_argument("--levels", nargs="+", choices=LEVELS, default=["0", "4"],
                        help="signalling levels, or 3to4; first is the baseline (default: 0 4)")
    parser.add_argument("--timeout", type=int, default=25, help="seconds that one run may take (default: 25)")
    args = parser.parse_args()
    if len(args.levels) < 2:
        parser.error("at least two signalling levels are required")
    app = args.app.resolve() if args.app else find_executable("QEGTRAIN", "QEGTRAIN_APP")
    scene = args.scene.resolve()
    metadata = json.loads((scene / "scene.json").read_text(encoding="utf-8"))
    horizon = int(metadata["simulation_settings"]["duration_seconds"])
    check_completion_parser()
    with tempfile.TemporaryDirectory(prefix="qegtrain-vc-completion-") as temp:
        root = Path(temp)
        copied_scene = root / "scene"
        shutil.copytree(scene, copied_scene)
        signalling_path = copied_scene / "signalling.json"
        signalling = json.loads(signalling_path.read_text(encoding="utf-8"))
        if not signalling.get("signalling_areas"):
            raise SystemExit("FAIL scene has no signalling areas to change")
        baseline = None
        failures = []
        for index, level in enumerate(args.levels):
            override = level == "3to4"
            for area in signalling["signalling_areas"]:
                area["level"] = 3 if override else int(level)
            signalling_path.write_text(json.dumps(signalling), encoding="utf-8")
            output = root / f"output-{index}"
            options = ["--signalling-level-override", "3to4"] if override else []
            command, env = headless_command(app, str(copied_scene), str(horizon), output, options)
            env["QEGTRAIN_E2E_SETTINGS_DIR"] = str(root / f"settings-{index}")
            proc = subprocess.run(command, cwd=app.parent, env=env, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, timeout=args.timeout)
            if proc.returncode != 0:
                raise SystemExit(f"FAIL level {level} exited with {proc.returncode}\n"
                                 + proc.stdout.decode("utf-8", errors="replace")[-4000:])
            trajectories = output / "Output" / metadata["name"] / "TrainTrajectories"
            completed = completed_trains(
                (trajectories / "TimetablePoints.txt").read_text(encoding="utf-8"),
                (trajectories / "TrainServicePathDiagram.txt").read_text(encoding="utf-8"), horizon)
            print(f"level {level}: {len(completed)} trains completed their routes", flush=True)
            if baseline is None:
                baseline = completed
                if not baseline:
                    raise SystemExit("FAIL no baseline train completed its route")
            else:
                missing = sorted(baseline - completed)
                if missing:
                    failures.append(f"level {level} did not complete baseline trains: {', '.join(missing)}")
        if failures:
            raise SystemExit("FAIL " + "\nFAIL ".join(failures))
        print(f"PASS all {len(baseline)} baseline trains completed at levels {' '.join(args.levels)}")


if __name__ == "__main__":
    main()
