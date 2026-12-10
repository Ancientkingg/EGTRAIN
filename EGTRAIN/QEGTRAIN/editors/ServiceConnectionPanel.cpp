#include "editors/ServiceConnectionPanel.h"

#include "editors/EditorHelpers.h"
#include "editors/ServiceConnectionSettingsPanel.h"
#include "scene/RollingStockConnections.h"
#include "scene/SceneIds.h"
#include "widgets/ChoiceComboBox.h"
#include "widgets/EditorLayout.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <optional>
#include <string>

namespace {

// The service of the scene with the id, or null.
const SceneService* findService(const SceneModel& model, const std::string& id) {
	const auto found = std::find_if(model.services.begin(), model.services.end(), [&id](const SceneService& service) { return service.id == id; });
	return found != model.services.end() ? &*found : nullptr;
}

// The occurrences as the field shows them, such as "1, 3".
QString occurrencesText(const std::vector<int>& occurrences) {
	QStringList parts;
	for (const int occurrence : occurrences)
		parts << QString::number(occurrence);
	return parts.join(QStringLiteral(", "));
}

// The occurrences of the text of the field, or nothing when a part is not a whole number. An empty text gives none.
std::optional<std::vector<int>> parseOccurrences(const QString& text) {
	std::vector<int> occurrences;
	for (const QString& part : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
		bool ok = false;
		const int occurrence = part.trimmed().toInt(&ok);
		if (!ok)
			return std::nullopt;
		occurrences.push_back(occurrence);
	}
	return occurrences;
}

/// Whether this component contains a link of the connection at index.
bool containsConnection(const SceneRollingStockComponent& component, const std::vector<SceneRollingStockLink>& links,
	std::size_t index) {
	return std::any_of(component.links.begin(), component.links.end(), [&](std::size_t link) { return links[link].connection == index; });
}

/// The connection's own time or the longest applicable default when its occurrences have different component kinds.
int connectionMinimumSeconds(const SceneModel& model, const SceneRollingStockConnection& connection) {
	const auto links = sceneRollingStockLinks(model, model.settings.hasDuration ? model.settings.durationSeconds : 0.0);
	const auto components = sceneRollingStockComponents(model, links);
	const auto index = static_cast<std::size_t>(&connection - model.rollingStockConnections.data());
	int seconds = -1;
	for (const auto& component : components) {
		if (containsConnection(component, links, index))
			seconds = std::max(seconds, sceneConnectionTurnaroundSeconds(model, connection, component.kind));
	}
	return seconds >= 0 ? seconds : sceneConnectionTurnaroundSeconds(model, connection);
}

/// One row per connection, showing each distinct component kind and its shared minimum time.
QString connectionText(const SceneModel& model, std::size_t index, const std::vector<SceneRollingStockLink>& links,
	const std::vector<SceneRollingStockComponent>& components) {
	const auto& connection = model.rollingStockConnections[index];
	QStringList descriptions;
	const auto describe = [&](SceneRollingStockComponent::Kind kind, int seconds) {
		const QString action = kind == SceneRollingStockComponent::Kind::Split ? QStringLiteral("decouples into")
			: kind == SceneRollingStockComponent::Kind::Join				   ? QStringLiteral("couples into")
																			   : QStringLiteral("continues as");
		const QString description = QString("%1 %2 %3 at %4, %5 s")
										.arg(QString::fromStdString(connection.fromServiceId), action, QString::fromStdString(connection.toServiceId),
											QString::fromStdString(connection.stationId))
										.arg(seconds);
		if (!descriptions.contains(description))
			descriptions << description;
	};
	for (const auto& component : components) {
		if (containsConnection(component, links, index))
			describe(component.kind, component.seconds);
	}
	if (descriptions.isEmpty())
		describe(SceneRollingStockComponent::Kind::Turnaround, sceneConnectionTurnaroundSeconds(model, connection));
	QString text = QString::fromStdString(connection.id) + ": " + descriptions.join("; ");
	if (connection.hasPart)
		text += QString(" (part %1)").arg(connection.part);
	if (!connection.occurrences.empty())
		text += QString(" (occurrences %1)").arg(occurrencesText(connection.occurrences));
	return text;
}

} // namespace

ServiceConnectionPanel::ServiceConnectionPanel(QWidget* parent) : SceneEditorPanel(parent) {
	setObjectName("serviceConnectionPanel");
	QVBoxLayout* layout = new QVBoxLayout(this);
	layout->addWidget(new QLabel("Rolling stock connections", this));
	m_listWidget = new QListWidget(this);
	m_listWidget->setObjectName("serviceConnectionListWidget");
	m_listWidget->setAccessibleName("Rolling stock connections");
	m_listWidget->setFixedHeight(m_listWidget->fontMetrics().lineSpacing() * 4 + 2 * m_listWidget->frameWidth());
	layout->addWidget(m_listWidget);
	QGridLayout* buttonLayout = new QGridLayout();
	m_addButton = new QPushButton("Add", this);
	m_addButton->setObjectName("serviceConnectionAddButton");
	m_deleteButton = new QPushButton("Delete", this);
	m_deleteButton->setObjectName("serviceConnectionDeleteButton");
	buttonLayout->addWidget(m_addButton, 0, 0);
	buttonLayout->addWidget(m_deleteButton, 0, 1);
	layout->addLayout(buttonLayout);
	m_emptyStateLabel = EditorLayout::emptyStateLabel(this);
	m_emptyStateLabel->setObjectName("serviceConnectionEmptyStateLabel");
	layout->addWidget(m_emptyStateLabel);
	QFormLayout* detailLayout = new QFormLayout();
	m_fromServiceCombo = new ChoiceComboBox(this);
	m_fromServiceCombo->setObjectName("serviceConnectionFromCombo");
	m_fromServiceCombo->setToolTip("The service whose train arrives and stands at its last stop");
	detailLayout->addRow("Arriving service", m_fromServiceCombo);
	m_toServiceCombo = new ChoiceComboBox(this);
	m_toServiceCombo->setObjectName("serviceConnectionToCombo");
	m_toServiceCombo->setToolTip("The service that the train leaves as, from its first stop");
	detailLayout->addRow("Continues as", m_toServiceCombo);
	m_stationCombo = new ChoiceComboBox(this);
	m_stationCombo->setObjectName("serviceConnectionStationCombo");
	m_stationCombo->setToolTip("The last stop of the arriving service and the first stop of the service it continues as");
	detailLayout->addRow("At station", m_stationCombo);
	m_ownTurnaroundCheck = new QCheckBox("Own minimum time", this);
	m_ownTurnaroundCheck->setObjectName("serviceConnectionOwnTurnaroundCheck");
	m_ownTurnaroundCheck->setToolTip("Unchecked, the minimum turnaround, coupling or decoupling time of the general settings above "
									 "applies");
	detailLayout->addRow(QString(), m_ownTurnaroundCheck);
	m_turnaroundEdit = new QSpinBox(this);
	m_turnaroundEdit->setObjectName("serviceConnectionTurnaroundSpin");
	m_turnaroundEdit->setRange(0, kMaxTurnaroundSeconds);
	m_turnaroundEdit->setKeyboardTracking(false);
	m_turnaroundEdit->setToolTip("The least time from the arrival of the train to its departure as the next service");
	detailLayout->addRow("Minimum time (s)", m_turnaroundEdit);
	m_partEdit = new QSpinBox(this);
	m_partEdit->setObjectName("serviceConnectionPartSpin");
	m_partEdit->setRange(0, std::numeric_limits<int>::max());
	m_partEdit->setSpecialValueText("None");
	m_partEdit->setKeyboardTracking(false);
	m_partEdit->setToolTip("Position in a coupling or decoupling, counted from 1 at the front. 0: no part");
	detailLayout->addRow("Part", m_partEdit);
	m_occurrencesEdit = new QLineEdit(this);
	m_occurrencesEdit->setObjectName("serviceConnectionOccurrencesEdit");
	m_occurrencesEdit->setPlaceholderText("Every occurrence");
	m_occurrencesEdit->setToolTip("The occurrences of the arriving service that continue, such as 1, 3. Empty: every occurrence");
	detailLayout->addRow("Occurrences", m_occurrencesEdit);
	m_offsetEdit = new QSpinBox(this);
	m_offsetEdit->setObjectName("serviceConnectionOffsetSpin");
	m_offsetEdit->setRange(-1000, 1000);
	m_offsetEdit->setKeyboardTracking(false);
	m_offsetEdit->setToolTip("0: occurrence n continues as occurrence n. 1: as occurrence n + 1");
	detailLayout->addRow("Occurrence offset", m_offsetEdit);
	layout->addLayout(detailLayout);
	layout->addStretch();

	connect(m_listWidget, &QListWidget::currentRowChanged, this, [this](int) { updateDetail(); });
	connect(m_addButton, &QPushButton::clicked, this, &ServiceConnectionPanel::addConnection);
	connect(m_deleteButton, &QPushButton::clicked, this, &ServiceConnectionPanel::deleteConnection);
	connect(m_fromServiceCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &ServiceConnectionPanel::commitFromService);
	connect(m_toServiceCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &ServiceConnectionPanel::commitToService);
	connect(m_stationCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &ServiceConnectionPanel::commitStation);
	connect(m_ownTurnaroundCheck, &QCheckBox::toggled, this, &ServiceConnectionPanel::commitOwnTurnaround);
	connect(m_turnaroundEdit, &QAbstractSpinBox::editingFinished, this, &ServiceConnectionPanel::commitTurnaround);
	connect(m_occurrencesEdit, &QLineEdit::editingFinished, this, &ServiceConnectionPanel::commitOccurrences);
	connect(m_partEdit, &QAbstractSpinBox::editingFinished, this, &ServiceConnectionPanel::commitPart);
	connect(m_offsetEdit, &QAbstractSpinBox::editingFinished, this, &ServiceConnectionPanel::commitOffset);
	ServiceConnectionPanel::refresh();
}

void ServiceConnectionPanel::setSettingsWidget(ServiceConnectionSettingsPanel* settings) {
	static_cast<QBoxLayout*>(layout())->insertWidget(0, settings);
	// The settings are made after the fields of this panel, so Tab would reach them last.
	const std::array<QWidget*, 14> order{settings->turnaroundSecondsEdit(), settings->couplingSecondsEdit(),
		settings->decouplingSecondsEdit(), m_listWidget, m_addButton, m_deleteButton, m_fromServiceCombo, m_toServiceCombo,
		m_stationCombo, m_ownTurnaroundCheck, m_turnaroundEdit, m_partEdit, m_occurrencesEdit, m_offsetEdit};
	for (std::size_t field = 1; field < order.size(); ++field)
		QWidget::setTabOrder(order[field - 1], order[field]);
}

void ServiceConnectionPanel::documentChanged(SceneDocument::ChangeKinds kinds) {
	// The default turnaround is a case setting and the stations are infrastructure, which other panels edit. The services are
	// edited here and in the service panels.
	if (kinds & (SceneDocument::CaseSettings | SceneDocument::Infrastructure))
		takePendingText();
	if (kinds & (SceneDocument::CaseSettings | SceneDocument::Infrastructure | SceneDocument::Services))
		refresh();
}

const SceneRollingStockConnection* ServiceConnectionPanel::shownConnection() const {
	if (!hasScene())
		return nullptr;
	const std::vector<SceneRollingStockConnection>& connections = m_document->model().rollingStockConnections;
	const int row = m_listWidget->currentRow();
	return row >= 0 && row < static_cast<int>(connections.size()) ? &connections[static_cast<std::size_t>(row)] : nullptr;
}

const SceneRollingStockConnection* ServiceConnectionPanel::selectedConnection() const {
	return canEdit() ? shownConnection() : nullptr;
}

bool ServiceConnectionPanel::editSelected(const QString& label, const std::function<void(SceneRollingStockConnection&)>& mutate) {
	const int row = m_listWidget->currentRow();
	if (!m_document->edit(SceneDocument::Services, label,
			[row, &mutate](SceneModel& model) { mutate(model.rollingStockConnections[static_cast<std::size_t>(row)]); }))
		return false;
	refresh();
	emit changed();
	m_listWidget->setCurrentRow(row);
	return true;
}

void ServiceConnectionPanel::fillServices(QComboBox* combo, const std::string& id) const {
	const QSignalBlocker blocker(combo);
	combo->clear();
	const SceneModel& model = m_document->model();
	for (const SceneService& service : model.services)
		combo->addItem(generatedServiceLabel(service, 1), QString::fromStdString(service.id));
	int index = combo->findData(QString::fromStdString(id));
	if (index < 0) {
		combo->addItem(id.empty() ? QStringLiteral("(none)") : QString("%1 (missing)").arg(QString::fromStdString(id)), QString::fromStdString(id));
		index = combo->count() - 1;
	}
	combo->setCurrentIndex(index);
}

void ServiceConnectionPanel::refresh() {
	{
		const int previousRow = m_listWidget->currentRow();
		const QSignalBlocker blocker(m_listWidget);
		m_listWidget->clear();
		if (hasScene()) {
			const SceneModel& model = m_document->model();
			const auto links = sceneRollingStockLinks(model, model.settings.hasDuration ? model.settings.durationSeconds : 0.0);
			const auto components = sceneRollingStockComponents(model, links);
			for (std::size_t index = 0; index < model.rollingStockConnections.size(); ++index)
				m_listWidget->addItem(connectionText(model, index, links, components));
		}
		restoreListSelection(m_listWidget, QString(), previousRow);
		m_listWidget->setEnabled(canEdit());
	}
	m_addButton->setEnabled(canEdit() && !m_document->model().services.empty());
	updateDetail();
}

void ServiceConnectionPanel::updateDetail() {
	const SceneRollingStockConnection* connection = shownConnection();
	const bool enabled = canEdit() && connection != nullptr;
	if (connection) {
		const SceneModel& model = m_document->model();
		fillServices(m_fromServiceCombo, connection->fromServiceId);
		fillServices(m_toServiceCombo, connection->toServiceId);
		const QSignalBlocker blocker(m_stationCombo);
		m_stationCombo->clear();
		for (const SceneStation& station : model.stations)
			m_stationCombo->addItem(QString::fromStdString(station.id), QString::fromStdString(station.id));
		int index = m_stationCombo->findData(QString::fromStdString(connection->stationId));
		if (index < 0) {
			m_stationCombo->addItem(QString("%1 (missing)").arg(QString::fromStdString(connection->stationId)),
				QString::fromStdString(connection->stationId));
			index = m_stationCombo->count() - 1;
		}
		m_stationCombo->setCurrentIndex(index);
	} else {
		for (QComboBox* combo : {m_fromServiceCombo, m_toServiceCombo, m_stationCombo}) {
			const QSignalBlocker blocker(combo);
			combo->clear();
		}
	}
	{
		const QSignalBlocker blocker(m_ownTurnaroundCheck);
		m_ownTurnaroundCheck->setChecked(connection && connection->hasMinTurnaround);
	}
	{
		const QSignalBlocker blocker(m_turnaroundEdit);
		m_turnaroundEdit->setValue(connection ? connectionMinimumSeconds(m_document->model(), *connection) : 0);
		m_turnaroundEdit->setEnabled(enabled && connection->hasMinTurnaround);
	}
	{
		const QSignalBlocker blocker(m_occurrencesEdit);
		m_occurrencesEdit->setText(connection ? occurrencesText(connection->occurrences) : QString());
	}
	{
		const QSignalBlocker blocker(m_partEdit);
		m_partEdit->setValue(connection && connection->hasPart ? connection->part : 0);
	}
	{
		const QSignalBlocker blocker(m_offsetEdit);
		m_offsetEdit->setValue(connection ? connection->occurrenceOffset : 0);
	}
	for (QWidget* field : std::initializer_list<QWidget*>{
			 m_fromServiceCombo, m_toServiceCombo, m_stationCombo, m_ownTurnaroundCheck, m_partEdit, m_occurrencesEdit, m_offsetEdit, m_deleteButton})
		field->setEnabled(enabled);
	QString emptyState;
	if (canEdit() && !connection)
		emptyState = m_listWidget->count() == 0
			? QStringLiteral("No train continues as another service. Use Add to let the train of a service continue as another one.")
			: QStringLiteral("Select a connection or use Add.");
	DialogLayout::setHelp(m_emptyStateLabel, emptyState);
}

void ServiceConnectionPanel::addConnection() {
	if (!canEdit() || m_document->model().services.empty())
		return;
	const SceneModel& model = m_document->model();
	SceneRollingStockConnection connection;
	connection.id = sceneUniqueRollingStockConnectionId(model, "turn");
	const SceneService& from = model.services.front();
	connection.fromServiceId = from.id;
	connection.toServiceId = model.services.size() > 1 ? model.services[1].id : from.id;
	if (!from.stops.empty())
		connection.stationId = from.stops.back().stationId;
	if (!m_document->edit(SceneDocument::Services, "Add rolling stock connection",
			[&connection](SceneModel& edited) { edited.rollingStockConnections.push_back(connection); }))
		return;
	refresh();
	emit changed();
	m_listWidget->setCurrentRow(m_listWidget->count() - 1);
}

void ServiceConnectionPanel::deleteConnection() {
	const SceneRollingStockConnection* selected = selectedConnection();
	if (!selected)
		return;
	const auto row = static_cast<std::size_t>(m_listWidget->currentRow());
	const QString description = QString::fromStdString(selected->id);
	if (!m_document->edit(SceneDocument::Services, "Delete rolling stock connection", [row](SceneModel& model) {
			model.rollingStockConnections.erase(model.rollingStockConnections.begin() + static_cast<std::ptrdiff_t>(row));
		}))
		return;
	refresh();
	emit changed();
	reportDeleted(QString("rolling stock connection '%1'").arg(description));
}

void ServiceConnectionPanel::commitFromService(int index) {
	const SceneRollingStockConnection* connection = selectedConnection();
	if (index < 0 || !connection)
		return;
	const std::string serviceId = m_fromServiceCombo->itemData(index).toString().toStdString();
	if (serviceId == connection->fromServiceId)
		return;
	const SceneService* service = findService(m_document->model(), serviceId);
	const std::string stationId = service && !service->stops.empty() ? service->stops.back().stationId : connection->stationId;
	editSelected("Change arriving service", [&serviceId, &stationId](SceneRollingStockConnection& edited) {
		edited.fromServiceId = serviceId;
		edited.stationId = stationId;
	});
}

void ServiceConnectionPanel::commitToService(int index) {
	const SceneRollingStockConnection* connection = selectedConnection();
	if (index < 0 || !connection)
		return;
	const std::string serviceId = m_toServiceCombo->itemData(index).toString().toStdString();
	if (serviceId != connection->toServiceId)
		editSelected("Change continuing service", [&serviceId](SceneRollingStockConnection& edited) { edited.toServiceId = serviceId; });
}

void ServiceConnectionPanel::commitStation(int index) {
	const SceneRollingStockConnection* connection = selectedConnection();
	if (index < 0 || !connection)
		return;
	const std::string stationId = m_stationCombo->itemData(index).toString().toStdString();
	if (stationId != connection->stationId)
		editSelected("Change connection station", [&stationId](SceneRollingStockConnection& edited) { edited.stationId = stationId; });
}

void ServiceConnectionPanel::commitOwnTurnaround(bool own) {
	const SceneRollingStockConnection* connection = selectedConnection();
	if (!connection || connection->hasMinTurnaround == own)
		return;
	// The own turnaround starts at the default, so that checking the box changes nothing until the time is edited.
	const int seconds = connectionMinimumSeconds(m_document->model(), *connection);
	editSelected("Change connection turnaround", [own, seconds](SceneRollingStockConnection& edited) {
		edited.hasMinTurnaround = own;
		edited.minTurnaroundSeconds = own ? seconds : 0;
	});
}

void ServiceConnectionPanel::commitTurnaround() {
	const SceneRollingStockConnection* connection = selectedConnection();
	if (!connection || !connection->hasMinTurnaround)
		return;
	const int seconds = m_turnaroundEdit->value();
	if (seconds != connection->minTurnaroundSeconds)
		editSelected("Change connection turnaround", [seconds](SceneRollingStockConnection& edited) { edited.minTurnaroundSeconds = seconds; });
}

void ServiceConnectionPanel::commitOccurrences() {
	const SceneRollingStockConnection* connection = selectedConnection();
	if (!connection)
		return;
	const std::optional<std::vector<int>> occurrences = parseOccurrences(m_occurrencesEdit->text());
	if (!occurrences) {
		emit statusMessage(QStringLiteral("Occurrences are whole numbers separated by commas, such as 1, 3."), 8000);
		updateDetail();
		return;
	}
	if (*occurrences != connection->occurrences)
		editSelected("Change connection occurrences",
			[&occurrences](SceneRollingStockConnection& edited) { edited.occurrences = *occurrences; });
}

void ServiceConnectionPanel::commitPart() {
	const SceneRollingStockConnection* connection = selectedConnection();
	if (!connection)
		return;
	const int part = m_partEdit->value();
	if (connection->hasPart == (part > 0) && (!connection->hasPart || connection->part == part))
		return;
	editSelected("Change connection part", [part](SceneRollingStockConnection& edited) {
		edited.hasPart = part > 0;
		edited.part = part;
	});
}

void ServiceConnectionPanel::commitOffset() {
	const SceneRollingStockConnection* connection = selectedConnection();
	if (!connection)
		return;
	const int offset = m_offsetEdit->value();
	if (offset != connection->occurrenceOffset)
		editSelected("Change connection offset", [offset](SceneRollingStockConnection& edited) { edited.occurrenceOffset = offset; });
}

void ServiceConnectionPanel::commitPendingEditors() {
	if (!canEdit())
		return;
	if (hasEditorFocus(m_turnaroundEdit)) {
		m_turnaroundEdit->interpretText();
		commitTurnaround();
	}
	if (hasEditorFocus(m_occurrencesEdit))
		commitOccurrences();
	if (hasEditorFocus(m_partEdit)) {
		m_partEdit->interpretText();
		commitPart();
	}
	if (hasEditorFocus(m_offsetEdit)) {
		m_offsetEdit->interpretText();
		commitOffset();
	}
}
