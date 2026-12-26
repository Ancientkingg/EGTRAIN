# Macroscopic model export

After each run, EGTRAIN writes a macroscopic model of the run next to the
blocking times, in `TrainTrajectories`: the events of the trains at their
timetable points, the processes between them, and the headways between trains
at each station. Timetabling and rescheduling models that work on events and
processes, such as an alternative graph, read these files. The model and file
format follow the research version of EGTRAIN, with the differences listed
[below](#differences-from-the-research-version).

The code is in `simulation/MacroscopicModel` (the computation, without globals
and without Qt) and `simulation/MacroscopicModelFiles` (the conversion of a run,
default interlocking areas and streaming CSV writers). `runSimulationPostprocessing`
calls `writeMacroscopicModel` right after it writes `BlockingTimes.txt` and
`TimetablePoints.txt`, so `Events.csv`, `Processes.csv` and
`Processes_And_Connected_Events_Overview.csv` are written whenever those are.

The pair headway core and resource matcher live in `util/BlockingTimeCore`
(part of `egtrain_util`, which uses no Qt). `BlockingTimeResourceInterner`
tokenises and interns each occupation's block identifiers to integer resource
ids once, and `blockingTimePairHeadway` provides the evidence-free core shared
by `diagrams/CapacityAnalysis` and `simulation/MacroscopicModel` so the
Capacity window and the export always use one formula without duplicating work
or creating a `simulation/` dependency on `diagrams/`.

## Events

A train has an event at each timetable point that it reached or left, in the
order of its timetable:

- an arrival at every realised point after its first where the train arrived, and
- a departure at every point before the last point of its timetable that the
  train left. A train that left a point and did not reach the next one before
  the run ended still has its departure, and a train that started mid-route
  without an arrival (such as a short turn or standby train with `Time = -1`)
  still keeps its departure.

A point that the train both reached and left in the same second, within the
tolerance of the blocking times (`kBlockingTimeToleranceSeconds`), gives the
types `2-arrthru` and `1-depthru`; otherwise the types are `3-arr` and `0-dep`.
The far station of an arrival is the previous realised point, of a departure the
next realised point, or the next point of the timetable when it reached no
other. In memory, events are indexed from 0; file event ids count from 1 over
all trains. Times are whole seconds, rounded down. Each event also carries its
planned arrival or departure time in seconds when the timetable gives one.

## Train processes

Each two events of one train that follow each other give a process whose
minimum duration is the time between them: `thru` or `dwell` between the
arrival and the departure at one timetable point, `run` between two points.
When both events have planned times from the timetable, the scheduled duration
is the planned time of the second event minus the planned time of the first;
otherwise it is empty.

## Station headways

The headways at a station are computed in its area:

- the explicit area that the station gives, `area_start_km` to `area_end_km`
  ([stations.json](../guides/scene-schema.md#stationsjson)), which always wins
  when set, or
- without one, the station's default interlocking area: the block sections of
  the train's route that contain its timetable point at the station, extended
  through any switch cluster connected to tracks exclusive to that station
  (`macroscopicStationAreas`) and outward along the route through consecutive
  switch sections up to the outer switches on each side, stopping before any
  section that holds another station. This outward walk takes in a switch
  section only when its switches lie no further than halfway to the timetable
  point of any other station of the train, and outside the explicit area or
  switch cluster of that station. So when the throat switch sections of two
  neighbouring stations follow each other, each station takes in only the
  switches on its own side.

Every call of a train at the station takes part, not only its first call there,
with unique event ids. When a train visits the same station more than once, each
blocking time is assigned to the nearest visit in time so later visits do not
constrain earlier ones. Platforms of the station that follow each other on the
route, such as 5a and 5b, make one visit with a call at each, and every call
takes the blocking times in its own area. Valid blocking times (the ones the Capacity window
uses) whose section has a stretch inside the area belong to it, and an element
of levels 3 and 4 when it lies inside. They are split at the position of the
train's timetable point: a section that reaches below the point is on the side
before the station, one that reaches above it on the side after, and a section
across the point is on both sides. The calls are ordered by their first start
of occupation in the area.

For each ordered pair of calls `(T, B)` of different trains, the headway after
the station comes first, then the one before it. On the side after the station,
a train that runs its route forward uses its departure and a reversed train its
arrival; on the side before, the other way round. The headway is

    max over the shared blocks a of T and b of B of (endOcc(a) - t(T)) - (startOcc(b) - t(B))

where `t` is the time of the event, and two blocks are shared as in the Capacity
window. The critical occupation is `endOcc(a) - startOcc(a)` of the first block
pair with the largest value. A pair with no shared block has no headway. A
headway of 0 or less gets a maximum duration, its value minus its critical
occupation, and so does the headway between the same two events the other way
round. When both events have planned times from the timetable, `scheddur` is
the planned time of the second event minus the planned time of the first.

## Files

All three files are streamed row by row with one reused row buffer, RFC 4180
CSV quoting, C locale numbers and an empty field for a missing value. Rows end
with a line feed alone, as in the research version, while the other CSV
exports of EGTRAIN end theirs with CRLF (`csv::kLineEnding`).

| File | Written | Columns |
| --- | --- | --- |
| `Events.csv` | Always | `event_id`, `line_id`, `hourlyrunno`, `direction` (1 for a reversed route, else 0), `segmentno` (`1`), `station_abbr`, `farstation_abbr`, `event_type`, `time`, `track` (empty) |
| `Processes.csv` | Always | `from_event_id`, `to_event_id`, `mindur`, `scheddur`, `maxdur`, `process_type` (`run`, `dwell`, `thru` or `infra`) |
| `Processes_And_Connected_Events_Overview.csv` | Always | `Process_ID, Process_Type, Event_1_Type, Line1_ID, Direction_Line1, Station1_ID, Time_Event1, Event_2_Type, Line2_ID, Direction_Line2, Station2_ID, Time_Event2, MinDur, MaxDur, SchedDur` (exact header with spaces; 15 fields per row) |

`line_id` is the unique description of the train, `hourlyrunno` its number in
the timetable, which repeats for the occurrences of a service, and `segmentno`
is `1` (the single macroscopic path segment value used in the research export).

## Differences from the research version

The research version computes the same model with fixed arrays and global
state. These rules of it are not kept:

- Event times were truncated to whole seconds and compared exactly to find the
  events of a headway. Here the events are found by train and timetable point,
  and the headway uses the times of those events.
- Timetable points that a train never reached or left had events with the time
  -10000, and train processes to and from them. Here they have no events.
- Train processes joined events that follow each other in the event list when
  the train descriptions were equal. Here they join the events of one train by
  its index.
- An area belonged to a station by exact name, from `TrackLines/Areas.txt`, and
  a station without an area had no headways. Here every station has a default
  interlocking area up to its outer switches; the import of a legacy case still
  reads valid `Areas.txt` rows (`start < end`) by name and skips invalid ones.
- A block was in the area when one of its ends lay in it, so a block that only
  touched the area counted. Here a stretch of the block must lie inside.
- The sides were split at the position of the station, and a train's point was
  found within 0.0002 m of it. Here the position of the train's own timetable
  point is used, so a train on another track of the station counts too.
- Only the leading train of a pair had to have one timetable point at the
  station. Here every call of every train counts, with occupations matched to
  the nearest visit in time.
- Two blocks of levels 3 and 4 were shared only at the same station. Here the
  rule of the Capacity window applies.
- `scheddur` was always left blank and overview rows carried stray trailing
  commas. Here `scheddur` is filled whenever both events have planned times,
  and every overview row has exactly 15 fields with proper CSV quoting.

## Open questions

- Two stations with the same name share their events, so their headways are
  computed twice.
- The explicit area of a station does not move when its nodes move in the
  editor.
