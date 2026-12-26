# Simulation characterization tests

This page describes the characterization tests that pin what the simulation core does, how to read
their golden files and how to change an expectation on purpose.

## Characterization tests

The characterization tests pin what the simulation core does today, so that
refactors of movement, signalling and global state show up as a reviewable
diff. They drive the real `DispatchController` in the test process on the small
scene `EGTRAIN/QEGTRAIN/tests/fixtures/scenes/line` ("Characterization Line"):
one track of 16 km in eight blocks of 2 km, three stations, seven services and
twelve scenarios (`baseline`, `signal-failure-forward`, `signal-failure-reverse`,
`signal-failure-adjacent`, `signal-failure-staggered`, `signal-failure-last`,
`signal-failure-first`, `signal-failure-entered`, `signal-failure-late`,
`signal-failure-retarget`, `entrance-delay-f2`, `breakdown-f1`).
The stub cases add the routes `routeStubIn` and `routeStubOut` and the services
`U1` and `D1` to the scene in the test, because a route with `4-B0` or `5-B0` in
the fixture would add a movement authority to the cases with a signal failure on
those sections.
The case `skip-stop-level-0` adds the service `E1`, a copy of `F1` without its
stop at B, in the test.
The cases `sf-passed-station-level-none` and `sf-passed-station-level-0` add
station `P` at 4 km, the station of the passenger cases below, where `F1` and
`F2` do not call, and a signal failure on `2-B0` from 150 s to 500 s to the
baseline scenario, in the test. The case `sf-other-platform-level-none` adds
`Platform_4` of the transfer cases below to B, at 6 km, and a signal failure on
`3-B0` from 150 s to 500 s, and its B stops have no planned arrival.
The `vc-downhill-hold-*` cases give `B0` a gradient in the test: it falls at
3 % up to 4 km and rises at 3 % after it. The limits on acceleration and braking
of the checks below then allow the share of gravity of that gradient too.
The `vc-*` cases limit `F1` and `R1` to 72 km/h and take the B stops out of
`F1`, `F2`, `R1` and `R2`, so that the second train catches up with the first
and, at level 4, couples to it when both services may couple. The `vc-split-*`
and `vc-merge-*` cases add a branch in the test: a diverging switch from `B0` at
9.5 km to track `B1` at
9.55 km. `B1` runs from 9.5 km in three blocks to 16 km and ends at station `D`. The
route `routeSplit` runs from A over the switch to D and `routeMerge` from D over
the switch to A. `F2` takes `routeSplit` and `R2` takes `routeMerge`, due 80 s
later than in the fixture, with D in place of C. The cases
`vc-service-dwell-level-4` and `vc-end-at-b-level-4` keep the B stop of `F1`
and take it out of `F2` only; `vc-breakdown-end-at-b-level-4` keeps it too,
and `vc-follower-ends-at-b-level-4` keeps only the B stop of `F2`.
In `vc-hold-connection-level-4`, `vc-dwell-control-level-4` and
`vc-hold-follower-level-4` the train that a measure holds at B, `F1` in the
first two and `F2` in the third, keeps its B stop without a dwell and with
planned times of 440 s, so that it arrives late, and the other one does not call
at B. Only `F1` and `F2` may couple. The two hold cases add the branch
of the `vc-split-*` cases with station E at 14 km and a second platform of B at
12 km on `B1`, and the service `Q1`, which runs from D over E to that platform
on the route `routeBranchIn`; a breakdown holds `Q1` at E from 290 s to 460 s.
The passenger `t1` boards `Q1` at E and changes at B to the held train, with no
walk, and the held train waits for `Q1` there up to 300 s (transfer connection
`q1-F1` or `q1-F2`).
`vc-dwell-control-level-4` turns dwell control on and adds `H1`, which runs at
line speed ahead of `F1` and calls at B, planned to leave at 280 s; a breakdown
holds it there from 290 s to 400 s.
`vc-weak-follower-level-4` halves the traction of the rolling stock of `F2`
in the test. `vc-border-4-3` adds a second signalling area at level 3 from B,
at 8 km, to the end of the line. The `vc-border-4-0-4` cases add one at
level 0 from 8 km to 12 km and a third one at level 4 from 12 km to the end. The `vc-single-track-*` cases add a
single-track restriction from `5-B0` to `6-B0`, protected by `4-B0` and `7-B0`.
The `opposing-entry-*` cases add the route
`routeBA`, from B back to A over `3-B0` to `0-B0`, in the test; `R1` takes it,
due at 300 s, without its stop at C; the `opposing-approach-*` cases are the
same with `R1` due at 240 s. The `opposing-junction-*` cases add the branch of
the `vc-merge-*` cases and run `F1` and `R2` with their B stops. The
`opposing-switch-*` and `opposing-branch-*` cases add the branch too and run
`F2` on `routeSplit`. In `opposing-switch-*` `R1` is due 200 s later than in
the fixture. `opposing-branch-*` adds station `E` at 9.55 km on `B1` and the
route `routeBranchIn`, from D to E over `2-B1`, `1-B1` and `0-B1`; `R2` takes it,
due at 600 s.

The passenger cases add station `P`, services `Q1` to `Q4` and passengers in the
test, and set the late threshold to 300 s. Transfer cases also add `Platform_4`
on B: its numeric label reaches the walking time calculation, while
`B.platform.1` reads as 0. Only transfer cases and `sf-other-platform-level-none`
have this platform, whose node at 6 km adds a second timetable point named B.
`pax-live-onboard` also adds station `M` at 12 km, the edge between `5-B0` and
`6-B0`, where `Q1` calls and `Q2` does not. The
passenger cases set `PAX_GUI` directly with the window off; the
[command line](../guides/command-line.md) reads `-pax` only with `-g 1`.
The passengers have no mass, except in `pax-mass` and `pax-mass-brakes-adapt`, so
that the runs of the other cases do not depend on how many passengers they have.

All railway and rolling-stock values are copied from the committed Assignment
scene. The signalling level is not part of the scene. The test sets it with one
network-wide signalling area, so one scene covers levels 0 to 5 and "none". The
border cases use two areas that meet at 8 km, the edge between `3-B0` and `4-B0`
at station B. In `border-0-2-near-fwd` and `border-0-1-near-fwd` they meet at
4 km, the edge between `1-B0` and `2-B0`.
[Signalling levels](../guides/signalling-levels.md) says what each level
does and cites these cases.

A case is a scenario, a set of services and a level. The case table is in
`tests/characterization/test_characterization.cpp`:

| Cases | Run |
| --- | --- |
| `single-train` | train `T1` alone, no signalling area |
| `follow-level-none`, `follow-level-0` to `-5` | trains `F1` and `F2` following each other |
| `sf-forward-level-none`, `-0` to `-5` | the same trains with a signal failure from 400 s to 1000 s |
| `sf-reverse-level-none`, `-0` to `-5` | trains `R1` and `R2` in the opposite direction, same failure window |
| `sf-adjacent-level-none`, `-0` to `-2` | trains `F1` and `F2` with failures on the adjacent sections `4-B0` and `5-B0` from 400 s to 1000 s |
| `sf-staggered-level-none`, `-0` to `-2` | the same trains and sections, with the failure on `4-B0` ending at 700 s and the one on `5-B0` at 1000 s |
| `sf-last-level-none`, `-0` to `-2` | the same trains with a failure on `7-B0`, the last section of the route, from 400 s to 1000 s |
| `sf-first-level-none`, `-0` to `-2` | the same trains with a failure on `0-B0`, the first section of the route, from 0 s to 400 s; both trains wait to enter until the failure has ended, at every level; without a signalling level they enter together at 402 s, as nothing separates trains there |
| `sf-entered-level-none` | the same trains with a failure on `0-B0` from 90 s to 400 s, without a signalling level; `F1` has entered by then and runs on, `F2` waits to enter until the failure has ended |
| `same-entry-level-none`, `-0` to `-5` | trains `T1` and `F1`, both due at 60 s at the entry of the same route, without an incident; without a signalling level both enter at 60 s, as nothing separates trains there; at levels 0 to 5 `F1` enters after `T1` has moved on |
| `entry-order-level-0` to `-2` | trains `F2` and `L1` on the `sf-first` scenario; `F2` is listed before `L1` in the scene but `L1` is due first, so `L1` enters first when the failure ends |
| `sf-late-level-none`, `-0`, `-3` | train `F1` alone with a failure on `2-B0` from 188 s to 600 s; at 188 s `F1` is 316 m before the failed section at top speed, closer than its braking distance of 767 m, so it brakes with full force and its position never goes back; it passes the authority and runs through the failed section |
| `sf-retarget-level-0` | train `F1` alone with a failure on `6-B0` from 600 s and one on `5-B0` from 752 s to 1200 s; `F1` brakes to 11.1 m/s at the end of `4-B0` for the first failure, and 23 m before that point the second failure makes the end of `4-B0` a stop target, which `F1` cannot reach; it brakes with full force, its position never goes back, it passes the authority and stops at the end of `5-B0` for the failure on `6-B0` |
| `sf-passed-station-level-none`, `-0` | trains `F1` and `F2` with station `P` at 4 km, where neither calls, and a failure on `2-B0` from 150 s to 500 s; `F1` stops at the platform of `P`, at the end of authority without a level and at the red signal at level 0, and leaves at 502 s, after the failure; without a level `F2` stops there too and leaves with `F1`, at level 0 it waits at A and enters at 514 s |
| `sf-other-platform-level-none` | trains `F1` and `F2` with `Platform_4` of B at 6 km, before `B.platform.1` where they call at B, and a failure on `3-B0` from 150 s to 500 s; both stop at `Platform_4`, leave at 502 s, after the failure, and call at `B.platform.1`, whose timetable point the result rows of B read |
| `late-leader-level-3`, `-4` | trains `L1` and `F2`; `L1` is `F1` with a dwell of 100 s at C, so `F2` is held behind it there |
| `catch-up-level-3`, `-4` | trains `F1` and `F2` with `F1` limited to 90 km/h; `F2` waits 50 m behind the tail of `F1` at B and calls at B after `F1` has left, which at level 4 ends its coupling; `F2` then catches up with `F1` at line speed and brakes behind it when `F1` brakes for C, keeping the 50 m margin |
| `skip-stop-level-0` | trains `F2` and `E1`; `E1` enters first and runs through B at line speed while `F2`, which moves before it in every step, stops there |
| `single-track-level-none`, `-0` to `-5` | train `S1` from A to B and `R1` from C to A, with a single-track restriction from `1-B0` to `4-B0`, protected by `0-B0` and `5-B0`; with a signalling level `R1` waits in front of the section while `S1` is in it |
| `single-track-follow-level-3`, `-4` | trains `F1` and `F2` in the same direction through the restricted section; the output equals `follow-level-3` and `-4`, because the restriction does not delay a train that follows the holder |
| `stub-departure-first-level-0` | trains `D1` (due at 60 s) and `U1` (due at 160 s) on a stub track, the closed end of the line from station B to station C, with a single-track restriction over `5-B0` to `7-B0`, protected by `4-B0` and `7-B0`; `D1` runs out of the stub and `U1` into it, and `U1` waits at the entry of its route until `D1` has left the stub |
| `stub-arrival-first-level-0` | the same stub with `U1` due at 60 s and `D1` due at 160 s; `D1` waits at the entry of its route until `U1` has left the stub |
| `stub-tie-level-0` to `-5` | the same stub with both trains due at 60 s; the forward route of `U1` reserves the free stub at 59 s, and `D1` waits outside until `U1` has left; both reach their last stop |
| `stub-zero-level-0` to `-5` | the same stub with both trains due at step zero; step zero initializes trajectories and reserves before the first movement; both finish without overlap |
| `running-tie-level-0` to `-5` | S1 runs from A to B and a copy of R1 runs from C to B on existing blocks 7 to 4; both are moving and requesting when the free 4000 to 12000 m stretch is first reserved, and both finish without opposing overlap |
| `running-forward-first-level-0` to `-5`, `running-reverse-first-level-0` to `-5` | the same approaches with one entry 3 s later and capped at the existing 40 km/h approach speed; both are moving at different speeds, giving each direction a turn at priority |
| `running-follower-level-0` to `-5` | F2 follows S1 to B while R1 waits; all finish without opposing zone overlap |
| `stub-breakdown-level-0`, `-4` | the forward owner is held at its origin by a breakdown from 60 to 120 s; its reservation survives, the opposing train waits, and both finish |
| `running-through-level-0` to `-5` | the original full-route F1 and R1 on the line without a passing loop; each waits on the track where the other would leave the zone, so neither enters it and neither finishes |
| `stop-before-zone-level-0` | F1 stands at B until 1050 s, just before a single-track restriction from `5-B0` to `6-B0`, protected by `4-B0` and `7-B0`, and a copy of R1 runs from C to B on blocks 7 to 4 from 650 s; F1 does not ask for the zone during its dwell, so R1 reaches B at 921 s, and F1 leaves at its planned departure |
| `closure-lift-level-0` to `-2` | the line in blocks of 1 km, with stations M (9 km), N (10 km) and E (12 km) and a restriction from `2-B0` to `9-B0`; `Lead` runs from A to N and stands at M inside the restriction, `Oppose` runs from C to A and brakes for E, just before the track on which `Follow` leaves the restriction, which closes the way of `Follow` at `0-B0`; the closure lifts when `Oppose` dwells, and `Follow` (A to E) enters behind `Lead`; all three reach their last stop |
| `loop-cross-beyond-runs-level-0` | the line in blocks of 1 km with a passing loop at station L (4 km), the track `B1` from 2.5 km to 5.5 km, and three restrictions, from `5-B0` to `8-B0`, over `11-B0`, and from `13-B0` to `15-B0`, with station P (10 km) and S (13 km) on the stretches between them; `East` runs from A toward C, but a measure ends its run at P, `West` starts at P on a route from C over the loop to A and stands on the loop until 900 s, and `Wait` stands at S, in front of the third restriction, until 1500 s; `East` leaves L at 360 s, enters the first restriction after `West` has cleared it onto the loop, and reaches P at 592 s. The test checks that `East` reaches P before `West` leaves L and that the two are never in the first restriction together. Before #1637 `East` stood at the entry of the first restriction, at 5 km, until `West` had left the network, and reached P at 1255 s |
| `border-0-2-fwd`, `border-0-2-rev` | level 0 from A to 8 km and level 2 from 8 km to C; `F1` and `F2` run from A to C, `R1` and `R2` from C to A, so a `rev` case enters on the C side and `border-0-2-rev` mirrors `border-2-0-fwd` |
| `border-2-0-fwd`, `border-2-0-rev` | the same trains with level 2 from A to 8 km and level 0 from 8 km to C |
| `border-0-3-fwd`, `border-0-3-rev` | the same trains with level 0 from A to 8 km and level 3 from 8 km to C |
| `border-0-1-fwd` | trains `F1` and `F2` with level 0 from A to 8 km and level 1 from 8 km to C |
| `border-0-2-near-fwd`, `border-0-1-near-fwd` | trains `F1` and `F2` with level 0 from A to 4 km and level 2 or level 1 from 4 km to C, so that the head of a train in `2-B0` has the level 0 sections `1-B0` and `0-B0` behind it |
| `pax-board-gui0`, `pax-board-gui1`, `pax-full-gui0`, `pax-full-gui1` | `Q1` boards passengers at P, including ties and an entry during the stop; a later entry stays at P. Full cases cut ties with three seats at P and B; alighting at B frees seats before boarding. The passengers who find no route (`b6`, and `f3`, `f5` and `f8` in the full cases) wait on their platform with no train until the run ends |
| `pax-transfer-gui0`, `pax-transfer-gui1` | `Q1` connects to `Q2` on the same platform and to `Q3` on another label; a passenger also starts a second journey on `Q3` |
| `pax-live-noroute` | no train runs from C to A, and `Q1` has left P when `n2` (P to B) appears; with `passenger_no_route_wait_seconds` at 0 both passengers leave at once with the outcome `no_route`, as before passengers could wait |
| `pax-noroute-wait` | the passengers of `pax-live-noroute` with a wait of 300 s: `n1` waits at C and `n2` on the platform of P where `Q1` called, both with no train, and each leaves with `no_route` after 300 s, which counts as waiting time and in the `NoRouteWait` columns of `ODSummary.txt` |
| `pax-noroute-opens` | `Q1` ends at B and runs at 10 km/h from 100 s to 250 s on its way to P, so it is predicted at B after `Q2` has left; `r1` (P to C) appears at 150 s, finds no route and waits with no train; when the limit ends at 250 s `Q1` is not late and its prediction is the timetable again, so `r1` plans again, rides `Q1` to B and changes to `Q2`; the 100 s with no train count as waiting time and the journey as planned again |
| `pax-live-slowed` | a breakdown caps `Q1` at 40 km/h from 130 s, so passengers plan it on predicted times; `s1` (P to C) rides `Q1` to B and changes there to `Q2`, which reaches C first, `s2` (P to B) stays on `Q1`, and `s3` comes to B while `Q1` stands there and takes `Q2` |
| `pax-live-breakdown` | a breakdown holds `Q1` at P from 250 s to 1300 s; `b1` (B to C) appears at 600 s and waits for `Q1`, and at 761 s, when `Q1` is more than the late threshold of 300 s late, it is predicted at C more than the margin of 60 s after `Q2`, which stands at B, so `b1` takes `Q2`; the journey counts as planned again and its delay is measured against the arrival of `Q1` |
| `pax-live-late` | `Q1` is held at P until 790 s, at most 330 s late, and `Q4` stands at B from 671 s on the platform of `Q1`; `l1` (B to C) waits for `Q1` and plans again from 761 s, but `Q4` reaches C at most 30 s before `Q1` is predicted there, within the margin of 60 s, so `l1` keeps waiting and rides `Q1`, which reaches C before `Q4` |
| `pax-live-onboard` | a breakdown caps `Q1` at 40 km/h from 470 s, after it has left P with `o1`, `o2` (P to C) and `o3` (P to M) on board, who planned it direct; `Q1` comes to a stand at B at 834 s, slowed and predicted at C long after `Q2`, which stands there, so `o1` and `o2` alight at B, count among its alighting passengers and take `Q2`, and their journeys count as planned again; `Q2` does not call at M, so `o3` stays on board of the slowed `Q1` and alights at M |
| `pax-breakdown-wait` | a breakdown holds `Q1` at P from 400 s to 800 s; `w1` and `w2` (B to C) plan `Q1` before it is late enough to lose to `Q2`, wait for it, and at 761 s, when `Q1` has stood at P 301 s past its planned departure, take `Q2`, which stands on their platform; `w3` appears after `Q1` left P 339 s late, more than the late threshold, and takes `Q2` |
| `pax-breakdown-terminate` | a breakdown with `terminate_at_destination` holds `Q1` at B from 700 s to 1100 s; `Q1` still runs to C, where its run is marked as ended, `e1` (P to C) stays on board, and `e2` appears at B during the hold and boards `Q1`, which is predicted to leave at once |
| `pax-signal-failure-change` | a signal failure on `1-B0` from 560 s to 860 s holds `Q3` and `Q4` at 2 km; `c1` (P to C) changes at B from `Q1` to `Q3` and waits for it, and `c2` appears at B after the planned departure of `Q3`, plans `Q4` and takes `Q3` when it arrives |
| `pax-closure-at-b` | the passengers of `pax-live-direct` with a track closure of `4-B0` and `5-B0` from 500 s to 1000 s; `Q1` stops at the end of authority of the closure, at B, from 622 s, where `d1` alights and `d3` boards, and leaves at 1001 s; the stop at B has its arrival and departure in the results and in `StationStops.txt` |
| `pax-cancel-from-b` | a measure cancels `Q1` from B at 500 s, while it runs from P to B; `Q1` dwells at B from 622 s and leaves the network there at 683 s. `x2` (B to C) waits for `Q1` and boards `Q2`, which stands at B, when the measure takes effect; `x3` appears at B while `Q1` dwells there and takes `Q2` at once; `x1` (P to C) is set down at B when `Q1` leaves and takes `Q2`; `x4` (P to B) rides `Q1` as planned |
| `pax-cancel-complete` | a measure cancels `Q1` completely at 300 s, while it stands at P after its dwell, so it ends its run there at once; `z1` (P to B), who boarded at P, is set down there with no trip ridden and finds no route, as `Q2` does not call there, so it waits on `P.platform.1` with no train until the end of the run, and `z2` (B to C) takes `Q2` instead of `Q1` |
| `pax-switch-suspended` | the timetable switch `switch-q1` to the variant `q1-off`, which replaces `Q1` and runs no service, from 100 s to 200 s suspends `Q1`, whose first departure at 120 s lies in the window: it is cancelled at 60 s, when it is due to enter, and never enters. `s1`, who appears at B at 30 s and plans `Q1` to C, plans again with `Q2` |
| `pax-switch-announce` | the variant `q1-early` replaces `Q1` by `QV`, `Q1` 20 s earlier throughout, which leaves A at 100 s; the switch `switch-q1` runs from 100 s to 200 s with `announce_seconds` 40. `Q1` is cancelled at 40 s (`measure switch-q1 Q1-1 t=40 effect=does_not_enter`), and `s1`, who waits at B for `Q1`, plans again with `QV`, boards it at 623 s and reaches C at 1074 s |
| `pax-switch-announce-start` | the scene of `pax-switch-announce` announced at the start, 100 s: `Q1` is cancelled when it is due to enter at 60 s, before `QV` is known, so `s1` plans again with `Q2` as in `pax-switch-suspended`. At 100 s `QV` becomes known and `s1`, who waits at B, switches to it (reason `timetable_switch`), boards it at 623 s and reaches C at 1074 s; the trains run as in `pax-switch-announce` |
| `pax-switch-announce-default` | the scene of `pax-switch-announce` without `announce_seconds`; its lines after the header equal those of `pax-switch-announce-start` |
| `pax-platform-limit` | station `P` has a small platform of capacity 2 (3 m by 2 m) with `passenger_platform_capacity_limit` on; five passengers (`h1` to `h5`, P to B) appear before `Q1` arrives, so `h1` and `h2` enter the platform while `h3` to `h5` wait at the station entrance in FIFO order and are admitted as room opens while `Q1` boards |
| `pax-hold-connection` | `pax-live-missed` with the transfer connection `q1-q3`, in which `Q3` waits at B for `Q1` up to 300 s: `Q1` reaches B at 954 s and `t1` walks to `Platform_4` until 1045 s, so `Q3`, due to leave at 961 s, holds the connection, `t1` boards it at 1045 s and `Q3` leaves at 1046 s after a hold of 85 s. `Q3` reaches C 85 s later than in `pax-live-missed`, and `t1` misses no connection |
| `pax-hold-late-feeder` | as `pax-hold-connection`, with `Q1` held at P until 800 s, so that it is still on its way to B when `Q3` is due to leave: `Q3` holds for it from 961 s on its predicted arrival, `Q1` reaches B at 1016 s, `t1` boards `Q3` at 1107 s and `Q3` leaves at 1108 s after a hold of 147 s |
| `pax-hold-feeder-only` | `pax-hold-connection` without `t1`: a transfer connection holds without passengers too. `Q3` waits for the 90 s walk from `Platform_1` after `Q1` came to a stand at B, the walk that `t1` takes, and leaves at 1046 s after the same hold of 85 s, with no one boarded |
| `pax-breakdown-end-at-b` | a breakdown at 500 s, while `Q1` runs from P to B, caps it at 40 km/h and ends its run at its next station, B, with an end at 1100 s; `Q1` reaches B at 800 s and stands there until it leaves the network at 1100 s. `y1` (P to C) alights at B when `Q1` arrives and takes `Q2`, which stands there; `y2` (B to C) waits for `Q1` and boards `Q2` when the breakdown starts; `y3` (P to B) rides `Q1` to B, 41 s late |
| `pax-dwell-control-off`, `pax-dwell-control-on` | four trains (`D1` to `D4`) on a 300 s headway at level 0, with a breakdown that holds `D1` at `P` from 230 s to 370 s; 20 passengers board `D1` at `P` for `C` and 38 live passengers travel from `B` to `C`, and boarding takes 2 s per passenger. Without dwell control `D1` reaches `B` 131 s late and dwells 31 s, and `D2` follows it out of `B` 201 s later: the departures from `B` are 201 to 300 s apart (spread 99 s) and no passenger is refused. With `dwell_control` on, the late `D1` closes its doors at `B` after 20 s (11 s won, 10 passengers left behind), `D2` holds 40 s at `P` and `D3` 9 s at `P` and 7 s at `B` to keep 240 s (0.8 of the headway) behind the train ahead, and `D2` is not shortened at `B`, as its lateness there comes from its own hold. The departures from `B` are 240 to 284 s apart (spread 44 s); the mean travel time of the passengers rises from 484.9 s to 529.8 s, as the 10 passengers left behind wait for `D2`. The line `departures B` gives these figures. Both cases also run with lists and require the same lines: `pax-dwell-control-on` with every service and every station listed, and `pax-dwell-control-off` with dwell control on and only `F1`, which does not run, in `dwell_control_services`, where `StationStops.txt` has two more columns |
| `pax-dwell-control-scope` | `pax-dwell-control-on` with only `D2` and `D4` in `dwell_control_services` and only `P` in `dwell_control_stations`; the station `P` has the name `Pier`, because the list goes by the id. `D2` still holds 40 s there, behind `D1`, which is not listed. The late `D1` keeps its dwell of 31 s at `B`, so nobody is refused, and `D3`, which is not listed either, leaves `P` on time, 231 s after `D2`, where dwell control would hold it 9 s. `D2` leaves `B`, which is not listed, 229 s after `D1`, where dwell control would hold it 11 s. The departures from `B` are 229 to 300 s apart |
| `pax-live-transfer-penalty` | `Q1` stands at B until 1100 s and reaches C at 1550 s, after `Q2`, which leaves the same platform at 1000 s and reaches C at 1400 s; the case has a transfer penalty of 300 s, so `p1` (P to C) plans `Q1` direct, which costs 150 s less on the timetable than the change to `Q2` that arrives first; with the default settings `p1` changes at B |
| `pax-live-crowded` | every train has 4 seats; `r1` to `r3` ride `Q1` from P to C on their legs, so `Q1` is crowded when `k1` (B to C) appears at 600 s; with a crowding weight of 2, `Q1` costs `k1` 1080 s and `Q2`, which stands at the same platform until 1000 s and reaches C 150 s after `Q1`, 800 s, so `k1` boards `Q2` at once; with the default settings `k1` waits for `Q1`, which has a seat left |
| `pax-mass`, `pax-mass-brakes-adapt` | the passengers have the default mass of 75 kg and `Q1` is a railcar with a trailer of 19 t each; `m1` to `m30`, 2.25 t together, ride it from P to B. `Q1` brakes for B from 7564 m and stands there at 657 s. With `passenger_brakes_adapt_to_load` it brakes from 7589 m and stands at 656 s, and passengers without a mass would let it stand at 655 s. It runs from B to C empty, so it reaches C at 1175 s in both cases |
| `entrance-delay-f2-level-0` | trains `F1` and `F2` with an entrance delay of 120 s for `F2` at A, its first stop; a train is not held at the stop where it begins its route, so every simulated time equals `follow-level-0` and only the planned departure of `F2` at A moves, from 180 s to 300 s |
| `breakdown-f1-level-0` | the same trains with a breakdown of `F1` from 200 s that caps its speed at 40 km/h until the end of its route; `F1` reaches C late and `F2`, held behind it, has not reached C when the run ends at 1500 s |
| `breakdown-line-speed-level-0`, `-3`, `-4` | trains `F1` and `F2` with a breakdown of `F1` from 240 s to 600 s, which finds it at line speed 475 m before the end of `2-B0`; `F1` brakes on its braking curve and stands from 283 s at 6273 m, in `3-B0`, 273 m past the signal at 6 km, until 600 s, and `F2` waits behind it: at level 0 at the end of `2-B0`, at levels 3 and 4 50 m behind its tail. At level 4 `F2` follows `F1` coupled when both start again, loses its coupling while they speed up and stops 50 m behind `F1` at B before it calls there |
| `breakdown-pass-station-level-0` | train `E1` alone with a breakdown from 300 s to 600 s, which finds it at line speed 308 m before B, where it does not stop; `E1` brakes through B, stands from 343 s at 8440 m until 600 s and then runs on to C |
| `breakdown-stop-approach-level-0` | train `F1` alone with a breakdown from 320 s to 700 s, which finds it braking for its stop at B, 46 m before it; `F1` stands at B from 331 s as without the breakdown, and its stop starts then: the arrival at B is 331 s. The breakdown outlasts the dwell and the planned departure, 660 s, so `F1` sets off in the step of its end, 700 s, and B shows the departure 699 s, its last second at the platform |
| `cancel-from-b-level-0`, `-4` | trains `F1` and `F2` with a measure that cancels `F1` from B at 200 s, while it runs from A to B; `F1` stops at B at 331 s, dwells 60 s and leaves the network at 392 s, which clears `3-B0`, and has no times at C. Its blocking times of `3-B0` and of `4-B0`, which it approached, end when it leaves. `F2` runs through to C; at level 4 it does not couple to `F1`, which stands at its last stop, and waits 50 m behind it at B until `F1` has left |
| `cancel-before-entry-level-0` | the same trains with a measure that cancels `F1` completely at 30 s, before it is due to enter at 60 s; `F1` is never in the network and `F2` runs alone. The network totals leave the cancelled train out |
| `timetable-switch-level-0` | `F1`, `F2` and `S1` with copies of `F1` 400 s (`F3`) and 330 s (`F4`) later, and the variant services `V0`, `V1` and `V2` of the variant `closure`, which replaces every regular service; copies of `F1` that leave A at 120 s, 600 s and 1120 s and end at B. The switch `switch-closure` runs `closure` from 400 s to 1000 s while the track closure `close-mid` closes `4-B0` and `5-B0`. At 400 s `F1`, at B, `F2`, on its way, and `S1`, whose route ends at B where `route0` runs on into the closure, end at B, before the closure: `S1` leaves at 538 s, so `F2` reaches B at 812 s and `V1` at 1055 s without waiting. `F2` and `S1` stop at the end of authority of the closure, which lies at B, stand there as at any stop, with their arrival at B (812 s and 537 s), and leave the network there while the closure lasts. `F3` is cancelled at 400 s and `F4`, whose first departure at 450 s lies in the window although it is due to enter at 390 s, at 390 s; neither enters. Only `V1` is built, and it ends at B, short of the end of its route. The measure lines carry `source=timetable_switch` |
| `timetable-transition-end-level-0` | The scene of `timetable-switch-level-0` with station P at 4 km and `F5`, a copy of `F1` 200 s later that also calls at P; only `F5` runs. It leaves A at 320 s, before the switch, and its transition rule ends its run at P at 400 s, where it stands from 420 s to 450 s, instead of at B in front of the closure as the default rule would (`effect=ends_at_P`) |
| `timetable-handover-level-0` | `F1`, the regular service `TB` from B (planned 1800 s) to A on `routeBA`, and the variant services `VB` (B 700 s to A on `routeBA`) and `VA` (A 1100 s to B on `routeAB`) of the variant `short`, which replaces `F1` and `TB`; the switch `switch-short` runs from 400 s to 1300 s. `F1` stands at B from 331 s; at 400 s its transition rule ends its run there and lets it continue as `VB` (`effect=ends_at_B_and_continues_as_VB-1`). `VB` takes over the platform and leaves at 751 s, the arrival of `F1` plus the turnaround of 420 s, 51 s after its plan. `VA` arrives at B at 1311 s and continues as `TB` through the rolling stock connection `back-b`; `TB` leaves on time at 1800 s |
| `timetable-handover-off-level-0` | The scene of `timetable-handover-level-0` without the switch: `VA` and `VB` are not built and `back-b` is dropped, so `F1` runs to C and `TB` starts at B on its own at 1770 s. The case also runs `F1` and `TB` in a scene without the variant and the connection and requires the same lines |
| `vc-breakdown-hold-level-3`, `-4` | trains `F1` and `F2` with a breakdown of `F1` from 420 s to 540 s; at level 4 `F2` has coupled at 317 s and brakes with `F1`, which stands at 7251 m from 444 s; `F2` stands 50 m behind its tail and stays coupled, decouples unintentionally at 564 s while both start again and couples again at 574 s. At level 3 `F2` brakes from its braking distance and stands at the same point from 458 s |
| `vc-breakdown-slow-level-3`, `-4` | the same trains with a breakdown of `F1` from 420 s to 600 s that caps its speed at 40 km/h; at level 4 `F2` stays coupled and runs at 40 km/h behind `F1` |
| `vc-time-gap-level-3`, `-4` | the trains of `vc-breakdown-slow` with the `time_gap` safety margin of 3 s: `F2` runs 33 m further back at 40 km/h and 60 m further back at 72 km/h than with the fixed margin |
| `vc-relative-braking-level-4` | the trains of `vc-breakdown-slow` with the `relative_braking` safety margin, and `F2` braking at 0.5 m/s² behind `F1` at 0.75 m/s²: `F2` runs 46 m further back at 40 km/h and 142 m further back at 72 km/h than with the fixed margin |
| `vc-dynamic-margin-level-3`, `-4` | the same pair with the `dynamic` safety margin and its default parameters: at level 4 `F2` couples at 331 s and runs 313 m behind `F1` at 40 km/h and about 450 m behind it at 72 km/h after the breakdown, at level 3 359 m and about 575 m |
| `vc-dynamic-convoy-level-4` | trains `V1` to `V4` (`addConvoy`) leave A 50 s apart for C with the `dynamic` safety margin, on the line in blocks of 500 to 1500 m, level up to 6.5 km and with gradients of up to 1.5 % after it; they have the data of a suburban, a regional, an intercity and a regional train, and a breakdown caps `V1` at 65 km/h until 343 s. `V2` couples at 283 s, `V3` at 345 s and `V4` at 520 s, and each stays coupled until the train ahead reaches C |
| `vc-weak-brake-fixed-level-4`, `vc-weak-brake-time-gap-level-4` | the trains of `vc-breakdown-slow` with the fixed margin or the `time_gap` margin of 1 s, and `F2` braking at 0.5 m/s² behind `F1` at 0.75 m/s²; `F2` predicts the stop of `F1` with the braking of `F1`, stays about 180 m (fixed) or 200 m (time gap) behind at 72 km/h and does not couple. The smallest gap is 72.6 m and 85.3 m, at the last stop of `F1`. Before, `F2` coupled 50 m behind and ran 43 m and 26 m into `F1` at its last stop |
| `vc-signal-failure-level-3`, `-4` | the same trains with a signal failure on `5-B0` from 420 s to 600 s; `F1` stands at the end of `4-B0` from 582 s, at level 4 `F2` stands 50 m behind it coupled, decouples unintentionally after the restart at 627 s and couples again at 637 s |
| `vc-services-leader-only-level-4`, `-override-3to4`, `-border-3-4` | `F1` at 72 km/h and faster `F2`, neither calling at B, with only `F1` in `virtual_coupling_services`; neither train may couple or produce a coupling notice |
| `vc-services-follower-only-level-4`, `-override-3to4`, `-border-3-4` | the same run with only `F2` selected; neither train may couple or produce a coupling notice |
| `vc-services-both-level-4`, `-override-3to4`, `-border-3-4` | the same run with both `F1` and `F2` selected; `F2` must follow `F1` and produce a **Virtually coupled** notice |
| `vc-service-dwell-level-4` | trains `F1` and `F2`, of which only `F1` calls at B; `F2` couples to `F1` at 317 s and is decoupled at 483 s, when `F1` stops at B. `F2` stands 50 m behind `F1` until `F1` leaves B at 661 s, couples again at 661 s, follows `F1` to C and is decoupled at 1085 s, when `F1` reaches C, its last stop |
| `vc-end-at-b-level-4` | the same trains with a measure that cancels `F1` from B at 420 s; `F2` is decoupled at 483 s, when `F1` stops at B, stands 50 m behind it and runs on to C alone after `F1` has left the network at 543 s |
| `vc-breakdown-end-at-b-level-4` | trains `F1` and `F2`, of which only `F1` calls at B, with a breakdown of `F1` from 420 s to 700 s that ends its run at B (#1494); `F2` couples at 317 s and is decoupled at 483 s, when `F1` stops at B. It stands 50 m behind `F1` from 483 s, runs on when `F1` leaves the network at 699 s and reaches C alone |
| `vc-follower-ends-at-b-level-4` | the same trains, of which only `F2` calls at B, with a measure that cancels `F2` from B at 420 s; `F2` couples at 317 s, decouples unintentionally at 469 s while it brakes for B, stops there at 489 s and leaves the network after its dwell, with the notice **Decoupled** at 550 s. `F1` runs on to C |
| `vc-hold-connection-level-4` | `F2` couples to `F1` at 317 s and follows it until `F1` stops at B; in that step, 483 s, `F2` is decoupled and the transfer connection `q1-F1` keeps `F1` there for the late `Q1`, with which `t1` comes. `F2` stands 50 m behind `F1`. `Q1` reaches B at 564 s, `t1` boards `F1`, which leaves at 566 s after a hold of 83 s, and `F2` couples again at 567 s |
| `vc-dwell-control-level-4` | `H1` leaves B at 399 s, 119 s late. `F2` follows `F1` until `F1` stops at B; in that step, 483 s, `F2` is decoupled and dwell control extends the dwell of `F1` by 44 s, so that `F1` leaves at 527 s, 0.8 of the planned headway of 160 s after `H1`. `F2` stands 50 m behind `F1` and couples again at 528 s |
| `vc-hold-follower-level-4` | `F1` runs through B; `F2` decouples unintentionally at 469 s while it brakes for B and stops there at 489 s. From 491 s the transfer connection `q1-F2` keeps it there for the late `Q1`, with which `t1` comes; `F2` leaves at 566 s after a hold of 76 s, runs at line speed, catches up with `F1` and couples again at 824 s, before C |
| `vc-weak-follower-level-4` | trains `F1` and `F2` with half the traction for `F2` and the breakdown of `vc-breakdown-hold`; `F2` couples only at 404 s, stands 50 m behind `F1` from 445 s to 540 s, falls behind while both start, and couples again at 698 s |
| `vc-border-4-3` | the trains of `vc-breakdown-hold` without the breakdown, with level 3 from B; `F2` couples at 317 s and is decoupled at 478 s, the step after its head has entered level 3, and runs to C on its braking distance behind `F1`. Before, it stayed coupled at level 3 until `F1` left the network at 883 s |
| `vc-border-4-0-4` | `F1` at 72 km/h and faster `F2`, neither calling at B, across the level 0 area; `F2` couples at 317 s and is decoupled at 464 s, when it has to brake for the signal at 8 km while `F1` runs into `4-B0`. It stops at the signal from 489 s to 573 s, until `4-B0` is free, and runs on at the speed of the level 0 aspects. Before, it stayed coupled until `F1` left level 4, passed the signal into `4-B0` and ran into `F1` |
| `vc-border-4-0-4-free` | the same trains with `F1` at line speed; `F1` is more than 1.2 km ahead, `F2` does not couple and crosses both borders without stopping |
| `vc-border-4-0-4-stop-b` | the trains of `vc-border-4-0-4`, with `F2` calling at B, on the border, without planned times there, and a breakdown that holds `F1` in `4-B0` from 500 s to 650 s; `F2` is decoupled at 464 s, stops at B at 489 s, ends its dwell at 550 s and stays at B until 721 s, when `F1` has left `4-B0`. Before, `F2` left B at 550 s and ran into `F1` |
| `vc-track-closure-level-3`, `-4` | the same trains with a track closure of `5-B0` from 420 s to 600 s; `F1` stands at the end of `4-B0` from 582 s, and `F2` 50 m behind it, at level 4 coupled from 583 s. `F2` decouples unintentionally after the restart at 627 s and couples again at 637 s |
| `vc-track-closure-forever-level-4` | the same trains with the closure lasting until 3600 s, after the end of the run; `F1` stands at the end of `4-B0` from 582 s and `F2` coupled 50 m behind it to the end of the run |
| `vc-downhill-hold-level-0`, `-3`, `-4` | the trains of `vc-breakdown-hold` on a line that falls at 3 % up to 4 km and rises at 3 % after it, with a breakdown of `F1` from 266 s to 326 s; `F1` stands at 4167 m from 285 s, on the rise. At level 3 `F2` brakes on the fall from 272 s and stands 50 m behind the tail of `F1` from 308 s; at level 4 it brakes from 266 s, stands there from 293 s and couples. At level 0 `F2` runs on its signals. Before (#1579), `F2` ran 120 m into `F1` at level 3 and through it at level 4 |
| `vc-speed-restriction-level-3`, `-4` | the same trains with a speed restriction of 40 km/h on `5-B0` from 420 s to 650 s; at level 4 `F2` stays coupled while both brake for the restriction and run through it at 40 km/h, and is decoupled at 923 s, when `F1` reaches C |
| `vc-single-track-level-3`, `-4` | the same trains through the single-track restriction; at level 4 `F2` stays coupled to `F1` into the restriction, which `F1` holds (#1546), and is decoupled at 883 s, when `F1` reaches C. At level 3 `F2` keeps at least 96 m behind `F1` |
| `opposing-entry-level-3`, `-4` | trains `S1` on `routeAB`, which ends at B, and `R1` on `routeBA`, due at B at 300 s while `S1` is on `3-B0`; `R1` enters at 335 s, after `S1` has left the network at 333 s, and reaches A |
| `opposing-approach-level-3`, `-4` | the same trains with `R1` due at 240 s, when `S1` runs on `2-B0` at line speed and can no longer stop before `3-B0`; `R1` enters at 335 s, after `S1` has left the network at 333 s, and reaches A |
| `opposing-junction-level-3`, `-4` | trains `F1` on `route0` and `R2` on `routeMerge`, both calling at B; `F1` stands at B from 331 s to 660 s, and `R2` waits on `B1` 50 m before the switch from 426 s and sets off at 733 s, once `F1` has passed the switch, then calls at B and reaches A |
| `single-track-junction-level-0`, `-3`, `-4` | the branch of the `vc-merge-*` cases with its first block ending at 9.57 km, 20 m after the switch, and station `E` at 9.59 km on `B1`; `F1` and `R2` with a single-track restriction from `1-B0` to `4-B0`, protected by `0-B0` and `5-B0`, which on `routeMerge` begins with the switch section; `R2` starts at `E` without an entry time, due at 260 s. `F1` holds the restriction and stands at B from 331 s to 660 s. At level 0 `R2` enters at `E` at 802 s, when `F1` has left the restriction; at levels 3 and 4 it enters at 260 s and waits at `E`, 40 m before the switch and so inside the safety margin, until `F1` has passed the switch at 733 s, and then at the end of the short block from 743 s to 802 s, reporting its front no further than there, so that `F1` passes the switch (before #1546 its front locked the switch, and `F1` stood at it from 749 s to the end of the run). Both reach their last stop, and they are never in the restriction together |
| `opposing-switch-level-3`, `-4` | trains `F2` on `routeSplit` and `R1` from C to A, both calling at B; `F2` stands at B from 391 s to 721 s, and `R1` waits on `4-B0` 50 m before the switch from 488 s and sets off at 794 s, once `F2` has passed it, then calls at B and reaches A |
| `opposing-branch-level-3`, `-4` | trains `F2` on `routeSplit` and `R2` on `routeBranchIn`; `F2` leaves B at 721 s and waits on its switch section 50 m before the switch from 807 s until `R2` has left the network at E at 840 s, then runs on to D |
| `vc-split-level-3`, `-4` | trains `F1` on `route0` and `F2` on `routeSplit`; at level 4 `F2` stays coupled to `F1` until it falls behind at 547 s, while `F1` passes the switch, and is decoupled at 551 s, the step after the tail of `F1` has passed the switch; `F2` passes it from 552 s, 69 m behind the tail of `F1` at the closest, and runs on to D. At level 3 `F2` stays at least 285 m behind |
| `vc-merge-level-3`, `-4` | trains `R1` on `route1` and `R2` on `routeMerge`; `R1` passes the switch from 393 s to 399 s and `R2` from 407 s; at level 4 `R2` couples to `R1` behind the switch at 493 s and follows it to A |
| `track-closure-level-0`, `-4` | trains `F1` and `F2` with a `track_closure` incident closing `4-B0` and `5-B0` from 400 s to 1000 s; both trains are held before the closed stretch and recover after 1000 s with delays recorded |
| `track-closure-at-b-level-0`, `-4` | the same trains and closure from 200 s to 800 s, before `F1` brakes for B, where `4-B0` starts; `F1` stops at the end of authority of the closure, at B, from 451 s at level 0 and 331 s at level 4, stands there as at any stop and leaves at 801 s, after the closure, with its arrival and departure at B; `F2` waits behind it and calls at B after it |
| `speed-restriction-level-0` | trains `F1` and `F2` with a `speed_restriction` of 40 km/h on `4-B0` and `5-B0`, from B at 8 km to 12 km, for the whole run; `F1` leaves B at 660 s, runs at 40 km/h (11.11 m/s) until its tail has left `5-B0` and reaches C at 1183 s instead of 933 s, with the restriction as its direct incident from 662 s. `F2`, held behind `F1` at level 0, calls at B from 866 s and reaches C at 1449 s instead of 1150 s |
| `breakdown-end-at-b-level-0` | trains `F1` and `F2` with a breakdown of `F1` from 200 s to 700 s that ends its run at its next station; `F1` stops at B at 331 s, stands there on its track until 700 s and then leaves the network, with no times at C. Its blocking times of `3-B0` and `4-B0` end when it leaves. `F2` waits at the signal at 6 km from 536 s to 701 s, calls at B from 805 s and runs on to C |
| `breakdown-end-repeat-level-0` | `F1` repeats every 350 s, three times, with a breakdown of every occurrence from 200 s to 700 s that ends the run at the next station; `F1-1`, which runs at 200 s, stands at B until 700 s and leaves, `F1-2`, which enters at 410 s during the breakdown, ends its run at B at 809 s and leaves after its dwell, and `F1-3`, which enters at 760 s after the breakdown, calls at B and leaves it at 1360 s as timetabled |
| `breakdown-end-before-zone-level-0` | a single-track restriction from 5-B0 to 6-B0, just past B, and a breakdown from 200 s to 1300 s that ends the run of `F1` at B; `F1` stands at B past its timetabled departure until 1300 s without asking for the restriction, so `R1`, from C from 800 s on `routeCB`, crosses it and reaches B at 1071 s |
| `closure-past-run-end-level-0` | trains `F1` and `F2`, a measure at 30 s that ends the run of `F1` at B, a `track_closure` incident closing `4-B0` and `5-B0` from 90 s to 700 s, which starts at B, past the end of the run of `F1`, and a single-track restriction from `2-B0` to `3-B0`, which ends at B; `F1` asks for the restriction after 90 s and crosses it without waiting, reaches B at 451 s and leaves the network at 511 s, while `F2`, which runs on into the closure and could not clear the restriction, is kept out until 702 s and reaches C at 1306 s. The test checks that `F1` reaches B before the closure ends and that `F2` enters after it |
| `closure-past-run-end-queue-level-0` | the same trains, measure and closure with a single-track restriction over `2-B0` alone, so that `3-B0` has room for one train before the closure; `F1`, which leaves the network at B, does not count as queued there, so `F2` enters behind it at 200 s instead of after it has left, and calls at B from 716 s, after the closure. The test checks that `F2` enters before `F1` leaves |
| `turnaround-level-0`, `-4` | trains `TA` (A to B on `routeAB`, arriving at 340 s) and `TB` (B to A on `routeBA`, leaving at 800 s), with a rolling stock connection at B and the default turnaround of 420 s; `TA` arrives at 331 s, hands over at 363 s once its dwell is over, and `TB` stands on the same sections until it leaves on time at 800 s; the test checks in every step that one train stands at B and that the sections under it stay occupied |
| `turnaround-late-level-0` | the same trains with `TA` limited to 60 km/h, so that it arrives at 558 s, 218 s late; `TB` is ready at 978 s and leaves 178 s late, the delay less the slack of 40 s |
| `turnaround-occurrences-level-0` | `TA` and `TB` repeat every 1100 s, twice, and the connection names occurrence 2 only; `TA-1` leaves the network at B and `TB-1` enters there on its own at 770 s, while `TA-2` hands over to `TB-2`, which leaves on time at 1900 s |
| `turnaround-shared-level-0`, `-4` | the turn moves to station `T` at 9 km, in the middle of `4-B0`: `TA` runs on `route0` and ends its run at `T`, and `TB` starts there, so both stand on `4-B0`; `TA` arrives at 358 s and hands over at 390 s, and `4-B0` stays occupied on both routes from 308 s until `TB` has left it at 856 s; at level 4 the authorities of `TA` do not keep `TB` out |
| `turnaround-switch-level-0` | `TA` and `TB` as in `turnaround-level-0`, with the timetable switch `switch-tb` to the variant `tb-off`, which replaces `TB` and runs no service, from 600 s to 1000 s. It suspends `TB`, due to leave B at 800 s, after `TA` has arrived at 331 s, so the run drops the turnaround: `TA` leaves the network at B at 362 s, which frees the platform, and `TB` is cancelled at 600 s and does not enter. The test checks that the run has no handover |
| `split-level-0`, `-4` | `SA` (A to B on `routeAB` with two units, arriving at 390 s) splits at B into `SB` (front unit, B to C, leaving at 700 s) and `SC` (rear unit, planned at 705 s), with two connections with parts; both enter at 422 s, `SC` 70 m behind `SB`, and `SC` leaves only once `SB` has cleared it: at 712 s at level 0, when the tail of `SB` has left `3-B0`, and at 711 s at level 4, when it is more than the safety margin ahead |
| `split-late-level-0`, `-4` | the same with a breakdown of `SA` from 200 s to 500 s on the way to B, so that both parts leave late by what their slack does not take up |
| `join-level-0`, `-4` | `JB` (A to B, arriving at 391 s) waits at B; `JC` (A to B, leaving A at 420 s) closes up behind it and calls 2 m behind its tail, at no more than 20 km/h from the start of `3-B0` at level 0 and from the safety margin before its stand at level 4; once `JC` has dwelt, `JD` (both units, B to C) is formed and leaves on time at 1500 s |
| `join-late-level-0`, `-4` | the same with a breakdown of `JC` from 500 s to 1100 s, so that `JD` leaves the join time after the arrival of `JC`, late |
| `short-turn-level-0`, `-4` | `TA`, a copy of `F1` from A over B to C, turns at B, its stop in the middle, to continue as `TB`, a copy of `R1` 900 s later, with a turnaround of 120 s (measure `short-turn-b` at 100 s); `TA` does not reach C, `TB` does not call at C, enters only by taking over the train at B, where it has a departure but no arrival, leaves no earlier than 120 s after the arrival and runs to A; at level 4 the authorities of `TA` do not keep `TB` out |
| `short-turn-standby-level-0` to `-5` | `TA` turns at B, as in `short-turn-level-0`, to continue as the standby service `TS`, whose own route and timetable start at B, leaving at 1560 s, and end at A; while dormant `TS` has no position sample, no authority and no single-track reservation; the measure forms it at 100 s, it enters only by taking over `TA` at B, leaves no earlier than 1560 s and 120 s after the arrival, and runs to A; the invariants of the moving block levels are checked at all six levels |
| `short-turn-standby-unused-level-0` | the measure comes at 2399 s, after `TA` has reached C, and is refused with `scene.measure.short_turn.passed`: `TS` stays dormant, never enters and has no result line, and every other line equals that of the run without the measure |
| `short-turn-standby-single-track-level-0`, `-4` | the standby return with the single track of `short-turn-single-track-level-0`: the dormant `TS` holds and reserves no zone, and once formed it enters through the handover and runs to A |
| `short-turn-standby-way-out-level-0`, `-3`, `-4` | the standby return with a single track from 2-B0 to 4-B0, which `TA` holds at B and on which `TS` starts, while `TW` runs from A to P, at 4 km on the way out of the zone toward A, where the measure `end-tw` ends its run: `TS` enters only after `TW` has left the network at P, leaves at 1560 s and runs to A |
| `short-turn-entered-level-0` | `TA` runs 1200 s later, so `TB` has entered when the measure takes effect at 1300 s: the short turn is refused with `scene.measure.short_turn.return_entered` and both trains run as timetabled |
| `short-turn-breakdown-level-0` | `TA` calls at P before B, and a breakdown from 150 s ends its run at P after the measure: the handover is dissolved and `TB` enters at B on its own |
| `short-turn-single-track-level-0`, `-4` | the plain short turn with the single track `2-B0` to `3-B0`, protected by `1-B0` and `4-B0`: `TA` holds it when it stands at B, and `TB` starts on `4-B0`, beyond the sections of `TA`, which the zone closes to its route; it enters through the handover all the same and runs to A |

Every case runs in CTest. They are listed in
`tests/characterization/CMakeLists.txt`, in the order of the table, and each
has a golden file. Any case can also be run by hand with `--case`. Each case is
its own CTest entry and process, labelled `characterization` and `unit`:

```bash
cmake --build build --target test_characterization test_crossover_chain test_signalling_aspects
ctest --test-dir build -L characterization --output-on-failure
```

The service-selection cases set `CaseSpec::virtualCouplingServices` on the scene
before it is prepared. Their `-override-3to4` variants start with level 3 and set
`CaseSpec::signallingLevelOverride` to `SignallingLevelOverride::Level3To4`, so
the real `prepareScene` override builds the run at level 4. Their `-border-3-4`
variants have level 3 from A to 8 km and level 4 from there to C. The golden
header records the selected services and any override, alongside the scene's
levels and border.

`characterization_repeatable` runs several cases in one process and then the
first one again. The two runs of that case must be identical, with no
tolerance. It fails when state from an earlier run leaks into a later one.
The same executable can run any scene directories back to back:

```bash
build/EGTRAIN/QEGTRAIN/tests/characterization/test_characterization \
    --repeat EGTRAIN/QEGTRAIN/Scenes/Paimpol EGTRAIN/QEGTRAIN/Scenes/Assignment_Gvc_Gdg_Ut \
    EGTRAIN/QEGTRAIN/Scenes/Paimpol
```

A step is a scene directory, optionally followed by `#` and a case name. Without
a case name the scene runs as committed.

Three more entries run committed scenes this way: `characterization_repeat_paimpol`
(Paimpol twice, then Assignment, then Paimpol again),
`characterization_repeat_milano_paimpol` (Milano-Brescia and Paimpol, alternating)
and `characterization_repeat_netherlands` (Netherlands, Paimpol, Netherlands, labelled
`slow`). They fail when a run leaves state behind that changes a later run of the
same scene, which is what a change to the arrays of the run can cause. The first
two are labelled `nightly`: the build legs of the CMake workflow leave them out,
because the `--repeat-files` entries below run the same sequences and compare the
same observations, and the [leak check](smoke-tests.md#leak-check) runs them at
night. On a pull request, Paimpol and Milano-Brescia therefore run again only
with the detailed files written: the runs of `--repeat` write no detailed files.

These entries compare the observation of each run: what the test reads from
memory, and the two station statistics files. The other files of a run are not
read. `--repeat-files` runs the steps and compares their observations in the same
way, but every run writes its files into a folder of its own (`run-01`, `run-02`
and so on, in a temporary
folder), and after the last run every distinct step runs once more in a fresh
process of the same executable, with the same working directory and
environment. Every file of every in-process run must then be equal, byte for
byte, to the file of the fresh run of its step, and both must hold the same set
of files. The files are the ones a headless run of the application writes with
`--detailed-trajectories`, including `TrainServicePathDiagram.txt`, which the
test writes after the run as the application does.
`TrainTrajectories/Computing_Times.txt` is the only file
whose content is not compared. It has to exist, but it holds wall-clock timings
and the computation time accumulated over the process, so it differs from run to
run. As with `--repeat`, a step has to appear twice. A difference is reported
with the run, the step, the file and the first differing line, and the folders
of a failed test are kept; the message names them. The fresh run is
`--single STEP --output-dir DIR`, which can also be used by hand. Use a new or
empty folder, because a run replaces only the files it writes.

```bash
build/EGTRAIN/QEGTRAIN/tests/characterization/test_characterization \
    --repeat-files EGTRAIN/QEGTRAIN/Scenes/Paimpol EGTRAIN/QEGTRAIN/Scenes/Paimpol
```

Three entries run this way. `characterization_repeat_files_paimpol` (labelled
`slow`) and `characterization_repeat_files_milano_paimpol` run the sequences of
`characterization_repeat_paimpol` and `characterization_repeat_milano_paimpol`.
`characterization_repeat_files_fixture` runs `sf-forward-level-3` twice,
`single-track-level-4`, and `sf-forward-level-3` again on the line fixture,
which gives an incident and a single-track restriction that no committed scene
has. They fail when a run in a process writes a file that differs from the file
of a fresh process, which is what state left behind by an earlier run can cause
in a file that the entries above never read.

Both modes take `--aspects STEP`, before or after the steps and once for every
step that it checks. The test then fails unless at least one route section leaves
the clear code 270 and returns to it during the first run of that step, which has
to be one of the steps. A later run of the step has the same aspects, or its
observation differs. `characterization_repeat_netherlands` names Netherlands and
`characterization_repeat_files_paimpol` names Assignment.

`test_crossover_chain` is a separate executable, because the harness above is
tied to the line fixture (its length, its block size and the station at 8 km).
It runs the scene `tests/fixtures/scenes/crossovers`: a chain of five tracks
with two crossovers that follow each other directly, so that the second half of
the first crossover and the first half of the second one share one long block.
The rolling stock and the timetable are copied from the line fixture. Platform
B lies inside the second crossover, and `F1` reaches it long before its planned
departure, so `F1` stands in the crossover while `F2` arrives. The geometry is
synthetic. For each of the levels 0, 1, 2 and 5, one CTest entry
(`characterization_crossover_chain_level_0`, `-1`, `-2`, `-5`) sets a
network-wide area of that level and runs train `F1` alone, train `R1` alone in
the opposite direction, and `F1` with `F2` behind it. A train alone has to reach
its last platform and stand only at platforms. The follower has to reach it too,
stay behind the rear of `F1`, and not enter the second crossover while `F1` is
in it. At levels 0, 1 and 2 it also has to wait in the second half of the first
crossover meanwhile; at level 5 it waits further back, in front of the first
crossover, and that is not checked. The levels 3 and 4 are not run, because a
train alone does not stop in front of the second crossover there. The test reads
no golden file. Each level also runs `R1` on a route marked `reversed` with
its sections in reverse order, with the same expectations, and refuses `F1` on
a route marked `reversed` with its sections in forward order with
`scene.route.direction`.

`test_signalling_aspects` is a third executable, because it needs no scene and
no Qt. It builds routes of up to seven sections by hand in the route list of
the run and calls the release and the activation of the mixed signalling
(`releaseMixedSignallingSystem` and `activateMixedSignallingSystem`, in the
order of a step). After a step it writes the code, state, signal speed limit,
speed in braking and exit speed of every section: one line per case, with the
group, the parameters, a `|` and one token
`code:state:signal:braking:exit` per section. The header of the golden file
`tests/characterization/expected/signalling-aspects.txt` explains the fields.
The groups are uniform levels, two levels with a border, three or more levels,
sweeps of a moving train that carry the state from step to step, the release
functions, other signal speeds and a held single-track zone. The cases are in
the file, and the comparison is exact text, without a tolerance. The speed
limits of the sections are numbers of the test, not railway data. The test also
checks, without the golden file, the aspects of one step for every level, the
release of one connected section on two routes of different lengths, the level
mask of a route, and that a step leaves the lists of occupied and connected
sections as they were. A change of the aspect routines that is not
meant to change behaviour has to leave the file as it is. The file has no
`# case:` line and no `# known-wrong:` line, because it is not a case of the
table. It is recorded with `EGTRAIN_UPDATE_EXPECTATIONS=1`, like the others. The
command in "Changing an expectation deliberately" that runs every
characterization test records it too; this command records it alone:

```bash
EGTRAIN_UPDATE_EXPECTATIONS=1 build/EGTRAIN/QEGTRAIN/tests/characterization/test_signalling_aspects \
    --expect EGTRAIN/QEGTRAIN/tests/characterization/expected/signalling-aspects.txt
```

The test does not call diverging switches, double switches, station boundaries,
signal failures or the authorities of levels 3 and 4. Its CTest entry is
`characterization_signalling_aspects`, labelled `characterization` and `unit`.

### Reading a golden file

Golden files are in `tests/characterization/expected/<case>.txt`. Lines starting
with `#` are comments. The header names the case and the run. Every other line is
one fact: some key words, then `name=value` fields.

- `train <id> sample`: time `t` (s), route position `x` (m) and speed `v` (m/s),
  every 60 s from the first to the last step the train is in the network.
- `train <id> stop`: a stretch of at least 5 s below 0.001 m/s, with its first and
  last step, position and `dwell` (last minus first step).
- `train <id> braking`: the last step at the speed before a stop that is
  followed by a continuous speed decrease down to that stop.
- `separation <lead>><follower>`: the smallest distance between the rear of the
  leading train and the head of the one behind it, and when. Negative means
  overlap.
- `aspect <route> <section>`: the signal aspect code of the section as `step:code`
  at every change, starting at step 0 (270 clear, 180, 75, 0 stop, 751 BACC).
- `result`, `run_result`, `network`: timetable and run results as the application
  reports them. `n/a` means the value is not available.
- `blocktime`: the blocking-time records of a train.
- `capacity_pair <leader> <follower>` and `capacity_resource <section>`: what
  `analyzeCapacity` and `analyzeAreaCapacity` report for the two trains of a
  case, with all sections of their route as the area and a period of 3600 s,
  the default of the capacity dialog. Only the cases `follow`, `sf-forward`,
  `sf-reverse`, `sf-adjacent`, `sf-staggered`, `sf-last` and `sf-first` at the
  levels 0 and 2 have them, and only when both trains have complete blocking
  times; `F2` is still in `7-B0` when `sf-adjacent-level-0` ends, so that case
  has none. The pair line gives `min_headway` (s) with the sections that govern
  it, `cycle` (s) and `cycle_pct` (percent of the period) from the first train
  to the second after compression, whether the compressed trains overlap
  (`conflict_free`), and the sections where they touch (`critical`). Each
  resource line gives the number of trains and occupations of a section, the sum
  of the occupation times (`occupation`, s), their union (`union`, s),
  `occupation_pct`, and `governing=1` for the section with the largest sum. The
  values cover these two trains only, not the capacity of the line.
- `incident`, `boundary`, `authority`: the incident definition, and for the steps
  just before and after its start and end, how many signal-failure authorities
  exist and which sections are blocked.
- `measure <id> <train>` and `vc_notice <train>`: only in a run with dispatching
  measures. A measure line gives the step at which the measure took effect and its
  effect on the train, as the results show it, and `source=timetable_switch` for
  the cancellations of a timetable switch; the notices are the virtual coupling
  messages of the run, with their step and text.
- `vc_notice`: in the `vc-*` cases, each virtual coupling notice of the run
  (**Virtually coupled**, **Unintentional decoupling**, **Decoupled**) with its
  step, its train and its text, spaces written as `_`.
- `train <id> destination_termination`: only for a train that a breakdown with
  `terminate_at_destination` targets; `terminated=1` when it reached the end of
  its route.
- `stats`: the rows of `TrainTrajectories/Stats_Stations.txt`, which holds six
  significant digits. An early arrival counts there as a delay of 0 in the
  total and in `N_StopTrains`. The average and deviation cover the delayed
  trains only.
- `handover <from> <to>`: each rolling stock handover of the run, with its
  state, the step of the handover, the arrival of the arriving train, the time
  at which the train is ready to leave, the departure of the leaving train as
  the timetable results give it (`firstDepartureSeconds`), and the delay passed on (`SimulationRun::handovers`). The `turnaround-*` and `short-turn-*`
  cases have them, and the `split-*` and `join-*` cases one line for each part
  of a split, and the arriving trains of a join joined by `+`.
- `short_call <train>`: the stop where a train calls short of the stop node, the
  route position where it stands, and the train that it stands behind; the
  `split-*` and `join-*` cases have them.
- `signed_stats`: the same rows of `TrainTrajectories/Pos&Neg_Stats_Stations.txt`,
  where early arrivals are negative delays.
- `delay_summary <arrival|departure> <station|network>` and `delay_input <train>`:
  what `summarizeDelays` reports for the timetable results of the run and the
  entrance delay of each train, with the thresholds 0, 60, 180 and 300 s (a call
  is later only when it is strictly later). A row counts its calls by status
  and by early, on time and late, and gives sum, mean, minimum and maximum over
  the calls that have a delay; `n/a` means no call has one, never 0. Only the
  cases `entrance-delay-f2-level-0`, `breakdown-f1-level-0`, `turnaround-*`, `short-turn-*`, `split-*` and `join-*`
  have them. A
  `delay-pair-<incident case>.txt` file comes from `test_characterization
  --pair <baseline case> <incident case>`, which runs both cases in one process.
  It holds the same lines for both runs, with `baseline` or `incident` after the
  key, and the lines of `compareAgainstBaseline`: `delay_compare status`, one
  `delay_compare diagnostic` for every reason a baseline does not fit, a
  `delay_compare occurrence` line per train (entrance delay, direct evidence,
  final call, additional delay and `secondary`), a `delay_compare call` line per
  call and a `delay_compare total`. Its CTest entry is
  `characterization_delay_pair_<incident case>`.
- `pax <id> state`: changes in network membership, status, active journey and trip,
  waiting station and platform, awaited and boarded trains, and arrival station.
- `gui_platform <station> <platform>`: changes in the ordered passenger IDs sent
  to the window; `-` means empty. `count` follows when the number of waiting
  passengers differs from the list. `left_behind`, `missed_train`, `new_route`
  and `no_service` follow when some of them wait because a full train or a
  shortened dwell left them behind, because they missed their train, on a new
  route, or with no train to their destination.
- `gui_passenger <id>`: changes in status, waiting platform, next train and next
  destination sent to the window, and `no_service=1` while the passenger waits
  with no train.
- `onboard <train>`: changes in onboard count and capacity sent to the window.
- `journey <passenger> <journey>` and `trip <passenger> <trip>`: final start and
  completion flags, actual times and arrival delay, plus walking and waiting
  times for journeys. Passenger times are absolute seconds of the day; trace
  `t` values are steps of the run.
- `file PassengerStatus.txt`, `file JourneyDelays.txt`, `file PassengerJourneys.txt`,
  `file StationStops.txt` and `file ODSummary.txt`: every line of the five
  passenger files, as whitespace separated tokens.

The harness does not read `PassengerEvents.txt`, so the passenger history does
not change the golden files. Every case checks instead that the number of
`missed` events after a `boarded` event in a journey equals
`Journey::MissedConnections`. `characterization_passenger_events`
(`test_characterization --fixture DIR --passenger-events`) checks the whole
event sequence of chosen passengers of the passenger cases, through a refusal,
a missed train and a missed connection, a change of trains, a switch to an
earlier plan, a breakdown, a breakdown that ends the run at a station, a
cancelled service, a train that a timetable switch suspends, a wait at the entrance of a full platform, a journey without
a route that leaves at once, a wait with no train that ends when the passenger
gives up (`pax-noroute-wait`), one that ends when a route opens
(`pax-noroute-opens`), a held connection and the plans by cost of
`pax-live-transfer-penalty` and `pax-live-crowded`. Three cases run only
there, without a golden file: `pax-hold-late-threshold` is `pax-hold-connection`
with a late threshold of 60 s, which `Q3` passes while `t1` still walks to it,
and `pax-hold-late-train` has a late threshold of 30 s and `Q1` held at P until
784 s, so that `Q3` is late when `t1` alights from `Q1`. In both `t1` keeps its
plan and boards the held `Q3`. `pax-hold-weighted` is `pax-hold-late-threshold`
with a transfer penalty of 60 s, so that `t1` compares plans by
their cost: it keeps the plan, whose connection `Q3` may still hold when `t1`
alights from `Q1`, and boards the held `Q3` after it is late.

Passenger traces store the first snapshot and print only later changes, in step
order. Passenger windows have equal ends, so no golden depends on the seed.

At a transfer the passenger waits on the platform where the next train stops
and can board it once the walking time has passed. With `PAX_GUI` off the persistent platform lists stay empty. The snapshot
part for passengers who just left never matches when the base time is at or
above the horizon. A station with platforms on two nodes of one route has one
timetable point per node; result rows and statistics read the one of the platform
where the train calls.

Both station statistics files take the arrival of a stop from its timetable
point, the arrival that `TimetablePoints.txt`, the timetable results, the
diagrams and the CSV export report, so a `result` line and a station row show
the same delay. A train that did not reach a stop, and a stop without a planned
arrival, have no delay and are counted in neither file. A stop with no timetable
point keeps the arrival recorded during the run. A station row without such a
train holds `-1` in the average, deviation, maximum, cumulative and percentage
columns and 0 in `Total_Delay` and the train counts. The `Final_Station` row is
the same statistic over the last stop of each train whose last stop is counted;
when no last stop is counted it holds the values of a row without a counted train. The first station of the network has no row and
is not in `TOTALS`; its calls can still be the last stop of a train and so enter
`Final_Station`. See [Delay analysis](../guides/delay-analysis.md#the-station-statistics-files).

Integers and strings must match exactly. Floats match within an absolute
tolerance of 1e-4 and a relative tolerance of 1e-9, and the statistics rows
within 1e-5 relative. A failure prints the first 20 differing lines with the
expected and the actual line, and writes the actual output to
`<case>.actual.txt` in the test's build directory.

Each run also checks facts that do not come from the golden file, so a
re-recorded golden cannot hide them: speed never above the 36.11 m/s limit, no
backward movement, acceleration and braking within what the rolling stock can do,
no faster run to station B than the top speed allows (in a stub case only for a
train that starts before B), planned dwell and departure times kept, stops only at a platform, a
block boundary, behind another train or where a breakdown holds the train (behind another train with the `dynamic`
safety margin up to the largest position errors further back), no overlap of two trains, at level 3 and 4 no
train closer to the tail of the train ahead on its route than the safety margin (`end_of_authority_margin_m`), and in every
station row of `stats` and `signed_stats` a `Total_Delay` and an `N_StopTrains`
that equal the sum and the number of the arrival delays of its `result` lines
(only the late ones in the sum for `stats`). In a `vc-split-*` or `vc-merge-*` case the two trains are
checked for overlap and the margin only while the second train is on `B0`,
whichever of them is ahead, and a stop counts as behind the other train only
there. At level 4 in a `vc-*` case with an incident, a
train that is coupled when the incident starts must be coupled again at some
time after it ends. In the `vc-services-*` cases both trains must reach C. With
only one service selected, neither train may enter the coupling phase,
following mode or unintentional decoupling at any step, and every coupling
notice list must stay empty. With both services selected, `F2` must follow `F1`
at some step and the run must contain a **Virtually coupled** notice. These
checks apply to level 4, the 3-to-4 override and the level 3/4 border.
At levels 3 and 4, and in the `split-*` and `join-*` cases at every level,
every step of a case without a known wrong result also passes the checks of
`VirtualCouplingInvariants`, described in
[virtual coupling](../architecture/virtual-coupling.md#invariants). The checker
lets a rear part of a split stand behind the parts ahead of it until it leaves
its first stop, and a train on a clear join approach come closer to its partner
than the safety margin; the separation check lets these trains stand right
behind each other, but never overlap.
In `vc-service-dwell-level-4`, `vc-end-at-b-level-4` and
`vc-breakdown-end-at-b-level-4` `F2` couples to `F1` before B, is never coupled to `F1` while `F1` dwells at a stop or
after it has left the network, and both trains reach their last stops; so does
`F2` in `vc-hold-connection-level-4` and `vc-dwell-control-level-4`. In these
two and in `vc-hold-follower-level-4`, at the end of the step before the
measure that holds a train at B is taken, `F2` is coupled to `F1` (when `F1` is
held), or follows it after the unintentional decoupling while it brakes for its
own stop (when `F2` is held). `F2` couples to `F1` again, and only once the held
train has left B. The `measure_follower` line of each
measure gives the state of `F2` at the end of the step before the measure was
taken and at the end of that step. In an
`opposing-entry-*` or `opposing-approach-*` case `R1` enters only after `S1`
has left the network, and both trains reach their last stops; in an
`opposing-junction-*`, `opposing-switch-*` or `opposing-branch-*` case both
trains reach their last stops, and the stop of the waiting train 50 m before
the switch counts as a permitted stop. In the `vc-split-*`, `vc-merge-*`,
`opposing-junction-*`, `opposing-switch-*` and `opposing-branch-*` cases every switch lock lies at the
switch, at 9.5 km on `B0` or 9.55 km on `B1`. In a `single-track-*` case `S1` and
`R1` are never inside the restricted section at the same time. In a stub case
both trains reach their last stop and are never inside the stub together. The
terminating running approaches also must all reach their last stop, and every
running case checks opposing zone overlap at every shared step. In
`stop-before-zone-level-0` both trains reach their last stop, and `R1` reaches
B before `F1` leaves it. In an `sf-passed-station-*` case and in
`sf-other-platform-level-none` both trains reach their last stop. In a
`closure-lift-*` case all three trains reach their last stop, no two of them
overlap anywhere on the shared track, and stops count as on a block boundary at
every kilometre. In `loop-cross-beyond-runs-level-0` `East` reaches P before
`West` leaves L, the two are never inside the first restriction together, and
stops count as on a block boundary at every kilometre. A case
without a signalling area is not checked for overlap or for the single-track
section: a scene without a signalling level does not separate trains, and
validation warns about it (`scene.signalling.level.missing`,
`scene.single_track.no_effect`).
The `-level-none` goldens therefore show trains at one position.
In the passenger cases the journeys with a missed connection, which the
passenger step counts during the run, must match the case table: one missed
connection of `t1.1` in `pax-live-missed` and `pax-live-missed-gui1`, where
`t1` rides `Q1` to B and misses the change to `Q3`, and none in the other
cases. Their passengers plan again at their origin, after a full train refused
them, to take a train that stands at their platform or to leave a late train
for an earlier route, and none of that is a missed connection.

`test_rollingstockhandover` also turns a train short at Tregonneau_Squiffiec,
a crossing station of Paimpol, with three passengers in place of the demand:
from the scenario, from the same measure taken by hand during the run, and
with a return train that starts at the station. It checks that the platform is
occupied without a gap from the arrival until the return leaves, that the
return leaves no earlier than the turnaround after the arrival, that the
passenger on board alights at the station and plans again, and that a passenger
who waits for the return at one of its stops before the station plans again.
When the return starts at the station, a passenger who comes there after the
turn boards it.
The measure taken by hand is offered by the window's list of short turns and
saves to a scenario that validates.

The signal states that the simulation hands to the window are checked at every
step of every case against the section codes of all routes. There must be one
entry per section and direction. Its code is the most restrictive code of the
route copies of the section (0, 751, 75, 180, 270 in that order). Its level is
the signalling level of the section, or none. Its failed flag is set exactly
from the start to the end of a signal failure.

The standby cases also record `standby <train> formed_at=<step>|never`.
The step is when the short turn formed the train, before its handover entry;
there must be no active trajectory sample before it. `never` means that the
train stayed dormant throughout the run.

`test_virtual_coupling` also checks approaches at level 4 with a margin that
grows with speed: uncoupled followers with time gaps of 3, 6 and 20 s, a
coupled follower with a 3 s gap, relative braking with equal and unequal
brakes, and a stop behind a held leader with an uncoupled and with a coupled
follower. Every step must keep the runtime margin, whose braking part compares
speeds at no more than the leader's speed, within the 2 mm stop tolerance. The
existing braking-feasibility and minimum-separation checks also apply. Each case checks
the acceleration in its own window: from the end of the leader's speed
restriction at 600 s to 800 s for the slowed leader, and the two minutes of the
hold, 420 to 540 s, for the held leader. A window must contain no switch
between traction and braking in which both steps change the speed by more than
0.05 m/s; the coupled 3 s case behind the slowed leader permits one switch from
traction to braking. These checks do not depend on golden files.

With the `dynamic` margin it runs four more groups of pairs, also without
golden files:

- behind a leader that slows down, is held by a breakdown or dwells at B, at
  levels 3 and 4, with weaker brakes, longer delays and larger errors: once the
  follower has its margin, it is never inside it by more than what the margin
  and the gap change in that step, and behind the leader at its speed it brakes
  with no more than half its service deceleration;
- behind a leader that brakes no harder in an emergency than in service and that
  a breakdown stops from 100 km/h: the follower never comes closer than the
  authority margin plus the errors of the two positions, and it is inside the
  whole margin by no more than it runs in one step;
- on gradients, with a leader that stops near a change of gradient or before a
  split: the follower never comes closer than the margin of two standing trains;
- behind a leader at a constant speed, without the share of the distance in the
  odometer error: a control delay of 6 s instead of 1 s adds 5 s to the headway
  and a communication delay of 3 s instead of 1 s adds 2 s, and without errors
  and delays, with emergency brakes as strong as the service brakes, the
  follower stays within 2 m of the run with `relative_braking` and no delay.

`characterization_dynamic_margin` (`test_characterization --fixture DIR
--dynamic-margin`) runs every case of the table with a section at level 3 or 4
once more with the `dynamic` margin in place of its own. It has no golden files:
the invariants above must hold at borders, splits, merges and joins, on reversed
routes, and with incidents and measures.

### Changing an expectation deliberately

Run the case with the update switch, then review the diff before committing:

```bash
EGTRAIN_UPDATE_EXPECTATIONS=1 ctest --test-dir build -L characterization
git diff EGTRAIN/QEGTRAIN/tests/characterization/expected
```

To run one case directly, call the executable:

```bash
EGTRAIN_UPDATE_EXPECTATIONS=1 build/EGTRAIN/QEGTRAIN/tests/characterization/test_characterization \
    --fixture EGTRAIN/QEGTRAIN/tests/fixtures/scenes/line \
    --expect EGTRAIN/QEGTRAIN/tests/characterization/expected --case follow-level-3
```

The switch rewrites the golden file and passes. It is refused when the `CI`
environment variable is set, and it writes nothing when a check above fails.
Read the whole diff and check that every changed number is a consequence of the
change you made and still physically plausible. Commit the new golden file in
the same commit as the behaviour change and give the reason in the commit
message. Do not edit the scene fixture to make a case pass. Changing it changes
every golden file, so add a service or scenario instead.

### Known-wrong behaviour

Behaviour that is known to be wrong can be pinned and marked. The golden file
still pins it, so a refactor cannot change it unnoticed. The golden header
carries `# known-wrong: #<issue> <reason>` and the case table carries the same
text. The test fails when the two differ and prints `KNOWN-WRONG #<issue>` on
every run. A marked case is exempt from the checks on stops, separation and
timetable. The change that fixes the bug updates the golden file and removes the
marker in one commit. The markers are in the `kKnownWrong` table of
`test_characterization.cpp`. List the marked cases with:

```bash
grep -rn "known-wrong: #" EGTRAIN/QEGTRAIN/tests/characterization/expected
```

No case carries a marker. The table is empty, every golden header says
`# known-wrong: none`, the grep lists nothing and the checks apply to every case.

## Split and join reversal regressions

`test_splitjoin` also runs a split and a join at a stub terminus at fixed-block
level 0 and moving-block level 4. The fixture ends 20 m beyond B, with the
leaving routes returning to A. Three distinct unit lengths and an asymmetric
two-unit part check composition order across reversal. The tests check physical
arrival-tail to departure-head mapping, split departure order and the rear-part
gate, the 2 m join gap, and departure after all parts are ready.
They use the same per-step overlap, section-sharing and moving-block invariants
as the same-direction tests. Mixed arrival and mixed departure directions
remain errors. Existing characterization expected files stay unchanged.

A builder regression also accepts a reversing departure whose shared physical
arcs belong to a compound switch section, and rejects one whose route changes
under the standing body. A coordinate regression covers kilometre-reference
jumps, both mapping directions, and missing or cut-away physical positions.

The reversing split also runs in the other arrival direction with two stop
nodes on the same platform. It checks that the stop cache retains the resolved
node and that physical body positions survive the handover at levels 0 and 4.
Two further switch-section regressions check that a bystander train on the
other branch of a compound switch section delays handover until clear, and that
a reversing split whose parts leave on different routes sharing a switch still
holds the diverging rear part until the front part clears the shared block.

A three-part reversing split checks that the parts cover the arriving body in
reverse part order and leave one after the other. A reversing join whose closing
train is held a few metres short of its call, with its tail beyond the switch
where the leaving route turns off, checks that the join is dissolved with its
reason and that every train then finishes on its own. Two same-direction
regressions cover what the reversal work changed for every handover: a split
whose front part leaves over a switch section above the block of the rear part
takes over that switch section, and the rear part waits until the front part has
left every section connected to the section of its head; and a join on reversed
routes whose arriving trains stand on two tracks of one platform is refused with
`scene.native.connection.join_track`, also where the arcs of the two tracks lie
at the same distances from the station.
