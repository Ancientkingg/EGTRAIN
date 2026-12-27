# V1 Scene Schema Reference

V1 is a directory of JSON files. JSON keys are case-sensitive. The writer
emits the preferred keys below; the historical spellings are accepted only
for compatibility and are listed in [Historical compatibility aliases](#historical-compatibility-aliases).

## Version and files

`scene.json.schema_version` is the integer `1`, `2` for a case whose scenarios have measures or a breakdown with `end_at_station`, `3` for a case with a station that has `minimum_dwell_seconds` above 0, with a standby service, with a `short_turn` measure, with rolling stock connections or with the `safety_margin_kind` `"time_gap"` or `"relative_braking"`, `4` for a case with timetable variants, timetable switches or transfer connections, or `5` for a case with dwell control for some services or stations only, with the `safety_margin_kind` `"dynamic"`, with passengers whose mass settings are not the defaults or with a scenario that has `signalling_level` or `safety_margin_kind` ([Versions](#versions)). Structural loading requires:

| File | Required | Preferred root and purpose |
| --- | --- | --- |
| `scene.json` | yes | scene metadata and simulation settings |
| `infrastructure.json` | yes | tracks, nodes, arcs, blocks, and connections |
| `stations.json` | yes | stations and platforms |
| `signalling.json` | yes | signals, routes, and signalling relationships |
| `rolling_stock.json` | yes | train units and compositions |
| `services.json` | yes | services and planned timetables |
| `scenarios.json` | no | `default_scenario_id` and named scenarios; `SceneWriter` always writes it |
| `passengers.json` | no | passenger journeys, legs and demand slices |
| `views.json` | no | display preferences; not simulation input |

`legacy/` is not part of the runnable V1 contract. The importer may read a
legacy case directory, and the exporter may write one when explicitly asked,
but normal loading and simulation use only the canonical files above.

For a V2 `.egscene` case file, `scenarios.json` is required; `passengers.json` and
`views.json` are optional entries. `legacy/`, assets, results, and unknown or
nested ZIP entries are excluded; see
[Case file format](scene-bundle.md).

## `scene.json`

Required keys:

- `schema_version`: integer `1` to `5`. The writer writes `5` when `dwell_control` is `true` and `dwell_control_services` or `dwell_control_stations` is not empty, when `safety_margin_kind` is `"dynamic"`, when the case has passengers or demand and `passenger_mass_kg` is not 75 or `passenger_brakes_adapt_to_load` is `true`, or when a scenario has `signalling_level` or `safety_margin_kind`, otherwise `4` when `services.json` has `timetables`, `transfer_connections` or a service with `timetable`, or a scenario has `timetable_switches`, otherwise `3` when a station has `minimum_dwell_seconds` above 0, `services.json` has `rolling_stock_connections` or a service with `standby: true`, a scenario has a `short_turn` measure, or `safety_margin_kind` is `"time_gap"` or `"relative_braking"`, otherwise `2` when a scenario has `measures` or a breakdown has `end_at_station`, and `1` otherwise.
- `name`: string, which may be empty.

Optional keys:

- `description`: string.
- `base_time`: `HH:MM:SS` day-clock origin from `00:00:00` through `23:59:59`.
- `units`: object containing only `distance: "m"`, `time: "s"`, and
  `speed: "m/s"` when present.
- `simulation_settings`: object with the optional settings of the run, listed
  in [Simulation settings](#simulation-settings).
- `import_report`: array of conversion rows.

Inside a case file, `format` is the required string `"egscene"` and
`bundle_version` is the required integer `1`. They are optional transport
metadata for case folders and do not change the V1 data schema.

An `import_report` row has `category`, `source_count`, `converted_count`,
`skipped_count`, and `unresolved_references`; `source_file` is optional. The
counts describe the conversion source, not simulation results.

Counts, GUI switches, output paths, and network feature flags from legacy
[`InitialParameters`] are not V1 scene keys. `scene_tool export` stores the base
time and the simulation settings in `EGTRAINInitialParameters.json` with the keys
of `scene.json`, and the legacy import reads that file.

### Simulation settings

Every key of `simulation_settings` is optional. A key that is absent keeps its
default. Validation reports a value out of range when the case loads, with the
code in the last column. These keys are part of schema version 1, except
`safety_margin_kind`, `dwell_control_services`, `dwell_control_stations`,
`passenger_mass_kg` and `passenger_brakes_adapt_to_load` ([Versions](#versions)).

The writer leaves most keys out while they have their default. The exceptions:

- `duration_seconds`, `buffer_time_seconds` and `recovery_time_percent` are
  written whenever the case has them, also as 0;
- the four dwell model keys (`passenger_dwell_coefficients` and the three
  crowding thresholds) are written whenever the case sets them, also when the
  value equals the default.

| Key | Type and range | Default | Meaning | Error code |
| --- | --- | --- | --- | --- |
| `duration_seconds` | number above 0; a run needs a value from 1 to 2147483647 s | none | length of the run in seconds | `scene.duration.invalid`; `scene.duration.missing` when it is absent and you run; `scene.native.time.duration` when a run starts with a value outside the run range |
| `buffer_time_seconds` | number, 0 or more | 0 s | buffer time in seconds, rounded to a whole second | `scene.buffer.invalid` |
| `recovery_time_percent` | number, 0 or more | 0 % | recovery time in percent, rounded to a whole number | `scene.recovery.invalid` |
| `passenger_max_transfers` | integer, 0 to 10 | 2 | most transfers of a live journey, counted over the whole journey; a passenger who plans again on the way counts the trains already ridden, and may always take one more train | `scene.passenger.transfers.invalid` |
| `passenger_walking_seconds_per_platform` | integer, 0 to 600 | 30 s | walking time at a transfer for each platform number of difference; no walk on the same platform or when a platform number is unknown | `scene.passenger.walking.invalid` |
| `passenger_late_threshold_seconds` | integer, 0 to 3600 | 900 s | delay up to which passengers plan on the planned times of a train; a later train, or one under a speed cap, is planned on predicted times | `scene.passenger.late_threshold.invalid` |
| `passenger_no_route_wait_seconds` | integer, 0 to 86400 | 3600 s | how long a passenger with no train to its destination waits before it leaves the network; 0 leaves at once | `scene.passenger.no_route_wait.invalid` |
| `passenger_mass_kg` | number, 0 to 200 | 75 kg | average mass of a passenger, which a train carries for each passenger on board ([Mass of the passengers](#mass-of-the-passengers)); 0 leaves the passengers out of the mass | `scene.passenger.mass.invalid` |
| `passenger_brakes_adapt_to_load` | boolean | `false` | when `true`, a train with passengers keeps the braking deceleration of its units; otherwise it keeps their brake force, so its braking distance grows with the load; the writer writes it only when `true` | |
| `passenger_demand_arrivals` | `"even"` or `"random"` | `"even"` | how the passengers of a demand slice appear: evenly over the slice, or at independent random times drawn with the seed of the run | `scene.passenger.demand_arrivals.invalid` |
| `passenger_platform_capacity_limit` | boolean | `false` | when `true`, a passenger who enters a station whose platform is full waits at the station entrance until there is room; the writer writes it only when `true` | |
| `passenger_history` | `"on"` or `"off"` | `"on"` | whether a run records the events of each passenger and writes `PassengerEvents.txt` | `scene.passenger.history.invalid` |
| `connection_hold_max_s` | integer, 0 to 3600 | 180 s | max transfer connection time: the longest wait of a [transfer connection](#transfer-connections) that has no `max_wait_seconds` of its own, counted from when the train could leave | `scene.connection_hold.invalid` |
| `default_turnaround_seconds` | integer, 0 to 86400 | 420 s | minimum turnaround of a [rolling stock connection](#rolling-stock-connections) that has no `min_turnaround_seconds` of its own | `scene.turnaround.invalid` |
| `default_split_seconds` | integer, 0 to 86400 | 180 s | minimum time for a split whose connections give no override | `scene.split.invalid` |
| `default_join_seconds` | integer, 0 to 86400 | 300 s | minimum time after the last arrival for a join whose connections give no override | `scene.join.invalid` |
| `dwell_control` | boolean | `false` | when `true`, dwell control shortens the dwell of a late train and extends the dwell of a train that runs too close behind the train ahead | |
| `dwell_control_min_s` | number, 0 to 3600 | 20 s | shortest dwell of a shortened stop; a stop never gets less than its planned dwell | `scene.dwell_control.min.invalid` |
| `dwell_control_max_hold_s` | number, 0 to 3600 | 60 s | longest time added after the model dwell | `scene.dwell_control.max_hold.invalid` |
| `dwell_control_headway_fraction` | number, 0 to 1 | 0.8 | share of the planned headway below which a train is held; 0 holds no train | `scene.dwell_control.headway_fraction.invalid` |
| `dwell_control_late_threshold_s` | number, 0 to 3600 | 60 s | arrival delay above which a dwell may be shortened | `scene.dwell_control.late_threshold.invalid` |
| `dwell_control_services` | array of service ids | empty | the services whose trains dwell control acts on; empty stands for every service | `scene.dwell_control.service.unknown` |
| `dwell_control_stations` | array of station ids | empty | the stations at which dwell control acts; empty stands for every station | `scene.dwell_control.station.unknown` |
| `passenger_in_vehicle_weight` | number, 0 to 10 | 1 | weight of a second on board in the route choice | `scene.passenger.route_weight.invalid` |
| `passenger_waiting_weight` | number, 0 to 10 | 1 | weight of a second of waiting on a platform | `scene.passenger.route_weight.invalid` |
| `passenger_walking_weight` | number, 0 to 10 | 1 | weight of a second of walking between platforms | `scene.passenger.route_weight.invalid` |
| `passenger_transfer_penalty_seconds` | number, 0 to 3600 | 0 s | cost in seconds of each train after the first | `scene.passenger.transfer_penalty.invalid` |
| `passenger_crowding_weight` | number, 1 to 10 | 1 | factor on the in-vehicle weight on a crowded train | `scene.passenger.crowding_weight.invalid` |
| `passenger_dwell_coefficients` | array of 8 numbers, each 0 to 1,000,000 | `[5.631, 0.000, 0.815, 0.564, 0.016, 2.012, 0.086, 0.562]` | coefficients beta0 to beta7 of the passenger-dependent dwell model | `scene.passenger.dwell.coefficients.invalid` |
| `passenger_platform_crowding_threshold` | number, 0 to 1 | 0.65 | platform occupancy rate above which the platform is crowded | `scene.passenger.dwell.threshold.invalid` |
| `passenger_onboard_crowding_threshold` | number, 0 to 1 | 0.7 | on-board occupancy rate above which the train is crowded | `scene.passenger.dwell.threshold.invalid` |
| `passenger_car_boarding_threshold` | integer, 0 or more | 15 | boarding passengers per car above which the car is crowded | `scene.passenger.dwell.threshold.invalid` |
| `virtual_coupling_distance_m` | number, 1 to 500 | 30 m | distance to the end of authority of the train ahead within which a train couples at level 4, and the lead beyond which a coupled train leaves the following mode | `scene.virtual_coupling.distance.invalid` |
| `virtual_coupling_speed_tolerance_ms` | number, 0.01 to 10 | 0.278 m/s | difference in speed below which a train couples | `scene.virtual_coupling.speed_tolerance.invalid` |
| `end_of_authority_margin_m` | number, 1 to 500 | 50 m | margin of the ends of authority that every train at level 3 or 4 reports behind its tail and ahead of its head; the smallest safety margin of every kind | `scene.authority.margin.invalid` |
| `safety_margin_kind` | `"fixed"`, `"time_gap"`, `"relative_braking"` or `"dynamic"` | `"fixed"` | how a train at level 3 or 4 sets the safety margin that it keeps behind the tail of the train ahead | `scene.safety_margin.kind.invalid` |
| `safety_margin_time_gap_seconds` | number, 0 to 60 | 1 s | time gap of the kind `"time_gap"` | `scene.safety_margin.time_gap.invalid` |
| `safety_margin_delay_seconds` | number, 0 to 60 | 0.5 s | delay of the kind `"relative_braking"` | `scene.safety_margin.delay.invalid` |
| `safety_margin_communication_delay_seconds` | number, 0 to 60 | 1 s | communication delay of the kind `"dynamic"` | `scene.safety_margin.communication_delay.invalid` |
| `safety_margin_control_delay_seconds` | number, 0 to 60 | 1 s | control delay of the kind `"dynamic"`, for the train units without a `control_delay_seconds` of their own | `scene.safety_margin.control_delay.invalid` |
| `safety_margin_odometer_error_m` | number, 0 to 100 | 5 m | error of the odometer of a train at a signal, for the kind `"dynamic"` | `scene.safety_margin.odometer_error.invalid` |
| `safety_margin_odometer_error_share` | number, 0 to 1 | 0.05 | share of the distance since that signal that adds to this error | `scene.safety_margin.odometer_error_share.invalid` |
| `safety_margin_gnss_error_m` | number, 0 to 100 | 0 m | error of satellite positioning, for the kind `"dynamic"` | `scene.safety_margin.gnss_error.invalid` |
| `virtual_coupling_services` | array of service ids | empty | the services whose trains may couple; empty lets every train in a level 4 area couple | `scene.virtual_coupling.service.unknown` |

Route choice. With the five weights at their defaults, a plan takes the
earliest arrival, as described under [live journeys](#passengersjson). With any
other value, a plan takes the least generalised cost: the sum over its legs of
the walking weight times the walk, the waiting weight times the wait, the
transfer penalty for every train after the first, and the in-vehicle weight
times the time on board, multiplied by the crowding weight on a train whose
on-board occupancy is above `passenger_onboard_crowding_threshold` when the
passenger plans.

Dwell model. beta0 is the fixed time of a stop, beta1 is added when the platform
is crowded, beta2 is the time per boarding passenger at a door, beta3 and beta4
are added to the time of each boarding passenger when the platform or the car is
crowded, beta5 and beta6 give the time per alighting passenger at a door, and
beta7 is added to the time of each alighting passenger when the train is
crowded. The defaults are the Santiago de Chile metro calibration described
under [the dwell of a stop](#servicesjson). Each crowding flag applies when the value is above its
threshold. The occupancy rate of a platform counts the passengers who waited
there before the train let anyone off and those who alight, each once, against
the capacity of the platform. Passengers held at the station entrance do not
count. The tab **Dwell Time Model** of the **Passengers** dock edits the
four keys: an edit sets the key that it changes, also to its default value,
and **Restore defaults** leaves all four out. [The dwell model](dwell-model.md)
explains the model, its assumptions and its defaults with a worked example.

Dwell control. When a train comes to a stand at a stop, dwell control compares
its departure with a target: the latest departure of another train of the same route from that
station plus `dwell_control_headway_fraction` times the planned headway between
the two trains. A train that would leave before the target is held until it,
for at most `dwell_control_max_hold_s` after the model dwell. A train that
arrived more than `dwell_control_late_threshold_s` late, not counting its holds
at earlier stops, may leave after `dwell_control_min_s` or its planned dwell,
whichever is longer, when that is not before the target. The passengers who
cannot board in the shorter dwell are left behind and plan again. Holding wins
over shortening. A train that dwell control did not change on arrival is
checked once more in the last step of its dwell, the step before it would
leave, because the train ahead may have left in the meantime; that second check
can only hold the train, not shorten its dwell. Dwell control does not act at
the last stop of a train or at the stop where its run ends.
`dwell_control_services` and `dwell_control_stations` limit it to the trains of
some services and to some stations. When both list something, it acts only on
listed services at listed stations. At every other stop the train keeps the
dwell that it has without dwell control, and its departure still sets the target
of the train behind it. A run where dwell control acted counts as a run with
measures for the [delay
baseline](delay-analysis.md#delay-comparison-against-a-baseline).

Transfer connections. A train waits only for the
[transfer connections](#transfer-connections) of `services.json`, up to their own
`max_wait_seconds` or `connection_hold_max_s`. Older releases had the keys
`connection_holding`, which held a train for any feeder train that brought
transferring passengers, and `connection_hold_min_passengers`. This release
still reads both, checks their type and does nothing with them, and the writer
leaves them out. A case with `connection_holding` set to `true` and no transfer
connections loads with the warning `scene.transfer.legacy_holding`: its trains
no longer wait until you add transfer connections.

Virtual coupling. When `virtual_coupling_services` lists services, a train
couples only to a train when both services are listed. Any other pair in a
level 4 area is separated as at level 3. The blocking times stay those of
level 4.

Safety margin. A train at level 3 or 4 keeps the safety margin m behind the
tail of the train ahead in the same direction; at level 3 it stops m behind
that tail, and at level 4 it couples and follows m behind it. The margin is
computed for each pair of trains in each step, from the speed vF of the
follower and vL of the train ahead, and with m0 for `end_of_authority_margin_m`:

- `"fixed"`: m = m0.
- `"time_gap"`: m = m0 + vF times `safety_margin_time_gap_seconds`.
- `"relative_braking"`: m = m0 + max(0, dF - dL) + vF times
  `safety_margin_delay_seconds`, where d = v² / (2 b) is the braking distance
  of a train at the speed v, its own or that of the train ahead when that is
  lower, with the braking deceleration b of its train unit
  (`max_deceleration_ms2`, of the composition as described under
  [rolling stock](#rolling_stockjson), and lower with
  [passengers on board](#mass-of-the-passengers)).
- `"dynamic"`: m = m0 plus a part for each of four risk factors:
  - the errors in the positions of the two trains, each
    `safety_margin_odometer_error_m`, plus
    `safety_margin_odometer_error_share` times the distance that the head of the
    train has run since the last signal, plus `safety_margin_gnss_error_m`. The
    last signal is the start of the block section, on the route of that train,
    that holds its head;
  - the communication delay: max(0, vF - vL) times
    `safety_margin_communication_delay_seconds`;
  - the control delay: max(0, kF vF - kL vL), where k is the control delay of a
    train;
  - an emergency braking of the train ahead: max(0, dF - eL), where eL is the
    smaller of vL² / (2 a), its braking distance with its emergency deceleration
    a, and vL² / (2 bF), the distance that the train needs from the speed of the
    train ahead.

  The control delay and the emergency deceleration come from the train units
  ([rolling stock](#rolling_stockjson)). At level 3, and at level 4 for two
  trains that may not couple, the communication and the emergency braking part
  are 0, because the train keeps its whole braking distance besides the margin.
  At level 4 the speed and the position of the train ahead are those that it had
  the communication delay earlier. The defaults and the formulas are those of
  Quaglietta et al. (2022), <https://doi.org/10.1016/j.jrtpm.2022.100313>, where
  eL is always vL² / (2 a).
  [Level 3](signalling-levels.md#level-3-3-etcs-level-3-moving-block) describes
  the parts and how trains run with them.

The ends of authority that the trains report and the margin that a train keeps
from a train of the other direction stay m0, except that a train held in front
of a single-track zone caps its reported front just before the zone's end of
authority (about 1 mm ahead of its head once stopped there) so that its margin
does not reach into the zone.

Older releases. Release 1.1.2 and older skip the keys that came in 1.2.0
without a message, run the case with their own rules, and leave the keys out
when they save the case: they plan passengers on the planned times plus the
current delay, let a passenger with no route leave at once, spread demand
evenly, keep no passenger history, hold no connection, control no dwell, plan on
the earliest arrival, and use 30 m, 0.278 m/s, 50 m and every train coupling at
level 4. Release 1.1.2 still uses the old dwell coefficients when the case does
not set them. Keep a copy of a case before you save it with an older release.

The legacy export writes the base time and all simulation settings to
`EGTRAINInitialParameters.json`. When a setting that the original program does
not know has a value other than its default, or when the case sets one of the
four dwell model keys at all, also to its default value, the export warns
(`scene.export.compatibility`) that the original program ignores it and uses its
built-in values; an import reads the settings back. The lists of services and
stations in the settings hold the ids that an import gives them: the operating code
of a service and the name of a station.

## `infrastructure.json`

The preferred root keys are `tracks`, `nodes`, `arcs`, `blocks`, and
`connections`. `nodes` and `arcs` are required arrays; the other arrays may be
empty or omitted on input and are emitted by the writer.

- `tracks[]`: `{ "id": string }`.
- `nodes[]`: `id`, `track`, numeric `x_km`, numeric `y_km`. `x_km` is the distance along the track in km (chainage), not a map coordinate. Along every arc, `x_km` must not go down from the `from` node to the `to` node, or validation reports the error `scene.topology.order`. `y_km` is a second coordinate in km. The length of an arc is the straight distance between its two nodes in X and Y, so with `y_km` at 0 it is the difference of `x_km`. [Bring in track geometry from GIS](how-to.md#bring-in-track-geometry-from-gis) shows how to get the values from a map.
- `arcs[]`: `id`, `track`, `from`, `to`, numeric `curvature_radius_m`,
  `gradient_percent`, and `speed_limit_ms`. The simulation uses
  `gradient_percent` unchanged as rise per length: `0.01` means a 1% slope.
  The key keeps its legacy spelling for compatibility. Loading, editing and
  saving do not rescale the value; the editor labels it "Gradient (rise/length)".
- `blocks[]`: `id`, `track`, numeric `length_km`. Block IDs cannot contain `/`,
  which is reserved as the separator in connection-derived section identities.
- `connections[]`: `id`, `from`, `to`, and optional numeric `speed_limit_ms`.

## `stations.json`

The root key is `stations`. Each station has required string `id` and `name`
(`name` may be empty), optional numeric `position_km`, and optional
`platforms`. A platform has an `id`, an optional `nodes` array of node IDs,
and optional positive finite `length_m` and `width_m` values. Missing dimensions retain the V1 compatibility
defaults of 100 m by 2.5 m. The passenger runtime derives integer platform
capacity from the effective dimensions and rejects values that produce less
than one passenger or exceed its integer capacity field.

A station may require a longer stop, for example for a change of crew. All
three keys are optional:

| Key | Type | Default | Meaning | Error |
| --- | --- | --- | --- | --- |
| `minimum_dwell_seconds` | integer, 0 to 86400 | none | least time in seconds that a train stands at a call at the station | `scene.station.minimum_dwell.invalid` |
| `minimum_dwell_reason` | string | empty | why, such as `"crew change"`; shown with the minimum in the views. No tab, line break or other control character | `scene.station.minimum_dwell.reason` |
| `minimum_dwell_except_services` | array of service IDs | empty | services whose calls at the station keep their own dwell | `scene.station.minimum_dwell.service` for an unknown service |

A call at the station lasts at least the longer of the stop's `dwell_seconds`
and `minimum_dwell_seconds`, and the passenger-dependent dwell when that is
longer still ([`services.json`](#servicesjson)). A train that passes the
station without a stop there is not affected. The planned times of the stops
are not moved: the warning `scene.station.minimum_dwell.late` names a stop with
a planned departure whose planned stop is shorter than the minimum, so that its
train leaves late there. The planned stop runs from `planned_arrival_seconds`
to `planned_departure_seconds`, or is the `dwell_seconds` of a stop with a
planned departure and no planned arrival. A train that starts at its first
stop stands there for the longer dwell before its planned departure. Dwell
control never shortens a call below the minimum. Renaming a service in the editor rewrites the exceptions,
and a service that a station lists cannot be deleted. The legacy export writes
the longer dwell in the timetable of each stop, since the original program has
no minimum dwell of a station. A station with `minimum_dwell_seconds` above 0 makes
the case schema version 3; a minimum of 0 changes no run and leaves the version as it is ([Versions](#versions)).

A station can also have optional numeric `area_start_km` and `area_end_km`: the
stretch of chainage, in km like `position_km`, whose blocks give its headways
in the macroscopic model that a run writes (`Events.csv`, `Processes.csv` and
`Processes_And_Connected_Events_Overview.csv` in `TrainTrajectories`). Give both
keys or neither; one alone is the error
`scene.station.area.incomplete`. The start must lie below the end, or
validation reports the error `scene.station.area.invalid`. A section of a
train's blocking times counts when a stretch of it lies inside the area, an
infrastructure element of levels 3 and 4 when it lies inside. Without the keys,
the default area of a station is its interlocking area: the block sections of
the train's route containing its timetable point at the station, extended
outward through the station's connected switch sections and crossovers up to
its outer switches on each side, without crossing another station, reaching
past halfway to it or entering its area. The area changes only these files,
not what a run does.

## `signalling.json`

Required root arrays are `signals` and `routes`.

- `signals[]`: required string `id` and optional string `protected_section`.
  `protected_section` names one exact derived runtime section (a base block
  alias is accepted for V1 compatibility); it is omitted when empty. Signal
  failures resolve through this binding, while direct base-block incident
  targets remain supported. A signal-failure target that matches both a signal
  ID and a section reference is ambiguous and invalid.
- `routes[]`: required `id` and string-array `blocks`; optional string
  `corridor` and boolean `reversed`. A route runs in reverse when its sections
  are listed in reverse order. Validation reports `scene.route.direction` for a
  route marked `reversed` whose sections run forward.
- `signalling_areas[]`: required `id`, numeric `start_km`, numeric `end_km`,
  and integer `level` from 0 through 5; optional `track` refers to a canonical
  track ID. The array is optional. The editor writes -99999999 as the level of an
  area whose system is not chosen yet; the loader reads the number and
  validation reports it.
- `block_dependencies[]`: `{ "block": string, "depends_on": string }`.
- `single_track_restrictions[]`: preferred explicit
  `start_block`, `end_block`, `protected_start_block`, and
  `protected_end_block`. See [Single-track restrictions](#single-track-restrictions).
- `station_boundaries[]`: required `entrance_block`, optional `exit_block`,
  and optional boolean `direction`.

A signalling area covers a native section only when the section's complete
coordinate span lies inside the area. The span is compared with the chainage of
the section's own track, and each edge has a tolerance of 1e-8 km. A section
that an area edge cuts is not covered by that area. Network-wide areas are applied before
track-scoped areas; a track-scoped value overrides the network-wide value.
Either connected track matches a derived switch section. Different values at
the same precedence tier that cover one section are invalid. The builder
applies areas after base and switch sections exist and before routes copy them.
A section with no matching area retains the unset signalling value. The loader
and writer never create a default level. Runnable validation reports the route
sections without a level in one `scene.signalling.level.missing` warning;
sections that are on no route are not reported. When the scene has areas, the
warning's suggested fix lists the stretches of each track without a level and
the areas next to each.

Area diagnostics name the area and give the values behind them:

- `scene.signalling_area.range` (error): the message shows `start_km`, `end_km`
  and the extent of the blocks of the network or of the area's track.
- `scene.signalling_area.level` (error): the message shows the level that lies
  outside 0 to 5. An area without a chosen system gets the message "has no
  signalling system" instead.
- `scene.ref.unresolved` on `signalling_areas[].track` (error): the message
  names the unknown track and lists the tracks of the network.
- `scene.signalling_area.conflict` (error, runnable validation): one error for
  each pair of areas that give sections different levels, with the number of
  sections, the first one, its km range and the name of both levels.
- `scene.signalling_area.splits_section` (warning, runnable validation): one
  warning for each area edge that lies inside a route section, naming the
  section and its km positions, because that section is not part of the area.
- `scene.signalling_area.empty` (warning, runnable validation): the area
  contains no complete section; the message shows the extent of the blocks.

What each level does, and how signalling areas differ from block sections, is in
[Signalling levels](signalling-levels.md).

Validation reports the arcs of a route that its trains cannot brake or start on
in one `scene.route.gradient.steep` warning per route and composition that a
service uses. The braking limit of a composition is
`mass_factor * max_deceleration_ms2 / g`, applied to descents. The starting
limit is the tractive effort at 0 m/s divided by `g * total_train_mass`,
applied to ascents; other resistances are ignored. Both limits are in the unit
of `gradient_percent` and are those of the empty train: with
[passengers on board](#mass-of-the-passengers) they are lower. A route driven in
reverse sees the opposite sign of each stored value. The warning names the
steepest arcs with their stored values. A route whose direction cannot be
resolved is compared by absolute value with the smaller limit.

Section references are resolved from the transient section inventory derived
from the authored tracks, blocks, arcs, and connections. Route order is
authored order. Adjacent sections must remain contiguous and keep one direction
inside a connected region. Scenes carrying legacy-import provenance retain
their historical jumps between different regional coordinate systems with a
validation warning; newly authored scenes require a declared connection.
Unknown or malformed
compound section tokens are invalid. The inventory is not persisted as a
second topology model.

### Single-track restrictions

A restriction holds a single-track stretch for one direction. `start_block` and
`end_block` are the first and last plain sections of the stretch, in either order. `protected_start_block` and
`protected_end_block` are the sections at its two ends where a passing loop
joins it. The stretch consists of these four sections, every section between
`start_block` and `end_block` on a route that contains both, and every section
that shares track with one of them, such as a switch section over a block of
the stretch. A route is affected by the sections of the stretch that it
contains.

While a train is in the stretch, trains on routes of the opposite direction see
all its sections as occupied and wait in front of it, at the loop if their route
has one. The direction of a train follows the order of the sections of its
route; the optional `reversed` flag has to agree. If trains of both directions
are already inside, the previous holder keeps priority. Otherwise a reservation
decides, and of simultaneous requests on a free stretch the forward direction
wins.

A train asks for a free stretch before its next movement could take away its
last chance to brake in front of it. The calculation uses the inverse braking
curve and an upper bound on next-step speed from the train's starting tractive
effort, mass, resistances and current arc, and includes the approach speed
targets of fixed-block signalling. A train that is due at its entry asks too.
A failed or non-finite braking lookup, or a braking point before the route
origin, asks at once. A granted reservation lasts until the train has passed
the stretch, has ended its run, or has a changed route, destination or entry. A
train whose run ends before the stretch, through a cancellation or a breakdown,
does not ask for it.

A request is refused, and the train waits in front of the stretch, in these
cases:

- A train of the other direction blocks its way out: the track right after the
  stretch where that train stands, runs toward and can no longer stop, or holds
  for a further stretch. Otherwise the two trains would meet head to head.
- There is no room for the train after the stretch, behind the trains of its own
  direction that wait there for the next stretch. Otherwise the last of them
  would stand in the stretch and keep it held.
- An active `track_closure` lies in the stretch, on its way out or so close
  after it that the train cannot clear the stretch first. A closure that starts
  where the run of the train ends, or after that point, does not count.

Of the trains of one direction on one track in front of a stretch only the
first asks, so the trains of a direction get the stretch in the order in which
they reach it. A train that stands at a service stop does not ask for the
stretch, and keeps no reservation, until its dwell is over and its planned
departure has come, so a train of the other direction can cross during the
dwell. A stop at a red signal or a breakdown keeps the reservation. A train that
is due to enter the network and would find no room after its first stretch stays
out of the network until there is room.

At signalling levels 0 to 5 each route against the holder gets an end of authority
in front of the stretch, or in front of the way out that the holder needs. If the
stretch starts at the route origin, the authority is at that origin. The
authority uses the existing direction filter, so the holder and same-direction
followers ignore it. The opposing train stops and continues when the stretch is
released. Fixed-block aspects remain in effect too. Without a signalling level the
restriction does not keep opposing trains apart. A train that has to wait needs
a route that gives it somewhere to wait outside the stretch, such as a loop. On
a through route without a loop, neither train enters and both wait in front of
the stretch; a reservation prevents zone overlap but cannot create a passing
place.

A stub track is a track that trains enter and leave at one end. It has no loop at
its closed end, so a restriction over a stub gives `protected_end_block` the same
section as `end_block`. A section named in two roles is one section of the
stretch. A train of the other direction waits at the entry of its route when the
first section of its route lies in the held stretch, and in front of the stretch
otherwise. The stretch is free again when the last train of the holding direction
has left it. At level 0, without the restriction, trains of opposite directions
on a stub pass through each other, or stand head to head until the end of the run
when they meet at a block edge. When two or more trains hold each other for 300 s
or more, EGTRAIN reports the lock-up in `Lockups.txt` ([Run output](run-output.md)),
in the headless output and in **Run Results**, with a hint when a blocked section
is a stub or lies directly in front of one.

Runnable validation reports each restriction whose start, end or protected
blocks have no signalling level in one `scene.single_track.no_effect` warning.
The warning names the restriction by its index in `single_track_restrictions`
and lists the blocks that have no level.

## `rolling_stock.json`

Required root arrays are `train_units` and `compositions`.

Each train unit has an `id` and may have:

- `physical`: all nine numeric keys
  `mass_of_traction_unit_kg`, `mass_of_a_wagon_kg`, `number_of_wagons`,
  `max_speed_ms`, `max_deceleration_ms2`, `frontal_area_m2`,
  `resistance_coefficient`, `jerk_ms3`, and `length_m`, and two optional ones
  that only the safety margin `"dynamic"` uses: `emergency_deceleration_ms2` and
  `control_delay_seconds`.
- `traction_curve`: an array of five-number rows `[v_lower, v_upper, c0, c1, c2]`.
- `passenger_capacity`: an integer from 0 to 100,000, the passengers the unit carries.
- `source`: an object whose independent string keys are `data_file` and
  `traction_file`.

The two source paths are explicit relationships. A `data_file` does not imply
a matching name, prefix, or `T_` file; the same applies in the other direction.

Without `emergency_deceleration_ms2` the emergency deceleration of a unit is
1.2 m/s², or its `max_deceleration_ms2` when that is higher. A value below
`max_deceleration_ms2` is an error (`scene.train.emergency_deceleration`). Without
`control_delay_seconds`, a number from 0 to 60 (`scene.train.control_delay`), the
control delay is `safety_margin_control_delay_seconds` of the case. A train takes
the lowest emergency deceleration and the longest control delay of its units. The
legacy export has no field for either and leaves them out with a warning.

Each composition has `id` and a string-array `units` of train-unit IDs.

A train carries the sum of the passenger capacities of its units when every
unit has one. Otherwise it carries 300 plus 300 per wagon, and a composition
whose units only partly have a capacity gets a warning. The legacy export has
no field for the capacity and leaves it out with a warning.

### Mass of the passengers

The masses of a train unit are those of the empty unit. Each passenger on board
adds `passenger_mass_kg` of the [simulation settings](#simulation-settings) to the
train, from the moment the passenger boards until it alights. With T for the mass
of the traction units, W for that of all wagons and P for that of the passengers
on board, all in kg:

- the mass in the resistance of gradients and curves is T + W + P;
- the mass in the equation of motion is 1.09 T + 1.06 W + P. The factors 1.09 and
  1.06 stand for the rotating parts, which do not change with the load;
- the running resistance counts P with the wagons, or with the traction unit of a
  train without wagons;
- the braking deceleration is `max_deceleration_ms2` times
  (1.09 T + 1.06 W) / (1.09 T + 1.06 W + P), because the brake force stays that of
  the empty train. With `passenger_brakes_adapt_to_load` it stays
  `max_deceleration_ms2`;
- the emergency deceleration, which the `"dynamic"` safety margin assumes for the
  train ahead, stays that of the unit. The train behind does not know the load of
  the train ahead, and the lighter train stops sooner.

A full train therefore accelerates slower, uses more energy and brakes over a
longer distance than an empty one. A train whose braking deceleration drops below
what a descent takes from it cannot hold its speed there, as an empty train cannot
on a steeper descent.

The default of 75 kg is an assumption of this program for an adult with hand
luggage, not a value from a source. Enter the average mass that fits the passengers
of the case, or 0 to leave them out. Enter 0 also when the masses of the units
already include passengers, as those from the attribute `bruttoWeight` of a railML
file do; otherwise the passengers count twice.

## `services.json`

The root key is `services`. Each service has required `id`, `composition`,
`route`, and `stops`. The ID is the unique cross-file reference and remains
the stable service identity even when the service is repeated. `operating_code`
is optional and defaults to the service ID; it may be shared by distinct
services. Runtime occurrence identity is the pair
`(service_id, occurrence)`, with a 1-based occurrence number, and its existing
display key is `service_id-occurrence`.

`category` is optional string metadata in schema V1. Missing or empty means no
category; the writer omits empty values. The editor offers Intercity, Regional,
High speed/international, Freight, Metro/urban and Suburban, and preserves
unknown strings exactly. Category does not affect simulation or inferred train
display types. Case folder and case file saves preserve it; legacy export omits it
because the old format has no category field.

`visualization_color` is an optional string in schema V1 that sets a display
colour for the service. The accepted form is `#RRGGBB`, with six hexadecimal
digits in either case, for example `#3C8DD2`. The loader keeps the text as
written. It is for display only and does not affect the simulation. The writer
omits it when unset, so a scene without it is saved unchanged. Folder and
case file saves preserve it; legacy export omits it because the old format has
no field for it. Any other non-empty text gives the validation warning
`scene.service.color.invalid`, and the default train colour is used for that
service.

Optional runtime controls are:

- `performance_percent`: percentage, default `100.0`, finite range `1..100`.
  It scales available tractive effort and the commanded maximum speed, but not
  braking, mass, composition data, recovery, or buffer settings.
- `maximum_speed_kmh`: positive finite speed in km/h. It is a service cap and
  is applied as `min(composition max speed, service cap)` before performance
  scaling. The writer omits it when it is not configured.
- `entry_time_seconds`: finite non-negative seconds relative to the scene
  base-time origin, at which the train enters at the start of its route.
  Without it the train starts at its first stop and leaves it at the planned
  departure ([the rule](delay-analysis.md#units-and-the-reference-timetable)).
  The historical boolean `through` remains readable and
  writable, but the stop list determines scheduled calls.
- `standby`: boolean, default `false`, written only when `true`, in schema 3.
  Its trains are built in every run but remain dormant until a `short_turn`
  forms them. They hold no track or authority, take no passengers and have no
  Run Results row while dormant. Each occurrence counts toward the train and
  memory limits. The service has its own route, stops, times and composition.
  Its first stop must be the station where the train turns
  (`scene.measure.short_turn.return_start`), on the platform where it arrives.
  The stop must lie past the start of the route and have a planned departure,
  or the run does not start (`scene.native.standby.start`).
  `entry_time_seconds` is ignored: the train always starts at its first stop. No rolling stock
  connection, including a split or join part, may use it
  (`scene.connection.standby`). A passenger leg may not name it
  (`scene.passenger.leg.standby`); passengers plan it when it becomes available.
  A service that no short turn names gives the warning
  `scene.service.standby.unused`. Legacy export skips it with
  `scene.export.compatibility`, because standby services have no legacy form.
- `timetable`: id of the [timetable variant](#timetable-variants) that the
  service belongs to, in schema 4. Without it the service is part of the
  regular timetable. The writer omits it for regular services.
- `repeat`: an object with positive finite `headway_seconds` in seconds. Its
  optional positive integer `count` is the total number of occurrences,
  including the base occurrence, and overrides the duration/headway horizon.
  When omitted, the horizon remains `ceil(duration_seconds / headway_seconds)`.
  Stop and entry offsets remain `(occurrence - 1) * headway_seconds`.

`repeat.operating_code_step` is optional, nonzero, and valid only when the
  base operating code is decimal digits. It adds the step for each occurrence
  (for example `1723`, `1725`, `1727` with step `2`). Invalid stepped input is
  rejected. Without a step, repeated services expose a readable
  `base-operating-code-occurrence` code. The canonical service ID never
  advances or changes. Run selection uses a set of `(service_id, occurrence)`
  identities; an empty set builds all occurrences, while a non-empty set must
  name occurrences inside each service's horizon.

Each stop has required string `station` and numeric `dwell_seconds`, plus an
optional string `platform`. The planned timetable keys are:

- `planned_arrival_seconds`: optional numeric planned arrival.
- `planned_departure_seconds`: optional numeric planned departure.
- `dwell_seconds`: required finite non-negative planned dwell in seconds.

Arrival and departure are independently optional on every stop. There is no
last-stop-only departure rule. Legacy timetable `-1` values are preserved as
missing planned fields; the importer does not synthesize a value from the
other field. Validation may warn when an intermediate schedule is incomplete.
These are input plans in seconds relative to the scene's base-time origin, not
simulation results.

A train stands at a stop for `dwell_seconds`, counted from its arrival in steps
of one second, and also until the planned departure of the stop when it has
one. Boarding and alighting passengers can make the stop longer, never shorter:
the stop lasts the passenger-dependent dwell when that is longer than
`dwell_seconds`. The passenger-dependent dwell is 0 when nobody boards or
alights, so a stop without passengers lasts exactly its planned dwell, in a
scene without passengers as well. Otherwise, for boarding count `B_ij` and
alighting count `A_ij` at door j of car i, the model computes:

```text
A_speedup = min(A_ij, 1 / beta6) when beta6 > 0, otherwise A_ij
door_ij = B_ij * (beta2 + beta3 * delta1 + beta4 * delta2(i))
        + A_ij * (beta5 * exp(-beta6 * A_speedup) + beta7 * delta3(i))
dwell = beta0 + beta1 * delta1 + max_ij(door_ij)
```

Each car, including the traction unit, has two doors. Passengers are split
equally over cars, with any remainder in the last car, then split between its
doors with Gaussian draws. `delta1` is 1 when waiting passengers divided by
platform capacity exceeds `passenger_platform_crowding_threshold` (0.65).
`delta2(i)` is 1 when boarding passengers in car i exceed
`passenger_car_boarding_threshold` (15). `delta3(i)` is 1 when on-board
occupancy exceeds `passenger_onboard_crowding_threshold` (0.7); the simulator
uses the train's aggregate occupancy for its cars. The crowding terms apply
per passenger, and the exponential uses that door's own alighting count,
capped at `1 / beta6` when `beta6 > 0` so that the per-passenger time stays at
least `beta5 / e`.

The default coefficients beta0 to beta7 are
`[5.631, 0.000, 0.815, 0.564, 0.016, 2.012, 0.086, 0.562]`, a calibration on
the Santiago de Chile metro. The model follows Gibson, Baeza and Willumsen (1989), "Bus-stops,
congestion and congested bus-stops", *Traffic Engineering and Control* 30(6),
as used by Fernandez, Burgos and Cortes (2007)
([`Train::computePaxDependentDwellTimeAtStations`]). With positive `beta6`,
capping the speed-up at `1 / beta6` keeps the alighting time growing beyond
about 11.6 passengers per door (each extra passenger adds `beta5 / e`, about
0.740 s) instead of falling as in the uncapped source model. At a station with
`minimum_dwell_seconds` the planned dwell of a call is the longer of
`dwell_seconds` and that minimum ([`stations.json`](#stationsjson)). The
guide page [The dwell model](dwell-model.md) works through an example.

An empty `stops` array means no scheduled calls without requiring `through`.
Nonempty stops take precedence over `through: true`. Legacy export writes the
actual stops, or an empty timetable for no calls; legacy import marks an empty
timetable as through. The legacy timetable names only the station of a stop, and an
import makes a platform of each node at a position of the station. Where the route
then reaches more than one, the export warns with `scene.export.compatibility`, and
after an import the platform has to be chosen again.

Planned route events must be finite, non-negative, ordered and no earlier than
explicit entry. Departure before arrival blocks Run. Inert off-route context
can retain finite historical negative offsets. Missing intermediate departures
and dwell exceeding the arrival/departure window are advisory warnings, not
physical running-time predictions.

### Rolling stock connections

The optional root array `rolling_stock_connections` says that the train of one
service continues as another service. Without connections the writer leaves the
key out. Each connection has:

- `id`: required string, unique among the connections.
- `from_service`: required id of the arriving service.
- `to_service`: required id of the service that the train continues as.
- `station`: required id of the station where the train turns: the last stop of
  `from_service` and the first stop of `to_service`.
- `part`: optional integer, counted from 1 at the front. In a split it places `to_service` in the arriving train, counted in the arrival direction; in a join it places `from_service` in the leaving train, counted in the departure direction. Ordinary 1x1 connections omit it.
- `min_turnaround_seconds`: optional integer from 0 to 86400, the least time
  from the arrival of the train to its departure as `to_service`. Without it
  `simulation_settings.default_turnaround_seconds`, `default_split_seconds` or `default_join_seconds` applies according to the component kind. One split or join uses the longest resolved time of its connections.
- `occurrences`: optional array of occurrences of `from_service`, counted from 1,
  that continue. Without it every occurrence does.
- `occurrence_offset`: optional integer, default 0. Occurrence n of
  `from_service` continues as occurrence n + `occurrence_offset` of `to_service`;
  an occurrence without such a partner runs on its own.

```json
{
  "services": [],
  "rolling_stock_connections": [
    {"id": "turn-b", "from_service": "IC100", "to_service": "IC101", "station": "B", "min_turnaround_seconds": 300}
  ]
}
```

A split groups one arriving train with several leaving trains; a join groups several arriving trains with one leaving train. Every connection of either kind must give a distinct `part` from 1 to the number of parts. Their compositions' units, read in the whole train's direction, must concatenate to the whole train, including repeated identical units. A part running in the opposite direction has its unit order reversed for this check. A many-to-many group is invalid. Every arriving train must run in one direction and every leaving train in one direction. The arrival and departure directions may be opposite, as at a stub terminus.

At a split the parts stand where the arriving train stood. In the same direction, part 1 leads and each further part stands right behind the part ahead. After reversal, the last part leads with its head at the arriving tail; the other parts follow in reverse part order, without added gaps. The parts are ready the split time after the arrival. A rear part leaves no earlier than its own time and only once no part ahead of it stands in its way, also when a part between them was cancelled: at a fixed-block level once it has left the section of the head of the rear part and every section connected to it, such as a switch section over the same track, at levels 3 and 4 once its tail is more than `end_of_authority_margin_m` ahead.

At a join the first train to arrive stands at the platform as usual. Each later train calls 2 m behind the tail of the rearmost one standing, or where it already is when that is closer. It may close up past the zero aspects and the movement authorities of that train while no other train is in its way, and no signal failure, closure, single-track zone held the other way or reservation of the other direction lies on the stretch between them or on a section connected to it. A train is in the way when it is on one of these sections and its own way runs over the track of the approach or crosses it; a train at the next platform is not, and neither is one that runs behind. From the call-on point, the start of the section of the partner's tail at a fixed-block level or `end_of_authority_margin_m` before its stand at levels 3 and 4, it runs at no more than 20 km/h, or the lower limit of the track. The arriving trains of a join must run over the same track over the length of the joined train before the station. At levels 0, 1, 2 and 5 a train cannot start in a block section where another train of the join already stands: it then never enters, and the join does not complete. At levels 3 and 4 it can, behind that train. At every level the two must not overlap at the start. Once every arriving train has dwelt, the joined train is formed and leaves the join time after the latest arrival at the earliest. In the same direction its head is where the head of the first train stood. After reversal its head is where the rearmost arriving tail stood, so the train that arrived last leads on departure. The coupling gaps are removed from the joined length. All passengers alight at the station of a split or join.

A cancellation, a breakdown that ends a run, or a short turn of any train of a split or join drops the whole split or join, and each train runs on its own. A split or join that reverses is also dropped when a leaving train cannot stand on its route where the arriving trains actually stand, for example when the closing train of a join stops a few metres short of its call with its tail beyond the switch where the leaving route turns off.

The train stands on its platform from its arrival as `from_service` to its
departure as `to_service`, so the platform sections are never free in between.
It leaves no earlier than its arrival plus the minimum turnaround, and no
earlier than the planned departure of `to_service`; a late arrival therefore
delays `to_service` by what the planned time beyond the turnaround does not
absorb. A train formed by a connection starts at its first stop, and the entry
time of `to_service` is ignored for it. When a measure or a breakdown ends the
run of the arriving train before `station` or at it, or cancels the leaving
train, the handover is dropped and both run on their own. A breakdown that only
holds the arriving train at `station` delays the handover until it ends.

| Code | Severity | Meaning |
| --- | --- | --- |
| `scene.ref.unresolved` | error | `from_service`, `to_service` or `station` names nothing |
| `scene.connection.station` | error | `station` is not the last stop of `from_service` or not the first stop of `to_service` |
| `scene.connection.self` | error | `from_service` and `to_service` are the same service with offset 0 |
| `scene.connection.composition` | error | a turnaround has different compositions, or the parts in front-first order do not concatenate to the whole train |
| `scene.connection.turnaround` | error | `min_turnaround_seconds` is outside 0 to 86400 |
| `scene.occurrence.invalid` | error | an occurrence is not positive, or not an occurrence of its service |
| `scene.connection.predecessor` | error | a train is formed from more than one train without explicit parts |
| `scene.connection.successor` | error | a train continues as more than one train without explicit parts |
| `scene.connection.part` | error | missing, nonpositive, repeated or nonconsecutive parts, or a part on a turnaround |
| `scene.connection.shape` | error | one component has several arriving and several leaving trains |
| `scene.connection.join_order` | warning | a part behind another in physical arrival order is planned to arrive before the part ahead of it |
| `scene.connection.split_order` | warning | a part behind another in physical departure order is planned to leave before the part ahead of it |
| `scene.connection.standby` | error | `from_service` or `to_service` is a standby service |
| `scene.connection.cycle` | error | a train is formed from itself through a chain of connections |
| `scene.connection.entry_time` | warning | `to_service` has an entry time, which its connected trains ignore |
| `scene.connection.turnaround.short` | warning | the planned time between arrival and departure is shorter than the turnaround, so the train leaves late |
| `scene.native.connection.platform` | error when a run starts | the two stops are not on the same platform |
| `scene.native.connection.start` | error when a run starts | the leaving train cannot stand at its first stop, or the route of a split part or of a joined train does not cover its complete standing position, including the same physical track after reversal |
| `scene.native.connection.direction` | error when a run starts | a split or join has mixed arrival directions or mixed departure directions; reversal between two uniform directions is allowed |
| `scene.native.connection.join_track` | error when a run starts | an arriving train of a join does not run over the same track as the others over the length of the joined train before the station, or its route does not reach that far back |
| `scene.native.connection.footprint` | warning when a run starts | the leaving trains stand on other sections than the arriving ones, and the sections that they do not cover are freed at the handover |

Legacy export skips connections with the warning `scene.export.compatibility`.

### Timetable variants

The optional root array `timetables` lists the timetable variants of the case,
such as the timetable that runs while a line is closed. A service belongs to a
variant through its `timetable` key; every other service is part of the regular
timetable. Without variants the writer leaves the key out. Each variant has:

- `id`: required string, unique among the variants.
- `name`: required string, which may be empty; the editor then shows the id.
- `replaces`: optional array of ids of regular services that the variant
  replaces. Without it the variant replaces every regular service. The writer
  omits an empty list.

```json
{
  "services": [
    {"id": "W-PG", "timetable": "closure", "composition": "Draisy", "route": "route5", "stops": []}
  ],
  "timetables": [
    {"id": "closure", "name": "Closure Pontrieaux to Lancerf", "replaces": ["R-GP", "R-PG"]}
  ]
}
```

A run builds the occurrences of a variant service only when a
[timetable switch](#timetable-switches) of its scenario covers them. A scenario
without switches leaves the services of every variant out, so it gives the same
results as the same case without them. Only the occurrences that the switches of
the selected scenario build can be selected or left out before a run. A rolling
stock connection, a measure, a breakdown, an entrance delay or a transfer
connection may name a variant service. They apply to the occurrences that a
switch builds. For an occurrence that the run does not build, the whole
turnaround, split or join that it takes part in is dropped, so each other train
of it runs on its own, a transfer connection holds no train, and the other
records apply to no train, as for an occurrence that a run leaves out. A
turnaround, split or join with a regular occurrence that a switch suspends is
dropped the same way. The validator does not count the occurrences of a variant
service toward the train limit of a run (`scene.capacity.runtime`); the run
checks the trains that it builds.

| Code | Severity | Meaning |
| --- | --- | --- |
| `scene.ref.unresolved` | error | a service names a `timetable` that no variant has |
| `scene.id.duplicate`, `scene.id.empty` | error | two variants have the same `id`, or a variant has an empty `id` |
| `scene.timetable.replaces` | error | `replaces` names an unknown service or a service of a variant |
| `scene.timetable.passenger_leg` | error | a passenger leg names a variant service |
| `scene.services.none` | error | every service belongs to a variant, so the case has nothing to run |

Legacy export skips variant services and the variants with the warning
`scene.export.compatibility`, because the legacy files have one timetable.

### Transfer connections

The optional root array `transfer_connections` lets the train of one service
wait at a station for the train of another, so that passengers can change.
Without transfer connections the writer leaves the key out. Each one has:

- `id`: required string, unique among the transfer connections.
- `from_service`: required id of the feeder service, whose train brings the
  passengers.
- `to_service`: required id of the connecting service, whose train waits.
- `station`: required id of the station where the feeder arrives, at a stop
  after its first one, and the connecting train leaves from.
- `max_wait_seconds`: optional integer from 0 to 3600, the longest wait,
  counted from when the connecting train could first leave. Without it
  `simulation_settings.connection_hold_max_s` applies.
- `occurrences`: optional array of occurrences of `to_service`, counted from 1,
  that wait. Without it every occurrence does.
- `occurrence_offset`: optional integer, default 0. Occurrence n of `to_service`
  waits for occurrence n + `occurrence_offset` of `from_service`; an occurrence
  without such a feeder does not wait. With the same service on both sides the
  offset cannot be 0, as a train cannot wait for itself.

```json
{
  "services": [],
  "transfer_connections": [
    {"id": "ic-to-local", "from_service": "IC100", "to_service": "L200", "station": "B", "max_wait_seconds": 240}
  ]
}
```

A connecting train whose dwell is over and whose planned departure has come
waits while the passengers of its feeder cannot board yet and could board before
the wait ends. They can board after the feeder has come to a stand at the
station and they have walked from its platform, which takes
`passenger_walking_seconds_per_platform` for each platform number of
difference. A feeder that stands at the station has brought its passengers,
also when it came early. A feeder that has not arrived counts with its
predicted arrival, as passengers plan with it, also in a run without
passengers. A feeder that is not
predicted there, because it was cancelled or turned short before the station,
its run ended before it, or it has no planned arrival there, is not waited for.
Of several transfer connections of one departure the train waits for the one
whose passengers are ready last within its own wait. In a run with passengers
the wait also lasts while a transferring passenger of the feeder still walks to
the train and reaches it before the wait ends. A train waits only at a stop
where it can be boarded and that is not its last stop, and the wait is over
when the run of the train ends at the station. Each wait is a measure of the
run, named by the `id` of the transfer connection.

| Code | Severity | Meaning |
| --- | --- | --- |
| `scene.ref.unresolved` | error | `from_service`, `to_service` or `station` names nothing |
| `scene.transfer.station` | error | `from_service` does not arrive at `station` (its first stop does not count), or `to_service` does not leave from it |
| `scene.transfer.same_train` | error | `from_service` and `to_service` are the same service and `occurrence_offset` is 0 |
| `scene.transfer.standby` | error | `from_service` or `to_service` is a standby service |
| `scene.transfer.max_wait` | error | `max_wait_seconds` is outside 0 to 3600 |
| `scene.occurrence.invalid` | error | an occurrence is not positive, not an occurrence of `to_service`, or its feeder is not an occurrence of `from_service` |
| `scene.transfer.arrival` | warning | the stop of `from_service` at `station` has no planned arrival, so the connecting train cannot wait for it before it arrives |
| `scene.transfer.order` | warning | a feeder is planned at the station when or after its connecting train is planned to leave, so that train always waits |
| `scene.transfer.legacy_holding` | warning | `simulation_settings.connection_holding` is `true` and the case has no transfer connections |

Legacy export skips transfer connections with the warning
`scene.export.compatibility`.

## `scenarios.json`

The preferred root keys are `default_scenario_id` and `scenarios`. The default
ID selects one named scenario. Each scenario has required `id`, `name` (which
may be empty), and `incidents` array; it may have `description`,
`signalling_level` and `safety_margin_kind`
([Signalling of a scenario](#signalling-of-a-scenario)), `entrance_delays`,
`measures` and `timetable_switches`
([Timetable switches](#timetable-switches)).

Each incident has `id`, `type` (`signal_failure`, `train_breakdown`,
`track_closure` or `speed_restriction`) and finite non-negative
`start_seconds`. Any other type is the error `scene.incident.type`. A signal
failure and a breakdown have a `target`; a track closure and a speed
restriction have none and name their track instead (below).
`end_seconds` is explicitly optional in the JSON shape, but is required for
signal failures, track incidents and legacy full-hold breakdowns. A breakdown
with `reduced_speed_kmh` or `end_at_station` may omit `end_seconds`. A speed cap
then continues until the target reaches its normal route end, and a train that
ends its run at a station stays there to the end of the run. A breakdown needs
an end, a reduced speed or `end_at_station` (`scene.incident.window`). When
present, an end is recovery time and the breakdown interval is
`[start_seconds, end_seconds)`.

A breakdown acts on a running train at its start: the train brakes on its
normal braking curve to a stand and stands until the end. A train that stands at
one of its stops at the start begins its stop there. The optional breakdown
fields are:

- `occurrence`: positive 1-based service occurrence. When omitted, the
  breakdown targets every occurrence of the canonical `target` service.
- `reduced_speed_kmh`: positive finite effective-trajectory speed cap. It
  changes neither composition data nor the canonical service maximum.
- `terminate_at_destination`: boolean request retained after recovery; the
  result is marked when that occurrence reaches its authored route end.
- `end_at_station`: `next`, or the id of a station where the service stops. It
  acts on each targeted train that is in the network while the breakdown is
  active, including one that enters during it. Such a train runs on to the next
  station where it calls, or to that station, at the reduced speed when one is
  given, and stops there. Its passengers alight and plan again from that
  station. The train stays on its track until `end_seconds` and then leaves the
  network; without an end it stays to the end of the run. Passengers waiting for
  it at later stops plan again when the breakdown reaches it. A train that
  enters after the breakdown has ended runs its whole route. It cannot be
  combined with `terminate_at_destination` (`scene.incident.fields`). An unknown
  station is `scene.ref.unresolved`, and a station where the service does not
  stop is `scene.incident.station`. `next` cannot be a station id.

The occurrence must be inside the service's configured repeat range. Signal
failures accept only the legacy target/start/end fields.

A `track_closure` closes track and a `speed_restriction` limits the speed on
it from `start_seconds` to `end_seconds`; the end is required and must be after
the start. A closure still holds in the step at `end_seconds`, as a signal
failure does; a restriction ends before that step. Instead of `target`, a track incident names its track in one
of two ways:

- `sections`: a non-empty array of section references (canonical block ids,
  legacy `@block@` tokens, or compound switch tokens).
- `from_node` and `to_node`: two different node ids joined by exactly one
  track path. The incident covers every block and switch section on that path.

It cannot combine `sections` with `from_node` and `to_node`, and rejects
`target`, `occurrence`, `reduced_speed_kmh`, `terminate_at_destination` and
`end_at_station` (`scene.incident.fields`). Validation reports
`scene.incident.sections.empty` for an empty scope or a path without sections,
`scene.incident.path.missing` when no path joins the nodes or both nodes are the
same, `scene.incident.path.ambiguous` when more than one path joins them, and
`scene.ref.unresolved` or `scene.ref.ambiguous` for a section or node that is
unknown or not unique.

During a track closure, every closed section is held occupied with a stop
target before it, by the same blocking rules as a signal failure: a train that is
already inside a closed section drives out. Trains are not rerouted; they wait
in front of the closed track until it opens. A train does not take a
single-track stretch that it could not leave because of the closure.

A `speed_restriction` also needs `max_speed_kmh`, a number above 0
(`scene.incident.speed`); no other incident may have it. From its start up to
its end every train runs at no more than the lower of the line speed and
`max_speed_kmh`, from where its head enters the first restricted section to
where its tail leaves the last. A train that cannot slow down in time, because
the restriction starts when it is too close or already on it, brakes at its
normal rate until it is at the limit. Restricting a block also restricts the
switch sections over it. The start must lie before the end of the run.
Passengers plan on the longer running time.

```json
[
  {"id": "works-1", "type": "track_closure", "sections": ["4-B0", "5-B0"],
   "start_seconds": 3600, "end_seconds": 12600},
  {"id": "works-2", "type": "track_closure", "from_node": "B0.node.2",
   "to_node": "B0.node.6", "start_seconds": 3600, "end_seconds": 12600},
  {"id": "slow-1", "type": "speed_restriction", "sections": ["4-B0", "5-B0"],
   "start_seconds": 0, "end_seconds": 3600, "max_speed_kmh": 40}
]
```

An entrance delay has `service`, optional integer `occurrence`, `station`, and
numeric `delay_seconds`.

A measure is a dispatching measure, not an incident. Each measure has `id`,
`type`, `service`, `time_seconds`, and the optional `occurrence` and
`from_station`. `type` is `cancel_service` or `short_turn` (below); any other type is the error
`scene.measure.type`. `time_seconds` is finite, 0 or more, and before the end of
the run (`scene.measure.time`). `occurrence` is a positive occurrence of the
service (`scene.occurrence.invalid`); without it the measure acts on every
occurrence. Without `from_station` the service is cancelled completely: a train
that has not entered does not enter, and a train that runs ends its run at its
next stop. With `from_station`, a stop of the service (`scene.measure.station`),
the train runs to that station as timetabled, lets its passengers alight and
leaves the network there. When that station is the first stop of a train that
has not entered, the train does not enter; when a running train has already
left that station, it ends its run at its next stop. Measure ids are unique (`scene.id.duplicate`), and an
unknown service is `scene.ref.unresolved`.

```json
{"id": "cancel-1", "type": "cancel_service", "service": "service-1",
 "occurrence": 2, "time_seconds": 600, "from_station": "station-2"}
```

A `short_turn` measure ends the run of one train at a station, where the same
train continues as the train of another service in the other direction. It has
`id`, `type`, `service`, `occurrence` (required), `time_seconds`, `station`,
`return_service`, `return_occurrence` and the optional `turnaround_seconds`, a
whole number from 0 to 86400. Without `turnaround_seconds` the turnaround is
`default_turnaround_seconds` of the case. The train runs to `station`, where its
passengers alight, and does not call at its later stops. The return train does
not call at its stops before `station` and enters only by taking over the
train there, no earlier than the turnaround after its arrival and no earlier
than its own timetable. The return has to be an existing occurrence of a
service. Set `standby: true` on a service to give the return its own route and
stops without running it in every scenario. Its first stop must be `station`
(`scene.measure.short_turn.return_start`). A measure that never applies leaves
it dormant for the whole run. Formation opens all its stops for passenger
planning in that step. To replace another timetable occurrence, add a
`cancel_service` for that occurrence at the same time. A started standby train
that the baseline did not run is reported as "Not run in baseline" in the delay
comparison; it does not make the comparison incompatible.

```json
{"id": "turn-1", "type": "short_turn", "service": "outbound",
 "occurrence": 1, "time_seconds": 600, "station": "station-2",
 "return_service": "inbound", "return_occurrence": 2, "turnaround_seconds": 120}
```

The validator reports a station that is missing or unknown
(`scene.ref.unresolved`) or that the service does not call at
(`scene.measure.station`), an unknown return service (`scene.ref.unresolved`),
a missing or impossible `occurrence` or `return_occurrence`
(`scene.occurrence.invalid`), a return that does not call at the station or
ends there (`scene.measure.short_turn.return_station`), a standby return whose
first stop is not the station (`scene.measure.short_turn.return_start`), a return of another
composition (`scene.measure.short_turn.composition`), a train that would
continue as itself (`scene.measure.short_turn.self`) and a turnaround out of
range (`scene.measure.short_turn.turnaround`). When the run is prepared, the
layout is checked: the train has to be able to end its run at the station
(`scene.measure.short_turn.station`), the return has to leave from the same
platform, which has to hold the train (`scene.measure.short_turn.platform`),
and the route of the return has to run the other way and let it stand at the
station (`scene.measure.short_turn.turn`). These are errors that stop the run.
During the run a short turn is refused, and changes nothing, when the train
has passed the station or ends its run before it
(`scene.measure.short_turn.passed`), when the return train has entered or will
not run (`scene.measure.short_turn.return_entered`), or when the return train
is itself to form the train (`scene.measure.short_turn.cycle`); the measure
log names both trains and the reason. A case with a short turn is written as
schema 3, so releases that cannot run it refuse the case.

### Signalling of a scenario

Two optional keys let a scenario run the case with other signalling, so that one
case can compare signalling levels and safety margins on the same timetable:

- `signalling_level`: integer `0` to `5`. A run of the scenario gives every
  section with a level this level instead. A section that no signalling area
  covers keeps having none.
- `safety_margin_kind`: one of the values of `safety_margin_kind` in
  [`simulation_settings`](#simulation-settings), which it replaces in a run of
  the scenario. The authority margin and the settings of the kind stay those of the
  case.

Without a key, the scenario runs with the value of the case, and the writer leaves
the key out. `--signalling-level-override` works on the level that the run would
have without it, so with `3to4` a scenario at level 3 runs at level 4.

| Code | Severity | Meaning |
| --- | --- | --- |
| `scene.scenario.signalling_level` | error | `signalling_level` is not from 0 to 5 |
| `scene.scenario.signalling_level.unused` | warning | the case has no signalling area, so the level changes nothing |
| `scene.safety_margin.kind.invalid` | error | `safety_margin_kind` is not one of the kinds |

Legacy export writes the areas with the level and the settings with the kind of
the default scenario, because the legacy files describe one run.

### Timetable switches

A timetable switch makes a scenario run a [timetable variant](#timetable-variants)
for a window of the run, such as while a track closure lasts. The optional
scenario array `timetable_switches` holds them; without switches the writer
leaves the key out. Each switch has:

- `id`: required string, unique among the switches of all scenarios.
- `timetable`: required id of a variant of the case.
- `start_seconds` and `end_seconds`: the window S to E, in seconds from the base
  time.
- `announce_seconds`: optional, the time A at which passengers learn of the
  switch, at or before S. Without it A is S, and the writer leaves it out when
  it equals S.

An occurrence belongs to the window when its first planned departure lies in
it, at S or later and before E, also when the train is due to enter before S.
For each occurrence whose first planned departure lies in a window:

- an occurrence of a service of the variant runs. It ends its run at its last
  stop, also when its route goes on.
- an occurrence of a regular service that the variant replaces is suspended. It
  is cancelled before it enters, at A or when it is due to enter if that is
  earlier, and never enters. A turnaround, split or join that it takes part in
  is dropped, so the train that would have formed it ends its run as planned.

The other occurrences run as in the regular timetable. At S, a train of a
replaced service that is on the network, or due to enter, and whose remaining
route crosses a section closed at S by a `track_closure` of the scenario ends
its run at its last stop before the first closed section. A train whose route
ends where another route runs on the same way into a closed section counts that
section too, since it would stand in front of it. Its passengers alight there
and plan again. A train that has no stop left before the closure, and every
other train, finishes its run. The cancellations and the ends of runs are
measures of the run: the measure log and Run Results list them under the switch
id, marked as a timetable switch. Passengers who planned a suspended train or
ride a train that ends early plan again. Passengers cannot plan on a train of
the variant before A: until then it has no stop where they can board. From A
they see it, also those who plan again because a suspended train was
cancelled, and passengers who wait at a station where a train of the variant
halts are offered it: they take it when it reaches their destination earlier
(event reason `timetable_switch`). The ends of runs of the trains on the
network still come at S.

```json
{"id": "switch-1", "timetable": "closure", "start_seconds": 3600, "end_seconds": 12600}
```

A switch may also list `transitions`, rules for single trains that take the
place of the rule above for their train; without rules the writer leaves the
key out. Each rule has:

- `service` and `occurrence`: a train of a regular service that the variant
  replaces and whose first planned departure is before S. One rule per train.
- `end_at_station`: the id of a stop of the service after its first, or `next`
  for the next stop of the train, the stop where it stands included.
- `continue_as`: optional, the `service` and `occurrence` of a train of the
  variant whose first stop is that station and whose first planned departure
  lies in the window. Its route has to start before that stop, so that the
  train can stand there; a route that starts at the station gives
  `scene.measure.short_turn.turn`. A rule with `next` cannot continue, and two
  rules cannot continue as the same train.

At S the rule ends the run of its train at the station, as a `cancel_service`
from that station does: a train that has passed it ends at its next stop. With
`continue_as` the train turns there into the variant train, as a `short_turn`
measure does with the turnaround of the case: it stands at its platform until
the variant train leaves, no earlier than the turnaround after its arrival. A
variant train that a rule continues as enters no earlier than S, so that it
waits for the rule. When the run is prepared, the layout checks of a short
turn apply (`scene.measure.short_turn.station`, `.composition`, `.platform`,
`.turn` and the others). When the short turn is refused at S, the train still
ends its run at the station, the variant train runs on its own, and the measure
log gives the reason.

To bring the rolling stock back into the regular timetable at E, connect the
last train of the variant to a regular train with a
[rolling stock connection](#rolling-stock-connections). A connection with a
train that does not run is dropped, so in a scenario without the switch the
regular train runs on its own.

```json
{"id": "switch-1", "timetable": "closure", "start_seconds": 3600, "end_seconds": 12600,
 "announce_seconds": 2400,
 "transitions": [
   {"service": "outbound", "occurrence": 3, "end_at_station": "station-2",
    "continue_as": {"service": "shuttle", "occurrence": 1}},
   {"service": "outbound", "occurrence": 4, "end_at_station": "next"}
 ]}
```

| Code | Severity | Meaning |
| --- | --- | --- |
| `scene.ref.unresolved` | error | `timetable` names no variant of the case, or a rule names an unknown service or station |
| `scene.id.duplicate` | error | two switches have the same `id` |
| `scene.timetable.window` | error | a time is negative or not finite, or `end_seconds` is not after `start_seconds` |
| `scene.timetable.overlap` | error | the window of a switch starts before the window of an earlier switch of the scenario ends |
| `scene.timetable.announce` | error | `announce_seconds` is negative, not finite or after `start_seconds` |
| `scene.timetable.transition` | error | a rule names a service that the variant does not replace, an occurrence that the service lacks or that leaves at S or later, a train that another rule names, or a station that is not a later stop of the service; or its `continue_as` train is not of the variant, does not start at the station, does not exist or leave in the window, follows `next`, or is named by another rule |

Windows of one scenario may follow each other without a gap. Legacy export
skips switches with the warning `scene.export.compatibility`: the legacy run
keeps the regular timetable all day.

The four-column legacy `Incidents.txt` exporter cannot represent an enhanced
breakdown (occurrence, reduced speed, destination termination, an end of the
run at a station, or an omitted end), so it skips that row with a
compatibility diagnostic instead of exporting full-hold semantics. It writes
each plain closed section of a track closure as a `signal_failure` row for the
same period, leaves out compound switch sections, and warns. It leaves out
speed restrictions and measures with a warning (`scene.export.compatibility`),
because the legacy files have no field for them.

If `scenarios.json` is absent, loading creates a baseline scenario. A legacy
`incidents.json` is read into that baseline for compatibility. Saving writes
the scenario model to `scenarios.json` and removes the stale flat file.

### Standalone scenario JSON

The scenario editor's import/export boundary is one scenario object, not a
case file and not the `scenarios.json` wrapper:

```json
{
  "id": "signal-failure",
  "name": "Signal failure",
  "description": "Optional notes",
  "incidents": [
    {"id": "incident-1", "type": "signal_failure", "target": "signal-1",
     "start_seconds": 300, "end_seconds": 600}
  ],
  "entrance_delays": [
    {"service": "service-1", "occurrence": 1, "station": "station-1",
     "delay_seconds": 30}
  ]
}
```

`description`, `signalling_level`, `safety_margin_kind`, `entrance_delays`,
`measures` and `timetable_switches` are optional; the other fields shown are the
scenario-only contract. Infrastructure, services, rolling stock, and results are
deliberately excluded. The same scenario serializer is used for
the entries inside `scenarios.json`, so incident and entrance-delay values do
not diverge between the two forms. The editor checks incident types/targets
and entrance-delay references against the open case before importing. A
conflicting scenario or incident ID is never used as-is; the imported object
is added with a reported unique ID.

An occurrence-specific reduced-speed breakdown can instead be authored as:

```json
{"id": "breakdown-2", "type": "train_breakdown", "target": "service-1",
 "start_seconds": 900, "occurrence": 2, "reduced_speed_kmh": 40,
 "terminate_at_destination": true}
```

A breakdown that ends the run of the train at its next station, reached at
40 km/h, where the train stands until 1500 s:

```json
{"id": "breakdown-3", "type": "train_breakdown", "target": "service-1",
 "start_seconds": 600, "end_seconds": 1500, "reduced_speed_kmh": 40,
 "end_at_station": "next"}
```

### Delay comparison provenance

The results UI can freeze a completed run without incidents, entrance delays or
measures as the delay baseline, and the delay analysis window compares a later run with it.
Baseline and scenario results are value snapshots, not runtime train pointers.
The two runs must agree on scene revision, base time, duration, timestep and
the selected `(service_id, occurrence)` identities. The window reports the
difference and the recorded direct incident evidence, and never states a cause.
The checks, formulas and limits are in
[How delays are calculated](delay-analysis.md#delay-comparison-against-a-baseline).
The incident IDs, first direct time and location, and termination outcome of
each train are in `run_summary.csv`, and so are the most passengers on board and
their average, for a run with passengers.

## `passengers.json`

This file is optional. Its root key is `passengers`. Each passenger has `id`,
an optional `name` and `journeys`. A journey has `id`, `origin`, `destination`, optional
`activity`, required `planned_departure` and `planned_arrival` objects, and a
`legs` array. Each time-window object uses numeric `start_seconds` and
`end_seconds`, expressed as absolute seconds from midnight, not seconds from
`base_time`. A journey with an empty activity is written without the `activity`
key. Each leg has `id`, `origin`, `destination`, `service`, and an optional
integer `occurrence` that defaults to `1`.

A leg's destination must follow its origin in the referenced service's stop
order. Repeated stations use the first ordered matching pair. A non-empty run
selection stages a passenger journey only when all of its legs are selected;
it never constructs a partial journey. Legacy-import provenance downgrades a
historical reverse leg to an actionable warning and native staging omits the
whole affected journey.

A run gives every passenger a name, such as `Marie Le Goff`: a first name and a
family name from built-in lists, picked by a hash of the passenger ID and the
seed of the run. The same ID and seed give the same name on every platform, so
a passenger keeps its name across runs with the same seed. Names are not unique.
`name` replaces the generated name of a listed passenger; it must not be empty
and must not hold a tab or a line break (`scene.passenger.name`). A passenger
without the key gets a generated name, and the passengers of demand slices
always do. The ID stays the key of a passenger in the result files; the name is
shown next to it and is the last column of `PassengerJourneys.txt` and
`PassengerEvents.txt`.

Journey and leg IDs are stable across the scene. A journey with an empty `legs`
array is live: when the passenger appears on the platform, the run plans the
earliest arrival at the destination on the timetable of the moment, with at
most `simulation_settings.passenger_max_transfers` transfers over the whole
journey. When the route choice weights of
[Simulation settings](#simulation-settings) are not all at their defaults, the
plan takes the least generalised cost instead. Of two plans with the same
arrival and the same number of trains, the one that leaves earlier is taken.
The plans use the planned times of a train while it is at most
`passenger_late_threshold_seconds` late, and predicted times for a later train
or one under a speed cap.

The run plans again when the passenger misses a train or finds it full. It also
plans again when the train that the passenger waits for, or rides, is late or
slowed, and takes the new route only when it reaches the destination more than
60 s earlier on the predicted times; a passenger on board then alights at a stop
where an earlier train with room calls. A passenger with a plan who waits on a
platform where another train stands that reaches the destination without a
change no later than the plan boards that train if it has room. With route
choice weights that are not all at their defaults, these two comparisons use the
generalised cost instead of the arrival: the new route must cost more than 60 s
less, and the standing train no more than the plan. A journey with
legs follows them until one cannot be taken, or until a late train makes another
route earlier in the same way, and is then planned the same way. A passenger who
plans again keeps the delay measured against its first plan.

A passenger for whom no train reaches the destination waits at the station for
up to `passenger_no_route_wait_seconds`, on the platform of the next train that
calls there on its way to the destination, else on the platform of the last
such train that called there, else on the first platform of the station. It
plans again when the predicted times of a train change, when an incident starts
or ends, when a measure or breakdown ends the run of a train early, and when a
train comes to a stand at any platform of its station. A passenger that is still without a route at the end of
the wait leaves the network at that station, and its journey ends with the
outcome `no_route`. The wait counts as waiting time. A journey that comes from
a legacy route-choice file without a row for it has an empty `legs` array and
is a live journey like any other.

The optional root key `demand` holds origin-destination demand slices. A slice
has `id`, numeric `start_seconds` and `end_seconds` (absolute seconds from
midnight, like the journey windows) and a `cells` array. A cell has `origin`
and `destination` station IDs and an integer `count` of at least 1. Slices must
not overlap, a period must end after it starts and by 24:00:00, a cell may not
join a station to itself, and a slice holds at most one cell per station pair.
All slices together hold at most 1,000,000 passengers. The ID that a cell gives
its passengers (below) must be the ID of no other cell and of no passenger of
`passengers`. A slice that starts before the base time or ends after the end of
the run (the base time plus the duration) gets a warning: its passengers before
the base time all appear in the first step, and those after the end never appear.
A scene without slices is written without the key, and the legacy export leaves
the slices out with a warning.

A run adds one passenger per counted passenger after the passengers of the
scene. It adds them slice by slice in the order of their start (a tie by ID) and,
within a slice, cell by cell in the order of the origin station and then of the
destination station in `stations.json`, whatever the order in the file. With
`passenger_demand_arrivals` at `"even"`, the passengers of a cell with count n
appear at start + i * (end - start) / n for i = 0 to n - 1. With `"random"`, each
appears at an independent random time in the slice, drawn with the seed of the
run, so the same seed gives the same times. Each passenger has one live
journey. A passenger's ID is
`<slice>:<origin>><destination>#<i>`, and its journey ID adds `.1`.

The matrix of one slice can be read from and written to CSV. The first row
`Time Reference,<seconds>` is optional, the next row lists the destination
stations after one label cell, and each further row starts with an origin
station and holds a count per destination; an empty count is 0. Stations are
matched by ID, then by name.

The demand of a whole day can be read from and written to one CSV table, with
a header row and one row per origin, destination and period. The header names
the columns `origin`, `destination`, `start`, `count`, and either `end` or
`period`, in any order and in any case:

```text
origin,destination,start,end,count
Guingamp,Paimpol,07:00:00,08:00:00,75
Paimpol,Guingamp,07:00:00,08:00:00,52
Guingamp,Paimpol,08:00:00,09:00:00,40
```

`start` and `end` take `HH:MM:SS`, `HH:MM`, or whole seconds since midnight
from 0 to 86400. A `period` gives `end` as `start` plus the period. Rows with
the same start and end form one slice, and rows of one slice with the same
origin and destination are added together. A row with a count of 0 is skipped.
Overlapping periods, a station joined to itself, bad times and a negative or
fractional count are errors with their line numbers; a total above the limit is
an error for the whole file. A file that would give no slice is refused, so an import never only
deletes demand. An import replaces all slices of the case, and the slices get
the ids `slice-1`, `slice-2` and so on. An export writes station ids and
`HH:MM:SS` times, and has no row for a slice without passengers.

Random draws and simulation results are not scene input. The explicit legacy
importer recognizes passenger data only when both exact source files
`Passengers/DAS_FrenchCaseStudy.csv` and
`Passengers/RouteChoiceFC_EQ1.csv` exist. Once converted, the native runtime
uses `passengers.json` and does not reopen those CSVs. The passenger editor can
append records from the same exact file pair. Its transient result table reports
accepted, unresolved, malformed, and ID-collision rows before the case is saved.

## `views.json` and runtime metadata

`views.json` is optional display metadata in case folders and case files. It does not change
topology, signalling, services, or simulation results:

```json
{
  "tracks": [
    { "track": "B0", "level": 0, "region": 0, "visible": false },
    { "track": "B31", "level": -7, "region": 0, "double_switch": true }
  ],
  "stations": [
    {
      "station": "Frederikssund",
      "latitude": 1.0,
      "longitude": 0.0017,
      "regions": [{ "id": 0, "position_km": 0.17 }],
      "corridors": []
    }
  ]
}
```

Track rows are visible by default. Set `visible` to `false` to keep infrastructure
available to the simulation while omitting an authored inactive track from the preview.

`double_switch` is optional and `false` by default. Set it to `true` to draw the
track as a double switch: the preview and the run canvas leave out its first and
last arc and paint no ordinary node dots, so a double switch of four nodes shows
only its middle arc. The simulation still uses every arc. The writer writes the
key only when it is `true`, so a scene without it is saved unchanged.

Track and station references must identify canonical objects. Levels are
integers; region IDs are unique non-negative integers; `visible` and
`double_switch` are booleans; coordinates and region positions are finite.
Invalid rows are skipped with load warnings. The legacy importer creates this
file from `GUI/caseStudyTrackData.txt`, `GUI/unusedTracks.txt`, and
`GUI/StationsCoord.txt`. For the Copenhagen case, which it recognises by the
case or folder name, it also sets `double_switch` on the views of the tracks
with four nodes, which the original drew as double switches. Legacy export omits
`double_switch`, because the legacy files have no field for it, and warns.
Case folder saves and case files preserve the file when present.

`loaded_data` and `sourceFiles` are derived in-memory metadata; they are
recomputed when a scene is loaded and are not the source of canonical values.

## Historical compatibility aliases

The loader accepts these old spellings or files when the preferred form is
absent. New files should use the preferred form, which is what `SceneWriter`
emits.

| Historical form | Preferred V1 form | Compatibility behavior |
| --- | --- | --- |
| stop `arrival_seconds` | `planned_arrival_seconds` | accepted only when the preferred key is absent |
| stop `departure_seconds` | `planned_departure_seconds` | accepted only when the preferred key is absent |
| `incidents.json` | scenario `incidents` in `scenarios.json` | loaded into an implicit baseline only when `scenarios.json` is absent |

The old timetable names are compatibility aliases, not preferred examples or
model terminology.

## Validation and conversion

`validateSceneStructure` checks files, JSON shape, required sections, and field
types without cross-file reference checks. `validateScene` checks semantic
relationships and values. `validateRunnableScene` checks the minimum complete
model needed by a simulation. `validateSceneDirectory` loads and performs
semantic validation; `validateRunnableSceneDirectory` adds runnable-completeness
checks. Both stop after structural errors to avoid cascaded diagnostics.

`SceneImporter` reads legacy `trainNames.txt` entries or enumerated train
files. A legacy train definition has seven whitespace tokens in this order:

```text
operating_code entry_time_seconds headway_seconds route_index data_file traction_file timetable_file
```

It maps the explicit physical, traction, and timetable relationships into the
canonical files, imports numeric `Routes/Route<N>.txt` files as routes, reads
stations from the legacy track-line station file, and reports skipped or
unresolved values in `scene.json.import_report`. The importer writes the files
with the encoders of `SceneWriter`, so an imported scene has the form of a saved
one: `signalling_areas` is absent when the area sidecar lists no area. Import is
an explicit boundary; the resulting scene must be validated and corrected before
it is used when the report exposes ambiguous source relationships.

The reverse exporter remains available for interoperability. It does not make
legacy files authoritative, and the normal runtime never invokes it. Canonical
scenario selection and passengers execute directly from [`SceneModel`].

[`InitialParameters`]: https://egtrain.samuelbruin.com/latest/api/class_initial_parameters.html
[`Train::computePaxDependentDwellTimeAtStations`]: https://egtrain.samuelbruin.com/latest/api/class_train.html
[`SceneModel`]: https://egtrain.samuelbruin.com/latest/api/struct_scene_model.html

## Case folder

The application loads the six required JSON files, accepts optional scenarios,
passengers, display metadata in `views.json`, and historical
compatibility aliases, and validates before a run. Infrastructure, signalling,
rolling stock, services, the selected
scenario, and passengers are built directly from `SceneModel` in memory.

| File | Status | Contents |
| --- | --- | --- |
| `scene.json` | required | schema version, name, units, base time, simulation settings, import report |
| `infrastructure.json` | required | tracks, nodes, arcs, blocks, connections |
| `stations.json` | required | stations, positions, platforms, platform nodes |
| `signalling.json` | required | signals, routes, signalling areas, dependencies, restrictions, boundaries |
| `rolling_stock.json` | required | physical/traction rolling stock units and compositions |
| `services.json` | required | route/composition links and planned timetable stops |
| `scenarios.json` | optional on load; always written | default scenario, named scenarios, incidents, entrance delays |
| `passengers.json` | optional | journeys, absolute midnight-second windows, legs, and demand slices |
| `views.json` | optional display metadata | authored track levels/regions, double switch drawing and station display geometry; preserved in case folders and case files |

Signalling areas in `signalling.json` give runtime sections their signalling
level; see [Signalling levels](signalling-levels.md).

The writer emits preferred V1 keys. Stop plans use independently optional
`planned_arrival_seconds` and `planned_departure_seconds` on any stop, plus
required `dwell_seconds`. Legacy `-1` values remain omitted planned fields;
they are not treated as results or filled by a last-stop rule. See [Editing
examples](#editing-examples).

Scenario files use `default_scenario_id`, named `scenarios`, concrete
`incidents`, and `entrance_delays`. Passenger windows use absolute seconds
from midnight. The complete key contract and historical aliases are in the
sections above.

## Links between records

Edit canonical JSON or use the editors. Keep IDs unique and keep service
links consistent:

```text
service.composition -> rolling_stock.compositions[].id
service.route       -> signalling.routes[].id
stop.station        -> stations[].id
stop.platform       -> platform on that station
connection services -> services[].id (from_service, to_service)
connection.station  -> stations[].id
service.timetable   -> timetables[].id
timetable.replaces  -> services[].id (regular services)
switch.timetable    -> timetables[].id
transfer services   -> services[].id (from_service, to_service)
transfer.station    -> stations[].id
scenario incident   -> signal/block or service target as appropriate
```

## Versions

Application version, scene schema version, and `bundle_version` are independent.
The saved-with application version is provenance and does not by itself prompt
for an upgrade. An upgrade to a copy is offered only for a scene version that
has a registered migration, and none exists today; when one is offered, the
original directory or ZIP remains unchanged. Newer `schema_version` or `bundle_version` values
require a newer app.

The passenger keys that came after release 1.0.9 are part of schema version 1:
`demand` in `passengers.json`, `passenger_capacity` of a train unit, and
`passenger_max_transfers`, `passenger_dwell_coefficients` and the three passenger
thresholds in `simulation_settings`. Release 1.0.9 and older releases read
version 1 and skip a key they do not know, so they open a case that has these
keys without a message. They run it without the demand passengers and with the
built-in capacity and dwell values, and they leave the keys out when they save
the case. A case with demand and no listed passenger is then saved without
`passengers.json`. Those releases also report a journey without legs, which the
run now plans by itself, with the warning `scene.passenger.legs.empty`. Keep a
copy of a case with these keys before you save it with an older release.

`passenger_walking_seconds_per_platform` came after release 1.1.0 and is also part
of schema version 1. Release 1.1.0 and older releases skip it without a message,
run the case with the walking rule they have (no walk when the platform numbers
differ by 1 or less, and 30 s for each platform of difference from 2 on), and
leave the key out when they save the case.

Release 1.2.0 writes schema version 2 for a case whose scenarios have
`measures` or a breakdown with `end_at_station`, and version 1 for every other
case, so such a case still opens in older releases as before. Releases before
1.2.0 read only version 1. They refuse a version 2 case as a newer one, with
the dialog **Newer Case**, and so never drop its measures or the end of a run.
The new `simulation_settings` keys of 1.2.0 are part of schema version 1;
[Simulation settings](#simulation-settings) says what older releases do with
them. The incident types `track_closure` and `speed_restriction` need no new
version: older releases refuse an unknown incident type with
`scene.incident.type` and do not open the case.

The `name` of a passenger came after release 1.2.0 and is part of schema version
1. Release 1.2.0 and older releases skip it without a message, run the case
without passenger names, and leave the key out when they save the case, so
the names set in a case are lost when an older release saves it.

A case with a station that has `minimum_dwell_seconds` above 0 is written as schema
version 3, and every other case as before. Releases up to 1.2.0 read version
1 or 2 and would run such a case without the minimum and drop it on save, so
they refuse it as a newer case. A station with only `minimum_dwell_reason` or
`minimum_dwell_except_services`, or with a minimum of 0, keeps the version of
the case: without a minimum above 0 the keys change nothing.

A case with `rolling_stock_connections` is also written as schema version 3.
Release 1.2.0 would open such a case, run every train on its own and drop the
connections when it saves, so it refuses version 3 as a newer case instead. A
case without connections, without a station minimum dwell and with the fixed safety margin keeps version 1 or 2. `default_turnaround_seconds` is
part of schema version 1: without connections it changes nothing, and older
releases skip it. `default_split_seconds` and `default_join_seconds` do not
raise the version either, for the same reason.

A case with a service that has `standby: true` is also written as schema
version 3. An older release would run that service in every scenario and drop
the key when it saves.

A case whose `safety_margin_kind` is `"time_gap"` or `"relative_braking"` is
also written as schema version 3, for the same reason: an older release would run
it with the fixed margin and drop the kind on save. A case with the kind
`"dynamic"` is written as schema version 5. Releases up to 1.4.0 read no version
above 4 and refuse the case as a newer one. They do not know the kind, and a save
would drop its settings. The other keys that start with `safety_margin` alone
keep the version of the case, because with the kind `"fixed"` they change
nothing, and so do `emergency_deceleration_ms2` and `control_delay_seconds` of a
train unit.

A case with `timetables` or a service with `timetable` is written as schema
version 4. Release 1.3 reads `services.json` without complaint about these keys,
so it would run the services of every variant with the regular ones and drop the
keys when it saves. Releases that read up to version 3 refuse the case as a newer
one instead. A case without variants keeps the version it had.

A scenario with `timetable_switches` makes the case schema version 4 too, so
that an older release refuses it instead of dropping the switches when it saves.

A case with `transfer_connections` is written as schema version 4, and every
other case as before. Releases up to 1.3.1 read versions 1 to 3 and would run
such a case without the waits and drop the transfer connections when they save
it, so they refuse it as a newer case. `connection_hold_max_s` alone keeps the
version of the case: without transfer connections it changes nothing.

A case with `dwell_control` on and `dwell_control_services` or
`dwell_control_stations` not empty is written as schema version 5. Release 1.4
reads versions 1 to 4 and would control the dwells of every train at every
station and drop the lists when it saves, so it refuses the case as a newer one.
With dwell control off the lists change nothing, and the case keeps its version.

A case with passengers or demand and a `passenger_mass_kg` other than 75, or with
`passenger_brakes_adapt_to_load` on, is also written as schema version 5. Release
1.4 would run it without the mass of the passengers and drop the keys when it saves.
A case with passengers and the defaults keeps its version, and release 1.4 runs it
without the mass. Without passengers the keys change nothing, and the case keeps its
version.

A case with a scenario that has `signalling_level` or `safety_margin_kind` is
written as schema version 5 as well, because release 1.4 would run the scenario
with the signalling of the case and drop the keys when it saves.

Without `passenger_late_threshold_seconds` a case runs with 900 s, and in releases
up to 1.4.0 with 300 s. Every release leaves out its own default when it saves, so
300 s is lost when release 1.4 saves the case and 900 s from release 1.4 is lost
when this release saves it. The key does not raise the version.

The station keys `area_start_km` and `area_end_km` came after release 1.2.0 and
do not raise the schema version, because they change no run: only the macroscopic
model files, which older releases do not write. Release 1.2.0 and older
releases skip them without a message and leave them out when they save the
case, so the areas are lost when an older release saves it.

## Case files

An `.egscene` file packages the canonical JSON files of a scene in a deterministic ZIP archive.
`bundle_version` describes the container; `schema_version` still describes
the canonical data. Case files include `scenarios.json`, omit generated results
and legacy input, and do not replace editable case folders.

Use `scene_tool` to pack, inspect, or unpack a case file:

```bash
./build/scene_tool pack path/to/case case.egscene
./build/scene_tool validate case.egscene
./build/scene_tool unpack case.egscene path/to/unpacked-case
```

See [Opening an `.egscene` case](opening-a-case-study.md) for the student
workflow and [Case file format](scene-bundle.md) for the
entry allowlist and size limits.

## Convert a legacy case

Use the GUI's `File > Import Legacy Case...` or `scene_tool import`. Select a
separate destination; the importer never modifies the source. A legacy train
definition is seven whitespace tokens:

```text
operating_code entry_time_seconds headway_seconds route_index data_file traction_file timetable_file
```

The importer preserves those explicit physical, traction, and timetable
relationships, retains the operating code separately from the unique canonical
service ID, maps numeric `Routes/Route<N>.txt` files to routes, and reads
stations from the track-line station file. It also preserves legacy
`GUI/caseStudyTrackData.txt` and `GUI/StationsCoord.txt` layout in `views.json`.
It reports missing references,
malformed rows, and preserved source anomalies in `scene.json.import_report`.
In particular, a timetable
sentinel of `-1` means the corresponding planned arrival or departure is
absent; the importer neither synthesizes a result nor changes an inconsistent
source time.

A legacy file that cannot be opened, or is not valid UTF-16, is reported as
unreadable (`scene.import.read`) or missing. For most files that is a warning:
the file counts as skipped and none of its rows is imported. For `Stations.txt`
and the train, train data, traction, timetable and route files of the trains, it
is an error, and an import with an error writes no case. The two passenger files
count only together: when one of them is missing, the other is skipped with the
warning `scene.import.passengers`, and when both exist but one cannot be read,
that is an error. A number written as `nan` or `inf` counts as malformed.

A `TrackLines/AreasCaseStudy.txt` is reported in `import_report` and in a
warning, but its rows are not converted: add the signalling areas on the tab
Signalling System of the dock Signalling.

A `TrackLines/Areas.txt` (name, start km, end km, signalling level and an
optional track line, which the legacy program adds to the name after `_`) gives
each station whose name is the name of a row the area of that row, as
`area_start_km` and `area_end_km`, when the start lies below the end; the first
valid row of a station wins. Rows that name no station, a station that already
has an area, or a range whose start is not below its end are counted as skipped
in `import_report` (`station.areas`) and named in the warning
`scene.import.station_areas.unmatched`. The signalling levels of the file are
not converted.

Example:

```bash
./build/scene_tool import \
  /path/to/legacy-case \
  /tmp/netherlands-v1 \
  Netherlands
./build/scene_tool validate /tmp/netherlands-v1
```

Inspect importer diagnostics before opening the result. Structural/import
errors prevent a usable scene from being published; semantic diagnostics stay
with the scene for repair.

## Editing examples

Use these examples when editing a case by hand. Keys are case-sensitive and the
preferred spellings are the ones shown here. The complete type and validation
reference is in the sections above.

### `scene.json`

```json
{
  "schema_version": 1,
  "name": "Example",
  "base_time": "08:00:00",
  "units": {"distance": "m", "time": "s", "speed": "m/s"},
  "simulation_settings": {
    "duration_seconds": 3600,
    "buffer_time_seconds": 0,
    "recovery_time_percent": 0
  }
}
```

`name` and `schema_version` are required. `description`, `base_time`,
`units`, and `simulation_settings` are optional. An `import_report` array
records conversion rows with `category`, optional `source_file`,
`source_count`, `converted_count`, `skipped_count`, and
`unresolved_references`.

The simulation settings above are the scene-level timing controls; the other
keys of `simulation_settings` are listed in [Simulation settings](#simulation-settings).
Legacy counts, GUI/output/network flags, and output paths do not belong here.

### Infrastructure and stations

`infrastructure.json` uses these preferred arrays:

```json
{
  "tracks": [{"id": "track.1"}],
  "nodes": [{"id": "node.1", "track": "track.1", "x_km": 0, "y_km": 0}],
  "arcs": [{"id": "arc.1", "track": "track.1", "from": "node.1", "to": "node.2", "curvature_radius_m": 0, "gradient_percent": 0, "speed_limit_ms": 30}],
  "blocks": [{"id": "block.1", "track": "track.1", "length_km": 1}],
  "connections": [{"id": "connection.1", "from": "node.2", "to": "node.3", "speed_limit_ms": 10}]
}
```

`nodes` and `arcs` are required arrays. `tracks`, `blocks`, and `connections`
may be empty or omitted on input. A station has `id`, `name`, optional
`position_km`, an optional area (`area_start_km` and `area_end_km`), and optional `platforms`; each platform has `id` and a `nodes`
array of node IDs. Optional positive finite `length_m` and `width_m` values
control passenger capacity. When either key is absent, its effective value is
100 m or 2.5 m respectively, preserving existing scenes.

Block IDs cannot contain `/`. The section catalog reserves that character for
connection-derived section identities and reports existing conflicting IDs as
validation errors without preventing the scene from loading.

### Signalling

`signalling.json` requires `signals` and `routes` arrays. A signal has `id`
and may have `protected_section`, an exact section-catalog reference used to
resolve signal-failure incidents. Empty bindings are omitted by the writer;
an unbound signal is actionable validation output when used by an incident.
A direct base-block incident target remains compatible; a target matching both
a signal and section is rejected as ambiguous. A route has `id`, a
string-array `blocks`, and optional `corridor` and `reversed`; its block tokens
are authored in forward or reverse order and are never silently sorted.
Validation reports `scene.route.direction` for a route marked `reversed` whose
sections run forward.
Continuity is required inside one connected region. A scene with legacy-import
provenance retains historical cross-region coordinate jumps with a warning;
newly authored scenes require a declared connection. Compound tokens must be
exact derived section IDs.

Use these optional arrays for explicit signalling relationships:

- `signalling_areas`: `id`, numeric `start_km`, numeric `end_km`, integer
  `level` from 0 through 5, and optional canonical `track`. A section must fit
  completely inside the area; a section that an area edge cuts is not covered.
  Track-scoped areas override network-wide areas; missing coverage remains unset,
  and Run review warns when a route section has no level. See
  [Signalling levels](signalling-levels.md) for what each level
  does.
- `block_dependencies`: `{ "block": "...", "depends_on": "..." }`.
- `single_track_restrictions`: `start_block`, `end_block`,
  `protected_start_block`, and `protected_end_block`. While a train is in the
  stretch, trains of the opposite direction wait in front of it. This needs a
  signalling level; see
  [Single-track restrictions](#single-track-restrictions).
- `station_boundaries`: `entrance_block`, optional `exit_block`, and optional
  boolean `direction`.

Signals, dependencies, virtual signals, and track-detection sections used by
the current simulator are not interchangeable: derived runtime topology is
documented in the [migration matrix](v1-scene-migration-matrix.md).

### Rolling stock

Each `train_units[]` item has an `id` and may have `physical`,
`traction_curve`, and `source`. `physical` uses the exact nine keys:

```text
mass_of_traction_unit_kg, mass_of_a_wagon_kg, number_of_wagons,
max_speed_ms, max_deceleration_ms2, frontal_area_m2,
resistance_coefficient, jerk_ms3, length_m
```

and may add `emergency_deceleration_ms2` and `control_delay_seconds`.

Each traction row is `[v_lower, v_upper, c0, c1, c2]`. `source` contains the
independent optional paths `data_file` and `traction_file`; do not infer a
traction path from `LITRA`, `T_`, or any other filename convention.

The rolling stock editor refuses a number outside the hard limit of its field.
Validation warns about a number outside the warning bound
(`scene.train.value.implausible`, one warning for each number; it does not block
Run). A file that holds a number beyond a hard limit keeps it: the editor shows
the nearest limit and leaves the stored number as it is until you type another
one. The limits guard against nonsense input and are not data of a vehicle.

| Field | Unit | Hard limit | Warning bound |
| --- | --- | --- | --- |
| `mass_of_traction_unit_kg` | kg | 0 to 5e6 | 0 to 5e5 |
| `mass_of_a_wagon_kg` | kg | 0 to 1e6 | 0 to 2e5 |
| `number_of_wagons` | wagons | 0 to 1000 | 0 to 200 |
| `max_speed_ms` | m/s | 0 to 200 | 0 to 120 |
| `max_deceleration_ms2` | m/s² | 0 to 10 | 0 to 3 |
| `frontal_area_m2` | m² | 0 to 1000 | 0 to 50 |
| `resistance_coefficient` | per km/h | 0 to 1 | 0 to 0.1 |
| `jerk_ms3` | m/s³ | 0 to 100 | 0 to 10 |
| `length_m` | m | 0 to 3000 | 0 to 1500 |
| `emergency_deceleration_ms2` | m/s² | 0 to 10 | 0 to 3 |
| `control_delay_seconds` | s | 0 to 60 | none |
| `v_lower`, `v_upper` | m/s | 0 to 200 | 0 to 120 |
| `c0` | N | -1e9 to 1e9 | -5e6 to 5e6 |
| `c1` | N s/m | -1e9 to 1e9 | -1e6 to 1e6 |
| `c2` | N s²/m² | -1e9 to 1e9 | -5e6 to 5e6 |

The editor and the validator read the same table, in `scene/SceneFields.h`.

Each `compositions[]` item has an `id` and a non-empty `units` array of train
unit IDs. Services refer to the composition ID, not directly to a source file.

### Services and planned timetable

The root of `services.json` is `services`. A service requires `id`,
`composition`, `route`, and `stops`. Optional service properties are
`operating_code`, `performance_percent`, `maximum_speed_kmh`, `through`,
`entry_time_seconds`, and `repeat`. `id` is the unique canonical reference;
each occurrence is identified by `(service id, occurrence)` with occurrence
numbered from 1. `operating_code` defaults to `id` and may be shared by
distinct services. The existing runtime train key remains `service-id-occurrence`.

`performance_percent` is a finite percentage from `1` through `100`, default
`100.0`. It scales tractive effort and the commanded maximum speed exactly
once; it does not scale braking, mass, shared composition data, buffer, or
recovery. `maximum_speed_kmh`, when present, is a positive finite cap in km/h.
The native speed precedence is:

```text
min(composition maximum speed, maximum_speed_kmh if present)
    * performance_percent / 100
```

The 100% case uses the unchanged raw force/speed path. A repeat requires a
positive finite `headway_seconds` in seconds. Optional `repeat.count` is a
positive integer total occurrence count, including the base; it overrides
`ceil(duration_seconds / headway_seconds)`. If omitted, that ceiling remains
the horizon. Entry and stop times are offset by
`(occurrence - 1) * headway_seconds`.

Optional `repeat.operating_code_step` must be nonzero and requires a decimal
base operating code. A base `1723` with step `2` therefore exposes `1723`,
`1725`, `1727`; without a step, a repeat exposes a readable base-plus-
occurrence code. The canonical service ID never advances. A non-empty
`SceneRunSelection` builds only the listed service/occurrence identities and
skips excluded delays and any passenger journey that is not fully covered;
an empty selection builds all.
Selections must refer to occurrences inside the service horizon.

The legacy importer retains the first token of each `Trains` definition here
instead of changing it when duplicate canonical IDs need a suffix. A legacy
train breakdown targeting a shared code is expanded to each matching service
because the current runtime applies that prefix to every matching train; import
reports the expansion.

Each stop requires `station` and `dwell_seconds`; `platform` is optional. The
preferred planned-time keys are independently optional on every stop:

```json
{
  "station": "station.1",
  "planned_arrival_seconds": 120,
  "planned_departure_seconds": 180,
  "dwell_seconds": 60
}
```

The values are planned seconds relative to the scene base-time origin. A stop
may omit arrival, departure, either one, or both. Legacy timetable `-1`
values are imported as absent fields; the importer does not synthesize or
raise a value. Validation may warn about an incomplete intermediate schedule.
These fields are input plans, never simulation results. A service with no
stops may be marked `through: true`; a repeated service uses a positive
`repeat.headway_seconds`.

### Scenarios

`scenarios.json` uses the preferred root keys `default_scenario_id` and
`scenarios`:

```json
{
  "default_scenario_id": "baseline",
  "scenarios": [
    {
      "id": "baseline",
      "name": "Baseline",
      "incidents": [],
      "entrance_delays": []
    },
    {
      "id": "failure-1",
      "name": "Signal failure",
      "incidents": [{"id": "inc.1", "type": "signal_failure", "target": "signal.1", "start_seconds": 300, "end_seconds": 900}],
      "entrance_delays": [{"service": "service.1", "occurrence": 1, "station": "station.1", "delay_seconds": 120}]
    }
  ]
}
```

An incident is concrete input with `id`, `type` and finite non-negative
`start_seconds`. Valid types are `signal_failure`, `train_breakdown`,
`track_closure` and `speed_restriction`. A signal failure and a breakdown have a
`target`; a track closure and a speed restriction name their track with
`sections`, or with `from_node` and `to_node`, and a speed restriction also has
`max_speed_kmh` ([scenarios.json](#scenariosjson)). Signal failures and track
incidents require `end_seconds`. A signal failure and a track closure act from
`start_seconds` up to and including `end_seconds`, for compatibility; a speed
restriction acts from `start_seconds` up to, but not including, `end_seconds`
(`[start_seconds, end_seconds)`). Legacy full-hold
breakdowns also require an end, with `[start_seconds, end_seconds)` semantics.
A reduced-speed breakdown may omit `end_seconds`, in which case its cap lasts
until the targeted occurrence reaches its normal route end. A breakdown with
`end_at_station` may omit it too; the train then stays at that station to the
end of the run. When present, `end_seconds` is recovery time.

Breakdown-only optional fields are:

- `occurrence`: positive 1-based occurrence of the target service. Omit it to
  target every occurrence; a configured occurrence must be within the service
  repeat range.
- `reduced_speed_kmh`: positive finite cap on the matched occurrence's
  effective trajectory speed. It does not mutate composition or service
  maximum-speed data.
- `terminate_at_destination`: retain a destination-termination request after
  recovery and report whether the occurrence reached its normal route end.
- `end_at_station`: `next`, or the id of a station where the service stops
  (`scene.incident.station` for a station it passes), where a matched occurrence that is in the network while the breakdown is active ends
  its run. It cannot be combined with `terminate_at_destination`. A station
  cannot have the id `next`.

Signal failures and track incidents reject these breakdown-only fields. The
four-column legacy `Incidents.txt` export skips enhanced breakdowns and emits a
compatibility diagnostic because it cannot encode occurrence, cap, recovery
omission, end of the run at a station, or termination semantics. It writes a
track closure as `signal_failure` rows and skips speed restrictions and
measures, with a warning.

A scenario may also hold `measures`, the dispatching measures of type
`cancel_service` ([scenarios.json](#scenariosjson)).

If no scenario file is supplied, the loader creates a baseline; the historical
flat incident file is read into that baseline.

The current results UI can freeze a run without incidents, entrance delays or
measures with **Set delay baseline**. A comparison run may have incidents,
entrance delays, measures, a timetable switch, another signalling level or kind of
safety margin than the baseline, or any of them together. The delay analysis
window reports the difference from the baseline and the recorded direct incident
evidence, and never states a cause. The matching
rules and the figures are in
[How delays are calculated](delay-analysis.md#delay-comparison-against-a-baseline).

### Passengers

`passengers.json` is optional. Its root is `passengers`; each passenger has
`id`, an optional `name` that replaces its generated name, and `journeys`. A
journey uses `id`, `origin`, `destination`, optional
`activity`, required `planned_departure` and `planned_arrival` windows, and
`legs`. Each window contains `start_seconds` and `end_seconds` as absolute
seconds from midnight. Each leg has `id`, `origin`, `destination`, `service`,
and optional `occurrence` (default `1`).

For each leg, the destination must occur after the origin in the referenced
service's ordered stop pattern. Repeated stations are resolved as the first
ordered pair that satisfies that rule. Legacy-import scenes retain an invalid
historical leg as a warning, but native staging omits that whole journey.

The validator also warns, without blocking a run, when a planned arrival window
ends before the planned departure window starts, and when a leg's service
leaves its origin before the previous leg's service arrives there. That check
uses the planned times of the stops, shifted by the headways of a later
occurrence, and skips a leg whose stops have no planned time.

Journey and leg IDs are scene-wide stable IDs. An empty `legs` array is a live
journey: it preserves a DAS journey for which the legacy route-choice input has
no matching row, and the run plans its route when the passenger appears. The
validator reports nothing for it.

Passenger JSON is native runtime input. The explicit legacy importer recognizes
DAS and RouteChoice only when both exact files exist:
`Passengers/DAS_FrenchCaseStudy.csv` and
`Passengers/RouteChoiceFC_EQ1.csv`. After conversion the runtime reads the
canonical journeys and legs; random draws and generated passenger results are
not scene input. The Passengers dock supports passenger, journey, and ordered-leg
editing. Its Import action appends non-colliding passenger IDs from that same
file pair and keeps unresolved references visible for correction or deletion.

### Compatibility aliases

The loader accepts these historical forms when the preferred key is absent;
`SceneWriter` emits the preferred form:

| Historical form | Preferred form |
| --- | --- |
| stop `arrival_seconds` | `planned_arrival_seconds` |
| stop `departure_seconds` | `planned_departure_seconds` |
| optional `incidents.json` | scenario incidents in `scenarios.json` |

### Save, load, and run

`Save` writes the canonical files and removes stale flat incident data.
`loaded_data` is runtime metadata, not an editable source section. `views.json`
is display-only.

A reference that an editor leaves empty until it is chosen is written as an
empty string, and the loader accepts it: the `composition` and `route` of a
service, the `target` of an incident, the `block` and `depends_on` of a block
dependency, the four blocks of a single-track restriction, the
`entrance_block` of a station boundary, the `track` of a node, the `track`,
`from` and `to` of an arc, the `from` and `to` of a connection, the `service`
and `station` of an entrance delay, the `origin` and `destination` of a
passenger journey, and the `origin`, `destination` and `service` of a leg. A
missing key is still an error. Semantic validation reports the empty reference
as `scene.ref.unresolved` with the entry named, such as `Service new_service
has no composition`, so the case cannot run, and `scene_tool export` writes no
legacy files for it, until the reference is chosen.

The editor and simulator use canonical data directly. `legacy/` is not a V1
scene requirement; import and export are explicit interoperability actions.

Use the three validation layers before running:

1. structural shape (`validateSceneStructure`),
2. semantic references and values (`validateScene`),
3. runnable completeness (`validateRunnableScene`).

See the sections above for the exact file
contract and [V1 migration matrix](v1-scene-migration-matrix.md) for the
legacy consumers and derived/output families.
