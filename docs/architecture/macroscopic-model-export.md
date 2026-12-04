# Macroscopic model export

After each run, EGTRAIN writes a macroscopic model of the run next to the
blocking times, in `TrainTrajectories`: the events of the trains at their
timetable points, the processes between them, and the headways between trains
at each station. Timetabling and rescheduling models that work on events and
processes, such as an alternative graph, read these files. The model follows the
one of the research version of EGTRAIN, with the differences listed
[below](#differences-from-the-research-version).

The code is in `simulation/MacroscopicModel` (the computation, without globals
and without Qt) and `simulation/MacroscopicModelFiles` (the conversion of a run
and the three files). `runSimulationPostprocessing` calls
`writeMacroscopicModel` right after it writes `BlockingTimes.txt` and
`TimetablePoints.txt`, so the files are written whenever those are. The pair
headway is the one of the Capacity window: `capacityPairHeadway` in
`diagrams/CapacityAnalysis`, which both use. That code and the resource matcher of
the blocking times are in the library `egtrain_blockingtime`, which uses no Qt.

## Events

A train has an event at each timetable point that it reached, in the order in
which it passed them:

- an arrival at every reached point but its first, and
- a departure at every reached point that it left, but the last point of its
  timetable. A train that left a point and did not reach the next one before
  the run ended still has its departure.

A point that the train left in the second in which it arrived, within the
tolerance of the blocking times (`kBlockingTimeToleranceSeconds`), gives the
types `2-arrthru` and `1-depthru`; otherwise the types are `3-arr` and `0-dep`.
The far station of an arrival is the previous reached point, of a departure the
next reached point, or the next point of the timetable when it reached no other. Event ids count from 1 over all trains. Times are whole seconds,
rounded down.

## Train processes

Each two events of one train that follow each other give a process whose
minimum duration is the time between them: `thru` or `dwell` between the
arrival and the departure at one timetable point, `run` between two points.

## Station headways

The headways at a station are computed in its area:

- the area that the station gives, `area_start_km` to `area_end_km`
  ([stations.json](../guides/scene-schema.md#stationsjson)), or
- without one, for each train, the block sections of its route that contain the
  position of its timetable point at the station, from the lowest to the highest
  of their ends.

A train takes part when it reached a timetable point of the station; its first
point there counts. Its valid blocking times (the ones the Capacity window uses)
whose section has a stretch inside the area belong to it, and an element of
levels 3 and 4 when it lies inside. They are split at the position of its
timetable point: a section that reaches below the point is on the side before
the station, one that reaches above it on the side after, and a section across
the point is on both sides. The trains are ordered by their first start of
occupation in the area.

For each ordered pair of trains (T, B) the headway after the station comes
first, then the one before it. On the side after the station, a train that runs
its route forward uses its departure and a reversed train its arrival; on the
side before, the other way round. The headway is

    max over the shared blocks a of T and b of B of (endOcc(a) - t(T)) - (startOcc(b) - t(B))

where t is the time of the event, and two blocks are shared as in the Capacity
window. The critical occupation is endOcc(a) - startOcc(a) of the first block
pair with the largest value. A pair with no shared block has no headway. A
headway of 0 or less gets a maximum duration, its value minus its critical
occupation, and so does the headway between the same two events the other way
round.

## Files

All three files are CSV with a header line, a fixed number of fields per row,
C locale numbers and an empty field for a missing value.

| File | Columns |
| --- | --- |
| `MacroEvents.csv` | `event_id`, `train`, `train_number`, `direction` (1 for a reversed route), `station`, `far_station`, `event_type`, `time` |
| `MacroProcesses.csv` | `from_event_id`, `to_event_id`, `min_duration`, `scheduled_duration` (empty), `max_duration`, `process_type` (`run`, `dwell`, `thru` or `infra`) |
| `MacroProcessesOverview.csv` | `process_id`, `process_type`, then for each event its type, train, direction, station and time, then `min_duration`, `max_duration`, `scheduled_duration` |

`train` is the unique description of the train, `train_number` its number in
the timetable, which repeats for the occurrences of a service.

## Differences from the research version

The research version computes the same model with fixed arrays and global
state. These rules of it are not kept:

- Event times were truncated to whole seconds and compared exactly to find the
  events of a headway. Here the events are found by train and timetable point,
  and the headway uses the times of those events.
- Timetable points that a train never reached had events with the time -10000,
  and train processes to and from them. Here they have no events.
- Train processes joined events that follow each other in the event list when
  the train descriptions were equal. Here they join the events of one train by
  its index.
- An area belonged to a station by exact name, from `TrackLines/Areas.txt`, and a
  station without an area had no headways. Here every station has an area; the
  import of a legacy case still reads the areas of `Areas.txt` by name.
- A block was in the area when one of its ends lay in it, so a block that only
  touched the area counted. Here a stretch of the block must lie inside.
- The sides were split at the position of the station, and a train's point was
  found within 0.0002 m of it. Here the position of the train's own timetable
  point is used, so a train on another track of the station counts too.
- Only the leading train of a pair had to have exactly one timetable point at
  the station. Here both use their first point.
- Two blocks of levels 3 and 4 were shared only at the same station. Here the
  rule of the Capacity window applies.
- Names with spaces split the fields of the text output. The CSV files quote
  such fields.

## Open questions

- The first timetable point of a train at a station counts, as before. A train
  that calls twice at a station gets headways only for its first call.
- Two stations with the same name share their events, so their headways are
  computed twice.
- The area of a station does not move when its nodes move in the editor.
- `scheduled_duration` stays empty until a timetable gives it.
