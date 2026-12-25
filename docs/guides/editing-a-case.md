# Editing and validating a case

This page describes the editors of a case and the rules for editing and validating it. For a first edit, follow [Tutorial: modify a bundled case](tutorial-modify-a-case.md).

The menu **Editors** opens each editor as a dock, in this order: **Case Settings**, **Infrastructure**, **Rolling Stock Units**, **Compositions**, **Signalling**, **Services**, **Timetable Generation**, **Traffic Management**, **Scenarios** and **Passengers**. **Case Settings** holds the name, the description, the base time and the duration of the case ([case settings](glossary.md#case-settings)); each other setting of the case is in the editor of what it acts on.

## Infrastructure

The dock **Infrastructure** has a list above the table that chooses it: tracks, nodes, arcs, blocks, connections, stations, platforms, signals and the other records. The signalling areas and the routes are in the dock **Signalling** ([Signalling](#signalling)). **Add** and **Delete** are under the table. Tracks, nodes and platforms have task buttons as well, described in [Tasks of tracks, nodes and platforms](#tasks-of-tracks-nodes-and-platforms). In the table of blocks, a track filter above the table chooses the track that **Add** appends to, and **Insert**, **Move Up** and **Move Down** follow **Delete**. While the table is empty, a line above it says what to add first, and **Add** stays off in Blocks until the case has a track. While a run uses the case, the table, **Add** and **Delete** are off, and the tooltip of **Delete** reads "Stop the run to edit." **Delete** is off until a row is selected. **Delete** deletes the row at once and names it in the status bar, such as `Deleted node 'node_3'. Undo restores it.`; **Edit > Undo** brings it back. A row that other rows refer to is refused with a message titled after the kind of row, such as Cannot Delete Track, which lists the first ten of them and counts the rest. The tables are built in dependency order in the [tutorial for the smallest useful case](tutorial-minimal-scene.md).

**Filter rows**, above the table, shows only the rows that hold every word you type, each in one of their cells, in any case. The line beside it counts the rows, such as "399 nodes", or "12 of 399 nodes" while a filter hides some. The filter stays when you choose another kind. Nodes, arcs, connections and platforms also have a track filter at the start of that line: it shows the nodes and the arcs on the track, the connections with an end on it and the platforms with a node on it. Blocks keep their own track filter. **Add** and **Insert** clear the filters, so that the new row shows, and **Move Up** and **Move Down** are off while a filter hides rows.

Nodes and platforms have a column **Station** with the name of the station that the node or platform belongs to, the station that **Details** names for a node; it is not edited there. The track of a node, the two nodes of an arc and the two nodes of a connection are chosen in a list that you can also type in. Typing shows the entries that contain the text, in any case. An arc lists the nodes of its track with their kilometres, and a connection lists every node with its track. An id that the case does not have is refused with a message that names it, such as "Node 'n9' does not exist", and an empty one with "Choose a node" or "Choose a track". The **Nodes** cell of a platform lists its node ids and is not typed in: **Choose Nodes...** or a double-click on the cell opens **Platform Nodes**, a list of the nodes of the case to check, with a filter field. A node of another platform or station shows that name and cannot be checked, and a node id that the case no longer has is listed as missing so that you can remove it. The flags (**Has position** of a station, **Has corridor** and **Reversed** of a route, **Has speed limit** of a connection and **Direction** of a station boundary) are check boxes: a click changes the flag, as one step for **Undo**.

The table of tracks places each track on the map with **Layout region**, **Level**, **Shown on map** and **Double switch**, the track rows of `views.json` ([scene schema](scene-schema.md#viewsjson-and-runtime-metadata)). **Layout region** offers **None** and the regions of the station layout that can place a track, each named by its number and its first four stations by position, such as `0: Ut, Uto, Bhv, Dld...` in Netherlands. A region can place a track when its stations lie at two different places along the tracks, so a region with one station is not offered, and typing its number is refused; a track that already has such a region keeps it in its list. A track in a region is drawn along the stations of that region. A track with **None** has no layout: the map draws it next to a track it connects to, or below the network when it connects to none, and its other three cells cannot be edited. **None** is refused for a track that is hidden or a double switch, because the map would then draw it whole next to the network: clear **Double switch** and tick **Shown on map** first. **Level** takes a whole number and draws the track above (higher numbers) or below the other tracks of its region. Clearing **Shown on map** leaves the track off the map; runs still use it. **Double switch** draws only the middle of the track, without its first and last arc. A case without a station layout offers only **None**, and the tooltip of the cell says why. Each change is one step for **Undo**.

The table of stations has the columns **Minimum dwell (s)**, **Dwell reason** and **Dwell exceptions** after **Position km**. **Minimum dwell (s)** is the least time that a train stands at every call at the station, for example for a crew change: a whole number of seconds from 0 to 86400, or empty for no minimum. **Dwell reason** says why, such as `crew change`, and may not hold a tab or a line break; the tooltips of the timetable show it with the minimum. **Dwell exceptions** lists, separated by commas, the services whose calls at the station keep their own dwell. A call lasts the longest of the dwell of its stop, the minimum of the station and the time that its passengers need ([the dwell model](dwell-model.md)). A train that passes the station is not affected, and the planned times stay as they are: when a planned stop is shorter than the minimum, validation warns that the train leaves late there. Renaming a service rewrites the exceptions, and a service that a station lists cannot be deleted. **Has area**, **Area start km** and **Area end km** set the stretch of track, in km of chainage, whose blocks give the headways of the station in the `Processes.csv` of a run ([run output](run-output.md)). Without an area a station uses its stop blocks extended out to its outer switches along each train's route. The area changes only that file, not the run.

While the dock **Infrastructure**, or the tab **Signalling System** or **Routes** of the dock **Signalling**, is in view, the canvas marks the selected row of its table in violet, under the tracks, and a line under the table says what it marks, such as "route2: 124 sections on B3, B0, B4, B5 and B2" or "Gourland.platform.1: node B0.node.41 at 2.520 km". A track is marked along its whole length, an arc or a connection along the line between its ends, and a block along its section. A node, a station mark, the platform nodes of a station, the nodes of a platform and the heads or marker boards of a signal get a ring, and the bar of a platform an outline. A signal of a section at level 3 or 4, where the canvas draws none, is marked along its section. A signalling area is marked over its kilometres, and a single-track restriction, a station boundary and a block dependency over the sections they name. A route is marked over all its sections and connections, with a disc at its start and an arrowhead at its end when its direction is known, and the section chosen under **Route sections** is drawn over it in light amber. Choosing another row moves only the mark: the canvas keeps its zoom and position, and centres on the new mark only when none of it is in view. An edit draws the canvas again. Closing the dock, or bringing another editor to the front of its tabs, hides the mark. It comes back for the same row when the dock is shown again, and the canvas keeps its zoom and position. When both docks are in view, the table that came into view last marks its row.

To find the row of something on the canvas, click it. A click on a node, a station, a track line, a connection, a signal head or a marker board selects its row, and the list above the table switches to its kind. A track line selects its arc, or its track where no arc joins the two nodes. A station node selects its platform under Platforms. A signal head or a marker board selects the block of its section under Blocks, and the track filter shows the track of that block. A filter that hides the row is cleared. The canvas keeps its zoom and position, and **Details** still shows the item. **Edit in Infrastructure** in the menu of the item does the same and brings the dock to the front. While a run or its results are on the canvas, a click only shows the item in **Details**.

### Tasks of tracks, nodes and platforms

These buttons are under the table of their kind. Each works on the selected row and makes one step of **Edit > Undo**. They are off while no row is selected or a run uses the case.

- **Reverse Track** turns the selected track around: it swaps the From node and the To node of every arc of the track, changes the sign of their gradients and reverses the order of its blocks. The nodes, their X and the ids and lengths of the blocks stay as they are. Use it when every arc of a track runs against its X, which Case Validation reports with `X goes down from ...`. When routes run over the track, the box **Track Reversed** lists them, the first ten and a count of the rest, for you to check. The status bar reads `Reversed track '<track>'. Undo restores it.` A track that is not one line of arcs is refused with `Track '<track>' is not one line of arcs. Case Validation names what to fix.`
- **Set X from Distance** reads the X and Y of the nodes of the selected track as map coordinates in km, sets X to the distance along the arcs from the first node, which gets 0, and sets Y to 0 ([bring in track geometry from GIS](how-to.md#bring-in-track-geometry-from-gis)). When blocks or station positions may no longer fit, the box **X Set from Distance** gives the new length of the track and the sum of its blocks, such as `Track 'B0' is now 12.400 km long; its blocks add up to 12.000 km.`, lists the blocks and the stations to check, and says that Case Validation lists the references that the new X values break. The status bar reads `Set X of <n> nodes of track '<track>' from the distance along its arcs. Undo restores them.` A node without a number in X or Y stops it (`Node '<node>' has no number in X or Y. Set it first.`), and a track whose X already is that distance is left as it is.
- **Add Station...** asks for the name of a new station at the selected node (`Name of the new station at node <node>:`) and adds the station with one platform at that node. The station keeps the name as typed; its id is the name with each run of spaces replaced by one `_`, so `Den Haag Centraal` gets the id `Den_Haag_Centraal`, and the platform is `<id>.platform.1`. The status bar reads `Added station '<name>' at node '<node>'. Undo removes it.` It refuses a node that already belongs to a station, an empty name, a name with a tab or a line break, and a name whose id or name another station has.
- **Choose Nodes...** opens **Platform Nodes** for the selected platform, as a double-click on its **Nodes** cell does. Nodes on the tracks of the platform come first. **OK** sets the checked nodes as the nodes of the platform.

## Signalling

The dock **Signalling** (**Editors > Signalling**) holds the signalling of the network: the signalling system, the signalling areas, the settings of levels 3 and 4 and the routes. It has two tabs, **Signalling System** and **Routes**. [Signalling levels](signalling-levels.md) says what each level does.

The tab **Signalling System** starts with **Signalling system of the network**, a list of the six levels from `0 ATB fixed block` to `5 BACC track circuits`; the tooltip of each entry says what the level does. The list shows a level when every signalling area has that level and every section lies in an area. Otherwise it shows **Mixed**, with the line "The sections have different systems, or some have none. The signalling areas below set the system of each stretch.", and **Mixed** itself cannot be chosen. In a case without blocks the list is empty and off. Choosing a level gives the whole network that level, as one step of **Edit > Undo**, and the network view shows the [signals](signalling-levels.md#signals-on-the-network-view) of that level at once:

- A case with one area for all tracks that covers every section keeps that area and gives it the new level.
- A case without areas gets one area `network` for all tracks, from the lowest to the highest kilometre of the sections.
- A case with other areas asks first whether to replace them by one area for the whole network. **Replace** does so; Cancel keeps the areas, and the list shows what it showed before.

A line under the list names the selected scenario when that sets a level or a safety margin of its own, and while it sets a level, the view keeps the signals of that level ([Signalling of a scenario](scenarios.md#signalling-of-a-scenario)).

Below the list is the table of signalling areas, with the columns **ID**, **Start km**, **End km**, **Signalling system** and **Track**. It works as the tables of the dock **Infrastructure** do. **Add** adds an area `signalling-area` over the blocks of the whole network, for all tracks and without a system: choose one in **Signalling system**, since an area without a system is an error. **Track** offers **(all tracks)** and each track with the kilometres of its blocks. [How an area gives sections their level](signalling-levels.md#how-an-area-gives-sections-their-level) gives the rules for areas that overlap or cut a section.

The group **Virtual coupling** at the bottom of the tab holds the settings of levels 3 and 4, under the line "These settings apply at levels 3 and 4.": **Coupling distance (m)**, **Speed tolerance (m/s)**, **Authority margin, levels 3 and 4 (m)**, **Safety margin** (**Fixed**, **Time gap**, **Relative braking** or **Dynamic (risk factors)**) with the settings of these kinds, and **Services that couple**. **Time gap (s)** belongs to **Time gap**, **Delay (s)** to **Relative braking**, and **Communication delay (s)**, **Control delay (s)**, **Odometer error (m)**, **Odometer error (share of distance)** and **GNSS error (m)** to **Dynamic (risk factors)**. The fields of a kind are on while the case or one of its scenarios uses that kind. [Level 3](signalling-levels.md#level-3-3-etcs-level-3-moving-block) and [level 4](signalling-levels.md#level-4-4-virtual-coupling) explain each of them.

**Dynamic (risk factors)** also uses two values of the train, at the bottom of the tab **Physical** of the dock **Rolling Stock Units**: **Emergency deceleration (m/s²)** and **Control delay (s)**. Their lowest value reads **Default**, which means the unit sets none: its emergency deceleration is then 1.2 m/s², or its maximum deceleration when that is higher, and its control delay is that of the case. A train of several units takes the lowest emergency deceleration and the longest control delay of them. An emergency deceleration below the maximum deceleration is an error in Case Validation.

![The dock Signalling of Paimpol on its tab Signalling System. Signalling system of the network reads 0 ATB fixed block. The table of signalling areas, headed 1 signalling area, has one row: network-fixed-block from Start km 0 to End km 38, with Signalling system 0 ATB fixed block and Track (all tracks), and Add and a dimmed Delete below it. Under the line These settings apply at levels 3 and 4., the group Virtual coupling starts with Coupling distance (m) 30, Speed tolerance (m/s) 0.278, Authority margin, levels 3 and 4 (m) 50, Safety margin Fixed and a dimmed Time gap (s) 1.](../images/editing-a-case-signalling.png)

The tab **Routes** holds the table of routes, with the columns **ID**, **Sections**, **Has corridor**, **Corridor** and **Reversed**. Under **Route sections**, the sections of the selected route are listed in order. Choose a section in **Section catalog** and click **Add Section** to add it at the end, and use **Remove**, **Move Up** and **Move Down** on the selected one. Each entry names a section by its track and the kilometres of its ends, such as `B0 0.000 to 0.230 km`, and its tooltip gives the section ID ([ids and labels](glossary.md#ids-and-labels)).

![The dock Signalling of Paimpol on its tab Routes. The table, headed 15 routes, is scrolled to its end, where route14 with 36 sections is selected, and the line below it reads route14: 36 sections on B4 and B0. Under Route sections, Section catalog reads B0 0.000 to 0.230 km beside Add Section, and the list of sections starts with B4 10.135 to 10.347, B0 10.357 to 10.510 km, then B4 9.975 to 10.135 km (legacy: 2-B4). The view, at Zoom 2.6x, marks the route in violet from the loop at Tregonneau_Squiffiec back to Guingamp, and the map key has the row Selected item.](../images/editing-a-case-routes.png)

While the tab **Signalling System** or **Routes** is in view, the canvas marks the selected area or route, as described under [Infrastructure](#infrastructure). A row of **Case Validation** about a signalling area or a route brings the dock to the front, on the tab of that row, with the row selected and marked on the canvas. While a run uses the case, the list **Signalling system of the network**, the signalling areas and the routes are off. The group **Virtual coupling** stays open, but an edit there discards the results of that run.

## Services

The dock **Services** has four tabs, **Services**, **Timetable variants**, **Rolling stock connections** and **Transfer connections**. On **Services**, a list of services is above three tabs: **Service** for the fields of the selected service, **Timetable** for its stops and the display of planned times, and **Run occurrences** for the occurrences a run includes. **Timetable variants** holds the [timetable variants](#timetable-variants) of the case, **Rolling stock connections** the [rolling stock connections](#rolling-stock-connections) between services, and **Transfer connections** the [transfer connections](#transfer-connections) for which a train waits. Under **Rolling stock**, the tab **Service** says what the train of the selected service continues as, is formed from, decouples into or couples with, with the station and the minimum time, such as `Continues as IC101 at B (420 s)` or `Decouples into SB, SC at B (180 s)`, or `Runs on its own`. The box **Standby: runs only as the return of a short turn**, below **Timetable**, makes the service a [standby service](scenarios.md#standby-return-services): its trains run only when a short turn continues as them, and the return service list of a short turn on the tab **Measures** of the dock **Scenarios** marks it "(standby)".

In Services, Category offers Intercity, Regional, High speed/international,
Freight, Metro/urban, Suburban and No category. Unknown imported values remain
visible until you choose a replacement. This label does not change train
performance, composition or stops. It survives duplication and case folder and case file
saves, but not legacy export.

Colour, directly below Category, sets the colour of the
service's trains. Choose... opens a colour dialog; Default removes the colour.
Without a colour, every train is drawn in the default yellow. The colour applies
to every occurrence of the service (201-1, 201-2, ...) on the canvas and in
replay, and the Map Key lists it with the service id. The colour applies from
the next run. Choosing it after a run discards the results of that run, so its
trains leave the canvas and the Map Key until the next run. In the result windows of
a run, the lines of those trains in the speed, time, distance and tractive
effort diagrams, the delay diagram, the timetable graph and the train-path
graph take the colour instead of a colour of the palette, with their line
widths and dash patterns unchanged, and the Trains list of the window shows it
as the line of each train; the timetable table shows it as a swatch in its train
filter. Trains without a colour take the colours of the palette. Where a window
has too many trains to give each train or service a colour, the trains are grey
and only the selected train takes its colour. The blocking-time charts give the
colour to the lines and the outlines of the blocking times of the train; critical
blocks and conflicts keep their own colours. A stored value that is not
a `#RRGGBB` colour is shown as "Invalid: " followed by the text and is kept until
you choose a colour or press Default; trains of that service use the default
yellow. Changing the colour counts as a case edit, so it discards the run
results and replay like any other service edit. It survives duplication and
case folder and case file saves, but not legacy export.

The route chooser shows endpoints and direction. Its tooltip lists stations
passed by the route, not stopping calls, which are on the tab **Timetable**
([timetable stops](#timetable-stops)). Moving stops or changing routes can leave
invalid assignments: the editor keeps them for repair and explains the problem.
These drafts can be saved, but incompatible stop instructions cannot run.
Historical blank-platform rows outside the route remain schedule context, not
simulated stops.

## Timetable variants

A timetable variant is a set of services that runs instead of some regular services, such as the shuttles that run while a line is closed. The services of a variant are ordinary services, with their own routes, stops, times and compositions. The regular timetable is every service that is in no variant, and a run builds only those, unless the scenario switches to a variant for a time window on the tab **Timetable switches** of the dock **Scenarios** ([timetable switches](scenarios.md#timetable-switches)).

The tab **Timetable variants** of the dock **Services** lists the variants with their **ID**, **Name** and **Replaces**. **Add Variant** adds `new_variant`, named New variant, and a double-click on its **ID** or **Name** cell changes it. A new ID is written into the services and the timetable switches that name the variant, and an empty or taken ID is refused. **Replaces...** opens **Replaced Services**, a list of the regular services to check: the ones that the variant replaces. With none checked it replaces every regular service, and **Replaces** reads `All regular services`. **Delete** is refused with **Cannot Delete Variant**, which names what uses the variant, while a service is in it or a timetable switch runs it. A regular service that a variant replaces cannot be deleted either.

![The dock Services of Paimpol_closure on its tab Timetable variants. The text at the top reads A timetable variant holds services that run instead of the regular services it replaces, for example during a closure. Put a service in a variant with its Timetable field on the Services tab. A run builds the services of a variant only while a timetable switch of its scenario is active. The table has one row, selected: ID closure-pontrieaux-lancerf, Name Closure Pontrieaux to Lancerf and Replaces R-GP, R-PG. The buttons Add Variant, Replaces... and Delete are below it.](../images/editing-a-case-timetable-variants.png)

The field **Timetable** on the tab **Service**, below **Route**, puts the selected service in a variant, or back in the regular timetable with **Regular**. Once the case has a variant, a list above the services chooses which of them the list shows: **All timetables**, **Regular timetable** or one variant. **Add Service** puts the new service in the variant that the list shows. The tab **Run occurrences** lists the occurrences of a variant only when a timetable switch of the selected scenario runs them.

Case Validation reports a service or a switch that names a variant the case does not have, a replaced service that is unknown or is itself in a variant (`scene.timetable.replaces`), and a passenger leg on a service of a variant (`scene.timetable.passenger_leg`). A case with a variant is saved as schema version 4, which releases up to 1.3.1 refuse to open. Export to the legacy format leaves the services of a variant out, with a warning. The keys are in the [scene schema](scene-schema.md#timetable-variants). The bundled case `Paimpol_closure` has a variant of shuttles for a closure ([Run the Paimpol closure case](scenarios.md#run-the-paimpol-closure-case)).

## Rolling stock connections

A rolling stock connection says that the train of one service continues as
another service at a station, after a turnaround. The tab **Rolling stock
connections** of the dock **Services** starts with the group **General rolling
stock connection settings**, the least times of the case that apply to every
connection without a time of its own: **Minimum turnaround time (s)** for a
turnaround, **Minimum coupling time (s)** for a join and **Minimum decoupling time
(s)** for a split, 420, 300 and 180 s by default, each from 0 to 86400
(`default_turnaround_seconds`, `default_join_seconds` and `default_split_seconds`).
Below it the tab lists the connections of the case, each with what it does, such
as `turn: IC100 continues as IC101 at B, 420 s` or, for a split,
`split-2: IC100 decouples into IC102 at B, 180 s (part 2)`. **Add** adds a connection from
the first service to the second at the last stop of the first, and **Delete**
removes the selected one. The fields of the selected connection are:

- **Arriving service**: the service whose train arrives and stands at its last stop.
- **Continues as**: the service that the train leaves as, from its first stop.
- **At station**: where the train turns, the last stop of the arriving service and
  the first stop of the other one.
- **Own minimum time** and **Minimum time (s)**: the least time from the arrival
  of the train to its departure as the next service. Unchecked, **Minimum
  turnaround time (s)** of the general settings applies, or **Minimum decoupling
  time (s)** or **Minimum coupling time (s)** for a split or a join.
- **Part**: the position of the service in a split or a join, counted from 1 at
  the front: in a split, from the front of the arriving train; in a join, from
  the front of the leaving train. **None** for a plain turnaround.
- **Occurrences**: the occurrences of the arriving service that continue, such as
  `1, 3`. Empty means every occurrence.
- **Occurrence offset**: occurrence n of the arriving service continues as
  occurrence n + offset of the other service.

![The dock Services of Paimpol on its tab Rolling stock connections. The group General rolling stock connection settings reads Minimum turnaround time (s) 420, Minimum coupling time (s) 300 and Minimum decoupling time (s) 180. Under Rolling stock connections the list holds one row, turn: Guin-Paim-EXPRESS-1 continues as Paim-Guin-EXPRESS-4 at Paimpol, 420 s, with Add and Delete below it. The fields of that connection read Arriving service Guin-Paim-EXPRESS-1-1 (route route6, +10 s), Continues as Paim-Guin-EXPRESS-4-1 (route route11, +4000 s) and At station Paimpol; Own minimum time is unticked, so Minimum time (s) shows 420 dimmed; Part reads None, Occurrences is empty with the hint Every occurrence, and Occurrence offset is 0.](../images/editing-a-case-connections.png)

A split is one arriving train with several leaving trains, and a join several
arriving trains with one leaving train: give each connection of the group its own
**Part**, from 1 without gaps. Every arriving train of the group must run in one
direction and every leaving train in one direction, and the two sides may run in
opposite directions, as at a stub terminus. The compositions of the parts must
make up the whole train, front first; when a part runs in the opposite direction
from the whole train, list the units inside a multi-unit part in the opposite
order in its returning service so each service stays front first in its own
direction of travel. After reversal, the physical front in the leaving direction
leads: the arriving rear part leaves first in a split, and the last arriving
train leads in a join. The train waits on its platform at least the minimum time
after it arrives, and leaves no earlier than the planned departure of the next
service, so a late arrival makes that service late by what the plan does not
absorb. During a run, the inspector and the follow status at the right of the
status bar say why such a train stands, such as `Continues as IC101-1`,
`Splits into SB-1, SC-1`, `Waits to join JC-1 as JD-1`, `Joining JB-1`,
`Turnaround after IC100-1, ready at 08:12:00` or `Waits for SB-1 to clear`.
A service that a connection names cannot be deleted until the connection
is changed or removed. Case Validation reports a connection that cannot run,
including one with a standby service, and
the rules for splits and joins are in the
[scene schema](scene-schema.md#rolling-stock-connections). The connection is
dropped, and both trains run on their own, when a measure cancels either train
completely or ends the run of the arriving train before the station, when a
breakdown ends the run of the arriving train, or when a short turn involves either
train ([measures](scenarios.md#measures)). A split or join that reverses is also
dropped when a leaving train cannot stand where the arriving trains actually stand.
A connection into an occurrence that a [timetable
switch](scenarios.md#timetable-switches) suspends is not made: the arriving
train ends its run as planned, and the suspended train does not enter.

## Transfer connections

A transfer connection says that a train of one service waits at a station for a
late train of another service, so that passengers can change. The tab **Transfer
connections** of the dock **Services** starts with **Max transfer connection time
(s)** (0 to 3600, 180 by default), the longest wait of a connection that has no
wait of its own. Below it, the list shows each connection with what it does, such
as `q1-q3: Q3 waits for Q1 at B, up to 180 s`. **Add**, which needs two services,
adds a connection with the first service as the feeder and the second as the
connecting service, at the first station that the connecting service leaves from
and the feeder arrives at, and **Delete** removes the selected one. The fields of
the selected connection are:

- **Feeder service**: the service whose train brings the passengers who change.
- **Connecting service**: the service whose train waits.
- **At station**: where the feeder arrives, after its first stop, and the
  connecting train waits.
- **Own max wait** and **Max wait (s)**: the longest wait of this connection.
  Unchecked, **Max transfer connection time (s)** applies.
- **Occurrences**: the occurrences of the connecting service that wait, such as
  `1, 3`. Empty means every occurrence.
- **Occurrence offset**: occurrence n of the connecting service waits for
  occurrence n + offset of the feeder service. A service can wait for a later or
  earlier train of its own, but not for itself, so with one service on both
  sides the offset is not 0.

![The dock Services of Paimpol on its tab Transfer connections. Max transfer connection time (s) reads 180, and the list Transfer connections holds one row, transfer: Guin-Paim-ALL-STOPS-1 waits for Guin-Paim-EXPRESS-1 at Pontrieaux, up to 180 s, with Add and Delete below it. The fields of that connection read Feeder service Guin-Paim-EXPRESS-1-1 (route route6, +10 s), Connecting service Guin-Paim-ALL-STOPS-1-1 (route route2, +1550 s) and At station Pontrieaux; Own max wait is unticked, so Max wait (s) shows 180 dimmed; Occurrences is empty with the hint Every occurrence, and Occurrence offset is 0.](../images/editing-a-case-transfer-connections.png)

A train of the connecting service that is due to leave the station waits while
its feeder has not arrived there, or arrived less than the walk between their two
platforms ago, as long as the feeder is expected before the wait ends. The wait
counts from the first moment the train could leave and lasts at most the max wait.
When several connections apply to one departure, the train waits for the feeder
whose passengers reach it last within the wait of their connection. While the
transferring passengers of the feeder still walk to the train, it waits for them
too, up to the max wait. It does not wait for a feeder that is cancelled, turned
short or ends its run before the station, or that is not expected in time. A
feeder that arrived early and still stands at the station does not hold the
train. Passengers board as usual, also while the train waits. Each hold is a
measure named after the connection. The dock **Run Results** lists it under
**Measures**, after a line that counts the connections held, such as
`Connections held: 2, made by 14 transferring passengers`, and a held train
shows "Holding for" the train it waits for, with the number of transferring
passengers when it brings some, such as `Holding for Q1-1 (5 transferring
passengers)`, in the inspector and in the follow status at the right of the
status bar.

A service or station that a transfer connection names cannot be deleted until the
connection is changed or removed, and renaming a service changes the connection
with it. Case Validation reports a connection that cannot run, such as one
with a standby service or a feeder that does not arrive at the station. It warns
when the feeder has no planned arrival there or is planned to arrive after the
connecting train leaves. The keys are in the
[scene schema](scene-schema.md#transfer-connections). A case from an earlier
version that had connection holding on in **Case Settings** opens with the warning
`scene.transfer.legacy_holding` and holds no train until you add transfer
connections. A case with a transfer connection is saved as schema version 4,
which releases up to 1.3.1 refuse to open, and export to the legacy format leaves
the connections out, with a warning.

## Timetable stops

The table on the tab **Timetable** has a row for each stop of the selected
service, and the stops are edited in its cells: **Station**, **Stop platform**,
**Minimum dwell (s)**, **Planned arrival** and **Planned departure**. A click opens a
cell with its value selected, so what you type replaces it. Return keeps the new
value and closes the cell, and Return or F2 opens it again. Tab keeps the value
and opens the next cell. The Down key keeps it and opens the same cell of the
next stop, so you can type a column of times from top to bottom. Esc brings the
old value back. A click elsewhere keeps the new value.

Each new value is one step of **Edit > Undo**. A value that cannot be used, such
as `abc` for a dwell, does not enter the case: the cell stays open, and the line
under the table says what is expected. A click elsewhere then brings the old
value back, and the line keeps the reason until the next edit.

A **Station** or **Stop platform** cell has a list too. Type a part of the name and
choose one of the matches, or open the whole list with the arrow in the cell. The
stations are the ones that the route visits after the stop before it, and the
platforms the ones that the route uses at the station. At another station the stop
keeps its platform when the route uses it there, and otherwise gets the only
platform. When the route uses several, the list of platforms opens, and the stop
moves to the new station once you choose one of them.

The train halts at the platform of the stop. A platform that holds two trains can
therefore be entered as two platforms on one track, such as 5a and 5b, each at its
own node. Two trains then stand at the station one behind the other.

**Add Stop** opens a row for a new stop after the last one. When the last station
of the route is in the table already, the row opens at the last place where the
route visits another station. **Insert After Selected** opens a row after the
selected stop. Choose the station in the list, and a platform when the route uses
several there. The stop is then in the timetable, and its dwell opens; Tab goes on
to its times. Esc before that takes the row away. When the route visits no other
station at that place, no row opens and the line under the table says so. To put a
stop before the first one, add a stop at any station, bring it to the top with
**Move Up** and then change its station; the other stops keep their values. A
service without stops has no scheduled calls.

A stop that does not fit its route has an orange or a red row, and the line under
the table says what is wrong when the stop is selected. When the minimum dwell of
the station is longer than the dwell of a stop, the cell **Minimum dwell (s)**
shows both, such as `30 → 300`, and its tooltip names the minimum of the station
and its reason. The open cell holds the dwell of the stop only.

Blank planned times are absent, while `0` is simulation zero. Use Elapsed for
seconds from zero or Clock for case-base time: with base `08:00:00`, `90` seconds
is `08:01:30`. Enter `+1d 00:00:00` for next midnight. Merely switching mode or
changing the case base time does not shift stored offsets. Entry stays elapsed
seconds. Invalid chronology blocks Run; incomplete departures and insufficient
dwell windows are warnings. These checks do not guarantee physical feasibility.

## Timetable Generation

The dock **Timetable Generation**, under the heading **Automatic
capacity-effective timetable generation**, holds the two settings of the case that
shape the blocking times and the station headways that a run writes ([capacity
analysis](capacity-analysis.md)). **Buffer time (s)** is added to the release time
of every blocking time (`buffer_time_seconds`, rounded to a whole second), and
**Recovery time (%)** is a running time supplement, in percent of the running time,
on every block section of the blocking times (`recovery_time_percent`, rounded to
a whole percent). Both take 0
or more and show 0 for a case that does not set them. Each change takes effect at
the next run and is one step of **Edit > Undo**. When the program was started with
`-b` or `-c`, a line above the fields says that the session uses those values
instead ([command line](command-line.md)). The fields are off while a run uses the
case.

## Traffic Management

The dock **Traffic Management**, under the heading **Real-time traffic
management**, holds the settings of the case that act on the trains during a run.
Each change takes effect at the next run and is one step of **Edit > Undo**, and
the fields are off while a run uses the case.

The group **Dwell time control**, with the check box **Shorten or extend dwells to keep
headways even**, shortens the dwell of a train that arrives more than **Late
threshold (s)** late, down to **Minimum dwell (s)** or its planned dwell,
whichever is longer, and never below the minimum dwell of the station. It holds a
train that would leave less than **Target headway fraction** of its planned headway
after the train ahead of it, for at most **Maximum hold (s)** after the model dwell.
**Minimum dwell (s)**, **Maximum hold (s)** and **Late threshold (s)** take 0 to
3600 s and show 20, 60 and 60 s for a case that does not set them, and **Target
headway fraction** takes 0 to 1 and shows 0.8.
The lists **Services** and **Stations** limit dwell control to the trains of the
checked services and to the checked stations. A list with nothing checked stands
for all of them, and the line under the lists says what the two lists come to. A
checked service or station cannot be deleted until its check box is cleared. A
case that limits dwell control in this way is saved as schema version 5, which
releases up to 1.4.0 refuse to open.
Passengers who cannot board in a shortened dwell are left behind and plan again.
With dwell control on, Run Results has the columns **Dwell won (s)** and **Dwell
added (s)** and, below the table, the group **Dwell control** with the totals, and
`StationStops.txt` has the columns `DwellWon` and `DwellAdded`. The rules are in the
[scene schema](scene-schema.md#simulation-settings), and [the dwell
model](dwell-model.md#dwell-control-and-the-platform-capacity-limit) says how
dwell control works with the dwell of the passengers.

## Records, scenarios and passengers

Keep IDs unique and keep service links consistent; [Links between records](scene-schema.md#links-between-records) lists the links.

`passengers.json` is optional canonical input. The Passengers dock edits its
journeys and ordered legs and can append the supported DAS/RouteChoice CSV pair.
The import result table identifies malformed, unresolved, accepted, and
ID-collision rows. The native runtime does not reopen those files. Random
passenger draws and simulation results are excluded from case input. Likewise, legacy OL, TDS,
Rescheduling, and GUI files have their own active/inert/output classifications;
see the [migration matrix](v1-scene-migration-matrix.md) instead of inferring
behavior from a filename.

### Passengers dock

The dock **Passengers** has five tabs: **General**, **Passengers**, **Demand**,
**Dwell Time Model** and **Route Choice Model**. **General**, **Dwell Time Model**
and **Route Choice Model** hold the passenger settings of the case, described
below. Each setting takes effect at the next run, and each change is one step of
**Edit > Undo**. The key of each setting in `scene.json` is in the
[scene schema](scene-schema.md#simulation-settings). While a run uses the case,
the contents of the dock are off.

On the tab **Passengers**, **Name** under **Passenger ID** gives the passenger a name that a
run shows with its ID. Left empty, it reads Generated: the run makes up a name
from the ID and the random seed. A name may not hold a tab or a line break, and
the passengers of demand slices always get generated names. The four window fields of a journey, **Departure start**,
**Departure end**, **Arrival start** and **Arrival end**, show and accept a time of day. Type
`07:38:00`, or `+1d 00:00:30` for a time on the next day. `passengers.json` still
stores seconds from midnight, and a fraction of a second that it holds shows as
written. Text that is not a time restores the field and shows an error. A journey
without legs is live: when the passenger appears on the platform, the run plans
the earliest route on the timetable of the moment, with at most the number of
transfers of **Max number of transfers** on the tab **Route Choice Model**. It plans again when the
passenger misses a train or finds it full, and when the train the passenger waits
for, or rides, runs late or slowed and another route arrives clearly earlier
(rule 5). A journey with legs follows them until one cannot be taken or rule 5
finds an earlier route, and is then planned in the same way. A passenger for whom
no train reaches the destination waits for one for up to **Max waiting time with
no journey option (s)**, plans again whenever the network changes, and then leaves with the
outcome `no_route` ([run output](run-output.md)). Case Validation reports nothing
for a journey without legs.

The tab **General** has the group **General passenger settings**, with the
subsection **Passenger preference settings**.

**Walking time across platforms (s per platform)** is the walking time at a transfer: the seconds
for each platform number of difference between the platform of the arriving train and
the platform of the next one, so that platform 1 to 2 takes 30 s and 1 to 3 takes 60 s
at the default. It takes 0 to 600 and shows 30 for a case that does not set it. There
is no walk on the same platform, or when one of the platform numbers is unknown. In
`scene.json` it is `passenger_walking_seconds_per_platform` under
`simulation_settings`. The plans use it to see whether a passenger reaches the next
train in time, and the run counts the walk as walking time.

**Max waiting time for a late service (s)** is the delay up to which passengers
plan on the planned times of a train (rules 4 and 5 below). It takes 0 to 3600 and shows 900 (15 minutes) for a case that does not
set it (`passenger_late_threshold_seconds`).

**Max waiting time with no journey option (s)** is how long a passenger with no
train to its destination waits before it leaves the network. It takes 0 to 86400 and shows 3600
for a case that does not set it; 0 lets the passenger leave at once
(`passenger_no_route_wait_seconds`).

**Average passenger mass (kg)** is the mass that each passenger on board adds to its
train, so that a full train accelerates slower, uses more energy and brakes over a
longer distance than an empty one. It takes 0 to 200 and shows 75 for a case that
does not set it. The 75 kg is an assumption for an adult with hand luggage, not a
value from a source: enter the average that fits the passengers of the case, or 0 to
leave them out of the mass. Enter 0 also when the masses of the rolling stock units
already include passengers, as those from the attribute `bruttoWeight` of a railML
file do (`passenger_mass_kg`).

**Do the brakes adapt to the load?** shows **No** for a case that does not set it: the
brake force of a train stays that of the empty train, so its deceleration drops as
passengers board. **Yes** keeps the deceleration of its units whatever the load
(`passenger_brakes_adapt_to_load`, `true` for **Yes**). The formulas are under
[Mass of the passengers](scene-schema.md#mass-of-the-passengers).

**Arrival times at origin platform** chooses whether the passengers of a demand
slice arrive at their origin platform evenly spread over the period of their slice
(**Deterministic**, the default) or at independent random times (**Random**),
drawn with the random seed of the run (`passenger_demand_arrivals`, `even` or
`random`).

**Join the waiting queue even on a full platform** is **Yes** for a case that does
not set it: passengers join the queue on their platform even when it is full.
**No** keeps a passenger who enters a station whose platform is at its capacity at
the station entrance until there is room. Passengers who arrive by train are never
held. The held time counts as waiting time, and the run writes it in the column
`Held` of `PassengerJourneys.txt` (`passenger_platform_capacity_limit`, `true` for
**No**).

**Visualize real-time journey details** decides whether a run records what each passenger does:
entering, each plan and why it was made, waiting, refusals, missed trains,
boarding, changing trains and arriving. The run writes it to
`PassengerStatus/PassengerEvents.txt` ([run output](run-output.md)), and the
details of a passenger in the network view and the dock **Passenger Monitor** use
it, also in a replay. It shows **Yes** for a case that does not set it; **No**
saves memory in runs with very many passengers (`passenger_history`, `off` for
**No**).

The tab **Route Choice Model** has the group **Route choice model**. Its first
field, **Max number of transfers**, is the most transfers of a live journey. When
the passenger plans again on the way, the trains already ridden count, and a
passenger who has used them all may still take one more train. It takes 0 to 10
and shows 2 for a case that does not set it (`passenger_max_transfers`). Below it
are **In-vehicle time weight**, **Waiting time weight** and **Walking time weight**
(0 to 10, 1 by default), **Transfer penalty (s per transfer)** (0 to 3600, 0 by
default) and **On-board crowding weight** (1 to 10, 1 by default). A train is
crowded when its passengers on board are above **Max allowed onboard occupancy
rate (for passenger comfort)** of the tab **Dwell Time Model**. With every field at its
default, the plans follow rules 1 and 2 below. Otherwise a plan takes the least
generalised cost: each second on board, waiting and walking counts with its weight,
each train after the first adds the transfer penalty, and a second on board of a
crowded train counts the in-vehicle weight times the crowding weight. Rules 2 and 5
then compare plans by that cost instead of by their arrival.

Five rules decide the plan of a passenger:

1. A plan takes the earliest arrival, and among the same arrivals the fewest trains.
   When arrival and number of trains are equal, the train that leaves earlier is taken.
2. A passenger who has a plan and waits on a platform boards another train that stands
   there and goes to the destination without a change no later than the plan, if it has
   room. The plan becomes that train. The arrival of that train counts on the times the
   plans use (rule 4). This is checked when a train arrives, for the passengers who
   already wait on its platform, and when a passenger comes to wait on a platform (the
   start of a journey with legs, or a transfer), for the trains that stand there then.
   Other trains are not looked at, and neither is the train that the passenger has just
   left.
3. The walking time between platforms is **Walking time across platforms (s per
   platform)** of the tab **General**.
4. The plans use the planned times of a train while it is at most **Max waiting
   time for a late service (s)** late. A train that is later is planned on its planned times plus its
   current delay: a train 10 minutes late at A that was due at B at 10:00 is planned at
   B at 10:10. A train that has not reached its next stop is at least as late as the
   time since it was due there, so a train that is held between two stations gets
   later while it waits. A train under the speed cap of a breakdown or a speed
   restriction is planned on predicted times, and the time lost carries over to the
   later stops. A train that stands at the platform can be boarded there whatever its
   delay.
5. A passenger who waits for, or rides, a train that is more than **Max waiting
   time for a late service (s)** late, or that runs under a speed cap, plans again when the train
   becomes late or slowed, and then each time its predicted delay at a later stop moves
   to another whole minute. The passenger takes the new route only when it reaches the
   destination more than 60 s before the train, on the predicted times, and otherwise
   keeps waiting or stays on board. A passenger on board alights at the stop where the
   new route starts, when its first train has room there. The journey counts as
   planned again, and its delay stays measured against its first plan.

The tab **Dwell Time Model** has the group **Dwell time model**, with the
parameters of the passenger-dependent dwell: the eight coefficients, each labelled
by what it adds with its beta in brackets, from **Min dwell time to open and close
doors** (β0) to **Extra time per alighting passenger, crowded train** (β7)
(each 0 to 1,000,000), and the three thresholds **Platform crowded above (share of
capacity)**, **Max allowed onboard occupancy rate (for passenger comfort)** (both 0
to 1) and **Threshold no. boarding passengers per car triggering a crowded car
boarding** (0 or more), which decide when the crowding terms apply. A case that
sets none of them shows the defaults. Changing a coefficient writes all eight to
`scene.json` as one list, and changing a threshold writes that threshold, also
when you set it back to the default. **Restore defaults** gives every field its default again
and removes the keys from the case. [The dwell model](dwell-model.md) explains
the formula, the defaults and a worked example.

The tab **Physical** of the dock **Rolling Stock Units** has **Passenger capacity**,
the number of passengers that the unit carries, 0 for a locomotive. Its lowest value
reads **Default**, which means the unit sets none. The trains of a composition carry
the sum of the capacities of its units when every unit sets one. Otherwise they
carry 300 plus 300 for each wagon, and Case Validation warns when only some of the
units set a capacity. The legacy export has no field for it and leaves it out with a
warning.

The tab **Demand** edits the origin-destination demand of the case. A run turns each
counted passenger of a demand slice into a passenger with a live journey, so a case
with demand slices has passengers even when it lists none. The timeline shows the
slices over the case horizon: drag over empty space to add a slice, drag an edge of
the selected slice to change its period, and press Delete to remove it. A slice lasts
a minute or more, and slices never overlap: an edit that would overlap is cut off at
the neighbouring slice. The fields **Start** and **End** (`HH:MM:SS`), the buttons
**Add slice** and **Delete**, and the list of slices give the same control from the
keyboard. The matrix below lists origins in rows and destinations in columns, with
totals; an empty cell or 0 means no passengers, and a cell that joins a station to itself
is hatched and cannot be edited. **Import CSV...** replaces the matrix of the selected
slice from the supervisor's matrix format, and **Export CSV...** writes it; both dialogs
start in the folder of the case. Each change is one undo step.

**Import day...** and **Export day...** read and write the demand of a whole day as one
CSV table, with a row for each origin, destination and period ([the
format](scene-schema.md#passengersjson)). Before it changes the case, **Import day...**
shows the slices that it will create, with their start, end and number of passengers,
the totals, and the station names that it does not know, with the rows and passengers
that it skips for each. Accepting replaces all demand slices of the case in one undo
step. A file that would create no slice is refused, so an import never only deletes the
demand. After an export, the message line at the top of the tab says when the file leaves out slices
without passengers or counts for stations that are not in the case, or rounds a slice
time to whole seconds.

Named-scenario selection, entrance delays, incidents, measures and passengers
execute from canonical data. The runtime applies only the selected/default scenario.

## Validation

Run the structural and semantic validation command after edits. The path can
name a case folder or a case file:

```bash
./build/scene_tool validate path/to/case
```

The command preserves support for structurally valid, incomplete historical
cases. Run gating additionally uses `validateRunnableScene`; the equivalent
directory helper is `validateRunnableSceneDirectory`. `scene_tool validate
--runnable path/to/case` prints the diagnostics of that run gating. Structural
loading is checked first so semantic reference diagnostics do not cascade from
malformed JSON.

Before you share a case, validate it and run it on the native path. Use
`scene_tool export` only when a downstream legacy tool needs interoperability
files; edits to that export do not flow back into canonical JSON. The exporter
generates legacy infrastructure, signalling constraints, rolling stock,
timetables, and supported passenger CSVs from canonical data. It reports an
error when a canonical passenger window cannot be represented by the legacy
half-hour bucket format instead of silently changing it. The signalling areas of
the case are exported to `TrackLines/AreasCaseStudy.txt`, with their exact
values in `TrackLines/EGTRAINSignallingAreas.json`, both with the level of the
default scenario when it sets one; an edit of those files does not flow back. The
station and track layout goes to `GUI/StationsCoord.txt` and
`GUI/caseStudyTrackData.txt`, from `views.json` when the case has one and
otherwise from the station positions. `GUI/unusedTracks.txt` lists the tracks
that `views.json` hides, and is written only when it hides one. Route
corridors, single-track restrictions and station boundaries go to
`GUI/caseStudyRouteCorridors.txt`, `GUI/singleTrackLimits.txt` and
`GUI/stationBoundarySections.txt` when the case has them. The base time and
the simulation settings, with the kind of safety margin of the default scenario
when it sets one, go to `EGTRAINInitialParameters.json`. A case without
original legacy files prints the information `scene.export.info` that the legacy
files were generated from the case. The export warns (`scene.export.compatibility`)
about a station name with a tab or line break, about an empty corridor name or
one with a comma, tab or line break, and about the tracks that `views.json` draws
as double switches, because the text files cannot hold them. It also warns
about a service without an entry time: the legacy files cannot start its train
at its first stop, so they give it the planned departure of that stop as its
entry time at the start of its route. A service gets a warning as well when an
import would find more than one platform for one of its stops: the legacy timetable
names only the station, and an import makes a platform of each node at a position
of the station. It warns when a simulation setting that the original program
does not know has a value other than its default, or when the case sets one of
the four dwell model keys at all: the original program ignores
it in `EGTRAINInitialParameters.json` and uses its built-in values, and an import
reads it back. A track closure goes to `Incidents.txt` as signal failures of its
plain sections, without its switch sections; speed restrictions, measures and
rolling stock connections are left out. Each of these gets a warning. A station
minimum dwell is written as the longer dwell of each stop that it raises.
