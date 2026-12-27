# Scenarios and the student loop

This page describes the scenario library, the student loop of a case, and what the network view shows while a run plays and after it.

## Scenarios

Open the **Scenarios** dock to choose the default or another named scenario.
The dock has the tabs **Scenario**, **Incidents**, **Entrance delays**,
**Measures** and **Timetable switches**, and a
line above them names the selected scenario. Each row of the library on the
**Scenario** tab shows the name of a scenario, marked "default" for the default
scenario and "modified" for one with unsaved edits. A second line gives the
number of incidents, entrance delays, measures and timetable switches when it is not zero, the signalling
level and the safety margin that the scenario sets, and "has errors"
when the scenario has validation errors. Advanced mode also shows "has
warnings". The tooltip shows the ID and the description. When two scenarios
have the same name, the row and the line above the tabs add the ID.
**New** and **Duplicate** create isolated scenarios; editing incidents, names, or
descriptions changes only the selected scenario. **Import...** and
**Export...** use the standalone scenario object documented in the schema
reference. Imports retain entrance delays and measures, validate references against the
open case, and report any adjusted ID rather than replacing an existing
scenario or incident.

## Signalling of a scenario

A scenario can run the case with other signalling, so that one case compares
signalling levels on the same timetable. On the tab **Scenario**, below the
description:

- **Signalling level** gives every section with a level the chosen one, from
  `0 ATB fixed block` to `5 BACC track circuits`, for the runs of this scenario.
  **As in the case** leaves the levels of the signalling areas as they are.
- **Safety margin** replaces the kind of
  [safety margin](signalling-levels.md#level-3-3-etcs-level-3-moving-block) of the
  case. The list is off while no section runs at level 3 or 4 and the scenario has
  no kind of its own, because the margin then has no effect. Its distances and
  times stay those of the case, in the group **Virtual coupling** of the dock
  **Signalling**. The fields of a kind there are on while the case or a scenario uses
  that kind.

Neither choice changes the signalling areas. While the selected scenario has one,
a line under **Signalling system of the network** in the dock **Signalling** names
the scenario with its level and margin, and the network view draws the
[signals of the scenario's level](signalling-levels.md#signals-on-the-network-view).

![The dock Scenarios of Waterloo_Surbiton on its tab Scenario. The list has ETCS Level 2, the default, then ETCS Level 3, moving block with level 3, Virtual coupling, constant margin with level 4, and Virtual coupling, dynamic margin with level 4 and safety margin Dynamic (risk factors), which is selected. Below the fields Scenario ID, Name and Description, Signalling level reads 4 Virtual coupling and Safety margin reads Dynamic (risk factors).](../images/scenarios-signalling.png)

To compare levels, make a scenario for each level, run one and choose **Set delay
baseline**, then run another and choose **Compare delays**. The runs may have no
incident at all: a difference in the level or the margin is enough to compare
them. The provenance file of an export records both as
`scenario_signalling_level` and `scenario_safety_margin_kind`. A case with such a
scenario is saved as schema version 5, which releases up to 1.4.0 refuse as a
newer case.

## The student loop

The completed student loop is: open a case, optionally review **Loaded Data**
and **Validation**, choose or edit a scenario, save (or **Save As...**),
review the run summary, run the selected scenario, then use **Run Results** to
open the existing timetable, delay, speed, and blocking-time views. Results
are cleared when the case or scenario changes and are rebuilt only by a new
run, so a result window is never presented as belonging to a newly selected
scenario.

## Replay

The **Replay** row that appears under the network after a run is described in [Replay a completed run](how-to.md#replay-a-completed-run).

## Incidents and Follow

The incident editor has the types **Signal failure**, **Train breakdown**,
**Track closure** and **Speed restriction**. For a breakdown it exposes
occurrence, reduced-speed cap, recovery end (or until-destination), destination
termination and **End run at** directly; these are not hidden JSON-only
settings. For a track closure or a speed restriction it names the track under
**Closed track** or **Restricted track**, as a list of **Sections** or
**Between nodes**, and a line under the fields says which sections the incident
covers, or why it covers none. A speed restriction has **Maximum speed** in km/h.

While a track closure is in effect, the network view draws the closed track as
a hatched amber band with a barrier at its middle. While a speed restriction is
in effect, it draws the stretch in magenta with the limit, such as `40 km/h`, on
a plate. The tooltip names the incident, its period and its sections, and the
map key has the rows **Closed track** and **Speed restriction**. Both are drawn
in the replay too.

![The replay of a run of Paimpol with a track closure of three sections of B0 next to Guingamp from 08:30:00 to 09:30:00, at 08:56:00 and zoomed in to 30x. The connection from the upper platform and the track to the right of Guingamp are drawn as a hatched amber band with a barrier at its middle. No train is on the stretch, and the map key has the row Closed track.](../images/scenarios-track-closure.png)

![The same replay with the incident changed to a Speed restriction of 40 km/h, at 08:56:00 and 30x. The connection and the track to the right of Guingamp are drawn as a magenta band with the plate 40 km/h, a train runs on it with the label 40 km/h, and the map key has the row Speed restriction.](../images/scenarios-speed-restriction.png)

During playback, choose a train in the list next to **Follow** in the toolbar and
activate **Follow** to center the network view on it immediately, including
while paused.

## Measures

A measure is a dispatching answer to a disruption, not an incident. The tab
**Measures** lists the measures of the selected scenario. **Add** cancels every
occurrence of the first service completely at 0 s. **Measure** chooses the type:
**Cancel service** or **Short turn**.

For **Cancel service**, choose the **Service**, tick **Every occurrence** or
enter an **Occurrence**, enter **From time (s)**, and choose **From station**:
**(complete)** cancels the service completely, so that a train that has not
entered does not enter and a train that runs ends its run at its next stop. A
station lets the train run to it as timetabled; its passengers alight there and
the train leaves the network. A train that has not entered and would start at
that station does not enter, and a train that has already left it ends its run at
its next stop. Passengers who waited for the train at later stops plan again.

A **Short turn** ends the run of one train at a station and sends the same train
back the other way as another train, the return train: a train of the timetable
or of a [standby service](#standby-return-services). Choose
the **Service** and its **Occurrence**, **From time (s)**, the station in **Turn
at**, the return train in **Continue as** and **Return occurrence**, and the
turnaround: **Turnaround of the case** takes **Minimum turnaround time (s)** of
the tab **Rolling stock connections** of the dock **Services**, and unticked it takes the seconds in **Turnaround**. The train runs to
the station as timetabled and does not call at its later stops; its passengers
alight there and plan their journey again. The return train does not call at its
stops before the station, so the passengers who wait for it there plan again too.
It leaves the station no earlier than its planned departure and no earlier than
the turnaround after the arrival of the train. The return train has to call at
the station and run on from there in the other direction, with the same
composition, from the platform where the train arrives, and that platform has to
be long enough for the train. Validation reports a short turn that does not meet
these conditions. A short turn applies to one arriving train and one returning
train of the same composition rather than replacing a multi-part split or join.
It drops a [rolling stock connection](editing-a-case.md#rolling-stock-connections)
of either train, including the whole group of a same-direction or reversing
split or join, and passengers still alight at the station. A case with a short
turn is saved as schema version 3, which releases up to 1.2.0 refuse to open.

During a run you can also take a measure by hand. Right-click a train and choose
**Cancel service...**, or select it and click **Cancel service...** in its
inspector. The dialog **Cancel Service** offers **Completely, from now** and
**From a station on**; **Cancel Service** applies the measure at the next step
and **Keep Running** closes the dialog. **Short turn at...** in the same menu
opens **Turn Short**: **Turn at** lists the stations ahead where the train can
turn, **Continue as** the return trains there that have not entered yet, with
"(standby)" after a standby return, and the
turnaround is the one of the case unless you untick it and enter another.
**Turn Short** applies the measure at the next step. A replay takes no measure.

A short turn is refused, and the train runs on as before, when the return train
has entered by the time the measure takes effect, when the train has passed the
station, or when the return train is itself to form the train. Run Results says
why. If a breakdown or a cancellation ends the run of the train before it
turns, the short turn falls through and the return train starts at the station
on its own, at its planned time. A standby return does not: it stays out of the
network (see below). A second short turn of the same train replaces the first,
which falls through in the same way.

After the run, Run Results lists the applied measures under **Measures**, and
**Save measures to scenario** adds the ones taken by hand to the scenario of the
run, so that running it again repeats them. **Edit > Undo** takes that edit back.
The [delay analysis](delay-analysis.md) shows a train that turned short as ending
at the station, and its return train as formed from it, with the delay that the
turnaround passed on.

Holds for [transfer connections](editing-a-case.md#transfer-connections) and
dwell control of **Traffic Management** also record their actions as measures in
that list. A run in which a measure changed a train
cannot be the delay baseline.

### Standby return services

A short turn can continue as a train that the timetable does not run. Make a
service for the return trip and tick **Standby: runs only as the return of a
short turn** on its tab **Service** ([services](editing-a-case.md#services)). The
service has its own route, stops, planned times and composition. Its first stop
is the station where the train turns, on the platform where the train arrives,
with a planned departure, and its route starts before that stop. It starts at
that stop whatever its entry time, so validation does not check its planned
times against the entry time. Choose it in **Continue as** of the short turn; the
Measures tab marks it "(standby)".

The trains of a standby service are built in every run but stay out of the
network until a short turn forms them. Until then they hold no section, lock or
authority, take no passengers, and a breakdown does not act on them. When the
short turn applies, the standby train takes over the turning train at the
platform, like any other return train. It leaves no earlier than its planned
departure and no earlier than the turnaround after the turning train arrives,
and then runs like any train. From then on passengers can plan their journeys
with it, and the passengers who had found no route plan again. A scenario without a short
turn onto the service does not run it, and a refused short turn leaves it
unused; validation warns about a standby service that no short turn names. If
the short turn falls through before the standby train has taken over, because a
breakdown or a cancellation ends the run of the turning train or another short
turn replaces it, the standby train does not run on its own: it stays out of
the network until another short turn forms it. Passengers who planned on it plan
again, as for a cancelled train. To
replace a train of the timetable by the standby train, add a **Cancel service**
for that train to the same scenario.

A standby service cannot be part of a [rolling stock
connection](editing-a-case.md#rolling-stock-connections), and a journey leg in
`passengers.json` cannot name it. Run Results leaves out a standby train that did
not run, and the [delay comparison](delay-analysis.md#against-baseline) shows one
that ran as "Not run in baseline" without refusing the comparison. Export to the
legacy format leaves standby services out, with a warning. A case with a standby
service is saved as schema version 3 ([the keys](scene-schema.md#servicesjson)).

## Timetable switches

A timetable switch makes the scenario run a
[timetable variant](editing-a-case.md#timetable-variants) of the case for a
window of the run, such as the timetable that runs while a line is closed. The
tab **Timetable switches** lists the switches of the selected scenario, each with
its variant and window, such as `closure: Closure timetable from 400 s to 1000 s`.
**Add** adds one to the first variant from 0 s to the end of the run,
**Duplicate** copies the selected switch and **Delete** removes it. Choose the
**Timetable variant** and enter **Start (s)** and **End (s)**. **Announce (s)** is
the time at which passengers learn of the switch; it shows the start until you
enter an earlier time. To use the times of
a track closure of the scenario, choose it in **Track closure** and click
**Copy times**; the switch keeps the times, not a link to the closure, so a later
change of the closure does not move the switch. A closure without an end gives
the end of the run. [Switch to a disruption timetable during a
closure](how-to.md#switch-to-a-disruption-timetable-during-a-closure) goes
through the steps from the variant to the analysis of the run.

An occurrence belongs to the window when its first planned departure is at or
after the start and before the end, also when the train is due to enter just
before the start. In the window:

- the services of the variant run. Each ends its run at its last stop, also
  when its route goes on.
- the occurrences of the regular services that the variant replaces do not
  enter: they are cancelled at the announcement, or when they are due to enter
  if that is earlier. Passengers who planned on them plan again. A train that
  would have turned into one of them ends its run as planned.

Passengers plan on the trains of the variant only from the announcement; before
it they do not know them. At the announcement, passengers who wait at a station
where a train of the variant halts take it when it reaches their destination
earlier. Trains already on the network change at the start, whatever the
announcement.

At the start, a train of a replaced service that is on the network, or due to
enter, and would run into a section that a track closure of the scenario closes
at that time ends its run at its last stop before the closure; its passengers
alight there and plan again. This includes a closure just past the end of the
route of the train, where the line runs on, since the train would stand in front
of it. Every other train finishes its run. After the end, the regular timetable
runs again.

The list **Transitions** below the fields of a switch sets the transition of
single trains, in place of the rule above. **Add transition** adds a rule for
the first service that the variant replaces. Choose the train with **Service**
and **Occurrence**; it has to leave its first stop before the start. In
**End at**, choose **Next stop**, the stop where the train is or the one it runs
to next, or a later stop of the service. To let the train continue there as a
train of the variant, choose a station in **End at**, a variant service that
starts at that station in **Continue as**, and its occurrence in **Continue
occurrence**; **Continue as** is off while **End at** is **Next stop**. The list
shows each rule, such as `F1-1 ends at B, continues as V1-1` or `F1-1 ends at its
next stop`. The route of
that service has to start before the station, so that the train can stand
there. The train
stands at the platform and leaves as the variant train once the turnaround of
the case has passed, as with a short turn. Validation checks that the train
runs before the switch and the variant train in it, and the run checks the
platform and the direction when it starts. To return the rolling stock to the
regular timetable at the end, add a
[rolling stock connection](editing-a-case.md#rolling-stock-connections) from the
last variant service to a regular one; without the switch it does nothing.
**Delete transition** removes the selected rule.

![The dock Scenarios of Paimpol_closure, headed Scenario: Closure Pontrieaux to Lancerf, on its tab Timetable switches. The list Timetable switches holds one row, switch-closure: Closure Pontrieaux to Lancerf from 4200 s to 14400 s, with Add, Duplicate and Delete below it. Its fields read Timetable variant Closure Pontrieaux to Lancerf, Start (s) 4200, End (s) 14400, Announce (s) 3000 and Track closure track-closure (4200 s to 14400 s), beside the button Copy times. The list Transitions holds R-GP-2 ends at Pontrieaux, continues as W-PG-1, which is selected, and R-PG-2 ends at Lancerf, continues as E-LP-1, with Add transition and Delete transition below it. The fields of the selected transition read Service R-GP-1 (route route4, +85 s), Occurrence 2 of 6 and End at Pontrieaux. The tab has a scroll bar of its own, and Continue as and Continue occurrence are below its edge. The view draws the closed track past Pontrieaux as a hatched amber band, and the map key has the row Closed track.](../images/scenarios-timetable-switches.png)

Run Results lists the trains that a switch cancelled or ended under
**Measures**, marked "(timetable switch)". The Run occurrences tab of the dock
**Services** lists only the occurrences of the variant that the switches of the
selected scenario run. **Compare delays** compares such a run with a baseline of
the regular timetable: the trains of the variant are "Not run in baseline" and
the suspended occurrences "Suspended". The tab Transition of the Delay analysis
window shows the phases of each switch and the delays over time
([Transition](delay-analysis.md#transition)).

Two switches of one scenario may follow each other but not overlap, and the end
of a switch has to be after its start; validation reports both. A case with a
timetable switch is saved as schema version 4, which releases up to 1.3.1 refuse
to open. The next section walks through a switch on a whole line.

## Run the Paimpol closure case

The bundled case `Paimpol_closure` shows a timetable switch on a whole line. It
runs an hourly train each way between Guingamp and Paimpol from 07:00 to 13:00.
Its scenario `Closure Pontrieaux to Lancerf` closes the single track between
those two stations from 08:10 to 11:00 and switches to the timetable variant
`Closure Pontrieaux to Lancerf` for that window: a shuttle between Guingamp and
Pontrieaux and one between Lancerf and Paimpol. The two trains on the line at
08:10 turn at the closure and become the first shuttles, and rolling stock
connections take each unit from one shuttle trip to the next. The scenario
`Regular` runs the hourly timetable without the closure.

1. Click **Open Case** in the toolbar, select `Paimpol_closure` under
   **Bundled cases** and click **Open**.
2. Choose **Editors > Scenarios** and select `Regular`. Click **Run**, and
   **Run simulation**. When the run has ended, click **Set delay baseline** in
   the dock **Run Results**.
3. Select `Closure Pontrieaux to Lancerf` and run it in the same way.
4. Click **Compare delays**. The window **Delay analysis** opens on the tab
   **Against baseline**, where the shuttles are "Not run in baseline" and the
   four hourly trains of the window "Suspended". Open the tab **Transition**.

The line at the top of **Transition** names the switch and gives its times in
seconds of the run: from 4200 s (08:10) to 14400 s (11:00), with transition in
ending at about 5660 s (08:34), when the train from Guingamp has turned at
Pontrieaux. It ends with "The timetable did not recover before the run ended.":
the train from Guingamp at 11:03 waits for the last shuttle and leaves about
10 minutes late, and the hourly trains pass the delay on until 13:00. In the
view **Phases**, the disruption has punctual trains but many replanned journeys,
and recovery has arrivals several minutes late, with their additional delay
against the regular run. The view **Over time** shows the same in 15-minute
bins. [Transition](delay-analysis.md#transition) explains each figure.

Without a window, `--scenario closure` runs the closure and `--scenario regular`
the hourly timetable; see [Command-line options](command-line.md#options).

## Follow in detail

The list names the state of each train. A train that has not entered the network
shows its scheduled entry time, as in "Rail-1 (scheduled 08:25:50)"; the time is
the schedule, not the actual entry. After that a train is "(running)",
"(finished)", "(hidden)" while the Trains layer is off, or "(no position)" when
it has none to draw. The list keeps its width in the toolbar and asks for a popup as
wide as the longest entry. The label at the right of the status bar names the
state of the selected train in one short clause, such as "Rail-1 enters at
08:25:50" or "Following Rail-1", and ends a clause that does not fit with an
ellipsis. Its tooltip, and the tooltips of **Follow** and of the list, say in full
whether the train is followed and why not. A train that has not entered yet remains armed: the view does
not move, and Follow starts when the train enters. While the Trains layer is off
the view does not move either, and the nearest station is not emphasised; both
return when the layer is switched on. Before a case has run, after an edit or a
switch of scenario that discards the results of a run, and in a case without
services, **Follow** is disabled and its tooltip says why.

In a live run Follow is switched off when the selected train leaves the network.
The train stays in the list, but Follow cannot be switched on for it. In the
replay of a completed run Follow stays on after the selected train has left, and
continues when you go back in time. A train that is scheduled to enter after the
end of the completed run has no position in its replay; the label says so and the
view does not move. Follow is also cleared when the run ends, when
it is disabled, when playback exits, or when the selected train is no longer
available; it never silently switches to another train.

In a live run a train glides along its track from one update to the next. At every
step, about once a frame, it is drawn wagon by wagon where it is at that moment, so it
stays on its track through bends and switches, with its label and its callouts. A glide
lasts several times the time between two updates, up to a little over half a second, so
the train moves at every step at a nearly steady speed, also when the updates come
unevenly or each brings a different step of simulated time. An update does not move a
train on its way: the train goes on from where it is drawn, and only its speed changes a
little. At the highest speeds most steps of the view are within about 30 percent of the
steps around them. The train is drawn a few updates behind its newest position. At
Fastest that is about two minutes of simulated time, so its occupied track and its
signals, which show the newest state, can run ahead of it. When the train stops, or the run is
paused, the train reaches its last position and stops there.
The followed train stays in the middle of the view: the view moves with the train at
every step of its glide. At Fit the view stays where it is; zoom in to follow the train.
A train that has just appeared, that runs backwards, or that
has moved further than the visible area since the last update moves to its new position
at once. In the replay of a completed
run the trains and the view move at once at every seek. While the replay plays, the trains glide
from one shown second to the next and the view stays on the followed train. Switching Follow on and choosing another train also move the view at
once. Dragging the canvas, zooming with the wheel or a pinch and resizing the window do
not switch Follow off. While you hold the drag, scroll or pinch, the view stays where you
put it; in a live run it returns to the train after you let go, smoothly over less than
half a second. The zoom buttons of the toolbar centre the view on the
train at once, and **Fit** shows the whole network. Stop, switching Follow off and
switching the Trains layer off stop the view where it is.

## Selecting items

Click a track, connection, node, station, signal, train or passenger on the
canvas to select it, in the preview as well as during a run. The matching
inspector opens, or for a passenger a box of its details above it (below it when the passenger is near the top of the view), and a light
blue ring marks the item. Its title names the item: `Node <id>`, `Station <id>`,
`Arc <id>`, `Track <id>`, `Connection <id>`, `Signal <label>` or, at ETCS Level 2,
`Marker board <label>` in the preview, and `Node <id>`, `Station <name>`, `Arc <id>`,
`Connection`, `Signal`, `Marker board` or `Train <name>` during a run. A field that
only a run fills reads `After a run` in the preview. A
signal of the preview is named by the label of its section, as in
`Signal B0 0.230 to 0.310 km` in Paimpol. A signal that
`signalling.json` lists for the section comes first: `sig1 (B0 0.230 to 0.310 km)`.
During a run the inspector names tracks by their case ids and sections by their
labels, and the tooltip of a field gives the track number or the section
id ([ids and labels](glossary.md#ids-and-labels)). The ring keeps its size at
every zoom and neither covers nor recolours the item. It follows a moving train and
disappears with the layer of its item. Clicking another item moves the ring;
clicking an empty part of the canvas or closing the inspector removes it. The
inspector also closes when a run stops.
Dragging the canvas pans the view and keeps the selection.

## Signal heads

Signal heads on the canvas show what the simulation holds for the displayed
time: Stop (red, with a dark bar), Caution (yellow, with a dark dot), Proceed
(green), Unavailable (a gray ring with a short gray bar) or Failed (a red lamp
with a white cross). A head is unavailable when its section has no signalling area, so a case
without one shows rings for the whole run. A head is failed on every signal of a
section for as long as a signal failure incident is active. The marks appear when
a head is at least 6 pixels wide; zoom in to see them. While a run is paused the
canvas shows the last snapshot the simulation delivered, and after the run the
replay slider shows the heads of the selected time. The tooltip and the signalling
inspector name the state, and the Map Key lists all five. The tooltip also names
the direction and the place of the head, as in `Proceed, facing right` over
`Track B0 at 0.23 km`.

At ETCS Level 2 a blue marker board with a yellow triangle stands in place of a
head and shows no state, and at levels 3 and 4 no signal stands at the borders of
the sections ([signals on the network view](signalling-levels.md#signals-on-the-network-view)).
A failed signal shows its red head there as well for as long as the incident is
active. Before a run the network view already shows that head at levels 2, 3 and 4
for the signal failures of the selected scenario.

## Delay baseline

A completed run without incidents, entrance delays or measures can be frozen
with **Set delay baseline**. The results panel confirms the completed run identity and
places the next action or disabled reason beside the baseline controls.
Selecting another scenario keeps the baseline, discards the results, closes
the dock **Run Results** and shows the case on the network view without the run. Opened again from the menu **View**, the dock reads
`No results yet` and `Baseline: <case> / <scenario>`. An edit of the case clears the
baseline, and the line then reads `Baseline cleared: the case changed`; **File > New Case...**
gives `Baseline cleared: a new case was created` and opening another case gives
`Baseline cleared: another case was opened`. A new run without
incidents, entrance delays or measures can then be set as the baseline. **Compare
delays** requires a run that matches the baseline and has incidents, entrance
delays, measures, a timetable switch or [other signalling](#signalling-of-a-scenario),
and opens the delay analysis window on its tab Against baseline. The window reports the difference and the recorded
direct incident evidence, and never states a cause. What it shows, how to read
it and what it does not cover are in
[How delays are calculated](delay-analysis.md#the-delay-analysis-window).

When the baseline and the run both have passengers, **Compare passengers** opens
the window **Passenger comparison** against the same baseline, whether or not the
run has incidents ([compare a scenario with a baseline](how-to.md#compare-a-scenario-with-a-baseline)).
