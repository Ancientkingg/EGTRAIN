#include "app/mcp/McpResults.h"

#include "app/mcp/McpServer.h"
#include "scene/PassengerDemandCsv.h"
#include "scene/SceneModel.h"
#include "scene/StagedDirectory.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <set>
#include <sstream>
#include <tuple>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using nlohmann::json;

namespace {
// The most rows of each list of compareTrains, 200 together.
constexpr std::size_t kMostEventRows = 150;
constexpr std::size_t kMostEnergyRows = 50;
// The most trains of only one run that compareTrains names.
constexpr std::size_t kMostTrains = 50;

// An arrival or a departure of a train.
struct TrainEvent {
	std::string train;
	std::string station;
	int visit = 0; // counts the points of the station on the route of the train from 1, also the ones that it did not reach
	bool arrival = false;
	double seconds = 0.0;
};

// The number of points of a station on the route of a train that were counted so far, by the names of the train and the station.
using Visits = std::map<std::pair<std::string, std::string>, int>;

// A stop where a train stood, with the second of the run in which it stood there first.
struct TrainStop {
	std::string station;
	std::string platform;
	double seconds = 0.0;
};

// The stops of each train in their order, by the name of the train.
using TrainStops = std::map<std::string, std::vector<TrainStop>>;

// The arrival of a train at a timetable point and its departure from there, in seconds of the run.
struct PointTimes {
	std::optional<double> arrival;
	std::optional<double> departure;
};

// A stop of a service, with the planned arrival (s) of its first train.
struct PlannedStop {
	std::string station;
	std::string platform; // empty when the stop names none
	std::optional<double> arrival;
};

// The arrival of a train at the first point that it reached.
struct FirstArrival {
	std::string station; // empty when it is not known
	double seconds = 0.0;
};

std::ifstream openResult(const fs::path& path) {
	std::ifstream file(path, std::ios::binary);
	if (!file)
		throw McpToolError("Cannot read " + path.u8string());
	return file;
}

// The next line of file without its end, which has a carriage return in some of the files. False at the end of the file.
bool nextLine(std::ifstream& file, std::string& line) {
	if (!std::getline(file, line))
		return false;
	if (!line.empty() && line.back() == '\r')
		line.pop_back();
	return true;
}

double numberOf(const std::string& text) {
	return std::strtod(text.c_str(), nullptr);
}

// A figure as the client gets it, to the thousandth.
double rounded(double value) {
	return std::round(value * 1000.0) / 1000.0;
}

// The cells of a line of file, which has tabs between them and at least `least` of them.
std::vector<std::string> tabCells(const char* file, const std::string& line, std::size_t least) {
	std::vector<std::string> cells;
	for (std::size_t start = 0; start != std::string::npos;) {
		const std::size_t tab = line.find('\t', start);
		cells.push_back(line.substr(start, tab == std::string::npos ? tab : tab - start));
		start = tab == std::string::npos ? tab : tab + 1;
	}
	if (cells.size() < least)
		throw McpToolError(std::string(file) + " holds a line that is not complete: " + line);
	return cells;
}

std::vector<std::string> wordsOf(const std::string& line) {
	std::istringstream words(line);
	return {std::istream_iterator<std::string>(words), std::istream_iterator<std::string>()};
}

// The names of stations in line, which has a space after each. A name can hold spaces too: spacedNames has the known ones that do. Where
// none of them fits, the next word is a name.
std::vector<std::string> stationsOf(const std::string& line, const std::set<std::string>& spacedNames) {
	std::vector<std::string> stations;
	std::size_t start = 0;
	while ((start = line.find_first_not_of(' ', start)) != std::string::npos) {
		std::string station = line.substr(start, line.find(' ', start) - start);
		for (const std::string& name : spacedNames)
			if (name.size() > station.size() && line.compare(start, name.size(), name) == 0 && line[start + name.size()] == ' ')
				station = name;
		start += station.size();
		stations.push_back(std::move(station));
	}
	return stations;
}

// The name of the train in a line with this name and the id of its service. The name is the id, a dash and a number. The id can hold
// spaces, so the name ends where the id comes again. Empty for another line.
std::string trainOf(const std::string& line) {
	for (std::size_t end = line.find(' '); end != std::string::npos; end = line.find(' ', end + 1))
		if (line.compare(0, line.rfind('-', end), line, end + 1, std::string::npos) == 0)
			return line.substr(0, end);
	return {};
}

// The arrivals that Events.csv leaves out: that of each train at the first point that it reached, by the name of the train. The points
// before it, which a train that starts in the middle of its route does not reach, are counted in visits.
// TimetablePoints.txt has six lines for each train: its name and the id of its service, the names of the points on its route, their
// positions twice, the arrivals and the departures. A time below 0 stands for none.
std::map<std::string, FirstArrival> readFirstArrivals(const fs::path& output, const std::set<std::string>& spacedNames, Visits& visits) {
	const fs::path path = output / "TrainTrajectories" / "TimetablePoints.txt";
	std::ifstream file = openResult(path);
	std::map<std::string, FirstArrival> found;
	std::string lines[6];
	while (nextLine(file, lines[0])) {
		for (int i = 1; i < 6; ++i)
			nextLine(file, lines[i]);
		const std::string train = trimmedCsvField(trainOf(lines[0]));
		const std::vector<std::string> stations = stationsOf(lines[1], spacedNames);
		const std::vector<std::string> arrivals = wordsOf(lines[4]);
		const std::vector<std::string> departures = wordsOf(lines[5]);
		if (!file || train.empty() || arrivals.size() != departures.size())
			throw McpToolError(path.u8string() + " holds lines that are no train: " + lines[0]);
		// With a name that has a space and is not known, it is not clear which words belong to a point.
		const bool named = stations.size() == arrivals.size();
		std::size_t first = 0;
		for (; first < arrivals.size() && numberOf(arrivals[first]) < 0.0 && numberOf(departures[first]) < 0.0; ++first)
			if (named)
				++visits[{train, stations[first]}];
		if (first < arrivals.size() && numberOf(arrivals[first]) >= 0.0)
			found[train] = {named ? stations[first] : std::string(), numberOf(arrivals[first])};
	}
	return found;
}

// The stops of the trains of a run that starts baseSeconds after midnight, from which StationStops.txt counts.
TrainStops readStops(const fs::path& output, double baseSeconds) {
	std::ifstream file = openResult(output / "PassengerStatus" / "StationStops.txt");
	TrainStops stops;
	std::string line;
	nextLine(file, line); // the names of the columns
	while (nextLine(file, line)) {
		const std::vector<std::string> cells = tabCells("StationStops.txt", line, 4);
		stops[trimmedCsvField(cells[0])].push_back({trimmedCsvField(cells[1]), trimmedCsvField(cells[2]), numberOf(cells[3]) - baseSeconds});
	}
	return stops;
}

// Adds station to names when it holds a space.
void addSpacedName(std::set<std::string>& names, const std::string& station) {
	if (station.find(' ') != std::string::npos)
		names.insert(station);
}

// The events of the trains: those in Events.csv and the arrivals that it leaves out. The names of trains and stations have no spaces at
// their ends, as the cells of Events.csv.
std::vector<TrainEvent> readEvents(const fs::path& output) {
	std::vector<TrainEvent> rows;
	std::set<std::string> spacedNames; // the names of stations with a space
	const fs::path path = output / "TrainTrajectories" / "Events.csv";
	std::ifstream file = openResult(path);
	std::vector<std::string> cells;
	std::string line;
	nextLine(file, line); // the names of the columns
	while (nextLine(file, line)) {
		if (!splitCsvLine(line, cells) || cells.size() < 9)
			throw McpToolError(path.u8string() + " holds a line that is no event: " + line);
		rows.push_back({cells[1], cells[5], 0, cells[7] == "3-arr" || cells[7] == "2-arrthru", numberOf(cells[8])});
		addSpacedName(spacedNames, cells[5]);
		addSpacedName(spacedNames, cells[6]);
	}
	// The statistics have the stations that no train reached as well: a row is the name and eleven figures with a space before each.
	std::ifstream statistics(output / "TrainTrajectories" / "Pos&Neg_Stats_Stations.txt", std::ios::binary);
	while (nextLine(statistics, line)) {
		std::size_t end = line.size();
		for (int i = 0; i < 11 && end != std::string::npos; ++i)
			end = end == 0 ? std::string::npos : line.find_last_of(' ', end - 1);
		if (end != std::string::npos)
			addSpacedName(spacedNames, trimmedCsvField(line.substr(0, end)));
	}

	std::vector<TrainEvent> events;
	Visits visits;
	const auto add = [&events, &visits](const std::string& train, const std::string& station, bool arrival, double seconds) {
		// The departure after an arrival at the same station belongs to the same call.
		const bool sameCall = !arrival && !events.empty() && events.back().arrival && events.back().train == train && events.back().station == station;
		int& visit = visits[{train, station}];
		visit += sameCall ? 0 : 1;
		events.push_back({train, station, visit, arrival, seconds});
	};
	std::map<std::string, FirstArrival> firstArrivals = readFirstArrivals(output, spacedNames, visits);
	for (const TrainEvent& row : rows) {
		// The first row of a train is its departure from the first point that it reached.
		const auto first = firstArrivals.find(row.train);
		if (first != firstArrivals.end()) {
			add(row.train, row.station, true, first->second.seconds);
			firstArrivals.erase(first);
		}
		add(row.train, row.station, row.arrival, row.seconds);
	}

	// The other trains came no further than that point. StationStops.txt has its station when the train stood there.
	const TrainStops stops = firstArrivals.empty() ? TrainStops() : readStops(output, 0.0);
	for (const auto& first : firstArrivals) {
		const auto stood = stops.find(first.first);
		const std::string station = stood == stops.end() ? first.second.station : stood->second.back().station;
		if (!station.empty())
			add(first.first, station, true, first.second.seconds);
	}
	return events;
}

// The energy that each train consumed in kWh, by its name. A row of the file is the name of the train and four numbers with a
// space before each. The name can hold spaces.
std::map<std::string, double> readTrainEnergy(const fs::path& output) {
	const fs::path path = output / "EnergyConsumptionPerTrain.txt";
	std::ifstream file = openResult(path);
	std::map<std::string, double> energy;
	std::string line;
	nextLine(file, line); // the names of the columns
	while (nextLine(file, line)) {
		std::size_t numbers = line.find_last_not_of(' ') + 1;
		for (int i = 0; i < 4 && numbers != std::string::npos; ++i)
			numbers = numbers == 0 ? std::string::npos : line.find_last_of(' ', numbers - 1);
		if (numbers == std::string::npos)
			throw McpToolError(path.u8string() + " holds a line without four numbers: " + line);
		energy[line.substr(0, numbers)] = numberOf(line.substr(numbers));
	}
	return energy;
}

// The stop of the service for each stop where its train stood, or nothing when they do not fit. A train calls in the order of its service,
// from the first stop on or, when a short turn forms it, from a later one: the one from which it leaves out the fewest stops.
std::vector<const PlannedStop*> plannedStopsOf(const std::vector<PlannedStop>& service, const std::vector<TrainStop>& made) {
	std::vector<const PlannedStop*> planned;
	std::size_t shortest = 0;
	for (std::size_t first = 0; first < service.size(); ++first) {
		std::vector<const PlannedStop*> found;
		std::size_t next = first;
		for (; next < service.size() && found.size() < made.size(); ++next) {
			const TrainStop& stood = made[found.size()];
			if (service[next].station == stood.station && (service[next].platform.empty() || service[next].platform == stood.platform))
				found.push_back(&service[next]);
		}
		if (found.size() == made.size() && (planned.empty() || next - first < shortest)) {
			planned = std::move(found);
			shortest = next - first;
		}
	}
	return planned;
}

// Adds the mean and the largest arrival delay to summary.
void addDelays(json& summary, const std::vector<TrainEvent>& events, const TrainStops& stops, const SceneModel& scene) {
	std::map<std::string, std::pair<double, std::vector<PlannedStop>>> services; // the headway and the stops of each service by its id
	for (const SceneService& service : scene.services) {
		std::vector<PlannedStop> planned;
		for (const SceneStop& stop : service.stops)
			planned.push_back({trimmedCsvField(sceneStationLabel(scene, stop.stationId)), trimmedCsvField(stop.platformId),
				stop.hasPlannedArrival ? std::optional<double>(stop.plannedArrivalSeconds) : std::nullopt});
		services[trimmedCsvField(service.id)] = {service.hasRepeat ? service.headwaySeconds : 0.0, std::move(planned)};
	}
	// The points of a station on the route of a train by their number, by the names of the train and the station.
	std::map<std::pair<std::string, std::string>, std::map<int, PointTimes>> pointsAt;
	for (const TrainEvent& event : events) {
		PointTimes& point = pointsAt[{event.train, event.station}][event.visit];
		(event.arrival ? point.arrival : point.departure) = event.seconds;
	}
	int arrivals = 0;
	double total = 0.0;
	double largest = 0.0;
	for (const auto& [train, made] : stops) {
		// The name of a train is the id of its service, a dash and the number of the occurrence.
		const std::size_t dash = train.rfind('-');
		const auto service = services.find(trimmedCsvField(train.substr(0, dash)));
		if (dash == std::string::npos || service == services.end())
			continue;
		const double later = (numberOf(train.substr(dash + 1)) - 1.0) * service->second.first;
		const std::vector<const PlannedStop*> planned = plannedStopsOf(service->second.second, made);
		for (std::size_t i = 0; i < planned.size(); ++i) {
			// The train stands at the first point of the station that it had not left when the stand began. It arrived there in the second
			// before, or later when it was held a little short of the point. A train that a short turn forms there has no arrival.
			const double stood = made[i].seconds;
			const std::map<int, PointTimes>& points = pointsAt[{train, made[i].station}];
			const auto point = std::find_if(points.begin(), points.end(),
				[stood](const auto& visit) { return visit.second.departure.value_or(stood) >= stood; });
			const std::optional<double> arrival = point == points.end() ? std::nullopt : point->second.arrival;
			const double due = planned[i]->arrival.value_or(-std::numeric_limits<double>::infinity()) + later;
			if (!arrival || due < 0.0) // below 0 is no planned time
				continue;
			const double delay = *arrival - due;
			largest = arrivals == 0 ? delay : std::max(largest, delay);
			total += delay;
			++arrivals;
		}
	}
	summary["arrivals_with_plan"] = arrivals;
	summary["mean_arrival_delay_seconds"] = arrivals > 0 ? json(rounded(total / arrivals)) : json();
	summary["largest_arrival_delay_seconds"] = arrivals > 0 ? json(rounded(largest)) : json();
}

// Adds the energy of all trains to summary.
void addEnergy(json& summary, const fs::path& output) {
	std::ifstream file = openResult(output / "TotalEnergyConsumption.txt");
	std::string line;
	nextLine(file, line); // the names of the columns
	for (const char* const key : {"energy_kwh", "energy_with_regeneration_kwh", "substation_energy_kwh", "substation_energy_with_regeneration_kwh"}) {
		std::string number;
		file >> number;
		summary[key] = number.empty() ? json() : json(numberOf(number));
	}
}

// Adds the journeys of the passengers to summary, from the row of each pair of stations. A run without passengers has no rows.
void addPassengers(json& summary, const fs::path& output) {
	std::ifstream file(output / "PassengerStatus" / "ODSummary.txt", std::ios::binary);
	long long journeys = 0;
	long long completed = 0;
	long long withoutRoute = 0;
	double wait = 0.0;
	double travel = 0.0;
	double delay = 0.0;
	std::string line;
	nextLine(file, line); // the names of the columns
	while (nextLine(file, line)) {
		const std::vector<std::string> cells = tabCells("ODSummary.txt", line, 9);
		const double completedOfPair = numberOf(cells[3]);
		journeys += static_cast<long long>(numberOf(cells[2]));
		completed += static_cast<long long>(completedOfPair);
		withoutRoute += static_cast<long long>(numberOf(cells[4]));
		// The means are over the completed journeys of the pair, and "-" without one.
		wait += completedOfPair * numberOf(cells[5]);
		travel += completedOfPair * numberOf(cells[7]);
		delay += completedOfPair * numberOf(cells[8]);
	}
	const auto mean = [completed](double sum) { return completed > 0 ? json(rounded(sum / static_cast<double>(completed))) : json(); };
	summary["passenger_journeys"] = journeys;
	summary["passenger_journeys_completed"] = completed;
	summary["passenger_journeys_without_route"] = withoutRoute;
	summary["passenger_mean_wait_seconds"] = mean(wait);
	summary["passenger_mean_travel_seconds"] = mean(travel);
	summary["passenger_mean_delay_seconds"] = mean(delay);
}

// Adds the number of lock-ups to summary. A run writes Lockups.txt only when it had one.
void addLockups(json& summary, const fs::path& output) {
	int lockups = 0;
	const fs::path path = output / "Lockups.txt";
	if (std::error_code ec; fs::exists(path, ec)) {
		std::ifstream file = openResult(path);
		std::string line;
		nextLine(file, line); // the names of the columns
		while (nextLine(file, line))
			++lockups;
	}
	summary["lockups"] = lockups;
}

// The two values of a figure and their difference, which is null when one of them is.
json difference(const json& base, const json& other) {
	const bool both = base.is_number() && other.is_number();
	return {{"base", base}, {"other", other}, {"difference", both ? json(rounded(other.get<double>() - base.get<double>())) : json()}};
}

// The rows of a list of compareTrains, of which compared were compared: the ones with a difference, the largest first and at most
// `most` of them.
json changedRows(std::vector<json> rows, std::size_t compared, std::size_t most) {
	const auto size = [](const json& row) { return std::abs(row.at("difference").get<double>()); };
	std::stable_sort(rows.begin(), rows.end(), [size](const json& a, const json& b) { return size(a) > size(b); });
	const std::size_t changed = rows.size();
	rows.resize(std::min(changed, most));
	return {{"compared", compared}, {"changed", changed}, {"rows", rows}, {"rows_left_out", changed - rows.size()}};
}

// The names of the trains in energy that others does not have, at most kMostTrains of them, and how many there are.
json trainsWithout(const std::map<std::string, double>& energy, const std::map<std::string, double>& others) {
	json names = json::array();
	std::size_t count = 0;
	for (const auto& train : energy)
		if (others.count(train.first) == 0 && ++count <= kMostTrains)
			names.push_back(train.first);
	return {{"count", count}, {"names", std::move(names)}};
}
} // namespace

json runSummary(const fs::path& output, const SceneModel& scene) {
	json summary = {{"trains", readTrainEnergy(output).size()}};
	addDelays(summary, readEvents(output), readStops(output, sceneBaseTimeSeconds(scene.baseTime).value_or(0)), scene);
	addEnergy(summary, output);
	addPassengers(summary, output);
	addLockups(summary, output);
	return summary;
}

json compareSummaries(const json& base, const json& other) {
	json figures = json::object();
	for (const auto& figure : base.items())
		figures[figure.key()] = difference(figure.value(), other.value(figure.key(), json()));
	return figures;
}

json compareTrains(const fs::path& base, const fs::path& other) {
	const auto keyOf = [](const TrainEvent& event) { return std::make_tuple(event.train, event.station, event.visit, event.arrival); };
	const std::vector<TrainEvent> baseEvents = readEvents(base);
	std::map<std::tuple<std::string, std::string, int, bool>, double> otherEvents;
	for (const TrainEvent& event : readEvents(other))
		otherEvents.emplace(keyOf(event), event.seconds);
	std::vector<json> rows;
	std::size_t compared = 0;
	for (const TrainEvent& event : baseEvents) {
		const auto found = otherEvents.find(keyOf(event));
		if (found == otherEvents.end())
			continue;
		++compared;
		if (found->second == event.seconds)
			continue;
		json row = difference(event.seconds, found->second);
		row["train"] = event.train;
		row["station"] = event.station;
		row["visit"] = event.visit;
		row["event"] = event.arrival ? "arrival" : "departure";
		rows.push_back(std::move(row));
	}
	json events = changedRows(std::move(rows), compared, kMostEventRows);
	events["only_in_base"] = baseEvents.size() - compared;
	events["only_in_other"] = otherEvents.size() - compared;

	const std::map<std::string, double> baseEnergy = readTrainEnergy(base);
	const std::map<std::string, double> otherEnergy = readTrainEnergy(other);
	rows.clear();
	compared = 0;
	for (const auto& train : baseEnergy) {
		const auto found = otherEnergy.find(train.first);
		if (found == otherEnergy.end())
			continue;
		++compared;
		if (found->second == train.second)
			continue;
		json row = difference(train.second, found->second);
		row["train"] = train.first;
		rows.push_back(std::move(row));
	}
	return {{"events", std::move(events)}, {"energy", changedRows(std::move(rows), compared, kMostEnergyRows)},
		{"trains_only_in_base", trainsWithout(baseEnergy, otherEnergy)}, {"trains_only_in_other", trainsWithout(otherEnergy, baseEnergy)}};
}

std::map<std::string, fs::path> runFiles(const fs::path& run, const fs::path& output) {
	std::map<std::string, fs::path> files;
	std::error_code ec;
	const fs::path log = run / "log.txt";
	if (fs::is_regular_file(fs::symlink_status(log, ec)))
		files["log.txt"] = log;
	if (!containsPath(comparablePath(run), comparablePath(output)))
		return files;
	// The iterator does not enter a link to a folder.
	for (fs::recursive_directory_iterator entry(output, ec), end; !ec && entry != end; entry.increment(ec)) {
		std::error_code statusError;
		if (fs::is_regular_file(entry->symlink_status(statusError)))
			files[entry->path().lexically_relative(output).generic_u8string()] = entry->path();
	}
	return files;
}

json readLines(const fs::path& path, std::size_t offset, std::size_t limit) {
	std::ifstream file = openResult(path);
	std::string line;
	for (std::size_t skipped = 0; skipped < offset && std::getline(file, line);)
		++skipped;
	json lines = json::array();
	std::size_t characters = 0;
	bool cut = false;
	bool more = false;
	while (nextLine(file, line)) {
		const std::size_t length = std::min(line.size(), kMcpPageCharacters);
		characters += length;
		more = lines.size() == limit || (!lines.empty() && characters > kMcpPageCharacters);
		if (more)
			break;
		if (line.size() > length) {
			cut = true;
			// A byte of the form 10xxxxxx continues a character, so the cut moves to the start of one.
			std::size_t end = length;
			while (end > 0 && (static_cast<unsigned char>(line[end]) & 0xC0) == 0x80)
				--end;
			line.resize(end);
		}
		lines.push_back(line);
	}
	const std::size_t next = offset + lines.size();
	return {{"offset", offset}, {"lines", std::move(lines)}, {"next_offset", more ? json(next) : json()}, {"line_cut", cut}};
}
