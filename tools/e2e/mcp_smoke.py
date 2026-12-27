#!/usr/bin/env python3
"""Smoke test of the MCP server (--mcp), through which another program runs cases.

  mcp_smoke.py QEGTRAIN

Starts the server as a client does and talks to it over standard input and output, where every line has to be a message of the
protocol. The name of the work folder has a space and a letter outside ASCII.

  * a client that starts with initialize lists and describes cases, copies one with a change, runs both and compares them. The files
    of a run are those of the same run from the command line, for every option, also for a scenario whose id has a letter outside
    ASCII, and the case itself does not change. The delays of a run count every arrival that has a planned time, a run whose trains
    lock up says so, and the last request before the end of standard input has its answer;
  * a client of version 2026-07-28, which has no handshake: a case that cannot run, a run that fails, a run that is stopped while
    another call waits for it, and as many runs at once as the server allows;
  * the end of standard input while runs go on: the server and the runs end, and the next server on the folder says that they were
    interrupted. The same when the client no longer reads the answers and many calls wait, with a second server that sees how far the
    run is, and after SIGTERM, SIGINT and SIGKILL to the process group of the server while it handles calls (macOS and Linux);
  * the options that are refused, and a start without standard input or output (macOS and Linux).
"""
import argparse
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path
from typing import Dict, List, Optional

ROOT = Path(__file__).resolve().parents[2]
# A case whose run needs more memory than the application allows when the run is very long.
LINE = ROOT / "EGTRAIN" / "QEGTRAIN" / "tests" / "fixtures" / "scenes" / "line"
TOOLS = ["list_cases", "describe_case", "read_case", "validate_case", "copy_case", "run_case", "get_run", "list_runs", "stop_run", "read_result", "compare_runs"]
HORIZON = 1500
# Long enough for the trains of Paimpol to stand 300 s in a lock-up.
LOCKUP_HORIZON = 3600
# A run of Paimpol that takes several seconds, so that it still goes on when the test ends it.
LONG_HORIZON = 36000
FIRST_DEPARTURE = "/services/Guin-Paim-EXPRESS-1/stops/0/planned_departure_seconds"
# EGTRAIN_TEST_TIMEOUT_SCALE (set by CTest in a build with -DEGTRAIN_TEST_TIMEOUT_SCALE) stretches every wait, for builds that run slowly.
SCALE = max(1, int(os.environ.get("EGTRAIN_TEST_TIMEOUT_SCALE", "1") or "1"))
REPLY_TIMEOUT = 120 * SCALE
# The server ends in a fraction of a second. A busy machine needs more.
END_TIMEOUT = 5 * SCALE
# The file that differs between two runs of the same input: the timings of the run.
TIMING_FILE = "Computing_Times.txt"


class Failure(Exception):
    pass


def expect(condition: bool, message: str) -> None:
    if not condition:
        raise Failure(message)


class Server:
    """The server and its client. A modern client is one of version 2026-07-28."""

    def __init__(self, app: Path, work: Path, modern: bool = False):
        self.work = work
        self.modern = modern
        self.last_id = 0
        self.failed = False  # the last call of a tool had isError
        self.replies: Dict[int, dict] = {}
        self.wrong_line: Optional[bytes] = None
        self.ended = False
        self.arrived = threading.Condition()
        self.reading = threading.Event()  # cleared by a client that no longer reads the answers
        self.reading.set()
        self.log = tempfile.TemporaryFile()
        # A signal to the process group of the server must not reach this test.
        self.process = subprocess.Popen([str(app), "--mcp", str(work)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.log, start_new_session=os.name != "nt")
        self.reader = threading.Thread(target=self.read, daemon=True)
        self.reader.start()
        if modern:
            found = self.request("server/discover")
            expect(found["supportedVersions"] == ["2026-07-28"] and found["resultType"] == "complete", "server/discover: %s" % found)
        else:
            agreed = self.request("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "smoke", "version": "1"}})
            expect(agreed["protocolVersion"] == "2025-06-18" and agreed["serverInfo"]["name"] == "egtrain", "initialize: %s" % agreed)
            self.write({"jsonrpc": "2.0", "method": "notifications/initialized"})

    def read(self) -> None:
        for line in self.process.stdout:
            if not line.endswith(b"\n"):
                break  # the server ended while it wrote this answer
            try:
                message = json.loads(line.decode("utf-8"))
                known = message["jsonrpc"] == "2.0" and ("result" in message) != ("error" in message)
                number = message["id"]
            except (ValueError, KeyError, TypeError):
                known = False
            with self.arrived:
                if known:
                    self.replies[number] = message
                else:
                    self.wrong_line = line
                self.arrived.notify_all()
            self.reading.wait()
        with self.arrived:
            self.ended = True
            self.arrived.notify_all()

    def write(self, message: dict) -> None:
        self.process.stdin.write(json.dumps(message).encode("utf-8") + b"\n")
        self.process.stdin.flush()

    def send(self, method: str, params: Optional[dict] = None) -> int:
        """Sends a request and returns its id."""
        self.last_id += 1
        params = dict(params or {})
        if self.modern:
            params["_meta"] = {"io.modelcontextprotocol/protocolVersion": "2026-07-28", "io.modelcontextprotocol/clientCapabilities": {}}
        self.write({"jsonrpc": "2.0", "id": self.last_id, "method": method, "params": params})
        return self.last_id

    def reply(self, number: int) -> dict:
        """The result of the request with this id, which may still have to arrive."""
        with self.arrived:
            self.arrived.wait_for(lambda: number in self.replies or self.wrong_line is not None or self.ended, REPLY_TIMEOUT)
            expect(self.wrong_line is None, "a line on standard output that is no message: %r" % self.wrong_line)
            expect(number in self.replies, "no reply to request %d\n%s" % (number, self.log_text()))
            message = self.replies.pop(number)
        expect("result" in message, "request %d has an error: %s" % (number, message))
        return message["result"]

    def request(self, method: str, params: Optional[dict] = None) -> dict:
        return self.reply(self.send(method, params))

    def send_call(self, tool: str, **arguments: object) -> int:
        return self.send("tools/call", {"name": tool, "arguments": arguments})

    def send_many_calls(self) -> List[int]:
        """Sends calls that take far longer together than the server has to end, and returns their ids."""
        return [self.send_call("validate_case", case="Copenhagen") for _ in range(200)]

    def call(self, tool: str, **arguments: object) -> dict:
        """What the tool answers. failed says whether it was an error."""
        result = self.reply(self.send_call(tool, **arguments))
        expect(json.loads(result["content"][0]["text"]) == result["structuredContent"], "%s: the text differs from the structured content" % tool)
        self.failed = result["isError"]
        return result["structuredContent"]

    def succeed(self, tool: str, **arguments: object) -> dict:
        result = self.call(tool, **arguments)
        expect(not self.failed, "%s %s: %s" % (tool, arguments, result))
        return result

    def wait_for_progress(self, run: str) -> None:
        """Waits until the run has simulated 100 s. Another server on the folder may still have to start it."""
        deadline = time.time() + REPLY_TIMEOUT
        while time.time() < deadline:
            record = self.call("get_run", run=run)
            expect(self.failed or record["state"] == "running", "the run ended early: %s" % record)
            if not self.failed and record["simulated_seconds"] >= 100:
                return
            time.sleep(0.05)
        raise Failure("%s has no progress" % run)

    def log_text(self) -> str:
        self.log.seek(0)
        return self.log.read().decode("utf-8", errors="replace")

    def wait_for_end(self) -> float:
        """Waits until the server has ended and returns how long that took in seconds."""
        start = time.monotonic()
        try:
            self.process.wait(END_TIMEOUT)
        except subprocess.TimeoutExpired:
            raise Failure("the server goes on after %d s" % END_TIMEOUT)
        seconds = time.monotonic() - start
        self.reading.set()
        self.reader.join(REPLY_TIMEOUT)
        expect(self.wrong_line is None, "a line on standard output that is no message: %r" % self.wrong_line)
        return seconds

    def close(self) -> float:
        self.process.stdin.close()
        seconds = self.wait_for_end()
        expect(self.process.returncode == 0, "the server ended with %d\n%s" % (self.process.returncode, self.log_text()))
        return seconds


def add_long_case(server: Server) -> None:
    """Makes the copy "long" of Paimpol, whose runs go on until the test ends them. runs_left finds them by the folder of the copy."""
    server.succeed("copy_case", case="Paimpol", name="long", changes=[{"file": "scene.json", "path": "/simulation_settings/duration_seconds", "value": LONG_HORIZON}])


def runs_left(work: Path) -> List[str]:
    """The runs of cases in this work folder that go on."""
    if os.name == "nt":
        # Windows does not rename a folder that a process works in, and a run works in its own folder.
        left = []
        for run in (work / "runs").iterdir():
            moved = run.with_name(run.name + " moved")
            try:
                run.rename(moved)
                moved.rename(run)
            except OSError as error:
                left.append(str(error))
        return left
    # The name of the folder that holds the work folder is unique. The server has no --scene.
    if Path("/proc").is_dir():
        commands = []
        for file in Path("/proc").glob("[0-9]*/cmdline"):
            try:
                commands.append(file.read_bytes().replace(b"\0", b" ").decode("utf-8", errors="replace"))
            except OSError:
                pass  # it ended
    else:
        commands = subprocess.run(["ps", "-Awwo", "command"], stdout=subprocess.PIPE, encoding="utf-8", errors="replace", check=True).stdout.splitlines()
    return [command for command in commands if work.parent.name in command and "--scene" in command]


def expect_no_runs(work: Path, what: str) -> None:
    deadline = time.time() + END_TIMEOUT
    while runs_left(work):
        expect(time.time() < deadline, "%s: a run goes on without the server: %s" % (what, runs_left(work)))
        time.sleep(0.05)


def files_of(folder: Path) -> Dict[str, bytes]:
    return {path.relative_to(folder).as_posix(): path.read_bytes() for path in sorted(folder.rglob("*")) if path.is_file() and path.name != TIMING_FILE}


def expect_command_line_results(app: Path, temp: Path, record: dict, options: List[str]) -> None:
    """The files of the run are those of a start from the command line with these options."""
    folder = temp / ("command line " + record["run"])
    environment = dict(os.environ, QEGTRAIN_OUTPUT_DIR=str(folder))
    subprocess.run([str(app), "--scene", record["case_path"], "-g", "0"] + options, env=environment, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=REPLY_TIMEOUT, check=True)
    output = Path(record["output"])
    expected, actual = files_of(folder / "Output" / output.name), files_of(output)
    expect(len(expected) > 5 and sorted(expected) == sorted(actual), "%s has the files %s, a start from the command line %s" % (record["run"], sorted(actual), sorted(expected)))
    different = [name for name in expected if expected[name] != actual[name]]
    expect(not different, "%s and a start from the command line differ in %s" % (record["run"], different))


def handshake_client(app: Path, temp: Path) -> None:
    server = Server(app, temp / "work é")
    expect([tool["name"] for tool in server.request("tools/list")["tools"]] == TOOLS, "tools/list does not have the tools")
    cases = {case["case"]: case["kind"] for case in server.succeed("list_cases")["cases"]}
    expect(cases.get("Paimpol") == "bundled", "list_cases: %s" % cases)
    described = server.succeed("describe_case", case="Paimpol")
    expect(len(described["services"]) == 8 and described["errors"] == 0, "describe_case: %s" % described)
    before = files_of(Path(described["path"]))
    departure = server.succeed("read_case", case="Paimpol", file="services.json", path=FIRST_DEPARTURE)["value"]

    copy = server.succeed("copy_case", case="Paimpol", name="Paimpol later", changes=[{"file": "services.json", "path": FIRST_DEPARTURE, "value": departure + 300},
                                                                                      {"file": "scenarios.json", "path": "/scenarios/-", "value": {"id": "Störung", "name": "Störung", "incidents": [], "entrance_delays": []}}])
    expect(copy["can_run"] and Path(copy["path"]) == server.work / "cases" / "Paimpol later", "copy_case: %s" % copy)
    expect(server.succeed("validate_case", case="Paimpol later")["can_run"], "the copy cannot run")
    expect(server.succeed("read_case", case="Paimpol later", file="services.json", path=FIRST_DEPARTURE)["value"] == departure + 300, "the copy does not have the change")

    base = server.succeed("run_case", case="Paimpol", duration_seconds=HORIZON, wait_seconds=600)
    other = server.succeed("run_case", case="Paimpol later", duration_seconds=HORIZON, wait_seconds=600)
    for record in (base, other):
        expect(record["state"] == "completed" and record["exit_code"] == 0 and record["simulated_seconds"] == HORIZON and record["summary"]["trains"] == 8, "run_case: %s" % record)
        expect_command_line_results(app, temp, record, ["-h", str(HORIZON)])
    log = (server.work / "runs" / base["run"] / "log.txt").read_text(encoding="utf-8")
    expect("End of Simulation" in log, "log.txt does not have what the run printed: %s" % log)
    all_options = server.succeed("run_case", case="Paimpol later", scenario="Störung", duration_seconds=HORIZON, buffer_time_seconds=30, recovery_time_percent=7.5, seed=7,
                                 signalling_level_override="4to3", passenger_history="off", detailed_trajectories=True, wait_seconds=600)
    expect_command_line_results(app, temp, all_options, ["--scenario", "Störung", "-h", str(HORIZON), "-b", "30", "-c", "7.5", "--seed", "7", "--signalling-level-override", "4to3",
                                                         "--passenger-history", "off", "--detailed-trajectories"])

    events = "TrainTrajectories/Events.csv"
    expect(events in [file["file"] for file in server.succeed("read_result", run=base["run"])["files"]], "read_result does not list the events")
    lines, offset = [], 0
    while offset is not None:
        page = server.succeed("read_result", run=base["run"], file=events, offset=offset, limit=20)
        lines += page["lines"]
        offset = page["next_offset"]
    expect(lines == (Path(base["output"]) / events).read_text(encoding="utf-8").splitlines(), "read_result does not give the events")
    compared = server.succeed("compare_runs", base=base["run"], other=other["run"])
    # The later train can run more slowly too, so this row is not always the first one.
    moved = [row["train"] for row in compared["events"]["rows"] if (row["event"], row["station"], row["difference"]) == ("departure", "Guingamp", 300)]
    expect(moved == ["Guin-Paim-EXPRESS-1-1"], "compare_runs: %s" % compared)
    expect([run["run"] for run in server.succeed("list_runs")["runs"]] == [all_options["run"], other["run"], base["run"]], "list_runs does not have the runs")

    # Every train of this case reaches its last station, and its first station has a planned arrival too.
    services = server.succeed("read_case", case=str(LINE), file="services.json", path="/services")["items"]
    planned = sum("planned_arrival_seconds" in stop for service in services for stop in service["stops"])
    summary = server.succeed("run_case", case=str(LINE), wait_seconds=600)["summary"]
    expect(summary["arrivals_with_plan"] == planned, "%d arrivals are planned: %s" % (planned, summary))

    # Without these restrictions two trains meet on the single track.
    server.succeed("copy_case", case="Paimpol", name="lock-up", changes=[{"file": "signalling.json", "path": "/single_track_restrictions", "remove": True}])
    record = server.succeed("run_case", case="lock-up", duration_seconds=LOCKUP_HORIZON, wait_seconds=600)
    expect(record["state"] == "completed" and record["messages"][0].startswith("Lock-up from ") and record["summary"]["lockups"] == 1, "a run with a lock-up: %s" % record)

    last = server.send("ping")
    server.close()
    server.reply(last)
    expect(files_of(Path(described["path"])) == before, "the case itself has changed")
    print("PASS a client with a handshake copies, runs and compares, with the files of the command line")


def modern_client(app: Path, temp: Path) -> None:
    server = Server(app, temp / "modern é", modern=True)
    refused = server.call("run_case", case="Paimpol_closure", duration_seconds=400)
    expect(server.failed and refused["errors"] > 0 and refused["diagnostics"][0]["severity"] == "error", "a case that cannot run: %s" % refused)
    failed = server.succeed("run_case", case=str(LINE), duration_seconds=2147483647, wait_seconds=600)
    expect(failed["state"] == "failed" and failed["exit_code"] == 1 and "scene.native.memory.limit" in failed["messages"][0], "a run that fails: %s" % failed)

    # A call waits for a run while the server answers others.
    add_long_case(server)
    run = server.succeed("run_case", case="long")["run"]
    waiting = server.send_call("get_run", run=run, wait_seconds=600)
    expect(server.succeed("get_run", run=run, wait_seconds=1)["state"] == "running", "%s has ended" % run)
    server.wait_for_progress(run)
    expect(waiting not in server.replies, "the call that waits got an answer")
    stopped = server.succeed("stop_run", run=run)
    expect(stopped["state"] == "stopped" and 100 <= stopped["simulated_seconds"] < LONG_HORIZON, "stop_run: %s" % stopped)
    expect(server.reply(waiting)["structuredContent"] == stopped, "the call that waits did not get the record of the run")

    # The server refuses more runs than it allows at once, and names the ones that go on.
    going: List[str] = []
    while True:
        record = server.call("run_case", case="long")
        if server.failed:
            break
        going.append(record["run"])
        expect(len(going) <= 4, "more than 4 runs at once: %s" % going)
    expect(all(name in record["message"] for name in going), "a refused run: %s" % record)
    server.wait_for_progress(going[0])
    expect(len(runs_left(server.work)) >= len(going), "%s go on, but only these are found: %s" % (going, runs_left(server.work)))
    seconds = server.close()
    expect_no_runs(server.work, "the end of standard input")

    server = Server(app, temp / "modern é", modern=True)
    states = {record["run"]: record["state"] for record in server.succeed("list_runs")["runs"]}
    expect(states == {**{name: "interrupted" for name in going}, run: "stopped", failed["run"]: "failed"}, "the runs of the server before: %s" % states)
    server.close()
    print("PASS a client without a handshake: runs that are refused, fail and are stopped; the server and %d runs ended in %.2f s" % (len(going), seconds))


def client_that_does_not_read(app: Path, temp: Path) -> None:
    server, other = Server(app, temp / "unread"), Server(app, temp / "unread")
    add_long_case(server)
    server.reading.clear()
    # Each of these answers is longer than a pipe holds. The server still does what the last call asks.
    for _ in range(3):
        server.send_call("validate_case", case="Copenhagen")
    server.send_call("run_case", case="long")
    other.wait_for_progress("run-1")
    server.send_many_calls()
    seconds = server.close()
    expect_no_runs(server.work, "the end of standard input without a reader")
    record = other.succeed("get_run", run="run-1")
    expect(record["state"] == "interrupted" and record["simulated_seconds"] >= 100, "the run of the server that ended: %s" % record)
    other.close()
    print("PASS a client that does not read: another server sees its run, and its server ended in %.2f s" % seconds)


def ended_by_signals(app: Path, temp: Path) -> None:
    for number in (signal.SIGTERM, signal.SIGINT, signal.SIGKILL):
        name = signal.Signals(number).name
        server = Server(app, temp / name)
        add_long_case(server)
        run = server.succeed("run_case", case="long")["run"]
        server.wait_for_progress(run)
        expect(len(runs_left(server.work)) == 1, "%s goes on, but these are found: %s" % (run, runs_left(server.work)))
        # The server handles the second of many calls when the signal comes, as Ctrl+C in a terminal does, to its process group.
        server.reply(server.send_many_calls()[0])
        os.killpg(server.process.pid, number)
        server.wait_for_end()
        expect(server.process.returncode == (-number if number == signal.SIGKILL else 0), "%s: the server ended with %d" % (name, server.process.returncode))
        expect_no_runs(server.work, name)
        after = Server(app, server.work)
        expect(after.succeed("get_run", run=run)["state"] == "interrupted", "%s: the run is not interrupted" % name)
        after.close()
    print("PASS SIGTERM, SIGINT and SIGKILL end the server and its runs")


def refused_options(app: Path, temp: Path) -> None:
    file = temp / "file"
    file.write_text("", encoding="utf-8")
    work = str(temp / "never made")
    cases = [
        (["--mcp"], "--mcp requires a folder"),
        (["--mcp", "-g", "0"], "--mcp requires a folder"),
        (["--mcp", work, "--scene", "a", "-h", "10"], "--mcp cannot be used together with --scene a -h 10."),
        (["-g", "1", "--mcp", work], "--mcp cannot be used together with -g 1."),
        (["--mcp", work, "case.egscene"], "--mcp cannot be used together with case.egscene."),
        (["--mcp", str(file)], "Cannot make the folder"),
    ]
    commands = [([str(app)] + arguments, message) for arguments, message in cases]
    if os.name != "nt":
        # The files that the program opens itself must not take the place of the missing stream.
        commands += [(["sh", "-c", 'exec "$0" --mcp "$1" ' + closed, str(app), work], "--mcp needs a program") for closed in ("<&-", ">&-")]
    for command, message in commands:
        process = subprocess.run(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=REPLY_TIMEOUT)
        text = process.stderr.decode("utf-8", errors="replace")
        expect(process.returncode == 1 and message in text and not process.stdout, "%s: exit %d, standard output %r\n%s" % (command, process.returncode, process.stdout, text))
    expect(not Path(work).exists(), "a refused start made the work folder")
    print("PASS --mcp refuses the options of a run and of the window")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("app", type=Path)
    app = parser.parse_args().app.resolve()
    temp = Path(tempfile.mkdtemp(prefix="qegtrain-mcp-"))
    try:
        handshake_client(app, temp)
        modern_client(app, temp)
        client_that_does_not_read(app, temp)
        if os.name != "nt":
            ended_by_signals(app, temp)
        refused_options(app, temp)
    except Failure as failure:
        print("FAIL %s" % failure, file=sys.stderr)
        print("files: %s" % temp, file=sys.stderr)
        raise SystemExit(1)
    shutil.rmtree(temp, ignore_errors=True)


if __name__ == "__main__":
    main()
