#ifndef DISPATCHCONTROLLER_H
#define DISPATCHCONTROLLER_H

#include "simulation/GuiSimulationSnapshot.h"
#include "app/GuiReplayHistory.h"
#include "simulation/RollingStock.h"
#include "simulation/RunControl.h"

#include <QObject>
#include <atomic>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

#ifdef signals
/// Set when the Qt keyword signals is defined here. SceneModel.h has a member of that name, so the keyword is removed
/// while it is included and defined again after it.
#define EGTRAIN_RESTORE_SIGNALS_KEYWORD
#undef signals
#endif
#include "scene/SceneModel.h"
#ifdef EGTRAIN_RESTORE_SIGNALS_KEYWORD
#define signals Q_SIGNALS
#undef EGTRAIN_RESTORE_SIGNALS_KEYWORD
#endif
// After SceneModel.h, which it includes.
#include "simulation/DispatchMeasures.h"

struct DispatchLive;
struct SimulationRun;

/// A short turn that a train of the prepared run can take (DispatchController::trainShortTurns).
struct ShortTurnOption {
	std::string station = {}; ///< The station where the train turns (Node::stationName).
	int returnTrain = -1;	  ///< The index in the run of the train that it continues as.
};

/// The snapshot of a run at a step. It reads the run and changes nothing. The thread that steps the run builds it, and the
/// window and the live stream see the run through it.
/// For each ID of watchedPassengers, the snapshot holds what the Passenger Monitor shows of that passenger at the step
/// (GuiSimulationSnapshot::watchedPassengers); the other passengers are not read for it.
GuiSimulationSnapshot buildGuiSimulationSnapshot(const SimulationRun& run, int step, const std::vector<std::string>& watchedPassengers = {});

/// Prepares a scene into the run of the process and runs it.
///
/// The process has one controller, the global simulation, and every controller works on defaultRun(). prepareScene, resetState,
/// the live stream functions and the reading of the results are called on the GUI thread, or on the main thread of a run without
/// a window, while no run is going on. runSimulation runs on the thread of a SimulationWorker in the window and on the main thread
/// without a window. The signals of a run are emitted on the thread of the run.
class DispatchController : public QObject {
	Q_OBJECT

public:
	/// A controller without a live stream, with snapshots on.
	explicit DispatchController(QObject* parent = nullptr);
	/// Ends the live stream, if it runs.
	~DispatchController() override;

	/// Builds the run of the scene apart from the run of the controller and puts it in its place when the scene is
	/// ready. A scene that is not ready ends the run that was there: the controller then holds a new run. The run gets the
	/// signalling areas and the kind of safety margin of the scene, with the level and the kind of the scenario in their place
	/// when it sets them (sceneAsRunByScenario). InitialParameters::signallingLevelOverride then changes the levels. The scene
	/// itself is not changed.
	///
	/// selectedScenarioId names the scenario whose signalling, incidents and delays apply; empty takes the default scenario of
	/// the scene, or its first. selectedOccurrences lists the service occurrences that run; empty runs them all. The run takes
	/// a copy of initial_variables as its settings, writes to its output folder, which is made if needed, and starts without
	/// the files that a run appends to. Returns the diagnostics of the validation and the builders, the error run.output.folder
	/// when the output folder cannot be made, and the error run.output.file when such a file cannot be removed.
	std::vector<SceneDiagnostic> prepareScene(const SceneModel& scene,
		const std::string& selectedScenarioId = {},
		const SceneRunSelection& selectedOccurrences = {});

	/// Returns the controller to a new run: the run of the process is cleared, the infrastructure included, and a waiting
	/// snapshot is dropped.
	void resetState();

	/// The run that prepareScene made, with the results after it has been run. While a SimulationWorker is running,
	/// the thread that steps the run owns its state, and the window reads only what a step does not change (the
	/// infrastructure) and sees the rest through the snapshots. Results are read after the worker has joined.
	const SimulationRun& run() const;
	/// The same run with write access, for the stages of the controller and for tests. The thread rules of run() apply.
	SimulationRun& mutableRun();

	/// Runs the prepared run on the calling thread: the steps, then the energy, the timetable points, the delay statistics,
	/// the blocking times and the output files. A stop is checked between these stages and ends the run there. A run without
	/// trains is not run: it emits executionRejected and logs an error. The control of the run is that of
	/// SimulationWorker::active(), or a new one when there is no worker. An exception ends the run, also an output file that
	/// cannot be written ("Cannot write <path>: <reason>"): its text goes to lastRunError() and the log, and executionFailed is
	/// emitted. The function itself does not throw.
	void runSimulation();

	/// The steps of a run, t from 0 while t < settings.times, each in seconds from the start of the run. Before a step the control
	/// of the run applies its commands, pause, stop and step delay; runSimulationStep (simulation/Simulation.h) runs the step, and the
	/// snapshot of the step is published after it. Called by runSimulation, which sets the control of the run first.
	void Train_Simulation_Mixed_Signalling_With_Passengers();

	/// Appends the service path diagram of each train that departs before the end of the run to
	/// TrainTrajectories/TrainServicePathDiagram.txt in the output folder of the run. The window calls it after a run that was
	/// neither stopped nor failed, and main after a run that completed. Returns "Cannot write <path>: <reason>", which also goes
	/// to the log, when the file cannot be written, and an empty string otherwise.
	std::string printLastTrainServicePathDiagram();

	/// Takes the newest snapshot that a step published, or nullptr when none waits. The GUI thread calls it after
	/// snapshotAvailable.
	std::shared_ptr<const GuiSimulationSnapshot> takeSimulationSnapshot();
	/// A run that nothing draws needs no snapshots and no replay history. Off, the
	/// run builds neither. Call this before the run starts.
	void setSnapshotsEnabled(bool enabled) { snapshotsEnabled_ = enabled; }
	/// Drops the replay history of the last run. The thread rule of takeReplayCandidate applies.
	void resetReplayCandidate() { replayCandidate_.clear(); }
	/// Hands over the replay history that the last run recorded and keeps an empty one. Only call this on the GUI thread before
	/// launch or after the worker has joined.
	GuiReplayHistory takeReplayCandidate() { return std::exchange(replayCandidate_, GuiReplayHistory()); }
	/// True when the last run executed every stage, also if a stop arrived after its last check.
	bool lastRunCompleted() const { return runCompleted_; }
	/// Why the last run ended with an error, or empty when it did not. Read it after the run has returned.
	const std::string& lastRunError() const { return runError_; }
	/// The control of the run that started last, also when it has ended: the control of the window's
	/// SimulationWorker, or the one that a run without a worker made for itself. Call this on the thread
	/// that runs the simulation, or after the run has returned.
	std::shared_ptr<RunControl> runControl() const { return runControl_; }
	/// Hands a measure that a dispatcher took by hand to the run that goes on, which applies it at the top of its next step
	/// (applyQueuedMeasures). False when the run has no step left to apply it in, or no run goes on. It may be called from any
	/// thread.
	bool submitMeasure(DispatchMeasure measure) { return byHandMeasures_.submit(std::move(measure)); }
	/// The stations at which the train of the prepared run with this index still calls when its head is at headMetres along its
	/// route (stopsAhead), from a copy of its stops that prepareScene makes before the run starts, so that the window does not read
	/// the trains while the run goes on. Empty for an index that the run does not have. Call this on the GUI thread.
	std::vector<std::string> trainStopsAhead(int trainIndex, double headMetres) const;
	/// The short turns that the layout lets the train of the prepared run with this index take at the stations that it still calls
	/// at when its head is at headMetres (shortTurnLayoutRefusal, stopsAhead), in the order of its stops, from a list that
	/// prepareScene makes before the run starts. Whether the return train has entered yet is for the caller to check. Empty for an
	/// index that the run does not have. Call this on the GUI thread.
	std::vector<ShortTurnOption> trainShortTurns(int trainIndex, double headMetres) const;
	/// Asks the run about the passengers with these IDs: from the next step on, each snapshot holds their state, plan and events
	/// (GuiSimulationSnapshot::watchedPassengers). The window calls it on the GUI thread while the run goes on, and the thread of
	/// the run reads it when it builds a snapshot, so that the window never reads the passengers or the history of a running run.
	/// Empty asks for none; prepareScene starts each run with none.
	void watchPassengers(const std::vector<std::string>& ids);
	/// The IDs that watchPassengers set last. Any thread may call it.
	std::vector<std::string> watchedPassengers() const;
	/// While the run is paused at `step` (the last step it ran), publishes a snapshot of that step again for the window when
	/// watchPassengers changed the IDs since the last snapshot, so that the details of the passengers show without a step. The
	/// thread of the run calls it while it waits in the pause; it does nothing for a step below 0 or without snapshots.
	void republishForWatchedPassengers(int step);
	/// Asks the run to search its passengers (findPassengers) once, at the top of its next step or at once while it is paused,
	/// and replaces a search that it has not done yet. `request` numbers the search for the window. When the search is done,
	/// passengerSearchReady is emitted on the thread of the run. Call it on the GUI thread.
	void requestPassengerSearch(const PassengerQuery& query, int request);
	/// Takes the result of the latest search that the run did, or nothing when none waits. Call it on the GUI thread after
	/// passengerSearchReady.
	std::optional<PassengerSearchResult> takePassengerSearch();
	/// Does the search that requestPassengerSearch asked for, if one waits, on the run as it is now, and emits
	/// passengerSearchReady. The thread of the run calls it at the top of each step and while it waits in a pause.
	void answerPassengerSearch();
	/// Sets the output folder that prepareScene applies to the run it prepares; empty keeps the folder of initial_variables.
	/// Call this on the GUI thread; a run keeps the folder it was prepared with.
	void setNextRunOutputFolder(const std::string& folder) { nextRunOutputFolder_ = folder; }
	/// The output folder that prepareScene applies to the next run, or empty. Call this on the GUI thread.
	const std::string& nextRunOutputFolder() const { return nextRunOutputFolder_; }
	/// Makes the output folder that prepareScene gives the next run, and its subfolders: the folder of
	/// setNextRunOutputFolder, else the output folder of initial_variables, else Output. Returns the error
	/// run.output.folder when one cannot be made. The window calls it before it lets go of the last run, so that a folder
	/// that cannot be made leaves that run as it was. Call this on the GUI thread.
	std::optional<SceneDiagnostic> makeNextRunOutputFolders() const;

	/// Starts the live stream (see io/LiveServer.h): every run that follows publishes a hello frame, a state
	/// frame for every every-th step and the events of its end, and the stream outlives the runs. The endpoint
	/// file goes to endpointDirectory. With commands, the commands that clients send (pause, resume, stop and
	/// set_delay_ms) are handed to the control of the run at the top of each step, also while the run is
	/// paused, and each is reported as an applied or rejected event. Call this before prepareScene and while no
	/// run is going on. Returns false with the reason in *error when the server cannot start. A process that
	/// never calls it has no server, no thread and no socket, and its runs build nothing for the stream.
	/// A port of 0 takes a free port, and an every below 1 counts as 1.
	bool startLive(int port, int every, bool commands, const std::filesystem::path& endpointDirectory, std::string* error = nullptr);
	/// Sends the frames that are still queued and ends the stream. Call this while no run is going on.
	void stopLive();
	/// "tcp://127.0.0.1:<port>" of the state socket, or empty while the stream is off.
	std::string liveEndpoint() const;

signals:
	/// A step has published a snapshot and no earlier one waits to be taken. Fetch it with takeSimulationSnapshot.
	void snapshotAvailable();
	/// The run has done a search that requestPassengerSearch asked for. Fetch it with takePassengerSearch.
	void passengerSearchReady();
	/// Execution-thread observations, independent of GUI result availability: runSimulation turns down a run without trains.
	void executionRejected();
	/// Execution-thread observation: runSimulation starts the run.
	void executionBegan();
	/// Execution-thread observation, emitted once for each run that began: elapsedMs is the time since executionBegan in
	/// milliseconds, and cancelled is true for a run that a stop ended.
	void executionReturned(qint64 elapsedMs, bool cancelled);
	/// Execution-thread observation: the steps have ended and the stages after them start.
	void executionPostprocessing();
	/// Execution-thread observation: an exception ended the run. elapsedMs is the time since runSimulation started, in
	/// milliseconds.
	void executionFailed(qint64 elapsedMs);

private:
	// The body of runSimulation, which catches what it throws.
	void runSimulationStages();
	void beginScenePreparation();
	// The output folder of the next run, as makeNextRunOutputFolders describes it.
	std::string resolvedNextRunOutputFolder() const;
	void publishSimulationSnapshot(int step);

	GuiSimulationSnapshotMailbox snapshotMailbox_;
	GuiReplayHistory replayCandidate_;
	std::unique_ptr<DispatchLive> live_;
	// Name of the scene that prepareScene prepared last. It is kept only while the live stream runs.
	std::string liveSceneName_;
	// The scene that prepareScene prepared last has passengers; kept only while the live stream runs.
	bool liveSceneHasPassengers_ = false;
	bool snapshotsEnabled_ = true;
	std::atomic<bool> runCompleted_{false};
	std::string runError_;
	std::shared_ptr<RunControl> runControl_ = std::make_shared<RunControl>();
	MeasureQueue byHandMeasures_;
	// The stops of each train of the prepared run, copied by prepareScene for trainStopsAhead.
	std::vector<std::vector<RunStop>> trainStops_;
	/// The short turns that the layout allows for each train of the prepared run, as its stop and the index of the return train,
	/// found by prepareScene for trainShortTurns.
	std::vector<std::vector<std::pair<int, int>>> shortTurns_;
	std::string nextRunOutputFolder_;
	mutable std::mutex watchMutex_;					  ///< Guards watchedPassengers_ and the search, which the GUI thread and the thread of the run share.
	std::vector<std::string> watchedPassengers_;	  ///< The IDs that watchPassengers set last.
	std::atomic<bool> watchChanged_{false};			  ///< watchPassengers changed the IDs since republishForWatchedPassengers last looked.
	std::optional<PassengerQuery> searchQuery_;		  ///< The search that the run has still to do.
	int searchRequest_ = 0;							  ///< The number of that search.
	std::atomic<bool> searchWaiting_{false};		  ///< searchQuery_ holds a search, which the thread of the run looks at once a step.
	std::optional<PassengerSearchResult> searchDone_; ///< The result of the latest search, until the window takes it.
};

/// The controller of the process. SimulationWorker(QObject*) runs it, and main and the window prepare and read their runs with it.
extern DispatchController simulation;

#endif // DISPATCHCONTROLLER_H
