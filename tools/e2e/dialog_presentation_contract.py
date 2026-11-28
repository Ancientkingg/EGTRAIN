#!/usr/bin/env python3
"""Offscreen dialog contract using the existing creator-acceptance scene."""

import json
import os
import shutil
import subprocess
import sys
import tempfile
from datetime import datetime, timedelta
from pathlib import Path
from typing import Optional

ROOT = Path(__file__).resolve().parents[2]


def markers(output: str, prefix: str) -> dict:
    return dict(line.split("=", 1) for line in output.splitlines() if line.startswith(prefix) and "=" in line)


def launch(app: Path, settings: Path, scene: Optional[Path] = None,
           cancellation: str = "button", enlarged: bool = False) -> dict:
    env = os.environ.copy()
    env.update(QT_QPA_PLATFORM="offscreen", QEGTRAIN_E2E_SETTINGS_DIR=str(settings))
    if scene:
        env.update(QEGTRAIN_AUTOSTART="1", QEGTRAIN_E2E_REVIEW_CANCEL=cancellation)
        if enlarged:
            env["QEGTRAIN_E2E_REVIEW_ENLARGED"] = "1"
        else:
            env.pop("QEGTRAIN_E2E_REVIEW_ENLARGED", None)
        args = [str(app), "--scene", str(scene)]
        prefix = "E2E_RUN_REVIEW_"
    else:
        env["QEGTRAIN_E2E_STARTUP_CHOOSER"] = "1"
        args = [str(app)]
        prefix = "E2E_STARTUP_CHOOSER_"
    try:
        result = subprocess.run(args, cwd=ROOT / "EGTRAIN/QEGTRAIN", env=env,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, timeout=90, check=False)
    except subprocess.TimeoutExpired as error:
        output = error.stdout or b""
        if isinstance(output, bytes):
            output = output.decode(errors="replace")
        raise AssertionError(f"dialog subprocess timed out: {output[-3000:]}") from error
    if result.returncode:
        raise AssertionError(f"dialog subprocess exited {result.returncode}: {result.stdout[-3000:]}")
    values = markers(result.stdout, prefix)
    if not values:
        raise AssertionError(f"missing {prefix} markers: {result.stdout[-3000:]}")
    return values


def first_bundled_case() -> str:
    """The text of the first bundled row of the chooser: the name in scene.json of the first folder of Scenes
    in the order of QDir::Name, or that folder name with blanks for underscores when the name is missing."""
    # The chooser also lists .egscene files in Scenes; the folder holds none, so only folders are read.
    scenes = ROOT / "EGTRAIN/QEGTRAIN/Scenes"
    folder = next(path for path in sorted(scenes.iterdir(), key=lambda path: path.name)
                  if (path / "scene.json").exists())
    name = json.loads((folder / "scene.json").read_text(encoding="utf-8")).get("name")
    name = name.strip() if isinstance(name, str) else ""
    return name or folder.name.replace("_", " ")


def expected_review(scene: Path) -> tuple:
    """Fixture-derived expectations: the excess dwell warning, the missing signalling level warning and
    the warning for each single-track restriction that has no effect without a level."""
    manifest = json.loads((scene / "scene.json").read_text())
    services = json.loads((scene / "services.json").read_text())["services"]
    stock = json.loads((scene / "rolling_stock.json").read_text())
    scenarios = json.loads((scene / "scenarios.json").read_text())
    scenario = next(item for item in scenarios["scenarios"]
                    if item["id"] == scenarios["default_scenario_id"])
    duration = manifest["simulation_settings"]["duration_seconds"]
    entries = []
    warnings = 0
    for service in services:
        repeat = service.get("repeat", {})
        # The creator fixture uses explicit repeat counts and entry times.
        count = repeat["count"] if repeat else 1
        entries.extend(service["entry_time_seconds"] + index * repeat.get("headway_seconds", 0)
                       for index in range(count))
        for stop in service["stops"]:
            if "planned_arrival_seconds" in stop and "planned_departure_seconds" in stop:
                warnings += int(stop["dwell_seconds"] > stop["planned_departure_seconds"] - stop["planned_arrival_seconds"])
    signalling = json.loads((scene / "signalling.json").read_text())
    unsignalled = 0
    if not signalling.get("signalling_areas"):
        # Without any area, every distinct route section is reported once.
        unsignalled = len({block for route in signalling["routes"] for block in route["blocks"]})
        warnings += 1 + len(signalling.get("single_track_restrictions", []))
    in_period = sum(0 <= entry < duration for entry in entries)
    incidents = len(scenario["incidents"])
    start = datetime.strptime(manifest["base_time"], "%H:%M:%S")
    # A count of zero is left out of the summary and of the details.
    summary = {}
    if in_period:
        summary["Trains"] = str(in_period)
    summary["Start time"] = start.strftime("%H:%M:%S")
    summary["Duration"] = (f"{int(duration) // 3600}:{int(duration) % 3600 // 60:02}:{int(duration) % 60:02}"
                           f", until {(start + timedelta(seconds=duration)):%H:%M:%S}")
    if incidents:
        summary["Incidents"] = str(incidents)
    occurrences = f"{len(entries)} of {len(entries)} selected"
    if in_period != len(entries):
        occurrences += f", {in_period} in the run period"
    details = {"Case": manifest["name"], "Scenario": scenario["id"], "Services": str(len(services)),
               "Run occurrences": occurrences, "Compositions": str(len(stock["compositions"]))}
    if incidents:
        details["Incidents"] = str(incidents)
    return summary, details, warnings, unsignalled


def number(value: float) -> str:
    """A number as the dialog writes it, with up to twelve significant digits."""
    return format(value, ".12g")


def incident_line(incident: dict) -> tuple:
    """The label and the value of the line of the advanced run details for an incident."""
    kind = {"signal_failure": "signal failure", "train_breakdown": "train breakdown"}.get(incident["type"], incident["type"])
    target = incident["target"] or "no target"
    if "occurrence" in incident:
        target += f" #{incident['occurrence']}"
    start = number(incident["start_seconds"])
    window = (f"{start} to {number(incident['end_seconds'])} s" if "end_seconds" in incident
              else f"from {start} s, no end")
    line = f"{kind} of {target}, {window}"
    if "reduced_speed_kmh" in incident:
        line += f", reduced speed {number(incident['reduced_speed_kmh'])} km/h"
    if incident.get("terminate_at_destination"):
        line += ", ends its run at the destination"
    if incident.get("end_at_station") == "next":
        line += ", ends its run at the next station"
    elif incident.get("end_at_station"):
        line += f", ends its run at {incident['end_at_station']}"
    return f"Incident {incident['id']}", line


def contains(outer: list, inner: list) -> bool:
    x, y, width, height = outer
    ix, iy, iw, ih = inner
    return width > 0 and height > 0 and iw > 0 and ih > 0 and (x <= ix and y <= iy
            and ix + iw <= x + width and iy + ih <= y + height)


def check_review(review: dict, scene: Path, advanced: bool, cancellation: str,
                 enlarged: bool = False) -> None:
    rendered = json.loads(review["E2E_RUN_REVIEW_RENDERED"])
    summary, details, warnings, unsignalled = expected_review(scene)
    assert rendered["summary"] == summary, rendered
    actual = dict(line.split(": ", 1) for line in rendered["details"].splitlines())
    for label, value in details.items():
        assert actual.get(label) == value, (label, value, actual)
    scenarios = json.loads((scene / "scenarios.json").read_text())
    scenario = next(item for item in scenarios["scenarios"] if item["id"] == details["Scenario"])
    # Normal details hold the lines above and nothing else; advanced details add validation, incidents and delays.
    expected_labels = list(details)
    if advanced:
        if warnings:
            assert actual["Validation"] == f"{warnings} warning{'' if warnings == 1 else 's'}", actual
            expected_labels.append("Validation")
        for incident in scenario["incidents"]:
            label, line = incident_line(incident)
            assert actual.get(label) == line, (label, line, actual)
            expected_labels.append(label)
        delays = scenario.get("entrance_delays", [])
        for delay in delays:
            # The operating code of the occurrence sits in brackets between the occurrence and the station.
            line = next(line for line in rendered["details"].splitlines()
                        if line.startswith(f"Entrance delay: {number(delay['delay_seconds'])} s for "
                                           f"{delay['service']} #{delay['occurrence']}"))
            assert line.endswith(f" at {delay['station']}"), (delay, line)
        if delays:
            expected_labels.append("Entrance delay")
    assert list(actual) == expected_labels, (expected_labels, actual)
    assert rendered["context"] == f"{details['Case']} / {details['Scenario']}", rendered
    assert rendered["plainContext"] and rendered["plainDetails"], rendered
    # Inspect default semantics without pressing Enter and starting a simulation.
    assert rendered["initialFocus"] == "run" and rendered["runDefault"], rendered
    assert not rendered["cancelDefault"], rendered
    for state in ("collapsedGeometry", "expandedGeometry", "scrolledGeometry", "recollapsedGeometry"):
        geometry = rendered[state]
        dialog, footer, scroll = geometry["dialog"], geometry["footer"], geometry["scroll"]
        assert dialog[2] <= geometry["maximum"][0] and dialog[3] <= geometry["maximum"][1], geometry
        screen_width, screen_height = rendered["availableScreen"]
        assert dialog[2] <= screen_width * 9 // 10 and dialog[3] <= screen_height * 4 // 5, geometry
        assert geometry["footerVisible"] and contains(dialog, footer), geometry
        # The context line is as tall as its text: no unused space above or below it.
        assert geometry["contextHeight"][0] == geometry["contextHeight"][1], geometry
        assert contains(footer, geometry["run"]) and contains(footer, geometry["cancel"]), geometry
        assert contains(dialog, scroll) and scroll[1] + scroll[3] <= footer[1], geometry
        # The facts keep the height of their text and the names the width of the widest name, also in a dialog larger
        # than its content: the end of the body and the value column take the spare room.
        name_width = max(fact[1] for fact in geometry["facts"])
        for width, _, name_height, name_text, value_height, value_text in geometry["facts"]:
            assert width == name_width, geometry
            assert name_height == value_height == max(name_text, value_text), geometry
        if enlarged:
            assert geometry["fontPoints"] == 18 and dialog[2] <= 560 and dialog[3] <= 420, geometry
            assert geometry["controlFontPoints"] == [18, 18, 18, 18], geometry
    assert rendered["expandedGeometry"]["footer"] == rendered["scrolledGeometry"]["footer"], rendered
    collapsed_geometry, expanded_geometry = rendered["collapsedGeometry"], rendered["expandedGeometry"]
    # Expanding Run details grows the dialog up to its height limit instead of leaving the details below the fold.
    assert expanded_geometry["dialog"][3] >= collapsed_geometry["dialog"][3], rendered
    assert (expanded_geometry["scrollMaximum"] == 0
            or expanded_geometry["dialog"][3] == expanded_geometry["maximum"][1]), rendered
    # Closing Run details returns the dialog to the size it had before they opened.
    assert rendered["recollapsedGeometry"]["dialog"] == collapsed_geometry["dialog"], rendered
    keyboard = rendered["keyboard"]
    assert keyboard["bodyFocus"] == (["Loaded Data", "Validation"] if advanced else []), keyboard
    assert keyboard["tabReachedFooter"] and keyboard["backtabReturned"], keyboard
    assert contains(keyboard["viewport"], keyboard["focusedBodyRect"]), keyboard
    if enlarged:
        assert rendered["expandedGeometry"]["scrollMaximum"] > 0, rendered
        assert keyboard["scrollValue"] > 0, keyboard
    for state in ("collapsed", "recollapsed"):
        assert rendered[state] == {"checked": False, "visible": False, "arrow": "right"}, rendered
    assert rendered["expanded"] == {"checked": True, "visible": True, "arrow": "down"}, rendered
    zero = "Trains" not in summary
    # Only something that needs attention has a status line.
    status = ("No selected trains start in this period." if zero else
              f"{warnings} validation {'warning' if warnings == 1 else 'warnings'}. See Case Validation."
              if advanced and warnings else "")
    if unsignalled and not zero:
        # The status repeats the validator message, which names the sections and tracks.
        prefix = (f"No signalling area is defined. {unsignalled} of {unsignalled} route sections "
                  f"{'has' if unsignalled == 1 else 'have'} no signalling system and "
                  f"{'runs' if unsignalled == 1 else 'run'} without signalling: ")
        assert rendered["status"].startswith(prefix) and rendered["status"].endswith(")."), rendered
    else:
        assert rendered["status"] == status, rendered
    assert rendered["statusVisible"] == bool(rendered["status"]), rendered
    assert rendered["warning"] == (zero or unsignalled > 0 or (advanced and warnings > 0)), rendered
    assert rendered["runEnabled"] and rendered["rejected"] and not rendered["workerStarted"], rendered
    assert rendered["cancellation"] == cancellation, rendered
    assert review["E2E_RUN_REVIEW_DETAILS"] == "1", review
    assert review["E2E_RUN_REVIEW_ADVANCED"] == str(int(advanced)), review
    # The validation line is left out when there is nothing to count.
    assert review["E2E_RUN_REVIEW_VALIDATION_VISIBLE"] == str(int(advanced and warnings > 0)), review
    assert review["E2E_RUN_REVIEW_CANCELLED"] == "1", review
    assert review["E2E_RUN_REVIEW_UNCHANGED"] == "1", review


def main() -> None:
    if len(sys.argv) != 3:
        raise SystemExit("usage: dialog_presentation_contract.py APP CREATOR_ACCEPTANCE_SCENE")
    app, scene = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    with tempfile.TemporaryDirectory(prefix="egtrain-dialog-contract-") as temporary:
        settings = Path(temporary)
        chooser = launch(app, settings)
        assert chooser["E2E_STARTUP_CHOOSER_GROUP"] == "Bundled cases", chooser
        assert chooser["E2E_STARTUP_CHOOSER_GROUP_SELECTABLE"] == "no", chooser
        assert chooser["E2E_STARTUP_CHOOSER_FIRST"] == first_bundled_case(), chooser
        assert chooser["E2E_STARTUP_CHOOSER_OPEN_ENABLED"] == "yes", chooser
        assert chooser["E2E_STARTUP_CHOOSER_ACTION"] == "Continue", chooser
        assert chooser["E2E_STARTUP_CHOOSER_UNCHANGED"] == "yes", chooser
        for variant in ("baseline", "boundaries", "zero-in-period", "warning", "incidents", "long-context",
                        "no-signalling-area"):
            fixture = settings / variant
            shutil.copytree(scene, fixture)
            services_path = fixture / "services.json"
            services = json.loads(services_path.read_text())
            service = services["services"][0]
            duration = json.loads((fixture / "scene.json").read_text())["simulation_settings"]["duration_seconds"]
            if variant == "boundaries":
                service["entry_time_seconds"] = 0
                service["repeat"]["headway_seconds"] = duration / 2
            elif variant == "zero-in-period":
                shift = duration - service["entry_time_seconds"]
                service["entry_time_seconds"] = duration
                for stop in service["stops"]:
                    for field in ("planned_arrival_seconds", "planned_departure_seconds"):
                        if field in stop:
                            stop[field] += shift
            elif variant == "no-signalling-area":
                signalling_path = fixture / "signalling.json"
                signalling = json.loads(signalling_path.read_text())
                del signalling["signalling_areas"]
                signalling_path.write_text(json.dumps(signalling))
            elif variant == "warning":
                stop = service["stops"][0]
                stop["dwell_seconds"] = stop["planned_departure_seconds"] - stop["planned_arrival_seconds"] + 1
            elif variant in ("incidents", "long-context"):
                scenarios_path = fixture / "scenarios.json"
                scenarios = json.loads(scenarios_path.read_text())
                selected = next(item for item in scenarios["scenarios"] if item["incidents"])
                if variant == "long-context":
                    manifest_path = fixture / "scene.json"
                    manifest = json.loads(manifest_path.read_text())
                    manifest["name"] = ("Case authored & " + "long railway context " * 9).rstrip()
                    manifest_path.write_text(json.dumps(manifest))
                    selected["id"] = "scenario-<authored>-&-" + "long-context-" * 14
                    for incident in selected["incidents"]:
                        incident["id"] += "-<authored>-&-" + "long-incident-context-" * 40
                scenarios["default_scenario_id"] = selected["id"]
                scenarios_path.write_text(json.dumps(scenarios))
            services_path.write_text(json.dumps(services))
            for advanced in (False, True):
                for cancellation in ("button", "escape"):
                    run_settings = settings / f"settings-{variant}-{advanced}-{cancellation}"
                    ini = run_settings / "EGTRAIN/EGTRAIN.ini"
                    ini.parent.mkdir(parents=True, exist_ok=True)
                    ini.write_text(f"[General]\nadvancedDetails={'true' if advanced else 'false'}\n")
                    enlarged = variant == "long-context"
                    check_review(launch(app, run_settings, fixture, cancellation, enlarged),
                                 fixture, advanced, cancellation, enlarged)
            print(f"{variant}: normal/advanced details, geometry, keyboard, readiness, Cancel and Escape passed")
    print("chooser and run-review presentation contract passed")


if __name__ == "__main__":
    main()
