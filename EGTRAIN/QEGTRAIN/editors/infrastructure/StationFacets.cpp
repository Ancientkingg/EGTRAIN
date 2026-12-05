#include "editors/infrastructure/StationFacets.h"

#include "editors/EditorHelpers.h"
#include "editors/infrastructure/ListFacet.h"
#include "editors/infrastructure/SectionRowsFacet.h"
#include "graphics/NetworkPresenter.h"
#include "scene/SceneIds.h"
#include "scene/SceneReferences.h"
#include "widgets/CompactDoubleSpinBox.h"

#include <QAbstractSpinBox>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QObject>
#include <QSignalBlocker>
#include <QString>
#include <QStringList>
#include <QTableWidget>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

// Set on a number field of a platform while its text has been edited and not yet taken into the model.
constexpr const char kGeometryEditedProperty[] = "platformGeometryEdited";
// The columns of the platforms after the id of the station: the name of the station, which cannot be edited, the id of the
// platform, its nodes, its length and its width.
constexpr int kStationNameColumn = 1;
constexpr int kPlatformIdColumn = 2;
constexpr int kNodesColumn = 3;
constexpr int kLengthColumn = 4;
constexpr int kWidthColumn = 5;

// The id that names a platform for the selection: the platforms of different stations may share an id.
std::string platformSelectionKey(const std::string& stationId, const std::string& platformId) {
	return stationId + "\n" + platformId;
}

// The ids in a list that is written with commas. Empty items are dropped.
std::vector<std::string> splitCommaList(const QString& text) {
	std::vector<std::string> result;
	for (const QString& part : text.split(',', Qt::KeepEmptyParts)) {
		const QString trimmed = part.trimmed();
		if (!trimmed.isEmpty())
			result.push_back(trimmed.toStdString());
	}
	return result;
}

QString joinCommaList(const std::vector<std::string>& values) {
	QStringList result;
	for (const std::string& value : values)
		result << QString::fromStdString(value);
	return result.join(", ");
}

// A platform in the model: the index of its station and its place in the platforms of that station.
struct PlatformPlace {
	int station = -1;
	int platform = -1;
};

// The platform in `row` of the table, which lists the platforms of all stations one after the other. The station is -1
// when the row names none.
PlatformPlace platformPlace(const SceneModel& model, int row) {
	int first = 0;
	for (int station = 0; station < static_cast<int>(model.stations.size()); ++station) {
		const int count = static_cast<int>(model.stations[static_cast<std::size_t>(station)].platforms.size());
		if (row >= first && row < first + count)
			return {station, row - first};
		first += count;
	}
	return {};
}

// The name that the Details dock gives a station: its name, or its id when it has none.
QString stationDisplayName(const SceneStation& station) {
	return QString::fromStdString(sceneStationLabel(station));
}

// Chooses the nodes of the platform at `place` from a list of the nodes of the scene. The list offers first the ids of the
// platform that the scene does not have, so that they can be removed, then the nodes on the tracks of the nodes that the
// platforms of the station list, then the others. A node that another platform lists, or that the Details dock gives to
// another station, is offered turned off, because a platform of two stations or two platforms would be a conflict. The
// platform keeps the order of the nodes that stay, and a new node goes to the end. One change is one edit.
void chooseNodes(InfrastructurePanel& panel, const PlatformPlace& place) {
	const SceneModel& model = panel.model();
	const std::size_t stationIndex = static_cast<std::size_t>(place.station);
	const std::size_t platformIndex = static_cast<std::size_t>(place.platform);
	const SceneStation& station = model.stations[stationIndex];
	const ScenePlatform& platform = station.platforms[platformIndex];
	const std::vector<std::string> oldIds = platform.nodeIds;
	// The references into the model are not used after the dialog, which a run or another edit may outlive.
	const QString selectionKey = QString::fromStdString(platformSelectionKey(station.id, platform.id));
	const auto hasNode = [&model](const std::string& id) {
		return std::any_of(model.nodes.begin(), model.nodes.end(), [&id](const SceneNode& node) { return node.id == id; });
	};
	// The station of every node that another platform lists.
	std::map<std::string, QString> otherOwners;
	for (const SceneStation& other : model.stations)
		for (const ScenePlatform& otherPlatform : other.platforms)
			if (&otherPlatform != &platform)
				for (const std::string& nodeId : otherPlatform.nodeIds)
					otherOwners.emplace(nodeId, stationDisplayName(other));
	// The tracks of the nodes that the platforms of the station list.
	std::set<std::string> tracks;
	for (const ScenePlatform& own : station.platforms)
		for (const std::string& nodeId : own.nodeIds)
			for (const SceneNode& node : model.nodes)
				if (node.id == nodeId)
					tracks.insert(node.trackId);
	const std::map<std::string, PreviewStationMembership> memberships = previewStationMemberships(model);

	std::vector<UserPrompts::ListChoice> choices;
	std::set<std::string> missingSeen;
	for (const std::string& id : oldIds)
		if (!hasNode(id) && missingSeen.insert(id).second)
			choices.push_back({QStringLiteral("%1 (missing)").arg(QString::fromStdString(id)), QString::fromStdString(id), true});
	for (const bool onOwnTracks : {true, false}) {
		for (const SceneNode& node : model.nodes) {
			if ((tracks.count(node.trackId) > 0) != onOwnTracks)
				continue;
			QString label = QStringLiteral("%1 (%2, %3 km)")
								.arg(QString::fromStdString(node.id), QString::fromStdString(node.trackId), QString::number(node.xKm, 'f', 3));
			bool enabled = true;
			if (std::find(oldIds.begin(), oldIds.end(), node.id) == oldIds.end()) {
				const auto owner = otherOwners.find(node.id);
				const auto membership = memberships.find(node.id);
				if (owner != otherOwners.end()) {
					enabled = false;
					label += QStringLiteral(": ") + owner->second;
				} else if (membership != memberships.end()
					&& (membership->second.stationId != station.id
						|| (!membership->second.platformId.empty() && membership->second.platformId != platform.id))) {
					enabled = false;
					label += QStringLiteral(": ") + QString::fromStdString(membership->second.name);
				}
			}
			choices.push_back({label, QString::fromStdString(node.id), enabled});
		}
	}

	QStringList checked;
	for (const std::string& id : oldIds)
		checked << QString::fromStdString(id);
	const std::optional<QStringList> answer = panel.prompts().chooseItems(&panel, QStringLiteral("Platform Nodes"),
		QStringLiteral("Nodes of platform '%1' of station '%2'.").arg(QString::fromStdString(platform.id), stationDisplayName(station)),
		choices, checked);
	if (!answer)
		return;
	std::vector<std::string> newIds;
	for (const std::string& id : oldIds)
		if (answer->contains(QString::fromStdString(id)))
			newIds.push_back(id);
	for (const QString& id : *answer)
		if (std::find(newIds.begin(), newIds.end(), id.toStdString()) == newIds.end())
			newIds.push_back(id.toStdString());
	if (newIds == oldIds)
		return;
	panel.setSelectionId(selectionKey);
	panel.edit(QStringLiteral("Edit platform"), [stationIndex, platformIndex, &newIds](SceneModel& edited) {
		edited.stations[stationIndex].platforms[platformIndex].nodeIds = std::move(newIds);
	});
}

// The length or the width in `column` of the platform in `row` is taken into the model.
void commitGeometry(InfrastructurePanel& panel, int row, int column, double value) {
	if (!panel.canEdit() || panel.facetKey() != QStringLiteral("platforms") || !std::isfinite(value)
		|| (column != kLengthColumn && column != kWidthColumn))
		return;
	const PlatformPlace place = platformPlace(panel.model(), row);
	if (place.station < 0)
		return;
	const std::size_t station = static_cast<std::size_t>(place.station);
	const std::size_t index = static_cast<std::size_t>(place.platform);
	const ScenePlatform& platform = panel.model().stations[station].platforms[index];
	const bool length = column == kLengthColumn;
	if (length ? platform.hasLength && platform.lengthM == value : platform.hasWidth && platform.widthM == value)
		return;
	panel.editInPlace(QStringLiteral("Edit platform"), [station, index, length, value](SceneModel& model) {
		ScenePlatform& edited = model.stations[station].platforms[index];
		if (length) {
			edited.hasLength = true;
			edited.lengthM = value;
		} else {
			edited.hasWidth = true;
			edited.widthM = value;
		}
	});
}

// A field for the length or the width of a platform. The model takes the value when the field is stepped or left, and
// not on every key.
QDoubleSpinBox* makeGeometryField(InfrastructurePanel& panel, int row, int column, double value, const char* objectName,
	const QString& toolTip) {
	auto* edit = new CompactDoubleSpinBox(panel.table());
	edit->setObjectName(objectName);
	edit->setAccessibleName(toolTip);
	edit->setToolTip(toolTip);
	edit->setRange(-std::numeric_limits<double>::max(), std::numeric_limits<double>::max());
	edit->setDecimals(std::numeric_limits<double>::max_digits10);
	edit->setSingleStep(1.0);
	edit->setKeyboardTracking(false);
	{
		const QSignalBlocker blocker(edit);
		edit->setValue(value);
	}
	QObject::connect(edit, QOverload<double>::of(&QDoubleSpinBox::valueChanged), &panel,
		[&panel, row, column](double next) { commitGeometry(panel, row, column, next); });
	if (QLineEdit* textEdit = edit->findChild<QLineEdit*>()) {
		QObject::connect(textEdit, &QLineEdit::textEdited, edit,
			[edit] { edit->setProperty(kGeometryEditedProperty, edit->hasAcceptableInput()); });
	}
	QObject::connect(edit, &QAbstractSpinBox::editingFinished, &panel, [&panel, edit, row, column] {
		if (!edit->property(kGeometryEditedProperty).toBool())
			return;
		edit->setProperty(kGeometryEditedProperty, false);
		commitGeometry(panel, row, column, edit->value());
	});
	return edit;
}

// The columns of the minimum dwell of a station: the seconds, empty for none, the reason and the services that keep their own
// dwell, written with commas.
constexpr int kMinimumDwellColumn = 4;
constexpr int kMinimumDwellReasonColumn = 5;
constexpr int kMinimumDwellExceptColumn = 6;
constexpr int kHasAreaColumn = 7;	///< Whether the station has an area of its own for its headways
constexpr int kAreaStartColumn = 8; ///< Start of that area in km
constexpr int kAreaEndColumn = 9;	///< End of that area in km

class StationsFacet final : public ListFacet<SceneStation> {
public:
	StationsFacet()
		: ListFacet("stations", "station", &SceneModel::stations,
			  {"ID", "Name", "Has position", "Position km", "Minimum dwell (s)", "Dwell reason", "Dwell exceptions", "Has area",
				  "Area start km", "Area end km"}) {}

private:
	void fillRow(QTableWidget& table, int row, const SceneStation& station) const override {
		setCell(table, row, 0, QString::fromStdString(station.id));
		setCell(table, row, 1, QString::fromStdString(station.name));
		setFlagCell(table, row, 2, station.hasPosition);
		setCell(table, row, 3, numberText(station.positionKm));
		setCell(table, row, kMinimumDwellColumn, station.hasMinimumDwell ? QString::number(station.minimumDwellSeconds) : QString());
		setCell(table, row, kMinimumDwellReasonColumn, QString::fromStdString(station.minimumDwellReason));
		setCell(table, row, kMinimumDwellExceptColumn, joinCommaList(station.minimumDwellExceptServices));
		const QString dwell = QString::fromStdString(sceneStationMinimumDwellText(station));
		for (const int column : {kMinimumDwellColumn, kMinimumDwellReasonColumn, kMinimumDwellExceptColumn})
			table.item(row, column)->setToolTip(dwell.isEmpty() ? QStringLiteral("Least time that a train stands at a call here, in seconds") : dwell);
		setFlagCell(table, row, kHasAreaColumn, station.hasArea);
		setCell(table, row, kAreaStartColumn, numberText(station.areaStartKm));
		setCell(table, row, kAreaEndColumn, numberText(station.areaEndKm));
	}
	Edit editField(SceneStation& station, int column, const QString& value) const override {
		if (column == 1)
			return setText(value, station.name);
		if (column == 2)
			return setFlag(value, station.hasPosition);
		if (column == 3)
			return setNumber(value, station.positionKm);
		if (column == kMinimumDwellColumn) {
			// An empty cell removes the minimum dwell.
			bool parsed = value.isEmpty();
			const int seconds = parsed ? 0 : value.toInt(&parsed);
			if (!parsed)
				return Edit::Refused;
			if (station.hasMinimumDwell == !value.isEmpty() && station.minimumDwellSeconds == seconds)
				return Edit::Unchanged;
			station.hasMinimumDwell = !value.isEmpty();
			station.minimumDwellSeconds = seconds;
			return Edit::Changed;
		}
		if (column == kMinimumDwellReasonColumn)
			return setText(value, station.minimumDwellReason);
		if (column == kMinimumDwellExceptColumn) {
			std::vector<std::string> services = splitCommaList(value);
			if (services == station.minimumDwellExceptServices)
				return Edit::Unchanged;
			station.minimumDwellExceptServices = std::move(services);
			return Edit::Changed;
		}
		if (column == kHasAreaColumn)
			return setFlag(value, station.hasArea);
		if (column == kAreaStartColumn)
			return setNumber(value, station.areaStartKm);
		if (column == kAreaEndColumn)
			return setNumber(value, station.areaEndKm);
		return Edit::Unchanged;
	}
	// A minimum dwell outside 0 to 86400 s, a reason on more than one line and an exception that names no service are refused.
	QString refusal(const SceneModel& model, int column, const QString& value) const override {
		if (column == kMinimumDwellColumn && !value.isEmpty()
			&& (value.toInt() < 0 || value.toInt() > kMaxStationMinimumDwellSeconds))
			return QStringLiteral("Minimum dwell needs a whole number of seconds from 0 to %1.").arg(kMaxStationMinimumDwellSeconds);
		if (column == kMinimumDwellReasonColumn && (value.contains('\t') || value.contains('\n') || value.contains('\r')))
			return QStringLiteral("A dwell reason cannot hold a tab or a line break.");
		if (column == kMinimumDwellExceptColumn) {
			QStringList unknown;
			for (const std::string& id : splitCommaList(value))
				if (std::none_of(model.services.begin(), model.services.end(), [&id](const SceneService& service) { return service.id == id; }))
					unknown << QString::fromStdString(id);
			if (!unknown.isEmpty())
				return missingIdsText(QStringLiteral("Service"), unknown);
		}
		return {};
	}
	// A station is named after its id.
	SceneStation newItem(const SceneModel&, const std::string& id) const override {
		SceneStation station;
		station.id = id;
		station.name = id;
		return station;
	}
	void rewriteReferences(SceneModel& model, const std::string& oldId, const std::string& newId) const override {
		sceneRewriteStationReferences(model, oldId, newId);
	}
};

class PlatformsFacet final : public InfrastructureFacet {
public:
	QString key() const override { return QStringLiteral("platforms"); }
	Capabilities capabilities() const override { return TrackRowFilter; }
	QStringList columns() const override { return {"Station ID", "Station", "ID", "Nodes", "Length (m)", "Width (m)"}; }

	void fillRows(InfrastructurePanel& panel) override {
		const SceneModel& model = panel.model();
		QTableWidget& table = *panel.table();
		int count = 0;
		for (const SceneStation& station : model.stations)
			count += static_cast<int>(station.platforms.size());
		table.setRowCount(count);
		int row = 0;
		for (const SceneStation& station : model.stations) {
			for (const ScenePlatform& platform : station.platforms) {
				setCell(table, row, 0, QString::fromStdString(station.id));
				setCell(table, row, kStationNameColumn, QString::fromStdString(sceneStationLabel(station)), false);
				setCell(table, row, kPlatformIdColumn, QString::fromStdString(platform.id));
				setCell(table, row, kNodesColumn, joinCommaList(platform.nodeIds), false);
				table.setCellWidget(row, kLengthColumn,
					makeGeometryField(panel, row, kLengthColumn, platform.hasLength ? platform.lengthM : kDefaultPlatformLengthM,
						"platformLengthEdit",
						QStringLiteral("Sets the passenger capacity. Default 100 m.")));
				table.setCellWidget(row, kWidthColumn,
					makeGeometryField(panel, row, kWidthColumn, platform.hasWidth ? platform.widthM : kDefaultPlatformWidthM,
						"platformWidthEdit",
						QStringLiteral("Sets the passenger capacity. Default 2.5 m.")));
				++row;
			}
		}
	}

	// Choose Nodes... sets the nodes of the selected platform from a list, without typing ids.
	std::vector<TaskAction> taskActions() const override {
		return {{QStringLiteral("choosePlatformNodesButton"), QStringLiteral("Choose Nodes..."),
			QStringLiteral("Chooses the nodes of the selected platform from a list.")}};
	}
	void runTaskAction(InfrastructurePanel& panel, int index) override {
		if (index != 0)
			return;
		const PlatformPlace place = platformPlace(panel.model(), panel.table()->currentRow());
		if (place.station >= 0)
			chooseNodes(panel, place);
	}
	// The Nodes cell opens the same list.
	void activateCell(InfrastructurePanel& panel, int row, int column) override {
		if (column == kNodesColumn && row == panel.table()->currentRow())
			panel.runTaskAction(0);
	}

	// A platform is named by its station and its id.
	QString selectionId(const QTableWidget& table, int row) const override {
		const QTableWidgetItem* station = table.item(row, 0);
		const QTableWidgetItem* platform = table.item(row, kPlatformIdColumn);
		if (station && platform)
			return QString::fromStdString(platformSelectionKey(station->text().toStdString(), platform->text().toStdString()));
		return InfrastructureFacet::selectionId(table, row);
	}

	// A platform lies on the tracks of its nodes.
	bool rowOnTrack(const InfrastructurePanel& panel, int row, const std::string& trackId) const override {
		const SceneModel& model = panel.model();
		const PlatformPlace place = platformPlace(model, row);
		if (place.station < 0)
			return false;
		const ScenePlatform& platform = model.stations[static_cast<std::size_t>(place.station)].platforms[static_cast<std::size_t>(place.platform)];
		return std::any_of(platform.nodeIds.begin(), platform.nodeIds.end(), [&model, &trackId](const std::string& nodeId) {
			return std::any_of(model.nodes.begin(), model.nodes.end(),
				[&nodeId, &trackId](const SceneNode& node) { return node.id == nodeId && node.trackId == trackId; });
		});
	}

	void commitCell(InfrastructurePanel& panel, int row, int column) override {
		const PlatformPlace place = platformPlace(panel.model(), row);
		if (place.station < 0)
			return;
		const SceneModel& model = panel.model();
		const std::size_t stationIndex = static_cast<std::size_t>(place.station);
		const std::size_t platformIndex = static_cast<std::size_t>(place.platform);
		const SceneStation& station = model.stations[stationIndex];
		const ScenePlatform& platform = station.platforms[platformIndex];
		const QString value = panel.table()->item(row, column)->text().trimmed();
		if (column == 0) {
			// The platform moves to the station that the text names.
			const std::string targetId = value.toStdString();
			const auto target = std::find_if(model.stations.begin(), model.stations.end(),
				[&targetId](const SceneStation& candidate) { return candidate.id == targetId; });
			if (target == model.stations.end()) {
				panel.refuseEdit(QStringLiteral("Platform Station ID must name an existing station"));
				return;
			}
			if (&*target == &station)
				return;
			const std::string platformId = platform.id;
			if (std::any_of(target->platforms.begin(), target->platforms.end(),
					[&platformId](const ScenePlatform& other) { return other.id == platformId; })) {
				panel.refuseEdit(QStringLiteral("Platform ID already exists on the target station"));
				return;
			}
			const std::string sourceId = station.id;
			const std::size_t targetIndex = static_cast<std::size_t>(target - model.stations.begin());
			panel.setSelectionId(QString::fromStdString(platformSelectionKey(targetId, platformId)));
			panel.edit(QStringLiteral("Edit platform"), [&](SceneModel& edited) {
				std::vector<ScenePlatform>& from = edited.stations[stationIndex].platforms;
				ScenePlatform moved = std::move(from[platformIndex]);
				from.erase(from.begin() + place.platform);
				edited.stations[targetIndex].platforms.push_back(std::move(moved));
				sceneMovePlatformReferences(edited, platformId, sourceId, targetId);
			});
		} else if (column == kPlatformIdColumn) {
			const std::string oldId = platform.id;
			const std::string newId = value.toStdString();
			if (oldId == newId)
				return;
			const bool taken = std::any_of(station.platforms.begin(), station.platforms.end(),
				[&newId](const ScenePlatform& other) { return other.id == newId; });
			if (newId.empty() || taken) {
				panel.refuseEdit(QStringLiteral("IDs must be unique and not empty"));
				return;
			}
			const std::string stationId = station.id;
			panel.setSelectionId(QString::fromStdString(platformSelectionKey(stationId, newId)));
			panel.edit(QStringLiteral("Rename platform"), [&](SceneModel& edited) {
				edited.stations[stationIndex].platforms[platformIndex].id = newId;
				sceneRewritePlatformReferences(edited, stationId, oldId, newId);
			});
		} else if (column == kNodesColumn) {
			std::vector<std::string> nodes = splitCommaList(value);
			if (platform.nodeIds == nodes)
				return;
			QStringList unknown;
			for (const std::string& nodeId : nodes)
				if (std::none_of(model.nodes.begin(), model.nodes.end(), [&nodeId](const SceneNode& node) { return node.id == nodeId; }))
					unknown << QString::fromStdString(nodeId);
			if (!unknown.isEmpty()) {
				panel.refuseEdit(missingIdsText(QStringLiteral("Node"), unknown));
				return;
			}
			panel.edit(QStringLiteral("Edit platform"),
				[&](SceneModel& edited) { edited.stations[stationIndex].platforms[platformIndex].nodeIds = std::move(nodes); });
		}
	}

	// A platform goes to the first station.
	void add(InfrastructurePanel& panel) override {
		const SceneModel& model = panel.model();
		if (model.stations.empty()) {
			panel.showStatus(QStringLiteral("Add a station before adding a platform"));
			return;
		}
		const std::string id = sceneUniqueInfrastructureId(model, "platform", "platforms");
		panel.setSelectionId(QString::fromStdString(platformSelectionKey(model.stations.front().id, id)));
		panel.edit(QStringLiteral("Add platform"), [&id](SceneModel& edited) { edited.stations.front().platforms.push_back({id, {}}); });
	}

	void remove(InfrastructurePanel& panel) override {
		const PlatformPlace place = platformPlace(panel.model(), panel.table()->currentRow());
		if (place.station < 0)
			return;
		const std::size_t stationIndex = static_cast<std::size_t>(place.station);
		const SceneStation& station = panel.model().stations[stationIndex];
		const std::string id = station.platforms[static_cast<std::size_t>(place.platform)].id;
		if (id.empty())
			return;
		panel.deleteRow(QString::fromStdString(id), sceneDirectDeleteConsumers(panel.model(), "platforms", id, station.id),
			QStringLiteral("Delete platform"), [stationIndex, place](SceneModel& edited) {
				std::vector<ScenePlatform>& platforms = edited.stations[stationIndex].platforms;
				platforms.erase(platforms.begin() + place.platform);
			});
	}

	// A number field that has been typed in and not left yet takes its value into the model.
	void commitPendingEdits(InfrastructurePanel& panel) override {
		QTableWidget& table = *panel.table();
		std::vector<std::tuple<int, int, double>> pending;
		for (int row = 0; row < table.rowCount(); ++row) {
			for (const int column : {kLengthColumn, kWidthColumn}) {
				auto* edit = qobject_cast<QDoubleSpinBox*>(table.cellWidget(row, column));
				if (!hasEditorFocus(edit) || !edit->property(kGeometryEditedProperty).toBool())
					continue;
				edit->setProperty(kGeometryEditedProperty, false);
				edit->interpretText();
				pending.emplace_back(row, column, edit->value());
			}
		}
		for (const auto& [row, column, value] : pending)
			commitGeometry(panel, row, column, value);
	}
};

class StationBoundariesFacet final : public SectionRowsFacet<SceneStationBoundary> {
public:
	StationBoundariesFacet()
		: SectionRowsFacet("station_boundaries", "station boundary", &SceneModel::stationBoundaries, {"Entrance", "Exit", "Direction"}) {}

private:
	void fillRow(InfrastructurePanel& panel, const SceneSectionInventory& inventory, int row,
		const SceneStationBoundary& boundary) const override {
		addSectionCombo(panel, inventory, row, 0, boundary.entranceBlock, "boundaryEntranceCombo",
			storeIn(&SceneStationBoundary::entranceBlock));
		// Choosing no exit clears the flag and the section together.
		addSectionCombo(
			panel, inventory, row, 1, boundary.hasExitBlock ? boundary.exitBlock : std::string(), "boundaryExitCombo",
			[](SceneStationBoundary& item, const std::string& section) {
				const bool hasExit = !section.empty();
				if (item.hasExitBlock == hasExit && (!hasExit || item.exitBlock == section))
					return false;
				item.hasExitBlock = hasExit;
				item.exitBlock = hasExit ? section : std::string();
				return true;
			},
			true, QStringLiteral("(none)"));
		setFlagCell(*panel.table(), row, 2, boundary.direction);
	}
	std::string rowTitle(const SceneStationBoundary& boundary) const override { return boundary.entranceBlock; }
	Edit editField(SceneStationBoundary& boundary, int column, const QString& value) const override {
		return column == 2 ? setFlag(value, boundary.direction) : Edit::Unchanged;
	}
};

} // namespace

std::vector<std::unique_ptr<InfrastructureFacet>> makeStationFacets() {
	std::vector<std::unique_ptr<InfrastructureFacet>> facets;
	facets.push_back(std::make_unique<StationsFacet>());
	facets.push_back(std::make_unique<PlatformsFacet>());
	facets.push_back(std::make_unique<StationBoundariesFacet>());
	return facets;
}
