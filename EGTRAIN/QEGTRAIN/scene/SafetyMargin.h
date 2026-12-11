#ifndef SAFETYMARGIN_H
#define SAFETYMARGIN_H

#include <algorithm>
#include <cmath>
#include <limits>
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

/// The distance in metres in which a train at speed (m/s) stops with deceleration (m/s2), or 0 for a deceleration that is not above 0.
inline double safetyBrakingDistanceM(double speed, double deceleration) {
	return deceleration > 0 ? speed * speed / (2 * deceleration) : 0.0;
}

/// The safety margin of a run: its kind and the parameters of the kinds that grow with speed.
struct SafetyMarginRule {
	SafetyMarginKind kind = SafetyMarginKind::Fixed;			///< The kind of margin.
	double timeGapSeconds = kDefaultSafetyMarginTimeGapSeconds; ///< The time gap of the time gap kind (s).
	double delaySeconds = kDefaultSafetyMarginDelaySeconds;		///< The delay of the relative braking kind (s).

	/// The margin in metres that a follower at followerSpeed (m/s) keeps behind the tail of a leader at leaderSpeed, with the
	/// minimum margin minimumM and the service braking decelerations of both trains (m/s2). A train at speed v with deceleration b
	/// stops in v^2 / (2 b); a deceleration that is not above 0 adds no braking distance.
	double marginM(double minimumM, double followerSpeed, double followerDeceleration, double leaderSpeed, double leaderDeceleration) const {
		return brakingMarginM(minimumM, followerSpeed, followerDeceleration, leaderSpeed, leaderDeceleration) + speedMarginM(followerSpeed);
	}

	/// The part of marginM that a follower at followerSpeed (m/s) runs in the time gap or in the delay: 0 for the fixed kind.
	double speedMarginM(double followerSpeed) const {
		switch (kind) {
			case SafetyMarginKind::TimeGap:
				return followerSpeed * timeGapSeconds;
			case SafetyMarginKind::RelativeBraking:
				return followerSpeed * delaySeconds;
			case SafetyMarginKind::Fixed:
				break;
		}
		return 0.0;
	}

	/// The part of marginM that a follower may never be inside: the minimum, plus for the relative braking kind the braking distance
	/// of the follower beyond that of the leader. The time gap and the distance run in the delay are left out.
	double brakingMarginM(double minimumM, double followerSpeed, double followerDeceleration, double leaderSpeed, double leaderDeceleration) const {
		if (kind != SafetyMarginKind::RelativeBraking)
			return minimumM;
		return minimumM
			+ std::max(0.0, safetyBrakingDistanceM(followerSpeed, followerDeceleration) - safetyBrakingDistanceM(leaderSpeed, leaderDeceleration));
	}

	/// The largest follower speed (m/s) at which the margin beyond the minimum (brakingMarginM at no more than leaderSpeed plus
	/// speedMarginM) does not exceed availableExtraM (m), given followerDeceleration, leaderSpeed and leaderDeceleration (m/s and m/s2).
	/// Returns infinity when the margin stays within availableExtraM at every speed, and 0 when availableExtraM is below 0.
	double maxFollowerSpeedMs(double availableExtraM, double followerDeceleration, double leaderSpeed, double leaderDeceleration) const {
		if (availableExtraM < 0.0)
			return 0.0;
		if (kind == SafetyMarginKind::Fixed)
			return std::numeric_limits<double>::infinity();
		if (kind == SafetyMarginKind::TimeGap)
			return timeGapSeconds > 0.0 ? availableExtraM / timeGapSeconds : std::numeric_limits<double>::infinity();
		const double delay = std::max(0.0, delaySeconds);
		const double clampedLeader = std::max(0.0, leaderSpeed);
		const double leaderDistance = safetyBrakingDistanceM(clampedLeader, leaderDeceleration);
		const double brakingAtLeader = std::max(0.0, safetyBrakingDistanceM(clampedLeader, followerDeceleration) - leaderDistance);
		if (brakingAtLeader == 0.0)
			return delay > 0.0 ? availableExtraM / delay : std::numeric_limits<double>::infinity();
		const double equalBrakingSpeed = std::sqrt(2.0 * followerDeceleration * leaderDistance);
		if (delay > 0.0 && availableExtraM <= delay * equalBrakingSpeed)
			return availableExtraM / delay;
		if (delay == 0.0 && availableExtraM >= brakingAtLeader)
			return std::numeric_limits<double>::infinity();
		if (availableExtraM <= brakingAtLeader + delay * clampedLeader) {
			const double bDelay = followerDeceleration * delay;
			const double rhs = 2.0 * followerDeceleration * (leaderDistance + availableExtraM);
			return rhs <= 0.0 ? 0.0 : rhs / (bDelay + std::sqrt(bDelay * bDelay + rhs));
		}
		return delay > 0.0 ? (availableExtraM - brakingAtLeader) / delay : std::numeric_limits<double>::infinity();
	}
};

#endif // SAFETYMARGIN_H
