# Single-track locking

A single-track restriction of a scene keeps trains of opposite directions out of
a stretch of track at the same time. The scene format is described in
[Single-track restrictions](../guides/scene-schema.md#single-track-restrictions).
This page describes how a run decides, step by step, which train may enter.

The code is in `simulation/Signalling.cpp` (`singleTrackZone`,
`occupySingleTrackForRoute`, `Apply_Single_Track_Authorities_Mixed_Signalling`),
`simulation/RollingStock.cpp` (`updateSingleTrackLocks`) and, for levels 3 and
4, `simulation/RollingStockOccupation.cpp` (`Train::reportedFront`). The state is in
`RunInfrastructure`: `singleTrackHeld`, `singleTrackReservations`,
`singleTrackClosures` and `singleTrackKeptOut`.

## Zones

`singleTrackZone` derives, once per run, where the zone of each restriction lies
on each route: its sections, the index of its first and last section, and its
intervals of route position. It also derives the way out of the zone between
every pair of routes of opposite directions, described [below](#ways-out), and
for each route the zone that the route passes next (`SingleTrackZone::next`).

Sections that share track count as one. A switch section shares track with the
plain block under it, which `Section::IDConnectedBS` records in one direction
only: the switch `@32-B0@-9.539000/@0-B4@-9.549000` lies over `@32-B0@`. The
zone of a restriction holds every such section in either direction, so a
restriction that ends on `31-B0`, next to the switch over `32-B0`, still takes
in `32-B0` and the switch, and a route that runs only over the switch passes the
zone too. The ways out compare sections in the same way.

## The lock in a step

`Occupy_Block_Sections_Of_Route` calls `updateSingleTrackLocks` after the trains
have moved. For each zone it decides the direction that holds it:

1. A train with a part inside the zone holds it for its direction. When trains of
   both directions are inside, the previous holder keeps priority.
2. Otherwise a reservation that a train already has decides.
3. Otherwise a new request decides. Of simultaneous requests on a free zone,
   the forward direction wins.

A train asks for the zone when its next movement could take away its last
chance to brake for the zone entry (`Train::needsSingleTrackReservation`). A
train that is due at its entry asks too. A granted request is kept until the
train has passed the zone, has ended its run, or has a changed route, destination
or entry. A train whose run ends at a stop, through a cancellation or a
breakdown, does not ask for a zone that begins at that stop or after it, and a
reservation of such a zone lapses (`Train::runEndRouteMetres`). While it stands
there it still holds a zone that it is in. The entry checks of a waiting train
do not count on such a train passing a point beyond its run end either.

Of the trains of one direction on one track before a zone, only the first asks
for it. A train whose way to the zone entry passes the head of another train of
its direction, which has the zone on its route and has not entered it yet,
cannot enter before that train. It does not ask, and a reservation that it had
lapses. It asks again once the train ahead is in the zone or has left its way.
The train ahead may dwell at a station in front of the zone, so that it does not
ask either; the follower then still does not take the zone from it.

Every route of the other direction then treats the sections of the zone as
occupied (`occupySingleTrackForRoute`) and, at levels 0 to 5, gets an end of
authority in front of the zone that only trains of its direction obey.

## Service stops

A train that stands at a service stop does not need the zone until it is ready
to leave. While its dwell is not over or its planned departure has not come
(`Train::dwellsAtServiceStop`), it does not ask for the zone and does not keep
a reservation. A train of the other direction can cross the zone during the
dwell. When the train is ready to leave it asks again. If the zone is held the
other way by then, it waits at the platform.

A train that brakes for a platform just before the zone can still reserve the
zone on the way in. It loses the reservation once it stands at the platform.

Other stops keep the reservation, for example a stop at a red signal right
before or inside the zone, or a breakdown. Such a train leaves as soon as the
cause is gone, so it still needs the zone. If it gave up its reservation, trains
that asked later could take its turn.

The trains of a rolling stock handover count as one train
(`singleTrackHeldOnlyByPredecessors`): a train formed at a station in a zone
takes the place of the trains that it is formed from, and the parts of a split
do not keep each other out. The trains of a join run in the same direction, so
they hold a zone together. The join approach, which lets a train close up to the
train that it joins, never overrides a single-track authority, a closed way out,
a zone held the other way or a reservation of the other direction: while one of
these lies between the two trains, the approach is not clear and the train waits
as any other.

## Ways out

A train that enters a zone has to leave it on the other side. The track right
after the zone is often the track where a train of the other direction waits for
the same zone, for example the main track of a station with a loop. If that
train stands there, the two trains meet head to head and neither can move.

### The way out of a zone

Take a zone, a route r and a route q of the other direction. The way out of the
zone for r toward q is the part of q just before the zone whose sections r uses
after it leaves the zone, or which belong to a further zone that r passes after
this one. `SingleTrackZone::waitBefore` gives, on q, the index of the first
section of that stretch. When r and q use different tracks right before the zone
on q, as at a station where they take different loop tracks, the stretch is
empty and `waitBefore` is the zone entry. `SingleTrackZone::exitUntil` gives,
on r, the last section after the zone that lies in the stretch.

### The rule

A train gets a new reservation of a zone only when no train of the other
direction blocks its way out, and when it has room after the zone (see
[Room after the zone](#room-after-the-zone)). A train of route q blocks the way
out of route r when:

- it stands on the way out, while it moves or waits at a stop;
- it runs toward the way out and can no longer stop in front of it; or
- it holds a reservation of a further zone that overlaps the way out.

The first two apply only to a train in the network. A train that waits to enter
the network does not block by its position: `Train::checkEntrance` keeps it out
while the way of its route is closed in front of its entry (see below). A train
that dwells at a service stop does not count as running toward the way
out. Neither does a train that will be stopped in front of the way out anyway,
because the way is closed in front of it (see below). Trains that stand on a way
out are taken first, then forward trains that run toward one, then reversed
trains. Of two trains that run toward each other's way out, the forward one
therefore gets the zone and the reversed one stops in front of the way out.

The rule applies to the first train into a free zone as well as to a follower
of the holder. Forward wins simultaneous requests only among the requests that
are not refused. If a forward train would enter toward the track where a
reversed train waits, the reversed train gets the zone.

### Where the trains wait

The way of a route is closed at the first section of a way out
(`RunInfrastructure::singleTrackClosures`):

- every train that holds a zone, inside it or by reservation, closes the way of
  each route of the other direction in front of its own way out;
- a train that has left a zone keeps that closure until its tail has passed its
  way out (`exitUntil`);
- a train that blocks the way out of a route closes the way of that route in
  front of its own way out, and that route also cannot enter the zone.

`occupySingleTrackForRoute` treats the first section of the closed stretch and
the first section of the zone as occupied for that route only, and
`Apply_Single_Track_Authorities_Mixed_Signalling` gives that route an end of
authority in front of both (`MovementAuthority::routeIndex`). Trains of other
routes of the same direction, such as the holder's own route, ignore it. When a
closure moves or lifts, `updateSingleTrackLocks` releases both sections, because
levels 0 to 2 rewrite only the aspects of released sections; otherwise the zone
entry would keep a stop aspect after the way is open. A train
that waits to enter the network does not start on a closed stretch
(`Train::checkEntrance`). At a fixed-block level the section in front of a closed
stretch shows a stop aspect, so a train due to enter there waits until the way
is open.

So a train held back waits in front of the stretch that the other train needs,
not on it. When that stretch reaches back to the start of its route, as on a
terminal platform that both directions use, the train does not enter the network
until the way is open. If a train already stands on such a stretch, it blocks
the other train, which then does not enter the zone.

### Cases

- Two zones with a short station between them: the way out of the first zone
  includes the second zone when the route passes it. A train does not enter the
  first zone while a train of the other direction that will need the track
  between them is in the second zone or has reserved it.
- A train of the other direction that still approaches its waiting place blocks
  only once it can no longer stop in front of the way out. Before that, the
  requesting train gets the zone, and its closure stops the other train in front
  of its way out.
- A through line without a loop: two trains of opposite directions in front of
  the zone each stand on the other's way out, so neither enters
  (`running-through-level-*` in the
  [characterization tests](../development/characterization-tests.md)).

## Levels 3 and 4

The lock and the ways out work the same at every level: the ends of authority
of `Apply_Single_Track_Authorities_Mixed_Signalling` hold a train in front of
the zone or of a closed way out, also in a moving-block area. A train there
stops at the end of authority, where a train at a fixed-block level stops at
the signal.

At levels 3 and 4 a train also reports its front to the other trains: its head
plus the safety margin (`endOfAuthorityMarginM`), and the switches that this
front reaches are locked for other trains (`ReportPositionToRBC`). A train that
waits at a zone entry would so report its front up to the margin inside the
zone. When the zone begins with a switch section whose switch lies within the
margin, as at the stations of Paimpol, the front locks that switch, and when
the front lies on a block that a switch section shares, a train on the switch
section meets it as an end of a train of the other direction. Either way the
train that holds the zone stops in the zone, in front of a train that cannot
enter it, and neither moves again.

So a train reports its front no further than an end of authority of a
single-track zone ahead of it (`Train::reportedFront`): its head plus the
margin, but at most up to just before that end of authority. A train that
waits at a zone entry, or in front of a closed way out, therefore claims
nothing in the zone or on the way out. The ends of authority are made before
the positions are reported in each step, so the front uses those of the same
step. Other ends of authority, such as those of a signal failure, do not limit
the front.

### Cases

- The junction of the line fixture with a first block of the branch of 70 m,
  so that the switch section ends 20 m after the switch: `F1` holds the
  restriction from `1-B0` to `4-B0` and calls at B in it, and `R2` starts at
  station E on the branch, 20 m before the switch section, and waits in front
  of it until `F1` has passed the switch and left the restriction
  (`single-track-junction-level-0`, `-3` and `-4` in the
  [characterization tests](../development/characterization-tests.md)).
- The first two runs of the eight Paimpol services with long dwells
  (`paimpolLongDwellsTwiceCrossOnSingleTrack`) at levels 3 and 4: all sixteen
  trains reach the end of their routes (`paimpolMovingBlockCrossesOnSingleTrack`
  in `tests/test_simulationrun.cpp`). Before, a train that waited at Guingamp on
  the second platform locked the switch in front of it, and the train that held
  the zone stood at that switch.
- Paimpol as committed, with its area at levels 0, 3 and 4: every train that
  reaches the end of its route at level 0 does so at levels 3 and 4
  (`characterization_virtual_coupling_paimpol`, which runs
  `tools/e2e/test_virtual_coupling_completion.py`).

## Room after the zone

The ways out keep a train of the other direction off the track after a zone.
Trains of the same direction need a second rule. A train that waits at a loop
for the next zone holds the loop track. If more trains of its direction enter
the zone behind it, the last of them stands in the zone and keeps it held for
its direction. Trains of the other direction then cannot leave the next zone
toward that loop, and the lines on both sides of the station lock up.

### The stretches after a zone

The stretch after a zone on a route is the track between the zone and the zone
that the route passes next (`SingleTrackZone::next`). A train is bound to wait
on that stretch when its route passes it, it does not hold the next zone, and it
is between the entry of the requested zone and the end of the stretch, or holds
the requested zone. A train holds a zone when a part of it is inside or when it
keeps a reservation. A train that dwells at a service stop keeps no
reservation.

The bound trains are queued on the stretch from the entry of the next zone, each
in front of the block under the tail of the train ahead, as fixed blocks hold
them. There is room for the requesting train when it fits behind them clear of
the zone. A stretch that no train is bound for has room: a train alone may still
wait inside the zone for the next one, which the ways out keep free of the other
direction.

When a train of the other direction runs out of the next zone onto part of the
stretch after it, waiting there would block that train, so the check goes on to
the stretch after the next zone, and so on. It stops at the first stretch that no
such train runs onto, or at the stretch in front of the first zone that begins
where the run of the requesting train ends or after it.

Both ends count by the run of a train, not by its route, because a route may run
on beyond the run on either side. A train runs out of a zone when the end of the
zone lies after its tail where its run starts (`Train::Start_Node_X`, which
gives the head, less the train length) and before the place where its run ends
(`Train::runEndRouteMetres`). A train that starts at a platform less than its
length past a zone has its tail in the zone and runs out of it. A train that
continues as another one in a pending rolling stock handover also runs out of
the zones that the run of the other one leaves, because the other one takes no
part in the lock before the handover, and so on through every pending handover
that follows. A train whose route starts before its run, such as a service whose
first stop lies in the middle of its route, does not run out of a zone that it
starts after. A train whose run ends before the next zone, as it ends for its
requests, does not wait for that zone, even when its route goes on through it.
Otherwise a train at a loop would wait for room after a zone beyond the end of
its run, or beyond a zone that the opposing train never leaves, and two trains
whose routes run beyond their runs could not cross there (#1637). It still needs
room on the stretch in front of that zone, behind the trains bound to wait
there. A run that ends inside a zone that the check reaches, the requested one
or a later one, still needs room on the stretch after that zone, as before
#1637. That is stricter than needed: the train may wait longer for the zone that
it asks for, but it never enters a zone that it cannot leave.

### The rule

A new request of a zone is refused when the requesting train has no room on one
of these stretches (`roomAfter` in `updateSingleTrackLocks`). Requests are
checked in order, and a train that a new request gave the zone earlier in the
step counts as bound. A train that keeps a reservation is never refused. The
refusal closes the route of the train in front of the first way out of the zone,
for a route of the other direction, that the train has not reached yet, or else
at the zone entry. A refused train does not count as running toward a way out
behind the zone. The closure is skipped while a train of the same route that
holds the zone stands between the refused train and the closed section, because
the closure would stop that train too and the refused one cannot pass it.

Because only the first train on a track asks, the trains of a direction get the
zone, and the room after it, in the order in which they reach it. A train that
holds the zone and has still to enter it is never behind a refused train on the
same track, so the closure for the refused train never stops it.

A train whose route does not pass the requested zone but joins the stretch after
it is bound for the stretch once its head is on it.

### Entering the network

A train that is due at its entry and would find no room after its first zone
does not enter the network (`RunInfrastructure::singleTrackKeptOut`,
`Train::checkEntrance`). Otherwise it would wait on its first platform, which at
a terminal is the way out of that zone for the trains that arrive there. Its
first zone is the one it starts in or reaches first; a train that starts at a
stop in the middle of its route may have passed earlier zones of the route.
Every train in the network whose route passes that zone and that has still to
reach it has the room first, then the waiting trains in the order in which they
are due, the order in which `Train::checkEntrance` lets them in. A train that is let in keeps the room while
it cannot enter yet, so a train due later does not overtake it. A train that is
kept out asks for no zone and keeps no reservation, so it does not hold a zone
that a train in the network needs.

### Planned track closures

An active `track_closure` incident also bounds the room after a zone. When a
closed section lies inside the zone, on the opposing way out after the zone, or
close enough after the zone that the requesting train (behind any bound trains
ahead of it) cannot clear the zone and opposing way out before the closed
section, `roomAfter` refuses the request. A train that already holds a
reservation before the zone entry and can still stay out (waiting to enter,
standing, or outside braking distance to the zone entry) drops its reservation
when a track closure blocks its crossing or exit, so it does not hold a
single-track zone it cannot leave while the track ahead is closed. A bound
train ahead counts toward that room when any closed section lies ahead of its
head on its own route, such as the switch section over a closed block where its
route leaves the main line, because it stops at the same place.

Only the closed sections before the end of a train's run count
(`Train::runEndRouteMetres`); a section that starts where the run ends, or
after it, lies past the run. So a train whose run ends before the closure, such
as a service of a timetable variant that ends at its last stop, or a train that
a timetable switch or a measure ends there, is not held at the zone for the
closure and does not count as queued before it. A train whose run ends inside
the closed section or past it is held.

At levels 3 and 4 no red aspect stands at a platform on a section boundary, so
when the end of authority before a closed section lies on the node of a stop,
the end of authority wins the tie with the stop target at the same braking
point (unless it asks for a higher speed) and still holds the train once its
stop ends.

### The invariant

A train enters a zone only when, for every stretch after it up to a place where
it blocks no train of the other direction, the trains of its direction that are
bound for that stretch leave it room there clear of the zones. No train holds a
zone that it cannot enter: a train behind another one on its way to the zone
does not ask for it, and a train kept out of the network keeps no reservation.
So every train in a zone can leave it, and every zone held by a direction is
released again.

### Cases

- The eight trains of Paimpol, twice each, with long dwells: trains of both
  directions wait at Pontrieaux, and trains that are due while the line ahead is
  full wait to enter. All sixteen reach the end of their routes
  (`paimpolLongDwellsTwiceCrossOnSingleTrack` in `tests/test_simulationrun.cpp`).
- The Paimpol restrictions one block shorter at each end: the zones still take
  in the blocks under the switch sections at their ends
  (`paimpolNarrowRestrictionsCrossOnSingleTrack`).
- A follower behind a train that dwells in front of a zone, a follower that asks
  in the same step as the train ahead, a holder that has passed the way out with
  a train behind it, and a train kept out of the network next to a train that
  has still to reach the zone, also when it starts at the entry of the second
  zone of its route (`singleTrackRoomOrder` in
  `tests/test_operationsbuilder.cpp`).
- A train whose run ends before the next zone, and a train of the other
  direction whose run starts after the zone that its route leaves: neither
  blocks the room after a zone, but the first still needs room on the stretch
  where its run ends, and the second leaves the zone when it starts with its
  tail in it. A train whose run ends at the end of a zone, but that continues
  there as a train that runs on, also after a chain of two handovers, leaves the
  zone (`singleTrackRoomWithinRun`).
  Two trains whose routes run beyond their runs cross at a loop while a third
  train stands in front of a later zone (characterization case
  `loop-cross-beyond-runs-level-0`).

## Limits

The rule keeps each train out of a zone until there is room for it, but it does
not plan ahead: when the room is short, trains cross in the order in which they
ask, not in the order of the timetable, and a timetable that sends more trains
than the line can hold waits longer than needed. A way out lasts as long as the
two routes share track, so where both directions use the same track through a
station, trains cross only at a station where they use different tracks.
Closures act on a whole route, so a refused train holds back the trains of its
route behind it too. A train counts as ahead of another only when its head is on
a section of the other train's route; a train on a section that only shares
track with it, such as a switch section over a plain block, does not count.

## Lock-up detection

When two or more trains wait for each other (for example on a stub terminal
without a single-track restriction at levels 0, 1 or 2, where an arriving train
enters the block or crossover in front of an occupied stub and blocks the
departing train inside it), the run does not change their behaviour but reports
the lock-up (`simulation/TrainLockup.h`, `simulation/TrainLockup.cpp`).

`runSimulationStep` calls `detectLockups` right after the signalling pass of
each step. The standing and final braking branches collect candidates while
computing movement; moving trains are not scanned again. Hold checks run after
passenger interaction and connection updates, so a connection released in that
step is included:

- **Waiting trains.** A train counts as waiting when it is in the network
  (`CanEnter` and not `OutOfSimulation`), has zero speed at the end of the step,
  has not reached the end of its route, is past its departure time, and is not
  held by its dwell, planned departure or a connection
  (`Train::dwellsAtServiceStop`), a split front part, a run end (cancellation,
  short turn, breakdown run end or pending handover), or a breakdown hold. When
  fewer than two trains wait and no lock-up is followed, `detectLockups` returns
  without building tables or scanning sections.
- **Wait-for relation.** Occupation tables are cached lazily per route using
  `RunInfrastructure::routeSectionNumbers`, mirroring
  `Det_Section_Occupied_By_Train` for connected sections and the base blocks of
  a diverging switch at fixed-block levels.
  - At fixed-block levels (0, 1, 2 and 5) and at a closed moving-block to
    fixed-block border, a waiting train waits for the waiting trains that hold
    the first section ahead on its route that it may not enter, also behind a
    double red at level 5. A crossover counts as held by the trains that hold
    the section after it, as `activateMixedSignallingSystem` treats it as
    occupied while that section is. Active `signal_failure` and `track_closure`
    incidents hold a train without a blocking train.
  - At moving-block levels (3 and 4), a waiting train held by a `TrainEnd` or
    `DivergingSwitchOccupied` movement authority waits for the train named in
    `MovementAuthority::TrainInfo.trainDescription`.
  - Not covered: waits that a single-track restriction causes (a
    `single_track:` authority, or a closed or held stretch beyond the section
    directly ahead), waits at the entrance of a protected station area for a
    train further inside it, a wait at level 5 for a train two blocks ahead
    behind a free block that a double red keeps clear, and the base blocks of a
    diverging switch at levels 3 and 4. Sections without a signalling level
    have no signalling of their own and only produce wait-for edges where an
    unset section sits directly behind an occupied level 1 or level 2 section.
    A hold without a section holder or a named train is left out; detection
    does not guess a blocker from proximity. A wait that is left out can hide a
    lock-up but never reports one that is not there.
- **Lock-ups.** Each strongly connected component of two or more waiting trains
  (Tarjan's algorithm on the wait-for relation) is a candidate. A component
  continues every candidate of the step before that shares a train with it: it
  keeps the earliest start step and takes the current trains. A candidate
  without a component in a step ends. A candidate that has lasted
  `kLockupThresholdSeconds` (300 s) of run time is appended once to
  `SimulationRun::lockups`, and only then is its text built: every train in the
  order of `SimulationRun::trains`, each with the section it waits for and the
  first train of the component that holds it. A reported lock-up ends only when
  one of its trains moves or leaves the network. Until then a component that
  shares a train with it is the same lock-up, also after a hold such as a
  breakdown took a train out of the wait-for relation for a while; a component
  that forms after one of its trains moved is a new lock-up.
- **Stub hint and consumers.** A lock-up sets `TrainLockup::stubHint` when any
  section that one of its trains waits for is a stub (the last section of one
  route and the first section of an opposing route) or lies directly in front of
  one on either route. All consumers read `SimulationRun::lockups`:
  `runSimulationPostprocessing` writes `Lockups.txt` in the run's output folder
  only when at least one lock-up occurred; `DispatchController` logs one
  `AppRun` warning line per lock-up; and `CompletedRunCapture` copies the list
  into `RunResults` so `RunResultsDock` shows a warning note above the table and
  marks the involved trains.
