# Command-line options and scene_tool

This page is for scripts, headless runs and developers; you do not need it to run EGTRAIN from a downloaded package. [Use EGTRAIN from other programs](automation.md) compares the ways in which a script or a program can run cases.

On Windows the program prints nothing in a terminal, and PowerShell does not wait for it: start it from PowerShell with `Start-Process -Wait -PassThru` and send its output to two different files with `-RedirectStandardOutput` and `-RedirectStandardError`.

## Options

| Option | Value | Default | Effect |
| --- | --- | --- | --- |
| `-n` | 1 to 5 | 1 | Selects the bundled case; see [Bundled case numbers](#bundled-case-numbers). Any other value stops the start with exit code 1 and the message `ERROR: Unknown bundled case id`, followed by the valid ids, also when `--scene` is given. |
| `--scene` | a case folder or an `.egscene` file | the folder that `-n` selects | Decides which case loads. A relative path is read from the folder the program is started in, not from the folder of the program; `-n` finds the bundled cases of the package. A missing value, or a value that starts with `-`, stops the start with exit code 1. |
| `--scenario` | the ID of a scenario | the default scenario of the case | Selects a scenario of the case that the start opens. A run without a window runs it; with a window, the **Scenarios** dock starts with it selected. The case is not changed, and a case that is opened later in the window starts with its own default scenario. An ID that the case does not have stops the start with exit code 1 and names the ones it has, as in `ERROR: The case Paimpol_closure has no scenario "x". It has: regular, closure.` A missing value, or a value that starts with `-`, stops it with exit code 1 as well. |
| `-h` | a whole number of seconds from 1 | `simulation_settings.duration_seconds` of the case | The simulation horizon. It is not help. A run whose trains would need more than 4 GiB of memory for the values they keep at each time step is refused before it starts; see [Exit codes](#exit-codes). |
| `-b` | seconds, 0 or more | `simulation_settings.buffer_time_seconds` of the case, rounded to a whole number; 0 if the case has none | Overrides the buffer time of the case; the value is not rounded. It is added to a release time of 3 s, so each blocking time of a level 0 or 2 section ends later in `BlockingTimes.txt` and in the blocking-time views; see [Capacity analysis](capacity-analysis.md). |
| `-c` | percent, 0 or more | `simulation_settings.recovery_time_percent` of the case, rounded to a whole number; 0 if the case has none | Overrides the recovery time of the case: a percentage of the running time of a block that is added to the end of each blocking time of a level 0 or 2 section; see [Capacity analysis](capacity-analysis.md). |
| `-g` | 0 or 1 | 1 | `-g 0` runs without a window and exits when the run ends. |
| `-pax` | 0 or 1 | the last choice of **View > Passengers**, 0 at the first start | Read only when `-g` is 1. In the window, a run that starts with 1 keeps the waiting passengers of the platforms for the gauges, figures, counts and station cards, while the platform bars are drawn either way; **View > Passengers** (the same switch as the Passengers check box in the Case and Layers dock) changes it while the program runs: off hides them at once, on shows them from the next run; the list of passengers waiting at a platform is updated at every time step in a run that starts with 1 and at the boarding step of a train in one that starts with 0; a case without passengers runs with 0; the provenance file records the value of the run as `pax_mode`. |
| `--interactive` (also `-interactive`) | none | off | Restores the legacy questions: asks on standard input for each of `-n`, `-g` and `-pax` that the command line leaves out; `-pax` is asked only when the window is on. An answer is read as the value of its option: an answer for `-g` or `-pax` that is not 0 or 1 stops the start with exit code 1 and the error of the option, such as `ERROR: -g requires 0 or 1.`, and an answer for `-n` that is not a valid id stops it as `-n` does. Without `--interactive` the defaults of this table apply. |
| `--detailed-trajectories` | none | off | Also writes the per-train files in `TEMP` and `TrainTrajectories/TrainPathDiagram.txt`; see [Run output](run-output.md#detailed-trajectories). |
| `--passenger-history` | `on` or `off` | `simulation_settings.passenger_history` of the case, `on` when the case does not set it | Whether a run records what each passenger does and writes `PassengerStatus/PassengerEvents.txt`; see [Run output](run-output.md). Any other value stops the start with exit code 1 and `ERROR: --passenger-history requires on or off.` |
| `--live` | a port from 0 to 65535 | off | Publishes the state of every run of the process to a ZeroMQ socket on `127.0.0.1`; 0 takes a free port. The endpoints go to `live-endpoint.json` in the [output folder](#output-folder), and the start prints them on standard error. The program removes the file when it exits. A value that is not a port stops the start with exit code 1, and a port that is in use stops it with exit code 2. |
| `--live-every` | a whole number from 1 | 1 | With `--live`: a state frame for every N-th step. Without `--live` it stops the start with exit code 1. |
| `--live-commands` | none | off | With `--live`: also binds the command socket and writes the access token to `live-endpoint.json`. A client can then pause, resume and stop the run and set its step delay; a run without a window that a client stops ends with exit code 3. Without this option, `command` and `token` in the file are `null`. Without `--live` it stops the start with exit code 1. |
| `--seed` | a whole number from 1 to 2147483646 | 789350715 | Sets the seed of the random draws; see [Random seed](#random-seed). Any other value stops the start with `ERROR: --seed requires a whole number from 1 to 2147483646.` and exit code 1. |
| `--signalling-level-override` | `3to4` or `4to3` | off | Runs every level 3 signalling area at level 4, or every level 4 area at level 3, for every run of the session; the case is not changed. It applies after the [signalling level of the scenario](scenarios.md#signalling-of-a-scenario). The provenance file records it as `signalling_level_override`, and Run Results and the result windows add `(level 3 run as 4)` or `(level 4 run as 3)` to the name of the run. Any other value stops the start with `ERROR: --signalling-level-override requires 3to4 or 4to3.` and exit code 1. |
| `--mcp` | a folder | off | Lets another program list, copy, run and compare cases through the Model Context Protocol, over standard input and output and without a window. The folder holds the copies and the runs; see [Use EGTRAIN from other programs](automation.md). A missing value, a value that starts with `-`, any other option beside it, a folder that cannot be made and a start without standard input or output end with exit code 1 and an error that says which. |
| `--help` | none | off | Prints every option with its default and exits with code 0, without opening a window. On Windows the text reaches a terminal only when the output is redirected, as the start of this page describes. |

The values of `-n`, `-h`, `-g`, `-pax`, `--live` and `--live-every` are read as whole numbers, those of `-b` and `-c` as finite decimal numbers. A missing value of `-h`, `-b`, `-c`, `-g` or `-pax`, one that is not such a number, or one outside the range in the table, which is the range that a case allows for the same setting, stops the start with exit code 1 and a message that names what the option needs, such as `ERROR: -h requires a whole number of 1 or more seconds.` or `ERROR: -b requires a number of 0 or more seconds.` `-pax` is checked only when it is read. An option that is not in this table prints `ERROR: Unknown option <name>. Run QEGTRAIN --help to list the options.` and stops the start with exit code 1. The removed options `-TSM` and `-RC` stop the start with exit code 1 and an error that names `--live`. In a launch with a window, the options of Qt, such as `-platform` and `-style`, are accepted as well.

`-h`, `-b` and `-c` apply to every run of the session, also to the runs of cases opened later, until the program exits; the case keeps its own values. With a window, **Editors > Case Settings** shows a line that names `-h`, such as `This session uses -h 600 from the command line instead of the values of the case, for every run and every case it opens.`, and **Editors > Timetable Generation** one that names `-b` and `-c`, such as `This session uses -b 30 and -c 7 from the command line instead of the values of the case, for every run and every case it opens.` `--passenger-history` and `--signalling-level-override` also apply to every run of the session, but that line does not name them.

A file name without an option opens that file, as `--scene` does. Exactly one `.egscene` file is accepted. A file of another kind, a file that does not exist, a directory and several files are reported and not opened: a window launch shows the message **Cannot Open Case**, and a headless launch prints `ERROR: Cannot open ...` and exits with 1. A case file that does not load is reported the same way in a window launch; a headless launch prints the diagnostics of the case and exits with 1, as it does for `--scene`. A window launch then starts as it does without a file name. When `--scene` is also given, `--scene` wins and the file name is ignored; a file name that opens wins over `-n`. The message box is not shown when `QEGTRAIN_DISABLE_UPDATES` or a test variable such as `QEGTRAIN_AUTOSTART` is set, but the `ERROR` line on standard error is always printed. A file name that starts with `-` is read as an option.

Examples, where `QEGTRAIN` stands for the executable of your build or package:

```bash
QEGTRAIN -n 3 -h 8000 -g 1 -pax 0
QEGTRAIN --scene path/to/case.egscene
QEGTRAIN --scene path/to/case -g 0 --scenario closure
QEGTRAIN path/to/case.egscene
QEGTRAIN --interactive
QEGTRAIN --seed 789350715
QEGTRAIN -n 2 -g 0 --detailed-trajectories
QEGTRAIN -n 2 -g 0 --live 0 --live-every 10
QEGTRAIN --scene path/to/case -g 0 --passenger-history off
QEGTRAIN --scene path/to/case -g 0 --signalling-level-override 3to4
```

## Bundled case numbers

Each number selects the case folder of that name in `EGTRAIN/QEGTRAIN/Scenes`.

| `-n` | Case folder |
| --- | --- |
| 1 | `Netherlands` |
| 2 | `Paimpol` |
| 3 | `Copenhagen` |
| 4 | `Milano_Brescia` |
| 5 | `Assignment_Gvc_Gdg_Ut` |

The case folders `Amsterdam_Hilversum_Student`, `Paimpol_closure` and `Waterloo_Surbiton` have no `-n` number. Start them with `--scene`, for example `--scene Scenes/Amsterdam_Hilversum_Student` from `EGTRAIN/QEGTRAIN`. The [student case guide](amsterdam-hilversum-student-case.md) describes the exercise of the first. A run without a window runs the default scenario of a case, which is Regular for `Paimpol_closure` and ETCS Level 2 for `Waterloo_Surbiton`. `--scenario` runs another one, such as `--scenario closure` for the closure of `Paimpol_closure`. [Run the Paimpol closure case](scenarios.md#run-the-paimpol-closure-case) runs both its scenarios in the window and compares them.

## Startup of the window

With neither `-n` nor `--scene`, and no file name that opens, the window opens the **Open a Case** window over the case that the program has already loaded: Netherlands, or the case whose number you typed when `--interactive` asked for it. With `-n`, `--scene` or a file name that opens it does not open that window. A file name that does not open shows the message **Cannot Open Case** and the program then starts as without a file name: it loads the default case, or the case of `-n`, and opens the **Open a Case** window unless `-n` is given.

A launch whose only argument is a `.egscene` file, as when the system opens a file with EGTRAIN, hands the file to a window of the same copy of EGTRAIN that is already open and ends with exit code 0. That window opens the file as **Open Case File...** in **Open a Case** does, including the question about unsaved changes, and comes to the front. A dialog that is open, such as that question or the first-run questions, holds the file back until it is closed, and the **Open a Case** window closes first. Only one window listens at a time, and it takes files only from its own copy, so a launch of a copy in another folder opens the file in a window of its own. A launch with other arguments, with `-g 0` or in a test run starts as described above. Two launches of the Linux AppImage count as different copies, because each runs from its own mount folder. When no window answers within 5 seconds, the launch opens the file itself.

`-n` and the default case find their case folder by name: first in `Scenes` next to the executable, then in `../Resources/Scenes` (the macOS app), `../share/EGTRAIN/Scenes` and `../../EGTRAIN/QEGTRAIN/Scenes`, each relative to the folder of the executable; an error in the case stops the start (see [Exit codes](#exit-codes)).

## Random seed

`--seed` sets the seed of the random draws of a run: the passenger time windows, the random demand arrivals and the passenger-dependent dwell times. Runs of the same case with the same seed give the same results. The seed is recorded as `random_seed` in the provenance file that is saved next to exported results, named `<exported file>.provenance.json`.

## Output folder

By default EGTRAIN writes its output to `<Qt AppDataLocation>/Output/<case>`, where `<case>` is the `name` of the case. `QEGTRAIN_OUTPUT_DIR` replaces the base directory, and EGTRAIN then writes `<that directory>/Output/<case>`. A run of the case that is open in the window writes to the folder of that case under its present name, not to the folder of the case that the program started with. **Simulation > Set Output Folder...** replaces the folder of every later run in that session, whichever case is open, and **Simulation > Open Output Folder** opens the folder in the file manager of the system. [Run output](run-output.md) lists the files of a run.

```bash
QEGTRAIN_OUTPUT_DIR=/tmp/egtrain-run ../../build/QEGTRAIN --scene path/to/case
```

## Log output

The warnings and events of the simulation and every Qt message go through the logging core, and each has a category and a level. The categories are `sim.setup`, `sim.step`, `sim.events`, `sim.pax`, `io.railml`, `io.zmq`, `app.run`, `app.ui` and `update`; the levels are `debug`, `info`, `warning` and `error`. A Qt message is an `app.ui` message at the level of its kind (`qDebug`, `qInfo`, `qWarning`, `qCritical`). Every category and level is on by default, except `sim.step` at `debug`. That is the line `At time <t> Train<name> is stopping at <station> at <platform>`, which a stopped train writes in every step. The progress of a run (`Time of simulation is <t>`, once in 100 steps) goes through the core too, and is written at once, so that a program that started the run can follow it. Output that does not go through the core is not changed by the variables below: the line `Graphical user interface (GUI): 0` or `1`, the line `End of Simulation` that a run without a window prints when it completes, and the diagnostics of the case.

`EGTRAIN_LOG` switches categories and levels on and off. It holds rules separated by `;` or a newline, each `pattern=true` or `pattern=false`. A pattern is a category name, a name with a `*` at the start, at the end or at both ends (`sim.*`, `*.run`, `*step*`), or `*`, with an optional level suffix (`app.ui.warning`); a later rule wins. `QT_LOGGING_RULES` still decides which Qt messages exist.

```bash
EGTRAIN_LOG='app.ui.debug=false' QEGTRAIN -n 2
```

To get the line of every stopped train back, set `EGTRAIN_LOG=sim.step=true`.

A malformed rule is skipped and the other rules apply. The program prints this line on standard error and starts as usual; the exit code does not change.

```text
WARNING: EGTRAIN_LOG has a malformed rule. It was skipped and the other rules apply. A rule is <pattern>=true or <pattern>=false, and rules are separated by ';'.
```

`EGTRAIN_LOG_FILE` names a file. The program appends every message that goes through the core to it, as `level category: text` (`warning app.ui: text`), each message on a line of its own, without a limit on its size. When the file cannot be opened, the program prints a `WARNING` line on standard error and writes no file.

The Log dock (**View > Log**, Ctrl+Shift+L) shows a message with its level and category in front, such as `warning app.ui: text`. It shows all other lines as they are written. Standard output and standard error carry the text of a message without the level and category.

## Exit codes

- 0: a run without a window that completed, `--help`, a launch that handed its file to an open window, or a start with `--mcp` that its client ended.
- 1: a bad argument (also an unknown option, a `--live` option that is not valid, a start with `--mcp` that cannot serve and a scenario that the case does not have), a case that cannot be loaded (also a case folder that cannot be read), or, without a window, a case with errors in its checks, a run in which no train was loaded, a run whose output folder cannot be created or whose `TrainTrajectories/TrainServicePathDiagram.txt` of an earlier run cannot be removed, a run whose trains would need more than 4 GiB of memory for the values they keep at each time step (`scene.native.memory.limit`, with the estimate, the number of trains and the duration) or do not fit in the memory that is free (`scene.native.memory.free`), or a run that an error stopped, such as an [output file](run-output.md) that cannot be written. The reason is printed before the program exits; for a run that an error stopped it is the line `ERROR: <reason>` on standard error, such as `ERROR: Cannot write <path>: <reason>`. With a window, a case that does not load shows the message box **Cannot Start EGTRAIN** and the program exits with 1; a case that loads but has errors in its checks opens, and Case Validation lists them. The box is not shown when `QEGTRAIN_DISABLE_UPDATES` or a test variable such as `QEGTRAIN_AUTOSTART` is set. A launch without a window with a file name that is rejected or does not load also exits with 1. A case that was saved with a newer EGTRAIN, with an older unsupported scene format or in the draft layout of the builds before 2026-08-08 is not loaded: the program prints the reason on standard error and exits with 1. With a window, `--scene` hands such a case to the window, which shows the matching dialog. A launch with a window and a file name that does not open is not an error exit: the program starts as without a file name.
- 2: the live stream that `--live` asks for cannot start, for example because its port is in use. The start stops before a run, and the reason is on standard error; a window launch also shows it in a message box.
- 3: a run without a window that a client of the live stream stopped (`--live-commands`). The program prints `ERROR: The run was stopped before it completed.` on standard error and writes no `TrainTrajectories/TrainServicePathDiagram.txt`.
- 70: an unexpected internal error during the start, also while a run without a window is prepared. The error is written to the log before the program exits.

## scene_tool

`scene_tool` works on cases without the application. Run without arguments, it prints its usage and exits with 1:

```text
Usage:
  scene_tool import <legacyDir> <sceneDir> [sceneName]
  scene_tool import-railml <file> <sceneDir> [sceneName] [--operating-period id]
  scene_tool pack <scene-directory> <output.egscene>
  scene_tool unpack <input.egscene> <output-directory>
  scene_tool export <scene-path> <outDir>
  scene_tool validate [--runnable] <scene-path>
```

| Command | Effect |
| --- | --- |
| `import` | Converts the legacy case in `<legacyDir>` into the case folder `<sceneDir>`. Without `[sceneName]`, the name is the last part of `<legacyDir>`. |
| `import-railml` | Converts the railML 2 file `<file>` into the case folder `<sceneDir>`; see [Import a railML file](how-to.md#import-a-railml-file). Without `[sceneName]`, the name is the file name without its extension. `--operating-period id` imports the train parts of that operating period instead of the period that most train parts use. |
| `pack` | Writes a case folder as an `.egscene` file. |
| `unpack` | Writes the contents of an `.egscene` file to a directory. |
| `export` | Writes legacy files for a case into `<outDir>`. |
| `validate` | Checks a case folder or an `.egscene` file and prints the diagnostics. With `--runnable` it also applies the runnable check that the application makes before it starts a run. |

`export` writes to a new folder next to `<outDir>` and moves the files into `<outDir>` only when the export is complete, so the folder that holds `<outDir>` must be writable. An export that fails before that move leaves `<outDir>` as it was. When `<outDir>` holds an earlier export, the move removes the legacy input files that this export does not write, such as old route files; other files stay.

Each command exits with 0 on success and 1 otherwise, also when a path cannot be read or an unexpected error stops the command; the reason is printed on standard error. There is no `migrate` command.

The macOS and Windows packages contain `scene_tool`: `QEGTRAIN.app/Contents/MacOS/scene_tool` inside the macOS app, and `scene_tool.exe` next to the application in the extracted or installed Windows folder.

[Opening an `.egscene` case](opening-a-case-study.md#instructor-and-command-line-use) has examples of `pack`, `validate` and `unpack`, including the rule that the unpack destination must be a new path.
