#include "editors/TransferConnectionPanel.h"

#include "editors/EditorHelpers.h"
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
#include <cstddef>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

namespace {

// The max wait of the connection in seconds: its own, or the max transfer connection time of the case.
int maxWaitSeconds(const SceneModel& model, const SceneTransferConnection& connection) {
	return connection.hasMaxWait ? connection.maxWaitSeconds : model.settings.connectionHoldMaxSeconds;
}

// One row of the list, such as "q1-q3: Q3 waits for Q1 at B, up to 180 s (occurrences 1, 3)".
QString connectionText(const SceneModel& model, const SceneTransferConnection& connection) {
	QString text = QString("%1: %2 waits for %3 at %4, up to %5 s")
					   .arg(QString::fromStdString(connection.id), QString::fromStdString(connection.toServiceId),
						   QString::fromStdString(connection.fromServiceId), QString::fromStdString(connection.stationId))
					   .arg(maxWaitSeconds(model, connection));
	if (!connection.occurrences.empty())
		text += QString(" (occurrences %1)").arg(occurrencesText(connection.occurrences));
	return text;
}

} // namespace

TransferConnectionPanel::TransferConnectionPanel(QWidget* parent) : SceneEditorPanel(parent) {
	setObjectName("transferConnectionPanel");
	QVBoxLayout* layout = new QVBoxLayout(this);
	QFormLayout* caseLayout = new QFormLayout();
	m_caseMaxWaitEdit = new QSpinBox(this);
	m_caseMaxWaitEdit->setObjectName("transferConnectionCaseMaxWaitSpin");
	m_caseMaxWaitEdit->setRange(0, kMaxConnectionHoldMaxSeconds);
	m_caseMaxWaitEdit->setKeyboardTracking(false);
	m_caseMaxWaitEdit->setToolTip("The longest that a train waits for a transfer connection without a max wait of its own, in seconds "
								  "from when it could leave");
	caseLayout->addRow("Max transfer connection time (s)", m_caseMaxWaitEdit);
	layout->addLayout(caseLayout);
	layout->addWidget(new QLabel("Transfer connections", this));
	m_listWidget = new QListWidget(this);
	m_listWidget->setObjectName("transferConnectionListWidget");
	m_listWidget->setAccessibleName("Transfer connections");
	m_listWidget->setFixedHeight(m_listWidget->fontMetrics().lineSpacing() * 4 + 2 * m_listWidget->frameWidth());
	layout->addWidget(m_listWidget);
	QGridLayout* buttonLayout = new QGridLayout();
	m_addButton = new QPushButton("Add", this);
	m_addButton->setObjectName("transferConnectionAddButton");
	m_deleteButton = new QPushButton("Delete", this);
	m_deleteButton->setObjectName("transferConnectionDeleteButton");
	buttonLayout->addWidget(m_addButton, 0, 0);
	buttonLayout->addWidget(m_deleteButton, 0, 1);
	layout->addLayout(buttonLayout);
	m_emptyStateLabel = EditorLayout::emptyStateLabel(this);
	m_emptyStateLabel->setObjectName("transferConnectionEmptyStateLabel");
	layout->addWidget(m_emptyStateLabel);
	QFormLayout* detailLayout = new QFormLayout();
	m_fromServiceCombo = new ChoiceComboBox(this);
	m_fromServiceCombo->setObjectName("transferConnectionFromCombo");
	m_fromServiceCombo->setToolTip("The service whose train brings the passengers who change");
	detailLayout->addRow("Feeder service", m_fromServiceCombo);
	m_toServiceCombo = new ChoiceComboBox(this);
	m_toServiceCombo->setObjectName("transferConnectionToCombo");
	m_toServiceCombo->setToolTip("The service whose train waits for the feeder");
	detailLayout->addRow("Connecting service", m_toServiceCombo);
	m_stationCombo = new ChoiceComboBox(this);
	m_stationCombo->setObjectName("transferConnectionStationCombo");
	m_stationCombo->setToolTip("The station where both services call and the connecting train waits");
	detailLayout->addRow("At station", m_stationCombo);
	m_ownMaxWaitCheck = new QCheckBox("Own max wait", this);
	m_ownMaxWaitCheck->setObjectName("transferConnectionOwnMaxWaitCheck");
	m_ownMaxWaitCheck->setToolTip("Unchecked, the max transfer connection time of the case applies");
	detailLayout->addRow(QString(), m_ownMaxWaitCheck);
	m_maxWaitEdit = new QSpinBox(this);
	m_maxWaitEdit->setObjectName("transferConnectionMaxWaitSpin");
	m_maxWaitEdit->setRange(0, kMaxConnectionHoldMaxSeconds);
	m_maxWaitEdit->setKeyboardTracking(false);
	m_maxWaitEdit->setToolTip("The longest that the connecting train waits, in seconds from when it could leave");
	detailLayout->addRow("Max wait (s)", m_maxWaitEdit);
	m_occurrencesEdit = new QLineEdit(this);
	m_occurrencesEdit->setObjectName("transferConnectionOccurrencesEdit");
	m_occurrencesEdit->setPlaceholderText("Every occurrence");
	m_occurrencesEdit->setToolTip("The occurrences of the connecting service that wait, such as 1, 3. Empty: every occurrence");
	detailLayout->addRow("Occurrences", m_occurrencesEdit);
	m_offsetEdit = new QSpinBox(this);
	m_offsetEdit->setObjectName("transferConnectionOffsetSpin");
	m_offsetEdit->setRange(-1000, 1000);
	m_offsetEdit->setKeyboardTracking(false);
	m_offsetEdit->setToolTip("0: occurrence n waits for occurrence n of the feeder. 1: for occurrence n + 1");
	detailLayout->addRow("Occurrence offset", m_offsetEdit);
	layout->addLayout(detailLayout);
	layout->addStretch();

	connect(m_caseMaxWaitEdit, &QAbstractSpinBox::editingFinished, this, &TransferConnectionPanel::commitCaseMaxWait);
	connect(m_listWidget, &QListWidget::currentRowChanged, this, [this](int) { updateDetail(); });
	connect(m_addButton, &QPushButton::clicked, this, &TransferConnectionPanel::addConnection);
	connect(m_deleteButton, &QPushButton::clicked, this, &TransferConnectionPanel::deleteConnection);
	connect(m_fromServiceCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &TransferConnectionPanel::commitFromService);
	connect(m_toServiceCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &TransferConnectionPanel::commitToService);
	connect(m_stationCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &TransferConnectionPanel::commitStation);
	connect(m_ownMaxWaitCheck, &QCheckBox::toggled, this, &TransferConnectionPanel::commitOwnMaxWait);
	connect(m_maxWaitEdit, &QAbstractSpinBox::editingFinished, this, &TransferConnectionPanel::commitMaxWait);
	connect(m_occurrencesEdit, &QLineEdit::editingFinished, this, &TransferConnectionPanel::commitOccurrences);
	connect(m_offsetEdit, &QAbstractSpinBox::editingFinished, this, &TransferConnectionPanel::commitOffset);
	TransferConnectionPanel::refresh();
}

void TransferConnectionPanel::documentChanged(SceneDocument::ChangeKinds kinds) {
	// The stations are infrastructure, which other panels edit. The case time and the services are edited here and in other panels.
	if (kinds & SceneDocument::Infrastructure)
		takePendingText();
	if (kinds & (SceneDocument::CaseSettings | SceneDocument::Infrastructure | SceneDocument::Services))
		refresh();
}

const SceneTransferConnection* TransferConnectionPanel::shownConnection() const {
	if (!hasScene())
		return nullptr;
	const std::vector<SceneTransferConnection>& connections = m_document->model().transferConnections;
	const int row = m_listWidget->currentRow();
	return row >= 0 && row < static_cast<int>(connections.size()) ? &connections[static_cast<std::size_t>(row)] : nullptr;
}

const SceneTransferConnection* TransferConnectionPanel::selectedConnection() const {
	return canEdit() ? shownConnection() : nullptr;
}

bool TransferConnectionPanel::editSelected(const QString& label, const std::function<void(SceneTransferConnection&)>& mutate) {
	const int row = m_listWidget->currentRow();
	if (!m_document->edit(SceneDocument::Services, label,
			[row, &mutate](SceneModel& model) { mutate(model.transferConnections[static_cast<std::size_t>(row)]); }))
		return false;
	refresh();
	emit changed();
	m_listWidget->setCurrentRow(row);
	return true;
}

void TransferConnectionPanel::fillServices(QComboBox* combo, const std::string& id) const {
	const QSignalBlocker blocker(combo);
	combo->clear();
	for (const SceneService& service : m_document->model().services)
		combo->addItem(generatedServiceLabel(service, 1), QString::fromStdString(service.id));
	int index = combo->findData(QString::fromStdString(id));
	if (index < 0) {
		combo->addItem(id.empty() ? QStringLiteral("(none)") : QString("%1 (missing)").arg(QString::fromStdString(id)), QString::fromStdString(id));
		index = combo->count() - 1;
	}
	combo->setCurrentIndex(index);
}

void TransferConnectionPanel::refresh() {
	{
		const QSignalBlocker blocker(m_caseMaxWaitEdit);
		m_caseMaxWaitEdit->setValue(hasScene() ? m_document->model().settings.connectionHoldMaxSeconds : kDefaultConnectionHoldMaxSeconds);
		m_caseMaxWaitEdit->setEnabled(canEdit());
	}
	{
		const int previousRow = m_listWidget->currentRow();
		const QSignalBlocker blocker(m_listWidget);
		m_listWidget->clear();
		if (hasScene()) {
			const SceneModel& model = m_document->model();
			for (const SceneTransferConnection& connection : model.transferConnections)
				m_listWidget->addItem(connectionText(model, connection));
		}
		restoreListSelection(m_listWidget, QString(), previousRow);
		m_listWidget->setEnabled(canEdit());
	}
	// A train cannot wait for itself, so a connection needs two services.
	m_addButton->setEnabled(canEdit() && m_document->model().services.size() > 1);
	updateDetail();
}

void TransferConnectionPanel::updateDetail() {
	const SceneTransferConnection* connection = shownConnection();
	const bool enabled = canEdit() && connection != nullptr;
	if (connection) {
		fillServices(m_fromServiceCombo, connection->fromServiceId);
		fillServices(m_toServiceCombo, connection->toServiceId);
		const QSignalBlocker blocker(m_stationCombo);
		m_stationCombo->clear();
		for (const SceneStation& station : m_document->model().stations)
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
		const QSignalBlocker blocker(m_ownMaxWaitCheck);
		m_ownMaxWaitCheck->setChecked(connection && connection->hasMaxWait);
	}
	{
		const QSignalBlocker blocker(m_maxWaitEdit);
		m_maxWaitEdit->setValue(connection ? maxWaitSeconds(m_document->model(), *connection) : 0);
		m_maxWaitEdit->setEnabled(enabled && connection->hasMaxWait);
	}
	{
		const QSignalBlocker blocker(m_occurrencesEdit);
		m_occurrencesEdit->setText(connection ? occurrencesText(connection->occurrences) : QString());
	}
	{
		const QSignalBlocker blocker(m_offsetEdit);
		m_offsetEdit->setValue(connection ? connection->occurrenceOffset : 0);
	}
	for (QWidget* field : std::initializer_list<QWidget*>{
			 m_fromServiceCombo, m_toServiceCombo, m_stationCombo, m_ownMaxWaitCheck, m_occurrencesEdit, m_offsetEdit, m_deleteButton})
		field->setEnabled(enabled);
	QString emptyState;
	if (canEdit() && !connection)
		emptyState = m_listWidget->count() > 0 ? QStringLiteral("Select a transfer connection or use Add.")
			: m_addButton->isEnabled()
			? QStringLiteral("No train waits for another. Use Add to let the train of a service wait for passengers who change from another.")
			: QStringLiteral("No train waits for another. A transfer connection needs two services.");
	DialogLayout::setHelp(m_emptyStateLabel, emptyState);
}

void TransferConnectionPanel::addConnection() {
	if (!canEdit() || m_document->model().services.size() < 2)
		return;
	const SceneModel& model = m_document->model();
	SceneTransferConnection connection;
	connection.id = sceneUniqueTransferConnectionId(model, "transfer");
	const SceneService& from = model.services[0];
	const SceneService& to = model.services[1];
	connection.fromServiceId = from.id;
	connection.toServiceId = to.id;
	// The first station that the waiting train leaves from and where the feeder arrives, after its first stop, or else the first
	// that the waiting train leaves from.
	const auto feederArrives = [&from](const SceneStop& stop) {
		return !from.stops.empty()
			&& std::any_of(std::next(from.stops.begin()), from.stops.end(), [&stop](const SceneStop& call) { return call.stationId == stop.stationId; });
	};
	if (!to.stops.empty()) {
		const auto shared = std::find_if(to.stops.begin(), std::prev(to.stops.end()), feederArrives);
		connection.stationId = shared != std::prev(to.stops.end()) ? shared->stationId : to.stops.front().stationId;
	}
	if (!m_document->edit(SceneDocument::Services, "Add transfer connection",
			[&connection](SceneModel& edited) { edited.transferConnections.push_back(connection); }))
		return;
	refresh();
	emit changed();
	m_listWidget->setCurrentRow(m_listWidget->count() - 1);
}

void TransferConnectionPanel::deleteConnection() {
	const SceneTransferConnection* selected = selectedConnection();
	if (!selected)
		return;
	const auto row = static_cast<std::size_t>(m_listWidget->currentRow());
	const QString description = QString::fromStdString(selected->id);
	if (!m_document->edit(SceneDocument::Services, "Delete transfer connection", [row](SceneModel& model) {
			model.transferConnections.erase(model.transferConnections.begin() + static_cast<std::ptrdiff_t>(row));
		}))
		return;
	refresh();
	emit changed();
	reportDeleted(QString("transfer connection '%1'").arg(description));
}

void TransferConnectionPanel::commitCaseMaxWait() {
	if (!canEdit())
		return;
	const int seconds = m_caseMaxWaitEdit->value();
	if (seconds == m_document->model().settings.connectionHoldMaxSeconds)
		return;
	if (!m_document->edit(SceneDocument::CaseSettings, "Change max transfer connection time",
			[seconds](SceneModel& model) { model.settings.connectionHoldMaxSeconds = seconds; }))
		return;
	refresh();
	emit changed();
}

void TransferConnectionPanel::commitFromService(int index) {
	const SceneTransferConnection* connection = selectedConnection();
	if (index < 0 || !connection)
		return;
	const std::string serviceId = m_fromServiceCombo->itemData(index).toString().toStdString();
	if (serviceId != connection->fromServiceId)
		editSelected("Change feeder service", [&serviceId](SceneTransferConnection& edited) { edited.fromServiceId = serviceId; });
}

void TransferConnectionPanel::commitToService(int index) {
	const SceneTransferConnection* connection = selectedConnection();
	if (index < 0 || !connection)
		return;
	const std::string serviceId = m_toServiceCombo->itemData(index).toString().toStdString();
	if (serviceId != connection->toServiceId)
		editSelected("Change connecting service", [&serviceId](SceneTransferConnection& edited) { edited.toServiceId = serviceId; });
}

void TransferConnectionPanel::commitStation(int index) {
	const SceneTransferConnection* connection = selectedConnection();
	if (index < 0 || !connection)
		return;
	const std::string stationId = m_stationCombo->itemData(index).toString().toStdString();
	if (stationId != connection->stationId)
		editSelected("Change transfer station", [&stationId](SceneTransferConnection& edited) { edited.stationId = stationId; });
}

void TransferConnectionPanel::commitOwnMaxWait(bool own) {
	const SceneTransferConnection* connection = selectedConnection();
	if (!connection || connection->hasMaxWait == own)
		return;
	// The own max wait starts at the case time, so that checking the box changes nothing until the time is edited.
	const int seconds = m_document->model().settings.connectionHoldMaxSeconds;
	editSelected("Change transfer max wait", [own, seconds](SceneTransferConnection& edited) {
		edited.hasMaxWait = own;
		edited.maxWaitSeconds = own ? seconds : 0;
	});
}

void TransferConnectionPanel::commitMaxWait() {
	const SceneTransferConnection* connection = selectedConnection();
	if (!connection || !connection->hasMaxWait)
		return;
	const int seconds = m_maxWaitEdit->value();
	if (seconds != connection->maxWaitSeconds)
		editSelected("Change transfer max wait", [seconds](SceneTransferConnection& edited) { edited.maxWaitSeconds = seconds; });
}

void TransferConnectionPanel::commitOccurrences() {
	const SceneTransferConnection* connection = selectedConnection();
	if (!connection)
		return;
	const std::optional<std::vector<int>> occurrences = parseOccurrences(m_occurrencesEdit->text());
	if (!occurrences) {
		emit statusMessage(QStringLiteral("Occurrences are whole numbers separated by commas, such as 1, 3."), 8000);
		updateDetail();
		return;
	}
	if (*occurrences != connection->occurrences)
		editSelected("Change transfer occurrences", [&occurrences](SceneTransferConnection& edited) { edited.occurrences = *occurrences; });
}

void TransferConnectionPanel::commitOffset() {
	const SceneTransferConnection* connection = selectedConnection();
	if (!connection)
		return;
	const int offset = m_offsetEdit->value();
	if (offset != connection->occurrenceOffset)
		editSelected("Change transfer offset", [offset](SceneTransferConnection& edited) { edited.occurrenceOffset = offset; });
}

void TransferConnectionPanel::commitPendingEditors() {
	if (!canEdit())
		return;
	if (hasEditorFocus(m_caseMaxWaitEdit)) {
		m_caseMaxWaitEdit->interpretText();
		commitCaseMaxWait();
	}
	if (hasEditorFocus(m_maxWaitEdit)) {
		m_maxWaitEdit->interpretText();
		commitMaxWait();
	}
	if (hasEditorFocus(m_occurrencesEdit))
		commitOccurrences();
	if (hasEditorFocus(m_offsetEdit)) {
		m_offsetEdit->interpretText();
		commitOffset();
	}
}
