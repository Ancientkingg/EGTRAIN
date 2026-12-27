# Signalling levels

This page says what the simulation does at each signalling level, how a
signalling area gives a section its level, and how signalling areas differ from
block sections and from the scope of a capacity analysis. It describes the
code, not a real railway. The names of the levels are labels for what the model
does. Nothing here is checked against a source about a real system; see
[What is not established](#what-is-not-established).

Function names are given so that a maintainer can find them. Test cases are named
in code font. They are the characterization cases in
`EGTRAIN/QEGTRAIN/tests/characterization`; see
the Simulation characterization tests page of the developer documentation.

## What a signalling level is

- A signalling level is a whole number from 0 to 5 that belongs to a runtime
  section ([`Section::SignallingLevel`]). A section is a block of one track, or a
  section that a connection builds from two blocks. See
  [Signalling areas, block sections and capacity areas](#signalling-areas-block-sections-and-capacity-areas).
- A section can also have no level. Its value is -99999999
  (`kSignallingLevelUnset`, defined in `scene/SignallingLevel.h`). This page
  calls it "no level".
- The case stores no level on a block. It stores signalling areas in
  `signalling.json`. When the case is prepared for a run, the builder gives
  each section the level of the area that covers it; see
  [How an area gives sections their level](#how-an-area-gives-sections-their-level).
- A route holds copies of its sections. The copies carry the level of the
  section. A route that runs in the opposite direction has its own copies with
  the same level.
- The word "level" also appears in `views.json`, for the display level of a
  track in the network view. That has nothing to do with the signalling level.

The level numbers and the checks on them (whether a number is a level, a
fixed-block level or a moving-block level) are defined in
`scene/SignallingLevel.h`. The labels are defined in
`scene/SignallingLevelNames.h`. The validation message about areas that give one
section different levels shows them. The editor shows the labels of the levels
0 to 5 in its list of signalling systems.

| Value | Label | One line from the program |
| --- | --- | --- |
| none | `No signalling` | Trains in this area are not separated. |
| 0 | `0 ATB fixed block` | Fixed block. The block before an occupied one is limited to 40 km/h. |
| 1 | `1 ETCS Level 1 fixed block` | Fixed block, without blocking times. |
| 2 | `2 ETCS Level 2 fixed block` | Fixed block, with blocking times. |
| 3 | `3 ETCS Level 3 moving block` | Movement authority ends the authority margin of the case (50 m by default) behind the train ahead. |
| 4 | `4 Virtual coupling` | Moving block. A train can follow the train ahead at its speed. |
| 5 | `5 BACC track circuits` | Fixed block, with one extra empty block (double red) before an occupied one. |

### What happens in a step

The order is fixed in `runSimulationStep` (`simulation/Simulation.cpp`), which
[`DispatchController`] calls for every step.

1. Every train moves. It reads the codes and speed limits that the previous
   step wrote.
2. `Occupy_Block_Sections_Of_Route` lists the sections that each train covers
   from its tail to its head (`blocksOccupied`). It also decides which
   direction holds each single-track section and which ways out of a stretch
   are closed.
3. `Apply_Signal_Failures_Mixed_Signalling` adds the failed sections to the
   occupied sections and makes their ends of authority.
4. `ReportAllTrainPositionsToRBC` makes the ends of authority of levels 3 and 4,
   with the authority margin of the case (`end_of_authority_margin_m`, 50 m by
   default; see level 3 for the start of a section and for the safety margin
   that a following train keeps).
5. `protectStationAreas` can mark the entrance section of a configured station
   boundary as occupied.
6. `releaseMixedSignallingSystem` resets the sections that trains have left.
7. `activateMixedSignallingSystem` goes through every route copy. It adds the
   single-track sections that the copy has to treat as occupied, and then runs
   the routine of each level that has a section on the copy. The single-track
   sections include a stretch that is closed to the copy because its way out is
   not free. A routine writes
   only on sections of its own level, with the exceptions in
   [Sections of different levels on one route](#sections-of-different-levels-on-one-route).
8. `detectLockups` (`simulation/TrainLockup.cpp`) checks standing trains that
   want to move and records each group of two or more trains that wait for each
   other for 300 s (`kLockupThresholdSeconds`) in `SimulationRun::lockups`. It
   covers fixed-block levels 0, 1, 2 and 5 (including connected sections and
   double switches), moving-block levels 3 and 4 (through movement authorities
   and closed borders into fixed blocks), and sections without a signalling
   level only where they sit directly behind an occupied level 1 or 2 section.
   It does not follow a wait through a single-track restriction or a protected
   station area to the train that causes it.
9. The simulation hands the codes to the window.

The signalling delay `signallingDelay` is 0 and nothing else sets it, so the signalling
uses the train positions of the current step.

## Codes and what they do to a following train

A section has a code, a state and, on each of its arcs, a signal speed limit.
The routines write these values. The numbers are the values the program uses
internally.

| Code | State | Written | Signal head in the window |
| --- | --- | --- | --- |
| 270 | green | at the start, when a section is released, and as the last code of a chain | green |
| 180 | yellow | two sections behind an occupied section (levels 0, 1, 2); three behind at level 5 | green |
| 75 | red | one section behind an occupied section (levels 0, 1, 2); two behind at level 5 | yellow with a dark dot |
| 751 | red_red | one section behind an occupied section, level 5 only | red with a dark bar |
| 0 | keeps its state | on an occupied or failed section | red with a dark bar |

A head shows the code of the section ahead of it. If route copies of one
section disagree, it shows the most restrictive code, in the order 0, 751, 75,
180, 270. A copy without a level never replaces one with a level. The snapshot
also carries the level and a failed flag for each signal
(`simulation/GuiSimulationSnapshot.h`). A head whose section has no level, and a head
that no route passes in its direction, is a grey ring with a short grey bar. The head of a
failed signal is a red lamp with a white cross for as long as the failure
lasts. The marks are drawn when a head is at least 6 pixels wide. No head stands
where the section ahead has level 2, 3 or 4; see
[Signals on the network view](#signals-on-the-network-view).

A code changes what a following train does in four ways.

1. **Speed limit.** The limit in force is the lowest of the maximum speed of the
   train, the speed limit of its arc and the signal speed limit of its arc.
   A limit of 0 holds a train that stands.
2. **Speed at the end of a section.** After the aspects are written, a speed
   pass of the level sets the speed at the end of each section of that level.
   It is 0 when the next section has code 0. Otherwise it is the lower of the
   speed limit and the signal speed limit of the first arc of the next section.
   A train looks at its own section and the eight after it, and further where
   these are shorter than its braking distance (`Train::lastSectionAhead`). It
   brakes along a braking curve so that it has the end speed at the end of each
   of them (`europeanVitalComputerWithListsImproved`). A train that is
   closer to a target than its braking distance cannot follow the curve. It
   brakes with full force from where it is, and its position never goes back.
3. **Hold at a red state.** A train that stands within 4 m of the end of an arc
   waits there while the state of its section is `red`. A train that has
   finished its dwell at a platform at the end of a block waits in the same way.
4. **Entry.** A train enters the route when the code of the first section is 270
   or 180. This rule applies at the levels other than 3 and 4. A train that takes
   the place of others through a rolling stock connection enters at any code but
   0. So does a train that is to join others at the station, while its join
   approach (see below) is clear.

The signal speed limit is 999, which means none, unless a routine writes one.
Levels 0 and 5 write 11.111 m/s, about 40 km/h, on the section with code 75.
Level 5 writes 0 on the section with code 751.

`releaseBlocksMixedSignalling` clears the codes. It runs for the sections that
trains have left, and in each step for the section before each occupied section.
For each of them it sets the code of the section and of the four sections before
it to 270, their state to green and removes their signal speed limits. Fewer
sections are cleared at the start of a route. It does not depend on the level.
`releaseSectionLeft` hands over the sections that the tail of a train left in the
step and, when a train leaves the network, every section under it. For half of a
double switch it adds the other branches of that switch. A section that another
train holds is occupied again at the end of the step. A train whose head has
passed the end of its route holds the last section until the next step, in which
it leaves the network. Level 5 also sets all of its sections to clear at the start
of every step and writes the aspects again (`applyFixedBlockAspects`).

### Signals on the network view

The network view draws a white tick across the track at each border between two
block sections of a track, and at the tick one mark for each direction. The level
of the section ahead decides which mark (`signalMarkOfLevel` in
`graphics/VisualPolish.cpp`), before a run as well as in a run and its replay.
Before a run the selected scenario counts: when it sets a level, the marks are
those of that level.

| Level of the section ahead | Mark |
| --- | --- |
| none, 0, 1 and 5 | A signal head on a post, which shows the code of the section. |
| 2 | A marker board on the same post: a blue square with a yellow triangle that points at the track. It shows the place to stop and no code. |
| 3 and 4 | None. The end of authority lies behind the train ahead, wherever that is, so the border says nothing to the driver. |

Each direction protects another section, so where the level changes along the
track the two directions at one border can have different marks.

The bundled case [`Waterloo_Surbiton`](waterloo-surbiton-case.md) shows the difference
between the levels. Its scenarios run the same trains, here at the same second:

![The replay of the scenario ETCS Level 2 of Waterloo_Surbiton at 07:41:25, zoomed in to 17x on Clapham Junction. Each border of two block sections has a tick with two marker boards, blue squares with a yellow triangle, one for each direction. The map key has the row Marker board (ETCS Level 2). One train stands at the front platform, and the next one comes in at 30 km/h in the section behind it. The sections that trains occupy are red.](../images/signalling-levels-level-2.png)

![The replay of the scenario ETCS Level 3, moving block at the same second and zoom. The borders have a tick and no marker board, and the map key has no row for one. The first two trains stand at the front and the rear platform of Clapham Junction, and the other two come up close behind them.](../images/signalling-levels-level-3.png)

A signal failure stops trains at every level, so a failed signal has the red
head with the white cross at every level. At levels 2, 3 and 4 the network view
also shows that head before a run, for the signal failures of the selected
scenario.

### Braking steps and published states

`BrakDist_Block` and `DrawBrakingCurve` use the same actual-start force
sample: resistance is evaluated at the starting speed and arc. A curve step
uses its right-endpoint speed for displacement (`x1 = x0 + v1 * timestep`).
The inverse follows the unique increasing branch of that step. Before choosing
acceleration or cruising, the phase selector checks the proposed position and
speed against the braking point. A live, force-valid cached successor is the
default proposal, including gradient recovery. The selector examines all collected
targets against that actual successor before retaining it; a competing stop or
speed restriction can interrupt the plan from the previous actual state.
Without a cached successor, the selector refines the braking point of a target
only when the bracket of its inverse pass starts before the earliest point found
so far, because a later point cannot be chosen. A signalled stop within one
step is always refined.
A retained stop ends before farther targets, so those cannot invalidate its
stopping prefix. They are reconsidered when that stop is no longer retained.
Satisfied positive ceilings do not reclaim an already compliant continuation.
An otherwise non-braking hold or cap below the actual-start full-braking speed
uses the full-braking fallback, without diverting an already selected plan.

`brakingStep` continues a stored plan only from a matching actual state with
valid force bounds. Otherwise it predicts a target-reaching continuation from
that state, without linearly interpolating the nonlinear flow or changing an
already published position or speed. First-step and positive-target terminal
controls stay within full braking and traction available at the actual starting
speed. A positive target is a ceiling, not a required terminal-speed equality;
a stop retains its anchored zero-speed endpoint. Curve effort and power use
the selected speed change, and a reached speed ceiling remains in force while
its target boundary is still present.

A genuinely late target or a state without an admissible plan uses the separate
full-braking fallback (`fullBrakingStep`), whose displacement uses mean endpoint
speeds. That fallback does not establish that the train can still reach the
target. At levels 3 and 4, a train whose target is a stop behind a train
ahead advances by its new speed in that fallback, as on its braking curve, and
brakes rather than speed up to a state from which its full braking would end
beyond that stop.

At every level a train also keeps the track that full braking to its own next
stop needs (`ownStop`). That is the nearest planned stop, red aspect, failed or
closed section, occupied switch, or single track held by a train of the other
direction that full braking from the start of the step can still hold, so a
signal that turns red too close ahead does not make the train pass the platform
after it. While the train brakes for another target, such as a lower speed
limit, the end of authority behind the train ahead counts as well. Where a step
would leave less track (`Train::overrunsOwnStop`), the train brakes instead of
running on or following the train ahead, a plan for another target such as a
speed limit just before the stop gives way to a plan for the stop, and the
fallback advances by the new speed. A train keeps the track that full braking to
each lower speed limit ahead needs in the same way (`Train::givesUpLimit`): a
step or plan that would use it up gives way to full braking on the braking
curve. The first step of a plan does not take the train above the speed limit of
the track under it.

The crossover regression checks live motion, immutable published
positions and speeds, actual-start force bounds and B stop/arrival/dwell in
both directions at levels 0, 1, 2 and 5. Its displacement check separately
recognizes only the prescribed Eq5/Eq6 hold/release endpoints and their actual
dwell, departure, authority and signal predicates. These legacy coordinate
transitions are bookkeeping, not physically integrated steps. These finite
checks do not establish correctness on every route.

## Common behaviour

**Platforms.** At every level, including none, a train stops at the platform of a
station it serves. It leaves after the dwell time. A platform at the end of a
block adds a condition: the train waits while the state of that block is `red`.
A train that is stopped for an end of authority also waits.

**Route entry.** A train enters when its departure time has come and the entry
rule of its level holds (code 270 or 180 at levels none, 0, 1, 2 and 5; no
foreign end of authority at the start of the first section, and no train of the
other direction on it, at levels 3 and 4). A train that starts at a stop in the
place of others, or on a clear approach to the trains that it joins, does not
wait for an end of authority at the start of the section: that is the end of a
train that waits behind it.
Where the first section has a level, only one train enters a route per step: the
train that enters puts the first section in `blocksOccupied` at once, and the
trains that wait are visited in the order in which they are due. A train waits
while the first section is failed, at every level (`checkEntrance`). For a train
that starts at its first stop, the section of that stop takes the place of the
first section. Every section that such a train stands on, from its tail to its
head, also has to show code 270 or 180, at levels 3 and 4 as well. Where the
section has a level, a train also waits for a train of its own direction that it
would stand on or cut off: one that is anywhere from its tail to its head, also
where the tail lies behind the start of its route, or one that can no longer
stop at the start of the first section under it (levels 0, 1, 2 and 5) or behind
its tail (levels 3 and 4, also when that train runs over another switch section
on the same track, or comes over a switch onto the track under this one). A
train that stands right at that point counts, because it can leave in the same
step. At levels 3 and 4 a train that starts over a switch which the train ahead
came over from another track, or right at the end of a switch where their ways
part, waits until the tail of that train is the authority margin beyond the
switch. It does not wait so for a train that it joins. A train of the other
direction is left to the codes, the single-track rules and, at levels 3 and 4,
the entry rule of level 3 (`entryCutsOffTrain`). Cases: `same-entry-level-*`,
`entry-order-level-0`, `-1` and `-2`, and `sf-first-level-0`, `-1`, `-2` and
`-none`.

**Trains formed at a station.** A train that a
[rolling stock connection](scene-schema.md#rolling-stock-connections) forms, by
a turnaround, a split or a join, enters at its first stop once every arriving
train has dwelt there, whatever its own departure time. It takes over the
sections under the arriving trains, and any connected switch section that only
those arriving trains occupy (at levels 3 and 4 a train that is behind them or
waits for them does not count), which count as clear for it, so these sections
are never free in between. The ends of authority of the arriving trains, and a
single-track stretch that only they hold, do not keep it out; the other entry
rules still apply (`applyRollingStockHandovers`, `checkEntrance`).
It still waits while a train of the other direction stands on, or can no longer
stop before, the stretch on which it leaves that single-track zone
(`singleTrackHeldOnlyByPredecessors`). At a split the parts stand one
behind the other where the arriving train stood; after reversal at a terminus,
the physical front in the leaving direction leads. A rear part leaves no earlier
than its own time, and only once the parts ahead of it are out of its way: at
levels 0, 1, 2 and 5 when their bodies have left the section of its head and
any section connected to it, at levels 3 and 4 when their tails are more than
the authority margin ahead of its head (`Train::partInTheWay`). Cases:
`split-level-0` and `-4`, `split-late-level-0` and `-4`.

A train of a [standby service](scenarios.md#standby-return-services), which runs
only as the return of a short turn, stays out of the network until a short turn
forms it: it holds no section, switch lock or authority, takes no part in
single-track locking, and a breakdown does not act on it (`waitsToBeFormed`).
Once formed it takes over like any other formed train. Cases:
`short-turn-standby-level-*`, `short-turn-standby-single-track-level-0` and `-4`,
`short-turn-standby-way-out-level-0`, `-3` and `-4`,
`short-turn-standby-unused-level-0`.

**Join approach.** At a join the first train to arrive stands at the platform as
usual. Each later train calls 2 m behind the tail of the rearmost train that
stands there, or where it already is when that is closer. The approach is clear
while no other train is in its way, and no signal failure, closure or
single-track stretch that the train has to obey lies on the stretch between them
or on a section connected to it. The train then passes the red aspects and the
ends of authority of the train it joins. A train is in the way when it is on one
of these sections and its own way runs over the track of the approach or crosses
it. At levels 3 and 4 a train that only crosses the approach is not in the way,
because the trains see each other at the switches there, and neither is one that
waits at a switch for the standing train, because it moves only after the join.
A train at the next platform is not in the way either, nor is one that runs
behind, nor one of the other direction beyond the standing train, which it
cannot pass. When the approach is clear while the train is due to enter, it also
starts behind a restrictive signal. At levels 3 and 4 it also starts in a block
section that only trains of the join occupy, once no other train of the other
direction can still come over the track where it starts. A train that faces
another train of the join cannot. A train behind them that comes back later as
another service does not count either, unless it turns round before the join.
When it is due before the train that it joins has arrived, it lets a train that
comes up behind it pass first, which would otherwise stand between the two.
Another train of the join that runs up to a switch ahead of it over another
track goes first as well. At levels 0, 1, 2 and 5 it cannot start in the block
section where another train of the join already stands: it then never enters,
and the join does not complete. From the call-on point it runs at no more than
20 km/h, or the lower limit of the track. The call-on point is the start of the
section of the partner's tail at levels 0, 1, 2 and 5, and the authority margin
before the point where the train stops at levels 3 and 4
(`updateJoinApproaches`). Cases: `join-level-0` and `-4`, `join-late-level-0`
and `-4`.

**Signal failure.** A `signal_failure` incident fails one or more sections from
its start second to its end second. A case has to give the end second:
validation rejects a signal failure without one (`scene.incident.window`). In
each step:

- The failed section is added to `blocksOccupied`. The routines of levels 0, 1,
  2 and 5 then write the same aspects behind it as behind a train, and levels 3
  and 4 give it code 0.
- For every route that contains the section, an end of authority is made
  at the end of the section before it. If the failed section is the first of
  the route, it is made at its start. The authority has the direction of its
  route, and a train obeys only the authorities of its own direction.
- The authority is a stop target at every level, including none.
- A train that the failure holds records it as direct incident evidence: a train
  that stops at the authority, or a train that stands at a red aspect within
  4 m of the authority when the failed section is the next section on its
  route. Only levels 0, 1 and 2 show that red aspect. A train held only by the
  train ahead does not record it (`sf-adjacent-level-0`, `-1` and `-2`,
  `sf-staggered-level-0`, `-1` and `-2`).
- A train that waits to enter does not enter while the first section of its route
  is failed.
- A train that is already inside the section when the failure starts is not
  stopped: the authority lies behind it (`sf-entered-level-none`).
- At every level, a train that is closer to the authority than its braking
  distance when the failure starts cannot stop before it. It brakes with full
  force until it passes the authority. The
  authority then lies behind it as for a train inside the section, so the train
  accelerates again and runs through the failed section (`sf-late-level-*`).
  The same holds when a second failure turns a speed target into a stop at the
  point the train is about to reach (`sf-retarget-level-0`).
- On the first step after the incident has ended, the failed sections are handed
  to the release function.
- The heads of a failed section show the failure at every level, also where a
  marker board or no signal stands otherwise. The colour of its track does not
  change; **Details** gives its arcs the **Operational state** `Blocked`.

Cases: `sf-forward-level-*` and `sf-reverse-level-*` for the levels 0 to 5 and
none; `sf-adjacent-level-*`, `sf-staggered-level-*`, `sf-last-level-*` and
`sf-first-level-*` for the levels 0, 1, 2 and none; `sf-entered-level-none`;
`sf-late-level-none`, `-0` and `-3`; `sf-retarget-level-0`.

**Single-track restrictions.** While a train of one direction is inside a
single-track stretch, the sections of the stretch count as occupied for the route
copies of the other direction (`updateSingleTrackLocks`,
`occupySingleTrackForRoute`). The stretch is described in
[Single-track restrictions](scene-schema.md#single-track-restrictions). What this
does to a train depends on the level, as the sections below say. An approaching
train reserves before its next movement could consume the last opportunity to
brake for the entry or the approach aspects. One request is enough, unless it is
refused because the train would find no room after the stretch or an opposing
train waits on its way out; among the requests on a free stretch that are not
refused, the forward direction goes first. Pending owners retain the stretch
through temporary stops, but not through a dwell at a service stop. A train at a
service stop asks only when its dwell is over and its planned departure has
come. Every opposing route, and every route whose way out is closed, gets a
direction-filtered entry stop authority at levels 0 to 5, in addition to its
aspects. Cases: `single-track-level-*`,
`stub-departure-first-level-0`, `stub-arrival-first-level-0` and
`stub-tie-level-0` to `-5` and `stub-zero-level-0` to `-5` for a restriction
over a stub track; `running-tie-level-0` to `-5` for two moving approaches.

**Double switches.** A double switch is two route sections: a first half with a
virtual signal at its end and a second half with one at its start. A train that
covers a half puts both halves, the plain blocks named in their ids and the
sections whose ids contain those block ids in `blocksOccupied`.
`unlockDoubleSwitches` then gives every second half of a route copy that has
code 0 the code 270 and exit speed 0, and the section before it state `green`.
The section after the double switch is not held by that lock: when it shares a
plain block with the double switch, as the first half of a second double switch
does, [`Train::Det_Section_Occupied_By_Train`] takes it out again if only the lock
put it there. At fixed-block levels 0, 1, 2 and 5, an occupied exit also closes the approach
before the first half. This route-local check does not propagate recursively
through a chain of crossovers. Internal unlocking remains in place so a train
already inside can clear both halves. A departing train cannot enter an origin
that would occupy the exit after an approaching train has lost its last braking
opportunity. `checkEntrance` uses the previous trajectory sample and the existing
single-track next-step braking lookahead, independent of train movement order.
A train safely stopped outside does not retain this admission protection.
The crossover chain test runs two double switches in a row and checks late
origin admission in both directions; see
the Simulation characterization tests page of the developer documentation.

## Levels

| Level | Train separation | Stops before an occupied section | Blocking times | Single-track restriction |
| --- | --- | --- | --- | --- |
| none | none | no | none | no effect |
| 0 | fixed block | at the end of the block before it | yes | yes |
| 1 | fixed block | at the end of the block before it | none | yes |
| 2 | fixed block | at the end of the block before it | yes | yes |
| 3 | moving block | the safety margin (by default the authority margin, 50 m) behind its tail | yes, per infrastructure element | yes |
| 4 | moving block, following mode | the safety margin (by default the authority margin, 50 m) behind its tail, or at the speed of the train ahead | yes, per infrastructure element | yes |
| 5 | fixed block, one block more | at the end of the second block before it | none | yes |

The cases below use the characterization line. It is one track of 16 km in eight
blocks of 2 km, with a station at 8 km and a train length of 70 m. `F1` runs
ahead of `F2` and stands at the station at 8 km while `F2` arrives
(`follow-level-*`).

| Level | Where `F2` stops behind `F1` | Smallest gap |
| --- | --- | --- |
| none | 8000 m, at the position of `F1` | -70 m |
| 0, 1 and 2 | 6000 m, the end of the block before the one that holds `F1` | 1930 m |
| 3 and 4 | 7880 m, 50 m behind the tail of `F1` | 50 m |
| 5 | 4000 m, the end of the second block before the one that holds `F1` | 3930 m |

The cases use the default fixed safety margin of 50 m.

### No level (`No signalling`)

- **Separation.** None. The routines of levels 0, 3, 4 and 5 write nothing on a
  section without a level. A code of 270 stays on the section, so a train
  enters and runs without regard to other trains. `follow-level-none` and
  `same-entry-level-none` show two trains at one position (gap -70 m).
- **Codes.** Only a train on a section of level 1 or 2 ahead of the section can
  write a code onto it; see
  [Sections of different levels](#sections-of-different-levels-on-one-route).
- **Platform and route entry.** As in
  [Common behaviour](#common-behaviour). The rule of one train per step does not
  apply where the first section has no level.
- **Signal failure.** The authority at the end of the section before the failed
  one is the only effect. The train brakes to a stop there; no code or signal
  speed limit changes (`sf-forward-level-none`: `F1` and `F2` stop at 10000 m).
- **Blocking times.** None (`blocktime n=0`).
- **Single-track restriction.** No effect. Validation warns with
  `scene.single_track.no_effect`.
- **Window.** The heads are green before a run and grey rings in it, whatever the
  code. Neither means that the line is clear; nothing separates trains.
- Validation warns about route sections without a level with
  `scene.signalling.level.missing`.

### Level 0 (`0 ATB fixed block`)

- **Separation.** Fixed blocks. A train stops at the end of the block before the
  block that is occupied (`applyFixedBlockAspects`, `applyBlockSpeedForLevel`).
- **Codes behind an occupied section.** The occupied section gets code 0. The
  section behind it gets code 75, state red and a signal speed limit of 11.111 m/s.
  The next gets 180, state yellow. The next gets 270, state green. A train
  therefore slows to 11.111 m/s at the entry of the block behind the occupied
  one, and stops at its end. The yellow section has no limit of its own; its end
  speed is 11.111 m/s because the next section has that limit.
  `follow-level-0`: `F2` runs at 11.111 m/s before it stops at 6000 m.
- **Platform and route entry.** As in
  [Common behaviour](#common-behaviour).
- **Signal failure.** The chain of aspects is written behind the failed section.
  In `sf-forward-level-0`, `F1` slows to 11.111 m/s and stops at 10000 m from
  854 s to 1002 s.
- **Blocking times.** Computed (`BlockingTimeMethod::Conventional`). The approach
  of a section starts when the head of the train enters the section before it
  (`ComputeBlockingTimeForSingleLocation`).
- **Single-track restriction.** Has an effect. In `single-track-level-0`, `R1`
  waits 41 s in front of the stretch. In `stub-departure-first-level-0`, `U1`
  waits 221 s at the entry of its route until `D1` has left the stub, and in
  `stub-arrival-first-level-0` `D1` waits 220 s until `U1` has left it.
- **Window.** The heads show red, yellow, green, green behind an occupied
  section.

### Levels 1 and 2 (`1 ETCS Level 1 fixed block`, `2 ETCS Level 2 fixed block`)

The aspects of levels 1 and 2 are written by `applyFixedBlockAspects`, from two
tables that differ in the level number only. Their speed pass is shared with
levels 0 and 5 (`applyBlockSpeedForLevel`). Trains move the same way at both
levels. The levels differ in the blocking times and in what the window draws.

- **Separation.** Fixed blocks. A train stops at the end of the block before the
  occupied one, as at level 0, with no speed limit.
- **Codes behind an occupied section.** Code 0 on the occupied section, 75 and
  state red on the section behind it, 180 and state yellow on the next, then 270
  and state green. No signal speed limit is written, so the codes 180 and 270
  change nothing for the train; the speed at the end of the section behind the
  occupied one is 0.
- **Platform and route entry.** As in
  [Common behaviour](#common-behaviour).
- **Signal failure.** As at level 0, without the speed limit. `F1` stops at
  10000 m in `sf-forward-level-1` and `sf-forward-level-2`.
- **Blocking times.** Level 1: none. Level 2: computed
  (`BlockingTimeMethod::Etcs2`). The approach of a section starts when the
  position of the train plus `v^2 / (2 a)` reaches the start of the section,
  where `a` is the maximum deceleration, lowered by the
  [passengers on board](scene-schema.md#mass-of-the-passengers) at that moment.
- **Single-track restriction.** Has an effect. In `single-track-level-1` and
  `single-track-level-2`, `R1` waits 161 s.
- **Window.** Level 1: the heads show red, yellow, green, green, as at level 0.
  Level 2: a marker board in place of each head, which shows no code.
- **Difference from level 0.** Levels 1 and 2 write no 11.111 m/s limit. They
  also write the chain onto a section without a level behind an occupied section
  of their level, which level 0 does not (see
  [Sections of different levels](#sections-of-different-levels-on-one-route)).

### Level 3 (`3 ETCS Level 3 moving block`)

- **Separation.** Moving block. For every train, the program makes an end of
  authority a margin behind its tail and one the same margin ahead of its head,
  each on the section of level 3 or 4 that holds that point
  (`ReportPositionToRBC`). The end ahead of the head reaches no further than
  just before the end of authority of a single-track restriction ahead of the
  train (`Train::reportedFront`). The margin is the case setting
  `end_of_authority_margin_m` (**Authority margin, levels 3 and 4 (m)** in the
  group **Virtual coupling** of the dock **Signalling**), from 1 to 500 m, 50 m by
  default; levels 3 and 4 share it. It is the smallest safety margin; see
  **Safety margin** below. A train looks at the authorities of other
  trains on its own section and the eight after it, where those have level 3 or
  4, and further where these are shorter than its braking distance and the safety
  margin. While the tail has been inside its section for less than the margin, the
  authority is at the start of that section instead. A train behind then takes
  the tail where the end ahead of that train shows it (`Train::unsnappedTail`),
  so it still keeps the margin behind the real tail. The authority is a stop
  target (speed 0).
  The train brakes along its braking curve, which takes the gradient of each
  arc, and stops before it (`vc-downhill-hold-level-3`). `follow-level-3`:
  `F2` stops at 7880 m, 50 m behind the tail of `F1`, which stands at 8000 m.
- **Safety margin.** The distance that a train keeps behind the tail of the
  train ahead in the same direction is set by **Safety margin** in the group
  **Virtual coupling** of the dock **Signalling** (`safety_margin_kind`; the formulas
  are in [Simulation settings](scene-schema.md#simulation-settings)). With
  **Fixed**, the default, it is the authority margin at every speed. With
  **Time gap** it grows by the speed of the train times **Time gap (s)**, 1 s by
  default: a train at 72 km/h keeps 20 m more. At level 4 the train checks
  the margin at the speed it is about to take, and eases off traction as it
  closes up to the train ahead. With **Relative braking** it grows
  by the braking distance that the train needs beyond that of the train ahead,
  plus its speed times **Delay (s)**, 0.5 s by default. Use it where trains with
  weaker brakes follow trains with stronger brakes. **Dynamic (risk factors)**
  has a margin of its own, described below. The ends of authority that
  the trains report, the distance to a train of the other direction and the
  single-track restrictions keep the authority margin. A case with **Time gap**
  or **Relative braking** is saved as schema version 3, which releases up to
  1.2.0 refuse to open, and one with **Dynamic (risk factors)** as version 5,
  which releases up to 1.4.0 refuse ([Versions](scene-schema.md#versions)). Cases:
  `vc-time-gap-level-3` and `-4`, `vc-relative-braking-level-4`.
- **Dynamic safety margin.** With **Dynamic (risk factors)** the margin is the
  authority margin plus a part for each of four risk factors, after Quaglietta
  et al. (2022), <https://doi.org/10.1016/j.jrtpm.2022.100313>:
  - *position errors*: for each of the two trains **Odometer error (m)**, 5 m by
    default, plus **Odometer error (share of distance)**, 0.05, of the distance
    that its head has run since the last signal, plus **GNSS error (m)**, 0 m.
    The last signal is the start of the block section that its head is in, so
    this part grows between two signals and drops at the next one;
  - *communication*: what the train runs further than the train ahead in
    **Communication delay (s)**, 1 s;
  - *control*: what the train runs in its own control delay beyond what the train
    ahead runs in that train's delay. **Control delay (s)**, 1 s, holds for the
    rolling stock units without a control delay of their own;
  - *emergency braking*: the braking distance of the train beyond that of the
    train ahead in an emergency braking. The deceleration of that braking is
    **Emergency deceleration (m/s²)** of the
    [rolling stock unit](editing-a-case.md#signalling), 1.2 m/s² by default. A
    train ahead with weaker brakes than the train counts with the brakes of the
    train.

  At level 3, and at level 4 for two trains that may not couple, the parts for
  communication and emergency braking are left out, because the train keeps its
  whole braking distance to the tail. The train takes the speed of the train
  ahead into account and eases off early, so that it does not speed up into the
  room behind a signal and brake again before the next one. With four trains of
  three types, 50 s apart on a flat line of 20 km at 96 km/h, the head of the
  fourth train follows the head of the first at 2091 m at level 3 and at 1410 m at
  level 4, and at 689 m at level 4 with **Fixed**. Behind a standing train a train
  stops at the authority margin plus the position errors of both. While both trains
  brake at level 4, the train can be inside the whole margin for some seconds: by
  up to 38 m on level track with the default settings, and by more with longer
  delays or when it runs down a fall while the train ahead brakes on a rise. It
  then brakes with full force, and it stops at the same distance as on level
  track. The article counts the odometer error from the last balise in place of
  the last signal. Cases: `vc-dynamic-margin-level-3` and `-4`,
  `vc-dynamic-convoy-level-4`.
- **Trains of the other direction.** The ends of a train that runs the other way
  are stop targets. A train that meets them waits the authority margin before
  the first section that shares track with a section that the other train still
  has to run over, or before the switch when only the track after a diverging
  switch is shared (`opposingTrainHold`). Standing there, it claims none of that
  track, so the other train can pass. An arriving train therefore waits on its
  branch of a crossover or junction while a departing train crosses. A train
  that is already closer to that track, such as one at a platform just before
  its switch, waits where it stands. A train that stands before the shared track
  and waits for a train of the other direction lets every train of that
  direction whose ends it sees ahead go first, also one on its way to a join. It
  also gives way to a standing train that it does not see when the train that it
  waits for is itself waiting for that one, because they would otherwise all
  stand for good. When its own rear end stands on the way of that one, as in a
  passing loop shorter than the train, all of them stay there. Any other train
  that it does not see yet keeps its distance to it, because the waiting train
  leaves as soon as the first one has passed. Two trains that stand face to face
  on one plain track stay there, each at the end of the other. Two that run
  toward each other there can run through each other, because the end of each
  one comes closer while the other brakes for it, and a train that waits before
  such a track also sets off when the other can no longer stop. Give a track
  that trains use in both directions a single-track restriction, and on a line
  with passing loops one for every stretch between two loops. Cases:
  `opposing-entry-level-3`, `opposing-approach-level-3`,
  `opposing-switch-level-3`, `opposing-junction-level-3` and
  `opposing-branch-level-3`, and the same cases at level 4.
- **Codes.** `rbcSendsMasToRouteMixedSignalling` gives code 0 to an occupied
  section of level 3 or 4 and writes nothing else, so a section has only the
  codes 0 and 270. The end speed of a section is 0 only if the next section has
  code 0 and is not of level 3 or 4.
- **Platform and route entry.** A train enters when no other train has an
  authority at the start node of the first section, no train of the other
  direction reports an end anywhere on that section, and no train of the other
  direction that will run onto the track of that section can no longer stop the
  authority margin before it (`checkEntrance`, `entryMeetsOpposingTrain`). A
  train that starts on a terminal track therefore waits there until the arriving
  train has left the network, unless a rolling stock connection forms it from
  that train. A train formed at a station also enters while a train of the other
  direction stands before that track, if that train has to run past the whole of
  one that it is formed from, or waits for it or for a train behind it. A train
  that joins others enters while a train of the other direction waits for one of
  those. The routines of this level never set the state `red`, so at a platform
  at a block end only an authority, or an occupied section of a fixed-block level
  right after the block
  (see [Sections of different levels](#sections-of-different-levels-on-one-route)),
  holds a train.
- **Signal failure.** The failed section gets code 0 and the authority is the
  stop target. `F1` stops at 10000 m in `sf-forward-level-3`; `F2` stops at
  9880 m, 50 m behind the tail of `F1`.
- **Blocking times.** Computed, but as records for the infrastructure elements
  of the route, not for the sections
  (`ComputeBlockTime_ETCSLevel_3_ForSection`). They count the authority margin
  of the case, without the parts of a safety margin that grow with speed.
  `follow-level-3` lists none (`blocktime n=0`).
- **Single-track restriction.** Has an effect. A train of level 3 or 4 does not
  follow aspects, so every route against the holder gets an end of authority at
  the end of the section before the stretch, for as long as the stretch is held
  (`Apply_Single_Track_Authorities_Mixed_Signalling`). In `single-track-level-3`,
  `R1` waits 161 s. A train that follows the holder is not delayed
  (`single-track-follow-level-3`). A train that waits in front of the stretch
  reports the end ahead of its head no further than that end of authority, so it
  claims nothing in the stretch and locks no switch there
  (`single-track-junction-level-3` and `-4`).
- **Window.** No signal, only the tick at each border. A failed signal shows its
  red head while the failure lasts.
- **Results.** The result view **Train separation** shows how far a train stayed
  behind the train ahead, and the safety margin that it kept with its parts
  ([Train separation](diagram-navigation.md#train-separation)). While the train
  runs, that distance is much larger than the margin, because the train also
  keeps its braking distance.

### Level 4 (`4 Virtual coupling`)

Level 4 uses the same routines as level 3 for codes, authorities, entry and
failures, and the window draws the borders of its sections in the same way. It
adds a following mode.

- **Separation.** The end of authority of a train that goes the same way and
  has the same next section, or is at the end of its route, has the speed of
  that train as its target, not 0. For a train end authority that does not meet
  these conditions the target is 0, as at level 3, except for a coupled train,
  which keeps following its leader until it decouples (see Decoupling below).
  While a train crosses a diverging switch, the switch is a stop target for every train except one
  whose route runs over the same switch section to the same next section as
  that train, whether it is already on the switch section or still approaching
  it. A train that is
  faster than the train ahead keeps its braking distance to the point where the
  train ahead would stop. It couples when its speed differs by less than the
  speed tolerance (`virtual_coupling_speed_tolerance_ms`, 0.278 m/s by default)
  from that of the train ahead and it is within the coupling distance
  (`virtual_coupling_distance_m`, 30 m by default) of the authority. The
  authority that a leader reports is its tail minus the authority margin,
  delayed by one step; with a safety margin other than **Fixed** the coupling
  distance counts from the end of the safety margin at the speed of the leader.
  A train couples only to a leader that it can follow: one that is in the
  network, does not stand at a service stop and has not reached its last stop
  (`Train::canFollowLeader`). The window shows **Virtually coupled**. On the
  `line` fixture the follower couples while both run with the leader at 54, 72
  and 90 km/h. With the leader at 108 km/h it does not couple while both run;
  with a coupling distance of 60 m it does
  (`characterization_virtual_coupling`).
  When the case lists services that couple (`virtual_coupling_services`,
  **Services that couple** in the group **Virtual coupling** of the dock
  **Signalling**), only a train of a listed service couples, and only to a train of
  a listed service. Any other pair in a level 4 area is separated as at level 3:
  the authority of the train ahead is a stop target and the train never enters
  following mode. The blocking times of the section are still those of level 4.
  Without a list every train can couple. The list holds service IDs, not
  operating codes, and covers every occurrence of a service. A change of the
  list applies to the next run, also when the case has not been saved; a run
  that is already going keeps its list (`vc-services-*`).
  `follow-level-4`: `F2` stops 50 m behind the tail of `F1`, which stands at
  8000 m.
- **Following mode.** Coupling requires a currently reported same-direction tail
  authority ahead of the train, before any virtual projection. A coupled train
  uses the selected live leader's speed plus one step of its acceleration as a
  proposal, so it holds the speed of the leader, not only its acceleration. After
  the first coupling step it can publish that proposal only within its own
  actual-start force bounds and the already approved non-braking position and
  speed envelope, strictly before the selected braking point. Native braking,
  full-braking fallback, terminal stops and service holds take precedence.
  Accepted following effort includes actual-start resistance.
  It stops following the leader (unintentional decoupling, the notice
  **Unintentional decoupling**) when it falls more than the coupling distance
  (30 m by default) behind the authority, and it couples again once the
  conditions hold. This happens while both trains start after a stop, for
  longer when the follower accelerates more slowly than the leader
  (`vc-weak-follower-level-4`). With **Time gap** and **Relative braking**, a
  coupled train that speeds up with its leader cuts traction and coasts until
  the gap is as long as the margin, instead of braking; as the leader slows down
  and the margin shrinks, the follower decouples unintentionally for a while
  (`vc-time-gap-level-4`, `vc-relative-braking-level-4`). With **Dynamic (risk
  factors)** the coupled train keeps the whole margin and speeds up more slowly
  than its leader until it has it.
  The `vc-*` characterization cases record every coupling notice as `vc_notice`
  lines.
- **Decoupling.** A coupled train decouples, with the notice **Decoupled**,
  when its leader stops to dwell at a service stop, reaches its last stop
  (also one where a measure or a breakdown ends its run), or leaves the
  network; when the leader reports no end of authority on the route of the
  train any more, as when their routes split; and when its own head is on a
  section of another level than 4 (`leaveFollowingModeWhenLeaderIsGone`). It
  then keeps the safety margin behind the leader as behind any train ahead, and
  may couple again once the leader has left its stop
  (`vc-service-dwell-level-4`, `vc-end-at-b-level-4`,
  `vc-breakdown-end-at-b-level-4`). A dispatching measure that holds the leader
  at its stop makes the dwell longer, and the follower couples again when the
  leader leaves (`vc-hold-connection-level-4`, `vc-dwell-control-level-4`). A
  follower that calls at a stop where its leader does not falls behind while it
  brakes, decouples unintentionally, and couples again once it has caught up
  (`vc-hold-follower-level-4`). A follower that ends its own run at a station is
  decoupled when it leaves the network (`vc-follower-ends-at-b-level-4`).
- **A follower with weaker brakes.** A follower that brakes weaker than its
  leader keeps its braking distance to the point where the leader would stop
  at every speed, also while it is not faster than the leader. With **Fixed**
  and **Time gap** it so keeps about the difference of the two braking
  distances on top of the margin and does not couple: at 72 km/h, a follower
  at 0.5 m/s² behind a leader at 0.75 m/s² stays about 180 m behind it with
  **Fixed** and about 200 m with a time gap of 1 s (`vc-weak-brake-fixed-level-4`,
  `vc-weak-brake-time-gap-level-4`). **Relative braking** holds that difference
  in the margin itself, so such a follower couples, about 210 m behind the
  leader at 72 km/h (`vc-relative-braking-level-4`). **Dynamic (risk factors)**
  counts the emergency braking of the leader and the position errors, up to 210 m
  on the blocks of 2 km of this line, so the same follower runs 420 to 530 m
  behind the leader (`vc-dynamic-margin-level-4`).
- **Blocking times.** Computed per infrastructure element, as at level 3
  (`ComputeBlockTime_ETCSLevel4_ForSection_MaxCapacity_Improved`).
  `follow-level-4` lists none.
- **Single-track restriction.** Has an effect, as at level 3
  (`single-track-level-4`, `single-track-follow-level-4`).
- **A leader that slows down.** A train treats a leader that is slowing down,
  or that is slower than itself, as a leader that stops, whether it is coupled
  or not. The end of authority moves to
  where the leader comes to a stand, estimated with the braking curve of the
  follower from the speed of the leader, and its target speed is 0. Where the
  leader would stop shorter because the track ahead of it rises, the follower
  takes the point where the leader's own full braking from its head ends
  (`Train::leaderBrakingRun`); for a leader with stronger brakes see
  A follower with weaker brakes above. The inverse
  curve's 2 mm terminal holdback is not part of the predicted travel. At zero
  leader speed the reported tail remains the target. `vc-downhill-hold-level-4`
  checks a follower that brakes down a fall towards a leader that stops on the
  rise after it.
  `same-entry-level-4` checks separation and service stops when a train
  approaches a leader that brakes for a platform, and `catch-up-level-4` and
  `breakdown-line-speed-level-4` a faster train that catches up.
- **Disruptions.** A coupled follower brakes with a leader that breaks down or
  stops at a failed signal or a track closure, stands the margin behind its tail
  and stays coupled; after the restart it decouples unintentionally for a few
  seconds and couples again. A leader whose speed a breakdown caps keeps its
  follower coupled at the capped speed, and so does a speed restriction. A
  coupled follower with the same next section enters a single-track stretch
  with its leader (`vc-breakdown-hold-level-4`, `vc-breakdown-slow-level-4`,
  `vc-signal-failure-level-4`, `vc-track-closure-level-4`,
  `vc-speed-restriction-level-4`, `vc-single-track-level-4`; the `-level-3`
  cases are the same runs at level 3, where the follower never couples).
- **Junctions.** A follower whose route parts from the leader's at a diverging
  switch stays coupled until the leader's tail has passed the switch and is then
  decoupled (`vc-split-level-4`). A train from a branch sees a train on the main
  line only once that train's tail has passed the merging switch, and may couple
  to it from then on (`vc-merge-level-4`). Trains on different branches never
  couple before the switch.
  At every level a train locks a merging switch only when it reaches the switch,
  at levels 3 and 4 when it is within the authority margin of it. The signal of
  a train on the other track then turns red also when that train can no longer
  stop, so two trains that come to the switch at the same time can run through
  each other. This happens to one pair of trains in `Milano_Brescia` and to three
  in `Copenhagen`.
  When both can still stop, they go one after the other. At levels 3 and 4 a
  train that stands leaves the switch to one that runs, and of two trains that
  stand before it the first in the order of the services goes first
  (`Train::claimedFront`). A train on the branch does not wait for one that stands
  beside it on the main track.
  Two trains that use different switches of one block section see each other on
  the track they share at levels 3 and 4. At levels 0, 1, 2 and 5 they do not:
  a train can run into the block section over the one switch while another train
  stands there over the other.
- **Borders.** A coupled train whose head passes from level 4 into level 3 is
  decoupled in the next step, and from then on keeps its braking distance to
  the leader's tail (`vc-border-4-3`). A train at level 0, 1, 2 or 5 reports no
  ends of authority, so a follower whose leader runs on into a section of such a
  level is decoupled as soon as it has to brake to stop at the start of that
  section (`Train::fixedBlockBorder`). It stops there while the leader occupies
  the block and runs on when the block is free (`vc-border-4-0-4`). A follower
  far enough behind finds the block free and runs on without stopping
  (`vc-border-4-0-4-free`).
- **Results.** **Train separation** shows the distance to the train ahead and the
  safety margin as at level 3
  ([Train separation](diagram-navigation.md#train-separation)). For a coupled
  train the two are of about the same size.

A saved stopped authority holds the actual previous position only while its
identity, direction, position and nonnegative distance below 4 m remain valid.
Removal or movement releases that hold to the normal actual-state successor,
not to another authority's position. Station, checkpoint and signal handling
also respect a newly selected authority's stationary braking step, including
when the previous saved hold has just been invalidated. From rest, a selected braking constraint
uses the existing full-braking fallback without restarting a station dwell
clock. Its force-limited motion on an unholdable descent is not a guarantee
that the new target can still be respected.

### Level 5 (`5 BACC track circuits`)

- **Separation.** Fixed blocks, like level 0, with one more block held free
  (`applyFixedBlockAspects`, `applyBlockSpeedForLevel`).
- **Codes behind an occupied section.** Code 0 on the occupied section. The
  section behind gets 751, state red_red and a signal speed limit of 0, so a
  train cannot move inside it. The next gets 75, state red and 11.111 m/s. The
  next gets 180 and the next 270. A train stops at the end of the block that is
  second behind the occupied one: in `follow-level-5`, `F2` stops at 4000 m,
  one block before the stop of level 0. Only the train order code reads the state
  red_red, and native cases do not use it; the hold comes from the limit of 0.
- **Differences from level 0.** One block more is held free; the chain is one
  code longer; and all level 5 sections are set to clear at the start of every
  step, where levels 0, 1 and 2 clear a section when a train leaves it.
- **Platform and route entry.** As in
  [Common behaviour](#common-behaviour).
- **Signal failure.** The chain is written behind the failed section. In
  `sf-forward-level-5`, `F1` stands at the platform at 8 km from 331 s to 1002 s.
  After its dwell (661 s in `follow-level-5`) it is held by the red state of that
  block, not by its timetable.
- **Blocking times.** None.
- **Single-track restriction.** Has an effect. In `single-track-level-5`, `R1`
  waits 129 s.
- **Window.** The head of the section behind the occupied one is red as well (code
  751), then yellow, green, green.

## Sections of different levels on one route

A route can cross sections of several levels. This is what the code does at the
border. The cases `border-*` pin it on the characterization line for a border at
8 km between levels 0 and 2, 2 and 0, 0 and 3, and 0 and 1. The cases
`border-0-2-near-fwd` and `border-0-1-near-fwd` have the border at 4 km, the
edge between `1-B0` and `2-B0`, so that the first section of the second level
is the third section of the route. On both sides of a border between level 0
and level 1 or 2, a section that a train occupies keeps code 0 and the section
before it shows 75, as inside one level. A level 0 section that shows 75 next to
a section of level 1 or 2 keeps its 11.111 m/s limit (`test_operationsbuilder`).
The cases `vc-border-4-3`, `vc-border-4-0-4`, `vc-border-4-0-4-free`,
`vc-border-4-0-4-stop-b` and `vc-services-*-border-3-4` have a border with
level 4. No case has a border with level 5, or between levels 1 and 2.

- Which sections a routine writes on:
  - Levels 0, 1, 2 and 5 test the level of the section they write. They write
    the chain behind an occupied section when the sections behind have their
    level, whatever the level of the occupied section. They set code 0 on the
    occupied section only when it has their level.
  - Levels 1 and 2 also write the chain onto a section without a level behind
    an occupied section of their level. The first section of a route is the
    exception: an occupied second section gives it code 75 only when the first
    section has the level of the routine.
  - Levels 3 and 4 write code 0 on an occupied section of their level and
    nothing else.
- A speed pass sets the end speed of the sections of its own level. It reads
  the code and signal speed limit of the next section whatever the level of the
  next section. The pass of levels 3 and 4 sets 0 only when the next section has
  code 0 and is not of level 3 or 4. This is the one place that compares
  neighbouring levels (`manageEtcs3TransitionsToOtherSignalling`).
- A section of level 3 or 4 has no aspect of its own. A train that stands at
  its end, before a section of another level with code 0, is held there as at
  a red signal, also after a dwell at a platform there, and runs on when that
  section is free (`standingTrainStep`). In `vc-border-4-0-4-stop-b`, `F2`
  stands at B, on the border, from 489 s to 721 s, well past its dwell of 60 s,
  while a breakdown holds `F1` in the block after it.
- An authority of level 3 or 4 is made only where its point lies in a section of
  level 3 or 4. The exception is a train whose tail is still before the start of
  its route, on a route that has at least one section of level 3 or 4: it gets
  an authority on the first section of the route whatever the level of that
  section (`ReportPositionToRBC`). A train of any level reads authorities on the sections that it looks at,
  its own and at least the eight after it, where the section has level 3 or 4, or
  where a signal failure or single-track restriction has made one.
- The entry rule is the rule of the level of the first section of the route.
- A release does not depend on the level.
- The blocking times of a section follow its own level.

## How an area gives sections their level

A signalling area is `id`, `start_km`, `end_km`, `level` and an optional `track`
(see the [scene schema](scene-schema.md)). The rule is in
`analyzeSignallingAreas` (`scene/SectionInventory.cpp`). The validator, the
builder (`simulation/builders/InfrastructureBuilder.cpp`) and the network view
before a run (`scene/TrackPreview.cpp`) all use it.

The editor sets areas on the tab **Signalling System** of the dock **Signalling**
([Signalling](editing-a-case.md#signalling)). Its list **Signalling system of the
network** shows a level when every area has that level and every section lies in
an area, and **Mixed** otherwise. Choosing a level there gives the whole network
that level: it changes the level of the one network-wide area when that area
covers every section, and otherwise replaces the areas by one network-wide area
`network` over every section, after asking when the case has areas. The network
view draws the [marks at the borders](#signals-on-the-network-view) of the new
levels with every edit, except while the selected scenario sets a level: it then
keeps the marks of that level.

- **Another level for a scenario.** A scenario with `signalling_level` runs the
  areas at that level instead (`sceneAsRunByScenario` in `scene/SceneModel.cpp`),
  and one with `safety_margin_kind` replaces the kind of safety margin. The run
  then goes on as if the case had these values
  ([Signalling of a scenario](scenarios.md#signalling-of-a-scenario)).
- **Which sections.** The unit is a runtime section from the section inventory
  (`buildSceneSectionInventory`). The blocks of a track follow each other from the
  first node of the track. The last block is cut at the last node, or extended
  to it when the blocks are too short. A switch section is made for each
  connection and each pair of blocks that hold its two nodes. It runs from the
  start of the block that holds the node with the lower `x_km` to the end of
  the block that holds the other node, and it has two tracks.
- **Containment.** A section belongs to an area only when the whole section lies
  inside the area: `section.start >= area.start - 1e-8` and
  `section.end <= area.end + 1e-8`, in kilometres. The edges are inclusive. A
  tolerance of 1e-8 km is 0.01 mm. The numbers are compared with the
  `x_km` chainage of the track of the section. For a switch section, the start
  is on its first track and the end on its second.
- **Network-wide and track-scoped areas.** An area without `track` is
  network-wide. It is compared with every section, whatever its track. An area
  with a `track` applies to the sections that have that track as their first or
  second track. A track-scoped area wins over network-wide areas: if any
  track-scoped area contains the section, its level is used and the network-wide
  level is dropped.
- **Chainage.** The numbers are not converted between tracks. In the
  `Assignment_Gvc_Gdg_Ut` case, track `B0` runs from 0 to 64 km and track `B1`
  from 100 to 164 km, so one network-wide area has to span 0 to 164 km or more
  to cover both, and it says nothing about the part from 64 to 100 km.
- **Conflict.** Two areas of the same kind (both network-wide, or both
  track-scoped for a track of the section) that contain the same section and
  have different levels conflict. Equal levels do not. A switch section has two
  tracks, so track-scoped areas of its two tracks with different levels conflict
  on it. A conflict is the error
  `scene.signalling_area.conflict`, reported once for each pair of areas, with
  the number of sections, the first of them and the labels of both levels. The
  builder reports `scene.native.signalling_area.conflict` and does not build.
  Two areas that overlap but contain no common section do not conflict.
- **A section that an edge cuts.** A section that crosses the edge of an area
  is not inside that area. If no other area contains the whole section, it has
  no level. This holds for the edge between two adjacent areas too: with areas
  0 to 2.5 km and 2.5 to 4 km, a section from 2 to 3 km has no level unless a
  third area contains it. Switch sections span two blocks, so an edge between
  two blocks can leave the switch section without a level while both blocks are
  covered. Validation warns with `scene.signalling_area.splits_section` when the
  cut section is on a route.
- **Areas with no section.** An area that contains no complete section changes
  nothing. Validation warns with `scene.signalling_area.empty`.
- **Routes used in reverse.** The level belongs to the section ID. A route in
  decreasing chainage is built from copies of the sections
  ([`Route::createRouteFromBlockIds`], `Section::reverseBlockSection`), which copy
  the level. The area range is not mirrored; the same area covers a section
  whichever way a route runs.
- **Sections on no route.** They get a level, but no train uses them. The
  missing-level warning does not name them.

Checks on the areas themselves, in `scene/SceneValidator.cpp`:

| Code | Severity | When |
| --- | --- | --- |
| `scene.signalling_area.range` | error | `start_km` or `end_km` is not finite, or `start_km` is not below `end_km` |
| `scene.signalling_area.level` | error | the level is not from 0 to 5; an area whose system is not chosen (stored as -99999999) has its own message |
| `scene.ref.unresolved` | error | the `track` does not exist |
| `scene.signalling_area.conflict` | error | see above |
| `scene.signalling_area.splits_section` | warning | an edge of the area lies inside a route section |
| `scene.signalling_area.empty` | warning | the area contains no complete section |
| `scene.signalling.level.missing` | warning | route sections have no level; the message names up to five sections and the tracks, and the suggested fix lists the stretches without a level when the case has areas |
| `scene.single_track.no_effect` | warning | a block of a single-track restriction has no level |

Tests: `tests/test_scenebuilder.cpp` (`routeSectionsCarrySectionLevels`,
`areaLevelsOfLineSections`, `trackScopedAreaOverridesOwnTrack`,
`reversedRouteKeepsSectionLevels` and `levelWarningAgreesWithBuild`),
`tests/test_scenevalidator.cpp`, `tests/test_scenebundle.cpp`,
`tests/test_trackpreview.cpp` (`levelsPreviewSignals`) and
`tests/test_runtimecanvas.cpp` (`bordersFollowTheLevelOfTheSectionAhead`).

## Signalling areas, block sections and capacity areas

Three things that are easy to confuse are all about stretches of track. They are
independent. Changing one does not change the others.

| | Signalling area | Physical block section | Scope of a capacity analysis |
| --- | --- | --- | --- |
| What it is | A range of chainage that gives sections a signalling level | A part of one track that a train occupies; the unit of the aspects | A route and a range of its blocks, by default all of them, with the trains the user checks, for one analysis |
| Where it is stored | `signalling.json`, `signalling_areas[]` | `infrastructure.json`, `blocks[]`: `id`, `track` and `length_km`; blocks follow each other along the track. Connections derive switch sections | Not stored in the case. There is no such object |
| Where it is computed | Builder, `buildInfrastructureAndSignallingFromScene` | `buildSceneSectionInventory`; the runtime sections are `infra.sections` of the run and the route copies | The capacity analysis dialog: route, stretch (From station and To station, or From block and To block), trains and period, with the blocking times of the run (`diagrams/CapacityScope`, `diagrams/CapacityAnalysis`) |
| What it decides | The level of every section that it contains | What a train occupies, and where an aspect is written | Which blocking times enter the analysis |
| Depends on | The sections | The tracks and blocks | The blocking times, which are computed only at levels 0, 2, 3 and 4 |

Areas are measured against block sections, never the other way round. A
block section has the level of the area that contains it, or none. The capacity
analysis uses a range of blocks of one route. Its scope does not follow the
signalling areas, and a signalling area does not follow the scope. A section
without a level or with level 1 or 5 has no blocking times, so the capacity
analysis has no data for it.

Older versions used one row of `TrackLines/AreasCaseStudy.txt` for both the
signalling level and the statistics of an area (the removed `NetworkArea`
class). No simulation code reads that file. The legacy export writes the
signalling areas of the case to it, one row per area, with the level of the
default scenario when it sets one, and removes stale or copied TXT rows when the
case has no areas. Original passthrough files stay untouched.

Every export also writes `TrackLines/EGTRAINSignallingAreas.json`, including
an empty assignment. This sidecar has integer `format_version: 1` and a
`signalling_areas` array with the native `id`, `start_km`, `end_km`, `level`
and optional `track` fields. IDs, array order, bounds and levels are preserved,
except that every area has the level of the default scenario when it sets one;
track scope uses the exported `B<n>` directory ID rather than the original
canonical track ID. Import resolves that directory scope to its reconstructed
numeric track ID. This legacy representation requires every candidate track
directory to have a unique integer number in canonical decimal spelling.
Leading-zero names such as `B07` are refused, even for unscoped tracks or an
empty assignment, because import would reconstruct `B7` while route references
can still name `B07`. A lowercase `b` prefix remains accepted by import when
its numeric suffix reconstructs correctly. Export checks both the canonical
mapping and actual output directories, including retained or passthrough data;
it does not renumber aliases or rewrite their references. Native area validation
applies. An unmappable track fails export rather than dropping an area.

The export destination must not overlap the source or legacy passthrough tree,
including resolved symlink aliases. Export rejects overlap before deleting
metadata or changing compatibility files. Export removes an old destination
sidecar before changing compatibility files and publishes a new one only after
compatibility generation and track reconstruction checks succeed. The sidecar
path is reserved from legacy passthrough copying, including case variants
recognised by import.

A valid sidecar is authoritative on import: editing `AreasCaseStudy.txt` does
not override it. A malformed sidecar, unsupported version or unresolved track
fails import without replacing an existing destination. Noncanonical or duplicate
track numbers also fail a sidecar-marked import before publication. Without a sidecar,
import still reports the historical TXT file and converts none of its rows.
This preserves canonical assignments exported by EGTRAIN without interpreting
ambiguous historical signalling/capacity rows or creating capacity areas.

The Capacity window uses a route and a range of its blocks as its scope, not
signalling areas; [How capacity is analysed](capacity-analysis.md)
describes the scope and the area calculation that older versions had.

Signals and track detection sections are a fourth thing. `signals[]` bind to a
section only to resolve signal failures. See the
[scene schema](scene-schema.md) and the
[migration matrix](v1-scene-migration-matrix.md).

## The bundled cases

| Case | Signalling areas | Runs with |
| --- | --- | --- |
| `Netherlands` | one network-wide area, 0 to 64 km, level 0 | `0 ATB fixed block` |
| `Assignment_Gvc_Gdg_Ut` | one network-wide area, 0 to 165 km, level 0 | `0 ATB fixed block` |
| `Copenhagen` | one network-wide area, 0 to 79 km, level 0 | `0 ATB fixed block` |
| `Milano_Brescia` | one network-wide area, 0 to 79 km, level 0 | `0 ATB fixed block` |
| `Paimpol` | one network-wide area, 0 to 38 km, level 0 | `0 ATB fixed block` |
| `Amsterdam_Hilversum_Student` | one network-wide area, 0 to 64 km, level 0 | `0 ATB fixed block` |
| `Paimpol_closure` | one network-wide area, 0 to 38 km, level 0 | `0 ATB fixed block` |
| `Waterloo_Surbiton` | one network-wide area, 0 to 21.5 km, level 2; three of its scenarios choose level 3 or 4 | `2 ETCS Level 2 fixed block`, `3 ETCS Level 3 moving block` or `4 Virtual coupling`, by scenario |

The case descriptions of `Paimpol`, `Paimpol_closure`, `Milano_Brescia` and
`Copenhagen` call their area a placeholder.

`Netherlands` and `Assignment_Gvc_Gdg_Ut` use level 0 (`0 ATB fixed block`) by
project decision, with no line and no year. Their descriptions say that the
level is a project decision, and so does the description of
`Amsterdam_Hilversum_Student`, which uses the Netherlands network.

`Copenhagen` also has four single-track restrictions, two at Hellerup, one at
Hoje Taastrup and one at Farum. With the area and without them an arriving and a
departing train stand head to head at each of these places until the end of the
run, with the trains behind them queued. The entries are set for the timetable
of the case.

## Known limits and open issues

Decided, not open:

- Historical cases without the canonical area sidecar report
  `TrackLines/AreasCaseStudy.txt` in the warning `scene.import.areas.skipped` and
  convert none of its rows. The case has no signalling area until the user adds
  one on the tab Signalling System of the dock Signalling. Canonical exports
  keep their assignment in the sidecar.

Other limits:

- `characterization_virtual_coupling` checks level 4 on the line fixture: a
  faster follower brakes to the speed of the leader, couples while both run (the
  leader at 43.2, 54, 72 and 90 km/h), follows it at its speed and keeps the
  margin behind it, also while the leader brakes for its last stop or both trains
  stop at B.
  A follower on a route that splits from the route of the leader leaves following
  mode once the tail of the leader has cleared the split and drives on. At level 3
  the follower never enters following mode. A leader at 108 km/h is not
  coupled to while it cruises (see Separation), unless the coupling distance is
  60 m. A follower whose service is not in the list of services that couple runs
  at level 4 exactly as at level 3.
- At level 4 every train treats a leader that slows down as a leader that stops,
  also one that only brakes for a speed restriction (`catch-up-level-4`,
  `breakdown-line-speed-level-4`).
- A train that cannot stop before a stop target passes it. The target then lies
  behind the train, so nothing holds it in front of the failed or occupied
  section that the target protected, and the train can end inside a section
  that another train occupies. The model does not hold the train that takes the
  section.
- A stub track has no rule of its own. Without a single-track restriction,
  trains of opposite directions on it pass through each other or, when they meet
  at a block edge, stand head to head until the end of the run. The restriction
  keeps them apart (`stub-*` cases). `Copenhagen` has restrictions at Hellerup,
  Hoje Taastrup and Farum, and they are set for its timetable.

## What is not established

The labels name what the model does. They are not claims that the model matches
the real system of the same name. Each of the following is not checked against a
source about a real system:

- whether level 0 matches any national system, and what the codes 270, 180, 75,
  751 and 0 and the limit of 11.111 m/s mean outside this program;
- whether the stop at the end of the block before an occupied block, with no
  overlap, matches a real rule;
- whether level 1 matches the system named in the comment of its table, and
  whether level 2 can be modelled as fixed block with the aspects of level 1;
- whether the default margin of 50 m, the release without delay, and the braking curve
  at every block end match a real system;
- whether level 3 matches a real moving block, and whether level 4 matches any
  real concept called virtual coupling; the default coupling distance of 30 m,
  speed tolerance of 0.278 m/s, margin of 50 m, time gap of 1 s and delay of
  0.5 s are values of the model, which a case can change in the group
  **Virtual coupling** of the dock **Signalling**, not values taken from a source.
  The defaults of the kind **Dynamic (risk factors)** are those of the article
  named under [level 3](#level-3-3-etcs-level-3-moving-block);
- whether level 5 matches a real system, and its double red block;
- whether the level 0 of `Netherlands` and `Assignment_Gvc_Gdg_Ut` matches the
  Dutch signalling. The project assigned it, with no line and no year, and the
  assignment is not checked against a source;
- what a real traffic controller allows at a failed signal. The model lets no
  train enter a failed section until the failure ends, except a train that can
  no longer stop before it when the failure starts.

Where the code does not settle a point, this page says so. Apart from the
stop target at a diverging switch that a train crosses (see Level 4), it does
not describe the fixed block routine for diverging switches
(`activateBlocksWithSwitchesDiv` and the routine next to it), and it
does not say what creates the infrastructure elements that levels 3 and 4 make
blocking times for; the characterization line has none.

[`Section::SignallingLevel`]: https://egtrain.samuelbruin.com/latest/api/class_section.html
[`DispatchController`]: https://egtrain.samuelbruin.com/latest/api/class_dispatch_controller.html
[`Train::Det_Section_Occupied_By_Train`]: https://egtrain.samuelbruin.com/latest/api/class_train.html
[`Route::createRouteFromBlockIds`]: https://egtrain.samuelbruin.com/latest/api/class_route.html
