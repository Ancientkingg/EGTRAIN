#!/usr/bin/env bash
# Usage: visual_polish_smoke.sh [phase...]
#
# Runs the named phases, or all of them in the order below when none is named:
#   dpr1               the live run of Copenhagen at a device pixel ratio of 1: screenshots, selection cues, Follow
#   color              a copy of Copenhagen in which the first service has a colour
#   dpr2               the live run of Copenhagen at a device pixel ratio of 2
#   completion         the Assignment run to its end, as it is and in a copy at level 3: the replay row, the Follow checks of the
#                      replay and the release of what the trains recorded in each step
#   replay             the whole-run replay of Assignment, Paimpol, Paimpol_closure, Milano_Brescia, Amsterdam_Hilversum_Student,
#                      Waterloo_Surbiton and Netherlands
#   replay-copenhagen  the whole-run replay of Copenhagen, which takes as long as the other seven scenes together
#   signals            the signal heads
#   discard            the preview legend and the editors after a run whose case was edited
#   stations           the station overlays
#   scripts            scene_render_smoke.sh and legacy_import_smoke.sh, which CTest also runs as tests of their own
# A run writes its logs and screenshots into a folder of its own below TMPDIR, so runs side by side share no file and CTest
# runs the phases as separate tests. The folder is removed when every phase passed, and named when one failed.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
APP="${QEGTRAIN_APP:-$ROOT/build/QEGTRAIN.app/Contents/MacOS/QEGTRAIN}"
SCENE_ROOT="$ROOT/EGTRAIN/QEGTRAIN/Scenes"
SCENE="$SCENE_ROOT/Copenhagen"

ALL_PHASES=(dpr1 color dpr2 completion replay replay-copenhagen signals discard stations scripts)
if [[ $# -eq 0 ]]; then
	set -- "${ALL_PHASES[@]}"
fi
for phase in "$@"; do
	if [[ " ${ALL_PHASES[*]} " != *" $phase "* ]]; then
		echo "unknown phase: $phase (phases: ${ALL_PHASES[*]})" >&2
		exit 2
	fi
done

if [[ ! -x "$APP" ]]; then
	echo "QEGTRAIN app not found or not executable: $APP" >&2
	exit 1
fi

WORK_DIR="$(mktemp -d "${TMPDIR:-/tmp}/qegtrain-visual-polish-e2e.XXXXXX")"
SETTINGS_DIR="$(mktemp -d "${TMPDIR:-/tmp}/qegtrain-visual-settings.XXXXXX")"
COLOR_SCENE_DIR="$(mktemp -d "${TMPDIR:-/tmp}/qegtrain-visual-color-scene.XXXXXX")"
SIGNAL_SCENE_DIR="$(mktemp -d "${TMPDIR:-/tmp}/qegtrain-visual-signal-scene.XXXXXX")"
cleanup() {
	local exit_code=$?
	trap - EXIT
	rm -rf "$SETTINGS_DIR" "$COLOR_SCENE_DIR" "$SIGNAL_SCENE_DIR"
	if [[ "$exit_code" -eq 0 ]]; then
		rm -rf "$WORK_DIR"
	else
		echo "the logs and screenshots of this run are in $WORK_DIR" >&2
	fi
	exit "$exit_code"
}
trap cleanup EXIT

OUT="$WORK_DIR/qegtrain-visual-polish-e2e.log"
SHOT="$WORK_DIR/qegtrain-visual-polish-e2e.png"
DENSE_SHOT="$WORK_DIR/qegtrain-visual-polish-dense-e2e.png"
MEDIUM_SHOT="$WORK_DIR/qegtrain-visual-polish-medium-e2e.png"
SELECTED_SHOT="$WORK_DIR/qegtrain-visual-polish-selected-e2e.png"
FOLLOW_SHOT="$WORK_DIR/qegtrain-visual-polish-follow-e2e.png"
CONTEXT_SHOT="$WORK_DIR/qegtrain-visual-polish-context-e2e.png"
COMMAND_BAR_1024_SHOT="$WORK_DIR/qegtrain-command-bar-1024-e2e.png"
COMMAND_BAR_1200_SHOT="$WORK_DIR/qegtrain-command-bar-1200-e2e.png"
COMMAND_BAR_1440_SHOT="$WORK_DIR/qegtrain-command-bar-1440-e2e.png"
DPR2_OUT="$WORK_DIR/qegtrain-visual-polish-dpr2-e2e.log"
DPR2_SHOT="$WORK_DIR/qegtrain-visual-polish-dpr2-e2e.png"
DPR2_COMMAND_BAR_1024_SHOT="$WORK_DIR/qegtrain-command-bar-dpr2-1024-e2e.png"
DPR2_COMMAND_BAR_1200_SHOT="$WORK_DIR/qegtrain-command-bar-dpr2-1200-e2e.png"
DPR2_COMMAND_BAR_1440_SHOT="$WORK_DIR/qegtrain-command-bar-dpr2-1440-e2e.png"
STATION_OUT_BASE="$WORK_DIR/qegtrain-station-overlay-e2e"
STATION_SHOT_BASE="$WORK_DIR/qegtrain-station-overlay"
STATION_DPR2_OUT="$WORK_DIR/qegtrain-station-overlay-e2e-dpr2.log"
COLOR_OUT="$WORK_DIR/qegtrain-visual-polish-color-e2e.log"
COLOR_SHOT="$WORK_DIR/qegtrain-visual-polish-color-e2e.png"

# The checks of the Follow explanation and of the Follow camera in a live run, each of which prints its marker when it holds.
FOLLOW_LIVE_MARKERS=(
	E2E_FOLLOW_NOT_ENTERED_OK E2E_FOLLOW_STATUS_WIDTH_OK E2E_FOLLOW_VISIBLE_OK E2E_FOLLOW_CLOCK_OK
	E2E_FOLLOW_ENTERED_OK E2E_FOLLOW_LIST_STABLE_OK E2E_FOLLOW_LAYER_OK E2E_FOLLOW_LIVE_END_OK
	E2E_FOLLOW_CAMERA_GLIDE_OK E2E_FOLLOW_CAMERA_RESUME_OK E2E_FOLLOW_CAMERA_PAN_OK E2E_FOLLOW_CAMERA_ZOOM_OK
	E2E_FOLLOW_CAMERA_CUT_OK E2E_FOLLOW_CAMERA_STOP_OK E2E_FOLLOW_CAMERA_RUN_STOP_OK E2E_FOLLOW_CAMERA_OVERLAYS_OK
)
# The same in the replay of a completed run, and after the case is reset.
FOLLOW_REPLAY_MARKERS=(
	E2E_FOLLOW_REPLAY_BEFORE_OK E2E_FOLLOW_REPLAY_DURING_OK E2E_FOLLOW_CAMERA_REPLAY_OK E2E_FOLLOW_REPLAY_LAYER_OK
	E2E_FOLLOW_SELECT_ON_OK E2E_FOLLOW_REPLAY_AFTER_OK E2E_FOLLOW_SELECT_OK E2E_FOLLOW_RESET_OK
)
# The replay row of the Assignment run: the whole run, a history that dropped its first part and one that kept no frame,
# and the playback with its speeds, the glide over a step and the seek that places the trains at once.
REPLAY_ROW_MARKERS=(E2E_REPLAY_ROW_WHOLE_OK E2E_REPLAY_ROW_DROPPED_OK E2E_REPLAY_ROW_UNAVAILABLE_OK E2E_REPLAY_PLAY_OK)
require_markers() {
	local log="$1" marker
	shift
	for marker in "$@"; do
		if ! grep -q "$marker" "$log"; then
			echo "missing marker $marker in $log" >&2
			exit 1
		fi
	done
}

phase_dpr1() {
	rm -f "$SHOT" "$MEDIUM_SHOT" "$DENSE_SHOT" "$SELECTED_SHOT" "$FOLLOW_SHOT" "$CONTEXT_SHOT"
	QT_QPA_PLATFORM=offscreen \
	QT_SCALE_FACTOR=1 \
	QEGTRAIN_AUTOSTART=1 \
	QEGTRAIN_E2E_VISUAL_POLISH=1 \
	QEGTRAIN_E2E_SCREENSHOT="$SHOT" \
	QEGTRAIN_E2E_DENSE_SCREENSHOT="$DENSE_SHOT" \
	QEGTRAIN_E2E_MEDIUM_SCREENSHOT="$MEDIUM_SHOT" \
	QEGTRAIN_E2E_SELECTED_SCREENSHOT="$SELECTED_SHOT" \
	QEGTRAIN_E2E_FOLLOW_SCREENSHOT="$FOLLOW_SHOT" \
	QEGTRAIN_E2E_CONTEXT_SCREENSHOT="$CONTEXT_SHOT" \
	QEGTRAIN_E2E_COMMAND_BAR_1024_SCREENSHOT="$COMMAND_BAR_1024_SHOT" \
	QEGTRAIN_E2E_COMMAND_BAR_1200_SCREENSHOT="$COMMAND_BAR_1200_SHOT" \
	QEGTRAIN_E2E_COMMAND_BAR_1440_SCREENSHOT="$COMMAND_BAR_1440_SHOT" \
		"$APP" --scene "$SCENE" -h 8000 -g 1 -pax 1 >"$OUT" 2>&1

	grep -q "E2E_VISUAL_POLISH_OK" "$OUT"
	grep -q "E2E_OPERATIONAL_TRACK_LIFECYCLE_OK" "$OUT"
	grep -q "E2E_VISUAL_POLISH_DPR_1.0" "$OUT"
	grep -q "E2E_SELECTION_CUE_FIT_OK" "$OUT"
	grep -q "E2E_SELECTION_CUE_DETAIL_OK" "$OUT"
	grep -q "E2E_SELECTION_CUE_CLEAR_OK" "$OUT"
	grep -q "E2E_FIND_OK" "$OUT"
	grep -q "E2E_STOP_PREVIEW_UNSELECTED_OK" "$OUT"
	grep -q "E2E_STATION_SQUARE_COLOUR_OK" "$OUT"
	require_markers "$OUT" "${FOLLOW_LIVE_MARKERS[@]}"
	# The committed scene sets no service colour, so its run must not print the marker that the colour phase requires.
	if grep -q "E2E_VISUAL_POLISH_SERVICE_COLOR_OK" "$OUT"; then
		echo "the committed scene unexpectedly has service colours" >&2
		exit 1
	fi
	test -s "$SHOT"
	test -s "$DENSE_SHOT"
	test -s "$MEDIUM_SHOT"
	test -s "$SELECTED_SHOT"
	test -s "$FOLLOW_SHOT"
	test -s "$CONTEXT_SHOT"
	test -s "$COMMAND_BAR_1024_SHOT"
	test -s "$COMMAND_BAR_1200_SHOT"
	test -s "$COMMAND_BAR_1440_SHOT"
	for label in "Planned arrival" "Planned departure" "Simulated arrival" "Simulated departure" "Arrival delay" "Departure delay"; do
		if ! grep -Fqi "$label" "$ROOT/EGTRAIN/QEGTRAIN/diagrams/TimetableTableWindow.cpp"; then
			echo "missing timetable label in TimetableTableWindow.cpp: $label" >&2
			exit 1
		fi
	done
	if grep -Fq 'name="actionShow_Graph"' "$ROOT/EGTRAIN/QEGTRAIN/app/MainWindow.ui"; then
		echo "dead Show Graph action still present in MainWindow.ui" >&2
		exit 1
	fi
	echo "visual polish e2e passed"
}

phase_color() {
	# A copy of the scene in which the first service has a colour: its trains must
	# be drawn in that colour, the trains of the other services in the default one.
	python3 - "$SCENE" "$COLOR_SCENE_DIR/scene" <<'PY'
import json, shutil, sys
shutil.copytree(sys.argv[1], sys.argv[2])
path = sys.argv[2] + "/services.json"
with open(path) as handle:
    data = json.load(handle)
data["services"][0]["visualization_color"] = "#3c8dd2"
with open(path, "w") as handle:
    json.dump(data, handle, indent=2)
PY
	QT_QPA_PLATFORM=offscreen \
	QT_SCALE_FACTOR=1 \
	QEGTRAIN_AUTOSTART=1 \
	QEGTRAIN_E2E_VISUAL_POLISH=1 \
	QEGTRAIN_E2E_SCREENSHOT="$COLOR_SHOT" \
	QEGTRAIN_E2E_CONTEXT_SCREENSHOT="$COLOR_SCENE_DIR/context.png" \
		"$APP" --scene "$COLOR_SCENE_DIR/scene" -h 8000 -g 1 -pax 1 >"$COLOR_OUT" 2>&1
	grep -q "E2E_VISUAL_POLISH_OK" "$COLOR_OUT"
	grep -q "E2E_VISUAL_POLISH_SERVICE_COLOR_OK" "$COLOR_OUT"
	test -s "$COLOR_SHOT"
	echo "service colour e2e passed"
}

phase_dpr2() {
	rm -f "$DPR2_SHOT" "${DPR2_SHOT%.png}-medium.png" "${DPR2_SHOT%.png}-dense.png" \
		"${DPR2_SHOT%.png}-selected.png" "${DPR2_SHOT%.png}-follow.png"
	if ! QT_QPA_PLATFORM=offscreen \
		QT_SCALE_FACTOR=2 \
		QEGTRAIN_AUTOSTART=1 \
		QEGTRAIN_E2E_VISUAL_POLISH=1 \
		QEGTRAIN_E2E_SCREENSHOT="$DPR2_SHOT" \
		QEGTRAIN_E2E_DENSE_SCREENSHOT="${DPR2_SHOT%.png}-dense.png" \
		QEGTRAIN_E2E_MEDIUM_SCREENSHOT="${DPR2_SHOT%.png}-medium.png" \
		QEGTRAIN_E2E_SELECTED_SCREENSHOT="${DPR2_SHOT%.png}-selected.png" \
		QEGTRAIN_E2E_FOLLOW_SCREENSHOT="${DPR2_SHOT%.png}-follow.png" \
		QEGTRAIN_E2E_CONTEXT_SCREENSHOT="${DPR2_SHOT%.png}-context.png" \
		QEGTRAIN_E2E_COMMAND_BAR_1024_SCREENSHOT="$DPR2_COMMAND_BAR_1024_SHOT" \
		QEGTRAIN_E2E_COMMAND_BAR_1200_SCREENSHOT="$DPR2_COMMAND_BAR_1200_SHOT" \
		QEGTRAIN_E2E_COMMAND_BAR_1440_SCREENSHOT="$DPR2_COMMAND_BAR_1440_SHOT" \
		"$APP" --scene "$SCENE" -h 8000 -g 1 -pax 1 >"$DPR2_OUT" 2>&1; then
		cat "$DPR2_OUT" >&2
		exit 2
	fi
	grep -q "E2E_VISUAL_POLISH_DPR_2.0" "$DPR2_OUT"
	grep -q "E2E_VISUAL_POLISH_OK" "$DPR2_OUT"
	grep -q "E2E_OPERATIONAL_TRACK_LIFECYCLE_OK" "$DPR2_OUT"
	grep -q "E2E_SELECTION_CUE_FIT_OK" "$DPR2_OUT"
	grep -q "E2E_SELECTION_CUE_DETAIL_OK" "$DPR2_OUT"
	grep -q "E2E_SELECTION_CUE_CLEAR_OK" "$DPR2_OUT"
	grep -q "E2E_STOP_PREVIEW_UNSELECTED_OK" "$DPR2_OUT"
	grep -q "E2E_STATION_SQUARE_COLOUR_OK" "$DPR2_OUT"
	require_markers "$DPR2_OUT" "${FOLLOW_LIVE_MARKERS[@]}"
	test -s "$DPR2_SHOT"
	test -s "${DPR2_SHOT%.png}-medium.png"
	test -s "${DPR2_SHOT%.png}-dense.png"
	test -s "${DPR2_SHOT%.png}-selected.png"
	test -s "${DPR2_SHOT%.png}-follow.png"
	test -s "$DPR2_COMMAND_BAR_1024_SHOT"
	test -s "$DPR2_COMMAND_BAR_1200_SHOT"
	test -s "$DPR2_COMMAND_BAR_1440_SHOT"
	echo "visual polish 2x dpr e2e passed"
}

phase_completion() {
	local completion_out="$WORK_DIR/qegtrain-operational-completion-e2e.log" level3_scene="$WORK_DIR/level3-scene" scene
	# In the copy at level 3 a train follows another one from 600 s on, so the trains also have separations to release after the run.
	python3 - "$SCENE_ROOT/Assignment_Gvc_Gdg_Ut" "$level3_scene" <<'PY'
import json, shutil, sys
shutil.copytree(sys.argv[1], sys.argv[2])
path = sys.argv[2] + "/signalling.json"
with open(path) as handle:
    data = json.load(handle)
for area in data["signalling_areas"]:
    area["level"] = 3
with open(path, "w") as handle:
    json.dump(data, handle, indent=2)
PY
	for scene in "$SCENE_ROOT/Assignment_Gvc_Gdg_Ut" "$level3_scene"; do
		QT_QPA_PLATFORM=offscreen \
		QEGTRAIN_AUTOSTART=1 \
		QEGTRAIN_E2E_OPERATIONAL_COMPLETION="$scene" \
			"$APP" --scene "$scene" -h 800 -g 1 -pax 0 >"$completion_out" 2>&1
		grep -q "E2E_OPERATIONAL_COMPLETION_OK" "$completion_out"
		require_markers "$completion_out" "${FOLLOW_REPLAY_MARKERS[@]}" "${REPLAY_ROW_MARKERS[@]}"
	done
	require_markers "$completion_out" E2E_SEPARATIONS_RELEASED_OK
	echo "operational completion and rerun e2e passed"
}

# A committed scene, by its name, or a scene by its path, run to its end keeps every second, however large it is: the
# replay row covers the whole run. Copenhagen, the largest scene, runs in a phase of its own.
replay_whole_run() {
	local scene whole_out
	for scene in "$@"; do
		[[ "$scene" == /* ]] || scene="$SCENE_ROOT/$scene"
		whole_out="$WORK_DIR/qegtrain-replay-whole-run-$(basename "$scene")-e2e.log"
		QT_QPA_PLATFORM=offscreen \
		QEGTRAIN_AUTOSTART=1 \
		QEGTRAIN_E2E_REPLAY_WHOLE_RUN=1 \
			"$APP" --scene "$scene" -g 1 -pax 0 >"$whole_out" 2>&1 || {
			tail -5 "$whole_out" >&2
			exit 1
		}
		require_markers "$whole_out" E2E_REPLAY_WHOLE_RUN_OK
	done
	echo "whole run replay passed: $*"
}

phase_replay() {
	# In the scenario closure trains turn short, and the train that continues one of them gets another entry time in the run.
	local closure_scene="$WORK_DIR/Paimpol_closure-closure"
	python3 - "$SCENE_ROOT/Paimpol_closure" "$closure_scene" <<'PY'
import json, shutil, sys
shutil.copytree(sys.argv[1], sys.argv[2])
path = sys.argv[2] + "/scenarios.json"
with open(path) as handle:
    data = json.load(handle)
data["default_scenario_id"] = "closure"
with open(path, "w") as handle:
    json.dump(data, handle, indent=2)
PY
	replay_whole_run Assignment_Gvc_Gdg_Ut Paimpol Paimpol_closure "$closure_scene" Milano_Brescia Amsterdam_Hilversum_Student Waterloo_Surbiton Netherlands
}

phase_replay_copenhagen() {
	replay_whole_run Copenhagen
}

phase_signals() {
	# Signal heads on four copies of the line fixture with two services: one with a
	# level 0 signalling area (heads take stop, caution and proceed and return), one
	# in which a signal fails from 400 s to 1000 s, one without any signalling area
	# (every head unavailable), and one with areas of levels 0, 2, 3 and 4 along the
	# track, in which the signal at level 3 fails. Each run pauses at three steps, then
	# seeks the replay. Paimpol has sections that several routes share.
	python3 - "$ROOT/EGTRAIN/QEGTRAIN/tests/fixtures/scenes/line" "$SIGNAL_SCENE_DIR" <<'PY'
import json, shutil, sys
for name, scenario, levels in (("levels", "baseline", [0]), ("failure", "signal-failure-forward", [0]), ("none", "baseline", []),
                               ("mixed", "signal-failure-forward", [0, 2, 3, 4])):
    target = sys.argv[2] + "/" + name
    shutil.copytree(sys.argv[1], target)
    def edit(file, change):
        with open(target + "/" + file) as handle:
            data = json.load(handle)
        change(data)
        with open(target + "/" + file, "w") as handle:
            json.dump(data, handle, indent=2)
    edit("services.json", lambda data: data.update(services=[s for s in data["services"] if s["id"] in ("F1", "F2")]))
    edit("scenarios.json", lambda data: data.update(default_scenario_id=scenario))
    if levels:
        edit("signalling.json", lambda data: data.update(signalling_areas=[
            {"id": f"area.{place}", "level": level, "start_km": 16.0 * place / len(levels), "end_km": 16.0 * (place + 1) / len(levels)}
            for place, level in enumerate(levels)]))
PY
	local signal_heads_out="$WORK_DIR/qegtrain-signal-heads-e2e.log" signal_case
	for signal_case in levels:levels failure:failure none:none mixed:failure; do
		QT_QPA_PLATFORM=offscreen \
		QEGTRAIN_AUTOSTART=1 \
		QEGTRAIN_E2E_SIGNAL_HEADS="${signal_case#*:}" \
		QEGTRAIN_E2E_PAUSE_STEPS=100,500,900 \
			"$APP" --scene "$SIGNAL_SCENE_DIR/${signal_case%:*}" -h 1500 -g 1 -pax 0 >"$signal_heads_out" 2>&1
		grep -q "E2E_SIGNAL_HEADS_OK mode=${signal_case#*:}" "$signal_heads_out"
	done
	# Two of the eight blocks of the last scene are at level 2, and each has a marker board at both ends. Its signal at
	# level 3 shows only while it fails, and its menu still works after the failure.
	grep -q "E2E_SIGNAL_HEADS_OK .* boards=4$" "$signal_heads_out"
	grep -q "E2E_SIGNAL_MENU_OK" "$signal_heads_out"
	QT_QPA_PLATFORM=offscreen \
	QEGTRAIN_AUTOSTART=1 \
	QEGTRAIN_E2E_SIGNAL_HEADS=levels \
	QEGTRAIN_E2E_PAUSE_STEPS=100,300,500 \
		"$APP" --scene "$SCENE_ROOT/Paimpol" -h 1200 -g 1 -pax 0 >"$signal_heads_out" 2>&1
	grep -q "E2E_SIGNAL_HEADS_OK mode=levels" "$signal_heads_out"
	# Assignment has a level 0 area and heads that no route reaches. A
	# scene without any signalling area is the "none" copy of the line fixture above.
	for signal_case in Assignment_Gvc_Gdg_Ut:any; do
		QT_QPA_PLATFORM=offscreen \
		QEGTRAIN_AUTOSTART=1 \
		QEGTRAIN_E2E_SIGNAL_HEADS="${signal_case#*:}" \
		QEGTRAIN_E2E_PAUSE_STEPS=100,300 \
			"$APP" --scene "$SCENE_ROOT/${signal_case%:*}" -h 600 -g 1 -pax 0 >"$signal_heads_out" 2>&1
		grep -q "E2E_SIGNAL_HEADS_OK mode=${signal_case#*:}" "$signal_heads_out"
	done
	echo "signal heads e2e passed"
}

phase_discard() {
	local discard_out="$WORK_DIR/qegtrain-operational-discard-e2e.log"
	QT_QPA_PLATFORM=offscreen \
	QEGTRAIN_AUTOSTART=1 \
	QEGTRAIN_E2E_OPERATIONAL_DISCARD=1 \
		"$APP" --scene "$SCENE_ROOT/Assignment_Gvc_Gdg_Ut" -h 600 -g 1 -pax 0 >"$discard_out" 2>&1
	grep -q "E2E_OPERATIONAL_DISCARD_OK" "$discard_out"
	echo "discarded run e2e passed"
}

phase_stations() {
	local scene_names=(Netherlands Paimpol Copenhagen Milano_Brescia Assignment_Gvc_Gdg_Ut)
	local case scene_name scene_path station_out shot_base
	for case in 1 2 3 4 5; do
		scene_name="${scene_names[$((case - 1))]}"
		scene_path="$SCENE_ROOT/$scene_name"
		station_out="${STATION_OUT_BASE}-${case}.log"
		shot_base="${STATION_SHOT_BASE}-${scene_name}-dpr1"
		rm -f "${shot_base}-fit.png" "${shot_base}-3x.png" "${shot_base}-12x.png"
		QT_QPA_PLATFORM=offscreen \
		QT_SCALE_FACTOR=1 \
		QEGTRAIN_AUTOSTART=1 \
		QEGTRAIN_E2E_STATION_OVERLAYS=1 \
		QEGTRAIN_E2E_STATION_SCREENSHOT_BASE="$shot_base" \
		"$APP" --scene "$scene_path" -h 8000 -g 1 -pax 0 >"$station_out" 2>&1
		grep -q "E2E_STATION_OVERLAY_OK" "$station_out"
		grep -q "E2E_STATION_OVERLAY_.*_FIT_OK" "$station_out"
		grep -q "E2E_STATION_OVERLAY_.*_3X_OK" "$station_out"
		grep -q "E2E_STATION_OVERLAY_.*_12X_OK" "$station_out"
		grep -q "E2E_STATION_ARTWORK_CLICK_OK" "$station_out"
		grep -q "E2E_STATION_NO_GHOST_CONTEXT_OK" "$station_out"
		grep -q "E2E_STATION_MULTI_SOURCE_BINDING_OK" "$station_out"
		grep -q "E2E_STATION_MIN_SIZE_OK" "$station_out"
		grep -q "E2E_STATION_ANCHOR_STABLE_OK" "$station_out"
		grep -q "E2E_STATION_NAME_COLLISION_OK" "$station_out"
		grep -q "E2E_STATION_SCENE_SIZE_OK" "$station_out"
		grep -q "E2E_STATION_NAMES_TOGGLE_OK" "$station_out"
		grep -q "E2E_STATION_SELECTED_NAME_OK" "$station_out"
		test -s "${shot_base}-fit.png"
		test -s "${shot_base}-3x.png"
		test -s "${shot_base}-12x.png"
		if [[ "$case" == "1" ]]; then
			grep -q "E2E_NETHERLANDS_SIGNALS_INDIVIDUAL_OK" "$station_out"
		fi
		if [[ "$case" == "3" ]]; then
			grep -q "E2E_STATION_OVERLAY_DPR_1.0" "$station_out"
			grep -q "E2E_STATION_DISPLAY_KBHALLEN_OK" "$station_out"
			grep -q "E2E_STATION_BINDING_KBHALLEN_OK" "$station_out"
			grep -q "E2E_STATION_SELECTED_NAME_OK was_hidden=1" "$station_out"
		fi
	done
	echo "station overlay e2e passed"

	rm -f "${STATION_SHOT_BASE}-Copenhagen-dpr2-fit.png" "${STATION_SHOT_BASE}-Copenhagen-dpr2-3x.png" "${STATION_SHOT_BASE}-Copenhagen-dpr2-12x.png"
	QT_QPA_PLATFORM=offscreen \
	QT_SCALE_FACTOR=2 \
	QEGTRAIN_AUTOSTART=1 \
	QEGTRAIN_E2E_STATION_OVERLAYS=1 \
	QEGTRAIN_E2E_STATION_SCREENSHOT_BASE="${STATION_SHOT_BASE}-Copenhagen-dpr2" \
	"$APP" --scene "$SCENE_ROOT/Copenhagen" -h 8000 -g 1 -pax 0 >"$STATION_DPR2_OUT" 2>&1
	grep -q "E2E_STATION_OVERLAY_OK" "$STATION_DPR2_OUT"
	grep -q "E2E_STATION_OVERLAY_.*_FIT_OK" "$STATION_DPR2_OUT"
	grep -q "E2E_STATION_OVERLAY_.*_3X_OK" "$STATION_DPR2_OUT"
	grep -q "E2E_STATION_OVERLAY_.*_12X_OK" "$STATION_DPR2_OUT"
	grep -q "E2E_STATION_ARTWORK_CLICK_OK" "$STATION_DPR2_OUT"
	grep -q "E2E_STATION_NO_GHOST_CONTEXT_OK" "$STATION_DPR2_OUT"
	grep -q "E2E_STATION_MULTI_SOURCE_BINDING_OK" "$STATION_DPR2_OUT"
	grep -q "E2E_STATION_OVERLAY_DPR_2.0" "$STATION_DPR2_OUT"
	grep -q "E2E_STATION_DISPLAY_KBHALLEN_OK" "$STATION_DPR2_OUT"
	grep -q "E2E_STATION_BINDING_KBHALLEN_OK" "$STATION_DPR2_OUT"
	grep -q "E2E_STATION_MIN_SIZE_OK" "$STATION_DPR2_OUT"
	grep -q "E2E_STATION_NAME_COLLISION_OK" "$STATION_DPR2_OUT"
	test -s "${STATION_SHOT_BASE}-Copenhagen-dpr2-fit.png"
	test -s "${STATION_SHOT_BASE}-Copenhagen-dpr2-3x.png"
	test -s "${STATION_SHOT_BASE}-Copenhagen-dpr2-12x.png"
	echo "station overlay Copenhagen DPR2 passed"
}

phase_scripts() {
	"$ROOT/tools/e2e/scene_render_smoke.sh"
	"$ROOT/tools/e2e/legacy_import_smoke.sh"
}

cd "$ROOT/EGTRAIN/QEGTRAIN"
export QEGTRAIN_E2E_SETTINGS_DIR="$SETTINGS_DIR"
for phase in "$@"; do
	"phase_${phase//-/_}"
done
