# Use EGTRAIN from other programs

A script or another program can run EGTRAIN without its window. There are three ways to do it:

| Way | What the other program gets | Choose it for |
| --- | --- | --- |
| The [command line](command-line.md) with `-g 0` | One run for each start, an exit code and the [files of the run](run-output.md) | Cases that are ready to run, from a shell script |
| The [live stream](https://egtrain.samuelbruin.com/latest/development/live-sharing.html) of `--live` | The trains and signals of each time step, and commands that pause, resume and stop the run | A display or a controller that follows a run while it goes on |
| The MCP server of `--mcp` | Answers in JSON to calls that list, describe, check, copy, run and compare cases | A program that changes cases and compares the results |

The rest of this page is about the MCP server. MCP, the [Model Context Protocol](https://modelcontextprotocol.io), is an open standard with which one program, the client, uses the tools of another, the server.

## Connect a client

The client starts the server itself and talks to it over standard input and output. It needs the path of the program, the option `--mcp` and a folder for the copies and runs that the server makes. Most clients read these from a JSON file with the entry `mcpServers`:

```json
{
  "mcpServers": {
    "egtrain": {
      "command": "/Applications/QEGTRAIN.app/Contents/MacOS/QEGTRAIN",
      "args": ["--mcp", "/path/to/egtrain-work"]
    }
  }
}
```

`command` is the path of the program:

| System | `command` |
| --- | --- |
| macOS | `/Applications/QEGTRAIN.app/Contents/MacOS/QEGTRAIN` |
| Windows, installed | `C:\\Users\\<name>\\AppData\\Local\\Programs\\EGTRAIN\\QEGTRAIN.exe` |
| Windows, portable | `QEGTRAIN.exe` in the folder that you unzipped, such as `C:\\EGTRAIN\\QEGTRAIN.exe` |
| Linux | The AppImage, such as `/path/to/QEGTRAIN-linux-x86_64.AppImage` |

- Give whole paths, because a client starts the server in a folder of its own choice. In JSON each backslash of a Windows path is written twice, also in the path of the folder.
- On macOS, open EGTRAIN once yourself before a client starts it. macOS refuses the [first start](install.md#macos-disk-image) until you allow the app.
- No other option goes with `--mcp`. The options of a run are arguments of the tool `run_case`.
- On Windows the program has standard input and output only when the program that starts it connects them, which an MCP client does. Started from a terminal there, `--mcp` ends at once with exit code 1. On macOS and Linux the same command in a terminal waits for messages until Ctrl+C, so it shows whether the path and the folder are right.

## What the server reads and writes

The server writes only in its folder, which it makes when it does not exist: each copy of a case in `cases/<name>` and each run in `runs/run-1`, `runs/run-2` and so on. The only exception is an `.egscene` file, which is unpacked in the temporary folder of the system while the server or a run reads it. The server reads the bundled cases, the copies and any other case whose whole path the client gives, and never changes a case in place. The files of a copy are an ordinary [case folder](scene-schema.md), which you can also open in the window.

The server runs with your rights, so connect only programs that you trust. It opens no port, and neither the server nor a run contacts another computer: there is no update check and there are no usage statistics.

Nothing in the folder is removed for you. Delete the folder of a copy or a run when you no longer need it; the name of the copy is then free again. The runs stay when the client closes, and the next server on the same folder can read them, but a run that still goes on ends with its server. Only on Windows, when the server is killed instead of closed, its runs go on to their end. Several clients can use one folder. Only the server that started a run can stop it or wait for it; another one sees its progress up to a second late.

## Tools

| Tool | Arguments | What it does |
| --- | --- | --- |
| `list_cases` | none | Lists the bundled cases and the copies with their name, description, base time and duration. |
| `describe_case` | `case` | Gives the settings, the number of items in each file, the signalling levels, stations, services and scenarios, and the number of errors and warnings. |
| `read_case` | `case`, `file`, `path`, `offset`, `limit` | Reads a file of the case, such as `services.json`, or the part of it at `path`. |
| `validate_case` | `case`, `scenario` | Checks whether the case can run and lists its errors and warnings, each with its place and, when there is one, a fix. |
| `copy_case` | `case`, `name`, `changes` | Makes a copy with [changes](#change-a-copy) and checks it as `validate_case` does. |
| `run_case` | `case`, `scenario`, `duration_seconds`, `buffer_time_seconds`, `recovery_time_percent`, `seed`, `signalling_level_override`, `passenger_history`, `detailed_trajectories`, `wait_seconds` | Starts a run and gives its name, such as `run-1`. An argument that is left out has the value of the case. |
| `get_run` | `run`, `wait_seconds` | Gives the state of a run, the simulated seconds, the messages, the exit code and the output folder, and for a completed run the number of trains, the arrival delays, the energy, the passenger journeys and the number of [lock-ups](glossary.md#lock-up). The messages are its errors, the warnings about the case and its lock-ups; `log.txt` has the other warnings of the simulation. |
| `list_runs` | none | Lists the runs in the folder, the newest first. |
| `stop_run` | `run` | Stops a run. The files that it wrote until then are not complete. |
| `read_result` | `run`, `file`, `offset`, `limit` | Lists the [files of a run](run-output.md), or reads the lines of one. `log.txt` holds what the run printed. |
| `compare_runs` | `base`, `other` | Gives the differences between two completed runs, `other` minus `base`: the figures of `get_run`, the arrival and departure times of each train at the stations, and the energy of each train. The largest differences come first. |

`case` is the name of a bundled case, the name of a copy, or the whole path of a case folder or an `.egscene` file. When a copy has the name of a bundled case, the name means the copy.

A run goes on after `run_case` has answered, and its results are the same as those of a start from the command line with the same options. With `wait_seconds`, which can be 600 at most, `run_case` and `get_run` answer when the run has ended, or after that time when it still goes on. Up to 4 runs go on at once, or fewer on a computer with fewer processor cores. The state of a run is one of these:

| State | Meaning |
| --- | --- |
| `running` | The run goes on. |
| `completed` | The run has reached its end, and its files are complete. |
| `failed` | The run ended with an error, which `messages` holds. |
| `stopped` | `stop_run` ended it. |
| `interrupted` | Its server ended before it did. |

Times are in seconds after the base time of the case, except in `passengers.json` and in the files of a run under `PassengerStatus`, where they count from midnight. Delays are in seconds and energy is in kWh. [Where delays are calculated](delay-analysis.md#where-delays-are-calculated) says which arrivals the delays count.

A list in `read_case`, and the list of files and a file in `read_result`, come in pages of at most 200 items or lines: `next_offset` is the `offset` of the next page, or `null` at the end. The other lists have one page. A number beside each, such as `services_left_out`, says how many items did not fit.

## Change a copy

`copy_case` makes the changes in the order of the list. These arguments make a copy of Paimpol in which one train leaves 5 minutes later, another does not run, and the run is an hour and a half long:

```json
{
  "case": "Paimpol",
  "name": "Paimpol later",
  "changes": [
    {"file": "services.json",
     "path": "/services/Guin-Paim-EXPRESS-1/stops/0/planned_departure_seconds",
     "value": 400},
    {"file": "services.json", "path": "/services/Guin-Paim-EXPRESS-3", "remove": true},
    {"file": "scene.json", "path": "/simulation_settings/duration_seconds", "value": 5400}
  ]
}
```

`file` and `path` name a place in the JSON that `read_case` shows; the [case format](scene-schema.md) has all keys. `path` is a JSON Pointer: the keys that lead to the place, each after a `/`. A step into a list is the `id` of an item, or `-` for a new item at the end. A number that is no `id` in the list is a position, counted from 0. In a step, `~1` stands for a `/`, as in `/services/IC 3000~13100` for the service `IC 3000/3100`, and `~0` for a `~`.

`value` is the new value, which can be a whole object or list. `"remove": true` takes the item or the key away instead.

- With `value`, a key at the end of the path that is not there yet is added. Every other step has to exist. When one does not, or when the changed case does not load, no copy is made, and the error says what is wrong.
- A copy that loads but has errors is made. `can_run` is then false, and `diagnostics` lists the errors.
- `not_written` lists the keys of the changed files that the copy does not have, such as a key with a typing error.

The name of a copy has at most 64 letters without accents, digits, spaces, `-`, `_` and `.`. It is also the `name` in the `scene.json` of the copy, even when a change gives another. The files of its runs are in a folder of that name.

## A script in Python

This script needs Python 3 and no other package. It makes a copy of Paimpol in which a train leaves 5 minutes later, runs the case and the copy side by side, and prints what differs. Set `PROGRAM` to the path of the program on your system.

```python
import itertools
import json
import subprocess
import sys

PROGRAM = "/Applications/QEGTRAIN.app/Contents/MacOS/QEGTRAIN"
FOLDER = "egtrain-work"

VERSION = {"io.modelcontextprotocol/protocolVersion": "2026-07-28", "io.modelcontextprotocol/clientCapabilities": {}}
numbers = itertools.count(1)
server = subprocess.Popen([PROGRAM, "--mcp", FOLDER], stdin=subprocess.PIPE, stdout=subprocess.PIPE, encoding="utf-8")


def call(tool, **arguments):
    """Calls a tool of the server and returns its answer."""
    params = {"name": tool, "arguments": arguments, "_meta": VERSION}
    request = {"jsonrpc": "2.0", "id": next(numbers), "method": "tools/call", "params": params}
    print(json.dumps(request), file=server.stdin, flush=True)
    reply = json.loads(server.stdout.readline())
    if "error" in reply:
        sys.exit(reply["error"]["message"])
    if reply["result"]["isError"]:
        sys.exit(reply["result"]["content"][0]["text"])
    return reply["result"]["structuredContent"]


departure = {"file": "services.json", "path": "/services/Guin-Paim-EXPRESS-1/stops/0/planned_departure_seconds"}
planned = call("read_case", case="Paimpol", **departure)["value"]
call("copy_case", case="Paimpol", name="Paimpol later", changes=[{**departure, "value": planned + 300}])

runs = [call("run_case", case=case)["run"] for case in ("Paimpol", "Paimpol later")]
for run in runs:
    record = call("get_run", run=run, wait_seconds=600)
    if record["state"] != "completed":
        sys.exit("\n".join([run + " is " + record["state"], *record["messages"]]))

result = call("compare_runs", base=runs[0], other=runs[1])
for figure, values in result["summary"].items():
    if values["difference"]:
        print(figure, values["base"], values["other"])
for row in result["events"]["rows"][:5]:
    print(row["train"], row["event"], row["station"], row["difference"])

server.communicate()  # ends the server
```

It prints:

```text
energy_kwh 1077.65 1069.15
energy_with_regeneration_kwh 768.441 761.871
largest_arrival_delay_seconds 807.0 875.0
mean_arrival_delay_seconds 318.049 395.439
passenger_journeys_completed 4332 4349
passenger_mean_delay_seconds 995.586 1041.955
passenger_mean_travel_seconds 3939.027 3983.706
passenger_mean_wait_seconds 2479.937 2508.273
substation_energy_kwh 1347.07 1336.44
substation_energy_with_regeneration_kwh 960.551 952.339
Guin-Paim-EXPRESS-1-1 departure Guingamp 300.0
Guin-Paim-EXPRESS-1-1 arrival Gourland 300.0
Guin-Paim-EXPRESS-1-1 departure Gourland 300.0
Guin-Paim-EXPRESS-1-1 arrival Tregonneau_Squiffiec 300.0
Guin-Paim-EXPRESS-1-1 departure Tregonneau_Squiffiec 300.0
```

A second start of the script stops at `copy_case`, because the copy is there already. Delete `egtrain-work` or choose another name.

Each message is one line of JSON-RPC 2.0. The script uses version 2026-07-28 of the protocol, in which each request says its version. The server also takes the older versions 2025-11-25, 2025-06-18 and 2024-11-05, in which a client sends `initialize` first.
