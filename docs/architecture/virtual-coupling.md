# Virtual coupling

At signalling level 4 a train may run closer to the train ahead than its braking
distance: it couples virtually to that train and follows it at its speed. This
page describes how a run decides when a train couples and decouples, what a
coupled pair does in a disruption, and how coupling works at a diverging
switch. [Signalling levels](../guides/signalling-levels.md) describes the
levels for users.

The code is in `simulation/RollingStockOccupation.cpp`
(`Train::ReportPositionToRBC`), `simulation/Signalling.cpp` (`elaborateRbcMas`,
`elaborateMaOnBlockSectionsWithSwitchDiv`, `lockSwitchesOnAllConnectedSections`),
`simulation/RollingStockBraking.cpp` (`Train::closestEndOfAuthority`,
`Train::authorityTarget`, `opposingTrainHold`) and
`simulation/RollingStockTrajectory.cpp` (`Train::checkEntrance`,
`Train::updateVirtualCoupling`, `Train::leaveFollowingModeWhenLeaderIsGone`,
`Train::canFollowLeader`).
The ends of authority of a step are in `SimulationRun::etcsMa`.

## Ends of authority

At levels 3 and 4 every train reports in each step the position of its tail and
of its front, each with the safety margin (`end_of_authority_margin_m`, 50 m),
as ends of authority of the kind `TrainEnd` on the section where that end is.
Each end carries the speed, the acceleration, the section and the next section
of the train that reports it. A train reads the ends on its own section and the
eight after it (`closestEndOfAuthority`), and on until these sections cover its
next step, its braking distance and the margin (`Train::lastSectionAhead`), so
that it also brakes in time for a train that stands beyond eight short sections
(`checkShortBlocks` in `test_virtual_coupling`). It reads only the ends whose
section has the ID of a section of its own route.

The place of an end (`MovementAuthority::AbsPosEoA`) is a place in the scene, and
each train turns it into a place on its own route
(`Train::authorityRoutePosition`). The two differ on a route in the opposite
direction, and after a jump between two kilometre references, where a route moves
its sections, with their switches and infrastructure elements, onto the reference
before the jump (`Route::adjustRouteAcrossDiffRegions`, `Section::movedMetres`). In
`Netherlands`, `SPR_1` runs over such a jump and `SPR_4` comes onto the same track
without one (`trainsKeepApartWhereOneRouteHasAKilometreJump`).

A train on a section with a diverging switch reports its ends on that section
and on the plain block before or after the switch that it is on
(`elaborateMaOnBlockSectionsWithSwitchDiv`). An end on a plain block is also an
end on each diverging switch section that shares the point of the block where it
is (`elaborateRbcMas`): the part of the block before the switch for the first
block of the switch section, and the part after the switch for its second block.
Trains therefore see each other on the track they share, on the plain block, on
a switch section over it and on two different switch sections over one block
(`trainOnAnotherSwitchSectionIsSeen` in `test_splitjoin`). An end inside the
connection of a switch section lies on neither of its blocks and stays on that
section (`trainsWhoseWaysNeverMeetDoNotWait`). The copy of an end on another
switch section has `passedOn` set. A train whose range holds the section that
the end was reported for reads the end there and leaves the copy out. On the
copy, the next section of the train ahead does not match that of the follower,
which would brake for a train that it can follow
(`convoyStaysCoupledOverTwoSwitches`).

A train that crosses the node of a diverging switch also locks the switch on
every switch section that uses it (`lockSwitchesOnAllConnectedSections`), with
ends of the kind `DivergingSwitchOccupied` at both edges of the switch, from the
step its front with the margin reaches the node until its tail with the margin
has passed it. The lock lies at the switch on both blocks of the switch section
(`lockSwitchesWhileTrainTraverses`), in metres like every other end. It counts
for trains on other switch sections over these blocks as well, but not while the
train stands before its switch: such a train runs past the one that stands
without braking for it (`trainPassesOneThatStandsBeforeItsSwitch`). When both
leave at about the same time, the lock of the first that moves holds the other
(`trainsThatStartBeforeTheirSwitchesPassOneAfterTheOther`).

A train that moves locks every switch up to its front with the margin, as it may
not be able to stop any more. A train that follows another one closely keeps the
switch that way when the lock of the train ahead ends
(`trainThatFollowsCloselyKeepsTheSwitch`). A train that stands locks the
switches under it with the others, and those ahead of it in a second round
(`ReportAllTrainPositionsToRBC`), when the ends and the locks of all trains are
known. It then locks them only up to the place where it has to stop
(`Train::claimedFront`). That is the first end of authority of another train in
its way, the rear end itself of a train that stands nearer than the margin, or
the start of the track that it shares with a train of the other direction which
goes first. So a train at a platform leaves the switch to one that runs
(`trainAtAStationLeavesTheSwitchToOneThatRuns`), the rear part of a split leaves
it to the front part (`rearPartLeavesTheSwitchToTheFrontPart`), and of two
trains that stand before one switch, the first in the order of the services goes
first. Without this rule each of the two could hold the switch for the other to
the end of the run (`trainsThatReachASwitchTogetherGoOneAfterTheOther`,
`trainsThatLeaveBesideNeighbouringSwitchesGoOneAfterTheOther`). The front end
that a train reports is the same whether it stands or moves.

A train on a switch section locks the other switches on its two blocks in the
same way, so that a train that comes over one of them can still stop before it
(`trainsThatReachASwitchTogetherGoOneAfterTheOther`). Such a lock can also reach
a train too late, while it brakes for the rear end of a train ahead beyond that
switch. It then runs into the switch, but still keeps the margin to the train
ahead (`trainsBeforeASwitchPassOneAfterTheOther`).

An end or a lock on the main track before a merge does not count for a train that
comes over the connection, because its way reaches that track only beyond it
(`liesBesideWay`). A train at a platform on the branch therefore does not wait for
one that stands beside it (`trainDoesNotWaitForOneBesideItsWay`). The front end of
a train in the same direction does count, since that train can still come onto the
way, and so does the end behind a train whose rear has passed the merge
(`trainThatPassesTheMergeIsAhead`).

A train longer than a block section can cover it from end to end. It has no end to
report on that section, but it locks the switches there
(`longTrainKeepsTheSwitchUnderIt`).

A train on a route in the direction of the section used to lock its blocks a few
metres from their start instead, because the switch position was used in
kilometres there. In the Genoa metro scene at level 4 such a lock held a train
at the start of its route for the rest of the run.

## Safety margin

The margin that a train keeps behind the tail of a train ahead in the same
direction can grow with speed (`safety_margin_kind` in `simulation_settings`).
With the minimum `end_of_authority_margin_m` as min, the speed of the follower
vF and that of the train ahead vL (m/s), the margin m is:

- `fixed` (the default): m = min.
- `time_gap`: m = min + vF * `safety_margin_time_gap_seconds` (1 s by default).
- `relative_braking`: m = min + max(0, dF(vF) - dL(vL)) + vF *
  `safety_margin_delay_seconds` (0.5 s by default), where d(v) = v² / (2 b) and
  b is the service braking deceleration of that train (`max_deceleration_ms2` of
  its rolling stock, lowered by the mass of the passengers on board unless its
  brakes adapt to the load, `Train::max_train_decelaration`).
- `dynamic`: m = min plus a part for each risk factor of the two trains, with
  rules of its own, described under [Dynamic safety margin](#dynamic-safety-margin).
  The rest of this section is about the other three.

`SafetyMarginRule::marginM` holds the formulas. A train still reports its ends
with the minimum, and the follower moves the tail end of the train ahead back by
the rest of the margin (`Train::extraSafetyMargin`), so the fixed kind runs as
before. The follower does this where it reads the tail as a target
(`authorityTarget`) and where it measures its distance to the leader for
coupling and decoupling (`currentFollowingAuthority`), so the coupling distance
and the speed tolerance count from the end of the current margin. The front end,
the ends of trains of the other direction (`opposingTrainHold`,
`entryMeetsOpposingTrain`) and single-track sections keep the minimum.

The margin only ever keeps a follower further back than the minimum. Its
braking part, min + max(0, dF - dL), compares the braking distances at no more
than vL: a faster follower already brakes down to vL, or to a stop, on its
braking curve. This runtime gap check and the track-aware braking curve work
together; the full nominal dF(vF) formula is not a separate geometric gap
invariant while a faster follower catches up. The time gap or the delay runs at
vF. A coupled train takes that part at the larger of its own speed and vL, so
that its small speed steps do not move the end back and forth; a train that is
not coupled, or that has lost its coupling, takes its own speed. A follower
couples where the margin at vL ends.

At level 4 an accelerating train first bounds its candidate speed so that the
enlarged margin does not exceed its current head-to-tail gap
(`marginSafeSpeedLimit`, using `SafetyMarginRule::maxFollowerSpeedMs`). This
matters while the follower is slower than the leader: its margin can grow
faster than their gap even though its stopping point is still short of the
leader's. The authority search still takes the margin at the speed at the start
of the step. The candidate check (`overrunsTrainAhead`) and the braking planner
(`planBraking`) shift that target by the change in margin at the candidate
speed (`planMarginShift`). The planner solves for a force-bounded first speed
whose braking run ends at that shifted target. This lets the train reduce
traction before an increase in speed puts it inside its margin. It replans on
the next step when that shift changes the target, rather than reusing a curve
for the old margin. Unprojected relative-braking targets apply the same check
to both the braking and delay parts. With the fixed margin and at levels other
than 4 neither the speed bound nor the shift applies.

Because the margin shrinks while the follower slows down, such a plan brakes
less than full braking, and it can use up the track that the follower needs for
its own stop. `europeanVitalComputerWithListsImproved` therefore also keeps the
nearest place ahead where the train has to stop anyway and still can with full
braking from the start of the step (`ownStop`): a stop or signal of its own, a
failed signal, a held track or an occupied switch. While the train brakes for
another target, the end behind the train ahead counts too. Where the first step
of a plan leaves too little track for full braking to that place
(`Train::overrunsOwnStop`), `brakingStep` brakes for that place instead. A
follower whose margin ends past its platform then stands at the platform and not
at the end of the margin (`checkGrowingMarginKeepsOwnStop` in
`test_virtual_coupling`). The rule holds at every level, also for a plan for a
speed limit just before a stop, for a step in which the train speeds up or holds
its speed, and for the `FollowLeader` step of a coupled train.

The lower speed limits ahead (`lowerLimits`) are kept in the same way. A step
that uses up the track that full braking to one of them needs
(`Train::givesUpLimit`) gives way to full braking. A plan chooses its first step
between full braking and full traction, so that step can also ask for more speed
than the track under the train allows. The train then takes the step at the
limit and makes a new plan in the next one.

When the end of the margin is not ahead of the head of the follower but the
tail authority is, the follower brakes towards that authority
(`AuthorityTarget::insideMargin`) no later than now, or earlier where its
braking curve asks for it, as for any end of authority: the authority is never
dropped, and another target further on cannot take its place. The exception is
a coupled train at level 4 whose leader runs and does not brake. When a coupled
pair speeds up, the margin grows faster than the follower falls back. That
train keeps only the braking part of the margin as its target while that part
is ahead of its head, cuts traction and coasts for the rest (the `FollowLeader`
step), and takes traction again once the gap plus the distance that it still
loses while speeding up to vL is as long as the margin. Where coasting does not
slow it, downhill, it brakes gently (a tenth of its service deceleration) while
it is not slower than the leader. A leader that brakes or stands makes the whole
margin a braking target again. Any other train at level 4 with a time gap or the
relative braking margin brakes towards the end of the braking part of the margin
while that is ahead of its head, shifted by the rest of the margin at the
candidate speed (`planMarginShift`); where no braking run reaches that end, it
brakes fully.

At level 4 a train that is faster than its leader, or whose leader brakes,
brakes towards the point where the leader would stop. That point is where the
margin ends plus the braking distance of the follower from vL. With the relative
braking margin the projection starts where the margin at vL ends, so that it
lies the leader's braking distance dL(vL) beyond the end with the minimum
margin, less the time gap or the delay, also when the follower is slower than
the leader. The leader's stop point is fixed while the follower speeds up, but
the end of the margin moves back. With either of these margins a slower follower
keeps the leader's stop point as a target too, so that it does not drop the
target each time its candidate speed falls below vL and alternate between full
traction and braking near vL. The relative-braking projection keeps its braking
part at vL, which leaves dL(vL) beyond the minimum-margin authority; only its
delay part changes with the candidate speed. With the time gap the projection
starts at the end of the margin, so it never lies further than with the fixed
margin.

The checks of `test_virtual_coupling` (`checkGrowingMargin`,
`checkGrowingMarginKeepsMinimum` and `checkGrowingMarginApproach`) and the cases
`vc-time-gap-level-3`, `vc-time-gap-level-4` and `vc-relative-braking-level-4`
cover this, with leaders that stop for a breakdown or a dwell at levels 3 and 4
and followers that do not couple. `safetyMarginKeepsTheTailTarget` in
`test_operationsbuilder` checks the targets directly.

The projection uses the braking curve of the follower from vL. A leader that
brakes harder than the follower (`max_train_decelaration`) stops shorter than
that. With the fixed margin and the time gap the follower then takes the
shortest of three distances: its own curve, the leader's own braking curve
from vL run back from the same point (`Train::uncachedBrakDistBlock` of the
leader), and the run of the leader's full braking from the leader's head
forward over the track ahead (`Train::predictBraking` of the leader). The last
one counts where the track ahead of the leader rises more than the track behind
it, so that the leader stops shorter there. When the run leaves the follower's
route, the other two remain. Such a follower keeps its braking distance to that
point at every speed, also while it is not faster than the leader, as behind a
leader at the same speed limit or when both start together after a stop: the
leader can brake at any moment, and the follower would then run into it.

A follower that brakes at least as hard as the leader keeps the projection of
its own curve, bounded only by the run of the leader's braking from its head
where the track ahead rises more (see [Gradients](#gradients)). The relative braking
margin already holds dF(vL) - dL(vL) in the margin, so its projection is not
changed. A follower at 0.5 m/s² behind a leader at 0.75 m/s² therefore keeps
about the difference of the braking distances at speed under every margin kind.
Under the fixed margin and the time gap it does not come within the coupling
distance and does not couple (`vc-weak-brake-fixed-level-4`,
`vc-weak-brake-time-gap-level-4`, `checkWeakerFollower`). Before, it projected
the leader's stop with its own braking, followed 50 m behind, and ran into the
leader when the leader braked for its last stop. A follower with the leader's
speed limit, which starts with the leader after a hold, ran into it in the same
way.

A coupled train copies the braking of its leader, so when the leader slows down
it keeps the gap of the higher speed while the margin shrinks. It then loses
its coupling for a while and closes up again: `vc-time-gap-level-4` decouples
from 426 s to 459 s and `vc-relative-braking-level-4` from 421 s to 489 s.

## Dynamic safety margin

The kind `dynamic` follows section 3.2 of E. Quaglietta, P. Spartalis, M. Wang,
R. M. P. Goverde and P. van Koningsbruggen (2022), Modelling and analysis of
Virtual Coupling with dynamic safety margin considering risk factors in railway
operations, Journal of Rail Transport Planning & Management 22, 100313,
<https://doi.org/10.1016/j.jrtpm.2022.100313>. The margin is the sum of five
parts, with F for the follower and L for the train ahead:

| Part | Size | Risk factor |
| --- | --- | --- |
| Position | (o + s * xF + g) + (o + s * xL + g) | the errors in the positions of both trains, x metres after their last signal |
| Communication | max(0, tc * vF - tc * vL) | the time tc that a message of the train ahead takes |
| Control | max(0, kF * vF - kL * vL) | the time k that each train takes to act on a message |
| Emergency braking | max(0, vF² / (2 bF) - dL), where dL is the smaller of vL² / (2 bL) and vL² / (2 bF) | the train ahead brakes with its emergency deceleration bL, and the follower with its service deceleration bF |
| Constant | min | everything else, such as the weather; also between two standing trains |

The parameters are settings of the case, and the defaults are the values of the
paper:

- o, the odometer error at a signal, is `safety_margin_odometer_error_m`, 5 m.
- s, the share of the distance x that adds to it, is
  `safety_margin_odometer_error_share`, 0.05. x is the distance from the start
  of the block section that holds the head of the train, on its own route, to
  its head.
- g, the error of satellite positioning, is `safety_margin_gnss_error_m`, 0 m.
- tc is `safety_margin_communication_delay_seconds`, 1 s.
- k is `control_delay_seconds` of the train unit, or else
  `safety_margin_control_delay_seconds`, 1 s.
- bL is `emergency_deceleration_ms2` of the train unit, or else 1.2 m/s², or the
  service deceleration of the unit when that is higher.

The braking distance dL of the train ahead counts for no more than the follower
would need from the same speed (`countedLeaderBrakingM`). A train ahead with
weaker brakes than the follower runs on for longer, so the two are nearest while
both still brake, at the moment when their speeds are equal, and not where they
stand. With its whole braking distance the follower could run into it there. For
two trains at the same speed this limit is exact. While the follower is faster it
keeps more distance than it needs, because it approaches as if the train ahead
had the brakes of the follower.

A composition takes the lowest emergency deceleration and the longest control
delay of its units. At level 3, and at level 4 for two trains that may not
couple, the communication and the emergency braking part are 0, as in the paper:
the follower then keeps its whole braking distance to the tail besides the
margin.

`SafetyMarginRule::dynamicParts` holds the formulas, and
`Train::safetyMarginParts` gives the parts that applied between two trains at a
step. The coupling window of the simulation and the checks of the tests use it.
Whether the follower counts on the braking of the train ahead is decided in one
place (`countsOnLeaderBraking`), from the level of the section of its own route on
which the tail was reported. Where a branch has another level than the main
line, that level differs from the one on the route of the train ahead. For the
other kinds `safetyMarginParts` gives only the minimum margin.

### What the follower knows

A follower computes a step from what the trains reported at the end of the step
before (`SimulationRun::etcsMa`; `etcsMaStep` is that step). At level 4 it works
with what the train ahead sent tc ago, in whole steps, rounded up and at least
one (`SafetyMarginRule::communicationSteps`). With the default of 1 s that is
the report itself. With a longer delay the follower takes the speed and the
acceleration from an earlier step of the train ahead, and moves the reported
tail back by what that train has run since (`Train::KnownLeader`). Position and
speed so always belong to one step. A new position with an older, higher speed
would put the point where the train ahead can stop too far ahead. At level 3
there is no such delay.

At a steady speed the follower is therefore further back than the sum of the
parts, by what the train ahead runs in tc: 27 m at 96 km/h with the default. The
other kinds have the same lag of one step.

### Speed limit and stop target

At level 4 the follower takes in each step no more than the highest speed at
which it still has the margin at the end of that step
(`Train::marginSafeSpeedLimit`, `SafetyMarginRule::maxDynamicSpeedMs`). The
position part grows while the speed stays the same, so this limit also slows a
train down, with no more than its service brakes.

At levels 3 and 4 the tail of the train ahead gives a stop target
(`Train::authorityTarget`, `dynamicMarginTarget`): the first place on the route
where the head plus the error of its position reaches the point where the train
ahead stops, less the error of that train's position, the communication part,
the control part and the minimum. At level 4 the train ahead stops at the end of
an emergency braking from its head over the track ahead of it, but no further on
than the follower would from the speed of that train. At level 3 it counts as
standing at its tail. The braking curve to the target takes the gradient of every
arc, which the formula leaves out. The planner counts the communication and the
control part at the first speed of its plan (`planMarginShift`).

At level 3 this target slows the follower down. The error of the follower starts
again at a signal, so just before one the target jumps over the signal once the
follower is slow enough. There the speed limit keeps the follower from speeding
up beyond the speed at which it still has the margin.

The error of each train counts at its largest on the way to its stop
(`positionErrorOver`, `largestPositionError`), which is just before a signal that
it still passes: two trains that brake alike from the same speed are as near to
each other there as where they stand. Behind a standing train a follower stops at
the minimum plus the two errors. A train that stands with at most 0.1 m to spare,
or closer, stays where it is (`AuthorityTarget::insideMargin`) and starts when the
train ahead has moved on.

A coupled follower keeps to the same two rules, with the whole margin as a
target. The other kinds let it coast back for the time gap or the delay
(`FollowLeader`). Here the speed limit already brings it to the speed of its
leader without hard braking, and it would otherwise be inside the margin for
most of each block section, as the position part keeps growing.

### Position errors between signals

The position part is a sawtooth. Between two signals it grows by 5 % of what
each of the two trains runs, so by up to a tenth of the speed per second, and
where a train passes a signal it drops by 5 % of the length of the section
behind it: 75 m for 1500 m. A follower that uses that room speeds up into it and
then has to brake, because the errors take it again.

Behind a running train a follower therefore goes no faster than the highest of
three speeds: that of coasting, that of the train ahead, and the one at which it
would still have the margin if both errors were as large as they get before the
next signals (`dynamicSpeedLimit`). Behind a standing train this does not apply,
and the follower closes up to the margin.

The table gives the energy use of three followers behind a leader at a constant
speed, compared with the same run with the fixed margin, and the hardest braking
between two periods of traction within 60 s as a share of the service
deceleration. The line is 40 km long with blocks of 500 to 1500 m, and the
leader runs at 50, 65 or 80 km/h or at the speed limit of 96 km/h:

| Line | Energy without this rule | Energy with it | Hardest braking with it |
| --- | --- | --- | --- |
| Level 3, flat | -1 to +76 % | -2 to +1 % | 0.13 |
| Level 4, flat | -1 to +86 % | -5 to +2 % | 0.25 |
| Level 3, gradients up to 1.5 % | 0 to +51 % | 0 to +14 % | 0.57 |
| Level 4, gradients up to 1.5 % | -17 to +27 % | -28 to +3 % | 0.45 |

On gradients at level 3 the followers use up to 14 % more than with the fixed
margin, which lets them gain speed on every fall: behind a leader at 50 km/h they
then run at 39 to 62 km/h and brake with up to 1.3 times the service
deceleration. With the dynamic margin they run at 44 to 58 km/h. Letting a
coasting train gain speed on a fall there too would save up to 3 % of energy and
raise the hardest braking from 0.57 to 0.79.

### Coupling

A follower couples and decouples at the coupling distance from the place where
its head would be with the margin at no less than the speed of its leader
(`Train::dynamicMarginEnd`). Because it leaves the room behind a signal unused,
it runs between the margin with the errors of now and the margin with the errors
at the next signals. Of these places the nearest to its head counts, and in
following mode the errors are the largest so far (`coupledPositionErrorM`).
Otherwise a pair would decouple unintentionally behind each long section.

Being coupled changes how a follower runs only where the routes split: a coupled
follower counts on the braking of its leader until the tail has cleared the
switch, and one that is not coupled keeps its whole braking distance to the tail
there. A leader that runs on into a fixed-block section makes the signal of
that section the stop target when that lies nearer, as with the other kinds
([Areas of other levels](#areas-of-other-levels)).

### Results on a line of 20 km

Four trains with the data of the paper (BR 455, BR 450, BR 220 and BR 450)
leave 50 s apart on a line of 20 km with blocks of 500 to 1500 m and a speed
limit of 96 km/h. The first one runs at no more than 65 km/h over its first
4.7 km. The distance is that from the head of the first to the head of the
fourth train once they run as a convoy:

| Line | Level 3, dynamic | Level 4, dynamic | Level 4, fixed |
| --- | --- | --- | --- |
| Flat | 2091 m | 1410 m | 689 m |
| Gradients up to 1.5 % | 2441 m | 1658 m | 1288 m |
| The paper, Waterloo to Surbiton | 2515 m | 1671 m | 1044 m |

At level 4 no follower was more than 0.01 m inside the margin at the end of a
step. Behind a leader at a constant 65 km/h a control delay of the follower of
6 s instead of 1 s adds 5.0 s to its headway, and a communication delay of 3 s
instead of 1 s adds 2.0 s. The paper reports 6 s and 4 s.

### What holds while both trains brake

No follower comes closer to the tail ahead than the minimum margin, but for the
rule for a standing train at the end of this section, and two trains that stand
keep the whole margin. While both trains brake, a follower can be inside the whole
margin for some seconds, although it then brakes with its full service brakes.
There are two reasons:

- The parts for the two delays are 0 at equal speeds. They appear once the train
  ahead slows down more than the follower, as 2 s times the difference in speed
  with the defaults. The formula v² / (2 b) is also up to v / 2 longer than the
  braking distance in a run, which goes in steps of 1 s.
- The formula takes the braking distances of a level track. Where the track falls
  under the follower and rises under the train ahead, the follower needs more and
  the train ahead less than that. The stop target counts the real braking of both
  trains, so the follower still stops at the minimum plus the two errors.

In runs of two or three trains on level track with the default settings, with
service decelerations of 0.3 to 1.5 m/s² and a first train that slows down or
stops at random moments, the whole margin was short by up to 38 m at level 4
(24 000 runs) and never at level 3 (4500 runs). In 1116 runs at levels 3 and 4
with a leader held at different moments near a change of gradient the largest
shortfall was 17 m at 1 %, 90 m at 2 % and 303 m at 4 %, each time at level 4 with
a follower that brakes at 0.5 m/s².

The minimum plus the position errors of the moment also holds while both trains
brake, except behind a train that has just sped up. The follower is then still a
little slower, and when both brake the errors at first grow faster than the gap
opens. In 3744 runs made for this case 12 were short of it, by at most 4 m.

A train that stands within 4 m of the end of an arc is put at that end when it
starts again (`Train::standingTrainStep`), also when its margin ends before that.
This can cost up to 4 m of the minimum margin, with the time gap too. The dynamic
margin makes up for it at a signal, where the odometer error starts again, unless
the share of the distance in that error is 0.

### Differences from the paper

- The odometer error grows from the last signal, the start of a block section,
  where the paper takes the last balise.
- The paper counts the whole emergency braking distance of the train ahead. Here
  it counts for no more than the follower needs from the same speed. The two
  differ only where the service brakes of the follower are stronger than the
  emergency brakes of the train ahead. No bundled case has such a pair.
- The paper lets a train at level 4 run with the margin of level 3 until it
  couples (its state ETCS Level 3 running). Here a train at level 4 keeps the
  margin of level 4 from the start, coupled or not. Only two trains that may not
  couple keep that of level 3.
- The age of the data is a whole number of steps of 1 s. A communication delay
  below 1 s makes the communication part smaller but not the data newer.
- The rule for the position errors between signals is not in the paper.

### Tests

`test_safetymargin` checks the formulas with values worked out by hand, and
`dynamicMarginOfAPair` in `test_operationsbuilder` the parts, the age of the
data, the stop target and the speed limit of one pair, with a split, a standing
leader, a leader with weaker brakes, a pair that may not couple, a border to a
fixed-block level and a leader whose own route has another level.
`checkDynamicMargin`, `checkDynamicMarginOnGradients` and
`checkDynamicMarginParameters` in `test_virtual_coupling` run pairs behind
leaders that slow down, stop, dwell or brake hard.
`checkDynamicMarginWhileBothBrake` there holds a leader whose emergency brakes are
no stronger than its service brakes, before followers with the same and with
stronger brakes, and checks the minimum plus the two position errors in every
step. The cases
`vc-dynamic-margin-level-3`, `vc-dynamic-margin-level-4` and
`vc-dynamic-convoy-level-4` have expected files, and
`characterization_dynamic_margin` runs every other case with a section at level 3
or 4 with this margin in place of its own.

## Gradients

At levels 3 and 4 a follower that brakes down a steep gradient towards a train
ahead that stops on the rise after it used to run into that train, also with
equal brakes (#1579). Level 0 was not affected. There were four causes, all in
`simulation/RollingStockBraking.cpp`:

- `Train::uncachedBrakDistBlock` searches the braking point between two states
  of the braking curve that it runs back from the target. Each braking step
  takes the gradient of the arc where it starts, so where the gradient changes
  a run that starts earlier or slower can end metres further on than one that
  starts later or faster. The search took that for a failure and returned -1,
  and `europeanVitalComputerWithListsImproved` drops a target without a
  braking point: the follower ran on under traction. The search now moves a
  step further back when full braking from the earlier state meets the target
  speed only beyond the target, also by leaving the route there, as for a stop
  at the end of the route, and takes the later state when its run already
  ends short of it. For a lower target speed the exact search with a last
  step at that speed runs first; where it finds nothing the same search on
  full braking gives the point. A cutoff (the braking point of another target)
  only cuts the search short at a state from which full braking meets the
  target. On even track none of this happens, so the result there is
  unchanged. Station stops and speed restrictions at level 0 use the same
  search. In the Netherlands scene a train used to enter one restriction, where
  the exact search found no point, 2.3 m/s too fast; it now brakes for it
  about 2 s earlier, and route conflicts after that move 12 of its 40 trains
  by up to 265 s.
- The point where a train ahead would stop was the end of the follower's
  braking curve from vL, run back over the track behind the end of authority.
  The train ahead brakes on the track ahead of its head. Where that rises more
  than the track behind, it stops tens of metres shorter. `authorityTarget` now
  also runs the full braking of the train ahead from its head on its own route
  (`Train::leaderBrakingRun`), so also where its head has turned off the route
  of the follower, and takes the end of that run, less the minimum margin and
  the time gap or the delay, where it is more than 2 mm earlier. The run is
  moved onto the route of the follower by the offset of the section of the
  tail between the two routes. On even track the two differ only by rounding,
  so runs there do not change. A train ahead with other resistances than the
  follower can stop more than 2 mm shorter on even track too; the follower
  then keeps its distance to where it really stops, which is the more cautious
  of the two. Where the train ahead stops shorter like this, the follower keeps
  its braking distance to that point at every speed, also while it is not
  faster than a train ahead that does not brake: at the same speed it would
  otherwise come inside the margin when the train ahead brakes (#1581).
- A tail within the margin of the start of its section is reported at that
  start (`ReportPositionToRBC`), up to the margin ahead of where it is. For a
  tail reported there, `authorityTarget` and the following mode
  (`Train::currentFollowingAuthority`) take the tail where the front authority
  of that train on its own route shows it, less twice the margin and its
  length (`Train::unsnappedTail`), kept between the margin behind the start
  and the start, for every train ahead in the same direction (#1581). A copy of
  the tail on a diverging switch section that shares the block is resolved
  through the block it was reported for. Before,
  only a train ahead that braked had its head taken from its front, so a
  follower stopped up to 50 m inside the margin of a train ahead that stood
  just past a section start, and a coupled follower decoupled and coupled
  again each time the tail of its leader passed one. A train reports no front
  where that place lies beyond the end of its route or on a fixed-block section.
  Its head at the last reported step then shows where its tail is
  (`checkTailWithoutFront` in `test_virtual_coupling`). Before, a follower took
  the start of the section for the tail there, came up to the margin too close
  and could run into the train ahead (#1668). With a margin longer than a train,
  such a report could also lie within the margin of the head of a train ahead of
  the train that reported it, so that a train braked for a train behind it. A front held back at a single-track zone lies closer to the
  head than the margin and so can only put the tail further back.
- A follower whose head had run past the end with the minimum margin of the
  train ahead, by a few metres, lost that target: `closestEndOfAuthority` only
  takes targets ahead of the head. It then ran on under traction into the
  train ahead, at level 4 behind a train that still moved too. Where the front
  that train reports on its own route (`Train::leaderFrontOnRoute`), less the
  margin and its length, still lies ahead of the head, its tail is ahead too,
  and the follower now brakes at once towards that tail
  (`AuthorityTarget::insideMargin`). A train behind, whose reports can lie
  around this train with a large margin, never passes that test. A coupled
  train at level 4 behind a leader that runs and does not brake keeps
  following it.

The cases `vc-downhill-hold-level-0`, `-3` and `-4` cover this, with a line
that falls at 3 % to 4 km and rises at 3 % after it. `checkGradients` in
`test_virtual_coupling` covers the relative braking margin with a weaker
follower, equal brakes behind a leader that stops shorter on a rise or stands
just past a section start, and a follower that turns off at B behind a leader
that stops on the rise after it, and `brakingPointAtGradientChange` and
`safetyMarginKeepsTheTailTarget` in `test_operationsbuilder` cover the search,
the tail target and the tail reported at a section start. Gradients do not change the moving-block rules otherwise: the
follower's own braking curve always took the gradient of each arc. A train on its
clear join approach skips the authorities of the trains that it joins
(`Train::joinsBehind`, see [Invariants](#invariants)), so none of these targets
apply to them. Behind two trains that have already joined, the end of the front
one lies behind the tail of the partner when the margin is longer than the
partner, and it would hold the train there.

Three more causes let a follower stop up to 22 m inside the minimum margin,
though not run into the train ahead, where the train ahead stops past a change
of gradient (#1586):

- Every braking curve and braking plan advances a train by its new speed in
  each step. When no plan reaches the target exactly, `Train::brakingStep`
  falls back to `fullBrakingStep`, which advances it by the mean of its old
  and new speeds: v / 2 further over a stop, and more where the track ahead
  falls, because the train then reaches the fall faster. A plan for a stop
  fails where the target moved back since the last step, as at level 4 when
  the point where the train ahead would stop does, and where the run of the
  plan jumps past the target at a change of gradient, so that no first speed
  ends there.
  A train whose target in this step is a stop at the end of a train ahead
  (`Train::stopsForTrainAhead`, set by
  `europeanVitalComputerWithListsImproved`) now advances by its new speed in
  that fallback too, so it stays on its braking curve and stops at the end.
  This holds also where it gains speed on a fall: advancing by the shorter
  mean there would keep it longer on the fall before a rise and lengthen its
  run, by 11 m from 10 m/s at 0.25 m/s2 before a 4 % rise
  (`trainAheadFallbackStaysOnCurve` in `test_operationsbuilder`). For other
  targets and at level 0 the fallback keeps the mean speed, except where that
  would take the train past its own next stop (`ownStop`) or too fast into a
  lower speed limit (`givesUpLimit`): there it stays on its braking curve too.
  On even track this moves a follower that brakes in full for a train ahead up
  to 4 m further back in the characterization cases.
- Each step of `Train::leaderBrakingRun` takes the gradient where it starts, so
  where the gradient changes ahead, a train ahead that brakes one step later
  can stop shorter than one that brakes now. At level 4 the follower saw that
  point only one step later, when its braking curve no longer reached it. For
  a train ahead that does not brake, the run now ends where the shorter of the
  two stops. On even track braking one step later always stops further on, so
  nothing changes there.
- The braking point of a target is a state of the braking curve run back from
  it. Where the gradient changes, a run that starts before that point at the
  same speed can end beyond the target, so a train could speed up to a state
  short of the braking point from which no braking stops it in time. A train
  that stops for the end of a train ahead now brakes instead of taking a step
  after which its full braking from the new state ends beyond its braking
  curve (`Train::overrunsTrainAhead`). At every level a train does the same
  for its own next stop (`Train::overrunsOwnStop`).

`checkGradients` covers all three, at levels 3 and 4, with equal brakes, a
weaker follower and the relative braking margin. The level 3 stop target at
the tail and the relative braking margin with nominal decelerations were not
causes: the follower's own braking curve to either target takes the gradient
of each arc, and the relative margin only adds distance beyond the minimum.

## Trains of the other direction

A train reads the ends of a train that runs the other way on its route as stop
targets at speed 0, like any other end. Two such trains that come towards each
other on one track each stop at the other's front, and neither can move again.
Two rules keep that from happening where one of them can wait.

- A train does not enter while a train of the other direction reports an end
  anywhere on the first section of its route, not only at its entry point
  (`checkEntrance`). A train that turns at a terminal track therefore waits
  until the arriving train has left the network there, unless a rolling stock
  connection forms it from that train: it then takes the train's place, and
  neither rule counts the trains it takes over from (see the rolling stock
  connections in `scene-model.md`). Nor does it enter while a train of the other
  direction that will run onto the track of that section can no longer stop the
  safety margin before it, where the second rule would hold it
  (`entryMeetsOpposingTrain`). The check uses the position and speed of that
  train in the step before, as the other entry checks do. A train formed at a
  station also enters while a train of the other direction stands before that
  track, if that train waits there for one of the trains that this one takes
  over from, or has to run past the whole of them (`waitsForTakeover`). A train
  that turns off before their far end goes first
  (`turningSuccessorDoesNotMeetATrainThatTurnsOffCloseBy`). Any other train
  starts after the one that stands there has passed
  (`trainBeforeItsSwitchKeepsTheStartingTrainOut`).
- A train that meets an end of a train of the other direction waits the safety
  margin before the first section, from its own on, that shares track with a
  section that the other train still has to run over (`opposingTrainHold`). Two
  sections share track when they are the same section, one lies over the other
  (`Section::IDConnectedBS`), or both are diverging switch sections that lie
  over one stretch of a block. When only the part after a diverging switch is
  shared, the train waits the margin before the switch instead of before the
  start of the section; when the section shares track with several sections of
  the other train, the earliest of these points counts. Standing there, it
  reports no end on the track that the other train needs, so that train can
  leave it. A train that is already closer to the shared track than the margin,
  as at a platform just before its switch, brakes at once and waits where it
  stands. On the shared track, the end itself stays the target.

Trains can wait for each other this way, for example when one stands on the
shared track at the front end of the other. A train that stands before that
track and waits there for a train of the other direction therefore lets every
train of that direction whose ends it reads ahead go first (`Train::goesBefore`,
`trainBeforeItsSwitchLetsTwoThatComeTheOtherWayPass`). That includes a train
that closes up to the partner of its join, since the partner stands until the
join is complete (`trainBeforeTheCrossingLetsTheJoinComplete`). A train whose
ends it does not read yet, for example one in the next block section, brakes for
the waiting train as for any other, because that one leaves as soon as the first
has passed (`nextTrainThatComesTheOtherWayKeepsItsDistance`). When both trains
stand before the shared track, the one that moves first goes on, and the other
then waits for it (`trainBeforeItsSwitchWaitsForOneThatComesTheOtherWay`).

The second rule holds an arriving train on its own branch of a crossover or
junction while a departing train still has to cross the shared track. It does
not resolve two trains that already stand on the same plain track facing each
other: neither can wait behind a shared section there. Single-track sections
need the locking of [single-track sections](single-track-locking.md) for that.
A train that this locking holds in front of a zone reports its front no
further than where it stops, so that its safety margin does not reach into the
zone (`Train::reportedFront`).

## Coupling and decoupling

`virtual_coupling_services` controls both members of a pair. With a nonempty
list, the follower and the leader must both belong to listed services. Any
other pair in a level 4 area uses level 3 separation: the leader's authority is
a stop target, and the follower cannot enter coupling or following mode. An
empty list allows every service. The list names service IDs, independent of
operating codes and their repeat `code_step`. A runtime train is named
`<service-id>-<occurrence>`; the final hyphen separates the occurrence, so
service IDs may themselves contain hyphens. Imported railML services use their
imported service IDs too, rather than their numeric operating codes.

The group Virtual coupling of the Signalling dock (`VirtualCouplingPanel`)
writes checkbox edits to the scene document immediately. Undo and Redo restore
the list with the rest of the scene. The next window run builds the current
document without requiring a save. The operations builder sorts and
deduplicates the list, and the run keeps its own copy. Edits during a run
apply to the next run. The `3to4` signalling override changes only the run's
area levels and keeps the same eligibility list. These paths are checked by
`test_editor_signalling` and the `vc-services-*` characterization cases.

A train couples to the train ahead when its predicted coupling point is within
the coupling distance (`virtual_coupling_distance_m`, 30 m) and its speed differs
from that of the train ahead by less than the speed tolerance
(`virtual_coupling_speed_tolerance_ms`), and both trains have the same next
section, or the train ahead is on the last section of its route
(`authorityTarget`). `checkCouplingLimits` in `test_virtual_coupling` runs a
pair with the defaults, with wide limits (500 m and 10 m/s), with which it
couples earlier, and with narrow ones (1 m and 0.01 m/s), with which it never
couples. Its own head has to be on a section at level 4 too
(`closestEndOfAuthority`), because at another level it would be decoupled again in
the next step (`checkCouplingPastBorder` in `test_virtual_coupling`). The window
shows the notice **Virtually coupled**. A coupled train keeps the margin behind
the tail of its leader and follows its speed; when the leader brakes, the
follower keeps the braking distance to the point where the leader would stop.

A coupled train that falls more than the coupling distance behind its leader
starts an unintentional decoupling and the window shows **Unintentional
decoupling**. It couples again, with a new **Virtually coupled**, once the
coupling conditions hold again. In the characterization runs this happens when
the leader sets off again after a stop and the follower falls behind while it
starts ([Disruptions](#disruptions)), when the follower brakes for a stop that
the leader does not make, and with a margin that grows with speed
([Safety margin](#safety-margin)). A tail that passes the start of a section
does not cause it ([Gradients](#gradients)).

A train couples to, or stays coupled to, only a leader that it can follow
(`canFollowLeader`): one that is in the network, does not stand at a service
stop and has not reached its last stop. A coupled train decouples when its
leader stops for a dwell, ends its run at its last stop or at the stop where a
measure ends it, or leaves the network, and when the leader reports no end of
authority on any section of the follower's route because it has taken another
way (`leaveFollowingModeWhenLeaderIsGone`). It also decouples when its own head
is on a section of another level than 4: from there it keeps the separation of
that level, which the speed of the leader would override. The window shows
**Decoupled**. The
follower then keeps the margin behind the standing leader as for any train
ahead, and may couple again once the leader has left its stop. Before, a train
stayed coupled to a dwelling leader, and to a leader that had left the network
until the leader's last ends were gone, and could couple to a leader standing
at its stop, and stayed coupled at level 3 until the leader left the network.
The cases `vc-service-dwell-level-4`, `vc-end-at-b-level-4`,
`vc-breakdown-end-at-b-level-4`, `vc-follower-ends-at-b-level-4` and
`vc-border-4-3` check this.

A dispatching measure that holds the leader at its stop, the hold of a transfer
connection or dwell control, only makes that dwell longer: the follower is decoupled in the
step in which the leader's stop begins, stands the margin behind it and couples
again when the leader leaves (`vc-hold-connection-level-4`,
`vc-dwell-control-level-4`). As after a breakdown, it then falls behind while
the two trains start and couples again about 10 s later: in
`vc-hold-connection-level-4` the leader leaves at 567 s and the follower is
unintentionally decoupled from 592 s to 602 s. A follower that calls at a stop where its leader
does not falls behind while it brakes and decouples unintentionally; it keeps
that leader, but runs uncoupled. A measure that holds it at that stop changes
nothing of this, and it couples again once it has caught up with the leader
(`vc-hold-follower-level-4`).

## Areas of other levels

A coupled pair that runs from level 4 into level 3 stays coupled while the head
of the follower is at level 4. The follower is decoupled in the step after its
head has passed the border, and keeps its braking distance to the leader's tail
from there (`vc-border-4-3`).

A train at a fixed-block level (0, 1, 2 or 5) reports no ends, and inside a
fixed block a train does not see the train ahead. A follower at level 4 whose
leader runs on into a fixed-block section therefore has to stop at the signal
of that section, the start of the section, which the leader will occupy. When
the leader's tail end lies before the first fixed-block section ahead on the
follower's route, the leader's route runs into that section, and the follower
has to brake now to stop at its start (`Train::fixedBlockBorder`: its braking
point for that position lies at most one step's run ahead), the follower:

- is decoupled, with the notice **Decoupled**
  (`leaveFollowingModeWhenLeaderIsGone`);
- takes the start of that section as a stop target in place of the leader's
  tail at the leader's speed, or the point where the leader would stop when
  that comes first, and may not couple to the leader (`authorityTarget`).

From then on it brakes to the border. When the leader's tail has passed the
border, its ends are gone, and the end speed 0 of the last level 4 section
before the occupied block (`manageEtcs3TransitionsToOtherSignalling`) holds the
follower. A section of level 3 or 4 has no signal aspect of its own, so a train
that stands at the end of such a section with end speed 0 is held as at a red
signal (`standingTrainStep`). The same holds a train that calls at a station
there after its dwell, and a train at a node with a train order there. Before,
such a train set off again 2 mm before the border and ran into the occupied
block. It runs on when the block is free.

In `vc-border-4-0-4` `F2` is decoupled at 464 s, about 245 m before the border
at 8 km, stops there from 489 s to 573 s while `F1` occupies `4-B0`, and runs on
at the speed of the level 0 aspects. In `vc-border-4-0-4-free` the leader is
more than 1.2 km ahead, the block is free, and `F2` crosses both borders
without stopping. In `vc-border-4-0-4-stop-b` `F2` calls at B, on the border,
while a breakdown holds `F1` in `4-B0` from 500 s to 650 s; `F2` ends its dwell
at 550 s but stays at B until `F1` has left the block, at 721 s.

## Disruptions

A coupled pair meets a disruption through its leader. The cases
`vc-breakdown-hold-level-4`, `vc-breakdown-slow-level-4` and
`vc-signal-failure-level-4`, `vc-track-closure-level-4`,
`vc-speed-restriction-level-4` and `vc-single-track-level-4` in the
[characterization tests](../development/characterization-tests.md) show the
behaviour below; the `-level-3` cases are the same runs at level 3.

- A breakdown that holds the leader: the leader brakes to a stop and the
  follower brakes with it, as for any braking leader. The follower stands the
  margin behind the leader's tail and stays coupled while both stand. When the
  leader sets off again the follower falls behind it while it starts, decouples
  unintentionally and couples again about 10 s later.
- A breakdown that caps the leader's speed (`reduced_speed_kmh`): the follower
  stays coupled and runs at the capped speed until the cap ends.
- A signal failure ahead: the failed section is a stop target for every train.
  The leader stops in front of it and the follower stands the margin behind the
  leader, as for a breakdown, and couples again after the restart. A track
  closure ahead acts the same way.
- A speed restriction ahead: both trains brake for it and the follower stays
  coupled. It runs the margin behind the leader through the restriction at the
  reduced speed and speeds up with it after; in `vc-speed-restriction-level-4`
  it stays coupled from 317 s until the leader reaches its last stop, where it
  is decoupled at 923 s.
- A single-track section ahead: the leader holds the section and the follower,
  on the same next section, runs into it coupled (#1546).

At level 3 the follower keeps its braking distance to the leader's tail, so it
starts braking earlier and stands at the same point later. It never couples.

## Invariants

`VirtualCouplingInvariants` in `tests/characterization` checks every step of
the runs of `test_virtual_coupling` and of the characterization cases at levels
3 and 4: no two trains overlap on a section, no train is closer to the tail of
the train ahead in the same direction than the minimum safety margin
(`end_of_authority_margin_m`), less the 2 mm stop tolerance, a train in following mode follows a train that is still in the
network, ahead of it on its route, while its own head is at level 4, and every
**Virtually coupled** notice ends in a decoupling notice or the end of one of
the trains. With the dynamic margin a running train that is closer to the train
ahead than the sum of the five parts has to brake with its full service brakes.
It also checks the `split-*` and `join-*` cases at every level. The
margin does not apply to a rear part of a split behind the parts ahead of it
(`Train::isPartAhead`) until it leaves its first stop, nor to a train behind the
trains that it joins on its clear join approach (`Train::joinsOnto`), which
closes up to 2 m behind the tail of its partner.

## Diverging switches

The cases `vc-split-level-4` and `vc-merge-level-4` define how coupling works at
a diverging switch.

**Split.** A coupled pair whose routes part at a diverging switch stays coupled
while the leader's tail is on the part of the block before the switch that the
follower's switch section shares. While the leader occupies the switch, the
switch is locked: at level 4 the lock ends are a stop target at the switch for
every train except one on the same section as the locking train with the same
next section, and at level 3 for every train. The follower, whose next section
is on the other branch, therefore cannot enter the switch before the leader's
tail has cleared it. In the step after the leader's tail has passed
the switch, the leader reports no end on the follower's route and the follower
is **Decoupled** there. In `vc-split-level-4` the follower falls more than the
coupling distance behind the leader's end at 547 s, while the leader passes the
switch, and shows **Unintentional decoupling** before **Decoupled** at 551 s. It then runs on its own branch with the authority of its
own route.

**Merge.** A train that comes from the branch is held at the switch while a
train on the main line occupies it. Once the tail of that train has passed the
switch, its tail lies on the part of the block that the switch section shares,
and the train on the branch sees it there. The two trains may couple from then
on, under the usual conditions: the same next section and speeds within the
tolerance. Trains on different branches never couple before the switch, because
neither sees the other's ends there.

The first train locks the switch in the step in which its front, with the margin,
reaches it. A train that comes to the switch on the other track at the same time
sees the lock only then, cannot stop before the switch any more and runs through
the first train. At levels 0, 1, 2 and 5 the first train takes the section over
the switch in the step in which its front reaches it, with the same result
(#1687). At their own level this happens to one pair of trains in
`Milano_Brescia` and to three in `Copenhagen`.

Before trains on a plain block reported their ends on the switch sections that
share that block, a train on a switch section did not see the train ahead of it
on the shared block. It ran into that train's tail in both junction cases, at
levels 3 and 4.

**Two switches in one block.** Two switch sections that join or leave the same
block at different switches share a part of it, for example
`@4-B0@-8.5/@0-B2@-8.55` and `@4-B0@-9.5/@0-B1@-9.55` up to 8.5 km. At levels 3
and 4 trains on the two see each other there. At levels 0, 1, 2 and 5 a gap
remains: a train on a switch section occupies the two blocks of that section,
but not the other switch sections over them (`IDConnectedBS`). A train can
therefore enter the block over the one switch while another train stands on it
over the other, and run through it.

## Recorded separation

At the end of each step a train that has a train ahead at level 3 or 4 adds a
`SeparationSample` to `Train::separationSamples`
(`simulation/TrainSeparation.h`). The result view Train separation and
`TrainTrajectories/TrainSeparation.csv` show these samples. A run without levels
3 and 4 records nothing and writes no file.

- **Train ahead.** While `closestEndOfAuthority` looks for the target of the
  train, it notes the nearest tail of a train in the same direction that is an
  end of authority on a section of level 3 or 4 (`Train::tailAhead`), also when
  another end is the target. Two tails within the margin of the start of a
  section both report that start, so the positions of the trains decide which
  one is nearer. In following mode the nearest tail is that of the leader,
  unless another train has come between the two: once the coupling is lost, or
  while a breakdown holds the train and its leader runs on. The train then keeps
  its leader until that is gone. A tail that sets no target, such as that of a
  train that this train joins, and a tail behind its head do not count. In a
  step in which a breakdown holds the train at a stand it looks for no target,
  so `Train::recordTrainAheadWhileHeld` makes that search for the sample alone
  and leaves the authorities that the train received as they were.
- **Margin.** `Train::recordTrainAhead` stores the parts that add up to the
  safety margin, for the speed and the position of the train at the end of the
  step and for the train ahead as the train knew it when it took the step. The
  parts come from the functions that the simulation itself uses:
  `safetyMarginParts` for the dynamic kind, and for the other kinds the minimum,
  `extraSafetyMargin` and `SafetyMarginRule::speedMarginM`. They are not worked
  out after the run, because what they depend on changes during the run.
- **Separation.** `trainSeparations` adds it after the steps, from the recorded
  positions of both trains, once for the file and once for the capture of the
  run. It is the distance along the route of the train from its front to the
  rear of the train ahead at the end of the step. The tail that the train works
  with is the one reported in the step before. The positions on two routes can
  count from different points. A section over which both trains run connects them
  through its scene coordinate (`Section::GeoXBegNode`): the section with the
  rear of the train ahead, or the last one before it that both routes have when
  they have split. When the train ahead left the network in the step, the sample
  has no separation.

A sample takes 40 bytes. `RunController` releases the samples of the trains with
their other samples per step once the run is captured. At level 3, and at level 4
for two trains that may not couple, the train also keeps its braking distance,
which is not part of the margin and is not recorded.
`test_trainseparation` checks the samples and the file, among others the margin
of each kind at both levels, a train that comes between a leader and its
follower, two trains that report the same position, and a separation over a jump
in the coordinates, on a reversed route and over a switch.
`test_separationchart` checks the view.
