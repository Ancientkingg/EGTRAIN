# How-to

Short recipes for the common tasks. Each says what you need, what to do and what you should see. [Getting started](getting-started.md) is the walk from a download to a first run, the [glossary](glossary.md) defines the words, and [Common questions](common-questions.md) answers short questions. On macOS the key Ctrl in a shortcut is the Command key, and [Keyboard shortcuts](keyboard-shortcuts.md) lists every shortcut.

- Open and save
  - [Open a case](#open-a-case)
  - [Copy and save a case](#copy-and-save-a-case)
  - [Answer the unsaved changes question](#answer-the-unsaved-changes-question)
  - [Convert a legacy case and write legacy files](#convert-a-legacy-case-and-write-legacy-files)
  - [Import a railML file](#import-a-railml-file)
- Run and watch
  - [Run a case](#run-a-case)
  - [Fix validation errors](#fix-validation-errors)
  - [Move around the network view and follow a train](#move-around-the-network-view-and-follow-a-train)
  - [Save the network as a picture](#save-the-network-as-a-picture)
  - [Replay a completed run](#replay-a-completed-run)
  - [Read the passengers on the network](#read-the-passengers-on-the-network)
  - [Follow a passenger](#follow-a-passenger)
  - [Close, start a new case or open another during a run](#close-start-a-new-case-or-open-another-during-a-run)
- Change a case
  - [Edit a timetable stop](#edit-a-timetable-stop)
  - [Add a train](#add-a-train)
  - [Add a service](#add-a-service)
  - [Let a train continue as another service](#let-a-train-continue-as-another-service)
  - [Edit rolling stock](#edit-rolling-stock)
  - [Change the infrastructure of a case](#change-the-infrastructure-of-a-case)
  - [Bring in track geometry from GIS](#bring-in-track-geometry-from-gis)
  - [Add an incident or an entrance delay](#add-an-incident-or-an-entrance-delay)
  - [Cancel a service](#cancel-a-service)
  - [Turn a train short](#turn-a-train-short)
  - [Switch to a disruption timetable during a closure](#switch-to-a-disruption-timetable-during-a-closure)
- Results
  - [Results and exports](#results-and-exports)
  - [View a graph of a run](#view-a-graph-of-a-run)
  - [Compare a scenario with a baseline](#compare-a-scenario-with-a-baseline)
- Settings and problems
  - [Change the application settings](#change-the-application-settings)
  - [If EGTRAIN closes unexpectedly](#if-egtrain-closes-unexpectedly)
  - [Why a command is disabled](#why-a-command-is-disabled)

## Open a case

You need a case: a bundled case, an `.egscene` file or a case folder.

Use one of these:

- Click **Open Case** in the toolbar, or choose **File > Open Case...** (Ctrl+O). In **Open a Case**, select an entry under **Bundled cases** or **Recent cases** and click **Open**. A long case name is shortened in the middle of the row; hold the pointer over the row to see the whole name and the path. **Other ways to open...** offers **New Case...**, **Open Case File...**, **Open Case Folder...** and **Import Legacy Case...**.
- In **Open a Case**, choose **Other ways to open... > Open Case File...** and select an `.egscene` file.
- In **Open a Case**, choose **Other ways to open... > Open Case Folder...** and select a folder that holds `scene.json`.
- Choose **File > Recent Cases**. It lists the last 8 cases you opened or saved, each under the name of its case: the name stored in a case folder, or the file name of a case file without `.egscene`, with underscores shown as spaces. Entries with the same name add their folder in parentheses. The bundled cases are not listed there; **Open a Case** has them under **Bundled cases**. The menu checks the files each time it opens. An entry whose file is gone reads `Unavailable:` and is disabled, and the menu is greyed out while the list is empty.
- Drag one `.egscene` file onto the window. A folder or several files are refused with `Cannot open the dropped file: <reason>` in the status bar.
- On Windows and macOS, double-click an `.egscene` file ([Open by double-click](opening-a-case-study.md#open-by-double-click)).
- From a terminal, `QEGTRAIN --scene path/to/case.egscene` opens a case file or a case folder, and `QEGTRAIN path/to/case.egscene` opens a case file ([command-line options](command-line.md)).

The dialogs of **Open Case File...** and **Open Case Folder...** start in the folder above the open case. With no case open, they start in the `Scenes` folder of the app on macOS, and in your home folder on other systems.

You should see the window title `EGTRAIN - <case name>`, the network in the view and the status bar `Opened <case name>`. Opening a case does not run it and does not change the file.

If the case does not open, a dialog says why: **Cannot Open Case**, **Older Case Not Supported** or **Newer Case**. [Opening an `.egscene` case](opening-a-case-study.md) explains each. While the current case has unsaved edits, see [the unsaved changes question](#answer-the-unsaved-changes-question).

Normal mode keeps the network view and the editors uncluttered. **View > Advanced Details** switches to advanced mode, which raises the dock **Loaded Data** automatically after a case opens and shows the full validation counts, the non-blocking warnings and the technical inventories. In normal mode **View > Loaded Data** and **View > Case Validation** still open those docks. The choice changes what is shown, not what a run does.

## Copy and save a case

A bundled case is read-only in practice: EGTRAIN never saves into the installation. Make your own copy before you edit.

1. Choose **File > Save As...** and click **Case File...**. The question also offers **Case Folder...**, and its default button is the format of the open case.
2. Choose a folder of your own and a file name. EGTRAIN adds `.egscene` when you leave it off, and asks before that name replaces a file. The dialog starts in the folder of your open case, or in your Documents folder for a bundled case.
3. Save.

You should see `Case saved` in the status bar. Your file is now the open case, and it appears in **File > Recent Cases**. The original is unchanged. The file holds the inputs of the case and no results, replay or delay baseline.

Other ways to save:

- **File > Save** (Ctrl+S) writes the case back to the case file or case folder it came from. For a bundled case, and for a new case that has no file yet, it asks for a new `.egscene` file instead, as **Case File...** of **Save As...** does, and Cancel keeps the edit. A case folder outside the installation is saved in place. If the files of the case changed on disk since you opened or last saved it, for example by a hand edit or another EGTRAIN window, the question **Case Changed on Disk** asks whether to replace the case on disk with your version. No cancels the save and keeps your edits; **Save As...** then keeps both versions.
- **File > Save As...** with **Case Folder...** writes the case as a folder of JSON files, which you can edit by hand. If the folder you choose is not empty and holds no `scene.json`, EGTRAIN asks `The folder is not empty. Save the case there anyway?`. If it holds another case, EGTRAIN asks whether to replace that case. Either way other files in the folder are kept, and the folder of the open case is saved again without a question.
- A destination inside the installation is refused with **Cannot Save Case**: `Bundled cases cannot be overwritten. Choose a location outside the EGTRAIN installation.`

To check a saved case, open it again from **File > Recent Cases**. **Save** and **Save As...** are enabled whenever a case is open, also during a run.

## Answer the unsaved changes question

After an edit the case is unsaved. EGTRAIN then asks (`Save the changes to <case name>?`) before it replaces the case, which happens when you open another case, choose **New Case...**, load a legacy case or close the window. On Windows and Linux the box is titled **Unsaved Case** and offers **Save**, **Discard** and **Cancel**. On macOS it is a sheet without a title that offers **Save**, **Cancel** and **Don't Save**, which does what **Discard** does.

- **Save** saves the case first. For a bundled case or a new case it asks for a new `.egscene` file, and if you cancel that dialog, the open or close is cancelled too. The same holds when you answer No to **Case Changed on Disk**.
- **Discard** (**Don't Save** on macOS) drops the edits.
- **Cancel** keeps the case and its edits.

If EGTRAIN closes without an answer, for example after a crash, it offers the edits again at the next start in **Recover Unsaved Work** (see [Getting started](getting-started.md#if-something-goes-wrong)). **Edit > Undo** and **Edit > Redo** step through the edits of the session.

## Convert a legacy case and write legacy files

A legacy case is the input folder of earlier versions. EGTRAIN converts it into a new case folder and leaves the source unchanged.

1. Choose **File > Import Legacy Case...**, or **Other ways to open... > Import Legacy Case...** in **Open a Case**. Both go straight to the folder dialogs.
2. Select the legacy case folder in **Select Legacy Case Folder**, then a destination in **Select Case Destination**. The destination must already exist; a name that does not exist gives `Directory not found`. An empty folder takes the case (the folder dialog has a button for a new folder). A folder that holds other files is left alone: EGTRAIN offers to import into a new folder inside it, named after the legacy folder, and if a folder of that name already holds files, **Cannot Import Legacy Case** says so and nothing is written. A folder that holds another case (a `scene.json`) is replaced, with everything in it, only if you answer Yes. The destination must be separate from the source and outside it, or **Cannot Import Legacy Case** says so. If the open case has unsaved edits, EGTRAIN asks about them after you have chosen both folders and before it imports.
3. If the import reports errors, warnings or notes, the box **Legacy Case Imported** counts them, for example `Imported with 1 error, 2 warnings`, and lists the first findings. An import without findings shows no box. The converted case then opens. `scene_tool export` writes the base time and the simulation settings to `EGTRAINInitialParameters.json`, and the import reads that file. A legacy case without it whose name is not a known case has no base time and no duration: the case reports two validation errors and cannot run until you set both in **Editors > Case Settings**. The details are in `import_report` in `scene.json`, and the dock **Loaded Data** shows the counts.

From a terminal:

```bash
scene_tool import path/to/legacy-case path/to/new-case CaseName
scene_tool validate path/to/new-case
```

The window cannot write legacy files. `scene_tool export path/to/case path/to/legacy-output` writes them for another tool, and edits to those files do not flow back into the case. [Convert a legacy case](scene-schema.md#convert-a-legacy-case) lists what the conversion preserves, and the [migration matrix](v1-scene-migration-matrix.md) says what each legacy file becomes.

## Import a railML file

EGTRAIN reads railML 2 files, versions 2.0 to 2.5, such as exports of OpenTrack or FBS. A file can hold infrastructure, rolling stock and a timetable. railML 3 files are not read.

1. Choose **File > Import railML...**.
2. Select the file in **Select railML File**, then a destination in **Select Case Destination**. The destination works as for **Import Legacy Case...**: an empty folder takes the case, for a folder with other files EGTRAIN offers a new folder inside it named after the file, and a folder that holds a case is replaced only if you answer Yes. A destination that holds the railML file itself is refused.
3. When the trains of the file belong to more than one operating period, EGTRAIN asks which one to import. Each period is listed with its name, its id and its number of train parts, and the one with the most train parts is selected. Choose **Cancel** to import nothing.
4. EGTRAIN converts the file and opens the new case. **railML Imported** lists what the import reported.

From a terminal:

```bash
scene_tool import-railml path/to/network.railml path/to/new-case CaseName --operating-period id
```

The import converts tracks, switches and crossings, main and combined signals, buffer stops, stations with their platform edges, changes of speed, gradient and radius, vehicles and formations, and train parts with their stops, times and routes. It imports one operating period: the one you choose, or give with `--operating-period`, or else the one that most train parts use.

EGTRAIN refuses a file that uses one id for two elements of the same kind, that holds a rolling stock count, train sequence or position far out of range anywhere in the file, or that holds a time or a day offset far out of range in the trains it imports. It names up to eight such values and counts the rest. A time that it cannot read is left out with a warning. A time may end in a UTC offset such as `+01:00`; EGTRAIN keeps the clock time as written. It writes no case that fails validation and lists the errors instead.

What the file does not hold is filled in and reported. `import_report` in `scene.json` and the dock **Loaded Data** show, for each kind of railML element, how many elements the file has and how many were converted or skipped. The diagnostics name every default, such as speed limits, train masses and traction curves, every kind of element that has no counterpart, such as train detectors and distant signals, the signals generated for a network without signals, whether the layout is geographic or schematic, and the trains or stops that could not be imported.

A train mass from the attribute `bruttoWeight` already includes a load. Before you add passengers to such a case, set **Average passenger mass (kg)** on the tab **General** of the dock **Passengers** to 0, or the passengers count twice ([Mass of the passengers](scene-schema.md#mass-of-the-passengers)).

A network without station tracks, such as an FBS export, gets one block per stretch between stations. Trains of opposite directions on one single-track stretch cannot pass each other there and stop head to head; the import names these stretches. Add passing loops and single-track restrictions in the editor where trains cross.

## Run a case

You need an open case with no validation error. [Getting started](getting-started.md#4-run-the-simulation) walks through a first run.

1. Click **Run** in the toolbar, or choose **Simulation > Run** (Ctrl+R).
2. Read the dialog **Run simulation** and click **Run simulation**. **Cancel** returns to the window without a run.

The trains move on the network view, and the status bar reads `Running`. **Pause** and **Stop** are in the toolbar.

A run starts its clock at the **Base time** in **Editors > Case Settings**.

## Fix validation errors

You need an open case. EGTRAIN checks it when it opens, after every edit and before every run. An error disables **Run** and a warning does not.

1. Look in the dock **Case and Layers**. It names the case, and when an error blocks the run, the line under the name shows the first error.
2. Choose **View > Case Validation** (Ctrl+Shift+V). The table lists the findings, errors first, with **Severity**, **Code**, **Message**, **Item**, **File**, **Path** and **Fix**. **Item** names the record that a finding is about, such as a journey or an arc, so that rows with the same message can be told apart. Without **View > Advanced Details**, **Code**, **File** and **Path** are in the tooltip of a row instead.

   ![The dock Case Validation of Paimpol practice, a copy of Paimpol, after a dwell edit, with the columns Severity, Message, Item and Fix. Row 1 is the warning Minimum dwell is longer than the time from arrival to departure, with the item service Guin-Paim-EXPRESS-1; the rows below it read Last block runs past the end of its track and is cut at the last node, with the items block 124-B0 and block 1-B2.](../images/how-to-scene-validation.png)
3. Double-click a row, or select it and press Return, to go to its item: the dock **Infrastructure**, **Signalling** (for a signalling area or a route), **Rolling Stock Units**, **Compositions**, **Services**, **Scenarios** (for an incident) or **Passengers** comes to the front with that item selected. A row without an item does nothing. Fix the first error there, or in the editor that matches its **File** and **Path** (menu **Editors**), and read the table again. It updates after each edit.
4. Repeat until no error is left. **Run** is then enabled.

The error `X goes down from <x> km at node <node> to <x> km at node <node> on arc <arc> of track <track>` (code `scene.topology.order`) means that the X of the nodes is not the distance along the track. [Bring in track geometry from GIS](#bring-in-track-geometry-from-gis) shows how to set it, and **Reverse Track** under **Tracks** turns around a track whose arcs all run against its X ([editing a case](editing-a-case.md#tasks-of-tracks-nodes-and-platforms)).

You can save a case that has errors, also one with a new service, incident or row whose references you have not chosen yet; the table names that entry, such as `Service new_service has no composition`. Warnings do not stop a run, but read them: the dialog **Run simulation** repeats the one about route sections that have no signalling level. Examples of errors and their usual fixes:

- A service has no composition or route, or names one that does not exist. Choose an existing one in **Services**, or add the missing record.
- A stop names a platform that the route does not reach, or the stops are out of route order. Correct the stop on the tab **Timetable** of **Services**.
- A rolling stock unit has no traction rows, or its rows overlap, are out of order or have a lower speed that is not below the upper speed. Correct them in **Rolling Stock Units**.

**Run** stays disabled while any error remains. From a terminal, `scene_tool validate --runnable path/to/case` prints the same findings ([scene_tool](command-line.md#scene_tool)).

## Move around the network view and follow a train

- **Zoom.** Turn the mouse wheel to zoom around the pointer, or use the zoom buttons of the toolbar (Ctrl++ and Ctrl+-). On a trackpad, a pinch zooms. **Fit** (Ctrl+0) shows the whole network.
- **Pan.** Drag the view, also at Fit. On a trackpad, two fingers move it. The view stops when the edge of the network reaches the middle of the view.
- **Select.** Click a track, connection, node, station, signal, train or passenger. The information panel for it opens, or for a passenger a box of its details above it (below it when the passenger is near the top of the view), with its name and `Passenger <id>`, where it waits or that it is on board, its next train and destination, and its latest event, such as `Last: 08:07:40 Boarded Q1 at P`. A light blue ring marks the item. While the dock **Passenger Monitor** is open, a click on a passenger also shows it there. Click an empty part of the view, or close the panel, to remove the ring. When the view shows no run, the click also selects the row of the item in the dock **Infrastructure**, whose list switches to that kind, such as **Nodes**; a signal head or a marker board selects the block of its section under **Blocks**.
- **Find.** Choose **Edit > Find...** (Ctrl+F) and type part of the name or ID of a station, signal or train. A signal is listed by its track, its place and its direction, such as `Signal: track B0 at 0.23 km, facing right`, and a marker board in the same way, such as `Marker board: track B0 at 0.23 km, facing right`; during a run the list adds the ids of the signals of the case that protect its section, such as `Signal S1: track B0 at 0.23 km, facing right`. The label or the id of one of its sections, such as `@1-B0@`, finds it too. Up and Down choose one in the list and Enter goes to it: the view centres on the item, zooms in so that it can be read, and selects it as a click does, so a running train is also followed. Esc closes the box. Trains are listed while a run or a replay shows them; signals are not listed while the Signals layer is off.
- **Context menu.** Right-click an item. A train offers **Show details**, **Add train breakdown**, **Cancel service...** ([cancel a service](#cancel-a-service)), **Short turn at...** ([turn a train short](#turn-a-train-short)), **Center in view**, **Follow train** and **Copy train name**. A passenger offers **Show details**, **Center in view**, **Copy passenger ID** and **Open in Passenger Monitor**. When the view shows no run, a track, node, connection, station, signal head or marker board offers **Show details**, **Edit in Infrastructure**, **Center in view** and **Copy ID**. **Edit in Infrastructure** selects the row of the item in the dock **Infrastructure** and brings the dock to the front. During a run the other items offer **Show details**, **Center in view** and a copy command. A signal head or a marker board also offers **Add signal failure** after **Show details** ([add an incident](#add-an-incident-or-an-entrance-delay)), and during a run **Copy signal location** and **Copy section ID**, which copies the id of the section that **Protected section** shows in its information panel. Right-click the empty view for **Fit whole network**, **Clear selection** and **Stop following train**, which is off while no train is followed. **Copy train name** copies the name that **Details** and the list next to **Follow** show, and **Copy signal location** copies the place of the signal as its tooltip names it, such as `Track B0 at 0.23 km, facing right`. While the network view has the keyboard focus, Shift+F10 or the Menu key opens the menu of the selected item, or of the empty view when nothing is selected ([keyboard shortcuts](keyboard-shortcuts.md#network-view)).
- **Layers.** The check boxes in **Case and Layers** hide stations, station names, trains, speed labels, signals and passengers. **Passengers** is the same switch as **View > Passengers**. It is off at the first start and keeps the last choice; turning it on takes effect from the next run. [Read the passengers on the network](#read-the-passengers-on-the-network) describes what it shows.
- **Follow.** Choose a train in the list next to **Follow** in the toolbar and click **Follow**. The view moves with the train, also while the run is paused. At Fit the view stays where it is; zoom in to follow the train. Click **Follow** again, or choose **Stop following train**, to stop.

**Follow** is disabled before a run, after an edit or a switch of scenario that discards the results of a run, and in a case without services, and its tooltip says why. A train that has not entered the network is listed with its scheduled entry time, for example `Rail-1 (scheduled 08:25:50)`, and Follow starts when it enters. The label at the right of the status bar names the state of the selected train, and its tooltip says whether the train is followed and why not. In a live run Follow switches off when the train leaves the network. In the replay of a completed run it stays on after the train has left, and it continues when you go back in time. [Scenario library and student loop](scenarios.md) describes the camera in detail. For the result windows, see [Inspecting diagrams](diagram-navigation.md).

## Save the network as a picture

You need an open case. A run is not needed.

1. Choose **File > Export Network Image...**.
2. Choose the format in the format menu of the dialog: the PNG Image entry, or the SVG Image entry to save an SVG. On macOS the dialog keeps the chosen format, so a name that ends in `.svg` still saves a PNG while the PNG Image entry is chosen. The dialog suggests `<case name>-network.png`.
3. Click **Save**. The status bar names the saved file for a few seconds.

The picture shows the whole network as **Fit** does, on the canvas with its grid, with the layers that are switched on in **Case and Layers**. It includes new tracks you have added and not yet saved. During a run, or after one, it also shows the trains and states that the view shows at that moment. The cards that open over a station and the other controls laid over the view are not part of the picture. The window keeps its zoom and position.

The PNG is twice the size of the view at Fit and at least 1600 pixels wide. The SVG is vector graphics with the name of the case as its title. If the file exists, EGTRAIN asks before it replaces it, and a failed write shows **Export failed** with the path and the reason.

## Replay a completed run

You need a run that reached its end. A stopped or failed run has no replay, and a stopped run keeps no results either.

1. When the run has ended, the **Replay** row appears under the network. Click **Start**, **Play** or **End**, the icon buttons left of the slider, or move the slider. The arrow keys and the mouse wheel move the slider too.
2. Each selection shows the network as it was at that second. The label beside the slider shows the clock time in the format of the progress bar, for example `08:20:30`. **Play** plays the run at the speed in the box after the label: 1x, 2x, 5x, 10x, 30x or 60x, the simulated seconds for each second of real time. It starts at 10x and keeps your choice until EGTRAIN quits. While the replay plays, the trains glide from one shown second to the next, and the button turns into **Pause**. A move of the slider, the arrow keys, the mouse wheel, **Start** and **End** place the trains at once.
3. When the replay holds the whole run, the row has no further text. The replay keeps every second of the run.

   ![The Replay row under the network after a run of Paimpol, with Start, Play, End, the slider, the time 08:11:20 and the speed box at 10x, Follow on Guin-Paim-ALL-STOPS-1-1 standing at Pontrieaux_Halte at 0 km/h while another train waits on the upper track of Pontrieaux on the right, and the context menu of that train open: Show details, Add train breakdown, Cancel service... and Short turn at... (both dimmed, as in every replay), Center in view, Follow train and Copy train name.](../images/how-to-replay-menu.png)

The replay has 128 MiB of memory. A run that is larger loses its first part. A line under the controls then says from which time the replay starts, for example `Replay starts at 10:00:20. Earlier times did not fit in memory.` The slider covers only the kept part, and **Start** goes to its first time. The tooltip of **Start** says so. If not even one moment fits, the row says `No replay` and `This run is too large to replay.`, and the slider and **Play** are disabled.

Train, station and signal selections stay across seeks. A train that has no position at the selected time is not drawn. The details of a passenger in a replay show its next train, its next destination and its latest event with the reason, such as `Last: 08:12:00 Planned again at B (train full)`, at the selected second; with **Visualize real-time journey details** set to **No** on the tab **General** of the dock **Passengers** they say `Journey not shown in the replay` instead. The counts and statuses are available too, as are the gauges and station cards of the Passengers layer when the run started with it on, and the dock **Passenger Monitor**. A run that starts, an edit of the case or another scenario clears the replay and returns the view to the preview. A run that is refused before it starts, for validation errors, no ticked occurrence, **Cancel** in **Run simulation** or an output folder that cannot be made, keeps the results and the replay. An edit or another scenario also closes the info dock of the selection.

## Read the passengers on the network

You need a case with passengers, such as Paimpol, and a run that started with **Passengers** on. The check box **Passengers** in the dock **Case and Layers** and **View > Passengers** are one switch. A case has passengers when it lists passenger records or has demand slices ([passenger](glossary.md#passenger)). Turn the switch on before you click **Run**: when you turn it on during a run or after it, the status bar reads `Passengers show from the next run`.

1. Run the case. A replay of the finished run shows the same passengers at the second you choose.
2. Look at a station. What it shows depends on the zoom, and the map key explains the colours in its row **Waiting passengers**:
   - At **Fit** and other far zooms, a station with waiting passengers has a pill at the right of its pin with their total. The pill has the colour of the most crowded platform of the station. Hover over it to read the count and the capacity of each platform. The tooltip ends with `, N with no service` when some of the waiting passengers have no train to their destination.
   - Zoomed in until the platform bars show, each bar fills like a gauge up to the capacity of its platform, and the number of waiting passengers stands above it. The fill is teal while the passengers are at most the crowding threshold of the capacity (65 percent unless the case sets `passenger_platform_crowding_threshold`), amber above the threshold, and red above the capacity, with a red end cap on the bar.
   - Zoomed in further, once a figure would be 18 pixels high on screen, the number gives way to a row of passenger figures along the bar, in the same colour. A platform draws at most 50 figures, and as many as fit along the bar. A chip such as `+184` at the end of the row gives the number of waiting passengers who have no figure. A figure of a passenger who planned again wears a badge: purple for left behind, yellow for a missed train and blue for a new route. A passenger with no train to its destination is grey with a red badge. The map key lists the badges.
   - When the case keeps passengers off a full platform (**No** for **Join the waiting queue even on a full platform** on the tab **General** of the dock **Passengers**), the passengers held at the station entrance show as a red bar past the end of the gauge, the number above it reads like `99 +12`, its tooltip reads like `99 waiting, 12 held at the entrance (capacity 99)`, and zoomed in a chip such as `+12 held` follows the figures.
3. Look at a train. Each train shows the passengers on board and its capacity, such as `351 / 600`, on a line above its speed label. The label shows where the speed label shows. It is the number alone when the train has no capacity, and it takes the line of the speed when **Train speed labels** is off. A train has the capacity of its composition: the sum of the **Passenger capacity** of its units when every unit sets one, and otherwise 300 plus 300 for each wagon.
4. Click the pin of a station, its count pill or one of its platform bars. A card opens next to the station:
   - under the name of the station stands the number of passengers waiting, with those whose first plan failed in brackets: `left behind` (a full train, or a shortened dwell, left them behind), `missed their train` (their train or connection left without them), `changed route` (their train was late, slowed, ended its run, was cancelled or no longer calls, or a direct train stood at the platform) and `with no train` (no train goes to their destination). A red line `N held at the entrance` follows when passengers wait outside a full platform. Point at these lines to read the number waiting and the capacity of each platform, how many passengers wait for the train of their first plan, and the totals of the station since the start of the run: passengers left behind, connections missed and plans made again there;
   - **Destination** lists every final destination of the waiting passengers, largest first, each with a bar and a count. When the list is longer than the card can show, it scrolls with the mouse wheel. **List passengers** beside the heading lists the waiting passengers in the dock **Passenger Monitor** ([follow a passenger](#follow-a-passenger));
   - **Recent trains** lists the last three trains that called at the station, newest first, with the time of their arrival, **On** (passengers who boarded) and **Off** (who got off). A red line under a train says how many passengers it left behind because it was full or its dwell was shortened. Point at a train to read its arrival to the second and its passengers on board. In a replay, a train that still stands at the shown second has dashes for its counts, because they are known when it leaves.
5. Read the card while the run or the replay goes on. It updates at every step, follows when you pan or zoom, and stays inside the view: near the top edge it moves below the station. A click on a station also selects it, as before. Several cards can be open at once. Close a card with its × button, or click an empty part of the view to close all of them. They also close when you turn **Passengers** or **Stations and platforms** off or start a new run.

![The network view in the replay of Paimpol at 07:36:40 with Passengers on, zoomed in to 50x on Guingamp. The upper platform bar is filled red, and the row of red passenger figures above it ends in the chip +263. A train approaches from the left on the upper track, with 0 / 600 and 39 km/h above it. The card of Guingamp reads 269 waiting, capacity 99 and 99, 267 first plan and 2 missed train, Since start: 0 left behind and 0 connections missed, and 2 planned again. Under Waiting, by destination, with List passengers beside the heading, it lists Frynaudour 41, Brelidy-Plouec 37, Pontrieaux 36, Traou_Nez 36 and Gourland 33 in a list that scrolls, and under Latest calls one call at 07:11:17 with the columns Time, Train, On, Off, Left and Load. The map key ends with the passenger rows Waiting passengers, Passenger with no train, Left behind and Missed train.](../images/how-to-passengers.png)

The results of the passengers are in the dock **Run Results**: **Max load (passengers)** and **Average load (passengers)** for each train (`-` for a run without passengers) and, below the table, the key figures of the passengers in three groups:

- The journeys. The heading has their number, such as `5050 passenger journeys`. Below it are the journeys **Completed**, the ones **In progress** when the run ended and the ones with **No route**, each with its share. When some found no route, **Mean wait before giving up** is how long their passengers waited with no train.
- **Delay of the completed journeys**: the **Mean delay** at the destination, against the first plan of the journey, and the **Passenger-hours lost**, which are the late arrivals added up. A passenger who never arrives adds nothing to either.
- **Disruption**: the journeys **Planned again**, the passengers **Left behind** by a full train or a shortened dwell, with how many times that happened, and the journeys that **Missed a connection**.

Point at a figure to read what it counts and its exact value. The same results are in the files of the folder `PassengerStatus` ([run output](run-output.md)).

## Follow a passenger

You need a run that started with **Passengers** on, as in [Read the passengers on the network](#read-the-passengers-on-the-network). The dock **Passenger Monitor** shows one passenger at a time with its journey, its plan and what happened to it. It is closed until you open it, and works while the run goes, while it is paused and in the replay after it.

1. Open the dock in one of these ways:
   - choose **View > Passenger Monitor**;
   - right-click a passenger figure and choose **Open in Passenger Monitor**. While the dock is open, a click on a figure shows that passenger;
   - click **List passengers** in the card of a station to list the passengers waiting there;
   - select a train and click **Passengers on board...** in its information panel to list the passengers on board;
   - type in the search field and press Return or click **Find**: part of a name, an ID, an origin or a destination, or one of the states `waiting`, `held`, `on board`, `arrived`, `gave up`, `no route`, `no service`, `left behind` (refused by a full train or by a dwell that dwell control shortened) and `not entered`.

   A list names each passenger with its ID, such as `Marie Le Goff (15:1)`, shows at most 200 passengers and says how many there are, such as `Waiting at Guingamp: the first 200 of 262 passengers`. Click a row to show that passenger.
2. Read the passenger. The title of the dock gives its name and ID, such as `Passenger Marie Le Goff (15:1)`; a passenger without a name of its own in the case gets one that the run makes up from the ID and the seed.
   - **Journey**: origin, destination and activity;
   - **Where**: not in the network yet, waiting at a station and platform, held at the entrance, on board a train, arrived, or gave up;
   - **Train**: the train it waits for or rides;
   - **Entered**: when it entered the network;
   - **Arrival**: the planned arrival of its first plan, the predicted arrival of its current plan, and the difference, such as `Planned 07:58:11, predicted 08:58:11 (+1:00:00)`;
   - the tab **Plan**: each leg of the current plan with its train, where it boards and alights and the times, with the predicted difference in brackets;
   - the tab **History**: each event with its time. A new plan names its reason, such as `Planned again at Tregonneau_Squiffiec (train full)`; open it to see its legs and, under `Before this plan:`, the legs it replaced.
3. Tick **Follow** to keep the passenger in view. A waiting passenger gets a ring around its figure, or around its platform bar when the figures do not show; when it boards, the view follows its train as **Follow** in the toolbar does. Following another train switches **Follow** off.
4. Click **Pin** to keep a passenger in the list **Pinned**, with where it is and how late it is expected to arrive (**Late by**: `+3:40`, `-0:20` or `on time`). Up to seven passengers can be pinned. Click a pinned passenger to show it, and **Unpin** to remove it.
5. Click **Export CSV...** to save the history of the passenger shown as a CSV file, one row per event.

The line at the bottom says what the dock shows, such as `Paused at 07:36:11` or `Replay at 08:20:40`. A case with **Visualize real-time journey details** set to **No** on the tab **General** of the dock **Passengers** records no history: the tab **History** stays empty, and after the run the dock cannot show or list passengers and says that the run kept no passenger history.

![The dock Passenger Monitor beside the network view in the replay of Paimpol at 08:20:40. The search field reads left behind, the line under it Found for "left behind": the first 200 of 955 passengers, and the first row, Marie Lund, is selected. The heading reads Passenger Marie Lund (supervisor-od:Tregonneau_Squiffiec>Brelidy-Plouec#2), with Pin and a ticked Follow beside it. Below are Journey Tregonneau_Squiffiec to Brelidy-Plouec, Where Waiting at Tregonneau_Squiffiec, platform 2, Train Waits for Guin-Paim-ALL-STOPS-3-1, Entered 07:40:40 and Arrival Planned 07:58:11, predicted 08:58:11 (+1:00:00). The view at 100x shows a blue ring around the upper platform bar of Tregonneau_Squiffiec and its passenger figures, which end in the chip +269. The tab History lists Entered, Planned and Waiting for Guin-Paim-ALL-STOPS-1-1 at 07:40:40, then at 07:53:58 Refused by Guin-Paim-ALL-STOPS-1-1, Planned again at Tregonneau_Squiffiec (train full), opened to show its new leg and Before this plan:, and Waiting for Guin-Paim-ALL-STOPS-3-1. The line at the bottom reads Replay at 08:20:40, beside Export CSV....](../images/how-to-passenger-monitor.png)

## Close, start a new case or open another during a run

Closing the window, **New Case...**, the open commands and **Import Legacy Case...** first ask for the unsaved changes question if the case has edits. They then ask the running simulation to stop. The status bar shows `Stopping simulation...` and the window stays usable. The command goes on when the run has stopped, and the current case is replaced only then, so an open that fails leaves it in place. A stopped run leaves no results.

## Edit a timetable stop

You need an open case that you have copied ([Copy and save a case](#copy-and-save-a-case)) and no active run. The contents of the dock **Services** are disabled during a run; the menu entry still opens it.

1. Choose **Editors > Services** and select the service in the list at the top of the tab **Services**. Below the list are the tabs **Service**, **Timetable** and **Run occurrences**. Open the tab **Timetable**.
2. In the table of stops, click the cell to change: **Station**, **Stop platform**, **Minimum dwell (s)**, **Planned arrival** or **Planned departure**. The cell opens with its value selected.
3. Type the new value, or choose a station or a platform from the list of the cell. **Planned time display** above the table switches the times between **Elapsed offsets (s)** (seconds from the base time of the case) and **Clock time**. Blank means the time is absent, and `0` is the start of the simulation.
4. Press Return to keep the value, or Esc to leave the stop as it was. Tab keeps the value and opens the next cell, and the Down key opens the same cell of the next stop. When a value cannot be used, the cell stays open and the line under the table says why.

The buttons **Add Stop**, **Insert After Selected**, **Remove Stop**, **Move Up** and **Move Down** change the list of stops. After an edit the validation runs again, and the results, the replay and the delay baseline are discarded. Run again to see the effect. **Edit > Undo** reverts the edit. The rules for the times, the platforms and new stops are in [Edit and validate](editing-a-case.md#timetable-stops).

For the whole exercise of changing a copy, saving it, opening it again, validating it and running it while the original stays as it was, follow the [tutorial](tutorial-modify-a-case.md).

## Add a train

A train is one run of a service, an [occurrence](glossary.md#occurrence). You need an open case that you have copied ([Copy and save a case](#copy-and-save-a-case)) and no active run. Repeat a service to run it more than once, or duplicate it to give the new train its own times.

To repeat a service:

1. Choose **Editors > Services**, select the service in the list at the top of the tab **Services** and open the tab **Service** below it.
2. Tick **Repeat every (s)** if it is not ticked yet; a click on a ticked box turns the repeat off. Type the time from one run to the next in its field and press Enter. On Paimpol the box is ticked for all eight services, with 9999 s, which is longer than the 9000 s that the case runs, so each service runs once.
3. Tick **Repeat count**, type the number of runs and press Enter. Without **Repeat count**, the number of runs is the **Duration (s)** of **Editors > Case Settings** divided by the time between the runs, rounded up.
4. Open the tab **Run occurrences**. It has a row for each run, ticked, with the run number added to the operating code and the entry time under **Entry**.

   ![The dock Services of Paimpol on the first of its four tabs Services, Timetable variants, Rolling stock connections and Transfer connections, and on the tab Run occurrences, reading 9 of 9 selected, with nine ticked rows, among them Guin-Paim-ALL-STOPS-1-1 on route2 at +1550 s, Guin-Paim-EXPRESS-1-1 on route6 at +10 s and Guin-Paim-EXPRESS-1-2 on route6 at +3610 s, each with performance 100.](../images/how-to-add-a-train.png)

The picture shows Paimpol after the express `Guin-Paim-EXPRESS-1` got **Repeat every (s)** 3600 and **Repeat count** 2. Its second run, `Guin-Paim-EXPRESS-1-2`, enters 3600 s after the first, at `+3610 s`. In a run without a window of this change, it reached Paimpol 4918 s after the first express, not 3600 s, because it meets the trains of the other direction at other places on the single track. When the operating code is a number, **Code step** numbers the runs instead, for example 1723, 1725 and 1727 with a step of 2.

To add a train with other times, select the service and click **Duplicate**. The copy, named after the service with `_copy` at the end, comes after it in the list and is selected. It keeps every field of the service, the **Operating code** too, so give it a code of its own to tell its trains apart in **Run occurrences**. Then change its **Entry time (s)** and, on the tab **Timetable**, the planned times of its stops ([Edit a timetable stop](#edit-a-timetable-stop)).

A new occurrence is ticked on the tab **Run occurrences**, so the next run includes it. Run the case to see the new train.

## Add a service

You need an open case that you have copied, with a composition and a route for the new service, and no active run. [Edit rolling stock](#edit-rolling-stock) adds a composition, and the routes are on the tab **Routes** of **Editors > Signalling**.

1. Choose **Editors > Services** and click **Add Service**. The service `new_service` is added at the end of the list and selected. Until it has a composition and a route, **Case Validation** names what is missing, such as `Service new_service has no composition`.
2. On the tab **Service**, choose the **Composition** and the **Route**. The list **Route** names each route by its first and last station and its ID, such as `Guingamp → Paimpol [route6]`. Without **Entry time (s)**, the train starts at its first stop and leaves it at the planned departure.
3. Open the tab **Timetable** and click **Add Stop** for each stop, in the order of the route. Choose the station from the list in the new row, and a platform when a list of platforms opens. Then type the times of the stop in **Planned arrival** and **Planned departure**, in seconds after the base time of the case. Give the first stop a departure and the last stop an arrival.
4. Choose **View > Case Validation** and fix what it lists ([Fix validation errors](#fix-validation-errors)). Then run the case.

   ![The dock Services of Paimpol on the first of its four tabs Services, Timetable variants, Rolling stock connections and Transfer connections, and on the tab Service for new_service, the last service in the list: Composition Draisy, Route Guingamp → Paimpol [route6], Timetable Regular, the check box Standby: runs only as the return of a short turn unticked, Entry time (s) and Repeat every (s) unticked, Repeat count dimmed, and Performance (%) 100.](../images/how-to-add-a-service.png)

The picture shows the tab **Service** of `new_service` on Paimpol, with the composition `Draisy` and the route `route6`. Its stops are Guingamp, with a departure at 5000 s from `Guingamp.platform.1`, and Paimpol, with an arrival at 7599 s on `Paimpol.platform.1`. A run without a window of this case completes with the train `new_service-1` reaching Paimpol. The fields of a service are explained in [Editing and validating a case](editing-a-case.md#services).

## Let a train continue as another service

You need an open case that you have copied, with two services that use the same composition, where the last stop of the first is the first stop of the second, on the same platform.

1. Choose **Editors > Services** and open the tab **Rolling stock connections**. Click **Add**.
2. Choose the **Arriving service**, the service it **Continues as**, and **At station**.
3. Leave **Own minimum time** unticked to use **Minimum turnaround time (s)** of the group **General rolling stock connection settings** at the top of the tab (420 s by default), or tick it and enter **Minimum time (s)**.
4. Run the case. The train stands on its platform from its arrival until the turnaround has passed and the planned departure of the second service has come, then leaves as that service.

The tab **Service** of either service now says, under **Rolling stock**, what the train continues as or is formed from. A split or a join uses one connection per part, with **Part** set ([rolling stock connections](editing-a-case.md#rolling-stock-connections)).

## Edit rolling stock

You need an open case that you have copied and no active run. The editors **Rolling Stock Units** and **Compositions** are not disabled during a run, but an edit there discards the results of that run.

1. Choose **Editors > Rolling Stock Units**. **Add Unit**, **Add from Library...**, **Duplicate** and **Delete** change the list. Select a unit to edit its physical values and its traction rows (**Add Row**, **Delete Row**). **Plot Traction Curve** plots the curve. The number fields stop at wide limits, and a number that no rail vehicle has, for example one read from a file, gives the warning `scene.train.value.implausible` in **Case Validation**. The limits are in [Rolling stock](scene-schema.md#rolling-stock).
2. Choose **Editors > Compositions** to put units in order for a train: **Add Composition**, **Add Unit**, **Remove Unit**, **Move Up**, **Move Down**.
3. Choose the composition of a service in **Editors > Services**.

**Add from Library...** lists the rolling stock units of the bundled cases under the case that holds them, with their maximum speed, length and number of traction rows. **Add** copies the selected unit into the open case with its physical values, its traction curve and its source references. While **Also add a composition with only this unit** is ticked, as it is at first, a composition of the unit alone comes with it, under the ID of the unit. One **Edit > Undo** takes back both. When the case already has a unit with that ID and the same values, nothing is copied: that unit is selected and the status bar says so. A unit with that ID and other values stays as it is, and the copy gets the next free ID, such as `SLT06_2`; the message **Rolling Stock ID Adjusted** says `SLT06 was taken, so it is now SLT06_2`. A composition with that ID and other units also stays, and the new composition gets the next free ID. Where the units of each case come from is in [Data of the bundled cases](case-data.md).

**Link File...** on the tabs **Physical** and **Traction** of the editor of a unit reads the values of a unit from a parameter file or a traction file. The links last for the session: **Unlink** removes one, and reopening or replacing the case clears them. [Review what loaded](main-window.md#review-what-loaded) gives the file formats and the rules for a changed file.

## Change the infrastructure of a case

You need an open case that you have copied, because a bundled case is not saved in place ([Copy and save a case](#copy-and-save-a-case)), and no active run: the contents of the dock **Infrastructure** are disabled during a run. Choose **Editors > Infrastructure**. The list above the table chooses what the table shows, such as **Arcs** or **Platforms**. [Editing and validating a case](editing-a-case.md#infrastructure) describes the tables.

To change the speed limit of an arc:

1. Choose **Arcs** in the list above the table.
2. Type the ID of the arc in the filter field beside the track list, such as `B0.arc.226` on Paimpol. The table then shows that arc only, and the count beside the field reads `1 of 393 arcs`.
3. Click the cell of the arc in the column **Speed limit (m/s)**, type the new limit and press Enter. The table may need a scroll to the right to show that column.

The line under the table names the selected arc and where it lies, and the network view marks the arc with a violet band.

![The dock Infrastructure on Arcs, filtered to B0.arc.226 (1 of 393 arcs): Track ID B0, From node B0.node.127, To node B0.node.128, Curvature radius (m) 10000, Gradient (rise/length) -0.012 and Speed limit (m/s) 8.333333333. The line under the table reads B0.arc.226: arc on B0 from 12.755 to 13.140 km, and the view at 20x shows the arc as a violet band.](../images/how-to-change-infrastructure.png)

The picture shows `B0.arc.226` of Paimpol, which runs from 12.755 to 13.140 km, with its limit lowered from 19.444 m/s (70 km/h) to 8.333333333 m/s (30 km/h), the limit of the next arc, `B0.arc.227`. In a run without a window of Paimpol with this one change, the express reached Paimpol 24 s later than before, at 2707 s instead of 2683 s.

To add a platform to a station:

1. Choose **Platforms** and click **Add**. The new platform, `platform`, goes to the first station of the case and has no node yet, so **Case Validation** reports `Platform has no bound nodes`.
2. In its row, set **Station ID** to the station, such as `Gourland` on Paimpol. The platform moves to that station.
3. Choose **Choose Nodes...** under the table, or double-click the **Nodes** cell of the platform. **Platform Nodes** lists the nodes of the case as `<node> (<track>, <x> km)`, with a filter field; check the node of the platform, or several, such as `B0.node.42`, the node at 2.581 km next to `B0.node.41` of `Gourland.platform.1`, and click **OK**. A node of another platform or station shows that name and cannot be checked.
4. Read **Case Validation**. A service that stops at the station without a platform now gives the error `Stop has no platform and the route reaches more than one here`, and its **Fix** names one of the platforms. On Paimpol this is the stop of `Guin-Paim-ALL-STOPS-1` at Gourland. On the tab **Timetable** of **Services**, choose a platform in the cell **Stop platform** of that stop ([Edit a timetable stop](#edit-a-timetable-stop)).

With a platform for that stop, the case validates and runs again. Save the copy to keep the change.

## Bring in track geometry from GIS

You need a track drawn in GIS software, such as QGIS, and a case with that track, its nodes and its arcs.

1. In the GIS software, use a projected coordinate system in metres, such as a national grid or a UTM zone, not latitude and longitude. Draw each track as one line, in the direction in which its arcs run.
2. Take the vertices of each line as points with their distance along the line in metres, for example with the tool Extract Vertices of QGIS.
3. Under **Nodes** in **Editors > Infrastructure**, give each point a node of the track. Set **X (km)** to the distance divided by 1000 and **Y (km)** to 0. X is the distance along the track, not a map coordinate: along every arc it must not go down from the From node to the To node. An arc is as long as the straight distance between its nodes in X and Y, so with Y at 0 its length is the difference of X.
4. Instead of step 3 you can enter the map coordinates: X (km) as easting / 1000 and Y (km) as northing / 1000. Then select the track under **Tracks** and choose **Set X from Distance**, which sets X to the distance along the arcs from the first node and Y to 0 ([editing a case](editing-a-case.md#tasks-of-tracks-nodes-and-platforms)).
5. Under **Blocks**, give the blocks of the track lengths that add up to its length, the X of its last node. **Set X from Distance** names the blocks and stations to check.
6. For a network view that looks like the map, give each station its `latitude` and `longitude` in `views.json` ([views.json](scene-schema.md#viewsjson-and-runtime-metadata)).

Read **Case Validation** after each step ([fix validation errors](#fix-validation-errors)).

## Add an incident or an entrance delay

Incidents, which are signal failures, train breakdowns, track closures and speed restrictions, and entrance delays belong to a scenario, not to the whole case ([glossary](glossary.md#incident)). You need an open case that you have copied and no active run: the contents of the dock **Scenarios** are disabled during a run. Keep the scenario without them, such as `baseline`, to compare with ([Compare a scenario with a baseline](#compare-a-scenario-with-a-baseline)).

1. Choose **Editors > Scenarios**. On the tab **Scenario**, select a scenario and click **Duplicate**, or click **New** for an empty one. The new scenario is selected. Give it a **Name**, such as `Express breakdown`.
2. Open the tab **Incidents** and click **Add Incident**. Set **Type** to **Signal failure** or **Train breakdown**, choose the **Target** and enter **Start (s)**. **End (s)** is ticked on a new incident; enter the end in its field. A signal failure always needs an end. A train breakdown brakes a running train to a stand on its normal braking curve at its start, and the train stands until the end; a train that stands at one of its stops begins its stop there. It needs an end too, unless you tick **Reduced speed** or choose a station in **End run at**. With **Reduced speed** the breakdown limits the speed of the train to the speed in that field, in km/h (40 km/h at first), instead of stopping it. Untick **End (s)** to keep that limit until the train reaches the end of its route. Press Enter after each number. The times are seconds after the base time of the case.
   - To end the run of the train at a station, choose **Next station** or a stop of the service in **End run at**; the list holds only the stations where the service stops. It applies to a train that runs while the breakdown lasts, or that enters during it; a train that enters after **End (s)** runs normally. The train runs on to that station, at the reduced speed when you ticked it, and stops there. Its passengers get off and travel on by another train. The train stays on its track until **End (s)**, or to the end of the run when you untick it, and then leaves the network. **Terminate at destination** is unavailable while **End run at** names a station.
   - For a closed track, set **Type** to **Track closure**. Under **Closed track** choose **Sections** and add the sections with **Add**, or choose **Between nodes** and pick **From** and **To**; the line under the fields names the sections that the closure covers, or why it covers none. Enter **Start (s)** and **End (s)**, which a closure always needs. Trains wait in front of the closed track until it opens; they are not rerouted.
   - For a temporary speed restriction, set **Type** to **Speed restriction**, choose the track under **Restricted track** in the same way, and enter **Maximum speed** in km/h, **Start (s)** and **End (s)**. Trains brake before the stretch and keep to the limit until their last wagon has left it, and passengers plan with the longer running time.

   While a track closure is in effect, the network view draws the closed track as a hatched amber band with a barrier at its middle; while a speed restriction is in effect, it draws the stretch in magenta with the limit on a plate. The map key shows **Closed track** and **Speed restriction**, and the tooltip names the incident, its period and its sections.
3. To take the target from the network view instead, select a signal head, a marker board or a train there before you click **Add Incident**: it becomes the target of the new incident. The icon button **Pick** beside **Target** waits for the next one that you click and takes it as the target; Esc or a second click on **Pick** stops the wait. A signal head or a marker board gives a signal failure of its block, or of the authored signal when exactly one protects its section, and a train of a completed run gives a breakdown of its occurrence. At signalling levels 3 and 4 no signal stands at the borders of the sections, so choose the section in the list **Target**.
4. For an entrance delay, open the tab **Entrance delays** and click **Add**. This adds a row for the first service that has a planned departure, at its first stop with one, with a delay of 0 s. With the row selected, change **Service**, **Occurrence**, **Station** and **Delay (s)**; the line in the list follows each change, and **Delay (s)** takes effect when you press Enter or leave the field.

You can also start on the network view: right-click a signal head or a marker board and choose **Add signal failure**, or right-click a train after a run and choose **Add train breakdown**. The information panel of a signal or a train has the same action as a button under its fields. It adds the incident to the selected scenario as one edit, which Undo takes back, opens the tab **Incidents** with the new incident selected and puts the cursor in **Start (s)**. It is disabled while the case runs and when the item gives no target, and its tooltip says why. After a run the new incident discards the results, as any edit does, and the status bar says so.

![The dock Scenarios of Paimpol, headed Scenario: Express breakdown, on the tab Incidents of its five tabs Scenario, Incidents, Entrance delays, Measures and Timetable switches. The list Incidents holds new_incident: Train breakdown #1. Its form is scrolled down past Incident ID and reads Type Train breakdown, Target Guin-Paim-EXPRESS-1-1 (route route6, +10 s), Start (s) 900, End (s) ticked with 1200, Reduced speed (40 km/h dimmed) and Terminate at destination unticked, and End run at (runs on).](../images/how-to-add-an-incident.png)

The picture shows the scenario `Express breakdown`, a duplicate of `baseline` of Paimpol, with one train breakdown of the express from 900 s to 1200 s. The [tutorial](tutorial-modify-a-case.md) adds the same incident and compares its run with `baseline`.

## Cancel a service

A cancellation is a dispatching measure: an answer to a disruption, stored in a scenario like an incident but not one. You need an open case that you have copied and no active run.

1. Choose **Editors > Scenarios**, select the scenario and open the tab **Measures**. Click **Add**. The new measure cancels every occurrence of the first service completely at 0 s.
2. Leave **Measure** at **Cancel service** and choose the **Service**. Leave **Every occurrence** ticked, or untick it and enter the **Occurrence**.
3. Enter **From time (s)**, the time in seconds from the start of the run at which the measure takes effect.
4. Choose **From station**. **(complete)** cancels the service completely: a train that has not entered does not enter, and a train that runs ends its run at its next stop. A station lets the train run to it as timetabled; its passengers alight there and the train leaves the network. When the station is the first stop of a train that has not entered, the train does not enter; when a running train has already left that station, it ends its run at its next stop.

Passengers who waited for the train at the stops it no longer calls at plan again.

You can also cancel a train by hand while a run goes: right-click the train and choose **Cancel service...**, or select it and click **Cancel service...** in its information panel. The dialog **Cancel Service** offers **Completely, from now** and **From a station on** with a station. **Cancel Service** applies the measure at the next step; **Keep Running** leaves the train as it is. A replay takes no measure, and the tooltip of the command says why it is disabled.

After the run, Run Results lists every applied measure under **Measures**, with its time, train and effect. **Save measures to scenario** adds the measures taken by hand to the scenario of the run, so that running it again repeats them. **Edit > Undo** takes that back. A run in which a measure changed a train cannot be the delay baseline, but it can be compared with one.

## Turn a train short

A short turn ends the run of a train at a station and sends the same train back as a train that runs the other way, the return train. The return train is a train of the timetable or of a [standby service](scenarios.md#standby-return-services), which runs only as the return of a short turn. You need a return train that calls at the station and runs on from there in the other direction, with the same composition, from the platform where the train arrives.

1. During a run, right-click the train and choose **Short turn at...**.
2. In the dialog **Turn Short**, choose the station in **Turn at** and the return train in **Continue as**. The lists hold only the stations ahead where the train can turn, and the return trains there that have not entered yet. A standby return is marked "(standby)".
3. Leave **Turnaround of the case** ticked, or untick it and enter the **Turnaround**. Click **Turn Short**.

The status bar confirms the measure, which takes effect at the next step. The train runs to the station, its passengers alight there and plan again, and after the turnaround it leaves as the return train, which does not call at its stops before the station. **Keep Running** leaves the train as it is. A standby return does not take the place of a train of the timetable: to take that train out, cancel it too with **Cancel service...**. To repeat the short turn in every run, add a measure on the tab **Measures** with **Measure** set to **Short turn**, or click **Save measures to scenario** after the run ([measures](scenarios.md#measures)).

## Switch to a disruption timetable during a closure

While a track closure holds a line, the regular trains cannot run through it, and a disruption timetable, such as a shuttle on each side of the closure, runs instead. You need an open case that you have copied, a scenario with the track closure ([Add an incident or an entrance delay](#add-an-incident-or-an-entrance-delay)) and no active run.

1. **Make the variant.** Choose **Editors > Services** and open the tab **Timetable variants**. Click **Add Variant**, double-click its **Name** cell and type a name, such as `Closure timetable`. Click **Replaces...**, check the regular services that the closure stops and click **OK**. With none checked, the variant replaces every regular service.
2. **Add its services.** Open the tab **Services** and choose the variant in the list above the services, so that **Add Service** puts new services in it. Add a service for each train of the disruption timetable, with a route, a composition and stops that keep clear of the closed track ([Add a service](#add-a-service)). A switch runs the occurrences whose first planned departure lies in its window, so give the first stops planned departures inside the closure period, and use **Repeat every (s)** for a regular shuttle. The field **Timetable** of an existing service moves it into the variant.
3. **Add the switch.** Choose **Editors > Scenarios**, select the scenario with the closure on the tab **Scenario** and open the tab **Timetable switches**. Click **Add** and choose the variant in **Timetable variant**. Choose the closure in **Track closure** and click **Copy times**: **Start (s)** and **End (s)** take the period of the closure.
4. **Set the transitions, if the default does not suit.** At the start, every train of a replaced service that would run into the closure ends its run at its last stop before it, and every other train finishes its run. To end a train elsewhere, click **Add transition**, choose its **Service** and **Occurrence**, and the station in **End at**. To let it run on as a train of the variant there, choose that train in **Continue as** and **Continue occurrence**.
5. **Announce the switch, if passengers should know earlier.** Enter a time before the start in **Announce (s)**. From then on passengers plan on the trains of the variant, and the replaced trains of the window are cancelled, so their passengers plan again.
6. **Check the case.** Choose **View > Case Validation** and fix what it lists ([Fix validation errors](#fix-validation-errors)). The rules for the switch and its transitions are in [Timetable switches](scenarios.md#timetable-switches).
7. **Run a baseline.** To measure the effect against the regular timetable, select a scenario without incidents, such as `baseline`, run it and click **Set delay baseline** in the dock **Run Results** ([Compare a scenario with a baseline](#compare-a-scenario-with-a-baseline)). An edit of the case clears the baseline, so make every edit before this step.
8. **Run the scenario with the switch.** Select it and run it. Under **Measures**, **Run Results** lists each train that the switch cancelled or ended, marked "(timetable switch)".
9. **Read the transition.** Click **Compare delays**, or choose **Diagrams > Delay analysis**, and open the tab Transition. The line at the top gives the start of the switch, when the trains it ended stopped running and when the timetable recovered. The view Phases gives the trains, the delays and the passengers of each phase, and the view Over time the delays in steps of 15 minutes ([Transition](delay-analysis.md#transition)). The tab Against baseline compares each train with the baseline: the trains of the variant are "Not run in baseline" and the replaced ones "Suspended".

A case with a timetable variant is saved as schema version 4, which releases up to 1.3.1 refuse to open.

## Results and exports

You need a run that reached its end. Until then the result commands are disabled.

1. The dock **Run Results** opens when the run ends. If it is closed, choose its entry in the menu **View**, which starts with Run Results.
2. Click **Open result view...** and choose an entry, or use the menu **Diagrams**. An entry in **Diagrams** that asks for more input ends in an ellipsis.
3. Some views ask for a reference route or a scope first; [View a graph of a run](#view-a-graph-of-a-run) lists the views and what each asks for.
4. In a chart window, **Fit** in the header returns to the full chart. The panel at the right has **Trains**, which filters the trains, and **CSV...** and **PNG...**, which save the data and the picture of the visible trains. After a CSV export, the status bar of the main window names the saved file for a few seconds. Hover, click, zoom and pan are described in [Inspecting diagrams](diagram-navigation.md).

The buttons **Export CSV...** and **Export PNG...** in the dock save the summary table as `run_summary.csv` and `run_summary.png`. With dwell control on (the group **Dwell time control** of the dock **Traffic Management**), the table has two more columns, **Dwell won (s)** and **Dwell added (s)** (`Dwell won[s]` and `Dwell added[s]` in `run_summary.csv`), and the group **Dwell control** of the key figures has the totals. When a rolling stock connection or a short turn formed a train, the table ends with **Formed from** and **Turnaround delay (s)** (`Formed from` and `Turnaround delay[s]` in `run_summary.csv`); without one these columns are left out. When the run has passengers, **Export passenger CSV...** saves `passenger_summary.csv`: a `summary` row for each figure of the passengers, except the mean wait before giving up, and an `od` row for each origin-destination pair, with its journeys, completed journeys, journeys not reached, and the mean delay and passenger-hours lost of its completed journeys. Each export asks for a path, adds the extension when you leave it off (and asks before that name replaces a file) and writes a second file, `<name>.provenance.json`, that records the run. Exports are not written to the output folder, and they are not part of the case. An export dialog starts in your Documents folder, or in your home folder when there is none. A window keeps the run it was opened for, so a later run does not change it. Creating or opening another case closes the result windows. If the write fails, the message **Export failed** names the path and, on the line below, the reason.

A lock-up is a group of trains that wait for each other for good. When one has lasted 300 s, **Run Results** shows a warning note above the table with a line for each lock-up, such as `Lock-up from 08:12:40 (A-1, B-1): A-1 waits for <section> held by B-1; B-1 waits for <section> held by A-1.` When the trains stand at a stub, the line ends with `A single-track restriction over the stub and the section in front of it may prevent this.` The table marks those trains with `(locked up)` in the column **Train**. The run log has the same line as a warning, and the run writes `Lockups.txt` ([run output](run-output.md)). Such trains stand until the end of the run, with the trains behind them queued; add a [single-track restriction](scene-schema.md#single-track-restrictions) where they meet.

Delay figures are explained in [How delays are calculated](delay-analysis.md), capacity in [How capacity is analysed](capacity-analysis.md) and the text files of a run in [Run output](run-output.md).

## View a graph of a run

You need a run that reached its end ([Run a case](#run-a-case)). Each view opens in a window of its own.

1. Choose the view in the menu **Diagrams**, or click **Open result view...** in the dock **Run Results** and choose it there. Both list the views below in this order.
2. An entry of **Diagrams** that ends in an ellipsis asks for input first. For **Timetable graph...**, **Delays...** and **Train paths...**, the dialog **Reference route** lists the routes that the trains of the run used, each with its stations; routes that would read the same also name their services. Choose the route that the distance axis follows and click **OK**.
3. **Blocking time...** asks for a route, a stretch and a time range. **Capacity...** needs at least two trains on the chosen blocks: choose a route and a stretch, from station to station or from block to block, which defaults to the whole route, and check the trains. All the trains on these blocks are checked at first. **Capacity by area...** asks for a range of blocks on one route, or on two, and a period.

| View | What it shows | Asks first for |
| --- | --- | --- |
| **Timetable** | The planned and simulated times of each train at its stops, in a table | Nothing |
| **Timetable graph** | The planned and simulated stops of the trains on one route, with distance across and time downward | A reference route |
| **Delays** | The arrival delay of each train at its stops, in minutes, along one route | A reference route |
| **Delay analysis** | The delay of every call, a summary, the punctuality, the comparison with a delay baseline and, for a run with a timetable switch, its phases and the delays over time | Nothing |
| **Speed / distance** | The speed of each train against the distance it has covered | Nothing |
| **Speed / time** | The speed of each train against the time | Nothing |
| **Time / distance** | The distance each train has covered against the time | Nothing |
| **Tractive effort / distance** | The simulated tractive effort of each train against the distance it has covered | Nothing |
| **Train separation** | The distance from a train to the train ahead of it at levels 3 and 4, and its safety margin with the parts of it ([Train separation](diagram-navigation.md#train-separation)) | Nothing |
| **Train paths** | The path of every train on one route, with distance across and time downward; with **Passenger load**, the load of each train along it | A reference route |
| **Blocking time** | The blocking times of the trains on a stretch of a route | A route, a stretch and a time range |
| **Capacity** | The minimum headways and the cycle of a chain of trains on a stretch | A route, a stretch and the trains |
| **Capacity by area** | The occupation of the blocks of an area by the trains | One or two block ranges and a period |

![The window Train paths, headed Paimpol / baseline · route2: Guingamp (0.20 km), Brelidy-Plouec, Pontrieaux (21.58 km) and Paimpol across the top, Distance (km) along the bottom and Time (hh:mm) down from 07:10:40. All eight paths are drawn in the same grey. The panel has the section Display with Train paths chosen and Passenger load beside it, lists Trains 8 of 8 with All and None, and has Export with PNG... and CSV....](../images/how-to-train-paths.png)

The picture shows **Train paths** after a run of `baseline` of Paimpol, on `route2`, the first route of the list. The line of each train runs down the window as time passes, and it is vertical where the train stands at a station. For a run with passengers, choose **Passenger load** under **Display**: the window is then titled Passenger load and colours each stretch of a train by its passengers on board against its capacity, with a thicker line above the crowding threshold. Hover a stretch to read its load, such as `Load: 412 / 600 (69%)`, and the passengers left behind; click it to read in **Selected** also the passengers who boarded and alighted at the stop where it starts. **CSV...** and **PNG...** then save `train_load.csv` and `train_load.png`. **Passenger load** is disabled for a run without passengers. [Inspecting diagrams](diagram-navigation.md#timetable-graphs-and-train-paths) explains how to read and move such a chart, and [Results and exports](#results-and-exports) how to save it.

## Compare a scenario with a baseline

A scenario is a named set of incidents, entrance delays, measures and timetable switches, and can set the signalling level and the safety margin of its runs. **Set delay baseline** freezes a completed run without incidents, entrance delays and measures, and **Compare delays** shows how much later or earlier each call of another run is. **Compare passengers** compares the passengers of a run with those of the baseline. Any edit of the case clears the baseline, so build the scenario before you run the baseline.

1. Choose **Editors > Scenarios**. The list **Scenarios** holds each scenario. Click **New**, or select a scenario and click **Duplicate**, to create the scenario to test.
2. Add the incidents and entrance delays to that scenario ([Add an incident or an entrance delay](#add-an-incident-or-an-entrance-delay)).
3. Select the scenario without incidents and entrance delays (the bundled cases have one, `baseline` or `regular`, except `Waterloo_Surbiton`). Click **Run**, and **Run simulation**. When the run has ended, click **Set delay baseline** in the dock **Run Results**. The line under **Delay comparison** names the baseline.
4. Select the scenario with the incident in the list **Scenarios**. This keeps the baseline and discards the results. Run it.
5. Click **Compare delays**. The window **Delay analysis** opens on the tab **Against baseline**.
6. When both runs have passengers, click **Compare passengers**. The window **Passenger comparison** shows the passenger figures of the baseline and of this run with their difference, and under **Origin-destination pairs that changed most** up to 20 pairs that changed, ranked by the change in passenger-hours lost and then by the change in journeys not reached. When no pair changed, the table says so. **CSV...** saves `passenger_comparison.csv`.

The tooltip of a disabled button says why it is disabled. **Set delay baseline** needs a completed run whose scenario has no incident and no entrance delay, and in which no measure changed a train. **Compare delays** needs a baseline and a completed run with at least one incident, entrance delay, measure or timetable switch, or with a scenario that sets another [signalling level or safety margin](scenarios.md#signalling-of-a-scenario). **Compare passengers** needs a baseline and a completed run that both have passengers, whether or not the run has incidents. The tab lists every reason when the baseline does not fit the run: the runs need different scenarios and the same case revision, base time, duration, timestep and occurrences. [How delays are calculated](delay-analysis.md#delay-comparison-against-a-baseline) has the rules. [Scenario library and student loop](scenarios.md) describes the library. **Import...** and **Export...** in the dock move a single scenario between cases.

## Change the application settings

**Edit > Settings...** opens the window **Settings**. On macOS the entry is in the **EGTRAIN** menu (Command+,). The window holds the settings that apply to every case:

- **General**: the recent cases that **File > Recent Cases** and **Open a Case** offer, and **Clear Recent Cases**.
- **Display**: **Show passengers**, the same switch as **View > Passengers**, **Show advanced details**, the same as **View > Advanced Details**, and **Station marks**, the look of the stations on the canvas and in the map key: **Map pin**, a pin that stands on the station, or **Ring and bar**, **Class marks** or **Plain dot**, which sit on the station. Plain dot tells the station classes apart by size only.
- **Updates and privacy**: **Automatically check for updates**, the same as the Help entry, and the two choices of **Help > Privacy & diagnostics...**. A build that collects nothing shows them disabled.

**OK** saves the changes, and the menu entries, the canvas and the map key show them at once. **Restore Defaults** clears the recent cases, turns every switch off and sets **Station marks** to **Map pin**; EGTRAIN then asks about automatic update checks again at the next start. It too takes effect with **OK**. The settings of the open case, such as its base time and duration, are in **Case Settings**.

## If EGTRAIN closes unexpectedly

When EGTRAIN crashes, it saves a short crash note with the version, the cause and, on macOS and Linux, where in the program it stopped. The system may show its own crash message as well. At the next start EGTRAIN says that it closed unexpectedly and where the note is: in **Recover Unsaved Work** when it has unsaved edits to offer, otherwise in the notice **EGTRAIN Closed Unexpectedly**, whose **Show Crash Note** opens the note. Each note is reported once. Attach it when you report the problem; EGTRAIN does not send it anywhere.

| System | Crash notes folder |
| --- | --- |
| macOS | `~/Library/Application Support/EGTRAIN/EGTRAIN/Crashes` |
| Windows | `%LOCALAPPDATA%\EGTRAIN\EGTRAIN\Crashes` |
| Linux | `~/.local/share/EGTRAIN/EGTRAIN/Crashes` |

EGTRAIN keeps the 10 newest notes that it has reported.

## Why a command is disabled

| Command | It is disabled when | What to do |
| --- | --- | --- |
| **Run** (toolbar), **Simulation > Run** | No case is open, a run is active, or validation reports an error | Read the first error in **View > Case Validation** ([fix validation errors](#fix-validation-errors)) or wait for the run |
| **Pause**, **Stop** | No run is active, or the run is already stopping | Start a run, or wait for the run to stop |
| **File > Save**, **Save As...** | No case is open | Open or create a case. A normal start always has one open |
| **Simulation > Set Output Folder...** | A run is active | Wait for the run to end. The folder applies from the next run |
| The contents of the editors **Infrastructure**, **Services**, **Timetable Generation**, **Traffic Management**, **Scenarios** and **Passengers**, and the signalling system, the signalling areas and the routes in **Signalling** (the menu **Editors** still opens them) | A run uses the case | Stop the run or wait. **Case Settings**, **Rolling Stock Units**, **Compositions** and the group **Virtual coupling** of **Signalling** stay usable during a run, and an edit there discards the results of that run |
| **Edit > Undo**, **Edit > Redo** | A run uses the case, or there is nothing to undo or redo | Stop the run or wait |
| **Reverse Track**, **Set X from Distance**, **Add Station...**, **Choose Nodes...** in **Infrastructure** | No row is selected, or a run uses the case | Select a row of the table, or stop the run or wait |
| **Diagrams** entries, **Open result view...**, **Export CSV...**, **Export PNG...** in **Run Results** | No run has reached its end since the last edit | Run again. A stopped run, an edit, a new case and another scenario all discard results |
| **Set delay baseline** | There is no completed run, its scenario has an incident or an entrance delay, or a measure changed a train | [Compare a scenario with a baseline](#compare-a-scenario-with-a-baseline) |
| **Compare delays** | There is no baseline, or the completed run has no incident, entrance delay, measure or timetable switch and its scenario has the same signalling as the baseline | Same |
| **Compare passengers** | There is no baseline, or the baseline or the completed run has no passengers | Set the baseline from a run with passengers |
| **Export passenger CSV...** in **Run Results** | The completed run has no passengers | Run a case with passengers |
| **Save measures to scenario** | There is no completed run | Run the scenario and cancel a train by hand |
| **Cancel service...**, **Short turn at...** | No run is active, the replay shows, or the train has left the network or runs no service | Take the measure during the run, or add a measure on the tab **Measures** |
| **Follow** | No run has started since the last edit or switch of scenario, or the case has no services | Run the case and choose a train |

When **Run** is enabled but a message refuses the run, it names the problem, for example `Select at least one occurrence on the Run occurrences tab of Services.` On Windows and Linux the message is titled **Cannot Run Case**. In the tab **Run occurrences** of **Services**, tick **Run** for at least one occurrence.
