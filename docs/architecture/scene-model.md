# V1 Scene Model

V1 is a directory of canonical JSON files. It is the only normal GUI, CLI,
preview, and simulation input:

```text
legacy case -> explicit SceneImporter -> canonical SceneModel
canonical files -> loadScene -> validation -> editor/preview
canonical model -> native infrastructure + operations -> simulator
canonical model -> explicit SceneExporter -> legacy interoperability files
```

[`DispatchController::prepareScene`] is the shared native setup seam. It consumes
the loaded model through the infrastructure/signalling and operations builders
and prepares runtime output directories. Neither builder opens provenance files
or consults an `Input/` tree.

The infrastructure builder checks the whole scene before it writes to the
run. If it still finds an error while it builds the runtime, it puts the
previous infrastructure back, so a build that returns an error leaves it in
place. Only the single-track locks of a run are cleared, as at the start of
every build.

## Canonical directory

| File | Role | Input status |
| --- | --- | --- |
| `scene.json` | schema version, identity, units, base time, simulation settings, and optional import report | required |
| `infrastructure.json` | tracks, nodes, arcs, blocks, and connections | required |
| `stations.json` | stations, positions, platforms, platform nodes, and optional minimum dwells | required |
| `signalling.json` | signals, routes, signalling areas, dependencies, single-track restrictions, and station boundaries | required |
| `rolling_stock.json` | train units, physical data, traction curves, and compositions | required |
| `services.json` | services, explicit route/composition links, stops, planned times, dwell, repetition, and rolling stock connections | required |
| `scenarios.json` | default scenario, named scenarios with their optional signalling level and safety margin, incidents, entrance delays, dispatching measures and timetable switches | optional on load; always written by `SceneWriter` |
| `passengers.json` | passenger journeys and legs | optional |
| `views.json` | optional track levels, double switch drawing and station display geometry; consumed only by preview/runtime layout | optional |

The six required files are the files needed for structural loading. A scene
may therefore load without scenarios or passengers; the writer creates a
baseline `scenarios.json` even when there are no named scenarios. Runnable
validation additionally requires populated infrastructure, routes, rolling
stock, services, and positive simulation duration.

The writer emits JSON with four-space indentation, sorted keys, and a final
newline. It omits optional keys that are absent, always writes `scenarios.json`,
and writes `views.json` and `passengers.json` only when the scene has views or
passengers. A committed file in another form is rewritten by the next save. A
scene that this version of the writer has saved gives the same bytes when it is
loaded and saved again.

Each key of the scene files is written in one place and read in one place.
`SceneWriter.cpp` has an encoder for each file (`encodeSceneMetadata`,
`encodeInfrastructure`, `encodeStations`, `encodeSignalling`,
`encodeRollingStock`, `encodeServices`, `encodeScenarios`, `encodeViews` and
`encodePassengers`), and `SceneFieldReader.cpp` has a decoder for each file
(`decodeSceneMetadata`, `decodeInfrastructure`, `decodeStations`,
`decodeViews`, `decodeSignalling`, `decodeRollingStock`, `decodeServices`,
`decodeScenarios`, `decodeHistoricalIncidents` for `incidents.json` and
`decodePassengers`). `loadScene` in `SceneModel.cpp` reads and parses the
files, gives each file its own `SceneFieldReader` and calls the decoders in that
order. It also makes the checks that span files: it decodes `views.json` after
the tracks and stations that the views name, and `incidents.json` only when the
case has no `scenarios.json`; with both files it warns that `incidents.json` is
ignored. The importer fills a [`SceneModel`] and
hands it to `replaceSceneDirectory`, which writes, loads back and publishes it
as `saveScene` does, so an imported scene has the form of a saved one. Unlike a
save, it replaces a folder at the destination with everything in it and keeps
the default mode of a new folder.
The exporter writes the items of its area sidecar with `encodeSignallingArea`,
and the importer reads them with `decodeSignallingArea`. The settings sidecar
holds `base_time` and `simulation_settings` as `encodeSceneMetadata` writes
them, and the importer reads its settings with `decodeSimulationSettings`, the
decoder that `decodeSceneMetadata` uses for `scene.json`, so both read every
setting.

`test_scene_codec_contract` (`tools/e2e/test_scene_codec_contract.py`) fails when
a key of the scene files is written outside `SceneWriter.cpp`, is read outside
`SceneModel.cpp` and `SceneFieldReader.cpp`, or when a file in `scene/` includes a
header of `simulation/`. It lists its exceptions with their reasons:
`SceneBundle.cpp` and `SceneCompatibility.cpp` read `schema_version` and
`saved_with_app_version` before the loader runs, and `SceneExporter.cpp` and
`SceneImporter.cpp` handle `signalling_areas` as the top-level key of the area
sidecar of a legacy folder and `base_time` as a key of the settings sidecar. The limits of the native runtime, which the validator
and the builders check against, are in `scene/RuntimeLimits.h`.

Rolling stock connections may carry a front-first `part` position. `sceneRollingStockComponents` groups their expanded occurrence links by arrival end and departure start, keeping consecutive handovers separate. It identifies turnarounds, splits, joins and invalid many-to-many groups, and resolves the longest minimum time using the default for that kind. The native builder executes one handover per component, with the parts ordered in the direction of travel on each side.

## Model ownership

`SceneModel` owns the canonical values, not a second flat copy of legacy
incidents. Incidents, entrance delays and dispatching measures belong to a
[`SceneScenario`]; the selected scenario is identified by `default_scenario_id`.
A measure (`SceneMeasure`) is not an incident: it is an answer to a disruption,
such as the cancellation of a service from a time, completely or from a station
on, and it has its own `measures` list next to `incidents`. The writer leaves
the list out of a scenario that has none. A timetable switch
(`SceneTimetableSwitch`) makes the scenario run a timetable variant for a window
of the run; the scenario keeps them in `timetableSwitches`, which the writer
leaves out when empty. A scenario can also replace the level of the signalling
areas (`signallingLevel`) and the kind of safety margin (`safetyMarginKind`) of the
case. `sceneAsRunByScenario` makes the copy of the model with both applied, which
`DispatchController::prepareScene` runs and the legacy export writes. `sourceFiles`, the scene files present at
load or save, is derived and not saved. The Loaded Data tree is not part of the
model: `buildLoadedDataSummary` in `scene/LoadedDataSummary.h` derives its rows
from the model, its source files and the diagnostics of validation, and
`ValidationPanel` builds them again each time it writes the tree. Each row has a
`SceneLoadedStatus`, which the tree shows as `OK`, `Not present`, `Warning` or
`Invalid`. Loaded-data navigation targets point only to
existing editors and are not part of the canonical schema. `import_report` is
the persisted conversion summary, with
one row containing `category`, optional `source_file`, `source_count`,
`converted_count`, `skipped_count`, and `unresolved_references`.

The scene-level simulation settings are deliberately small: `base_time`,
`simulation_settings.duration_seconds`,
`simulation_settings.buffer_time_seconds`, and
`simulation_settings.recovery_time_percent`, the optional
`simulation_settings.passenger_max_transfers`, the optional
`simulation_settings.passenger_walking_seconds_per_platform`, the optional
`simulation_settings.passenger_late_threshold_seconds`, the optional
`simulation_settings.passenger_no_route_wait_seconds`, the optional
`simulation_settings.passenger_mass_kg` and
`simulation_settings.passenger_brakes_adapt_to_load` (the mass of a passenger on
board and whether the brakes keep the deceleration of the empty train, which the
writer leaves out while they have their defaults of 75 kg and `false`), the optional
`simulation_settings.passenger_demand_arrivals`, the optional
`simulation_settings.passenger_platform_capacity_limit`, the optional
`simulation_settings.passenger_history` (`on` by default, or `off`: whether a run
records what each passenger does and writes `PassengerEvents.txt`, or `off`, which
also removes the `PassengerEvents.txt` of an earlier run from the output folder; the
writer leaves it out while `on`), the optional `connection_hold_max_s`, the max
transfer connection time, which the writer leaves out at its default of 180 s
(the keys `connection_holding` and `connection_hold_min_passengers` of older
cases are read and dropped, see Transfer connections below), the optional dwell
control settings (`dwell_control`, `dwell_control_min_s`,
`dwell_control_max_hold_s`, `dwell_control_headway_fraction`,
`dwell_control_late_threshold_s`, `dwell_control_services` and
`dwell_control_stations`), which the writer leaves out while they have their
defaults (off, 20 s, 60 s, 0.8, 60 s and two empty lists), the optional weights
of the route choice of passengers (`passenger_in_vehicle_weight`,
`passenger_waiting_weight`, `passenger_walking_weight`,
`passenger_transfer_penalty_seconds` and `passenger_crowding_weight`, which the
writer leaves out while they have their defaults of 1, 1, 1, 0 s and 1), the optional passenger dwell keys
(`passenger_dwell_coefficients` and the three crowding thresholds), which
the writer leaves out while they are absent, and the optional settings of levels 3
and 4: `virtual_coupling_distance_m`, `virtual_coupling_speed_tolerance_ms`,
`end_of_authority_margin_m`, the list `virtual_coupling_services` and the safety
margin keys `safety_margin_kind`, `safety_margin_time_gap_seconds`,
`safety_margin_delay_seconds` and the five of the kind `"dynamic"`
(`safety_margin_communication_delay_seconds`,
`safety_margin_control_delay_seconds`, `safety_margin_odometer_error_m`,
`safety_margin_odometer_error_share` and `safety_margin_gnss_error_m`), which the
writer leaves out while they have their defaults (30 m, 0.278 m/s, 50 m, an empty
list, `"fixed"`, 1 s, 0.5 s, 1 s, 1 s, 5 m, 0.05 and 0 m). The operations builder
copies them into `InitialParameters`, so a run reads them from
`SimulationRun::settings` and not from the scene. The control delay goes to each
train instead (`Train::controlDelaySeconds`), because a train unit can have one of
its own: `buildSceneComposition` takes the longest control delay and the lowest
emergency deceleration of the units of a composition. Legacy case
counts, GUI flags, output paths, and network feature flags are not scene-model
settings.

Passenger dwell uses the busiest door's combined boarding and alighting time,
plus the fixed stop time. `Train::computePaxDependentDwellTimeAtStations`
computes `B * (beta2 + beta3 * delta1 + beta4 * delta2)` plus
`A * (beta5 * exp(-beta6 * A_speedup) + beta7 * delta3)` for each door,
where `A_speedup = min(A, 1 / beta6)` when `beta6 > 0` and `A_speedup = A`
otherwise. This floors the time per alighting passenger at `beta5 / e` for
positive beta6 so that total alighting time does not fall as A grows. The
crowding flags use the thresholds of the run. The defaults are the Santiago de Chile metro
calibration in `scene/PassengerDwellModel.h`; the formula, thresholds and
references are in the [scene schema](../guides/scene-schema.md#servicesjson).
The boarding capacity during a shortened dwell divides the time remaining
after the fixed and alighting times by the full boarding cost per passenger.
Boarding splits are drawn for all cars before alighting splits, preserving
the random stream across dwell calculations.

With weights other than the defaults a passenger compares routes by their cost
(`passenger_routing::CostWeights`), and a waiting passenger changes to a new
plan when a prediction changes and the new plan costs more than 60 s less
(`PassengerJourneys::kSwitchMarginSeconds`). With
a waiting weight above the walking weight, walking to another platform for a
train that leaves later can cost less than waiting for the planned train, so a
waiting passenger may walk to another platform and walk back when the
predictions change again. Under those weights each walk is the cheaper choice,
and the router does not prevent it.

Services keep physical and traction provenance explicit. A train unit's
`source.data_file` and `source.traction_file` are independent relationships;
the model does not infer one from a filename such as `LITRA` or `T_...`.

Service stop input uses `planned_arrival_seconds` and
`planned_departure_seconds`. Each is independently optional on every stop.
Legacy timetable sentinels such as `-1` become absent planned fields; they
are not converted into simulation results. An incomplete intermediate
schedule may produce a validation warning, but departure omission is not
restricted to the last stop. Dwell and repetition remain planned input as
well.

Planned times on the route must be finite, non-negative and ordered, including
arrival-only rows. Explicit entry must precede the first known route event.
Without explicit entry, the native first-departure rule permits an earlier
origin arrival for pre-departure dwell. Invalid numbers and chronology block
Run; incomplete intermediate departures and insufficient dwell windows remain
warnings for historical schedules. These checks do not predict physical running
time. Inert off-route context retains historical finite negative offsets.

A station may give its calls a minimum dwell (`minimum_dwell_seconds`, with a
reason and services excepted from it). The operations builder resolves it once
per stop of a train: the planned dwell of the stop becomes the longer of its
`dwell_seconds` and the minimum of the station (`sceneStopDwellSeconds`), unless
the service is excepted. The runtime, dwell control and the passenger dwell
therefore see it as the planned dwell and need no rule of their own; a train
that passes the station has no stop there. Planned times are not moved: the
validator warns (`scene.station.minimum_dwell.late`) when a planned stop is
shorter than the minimum. The timetable editor and the Timetable result table
mark the calls whose dwell the minimum made longer; the result files are
unchanged.

Validation also warns, once per route and composition used by a service, when
arcs of the route are steeper than the composition can brake on or start on
(`scene.route.gradient.steep`). The warning does not block Run.

Runnable validation also warns, once per single-track restriction, when its
start, end or protected blocks have no signalling level
(`scene.single_track.no_effect`): the restriction then has no effect at run
time. The warning does not block Run.

The stop list is authoritative: empty means no scheduled calls, regardless of
the historical `through` field. Nonempty stops are never discarded because that
field is true. Canonical input/output retains the field for compatibility;
legacy export writes the actual stop rows or an empty timetable, which import
recognizes as a through service.

Each service also has a unique canonical `id` and an optional
`operating_code`. The latter defaults to the ID and preserves the active train
identity consumed by the existing simulator. It is intentionally not required
to be unique: Milano-Brescia contains distinct service definitions sharing
codes `9707` and `9709`. `performance_percent` defaults to `100.0` and must be
finite in `1..100`; `maximum_speed_kmh`, when present, is a positive finite
service cap in km/h. The native commanded speed is the composition maximum
limited by that cap, then multiplied by performance; 100% takes the legacy
raw path. Performance also multiplies the track speed limits the train obeys,
including the braking targets taken from them, but not signal speed limits.
Performance does not alter braking, mass, shared composition data, buffer, or
recovery.

The optional service `category` is descriptive metadata, independent of physical
properties, performance, speed limits and stops. Missing values mean no category;
unknown strings survive canonical folder and bundle persistence. Legacy export
cannot represent this field and omits it.

The optional service `visualization_color` is a display colour written as
`#RRGGBB`. It has no effect on the simulation. The model keeps the text as
loaded and the writer omits it when empty. Folder and bundle persistence
preserve it; legacy export omits it. A non-empty value in any other form
gives the warning `scene.service.color.invalid`, which does not block Run, and
the default train colour is used for that service.

Passenger journey windows use absolute seconds from midnight, which the Passengers
dock shows and accepts as a time of day, `HH:MM:SS`. They are not
random passenger draws or simulation results. DAS and RouteChoice CSV files
are read only by explicit legacy import and written only by explicit legacy
export.

The native operations path gives every expanded occurrence the stable identity
`(service id, 1-based occurrence)` and the existing runtime key
`<service id>-<occurrence>`. It uses the canonical service ID for breakdown
targets and passenger legs. A repeated service without a step exposes a
readable base-plus-occurrence operating code; a step is accepted only for a
decimal base (for example `1723`, `1725`, `1727`). An explicit repeat count is
the total occurrence count, including the base, and overrides the duration
horizon; without it, the count is `ceil(duration / headway)`. Entry and stop
offsets remain `(occurrence - 1) * headway`. The canonical service ID never
advances. Repetition keeps the canonical entry in `scheduled_departure_time`,
and `departure_time` starts equal to it. Arrival and departure timetable values
remain independently optional and are staged as runtime `-1` when absent,
including repeated occurrences.

Route descriptions, stop validation and native stop preparation share an ordered
traversal from `SectionInventory`. It follows authored section order, native
direction and overlapping-switch clipping. Stops consume successive real node
visits; shared section boundaries count once, while later visits are retained.
A missing platform resolves only when one reachable platform remains. Explicit
unreachable platforms and exhausted/out-of-order visits block preparation.
Blank-platform rows at stations outside the route remain warning-labelled inert
schedule context for legacy compatibility. No provenance flag distinguishes
imported rows from otherwise identical authored rows.

`sceneRouteStations` lists the stations of a route from that traversal in travel
order, counting consecutive visits of one station once. The service editor's
route choices and the reference-route chooser of the diagrams use it.

`scene/StopInsertion` adds a stop at a chosen position of a timetable without
disturbing the others. `sceneStopInsertionWindow` returns the route visits
that lie strictly between the neighbouring stops: they start after the last
resolved stop before the position and end at the visit of the first resolved
stop at or after it, resolved over the whole timetable. The stations of those
visits, and their platforms, are the choices for the new stop, so a station
whose only visit lies after the next stop is not offered. A stop before the
position that is neither resolved nor off-route context leaves no window and is
named in the result. `insertSceneStop` resolves a copy of the service with the
new stop and inserts it only when the new stop resolves and every stop that
resolved before still resolves to the same route visit; otherwise the service
is unchanged and the error names the stops concerned. Two stops with the same station and platform inside
one window bind to its visits in order. `sceneServiceTraversal` and
`sceneRemainingStopTraversal` build the traversal and the visits left after the
resolved stops before an index.

`scene/SceneReferences` and `scene/SceneIds` hold the id rules of the editors, without Qt.
`sceneDirectDeleteConsumers` lists what still uses a track, node, block, connection, station,
platform, signal, route, train unit, composition or service, so that a delete can be refused with
that list. The `sceneRewrite...References` functions rewrite every reference to an entity after a
rename; the caller renames the entity itself. The `sceneUnique...Id` functions return the base id
when it is free and otherwise the first of `base_2`, `base_3` and so on.

`scene/SectionReference` reads a section reference, a block id or several joined by `/` such as
the two endpoints of a switch transition `@71-B0@-21.235000/@0-B1@-21.252000`.
`parseSectionReferencePart` splits one part into its block id and the offset of an endpoint. The
validator, the editors' reference rules, the importer's check of known blocks and the route token checks
of the importer and the exporter read references with it, so they agree on which parts name a block and
which routes hold a switch transition. Two readers keep their own rules: `mapLegacyBlockReference` in the
exporter, and the overlap rule of `SectionInventory` (`sectionReferences`, `nativeSectionTokens`).
`nativeRuntimeBlockId` gives the runtime id of a block section.

Scheduled entry uses explicit entry time first, otherwise the first finite
planned departure, otherwise zero, plus the repeat offset. Without an entry time
the operations builder starts the train at its first stop, its dwell before the
planned departure, instead of at the start of the route; the conditions are in
[delay analysis](../guides/delay-analysis.md#units-and-the-reference-timetable).
The editor's
in-period count includes entries in `[0, effective duration)`. Configured totals
and selected totals remain separate; this display does not filter runtime
expansion or include scenario entrance delays in the schedule.

Only the selected scenario is applied: an explicit selection wins, otherwise
the exact default is used, with the first scenario used only when no default is
declared. `DispatchController::prepareScene` and
`buildOperationsFromScene` accept a `SceneRunSelection`, a set of
service/occurrence identities. Empty means all; a non-empty selection is
validated, builds only selected trains, and skips delays and passenger legs for
excluded occurrences without modifying the scene. Capacity checks use the
selected train set. Scenario entrance delays are resolved by service,
occurrence, and station; signal failures must resolve to exact runtime
sections. Track closures (`type` `"track_closure"`) close either an explicit
`sections` list or the unique monotonic path between `from_node` and `to_node`
(`resolveTrackClosureSections` in `scene/SectionInventory.h`) over a bounded
period (`end_seconds > start_seconds`), and stage through the same section
blocking path as signal failures. A run closes the sections of
`resolveClosedTrackSections`, which the Scenarios editor preview and the
incident summary also draw from: the resolved sections plus every switch
section over a closed block section (one whose first or second block is that
block, or that a `block_dependencies` entry adds to it). The widening is one
way: closing a switch or crossover section closes only that section, not the
main-line blocks it connects. Releases up to 1.1 refuse unknown incident
types on load, so a `track_closure` incident needs no schema version bump
(`schema_version` stays 1 unless the case also has measures or a breakdown
with `end_at_station`). Legacy export
writes each plain closed section of a track closure as a `signal_failure` row
in `Incidents.txt` with a `scene.export.compatibility` warning, skipping
compound switch sections. A speed restriction (`type` `"speed_restriction"`)
takes the `sections` or `from_node`/`to_node` of a track closure, resolved and
widened the same way, a `max_speed_kmh` above 0 and a bounded period whose
start lies before the end of the run. The builder gives each route copy of a
restricted section a `RouteSpeedRestriction` (`Route::speedRestrictions`) with
its entry and exit in metres along the route, the period and the limit in m/s.
From its start up to its end, every train keeps to the lower of the line speed
and the limit from where its head enters the section to where its tail leaves
it: the braking target of the last arc before the section takes the limit
(`Train::arcEndTargetSpeed`), and the speed limit of each step does as well
(`Train::speedRestrictionLimit`), which records the restriction as a direct
incident of the train when it lowers its speed. A restriction is not foreseen
before it starts; a train that cannot brake to the limit before the section
enters it faster and brakes at its service rate until it reaches the limit.
The limit is not scaled by the service performance of the run. For the
passenger prediction, `liveTrainProgress` gives every run still to make that
crosses a restriction a `RestrictionPassage`: when the head reaches the
stretch and the tail leaves it, counted from the start of the run, and the
seconds the restriction adds. `predictTrainState` adds those seconds to the
run only when the train, on its predicted times, passes the stretch while the
restriction is in effect, and the train is then slowed; otherwise the
restriction changes nothing. Releases up to 1.1 refuse the type on
load, so it needs no schema version bump either. Legacy export skips a speed
restriction with a `scene.export.compatibility` warning, as legacy files have
no temporary speed restriction. Passenger journeys and legs are built in memory, including journeys
with no legs, and their actual planned times are sampled from the canonical
windows using the existing random-number behavior. Platform stopping lists are
populated from the resolved occurrence stops without invoking the
filesystem-era platform loader.

### Edit history

`scene/SceneHistory` keeps whole-scene snapshots for Undo and Redo and has no Qt
dependency. `record` appends a copy of the scene and drops the snapshots after
the current position, so an edit after Undo abandons the Redo branch. `undo`
and `redo` move the position and return the snapshot that becomes the live
scene. Each snapshot carries a label that `record` derives from the counts of
the parts of the scene (`Add service`, `Delete stop`, or `Edit` when the change
is not one part added or removed), the scenarios that differ from the saved
scene, the run selection (the selected scenario and the occurrences left out)
as `keepRunSelection` kept it when the state was last left, the links of the
rolling stock units to their files as `keepTrainUnitSourceLinks` kept them,
which it holds as a `std::any` because it has no Qt, and its memory as
`estimateSceneModelBytes` counts it. That estimate adds up the structs, the
vectors and the strings too long for the string object, so it depends on the
standard library and is a bound, not a measurement.

The history keeps at most 100 undo steps and an estimated 128 MiB. Both limits
are parameters of the constructor. When either is exceeded the oldest
snapshots are dropped; the live one never is, even when it alone is larger than
the memory limit. One position can be marked as saved, by `markSaved` or by
`reset` for a scene that was just opened. The scene is clean exactly when the
position is the saved one. A saved snapshot that is dropped, by the abandoned
Redo branch or by a limit, leaves no saved position, and the scene stays dirty
until the next save. `reset` starts a new history from a scene that was opened,
created or recovered.

## Validation layers

The public validator separates three questions:

- `validateSceneStructure` checks the directory, JSON, required sections, and
  field shape without cross-file semantic checks.
- `validateScene` checks the loaded model: references, identifiers, values,
  timetable consistency, incidents, and other scene relationships.
- `validateRunnableScene` checks the minimum complete model needed for a run.

`validateSceneDirectory` loads and performs semantic validation;
`validateRunnableSceneDirectory` adds runnable-completeness checks. Both run
model validation only when structural loading has no error diagnostics, which
avoids cascaded reference errors from partially parsed files.

## Compatibility boundary

Compatibility is probed from `scene.json` before normal loading. The schema
version describes canonical data; the bundle version describes ZIP transport;
`saved_with_app_version` is descriptive provenance only. A newer schema or
bundle is never downgraded. Older inputs are migratable only through explicit
incremental registry steps; the production registry is currently empty.

An upgrade always writes a copy through private staging and the existing
transactional writer. Before the copy is written, the upgraded scene is loaded
and checked with `validateScene`, the semantic checks and not the runnable
ones. An error stops the upgrade and no copy is written; warnings do not stop
it. The source directory or bundle remains unchanged on success and failure.
Directory scenes and transparent bundles share the same current model, and a
newer EGTRAIN release is required for newer formats.

The loader accepts historical aliases for existing scenes, while the writer
emits only preferred V1 keys. The aliases and their exact mappings are listed
in [Scene Schema Reference](../guides/scene-schema.md#historical-compatibility-aliases).

`SceneImporter` maps the legacy seven-token train definition, physical and
traction source files, timetable rows, routes, stations, supported scenarios,
and passengers into the model. It is an explicit conversion command/UI action,
not a fallback used when running a scene. A legacy number that reads as `nan`
or `inf` is malformed, like any other unreadable number: a row of a file is
skipped with the warning `scene.import.parse`, and a Trains or train data file
gives that code as an error and stops the import. The station of a timetable
row is the text before its last three numbers, spaces included, as in
`Stations.txt`. When that text names no single station, its words are tried
joined without spaces: the timetables of the legacy Milano_Brescia case write
`Morengo Bariano` for the station `MorengoBariano`. `SceneExporter` remains an explicit
interoperability tool; exporting does not change the active scene or stage the
normal simulator input.

A legacy file that cannot be opened, or that starts with the UTF-16 byte order
mark and has an odd byte count or an unpaired surrogate, is reported instead of
read as empty. The train, train data, traction, route, timetable and passenger
files and the two sidecars of an export keep their own diagnostics.
`Stations.txt` gives the error `scene.import.read`
and stops the import, as a missing one does. Any other file gives the warning
`scene.import.read` and counts as skipped in `import_report`. An unreadable
`trainNames.txt` is replaced by the files in `Trains`, as a missing one is, and
an unreadable rollout adds no scenario. A UTF-8 byte order mark at the start of
a legacy file is dropped before its rows are read.

`SceneExporter` writes a legacy case into a staging folder next to the
destination and publishes it only when the export is complete, so a failed
export leaves the destination as it was. A new destination is the staging
folder renamed. Whether a file is still to be written is decided from the
staging folder alone: the export copies the files of the legacy passthrough
first and then writes the files that are still missing, such as the track line
files, `Stations.txt`, `Connections.txt`, the GUI layout, the route corridors,
the single-track limits, the station boundaries and the passenger files. In an
existing destination the publish first removes every input of the importer that
the destination holds and the staging folder does not, and then moves the staged
files over the files of the same name. `kLegacyInputs` in `SceneExporter.cpp`
names these inputs, in any letter case: the track folders `B<n>` in `TrackLines`
or in the case folder, `Connections.txt`, `Stations.txt`, `AreasCaseStudy.txt`
and the area sidecar in `TrackLines`, `Stations.txt`,
`EGTRAINInitialParameters.json`, `trainNames.txt` and `Incidents.txt` in the
case folder, the files `Route<N>.*` in `Routes`, the `.txt` files in `Trains`,
the six GUI files, `RoutesToWrite/RoutesToJoin.txt`, the two passenger files in
`Passengers` or in the case folder, and the files `Rollout_<N>.txt` in
`TimeTable/Scenarios_Entrance_Delays`. A track folder goes with everything in
it. The area sidecar goes first, also when the export writes it again, so that a
publish that fails part way never leaves an old sidecar beside new track files.
So the published folder imports as the new scene: a scene with fewer tracks,
without corridors or without passengers leaves no old track folder, corridor
file or passenger file behind. The train data and timetable files are read only
through the paths in the train files, which name only files of this export, so
they are not removed. Every other file and folder in the destination stays, and
so do the files in a track folder that the export writes again.

The committed scenes contain only canonical structured data. Historical source
filenames remain as compact provenance in `source` and `import_report`; full
legacy trees are not duplicated.

### Scene versions in use

Every release up to 1.1 wrote `schema_version` 1, and `bundle_version` 1 in a
bundle, and its loader accepted no other value (`loadScene` in `SceneModel.cpp`,
`loadSceneBundle` in `SceneBundle.cpp`), so no older version number exists.
From 1.2 a case with a dispatching measure in any scenario, or with a breakdown
that ends the run of a train at a station (`end_at_station`), is written as
`schema_version` 2 (`sceneSchemaVersionToWrite`). A case with a station that has
`minimum_dwell_seconds` above 0, with a rolling stock connection
(`rolling_stock_connections` in `services.json`), with the `safety_margin_kind`
`"time_gap"` or `"relative_braking"`, with a standby service, or with a
`short_turn` measure, is written as `schema_version` 3. A case with a timetable variant (`timetables` in
`services.json`, or a service with `timetable`) or a transfer connection
(`transfer_connections` in `services.json`) is written as `schema_version` 4. A
case with dwell control on for some services or stations only
(`dwell_control_services` or `dwell_control_stations`), with the
`safety_margin_kind` `"dynamic"`, with passengers or demand and settings of
their mass that are not the defaults (`passenger_mass_kg` or
`passenger_brakes_adapt_to_load`), or with a scenario that has
`signalling_level` or `safety_margin_kind`, is written as `schema_version` 5,
whatever else it holds. Every other case is still written as
`schema_version` 1 or 2. The loader reads 1 to 5 as current, with no migration,
and the bundle version stays 1. The older scenes that exist differ from today's
in layout, not in number. The format has grown only by optional keys and
optional files, such as `views.json`, `saved_with_app_version`,
`signalling_areas` in `signalling.json`, the service keys `category` and
`visualization_color`, and `double_switch` in the track views of `views.json`.
None of them changed a number. The `measures` list of a scenario, the
`end_at_station` key of a breakdown, the `minimum_dwell_seconds` key of a
station, the `rolling_stock_connections` and `transfer_connections` lists and
service `standby` flag of `services.json`, the `timetables` list and service
`timetable` key of `services.json`, the `timetable_switches` list, the
`signalling_level` and the `safety_margin_kind` of a scenario, and the
`safety_margin_kind`, `dwell_control_services`, `dwell_control_stations`,
`passenger_mass_kg` and `passenger_brakes_adapt_to_load` of
`simulation_settings` are the only optional keys that did, together with the
`short_turn` measure type, for the reason given
after the table.

The probe reads `scene.json` (directory) or the bundle manifest, and, only
when `scene.json` has a `legacy_source` key, `infrastructure.json`. A scene
with `schema_version` 1, and `bundle_version` 1 in a bundle, is current unless
it has the draft layout described in the table. The table lists the classes of
scene and what the application does when one is opened from its window.
Automated runs do not show the dialogs.

A scene that the probe rejects as older or newer carries one error diagnostic
whose message gives the schema number, the case file version of a case file,
the `saved_with_app_version` and the numbers this version reads. A scene that is
current or that a migration can convert carries none. `scene_tool validate` and
`pack` and the headless start probe the path first and report this diagnostic,
not the loader's errors, and exit with code 1. A window start with a file name
reports it in the message **Cannot Open Case** and then starts as without
a file name. A window start with `--scene` gives such a scene to the window
without loading it, prints the diagnostic and shows the dialog from the table;
it exits with code 1 when the scene is not opened.

After a clean load, `scene_tool validate` and the `--scene` option also run the
semantic checks (the runnable checks for `--scene` and for `validate
--runnable`) and exit with code 1 on any error. A scene whose runnable checks
report errors therefore opens in the window with Run disabled, but `--scene`
refuses to start on it: the headless start prints the diagnostics, and the
window start first shows "Cannot Start EGTRAIN".

| Class | How it is recognised | What the application does |
| --- | --- | --- |
| Current layout | Directory: `schema_version` 1, 2 for a case with measures or with a breakdown that ends a run at a station, 3 for a case with a station minimum dwell, with rolling stock connections or with the safety margin kind time gap or relative braking, 4 for a case with timetable variants, timetable switches or transfer connections, or 5 for a case with dwell control for some services or stations only, with the dynamic safety margin, with passengers whose mass settings are not the defaults or with the signalling of a scenario, in `scene.json`, with the railway in `infrastructure.json` (nodes, arcs and the other sections of the [Scene Schema Reference](../guides/scene-schema.md)), written by build main-81.1 or later. Bundle: `format` `"egscene"`, `bundle_version` 1 and `schema_version` 1 to 5 in the manifest, written by build main-82.1 or later. The Paimpol scene of main-81.1 and the released Paimpol bundles of main-82.1, production-107.1 and v1.0.2 have these numbers and pass `scene_tool validate` without errors. Builds main-78.1 to main-80.1 wrote the keys of this layout but shipped their case studies in the draft layout; no scene saved by them was checked, so they are in neither class. | Supported. Opens directly, with no copy and no compatibility dialog. The loader also accepts the historical aliases listed in [Scene Schema Reference](../guides/scene-schema.md#historical-compatibility-aliases). |
| Draft layout | Saved by builds before the canonical model of 2026-08-08 (main-77.1 and earlier). A `scene.json` with a `legacy_source` key and an `infrastructure.json` with no nodes and no arcs; the simulator read the railway from a `legacy/` text tree. `schema_version` is 1, like today's, so the number does not separate these scenes. Neither sign identifies the layout alone: a current scene may carry a `legacy_source` key, and an empty `infrastructure.json` alone is left to the loader. | Deliberately unsupported: these scenes are not converted and no migration is provided, also when one is registered for the number. The probe classes the scene as unsupported with the diagnostic `scene.compatibility.draft`, which names the draft layout and the date and says to import the original legacy case again. The dialog "Older Case Not Supported" says `This case is too old for this version of EGTRAIN to upgrade.` and then gives that message, and `--scene` and `scene_tool` exit with code 1 and print it. Use the current case studies, or convert the original legacy input folder again with **File > Import Legacy Case...** or `scene_tool import`. The Paimpol scene of main-77.1 is stored as a fixture. |
| Number below 1 | `schema_version` below 1 in `scene.json`; in a bundle, `schema_version` or `bundle_version` below 1. | Deliberately unsupported. The scene is not opened and the dialog is titled "Older Case Not Supported". It says `This case is too old for this version of EGTRAIN to upgrade.` and then gives the diagnostic `scene.compatibility.older` with the numbers of the scene and of this version. |
| Newer | `schema_version` above 5 (directory or bundle), or `bundle_version` above 1 (bundle). | Never downgraded. The scene is not opened; the dialog is "Newer Case", which says `This case was saved by a newer version of EGTRAIN.` and `Update EGTRAIN to open it.`, gives the scene schema and, for a bundle, the bundle layout against those of this version in its details, and offers **Check for Updates...** and **Cancel**. `--scene` and `scene_tool` print the diagnostic `scene.compatibility.newer` with the numbers of the scene and of this version. |
| Unreadable | `schema_version` (in a bundle also `bundle_version`) missing, not an integer, or outside the integer range; a `saved_with_app_version` that is not a string; a directory without a readable `scene.json`; in a bundle also a `format` other than `"egscene"`, a bad manifest, a missing `scene.json`, an unsafe archive, and, for `bundle_version` 1, an entry that is not part of the format or another missing required entry. | The scene is not opened. The dialog is "Cannot Open Case". Its text gives the file name and a sentence that the file is damaged or is not an EGTRAIN case (for a folder, that the folder holds no EGTRAIN case or that its `scene.json` is damaged), then the message and fix of each of the first three errors, with the file that it is about when the message does not name it and the path in that file, and "1 more error" or "N more errors" for the rest (`diagnosticsDialogText` in `editors/EditorHelpers.h`). The same title and text are used when a scene passes the probe and the loader then reports errors, so the title alone does not mean that a version is unreadable. A window start with a file name shows the same message. |
| Upgradable | A number below the current one for which the registry holds a migration path. No such number exists today: the production registry is empty. | The dialog is "Older Case": it says `<file> was saved by an older version of EGTRAIN.` and `Upgrade a copy to open it. The original stays as it is.`, gives the numbers in its details and offers **Upgrade a Copy...** and **Cancel**; the upgrade writes a copy and leaves the original unchanged. The registry is empty because every scene written so far has schema 1 to 5, all read as current; neither a migration nor a no-op migration is registered. |

A scene with one number above the newest it reads and the other below 1 is
treated as newer.

A version number changes only for a change that makes existing scenes
unreadable. The change that does it registers the migration step for the
previous number and adds a scene of that number as a test fixture, in the same
change. Optional keys, optional files and new validation warnings never change
a number, with one exception. Releases up to 1.1 read the scenarios of a
schema 1 case without complaint about keys they do not know, and drop those
keys when they save it. Had the `measures` list been added to schema 1, such a
release would open a case with measures, run it without them and lose them on
the next save, without a message. Written as schema 2, the same case is refused
there as a newer case ("Newer Case"), so the measures are never lost silently.
The same holds for `end_at_station`: such a release would run the train to the
end of its route. A case without either stays schema 1 and still opens in those
releases. A station minimum dwell raises the schema to 3, because releases that
read 1 and 2 would drop it the same way and run its calls with the dwell of each
stop. Rolling stock connections raise it to 3 as well: release 1.2 reads
`services.json` without complaint about `rolling_stock_connections`, and would
run every train of a connected service on its own and drop the connections on
save. The safety margin kinds `"time_gap"` and `"relative_braking"` raise it to 3
too: those releases would run the case with the fixed margin and drop the kind.
Timetable variants raise it to 4: release 1.3 reads `services.json` without
complaint about `timetables` and `timetable`, and would run the services of every
variant with the regular ones and drop the keys on save. Transfer connections
raise it to 4 as well: release 1.3 would run the case without the waits and drop
them on save. Dwell control for some services or stations only raises it to 5:
release 1.4 would control the dwells of every train at every station. The safety
margin kind `"dynamic"` raises it to 5 too: release 1.4 does not know the kind and
would drop its settings on save. So do the settings of the passenger mass in a case
with passengers, which release 1.4 would drop as well. Grading
takes the highest number that a key of the case needs. An
optional key that an older release would drop on save, and whose loss changes
what a run does, therefore raises the schema of the cases that use it.
`test_sceneversions` enforces the rule: raising `schema_version` or
`bundle_version` makes it fail until the fixtures in
`tests/fixtures/scene-versions` are reconsidered. A number below the current one
passes only with a fixture of that number and either a registered migration for
it or a manifest entry that lists every fixture of that number as deliberately
unsupported.

## Bundle format (v2)

The `.egscene` transport container, its manifest, its safety rules and how it is read and written are described in
[Case file format](../guides/scene-bundle.md).

## Native runtime path

The infrastructure/signalling builder accepts an already loaded and validated
`SceneModel` and populates the run that it is given. The operations builder
then creates services, train occurrences, the selected scenario, entrance
delays, dispatching measures and passengers in memory. Each measure of the
selected scenario becomes a `DispatchMeasure` (`simulation/DispatchMeasures.h`),
with the station named as the run names it; the run applies it through
`applyMeasure` at the start of the step of its time, before passengers plan and
trains move. A measure taken by hand during a run, and the holds of the
transfer connections below, go through the same function: the window queues it with
`DispatchController::submitMeasure`, and the run applies it at the top of its
next step (`applyQueuedMeasures`), or refuses it when it has no step left. The run records every applied measure with
its step, its source and its effect on each train
(`SimulationRun::appliedMeasures`). The completed run keeps that list
(`CompletedRunData::appliedMeasures`) for the Run Results dock, and
`byHandSceneMeasures` turns the measures taken by hand into measures of the
scenario of the run, with the station by its scene id and the step as their
time, so that Save measures to scenario can add them in one edit. A cancellation sets `Train::runEndStop`: the
train runs to that stop as timetabled, dwells and leaves the network there
(`Train::leaveNetworkAtStop`), releasing the sections under it; the blocking
times of the sections that it occupied or approached end when it leaves
(`Train::closeBlockingTimeAtStopEnd`). A passenger who boarded at the stop where
the train then ends has ridden nothing, so that trip is dropped and planned
again. A train that has
not entered and is cancelled completely, or from its first stop, never enters.
A breakdown with `end_at_station` ends the run of its train through the same
path, and so does a rolling stock handover (below). The value `next` names the next station where the train calls, so the
validator reserves `next` as a station ID, and a station rename never turns a
named end into `next`. It acts on each train that it targets and that is in the network while
the breakdown is active: `applyBreakdownRunEnds` calls `endTrainRun`, which a
cancellation uses too, in the first step of the breakdown for a train that runs
then, and in the step after it enters for a train that enters later in the
breakdown. A train that enters after the breakdown has ended runs its whole
route, so a breakdown of every occurrence of a repeated service cuts only the
runs that are in the network during it; without an end the breakdown lasts to
the end of the run and cuts every later run too. `endTrainRun` sets
`Train::runEndStop` to the first call at the named station, or to the next stop
where the train calls, and `Train::runEndStandUntil` to the end of the
breakdown, or infinity without one. When a cancellation and such a breakdown
both end the run of a train, in either order, it ends at the earlier of their
stops and stands there until the breakdown ends: the train is broken wherever
its run ends, and its passengers alight when it arrives.
Such a breakdown does not hold the train (`Incident_Holds_Train`): it runs to
that stop, at the reduced speed when the breakdown has one, and stands there on
its track until `runEndStandUntil`, so that it blocks the line, and then leaves
the network as a cancelled train does. Everyone on board alights when it
arrives (`PassengerJourneys::setDownAtRunEnd`), and the passengers who wait for
it at its later stops plan again in the first step of the breakdown, as for a
cancellation. A train whose run ends at a stop does not ask for a single-track
zone that begins at that stop or after it, and the entry checks of other trains
(`Train::entryConflictsWithCrossover`, `Train::entryCutsOffTrain`) do not count
on it passing a point beyond that stop. Nor do they count on a train behind
passing the signal of a fixed-block section that a train entering through a
handover takes over (`Train::takeoverSectionIds`): its predecessors keep that
section occupied in the step, so the signal stays at danger.

A short turn (`MeasureType::ShortTurn`) reuses the rolling stock handover
below instead of a path of its own. `applyMeasure` first checks the measure
(`shortTurnLayoutRefusal` for the timetables, platforms and routes, then
whether the train has passed the station, the return train has entered, or
pending handovers would make the return form itself). A refused short turn
changes nothing and is logged with its code. Otherwise it dissolves the
pending handovers that formed the return train or in which the train
continued, ends the run of the train at the call that it checked
(`shortTurnStop`), as a cancellation from the station does, also on a route
that calls at the station more than once, makes the return start at its call
there (`Train::startAtStop`, `Train::runStartStop`) and appends a pending handover
from the train to the return at that stop. The return then enters standing at
the stop, only through the handover. Its stops before `runStartStop` are never
reached and get no arrival in the results (`Train::startAtStop`,
`Train::Determine_Actual_Station_Arrivals`), and the stop where it starts has a
departure but no arrival (`Train::computeArrivalAndDepartureAtLocation`), so
that the delay analysis does not score the step of the handover against the
planned arrival there. The delay analysis gives the train it was formed from
and the delay of its turnaround at that stop (`TrainRunResult::firstJourneyIndex`).
`haltsAtStop` and `advanceFirstStop` skip the stops before it, so passengers who
wait there plan again, and passengers who come there later miss it, both with
the reason that the train was cancelled (`PassengerJourneys::missedReason`); the
passengers on board the arriving train are set down at the station
(`setDownEndedTrain`). The routing timetables are not rebuilt: a return whose
first stop is the station, where it took no passengers before a train formed
it, is opened for boarding there in the router once the short turn applies
(`passenger_routing::Router::allowBoarding`). At levels 3 and 4 the
authorities of the train do not keep the return out while the handover is
pending (`Train::checkEntrance`), although the return enters on the other
route and need not stand on the sections that the train held. Nor does a
single-track zone that only the train holds, or its closed way in: the return
may stand on and enter sections that the zone closes to its route, as at a
station at the end of the zone (`singleTrackHeldOnlyByPredecessors`). A
cancellation of the return before it enters that reaches back to the stop
where it starts takes it out of the run, which dissolves the handover. When the
handover is dissolved later, the return keeps its start at the station and
enters there on its own, unless it is a standby train (below). The layout check
also runs when the run is prepared, for the short turns of the scenario, on the
staged trains before anything of the run changes (`buildOperationsFromScene`,
errors that stop the run), and the window uses it to list the short turns that
a train can take by hand. Only an existing occurrence can be the return.

A standby service (`SceneService::standby`, optional `standby: true`) supplies
its own route and stops for a short-turn return. Its occurrences are built at
stop 0 regardless of entry time and count toward the run's train and memory
limits. `Train::dormant()` stays true until a short turn sets `formedIn`, and
is true again when that handover is dissolved before it was done, after a
breakdown or cancellation of the turning train or a later short turn of it:
`dissolveRollingStockHandover` sets `formedIn` of a standby successor back to
-1, so the train stays out until another short turn forms it.
`waitsToBeFormed` keeps a dormant train out of entry and single-track locking;
it holds no sections, switch locks or movement authority. The router includes
its stops from the start with closed departures. `ensureStates` opens every
served departure once it is formed, before passenger planning in that step,
without rebuilding the router. Passengers without a route can then plan it.
A train that is dormant again keeps those departures open in the router, but the
passenger step treats it like a train cancelled before it entered: it serves no
stop (`servedStopCount`, `boardableStopCount`, `TrainState::servedStops`), so no
plan uses it, and `settleTrains` notices the change and replans the passengers
who wait for it with the reason `TrainCancelled`. When another short turn forms
it, the passengers without a route plan again.
A refused or unapplied short turn leaves it dormant and absent from Run Results
and timetable results. A started standby train has no arrival at its first
stop and otherwise uses the existing handover, authority and result paths.
Its occurrence missing from a baseline has `DelayChange::NotInBaseline` and
is counted separately from compared occurrences; the comparison stays compatible.
A standby service cannot appear in any rolling stock connection, including
split or join parts, or in an authored passenger leg. Existing short-turn
refusals and dissolution rules for split and join parts still apply.

A service of a timetable variant (`SceneService::timetable`, see
`SceneTimetableVariant` and `sceneServiceIsVariant`) is built only where a
timetable switch (`SceneTimetableSwitch`) of the selected scenario covers it.
`sceneOccurrenceBuilt` (`scene/SceneModel.h`) decides for each occurrence: a
regular occurrence is always built, and a variant occurrence when the first
planned departure (`sceneServiceFirstDeparture`) lies in [S, E) of a switch to
its variant. `sceneBuiltOccurrences` lists them for a service. The operations
builder, `RunSelection` (the Run occurrences tab and the run review) and the
occurrence preview of the Services dock all use it, so a run of a scenario
without switches builds, lists and counts what it did before variants existed.
For an occurrence that is not built the builder skips its entrance delays, the
transfer connections that name it and every rolling stock component (below)
that it takes part in: a split or join with one part not built is dropped whole,
so that each of its other trains runs on its own and no handover is built that
the validator did not check. Measures and breakdowns that name it find no train,
as for an occurrence that the run selection leaves out. A regular occurrence
that a switch suspends (`sceneOccurrenceSwitch`) is built but cannot be linked
either, so its components are dropped the same way: the train that would have
formed it ends its run as planned, and the suspended train is cancelled before
it enters. The validator leaves variant services out of the train limit; the
builder checks the trains it builds.

The builder records each switch of the scenario in `SimulationRun::timetableSwitches`
(`RunTimetableSwitch`, `simulation/DispatchMeasures.h`) with three train lists:
the variant trains that it builds, which end their run at their last stop
(`Train::runEndStop`); the suspended trains, occurrences of a replaced regular
service whose first planned departure lies in the window, which are built and
cancelled before they enter so that they keep their result rows and the
passengers who planned them plan again; and the old-plan trains, occurrences of
a replaced service that leave before S. It also records the announcement A
(`SceneTimetableSwitch::announceSeconds`, S when unset). `applyTimetableSwitches`
runs after `applyDueMeasures` in each step. It cancels each suspended train
completely at A or in the step when it is due to enter, whichever comes first.
The passenger router (`PassengerJourneys`) builds the timetable of each variant
train without a boardable stop and opens its stops in the first step at or
after A (`announceTrains`), before the passengers who waited for a suspended
train plan again in that step. In that step `offerAnnouncedTrains` offers the
passengers who wait at the stations where those trains halt an earlier plan
(`switchToEarlierPlan`, reason `TimetableSwitch`). In the first
step at or after S it ends the run of each old-plan train that has not left the
network and whose remaining route crosses a section that a track closure of the
run closes in that step, at the last stop before that section where it can end
(`endableStop`); a train without such a stop finishes. A train whose run ends
at the end of its route also counts a closed section into which another route
leads on from its last section in the same direction, since the closure stops
it there before it leaves the network. Both end the run as a cancellation does,
by stop index, and are recorded in `SimulationRun::appliedMeasures` with
`MeasureSource::TimetableSwitch` and the switch id as the measure id, so the
measure log and the Run Results dock list them as "(timetable switch)".

A switch may carry transition rules (`SceneTimetableTransition`,
`SceneTimetableSwitch::transitions`), each for one old-plan train: the station
where it ends, or `kEndAtNextStation`, and optionally a variant train of the
switch that it continues as there. The builder stages the rules of the trains
that it builds in `RunTimetableSwitch::transitions` (`RunTimetableTransition`),
without the variant train when that is not built, and checks the layout of each
continuation with `shortTurnLayoutRefusal`, as for a `short_turn` measure. It
lets such a variant train enter no earlier than S. In the first step at or after
S, `applyTimetableSwitches` applies the rules before the closure rule, which
then skips their trains: a rule with a variant train runs a short turn through
`applyMeasure` (the #1551 handover path, with the turnaround of the case), and
a rule without one, or whose short turn is refused, ends the run as a
cancellation from the station does. The switch editor lists the rules under its
fields, and `SceneReferences` counts and renames their services and stations.
See [Timetable transitions](timetable-transitions.md).

A rolling stock connection lets the train of one service continue as another at
the last stop of the first, which is the first stop of the second.
`sceneRollingStockLinks` (`scene/RollingStockConnections.h`) expands each
connection to the occurrence pairs that it links within the run duration, with
the occurrence filter and offset applied. The operations builder turns the pairs of
the selected occurrences into `RollingStockHandover` records
(`simulation/RollingStockHandover.h`, `SimulationRun::handovers`): the
predecessors, the successors and the stop where each predecessor ends its run.
It sets the predecessor's `Train::runEndStop` to that stop and `continuesIn`,
and the successor's `formedIn` and `formedFrom`; a successor of a connection
starts at its first stop, and of a short turn at `runStartStop`, and its entry
time is ignored. A successor whose predecessor is
not in the selected occurrences runs on its own. Passengers can board a
successor at its first stop (`haltsAtStop`). The two stops must be on the same
platform (`scene.native.connection.platform`); a successor that stands on other
sections than its predecessor, as after a reversal on a section boundary, gives
the warning `scene.native.connection.footprint`.

The builder makes one handover of each component of connections
(`sceneRollingStockComponents`): a turnaround has one predecessor and one
successor, a split one predecessor and its parts as successors in departure
order, and a join its arriving trains in arrival order and one successor. Its
minimum time is the longest resolved time of the connections of the component.
Every arriving train of a split or join must run in one direction, and every
leaving train in one direction (`scene.native.connection.direction`). The two
sides may run in opposite directions. `part` counts split parts from the front
of the arriving train, and join parts from the front of the leaving train. The
validator compares each part's units in the whole train's direction, reversing
the units within a part when necessary, using the scene's `SceneSectionInventory`
to resolve route directions. Planned-order warnings walk the parts in physical
departure order for a split and physical arrival order for a join, so the warning
identifies the rear part that is planned too early.
Each rear part of a split starts `Train::startAtStop(stop, behindMetres)` with
the lengths of the parts ahead of it behind the stop node, and calls there: its
short call (`Train::shortCallStop`, `shortCallMetres`), which
`Train::stopRouteMetres` gives in place of the node, the braking computation
targets as a stop, and `standingTrainStep` serves as the stop. It names the part
directly ahead of it (`Train::partAhead`) and does not leave its first stop
while a part ahead of it stands in its way (`Train::partInTheWay`, read in
`serviceStopStep`): at a fixed-block level while the body of that part occupies
the section of its head or a section conflicting with it (`conflictingSectionIds`),
at levels 3 and 4 while that tail is not more than
`endOfAuthorityMarginM` ahead. Every part ahead counts, also beyond one that has
left the network at the stop, as after a cancellation. The parts of a split enter together, and the
entry checks and the single-track rules do not count one part against another
(`Train::takesOverFrom`, `singleTrackHeldOnlyByPredecessors`).

When a split reverses, its successors are in reverse `part` order, so the
arriving rear part leads on departure. At the handover, `placeOnRoute`
maps the arriving tail through the geographic coordinates of the shared
physical section copies to the leaving head. This also handles routes that cross
a jump in kilometre references and switch sections cut to different ranges. Each
further successor starts the combined lengths of the successors ahead of it
behind that head, without adding gaps. `startAtStop` accepts signed offsets:
a negative `shortCallMetres` puts the call beyond the stop node after reversal.
At a handover stop, the stop cache (`Train::cacheStationPositions`) binds to the
resolved scene node, so several nodes of one platform cannot move the call to
another stopping point; other stops are found by their station and, when they have one, their platform. The builder checks that each complete departing body fits on its route and
follows the same physical arcs as the arriving body. Both rear-part gates use the resulting departure positions and order.

A join closes its trains up at the station. `updateJoinApproaches`, right after
`applyRollingStockHandovers`, gives each arriving train of a pending join that
has not stood at its stop yet a short call `kJoinGapM` (2 m) behind the tail of
the rearmost one that stands there, and names that one its partner
(`Train::joinPartner`, `joinStandMetres`). When another train of the join comes
to stand behind the partner, the train moves its partner and its short call to
that one, until it is committed to its approach. A short turn into a train of
the join that has not entered (`Train::startAtStop`) drops its short call and
its partner together, so that the train gets both again in the same step. From
the positions of the step before it decides whether the approach is clear
(`Train::joinApproachClear`): no other train is on its way up to the same
partner, no train is in the way, and no signal failure, closure, single-track
zone held the other way or reservation of the other direction lies on the
sections from the head of the train to the partner's tail or on a section that
conflicts with one of them at a switch (`conflictingSectionIds`). A train is in
the way when its body is on one of those sections and the way from its tail to
the end of its run, or to the partner when it comes to that first, meets the way
from the head of this train to the partner, on the track of an arc or at a node
that it crosses (`wayBetween`, `meet`). The partner stands until the join is
made, so no train of the other direction runs past it before
(`trainBeforeThePartnerLetsTheJoinComplete`). A node
in a section of this train at level 3 or 4 does not count, because the trains see
each other at its switches. The trains that stand at the station for the join are
not in the way, and neither is a train at the next platform or one that waits to
cross behind the head of this train. A train of the same direction that runs
behind this one does not close the approach either, nor does its reservation.
`runsBehind` compares the heads of the two on the track where one of their
routes leads over both (`placeOnRoute`) and otherwise, on two sections that meet
at a switch, by their distances from the place where the sections end or start
together. For a train that is due but has not entered, the approach starts where
the train will stand. While it is clear, a zero aspect at an arc end before the
partner's tail is the approach speed `kJoinApproachSpeedMs` (20 km/h), or the
lower limit of the track beyond, in `arcEndTargetSpeed`, a red signal there does
not hold the train in `standingTrainStep`, nor does the end of a section of
level 3 or 4 before the fixed-block section of the partner (`isClosedBorder`), a
zero signal speed limit does not apply, the authorities of the partner are
skipped (`Train::joinsBehind`, in `closestEndOfAuthority` and
`checkIfMovementAuthorityStillValid`), and from `joinCapFromMetres` (the start
of the section of the partner's tail at a fixed-block level,
`endOfAuthorityMarginM` before the stand at levels 3 and 4) the train runs at no
more than the approach speed. Signal failures, closures, single-track
authorities and every other train still apply. Once the train, on a clear
approach, could pass in its next step the last point where it can still stop
before `joinCapFromMetres` (`mayPassStopPoint`), the approach stays clear while
the partner is in the network (`joinApproachLatched`). The partner is found by
the distance of its tail from the stop node, which is exact because the builder
refuses a join whose arriving trains do not run over the same arcs over the
length of the joined train before the station, or whose routes do not reach that
far back (`scene.native.connection.join_track`). The handover is due once every
arriving train has dwelt. In the same direction the joined train enters with its
head where the head of the first train stood. After reversal it enters with its
head at the mapped rearmost arriving tail, so the train that arrived last is at
the front on departure. The coupling gaps are removed from the joined length.
The approach geometry and partner checks remain on the arrival routes. The
runtime stand uses the actual tails, including every 2 m approach gap, rather
than an estimate from the departure stop node. Passengers alight and board again
at the handover station as for a same-direction split or join.

In each step, right after `applyBreakdownRunEnds` and before the trains move,
`applyRollingStockHandovers` does the handovers that are due: once each
predecessor has dwelt at its stop and no breakdown holds it, each successor
enters through `Train::checkEntrance` with `Train::takeoverSectionIds` set to
the sections under the predecessors plus any connected switch section under a
successor whose occupation comes solely from those predecessors (no bystander
train on it or on any section conflicting with it other than, at levels 3 and 4,
one that stays behind the successor, no active signal failure or track closure,
and no opposing single-track lock held by another train), which it may take over
although they show occupied, and each predecessor leaves the network with
`Train::leaveNetworkAtStop`. A train stays behind the successor (`staysBehind`)
when it runs in the same direction and is behind it on the same track, is behind
a predecessor there, or stands at the end of authority of one. Any other train
could reach the switch together with the successor. Either every successor
enters or none does. An entering train puts every section under it in
`SimulationRun::blocksOccupied` at once. The platform sections are therefore
never free between the arrival and the departure, which the characterization
cases `turnaround-*` check step by step. The successor enters however late its
own entry is, and stands at its first stop until `Train::earliestDepartureAt`:
the later of its planned departure and `Train::departureNotBefore`, the arrival
of the predecessor plus the minimum turnaround. Its departure delay is therefore
the arrival delay of the predecessor less the slack of the timetable beyond the
turnaround (`turnaroundDelaySeconds`). The entry checks and the single-track
rules do not count the predecessors against their successors: a successor that
stands only on sections of its predecessors may start in a single-track zone, or
on its closed way out, that only its predecessors hold
(`singleTrackHeldOnlyByPredecessors`), since it takes their place there, and at
levels 3 and 4 neither the authorities of its predecessors nor their approach
from the other direction (`entryMeetsOpposingTrain`) keep it out, nor does an
end of authority at the start of its section, which is that of a train waiting
behind it, nor a train of the other direction that stands before the track of the
successor and lets it go first (`waitsForTakeover`). An arriving train of a
pending join enters by the same rules while its approach is clear: at any code
but 0 and, at its first stop, past such an end. Otherwise it waits for a clear
signal like every other train. Until its
handover a successor takes no part in the single-track rule
(`updateSingleTrackLocks`), so it neither reserves a zone nor is kept out of
one. A pending handover is dissolved (`dissolveRollingStockHandover`) when a
predecessor no longer runs to its stop, a breakdown ends its run at the stop, or
a successor will not run, as after a cancellation. A split or join that reverses
is also dissolved when `placeOnRoute` finds no stand on the route of a successor
where the predecessors actually stand, or the stand does not fit on that route:
the builder checks only the planned stand, and a closing train of a join can
stop up to `kAtPointM` (4 m) short of its call. The predecessor then leaves the
network at the end of its run and the successor enters on its own, the return of
a short turn at the stop where it was to be formed; a standby successor is
dormant again instead. A dissolved split or join is dissolved as a whole; a rear
part keeps its place behind the part ahead, and a joining train keeps its short
call. A short turn dissolves the pending handovers of the train that turns and
of its return. Each run with handovers writes
`TrainTrajectories/RollingStockHandovers.txt`, one row per successor, and the
run results and the delay analysis show the trains that a train was formed from,
the delay that its turnaround, split or join passed on and, for a join, the
train whose arrival set the ready time (`TrainRunResult::readyAfterTrainId`, "
(after C-1)"). The train paths of the route diagram draw a dashed handover line
from each predecessor to each successor, which the export leaves out.

Transfer connections (`transfer_connections` in `services.json`) let the train
of the connecting service wait at a station for the train of the feeder service.
The operations builder resolves them for the trains of the run into
`SimulationRun::transferConnections` (`RunTransferConnection`): one entry for
each pair of occurrences that the occurrence filter and offset give, with the
feeder and connecting train indices, the station as the run names it and the max
wait, the connection's own `max_wait_seconds` or the case value
`connection_hold_max_s`, ordered by the connecting train. A connection whose
trains the run does not build is left out. `transferConnectionMaxWait` looks up
the wait of one pair. The check of a plan chosen by cost
(`PassengerJourneys::planFails`, through `tripsPlan` with `possibleHolds`) adds
it to the boarding deadline of the connecting train after a ride on the feeder,
so a passenger keeps a plan whose connection that train may still hold.

After each passenger step, `holdConnections` goes through the connecting trains.
A train that stands at a stop where it can be boarded and that is not its last,
whose dwell is over and whose planned departure has come, would leave in the
next step; the step in which it could first leave is
`Train::connectionReadyStep`, and every wait at that stop counts from it. For
each of its transfer connections at that station it takes the time at which the
passengers of the feeder are ready to board: for a feeder that has come to a
stand there, the start of that stand plus the walk
(`passenger_routing::walkingSeconds`, the platform difference times
`passenger_walking_seconds_per_platform`, and at least one step, as passengers
alight in the step after the train has boarded); for a feeder that has not, its
predicted arrival (`PassengerJourneys::predictedArrival`, with its current delay
and speed cap) plus the walk. A feeder that still stands at the call that the
prediction gives has brought its passengers: as the prediction never makes a
train early, an early feeder would otherwise count as arriving at its plan. A feeder that is not predicted at the station,
because a measure or breakdown ended its run before it, it never entered or it
has no planned arrival there, gives no time; one whose run ends at the station
still sets passengers down there and counts. The train holds when that time is
after the current step and before its wait ends, for the connection whose time
is latest; of equal times the first in `transfer_connections` wins. The
prediction needs no passengers, so the holds act in runs without them too.

The strategy calls `applyMeasure` with type `hold_connection`, source
`Automatic` and the id of the transfer connection as the measure id, which sets
`Train::connectionHold`; `Train::serviceStopStep` keeps the train at the stop
while it is set, and `Train::dwellsAtServiceStop` counts it as dwell for
single-track reservations. In a run with passengers the measure names the
transferring passengers of the feeder: those on board whose next trip boards
the train there, and those who have left it and reach the train before the wait
ends. The hold lasts while the connection still needs the train or a passenger
that it names still walks to it, and never past the end of the wait. When the
feeder no longer comes in time, the train is released; a train that still
stands there may hold at once for another of its connections that still needs
it, but no longer than the wait that started at `Train::connectionReadyStep`.
While the train holds, the passengers it waits for can board it until the hold
ends (`connectionHoldBoardingDeadline`), so its predicted departure, which is now
once it stands past its planned departure, does not make them plan another
train; other passengers plan on the predicted times as before. The hold adds no
event to the passenger history: the passengers it waits for change trains, wait
and board as usual. The hold delay is part of the train delay that the results
report. While a train is held, its snapshot carries `GuiTrainState::holdText`
(`connectionHoldText`), such as "Holding for Q1-1 (5 transferring passengers)",
or "Holding for Q1-1" when it names none, for the status bar, the inspector and
the canvas. Run Results lists each hold, its duration and its boarding count,
after a line with the connections held (`countConnectionHolds`), shown for a
run with transfer connections, and in a run with passengers with the passengers
who made them. A connection held counts one departure: a train held again at the
station of its last hold, for the same or another connection, adds a measure
line but not a connection held.

Older releases had `connection_holding`, which held a departing train for the
feeder with the most transferring passengers, at least
`connection_hold_min_passengers` of them. The reader still accepts both keys
and checks their type, but the model no longer has them and the writer drops
them; `loadScene` warns with `scene.transfer.legacy_holding` when
`connection_holding` is `true` and the case lists no transfer connections.
Scenario files accept `cancel_service` and `short_turn`, not `hold_connection`.

Dwell control (`simulation_settings.dwell_control`) is an automatic strategy of
the passenger step (`controlledBoardingLimit` in `simulation/PassengerFlow.cpp`),
not a queued measure. Each dwell that it shortens or extends is recorded in the
same list, with the source `MeasureSource::DwellControl` and the outcome
`DwellShortened` or `DwellExtended`, and in `Train::StationDwellControlSeconds`,
from which `StationStops.txt` and the Run Results take the time won or added
per stop and per train. `Train::stationDwellControlled` says whether it acts on
a stop: the service of the train and the station have to be in
`dwell_control_services` and `dwell_control_stations`, where an empty list holds
everything. `OperationsBuilder` sets it from the ids of the scene, because the
run knows a station by its name, which another station may have too. Dwell
control does not act at the stop where a measure or a breakdown ends the run of
the train. When the run ends at the stop where dwell control holds the train,
the hold ends: the train leaves once the dwell without the hold is over, and the
added time and its record keep only the seconds it was already held.

Each native [`Train`] carries operating code,
service ID, occurrence, performance, configured cap, composition maximum, and
applied maximum-speed provenance. [`RunResults`] copies that provenance to train
rows and operating code/service identity to timetable rows. `TrackPreview`
resolves connections and station markers through the same canonical node IDs.
GUI Run, `--scene`, and the numeric case shortcuts all enter this shared native
path; there is no legacy-runtime fallback. When `views.json` is present, the
builder applies authored track levels/regions and station coordinates before
`setupGUI`; scenes without it use the automatic layout fallback.

Canonical signalling areas assign levels to the base and derived switch
sections before route construction copies those sections. An area has a
complete chainage span, a level from 0 through 5, and optional canonical track
scope. Track-scoped areas override a network-wide area; conflicting values for
one section are rejected. Missing coverage keeps the native unset value, and
runnable validation warns about the route sections it leaves unset. Normal
runtime does not read `TrackLines/AreasCaseStudy.txt` and does not synthesize a
conventional or ETCS default. The levels and the rule that gives a section its
level are described in [Signalling levels](../guides/signalling-levels.md).

[`DispatchController::prepareScene`]: https://egtrain.samuelbruin.com/latest/api/class_dispatch_controller.html
[`SceneModel`]: https://egtrain.samuelbruin.com/latest/api/struct_scene_model.html
[`SceneScenario`]: https://egtrain.samuelbruin.com/latest/api/struct_scene_scenario.html
[`Train`]: https://egtrain.samuelbruin.com/latest/api/class_train.html
[`RunResults`]: https://egtrain.samuelbruin.com/latest/api/struct_run_results.html
