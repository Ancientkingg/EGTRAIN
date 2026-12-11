#include "editors/TimetableVariantPanel.h"

#include "editors/EditorHelpers.h"
#include "scene/SceneIds.h"
#include "scene/SceneReferences.h"
#include "widgets/EditorLayout.h"
#include "widgets/UserPrompts.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QPushButton>
#include <QStringList>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace {

// The columns of the variant table.
constexpr int kVariantIdColumn = 0;
constexpr int kVariantNameColumn = 1;
constexpr int kVariantReplacesColumn = 2;

// The services that the variant replaces, as its row shows them.
QString replacesText(const SceneTimetableVariant& variant) {
	if (variant.replaces.empty())
		return QStringLiteral("All regular services");
	QStringList ids;
	for (const std::string& id : variant.replaces)
		ids << QString::fromStdString(id);
	return ids.join(QStringLiteral(", "));
}

} // namespace

TimetableVariantPanel::TimetableVariantPanel(QWidget* parent) : SceneEditorPanel(parent) {
	setObjectName("timetableVariantPanel");
	QVBoxLayout* variantLayout = new QVBoxLayout(this);
	variantLayout->addWidget(EditorLayout::wrappedLabel(
		"A timetable variant holds services that run instead of the regular services it replaces, for example during a closure. "
		"Put a service in a variant with its Timetable field on the Services tab. A run builds the services of a variant only "
		"while a timetable switch of its scenario is active.",
		this));
	m_variantTable = new QTableWidget(this);
	m_variantTable->setObjectName("timetableVariantTable");
	m_variantTable->setAccessibleName("Timetable variants");
	m_variantTable->setColumnCount(3);
	m_variantTable->setHorizontalHeaderLabels({"ID", "Name", "Replaces"});
	m_variantTable->setTabKeyNavigation(false);
	m_variantTable->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_variantTable->setSelectionMode(QAbstractItemView::SingleSelection);
	m_variantTable->verticalHeader()->setVisible(false);
	m_variantTable->horizontalHeader()->setStretchLastSection(true);
	variantLayout->addWidget(m_variantTable, 1);
	QHBoxLayout* variantButtonLayout = new QHBoxLayout();
	m_addVariantButton = new QPushButton("Add Variant", this);
	m_addVariantButton->setObjectName("addTimetableVariantButton");
	m_variantReplacesButton = new QPushButton("Replaces...", this);
	m_variantReplacesButton->setObjectName("timetableVariantReplacesButton");
	m_deleteVariantButton = new QPushButton("Delete", this);
	m_deleteVariantButton->setObjectName("deleteTimetableVariantButton");
	variantButtonLayout->addWidget(m_addVariantButton);
	variantButtonLayout->addWidget(m_variantReplacesButton);
	variantButtonLayout->addWidget(m_deleteVariantButton);
	variantLayout->addLayout(variantButtonLayout);

	connect(m_variantTable, &QTableWidget::itemChanged, this, &TimetableVariantPanel::commitVariantCell);
	connect(m_variantTable, &QTableWidget::currentCellChanged, this, &TimetableVariantPanel::updateVariantButtons);
	connect(m_addVariantButton, &QPushButton::clicked, this, &TimetableVariantPanel::addVariant);
	connect(m_variantReplacesButton, &QPushButton::clicked, this, &TimetableVariantPanel::editVariantReplaces);
	connect(m_deleteVariantButton, &QPushButton::clicked, this, &TimetableVariantPanel::deleteVariant);
	TimetableVariantPanel::refresh();
}

void TimetableVariantPanel::refresh() {
	const SceneModel noScene;
	const SceneModel& model = hasScene() ? m_document->model() : noScene;
	m_updatingVariantTable = true;
	const int previousRow = m_variantTable->currentRow();
	m_variantTable->setRowCount(static_cast<int>(model.timetables.size()));
	for (int row = 0; row < m_variantTable->rowCount(); ++row) {
		const SceneTimetableVariant& variant = model.timetables[static_cast<std::size_t>(row)];
		m_variantTable->setItem(row, kVariantIdColumn, new QTableWidgetItem(QString::fromStdString(variant.id)));
		m_variantTable->setItem(row, kVariantNameColumn, new QTableWidgetItem(QString::fromStdString(variant.name)));
		auto* replaces = new QTableWidgetItem(replacesText(variant));
		replaces->setFlags(replaces->flags() & ~Qt::ItemIsEditable);
		replaces->setToolTip(replaces->text());
		m_variantTable->setItem(row, kVariantReplacesColumn, replaces);
	}
	if (m_variantTable->rowCount() > 0)
		m_variantTable->setCurrentCell(std::clamp(previousRow, 0, m_variantTable->rowCount() - 1), kVariantIdColumn);
	m_updatingVariantTable = false;
	m_variantTable->setEnabled(canEdit());
	m_addVariantButton->setEnabled(canEdit());
	updateVariantButtons();
}

void TimetableVariantPanel::documentChanged(SceneDocument::ChangeKinds kinds) {
	// An edit of the panel itself shows its result: listing the variants again would replace the cell that is being taken.
	if (!m_editing && kinds.testFlag(SceneDocument::Services))
		refresh();
}

bool TimetableVariantPanel::editVariants(const QString& undoLabel, const std::function<void(SceneModel&)>& apply) {
	m_editing = true;
	const bool edited = m_document->edit(SceneDocument::Services, undoLabel, apply);
	m_editing = false;
	return edited;
}

int TimetableVariantPanel::selectedVariantRow() const {
	const int row = m_variantTable->currentRow();
	if (!hasScene() || row < 0 || row >= static_cast<int>(m_document->model().timetables.size()))
		return -1;
	return row;
}

void TimetableVariantPanel::updateVariantButtons() {
	const bool selected = canEdit() && selectedVariantRow() >= 0;
	m_variantReplacesButton->setEnabled(selected);
	m_deleteVariantButton->setEnabled(selected);
}

void TimetableVariantPanel::addVariant() {
	if (!canEdit())
		return;
	SceneTimetableVariant variant;
	variant.id = sceneUniqueTimetableVariantId(m_document->model(), "new_variant");
	variant.name = "New variant";
	if (!editVariants("Add timetable variant", [&variant](SceneModel& model) { model.timetables.push_back(variant); }))
		return;
	refresh();
	m_variantTable->setCurrentCell(m_variantTable->rowCount() - 1, kVariantNameColumn);
	emit changed();
}

void TimetableVariantPanel::editVariantReplaces() {
	const int row = selectedVariantRow();
	if (row < 0 || !canEdit())
		return;
	const SceneModel& model = m_document->model();
	const SceneTimetableVariant& variant = model.timetables[static_cast<std::size_t>(row)];
	std::vector<UserPrompts::ListChoice> choices;
	for (const SceneService& service : model.services)
		if (!sceneServiceIsVariant(service))
			choices.push_back({QString::fromStdString(service.id), QString::fromStdString(service.id)});
	// A service that the variant names but that is no regular service stays in the list, so that it can be unchecked.
	QStringList checked;
	for (const std::string& id : variant.replaces) {
		const QString text = QString::fromStdString(id);
		checked << text;
		if (std::none_of(choices.begin(), choices.end(), [&text](const UserPrompts::ListChoice& choice) { return choice.id == text; }))
			choices.push_back({QString("%1 (not a regular service)").arg(text), text});
	}
	const std::optional<QStringList> answer = m_prompts->chooseItems(this, "Replaced Services",
		QString("The regular services that timetable variant '%1' replaces. With none checked, it replaces every regular service.")
			.arg(timetableVariantLabel(variant)),
		choices, checked);
	if (!answer)
		return;
	std::vector<std::string> replaces;
	for (const QString& id : *answer)
		replaces.push_back(id.toStdString());
	if (replaces == variant.replaces)
		return;
	if (!editVariants("Change replaced services",
			[row, &replaces](SceneModel& edited) { edited.timetables[static_cast<std::size_t>(row)].replaces = std::move(replaces); }))
		return;
	refresh();
	emit changed();
}

void TimetableVariantPanel::deleteVariant() {
	const int row = selectedVariantRow();
	if (row < 0 || !canEdit())
		return;
	const SceneModel& model = m_document->model();
	const std::string id = model.timetables[static_cast<std::size_t>(row)].id;
	QStringList consumers;
	for (const std::string& consumer : sceneDirectDeleteConsumers(model, "timetable", id))
		consumers << QString::fromStdString(consumer);
	if (!consumers.isEmpty()) {
		m_prompts->showError(this, "Cannot Delete Variant",
			QString("Timetable variant '%1' is used by:\n• %2\nRemove or change these first.")
				.arg(QString::fromStdString(id), consumers.join("\n• ")),
			true);
		return;
	}
	if (!editVariants("Delete timetable variant", [row](SceneModel& edited) { edited.timetables.erase(edited.timetables.begin() + row); }))
		return;
	refresh();
	emit changed();
	reportDeleted(QString("timetable variant '%1'").arg(QString::fromStdString(id)));
}

void TimetableVariantPanel::commitVariantCell(QTableWidgetItem* item) {
	if (m_updatingVariantTable || !item || !canEdit())
		return;
	const int row = item->row();
	const SceneModel& model = m_document->model();
	if (row < 0 || row >= static_cast<int>(model.timetables.size()))
		return;
	const SceneTimetableVariant& variant = model.timetables[static_cast<std::size_t>(row)];
	const std::string value = item->text().trimmed().toStdString();
	// The cell shows the stored value again when the edit is dropped.
	const auto restore = [this, item](const std::string& text) {
		m_updatingVariantTable = true;
		item->setText(QString::fromStdString(text));
		m_updatingVariantTable = false;
	};
	if (item->column() == kVariantNameColumn) {
		if (value == variant.name)
			return;
		const std::string oldName = variant.name;
		if (!editVariants("Rename timetable variant",
				[row, &value](SceneModel& edited) { edited.timetables[static_cast<std::size_t>(row)].name = value; })) {
			restore(oldName);
			return;
		}
	} else if (item->column() == kVariantIdColumn) {
		const std::string oldId = variant.id;
		if (value == oldId)
			return;
		if (value.empty() || sceneUniqueTimetableVariantId(model, value) != value) {
			restore(oldId);
			m_prompts->showError(this, value.empty() ? "Invalid Variant ID" : "Duplicate Variant ID",
				value.empty() ? "Timetable variant IDs must not be empty." : "Choose a unique timetable variant ID.", true);
			return;
		}
		if (!editVariants("Rename timetable variant", [row, &oldId, &value](SceneModel& edited) {
				sceneRewriteTimetableReferences(edited, oldId, value);
				edited.timetables[static_cast<std::size_t>(row)].id = value;
			})) {
			restore(oldId);
			return;
		}
	} else {
		return;
	}
	restore(value);
	emit changed();
}
