# Timetable transitions

This note proposes how a run switches to a disruption timetable when a
disruption starts, back to the regular timetable when it ends, and how the
transient phases between them are measured (#1553). It is a proposal to be
agreed with the supervisor. All six phases are implemented: the variants in
the case, the switch in a scenario with the default transition, the explicit
transition rules, the announcement time, the transient analysis and a Paimpol
closure case, whose run is recorded in the [Paimpol example](#paimpol-example).
Paths are relative to `EGTRAIN/QEGTRAIN/` and line numbers are those of main at
`2791fbd21`.
Rolling stock connections (#1549) were in review when it was written; their
behaviour is taken from that branch's additions to
[Scene model](scene-model.md).

## What the code does today

- **One timetable per case.** The operations builder turns every service of
  `services.json` into one `Train` per occurrence that enters within the run
  duration, in every scenario (`simulation/builders/OperationsBuilder.cpp:1298-1399`).
  The trains of a run are fixed before its first step (`:1588-1589`); no train
  is added while it runs.
- **Scenarios change trains, not the plan.** A scenario holds incidents,
  entrance delays and measures (`scene/SceneModel.h:567-574`). The only measure
  in a scenario file is `cancel_service`, completely or from a station
  (`:531-557`); `hold_connection` comes only from the automatic connection
  holding.
- **Ending a run.** `endTrainRun` (`simulation/DispatchMeasures.cpp:37-84`)
  sets `Train::runEndStop`; a train that has not entered and is cancelled
  completely does not enter (`:53-58`). Cancellations from the scenario
  (`applyDueMeasures`, `:370-373`), by hand (`MeasureQueue`,
  `DispatchMeasures.h:157-176`, from `MainWindow::cancelServiceFromView`,
  `app/MainWindow.cpp:2690`) and breakdowns with `end_at_station`
  (`applyBreakdownRunEnds`, `DispatchMeasures.cpp:375-408`) all use it, at the
  top of the step (`simulation/Simulation.cpp:307-308`).
- **Where a train starts and ends.** A service without an entry time can start
  standing at a first stop past the start of its route
  (`OperationsBuilder.cpp:1390-1392`). A train always runs to the end of its
  route unless `runEndStop` is set (`simulation/RollingStockTrajectory.cpp:842-847`),
  and the builder never sets it.
- **Track closures.** The closed sections join `blocksOccupied`, so trains stop
  at the signal before them until the closure ends
  (`simulation/Signalling.cpp:3299-3330`), and the single-track rule keeps
  trains out of zones they cannot leave (`simulation/RollingStock.cpp:416-425`,
  [Planned track closures](single-track-locking.md#planned-track-closures)).
  Nothing turns or reroutes a train at a closure.
- **Passengers.** The router is built once from the planned times of every
  train of the run (`simulation/PassengerJourneys.cpp:482-511`) and predicts
  each train from its live progress (`liveTrainProgress`, `:301-463`). A train
  cancelled before entry has no boardable stop (`:29-33`). When a run end
  changes, the trips it cuts are planned again; any change of incidents,
  measures or predictions makes passengers without a route try again
  (`settleTrains`, `:1385-1402`). Passengers learn of a measure when it takes
  effect; there is no separate information time.
- **Results.** The delay analysis compares each call with its authored plan and
  sums per station and for the network, with no time axis
  (`diagrams/DelayAnalysis.h`). `compareAgainstBaseline`
  (`diagrams/DelayAnalysis.cpp:358-401`) refuses two runs whose occurrences
  differ (`:383-394`) or whose baseline has incidents or entrance delays
  (`:375-378`); a run in which a measure changed a train cannot be a baseline
  (`diagrams/CompletedRunData.h:139-140`). A train cancelled before entry is a
  row without times (`diagrams/RunResults.cpp:354`). Passenger results reach
  the analysis only as run and origin-destination totals
  (`CompletedRunData.h:134-135`).
- **Rolling stock connections (#1549).** A case-level list
  `rolling_stock_connections` in `services.json` lets the train of one service
  continue as another at a station that must be the last stop of the first and
  the first stop of the second, with the same composition and platform. A link
  exists only when both occurrences are built, and a handover is dissolved when
  the first train no longer reaches the station or the second does not run.
  A short turn (#1551) is a measure that calls `endTrainRun` and then adds a
  handover at the turning station, where the return starts at its call
  (`Train::runStartStop`); the return must be an existing occurrence.
- **No fleet.** A train appears when it enters and disappears when its run
  ends. Only a connection ties two trains to one unit.

A short turn can also form a standby service (`standby: true`) with its own
route and stops. That service is built in every run at stop 0 but stays dormant
until the measure forms it. Dormant trains reserve nothing and are absent from
Run Results. Their router departures remain closed until formation, when all
served departures open without rebuilding the router. If the short turn never
applies, the return never runs. This supplies a return service for a measure;
it does not implement the timetable transition proposed below.

## Terms

- *Regular timetable*: the services that belong to no variant.
- *Disruption timetable* or *variant*: a named set of services in the case that
  runs only when a scenario switches to it.
- *Switch*: the activation of a variant in a scenario, from a start time S to an
  end time E.
- *Suspended occurrence*: an occurrence of a regular service that the variant
  replaces and whose first planned departure lies in [S, E).
- *Old-plan train*: a train of a replaced regular service that is on the network,
  or due to enter, at S.

## 1. Where a disruption timetable lives

| Option | Scene format | Builder and runtime | Results and UI |
| --- | --- | --- | --- |
| A. Variant services in the case: services in `services.json` marked with a variant, which a scenario activates | One optional key on a service and a list of variants; the switch in `scenarios.json` | Builder leaves variant services out unless the scenario activates them; no new train type | Variant trains are ordinary trains; the Services dock edits them with every existing field and check |
| B. Services stored in a scenario | A second copy of the service schema inside `scenarios.json` | Builder must resolve services from two files; references from passengers and connections must name a scenario too | A second service editor in the Scenarios dock; every reference rewrite must look in scenarios |
| C. A measure that cancels and adds services from a time | A new measure type that carries a whole service (route, composition, stops) | Trains cannot be added during a run, so the builder would still build them in advance | Hard to show and edit as a plan; one measure per train |

**Recommendation: A.** The service already carries everything a variant train
needs, and the validator, editor, reference rewrites and #1549 connections all
work on services in `services.json`. B duplicates that machinery; C hides a
timetable inside measures and still needs the trains built in advance. Four
rules make A work:

1. A variant lists the regular services it replaces (`replaces`). Without the
   list it replaces every regular service. Services it does not list keep
   running, such as a line the disruption does not touch.
2. Variant services are built only in a run whose scenario switches to their
   variant, and only the occurrences whose first planned departure lies in
   [S, E). Every other run builds exactly what it builds today. The first
   planned departure, not `sceneServiceScheduledEntry`
   (`scene/SceneModel.cpp:150-157`), decides, because Paimpol services enter
   90 to 170 s before their first departure and a train due at S would otherwise
   fall on the wrong side.
3. A variant service ends its run at its last stop (the builder sets
   `runEndStop`). A disruption service usually turns short of the end of an
   existing route, and authoring a route for every turn would be infrastructure
   work in every case. A track closure past the last stop does not hold such a
   train at a single-track zone; the first Paimpol run found that it did, which
   #1635 fixed ([Paimpol example](#paimpol-example)).
4. A passenger leg in `passengers.json` may not name a variant service: in runs
   without the switch the builder would drop the journey with a warning
   (`OperationsBuilder.cpp:1521`). Live passengers use variant trains through
   the router.

Suspended occurrences are built and cancelled before they enter, not left out.
They keep their rows in the results, the passengers who planned on them plan
again through the existing path, and the baseline comparison still finds the
same occurrence keys.

## 2. What triggers the switch

| Option | Consequences |
| --- | --- |
| Fixed start and end in the scenario | Known before the run; the builder can decide which occurrences exist |
| Tied to an incident's start and end | Incident times are themselves fixed numbers (`SceneIncident`, `SceneModel.h:491-526`), so a tie adds a reference to validate and rewrite but no behaviour |
| By hand during a run | Trains are fixed at build time (`OperationsBuilder.cpp:1588`), so every variant train would have to be built dormant in every run that might switch; the switch would be saved back to the scenario like `byHandSceneMeasures` (`DispatchMeasures.h:195`) |

**Recommendation: fixed times only.** The scenario gives S and E. The editor
offers a button that copies the times of an incident, but the file stores no
link. In practice the contingency timetable starts some time after the incident
(the operator decides, then repositions crews and stock), and the regular
timetable returns some time after the track reopens, so the window rarely
equals the incident. Switching by hand is left out until the supervisor says it
matters for the research.

## 3. Trains on the network at the switch

| Option | Consequences |
| --- | --- |
| a. Run to their end | No new code. A train whose path crosses a closed section stands at the signal before it for the whole window, on single track often in the loop that the variant needs |
| b. End at a station | Existing `endTrainRun` path; passengers on board alight and plan again |
| c. Take over a service of the new timetable | Needs a handover at a stop that is not the last stop of the old service, which a #1549 connection cannot express (`scene.connection.station`); it is the short-turn handover of #1551 |

**Recommendation: a default per train, with explicit rules on top.**

- *Default at S.* An old-plan train whose remaining route crosses a section that
  a `track_closure` of the scenario closes at S ends at the last stop where it
  can end before the first closed section. Any other old-plan train finishes its
  service.
- *Explicit rule.* A transition names a service and occurrence, a station where
  its run ends (a station id or `next`, as `end_at_station` of a breakdown), and
  optionally `continue_as`: an occurrence of a variant service whose first stop
  is that station. The handover itself is the #1551 mechanism: `endTrainRun`,
  then a handover appended at that stop.
- *At E.* Variant trains on the network finish their variant service; with rule
  3 above they end at their last stop. Regular occurrences whose first planned
  departure is at or after E run as planned. A train of the variant that forms a
  regular service is an ordinary #1549 connection in `services.json`: the
  variant service ends where the regular one starts. Because a link exists only
  when both occurrences are built, such connections change nothing in runs
  without the switch.
- *Records.* Every suspension and run end that the switch causes goes through
  `applyMeasure` with a new source, `MeasureSource::TimetableSwitch`, so the run
  log, Run Results and the passenger replanning treat it like a measure.

## 4. What passengers see

| Option | Consequences |
| --- | --- |
| See the new plan at S | Passengers keep planning on regular trains that will not run until S |
| See it from an announcement time A before S | Needs a time at which variant trains become visible to the router, which today knows every train from the start |
| See it only after S (late information) | Possible with the same mechanism (A after S); models poor information |

**Recommendation: an announcement time A, default S.** From A:

- variant trains become visible to the router. Today the router holds every train
  of the run from the first step, so it needs a per-train time before which the
  train has no boardable stop, next to the `runEndStop` handling of
  `liveTrainState` (`PassengerJourneys.cpp:465-471`);
- suspended occurrences are cancelled; they have not entered, so this is the
  existing cancellation before entry, and waiting passengers plan again.

The run ends of old-plan trains still take effect at S, because they depend on
where each train is at S. The regular trains after E are visible throughout, as
they are today. Whether A may lie after S, and whether passengers should know E
in advance, are questions for the supervisor.

Passengers whose journey needs a closed section have no route during the window.
They wait, try again and give up as they do today; a replacement bus is not
modelled (see the open questions).

## 5. What is measured

**Phases.** Each run with a switch has five phases on the clock:

| Phase | From | To |
| --- | --- | --- |
| Before | start of the run | S |
| Transition in | S | T_in, when the last old-plan train that the switch changed has ended its run or been handed over |
| Disruption | T_in | E |
| Recovery | E | R, see below |
| After | R | end of the run |

When T_in falls after E, the disruption phase is empty and recovery starts at
T_in.

A call or a journey belongs to the phase of its planned time (planned arrival of
a call, planned departure of a journey). Grouping by simulated time would move
late trains into later phases and hide their delay there.

**Recovery end R.** R is the planned time of the first regular arrival at or
after E from which every later regular arrival of the run runs and is at most θ
later than in the baseline run, with θ = 180 s by default (a threshold of
`defaultDelayThresholdsSeconds`). When no such arrival exists, the run reports
that the timetable did not recover before the run ended.

**Figures per phase.**

- Trains: occurrences planned, run, suspended, cut short, formed by a handover;
  mean and largest arrival delay against their own plan; share of arrivals at
  most 0, 60, 180 and 300 s late; mean additional delay against the baseline for
  regular occurrences.
- Passengers, by planned departure: journeys, completed, without route,
  replanned; mean arrival delay against the original planned arrival; passenger
  hours lost.
- Durations: T_in minus S (transition in) and R minus E (recovery).

**Over time.** The same train and passenger figures in 15-minute bins of planned
time, drawn as lines with S, T_in, E and R marked. A rolling punctuality share
is one of the lines, so the measure of the initial proposal stays visible.

**Baseline comparison.** The baseline is the same case without the switch. The
comparison accepts occurrences that exist only in the scenario run when their
service belongs to the activated variant, and lists them as added; suspended
occurrences compare as not available, as cancellations do today.

**Data that the results need.** `DelayRunSnapshot` (`diagrams/RunResults.h:171-186`)
gains the switch windows and the ids of the variant services, and the completed
run gains one record per journey (planned departure and arrival, simulated
arrival, outcome, replanned), since today only totals reach the analysis.

**UI.** A **Transition** tab in the Delay analysis window shows the phase table
and the lines; its export writes `transition_phases.csv` and
`delay_over_time.csv`. The tab appears only for runs with a switch.

## The initial proposal, reviewed

| Position | Verdict |
| --- | --- |
| A variant is a named set of services in `services.json` that a scenario activates with a window | Kept, with the four rules of section 1: `replaces`, build only in the window by first planned departure, end at the last stop, no passenger legs on variant services |
| The switch is a scenario window, optionally tied to an incident | Kept without the tie. Incident times are fixed, so the tie adds a reference but no behaviour, and the window usually differs from the incident |
| Trains on the network finish their service unless a transition rule says otherwise | Changed. Finishing is wrong for a train whose path crosses the closure: it would stand at the closed signal for the whole window (`Signalling.cpp:3299-3330`), often blocking the loop the variant needs. The default ends such a train at the last stop before the closure. Continuing as a variant service is the short-turn handover of #1551, not a #1549 connection, which requires the station to be the last stop of the old service |
| Passengers see the new plan from an announcement time, default the switch time | Kept. The router needs a visibility time per train, since it holds every train from the first step |
| Metrics per phase before, during, after recovery; recovery ends when a rolling punctuality window returns to the baseline level | Changed. Two transition phases are added, since the transitions are what the research is about. Recovery is defined per call against the baseline instead: the baseline must be free of incidents and entrance delays (`DelayAnalysis.cpp:375-378`), so its punctuality is normally 100 %, and on a line like Paimpol an hour holds two final arrivals, so a rolling share jumps in large steps and depends on the window length |

## Scene format and compatibility

The proposed keys, all optional:

```json
{
  "services": [
    {"id": "W-PG", "timetable": "closure-pontrieaux-lancerf", "route": "route13", "composition": "Draisy", "stops": []}
  ],
  "timetables": [
    {"id": "closure-pontrieaux-lancerf", "name": "Closure Pontrieaux to Lancerf", "replaces": ["R-GP", "R-PG"]}
  ]
}
```

```json
{
  "timetable_switches": [
    {
      "id": "switch-closure",
      "timetable": "closure-pontrieaux-lancerf",
      "start_seconds": 4200,
      "end_seconds": 14400,
      "announce_seconds": 3000,
      "transitions": [
        {"service": "R-GP", "occurrence": 2, "end_at_station": "Pontrieaux", "continue_as": {"service": "W-PG", "occurrence": 1}}
      ]
    }
  ]
}
```

`timetables` sits next to `services` in `services.json`; `timetable_switches`
sits next to `measures` in a scenario of `scenarios.json`. In the first
implementation a scenario has at most one switch at a time; two switches may follow each other
but not overlap.

Following the [compatibility boundary](scene-model.md#compatibility-boundary)
and the rule in [Scene versions in use](scene-model.md#scene-versions-in-use):
release 1.2 reads `services.json` and `scenarios.json` without complaint about
unknown keys, would run every variant service in every scenario, ignore the
switch and drop all of it on save. That changes what a run does, so a case with
a variant or a switch raises the schema version. Release 1.3.0 already uses
schema 3 for station minimum dwells and rolling stock connections, so these
keys take the next unreleased number, 4. A case
without these keys keeps its current number and its results stay byte-identical.
No migration is needed, since older cases simply have no variant. The bundle
version does not change.

Other consequences:

- Validation: unknown references (`scene.ref.unresolved`); a switch whose end is
  not after its start (`scene.timetable.window`); an announcement after the
  start, until the supervisor decides otherwise (`scene.timetable.announce`);
  overlapping switches (`scene.timetable.overlap`);
  `replaces` naming a variant service (`scene.timetable.replaces`); a passenger
  leg on a variant service (`scene.timetable.passenger_leg`); a transition of a
  train that the variant does not replace or that does not leave before S, a
  station that is not a later stop of the service, or a `continue_as` train that
  is not of the variant, does not start there or does not leave in the window
  (`scene.timetable.transition`). The handover checks of #1549 and #1551
  (platform, start) apply at run start.
- Reference rewrites and delete checks (`SceneReferences.cpp`) cover the new
  references to services, variants and stations.
- Legacy export leaves variants and switches out with the warning
  `scene.export.compatibility`, as it does for connections.
- The railML import reads one operating period
  (`scene/RailmlImporter.cpp:2671`); importing other periods as variants is a
  possible later step, not part of this plan.

## Implementation phases

Each phase can be built and tested on its own. The follow-up issues hold the
details.

1. Variants in the case: model, reader, writer, validator, schema, Services dock
   field; the builder leaves variant services out of every run. Done (#1620):
   `timetables` and the service key `timetable` raise the schema to 4. The
   Services dock has a Timetable field, a timetable filter above the list and a
   Timetable variants tab. Rolling stock connections, measures, breakdowns and entrance
   delays may name a variant service; while no run builds it, the builder drops
   the whole turnaround, split or join that it takes part in, so each regular
   train of it runs on its own, and the other records apply to no train.
2. The switch in a scenario: window, suspended occurrences, variant services
   built in the window and ending at their last stop, the default transition
   rule, `MeasureSource::TimetableSwitch`, Scenarios dock tab. Done (#1621):
   `timetable_switches` in a scenario raises the schema to 4. One helper,
   `sceneOccurrenceBuilt` (`scene/SceneModel.h`), decides which occurrences a
   run of a scenario builds; the builder, the run selection and the occurrence
   preview use it. The builder records each switch in
   `SimulationRun::timetableSwitches` (`RunTimetableSwitch`) with its suspended,
   variant and old-plan trains. `applyTimetableSwitches`, after the due measures
   in each step, cancels a suspended occurrence before it enters, at S or when it
   is due to enter if that is earlier, since the issue asks for a cancellation
   before entry; with an announcement time (phase 4) that becomes the earlier of
   A and the entry. At the first step at or after S it applies the default
   transition once: an old-plan train that is on the network or due to enter and
   whose remaining route crosses a section that a track closure closes in that
   step ends at the last stop where it can end before the first closed section;
   a train with no such stop finishes and gets no record. A run that ends at the
   end of its route also counts a closed section into which another route leads
   on from its last section, since the train would stand before it and block the
   line. Rolling stock connections, transfer connections and entrance delays of
   a variant service apply to the occurrences that a switch builds. A
   turnaround, split or join with a suspended occurrence is dropped, so the
   train that would have formed it ends its run as planned and frees its
   platform. The Scenarios dock has a Timetable switches tab with a button that
   copies the times of a track closure.
3. Explicit transition rules and handovers into the variant (after #1551), and
   the return through #1549 connections. Done (#1622): a switch lists
   `transitions`, each for one old-plan train with `end_at_station` (a later stop
   of its service or `next`) and an optional `continue_as`, a variant train of
   the switch that starts at that station in the window; `next` cannot continue.
   The builder stages them in `RunTimetableSwitch::transitions`, checks each
   continuation with `shortTurnLayoutRefusal` at run start and lets its variant
   train enter no earlier than S. At the first step at or after S,
   `applyTimetableSwitches` applies the rules before the default rule, which
   skips their trains. A continuation is a short turn through `applyMeasure`
   with the turnaround of the case. When it is refused at S, for example
   because the train has passed the station, the rule still ends the train there
   and the variant train runs on its own, as the return of a refused short turn
   would; the variant train is therefore not built as a train of its own only
   while the handover holds. The return at E needs nothing new: an ordinary
   #1549 connection from a variant service to a regular one links only when the
   switch builds the variant occurrence, so a run without the switch drops it.
   The Timetable switches tab lists the rules of the selected switch.
4. The announcement time for passengers. Done (#1623): `announce_seconds`,
   at or before S, which the writer leaves out when it equals S. The builder
   records it in `RunTimetableSwitch::announceSeconds`, S without the key.
   `applyTimetableSwitches` cancels a suspended occurrence at the earlier of A
   and its entry. The passenger router builds each variant train without a
   boardable stop and opens its stops at A, before the passengers who waited for
   a cancelled suspended train plan again in that step, so they can take the
   variant trains. In the same step the passengers who wait at a station where
   an announced train halts are offered an earlier plan, as for a late train,
   with the event reason `timetable_switch`. A run without the key behaves as
   one announced at S.
5. The transient analysis: phases, recovery, baseline comparison, lines over
   time, the Transition tab and its CSV files. Done (#1624): the pure module
   `diagrams/TransitionPhases.h` computes the phases of each switch
   (`analyseTransitions`) and the 15-minute bins (`delayOverTime`) from a
   `DelayRunSnapshot` and its `compareAgainstBaseline` result, with the
   recovery threshold `kRecoveryThresholdSeconds` (180 s). `captureCompletedRun`
   keeps each switch as a `TimetableSwitchResult` (window, variant service ids,
   suspended trains, and the cut-short trains: the effects of the switch's
   measures with a station) and one 12-byte `PassengerJourneyRecord` per journey
   (planned departure, the `Delay` of `PassengerJourneys.txt`, completed, no
   route, replanned); a run without a window does not capture them. The
   comparison accepts the trains of the variant services of a switch as "Not
   run in baseline" and marks its suspended occurrences `DelayChange::Suspended`,
   both out of the sums. The Delay analysis window adds the Transition tab for
   a run with a switch ([How delays are calculated](../guides/delay-analysis.md#transition)).
   It departs from section 5 as follows. T_in is the latest end of the runs
   that the switch cut short, since no transition hands a train over yet.
   Recovery and the search for R start at the later of E and T_in. A regular
   arrival is one of an occurrence that is neither a variant train nor
   suspended nor cut short, and only arrivals that the baseline reaches are
   judged, so a train that the switch ended, or an arrival after the end of the
   baseline run, cannot keep R from being found. The phases of a switch end
   with the run or where the next switch starts, and before of a later switch
   starts at R of the previous one. Variant trains reuse "Not run
   in baseline" instead of a new "added" change, and the journey record keeps
   the delay instead of the planned and simulated arrival.
6. A Paimpol closure case. Done (#1625): the committed case
   `Scenes/Paimpol_closure` and `test_paimpolclosure`, which runs it and checks
   the figures of the [Paimpol example](#paimpol-example).

## Paimpol example

The committed case `Scenes/Paimpol_closure` runs this example. Its scenario
`regular` is the delay baseline, and its scenario `closure` closes the line and
switches the timetable. `test_paimpolclosure` runs both. It checks the trains
that the switch suspends and cuts short, the trains that the transitions and
connections form, that the regular trains and the shuttles arrive at most 90 s
late, S, E, the range of T_in, that R is not found, and relations between the
passenger figures. It prints S, T_in, E and R, the figures of the phase table
below and the passenger totals of both runs. The times of single trains and the
passengers left behind come from the output files of headless runs of the two
scenarios (`Events.csv`, `RollingStockHandovers.txt`, `StationStops.txt`).
Figures marked *modified copy* come from such a run of a copy of the case with
the change that the text names. The section was first written on paper; where
the run showed otherwise, the paper statement is corrected and marked
**Corrected**.

**The case.** A copy of Paimpol with base time 07:00:00, a run to 13:00 and an
hourly timetable of six trains each way: R-GP leaves Guingamp at hh:03 and R-PG
leaves Paimpol at hh:05, with the planned times of Guin-Paim-ALL-STOPS-1 and
Paim-Guin-ALL-STOPS-2. They cross at Pontrieaux (hh:32 to hh:34). The
infrastructure, the stations, the rolling stock (one Draisy unit of 46 m with
600 places) and signalling level 0 are those of Paimpol. The demand is the
origin-destination matrix of Paimpol, 4674 journeys, spread evenly over 07:00
to 12:00 instead of one hour; the 188 named passengers of Paimpol are left out.
The passengers have no mass (`passenger_mass_kg` 0), because the planned times
are those of empty trains.

- **Corrected: running times.** The planned times are about 85 s too short for
  R-PG between Pontrieaux and Guingamp, and R-GP loses about 30 s between
  Guingamp and Tregonneau_Squiffiec. With the minimum dwells of the old
  services, which equal the planned dwells, nothing absorbed this (*modified
  copy*): R-PG 07:05 reached Guingamp at 08:02:18, R-GP 08:03 waited for it on
  the single track and left 83 s late, and the delay grew by about 30 s an hour,
  to 196 s for R-GP 12:03. The case therefore sets the minimum dwell at
  Tregonneau_Squiffiec to 30 s, so that the planned stops of 120 and 150 s there
  hold recovery time. R-PG then reaches Guingamp at hh:01:29, R-GP 08:03 and
  later leave 24 to 34 s late, and no arrival of the regular run is more than
  63 s late.
- **Corrected: platforms.** A train formed by a turn stands on the other side
  of the stop from the train that formed it, so the footprint check of a
  connection passes only where one section reaches 46 m past the stop on both
  sides. At Pontrieaux only platform 2 has that room (section 1-B1); platform 1
  lies 26 m from the end of 72-B0. R-GP and the west shuttle therefore use
  platform 2 there and R-PG platform 1. At Lancerf neither platform has the
  room: platform 1 lies 40 m from the end of 103-B0 and platform 2 20 m from the
  switch. The east shuttle turns on platform 1, and its route to Paimpol starts
  at 104-B0, so the 6 m of the unit that stand on 103-B0 are not on its route
  and the check passes; with 103-B0 in the route it warns. R-PG uses platform 1
  at Lancerf and Paimpol to match. R-GP runs on route4 (platform 2 everywhere)
  and R-PG on route7 (platform 1 everywhere).
- **Routes of the shuttles.** W-PG runs on route13 (Pontrieaux platform 2,
  Tregonneau_Squiffiec platform 2, Guingamp platform 1) and E-PL on route7,
  routes of Paimpol that run on past the closure. Two routes are added, each a
  part of route0:
  - route16, from 104-B0 at Lancerf platform 1 to Paimpol platform 1, for E-LP,
    because of the footprint check above. With E-LP on route0 the check warns at
    E-PL-to-E-LP.
  - route15, from Guingamp platform 1 through Tregonneau_Squiffiec platform 1 to
    Pontrieaux platform 2, for W-GP. With W-GP on route0 as well (*modified
    copy*), W-GP 08:45 waits at Tregonneau_Squiffiec from 08:59 until W-PG
    08:42, on route13, has ended its run at Guingamp at 09:11, and reaches
    Pontrieaux 709 s late; W-GP 09:45 does the same. This happens with or
    without the track closure, and only when one route starts before the first
    stop of its train (route13, from Paimpol, for W-PG) and the other runs on
    past the last stop of its train (route0 for W-GP) (#1637). Since the fix of
    #1637 the shuttles also cross on time with W-GP on route0: W-GP 08:45
    reaches Pontrieaux at 09:14:22, 16 s late, as on route15. The case keeps
    route15.

  **Corrected:** the first run of the case also held shuttles on whole routes
  until the closure ended, because the check of the single-track zones looked
  for closed sections up to the end of the route, not up to the stop where the
  run ends. With the shuttles on whole routes (*modified copy*), W-GP 08:45
  reached Pontrieaux at 11:29 and E-PL 08:45 reached Lancerf at 11:06. #1635
  fixed that.

**Disruption.** `track-closure` closes the sections 75-B0 to 102-B0, between
the switches east of Pontrieaux and west of Lancerf, with the halts Frynaudour
and Traou_Nez, from 08:10 to 11:00. `switch-closure` switches to
`closure-pontrieaux-lancerf` for the same window and announces it at 07:50;
these are the numbers of the JSON example above. At 08:10 the closed section is
clear: R-GP 07:03 left Lancerf at 07:50 and R-PG 08:05 reaches Lancerf at
08:11.

**Disruption timetable.** Two shuttles, each ending at its last stop, and no
bus between Pontrieaux and Lancerf:

- West, two units crossing at Tregonneau_Squiffiec at hh:57 to hh:59: W-PG
  leaves Pontrieaux at 08:42, 09:42 and 10:42 and reaches Guingamp 28 minutes
  later; W-GP leaves Guingamp at 08:45 and 09:45 and reaches Pontrieaux
  29 minutes later.
- East, one unit: E-LP leaves Lancerf at 08:25, 09:25 and 10:25 for Paimpol;
  E-PL leaves Paimpol at 08:45 and 09:45 for Lancerf.

**Which trains run.** R-GP 09:03 and 10:03 and R-PG 09:05 and 10:05 are
suspended and cancelled at 07:50, so passengers who planned on them plan again
from then. The ten shuttle trips run, none more than 55 s late. R-GP 11:03 and
R-PG 11:05 run.

**Rolling stock.**

- R-GP 08:03 left Guingamp 29 s late and was between Gourland and
  Tregonneau_Squiffiec at 08:10. Its path crosses the closure, and its
  transition rule ends it at Pontrieaux, which it reached at 08:32:21. Its unit
  became W-PG 08:42 at 08:34:22, after its stop there.
- R-PG 08:05 ended at Lancerf at 08:11:21 and continued as E-LP 08:25. That unit
  is the east shuttle until E-LP 10:25 reaches Paimpol at 10:31 and forms R-PG
  11:05 through a #1549 connection.
- R-PG 07:05 reached Guingamp at 08:01:29, before the switch; a connection makes
  it W-GP 08:45. The west units alternate through connections at Guingamp and
  Pontrieaux: W-PG 08:42 forms W-GP 09:45, W-GP 08:45 forms W-PG 09:42 and
  W-GP 09:45 forms W-PG 10:42.
- **Corrected:** the paper let W-PG 09:42 form R-GP 11:03 and W-PG 10:42 form
  R-GP 12:03. A service has one route, so its trains start on one platform. R-PG
  reaches Guingamp shortly before R-GP leaves, so R-GP leaves from platform 2,
  while W-PG ends on platform 1, where W-GP starts. W-PG 09:42 and 10:42
  therefore leave the network at Guingamp, as every R-PG does, and R-GP 11:03
  and 12:03 enter as regular trains.
- Both transitions and the six connections pass the platform, footprint and
  short-turn checks. Validation warns once (`scene.connection.entry_time`):
  R-PG 11:05, which a connection forms, ignores the entry time of R-PG. The
  other R-PG trains need it to take passengers at Paimpol.

**Figures of the run.** S is 08:10:00 (4200 s), T_in 08:34:22 (5662 s) and E
11:00:00 (14400 s). There is no R: the timetable did not recover before the run
ended at 13:00, so recovery lasts to the end and After is empty. Per phase,
with delays of arrivals against their plan and passenger figures by planned
departure:

| Phase | Planned time | Trains (run) | Arrivals | Mean / largest delay | At most 3 min late | Additional delay | Journeys | Completed | Replanned | Mean journey delay | Passenger-hours lost |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Before | 07:00 to 08:10 | 4 (4): 2 cut short | 19 | -8 / 49 s | 100 % | 0 s | 1134 | 1088 | 583 | 5010 s | 1515.5 |
| Transition in | 08:10 to 08:34:22 | 3 (3): 2 cut short, 1 formed | 6 | -14 / 53 s | 100 % | -3 s | 378 | 369 | 23 | 577 s | 59.4 |
| Disruption | 08:34:22 to 11:00 | 15 (9): 4 suspended, 2 cut short, 9 formed | 27 | 5 / 55 s | 100 % | - | 2267 | 2034 | 605 | 1141 s | 646.3 |
| Recovery | 11:00 to 13:00 | 6 (5): 1 suspended, 2 formed | 34 | 523 / 892 s | 17 % | 561 s | 895 | 696 | 232 | 1353 s | 269.8 |

A train counts in every phase in which it has a planned call, so the two trains
cut short count in all three of the first phases. Over the whole run, 4187 of
the 4674 journeys completed, 487 were still under way at 13:00 and 1443 were
planned again, with a mean delay of 2133 s and 2491.0 passenger-hours lost. In
the regular run 4632 completed and 42 were under way, with a mean delay of 7 s
and 21.6 passenger-hours lost. No journey ended without a route in either run.
The passenger figures depend on the routing of the passengers and change with
it.

**What the figures show.**

- Before (to 08:10): regular trains on time, largest delay 49 s.
  **Corrected:** the paper expected the passenger loss in the disruption. By
  planned departure, 1515.5 of the 2491.0 passenger-hours fall before S: the
  journeys planned before 08:10 include those on R-GP 08:03 and R-PG 08:05 past
  the closure, whose passengers alight at Pontrieaux or Lancerf and wait for the
  trains after 11:00 (open question 5).
- Transition in (08:10 to 08:34:22): two trains cut short. **Corrected:** T_in
  minus S is 24 minutes 22 seconds, not about 22, since T_in is when R-GP 08:03
  hands its unit to W-PG 08:42, two minutes after it reached Pontrieaux.
- Disruption (to 11:00): as expected, the shuttles run on time, so train
  punctuality alone looks perfect, and the loss shows in the passenger figures.
  **Corrected:** no journey gives up with no route. The passengers wait for the
  trains after 11:00, and 487 journeys are still under way when the run ends.
- Recovery (from 11:00): as expected, the timetable does not recover before
  13:00. W-PG 10:42 reaches Guingamp at 11:10:33, and R-GP 11:03 leaves at
  11:13:33, 633 s late. **Corrected:** the paper expected about 7 minutes, with
  R-GP leaving when W-PG arrives. R-PG 11:05 waits for it at Pontrieaux and
  reaches Guingamp 703 s late, so R-GP 12:03 leaves 688 s late. R-GP 11:03 and
  R-PG 11:05 also fill up and leave passengers behind at seven stations, 923
  refused boardings in all. The arrivals of recovery are 523 s late on average
  and 561 s later than in the regular run.
- **Corrected:** without the 10:42 shuttle R does not equal E. In a *modified
  copy* with two W-PG trips, R-GP 11:03 leaves 41 s late, but it is the first
  train through Frynaudour and Traou_Nez since 08:10. It takes on 183 and 101
  passengers there, its stops grow by 131 and 68 s, and it reaches Lancerf 268 s
  later than in the regular run. R-PG 11:05 is full at the two halts and leaves
  295 passengers behind there. R is then 12:57:55, the last regular arrival of
  the run (R-PG 12:05 at Gourland); the arrivals of recovery are 90 s late on
  average and 79 % of them within 3 minutes.
- Against the baseline: the trains from 11:03 on show the additional delay of
  recovery, the suspended trains compare as "Suspended" and the shuttles as "Not
  run in baseline".

## Open questions for the supervisor

1. **Fleet.** Is it acceptable that trains appear at their first stop and leave
   at their last, with continuity only where connections are given? Or should
   the case check that every variant train has a unit, as a warning?
2. **Replacement buses.** Should passengers be able to cross a closure by bus (a
   timed link between two stations in the router), or is "no route, wait or give
   up" enough for the research?
3. **Information.** Should passengers know the end time E in advance (planned
   closure) or learn it only later (unplanned disruption)? May the announcement
   come after the switch?
4. **Recovery.** Is "every later regular arrival within 3 minutes of the
   baseline" the right definition, and is 3 minutes the right threshold?
5. **Phase assignment.** Group calls and journeys by planned time, as proposed,
   or by simulated time? By planned departure, most passenger-hours lost in the
   Paimpol run fall before S ([Paimpol example](#paimpol-example)).
6. **Switching by hand.** Do dispatcher experiments need a switch during a run,
   or are switches defined in the scenario enough?
7. **Scope of a variant.** Does one variant per closure, replacing a listed set
   of services, match practice (as pre-made contingency plans for a blocked
   section do), or are combinations of variants needed?
