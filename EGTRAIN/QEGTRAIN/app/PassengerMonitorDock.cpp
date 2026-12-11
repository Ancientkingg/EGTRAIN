#include "app/PassengerMonitorDock.h"

#include "widgets/EditorLayout.h"

#include <QCheckBox>
#include <QDockWidget>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace {

QString text(const std::string& value) {
	return QString::fromStdString(value);
}

QString clockText(int seconds) {
	return text(passengerClockText(seconds));
}

// A passenger as the lists and the title name it: "Marie Le Goff (15:1)", with the ID because names are not unique, or the ID
// alone while the name is not known.
QString passengerLabel(const std::string& name, const std::string& id) {
	return name.empty() ? text(id) : QStringLiteral("%1 (%2)").arg(text(name), text(id));
}

// The platform as a short name: "2" for "Guingamp.platform.2", and any other ID as it is.
QString platformText(const std::string& platform) {
	static const std::string separator = ".platform.";
	const std::size_t at = platform.rfind(separator);
	return text(at == std::string::npos ? platform : platform.substr(at + separator.size()));
}

QString whereText(const MonitoredPassenger& passenger) {
	const QString station = text(passenger.station);
	switch (passenger.where) {
		case PassengerWhere::NotEntered:
			return QStringLiteral("Not in the network yet");
		case PassengerWhere::Waiting:
			if (station.isEmpty())
				return QStringLiteral("Waiting");
			return passenger.platform.empty() ? QStringLiteral("Waiting at %1").arg(station)
											  : QStringLiteral("Waiting at %1, platform %2").arg(station, platformText(passenger.platform));
		case PassengerWhere::Held:
			return station.isEmpty() ? QStringLiteral("Held at the station entrance") : QStringLiteral("Held at the entrance of %1").arg(station);
		case PassengerWhere::OnBoard:
			return passenger.train.empty() ? QStringLiteral("On board") : QStringLiteral("On board %1").arg(text(passenger.train));
		case PassengerWhere::Arrived:
			return passenger.arrived >= 0 ? QStringLiteral("Arrived at %1 at %2").arg(station, clockText(passenger.arrived))
										  : QStringLiteral("Arrived at %1").arg(station);
		case PassengerWhere::GaveUp:
			return QStringLiteral("Gave up at %1: no route to the destination").arg(station);
		case PassengerWhere::Unknown:
			break;
	}
	return QStringLiteral("Not in this run");
}

QString trainText(const MonitoredPassenger& passenger) {
	if (passenger.train.empty())
		return QStringLiteral("-");
	if (passenger.where == PassengerWhere::OnBoard)
		return QStringLiteral("Rides %1").arg(text(passenger.train));
	if (passenger.where == PassengerWhere::Waiting || passenger.where == PassengerWhere::Held)
		return QStringLiteral("Waits for %1").arg(text(passenger.train));
	return QStringLiteral("-");
}

QString journeyText(const MonitoredPassenger& passenger) {
	if (passenger.origin.empty() && passenger.destination.empty())
		return QStringLiteral("-");
	QString journey = QStringLiteral("%1 to %2").arg(text(passenger.origin), text(passenger.destination));
	if (!passenger.activity.empty())
		journey += QStringLiteral(", ") + text(passenger.activity);
	return journey;
}

// How late the passenger is against its first plan: "+3:40" late, "-0:20" early, or "on time".
QString lateText(int seconds) {
	return seconds == 0 ? QStringLiteral("on time") : text(signedDurationText(seconds));
}

QString arrivalText(const MonitoredPassenger& passenger) {
	const PassengerArrivalForecast forecast = passengerArrivalForecast(passenger);
	if (forecast.planned < 0 && forecast.predicted < 0)
		return QStringLiteral("-");
	QString arrival = QStringLiteral("Planned %1, ").arg(forecast.planned >= 0 ? clockText(forecast.planned) : QStringLiteral("unknown"));
	if (forecast.actual)
		arrival += QStringLiteral("arrived %1").arg(clockText(forecast.predicted));
	else if (passenger.where == PassengerWhere::GaveUp)
		arrival += QStringLiteral("no arrival");
	else if (forecast.predicted >= 0)
		arrival += QStringLiteral("predicted %1").arg(clockText(forecast.predicted));
	else
		arrival += QStringLiteral("predicted unknown");
	if (forecast.known())
		arrival += QStringLiteral(" (%1)").arg(lateText(forecast.difference()));
	return arrival;
}

// The column "Late by" of the pinned passengers: the predicted arrival against the planned one, or "-" while either is unknown.
QString lateCell(const MonitoredPassenger& passenger) {
	const PassengerArrivalForecast forecast = passengerArrivalForecast(passenger);
	return forecast.known() ? lateText(forecast.difference()) : QStringLiteral("-");
}

QString timesText(int from, int to) {
	if (from < 0 && to < 0)
		return QStringLiteral("-");
	return clockText(from) + QChar(0x2013) + clockText(to);
}

// A planned time with the predicted one where it differs, as "07:38:05 (+0:20)".
QString plannedText(int planned, int predicted) {
	if (planned < 0)
		return predicted >= 0 ? clockText(predicted) : QStringLiteral("-");
	if (predicted < 0 || predicted == planned)
		return clockText(planned);
	return QStringLiteral("%1 (%2)").arg(clockText(planned), text(signedDurationText(predicted - planned)));
}

// A leg in one line: the train, where it is boarded and left, and the planned times, with the predicted ones where they differ.
QString legLine(const PassengerLegView& leg) {
	QString line = QStringLiteral("%1: %2 to %3, %4").arg(text(leg.train), text(leg.from), text(leg.to), timesText(leg.plannedDeparture, leg.plannedArrival));
	if (leg.predictedDeparture >= 0 && (leg.predictedDeparture != leg.plannedDeparture || leg.predictedArrival != leg.plannedArrival))
		line += QStringLiteral(" (predicted %1)").arg(timesText(leg.predictedDeparture, leg.predictedArrival));
	return line;
}

bool isPlan(PassengerEventKind kind) {
	return kind == PassengerEventKind::Planned || kind == PassengerEventKind::Replanned || kind == PassengerEventKind::Switched;
}

// A table of rows to read and select. Each column is as wide as its texts up to kMaxColumnPixels, except `stretched`, which takes the
// rest of the width. Longer texts, such as long passenger IDs, are elided in the middle, and the tooltip of a cell gives them whole.
constexpr int kMaxColumnPixels = 160;

QTableWidget* makeTable(const QStringList& headers, const QString& name, int stretched, QWidget* parent) {
	auto* table = new QTableWidget(0, static_cast<int>(headers.size()), parent);
	table->setObjectName(name);
	table->setHorizontalHeaderLabels(headers);
	table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	table->setSelectionBehavior(QAbstractItemView::SelectRows);
	table->setSelectionMode(QAbstractItemView::SingleSelection);
	table->verticalHeader()->hide();
	table->horizontalHeader()->setHighlightSections(false);
	table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
	table->horizontalHeader()->setSectionResizeMode(stretched, QHeaderView::Stretch);
	table->horizontalHeader()->setMaximumSectionSize(kMaxColumnPixels);
	table->setTextElideMode(Qt::ElideMiddle);
	table->setAlternatingRowColors(true);
	table->setTabKeyNavigation(false);
	table->setWordWrap(false);
	return table;
}

// The height of a table with its header and this many rows.
int tableHeight(const QTableWidget& table, int rows) {
	return table.horizontalHeader()->sizeHint().height() + rows * table.verticalHeader()->defaultSectionSize() + 2 * table.frameWidth()
		+ table.horizontalScrollBar()->sizeHint().height();
}

void setRow(QTableWidget* table, int row, const QStringList& cells, const QString& id) {
	for (int column = 0; column < cells.size(); ++column) {
		auto* item = new QTableWidgetItem(cells[column]);
		item->setData(Qt::UserRole, id);
		item->setToolTip(cells[column]);
		table->setItem(row, column, item);
	}
}

} // namespace

PassengerMonitorDock::PassengerMonitorDock(QMainWindow* window) : QObject(window) {
	m_dock = new QDockWidget(QStringLiteral("Passenger Monitor"), window);
	m_dock->setObjectName(QStringLiteral("passengerMonitorDock"));
	m_dock->setAllowedAreas(Qt::AllDockWidgetAreas);
	auto* container = new QWidget(m_dock);
	auto* layout = new QVBoxLayout(container);

	auto* searchRow = new QHBoxLayout();
	m_searchEdit = new QLineEdit(container);
	m_searchEdit->setObjectName(QStringLiteral("passengerSearchEdit"));
	m_searchEdit->setPlaceholderText(QStringLiteral("Name, ID, station or state"));
	m_searchEdit->setAccessibleName(QStringLiteral("Find passengers"));
	m_searchEdit->setClearButtonEnabled(true);
	QStringList states;
	for (const std::string& word : passengerStateWords())
		states << text(word);
	m_searchEdit->setToolTip(QStringLiteral("Part of a name, an ID, an origin or a destination, or one of these states: %1. Lists at most %2 passengers.")
			.arg(states.join(QStringLiteral(", ")))
			.arg(kPassengerSearchLimit));
	m_findButton = new QPushButton(QStringLiteral("Find"), container);
	m_findButton->setObjectName(QStringLiteral("passengerSearchButton"));
	searchRow->addWidget(m_searchEdit, 1);
	searchRow->addWidget(m_findButton);
	layout->addLayout(searchRow);
	m_matchesLabel = EditorLayout::wrappedLabel(QString(), container);
	m_matchesLabel->setObjectName(QStringLiteral("passengerMatchesLabel"));
	m_matchesLabel->hide();
	layout->addWidget(m_matchesLabel);
	m_matches = makeTable({QStringLiteral("Passenger"), QStringLiteral("Where"), QStringLiteral("Journey")}, QStringLiteral("passengerMatchesTable"), 2, container);
	m_matches->setMaximumHeight(tableHeight(*m_matches, 6));
	m_matches->hide();
	layout->addWidget(m_matches);

	m_pinnedHeading = new QLabel(QStringLiteral("Pinned"), container);
	m_pinnedHeading->setObjectName(QStringLiteral("passengerPinnedHeading"));
	m_pinnedHeading->hide();
	layout->addWidget(m_pinnedHeading);
	m_pinnedTable = makeTable({QStringLiteral("Passenger"), QStringLiteral("Where"), QStringLiteral("Late by")}, QStringLiteral("passengerPinnedTable"), 1, container);
	m_pinnedTable->horizontalHeaderItem(2)->setToolTip(
		QStringLiteral("The predicted arrival at the destination against the planned one: +3:40 is late, -0:20 early"));
	m_pinnedTable->setMaximumHeight(tableHeight(*m_pinnedTable, 4));
	m_pinnedTable->hide();
	layout->addWidget(m_pinnedTable);

	m_hint = EditorLayout::wrappedLabel(QStringLiteral("Click a passenger on a platform, list the passengers of a station card or a train, "
													   "or find passengers above."),
		container);
	m_hint->setObjectName(QStringLiteral("passengerMonitorHint"));
	layout->addWidget(m_hint);

	m_details = new QWidget(container);
	auto* details = new QVBoxLayout(m_details);
	details->setContentsMargins(0, 0, 0, 0);
	auto* titleRow = new QHBoxLayout();
	m_title = EditorLayout::sectionHeading(QString(), m_details);
	m_title->setObjectName(QStringLiteral("passengerMonitorTitle"));
	m_pinButton = new QPushButton(QStringLiteral("Pin"), m_details);
	m_pinButton->setObjectName(QStringLiteral("passengerPinButton"));
	m_pinButton->setToolTip(QStringLiteral("Keep the passenger in the list of pinned passengers to compare it with others"));
	m_follow = new QCheckBox(QStringLiteral("Follow"), m_details);
	m_follow->setObjectName(QStringLiteral("passengerFollowCheck"));
	m_follow->setToolTip(QStringLiteral("Keep the passenger marked and in view: its figure on the platform, or the train it rides"));
	titleRow->addWidget(m_title, 1);
	titleRow->addWidget(m_pinButton);
	titleRow->addWidget(m_follow);
	details->addLayout(titleRow);
	auto* form = new QFormLayout();
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	const auto field = [this, form](const QString& label, const QString& name) {
		QLabel* value = EditorLayout::wrappedLabel(QString(), m_details);
		value->setObjectName(name);
		value->setTextInteractionFlags(Qt::TextSelectableByMouse);
		form->addRow(label, value);
		return value;
	};
	m_journey = field(QStringLiteral("Journey:"), QStringLiteral("passengerJourneyLabel"));
	m_where = field(QStringLiteral("Where:"), QStringLiteral("passengerWhereLabel"));
	m_train = field(QStringLiteral("Train:"), QStringLiteral("passengerTrainLabel"));
	m_entered = field(QStringLiteral("Entered:"), QStringLiteral("passengerEnteredLabel"));
	m_arrival = field(QStringLiteral("Arrival:"), QStringLiteral("passengerArrivalLabel"));
	m_arrival->setToolTip(QStringLiteral("The planned arrival of the first plan, the predicted arrival of the current plan, and how much later "
										 "it is in minutes and seconds"));
	details->addLayout(form);
	m_tabs = new QTabWidget(m_details);
	m_tabs->setObjectName(QStringLiteral("passengerMonitorTabs"));
	m_plan = makeTable({QStringLiteral("Train"), QStringLiteral("From"), QStringLiteral("Departs"), QStringLiteral("To"), QStringLiteral("Arrives")},
		QStringLiteral("passengerPlanTable"), 0, m_tabs);
	m_plan->horizontalHeaderItem(2)->setToolTip(QStringLiteral("Planned departure, and how much later the passenger expects it"));
	m_plan->horizontalHeaderItem(4)->setToolTip(QStringLiteral("Planned arrival, and how much later the passenger expects it"));
	m_plan->setSelectionMode(QAbstractItemView::NoSelection);
	m_history = new QTreeWidget(m_tabs);
	m_history->setObjectName(QStringLiteral("passengerHistoryTree"));
	m_history->setColumnCount(2);
	m_history->setHeaderLabels({QStringLiteral("Time"), QStringLiteral("Event")});
	m_history->setRootIsDecorated(true);
	m_history->setUniformRowHeights(true);
	m_history->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	m_history->header()->setStretchLastSection(true);
	m_tabs->addTab(m_plan, QStringLiteral("Plan"));
	m_tabs->addTab(m_history, QStringLiteral("History"));
	details->addWidget(m_tabs, 1);
	m_details->hide();
	layout->addWidget(m_details, 1);

	auto* footer = new QHBoxLayout();
	m_status = EditorLayout::wrappedLabel(QString(), container);
	m_status->setObjectName(QStringLiteral("passengerMonitorStatus"));
	m_exportButton = new QPushButton(QStringLiteral("Export CSV..."), container);
	m_exportButton->setObjectName(QStringLiteral("passengerExportButton"));
	m_exportButton->setToolTip(QStringLiteral("Write the history of the passenger to a CSV file, one row per event"));
	footer->addWidget(m_status, 1);
	footer->addWidget(m_exportButton);
	layout->addLayout(footer);
	layout->addStretch(0);
	m_dock->setWidget(container);
	window->addDockWidget(Qt::RightDockWidgetArea, m_dock);
	m_dock->hide();

	connect(m_searchEdit, &QLineEdit::returnPressed, this, &PassengerMonitorDock::search);
	connect(m_findButton, &QPushButton::clicked, this, &PassengerMonitorDock::search);
	const auto showSelected = [this](const QTableWidget* table) {
		const QList<QTableWidgetItem*> selected = table->selectedItems();
		if (!selected.isEmpty())
			showPassenger(selected.front()->data(Qt::UserRole).toString().toStdString(), false);
	};
	connect(m_matches, &QTableWidget::itemSelectionChanged, this, [this, showSelected] { showSelected(m_matches); });
	connect(m_pinnedTable, &QTableWidget::itemSelectionChanged, this, [this, showSelected] { showSelected(m_pinnedTable); });
	connect(m_pinButton, &QPushButton::clicked, this, [this] {
		if (std::find(m_pinned.begin(), m_pinned.end(), m_shown) != m_pinned.end())
			unpin(m_shown);
		else
			pin(m_shown);
	});
	connect(m_follow, &QCheckBox::toggled, this, &PassengerMonitorDock::followChanged);
	connect(m_exportButton, &QPushButton::clicked, this, &PassengerMonitorDock::exportRequested);
	updateButtons();
}

std::vector<std::string> PassengerMonitorDock::watchedPassengers() const {
	std::vector<std::string> ids;
	if (!m_shown.empty())
		ids.push_back(m_shown);
	for (const std::string& id : m_pinned)
		if (ids.size() < kWatchLimit && std::find(ids.begin(), ids.end(), id) == ids.end())
			ids.push_back(id);
	return ids;
}

const MonitoredPassenger* PassengerMonitorDock::shownData() const {
	const auto found = std::find_if(m_data.begin(), m_data.end(), [this](const MonitoredPassenger& passenger) { return passenger.id == m_shown; });
	return found == m_data.end() ? nullptr : &*found;
}

bool PassengerMonitorDock::following() const {
	return m_follow->isChecked();
}

void PassengerMonitorDock::showPassenger(const std::string& id, bool reveal) {
	if (reveal) {
		m_dock->show();
		m_dock->raise();
	}
	if (id == m_shown)
		return;
	m_shown = id;
	refreshDetails();
	refreshPinned();
	selectShownMatch();
	emit watchedChanged();
}

void PassengerMonitorDock::selectShownMatch() {
	// The row of the passenger shown is selected, and no other, so that a click on any other row shows its passenger.
	const QSignalBlocker blocker(m_matches);
	const QString id = text(m_shown);
	for (int row = 0; row < m_matches->rowCount(); ++row)
		if (!m_shown.empty() && m_matches->item(row, 0) && m_matches->item(row, 0)->data(Qt::UserRole).toString() == id) {
			m_matches->selectRow(row);
			return;
		}
	m_matches->clearSelection();
}

bool PassengerMonitorDock::pin(const std::string& id) {
	if (id.empty())
		return false;
	if (std::find(m_pinned.begin(), m_pinned.end(), id) != m_pinned.end())
		return true;
	if (m_pinned.size() >= kPinLimit)
		return false;
	m_pinned.push_back(id);
	refreshPinned();
	updateButtons();
	emit watchedChanged();
	return true;
}

void PassengerMonitorDock::unpin(const std::string& id) {
	const auto found = std::find(m_pinned.begin(), m_pinned.end(), id);
	if (found == m_pinned.end())
		return;
	m_pinned.erase(found);
	refreshPinned();
	updateButtons();
	emit watchedChanged();
}

void PassengerMonitorDock::setPassengers(const std::vector<MonitoredPassenger>& passengers, const QString& status) {
	m_data = passengers;
	m_status->setText(status);
	refreshDetails();
	refreshPinned();
}

void PassengerMonitorDock::listPassengers(const PassengerQuery& query, const QString& title) {
	m_dock->show();
	m_dock->raise();
	m_listTitle = title;
	m_matchesLabel->setText(title + QStringLiteral(": searching"));
	m_matchesLabel->show();
	emit searchRequested(query, ++m_request);
}

void PassengerMonitorDock::search() {
	const QString words = m_searchEdit->text().trimmed();
	if (words.isEmpty())
		return;
	PassengerQuery query;
	query.text = words.toStdString();
	listPassengers(query, QStringLiteral("Found for \"%1\"").arg(words));
}

void PassengerMonitorDock::showSearchResult(const PassengerSearchResult& result) {
	if (result.request != m_request)
		return;
	const QSignalBlocker blocker(m_matches);
	m_matches->setRowCount(0);
	if (result.historyMissing) {
		m_matchesLabel->setText(QStringLiteral("%1: the run kept no passenger history, so its passengers cannot be listed").arg(m_listTitle));
		m_matches->hide();
		return;
	}
	if (result.total == 0)
		m_matchesLabel->setText(QStringLiteral("%1: no passengers").arg(m_listTitle));
	else if (result.total > result.matches.size())
		m_matchesLabel->setText(QStringLiteral("%1: the first %2 of %3 passengers").arg(m_listTitle).arg(result.matches.size()).arg(result.total));
	else
		m_matchesLabel->setText(QStringLiteral("%1: %2 %3").arg(m_listTitle).arg(result.total).arg(result.total == 1 ? QStringLiteral("passenger") : QStringLiteral("passengers")));
	m_matches->setRowCount(static_cast<int>(result.matches.size()));
	for (int row = 0; row < m_matches->rowCount(); ++row) {
		const PassengerMatch& match = result.matches[static_cast<std::size_t>(row)];
		MonitoredPassenger where;
		where.where = match.where;
		where.station = match.station;
		where.train = match.train;
		where.origin = match.origin;
		where.destination = match.destination;
		setRow(m_matches, row, {passengerLabel(match.name, match.id), whereText(where), journeyText(where)}, text(match.id));
	}
	m_matches->setVisible(!result.matches.empty());
	selectShownMatch();
}

void PassengerMonitorDock::showSearchUnavailable(const QString& reason) {
	m_matchesLabel->setText(reason);
	m_matchesLabel->show();
	m_matches->setRowCount(0);
	m_matches->hide();
}

void PassengerMonitorDock::clear() {
	const bool watched = !m_shown.empty() || !m_pinned.empty();
	m_shown.clear();
	m_pinned.clear();
	m_searchEdit->clear();
	forgetRun();
	if (watched)
		emit watchedChanged();
}

void PassengerMonitorDock::forgetRun() {
	m_data.clear();
	++m_request;
	m_listTitle.clear();
	m_matchesLabel->clear();
	m_matchesLabel->hide();
	{
		const QSignalBlocker blocker(m_matches);
		m_matches->setRowCount(0);
	}
	m_matches->hide();
	m_status->clear();
	stopFollowing();
	// What the tables and the history show belongs to the run that goes: the next one fills them again.
	m_planShown.clear();
	m_plan->setRowCount(0);
	m_historyShown.clear();
	m_history->clear();
	refreshDetails();
	refreshPinned();
}

void PassengerMonitorDock::stopFollowing() {
	const QSignalBlocker blocker(m_follow);
	m_follow->setChecked(false);
}

void PassengerMonitorDock::refreshDetails() {
	m_hint->setVisible(m_shown.empty());
	m_details->setVisible(!m_shown.empty());
	updateButtons();
	if (m_shown.empty())
		return;
	const MonitoredPassenger* passenger = shownData();
	m_title->setText(QStringLiteral("Passenger %1").arg(passengerLabel(passenger ? passenger->name : std::string(), m_shown)));
	if (passenger == nullptr) {
		for (QLabel* label : {m_journey, m_train, m_entered, m_arrival})
			label->setText(QStringLiteral("-"));
		m_where->setText(QStringLiteral("Waiting for the run to show the passenger"));
	} else {
		m_journey->setText(journeyText(*passenger));
		m_where->setText(whereText(*passenger));
		m_train->setText(trainText(*passenger));
		m_entered->setText(passenger->entered >= 0 ? clockText(passenger->entered) : QStringLiteral("Not yet"));
		m_arrival->setText(arrivalText(*passenger));
	}

	// The plan and the history are built again when what they show changes, the passenger included.
	QStringList plan{text(m_shown)};
	if (passenger != nullptr)
		for (const PassengerLegView& leg : passenger->legs)
			plan << text(leg.train) << text(leg.from) << plannedText(leg.plannedDeparture, leg.predictedDeparture) << text(leg.to)
				 << plannedText(leg.plannedArrival, leg.predictedArrival);
	if (plan != m_planShown) {
		m_planShown = plan;
		m_plan->setRowCount(static_cast<int>((plan.size() - 1) / 5));
		for (int row = 0; row < m_plan->rowCount(); ++row) {
			setRow(m_plan, row, plan.mid(1 + row * 5, 5), text(m_shown));
			// The tooltip of a time gives the planned and the predicted time in full.
			const PassengerLegView& leg = passenger->legs[static_cast<std::size_t>(row)];
			m_plan->item(row, 2)->setToolTip(QStringLiteral("Planned %1, predicted %2").arg(clockText(leg.plannedDeparture), clockText(leg.predictedDeparture)));
			m_plan->item(row, 4)->setToolTip(QStringLiteral("Planned %1, predicted %2").arg(clockText(leg.plannedArrival), clockText(leg.predictedArrival)));
		}
	}

	QStringList history{text(m_shown)};
	if (passenger != nullptr)
		for (const PassengerEventView& event : passenger->events) {
			history << text(describePassengerEvent(event)) << QString::number(event.legs.size());
			for (const PassengerLegView& leg : event.legs)
				history << legLine(leg);
		}
	if (history != m_historyShown) {
		m_historyShown = history;
		m_history->clear();
		if (passenger != nullptr) {
			QTreeWidgetItem* latestPlan = nullptr;
			const auto addLine = [](QTreeWidgetItem* parent, const QString& line) {
				auto* child = new QTreeWidgetItem(parent, {QString(), line});
				child->setToolTip(1, line);
			};
			for (std::size_t at = 0; at < passenger->events.size(); ++at) {
				const PassengerEventView& event = passenger->events[at];
				// the words of the event without the time in front, which has a column of its own
				const QString words = text(describePassengerEvent(event)).section(QLatin1Char(' '), 1);
				auto* item = new QTreeWidgetItem(m_history, {clockText(event.time), words});
				item->setToolTip(1, words);
				if (!isPlan(event.kind))
					continue;
				for (const PassengerLegView& leg : event.legs)
					addLine(item, legLine(leg));
				const std::vector<PassengerLegView> before = event.kind == PassengerEventKind::Planned ? std::vector<PassengerLegView>()
																									   : legsBefore(passenger->events, at);
				if (!before.empty()) {
					auto* group = new QTreeWidgetItem(item, {QString(), QStringLiteral("Before this plan:")});
					for (const PassengerLegView& leg : before)
						addLine(group, legLine(leg));
					group->setExpanded(true);
				}
				latestPlan = item;
			}
			// The plan of the moment is open; the earlier ones open with a click.
			if (latestPlan != nullptr)
				latestPlan->setExpanded(true);
			m_history->scrollToBottom();
		}
	}
	if (passenger != nullptr && !passenger->historyKept)
		m_tabs->setTabToolTip(1, QStringLiteral("The run keeps no passenger history (Passengers, General, Visualize real-time journey details)"));
	else
		m_tabs->setTabToolTip(1, QString());
}

void PassengerMonitorDock::refreshPinned() {
	m_pinnedHeading->setVisible(!m_pinned.empty());
	m_pinnedTable->setVisible(!m_pinned.empty());
	QStringList cells;
	for (const std::string& id : m_pinned) {
		const auto found = std::find_if(m_data.begin(), m_data.end(), [&id](const MonitoredPassenger& passenger) { return passenger.id == id; });
		const bool known = found != m_data.end();
		cells << passengerLabel(known ? found->name : std::string(), id) << (known ? whereText(*found) : QStringLiteral("-"))
			  << (known ? lateCell(*found) : QStringLiteral("-"));
	}
	const QSignalBlocker blocker(m_pinnedTable);
	// A frame that changed nothing in the table leaves it as it is.
	if (cells != m_pinnedShown) {
		m_pinnedShown = cells;
		m_pinnedTable->setRowCount(static_cast<int>(m_pinned.size()));
		for (int row = 0; row < m_pinnedTable->rowCount(); ++row)
			setRow(m_pinnedTable, row, cells.mid(row * 3, 3), text(m_pinned[static_cast<std::size_t>(row)]));
	}
	const auto shown = std::find(m_pinned.begin(), m_pinned.end(), m_shown);
	if (shown == m_pinned.end())
		m_pinnedTable->clearSelection();
	else
		m_pinnedTable->selectRow(static_cast<int>(shown - m_pinned.begin()));
}

void PassengerMonitorDock::updateButtons() {
	const bool pinned = std::find(m_pinned.begin(), m_pinned.end(), m_shown) != m_pinned.end();
	m_pinButton->setText(pinned ? QStringLiteral("Unpin") : QStringLiteral("Pin"));
	m_pinButton->setEnabled(!m_shown.empty() && (pinned || m_pinned.size() < kPinLimit));
	const MonitoredPassenger* passenger = shownData();
	m_exportButton->setEnabled(passenger != nullptr && !passenger->events.empty());
	m_follow->setEnabled(!m_shown.empty());
}
