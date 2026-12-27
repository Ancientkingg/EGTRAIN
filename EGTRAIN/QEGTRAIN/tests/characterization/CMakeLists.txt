# Behaviour characterization of the simulation core. One executable drives the
# real DispatchController in-process; each case is its own CTest entry.
add_executable(test_characterization ${SRC_DIR}/tests/characterization/test_characterization.cpp)
target_link_libraries(test_characterization PRIVATE egtrain_dispatch egtrain_diagrams egtrain_sim Qt::Core Qt::Gui Qt::Widgets Qt::Charts)

set(EGTRAIN_CHARACTERIZATION_FIXTURE ${SRC_DIR}/tests/fixtures/scenes/line)
set(EGTRAIN_CHARACTERIZATION_EXPECTED ${CMAKE_CURRENT_SOURCE_DIR}/expected)

# Cases that run in CTest, in the order of the table in
# test_characterization.cpp. Each has a golden file in expected/.
set(EGTRAIN_CHARACTERIZATION_CASES
	single-train
	follow-level-none
	follow-level-0
	follow-level-1
	follow-level-2
	follow-level-3
	follow-level-4
	follow-level-5
	sf-forward-level-none
	sf-forward-level-0
	sf-forward-level-1
	sf-forward-level-2
	sf-forward-level-3
	sf-forward-level-4
	sf-forward-level-5
	sf-reverse-level-none
	sf-reverse-level-0
	sf-reverse-level-1
	sf-reverse-level-2
	sf-reverse-level-3
	sf-reverse-level-4
	sf-reverse-level-5
	sf-adjacent-level-none
	sf-adjacent-level-0
	sf-adjacent-level-1
	sf-adjacent-level-2
	sf-staggered-level-none
	sf-staggered-level-0
	sf-staggered-level-1
	sf-staggered-level-2
	sf-last-level-none
	sf-last-level-0
	sf-last-level-1
	sf-last-level-2
	sf-first-level-none
	sf-first-level-0
	sf-first-level-1
	sf-first-level-2
	sf-entered-level-none
	same-entry-level-none
	same-entry-level-0
	same-entry-level-1
	same-entry-level-2
	same-entry-level-3
	same-entry-level-4
	same-entry-level-5
	entry-order-level-0
	entry-order-level-1
	entry-order-level-2
	sf-late-level-none
	sf-late-level-0
	sf-late-level-3
	sf-retarget-level-0
	sf-passed-station-level-none
	sf-passed-station-level-0
	sf-other-platform-level-none
	late-leader-level-3
	late-leader-level-4
	catch-up-level-3
	catch-up-level-4
	skip-stop-level-0
	single-track-level-none
	single-track-level-0
	single-track-level-1
	single-track-level-2
	single-track-level-3
	single-track-level-4
	single-track-level-5
	single-track-follow-level-3
	single-track-follow-level-4
	stub-departure-first-level-0
	stub-arrival-first-level-0
	stub-tie-level-0
	stub-tie-level-1
	stub-tie-level-2
	stub-tie-level-3
	stub-tie-level-4
	stub-tie-level-5
	running-tie-level-0
	running-forward-first-level-0
	running-reverse-first-level-0
	running-follower-level-0
	running-through-level-0
	stub-breakdown-level-0
	stub-zero-level-0
	running-tie-level-1
	running-forward-first-level-1
	running-reverse-first-level-1
	running-follower-level-1
	running-through-level-1
	stub-zero-level-1
	running-tie-level-2
	running-forward-first-level-2
	running-reverse-first-level-2
	running-follower-level-2
	running-through-level-2
	stub-zero-level-2
	running-tie-level-3
	running-forward-first-level-3
	running-reverse-first-level-3
	running-follower-level-3
	running-through-level-3
	stub-zero-level-3
	running-tie-level-4
	running-forward-first-level-4
	running-reverse-first-level-4
	running-follower-level-4
	running-through-level-4
	stub-breakdown-level-4
	stub-zero-level-4
	running-tie-level-5
	running-forward-first-level-5
	running-reverse-first-level-5
	running-follower-level-5
	running-through-level-5
	stub-zero-level-5
	stop-before-zone-level-0
	closure-lift-level-0
	closure-lift-level-1
	closure-lift-level-2
	loop-cross-beyond-runs-level-0
	border-0-2-fwd
	border-0-2-rev
	border-2-0-fwd
	border-2-0-rev
	border-0-3-fwd
	border-0-3-rev
	border-0-1-fwd
	border-0-2-near-fwd
	border-0-1-near-fwd
	pax-board-gui0
	pax-board-gui1
	pax-full-gui0
	pax-full-gui1
	pax-transfer-gui0
	pax-transfer-gui1
	pax-live-direct
	pax-closure-at-b
	pax-live-transfer
	pax-live-full
	pax-fixed-missed
	pax-live-noroute
	pax-noroute-wait
	pax-noroute-opens
	pax-live-missed
	pax-live-full-gui1
	pax-live-missed-gui1
	pax-live-slowed
	pax-live-breakdown
	pax-live-late
	pax-live-onboard
	pax-breakdown-wait
	pax-breakdown-terminate
	pax-signal-failure-change
	pax-cancel-from-b
	pax-cancel-complete
	pax-switch-suspended
	pax-switch-announce
	pax-switch-announce-start
	pax-switch-announce-default
	pax-platform-limit
	pax-hold-connection
	pax-hold-late-feeder
	pax-hold-feeder-only
	pax-breakdown-end-at-b
	pax-dwell-control-off
	pax-dwell-control-on
	pax-dwell-control-scope
	pax-live-transfer-penalty
	pax-live-crowded
	pax-mass
	pax-mass-brakes-adapt
	entrance-delay-f2-level-0
	breakdown-f1-level-0
	breakdown-line-speed-level-0
	breakdown-line-speed-level-3
	breakdown-line-speed-level-4
	breakdown-pass-station-level-0
	breakdown-stop-approach-level-0
	cancel-from-b-level-0
	cancel-from-b-level-4
	cancel-before-entry-level-0
	timetable-switch-level-0
	timetable-transition-end-level-0
	timetable-handover-level-0
	timetable-handover-off-level-0
	vc-breakdown-hold-level-3
	vc-breakdown-hold-level-4
	vc-breakdown-slow-level-3
	vc-breakdown-slow-level-4
	vc-signal-failure-level-3
	vc-signal-failure-level-4
	vc-services-leader-only-level-4
	vc-services-leader-only-override-3to4
	vc-services-leader-only-border-3-4
	vc-services-follower-only-level-4
	vc-services-follower-only-override-3to4
	vc-services-follower-only-border-3-4
	vc-services-both-level-4
	vc-services-both-override-3to4
	vc-services-both-border-3-4
	vc-time-gap-level-3
	vc-time-gap-level-4
	vc-relative-braking-level-4
	vc-dynamic-margin-level-3
	vc-dynamic-margin-level-4
	vc-dynamic-convoy-level-4
	vc-weak-brake-fixed-level-4
	vc-weak-brake-time-gap-level-4
	vc-service-dwell-level-4
	vc-end-at-b-level-4
	opposing-entry-level-3
	opposing-entry-level-4
	opposing-approach-level-3
	opposing-approach-level-4
	opposing-junction-level-3
	opposing-junction-level-4
	single-track-junction-level-0
	single-track-junction-level-3
	single-track-junction-level-4
	opposing-switch-level-3
	opposing-switch-level-4
	opposing-branch-level-3
	opposing-branch-level-4
	vc-split-level-3
	vc-split-level-4
	vc-merge-level-3
	vc-merge-level-4
	vc-track-closure-level-3
	vc-track-closure-level-4
	vc-speed-restriction-level-3
	vc-speed-restriction-level-4
	vc-single-track-level-3
	vc-single-track-level-4
	vc-weak-follower-level-4
	vc-border-4-3
	vc-border-4-0-4
	vc-border-4-0-4-free
	vc-border-4-0-4-stop-b
	vc-track-closure-forever-level-4
	vc-downhill-hold-level-0
	vc-downhill-hold-level-3
	vc-downhill-hold-level-4
	vc-breakdown-end-at-b-level-4
	vc-follower-ends-at-b-level-4
	vc-hold-connection-level-4
	vc-dwell-control-level-4
	vc-hold-follower-level-4
	track-closure-level-0
	track-closure-level-4
	track-closure-at-b-level-0
	track-closure-at-b-level-4
	speed-restriction-level-0
	breakdown-end-at-b-level-0
	breakdown-end-repeat-level-0
	breakdown-end-before-zone-level-0
	closure-past-run-end-level-0
	closure-past-run-end-queue-level-0
	turnaround-level-0
	turnaround-late-level-0
	turnaround-occurrences-level-0
	turnaround-level-4
	turnaround-shared-level-0
	turnaround-shared-level-4
	turnaround-switch-level-0
	split-level-0
	split-level-4
	split-late-level-0
	split-late-level-4
	join-level-0
	join-level-4
	join-late-level-0
	join-late-level-4
	short-turn-level-0
	short-turn-level-4
	short-turn-entered-level-0
	short-turn-breakdown-level-0
	short-turn-single-track-level-0
	short-turn-single-track-level-4
	short-turn-standby-level-0
	short-turn-standby-level-1
	short-turn-standby-level-2
	short-turn-standby-level-3
	short-turn-standby-level-4
	short-turn-standby-level-5
	short-turn-standby-unused-level-0
	short-turn-standby-single-track-level-0
	short-turn-standby-single-track-level-4
	short-turn-standby-way-out-level-0
	short-turn-standby-way-out-level-3
	short-turn-standby-way-out-level-4)

foreach(case IN LISTS EGTRAIN_CHARACTERIZATION_CASES)
	add_test(NAME characterization_${case}
		COMMAND test_characterization
			--fixture ${EGTRAIN_CHARACTERIZATION_FIXTURE}
			--expect ${EGTRAIN_CHARACTERIZATION_EXPECTED}
			--case ${case}
		WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
	list(APPEND EGTRAIN_CHARACTERIZATION_TESTS characterization_${case})
endforeach()

# Each pair is a baseline case and an incident case, written baseline|incident. The pair runs both in one process and
# pins the delay analysis of each run and the comparison of the incident run with the baseline. The golden file is
# expected/delay-pair-<incident case>.txt.
set(EGTRAIN_CHARACTERIZATION_DELAY_PAIRS
	follow-level-none|sf-forward-level-none
	follow-level-3|sf-forward-level-3
	follow-level-0|sf-forward-level-0
	follow-level-0|sf-adjacent-level-0
	follow-level-0|entrance-delay-f2-level-0
	follow-level-0|breakdown-f1-level-0)
foreach(pair IN LISTS EGTRAIN_CHARACTERIZATION_DELAY_PAIRS)
	string(REPLACE "|" ";" pair_cases "${pair}")
	list(GET pair_cases 0 pair_baseline)
	list(GET pair_cases 1 pair_incident)
	add_test(NAME characterization_delay_pair_${pair_incident}
		COMMAND test_characterization
			--fixture ${EGTRAIN_CHARACTERIZATION_FIXTURE}
			--expect ${EGTRAIN_CHARACTERIZATION_EXPECTED}
			--pair ${pair_baseline} ${pair_incident}
		WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
	list(APPEND EGTRAIN_CHARACTERIZATION_TESTS characterization_delay_pair_${pair_incident})
endforeach()

# The events that the passenger history records for chosen passengers of the passenger cases. No expected file; the
# sequences are in the test.
add_test(NAME characterization_passenger_events
	COMMAND test_characterization --fixture ${EGTRAIN_CHARACTERIZATION_FIXTURE} --passenger-events
	WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
list(APPEND EGTRAIN_CHARACTERIZATION_TESTS characterization_passenger_events)

# The same scene sequence runs in one process, the first case again at the end,
# and both runs of it must be identical.
add_test(NAME characterization_repeatable
	COMMAND test_characterization --repeat
		"${EGTRAIN_CHARACTERIZATION_FIXTURE}#follow-level-3"
		"${EGTRAIN_CHARACTERIZATION_FIXTURE}#single-track-level-1"
		"${EGTRAIN_CHARACTERIZATION_FIXTURE}#sf-forward-level-0"
		"${EGTRAIN_CHARACTERIZATION_FIXTURE}#single-train"
		"${EGTRAIN_CHARACTERIZATION_FIXTURE}#sf-reverse-level-3"
		"${EGTRAIN_CHARACTERIZATION_FIXTURE}#late-leader-level-4"
		"${EGTRAIN_CHARACTERIZATION_FIXTURE}#single-track-level-1"
		"${EGTRAIN_CHARACTERIZATION_FIXTURE}#follow-level-3"
	WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
list(APPEND EGTRAIN_CHARACTERIZATION_TESTS characterization_repeatable)

# Committed scenes run back to back in one process. A scene that runs again,
# directly or after another scene, must give the same result as its first run.
# The first run of a scene named with --aspects must change an aspect: a route
# section leaves the code 270 and returns to it, as in the Dutch scenes.
set(EGTRAIN_COMMITTED_SCENES ${SRC_DIR}/Scenes)
add_test(NAME characterization_repeat_paimpol
	COMMAND test_characterization --repeat
		${EGTRAIN_COMMITTED_SCENES}/Paimpol
		${EGTRAIN_COMMITTED_SCENES}/Paimpol
		${EGTRAIN_COMMITTED_SCENES}/Assignment_Gvc_Gdg_Ut
		${EGTRAIN_COMMITTED_SCENES}/Paimpol
	WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_test(NAME characterization_repeat_milano_paimpol
	COMMAND test_characterization --repeat
		${EGTRAIN_COMMITTED_SCENES}/Milano_Brescia
		${EGTRAIN_COMMITTED_SCENES}/Paimpol
		${EGTRAIN_COMMITTED_SCENES}/Milano_Brescia
		${EGTRAIN_COMMITTED_SCENES}/Paimpol
	WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_test(NAME characterization_repeat_netherlands
	COMMAND test_characterization --repeat
		${EGTRAIN_COMMITTED_SCENES}/Netherlands
		${EGTRAIN_COMMITTED_SCENES}/Paimpol
		${EGTRAIN_COMMITTED_SCENES}/Netherlands
		--aspects ${EGTRAIN_COMMITTED_SCENES}/Netherlands
	WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

# The same kind of sequences, each run writing its files into a folder of its own.
# A scene that runs again must give the same result as above. Every distinct step
# then runs once more in a fresh process, and every file of every run must be byte
# for byte equal to the file of that process.
add_test(NAME characterization_repeat_files_paimpol
	COMMAND test_characterization --repeat-files
		${EGTRAIN_COMMITTED_SCENES}/Paimpol
		${EGTRAIN_COMMITTED_SCENES}/Paimpol
		${EGTRAIN_COMMITTED_SCENES}/Assignment_Gvc_Gdg_Ut
		${EGTRAIN_COMMITTED_SCENES}/Paimpol
		--aspects ${EGTRAIN_COMMITTED_SCENES}/Assignment_Gvc_Gdg_Ut
	WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_test(NAME characterization_repeat_files_milano_paimpol
	COMMAND test_characterization --repeat-files
		${EGTRAIN_COMMITTED_SCENES}/Milano_Brescia
		${EGTRAIN_COMMITTED_SCENES}/Paimpol
		${EGTRAIN_COMMITTED_SCENES}/Milano_Brescia
		${EGTRAIN_COMMITTED_SCENES}/Paimpol
	WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_test(NAME characterization_repeat_files_fixture
	COMMAND test_characterization --repeat-files
		"${EGTRAIN_CHARACTERIZATION_FIXTURE}#sf-forward-level-3"
		"${EGTRAIN_CHARACTERIZATION_FIXTURE}#sf-forward-level-3"
		"${EGTRAIN_CHARACTERIZATION_FIXTURE}#single-track-level-4"
		"${EGTRAIN_CHARACTERIZATION_FIXTURE}#sf-forward-level-3"
	WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set(EGTRAIN_CHARACTERIZATION_SCENE_TESTS
	characterization_repeat_paimpol
	characterization_repeat_milano_paimpol
	characterization_repeat_netherlands
	characterization_repeat_files_paimpol
	characterization_repeat_files_milano_paimpol
	characterization_repeat_files_fixture)

set_tests_properties(${EGTRAIN_CHARACTERIZATION_TESTS} PROPERTIES
	LABELS "characterization;unit"
	TIMEOUT 60
	ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
# A sanitizer build runs several times slower, so the leak check of the CMake workflow raises this limit.
set(EGTRAIN_CHARACTERIZATION_SCENE_TIMEOUT 300 CACHE STRING "Time limit in seconds of the characterization tests that run committed scenes")
# The fresh process of one step in the --repeat-files tests may take five sixths of the limit.
math(EXPR egtrain_fresh_process_seconds "${EGTRAIN_CHARACTERIZATION_SCENE_TIMEOUT} * 5 / 6")
set_tests_properties(${EGTRAIN_CHARACTERIZATION_SCENE_TESTS} PROPERTIES
	LABELS "characterization;unit"
	TIMEOUT ${EGTRAIN_CHARACTERIZATION_SCENE_TIMEOUT}
	ENVIRONMENT "QT_QPA_PLATFORM=offscreen;EGTRAIN_FRESH_PROCESS_SECONDS=${egtrain_fresh_process_seconds}")
set_property(TEST characterization_repeat_netherlands characterization_repeat_files_paimpol APPEND PROPERTY LABELS slow)
# The --repeat-files entries for Paimpol and Milano_Brescia run the same sequences and compare the same observations,
# so the build legs of the CMake workflow leave these two out. The leak check still runs them.
set_property(TEST characterization_repeat_paimpol characterization_repeat_milano_paimpol APPEND PROPERTY LABELS nightly)
# It is the longest of these tests and starts first in a parallel run.
set_tests_properties(characterization_repeat_netherlands PROPERTIES COST 40)

# Every case above with a moving-block level once more, with the dynamic safety margin in place of its own. No expected file;
# the checks are the invariants of the runs. It runs more than a hundred cases, so it has the time limit of the scene tests.
add_test(NAME characterization_dynamic_margin
	COMMAND test_characterization --fixture ${EGTRAIN_CHARACTERIZATION_FIXTURE} --dynamic-margin
	WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(characterization_dynamic_margin PROPERTIES
	LABELS "characterization;unit"
	TIMEOUT ${EGTRAIN_CHARACTERIZATION_SCENE_TIMEOUT}
	ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Two crossovers that follow each other directly, at the fixed block levels. A
# separate executable: the harness above is tied to the line fixture.
add_executable(test_crossover_chain ${SRC_DIR}/tests/characterization/test_crossover_chain.cpp)
target_link_libraries(test_crossover_chain PRIVATE egtrain_dispatch egtrain_diagrams egtrain_sim Qt::Core Qt::Gui Qt::Widgets Qt::Charts)

set(EGTRAIN_CROSSOVER_CHAIN_FIXTURE ${SRC_DIR}/tests/fixtures/scenes/crossovers)
foreach(level 0 1 2 5)
	add_test(NAME characterization_crossover_chain_level_${level}
		COMMAND test_crossover_chain --fixture ${EGTRAIN_CROSSOVER_CHAIN_FIXTURE} --level ${level}
		WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
	list(APPEND EGTRAIN_CROSSOVER_CHAIN_TESTS characterization_crossover_chain_level_${level})
endforeach()

set_tests_properties(${EGTRAIN_CROSSOVER_CHAIN_TESTS} PROPERTIES
	LABELS "characterization;unit"
	TIMEOUT 60
	ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Aspects of the mixed signalling routines on routes built by hand. No Qt: only the simulation library.
add_executable(test_signalling_aspects ${SRC_DIR}/tests/characterization/test_signalling_aspects.cpp)
target_link_libraries(test_signalling_aspects PRIVATE egtrain_sim)
add_test(NAME characterization_signalling_aspects
	COMMAND test_signalling_aspects --expect ${EGTRAIN_CHARACTERIZATION_EXPECTED}/signalling-aspects.txt
	WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(characterization_signalling_aspects PROPERTIES LABELS "characterization;unit" TIMEOUT 60)

# A faster follower catches a slower running leader on the line fixture: at level 4 it couples, follows and never overlaps the
# leader, and at level 3 it never enters following mode. No expected file; the checks are in the test.
add_executable(test_virtual_coupling ${SRC_DIR}/tests/characterization/test_virtual_coupling.cpp)
target_link_libraries(test_virtual_coupling PRIVATE egtrain_dispatch egtrain_diagrams egtrain_sim Qt::Core Qt::Gui Qt::Widgets Qt::Charts)
# These tests are not registered with egtrain_add_test, so they apply EGTRAIN_TEST_TIMEOUT_SCALE themselves (10 in the
# sanitizer build of the release).
set(vc_timeout_scale 1)
if(EGTRAIN_TEST_TIMEOUT_SCALE)
	set(vc_timeout_scale ${EGTRAIN_TEST_TIMEOUT_SCALE})
endif()
math(EXPR vc_timeout "60 * ${vc_timeout_scale}")
add_test(NAME characterization_virtual_coupling
	COMMAND test_virtual_coupling --fixture ${EGTRAIN_CHARACTERIZATION_FIXTURE}
	WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(characterization_virtual_coupling PROPERTIES
	LABELS "characterization;unit"
	TIMEOUT ${vc_timeout}
	ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Every committed scene with every area at level 3, at level 4, and at level 3 run at level 4 by --signalling-level-override 3to4
# brings every train that finishes at level 0 to the end of its route. Paimpol has single-track stretches that meet switches close
# to the stations. Copenhagen, the largest scene, has no entry: it takes minutes on the Windows runner. Run it by hand before a
# release with tools/e2e/test_virtual_coupling_completion.py --scene <Scenes>/Copenhagen --levels 0 3 4 3to4.
math(EXPR vc_run_timeout "25 * ${vc_timeout_scale}")
math(EXPR vc_scene_timeout "120 * ${vc_timeout_scale}")
foreach(scene Amsterdam_Hilversum_Student Assignment_Gvc_Gdg_Ut Milano_Brescia Netherlands Paimpol Paimpol_closure Waterloo_Surbiton)
	string(TOLOWER ${scene} scene_name)
	add_test(NAME characterization_virtual_coupling_${scene_name}
		COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/e2e/test_virtual_coupling_completion.py
			--app $<TARGET_FILE:QEGTRAIN> --scene ${EGTRAIN_COMMITTED_SCENES}/${scene} --levels 0 3 4 3to4 --timeout ${vc_run_timeout})
	list(APPEND EGTRAIN_VIRTUAL_COUPLING_SCENE_TESTS characterization_virtual_coupling_${scene_name})
endforeach()
set_tests_properties(${EGTRAIN_VIRTUAL_COUPLING_SCENE_TESTS} PROPERTIES
	LABELS "characterization;integration"
	TIMEOUT ${vc_scene_timeout}
	ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
