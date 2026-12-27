#ifndef SAFETYMARGIN_H
#define SAFETYMARGIN_H

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <string>

/// How a train at level 3 or 4 sets the safety margin that it keeps behind the tail of the train ahead
/// (simulation_settings.safety_margin_kind).
enum class SafetyMarginKind {
	Fixed,			 ///< "fixed": the minimum margin (end_of_authority_margin_m) at every speed.
	TimeGap,		 ///< "time_gap": the minimum plus the speed of the follower times the time gap.
	RelativeBraking, ///< "relative_braking": the minimum, plus the braking distance of the follower beyond that of the leader, plus
					 ///< the distance that the follower runs in the delay.
	Dynamic			 ///< "dynamic": the minimum plus a part for each risk factor of the two trains (SafetyMarginParts).
};

/// The kind of safety margin when the scene gives none.
inline constexpr const char* kDefaultSafetyMarginKind = "fixed";
/// The time gap in seconds of the time gap kind when the scene gives none.
inline constexpr double kDefaultSafetyMarginTimeGapSeconds = 1.0;
/// The delay in seconds of the relative braking kind when the scene gives none.
inline constexpr double kDefaultSafetyMarginDelaySeconds = 0.5;
/// The communication delay in seconds of the dynamic kind when the scene gives none.
inline constexpr double kDefaultSafetyMarginCommunicationDelaySeconds = 1.0;
/// The control delay in seconds of a train of the dynamic kind when neither its train units nor the scene give one.
inline constexpr double kDefaultSafetyMarginControlDelaySeconds = 1.0;
/// The odometer error in metres of the dynamic kind at a signal when the scene gives none.
inline constexpr double kDefaultSafetyMarginOdometerErrorM = 5.0;
/// The share of the distance since the last signal that the dynamic kind adds to that error when the scene gives none.
inline constexpr double kDefaultSafetyMarginOdometerErrorShare = 0.05;
/// The error in metres of satellite positioning of the dynamic kind when the scene gives none.
inline constexpr double kDefaultSafetyMarginGnssErrorM = 0.0;
/// The largest value of the settings of the safety margin that are times in seconds, and of the control delay of a train unit.
inline constexpr double kMaxSafetyMarginSeconds = 60.0;
/// The largest value of simulation_settings.safety_margin_odometer_error_m and safety_margin_gnss_error_m.
inline constexpr double kMaxSafetyMarginErrorM = 100.0;
/// The emergency deceleration in m/s2 of a train unit that gives none and does not brake harder in service.
inline constexpr double kDefaultEmergencyDecelerationMs2 = 1.2;

/// The names of a kind of safety margin.
struct SafetyMarginKindName {
	SafetyMarginKind kind; ///< The kind.
	const char* key;	   ///< Its value of safety_margin_kind in the files of a scene.
	const char* label;	   ///< Its name in the editors.
};
/// Every kind of safety margin with its names, in the order in which the editors list them.
inline constexpr std::array<SafetyMarginKindName, 4> kSafetyMarginKindNames = {{
	{SafetyMarginKind::Fixed, "fixed", "Fixed"},
	{SafetyMarginKind::TimeGap, "time_gap", "Time gap"},
	{SafetyMarginKind::RelativeBraking, "relative_braking", "Relative braking"},
	{SafetyMarginKind::Dynamic, "dynamic", "Dynamic (risk factors)"},
}};

/// The names of the kind that `key` names in the files of a scene, or null when it names none.
inline const SafetyMarginKindName* safetyMarginKindName(const std::string& key) {
	const auto found = std::find_if(kSafetyMarginKindNames.begin(), kSafetyMarginKindNames.end(),
		[&key](const SafetyMarginKindName& name) { return key == name.key; });
	return found == kSafetyMarginKindNames.end() ? nullptr : &*found;
}

/// The kind that `key` names in the files of a scene, or none.
inline std::optional<SafetyMarginKind> safetyMarginKindNamed(const std::string& key) {
	const SafetyMarginKindName* const name = safetyMarginKindName(key);
	return name ? std::optional<SafetyMarginKind>(name->kind) : std::nullopt;
}

/// The distance in metres in which a train at speed (m/s) stops with deceleration (m/s2), or 0 for a deceleration that is not above 0.
inline double safetyBrakingDistanceM(double speed, double deceleration) {
	return deceleration > 0 ? speed * speed / (2 * deceleration) : 0.0;
}

/// The emergency deceleration (m/s2) of a train unit with service deceleration serviceMs2 that gives emergencyMs2, or none.
inline double emergencyDecelerationMs2(const std::optional<double>& emergencyMs2, double serviceMs2) {
	return emergencyMs2.value_or(std::max(kDefaultEmergencyDecelerationMs2, serviceMs2));
}

/// One train of a pair as the dynamic kind counts it.
struct SafetyMarginTrain {
	double speedMs = 0.0;			  ///< Its speed (m/s).
	double decelerationMs2 = 0.0;	  ///< The service deceleration of a follower, or the emergency deceleration of a leader (m/s2).
	double controlDelaySeconds = 0.0; ///< The time from receiving data to a change of its traction or brakes (s).
	double positionErrorM = 0.0;	  ///< The largest error of its position (m), SafetyMarginRule::positionErrorM.
};

/// The braking distance (m) of leader that follower, behind it, may count on: that of its emergency braking, but no more than
/// follower would need from the speed of leader. A leader with weaker brakes runs on for longer than follower, so the two are
/// nearest while both still brake, at the moment when their speeds are equal, and not where they stand.
inline double countedLeaderBrakingM(const SafetyMarginTrain& follower, const SafetyMarginTrain& leader) {
	return std::min(safetyBrakingDistanceM(leader.speedMs, leader.decelerationMs2), safetyBrakingDistanceM(leader.speedMs, follower.decelerationMs2));
}

/// The parts of the margin of the dynamic kind, in metres.
struct SafetyMarginParts {
	double positionM = 0.0;		 ///< The errors of the positions of both trains.
	double communicationM = 0.0; ///< What the follower runs further than the leader in the communication delay.
	double controlM = 0.0;		 ///< What the follower runs in its control delay beyond what the leader runs in its own.
	double emergencyM = 0.0;	 ///< The service braking distance of the follower beyond that of the leader (countedLeaderBrakingM).
	double constantM = 0.0;		 ///< The minimum margin, which also two standing trains keep.

	/// The margin, which is the sum of the parts.
	double totalM() const { return positionM + communicationM + controlM + emergencyM + constantM; }
	/// The parts for the two delays, which grow with the speed of the follower.
	double delaysM() const { return communicationM + controlM; }
};

/// The safety margin of a run: its kind and the parameters of the kinds that grow with speed.
struct SafetyMarginRule {
	SafetyMarginKind kind = SafetyMarginKind::Fixed;								  ///< The kind of margin.
	double timeGapSeconds = kDefaultSafetyMarginTimeGapSeconds;						  ///< The time gap of the time gap kind (s).
	double delaySeconds = kDefaultSafetyMarginDelaySeconds;							  ///< The delay of the relative braking kind (s).
	double communicationDelaySeconds = kDefaultSafetyMarginCommunicationDelaySeconds; ///< The communication delay of the dynamic kind (s).
	double odometerErrorM = kDefaultSafetyMarginOdometerErrorM;						  ///< The odometer error of the dynamic kind at a signal (m).
	double odometerErrorShare = kDefaultSafetyMarginOdometerErrorShare;				  ///< The share of the distance since that signal added to it.
	double gnssErrorM = kDefaultSafetyMarginGnssErrorM;								  ///< The error of satellite positioning of the dynamic kind (m).

	/// The age in whole steps of stepSeconds (s) of what a follower at level 4 knows of its leader, for the dynamic kind: the
	/// communication delay rounded up, and at least 1, because a train reads what the other trains reported in the step before.
	int communicationSteps(double stepSeconds) const { return std::max(1, static_cast<int>(std::ceil(communicationDelaySeconds / stepSeconds))); }

	/// The largest error (m) of the position of a train whose head is sinceSignalM (m) past the last signal, for the dynamic kind.
	double positionErrorM(double sinceSignalM) const { return odometerErrorM + odometerErrorShare * sinceSignalM + gnssErrorM; }

	/// The margin of the dynamic kind that follower keeps behind the tail of leader, with the minimum margin minimumM (m), after
	/// Quaglietta et al. (2022), https://doi.org/10.1016/j.jrtpm.2022.100313. When relativeBraking is false the trains are an
	/// absolute braking distance apart, and the communication and emergency parts are 0.
	SafetyMarginParts dynamicParts(double minimumM, const SafetyMarginTrain& follower, const SafetyMarginTrain& leader, bool relativeBraking) const {
		SafetyMarginParts parts;
		parts.constantM = minimumM;
		parts.positionM = follower.positionErrorM + leader.positionErrorM;
		parts.controlM = std::max(0.0, follower.controlDelaySeconds * follower.speedMs - leader.controlDelaySeconds * leader.speedMs);
		if (relativeBraking) {
			parts.communicationM = std::max(0.0, communicationDelaySeconds * (follower.speedMs - leader.speedMs));
			parts.emergencyM = std::max(0.0, safetyBrakingDistanceM(follower.speedMs, follower.decelerationMs2) - countedLeaderBrakingM(follower, leader));
		}
		return parts;
	}

	/// The highest speed (m/s) at which follower, whatever its speedMs, can run for the next stepSeconds (s) and still keep the margin
	/// of the dynamic kind, when roomM (m) is left between its head and the end of the parts of the margin that do not depend on its
	/// speed. In that time its own position error grows with the distance that it runs. When relativeBraking is false the train keeps
	/// its whole braking distance besides the margin. 0 when roomM is not above 0.
	double maxDynamicSpeedMs(double roomM, double stepSeconds, const SafetyMarginTrain& follower, const SafetyMarginTrain& leader,
		bool relativeBraking) const {
		if (roomM <= 0.0)
			return 0.0;
		const double perSpeed = stepSeconds * (1.0 + odometerErrorShare);
		const double communicationDelay = relativeBraking ? communicationDelaySeconds : 0.0;
		const double leaderBraking = relativeBraking ? countedLeaderBrakingM(follower, leader) : 0.0;
		const double leaderControl = leader.controlDelaySeconds * leader.speedMs;
		const auto usedAt = [&](double speed) {
			return speed * perSpeed + std::max(0.0, communicationDelay * (speed - leader.speedMs))
				+ std::max(0.0, follower.controlDelaySeconds * speed - leaderControl)
				+ std::max(0.0, safetyBrakingDistanceM(speed, follower.decelerationMs2) - leaderBraking);
		};
		// Each part is 0 up to a speed of its own and grows from there, so it counts at the result when that speed leaves room. The
		// parts that count make one equation square v^2 + linear v = room.
		double square = 0.0, linear = perSpeed, room = roomM;
		if (follower.decelerationMs2 > 0.0 && usedAt(std::sqrt(2.0 * follower.decelerationMs2 * leaderBraking)) < roomM) {
			square = 1.0 / (2.0 * follower.decelerationMs2);
			room += leaderBraking;
		}
		if (usedAt(leader.speedMs) < roomM) {
			linear += communicationDelay;
			room += communicationDelay * leader.speedMs;
		}
		if (follower.controlDelaySeconds > 0.0 && usedAt(leaderControl / follower.controlDelaySeconds) < roomM) {
			linear += follower.controlDelaySeconds;
			room += leaderControl;
		}
		return 2.0 * room / (linear + std::sqrt(linear * linear + 4.0 * square * room));
	}

	/// The margin in metres of the other kinds that a follower at followerSpeed (m/s) keeps behind the tail of a leader at
	/// leaderSpeed, with the minimum margin minimumM and the service braking decelerations of both trains (m/s2). A train at speed v
	/// with deceleration b stops in v^2 / (2 b); a deceleration that is not above 0 adds no braking distance.
	double marginM(double minimumM, double followerSpeed, double followerDeceleration, double leaderSpeed, double leaderDeceleration) const {
		return brakingMarginM(minimumM, followerSpeed, followerDeceleration, leaderSpeed, leaderDeceleration) + speedMarginM(followerSpeed);
	}

	/// The part of marginM that a follower at followerSpeed (m/s) runs in the time gap or in the delay: 0 for the other kinds.
	double speedMarginM(double followerSpeed) const {
		switch (kind) {
			case SafetyMarginKind::TimeGap:
				return followerSpeed * timeGapSeconds;
			case SafetyMarginKind::RelativeBraking:
				return followerSpeed * delaySeconds;
			case SafetyMarginKind::Fixed:
			case SafetyMarginKind::Dynamic:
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

	/// The largest follower speed (m/s) at which the margin of marginM beyond the minimum (brakingMarginM at no more than leaderSpeed
	/// plus speedMarginM) does not exceed availableExtraM (m), given followerDeceleration, leaderSpeed and leaderDeceleration (m/s and m/s2).
	/// Returns infinity when the margin stays within availableExtraM at every speed, and 0 when availableExtraM is below 0.
	double maxFollowerSpeedMs(double availableExtraM, double followerDeceleration, double leaderSpeed, double leaderDeceleration) const {
		if (availableExtraM < 0.0)
			return 0.0;
		if (kind == SafetyMarginKind::Fixed || kind == SafetyMarginKind::Dynamic)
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
