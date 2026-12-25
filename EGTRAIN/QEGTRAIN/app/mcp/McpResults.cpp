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

// The positions (m) of the points of a station on the route of a train, in the order of the route, by the names of the train and the station.
using Places = std::map<std::pair<std::string, std::string>, std::vector<double>>;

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
// before it, which a train that starts in the middle of its route does not reach, are counted in visits. The positions of all points go
// to places.
// TimetablePoints.txt has six lines for each train: its name and the id of its service, the names of the points on its route, their
// positions twice, the arrivals and the departures. A time below 0 stands for none.
std::map<std::string, FirstArrival> readFirstArrivals(const fs::path& output, const std::set<std::string>& spacedNames, Visits& visits, Places& places) {
	const fs::path path = output / "TrainTrajectories" / "TimetablePoints.txt";
	std::ifstream file = openResult(path);
	std::map<std::string, FirstArrival> found;
	std::string lines[6];
	while (nextLine(file, lines[0])) {
		for (int i = 1; i < 6; ++i)
			nextLine(file, lines[i]);
		const std::string train = trimmedCsvField(trainOf(lines[0]));
		const std::vector<std::string> stations = stationsOf(lines[1], spacedNames);
		const std::vector<std::string> positions = wordsOf(lines[2]);
		const std::vector<std::string> arrivals = wordsOf(lines[4]);
		const std::vector<std::string> departures = wordsOf(lines[5]);
		if (!file || train.empty() || arrivals.size() != departures.size())
			throw McpToolError(path.u8string() + " holds lines that are no train: " + lines[0]);
		// With a name that has a space and is not known, it is not clear which words belong to a point.
		const bool named = stations.size() == arrivals.size();
		if (named && positions.size() == stations.size())
			for (std::size_t i = 0; i < stations.size(); ++i)
				places[{train, stations[i]}].push_back(numberOf(positions[i]));
		std::size_t first = 0;
		for (; first < arrivals.size() && numberOf(arrivals[first]) < 0.0 && numberOf(departures[first]) < 0.0; ++first)
			if (named)
				++visits[{train, stations[first]}];
		if (first < arrivals.size() && numberOf(arrivals[first]) >= 0.0)
			found[train] = {named ? stations[first] : std::string(), numberOf(arrivals[first])};
	}
	return found;
}

// Adds station to names when it holds a space.
void addSpacedName(std::set<std::string>& names, const std::string& station) {
	if (station.find(' ') != std::string::npos)
		names.insert(station);
}

// The events of the trains: those in Events.csv and the arrivals that it leaves out. The names of trains and stations have no spaces at
// their ends, as the cells of Events.csv.
std::vector<TrainEvent> readEvents(const fs::path& output, Places& places) {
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
	std::map<std::string, FirstArrival> firstArrivals = readFirstArrivals(output, spacedNames, visits, places);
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
	if (!firstArrivals.empty()) {
		std::ifstream stops = openResult(output / "PassengerStatus" / "StationStops.txt");
		nextLine(stops, line); // the names of the columns
		while (nextLine(stops, line)) {
			cells = tabCells("StationStops.txt", line, 2);
			const auto first = firstArrivals.find(trimmedCsvField(cells[0]));
			if (first != firstArrivals.end())
				first->second.station = trimmedCsvField(cells[1]);
		}
	}
	for (const auto& first : firstArrivals)
		if (!first.second.station.empty())
			add(first.first, first.second.station, true, first.second.seconds);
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

// Which of the points of its station on the route a stop belongs to, counted from 1: the one at its platform, and of the stops at one place
// the n-th belongs to the n-th point there, as in Train::timetablePointOfStop. places has the positions of these points, and stopsAt counts
// the stops of the station so far by their place. A stop without a platform belongs to the next point.
int visitOfStop(const SceneModel& scene, const SceneStop& stop, const std::vector<double>& places, std::map<std::optional<double>, int>& stopsAt) {
	std::optional<double> place;
	double nearest = std::numeric_limits<double>::infinity();
	for (const SceneStation& station : scene.stations)
		for (const ScenePlatform& platform : station.platforms) {
			if (station.id != stop.stationId || platform.id != stop.platformId)
				continue;
			for (const SceneNode& node : scene.nodes) {
				if (std::find(platform.nodeIds.begin(), platform.nodeIds.end(), node.id) == platform.nodeIds.end())
					continue;
				for (const double position : places)
					if (const double distance = std::abs(position - node.xKm * 1000.0); distance < nearest) {
						nearest = distance;
						place = position;
					}
			}
		}
	int count = ++stopsAt[place];
	if (!place)
		return count;
	for (std::size_t i = 0; i < places.size(); ++i)
		if (places[i] == *place && --count == 0)
			return static_cast<int>(i) + 1;
	return 0;
}

// The planned arrivals (s) of a train of the service, the given number of seconds after those of the service itself, by station and visit.
std::map<std::pair<std::string, int>, double> plannedArrivals(const SceneModel& scene, const SceneService& service, const std::string& train, double later, const Places& places) {
	std::map<std::pair<std::string, int>, double> planned;
	std::map<std::string, std::map<std::optional<double>, int>> stopsAt;
	for (const SceneStop& stop : service.stops) {
		const std::string station = trimmedCsvField(sceneStationLabel(scene, stop.stationId));
		const auto points = places.find({train, station});
		const int visit = visitOfStop(scene, stop, points == places.end() ? std::vector<double>() : points->second, stopsAt[station]);
		if (stop.hasPlannedArrival)
			planned[{station, visit}] = stop.plannedArrivalSeconds + later;
	}
	return planned;
}

// Adds the mean and the largest arrival delay to summary.
void addDelays(json& summary, const std::vector<TrainEvent>& events, const Places& places, const SceneModel& scene) {
	std::map<std::string, const SceneService*> services;
	for (const SceneService& service : scene.services)
		services[trimmedCsvField(service.id)] = &service;
	std::map<std::string, std::map<std::pair<std::string, int>, double>> plannedOfTrain;
	int arrivals = 0;
	double total = 0.0;
	double largest = 0.0;
	for (const TrainEvent& event : events) {
		// The name of a train is the id of its service, a dash and the number of the occurrence.
		const std::size_t dash = event.train.rfind('-');
		if (!event.arrival || dash == std::string::npos)
			continue;
		const auto [planned, isNew] = plannedOfTrain.try_emplace(event.train);
		if (const auto service = services.find(trimmedCsvField(event.train.substr(0, dash))); isNew && service != services.end()) {
			const double headway = service->second->hasRepeat ? service->second->headwaySeconds : 0.0;
			planned->second = plannedArrivals(scene, *service->second, event.train, (numberOf(event.train.substr(dash + 1)) - 1.0) * headway, places);
		}
		const auto found = planned->second.find({event.station, event.visit});
		if (found == planned->second.end() || found->second < 0.0) // the simulation takes a time below 0 as no planned time
			continue;
		const double delay = event.seconds - found->second;
		largest = arrivals == 0 ? delay : std::max(largest, delay);
		total += delay;
		++arrivals;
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
	Places places;
	const std::vector<TrainEvent> events = readEvents(output, places);
	addDelays(summary, events, places, scene);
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
	Places places;
	const std::vector<TrainEvent> baseEvents = readEvents(base, places);
	std::map<std::tuple<std::string, std::string, int, bool>, double> otherEvents;
	for (const TrainEvent& event : readEvents(other, places))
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
