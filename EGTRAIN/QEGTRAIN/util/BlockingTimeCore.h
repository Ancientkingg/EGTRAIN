#ifndef BLOCKINGTIMECORE_H
#define BLOCKINGTIMECORE_H

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

/// \file
/// Qt-free blocking-time occupation type, shared-resource matcher and evidence-free pair headway core shared by the
/// capacity analysis and the macroscopic model export.

/// Time difference in seconds below which two blocking times count as touching or equal.
inline constexpr double kBlockingTimeToleranceSeconds = 1e-7;

/// One blocking time of a train on a block section or infrastructure element, as the capacity analysis and blocking-time
/// diagram read it.
struct BlockingTimeDiagramInput {
	std::string blockId;			  ///< Runtime ID of the occupied block section or element
	double startOccTime = -1.0;		  ///< Start of occupation in seconds; negative when missing
	double endOccTime = -1.0;		  ///< End of occupation in seconds; negative when missing
	double posStart = -1.0;			  ///< Route position of the start of the section in metres; negative when missing
	double posEnd = -1.0;			  ///< Route position of the end of the section in metres; negative when missing
	std::string switchName = "None";  ///< Name of the switch, or "None"
	std::string stationName = "None"; ///< Name of the station, or "None"
	bool isComplete = false;		  ///< True when the blocking time closed cleanly
	bool capacityCritical = false;	  ///< True when marked critical after capacity compression
	/// Start of the approach time in seconds; negative when unavailable.
	double startApproachTime = -1.0;
	/// Start of the running time in seconds; negative when unavailable.
	double startRunTime = -1.0;
	/// End of the running time in seconds; negative when unavailable.
	double endRunTime = -1.0;
	/// End of the clearing time in seconds; negative when unavailable.
	double endClearTime = -1.0;
	/// Route setup time in seconds; negative when unavailable.
	double setupTime = -1.0;
	/// Sight and reaction time in seconds; negative when unavailable.
	double sightReactionTime = -1.0;
	/// Route release time in seconds; negative when unavailable.
	double releaseTime = -1.0;
	/// Running time margin in seconds; negative when unavailable.
	double runTimeMargin = -1.0;
};

/// The blocks that a block id names, which the resource matcher compares: the first and the third field between "@"
/// signs, such as "71-B0" and "0-B1" for "@71-B0@-21.235000/@0-B1@-21.252000", or the id itself without such a field.
/// Empty for an empty id.
std::vector<std::string> comparableBlockTokens(const std::string& blockId);

/// Shared resource matcher used by diagram conflict classification, capacity analysis and macroscopic station headways.
/// Matches exact plain and decorated/composite components.
bool shareBlockingTimeResource(const std::string& firstBlockId, const std::string& secondBlockId);

/// True when the two blocking times share a comparable resource token.
bool shareBlockingTimeResource(const BlockingTimeDiagramInput& first, const BlockingTimeDiagramInput& second);

/// True when the occupation is complete and has a usable block id and valid non-negative times and positions with
/// endOccTime > startOccTime.
bool validBlockingTimeDiagramInput(const BlockingTimeDiagramInput& input);

/// A validated blocking time whose comparable block tokens have been interned to integer resource ids.
struct PreparedBlockingTime {
	double startOccTime = 0.0;	 ///< Start of occupation in seconds
	double endOccTime = 0.0;	 ///< End of occupation in seconds
	int firstResource = -1;		 ///< First interned comparable resource id, or -1 when none
	int secondResource = -1;	 ///< Second interned comparable resource id, or -1 when none
	std::size_t sourceIndex = 0; ///< Caller-defined index back to the source occupation
};

/// Interns comparable block tokens of block ids to dense integer ids so repeated comparisons avoid tokenising strings.
class BlockingTimeResourceInterner {
public:
	/// Returns the interned first and second resource ids for `blockId`, with -1 for an absent token.
	std::pair<int, int> internBlockId(std::string_view blockId);

	/// Builds a PreparedBlockingTime from an already-validated occupation, tagging it with `sourceIndex`.
	PreparedBlockingTime prepareValidated(const BlockingTimeDiagramInput& occupation, std::size_t sourceIndex = 0);

	/// Filters `occupations` with validBlockingTimeDiagramInput once and returns their prepared forms.
	std::vector<PreparedBlockingTime> prepare(const std::vector<BlockingTimeDiagramInput>& occupations);

private:
	/// Returns the dense integer id for `token`, inserting it when unseen.
	int internToken(std::string_view token);

	std::unordered_map<std::string, int> ids_; ///< Comparable token text to dense integer id
	std::string lookup_;					   ///< Reused lookup buffer to avoid per-call allocations
};

/// True when two prepared blocking times share an interned resource id.
inline bool shareBlockingTimeResource(const PreparedBlockingTime& first, const PreparedBlockingTime& second) {
	if (first.firstResource < 0 || second.firstResource < 0)
		return false;
	if (first.firstResource == second.firstResource || first.firstResource == second.secondResource)
		return true;
	return first.secondResource >= 0
		&& (first.secondResource == second.firstResource || first.secondResource == second.secondResource);
}

/// One pair of prepared occupations that achieves the largest candidate headway within kBlockingTimeToleranceSeconds.
struct BlockingTimeGoverningPair {
	std::size_t leaderSourceIndex = 0;	 ///< PreparedBlockingTime::sourceIndex of the leader occupation
	std::size_t followerSourceIndex = 0; ///< PreparedBlockingTime::sourceIndex of the follower occupation
	double leaderOffset = 0.0;			 ///< Leader endOccTime minus leaderReference
	double followerOffset = 0.0;		 ///< Follower startOccTime minus followerReference
	double candidateHeadway = 0.0;		 ///< leaderOffset minus followerOffset
};

/// Evidence-free minimum headway of a leader and a follower over prepared, validated occupations.
struct BlockingTimePairHeadway {
	bool hasSharedConstraint = false;		  ///< True when at least one pair shares a resource with finite candidate headway
	double minimumHeadway = -1.0;			  ///< Largest candidate headway; -1.0 without a shared constraint
	std::optional<double> criticalOccupation; ///< End minus start of the leader occupation in the first governing pair
};

/// Computes the minimum headway between prepared, validated occupations of a leader and a follower without building
/// governing-pair evidence. Both the capacity analysis and the macroscopic model export use this formula.
BlockingTimePairHeadway blockingTimePairHeadway(const std::vector<PreparedBlockingTime>& leader,
	const std::vector<PreparedBlockingTime>& follower, double leaderReference, double followerReference);

/// Computes the minimum headway and records every governing occupation pair (within kBlockingTimeToleranceSeconds of
/// the largest candidate headway) in `governingPairs`.
BlockingTimePairHeadway blockingTimePairHeadway(const std::vector<PreparedBlockingTime>& leader,
	const std::vector<PreparedBlockingTime>& follower, double leaderReference, double followerReference,
	std::vector<BlockingTimeGoverningPair>& governingPairs);

#endif // BLOCKINGTIMECORE_H
