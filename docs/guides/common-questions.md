# Common questions

Short answers to the questions that come up most, each with a link to the full steps. [How-to](how-to.md) has the recipes, and the [glossary](glossary.md) defines the words.

## Why is Run disabled?

**Run** is disabled while no case is open, while a run is active and while validation reports an error. A warning does not disable it. When an error blocks the run, the line under the case name in the dock **Case and Layers** shows the first error, and the status bar counts the errors, as in `Cannot run: 3 errors`. Choose **View > Case Validation** (Ctrl+Shift+V) for the whole list and fix the errors from the top ([Fix validation errors](how-to.md#fix-validation-errors)).

When **Run** is enabled but a message refuses the run, the message names the problem. `Select at least one occurrence on the Run occurrences tab of Services.` means that no occurrence is ticked on that tab. [Why a command is disabled](how-to.md#why-a-command-is-disabled) lists the other commands.

## Why did my results disappear after an edit?

Results are not part of the case. They hold the run of the case as it was, so any edit of the case discards them, with the replay and the delay baseline. If the status bar still said that the run was complete, it now says `Run results discarded: the case changed.`, or `Run results discarded and delay baseline cleared: the case changed.` when a delay baseline was set. Selecting another scenario discards the results too, but keeps the baseline. A stopped run leaves no results at all. Run the case again for new results.

What a run has already written stays. The result windows that are open keep the run they were opened for, the exports are files of their own, and the text files of the run stay in its output folder until a later run there replaces them. Export what you want to keep before you edit ([Results and exports](how-to.md#results-and-exports)).

## Where does a run write its files?

A run writes its text files, such as the energy files and the delay statistics, to the output folder of the case: `Output/<case name>` in the application data folder.

| System | Output folder of the case Paimpol |
| --- | --- |
| macOS | `~/Library/Application Support/EGTRAIN/EGTRAIN/Output/Paimpol` |
| Windows | `%APPDATA%\EGTRAIN\EGTRAIN\Output\Paimpol` |
| Linux | `~/.local/share/EGTRAIN/EGTRAIN/Output/Paimpol` |

**Simulation > Open Output Folder** opens the folder. **Simulation > Set Output Folder...** chooses another one for the next runs of the session. The exports of **Run Results** and of the result windows do not go there: each asks for its own path. [Run output](run-output.md) lists the files, and [Command-line options](command-line.md#output-folder) gives the rule and the variable `QEGTRAIN_OUTPUT_DIR`.

## How do I keep my changes to a bundled case?

Save them in a copy. EGTRAIN never writes into its installation, so **File > Save** on a bundled case asks for a new `.egscene` file, as **File > Save As...** with **Case File...** does. Make the copy before you edit, then save your edits with **File > Save** (Ctrl+S). The copy is listed in **File > Recent Cases**, and the bundled case stays as it was ([Copy and save a case](how-to.md#copy-and-save-a-case)).

If EGTRAIN closes before you save, the next start offers your edits in **Recover Unsaved Work**.

## Why can I not edit while a run is active?

While a run uses the case, the contents of the editors **Infrastructure**, **Services**, **Timetable Generation**, **Traffic Management**, **Scenarios** and **Passengers** are disabled, and so are the signalling system, the signalling areas and the routes in **Signalling**, **Edit > Undo** and **Edit > Redo**. The menu **Editors** still opens the docks. Click **Stop**, or wait until the run ends, and they are enabled again. **Case Settings**, **Rolling Stock Units**, **Compositions** and the group **Virtual coupling** of **Signalling** stay usable during a run, but an edit there discards the results of that run ([Why a command is disabled](how-to.md#why-a-command-is-disabled)).

## Where did the settings of Case Settings go?

Since version 1.4.0 the dock **Case Settings** holds only **Name**, **Description**, **Base time** and **Duration (s)**. Each other setting is in the editor of what it acts on:

| Setting | Where it is now |
| --- | --- |
| Buffer time and recovery time | The dock **Timetable Generation** ([Timetable Generation](editing-a-case.md#timetable-generation)) |
| Dwell time control | The dock **Traffic Management** ([Traffic Management](editing-a-case.md#traffic-management)) |
| Minimum turnaround, coupling and decoupling times | The group **General rolling stock connection settings** on the tab **Rolling stock connections** of the dock **Services** ([rolling stock connections](editing-a-case.md#rolling-stock-connections)) |
| Virtual coupling and the settings of levels 3 and 4 | The group **Virtual coupling** on the tab **Signalling System** of the dock **Signalling** ([Signalling](editing-a-case.md#signalling)) |
| Passenger settings, the dwell model and route choice | The tabs **General**, **Dwell Time Model** and **Route Choice Model** of the dock **Passengers** ([Passengers dock](editing-a-case.md#passengers-dock)) |
| Connection holding | Replaced by the tab **Transfer connections** of the dock **Services**; see the next question |

Apart from connection holding, the keys in `scene.json` did not change, so a case runs as before.

## Why does a train no longer wait for a late connecting train?

Up to version 1.3.1, connection holding in **Case Settings** let any departing train wait for any late train that brought enough transferring passengers. Version 1.4.0 replaces it by planned transfer connections: a train waits only for a feeder that the tab **Transfer connections** of the dock **Services** names, at that station, for at most its max wait ([transfer connections](editing-a-case.md#transfer-connections)). A case that had connection holding on and lists no transfer connection opens with the warning `scene.transfer.legacy_holding` in **Case Validation** and holds no train. Add the connections that should hold to get the waits back.

## Why do trains with passengers run more slowly than in version 1.4.0?

Since version 1.5.0 a train carries the mass of the passengers on board. A full train then accelerates more slowly, brakes over a longer distance and uses more energy, so its running times are longer. **Average passenger mass (kg)** on the tab **General** of the dock **Passengers** sets the mass of one passenger. It is 75 kg when a case sets no other value, an assumption of EGTRAIN and not a measured value. Enter 0 to run every train as if it were empty, as earlier versions did ([Passengers dock](editing-a-case.md#passengers-dock)).

## Why do some trains stand still until the end of the run?

Trains that wait for each other for good stand still until the run ends, and the trains behind them queue. A typical case is a stub terminal used in both directions: the arriving train stops in front of the occupied stub, and the departing train needs the section where it stands. When such a lock-up lasts 300 s, **Run Results** names it in a note above its table and marks the trains `(locked up)`, and the run writes `Lockups.txt` ([Results and exports](how-to.md#results-and-exports)). A [single-track restriction](scene-schema.md#single-track-restrictions) over the stub and the section in front of it lets only one direction in at a time.

## Why does the network view show no passengers?

Switch **Passengers** on in the dock **Case and Layers** (or **View > Passengers**) before you click **Run**. A run that started with it off draws no passengers, and the status bar says `Passengers show from the next run` when you turn it on later. The switch is disabled in a case without passenger records and demand slices. [Read the passengers on the network](how-to.md#read-the-passengers-on-the-network) describes the gauges, counts and station cards.

## Why does the network view show no signals?

Look at three things:

1. **Signals** is switched on in the dock **Case and Layers**.
2. The view is zoomed in. With the whole of a long line in view, the signals are too small to see.
3. The sections run at a level that has signals. ETCS Level 3 and virtual coupling have none, because a train may run up to a place behind the train ahead and not up to a border. Only the tick of the border stays. At ETCS Level 2 the border has a marker board, a blue square with a yellow triangle. The level can come from the selected scenario ([Signals on the network view](signalling-levels.md#signals-on-the-network-view)).

## Can I draw tracks on the network view?

No. The network view has no drawing tools. You add and change tracks, nodes, arcs, stations and platforms in the tables of the dock **Infrastructure** (**Editors > Infrastructure**). When the view shows no run, a click on an item of the view selects its row in that dock, and **Edit in Infrastructure** in the context menu of the item also brings the dock to the front.

[Change the infrastructure of a case](how-to.md#change-the-infrastructure-of-a-case) gives two examples, and the [tutorial on a minimal case](tutorial-minimal-scene.md) builds a line from empty tables. For many changes at once, save the case as a folder with **Case Folder...** of **File > Save As...** and edit its JSON files ([editing examples](scene-schema.md#editing-examples)).

## How do I see a time-distance graph of the trains?

Run the case to its end and choose **Diagrams > Train paths...**. In the dialog **Reference route**, choose the route to measure the distance along and click **OK**. The window draws every train on that route, with the distance across and the time downward. **Diagrams > Time / distance** draws, for each train, the distance it has covered against the time, without a reference route. For a run with passengers, choose **Passenger load** under **Display** in the panel of **Train paths** to colour each train by its passengers on board.

[View a graph of a run](how-to.md#view-a-graph-of-a-run) lists every view, and [Inspecting diagrams](diagram-navigation.md#timetable-graphs-and-train-paths) explains how to read and move the chart.

## How do I compare signalling systems on one timetable?

Make a scenario for each system, and choose its **Signalling level** and **Safety margin** on the tab **Scenario** of the dock **Scenarios**. Run one of them and click **Set delay baseline**, then select and run another and click **Compare delays** ([Signalling of a scenario](scenarios.md#signalling-of-a-scenario)). **Train separation** shows how far each train stays from the train ahead at Level 3 and with virtual coupling ([Train separation](diagram-navigation.md#train-separation)).

The bundled case `Waterloo_Surbiton` has four such scenarios: ETCS Level 2, ETCS Level 3, and virtual coupling with a constant and with a dynamic safety margin. The first train of each of its two convoys starts slowly, which is an incident, so its runs cannot be the delay baseline. Compare the arrivals in **Timetable** there ([Waterloo to Surbiton](waterloo-surbiton-case.md)).

## Why is Compare delays disabled?

**Compare delays** compares a run with a delay baseline, so it needs both:

1. A baseline. After a completed run of a scenario without incidents, entrance delays and measures, such as `baseline`, click **Set delay baseline** in the dock **Run Results**. A run in which a train waited for a transfer connection, or dwell control acted, counts as a run with measures.
2. A completed run of a scenario that has at least one incident, entrance delay, measure or timetable switch, or another signalling level or safety margin than the scenario of the baseline.

**Compare passengers** uses the same baseline. It needs only that the baseline and the run both have passengers.

Any edit of the case clears the baseline, so build the scenario before you run the baseline. The tooltip of **Compare delays** says what is missing ([Compare a scenario with a baseline](how-to.md#compare-a-scenario-with-a-baseline)).

## Can another program run a case?

Yes. A program can start EGTRAIN without its window from the command line, follow a run on the live stream, or use the MCP server, which also copies and changes cases and compares their runs. [Use EGTRAIN from other programs](automation.md) says which of the three to choose.

## What should I attach to a bug report?

Send the problem by email to [egtrain@samuelbruin.com](mailto:egtrain@samuelbruin.com), as the [Report a problem](https://egtrain.samuelbruin.com/support/) page of the EGTRAIN website says. **Report an issue** in **Help > About EGTRAIN** opens that page. Include:

- The version of EGTRAIN. **Help > About EGTRAIN** shows it under its title, after `Version`. On macOS the entry is in the menu **EGTRAIN**.
- Your system and its version, such as macOS 26 or Windows 11.
- The case, and the steps that lead to the problem.
- What you expected and what happened instead, with the exact text of any message.
- The lines around the problem in **View > Log** (Ctrl+Shift+L).
- After a crash, the crash note ([If EGTRAIN closes unexpectedly](how-to.md#if-egtrain-closes-unexpectedly)).

A case file, a log or a picture can hold data that you do not want to share. Attach a case only when the problem needs it, and remove what you do not want to share.
