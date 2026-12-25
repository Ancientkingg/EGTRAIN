#include "editors/NetworkSignallingPanel.h"

#include "scene/SectionInventory.h"
#include "scene/SignallingLevel.h"
#include "scene/SignallingLevelNames.h"
#include "widgets/ChoiceComboBox.h"

#include <QFormLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <optional>

namespace {
// The chainage from the lowest start to the highest end of the sections of every track, switch sections too, so that an
// area over it covers every section. Not found without a section.
SceneBlockExtent networkExtent(const SceneSectionInventory& inventory) {
	SceneBlockExtent extent;
	for (const SceneSectionDescriptor& section : inventory.sections) {
		const double low = std::min(section.startKm, section.endKm);
		const double high = std::max(section.startKm, section.endKm);
		extent.startKm = extent.found ? std::min(extent.startKm, low) : low;
		extent.endKm = extent.found ? std::max(extent.endKm, high) : high;
		extent.found = true;
	}
	return extent;
}

// Whether the signalling areas of the scene give every section of the inventory a level.
bool everySectionHasArea(const SceneModel& scene, const SceneSectionInventory& inventory) {
	const SceneSignallingAnalysis analysis = analyzeSignallingAreas(scene, inventory);
	return std::all_of(analysis.sections.begin(), analysis.sections.end(),
		[](const SceneSectionSignalling& section) { return section.decidingArea != SceneSectionSignalling::kNoArea; });
}

// The level of every section: the level of the areas when they all have the same one and leave no section without a level.
// None when the areas differ or leave a section uncovered, which the combo shows as Mixed.
std::optional<int> networkLevel(const SceneModel& scene, const SceneSectionInventory& inventory) {
	const std::vector<SceneSignallingArea>& areas = scene.signallingAreas;
	if (areas.empty())
		return std::nullopt;
	const int level = areas.front().level;
	const bool sameLevel = std::all_of(areas.begin(), areas.end(), [level](const SceneSignallingArea& area) { return area.level == level; });
	if (!sameLevel || !everySectionHasArea(scene, inventory))
		return std::nullopt;
	return level;
}
} // namespace

NetworkSignallingPanel::NetworkSignallingPanel(QWidget* parent) : SceneEditorPanel(parent) {
	setObjectName("networkSignallingPanel");
	auto* layout = new QVBoxLayout(this);
	auto* form = new QFormLayout();
	m_systemCombo = new ChoiceComboBox(this);
	m_systemCombo->setObjectName("networkSignallingSystemCombo");
	m_systemCombo->setToolTip("The signalling system of every section. Choosing one gives the whole network that system");
	for (int level = levelValue(SignallingLevel::Atb); level <= levelValue(SignallingLevel::Bacc); ++level) {
		m_systemCombo->addItem(QString::fromStdString(signallingLevelName(level)), level);
		m_systemCombo->setItemData(m_systemCombo->count() - 1, QString::fromStdString(signallingLevelDescription(level)),
			Qt::ToolTipRole);
	}
	form->addRow("Signalling system of the network", m_systemCombo);
	layout->addLayout(form);
	m_mixedNote = new QLabel("The sections have different systems, or some have none. The signalling areas below set the "
							 "system of each stretch.",
		this);
	m_mixedNote->setObjectName("networkSignallingMixedNote");
	m_mixedNote->setWordWrap(true);
	layout->addWidget(m_mixedNote);
	m_scenarioNote = new QLabel(this);
	m_scenarioNote->setObjectName("networkSignallingScenarioNote");
	m_scenarioNote->setTextFormat(Qt::PlainText);
	m_scenarioNote->setWordWrap(true);
	layout->addWidget(m_scenarioNote);
	connect(m_systemCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
		const QVariant level = m_systemCombo->itemData(index);
		if (level.isValid())
			chooseLevel(level.toInt());
	});
	NetworkSignallingPanel::refresh();
}

void NetworkSignallingPanel::refresh() {
	const QSignalBlocker blocker(m_systemCombo);
	// The entry Mixed follows the six levels while it is shown.
	const int levels = levelValue(SignallingLevel::Bacc) - levelValue(SignallingLevel::Atb) + 1;
	while (m_systemCombo->count() > levels)
		m_systemCombo->removeItem(levels);
	const SceneSectionInventory inventory = hasScene() ? buildSceneSectionInventory(m_document->model()) : SceneSectionInventory();
	const SceneBlockExtent extent = networkExtent(inventory);
	const bool editable = extent.found && extent.startKm < extent.endKm;
	const std::optional<int> level = editable ? networkLevel(m_document->model(), inventory) : std::nullopt;
	if (editable && !level) {
		m_systemCombo->addItem("Mixed");
		qobject_cast<QStandardItemModel*>(m_systemCombo->model())->item(levels)->setEnabled(false);
	}
	m_systemCombo->setCurrentIndex(!editable ? -1 : level ? m_systemCombo->findData(*level)
														  : levels);
	// During a run the system shows but cannot be chosen.
	m_systemCombo->setEnabled(editable && canEdit());
	m_mixedNote->setVisible(editable && !level);
	updateScenarioNote();
}

void NetworkSignallingPanel::updateScenarioNote() {
	const SceneScenario* scenario = hasScene() ? m_runSelection->selectedScenario(m_document->model()) : nullptr;
	const SafetyMarginKindName* margin = scenario ? safetyMarginKindName(scenario->safetyMarginKind) : nullptr;
	QStringList changes;
	// The level of a scenario is that of the signalling areas, so it does nothing in a case without one.
	if (scenario && scenario->signallingLevel && !m_document->model().signallingAreas.empty())
		changes << QString::fromStdString(signallingLevelName(*scenario->signallingLevel));
	if (margin)
		changes << QStringLiteral("the safety margin %1").arg(QString::fromLatin1(margin->label));
	if (!changes.isEmpty())
		m_scenarioNote->setText(QStringLiteral("This tab sets the signalling of the case. The scenario %1 sets %2.")
				.arg(QString::fromStdString(sceneScenarioLabel(m_document->model(), *scenario)), changes.join(QStringLiteral(" and "))));
	m_scenarioNote->setVisible(!changes.isEmpty());
}

void NetworkSignallingPanel::documentChanged(SceneDocument::ChangeKinds kinds) {
	if (kinds.testFlag(SceneDocument::Infrastructure))
		refresh();
	else if (kinds.testFlag(SceneDocument::Scenarios))
		updateScenarioNote();
}

void NetworkSignallingPanel::chooseLevel(int level) {
	if (!hasScene())
		return;
	const SceneModel& scene = m_document->model();
	const SceneSectionInventory inventory = buildSceneSectionInventory(scene);
	const SceneBlockExtent extent = networkExtent(inventory);
	const std::vector<SceneSignallingArea>& areas = scene.signallingAreas;
	// The one network-wide area keeps its id and range when it covers every section at the chosen level.
	bool changeLevel = areas.size() == 1 && areas.front().trackId.empty();
	if (changeLevel) {
		SceneModel chosen;
		chosen.signallingAreas = {areas.front()};
		chosen.signallingAreas.front().level = level;
		changeLevel = everySectionHasArea(chosen, inventory);
	}
	const QString levelName = QString::fromStdString(signallingLevelName(level));
	if (!changeLevel && !areas.empty()) {
		const QString question = areas.size() == 1
			? QStringLiteral("Replace the signalling area by one area for the whole network with %1?").arg(levelName)
			: QStringLiteral("Replace the %1 signalling areas by one area for the whole network with %2?").arg(areas.size()).arg(levelName);
		if (m_prompts->chooseButton(this, QStringLiteral("Signalling system of the network"), question, {QStringLiteral("Replace")}, 0)
			!= 0) {
			refresh();
			return;
		}
	}
	// The new area is the only one, so its id is free.
	const bool edited = m_document->edit(SceneDocument::Infrastructure, "Set signalling system of the network",
		[changeLevel, level, extent](SceneModel& target) {
			if (changeLevel) {
				target.signallingAreas.front().level = level;
				return;
			}
			SceneSignallingArea network;
			network.id = "network";
			network.startKm = extent.startKm;
			network.endKm = extent.endKm;
			network.level = level;
			target.signallingAreas = {network};
		});
	if (!edited) {
		refresh();
		return;
	}
	emit changed();
}
