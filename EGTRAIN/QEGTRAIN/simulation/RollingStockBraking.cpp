#include "simulation/RollingStock.h"
#include "scene/SignallingLevel.h"
#include "simulation/RollingStockHandover.h"
#include "simulation/SimulationRun.h"
#include "util/Log.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace std;

namespace {

// A braking curve ends this far (m) before its target, so that a train that brakes along it stays short of the target.
constexpr double kBrakingCurveEndMarginM = 0.002;
/// Far above the rounding error (m/s) of a speed that a braking plan searched for, and far below any real difference.
constexpr double kSpeedRoundoffMs = 1e-9;
/// How close (m) a reported tail has to lie to the start of its section to count as reported at that start: a tail within the
/// safety margin of that start is reported there, and the route position of a report can differ from it by rounding.
constexpr double kSnappedTailToleranceM = 1e-6;
/// How many block sections beyond the one of its head a train looks ahead for braking targets and ends of authority in one step, at
/// least (Train::lastSectionAhead).
constexpr int kBrakingLookaheadSections = 8;

// True when the two values have the same bits, so that 0.0 and -0.0 differ and a NaN matches itself.
bool sameBits(double a, double b) {
	return std::memcmp(&a, &b, sizeof(double)) == 0; // NOLINT(bugprone-suspicious-memory-comparison): the bits are compared on purpose
}

bool sameQuery(const TrainStepCache::BrakingQuery& a, const TrainStepCache::BrakingQuery& b) {
	return a.sections == b.sections && a.count == b.count && sameBits(a.fromSpeed, b.fromSpeed) && sameBits(a.toSpeed, b.toSpeed)
		&& sameBits(a.target, b.target) && sameBits(a.cutoff, b.cutoff);
}

bool samePredictionQuery(const TrainStepCache::BrakingPredictionQuery& a, const TrainStepCache::BrakingPredictionQuery& b) {
	return a.sections == b.sections && a.count == b.count && sameBits(a.head, b.head) && sameBits(a.speed, b.speed)
		&& sameBits(a.targetSpeed, b.targetSpeed) && sameBits(a.deceleration, b.deceleration);
}

// True when the train of service serviceId may couple virtually to the train leader, whose description is its service ID and
// occurrence joined by "-": always when services (sorted) is empty, otherwise only when both services are listed.
bool mayCouple(const std::vector<std::string>& services, const std::string& serviceId, const std::string& leader) {
	if (services.empty())
		return true;
	const std::size_t separator = leader.rfind('-');
	return separator != std::string::npos && std::binary_search(services.begin(), services.end(), serviceId)
		&& std::binary_search(services.begin(), services.end(), leader.substr(0, separator));
}

// True when the diverging switch sections with parsed identities first and second lie on one block over a common stretch: the part
// before the switch of a first block (ConnectedSectionIdentity) or the part after the switch of a second block.
bool switchSectionsOverlap(const ConnectedSectionIdentity& first, const ConnectedSectionIdentity& second) {
	return first.firstBlockId == second.firstBlockId || first.secondBlockId == second.secondBlockId
		|| (first.firstBlockId == second.secondBlockId && second.secondCoordinate < first.firstCoordinate)
		|| (first.secondBlockId == second.firstBlockId && first.secondCoordinate < second.firstCoordinate);
}

// True when the two sections share track: they are the same section, one lies over the other (Section::IDConnectedBS), or both are
// diverging switch sections that overlap on a block (switchSectionsOverlap). aIdentity is the parsed identity of a when
// a.withSwitchDiv is set (or nullptr); resolveB returns the parsed identity of b on demand when b.withSwitchDiv is set.
template <typename ResolveIdentity>
bool sharesTrack(const Section& a, const ConnectedSectionIdentity* aIdentity, const Section& b, ResolveIdentity&& resolveB) {
	const auto lists = [](const Section& over, const std::string& id) {
		return std::find(over.IDConnectedBS, over.IDConnectedBS + over.N_ConnectedBS, id) != over.IDConnectedBS + over.N_ConnectedBS;
	};
	if (a.ID == b.ID || lists(a, b.ID) || lists(b, a.ID))
		return true;
	if (!aIdentity || !b.withSwitchDiv)
		return false;
	const ConnectedSectionIdentity* const bIdentity = resolveB();
	return bIdentity != nullptr && switchSectionsOverlap(*aIdentity, *bIdentity);
}

// Route position (m) where a train that runs over section of its route, reversed or not, comes onto the track of other, with which
// it shares track: the switch on section when other lies only on the block that section runs onto after the switch, the switch of
// other when section is that block of other, and otherwise the start of section.
double sharedTrackEntry(const Section& section, const ConnectedSectionIdentity* sectionIdentity, const Section& other,
	const ConnectedSectionIdentity* otherIdentity, bool reversed) {
	if (section.ID != other.ID && sectionIdentity) {
		const std::string& before = reversed ? sectionIdentity->secondBlockId : sectionIdentity->firstBlockId;
		const std::string& after = reversed ? sectionIdentity->firstBlockId : sectionIdentity->secondBlockId;
		const bool otherAfterOnly = otherIdentity
			? otherIdentity->firstBlockId != before && otherIdentity->secondBlockId != before
			: other.ID == after;
		if (otherAfterOnly)
			return section.XStartSwitch * 1000;
	}
	if (section.ID != other.ID && !section.withSwitchDiv && otherIdentity
		&& section.ID == (reversed ? otherIdentity->firstBlockId : otherIdentity->secondBlockId)) {
		const double point = (reversed ? otherIdentity->firstCoordinate : otherIdentity->secondCoordinate) * 1000;
		return reversed ? section.GeoXBegNode - point + section.start_node.X * 1000 : section.start_node.X * 1000 + point - section.GeoXBegNode;
	}
	return section.start_node.X * 1000;
}

// The earliest route position (m) at which a train that runs over BS[first] to BS[last] of its route, reversed or not, comes onto
// track that it shares with a section from ahead to aheadEnd, minus margin (m); infinity when none of them shares track.
double sharedTrackHold(const RunInfrastructure& infra, const Section* BS, int first, int last, bool reversed, const Section* ahead,
	const Section* aheadEnd, double margin) {
	const bool singleAhead = ahead + 1 == aheadEnd;
	ConnectedSectionIdentity singleAheadFallback;
	const ConnectedSectionIdentity* const singleAheadIdentity = singleAhead && ahead->withSwitchDiv
		? infra.connectedSectionIdentity(ahead->ID, singleAheadFallback)
		: nullptr;
	for (int block = first; block <= last; ++block) {
		ConnectedSectionIdentity blockFallback;
		const ConnectedSectionIdentity* const blockIdentity = BS[block].withSwitchDiv
			? infra.connectedSectionIdentity(BS[block].ID, blockFallback)
			: nullptr;
		double entry = std::numeric_limits<double>::infinity();
		for (const Section* shared = ahead; shared != aheadEnd; ++shared) {
			ConnectedSectionIdentity sharedFallback;
			const ConnectedSectionIdentity* sharedIdentity = singleAhead ? singleAheadIdentity : nullptr;
			bool sharedResolved = singleAhead;
			const auto resolveShared = [&]() -> const ConnectedSectionIdentity* {
				if (!sharedResolved) {
					sharedResolved = true;
					if (shared->withSwitchDiv)
						sharedIdentity = infra.connectedSectionIdentity(shared->ID, sharedFallback);
				}
				return sharedIdentity;
			};
			if (sharesTrack(BS[block], blockIdentity, *shared, resolveShared))
				entry = std::min(entry, sharedTrackEntry(BS[block], blockIdentity, *shared, resolveShared(), reversed));
		}
		// A later section starts where this one ends, so its entry cannot come first.
		if (std::isfinite(entry))
			return entry - margin;
	}
	return std::numeric_limits<double>::infinity();
}

struct GradientAndCurvature {
	double gradient = 0.0;
	double curvature = 0.0;
};

// The mean gradient and curvature radius of the arcs of the N_BS sections BS that end in (X1, X2] (m). When no arc ends there, the
// values are those of the arc that holds X1, or 0 when no arc holds it.
GradientAndCurvature meanGradientAndCurvature(double X1, double X2, const Section* BS, int N_BS) {
	GradientAndCurvature mean;
	int N_arcs = 0;
	for (int i = 0; i < N_BS; i++) {
		for (int j = 0; j < BS[i].total_arcs; j++) {
			const Arc& arc = BS[i].arcs_in_signalling_block_section[j];
			if ((arc.endNode.X * 1000 > X1) && (arc.endNode.X * 1000 <= X2)) {
				mean.gradient = mean.gradient + arc.gradient;
				mean.curvature = mean.curvature + arc.curvature;
				N_arcs++;
			}
		}
	}
	if (N_arcs > 0) {
		mean.gradient = mean.gradient / N_arcs;
		mean.curvature = mean.curvature / N_arcs;
		return mean;
	}
	for (int i = 0; i < N_BS; i++) {
		for (int j = 0; j < BS[i].total_arcs; j++) {
			const Arc& arc = BS[i].arcs_in_signalling_block_section[j];
			if ((arc.startNode.X * 1000 <= X1) && (arc.endNode.X * 1000 > X1))
				return {arc.gradient, arc.curvature};
		}
	}
	return mean;
}

// The train of run named description, which this train may ask for its braking curve; nullptr when there is none.
Train* trainNamedIn(SimulationRun& run, const std::string& description) {
	const Train* const found = run.trainNamed(description);
	return found ? &run.trains[static_cast<std::size_t>(found - run.trains.data())] : nullptr;
}

} // namespace

double Train::BrakingDistanceFastComputation(double V1, double V2, double X1, double X2, Section* BS, int N_BS) {
	// Computing Average Gradient and Average Curvature Radii
	const GradientAndCurvature mean = meanGradientAndCurvature(X1, X2, BS, N_BS);
	const double AverageGradient = mean.gradient;
	const double AverageCurvature = mean.curvature;

	// Computing the braking curve with closed formula
	double BrakingDistance;
	// BrakingDistance = V1 * timestep + (max_train_decelaration + total_train_resistances(((V1 + V2) / (2)), AverageGradient, AverageCurvature) / (total_train_mass*massFactor))*(V1 + V2) / (2 * Jerk) + (pow(V1, 2) - pow(V2, 2)) / (2 * (max_train_decelaration + total_train_resistances(((V1 + V2) / (2 * Jerk)), AverageGradient, AverageCurvature) / (total_train_mass*massFactor)));   //this formula is the full closed braking curve formula

	BrakingDistance = (pow(V1, 2) - pow(V2, 2)) / (2 * (max_train_decelaration + total_train_resistances(((V1 + V2) / 2), AverageGradient, AverageCurvature) / (total_train_mass * massFactor))); // this one resulted to be the best in terms of closeness to simulation results

	return BrakingDistance;
}

double Train::AccelerationTimeFollowingMode(double V1, double V2, double X1, double X2, Section* BS, int N_BS) {
	// Computing Average Gradient and Average Curvature Radii
	const GradientAndCurvature mean = meanGradientAndCurvature(X1, X2, BS, N_BS);
	const double AverageGradient = mean.gradient;
	const double AverageCurvature = mean.curvature;

	// Computing the acceleration curve of the train

	double AccelerationDistance = 0;
	double AccelerationTime = 0;

	// Splitting the speed difference into several intervals
	double V_Step = -1;
	int N_V_Steps = 200;
	if (V2 > V1) {
		V_Step = (V2 - V1) / N_V_Steps;
	} else {
		EG_LOG(SimEvents, Error) << "ERROR: Train " << this->trainDescription << " is trying to compute an average acceleration distance with a target speed V2 lower than the starting speed V1. A braking curve should be computed in this case. Please check the reason why this is happening\n";
	}

	if (V_Step > 0) {
		for (int i = 0; i <= N_V_Steps; i++) {
			double V_Current_Interval = V1 + i * V_Step;
			double V_Previous_Interval = 0;
			if (i == 0) {
				V_Previous_Interval = V1;
			} else {
				V_Previous_Interval = V1 + (i - 1) * V_Step;
			}

			// Computation of piecewise acceleration distance
			double StepAcceleration = 0;
			StepAcceleration = (this->tractiveEffort(V_Previous_Interval) - this->total_train_resistances(V_Previous_Interval, AverageGradient, AverageCurvature)) / (total_train_mass * massFactor);
			AccelerationDistance = AccelerationDistance + (pow(V_Current_Interval, 2) - pow(V_Previous_Interval, 2)) / (2 * StepAcceleration);
			AccelerationTime = AccelerationTime + (V_Current_Interval - V_Previous_Interval) / StepAcceleration;
		}
	}

	if (AccelerationTime <= 0) {
		// if the Acceleration Distance was negative that probably meant that the average Gradient was too high for the train to accelerate and the locomotive was not powerful enough
		// In this case we create a rescue acceleration distance that considers the gradient flat, i.e. =0
		double RescueAccelerationDistance = 0;
		double RescueAccelerationTime = 0;

		if (V_Step > 0) {
			for (int i = 0; i <= N_V_Steps; i++) {
				double V_Current_Interval = V1 + i * V_Step;
				double V_Previous_Interval = 0;
				if (i == 0) {
					V_Previous_Interval = V1;
				} else {
					V_Previous_Interval = V1 + (i - 1) * V_Step;
				}

				// Computation of piecewise acceleration distance
				double StepAccelerationOnFlatGround = 0;
				StepAccelerationOnFlatGround = (this->tractiveEffort(V_Previous_Interval) - this->total_train_resistances(V_Previous_Interval, 0, AverageCurvature)) / (total_train_mass * massFactor);
				RescueAccelerationDistance = RescueAccelerationDistance + (pow(V_Current_Interval, 2) - pow(V_Previous_Interval, 2)) / (2 * StepAccelerationOnFlatGround);
				RescueAccelerationTime = RescueAccelerationTime + (V_Current_Interval - V_Previous_Interval) / StepAccelerationOnFlatGround;
			}
		}

		if (RescueAccelerationTime > 0) {
			AccelerationTime = RescueAccelerationTime;
		} else { // In case also the rescue acceleration distance is negative that means that the train cannot accelerate on this section because resistances are larger than tractive effort
				 // At this point use the cruising mode for the train and the acceleration distance is 0 therefore

			EG_LOG(SimEvents, Warning) << "Train " << this->trainDescription << " has air resistances larger than tractive effort on this section with V1: " << V1 << " V2: " << V2 << " X1: " << X1 << " X2: " << X2 << ". The Cruising mode will be applied since trains cannot accelerate\n";
			AccelerationTime = -99999;
		}
	}

	return AccelerationTime;
}

const Arc* Train::BrakingArcCursor::find(double head, Section* sections, int count, double* safeUpper) {
	if (arc && head >= lookupHead && head < earlierFuture) {
		if (head < arc->endNode.X * 1000) {
			lookupHead = head;
			if (safeUpper) *safeUpper = std::min(earlierFuture, arc->endNode.X * 1000);
			return arc;
		}
		++arcIndex;
	} else {
		section = arcIndex = 0;
		earlierFuture = std::numeric_limits<double>::infinity();
	}
	lookupHead = head;
	arc = nullptr;
	for (; section < count; ++section, arcIndex = 0)
		for (; arcIndex < sections[section].total_arcs; ++arcIndex) {
			const Arc& candidate = sections[section].arcs_in_signalling_block_section[arcIndex];
			if (head >= candidate.startNode.X * 1000 && head < candidate.endNode.X * 1000) {
				arc = &candidate;
				if (safeUpper) *safeUpper = std::min(earlierFuture, candidate.endNode.X * 1000);
				return arc;
			}
			if (candidate.startNode.X * 1000 > head)
				earlierFuture = std::min(earlierFuture, candidate.startNode.X * 1000);
		}
	if (safeUpper) *safeUpper = earlierFuture;
	return nullptr;
}

const Arc* Train::brakingArc(double head, Section* sections, int count, double* safeUpper) const {
	BrakingArcCursor cursor;
	return cursor.find(head, sections, count, safeUpper);
}

const Arc* Train::BackwardBrakingArcCursor::find(double head, Section* sections, int count) {
	if (arc && ordered) {
		if (head >= arc->startNode.X * 1000) {
			if (head < arc->endNode.X * 1000)
				return arc;
		} else {
			// The first arc back from arc that starts at or before head is the only one up to arc that can hold it.
			int s = section, a = arcIndex;
			for (;;) {
				if (--a < 0) {
					--s;
					while (s >= 0 && sections[s].total_arcs <= 0)
						--s;
					if (s < 0)
						break;
					a = sections[s].total_arcs - 1;
				}
				const Arc& candidate = sections[s].arcs_in_signalling_block_section[a];
				if (head >= candidate.startNode.X * 1000) {
					if (head < candidate.endNode.X * 1000) {
						arc = &candidate;
						section = s;
						arcIndex = a;
						return arc;
					}
					break;
				}
			}
		}
	}
	arc = nullptr;
	ordered = true;
	double previousEnd = -std::numeric_limits<double>::infinity();
	for (section = 0; section < count; ++section)
		for (arcIndex = 0; arcIndex < sections[section].total_arcs; ++arcIndex) {
			const Arc& candidate = sections[section].arcs_in_signalling_block_section[arcIndex];
			const double start = candidate.startNode.X * 1000, end = candidate.endNode.X * 1000;
			ordered = ordered && previousEnd <= start && start <= end;
			previousEnd = end;
			if (head >= start && head < end) {
				arc = &candidate;
				return arc;
			}
		}
	return nullptr;
}

bool Train::inverseBrakingStep(double nextHead, double nextSpeed, Section* sections, int count, double& head, double& speed,
	BackwardBrakingArcCursor* cursor) {
	head = nextHead - nextSpeed * timestep;
	const Arc* arc = cursor ? cursor->find(head, sections, count) : brakingArc(head, sections, count);
	if (!arc || total_train_mass <= 0 || massFactor <= 0 || timestep <= 0 || nextSpeed < 0)
		return false;
	const double mass = total_train_mass * massFactor;
	const double r0 = total_train_resistances(0, arc->gradient, arc->curvature);
	const double r1 = total_train_resistances(1, arc->gradient, arc->curvature);
	const double r2 = total_train_resistances(2, arc->gradient, arc->curvature);
	const double quadratic = (r2 - 2 * r1 + r0) / (2 * mass) * timestep;
	const double linear = 1 - ((r1 - r0) / mass * timestep - quadratic);
	const double constant = nextSpeed + (max_train_decelaration + r0 / mass) * timestep;
	if (!std::isfinite(quadratic) || !std::isfinite(linear) || !std::isfinite(constant) || quadratic < 0)
		return false;
	if (quadratic == 0) {
		if (linear <= 0)
			return false;
		speed = constant / linear;
	} else {
		const double discriminant = linear * linear - 4 * quadratic * constant;
		if (linear <= 0 || discriminant <= 0 || !std::isfinite(discriminant))
			return false; // No finite, unique root on the increasing branch, including the fold.
		speed = 2 * constant / (linear + std::sqrt(discriminant));
		if (linear - 2 * quadratic * speed <= 0)
			return false;
	}
	if (!std::isfinite(head) || !std::isfinite(speed) || speed < 0)
		return false;
	// Refine against the actual resistance expression, avoiding cancellation in
	// the sampled coefficients. Choose the adjacent non-overshooting inverse.
	for (int iteration = 0; iteration < 4; ++iteration) {
		const double residual = speed - (max_train_decelaration + total_train_resistances(speed, arc->gradient, arc->curvature) / mass) * timestep - nextSpeed;
		const double refined = speed - residual / (linear - 2 * quadratic * speed);
		if (!std::isfinite(refined) || refined < 0 || linear - 2 * quadratic * refined <= 0)
			return false;
		if (refined == speed)
			break;
		speed = refined;
	}
	if (brakingCurveSpeed(speed, *arc) > nextSpeed)
		speed = std::nextafter(speed, 0.0);
	return brakingCurveSpeed(speed, *arc) <= nextSpeed;
}

bool Train::predictBraking(double head, double speed, double targetSpeed, Section* sections, int count,
	double& end, std::vector<double>* positions, std::vector<double>* speeds, const BrakingArcCursor* from, double deceleration) {
	const double brakes = deceleration > 0 ? deceleration : max_train_decelaration;
	BrakingArcCursor cursor = from ? *from : BrakingArcCursor{};
	for (int step = 0; step < 1999; ++step) {
		end = head; // An above-target route exit can reject a shooting bracket, never validate a plan.
		if (!std::isfinite(head) || !std::isfinite(speed) || speed < 0)
			return false;
		if (positions) {
			positions->push_back(head);
			speeds->push_back(speed);
		}
		if (speed <= targetSpeed) {
			end = head;
			return true;
		}
		const Arc* arc = cursor.find(head, sections, count);
		if (!arc)
			return false;
		speed = brakingCurveSpeed(speed, *arc, brakes);
		head += speed * timestep;
	}
	return false;
}

bool Train::predictBrakingPrefix(double head, double speed, int steps, Section* sections, int count,
	double& end, double& endSpeed, std::vector<double>* positions, std::vector<double>* speeds, const BrakingArcCursor* from) {
	if (steps < 0 || steps >= 1999)
		return false;
	BrakingArcCursor cursor = from ? *from : BrakingArcCursor{};
	for (int step = 0; step <= steps; ++step) {
		end = head;
		endSpeed = speed;
		if (!std::isfinite(head) || !std::isfinite(speed) || speed < 0)
			return false;
		if (positions) {
			positions->push_back(head);
			speeds->push_back(speed);
		}
		if (step == steps)
			return true;
		const Arc* arc = cursor.find(head, sections, count);
		if (!arc)
			return false;
		speed = brakingCurveSpeed(speed, *arc);
		head += speed * timestep;
	}
	return false;
}

bool Train::brakingTerminalUpper(double head, double speed, double ceiling, Section* sections, int count, double& upper,
	const BrakingArcCursor* from) {
	BrakingArcCursor cursor = from ? *from : BrakingArcCursor{};
	const Arc* arc = cursor.find(head, sections, count);
	if (!arc) {
		upper = head;
		return false;
	}
	const double maximum = std::max(0.0, speed + (tractiveEffort(speed) - total_train_resistances(speed, arc->gradient, arc->curvature)) / (total_train_mass * massFactor) * timestep);
	upper = head + std::min(ceiling, maximum) * timestep;
	return std::isfinite(upper);
}

bool Train::constructBrakingTerminal(double head, double speed, double anchor, double ceiling, Section* sections, int count, double& terminal,
	const BrakingArcCursor* from) {
	BrakingArcCursor cursor = from ? *from : BrakingArcCursor{};
	const Arc* arc = cursor.find(head, sections, count);
	if (!arc || !std::isfinite(head) || !std::isfinite(speed) || speed < 0 || !std::isfinite(anchor)
		|| anchor < head || !std::isfinite(ceiling) || ceiling < 0 || timestep <= 0 || total_train_mass <= 0 || massFactor <= 0)
		return false;
	const double mass = total_train_mass * massFactor;
	const double resistance = total_train_resistances(speed, arc->gradient, arc->curvature), effort = tractiveEffort(speed);
	if (!std::isfinite(mass) || !std::isfinite(timestep) || !std::isfinite(resistance) || !std::isfinite(effort) || !std::isfinite(max_train_decelaration))
		return false;
	const double minimum = brakingCurveSpeed(speed, *arc);
	const double maximum = std::min(ceiling, std::max(0.0, speed + (effort - resistance) / mass * timestep));
	if (!std::isfinite(minimum) || !std::isfinite(maximum) || minimum > maximum)
		return false;
	terminal = std::clamp((anchor - head) / timestep, minimum, maximum);
	const double end = head + terminal * timestep;
	const double roundoff = 8 * std::numeric_limits<double>::epsilon() * std::max(1.0, std::fabs(anchor));
	return std::isfinite(end) && std::fabs(end - anchor) <= roundoff;
}

bool Train::planPositiveBraking(double head, double speed, const Arc& arc, Section* sections, int count, int suggested) {
	const double firstMinimum = brakingCurveSpeed(speed, arc);
	const double firstMaximum = std::max(0.0, speed + (tractiveEffort(speed) - total_train_resistances(speed, arc.gradient, arc.curvature)) / (total_train_mass * massFactor) * timestep);
	const double anchor = Xobmin - kBrakingCurveEndMarginM;
	const double roundoff = 8 * std::numeric_limits<double>::epsilon() * std::max(1.0, std::fabs(anchor));
	double minimumNative = Vobmin;
	for (int k = 0; k <= BrakStep; ++k)
		if (Vbrak[k] > 0) minimumNative = std::min(minimumNative, Vbrak[k]);
	const double phaseSteps = std::ceil(std::max(0.0, Sbrak[0] - head) / (minimumNative * timestep));
	if (!std::isfinite(phaseSteps))
		return false;
	const int extra = phaseSteps >= 1998 ? 1999 : std::max(1, static_cast<int>(phaseSteps) + 1);
	for (int length = std::max(1, suggested - 1); length <= std::min(1999, suggested + extra); ++length) {
		double low = firstMinimum, high = firstMaximum, end, endSpeed, upper;
		if (length == 1) {
			double terminal;
			if (!constructBrakingTerminal(head, speed, anchor, Vobmin, sections, count, terminal)) continue;
			Sbrak[0] = head;
			Vbrak[0] = speed;
			Sbrak[1] = head + terminal * timestep;
			Vbrak[1] = terminal;
			BrakStep = 1;
			return true;
		}
		if (!std::isfinite(low) || !std::isfinite(high) || low > high || !predictBrakingPrefix(head + low * timestep, low, length - 2, sections, count, end, endSpeed)
			|| !brakingTerminalUpper(end, endSpeed, Vobmin, sections, count, upper) || upper > anchor + roundoff) continue;
		const bool completeUpper = predictBrakingPrefix(head + high * timestep, high, length - 2, sections, count, end, endSpeed);
		if (!completeUpper || !brakingTerminalUpper(end, endSpeed, Vobmin, sections, count, upper)) {
			if (!(end > anchor)) continue;
			upper = end;
		}
		if (upper < anchor) continue;
		for (int iteration = 0; iteration < 64; ++iteration) {
			const double middle = low + (high - low) / 2;
			if (middle == low || middle == high) break;
			const bool complete = predictBrakingPrefix(head + middle * timestep, middle, length - 2, sections, count, end, endSpeed);
			if (!complete || !brakingTerminalUpper(end, endSpeed, Vobmin, sections, count, upper)) {
				if (!(end > anchor)) break;
				upper = end;
			}
			if (upper < anchor) low = middle;
			else high = middle;
		}
		std::vector<double> positions{head}, speeds{speed};
		if (!predictBrakingPrefix(head + high * timestep, high, length - 2, sections, count, end, endSpeed, &positions, &speeds)) continue;
		double terminal;
		if (!constructBrakingTerminal(end, endSpeed, anchor, Vobmin, sections, count, terminal)) continue;
		positions.push_back(end + terminal * timestep);
		speeds.push_back(terminal);
		if (std::fabs(positions.back() - anchor) > roundoff || positions.size() > Sbrak.size()) continue;
		std::copy(positions.begin(), positions.end(), Sbrak.begin());
		std::copy(speeds.begin(), speeds.end(), Vbrak.begin());
		BrakStep = static_cast<int>(positions.size()) - 1;
		return true;
	}
	return false;
}

TrainStepCache::TrainStepCache(const TrainStepCache&) {}

TrainStepCache& TrainStepCache::operator=(const TrainStepCache&) {
	m_brakingStarts.clear();
	m_previousBrakingStarts.clear();
	m_brakingPredictions.clear();
	m_previousBrakingPredictions.clear();
	m_stationPositions.clear();
	m_curves.clear();
	m_curveCount = 0;
	m_step = 0;
	m_inStep = m_hasStep = false;
	return *this;
}

void TrainStepCache::beginStep(int step) {
	if (m_hasStep && step == m_step + 1) {
		m_previousBrakingStarts.swap(m_brakingStarts);
		m_previousBrakingPredictions.swap(m_brakingPredictions);
		for (std::size_t i = 0; i < m_curveCount;)
			if (m_curves[i].usedIn < m_step)
				std::swap(m_curves[i], m_curves[--m_curveCount]);
			else
				++i;
	} else {
		m_curveCount = 0;
		m_previousBrakingStarts.clear();
		m_previousBrakingPredictions.clear();
		m_stationPositions.clear();
	}
	m_brakingStarts.clear();
	m_brakingPredictions.clear();
	m_step = step;
	m_inStep = m_hasStep = true;
}

void TrainStepCache::endStep() {
	m_inStep = false;
}

void TrainStepCache::dropBrakingResults() {
	m_brakingStarts.clear();
	m_previousBrakingStarts.clear();
	m_brakingPredictions.clear();
	m_previousBrakingPredictions.clear();
	m_curveCount = 0;
}

TrainStepCache::BackwardCurve* TrainStepCache::backwardCurve(Section* sections, int count, double target, double toSpeed) {
	if (!m_inStep)
		return nullptr;
	for (std::size_t i = 0; i < m_curveCount; ++i) {
		BackwardCurve& curve = m_curves[i];
		if (curve.sections == sections && curve.count == count && sameBits(curve.target, target) && sameBits(curve.toSpeed, toSpeed)) {
			curve.usedIn = m_step;
			return &curve;
		}
	}
	if (m_curveCount == m_curves.size())
		m_curves.emplace_back();
	BackwardCurve& curve = m_curves[m_curveCount++];
	curve.sections = sections;
	curve.count = count;
	curve.target = target;
	curve.toSpeed = toSpeed;
	curve.heads.clear();
	curve.speeds.clear();
	curve.headSections.clear();
	curve.headArcs.clear();
	curve.exact.clear();
	curve.ended = false;
	curve.arc = nullptr;
	curve.ordered = false;
	curve.rising = true;
	curve.usedIn = m_step;
	return &curve;
}

bool TrainStepCache::findBrakingStart(const BrakingQuery& query, double& start) {
	if (!m_inStep)
		return false;
	for (const BrakingEntry& entry : m_brakingStarts)
		if (sameQuery(entry.query, query)) {
			start = entry.start;
			return true;
		}
	for (const BrakingEntry& entry : m_previousBrakingStarts)
		if (sameQuery(entry.query, query)) {
			start = entry.start;
			m_brakingStarts.push_back(entry); // so that the next step finds it too
			return true;
		}
	return false;
}

void TrainStepCache::storeBrakingStart(const BrakingQuery& query, double start) {
	if (m_inStep)
		m_brakingStarts.push_back({query, start});
}

bool TrainStepCache::findBrakingPrediction(const BrakingPredictionQuery& query, bool& complete, double& end) {
	if (!m_inStep)
		return false;
	for (const BrakingPredictionEntry& entry : m_brakingPredictions)
		if (samePredictionQuery(entry.query, query)) {
			complete = entry.complete;
			end = entry.end;
			return true;
		}
	for (const BrakingPredictionEntry& entry : m_previousBrakingPredictions)
		if (samePredictionQuery(entry.query, query)) {
			complete = entry.complete;
			end = entry.end;
			m_brakingPredictions.push_back(entry); // so that the next step finds it too
			return true;
		}
	return false;
}

void TrainStepCache::storeBrakingPrediction(const BrakingPredictionQuery& query, bool complete, double end) {
	if (m_inStep)
		m_brakingPredictions.push_back({query, complete, end});
}

double Train::BrakDist_Block(double V1, double V2, double X0, Section* BS, int Blocks, double cutoff) {
	const TrainStepCache::BrakingQuery query{BS, Blocks, V1, V2, X0, cutoff};
	double start = 0.0;
	if (stepCache.findBrakingStart(query, start))
		return start;
	start = uncachedBrakDistBlock(V1, V2, X0, BS, Blocks, cutoff);
	stepCache.storeBrakingStart(query, start);
	return start;
}

namespace {

/// The steps of one run of full braking: the advance (m) of each, and the head (m) below which a run that starts further on with the
/// same speed still takes its step on the same arc. A run that keeps below every limit has the same speeds and ends at its start plus
/// the same advances, added in the same order.
struct BrakingSteps {
	std::vector<double> advances, limits, speeds; ///< speeds holds the speed (m/s) before each step.

	void clear() {
		advances.clear();
		limits.clear();
		speeds.clear();
	}
	void add(double speed, double limit, double advance) {
		speeds.push_back(speed);
		limits.push_back(limit);
		advances.push_back(advance);
	}
	/// Follows the steps from head (m), which receives the last position; the number of steps whose arc the run shares.
	std::size_t follow(double& head) const {
		const std::size_t size = advances.size();
		for (std::size_t i = 0; i < size; ++i) {
			if (!(head < limits[i]))
				return i;
			head += advances[i];
		}
		return size;
	}
	/// The end (m) of a run from head (m) that keeps below every limit.
	double end(double head) const {
		for (const double advance : advances)
			head += advance;
		return head;
	}
};

struct BrakingStepsPair {
	BrakingSteps low, other;
};
/// Working memory of one braking search; a search starts no other one.
thread_local BrakingStepsPair searchSteps;

std::int64_t bitsOf(double value) {
	std::int64_t bits;
	std::memcpy(&bits, &value, sizeof bits);
	return bits;
}

double valueOf(std::int64_t bits) {
	double value;
	std::memcpy(&value, &bits, sizeof value);
	return value;
}

/// What the bisection between low and high (m) finds when every start between them has the steps `steps`. The sum of a start and fixed
/// advances never falls when the start rises, also after rounding, so the bisection ends at the one place where short changes
/// from true to false: low is the last start with short(end), or the given low, and high the next number. Newton's step lands within
/// rounding of it. False when the bisection could stop before two neighbouring numbers.
template <typename Short>
bool closeBracket(const BrakingSteps& steps, double& low, double& high, double anchor, int iterationsLeft, Short&& isShort) {
	if (!(low >= 1) || !(high > low) || (high - low) / (std::nextafter(low, high) - low) >= std::ldexp(1.0, iterationsLeft - 3))
		return false;
	std::int64_t below = bitsOf(low), above = bitsOf(high); // positive doubles are ordered as their bits
	const auto test = [&](std::int64_t at) {
		if (isShort(steps.end(valueOf(at)))) below = at;
		else above = at;
	};
	const double guess = low + (anchor - steps.end(low));
	if (guess > low && guess < high)
		test(bitsOf(guess));
	for (std::int64_t stride = 1; above - below > 1; stride *= 4) {
		const std::int64_t width = above - below;
		// Out from the side of the guess, and by halves once the stride is no longer small against the bracket.
		if (stride > width / 2) {
			test(below + width / 2);
			continue;
		}
		const bool fromBelow = valueOf(below) == guess || (valueOf(above) != guess && guess - valueOf(below) < valueOf(above) - guess);
		test(fromBelow ? below + stride : above - stride);
	}
	low = valueOf(below);
	high = valueOf(above);
	return true;
}

} // namespace

double Train::uncachedBrakDistBlock(double V1, double V2, double X0, Section* BS, int Blocks, double cutoff) {
	if (V1 <= V2)
		return X0;
	const double anchor = X0 - kBrakingCurveEndMarginM;
	const double roundoff = 8 * std::numeric_limits<double>::epsilon() * std::max(1.0, std::fabs(anchor));
	TrainStepCache::BackwardCurve ownCurve;
	TrainStepCache::BackwardCurve* kept = stepCache.backwardCurve(BS, Blocks, X0, V2);
	TrainStepCache::BackwardCurve& curve = kept ? *kept : ownCurve;
	BrakingSteps& lowSteps = searchSteps.low;
	BrakingSteps& otherSteps = searchSteps.other;
	// Runs full braking from start until V2, along the known steps of a run from further back as far as it shares them. end receives
	// the last head and, when the run leaves the known steps, otherSteps its own.
	BrakingArcCursor fromHead;
	const auto brake = [&](double start, const BrakingSteps* known, double& end, bool& shared) {
		double at = start, speed = V1;
		std::size_t done = 0;
		shared = false;
		if (known) {
			done = known->follow(at);
			if (done == known->advances.size()) {
				end = at;
				shared = true;
				return true;
			}
			speed = known->speeds[done];
		}
		otherSteps.clear();
		if (done > 0) {
			otherSteps.advances.assign(known->advances.begin(), known->advances.begin() + done);
			otherSteps.limits.assign(known->limits.begin(), known->limits.begin() + done);
			otherSteps.speeds.assign(known->speeds.begin(), known->speeds.begin() + done);
		}
		BrakingArcCursor cursor = fromHead;
		for (int step = static_cast<int>(done); step < 1999; ++step) {
			end = at;
			if (!std::isfinite(at) || !std::isfinite(speed) || speed < 0)
				return false;
			if (speed <= V2)
				return true;
			double limit;
			const Arc* arc = cursor.find(at, BS, Blocks, &limit);
			if (!arc)
				return false;
			const double next = brakingCurveSpeed(speed, *arc);
			const double advance = next * timestep;
			otherSteps.add(speed, limit, advance);
			speed = next;
			at += advance;
		}
		return false;
	};
	int step = 1;
	if (curve.rising)
		step += static_cast<int>(std::lower_bound(curve.speeds.begin(), curve.speeds.end(), V1) - curve.speeds.begin());
	for (; step < 2000; ++step) {
		const std::size_t index = static_cast<std::size_t>(step) - 1;
		if (index == curve.heads.size()) {
			double head = curve.endedAt, speed;
			if (!curve.ended) {
				BackwardBrakingArcCursor cursor{curve.arc, curve.section, curve.arcIndex, curve.ordered};
				const double nextHead = index ? curve.heads.back() : anchor, nextSpeed = index ? curve.speeds.back() : V2;
				curve.ended = !inverseBrakingStep(nextHead, nextSpeed, BS, Blocks, head, speed, &cursor);
				curve.arc = cursor.arc;
				curve.section = cursor.section;
				curve.arcIndex = cursor.arcIndex;
				curve.ordered = cursor.ordered;
				if (curve.ended) {
					curve.endedAt = head;
				} else {
					curve.rising = curve.rising && (index == 0 || speed > nextSpeed);
					curve.heads.push_back(head);
					curve.speeds.push_back(speed);
					curve.headSections.push_back(cursor.section);
					curve.headArcs.push_back(cursor.arcIndex);
					curve.exact.push_back(cursor.ordered ? 1 : 0);
				}
			}
			if (curve.ended) {
				if (head < BS[0].start_node.X * 1000)
					return head;
				return -1;
			}
		}
		const double head = curve.heads[index], nextHead = index ? curve.heads[index - 1] : anchor;
		if (curve.speeds[index] >= V1) {
			// Every arc lookup of the search below is at head or beyond, so each starts from a copy of a cursor at the arc of head.
			fromHead = BrakingArcCursor{};
			if (curve.exact[index]) {
				fromHead.section = curve.headSections[index];
				fromHead.arcIndex = curve.headArcs[index];
				fromHead.arc = &BS[fromHead.section].arcs_in_signalling_block_section[fromHead.arcIndex];
				fromHead.lookupHead = head;
			} else {
				fromHead.find(head, BS, Blocks);
			}
			// Each braking step takes the gradient of the arc where it starts. Where the gradient changes, a run that starts
			// earlier or slower can therefore end further on than one that starts later or faster, by metres on a steep stretch.
			// Full braking from head that meets V2 only beyond the anchor, also by leaving the route there, puts the braking point a
			// step further back. Full braking from nextHead that meets V2 short of it makes nextHead a braking point.
			double end;
			bool shared;
			const bool completeLow = brake(head, nullptr, end, shared);
			const bool lowMeets = completeLow && end <= anchor + roundoff;
			if (!completeLow && !(end > anchor))
				return -1;
			if (lowMeets && head >= cutoff)
				return head; // The refined point lies in [head, nextHead].
			std::swap(lowSteps, otherSteps);
			if (V2 > 0) {
				const double refined = refinedPositiveBrakingStart(V1, V2, anchor, head, nextHead, step, BS, Blocks, fromHead);
				if (refined != -1)
					return refined;
			}
			if (lowMeets) {
				double low = head, high = nextHead;
				const bool completeUpper = brake(high, &lowSteps, end, shared);
				if (completeUpper && end < anchor - roundoff)
					return high;
				if (!completeUpper && !(end > anchor))
					return -1;
				const auto meets = [&](double at) { return at <= anchor; };
				if (shared && closeBracket(lowSteps, low, high, anchor, 64, meets))
					return low;
				for (int iteration = 0; iteration < 64; ++iteration) {
					const double middle = low + (high - low) / 2;
					if (middle == low || middle == high)
						break;
					if (!brake(middle, &lowSteps, end, shared) && !(end > anchor))
						return -1;
					if (end <= anchor) {
						low = middle;
						if (!shared)
							std::swap(lowSteps, otherSteps);
					} else {
						high = middle;
					}
					// Once the starts that remain share every arc, the rest of the bisection has one possible result.
					double highEnd = high;
					if (lowSteps.follow(highEnd) == lowSteps.advances.size() && closeBracket(lowSteps, low, high, anchor, 63 - iteration, meets))
						break;
				}
				return low; // Conservative side of a boundary discontinuity, not a target snap.
			}
		}
	}
	return -1;
}

double Train::refinedPositiveBrakingStart(double V1, double V2, double anchor, double head, double nextHead, int step, Section* BS, int Blocks,
	const BrakingArcCursor& fromHead) {
	// The steps of the run from low, the last one at no more than V2 as brakingTerminalUpper.
	thread_local BrakingSteps steps, others;
	const auto reach = [&](double start, const BrakingSteps* known, double& upper, bool& shared) {
		double at = start, speed = V1;
		std::size_t done = 0;
		shared = false;
		if (known) {
			done = known->follow(at);
			if (done == known->advances.size()) {
				upper = at;
				shared = true;
				return true;
			}
			speed = known->speeds[done];
		}
		others.clear();
		if (done > 0) {
			others.advances.assign(known->advances.begin(), known->advances.begin() + done);
			others.limits.assign(known->limits.begin(), known->limits.begin() + done);
			others.speeds.assign(known->speeds.begin(), known->speeds.begin() + done);
		}
		BrakingArcCursor cursor = fromHead;
		for (int i = static_cast<int>(done);; ++i) {
			upper = at;
			if (!std::isfinite(at) || !std::isfinite(speed) || speed < 0)
				return false;
			double limit;
			const Arc* arc = cursor.find(at, BS, Blocks, &limit);
			if (!arc)
				return false;
			if (i == step - 1) {
				const double maximum = std::max(0.0, speed + (tractiveEffort(speed) - total_train_resistances(speed, arc->gradient, arc->curvature)) / (total_train_mass * massFactor) * timestep);
				const double advance = std::min(V2, maximum) * timestep;
				if (!std::isfinite(at + advance))
					return false;
				others.add(speed, limit, advance);
				upper = at + advance;
				return true;
			}
			const double next = brakingCurveSpeed(speed, *arc);
			const double advance = next * timestep;
			others.add(speed, limit, advance);
			speed = next;
			at += advance;
		}
	};
	double low = head, high = nextHead, end, endSpeed, upper;
	bool shared;
	if (!reach(low, nullptr, upper, shared) || upper > anchor) return -1;
	std::swap(steps, others);
	if (!reach(high, &steps, upper, shared) && !(upper > anchor)) return -1;
	if (upper < anchor) return -1;
	const auto falls = [&](double at) { return at < anchor; };
	if (!shared || !closeBracket(steps, low, high, anchor, 64, falls))
		for (int iteration = 0; iteration < 64; ++iteration) {
			const double middle = low + (high - low) / 2;
			if (middle == low || middle == high) break;
			if (!reach(middle, &steps, upper, shared) && !(upper > anchor)) return -1;
			if (upper < anchor) {
				low = middle;
				if (!shared)
					std::swap(steps, others);
			} else {
				high = middle;
			}
			double highEnd = high;
			if (steps.follow(highEnd) == steps.advances.size() && closeBracket(steps, low, high, anchor, 63 - iteration, falls))
				break;
		}
	if (!predictBrakingPrefix(high, V1, step - 1, BS, Blocks, end, endSpeed, nullptr, nullptr, &fromHead)) return -1;
	double terminal;
	if (!constructBrakingTerminal(end, endSpeed, anchor, V2, BS, Blocks, terminal, &fromHead)) return -1;
	return high;
}

bool Train::needsSingleTrackReservation(double head, double speed, double entry, Section* sections, int count) {
	return mayPassStopPoint(head, speed, entry, sections, count, true);
}

bool Train::mayPassStopPoint(double head, double speed, double entry, Section* sections, int count, bool approachTargets) {
	if (head >= entry)
		return true;
	if (!std::isfinite(speed) || speed < 0 || total_train_mass <= 0 || massFactor <= 0 || !std::isfinite(max_train_speed))
		return true;
	double nextSpeed = speed;
	bool foundArc = false;
	for (int b = 0; b < count && !foundArc; ++b)
		for (int a = 0; a < sections[b].total_arcs; ++a) {
			const Arc& arc = sections[b].arcs_in_signalling_block_section[a];
			if (head < arc.startNode.X * 1000 || head >= arc.endNode.X * 1000)
				continue;
			const double acceleration = (std::max(tractiveEffort(speed), tractiveEffort(0))
											- total_train_resistances(speed, arc.gradient, arc.curvature))
				/ (total_train_mass * massFactor);
			if (!std::isfinite(acceleration))
				return true; // no safe movement bound
			nextSpeed = std::min(max_train_speed, speed + std::max(0.0, acceleration) * timestep);
			foundArc = true;
			break;
		}
	if (!foundArc || !std::isfinite(nextSpeed))
		return true;
	const double nextHead = head + std::max(speed, nextSpeed) * timestep;
	if (nextHead >= entry)
		return true;
	auto needsBraking = [&](double target, double targetSpeed) {
		if (nextSpeed <= targetSpeed)
			return false;
		if (nextHead >= target)
			return true;
		const double brakingStart = BrakDist_Block(nextSpeed, targetSpeed, target, sections, count);
		if (!std::isfinite(brakingStart) || brakingStart == -1)
			return true; // a failed lookup cannot establish a later safe request
		if (brakingStart < sections[0].start_node.X * 1000)
			return true; // the last braking opportunity precedes the route origin
		return nextHead >= brakingStart;
	};
	// Fixed-block locks also constrain the approach blocks. Reserve before those speed targets become too late,
	// rather than introducing a speed cap on a train already in the block carrying it.
	for (int b = 0; approachTargets && b < count; ++b)
		if (sections[b].start_node.X * 1000 == entry) {
			if (b > 0 && sections[b - 1].SignallingLevel == levelValue(SignallingLevel::Atb)
				&& needsBraking(sections[b - 1].start_node.X * 1000, signalCode1))
				return true;
			if (b > 0 && sections[b - 1].SignallingLevel == levelValue(SignallingLevel::Bacc)
				&& needsBraking(sections[b - 1].start_node.X * 1000, 0))
				return true;
			if (b > 1 && sections[b - 2].SignallingLevel == levelValue(SignallingLevel::Bacc)
				&& needsBraking(sections[b - 2].start_node.X * 1000, signalCode1))
				return true;
			break;
		}
	return needsBraking(entry, 0);
}

int Train::cachedBrakingSuccessor(int previousInstant, const Arc& arc, double target, double targetSpeed) {
	if (counter <= 0 || BrakStep <= 0 || BrakStep >= static_cast<int>(Sbrak.size()) || previousXob != target || previousVob != targetSpeed)
		return -1;
	const double head = instant_spatial_position[previousInstant], speed = instant_train_speed[previousInstant];
	for (int k = 0; k < BrakStep; ++k) {
		if (head != Sbrak[k] || speed != Vbrak[k])
			continue;
		const double nextSpeed = k == 0 || (targetSpeed > 0 && k + 1 == BrakStep) ? Vbrak[k + 1] : brakingCurveSpeed(speed, arc);
		const double nextHead = head + nextSpeed * timestep;
		const double minimum = brakingCurveSpeed(speed, arc);
		const double maximum = std::max(0.0, speed + (tractiveEffort(speed) - total_train_resistances(speed, arc.gradient, arc.curvature)) / (total_train_mass * massFactor) * timestep);
		if (nextSpeed < minimum || nextSpeed > maximum || nextHead != Sbrak[k + 1] || nextSpeed != Vbrak[k + 1])
			return -1;
		return k + 1;
	}
	return -1;
}

namespace {
// The place (m on its route) where train, with its head at S (m), waits for the train other of the other direction, which reported authority
// on BS[section]: the margin of the run (InitialParameters::endOfAuthorityMarginM) before the first section from the one at S that shares
// track with a section that other still has to run over, from the section of the reported end on. Standing there, train reports no end on that
// track, so other can leave it. Infinity when they share no track.
double opposingTrainHold(const Train& train, const Train* other, const MovementAuthority& authority, const Section* BS, int section, double S) {
	if (!other)
		return std::numeric_limits<double>::infinity();
	const Route& way = train.run_->infra.routes[other->indexOfRoute];
	const Section* const wayEnd = way.sequence_of_block_sections.data() + way.N_Block_Sections;
	const Section* const reported = std::find_if(way.sequence_of_block_sections.data(), wayEnd, [&](const Section& candidate) {
		return candidate.ID == authority.TrainInfo.CurrentSectionID;
	});
	int first = section;
	while (first > 0 && BS[first - 1].end_node.X * 1000 > S)
		--first;
	return sharedTrackHold(train.run_->infra, BS, first, section, train.run_->infra.routes[train.indexOfRoute].reversed_direction,
		reported == wayEnd ? way.sequence_of_block_sections.data() : reported, wayEnd, train.run_->settings.endOfAuthorityMarginM);
}

// The place (m on the route of train, with its head at head) that lies the margin before the track that it shares with the section entry.
double holdBefore(const Train& train, double head, const Section& entry) {
	const Route& route = train.run_->infra.routes[static_cast<std::size_t>(train.indexOfRoute)];
	const Section* const sections = route.sequence_of_block_sections.data();
	int current = 0; // the section of the head
	while (current + 1 < route.N_Block_Sections && sections[current].end_node.X * 1000 <= head)
		++current;
	return sharedTrackHold(train.run_->infra, sections, current, route.N_Block_Sections - 1, route.reversed_direction, &entry, &entry + 1,
		train.run_->settings.endOfAuthorityMarginM);
}
} // namespace

double Train::sharedTrackStart(const Train& other, const MovementAuthority& authority, double head) const {
	const std::vector<Section>& way = run_->infra.routes[static_cast<std::size_t>(indexOfRoute)].sequence_of_block_sections;
	const auto section = std::find_if(way.begin(), way.end(), [&authority](const Section& candidate) { return candidate.ID == authority.BSID; });
	return section == way.end()
		? std::numeric_limits<double>::infinity()
		: opposingTrainHold(*this, &other, authority, way.data(), static_cast<int>(section - way.begin()), head) + run_->settings.endOfAuthorityMarginM;
}

bool Train::waitsForJoin(const Train& other, std::size_t step) const {
	return joinApproachClear
		&& waitsFor(*run_, other, step, [this](const Train& awaited) { return joinsOnto(static_cast<int>(&awaited - run_->trains.data())); });
}

bool Train::goesBefore(const MovementAuthority& authority) const {
	const bool reversed = run_->infra.routes[static_cast<std::size_t>(indexOfRoute)].reversed_direction;
	if (authority.type != AuthorityKind::TrainEnd || authority.ReversedDirection == reversed)
		return false;
	const Train* const other = run_->trainNamed(authority.TrainInfo.trainDescription);
	const std::size_t step = static_cast<std::size_t>(std::max(0, run_->etcsMaStep));
	if (!other || step >= other->instant_train_speed.size() || other->instant_train_speed[step] != 0)
		return false;
	// A train that waits for the join of this one stays until this one has closed up to its partner, and this one runs no further. A train
	// that stands on the way of this one has to go first all the same, here and below.
	if (waitsForJoin(*other, step) && !standsOnWayOf(*run_, *this, *other, step))
		return true;
	const double otherHead = other->instant_spatial_position[step];
	const MovementAuthority* const waitedAt = other->authorityWaitedAt(otherHead, run_->settings.endOfAuthorityMarginM);
	if (!waitedAt || waitedAt->type != AuthorityKind::TrainEnd || waitedAt->ReversedDirection != reversed
		|| other->sharedTrackStart(*this, *waitedAt, otherHead) <= otherHead)
		return false;
	// The trains wait in a circle when the one that it waits for, or that this one waits for in turn, is this train. This train has to
	// stand, or it could be past the last place where it can stop when the other leaves.
	if (instant_train_speed[step] == 0 && waitsFor(*run_, *other, step, [this](const Train& awaited) { return &awaited == this; })
		&& !standsOnWayOf(*run_, *this, *other, step))
		return true;
	// Once that train has gone, it waits for this one only when it sees an end of it.
	const std::vector<Section>& way = run_->infra.routes[static_cast<std::size_t>(other->indexOfRoute)].sequence_of_block_sections;
	return std::any_of(run_->etcsMa.begin(), run_->etcsMa.end(), [&](const MovementAuthority& end) {
		return end.type == AuthorityKind::TrainEnd && end.TrainInfo.trainDescription == trainDescription
			&& std::any_of(way.begin(), way.end(), [&](const Section& section) {
				   return section.ID == end.BSID && other->authorityRoutePosition(end, section) > otherHead;
			   });
	});
}

bool Train::waitsForTakeover(const Train& other, int step, const Section& entry) const {
	const std::size_t previous = static_cast<std::size_t>(std::max(0, step - 1));
	if (takeoverSectionIds.empty() || previous >= other.instant_train_speed.size() || other.instant_train_speed[previous] != 0)
		return false;
	const double head = other.instant_spatial_position[previous], margin = run_->settings.endOfAuthorityMarginM;
	const double hold = holdBefore(other, head, entry);
	if (!std::isfinite(hold) || head >= hold + margin)
		return false;
	if (waitsFor(*run_, other, previous, [this](const Train& awaited) { return takesOverFrom(awaited); }))
		return true;
	// At a stop it waits when it is due, as this train then stands on its way. Where it turns off before the far end of those trains it can
	// miss this one, so it goes first.
	const Route& route = run_->infra.routes[static_cast<std::size_t>(other.indexOfRoute)];
	const auto liesAhead = [&](const MovementAuthority& end) {
		return std::any_of(route.sequence_of_block_sections.begin(), route.sequence_of_block_sections.end(),
			[&](const Section& section) { return section.ID == end.BSID && other.authorityRoutePosition(end, section) > head; });
	};
	return std::all_of(run_->trains.begin(), run_->trains.end(), [&](const Train& train) {
		if (train.continuesIn != formedIn)
			return true;
		const Route& arrived = run_->infra.routes[static_cast<std::size_t>(train.indexOfRoute)];
		const AuthorityTrainEnd farEnd = arrived.reversed_direction == route.reversed_direction ? AuthorityTrainEnd::Front : AuthorityTrainEnd::Tale;
		bool reported = false;
		for (const MovementAuthority& end : run_->etcsMa)
			if (end.type == AuthorityKind::TrainEnd && end.typePart == farEnd && end.TrainInfo.trainDescription == train.trainDescription) {
				if (liesAhead(end))
					return true;
				reported = true;
			}
		if (reported)
			return false;
		// Its front end would lie beyond its route, where a train reports none, so the end of that route counts.
		const auto routeEnd = placeOnRoute(arrived, route, arrived.sequence_of_block_sections[static_cast<std::size_t>(arrived.N_Block_Sections - 1)].end_node.X * 1000);
		return routeEnd && *routeEnd > head;
	});
}

bool Train::entryMeetsOpposingTrain(int step, const Section& entry) const {
	if (step <= 0)
		return false;
	const bool reversed = run_->infra.routes[indexOfRoute].reversed_direction;
	for (Train& other : run_->trains) {
		if (&other == this || !other.CanEnter || other.OutOfSimulation || other.indexOfRoute < 0
			|| other.indexOfRoute >= static_cast<int>(run_->infra.routes.size())
			|| run_->infra.routes[other.indexOfRoute].reversed_direction == reversed || takesOverFrom(other) || waitsForTakeover(other, step, entry)
			|| waitsForJoin(other, static_cast<std::size_t>(step - 1)))
			continue;
		const int previous = step - 1;
		if (previous >= static_cast<int>(other.instant_spatial_position.size()) || previous >= static_cast<int>(other.instant_train_speed.size()))
			return true;
		const double head = other.instant_spatial_position[previous];
		const double speed = other.instant_train_speed[previous];
		if (!std::isfinite(head) || !std::isfinite(speed))
			return true;
		Route& route = run_->infra.routes[other.indexOfRoute];
		const double hold = holdBefore(other, head, entry);
		// A train that ends its run before that point does not come onto the track.
		if (std::isfinite(hold) && other.runEndRouteMetres() > hold
			&& other.mayPassStopPoint(head, speed, hold, route.sequence_of_block_sections.data(), route.N_Block_Sections))
			return true;
	}
	return false;
}

namespace {
double extraSafetyMarginWithLeader(const Train& follower, const MovementAuthority& tail, const Train* leader, double speed, double runningSpeed) {
	const SafetyMarginRule& rule = follower.run_->settings.safetyMargin;
	if (rule.kind == SafetyMarginKind::Fixed)
		return 0;
	const double minimum = follower.run_->settings.endOfAuthorityMarginM;
	const double leaderSpeed = tail.TrainInfo.TrainSpeed;
	const double leaderDeceleration = leader ? leader->max_train_decelaration : follower.max_train_decelaration;
	// The braking curve of this train already runs from its speed down to that of the leader, or to a stop, so the braking
	// distances are compared at no more than the leader's speed. With the braking curve the train still keeps the whole margin.
	const double braking =
		rule.brakingMarginM(minimum, std::min(speed, leaderSpeed), follower.max_train_decelaration, leaderSpeed, leaderDeceleration) - minimum;
	return braking + rule.speedMarginM(runningSpeed);
}

int firstFixedBlockAfter(const Section* BS, int Blocks, int endSection) {
	for (int index = std::max(endSection + 1, 0); index < Blocks; ++index)
		if (isFixedBlockLevel(BS[index].SignallingLevel))
			return index;
	return -1;
}

double fixedBlockBorderWithLeader(Train& train, const Train* ahead, int border, Section* BS, int Blocks, double S, double V) {
	const double none = std::numeric_limits<double>::quiet_NaN();
	if (border < 0 || BS[border].start_node.X * 1000 <= S)
		return none;
	if (!ahead || ahead->indexOfRoute < 0 || ahead->indexOfRoute >= train.run_->infra.numRoutes)
		return none;
	const Route& route = train.run_->infra.routes[ahead->indexOfRoute];
	bool runsInto = false;
	for (int index = 0; index < route.N_Block_Sections && !runsInto; ++index)
		runsInto = route.sequence_of_block_sections[index].ID == BS[border].ID;
	if (!runsInto)
		return none;
	const double start = BS[border].start_node.X * 1000;
	const double brakingStart = train.BrakDist_Block(V, 0, start, BS, Blocks);
	return brakingStart < 0 || brakingStart <= S + V * timestep ? start : none;
}
} // namespace

double Train::extraSafetyMargin(const MovementAuthority& tail, double speed, double runningSpeed) const {
	if (run_->settings.safetyMargin.kind == SafetyMarginKind::Fixed)
		return 0;
	return extraSafetyMarginWithLeader(*this, tail, run_->trainNamed(tail.TrainInfo.trainDescription), speed, runningSpeed);
}

double Train::fixedBlockBorder(const std::string& leader, int endSection, Section* BS, int Blocks, double S, double V) {
	const int border = firstFixedBlockAfter(BS, Blocks, endSection);
	if (border < 0 || BS[border].start_node.X * 1000 <= S)
		return std::numeric_limits<double>::quiet_NaN();
	return fixedBlockBorderWithLeader(*this, run_->trainNamed(leader), border, BS, Blocks, S, V);
}

double Train::reportedFrontOnRoute(const MovementAuthority& tail, const Section* BS, int Blocks) const {
	double position = std::numeric_limits<double>::quiet_NaN();
	for (const MovementAuthority& front : run_->etcsMa)
		if (front.type == AuthorityKind::TrainEnd && front.typePart == AuthorityTrainEnd::Front && front.ReversedDirection == tail.ReversedDirection
			&& front.TrainInfo.trainDescription == tail.TrainInfo.trainDescription)
			for (int index = 0; index < Blocks; ++index)
				if (BS[index].ID == front.BSID)
					position = std::fmin(position, authorityRoutePosition(front, BS[index]));
	return position;
}

namespace {
// The index among the count sections of BS of the section of the tail authority tail: the section it is reported on, or for a
// copy on a diverging switch section that shares part of a block (elaborateRbcMas) the block it was reported for; -1 when
// neither is among them.
int tailSectionIndex(const MovementAuthority& tail, const Section* BS, int count) {
	int copied = -1;
	for (int index = 0; index < count; ++index) {
		if (BS[index].ID == tail.BSID)
			return index;
		if (BS[index].ID == tail.TrainInfo.CurrentSectionID)
			copied = index;
	}
	return copied;
}

// The leader's route sections and the index of a tail authority on that route, resolved once per authorityTarget call so
// unsnappedTail, leaderFrontOnRoute, leaderBrakingRun and fixedBlockBorder do not scan the route again.
struct LeaderTailLocation {
	Section* sections = nullptr;
	int count = 0;
	int tailIndex = -1;
	double ownReported = 0.0;
	std::optional<double> front; // leaderFrontAt
};

LeaderTailLocation resolveLeaderTailLocation(const Train& follower, const Train* leader, const MovementAuthority& tail) {
	LeaderTailLocation loc;
	if (!leader || leader->indexOfRoute < 0 || leader->indexOfRoute >= static_cast<int>(follower.run_->infra.routes.size()))
		return loc;
	Route& route = follower.run_->infra.routes[leader->indexOfRoute];
	loc.sections = route.sequence_of_block_sections.data();
	loc.count = std::min(route.N_Block_Sections, static_cast<int>(route.sequence_of_block_sections.size()));
	loc.tailIndex = tailSectionIndex(tail, loc.sections, loc.count);
	if (loc.tailIndex >= 0)
		loc.ownReported = follower.authorityRoutePosition(tail, loc.sections[loc.tailIndex]);
	return loc;
}

// The front authority (m) of leader on its own route, the safety margin ahead of its head. leader reports none where that place lies
// beyond the end of its route or on a fixed-block section, and then the sample of its head in the step of the authorities gives it.
// NaN without a report and a sample.
double leaderFrontAt(const Train& follower, const Train& leader, LeaderTailLocation& loc, const MovementAuthority& tail) {
	if (!loc.front.has_value()) {
		loc.front = follower.reportedFrontOnRoute(tail, loc.sections, loc.count);
		const int step = follower.run_->etcsMaStep;
		if (std::isnan(*loc.front) && step >= 0 && static_cast<std::size_t>(step) < leader.instant_spatial_position.size())
			loc.front = leader.instant_spatial_position[static_cast<std::size_t>(step)] + follower.run_->settings.endOfAuthorityMarginM;
	}
	return *loc.front;
}

double unsnappedTailAt(const Train& follower, const Train* leader, LeaderTailLocation& loc, const MovementAuthority& tail, double reported) {
	if (!leader || loc.tailIndex < 0)
		return reported;
	// Only a tail reported at the start of its section on the route of the train ahead can lie further back, by up to the margin.
	if (std::fabs(loc.ownReported - loc.sections[loc.tailIndex].start_node.X * 1000) > kSnappedTailToleranceM)
		return reported;
	const double front = leaderFrontAt(follower, *leader, loc, tail);
	if (std::isnan(front))
		return reported;
	const double margin = follower.run_->settings.endOfAuthorityMarginM;
	return reported + std::clamp(front - 2 * margin - leader->train_length, loc.ownReported - margin, loc.ownReported) - loc.ownReported;
}

// The route position (m) of follower of the end of a train itself, its rear end for a tail authority and its head for a front one, that
// this train reports as the authority end at reported (m), at the end of the step that it reports; reported when that train is not
// known. It tells which of two trains is nearer, also when both report the start of a section because their rear ends lie within the
// margin of it (ReportPositionToRBC).
double trainEndAt(const Train& follower, const MovementAuthority& end, double reported) {
	const Train* const other = follower.run_->trainNamed(end.TrainInfo.trainDescription);
	const LeaderTailLocation loc = resolveLeaderTailLocation(follower, other, end);
	const int step = follower.run_->etcsMaStep;
	if (!other || loc.tailIndex < 0 || step < 0 || static_cast<std::size_t>(step) >= other->instant_spatial_position.size())
		return reported;
	const double head = other->instant_spatial_position[static_cast<std::size_t>(step)];
	// The part of a train that has not entered yet is not on the track.
	const double place = end.typePart == AuthorityTrainEnd::Front ? head : std::max(head - other->train_length, loc.sections[0].start_node.X * 1000);
	return reported - loc.ownReported + place;
}

// True when authority, an end or lock of a train on BS[section] of the route of train, belongs to the other track before a merge: the
// connection in BS[section - 1] comes onto the track of BS[section] only beyond it. The front end of a train of the same direction does not
// lie beside the way, nor does the end behind one whose rear is already past the merge: that train is ahead. Of a train of the other
// direction the head counts, which can still lie beyond the merge when the front end, reported the margin ahead of it, no longer does.
bool liesBesideWay(const Train& train, const MovementAuthority& authority, const Section* BS, int section) {
	if (section <= 0 || !BS[section - 1].withSwitchDiv)
		return false;
	const double merge = BS[section - 1].XEndSwitch * 1000;
	const double place = train.authorityRoutePosition(authority, BS[section]);
	if (place >= merge - 0.001)
		return false;
	if (authority.type != AuthorityKind::TrainEnd)
		return true;
	const bool front = authority.typePart == AuthorityTrainEnd::Front;
	if (authority.ReversedDirection == train.run_->infra.routes[static_cast<std::size_t>(train.indexOfRoute)].reversed_direction)
		return !front && trainEndAt(train, authority, place) < merge;
	return !front || place + train.run_->settings.endOfAuthorityMarginM < merge;
}

double leaderFrontOnRouteAt(const Train& follower, const Train& leader, LeaderTailLocation& loc, const MovementAuthority& tail, double reported) {
	if (loc.tailIndex < 0)
		return std::numeric_limits<double>::quiet_NaN();
	return leaderFrontAt(follower, leader, loc, tail) + (reported - loc.ownReported);
}

double leaderBrakingRunAt(const Train& follower, const LeaderTailLocation& loc, double raw, double reported, Train& leader, double speed,
	double acceleration, double deceleration) {
	if (loc.tailIndex < 0)
		return std::numeric_limits<double>::quiet_NaN();
	const double head = reported - (raw - loc.ownReported) + follower.run_->settings.endOfAuthorityMarginM + leader.train_length;
	double stopsAt = 0;
	bool complete = false;
	Train::BrakingArcCursor fromHead;
	double safeUpper = 0;
	const Arc* startArc = nullptr;
	bool cursorReady = false;
	const auto ensureCursor = [&]() {
		if (!cursorReady) {
			startArc = fromHead.find(head, loc.sections, loc.count, &safeUpper);
			cursorReady = true;
		}
	};
	const TrainStepCache::BrakingPredictionQuery firstQuery{loc.sections, loc.count, head, speed, 0.0, deceleration};
	if (!leader.stepCache.findBrakingPrediction(firstQuery, complete, stopsAt)) {
		ensureCursor();
		complete = leader.predictBraking(head, speed, 0, loc.sections, loc.count, stopsAt, nullptr, nullptr, &fromHead, deceleration);
		leader.stepCache.storeBrakingPrediction(firstQuery, complete, stopsAt);
	}
	if (!complete)
		return std::numeric_limits<double>::quiet_NaN();
	// Each braking step takes the gradient where it starts, so where the gradient changes ahead a leader that brakes one step later
	// can stop shorter. This train sees that point only in the next step, when its braking curve may no longer reach it.
	if (acceleration >= 0) {
		const double nextHead = head + speed * timestep;
		double later = 0;
		bool laterComplete = false;
		const TrainStepCache::BrakingPredictionQuery secondQuery{loc.sections, loc.count, nextHead, speed, 0.0, deceleration};
		if (leader.stepCache.findBrakingPrediction(secondQuery, laterComplete, later)) {
			if (laterComplete)
				stopsAt = std::min(stopsAt, later);
		} else {
			ensureCursor();
			// On a single arc covering the whole shifted run, every step uses the same gradient and curvature, so starting later
			// cannot stop shorter.
			const bool staysOnStartArc = startArc != nullptr && std::isfinite(stopsAt) && stopsAt >= head && speed >= 0.0
				&& stopsAt + speed * timestep + 1e-6 < safeUpper;
			if (!staysOnStartArc) {
				laterComplete = leader.predictBraking(nextHead, speed, 0, loc.sections, loc.count, later, nullptr, nullptr, &fromHead, deceleration);
				leader.stepCache.storeBrakingPrediction(secondQuery, laterComplete, later);
				if (laterComplete)
					stopsAt = std::min(stopsAt, later);
			}
		}
	}
	return std::max(stopsAt - head, 0.0);
}

// The room (m) between the head of a train and the end of its dynamic margin at speed 0 below which it stands still. A braking curve
// ends kBrakingCurveEndMarginM short of its target, and without this limit the train would creep over what is left.
constexpr double kStandingRoomM = 0.1;

// The index of the section of BS, at or before section, that holds position (m).
int sectionUnder(const Section* BS, int section, double position) {
	while (section > 0 && BS[section].start_node.X * 1000 > position)
		--section;
	return section;
}

// The index of the section of the route of train that holds position (m), its head or tail at the end of step. The sample of a step
// is the section that held the head one step earlier, so the search starts close to it.
int sectionOnRoute(const Train& train, int step, double position) {
	const Route& route = train.run_->infra.routes[train.indexOfRoute];
	int section = std::max(train.instant_block_section_occupied[static_cast<std::size_t>(step)], 0);
	while (section + 1 < route.N_Block_Sections && position >= route.sequence_of_block_sections[section].end_node.X * 1000)
		++section;
	return sectionUnder(route.sequence_of_block_sections.data(), section, position);
}

// The error (m) of the position of train just before the next signal ahead of its head at the end of step, where it is at its largest.
double positionErrorAtNextSignal(const Train& train, int step) {
	const Route& route = train.run_->infra.routes[train.indexOfRoute];
	const Section& section = route.sequence_of_block_sections[sectionOnRoute(train, step, train.instant_spatial_position[static_cast<std::size_t>(step)])];
	return train.run_->settings.safetyMargin.positionErrorM((section.end_node.X - section.start_node.X) * 1000);
}

// The step of leader that a train behind knows when it takes the step after reported: reported itself, and at level 4 with a
// communication delay beyond one step so much earlier, but not before the first step of leader in the network.
int knownLeaderStep(const SafetyMarginRule& rule, const Train& leader, int reported, bool virtualCoupling) {
	const int first = std::clamp(leader.earliestActiveTrajectoryIndex, 0, std::max(reported, 0));
	return std::max(first, reported - (virtualCoupling ? rule.communicationSteps(timestep) - 1 : 0));
}

// What train knows of leader, which reports the tail authority tail at reported (m, unsnappedTail), with the dynamic margin. A leader
// without samples, as in a test, counts with what tail tells, at a signal.
Train::KnownLeader knownLeader(const Train& train, const MovementAuthority& tail, const Train* leader, double reported, bool virtualCoupling) {
	const SafetyMarginRule& rule = train.run_->settings.safetyMargin;
	Train::KnownLeader known;
	known.tail = reported;
	known.acceleration = tail.TrainInfo.Acceleration;
	known.relativeBraking = virtualCoupling;
	known.train = {tail.TrainInfo.TrainSpeed, leader ? leader->emergencyDeceleration : kDefaultEmergencyDecelerationMs2,
		leader ? leader->controlDelaySeconds : kDefaultSafetyMarginControlDelaySeconds, rule.positionErrorM(0.0)};
	const int last = train.run_->etcsMaStep;
	if (!leader || last < 0 || static_cast<std::size_t>(last) >= leader->instant_spatial_position.size())
		return known;
	const int step = knownLeaderStep(rule, *leader, last, virtualCoupling);
	const auto at = static_cast<std::size_t>(step);
	known.tail -= leader->instant_spatial_position[static_cast<std::size_t>(last)] - leader->instant_spatial_position[at];
	known.acceleration = step > 0 ? (leader->instant_train_speed[at] - leader->instant_train_speed[at - 1]) / timestep : 0.0;
	known.train = leader->safetyMarginState(step, leader->emergencyDeceleration);
	known.step = step;
	known.errorGrowthM = positionErrorAtNextSignal(*leader, step) - known.train.positionErrorM;
	return known;
}

// True when train counts on the braking of the train leader, whose tail is reported on a section of its route at level: at level 4,
// when the two trains may couple. Every other pair is separated as at level 3.
bool countsOnLeaderBraking(const Train& train, const std::string& leader, int level) {
	return level == levelValue(SignallingLevel::VirtualCoupling)
		&& mayCouple(train.run_->settings.virtualCouplingServices, train.serviceId, leader);
}

// The room (m) that a train at head (m), on section BS[section], has left behind known at speed 0 with the dynamic margin.
double standingRoomM(const SafetyMarginRule& rule, const Train::KnownLeader& known, const Section* BS, int section, double head) {
	return known.tail - head - rule.positionErrorM(head - BS[section].start_node.X * 1000) - known.train.positionErrorM;
}

// The highest speed (m/s) for the next step of follower behind known, with room (m) left at speed 0 (standingRoomM), of which the
// position errors of the two trains take growth (m) more before their next signals. At relative braking the margin holds at the end
// of the step. At absolute braking the stop target slows follower down (dynamicMarginTarget), and here it only speeds up no further
// than the margin allows, because just before a signal that target jumps over it. A signal gives back the room that the errors took,
// and they take it again before the next one. A train that sped up into it would have to brake for it, so behind a running train it
// speeds up beyond the speed of that train only where the room holds for the errors at the next signals, and otherwise eases to coasting (m/s).
double dynamicSpeedLimit(const SafetyMarginRule& rule, const SafetyMarginTrain& follower, const Train::KnownLeader& known, double room, double growth,
	double coasting) {
	const auto speedFor = [&](double left) {
		return left <= kStandingRoomM ? 0.0 : rule.maxDynamicSpeedMs(left, timestep, follower, known.train, known.relativeBraking);
	};
	const double limit = known.relativeBraking ? speedFor(room) : std::max(follower.speedMs, speedFor(room));
	return known.train.speedMs > 0 ? std::min(limit, std::max({coasting, known.train.speedMs, speedFor(room - growth)})) : limit;
}

// The largest error (m) of the position of a train while its head runs from BS[section], one of Blocks sections, on to end (m). It is
// at its largest just before a signal.
double largestPositionError(const SafetyMarginRule& rule, const Section* BS, int Blocks, int section, double end) {
	double largest = 0;
	for (;; ++section) {
		const double signal = BS[section].start_node.X * 1000, next = BS[section].end_node.X * 1000;
		const bool last = end < next || section + 1 >= Blocks;
		largest = std::max(largest, rule.positionErrorM(std::max(0.0, (last ? end : next) - signal)));
		if (last)
			return largest;
	}
}

// largestPositionError of train while its head runs from position (m) on its route, near where it was at step, on to position + run (m).
double positionErrorOver(const Train& train, int step, double position, double run = 0.0) {
	const Route& route = train.run_->infra.routes[train.indexOfRoute];
	return largestPositionError(train.run_->settings.safetyMargin, route.sequence_of_block_sections.data(), route.N_Block_Sections,
		sectionOnRoute(train, step, position), position + run);
}

// The first route position (m) on the Blocks sections of BS from section on where the position of a train plus its error reaches
// reach (m). The error starts again at each signal, so the place jumps over the signal once the error at the signal fits as well.
double placeWithPositionError(const SafetyMarginRule& rule, const Section* BS, int Blocks, int section, double reach) {
	double place = 0;
	for (; section < Blocks; ++section) {
		const double start = BS[section].start_node.X * 1000;
		place = start + (reach - rule.positionErrorM(0.0) - start) / (1.0 + rule.odometerErrorShare);
		if (place < BS[section].end_node.X * 1000)
			break;
	}
	return place;
}

// Makes border (m), the start of a fixed-block section that the train ahead runs into, the stop target when it lies before target.
void stopAtFixedBlockBorder(Train::AuthorityTarget& target, double border) {
	const double reportedEnd = target.moved ? target.position - target.distance : target.position;
	target.canCouple = false;
	target.growingMargin = false;
	target.position = target.speed > 0 ? border : std::min(target.position, border);
	target.speed = 0;
	target.moved = target.position != reportedEnd;
	target.distance = target.moved ? target.position - reportedEnd : 0;
}

// authorityTargetFor for the tail of a train ahead at reported (m, unsnappedTail; raw as reported) beyond S, with the dynamic margin.
Train::AuthorityTarget dynamicMarginTarget(Train& train, const MovementAuthority& authority, Train* leaderTrain, const LeaderTailLocation& loc,
	Section* BS, int Blocks, int section, double raw, double reported, bool virtualCoupling, double S, double V, double speed) {
	const SafetyMarginRule& rule = train.run_->settings.safetyMargin;
	const Route& route = train.run_->infra.routes[train.indexOfRoute];
	Train::AuthorityTarget target;
	target.speed = 0;
	target.leader = knownLeader(train, authority, leaderTrain, reported, virtualCoupling);
	Train::KnownLeader& known = target.leader;
	const int under = sectionUnder(BS, section, S);
	target.position = S + kStopHoldbackM;
	target.insideMargin = true;
	if (standingRoomM(rule, known, BS, under, S) <= kStandingRoomM)
		return target;
	// Where the routes split ahead, a train that is not coupled keeps its whole braking distance, as at level 3.
	const bool following = train.IsTrainInFollowingMode && !train.IsInUnintentionalDecoupling;
	const std::string& leaderNext = authority.TrainInfo.NextSectionID;
	known.relativeBraking = virtualCoupling
		&& (isNoneId(leaderNext) || leaderNext == (section + 1 < route.N_Block_Sections ? BS[section + 1].ID : kNoneId)
			|| (train.IsTrainInFollowingMode && authority.TrainInfo.trainDescription == train.LeadingTrainInFollowingMode));
	// The train ahead stops at the earliest at the end of an emergency braking from its head over the track ahead of it.
	double leaderRun = 0;
	if (known.relativeBraking && known.train.speedMs > 0) {
		leaderRun = std::numeric_limits<double>::quiet_NaN();
		if (leaderTrain)
			leaderRun = leaderBrakingRunAt(train, loc, raw, known.tail, *leaderTrain, known.train.speedMs, known.acceleration, known.train.decelerationMs2);
		if (std::isnan(leaderRun))
			leaderRun = safetyBrakingDistanceM(known.train.speedMs, known.train.decelerationMs2);
	}
	const double delays = rule.dynamicParts(0.0, {speed, train.max_train_decelaration, train.controlDelaySeconds, 0.0}, known.train, known.relativeBraking).delaysM();
	// The error of each train counts at its largest on the way to its stop, because at equal speeds the two are as near to each other
	// just before a signal that one of them passes as where they stand.
	const double leaderError = leaderTrain && known.step >= 0
		? positionErrorOver(*leaderTrain, known.step, leaderTrain->instant_spatial_position[static_cast<std::size_t>(known.step)], leaderRun)
		: known.train.positionErrorM;
	const double reach = known.tail - leaderError - delays;
	const double marginPlace = placeWithPositionError(rule, BS, Blocks, under, reach);
	// Behind a train that runs on for longer than this one would from its speed (countedLeaderBrakingM) only the own run counts.
	if (leaderRun > 0) {
		double ownEnd = 0;
		leaderRun = std::min(leaderRun, train.predictBraking(marginPlace, known.train.speedMs, 0, BS, Blocks, ownEnd) ? ownEnd - marginPlace : safetyBrakingDistanceM(known.train.speedMs, train.max_train_decelaration));
	}
	double stop = placeWithPositionError(rule, BS, Blocks, under, reach + leaderRun);
	// This train passes a signal before marginPlace without a further run of the train ahead, so the way counts from there.
	const double ownError = largestPositionError(rule, BS, Blocks, sectionUnder(BS, section, marginPlace), stop);
	stop = std::min({stop, reach + leaderRun - ownError, route.x_of_end_node * 1000});
	if (stop <= target.position)
		return target;
	target.insideMargin = false;
	target.position = stop;
	target.moved = true;
	target.distance = stop - marginPlace;
	target.growingMargin = true;
	target.extraMarginApplied = delays / (1.0 + rule.odometerErrorShare);
	target.canCouple = known.relativeBraking && !following && known.train.speedMs > 0 && known.acceleration >= 0;
	if (target.canCouple && leaderTrain)
		target.couplingPosition = train.dynamicMarginEnd(*leaderTrain, reported);
	if (virtualCoupling) {
		const double border = fixedBlockBorderWithLeader(train, leaderTrain, firstFixedBlockAfter(BS, Blocks, section), BS, Blocks, S, V);
		if (border < target.position)
			stopAtFixedBlockBorder(target, border);
		else if (!std::isnan(border))
			target.canCouple = false;
	}
	return target;
}

Train::AuthorityTarget authorityTargetFor(Train& train, const MovementAuthority& authority, Section* BS, int Blocks, int section, double S, double V,
	double speed) {
	Train::AuthorityTarget target;
	const bool sameDirection = authority.ReversedDirection == train.run_->infra.routes[train.indexOfRoute].reversed_direction;
	const bool isTrainEnd = authority.type == AuthorityKind::TrainEnd;
	const bool isSameDirectionTail = isTrainEnd && authority.typePart == AuthorityTrainEnd::Tale && sameDirection;
	Train* const leaderTrain = isTrainEnd ? trainNamedIn(*train.run_, authority.TrainInfo.trainDescription) : nullptr;
	LeaderTailLocation leaderLoc = isSameDirectionTail ? resolveLeaderTailLocation(train, leaderTrain, authority) : LeaderTailLocation{};
	// The position of the end as reported; a route position of the train ahead lies the offset of the section between the two
	// routes from it (leaderFrontOnRoute). A tail of a train ahead in the same direction may have been reported at the start of
	// its section, ahead of where it lies (unsnappedTail).
	const double raw = train.authorityRoutePosition(authority, BS[section]);
	target.position = isSameDirectionTail && authority.TrainInfo.trainDescription != train.trainDescription
		? unsnappedTailAt(train, leaderTrain, leaderLoc, authority, raw)
		: raw;
	// The position of the end, and the part of the safety margin that is run in the time gap or the delay.
	const double reported = target.position;
	double speedPart = 0;
	// Two trains that may not couple are separated as at level 3.
	const int level = BS[section].SignallingLevel == levelValue(SignallingLevel::VirtualCoupling)
			&& !countsOnLeaderBraking(train, authority.TrainInfo.trainDescription, BS[section].SignallingLevel)
		? levelValue(SignallingLevel::EtcsLevel3)
		: BS[section].SignallingLevel;
	const bool dynamicMargin = train.run_->settings.safetyMargin.kind == SafetyMarginKind::Dynamic;
	if (dynamicMargin && isSameDirectionTail && isMovingBlockLevel(level) && reported > S && authority.TrainInfo.trainDescription != train.trainDescription)
		return dynamicMarginTarget(train, authority, leaderTrain, leaderLoc, BS, Blocks, section, raw, reported,
			level == levelValue(SignallingLevel::VirtualCoupling), S, V, speed);
	if (isTrainEnd && !sameDirection) {
		const double hold = opposingTrainHold(train, leaderTrain, authority, BS, section, S);
		const double shared = hold + train.run_->settings.endOfAuthorityMarginM; // where the track that both trains use begins
		if (hold > S)
			target.position = std::min(target.position, hold);
		else if (shared > S) {
			// A train that is already inside the margin, as at a station right before a switch, brakes now and waits where it stands.
			target.position = std::min(target.position, shared);
			target.speed = 0;
			target.insideMargin = true;
			return target;
		}
	} else if (isTrainEnd && authority.typePart == AuthorityTrainEnd::Tale) {
		// The margin above the minimum moves the end back. A coupled train runs at the speed of its leader and takes the time gap
		// or the delay at that speed while it is not faster, so that its own small speed steps do not move the end back and forth;
		// it couples where the margin at the speed of the leader ends.
		const double leaderSpeed = authority.TrainInfo.TrainSpeed;
		const bool coupled = train.IsTrainInFollowingMode && !train.IsInUnintentionalDecoupling
			&& authority.TrainInfo.trainDescription == train.LeadingTrainInFollowingMode;
		const bool growingMarginRule = train.run_->settings.safetyMargin.kind != SafetyMarginKind::Fixed;
		const double runningSpeed = coupled ? std::max(speed, leaderSpeed) : speed;
		const double extra = extraSafetyMarginWithLeader(train, authority, leaderTrain, speed, runningSpeed);
		if (growingMarginRule)
			target.couplingPosition = target.position - extraSafetyMarginWithLeader(train, authority, leaderTrain, leaderSpeed, leaderSpeed);
		if (target.position - extra > S) {
			target.position -= extra;
			speedPart = train.run_->settings.safetyMargin.speedMarginM(runningSpeed);
			if (growingMarginRule && level == levelValue(SignallingLevel::VirtualCoupling)) {
				target.growingMargin = true;
				target.extraMarginApplied = extra;
				target.speedMarginFloor = coupled ? leaderSpeed : 0.0;
			}
		} else if (target.position > S) {
			// The margin reaches past the head while the minimum does not. A coupled train at level 4 behind a leader that runs and
			// does not brake keeps only the braking part of the margin as its target, and coasts back for the rest (FollowLeader in
			// trajectoryComputationIncludingMovingBlock). Every other train brakes now towards the end with the minimum margin.
			const double braking = extraSafetyMarginWithLeader(train, authority, leaderTrain, speed, 0.0);
			if (coupled && level == levelValue(SignallingLevel::VirtualCoupling) && authority.TrainInfo.Acceleration >= 0
				&& authority.TrainInfo.TrainSpeed > 0 && target.position - braking > S)
				target.position -= braking;
			else {
				target.speed = 0;
				target.insideMargin = true;
				if (growingMarginRule && level == levelValue(SignallingLevel::VirtualCoupling) && target.position - braking > S) {
					target.position -= braking;
					target.growingMargin = true;
					target.extraMarginApplied = braking;
					target.speedMarginFloor = coupled ? leaderSpeed : 0.0;
				}
				return target;
			}
		} else if ((dynamicMargin
					   || !(coupled && level == levelValue(SignallingLevel::VirtualCoupling) && authority.TrainInfo.Acceleration >= 0
						   && authority.TrainInfo.TrainSpeed > 0))
			&& train.leaderTailAhead(target.position, S)) {
			// The head has run past the end with the minimum margin, as when the braking curve came a step late or the point where
			// the train ahead would stop was put too far. No other target stops it there, and at level 4 the train would run on behind
			// the train ahead at its speed. Where the front that train reports on its route, less the margin and its length, shows
			// that its tail is still ahead of the head, this train brakes now towards that tail. A coupled train behind a leader that
			// runs and does not brake keeps following it.
			if (leaderTrain && leaderFrontOnRouteAt(train, *leaderTrain, leaderLoc, authority, raw) - train.run_->settings.endOfAuthorityMarginM - leaderTrain->train_length > S) {
				target.position += train.run_->settings.endOfAuthorityMarginM;
				target.speed = 0;
				target.insideMargin = true;
				return target;
			}
		}
	}

	// A behind or front end cannot become a forward leader through virtual projection.
	if (level == levelValue(SignallingLevel::VirtualCoupling) && isTrainEnd && sameDirection
		&& (authority.typePart != AuthorityTrainEnd::Tale || !(target.position > S))) {
		// The tail authority lags behind the leader by the report delay and the safety margin. A train that catches up with the
		// leader can pass it while the leader is still ahead, which its front authority shows. The leader then still sets the
		// target, as if its tail were at the head of this train, so that this train brakes to its speed and does not run through it.
		// The front authority lies the safety margin ahead of the head of that train, so the head is the position without the margin.
		const bool tail = authority.typePart == AuthorityTrainEnd::Tale && authority.TrainInfo.trainDescription != train.trainDescription;
		bool leaderAhead = tail && train.leaderTailAhead(target.position, S);
		if (tail && !leaderAhead) {
			for (const MovementAuthority& front : train.run_->etcsMa) {
				if (front.type != AuthorityKind::TrainEnd || front.typePart != AuthorityTrainEnd::Front || front.ReversedDirection != authority.ReversedDirection
					|| front.TrainInfo.trainDescription != authority.TrainInfo.trainDescription)
					continue;
				for (int index = 0; index < Blocks; ++index)
					if (BS[index].ID == front.BSID && train.authorityRoutePosition(front, BS[index]) - train.run_->settings.endOfAuthorityMarginM > S) {
						leaderAhead = true;
						break;
					}
				if (leaderAhead)
					break;
			}
		}
		if (!leaderAhead)
			return target;
		target.position = S;
	}

	if (authority.type == AuthorityKind::SignalFailure) { // NOLINT(bugprone-branch-clone): one case per kind of stop target
		// a failed signal or a held single-track section is a stop target at every signalling level
		target.speed = 0;
	} else if (level == levelValue(SignallingLevel::EtcsLevel3)) {
		// The front of a train is reported the margin ahead of its head, which can be ahead of this train although the other one is
		// behind it: the rear part of a split stands so close behind a front part shorter than the margin.
		if (isTrainEnd && sameDirection && authority.typePart == AuthorityTrainEnd::Front && target.position > S
			&& trainEndAt(train, authority, target.position) <= S)
			return target;
		target.speed = 0;

	} else if (level == levelValue(SignallingLevel::VirtualCoupling)) {
		string NextBlockID;
		if (section == train.run_->infra.routes[train.indexOfRoute].N_Block_Sections - 1) { // if the block is the last of the train route then the ID of the Next Block is None
			NextBlockID = kNoneId;
		} else {
			NextBlockID = BS[section + 1].ID;
		}
		if (authority.type == AuthorityKind::DivergingSwitchOccupied) {
			if ((authority.TrainInfo.NextSectionID != NextBlockID) || ((authority.TrainInfo.CurrentSectionID != BS[section].ID) && (authority.TrainInfo.NextSectionID == NextBlockID))) {
				target.speed = 0;
			}
		} else if (isTrainEnd) {
			// In case the MA is a Train End the Speed shall be 0 if the train ahead is going in the opposite direction
			if (!sameDirection) {
				target.speed = 0;

			}
			// Otherwise
			else {
				const int borderIndex = authority.typePart == AuthorityTrainEnd::Tale ? firstFixedBlockAfter(BS, Blocks, section) : -1;
				if ((authority.TrainInfo.NextSectionID == NextBlockID) || (isNoneId(authority.TrainInfo.NextSectionID)) || (train.IsTrainInFollowingMode && authority.TrainInfo.trainDescription == train.LeadingTrainInFollowingMode)) { // when the trains have the same next block section, the leading train is approaching the end of its route, or this train is coupled to it and keeps its gap until the routes split
					target.speed = authority.TrainInfo.TrainSpeed;																																										  // the speed is the one of the train ahead if the trains are following the same direction and ahve at least one more block section in common

					const double leaderSpeed = authority.TrainInfo.TrainSpeed;
					const double routeEnd = train.run_->infra.routes[train.indexOfRoute].x_of_end_node * 1000;
					// With a margin that grows with speed (time gap or relative braking), keeping the point where the leader would stop even
					// when V is not above leaderSpeed lets the follower ease smoothly onto that curve instead of dropping the target and
					// alternating between full traction and braking. With the relative braking margin the projection starts where the margin
					// at the leader's speed ends, so that the braking distance of this train from that speed, added below, and the braking
					// part of the margin leave the braking distance of the leader, also when this train is slower than the leader. A tail
					// that is not ahead of the head is projected as with the fixed margin.
					const bool growingMargin = train.run_->settings.safetyMargin.kind != SafetyMarginKind::Fixed
						&& authority.typePart == AuthorityTrainEnd::Tale && reported > S;
					const bool relativeBraking = growingMargin
						&& train.run_->settings.safetyMargin.kind == SafetyMarginKind::RelativeBraking;
					const double projectedFrom =
						relativeBraking ? reported - extraSafetyMarginWithLeader(train, authority, leaderTrain, leaderSpeed, 0.0) - speedPart : target.position;
					const double LeaderBrakingStart = leaderSpeed == 0.0 ? -1.0 : train.BrakDist_Block(leaderSpeed, 0, projectedFrom, BS, Blocks);
					// The inverse ends at X - kBrakingCurveEndMarginM; its holdback is not forward travel.
					double leaderTravel = (projectedFrom - kBrakingCurveEndMarginM) - LeaderBrakingStart;
					// The curve that ends at the end runs over the track behind the leader, but the leader brakes on the track ahead of
					// its head, on its own route. The run of the leader's full braking from its head there gives how far it really runs;
					// NaN when that run leaves its route.
					double leaderRun = std::numeric_limits<double>::quiet_NaN();
					if (leaderTrain && LeaderBrakingStart >= 0 && leaderSpeed > 0)
						leaderRun = leaderBrakingRunAt(train, leaderLoc, raw, reported, *leaderTrain, leaderSpeed, authority.TrainInfo.Acceleration, 0.0);
					// A leader that brakes harder than this train stops shorter than this train would from its speed. With the fixed margin
					// and the time gap the leader then stops where its own braking curve ends, which the relative braking margin already
					// takes into account. Without a braking distance of the leader it may stop at once.
					const bool weakerThanLeader = !relativeBraking && leaderTrain && leaderTrain->max_train_decelaration > train.max_train_decelaration;
					const bool leaderMayStopShorter = weakerThanLeader && LeaderBrakingStart >= 0 && leaderSpeed > 0;
					if (leaderMayStopShorter) {
						const double leaderStart = leaderTrain->BrakDist_Block(leaderSpeed, 0, projectedFrom, BS, Blocks);
						leaderTravel = std::min(leaderTravel, leaderStart < 0 ? 0.0 : (projectedFrom - kBrakingCurveEndMarginM) - leaderStart);
						if (!std::isnan(leaderRun))
							leaderTravel = std::min(leaderTravel, leaderRun);
					}
					double LeaderStandstill =
						LeaderBrakingStart < 0 || leaderSpeed == 0 ? target.position : std::min(projectedFrom + leaderTravel, routeEnd);
					// Where the track ahead of the leader rises more than the track behind it, as on an uphill stretch after a downhill
					// one, the leader stops shorter than the projection, by tens of metres on a steep gradient, also with equal brakes.
					// The point where it would stop is then the end of its run, with the minimum margin and the time gap or the delay.
					// On even track the two differ only by rounding, well within the 2 mm by which a braking curve ends short of its
					// target, so a difference that small is left alone.
					bool leaderStopsShorter = false;
					if (!std::isnan(leaderRun)) {
						const double leaderStopsAt = reported - speedPart + leaderRun;
						leaderStopsShorter = leaderStopsAt < LeaderStandstill - kBrakingCurveEndMarginM;
						if (leaderStopsShorter)
							LeaderStandstill = leaderStopsAt;
					}
					// A train that brakes weaker than its leader, whose leader stops shorter on the track ahead of it, or that runs with a
					// margin that grows with speed keeps its braking distance to the leader's stop point even when it is not faster than the leader:
					// otherwise it either runs into the leader when the leader brakes or drops the target as soon as braking pulls its
					// candidate speed below the leader's speed.
					const bool stopsEarlier = leaderMayStopShorter || leaderStopsShorter
						|| (growingMargin && LeaderBrakingStart >= 0 && leaderSpeed > 0);
					// Relative braking projects from the margin at vL to leave the leader's stopping distance, independent of vF. Without
					// a projection the target keeps the margin at the start speed that it subtracted above.
					if (relativeBraking && target.growingMargin && LeaderBrakingStart >= 0 && leaderSpeed > 0) {
						target.extraMarginApplied = extraSafetyMarginWithLeader(train, authority, leaderTrain, leaderSpeed,
							std::max(speed, target.speedMarginFloor));
						target.brakingMarginFloor = leaderSpeed;
					}
					if ((authority.TrainInfo.Acceleration < 0) || (V > target.speed)) {
						// The leader can brake at any moment and then stops where this train would stop from the speed of the leader. A train
						// that is faster than the leader, or behind a leader that brakes, keeps its braking distance to that point, so that it
						// can always stop behind the leader. Without a braking distance (-1) the end of authority stays where the leader
						// reported it. A train that is not coupled, or that lost its coupling, can couple to a leader that does not brake.
						target.canCouple = ((train.IsTrainInFollowingMode == 0) || (train.IsInUnintentionalDecoupling == 1)) && (authority.TrainInfo.Acceleration >= 0);
						target.distance = LeaderStandstill - target.position;
						target.position = LeaderStandstill;
						target.moved = true;
						target.speed = 0;
					} else if (stopsEarlier) {
						target.distance = LeaderStandstill - target.position;
						target.position = LeaderStandstill;
						target.moved = true;
						target.speed = 0;
					}
				} else { // or if the trains do not have the next block section in common the trains need to split apart and this train will separate from the previous by means of an absolute braking distance
					target.speed = 0;
				}
				// A leader that runs on into a block of a fixed-block level ahead occupies that block, so this train stops at its signal,
				// the start of the block, once it has to brake for it, and does not couple to the leader any more.
				const double border = borderIndex >= 0
					? fixedBlockBorderWithLeader(train, leaderTrain, borderIndex, BS, Blocks, S, V)
					: std::numeric_limits<double>::quiet_NaN();
				if (!std::isnan(border))
					stopAtFixedBlockBorder(target, border);
			}
		}
	}
	return target;
}
} // namespace

SafetyMarginTrain Train::safetyMarginState(int step, double deceleration) const {
	const auto at = static_cast<std::size_t>(step);
	return {instant_train_speed[at], deceleration, controlDelaySeconds, positionErrorOver(*this, step, instant_spatial_position[at])};
}

SafetyMarginParts Train::safetyMarginParts(const Train& leader, int step, int level, double minimumSpeed) const {
	const SafetyMarginRule& rule = run_->settings.safetyMargin;
	SafetyMarginParts parts;
	parts.constantM = run_->settings.endOfAuthorityMarginM;
	if (rule.kind != SafetyMarginKind::Dynamic || step < 1)
		return parts;
	const bool relativeBraking = countsOnLeaderBraking(*this, leader.trainDescription, level);
	SafetyMarginTrain own = safetyMarginState(step, max_train_decelaration);
	own.speedMs = std::max(own.speedMs, minimumSpeed);
	return rule.dynamicParts(parts.constantM, own,
		leader.safetyMarginState(knownLeaderStep(rule, leader, step - 1, relativeBraking), leader.emergencyDeceleration), relativeBraking);
}

void Train::recordTrainAhead(int step) {
	const MovementAuthority* const tail = std::exchange(tailAhead, nullptr);
	const Train* const leader = tail ? run_->trainNamed(tail->TrainInfo.trainDescription) : nullptr;
	if (!leader)
		return;
	const SafetyMarginRule& rule = run_->settings.safetyMargin;
	const SafetyMarginParts parts = safetyMarginParts(*leader, step, tailAheadLevel);
	SeparationSample sample;
	sample.step = step;
	sample.trainAhead = static_cast<std::int32_t>(leader - run_->trains.data());
	sample.signallingLevel = tailAheadLevel;
	sample.constantM = static_cast<float>(parts.constantM);
	sample.positionErrorM = static_cast<float>(parts.positionM);
	sample.communicationDelayM = static_cast<float>(parts.communicationM);
	sample.controlDelayM = static_cast<float>(parts.controlM);
	sample.brakingM = static_cast<float>(parts.emergencyM);
	if (rule.kind != SafetyMarginKind::Dynamic) {
		const double speed = instant_train_speed[static_cast<std::size_t>(step)];
		const bool coupled = IsTrainInFollowingMode && !IsInUnintentionalDecoupling && tail->TrainInfo.trainDescription == LeadingTrainInFollowingMode;
		sample.brakingM = static_cast<float>(extraSafetyMargin(*tail, speed, 0.0));
		sample.speedDependentM = static_cast<float>(rule.speedMarginM(coupled ? std::max(speed, tail->TrainInfo.TrainSpeed) : speed));
	}
	separationSamples.push_back(sample);
}

void Train::recordTrainAheadWhileHeld(int step) {
	if (!CanEnter || run_->etcsMa.empty())
		return;
	Route& route = run_->infra.routes[indexOfRoute];
	const double head = instant_spatial_position[static_cast<std::size_t>(step)];
	const int section = sectionOnRoute(*this, step, head);
	const MovementAuthority received = Last_Received_MA, coupling = Predicted_MA_To_CoupleAt;
	Node closest;
	double closestSpeed = -1;
	bool insideMargin = false;
	Section* const sections = route.sequence_of_block_sections.data();
	closestEndOfAuthority(head, 0, 0, sections, route.N_Block_Sections, section, lastSectionAhead(head, 0, sections, route.N_Block_Sections, section),
		closest, closestSpeed, insideMargin);
	Last_Received_MA = received;
	Predicted_MA_To_CoupleAt = coupling;
	recordTrainAhead(step);
}

double Train::dynamicMarginEnd(const Train& leader, double reported) const {
	const int step = run_->etcsMaStep;
	if (step < 1)
		return std::numeric_limits<double>::quiet_NaN();
	const auto at = static_cast<std::size_t>(step);
	const auto known = static_cast<std::size_t>(knownLeaderStep(run_->settings.safetyMargin, leader, step - 1, true));
	const SafetyMarginParts parts = safetyMarginParts(leader, step, levelValue(SignallingLevel::VirtualCoupling), leader.instant_train_speed[known]);
	const double runSince = leader.instant_spatial_position[at] - leader.instant_spatial_position[known];
	// The tail authority already lies the minimum margin behind the tail.
	const double end = reported - runSince - (parts.totalM() - parts.constantM);
	const double errors = std::max(coupledPositionErrorM, positionErrorsAtNextSignals(leader, step));
	return std::clamp(instant_spatial_position[at], end - std::max(0.0, errors - parts.positionM), end);
}

double Train::positionErrorsAtNextSignals(const Train& leader, int step) const {
	return positionErrorAtNextSignal(*this, step) + positionErrorAtNextSignal(leader, step);
}

double Train::unsnappedTail(const MovementAuthority& tail, double reported) const {
	const Train* const leader = trainNamedIn(*run_, tail.TrainInfo.trainDescription);
	LeaderTailLocation loc = resolveLeaderTailLocation(*this, leader, tail);
	return unsnappedTailAt(*this, leader, loc, tail, reported);
}

double Train::leaderFrontOnRoute(const MovementAuthority& tail, double reported, const Train& leader) const {
	LeaderTailLocation loc = resolveLeaderTailLocation(*this, &leader, tail);
	return leaderFrontOnRouteAt(*this, leader, loc, tail, reported);
}

double Train::leaderBrakingRun(const MovementAuthority& tail, double raw, double reported, Train& leader, double speed) const {
	const LeaderTailLocation loc = resolveLeaderTailLocation(*this, &leader, tail);
	return leaderBrakingRunAt(*this, loc, raw, reported, leader, speed, tail.TrainInfo.Acceleration, 0.0);
}

Train::AuthorityTarget Train::authorityTarget(const MovementAuthority& authority, Section* BS, int Blocks, int section, double S, double V, double speed) {
	return authorityTargetFor(*this, authority, BS, Blocks, section, S, V, speed);
}

double Train::marginSafeSpeedLimit(double head, double speed, double candidateSpeed, Section* BS, int Blocks, double coasting) {
	const SafetyMarginRule& rule = run_->settings.safetyMargin;
	const bool dynamicMargin = rule.kind == SafetyMarginKind::Dynamic;
	if (rule.kind == SafetyMarginKind::Fixed || run_->etcsMa.empty() || (candidateSpeed <= speed && !dynamicMargin) || Blocks <= 0)
		return candidateSpeed;
	int blockPos = 0;
	for (int h = 0; h < Blocks; ++h) {
		if (head < BS[h].end_node.X * 1000 && head >= BS[h].start_node.X * 1000) {
			blockPos = h;
			break;
		}
	}
	const int last = lastSectionAhead(head, std::max(speed, candidateSpeed), BS, Blocks, blockPos);
	const auto counts = [dynamicMargin](const Section& section) {
		return dynamicMargin ? isMovingBlockLevel(section.SignallingLevel) : section.SignallingLevel == levelValue(SignallingLevel::VirtualCoupling);
	};
	if (std::none_of(BS + blockPos, BS + last + 1, counts))
		return candidateSpeed;
	const bool reversed = run_->infra.routes[indexOfRoute].reversed_direction;
	double limit = candidateSpeed;
	for (const MovementAuthority& authority : run_->etcsMa) {
		if (authority.type != AuthorityKind::TrainEnd || authority.typePart != AuthorityTrainEnd::Tale
			|| authority.ReversedDirection != reversed || authority.TrainInfo.trainDescription == trainDescription
			|| !obeysAuthority(authority) || joinsBehind(authority))
			continue;
		if (!dynamicMargin && !mayCouple(run_->settings.virtualCouplingServices, serviceId, authority.TrainInfo.trainDescription))
			continue;
		int section = -1;
		for (int index = blockPos; index <= last; ++index)
			if (BS[index].ID == authority.BSID && counts(BS[index]) && !liesBesideWay(*this, authority, BS, index)) {
				section = index;
				break;
			}
		if (section < 0)
			continue;
		const Train* const leaderTrain = run_->trainNamed(authority.TrainInfo.trainDescription);
		LeaderTailLocation leaderLoc = resolveLeaderTailLocation(*this, leaderTrain, authority);
		const double raw = authorityRoutePosition(authority, BS[section]);
		const double reported = unsnappedTailAt(*this, leaderTrain, leaderLoc, authority, raw);
		if (dynamicMargin) {
			// The margin holds at the end of this step, at the speed that the train then has. Its position error counts at the head.
			if (!leaderTailAhead(reported, head))
				continue;
			const KnownLeader known = knownLeader(*this, authority, leaderTrain, reported,
				countsOnLeaderBraking(*this, authority.TrainInfo.trainDescription, BS[section].SignallingLevel));
			const double room = standingRoomM(rule, known, BS, blockPos, head);
			const double growth = rule.odometerErrorShare * std::max(0.0, BS[blockPos].end_node.X * 1000 - head) + known.errorGrowthM;
			const SafetyMarginTrain own{speed, max_train_decelaration, controlDelaySeconds, 0.0};
			limit = std::min(limit, dynamicSpeedLimit(rule, own, known, room, growth, coasting));
			continue;
		}
		const double available = reported - head;
		if (available <= 0.0)
			continue;
		const double extraAtStart = extraSafetyMarginWithLeader(*this, authority, leaderTrain, speed, speed);
		if (available <= extraAtStart)
			continue;
		const double extraAtLimit = extraSafetyMarginWithLeader(*this, authority, leaderTrain, limit, limit);
		if (available - extraAtLimit > kBrakingCurveEndMarginM)
			continue;
		const double leaderDeceleration = leaderTrain ? leaderTrain->max_train_decelaration : max_train_decelaration;
		const double budget = std::max(extraAtStart, available - kBrakingCurveEndMarginM);
		double safe = std::clamp(rule.maxFollowerSpeedMs(budget, max_train_decelaration, authority.TrainInfo.TrainSpeed, leaderDeceleration), speed, limit);
		while (safe > speed && extraSafetyMarginWithLeader(*this, authority, leaderTrain, safe, safe) >= available)
			safe = std::nextafter(safe, 0.0);
		limit = std::min(limit, std::max(speed, safe));
		if (limit <= speed)
			break;
	}
	return limit;
}

void Train::closestEndOfAuthority(double S, double V, double speed, Section* BS, int Blocks, int first, int last, Node& closest, double& closestSpeed,
	bool& insideMargin) {
	growingMarginTarget = false;
	targetExtraMarginApplied = 0.0;
	targetSpeedMarginFloor = 0.0;
	targetBrakingMarginFloor = 0.0;
	tailAhead = nullptr;
	fixedAuthorityEnd = 0.0;
	if (first > last || run_->etcsMa.empty())
		return;
	const int span = last - first + 1;
	std::vector<std::string_view> ids(static_cast<std::size_t>(span));
	std::vector<char> active(static_cast<std::size_t>(span), 0);
	for (int offset = 0; offset < span; ++offset) {
		const Section& sec = BS[first + offset];
		ids[static_cast<std::size_t>(offset)] = sec.ID.str();
		active[static_cast<std::size_t>(offset)] = isMovingBlockLevel(sec.SignallingLevel) ? 1 : 0;
	}
	struct AuthorityMatch {
		int section = 0;
		const MovementAuthority* authority = nullptr;
	};
	std::vector<AuthorityMatch> matches;
	// Scan run_->etcsMa once across [first..last]: a SignalFailure EoA activates its section at every signalling level.
	for (const MovementAuthority& authority : run_->etcsMa) {
		if (!obeysAuthority(authority))
			continue;
		// The copy of an end is left out where the end itself counts: it is read there, with the section that the train runs to next.
		if (authority.passedOn) {
			const auto own = std::find(ids.begin(), ids.end(), std::string_view(authority.TrainInfo.CurrentSectionID));
			if (own != ids.end() && !liesBesideWay(*this, authority, BS, first + static_cast<int>(own - ids.begin())))
				continue;
		}
		const std::string_view bsid = authority.BSID;
		for (int offset = 0; offset < span; ++offset) {
			if (ids[static_cast<std::size_t>(offset)] != bsid || liesBesideWay(*this, authority, BS, first + offset))
				continue;
			if (authority.type == AuthorityKind::SignalFailure)
				active[static_cast<std::size_t>(offset)] = 1;
			if (authority.TrainInfo.trainDescription != trainDescription && !joinsBehind(authority) && !goesBefore(authority))
				matches.push_back({first + offset, &authority});
		}
	}
	// Visit the matches section by section, in list order within a section.
	std::stable_sort(matches.begin(), matches.end(), [](const AuthorityMatch& a, const AuthorityMatch& b) { return a.section < b.section; });
	double ClosestPointToBrakeForETCS = 9999999999; // This is the value of the closese Point to Brake For ETCS
	const bool reversed = run_->infra.routes[indexOfRoute].reversed_direction;
	double nearestRear = std::numeric_limits<double>::infinity();
	for (const AuthorityMatch& match : matches) {
		if (active[static_cast<std::size_t>(match.section - first)] == 0)
			continue;
		const MovementAuthority& authority = *match.authority;
		const AuthorityTarget target = authorityTarget(authority, BS, Blocks, match.section, S, V, speed);
		if (authority.type == AuthorityKind::TrainEnd && authority.typePart == AuthorityTrainEnd::Tale && authority.ReversedDirection == reversed
			&& isMovingBlockLevel(BS[match.section].SignallingLevel)) {
			const bool leads = IsTrainInFollowingMode && authority.TrainInfo.trainDescription == LeadingTrainInFollowingMode;
			const double reported = authorityRoutePosition(authority, BS[match.section]);
			const double rear = trainEndAt(*this, authority, reported);
			// A tail that sets no target speed, or that lies behind the head, is no end of authority of this train. The tail of its
			// leader always is one: a coupled train can run inside a margin that grew with speed.
			if (rear < nearestRear && (leads || (target.speed > -1 && target.position >= S))) {
				nearestRear = rear;
				tailAhead = &authority;
				tailAheadLevel = BS[match.section].SignallingLevel;
				tailAheadEnd = reported;
			}
		}
		if (authority.type != AuthorityKind::TrainEnd && target.speed == 0 && target.position > S
			&& (fixedAuthorityEnd == 0 || target.position < fixedAuthorityEnd))
			fixedAuthorityEnd = target.position;
		if (target.speed > -1) { // if we have a valid MA and the SpeedForEoa is therefore different from -1
			// let us compute the approximate abscissa to Brake at for EoA
			// A train inside the safety margin of the train ahead has to brake now, or earlier if its braking curve says so.
			const double standard = target.position - (pow(V, 2) - pow(target.speed, 2)) / (2 * this->max_train_decelaration);
			const double AbscissaToBrakeAtForEoA = target.insideMargin ? std::min(S, standard) : standard;

			if ((target.position > S) && (AbscissaToBrakeAtForEoA < ClosestPointToBrakeForETCS)) {
				ClosestPointToBrakeForETCS = AbscissaToBrakeAtForEoA; // if the AbscissaToBrakeAtForEoA is lower then ClosestPointToBrakeForETCS then this one becomes the ClosestPointToBrakeAt
				closestSpeed = target.speed;						  // The TargetSpeed for MA becomes the Speed ForEoA
				closest = Node();
				closest.X = target.position;
				closest.isSignalled = true; // putting isSignalled to true, gives a way to the Braking point to be recognised as an End of Authority
				insideMargin = target.insideMargin;
				growingMarginTarget = target.growingMargin && target.speed == 0;
				targetExtraMarginApplied = growingMarginTarget ? target.extraMarginApplied : 0.0;
				targetSpeedMarginFloor = growingMarginTarget ? target.speedMarginFloor : 0.0;
				targetBrakingMarginFloor = growingMarginTarget ? target.brakingMarginFloor : 0.0;
				targetLeader = target.leader;

				// if the train can link with a train ahead; a train couples only while its own head is at level 4
				closest.virtualCouplingNode = target.canCouple && BS[first].SignallingLevel == levelValue(SignallingLevel::VirtualCoupling);
				// Assigning the last received MA
				this->Last_Received_MA = authority;
				Last_Received_MA.RelativePosEoA = target.position; // Setting the Relative position of the EoA on the route of the train
				// In case the distance of ETCSBrakingPoint was modified then we need to subtract the Predicted Distance from it
				if (target.moved) {
					Last_Received_MA.RelativePosEoA = target.position - target.distance;
				}
				if (closest.virtualCouplingNode == 1) { // In case the train is not in following mode and can couple at a train ahead
					// Assigning the Predicted MA to link at
					this->Predicted_MA_To_CoupleAt = authority;
					// The coupling window is measured to the reported authority, not to the point moved ahead of it.
					Predicted_MA_To_CoupleAt.RelativePosEoA =
						std::isnan(target.couplingPosition) ? Last_Received_MA.RelativePosEoA : target.couplingPosition;
				}
			}
		}
	}
}

double Train::arcEndTargetSpeed(const Section* BS, int Blocks, int section, int arc, int step) const {
	const Arc& current = BS[section].arcs_in_signalling_block_section[arc];
	const bool lastOfSection = arc + 1 >= BS[section].total_arcs;
	const int nextSection = lastOfSection && section + 1 < Blocks ? section + 1 : section;
	const Arc& next = !lastOfSection ? BS[section].arcs_in_signalling_block_section[arc + 1]
		: nextSection != section	 ? BS[nextSection].arcs_in_signalling_block_section[0]
									 : current;
	double target = servicePerformancePercent == 100.0 ? current.speedInBraking : std::min(current.speedInBraking, trackSpeedLimit(next));
	// On its join approach the train passes a zero aspect toward its partner at the approach speed, or at the lower limit of the
	// track beyond.
	if (target == 0 && inJoinApproach(current.endNode.X * 1000))
		target = trackSpeedLimit(next) > 0 ? std::min(kJoinApproachSpeedMs, trackSpeedLimit(next)) : kJoinApproachSpeedMs;
	if (run_ && indexOfRoute >= 0 && static_cast<std::size_t>(indexOfRoute) < run_->infra.routes.size())
		for (const RouteSpeedRestriction& restriction : run_->infra.routes[static_cast<std::size_t>(indexOfRoute)].speedRestrictions)
			if (restriction.section == nextSection && restriction.activeAt(step))
				target = std::min(target, restriction.speedMs);
	return target;
}

int Train::lastSectionAhead(double head, double speed, Section* BS, int Blocks, int section, double* braking) {
	const SafetyMarginRule& rule = run_->settings.safetyMargin;
	const bool dynamicMargin = rule.kind == SafetyMarginKind::Dynamic;
	// The section on which a train ahead reports its end can begin the whole margin after the place where this train has to stop.
	const double reach = head + speed * timestep + run_->settings.endOfAuthorityMarginM
		+ (dynamicMargin ? (rule.communicationDelaySeconds + controlDelaySeconds) * speed : rule.speedMarginM(speed));
	const int usual = std::min(Blocks - 1, section + kBrakingLookaheadSections);
	double lowestGradient = 0.0, least = 0.0, errors = 0.0;
	int last = section;
	for (;; ++last) {
		for (int p = 0; p < BS[last].total_arcs; ++p)
			lowestGradient = std::min(lowestGradient, BS[last].arcs_in_signalling_block_section[p].gradient);
		if (dynamicMargin)
			errors = std::max(errors, 2 * rule.positionErrorM((BS[last].end_node.X - BS[last].start_node.X) * 1000));
		if (last < usual)
			continue;
		// Full braking slows the train the least at a stand on the steepest fall. The margins count with the brakes alone.
		least = max_train_decelaration + std::min(0.0, total_train_resistances(0, lowestGradient, 0) / (total_train_mass * massFactor));
		if (last == Blocks - 1 || (least > 0 && reach + errors + safetyBrakingDistanceM(speed, least) <= BS[last].end_node.X * 1000))
			break;
	}
	if (braking != nullptr)
		*braking = least;
	return last;
}

int Train::sectionUnder(double head, const Section* BS, int N) const {
	const auto holds = [&](int h) { return head < BS[h].end_node.X * 1000 && head >= BS[h].start_node.X * 1000; };
	if (run_ && indexOfRoute >= 0 && static_cast<std::size_t>(indexOfRoute) < run_->infra.routes.size()) {
		const Route& route = run_->infra.routes[static_cast<std::size_t>(indexOfRoute)];
		if (route.sectionsInOrder && route.sequence_of_block_sections.data() == BS && route.N_Block_Sections == N)
			for (int h = sectionHint; h < std::min(N, sectionHint + 2); ++h)
				if (holds(h))
					return sectionHint = h;
	}
	for (int h = 0; h < N; ++h)
		if (holds(h))
			return sectionHint = h;
	return -1;
}

double Train::europeanVitalComputerWithListsImproved(double S, double V, int PreviousInstant, Section* BS, int Blocks, bool& continueCached) {
	continueCached = false;
	IsTrainCoupling = false;
	int ArcPos = 0;
	int BlockPos = 0;
	double MinBX = 99999999999; // Number of Braking points in the Block Section occupied by the train, Index of the Arc of the signalling_block_sections occupied by the train, Index of the signalling_block_sections occupied by the train, Matrix of all Brak Distance of the Braking point of the Block Section occupied by the train, Minimum Braking Abscissa, Braking Abscissa of the block section arcs which follows the signalling_block_sections occupied by the train
	Node ClosestETCSBrakingPoint;
	ClosestETCSBrakingPoint.X = 9999999999; // This is the closest ETCS braking point. In this case the closestpoint is not the MA having teh closest abscissa to the current position of the train but it is the MA which requirest the train to brake the earliest to be met
	double TargetSpeedForMA = -1;			// This is the Speed the train needs to target to meet the most restrictive MA

	// The braking points: end nodes of the arcs of the route and the closest end of authority. The list points to them
	// instead of copying them; stop marks a stop of this train, and arcSpeed is the speed this train has to reach at the
	// node, which the nodes of a route cannot hold because the trains of a route share them.
	struct BrakingPoint {
		const Node* node;
		bool stop;
		double arcSpeed;
	};
	std::vector<BrakingPoint> BrakingPoints;

	BlockPos = std::max(0, sectionUnder(S, BS, Blocks));
	for (int j = 0; j < BS[BlockPos].total_arcs; j++) {
		if ((S < BS[BlockPos].arcs_in_signalling_block_section[j].endNode.X * 1000) && (S >= BS[BlockPos].arcs_in_signalling_block_section[j].startNode.X * 1000)) {
			ArcPos = j;
			break;
		}
	}

	// A stop of this train that is not behind it is a target of speed 0. Only the braking point gets the 0, because the
	// trains of a route share its sections.
	const auto targetStop = [&](int section, int arc) {
		if (BrakingPoints.back().node->X * 1000 >= S && isStopArc(section, arc))
			BrakingPoints.back().stop = true;
	};

	// Putting in the list of braking points the nodes of the Arc where the train currently is
	for (int p = ArcPos; p < BS[BlockPos].total_arcs; p++) {
		// The target speed at the end of the current Arc is the one of its final Node
		BrakingPoints.push_back({&BS[BlockPos].arcs_in_signalling_block_section[p].endNode, false, arcEndTargetSpeed(BS, Blocks, BlockPos, p, PreviousInstant + 1)});
		targetStop(BlockPos, p);
	}

	// Calculating the total number of breaking points to find the minimum breaking distance (all the arcs of the block section which follows the occupied one are also considered)
	const int Cons_Block = lastSectionAhead(S, V, BS, Blocks, BlockPos, &leastBraking) - BlockPos;

	// Putting in list of Braking Points all the nodes belonging to the other block sections
	for (int z = 0; z < Cons_Block; z++) {
		for (int p = 0; p < BS[z + BlockPos + 1].total_arcs; p++) {
			BrakingPoints.push_back({&BS[z + BlockPos + 1].arcs_in_signalling_block_section[p].endNode, false,
				arcEndTargetSpeed(BS, Blocks, z + BlockPos + 1, p, PreviousInstant + 1)});
			targetStop(z + BlockPos + 1, p);
		}
	}

	// The short call of the train (shortCallStop) is a stop before the node of the stop, until the train has left it.
	std::optional<Node> shortCallNode;
	if (shortCallStop >= 0 && StationDepartures[shortCallStop] < 0 && stopRouteMetres(shortCallStop) >= S) {
		shortCallNode.emplace();
		shortCallNode->X = stopRouteMetres(shortCallStop) / 1000;
		BrakingPoints.push_back({&*shortCallNode, true, 0.0});
	}

	// On its join approach the train runs at no more than the approach speed from joinCapFromMetres.
	std::optional<Node> joinCapNode;
	if (joinPartner >= 0 && joinApproachClear && joinCapFromMetres >= S) {
		joinCapNode.emplace();
		joinCapNode->X = joinCapFromMetres / 1000;
		BrakingPoints.push_back({&*joinCapNode, false, kJoinApproachSpeedMs});
	}

	// Identification of the closest EoA where the train needs to brake at (i.e. the EoA for which the train needs to brake the earliest to meet it)
	// The speed at the start of the step sets the safety margin; a train without a trajectory yet has only V.
	const double startSpeed = PreviousInstant >= 0 && static_cast<std::size_t>(PreviousInstant) < instant_train_speed.size() ? instant_train_speed[PreviousInstant] : V;
	bool insideMargin = false;
	closestEndOfAuthority(S, V, startSpeed, BS, Blocks, BlockPos, BlockPos + Cons_Block, ClosestETCSBrakingPoint, TargetSpeedForMA, insideMargin);
	// if there is a Closest ETCS Braking point that has been assigned, then add it to the list of braking points
	if (ClosestETCSBrakingPoint.X != 9999999999) {
		BrakingPoints.push_back({&ClosestETCSBrakingPoint, false, ClosestETCSBrakingPoint.arcSpeedLimit});
	}

	// Resolve each collected target once, before deciding whether the incumbent is still live.
	struct Target {
		const Node* node;
		double position, speed;
	};
	std::vector<Target> targets;
	int incumbent = -1;
	for (const BrakingPoint& point : BrakingPoints) {
		const Node& node = *point.node;
		const double position = node.isSignalled ? node.X : node.X * 1000;
		const double speed = node.isSignalled ? TargetSpeedForMA
			: point.stop					  ? 0
											  : point.arcSpeed;
		targets.push_back({&node, position, speed});
		if (position > S && position == previousXob && speed == previousVob)
			incumbent = static_cast<int>(targets.size()) - 1;
	}
	const Arc& arc = BS[BlockPos].arcs_in_signalling_block_section[ArcPos];
	const int successor = incumbent < 0 ? -1 : cachedBrakingSuccessor(PreviousInstant, arc, targets[incumbent].position, targets[incumbent].speed);
	const double proposedSpeed = successor < 0 ? V : Vbrak[successor];
	const double proposedHead = successor < 0 ? S : Sbrak[successor];
	int selected = -1;
	ownStop = 0.0;
	ownStopIsAuthority = false;
	lowerLimits.clear();
	// A signal that turns red too close ahead cannot be held, and must not hide the stop after it.
	const auto holdOwnStop = [&](const Target& target) {
		if (target.speed != 0 || (ownStop != 0 && target.position >= ownStop) || overrunsStop(target.position, S, startSpeed))
			return;
		ownStop = target.position;
		ownStopIsAuthority = target.node == &ClosestETCSBrakingPoint;
	};
	for (int index = 0; index < static_cast<int>(targets.size()); ++index) {
		const Target& target = targets[index];
		if (target.position <= S)
			continue;
		if (target.speed > 0 && !target.node->isSignalled
			&& (lowerLimits.empty() || target.speed < lowerLimits.back().speed || target.position < lowerLimits.back().position))
			lowerLimits.push_back({target.position, target.speed});
		if (target.speed > 0 && proposedSpeed <= target.speed)
			continue;
		if (target.node != &ClosestETCSBrakingPoint)
			holdOwnStop(target);
		// A retained stop cannot cross a target beyond its zero-speed endpoint.
		if (successor >= 0 && targets[incumbent].speed == 0 && Vbrak[BrakStep] == 0
			&& Sbrak[BrakStep] < target.position)
			continue;
		if (successor >= 0 && index == incumbent)
			continue;
		const bool stopWithinStep = target.node->isSignalled && target.speed == 0 && S + V * timestep >= target.position;
		// Without a cached plan only a point below MinBX is used, so the search stops at MinBX.
		double point = BrakDist_Block(proposedSpeed, target.speed, target.position, BS, Blocks,
			successor < 0 && !stopWithinStep ? MinBX : std::numeric_limits<double>::infinity());
		if (successor >= 0) {
			if (target.speed == 0) {
				double end;
				const double anchor = target.position - kBrakingCurveEndMarginM;
				const double roundoff = 8 * std::numeric_limits<double>::epsilon() * std::max(1.0, std::fabs(anchor));
				if (predictBraking(proposedHead, proposedSpeed, 0, BS, Blocks, end) && end <= anchor + roundoff)
					continue;
			} else if (std::isfinite(point) && point != -1 && proposedHead < point)
				continue;
			// A missing prediction cannot establish that the proposed successor is safe.
			if (!std::isfinite(point) || point == -1)
				point = S;
		} else if (stopWithinStep && (point == -1 || point > S))
			point = S;
		// The end of authority of a train ahead whose safety margin this train is inside: braking starts now at the latest.
		if (insideMargin && target.node == &ClosestETCSBrakingPoint && (point == -1 || point > S))
			point = S;
		// Under moving block there is no red aspect at a platform coinciding with a section boundary, so an end of
		// authority at the same braking point wins the tie against a stop or arc target with no lower speed, and holds a
		// train that stands there once its stop ends.
		if (point != -1
			&& (point < MinBX
				|| (point == MinBX && selected >= 0 && isMovingBlockLevel(BS[BlockPos].SignallingLevel)
					&& target.node->isSignalled && !targets[selected].node->isSignalled
					&& target.speed <= targets[selected].speed))) {
			MinBX = point;
			selected = index;
		}
	}
	// An incompatible successor must be interrupted now, before any nominal acceleration.
	if (successor >= 0 && selected >= 0)
		MinBX = std::min(MinBX, S);
	if (successor >= 0 && selected < 0) {
		selected = incumbent;
		continueCached = true;
		MinBX = BrakDist_Block(V, targets[incumbent].speed, targets[incumbent].position, BS, Blocks);
		if (MinBX == -1)
			MinBX = S;
	}
	if (selected >= 0) {
		const Target& target = targets[selected];
		Xobmin = target.position;
		Vobmin = target.speed;
		BrakingForEoA = target.node->isSignalled;
		IsTrainCoupling = target.node->virtualCouplingNode;
	}
	const bool brakesForAuthority = selected >= 0 && targets[selected].node == &ClosestETCSBrakingPoint;
	stopsForTrainAhead = brakesForAuthority && targets[selected].speed == 0 && Last_Received_MA.type == AuthorityKind::TrainEnd;
	// The train also keeps an end that another target hides: the end behind a train ahead just after a lower limit, where it lies for a
	// train that stands, and a failed signal, held track or occupied switch before that end. With a margin that grows with speed the
	// end behind the train ahead can seem the nearer of the two at the present speed.
	if (selected >= 0 && !brakesForAuthority && ClosestETCSBrakingPoint.X != 9999999999)
		holdOwnStop({&ClosestETCSBrakingPoint, targets.back().position - planMarginShift(0.0), targets.back().speed});
	if (fixedAuthorityEnd > 0)
		holdOwnStop({ClosestETCSBrakingPoint.X == fixedAuthorityEnd ? &ClosestETCSBrakingPoint : nullptr, fixedAuthorityEnd, 0.0});
	// A switch can be locked when the train can no longer stop before it. The train still keeps the end behind a train ahead beyond it.
	if (tailAhead && Last_Received_MA.type != AuthorityKind::TrainEnd)
		holdOwnStop({nullptr, unsnappedTail(*tailAhead, tailAheadEnd), 0.0});
	if (!stopsForTrainAhead) {
		growingMarginTarget = false;
		targetExtraMarginApplied = 0.0;
		targetSpeedMarginFloor = 0.0;
		targetBrakingMarginFloor = 0.0;
	}
	return MinBX;
}

bool Train::DrawBrakingCurve(double V1, double V2, double X0, Section* BS, int Blocks) {
	std::vector<double> positions{X0 - kBrakingCurveEndMarginM}, speeds{V2};
	BrakStep = -1;
	if (V1 <= V2)
		return false;
	BackwardBrakingArcCursor cursor;
	for (int step = 1; step < 2000; ++step) {
		double head, speed;
		if (!inverseBrakingStep(positions.back(), speeds.back(), BS, Blocks, head, speed, &cursor))
			return false;
		positions.push_back(head);
		speeds.push_back(speed);
		if (speed >= V1) {
			BrakStep = step;
			std::reverse_copy(positions.begin(), positions.end(), Sbrak.begin());
			std::reverse_copy(speeds.begin(), speeds.end(), Vbrak.begin());
			return true;
		}
	}
	return false;
}

double Train::planMarginShift(double firstSpeed) const {
	if (!growingMarginTarget)
		return 0.0;
	const SafetyMarginRule& rule = run_->settings.safetyMargin;
	if (rule.kind == SafetyMarginKind::Dynamic) {
		const SafetyMarginTrain follower{firstSpeed, max_train_decelaration, controlDelaySeconds, 0.0};
		return rule.dynamicParts(0.0, follower, targetLeader.train, targetLeader.relativeBraking).delaysM() / (1.0 + rule.odometerErrorShare)
			- targetExtraMarginApplied;
	}
	return extraSafetyMargin(Last_Received_MA, std::max(firstSpeed, targetBrakingMarginFloor),
			   std::max(firstSpeed, targetSpeedMarginFloor))
		- targetExtraMarginApplied;
}

bool Train::planBraking(double head, double speed, const Arc& arc, Section* sections, int count) {
	const double mass = total_train_mass * massFactor;
	const double resistance = total_train_resistances(speed, arc.gradient, arc.curvature);
	double low = brakingCurveSpeed(speed, arc);
	double high = std::max(0.0, speed + (tractiveEffort(speed) - resistance) / mass * timestep);
	const double anchor = Xobmin - kBrakingCurveEndMarginM;
	const double roundoff = 8 * std::numeric_limits<double>::epsilon() * std::max(1.0, std::fabs(anchor));
	const auto effectiveEnd = [&](double firstSpeed, double predictedEnd) {
		return predictedEnd + planMarginShift(firstSpeed);
	};
	// Next to a change of gradient no first speed may end the plan at the anchor. The stop target of the dynamic margin moves on with
	// the train ahead, so a plan that ends short of it does for this step, where full braking would cost speed and energy.
	const bool mayEndShort = growingMarginTarget && run_->settings.safetyMargin.kind == SafetyMarginKind::Dynamic;
	double end;
	if (!std::isfinite(low) || !std::isfinite(high) || high < low
		|| !predictBraking(head + low * timestep, low, Vobmin, sections, count, end) || effectiveEnd(low, end) > anchor + roundoff)
		return false;
	if (std::fabs(effectiveEnd(low, end) - anchor) > roundoff) {
		const bool completeUpper = predictBraking(head + high * timestep, high, Vobmin, sections, count, end);
		const double upperEnd = effectiveEnd(high, end);
		if (mayEndShort && completeUpper && upperEnd < anchor)
			low = high;
		else if ((!completeUpper && !(upperEnd > anchor)) || upperEnd < anchor)
			return false;
		for (int iteration = 0; iteration < 64; ++iteration) {
			const double middle = low + (high - low) / 2;
			if (middle == low || middle == high)
				break;
			if (!predictBraking(head + middle * timestep, middle, Vobmin, sections, count, end)
				&& !(effectiveEnd(middle, end) > anchor))
				return false;
			if (effectiveEnd(middle, end) <= anchor)
				low = middle;
			else
				high = middle;
		}
	}
	std::vector<double> positions{head}, speeds{speed};
	if (!predictBraking(head + low * timestep, low, Vobmin, sections, count, end, &positions, &speeds))
		return false;
	// Roundoff only. A gap caused by an arc discontinuity is not a feasible stop.
	if (Vobmin == 0 && std::fabs(effectiveEnd(low, end) - anchor) > roundoff && !(mayEndShort && effectiveEnd(low, end) < anchor))
		return false;
	if (positions.size() > Sbrak.size())
		return false;
	std::copy(positions.begin(), positions.end(), Sbrak.begin());
	std::copy(speeds.begin(), speeds.end(), Vbrak.begin());
	BrakStep = static_cast<int>(positions.size()) - 1;
	return true;
}

bool Train::overrunsTrainAhead(double head, double speed) {
	if (!stopsForTrainAhead)
		return false;
	Route& route = run_->infra.routes[indexOfRoute];
	double end = 0;
	return predictBraking(head, speed, 0, route.sequence_of_block_sections.data(), route.N_Block_Sections, end)
		&& end + planMarginShift(speed) > Xobmin - kBrakingCurveEndMarginM;
}

bool Train::overrunsStop(double stopAt, double head, double speed) {
	// Full braking ends no further on than braking with its least deceleration. That settles most steps without the prediction.
	if (leastBraking > 0 && !isPastStopHoldback(head + speed * speed / (2 * leastBraking), stopAt))
		return false;
	Route& route = run_->infra.routes[indexOfRoute];
	// A run that leaves the route or does not come to a stand ends at its last head.
	double end = 0;
	predictBraking(head, speed, 0, route.sequence_of_block_sections.data(), route.N_Block_Sections, end);
	return isPastStopHoldback(end, stopAt);
}

bool Train::passesTooFast(const LowerLimit& limit, double head, double speed) {
	// Where full braking slows the train down on every arc ahead, it reaches the limit no further on than braking with its least
	// deceleration. That settles most steps. On a fall that is too steep for the brakes the train can still speed up to the limit.
	const bool slowsDown = leastBraking > 0;
	if (slowsDown && (speed <= limit.speed || head + (speed * speed - limit.speed * limit.speed) / (2 * leastBraking) < limit.position))
		return false;
	Route& route = run_->infra.routes[indexOfRoute];
	BrakingArcCursor cursor;
	while (speed > (slowsDown ? limit.speed : 0.0) && head < limit.position) {
		const Arc* const arc = cursor.find(head, route.sequence_of_block_sections.data(), route.N_Block_Sections);
		if (!arc)
			return false;
		speed = brakingCurveSpeed(speed, *arc);
		head += speed * timestep;
	}
	return speed > limit.speed + kSpeedRoundoffMs;
}

bool Train::givesUpLimit(int time_seconds, double head, double speed) {
	return std::any_of(lowerLimits.begin(), lowerLimits.end(), [&](const LowerLimit& limit) {
		return passesTooFast(limit, head, speed)
			&& !passesTooFast(limit, instant_spatial_position[time_seconds - 1], instant_train_speed[time_seconds - 1]);
	});
}

void Train::brakingStep(int time_seconds, const Arc& As, Section* BS, int Blocks, double V_lim) {
	const double head = instant_spatial_position[time_seconds - 1];
	const double speed = instant_train_speed[time_seconds - 1];
	const bool changedTarget = previousXob != Xobmin || previousVob != Vobmin;
	// Retain a native or forward plan only at a real stored state, never by interpolation.
	const int successor = cachedBrakingSuccessor(time_seconds - 1, As, Xobmin, Vobmin);
	if (successor >= 0) {
		instant_train_speed[time_seconds] = Vbrak[successor];
		instant_spatial_position[time_seconds] = Sbrak[successor];
		setStepBranch(TrajectoryBranch::FollowBrakingPlan);
		GradientExceptionInBraking = Vbrak[successor] < Vobmin && successor < BrakStep;
		return;
	}
	const bool newCurve = counter == 0 || changedTarget;
	const double coverage = std::max(speed, std::max(0.0, speed + (tractiveEffort(speed) - total_train_resistances(speed, As.gradient, As.curvature)) / (total_train_mass * massFactor) * timestep));
	const bool established = !newCurve || DrawBrakingCurve(coverage, Vobmin, Xobmin, BS, Blocks);
	int remaining = BrakStep;
	for (int k = 0; k < BrakStep; ++k)
		if (head >= Sbrak[k] && head < Sbrak[k + 1]) {
			remaining = BrakStep - k;
			break;
		}
	const bool planned = established && (Vobmin > 0 ? planPositiveBraking(head, speed, As, BS, Blocks, remaining) : planBraking(head, speed, As, BS, Blocks));
	// A plan for a speed limit just before a stop of this train, or for the end of a train ahead beyond that stop, can leave less room
	// than full braking to the stop needs. The train then brakes for the stop instead.
	if (planned && overrunsOwnStop(Sbrak[1], Vbrak[1])) {
		Xobmin = ownStop;
		Vobmin = 0.0;
		BrakingForEoA = ownStopIsAuthority;
		stopsForTrainAhead = ownStopIsAuthority && Last_Received_MA.type == AuthorityKind::TrainEnd;
		IsTrainCoupling = growingMarginTarget = false;
		targetExtraMarginApplied = targetSpeedMarginFloor = targetBrakingMarginFloor = 0.0;
		counter = 0;
		brakingStep(time_seconds, As, BS, Blocks, V_lim);
		return;
	}
	// The first step of a plan can speed the train up above its speed limit. The train then takes this step at the limit and makes a new
	// plan in the next step.
	const bool cutToLimit = planned && Vbrak[1] > V_lim + kSpeedRoundoffMs;
	if (cutToLimit) {
		Vbrak[1] = std::max(V_lim, brakingCurveSpeed(speed, As));
		Sbrak[1] = head + Vbrak[1] * timestep;
	}
	// A plan that leaves less room than full braking to a lower limit or, once it is cut, to the stop needs gives way to full braking on
	// the curve.
	const bool givesUp = planned
		&& (givesUpLimit(time_seconds, Sbrak[1], Vbrak[1])
			|| (cutToLimit && (overrunsOwnStop(Sbrak[1], Vbrak[1]) || overrunsTrainAhead(Sbrak[1], Vbrak[1]))));
	if (planned && !givesUp) {
		instant_train_speed[time_seconds] = Vbrak[1];
		instant_spatial_position[time_seconds] = Sbrak[1];
		setStepBranch(newCurve ? TrajectoryBranch::NewBrakingCurve : TrajectoryBranch::ReplanBraking);
		counter = cutToLimit || (growingMarginTarget && planMarginShift(Vbrak[1]) != 0.0) ? 0 : 1;
		GradientExceptionInBraking = Vbrak[1] < Vobmin && BrakStep > 1;
		return;
	}
	fullBrakingStep(time_seconds, As, stopsForTrainAhead || givesUp);
	counter = 0;
	BrakStep = -1;
}

void Train::fullBrakingStep(int time_seconds, const Arc& As, bool onCurve) {
	const double head = instant_spatial_position[time_seconds - 1];
	const double speed = instant_train_speed[time_seconds - 1];
	// The speed of the braking curve to its last digit: a plan can end where the next digit puts a later step past a change of gradient.
	const double nextSpeed = brakingCurveSpeed(speed, As);
	const double curveHead = head + nextSpeed * timestep;
	double nextHead = head + (speed + nextSpeed) / 2 * timestep;
	// Every braking curve and plan advances a train by its new speed in each step, and this step by the mean of its old and new
	// speeds, a further v / 2 over a stop and more where the track ahead falls. Where that takes the train past ownStop, or past the
	// start of a lower limit too fast, which the braking curve holds, the train stays on the curve. A train that brakes for the end
	// of a train ahead always does, so that it does not stop inside the margin when no plan reaches that end exactly, as when the end
	// moves or the stop lies just past a change of gradient. That holds also where it gains speed on a fall: a shorter step there
	// keeps it longer on the fall and lengthens the run.
	if (onCurve || overrunsOwnStop(nextHead, nextSpeed) || givesUpLimit(time_seconds, nextHead, nextSpeed))
		nextHead = curveHead;
	instant_train_speed[time_seconds] = nextSpeed;
	instant_spatial_position[time_seconds] = nextHead;
	GradientExceptionInBraking = false;
	setStepBranch(TrajectoryBranch::FullBraking);
}
