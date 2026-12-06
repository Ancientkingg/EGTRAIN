#include "util/BlockingTimeCore.h"

#include <cmath>
#include <limits>

namespace {

bool hasBlockValue(std::string_view value) {
	return !value.empty() && value != "None";
}

/// Returns the first and third non-empty "@"-delimited fields of `blockId`, or `blockId` itself when none exist and
/// `blockId` is non-empty and not "None".
std::pair<std::string_view, std::string_view> extractComparableTokens(std::string_view blockId) {
	std::string_view first;
	std::string_view second;
	int validTokenIndex = 0;
	std::size_t pos = 0;
	while (pos < blockId.size()) {
		const std::size_t next = blockId.find('@', pos);
		const std::string_view token = next == std::string_view::npos
			? blockId.substr(pos)
			: blockId.substr(pos, next - pos);
		if (!token.empty()) {
			if (validTokenIndex == 0) {
				first = token;
			} else if (validTokenIndex == 2) {
				second = token;
				break;
			}
			++validTokenIndex;
		}
		if (next == std::string_view::npos)
			break;
		pos = next + 1;
	}
	if (first.empty() && hasBlockValue(blockId))
		first = blockId;
	return {first, second};
}

template <bool CollectGoverning>
BlockingTimePairHeadway computePairHeadway(const std::vector<PreparedBlockingTime>& leader,
	const std::vector<PreparedBlockingTime>& follower, double leaderReference, double followerReference,
	std::vector<BlockingTimeGoverningPair>* governingPairs) {
	if constexpr (CollectGoverning)
		governingPairs->clear();
	else
		(void)governingPairs;
	BlockingTimePairHeadway headway;
	double maximumCandidate = -std::numeric_limits<double>::infinity();
	for (const PreparedBlockingTime& leaderOccupation : leader) {
		for (const PreparedBlockingTime& followerOccupation : follower) {
			if (!shareBlockingTimeResource(leaderOccupation, followerOccupation))
				continue;
			const double leaderOffset = leaderOccupation.endOccTime - leaderReference;
			const double followerOffset = followerOccupation.startOccTime - followerReference;
			const double candidate = leaderOffset - followerOffset;
			if (!std::isfinite(candidate))
				continue;
			if (!headway.hasSharedConstraint || candidate > maximumCandidate + kBlockingTimeToleranceSeconds) {
				if constexpr (CollectGoverning)
					governingPairs->clear();
				maximumCandidate = candidate;
				headway.hasSharedConstraint = true;
				headway.criticalOccupation = leaderOccupation.endOccTime - leaderOccupation.startOccTime;
			} else if constexpr (CollectGoverning) {
				if (std::abs(candidate - maximumCandidate) > kBlockingTimeToleranceSeconds)
					continue;
			} else {
				continue;
			}
			if constexpr (CollectGoverning) {
				governingPairs->push_back({leaderOccupation.sourceIndex, followerOccupation.sourceIndex,
					leaderOffset, followerOffset, candidate});
			}
		}
	}
	if (headway.hasSharedConstraint)
		headway.minimumHeadway = maximumCandidate;
	return headway;
}

} // namespace

std::vector<std::string> comparableBlockTokens(const std::string& blockId) {
	const auto tokens = extractComparableTokens(blockId);
	std::vector<std::string> result;
	if (!tokens.first.empty())
		result.emplace_back(tokens.first);
	if (!tokens.second.empty())
		result.emplace_back(tokens.second);
	return result;
}

bool shareBlockingTimeResource(const std::string& firstBlockId, const std::string& secondBlockId) {
	const auto first = extractComparableTokens(firstBlockId);
	if (first.first.empty())
		return false;
	const auto second = extractComparableTokens(secondBlockId);
	if (second.first.empty())
		return false;
	if (first.first == second.first || (!second.second.empty() && first.first == second.second))
		return true;
	return !first.second.empty()
		&& (first.second == second.first || (!second.second.empty() && first.second == second.second));
}

bool shareBlockingTimeResource(const BlockingTimeDiagramInput& first, const BlockingTimeDiagramInput& second) {
	return shareBlockingTimeResource(first.blockId, second.blockId);
}

bool validBlockingTimeDiagramInput(const BlockingTimeDiagramInput& block) {
	return block.isComplete && hasBlockValue(block.blockId) && std::isfinite(block.startOccTime)
		&& std::isfinite(block.endOccTime) && std::isfinite(block.posStart) && std::isfinite(block.posEnd)
		&& block.startOccTime >= 0.0 && block.endOccTime > block.startOccTime
		&& block.posStart >= 0.0 && block.posEnd >= 0.0;
}

int BlockingTimeResourceInterner::internToken(std::string_view token) {
	if (token.empty())
		return -1;
	lookup_.assign(token.data(), token.size());
	const auto found = ids_.find(lookup_);
	if (found != ids_.end())
		return found->second;
	const int id = static_cast<int>(ids_.size());
	ids_.emplace(lookup_, id);
	return id;
}

std::pair<int, int> BlockingTimeResourceInterner::internBlockId(std::string_view blockId) {
	const auto tokens = extractComparableTokens(blockId);
	return {internToken(tokens.first), internToken(tokens.second)};
}

PreparedBlockingTime BlockingTimeResourceInterner::prepareValidated(const BlockingTimeDiagramInput& occupation,
	std::size_t sourceIndex) {
	const auto resources = internBlockId(occupation.blockId);
	return {occupation.startOccTime, occupation.endOccTime, resources.first, resources.second, sourceIndex};
}

std::vector<PreparedBlockingTime> BlockingTimeResourceInterner::prepare(
	const std::vector<BlockingTimeDiagramInput>& occupations) {
	std::vector<PreparedBlockingTime> prepared;
	prepared.reserve(occupations.size());
	for (std::size_t index = 0; index < occupations.size(); ++index) {
		if (!validBlockingTimeDiagramInput(occupations[index]))
			continue;
		prepared.push_back(prepareValidated(occupations[index], index));
	}
	return prepared;
}

BlockingTimePairHeadway blockingTimePairHeadway(const std::vector<PreparedBlockingTime>& leader,
	const std::vector<PreparedBlockingTime>& follower, double leaderReference, double followerReference) {
	return computePairHeadway<false>(leader, follower, leaderReference, followerReference, nullptr);
}

BlockingTimePairHeadway blockingTimePairHeadway(const std::vector<PreparedBlockingTime>& leader,
	const std::vector<PreparedBlockingTime>& follower, double leaderReference, double followerReference,
	std::vector<BlockingTimeGoverningPair>& governingPairs) {
	return computePairHeadway<true>(leader, follower, leaderReference, followerReference, &governingPairs);
}
