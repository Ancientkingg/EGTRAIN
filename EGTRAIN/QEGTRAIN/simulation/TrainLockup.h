#ifndef TRAINLOCKUP_H
#define TRAINLOCKUP_H

#include <cstddef>
#include <string>
#include <vector>

struct SimulationRun;
class Train;

/// Duration in seconds of run time for which a mutual wait cycle of the same trains must hold before it is reported as a lock-up.
inline constexpr double kLockupThresholdSeconds = 300.0;

/// Hint appended to a lock-up notice when a blocked section is a stub or lies directly in front of one.
inline constexpr const char* kLockupStubHint =
	"A single-track restriction over the stub and the section in front of it may prevent this.";

/// One train's part in a detected lock-up cycle: the waiting train, the section it may not enter, and the train that holds it.
struct LockupWait {
	std::string trainId;   ///< Description of the waiting train (Train::trainDescription).
	std::string sectionId; ///< ID of the section the train waits to enter.
	std::string heldById;  ///< Description of the train holding that section (Train::trainDescription).
};

/// A mutual wait cycle of two or more trains that held for at least kLockupThresholdSeconds of run time.
struct TrainLockup {
	int startStep = 0;			   ///< Simulation step at which the wait cycle first formed.
	std::vector<LockupWait> waits; ///< Trains in the cycle, each waiting for the next.
	bool stubHint = false;		   ///< True when one of the blocked sections is a stub or lies directly in front of one.
};

/// Per-run state and lazily built section lookup caches used by detectLockups to track mutual wait cycles across steps.
struct LockupTracker {
	/// A currently active wait cycle tracked across consecutive steps until it breaks or reaches kLockupThresholdSeconds.
	struct ActiveCycle {
		std::vector<int> trainIndices; ///< Canonical cycle of train indices in SimulationRun::trains, smallest index first.
		std::vector<LockupWait> waits; ///< Wait descriptions captured when the cycle formed.
		int startStep = 0;			   ///< First step at which this cycle held.
		bool stubHint = false;		   ///< True when a blocked section of the cycle is stub-related.
		bool reported = false;		   ///< True once this occurrence of the cycle has been appended to SimulationRun::lockups.
	};

	/// Base block numbers of a diverging-switch section on a moving-block route, used to resolve tail-dependent occupation.
	struct MovingDivBaseBlocks {
		int firstNumber = -1;  ///< Section number of the first base block in the route's traversal order, or -1.
		int secondNumber = -1; ///< Section number of the second base block in the route's traversal order, or -1.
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

	bool cacheBuilt = false;			///< True once the base lookup tables match the current infrastructure.
	bool stubRelatedBuilt = false;		///< True once stubRelated has been derived for the current infrastructure.
	std::size_t cachedRouteCount = 0;	///< Number of routes for which the cache was built.
	std::size_t cachedSectionCount = 0; ///< Number of numbered section IDs for which the cache was built.

	/// Indexed by route index: 1 once routeSectionOccupied[r] has been populated.
	std::vector<char> routeOccupiedBuilt;
	/// For each populated route and section index, the distinct section numbers occupied when a train covers that section.
	std::vector<std::vector<std::vector<int>>> routeSectionOccupied;
	/// For each populated route and section index, base block numbers for moving-block diverging switches.
	std::vector<std::vector<MovingDivBaseBlocks>> movingDivBaseBlocks;
	/// Indexed by section number: 1 when at least one station boundary uses that section as its entrance.
	std::vector<char> hasStationBoundary;
	/// Indexed by section number: 1 when the section is a stub or lies directly in front of one on an arriving or departing route.
	std::vector<char> stubRelated;

	/// Active wait cycles still holding after the previous step.
	std::vector<ActiveCycle> activeCycles;

	/// Step for which noteStandingTrainForLockups populated waiting, or -1 before stepping.
	int candidatesStep = -1;
	/// Scratch buffer of waiting train indices for the current step (reused across steps to avoid allocations).
	std::vector<int> waiting;
	/// Scratch buffer of head section indices for each train in waiting.
	std::vector<int> waitingHeadSection;
	/// Scratch buffer of tail section indices for each train in waiting.
	std::vector<int> waitingTailSection;
	/// Scratch buffer of pointers to the blocked section ID string for each train in waiting (null when none).
	std::vector<const std::string*> waitingSectionPtr;
	/// Scratch lookup indexed by train index: 1 while the train is in waiting, else 0.
	std::vector<char> isWaiting;
	/// Scratch lookup indexed by train index: its slot in waiting, or -1.
	std::vector<int> waitingPosition;
	/// Cached service-stop index per train for the dwell that started at cachedStopStart[i], avoiding repeated serviceStopOf scans.
	std::vector<int> cachedStopIndex;
	/// Value of Train::stop for which cachedStopIndex[i] was resolved, or -1.
	std::vector<int> cachedStopStart;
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

	/// Clears the tracked cycles and the cached route tables.
	void clear();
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
