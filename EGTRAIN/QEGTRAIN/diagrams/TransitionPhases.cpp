#include "diagrams/TransitionPhases.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <set>
#include <utility>

namespace {

// What the analysis knows of a train of the run.
struct TrainFlags {
	bool suspended = false; // a timetable switch suspended it
	bool cutShort = false;	// a timetable switch ended its run at S
	bool formed = false;	// a rolling stock connection or a short turn formed it
	bool variant = false;	// it runs a service of a timetable variant
};

// A call of the comparison with the baseline whose occurrence has a planned arrival there.
struct ComparedArrival {
	double plannedSeconds = 0.0;		// The planned arrival
	const BaselineCall* call = nullptr; // The call in the comparison
};

// The values of the run that every period reads, prepared once.
struct RunItems {
	std::vector<DelayEvent> events;			  // buildDelayEvents of the run
	std::map<std::string, TrainFlags> trains; // By TrainRunResult::trainId
	std::vector<ComparedArrival> compared;	  // Empty without a compatible baseline
	double runEndSeconds = 0.0;				  // The length of the run
};

// The sums of one period, which figuresOf turns into its figures.
struct PeriodSums {
	std::map<std::string, bool> trains; // Each occurrence with an event in the period: true when one of them has a simulated time
	std::vector<double> delays;			// The arrival delays against the plan
	double additionalSum = 0.0;			// The additional arrival delays against the baseline
	int additionalCount = 0;
	int journeys = 0;
	int completedJourneys = 0;
	int noRouteJourneys = 0;
	int replannedJourneys = 0;
	double journeyDelaySum = 0.0;	   // Of the completed journeys
	double positiveJourneyDelay = 0.0; // Of the completed journeys
};

RunItems runItems(const DelayRunSnapshot& scenario, const DelayBaselineComparison& comparison) {
	RunItems items;
	items.events = buildDelayEvents(scenario.timetable, scenario.run);
	std::set<std::string> variantServices;
	for (const TimetableSwitchResult& timetableSwitch : scenario.timetableSwitches) {
		variantServices.insert(timetableSwitch.variantServiceIds.begin(), timetableSwitch.variantServiceIds.end());
		for (const std::string& trainId : timetableSwitch.suspendedTrainIds)
			items.trains[trainId].suspended = true;
		for (const std::string& trainId : timetableSwitch.cutShortTrainIds)
			items.trains[trainId].cutShort = true;
	}
	for (const TrainRunResult& train : scenario.run.trains) {
		TrainFlags& flags = items.trains[train.trainId];
		flags.formed = !train.formedFromTrainId.empty();
		flags.variant = variantServices.count(train.serviceId) > 0;
	}
	if (comparison.compatible) {
		std::map<std::pair<std::string, int>, double> plannedArrivals;
		for (const TimetableResultRow& row : scenario.timetable)
			if (row.plannedArrivalSeconds.available)
				plannedArrivals[{row.trainId, row.journeyIndex}] = row.plannedArrivalSeconds.value;
		for (const BaselineCall& call : comparison.calls) {
			const auto planned = plannedArrivals.find({call.trainId, call.journeyIndex});
			if (planned != plannedArrivals.end())
				items.compared.push_back({planned->second, &call});
		}
	}
	items.runEndSeconds = scenario.durationSeconds * (scenario.timestep > 0.0 ? scenario.timestep : 1.0);
	return items;
}

// The sums of `count` periods: each event, compared arrival and journey is added to the period that periodOf gives for its planned
// time, and to none when it gives -1.
std::vector<PeriodSums> sumPeriods(const RunItems& items, const std::vector<PassengerJourneyRecord>& journeys, std::size_t count,
	const std::function<int(double)>& periodOf) {
	std::vector<PeriodSums> sums(count);
	const auto sumsAt = [&sums, &periodOf](double planned) {
		const int period = periodOf(planned);
		return period < 0 ? nullptr : &sums[static_cast<std::size_t>(period)];
	};
	for (const DelayEvent& event : items.events) {
		if (!event.plannedSeconds.available)
			continue;
		PeriodSums* period = sumsAt(event.plannedSeconds.value);
		if (period == nullptr)
			continue;
		bool& ran = period->trains[event.trainId];
		ran = ran || event.simulatedSeconds.available;
		if (event.kind == DelayEventKind::Arrival && event.delaySeconds.available)
			period->delays.push_back(event.delaySeconds.value);
	}
	for (const ComparedArrival& arrival : items.compared) {
		const RunResultValue& additional = arrival.call->arrival.additionalSeconds;
		PeriodSums* period = additional.available ? sumsAt(arrival.plannedSeconds) : nullptr;
		if (period == nullptr)
			continue;
		period->additionalSum += additional.value;
		++period->additionalCount;
	}
	for (const PassengerJourneyRecord& journey : journeys) {
		PeriodSums* period = sumsAt(journey.plannedDepartureSeconds);
		if (period == nullptr)
			continue;
		++period->journeys;
		period->noRouteJourneys += journey.noRoute ? 1 : 0;
		period->replannedJourneys += journey.replanned ? 1 : 0;
		if (journey.completed) {
			++period->completedJourneys;
			period->journeyDelaySum += journey.delaySeconds;
			period->positiveJourneyDelay += std::max(0, journey.delaySeconds);
		}
	}
	return sums;
}

// The share of the delays that are at most `seconds`, in percent; unavailable without a delay.
RunResultValue atMostPercent(const std::vector<double>& delays, double seconds) {
	if (delays.empty())
		return {};
	const auto count = std::count_if(delays.begin(), delays.end(), [seconds](double delay) { return delay <= seconds; });
	return {true, 100.0 * static_cast<double>(count) / static_cast<double>(delays.size())};
}

TransitionFigures figuresOf(const PeriodSums& sums, const std::map<std::string, TrainFlags>& trains) {
	TransitionFigures figures;
	for (const auto& occurrence : sums.trains) {
		++figures.trains;
		figures.trainsRun += occurrence.second ? 1 : 0;
		const auto found = trains.find(occurrence.first);
		if (found == trains.end())
			continue;
		figures.suspended += found->second.suspended ? 1 : 0;
		figures.cutShort += found->second.cutShort ? 1 : 0;
		figures.formed += found->second.formed ? 1 : 0;
	}
	figures.arrivals = static_cast<int>(sums.delays.size());
	if (!sums.delays.empty()) {
		double sum = 0.0;
		for (const double delay : sums.delays)
			sum += delay;
		figures.meanDelaySeconds = {true, sum / static_cast<double>(sums.delays.size())};
		figures.maximumDelaySeconds = {true, *std::max_element(sums.delays.begin(), sums.delays.end())};
	}
	for (const double threshold : defaultDelayThresholdsSeconds())
		figures.atMostPercent.push_back(atMostPercent(sums.delays, threshold));
	if (sums.additionalCount > 0)
		figures.meanAdditionalSeconds = {true, sums.additionalSum / sums.additionalCount};
	figures.journeys = sums.journeys;
	figures.completedJourneys = sums.completedJourneys;
	figures.noRouteJourneys = sums.noRouteJourneys;
	figures.replannedJourneys = sums.replannedJourneys;
	if (sums.completedJourneys > 0)
		figures.meanJourneyDelaySeconds = {true, sums.journeyDelaySum / sums.completedJourneys};
	figures.passengerHoursLost = sums.positiveJourneyDelay / 3600.0;
	return figures;
}

// T_in of the switch: the latest end of the runs of the trains that it cut short, and S when that is earlier or it cut none short. A
// train that did not enter has no end and ended at S.
double transitionEnd(const DelayRunSnapshot& scenario, const TimetableSwitchResult& timetableSwitch) {
	double end = timetableSwitch.startSeconds;
	for (const TrainRunResult& train : scenario.run.trains)
		if (train.endSeconds.available
			&& std::find(timetableSwitch.cutShortTrainIds.begin(), timetableSwitch.cutShortTrainIds.end(), train.trainId)
				!= timetableSwitch.cutShortTrainIds.end())
			end = std::max(end, train.endSeconds.value);
	return end;
}

// R for a recovery that starts at `from`: the earliest planned time of a regular arrival at or after `from` that the baseline
// reaches, after the latest planned time of such an arrival that did not run or ran more than kRecoveryThresholdSeconds later than
// in the baseline. Unavailable when there is none.
RunResultValue recoveryEnd(const RunItems& items, double from) {
	double lastBad = -std::numeric_limits<double>::infinity();
	std::vector<double> planned;
	for (const ComparedArrival& arrival : items.compared) {
		const auto flags = items.trains.find(arrival.call->trainId);
		const bool regular = flags == items.trains.end() || !(flags->second.variant || flags->second.suspended || flags->second.cutShort);
		const DelayDifference& difference = arrival.call->arrival;
		if (!regular || arrival.plannedSeconds < from || !difference.baselineSeconds.available)
			continue;
		planned.push_back(arrival.plannedSeconds);
		if (!difference.additionalSeconds.available || difference.additionalSeconds.value > kRecoveryThresholdSeconds)
			lastBad = std::max(lastBad, arrival.plannedSeconds);
	}
	RunResultValue end;
	for (const double time : planned)
		if (time > lastBad && (!end.available || time < end.value))
			end = {true, time};
	return end;
}

} // namespace

std::vector<TransitionAnalysis> analyseTransitions(const DelayRunSnapshot& scenario, const DelayBaselineComparison& comparison) {
	std::vector<TransitionAnalysis> analyses;
	if (scenario.timetableSwitches.empty())
		return analyses;
	const RunItems items = runItems(scenario, comparison);
	for (const TimetableSwitchResult& timetableSwitch : scenario.timetableSwitches) {
		TransitionAnalysis analysis;
		analysis.switchId = timetableSwitch.id;
		analysis.timetable = timetableSwitch.timetable;
		analysis.startSeconds = timetableSwitch.startSeconds;
		analysis.endSeconds = timetableSwitch.endSeconds;
		analysis.transitionEndSeconds = transitionEnd(scenario, timetableSwitch);
		const double recoveryStart = std::max(analysis.endSeconds, analysis.transitionEndSeconds);
		if (comparison.compatible) {
			analysis.recoveryEndSeconds = recoveryEnd(items, recoveryStart);
			analysis.recovery = analysis.recoveryEndSeconds.available ? TransitionRecovery::Found : TransitionRecovery::NotFound;
		}
		const RunResultValue& recovered = analysis.recoveryEndSeconds;
		const double start = analysis.startSeconds;
		const double transition = analysis.transitionEndSeconds;
		const double runEndSeconds = items.runEndSeconds;
		const std::vector<PeriodSums> sums = sumPeriods(items, scenario.passengerJourneys, 5,
			[start, transition, recoveryStart, runEndSeconds, &recovered](double planned) {
				if (planned < 0.0 || planned >= runEndSeconds)
					return -1;
				if (planned < start)
					return static_cast<int>(TransitionPhase::Before);
				if (planned < transition)
					return static_cast<int>(TransitionPhase::TransitionIn);
				if (planned < recoveryStart)
					return static_cast<int>(TransitionPhase::Disruption);
				return static_cast<int>(!recovered.available || planned < recovered.value ? TransitionPhase::Recovery : TransitionPhase::After);
			});
		const RunResultValue runEnd{true, items.runEndSeconds};
		const std::pair<RunResultValue, RunResultValue> bounds[] = {{{true, 0.0}, {true, start}}, {{true, start}, {true, transition}},
			{{true, transition}, {true, recoveryStart}}, {{true, recoveryStart}, recovered.available ? recovered : runEnd},
			{recovered, recovered.available ? runEnd : RunResultValue()}};
		for (std::size_t phase = 0; phase < sums.size(); ++phase)
			analysis.phases.push_back(
				{static_cast<TransitionPhase>(phase), bounds[phase].first, bounds[phase].second, figuresOf(sums[phase], items.trains)});
		analyses.push_back(std::move(analysis));
	}
	return analyses;
}

std::vector<DelayOverTimeBin> delayOverTime(const DelayRunSnapshot& scenario, const DelayBaselineComparison& comparison) {
	const RunItems items = runItems(scenario, comparison);
	const double runEnd = items.runEndSeconds;
	const std::size_t count = runEnd > 0.0 ? static_cast<std::size_t>(std::ceil(runEnd / kDelayBinSeconds)) : 0;
	const std::vector<PeriodSums> sums = sumPeriods(items, scenario.passengerJourneys, count, [runEnd](double planned) {
		return planned >= 0.0 && planned < runEnd ? static_cast<int>(planned / kDelayBinSeconds) : -1;
	});
	const auto rollingBins = static_cast<std::size_t>(std::lround(kRollingPunctualitySeconds / kDelayBinSeconds));
	std::vector<DelayOverTimeBin> bins;
	for (std::size_t index = 0; index < count; ++index) {
		DelayOverTimeBin bin;
		bin.fromSeconds = static_cast<double>(index) * kDelayBinSeconds;
		bin.toSeconds = std::min(runEnd, bin.fromSeconds + kDelayBinSeconds);
		bin.figures = figuresOf(sums[index], items.trains);
		std::vector<double> rolling;
		for (std::size_t earlier = index + 1 > rollingBins ? index + 1 - rollingBins : 0; earlier <= index; ++earlier)
			rolling.insert(rolling.end(), sums[earlier].delays.begin(), sums[earlier].delays.end());
		bin.rollingAtMostPercent = atMostPercent(rolling, kRecoveryThresholdSeconds);
		bins.push_back(std::move(bin));
	}
	return bins;
}
