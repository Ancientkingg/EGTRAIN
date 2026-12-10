# Tutorial: the smallest useful case

This tutorial builds a complete case from nothing with the editors of EGTRAIN, runs it, saves it as a folder and as a case file, and opens it again. The case has one track of 2 km, a station at each end and one train that runs from one station to the other.

You need EGTRAIN running, and you should have done [Getting started](getting-started.md) once. To change a case that already exists, see [Tutorial: modify a bundled case](tutorial-modify-a-case.md). The words case, case folder, case file and validation are in the [glossary](glossary.md).

## What the editors do not do

The editors are tables, lists and dialogs. They are not a drawing tool: there is no drag-and-drop track drawing, route painting or automatic signal placement. Numbers are typed into cells. For anything larger than this tutorial, or for many similar rows, the supported route is JSON: save the case as a folder, edit the files, and validate them with `scene_tool` ([editing examples](scene-schema.md#editing-examples), [command-line tools](command-line.md#scene_tool)). The window has no JSON text editor.

## What you build

| Part | Value |
| --- | --- |
| Track | one, with 3 nodes at 0, 1 and 2 km, 2 arcs and 2 blocks of 1 km |
| Stations | two, each with one platform at an end node |
| Signalling | one signalling area of the whole track, system `0 ATB fixed block` |
| Route | the 2 blocks in order |
| Rolling stock | one unit and one composition that holds it |
| Service | one, with 2 stops: departure at 120 s from the first station, arrival at 250 s at the second |

Every row below keeps the identifier that the editor proposes (`track`, `node`, `node_2`, and so on). An identifier is only a name, but it must be unique, and the names in this tutorial are the ones you will see in the lists.

## 1. Create the case

1. Choose **File > New Case...** (Ctrl+N). The docks **Case Settings** and **Infrastructure** open as tabs on the right, with **Infrastructure** in front. If you have unsaved changes, EGTRAIN asks first.
2. Click the tab **Case Settings** and replace **Name** (`Untitled case`) with `Minimal line` and press Enter. Leave **Base time** at `08:00:00` and **Duration (s)** at 3600.

A new case holds one scenario, `baseline`, and nothing else. **Run** stays disabled while validation reports errors for the railway data that is still missing, such as "Add a track to run this case". The status bar counts them after "Cannot run:", and the title bar shows the mark for unsaved changes.

## 2. Infrastructure, in dependency order

Steps 1 to 6 happen in the dock **Infrastructure**; click its tab. The list above the table chooses it. **Add** and **Delete** are under the table. **Add** appends a row with proposed values, and a cell is edited by clicking it, typing and pressing Enter. The cell **Track ID** of a node and the cells **From node** and **To node** of an arc or a connection open a list of the tracks or nodes, in which you can also type. A cell that holds yes or no, such as **Has corridor**, is a check box that a click changes. While a table is empty, a line of text above it says what to add first, for example "No nodes yet. Add a track first, then add nodes on it." Each table refers to the ones before it, so build in this order. A row that other rows refer to cannot be deleted while they do.

1. **Tracks.** Choose **Add**. The track is `track`.
2. **Nodes.** Choose **Add** three times. The nodes `node`, `node_2` and `node_3` go on the first track, at **X (km)** 0, 1 and 2 and **Y (km)** 0. The proposed positions are the ones you want.

   ![The dock Infrastructure on Nodes of the new case Minimal line, listing node, node_2 and node_3 on track at X 0, 1 and 2 km and Y 0, with no station yet and node_3 selected; the line under the table reads node_3: node on track at 2.000 km, and the buttons Add, Delete and Add Station... follow. Under the case name, the dock Case and Layers reads Track must have at least one arc, and its map key has the row Selected item. The canvas draws the track with its three nodes and a violet ring around node_3, and the status bar reads No trains to follow and Cannot run: 9 errors.](../images/tutorial-minimal-nodes.png)
3. **Arcs.** Choose **Add** twice. The arcs `arc` (from `node` to `node_2`) and `arc_2` (from `node_2` to `node_3`) join the nodes in order. They get a **Curvature radius (m)** of 0, a **Gradient (rise/length)** of 0 and a **Speed limit (m/s)** of 20, which you keep.
4. **Blocks.** The blocks have a filter above the table that names a track; choose `track`. Choose **Add** twice. The blocks `block` and `block_2` are 1 km long each, so together they cover the 2 km of the track.
5. **Stations.** Choose **Add** twice. The stations are `station` and `station_2`, and each is named after its identifier.
6. **Platforms.** Choose **Add** twice. Both platforms (`platform` and `platform_2`) start at the first station. In the second row, set **Station ID** to `station_2`. Then set the nodes: select the first row, choose **Choose Nodes...**, check `node` in **Platform Nodes** and click **OK**; do the same for the second row with `node_3`, so that each platform is at the end node of the track. Leave **Length (m)** and **Width (m)** at their proposed values.

   ![The dock Infrastructure on Platforms: platform at node in station and platform_2 at node_3 in station_2, each with Length (m) 100 and Width (m) 2.5, platform_2 selected; the line under the table reads platform_2: node node_3 at 2.000 km, and the buttons Add, Delete and Choose Nodes... follow. Under the case name, the dock Case and Layers reads Add a route to run this case, and its map key has the row Selected item. The canvas marks node_3 with a violet ring and its platform bar with a violet outline, and the status bar reads Cannot run: 3 errors.](../images/tutorial-minimal-platforms.png)
7. **Signalling area.** Choose **Editors > Signalling**. The dock opens on its tab **Signalling System**, where **Signalling system of the network** reads **Mixed** because no section has a system yet, and the table of signalling areas below it is empty. Choose **Add** under the table. The area `signalling-area` covers **Start km** 0 to **End km** 2 and applies to **(all tracks)**. In the column **Signalling system**, choose `0 ATB fixed block`. An area without a system is an error. **Signalling system of the network** now reads `0 ATB fixed block`, since the one area covers every section. Choosing `0 ATB fixed block` in that list instead of adding the area does the same in one step, with an area named `network`. Without any area the case still runs, and validation only warns that the sections run without signalling. What the level means is in [Signalling levels](signalling-levels.md), and it is the level that the bundled Paimpol case uses.
8. **Routes.** Click the tab **Routes** of the same dock and choose **Add**. The route is `route`, and it is selected. Below the table, choose `track 0.000 to 1.000 km` in **Section catalog** and choose **Add Section**; then choose `track 1.000 to 2.000 km` and **Add Section** again. Each entry names a section by its track and the kilometres of its ends; its tooltip gives the section ID, such as `@block@`. The list of sections shows both in this order. Leave **Has corridor** and **Reversed** as they are.

The tables **Connections** (joins between two nodes), **Signals**, **Block dependencies**, **Single-track restrictions** and **Station boundaries** stay empty. A single track needs none of them, and the bundled Paimpol case has no signals either. The canvas still draws a pair of signal heads where `block_2` starts, as the picture of step 6 shows: it marks the boundaries between the blocks of a track, whatever the table **Signals** holds.

## 3. A rolling stock unit

A run needs physical values and a traction curve. This tutorial does not make up railway data: it copies the placeholder unit `SLT_Sprinter` of the case `Assignment_Gvc_Gdg_Ut`, the stock that its [own documentation](assignment-workflow.md) calls a placeholder. Treat it as a stand-in, not as data of a real train.

Open **Editors > Rolling Stock Units** and choose **Add from Library...**. Under the heading `Assignment_Gvc_Gdg_Ut`, select `SLT_Sprinter` (130 km/h, 70 m, 2 traction rows). Clear **Also add a composition with only this unit**, because section 4 makes the composition, and choose **Add**. The unit `SLT_Sprinter` is added and selected. Set its **ID** to `new_train_unit` and press Enter, so that the unit has the name that the next sections use.

The copy holds the values below. To enter them yourself instead, choose **Add Unit**, which adds the unit `new_train_unit`. On the tab **Physical**, enter these values, pressing Enter after each:

| Field | Value |
| --- | --- |
| Traction-unit mass (kg) | 151000 |
| Wagon mass (kg) | 0 |
| Wagon count | 0 |
| Maximum speed (m/s) | 36.111111111111 |
| Maximum deceleration (m/s²) | 0.75 |
| Frontal area (m²) | 1.45 |
| Resistance coefficient | 0.004 |
| Jerk (m/s³) | 0.75 |
| Length (m) | 70 |

On the tab **Traction**, the copy holds these rows. To enter them yourself, choose **Add Row** twice and fill the columns **Lower speed (m/s)**, **Upper speed (m/s)**, **C0**, **C1** and **C2**: click a cell, type the number and press Enter. The force in N at speed v is C0 + C1 v + C2 v².

| Row | Lower speed | Upper speed | C0 | C1 | C2 |
| --- | --- | --- | --- | --- | --- |
| 1 | 0 | 8.611111111111 | 209000 | 0 | 0 |
| 2 | 8.611111111111 | 36.111111111111 | 324607.2915 | -17671.4923 | 292.9005 |

A field or cell that you are not editing can show a number rounded, for example `36.1111`; the full value is kept, and it shows when you click the field or double-click the cell. The speed intervals must not overlap and must run in order. The copy keeps the source references of the case, `/TrainData/SLT_Sprinter.txt` and `/TrainData/T_SLT_Sprinter.txt`, which say where its values came from. They are optional and stay empty for a unit that you enter yourself, and the links to files stay empty in both ways.

## 4. A composition

Open **Editors > Compositions** and choose **Add Composition**. The composition is `new_composition`. Choose **Add Unit** under **Rolling stock units (in order)**, choose `new_train_unit` in the dialog **Add Rolling Stock Unit**, and confirm. The list holds the unit.

## 5. A service with two stops

1. Open **Editors > Services** and choose **Add Service**. The service is `new_service`. On the tab **Service**, set **Composition** to `new_composition` and **Route** to `route`. Leave the other fields as they are. A service without an **Entry time (s)** starts at its first stop and leaves it at the planned departure.
2. Open the tab **Timetable** and choose **Add Stop**. In the dialog **Add Timetable Stop**, leave **Insert position** as proposed, and check that **Station** is `station` and **Compatible platform** is `platform`. Tick **Planned departure** and enter `120`. Leave **Planned arrival** unticked and **Minimum dwell (s)** at 0, and choose **OK**. A blank planned time means that there is none, and the first stop has no arrival.
3. Choose **Add Stop** again. Leave **Insert position** at the proposed place after stop 1, and set **Station** to `station_2` and **Compatible platform** to `platform_2`. Tick **Planned arrival** and enter `250`. Leave the departure unticked, because the train ends its service here, and choose **OK**.

   ![The dock Services on the first of its four tabs Services, Timetable variants, Rolling stock connections and Transfer connections, and on the tab Timetable for new_service, with Planned time display Elapsed offsets (s): station on platform with Minimum dwell (s) 0 and departure 120, and station_2 on platform_2 (cut short to platform...) with Minimum dwell (s) 0 and arrival 250, in Seconds after 08:00:00. Run is enabled, and the dock Case and Layers shows no error.](../images/tutorial-minimal-service.png)

The planned times are seconds after the base time of the case, 08:00:00 (**Planned time display** is **Elapsed offsets (s)**). The table shows both stops in order. **Cancel** in the dialog leaves the table unchanged.

## 6. Validate

Choose **View > Case Validation** (Ctrl+Shift+V). The table is empty: the case has no error, warning or information. The dock **Case and Layers** shows no error under the name of the case, and **Run** is enabled. If an error is left, its message names the part to fix, and the status bar counts the errors after "Cannot run:" while the case is incomplete. Follow the message, usually a missing reference such as a route without sections or a service without a composition.

## 7. Run

Choose **Run**, check the dialog **Run simulation** (**Trains** 1, and no **Incidents** row) and choose its button **Run simulation**. The train leaves `station` and stops at `station_2`. When the status bar reads "Simulation complete", the dock **Run Results** lists the train. In **Open result view... > Timetable**, the arrival at `station_2` should be 8 seconds early: a run of the saved folder without a window, as in section 10, put the arrival at 242 s after the base time in `TrainTrajectories/TimetablePoints.txt` of the output folder, and the plan says 250 s. The number was not read from the window. The row of `station` has no arrival to compare: it has no planned arrival, and the train begins its route there ([how delays are calculated](delay-analysis.md)).

## 8. Save as a folder and as a case file

1. Choose **File > Save As...** and click **Case Folder...**. In the dialog **Save Case As Folder**, make or choose an empty folder `minimal-line` and confirm. The folder holds `scene.json`, `infrastructure.json`, `stations.json`, `signalling.json`, `rolling_stock.json`, `services.json` and `scenarios.json` ([files of a case](scene-schema.md#version-and-files)).
2. Choose **File > Save As...** again and click **Case File...**. In the dialog **Save Case As**, name the file `minimal-line.egscene` and save it. Type the extension too: the folder `minimal-line` of step 1 has the same name without it, and the dialog can open that folder instead of saving. After this, **File > Save** writes to this case file.

Both are now listed under **File > Recent Cases**.

## 9. Reopen and confirm

1. Choose **File > Open Case...**, then **Other ways to open... > Open Case Folder...** in **Open a Case**, choose the folder `minimal-line`, and check the Infrastructure, Services and Rolling Stock Units against the sections above. The title bar reads `EGTRAIN - Minimal line`.
2. Choose **File > Recent Cases** and the entry `minimal-line` for the case file (the folder is listed as `Minimal line`). The case is the same, and **Run** completes with the same arrival.

## 10. Check the saved case outside the window

`scene_tool` reads the folder and the case file ([command-line tools](command-line.md#scene_tool)). The programs are not on the search path. Use their full paths. In the macOS app they are `/Applications/QEGTRAIN.app/Contents/MacOS/scene_tool` and `/Applications/QEGTRAIN.app/Contents/MacOS/QEGTRAIN`. In the Windows installation or the unzipped portable folder they are `scene_tool.exe` and `QEGTRAIN.exe` next to each other. With the macOS app and the folder and the case file in the current folder:

```bash
APP=/Applications/QEGTRAIN.app/Contents/MacOS
"$APP/scene_tool" validate --runnable minimal-line
"$APP/scene_tool" validate --runnable minimal-line.egscene
"$APP/QEGTRAIN" --scene minimal-line.egscene -g 0
```

The two `validate` commands print nothing for a case without diagnostics and exit with 0. The last command runs the case without a window and ends with the line `End of Simulation`; its [output files](run-output.md) are in the folder `Minimal line` of the output folder.

## Limits and the JSON route

- The tutorial case uses no connections, signals, dependencies, restrictions or station boundaries. They are edited in the same dock, and their columns are listed in [editing examples](scene-schema.md#editing-examples).
- A platform length and width that you do not enter are the defaults of the application (100 m and 2.5 m).
- The case has no passengers. The dock **Passengers** and the import of the DAS and RouteChoice files are described in [Editing and validating a case](editing-a-case.md#records-scenarios-and-passengers).
- The unit is a placeholder. For real rolling stock, enter its values, or link a parameter file and a traction file with the buttons on the two tabs. A link lasts for the session; the values that it applies are saved in `rolling_stock.json` ([main window](main-window.md#review-what-loaded)).
- The same case as JSON is the folder you saved in step 8. Changing a value there and running `scene_tool validate --runnable` is the way to check a bulk edit before you open it.
- The creator acceptance smoke test, `tools/e2e/creator_acceptance_smoke.sh`, builds a larger case through the same controls and runs it, which is the automated proof of this path.

## If something does not work

- **Add** is disabled in Blocks, and the text above the table reads "No blocks yet. Add a track first, then add blocks on it.": add a track first. With a track, the filter above the table names it and **Add** works.
- **Add** in Platforms leaves the table as it is and the status bar reads "Add a station before adding a platform": add the stations first.
- **Add Stop** shows the message "No Reachable Stop: No station on the route is left to stop at. Check the route and the stop order.": the route has no sections, or the platform nodes are not on the route. Check the tables Routes and Platforms.
- A refused edit says "IDs must be unique and not empty": choose another name.
- **Run** is disabled: the dock **Case and Layers** names the first error, and the dock **Case Validation** lists all of them.
