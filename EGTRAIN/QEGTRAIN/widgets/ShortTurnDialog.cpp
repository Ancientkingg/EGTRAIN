// Before any Qt header: the scene model has a member named signals, which Qt defines as a keyword.
#include "scene/SceneModel.h"

#include "widgets/ShortTurnDialog.h"

#include "widgets/ChoiceComboBox.h"
#include "widgets/DialogLayout.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

ShortTurnDialog::ShortTurnDialog(
	const QString& trainName, const QStringList& stations, const QList<QStringList>& returns, int caseTurnaroundSeconds, QWidget* parent)
	: QDialog(parent), m_returns(returns) {
	setObjectName("shortTurnDialog");
	auto* body = new QWidget;
	auto* layout = new QVBoxLayout(body);
	layout->setContentsMargins(0, 0, 0, 0);
	auto* form = new QFormLayout;
	m_stationCombo = new ChoiceComboBox(body);
	m_stationCombo->setObjectName("shortTurnStationCombo");
	m_stationCombo->setAccessibleName("Station where the train turns");
	m_stationCombo->addItems(stations);
	form->addRow("Turn at", m_stationCombo);
	m_returnCombo = new ChoiceComboBox(body);
	m_returnCombo->setObjectName("shortTurnReturnCombo");
	m_returnCombo->setAccessibleName("Train that it continues as");
	form->addRow("Continue as", m_returnCombo);
	m_defaultTurnaround = new QCheckBox(QString("Turnaround of the case, %1 s").arg(caseTurnaroundSeconds), body);
	m_defaultTurnaround->setObjectName("shortTurnDefaultTurnaround");
	m_defaultTurnaround->setChecked(true);
	form->addRow(QString(), m_defaultTurnaround);
	m_turnaroundSpin = new QSpinBox(body);
	m_turnaroundSpin->setObjectName("shortTurnTurnaroundSpin");
	m_turnaroundSpin->setAccessibleName("Turnaround");
	m_turnaroundSpin->setRange(0, kMaxTurnaroundSeconds);
	m_turnaroundSpin->setValue(caseTurnaroundSeconds);
	m_turnaroundSpin->setSuffix(" s");
	m_turnaroundSpin->setEnabled(false);
	form->addRow("Turnaround", m_turnaroundSpin);
	layout->addLayout(form);
	auto* help = new QLabel(body);
	DialogLayout::setHelp(help,
		stations.isEmpty() ? "No station ahead has a return train that has not entered and leaves from the platform where the train stops."
						   : "The passengers alight at the station. After the turnaround the same train leaves as the return train, which "
							 "does not call at its stops before the station.");
	layout->addWidget(help);
	m_buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	m_buttons->button(QDialogButtonBox::Ok)->setText("Turn Short");
	m_buttons->button(QDialogButtonBox::Cancel)->setText("Keep Running");
	connect(m_stationCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &ShortTurnDialog::updateReturns);
	connect(m_defaultTurnaround, &QCheckBox::toggled, m_turnaroundSpin, [this](bool checked) { m_turnaroundSpin->setEnabled(!checked); });
	connect(m_buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(m_buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	updateReturns();
	DialogLayout::install(*this, "Turn Short", QString("Turn %1 short as a dispatching measure.").arg(trainName), body, m_buttons);
}

void ShortTurnDialog::updateReturns() {
	m_returnCombo->clear();
	const int station = stationIndex();
	if (station >= 0 && station < m_returns.size())
		m_returnCombo->addItems(m_returns[station]);
	m_buttons->button(QDialogButtonBox::Ok)->setEnabled(m_returnCombo->count() > 0);
}

int ShortTurnDialog::stationIndex() const {
	return m_stationCombo->currentIndex();
}

int ShortTurnDialog::returnIndex() const {
	return m_returnCombo->currentIndex();
}

int ShortTurnDialog::turnaroundSeconds() const {
	return m_defaultTurnaround->isChecked() ? -1 : m_turnaroundSpin->value();
}
