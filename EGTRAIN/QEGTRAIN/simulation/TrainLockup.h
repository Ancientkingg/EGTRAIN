#ifndef TRAINLOCKUP_H
#define TRAINLOCKUP_H

#include <cstddef>
#include <string>
#include <vector>

struct SimulationRun;
class Train;

/// Duration in seconds of run time for which a group of trains must wait for each other before it is reported as a lock-up.
inline constexpr double kLockupThresholdSeconds = 300.0;

/// Hint appended to a lock-up notice when a blocked section is a stub or lies directly in front of one.
inline constexpr const char* kLockupStubHint =
	"A single-track restriction over the stub and the section in front of it may prevent this.";

/// One train's part in a lock-up: the waiting train, the section it may not enter, and a train of the lock-up that holds it.
struct LockupWait {
	std::string trainId;   ///< Description of the waiting train (Train::trainDescription).
	std::string sectionId; ///< ID of the section the train waits to enter.
	std::string heldById;  ///< Description of the train holding that section (Train::trainDescription).
};

/// Two or more trains that waited for each other for at least kLockupThresholdSeconds of run time.
struct TrainLockup {
	int startStep = 0;			   ///< Simulation step at which the trains first waited for each other.
	std::vector<LockupWait> waits; ///< Every train of the lock-up in the order of SimulationRun::trains.
	bool stubHint = false;		   ///< True when one of the blocked sections is a stub or lies directly in front of one.
};

/// Per-run state and lazily built section lookup tables with which detectLockups follows groups of waiting trains across steps.
struct LockupTracker {
	/// A group of trains waiting for each other (a strongly connected component of the wait graph), followed across steps.
	struct Candidate {
		std::vector<int> trains; ///< Indices in SimulationRun::trains of the trains of the group at its last step, ascending.
		int startStep = 0;		 ///< First step at which the group, or an earlier group sharing a train with it, waited.
		bool reported = false;	 ///< True once appended to SimulationRun::lockups; it then ends only when one of its trains moves.
	};

	/// Linked-list node in the per-step section-to-waiting-train map.
	struct HolderEntry {
		int trainIndex = -1; ///< Index of the waiting train in SimulationRun::trains.
		int next = -1;		 ///< Index of the next HolderEntry for the same section, or -1.
	};

	/// Iterative DFS frame for Tarjan's strongly connected components algorithm.
	struct TarjanFrame {
		int node = 0;			 ///< Local waiting-train index being explored.
		std::size_t edgePos = 0; ///< Next edge offset in edgeDst for node.
	};

	bool cacheBuilt = false; ///< True once the per-run tables below have been sized for the run's infrastructure and trains.

	/// Indexed by route index: 1 once routeSectionOccupied[r] has been populated.
	std::vector<char> routeOccupiedBuilt;
	/// For each populated route and section index, the distinct section numbers occupied when a train covers that section.
	std::vector<std::vector<std::vector<int>>> routeSectionOccupied;
	/// Indexed by section number: 1 when the section is a stub or lies directly in front of one; empty until a lock-up is described.
	std::vector<char> stubRelated;

	/// Groups of waiting trains followed from earlier steps, and reported lock-ups whose trains have not moved since.
	std::vector<Candidate> candidates;

	/// Step for which noteStandingTrainForLockups populated waiting, or -1 before stepping.
	int candidatesStep = -1;
	/// Scratch buffer of waiting train indices for the current step (reused across steps to avoid allocations).
	std::vector<int> waiting;
	/// Scratch buffer of head section indices for each train in waiting.
	std::vector<int> waitingHeadSection;
	/// Scratch buffer of pointers to the blocked section ID string for each train in waiting (null when none).
	std::vector<const std::string*> waitingSectionPtr;
	/// Scratch lookup indexed by train index: its slot in waiting, or -1.
	std::vector<int> waitingPosition;
	/// Scratch head pointer per section number into holderEntries, or -1.
	std::vector<int> holderHead;
	/// Scratch list of section numbers touched in holderHead during the current step.
	std::vector<int> touchedSections;
	/// Scratch pool of linked-list nodes backing holderHead.
	std::vector<HolderEntry> holderEntries;
	/// Scratch CSR offsets into edgeDst for each local waiting train (size wCount + 1).
	std::vector<std::size_t> edgeStart;
	/// Scratch flat destination list of wait-for edges in local waiting indices.
	std::vector<int> edgeDst;
	/// Scratch blocker train indices reused across calls to resolveWaitingTrain.
	std::vector<int> scratchBlockers;

	/// Scratch arrays reused by Tarjan's SCC pass when at least two waiting trains have outgoing wait edges.
	std::vector<int> tarjanIndex;
	std::vector<int> tarjanLow;			   ///< Low-link values for Tarjan's SCC pass.
	std::vector<char> tarjanOnStack;	   ///< On-stack flags for Tarjan's SCC pass.
	std::vector<int> tarjanStack;		   ///< Active node stack for Tarjan's SCC pass.
	std::vector<int> tarjanSccId;		   ///< Component ID assigned to each local waiting train.
	std::vector<TarjanFrame> tarjanFrames; ///< Explicit DFS stack for Tarjan's SCC pass.

	/// Prepares the per-step candidate buffer for step before movement records standing trains.
	void beginStep(int step) {
		candidatesStep = step;
		waiting.clear();
	}

	/// Returns the tracker to the state of a new run: no followed groups and no tables.
	void clear() { *this = LockupTracker(); }
};

/// Records a standing train belonging to run as a candidate during step; called by standing and final braking steps.
void noteStandingTrainForLockups(SimulationRun& run, const Train& train, int step);

/// Inspects standing trains after the signalling pass of step and appends newly matured lock-ups to run.lockups.
void detectLockups(SimulationRun& run, int step);

/// Formats one lock-up as a single human-readable line with clock start time, involved trains, wait pairs and optional stub hint.
std::string formatLockupNotice(const TrainLockup& lockup, long long startOffsetSeconds);

/// Writes Lockups.txt in outputFolder when run.lockups is non-empty; does nothing when no lock-up occurred.
void printLockups(const SimulationRun& run, const std::string& outputFolder);

#endif // TRAINLOCKUP_H
