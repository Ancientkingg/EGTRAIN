# Glossary of application terms

This page says what the words of the program and of its documents mean. Every entry says what a word means in EGTRAIN and where a user meets it: in a menu, a window, a field or a file. Railway words are explained only as far as the documents of EGTRAIN define them; [What is not established](signalling-levels.md#what-is-not-established) says what they do not claim. The schema and the guides stay the authority, so an entry links to them instead of repeating them.

## Cases and files

### Case

A case is what the program opens, edits, runs and saves: everything a run needs, that is infrastructure, signalling, rolling stock, services with timetables, scenarios and, optionally, passengers. It is stored as a case folder or as a case file. You meet it in **File > New Case...**, **File > Open Case...**, **File > Save As...**, the dock **Case and Layers**, which names the open case, and the command-line option `-n` ([bundled case numbers](command-line.md#bundled-case-numbers)). **File > Open Case...** and the toolbar button **Open Case** show the chooser **Open a Case**, which lists "Bundled cases" and "Recent cases" and has the button **Other ways to open...**.

### Case folder

A case folder is a case as the program reads it: a folder of JSON files. The required files are `scene.json`, `infrastructure.json`, `stations.json`, `signalling.json`, `rolling_stock.json` and `services.json`, and `scenarios.json`, `passengers.json` and `views.json` are optional on load ([case folder](scene-schema.md#case-folder), [contents of the files](scene-schema.md#version-and-files)). You meet it in **Open Case Folder...** of **Open a Case**, **File > Save** (it writes back to an ordinary open folder or case file; for a bundled case or a new case without a location it asks for a new case file name, like **Case File...** of **File > Save As...**) and **Case Folder...** of **File > Save As...**. The word "scene" names only the format of these files and the tools that read them, as in `scene.json`, the [scene schema](scene-schema.md) and `scene_tool`. "Canonical" means this form: the case folder is the editable source of truth, loading, validating and running use only it, and legacy files enter or leave only through the explicit import and export.

### Case file

A case file is a case saved as one file: a ZIP archive that holds the JSON files of a case folder and has the extension `.egscene`. It holds no results and no legacy input. **Case File...** of **File > Save As...** and `scene_tool pack` make it, and the chooser **Open a Case** (a recent case or **Open Case File...**), the option `--scene`, a file name on the command line and a double-click in Explorer or Finder open it. The folder stays the editable source format and the case file is its transport form ([opening a case](opening-a-case-study.md), [case file format](scene-bundle.md)).

### V1 and V2

V1 and V2 are names of formats that appear in page titles and file names. V1 is the scene data, a folder of JSON files numbered by `schema_version` in `scene.json`, and V2 is the case file container, numbered by `bundle_version`. The two numbers are independent. A reader of the program needs only the words case folder and case file; see [case file format](scene-bundle.md).

### Scene version

These version numbers are independent: the version of the application, the `schema_version` of the scene data and the `bundle_version` of a case file. The application version that a case was saved with is provenance and does not by itself lead to an upgrade offer. When you open a case the program checks the versions and never changes the file, and a case that it can open opens directly. Otherwise it shows one of these dialogs: **Older Case Not Supported**, **Newer Case** (with the button **Check for Updates...**), **Cannot Open Case** (the message names the first three problems and counts the rest) or **Older Case**. **Older Case** offers **Upgrade a Copy...**, which writes an upgraded copy and leaves the original unchanged, and it appears only for a version that has a registered migration. [Cases that do not open](opening-a-case-study.md#cases-that-do-not-open) describes the dialogs.

### Legacy case

A legacy case is the input format of earlier versions: a folder of text files, for example `Routes/Route<N>.txt`, with a train definition as one line of whitespace-separated tokens. The program does not run it. **File > Import Legacy Case...** (also **Other ways to open... > Import Legacy Case...** in the chooser) and `scene_tool import` convert it into a new case folder at a destination you choose and leave the source unchanged; **File > Import railML...** and `scene_tool import-railml` do the same for a railML 2 file ([import a railML file](how-to.md#import-a-railml-file)); what could not be converted is listed in `import_report` in `scene.json`, and the dock **Loaded Data** shows its counts. `scene_tool export` writes legacy files from a case for other tools, and edits to them do not flow back. See [convert a legacy case](scene-schema.md#convert-a-legacy-case), [scene_tool](command-line.md#scene_tool) and the [migration matrix](v1-scene-migration-matrix.md), which says what each legacy file becomes.

### Provenance

Provenance names two things. Each export of results (**Export CSV...**, **Export PNG...**) writes a file with the same name plus `.provenance.json` beside it; it records the run that produced the export, and [Random seed](command-line.md#random-seed) names the seed that it holds. Rolling stock units carry descriptive source references, shown as **Parameter file** and **Traction file** in the dock **Rolling Stock Units** (the keys `data_file` and `traction_file` under `source`). The program does not reopen those files for a run ([review what loaded](main-window.md#review-what-loaded)).

### Views file

`views.json` is optional display data: the drawing level, region and visibility of tracks and the coordinates of stations in the network view. It changes nothing in topology, signalling, services or results, and case folders and case files keep it. The "level" in it is a drawing level and has nothing to do with a signalling level. See [views.json](scene-schema.md#viewsjson-and-runtime-metadata).

### Output folder

The output folder is the folder where a run writes its text output. **Simulation > Set Output Folder...** chooses it for the next run, and **Simulation > Open Output Folder** opens it. [Output folder](command-line.md#output-folder) gives the default and the environment variable that replaces it. [Run output files](run-output.md) lists the files of a run. The exports (**Export CSV...**, **Export PNG...**) ask for their own path and are not written there.

## Checking, running and results

### Validation

Validation is the program's check of a case; each finding is a diagnostic with a severity (error, warning or info), a code such as `scene.ref.unresolved`, a message, a file and path and a suggested fix. Its layers are structural (files, JSON shape, required sections), semantic (references, identifiers, values, timetables, incidents) and runnable (the minimum a run needs). It runs when a case opens, after each edit, after a save and just before a run: an error disables **Run**, warnings and info do not, and **Save** stays allowed with semantic errors. You meet it in the dock **Case Validation** (**View > Case Validation**; columns **Severity**, **Code**, **Message**, **Item**, **File**, **Path** and **Fix**; a double-click on a row opens its item) and in `scene_tool validate`, where `--runnable` applies the check that Run applies.

### Run

A run is a simulation of the open case with the selected scenario and the ticked occurrences. You start it with the toolbar button **Run** or **Simulation > Run** (Ctrl+R). They are disabled while no case is loaded, while a run is active and while validation reports an error; with no occurrence ticked, starting a run shows the message `Select at least one occurrence on the Run occurrences tab of Services.`, titled **Cannot Run Case** on Windows and Linux. Otherwise the dialog **Run simulation** shows **Trains**, **Start time**, **Duration** and, when the scenario has any, **Incidents**, and its button **Run simulation** starts the run. A run uses the case as it is in the window, including unsaved edits.

### Runtime

The runtime is the working data that a run builds in memory from the case: the infrastructure and signalling, the services and their trains, the selected scenario and the passengers. It is not part of the case. The dock **Loaded Data** (**View > Loaded Data**; columns **Category**, **Source**, **Count** and **Status**) shows its state in the row "Run": "Not run" (after a case is opened or edited), "Ready", "Running", "Completed", "Stopped" or "Failed". In the same dock "Not present" marks an optional part that the case does not have, for example an optional file that the case can do without ([review what loaded](main-window.md#review-what-loaded)).

### Playback

Playback is what you watch during a run: the trains move on the canvas as the simulation produces steps. **Pause** (the button then reads **Resume**), **Stop** and the speed slider, with the speed shown next to it, control it, and the tooltip of the slider reads "Simulation speed", and the readout beside it shows **Fastest** or a factor such as `4.0x`. A run that you stop before its end leaves no results. Playback is not the replay and not the results; [Replay a completed run](how-to.md#replay-a-completed-run) says what a stopped run leaves.

### Replay

The replay is the row under the network that appears after a successful run. It has the buttons **Start**, **Play** (which then turns into **Pause**) and **End**, a slider, the clock time that is shown and a box for the speed of **Play**. It shows the latest completed run as it was at each second; while it plays, the trains glide between the seconds. A line under the controls says from which time the replay starts when the run did not fit in its memory. A stopped run has none, and a run that starts or any edit of the case clears it; a run that is refused before it starts keeps it ([Replay a completed run](how-to.md#replay-a-completed-run)).

### Results

Results are what a completed run leaves in memory: the dock **Run Results** (one row per train that ran and a last row **Network total**, with the buttons **Open result view...**, **Export CSV...**, **Export PNG...**, **Set delay baseline** and **Compare delays**, and for a run with passengers a passenger summary with **Export passenger CSV...** and **Compare passengers**; the applied measures with **Save measures to scenario** follow) and the result windows, which open from the **Diagrams** menu or from **Open result view...**. The line `Occurrences` at the top of the dock counts the ticked occurrences against all configured ones, as in `Occurrences: 196/196 selected`. When some ticked occurrences enter outside the run period, it adds the number that are inside, as in `Occurrences: 196/196 selected, 185 in the run period`; that number is the **Trains** of the dialog **Run simulation**. The entries that open them stay disabled until a run has completed. Results are not part of the case, so saving the case does not save them; any edit of the case, creating or opening a case and selecting another scenario discard them, and only a new run rebuilds them. Creating or opening another case closes the result windows and the traction curve windows. A run also writes text files to the output folder ([scenario library and student loop](scenarios.md), [what this guide covers](delay-analysis.md#what-this-guide-covers)).

### Lock-up

A lock-up is a group of trains that wait for each other for good: each stands still past its departure time because another train of the group holds the section ahead of it. A run reports a lock-up that has lasted 300 s once, in a note above the table of Run Results that marks its trains "(locked up)", in a warning line of the run log and in `Lockups.txt` ([run output](run-output.md)). A typical cause is a stub terminal used in both directions without a [single-track restriction](scene-schema.md#single-track-restrictions).

### MCP server

The MCP server is the program started without a window by the option `--mcp` and a folder. Another program, such as a script, then lists, checks, copies, changes, runs and compares cases through it. The two talk in the Model Context Protocol (MCP) on standard input and output. The server keeps its copies of cases and its runs in that folder and never changes a case in place. [Use EGTRAIN from other programs](automation.md) has the setup, the tools and an example.

### Normal mode and advanced mode

**View > Advanced Details** (a check mark that the program remembers) switches between normal mode and advanced mode. Advanced mode adds technical inventories, validation details, non-blocking warnings and, after a case opens, the dock **Loaded Data**. It changes the presentation only: not what **Run** requires, what **Save** writes or what a run produces.

## Scenarios and incidents

### Scenario

A scenario is a named set of incidents, entrance delays, measures and timetable switches, which can also set the signalling level and the kind of safety margin of its runs; a case can hold several of them, and a scenario is not a case file. They are stored in `scenarios.json`, where `default_scenario_id` names the default one, and infrastructure, rolling stock and services are shared by all of them. A run applies one scenario: the selected one, otherwise the default one. You meet scenarios in the tab **Scenario** of the dock **Scenarios** (**Editors > Scenarios**), under a line that names the selected scenario: the list "Scenarios" (accessible name "Scenario library") with **New**, **Duplicate**, **Delete**, **Import...**, **Export...** and the fields **Scenario ID**, **Name**, **Description**, **Signalling level** and **Safety margin**, and in the dialog **Run simulation**, which shows the case name and the scenario ID under its title ([scenarios.json](scene-schema.md#scenariosjson), [scenario library](scenarios.md)).

### Baseline

The word baseline has two meanings. The baseline scenario has the ID `baseline` and the name "Baseline"; a new case starts with it, with no incidents and no entrance delays, and loading a case without `scenarios.json` creates a scenario with that ID and name. The delay baseline is a completed run without incidents, entrance delays or measures that you freeze with **Set delay baseline** in the dock **Run Results**, so that **Compare delays** can compare a later run with incidents, entrance delays, measures, a timetable switch or other signalling against it, and **Compare passengers** the passengers of a later run. An edit of the case, creating a case and opening another one clear the delay baseline, and selecting another scenario does not ([delay comparison against a baseline](delay-analysis.md#delay-comparison-against-a-baseline)).

### Incident

An incident is a disturbance in a scenario. In the dock **Scenarios** the tab **Incidents** has the fields **Type** (**Signal failure**, **Train breakdown**, **Track closure** or **Speed restriction**, stored as `signal_failure`, `train_breakdown`, `track_closure` and `speed_restriction`), **Target**, **Start (s)**, the box **End (s)** with its field, **Reduced speed** and **Terminate at destination**, **End run at** for a breakdown, and **Closed track** or **Restricted track** with **Maximum speed** for a track incident; a box stands in front of the field it switches on. The icon button **Pick** beside **Target** takes the target from the next signal head, marker board or train that you click on the network view, and **Add Incident** takes it from the one that is selected there. **Add signal failure** in the context menu of a signal head or a marker board, **Add train breakdown** in that of a train after a run, and the same button in the information panel of each add an incident with that target and open it on this tab ([add an incident](how-to.md#add-an-incident-or-an-entrance-delay)). A signal failure needs an end; from its start to its end the sections of its target count as occupied and a stop target lies before them ([common behaviour](signalling-levels.md#common-behaviour)). A train breakdown acts on a service and may name one occurrence: a running train first brakes to a stand on its braking curve and then stands until the end, or, with a **Reduced speed**, the breakdown limits its speed, and a cap without an end lasts until the train reaches the end of its route. **End run at** ends the run of the train at a station, where its passengers alight. **Terminate at destination** marks the occurrence when it reaches its authored route end. A track closure holds a stretch of track occupied for a period, and a speed restriction limits the speed of every train on it for a period ([scenarios.json](scene-schema.md#scenariosjson)).

### Measure

A measure is a dispatching measure, not an incident: an answer to a disruption, such as cancelling a service completely or from a station on, or a short turn, which ends the run of a train at a station and sends it back as a return train of the timetable or of a [standby service](#standby-service). A scenario stores measures on the tab **Measures** of the dock **Scenarios** (`measures` in `scenarios.json`), and during a run you can take one by hand with **Cancel service...** or **Short turn at...**. A hold for a [transfer connection](#transfer-connection), dwell control of **Traffic Management** and a [timetable switch](#timetable-switch) record their actions as measures too. Run Results lists the measures of a run, and a run in which a measure changed a train cannot be the delay baseline ([cancel a service](how-to.md#cancel-a-service), [turn a train short](how-to.md#turn-a-train-short)).

### Timetable switch

A timetable switch makes a scenario run a [timetable variant](#timetable-variant) of the case, such as the timetable during a line closure, for a window of the run. Occurrences whose first planned departure lies in the window run the variant: its services run and end at their last stop, and the occurrences of the regular services that it replaces are suspended and do not enter. At the start of the window, a train of a replaced service, on the network or due to enter, that would run into a closed track ends its run at its last stop before the closure, unless a [transition rule](#transition-rule) says otherwise. Passengers learn of the switch at its [announcement](#announcement). Run Results lists the trains that a switch suspended or ended under **Measures**, marked "(timetable switch)". You meet it on the tab **Timetable switches** of the dock **Scenarios**, with **Timetable variant**, **Start (s)**, **End (s)**, **Announce (s)**, **Copy times** and the list **Transitions** ([timetable switches](scenarios.md#timetable-switches), [scenarios.json](scene-schema.md#timetable-switches)). The tab Transition of the Delay analysis window shows its [transition phases](#transition-phases).

### Transition rule

A transition rule sets what one train of a replaced service does at the start of a [timetable switch](#timetable-switch), in place of the default: it ends its run at a station that you name, or at its next stop, and it can continue there as a train of the variant, which is a handover. You meet it in the list **Transitions** of the tab **Timetable switches**, with **Add transition**, **Service**, **Occurrence**, **End at**, **Continue as** and **Continue occurrence** (`transitions` in `scenarios.json`; [timetable switches](scenarios.md#timetable-switches)).

### Announcement

The announcement of a [timetable switch](#timetable-switch) is the time at which passengers learn of it: **Announce (s)** on the tab **Timetable switches**, at or before the start (`announce_seconds`; the start when it is not set). From then on passengers plan on the trains of the variant, the replaced trains of the window are cancelled and their passengers plan again, and passengers who wait at a station where a train of the variant calls can take an earlier route with it. Trains on the network still change at the start.

### Transition phases

The transition phases split a run with a [timetable switch](#timetable-switch) by planned time into Before, Transition in, Disruption, Recovery and After, at the start S of the switch, at T in, when the last train that it cut short ended its run, at its end E and at R, the end of recovery. You meet them on the tab Transition of the Delay analysis window ([Transition](delay-analysis.md#transition)).

### Entrance delay

An entrance delay is a number of seconds that a scenario adds to the planned departure of the named stop of one occurrence of a service. Planned arrivals stay as authored. It is an input of a scenario, not a result, and **Compare delays** shows it as the input delay of the occurrence. You meet it on the tab **Entrance delays** of the dock **Scenarios**, with the fields **Service**, **Occurrence**, **Station** and **Delay (s)** ([units and the reference timetable](delay-analysis.md#units-and-the-reference-timetable)).

## Services, timetables and rolling stock

### Service

A service is a train service as the case defines it: an ID, a composition, a route, stops, and optionally an operating code, an entry time, a repetition, a performance, a speed cap, a category and a colour. You meet it in the dock **Services** (**Editors > Services**), tab **Service**, where **Service ID** is the unique key that other files use. A service can run more than once, and each run is an [occurrence](#occurrence) ([services.json](scene-schema.md#servicesjson)).

### Standby service

A standby service runs only as the return train of a short turn. It is a service with its own route, stops, times and composition and the check box **Standby: runs only as the return of a short turn** ticked (`standby` in `services.json`). Its first stop is the station where the train turns. Its trains wait out of the network in every run, holding no track, until a short turn forms them; a scenario without such a short turn does not run them, and Run Results leaves them out ([standby return services](scenarios.md#standby-return-services)).

### Service code

The editor label **Operating code** is the key `operating_code`; the results and the delay comparison use the same name. It defaults to the service ID and need not be unique. For a repeated service each occurrence has its own code: the base code followed by the occurrence number, or, when the box **Code step** is ticked and the base code is digits only, a stepped number, for example 1723, 1725, 1727 ([services.json](scene-schema.md#servicesjson)).

### Occurrence

An occurrence is one generated run of a service. Its identity is the pair of the service ID and an occurrence number counted from 1, written `<service ID>-<number>` where a single string is needed, and in the results one occurrence is one **Train**. A service without **Repeat every (s)** has one occurrence; with it, the number is the value of the box **Repeat count** if that box is ticked, otherwise the duration divided by the headway, rounded up ([services.json](scene-schema.md#servicesjson)). You meet occurrences on the tab **Run occurrences** of the dock **Services**: one row per occurrence with the columns **Run**, **Operating code**, **Route**, **Entry**, **Performance (%)** and **Maximum speed (km/h)**, the buttons **Select All** and **Select None**, and a line such as "3 of 4 selected, 2 in the run period". It counts the ticked occurrences of all occurrences of all services, and, when they differ, the ticked ones whose scheduled entry lies from zero up to, but not including, the duration. **Run** needs at least one ticked occurrence, and the ticks are not saved with the case and are reset when a case is created or opened.

### Entry time

The entry time is the second at which an occurrence of a service enters its route, counted as elapsed time. It is the key `entry_time_seconds` and the box **Entry time (s)** (the field works only while the box is ticked). When it is not set, the planned departure of the first stop is used, and zero when that is absent too; a repeated service adds (n - 1) times the headway, where n is the occurrence number. **Entry** on the tab **Run occurrences** shows the result. With an entry time the train enters at the start of its route. Without one it starts at its first stop, when that stop has a planned departure and is not at the start of the route: it stands there from its minimum dwell before the planned departure and leaves at that time ([units and the reference timetable](delay-analysis.md#units-and-the-reference-timetable)).

### Headway

In the editor the headway is the time between the entries of consecutive occurrences of one service: the key `repeat.headway_seconds` and the box **Repeat every (s)**. Occurrence n is shifted by (n - 1) times the headway, for its entry and for its stop times ([services.json](scene-schema.md#servicesjson)). The capacity analysis window uses the word for results of an ordered pair of trains, not for this setting; see [Capacity analysis](#capacity-analysis).

### Timetable stop

A timetable stop is one scheduled call of a service at a station: the station, an optional platform, **Planned arrival**, **Planned departure** and **Minimum dwell (s)** (the keys `station`, `platform`, `planned_arrival_seconds`, `planned_departure_seconds` and `dwell_seconds`). Arrival and departure are each optional, where blank means absent and 0 is the simulation zero, and both are planned input counted from the base time of the case, never results ([edit and validate](editing-a-case.md)). You meet stops in the table on the tab **Timetable** of the dock **Services** (columns **Station**, **Stop platform**, **Minimum dwell (s)**, **Planned arrival** and **Planned departure**). The stops are edited in its cells, and **Add Stop** and **Insert After Selected** open a row for a new one.

### Dwell

The dwell is the time that has to pass before a train that has reached a stop can leave it: the key `dwell_seconds` and the field **Minimum dwell (s)**, which is required and not negative. A train that has reached a stop leaves it no earlier than the dwell has passed and no earlier than the planned departure of the stop, when it has one. A station can have a minimum dwell of its own, for example for a crew change (**Minimum dwell (s)** in the table of stations), which makes every call there at least that long. Passengers who board or alight can make the stop longer than the dwell, never shorter, and a stop where nobody boards or alights lasts exactly the dwell ([the dwell model](dwell-model.md), [the rule](scene-schema.md#servicesjson)). Dwell control, a case setting, can shorten a passenger-dependent stop down to the dwell or hold a train longer to keep headways even ([simulation settings](scene-schema.md#simulation-settings)). A train that begins its route at a stop is not held there ([units and the reference timetable](delay-analysis.md#units-and-the-reference-timetable)).

### Elapsed time and clock time

Planned times and entry times count elapsed seconds from the base time of the case (the key `base_time`, the field **Base time**, written `HH:MM:SS`; the rules are in [edit and validate](editing-a-case.md)). Clock time is the base time plus the elapsed seconds: with the base time 08:00:00, 90 seconds is 08:01:30. **Planned time display** in the dock **Services** chooses **Elapsed offsets (s)** or **Clock time**, and switching changes the display only, not the stored seconds. A later day is written with the prefix `+1d`, and passenger windows count differently (see [Passenger](#passenger)).

### Case settings

The dock **Case Settings** (**Editors > Case Settings**) holds **Name**, **Description**, **Base time** and **Duration (s)** ([editing and validating a case](editing-a-case.md), [simulation settings](scene-schema.md#simulation-settings)); in `scene.json` the first four are `name`, `description`, `base_time` and, under `simulation_settings`, `duration_seconds`. The duration is the length of the simulated period (the option `-h` calls it the simulation horizon), and the occurrences counted "in period" are those whose scheduled entry lies within it. The other settings of the case have editors of their own: **Buffer time (s)** and **Recovery time (%)** in the dock **Timetable Generation** (`buffer_time_seconds` and `recovery_time_percent`, numbers that the blocking-time calculation reads, which `-b` and `-c` replace for a command-line start), the group **Dwell time control** in the dock **Traffic Management**, the least times of [rolling stock connections](#rolling-stock-connection) on the tab **Rolling stock connections** of the dock **Services**, **Max transfer connection time (s)** of [transfer connections](#transfer-connection) on the tab **Transfer connections** of the dock **Services**, the group **Virtual coupling** on the tab **Signalling System** of the dock **Signalling**, and the passenger settings, the dwell model and the route choice model on the tabs **General**, **Dwell Time Model** and **Route Choice Model** of the dock **Passengers** ([the dwell model](dwell-model.md)). **Recovery time (%)** has nothing to do with **End (s)** of an incident ([scene.json](scene-schema.md#scenejson), [options](command-line.md#options)).

### Performance and speed cap

Performance and speed cap are two settings of a service. **Performance (%)** (`performance_percent`; the default is in [services.json](scene-schema.md#servicesjson)) scales the available tractive effort, the commanded maximum speed and the track speed limits the train runs under, not signal speed limits, braking, mass or composition data. **Maximum speed (km/h)** (`maximum_speed_kmh`, a box) caps the speed: the commanded maximum is the composition maximum limited by the cap, then multiplied by the performance. **Performance (%)** and **Maximum speed (km/h)** in **Run Results** show the applied values per train, and the **Reduced speed** of a train breakdown is a different, temporary limit.

### Rolling stock unit and composition

A rolling stock unit (`train_units[]`; the files and the schema call it a train unit) has physical values, a traction curve of rows `v_lower`, `v_upper`, `c0`, `c1`, `c2` and descriptive source references. A composition is an ordered list of units, and a service names one composition. You meet them in the docks **Rolling Stock Units** and **Compositions** (**Editors > Rolling Stock Units**, **Editors > Compositions**). The traction curve is input: the button **Plot Traction Curve** draws it, and that plot shows rolling stock input, not simulated effort, while the result view **Tractive effort / distance** shows what the run applied ([rolling_stock.json](scene-schema.md#rolling_stockjson), which lists the keys).

### Timetable variant

A timetable variant is a set of services that runs instead of some regular services, such as the shuttles that run while a line is closed. A service is in a variant through its field **Timetable**, and the regular timetable is every service that is in no variant. A run builds the services of a variant only in the window of a [timetable switch](#timetable-switch). You meet variants on the tab **Timetable variants** of the dock **Services**, with **Add Variant** and **Replaces...** (`timetables` in `services.json`; [timetable variants](editing-a-case.md#timetable-variants)).

### Rolling stock connection

A rolling stock connection says that the train of one service continues as another service at a station: the last stop of the first service and the first stop of the second. The train stands on its platform for at least the minimum turnaround, **Minimum turnaround time (s)** in the group **General rolling stock connection settings** (`default_turnaround_seconds`, 420 s by default) unless the connection has a time of its own, and leaves no earlier than the planned departure of the second service. A split (a decoupling) forms several trains from one, and a join (a coupling) one train from several; each of their connections has a **Part**, counted from 1 at the front, and they use **Minimum decoupling time (s)** and **Minimum coupling time (s)**. You meet connections and that group on the tab **Rolling stock connections** of the dock **Services** ([rolling stock connections](editing-a-case.md#rolling-stock-connections), [the keys](scene-schema.md#rolling-stock-connections)). The turnaround delay is how late a train formed by a connection left because its arriving train was late: the time by which the arrival plus the turnaround comes after the planned departure, at most the delay with which the train left. The delay analysis shows it next to the train that the train was formed from ([delay analysis](delay-analysis.md)).

### Transfer connection

A transfer connection says that a train of one service waits at a station for a late train of another service, the feeder, so that passengers can change. The train waits until the feeder has arrived and the walk between their platforms is over, for at most **Max transfer connection time (s)** or the max wait of the connection itself, and only when the feeder is expected in time. You meet transfer connections on the tab **Transfer connections** of the dock **Services**, and each hold is a [measure](#measure) in Run Results ([transfer connections](editing-a-case.md#transfer-connections), [the keys](scene-schema.md#transfer-connections)).

### Passenger

A passenger record is optional input in `passengers.json`: passengers, each with an optional name, with journeys, where a journey has an origin station and a destination station, a planned departure window and a planned arrival window, and legs. A journey without legs is live: the run plans its route on the timetable when the passenger appears on the platform, with at most the transfers of **Max number of transfers** on the tab **Route Choice Model** of the dock **Passengers**, and plans again when its train is full, missed, late or slowed. A passenger with no train to its destination waits for one before it gives up. A passenger without a name, and every passenger of a demand slice, gets a name that the run makes up from its ID and the random seed. A leg rides one occurrence of a service from one station to a later one. The windows are absolute times of day, not times from the base time; the dock shows and accepts them as `HH:MM:SS`, with `+1d` before the time for the next day, and `passengers.json` stores them as seconds from midnight. A demand slice is a period of the day with a matrix of passenger counts between stations; a run turns every counted passenger of a slice into a passenger with a live journey. You meet them in the dock **Passengers** (**Editors > Passengers**; the tab **Passengers** lists **Passengers**, **Journeys** and **Legs**, the tab **Demand** holds the slices, and the tabs **General**, **Dwell Time Model** and **Route Choice Model** hold the passenger settings of the case), on the network view with **Passengers** on ([read the passengers on the network](how-to.md#read-the-passengers-on-the-network)), in the dock **Passenger Monitor** ([follow a passenger](how-to.md#follow-a-passenger)) and in the option `-pax` ([passengers.json](scene-schema.md#passengersjson), [options](command-line.md#options)).

## Network and signalling

### Infrastructure entities

The dock **Infrastructure** (**Editors > Infrastructure**) has a chooser above the table with one entry for each row of this table, in the order of the chooser, except the signalling areas and the routes. Those are on the tabs **Signalling System** and **Routes** of the dock **Signalling** (**Editors > Signalling**).

| Entity | What the documents say | Stored in |
| --- | --- | --- |
| Tracks | `id`. Nodes, arcs and blocks name their track; positions along a track are in km. | `infrastructure.json` |
| Nodes | A point of a track. `x_km` is the distance along the track in km, not a map coordinate; along every arc it must not go down from the `from` node to the `to` node (`scene.topology.order`). `y_km` is a second coordinate in km, 0 for a straight chainage; the length of an arc is the straight distance between its nodes in X and Y. | `infrastructure.json` |
| Arcs | Join two nodes of a track (`from`, `to`) and carry the curvature radius, the gradient (percent, used unchanged as rise per length) and the speed limit (m/s). | `infrastructure.json` |
| Blocks | Follow each other along a track, each with `length_km`. A block is the part of a track that a train occupies and the unit in which aspects are written ([block sections](signalling-levels.md#signalling-areas-block-sections-and-capacity-areas)). A block ID cannot contain "/". | `infrastructure.json` |
| Connections | Join two nodes (`from`, `to`), with an optional speed limit; a connection makes a switch section for each pair of blocks that hold its two nodes ([how an area gives sections their level](signalling-levels.md#how-an-area-gives-sections-their-level)). | `infrastructure.json` |
| Stations | `id`, `name`, an optional `position_km` and platforms. | `stations.json` |
| Platforms | `id`, node IDs and an optional `length_m` and `width_m`, which set the passenger capacity ([stations.json](scene-schema.md#stationsjson) gives the defaults). | `stations.json` |
| Signals | `id` and an optional `protected_section`, used to resolve the targets of signal failures; what the canvas draws at the borders of the sections is a [signal head](#signal-head) or a [marker board](#marker-board). | `signalling.json` |
| Signalling area | See [Signalling area](#signalling-area). | `signalling.json` |
| Routes | `id` and `blocks` in authored order, an optional `corridor` and `reversed`; a service names a route by its ID. | `signalling.json` |
| Block dependencies | A pair `block` and `depends_on`. | `signalling.json` |
| Single-track restrictions | `start_block`, `end_block`, `protected_start_block` and `protected_end_block`; they keep trains of opposite directions out of a stretch ([single-track restrictions](scene-schema.md#single-track-restrictions)). | `signalling.json` |
| Station boundaries | `entrance_block`, an optional `exit_block` and an optional `direction`; the simulation can mark the entrance section as occupied ([what happens in a step](signalling-levels.md#what-happens-in-a-step)). | `signalling.json` |

### Section

A section is the unit of signalling at run time: a block of one track, or a switch section that a connection builds from two blocks. It is not stored in the case, because the program derives it from tracks, blocks, arcs and connections. A section has a signalling level or none, a code and a state, and the validation warning `scene.signalling.level.missing` names route sections that have no level ([what a signalling level is](signalling-levels.md#what-a-signalling-level-is), [block sections](signalling-levels.md#signalling-areas-block-sections-and-capacity-areas)).

### Ids and labels

The case names tracks, blocks and sections by ids. Where the program lists or names a section, it shows a label that it derives from the layout instead.

| Name | Example | What it is |
| --- | --- | --- |
| Track id | `B0` | The `id` of a track in `infrastructure.json`. An imported case calls its tracks `B` and the number of the legacy folder. |
| Block id | `0-B0` | The `id` of a block. An imported block is named by its row in the legacy file, counted from 0, and its track. A block that the editor adds is called `block`, `block_2` and so on. |
| Block section id | `@0-B0@` | The block id between `@` signs. The run and the exports name a block section by this id; routes and incident targets may name it by its block id. |
| Switch section id | `@71-B0@-21.235000/@0-B1@-21.252000` | The two blocks that hold the nodes of a connection, each followed by `-` and the kilometre of its node. The `-` is a separator, not a minus sign: this is block 71 of track B0 up to the node at 21.235 km, then block 0 of track B1 from the node at 21.252 km. |
| Label | `B0 0.000 to 0.230 km`, `B0 21.010 to 21.235, B1 21.252 to 21.450 km` | The track and the kilometres of the two ends of a block section, or the piece on each track of a switch section, with three decimals. |
| Short block id | `71-B0`, `71-B0/0-B1` | The block ids of a block section or a switch section, joined with `/`. The hover of a cell of the section strip of the blocking-time charts and the tables of the capacity windows show it, and the block lists of the result windows give it as a tooltip. |
| Track number | `0` | The number that a run gives a track: its place in the list of track ids sorted as text. It matches the digits of the track id only in cases with at most ten tracks: in Netherlands, B10 is track 2. The information panels of a run show the track id, with this number in the tooltip. |

The section choices of the dock **Infrastructure** and the **Target** list of a signal failure show labels, with the id as the tooltip of an entry. The block lists of the result windows show labels too, with the short block id as the tooltip of an entry. The section strip of the blocking-time charts has no text: the hover of a cell gives the short block id and the position of the section. The information panels name a track by its id and a section by its label, and the tooltip of the field gives the track number or the section id. The tooltip of a signal head or a marker board names its track and position, and in the preview the label of its section; **Edit > Find...** lists a signal by its track and position and finds it by the labels and the ids of its sections too; **Copy section ID** in the context menu of a signal head or a marker board during a run copies the id. A validation message gives the id with the label in parentheses. The case files and the exports keep the ids, and the tables of the capacity windows their short block ids; a table cell that holds an id has the label as its tooltip. A label is not a reference: it changes when an earlier block of the same track changes length, so notes and scripts use the id. When two sections would get the same label, both labels end with the id in parentheses, and a reference that names no section is shown as it is.

### Position

A position is the X of the case in kilometres, the geo X, at a point of a route. The geo X is a distance along a track, not a map coordinate. Within a section it follows the distance along the route linearly between the X of the end nodes of the section. It counts down where the route runs against the case coordinate, as Paimpol route1 does, and it jumps where the route continues in another display region: on Netherlands route0, 18.298 km continues at 30.569 km. The blocking-time charts plot the distance along the reference route and label their bottom axis with positions, titled `Position (km)`, with a break mark at each jump ([inspecting diagrams](diagram-navigation.md)). The blocking-time exports give positions in their geo X columns. The route charts, **Timetable graph** and **Train paths**, plot the distance along the route, titled `Distance (km)`.

### Signalling area

A signalling area is a range along a track that gives the sections inside it their signalling level: `signalling_areas[]` in `signalling.json` with `id`, `start_km`, `end_km`, `level` and an optional `track`. A section belongs to an area only when it lies wholly inside; an area without a track applies to every track, an area with a track applies to that track and takes precedence, and a section that no area contains has no level. The positions are chainage, the `x_km` values along the track of the section, and are not converted between tracks. You meet it on the tab **Signalling System** of the dock **Signalling**, below **Signalling system of the network**, which gives the whole network one level in one step ([signalling](editing-a-case.md#signalling), [how an area gives sections their level](signalling-levels.md#how-an-area-gives-sections-their-level)).

### Signalling level

A signalling level is the whole number from 0 to 5 that a section has, or none ("No signalling"). The case stores no level on a block; the program takes it from the signalling area. The levels differ in how trains are kept apart: with a fixed block (the levels that the table calls fixed block) a train stops at the end of a block in front of an occupied block, with a moving block (the levels that the table calls moving block) the stop point lies behind the tail of the train ahead or the train takes the speed of the train ahead, and without a level trains are not separated; [the table of levels](signalling-levels.md#levels) says which block and which levels. The editor offers the labels in [what a signalling level is](signalling-levels.md#what-a-signalling-level-is) in a list; they name what the model does and are not claims about real systems ([what is not established](signalling-levels.md#what-is-not-established)).

### Safety margin

The safety margin is the distance that a train at a moving block level keeps behind the tail of the train ahead. **Safety margin** in the group **Virtual coupling** of the dock **Signalling** (`safety_margin_kind`) chooses how it is set: **Fixed**, the authority margin at every speed, or a margin that grows with speed, **Time gap**, **Relative braking** or **Dynamic (risk factors)**. The last one adds up a part each for the position errors, the communication delay, the control delays and an emergency braking of the train ahead ([level 3](signalling-levels.md#level-3-3-etcs-level-3-moving-block), [the formulas](scene-schema.md#simulation-settings)).

### Virtual coupling

Virtual coupling is signalling level 4, at which trains follow each other closely without a mechanical coupling. A train couples to the train ahead, its leader, when it has come close to it, runs at about the same speed and has the same section next. From then on it takes the speed of its leader and stays about the [safety margin](#safety-margin) behind it, where a train at level 3 also keeps its whole braking distance. It decouples when the leader stops at a station, leaves the network or takes another route, and when it falls too far behind. The network view then shows "Virtually coupled", "Decoupled" or "Unintentional decoupling" at the train for a few seconds. **Coupling distance (m)**, **Speed tolerance (m/s)** and **Services that couple** in the group **Virtual coupling** of the dock **Signalling** say when a train couples and which services do ([level 4](signalling-levels.md#level-4-4-virtual-coupling)). Trains that run closely one behind the other are a convoy.

### End of authority

An end of authority is, in the model, a point on a route that a train takes as a target: a stop or, in the following mode that [the table of levels](signalling-levels.md#levels) names, the speed of the train ahead. The program makes one behind the tail of a train at the moving block levels and, for a signal failure, at the end of the section before the failed one; a train obeys only the ends of authority of its own direction ([common behaviour](signalling-levels.md#common-behaviour)).

### Separation

The separation of a train is the distance along its route from its front to the rear of the train ahead, both at the same time, while it follows that train on a section of level 3 or 4. The safety margin is the distance that the simulation keeps the train behind that rear in any case ([level 3](signalling-levels.md#level-3-3-etcs-level-3-moving-block)). You meet both in the result view **Diagrams > Train separation** ([train separation](diagram-navigation.md#train-separation)) and in the file `TrainTrajectories/TrainSeparation.csv` ([run output](run-output.md)). In [the table of levels](signalling-levels.md#levels) "train separation" is the way in which a level keeps trains apart.

### Signal head

A signal head is the mark that the canvas draws for a signal, except where the section ahead has signalling level 2, 3 or 4 ([signals on the network view](signalling-levels.md#signals-on-the-network-view)). It shows what the simulation holds for the displayed time: the code that the program writes on the section ahead (a section has a code and a state, and each of its arcs has a signal speed limit). The **Map Key** (**View > Map Key**, in the dock **Case and Layers**) lists, when the network has signal heads, "Stop signal", "Caution signal", "Proceed signal", "Unavailable signal" and "Failed signal". A head is unavailable when its section has no level, and failed while a signal failure is active ([codes and what they do to a following train](signalling-levels.md#codes-and-what-they-do-to-a-following-train)). A failed signal shows its head at every level.

### Marker board

A marker board is the mark that the canvas draws in place of a [signal head](#signal-head) where the section ahead has signalling level 2. With ETCS Level 2 the driver reads the movement authority in the cab, and the board beside the track shows where the train has to stop. It is a blue square with a yellow triangle whose point shows the track that the board belongs to, and it shows no aspect. The **Map Key** lists it as "Marker board (ETCS Level 2)" when the network has one. The drawing follows the Dutch sign 227b, "Stopplaatsmarkering", of the Regeling spoorverkeer, bijlage 4 ([Staatscourant 2022, 28278](https://zoek.officielebekendmakingen.nl/stcrt-2022-28278.html)), in its form with a triangle.

## Delay, blocking time and capacity

### Blocking time

Blocking time is the time that the program calculates for a train on a block: an envelope from the approach minus the setup and sight reaction time to the clearance plus the release and run margin. It is calculated, not observed occupation ([timetable graphs and train paths](diagram-navigation.md#timetable-graphs-and-train-paths)). The table of [levels](signalling-levels.md#levels) says which levels have blocking times. You meet it in **Diagrams > Blocking time...** and **Run Results > Open result view... > Blocking time...**, which need a completed run; **Buffer time (s)** and **Recovery time (%)** of the dock **Timetable Generation** feed the calculation.

### Delay

A delay is, in the timetable results, the simulated time minus the planned time, in seconds and signed, so that early is negative. The Delay analysis window (**Diagrams > Delay analysis**) shows the delay of each call, a summary, a histogram of the delays and the comparison against a delay baseline. Delay figures also appear in the timetable results (**Diagrams > Timetable**, **Diagrams > Delays...**), in the station statistics files, in the comparison against a delay baseline and in the passenger journey delay, and they are different quantities. An entrance delay is an input, not a delay result. See [what this guide covers](delay-analysis.md#what-this-guide-covers) and [where delays are calculated](delay-analysis.md#where-delays-are-calculated).

### Capacity analysis

Capacity analysis is the window opened by **Diagrams > Capacity...** or **Run Results > Open result view... > Capacity...** after a run. It works on one route, on a stretch of its blocks, and on the blocking times of the trains you check there, not on signalling areas, so it has data only for sections that have blocking times ([block sections and capacity areas](signalling-levels.md#signalling-areas-block-sections-and-capacity-areas)). The table in [exercise sequence](assignment-workflow.md#exercise-sequence) names its results: the minimum headway and the scheduled headway of an ordered pair of trains, the compressed timetable, critical blocks, buffer times and capacity consumption. In this window "headway" names a result of an ordered pair of trains, not the setting **Repeat every (s)** of a service, and the buffer there is a result as well, not the case setting **Buffer time (s)**. [How capacity is analysed](capacity-analysis.md) states what the window computes.
