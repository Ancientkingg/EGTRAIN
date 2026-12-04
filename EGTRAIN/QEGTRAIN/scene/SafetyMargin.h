#ifndef SAFETYMARGIN_H
#define SAFETYMARGIN_H

#include <algorithm>
#include <optional>
#include <string>

/// How a train at level 3 or 4 sets the safety margin that it keeps behind the tail of the train ahead
/// (simulation_settings.safety_margin_kind).
enum class SafetyMarginKind {
	Fixed,			///< "fixed": the minimum margin (end_of_authority_margin_m) at every speed.
	TimeGap,		///< "time_gap": the minimum plus the speed of the follower times the time gap.
	RelativeBraking ///< "relative_braking": the minimum, plus the braking distance of the follower beyond that of the leader, plus
					///< the distance that the follower runs in the delay.
};

/// The kind of safety margin when the scene gives none.
inline constexpr const char* kDefaultSafetyMarginKind = "fixed";
/// The time gap in seconds of the time gap kind when the scene gives none.
inline constexpr double kDefaultSafetyMarginTimeGapSeconds = 1.0;
/// The delay in seconds of the relative braking kind when the scene gives none.
inline constexpr double kDefaultSafetyMarginDelaySeconds = 0.5;
/// The largest value of simulation_settings.safety_margin_time_gap_seconds and safety_margin_delay_seconds.
inline constexpr double kMaxSafetyMarginSeconds = 60.0;

/// The kind that `name` names in scene.json ("fixed", "time_gap" or "relative_braking"), or none.
inline std::optional<SafetyMarginKind> safetyMarginKindNamed(const std::string& name) {
	if (name == "fixed")
		return SafetyMarginKind::Fixed;
	if (name == "time_gap")
		return SafetyMarginKind::TimeGap;
	if (name == "relative_braking")
		return SafetyMarginKind::RelativeBraking;
	return std::nullopt;
}

/// The safety margin of a run: its kind and the parameters of the kinds that grow with speed.
struct SafetyMarginRule {
	SafetyMarginKind kind = SafetyMarginKind::Fixed;					   ///< The kind of margin.
	double timeGapSeconds = kDefaultSafetyMarginTimeGapSeconds; ///< The time gap of the time gap kind (s).
	double delaySeconds = kDefaultSafetyMarginDelaySeconds;	   ///< The delay of the relative braking kind (s).

	/// The margin in metres that a follower at followerSpeed (m/s) keeps behind the tail of a leader at leaderSpeed, with the
	/// minimum margin minimumM and the service braking decelerations of both trains (m/s2), which are above 0. A train at speed v
	/// with deceleration b stops in v^2 / (2 b).
	double marginM(double minimumM, double followerSpeed, double followerDeceleration, double leaderSpeed, double leaderDeceleration) const {
		switch (kind) {
			case SafetyMarginKind::TimeGap:
				return minimumM + followerSpeed * timeGapSeconds;
			case SafetyMarginKind::RelativeBraking: {
				const double follower = followerSpeed * followerSpeed / (2 * followerDeceleration);
				const double leader = leaderSpeed * leaderSpeed / (2 * leaderDeceleration);
				return minimumM + std::max(0.0, follower - leader) + followerSpeed * delaySeconds;
			}
			case SafetyMarginKind::Fixed:
				break;
		}
		return minimumM;
	}
};

#endif // SAFETYMARGIN_H
