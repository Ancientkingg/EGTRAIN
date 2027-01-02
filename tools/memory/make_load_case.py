#!/usr/bin/env python3
"""Make a large case from a bundled one, to measure the memory and the time of a run.

The network of the case is laid out several times side by side, each copy with IDs of its own, and every service of the
case runs in every copy. Services that repeat without a count repeat until the end of the longer run. Passengers travel
between two stops of one service, as demand slices of an hour or as a list with legs.

Example, a day with about 10,000 trains and a million passengers:

    python3 tools/memory/make_load_case.py EGTRAIN/QEGTRAIN/Scenes/Copenhagen build/day --copies 5 --hours 24 \
        --passengers 1000000
"""

import argparse
import json
import random
import re
import shutil
from pathlib import Path

CONNECTED_BLOCK = re.compile(r"@([^@/]+)@")


def load(folder, name, default=None):
    path = folder / (name + ".json")
    if not path.exists():
        return default
    return json.loads(path.read_text(encoding="utf-8"))


class Copy:
    """Renames the IDs of one copy of the network. Copy 0 keeps them."""

    def __init__(self, number, infrastructure):
        self.suffix = "" if number == 0 else f"_net{number + 1}"
        self.offset = 100.0 * number
        tracks = sorted((track["id"] for track in infrastructure["tracks"]), key=len, reverse=True)
        self.tracks = {track: track + self.suffix for track in tracks}
        self.blocks = {}
        for block in infrastructure["blocks"]:
            new = block["id"] + self.suffix
            if block["id"].endswith("-" + block["track"]):
                new = block["id"][: -len(block["track"])] + self.tracks[block["track"]]
            self.blocks[block["id"]] = new
        self.nodes = {}
        for node in infrastructure["nodes"]:
            self.nodes[node["id"]] = self.dotted(node["id"], node["track"])

    def dotted(self, identity, track):
        if identity.startswith(track + "."):
            return self.tracks[track] + identity[len(track):]
        return identity + self.suffix

    def block(self, identity):
        if identity in self.blocks:
            return self.blocks[identity]
        return CONNECTED_BLOCK.sub(lambda match: "@" + self.blocks.get(match[1], match[1]) + "@", identity)

    def own(self, identity):
        return identity + self.suffix


def lay_out(source, copies):
    infrastructure = load(source, "infrastructure")
    signalling = load(source, "signalling")
    stations = load(source, "stations")
    services = load(source, "services")
    result = {
        "infrastructure": {key: [] for key in infrastructure},
        "signalling": {key: [] for key in signalling},
        "stations": {"stations": []},
        "services": {"services": []},
    }
    for number in range(copies):
        copy = Copy(number, infrastructure)
        out = result["infrastructure"]
        out["tracks"] += [dict(track, id=copy.tracks[track["id"]]) for track in infrastructure["tracks"]]
        out["nodes"] += [
            dict(node, id=copy.nodes[node["id"]], track=copy.tracks[node["track"]], y_km=node["y_km"] + copy.offset)
            for node in infrastructure["nodes"]
        ]
        out["arcs"] += [
            dict(arc, id=copy.dotted(arc["id"], arc["track"]), track=copy.tracks[arc["track"]],
                 **{"from": copy.nodes[arc["from"]], "to": copy.nodes[arc["to"]]})
            for arc in infrastructure["arcs"]
        ]
        out["blocks"] += [dict(block, id=copy.blocks[block["id"]], track=copy.tracks[block["track"]])
                          for block in infrastructure["blocks"]]
        out["connections"] += [
            dict(link, id=copy.own(link["id"]), **{"from": copy.nodes[link["from"]], "to": copy.nodes[link["to"]]})
            for link in infrastructure["connections"]
        ]
        out = result["signalling"]
        out["routes"] += [dict(route, id=copy.own(route["id"]), blocks=[copy.block(block) for block in route["blocks"]])
                          for route in signalling["routes"]]
        out["single_track_restrictions"] += [
            {key: copy.block(value) if isinstance(value, str) else value for key, value in limit.items()}
            for limit in signalling["single_track_restrictions"]
        ]
        for station in stations["stations"]:
            platforms = [dict(platform, id=copy.own(platform["id"]), nodes=[copy.nodes[node] for node in platform["nodes"]])
                         for platform in station.get("platforms", [])]
            result["stations"]["stations"].append(
                dict(station, id=copy.own(station["id"]), name=copy.own(station["name"]), platforms=platforms))
        for service in services["services"]:
            stops = []
            for stop in service["stops"]:
                stop = dict(stop, station=copy.own(stop["station"]))
                if "platform" in stop:
                    stop["platform"] = copy.own(stop["platform"])
                stops.append(stop)
            result["services"]["services"].append(
                dict(service, id=copy.own(service["id"]), operating_code=copy.own(service["operating_code"]),
                     route=copy.own(service["route"]), stops=stops))
    # An area covers a range of kilometres on every track, so one set of areas covers all copies.
    result["signalling"]["signalling_areas"] = signalling["signalling_areas"]
    return result


def runs_of(service, seconds):
    repeat = service.get("repeat")
    if not repeat:
        return 1
    count = repeat.get("count")
    possible = int((seconds - service["entry_time_seconds"]) // repeat["headway_seconds"]) + 1
    return max(0, min(possible, count) if count else possible)


def passengers_of(services, seconds, count, listed, seed):
    """Trips between two stops of one service, spread over the run like its trains."""
    draw = random.Random(seed)
    usable = [(service, runs_of(service, seconds)) for service in services]
    usable = [(service, runs) for service, runs in usable if len(service["stops"]) > 1 and runs > 0]
    trips = draw.choices(usable, weights=[runs for _, runs in usable], k=count)
    people = []
    cells = {}
    for number, (service, runs) in enumerate(trips):
        first, last = sorted(draw.sample(range(len(service["stops"])), 2))
        run = draw.randrange(runs)
        origin, destination = service["stops"][first]["station"], service["stops"][last]["station"]
        repeat = service.get("repeat", {}).get("headway_seconds", 0)
        planned = service["stops"][first].get("planned_departure_seconds", service["entry_time_seconds"]) + run * repeat
        planned = min(max(planned, 0.0), seconds - 1)
        if listed:
            start = max(0.0, planned - 600)
            identity = f"p{number}"
            people.append({
                "id": identity,
                "journeys": [{
                    "activity": "Work", "destination": destination, "id": identity + ":1", "origin": origin,
                    "legs": [{"id": identity + ":1:1", "origin": origin, "destination": destination, "service": service["id"],
                              "occurrence": run + 1}],
                    "planned_departure": {"start_seconds": start, "end_seconds": max(start, planned - 60)},
                    "planned_arrival": {"start_seconds": planned, "end_seconds": planned + 7200},
                }],
            })
        else:
            hour = int(planned // 3600)
            cells[hour, origin, destination] = cells.get((hour, origin, destination), 0) + 1
    slices = {}
    for (hour, origin, destination), amount in sorted(cells.items()):
        slices.setdefault(hour, []).append({"origin": origin, "destination": destination, "count": amount})
    demand = [{"id": f"hour-{hour}", "start_seconds": hour * 3600.0, "end_seconds": min((hour + 1) * 3600.0, seconds),
               "cells": entries} for hour, entries in slices.items()]
    return {"passengers": people, "demand": demand} if demand else {"passengers": people}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("case", type=Path, help="folder of the case to start from")
    parser.add_argument("output", type=Path, help="folder of the new case, which must not exist or hold an earlier result")
    parser.add_argument("--copies", type=int, default=1)
    parser.add_argument("--hours", type=float, default=24)
    parser.add_argument("--passengers", type=int, default=0)
    parser.add_argument("--listed", action="store_true", help="write every passenger with a leg instead of demand slices")
    parser.add_argument("--seed", type=int, default=1)
    options = parser.parse_args()
    if options.copies < 1 or options.hours <= 0 or options.passengers < 0:
        parser.error("copies, hours and passengers must be positive")
    marker = options.output / "load-case.txt"
    if options.output.exists():
        if not marker.exists():
            parser.error(f"{options.output} exists and is not a load case")
        shutil.rmtree(options.output)
    options.output.mkdir(parents=True)
    marker.write_text("Made by tools/memory/make_load_case.py\n", encoding="utf-8")

    seconds = float(round(options.hours * 3600))
    files = lay_out(options.case, options.copies)
    scene = load(options.case, "scene")
    scene["name"] = options.output.name
    scene["base_time"] = "00:00:00"
    scene["simulation_settings"]["duration_seconds"] = seconds
    files["scene"] = scene
    files["rolling_stock"] = load(options.case, "rolling_stock")
    files["scenarios"] = {"default_scenario_id": "baseline", "scenarios": [
        {"id": "baseline", "name": "Baseline", "entrance_delays": [], "incidents": []}]}
    services = files["services"]["services"]
    if options.passengers:
        files["passengers"] = passengers_of(services, seconds, options.passengers, options.listed, options.seed)
    for name, value in files.items():
        with (options.output / (name + ".json")).open("w", encoding="utf-8") as file:
            json.dump(value, file, indent=2, sort_keys=True)
            file.write("\n")
    print(f"{options.output}: {sum(runs_of(service, seconds) for service in services)} trains, {options.passengers} passengers")


if __name__ == "__main__":
    main()
