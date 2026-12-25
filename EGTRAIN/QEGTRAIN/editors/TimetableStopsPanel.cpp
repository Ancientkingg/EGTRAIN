#include "editors/TimetableStopsPanel.h"

#include "scene/SectionInventory.h"
#include "scene/StopInsertion.h"
#include "widgets/DialogLayout.h"
#include "widgets/EditorLayout.h"
#include "widgets/ItemBackground.h"

#include <QAbstractItemDelegate>
#include <QAbstractItemView>
#include <QApplication>
#include <QBrush>
#include <QColor>
#include <QComboBox>
#include <QEvent>
#include <QFontMetrics>
#include <QFormLayout>
#include <QGridLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPersistentModelIndex>
#include <QPoint>
#include <QPushButton>
#include <QRect>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStringList>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <vector>

namespace {

// The columns of the table.
enum Column { StationColumn,
	PlatformColumn,
	DwellColumn,
	ArrivalColumn,
	DepartureColumn,
	ColumnCount };

// The number of digits that a platform, a dwell or a planned time is assumed to need at most, and the number that the
// station column keeps at least. Longer values are elided.
constexpr int kTypicalValueChars = 10;
constexpr int kMinimumStationChars = 6;

// How long the panel waits before it looks again whether a click is over, in milliseconds.
constexpr int kClickCheckInterval = 100;

// What the table shows for a platform or a planned time that a stop does not have.
QString noValueText() {
	return QStringLiteral("-");
}

// A cell of the table: the text that it shows, and as Qt::EditRole the stored value that its editor starts with, which is
// kept as Qt::UserRole.
class StopCell : public QTableWidgetItem {
public:
	QVariant data(int role) const override { return QTableWidgetItem::data(role == Qt::EditRole ? Qt::UserRole : role); }
};

// Keeps the cells of a table closed while the panel changes its rows or its current cell. A cell opens when it becomes the
// current one.
class ClosedCells {
public:
	explicit ClosedCells(QTableWidget* table) : m_table(table), m_triggers(table->editTriggers()) {
		m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	}
	~ClosedCells() { m_table->setEditTriggers(m_triggers); }
	Q_DISABLE_COPY_MOVE(ClosedCells)

private:
	QTableWidget* m_table;
	QAbstractItemView::EditTriggers m_triggers;
};

} // namespace

/// The delegate of the table. It gives the value of the open cell to the panel, which puts it in the service or refuses
/// it, and it decides what the keys in a cell do. The table itself only shows the service.
class TimetableStopsPanel::CellDelegate : public ChoiceCellDelegate {
public:
	/// The delegate of the table of `panel`; `parent` owns it.
	CellDelegate(TimetableStopsPanel& panel, QObject* parent) : ChoiceCellDelegate(parent), m_panel(panel) {}

	/// No cell opens while the scene cannot be edited.
	QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
		m_loaded = false;
		return m_panel.canEdit() ? ChoiceCellDelegate::createEditor(parent, option, index) : nullptr;
	}
	/// Puts the stored value in a new editor. From then on the editor keeps what is typed in it, also when the table is
	/// filled again. Any change of its text brings the cell back into view when the table was scrolled away from it, and
	/// takes the message about the last refused value away.
	void setEditorData(QWidget* editor, const QModelIndex& index) const override {
		if (m_loaded)
			return;
		m_loaded = true;
		ChoiceCellDelegate::setEditorData(editor, index);
		fitToText(editor, index);
		QObject::connect(textField(editor), &QLineEdit::textChanged, editor, [this, editor, cell = QPersistentModelIndex(index)] {
			m_panel.m_table->scrollTo(cell);
			fitToText(editor, cell);
			m_panel.refuse(QString());
		});
	}
	/// A field in which text is typed is as wide as its text, also where the cell is narrower.
	void updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
		ChoiceCellDelegate::updateEditorGeometry(editor, option, index);
		fitToText(editor, index);
	}
	/// Gives the value of a cell that is being left to the panel.
	void setModelData(QWidget* editor, QAbstractItemModel* /*model*/, const QModelIndex& index) const override {
		const Value value = valueOf(editor);
		m_panel.leaveCell(index.row(), index.column(), value.text, value.offered);
	}
	/// Paints the colour of a stop with a problem behind its cells.
	void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
		paintItemBackground(painter, option, index);
		ChoiceCellDelegate::paint(painter, option, index);
	}
	/// Closes the open editor without taking its value.
	void dropOpenEditor() {
		if (QWidget* editor = openEditor())
			emit closeEditor(editor, RevertModelCache);
	}

protected:
	/// The stations or the platforms that the panel offers in the cell.
	std::vector<Choice> choices(const QModelIndex& index) const override { return m_panel.cellChoices(index.row(), index.column()); }
	/// A choice in the list is taken as Return takes it.
	void choiceMade() override { acceptAndClose(SubmitModelCache); }
	/// Return, Tab, Shift+Tab and the keys that move to another row take the value first, and do nothing else when it is
	/// refused. Escape closes the cell, also from the list of a new stop or of a platform that has to be chosen.
	bool eventFilter(QObject* watched, QEvent* event) override {
		QWidget* editor = openEditor();
		if (!editor || event->type() != QEvent::KeyPress)
			return ChoiceCellDelegate::eventFilter(watched, event);
		const auto* press = static_cast<QKeyEvent*>(event);
		auto* combo = qobject_cast<QComboBox*>(editor);
		const bool draftList = m_panel.m_draft && combo && watched == combo->view();
		if (press->matches(QKeySequence::Cancel) && (watched == editor || draftList)) {
			if (draftList)
				closeLists(*combo);
			m_panel.cancelCell();
			return true;
		}
		if (watched != editor)
			return ChoiceCellDelegate::eventFilter(watched, event);
		// The table moves to the other row when the key reaches it.
		if (isRowKey(*press))
			return !accept();
		switch (press->key()) {
			case Qt::Key_Return:
			case Qt::Key_Enter: acceptAndClose(SubmitModelCache); return true;
			case Qt::Key_Tab: acceptAndClose(EditNextItem); return true;
			case Qt::Key_Backtab: acceptAndClose(EditPreviousItem); return true;
			default: return ChoiceCellDelegate::eventFilter(watched, event);
		}
	}

private:
	// What an editor holds: the id of a choice or the text, and whether a text in a cell with choices is one of them.
	struct Value {
		QString text;
		bool offered = true;
	};

	static QLineEdit* textField(QWidget* editor) {
		auto* combo = qobject_cast<QComboBox*>(editor);
		return combo ? combo->lineEdit() : qobject_cast<QLineEdit*>(editor);
	}
	static Value valueOf(QWidget* editor) {
		const QString text = textField(editor)->text().trimmed();
		const auto* combo = qobject_cast<QComboBox*>(editor);
		if (!combo)
			return {text, true};
		const std::optional<QString> id = chosenId(*combo);
		return {id.value_or(text), id || text.isEmpty()};
	}
	// Makes a field in which text is typed as wide as its text, and at least as wide as its cell. It stays inside the table,
	// so in the last column it grows over the cells to its left. The table can have scrolled since the cell was opened.
	void fitToText(QWidget* editor, const QModelIndex& index) const {
		auto* field = qobject_cast<QLineEdit*>(editor);
		if (!field)
			return;
		const QRect cell = m_panel.m_table->visualRect(index);
		const QFontMetrics metrics = field->fontMetrics();
		// The hint is the widest character and the space around the text. The cursor needs a pixel after the text.
		const int spacing = field->minimumSizeHint().width() - metrics.maxWidth() + 1;
		const int available = field->parentWidget()->width();
		const int width = std::min(std::max(cell.width(), metrics.horizontalAdvance(field->text()) + spacing), available);
		// The field limits its own width to the room at the right of its cell.
		field->setMaximumWidth(QWIDGETSIZE_MAX);
		field->setGeometry(std::min(cell.x(), available - width), cell.y(), width, cell.height());
	}
	// Gives the value of the open editor to the panel. True when the stop has it, and the editor can close. Otherwise the
	// editor stays open, or the edit goes on in the cell that is opened for it. The text of an editor that stays open, also
	// because there is no row to move to, is selected, so that what is typed next replaces it.
	bool accept() {
		const int row = m_panel.m_table->currentRow();
		const Value value = valueOf(openEditor());
		const Take take = m_panel.takeCell(row, m_panel.m_table->currentColumn(), value.text, value.offered);
		if (take == Take::NeedsPlatform)
			m_panel.openChoices(row, PlatformColumn);
		else if (take == Take::Added)
			m_panel.openCell(row, DwellColumn);
		else if (openEditor())
			textField(openEditor())->selectAll();
		return take == Take::Taken;
	}
	void acceptAndClose(EndEditHint hint) {
		if (!accept())
			return;
		if (QWidget* editor = openEditor())
			emit closeEditor(editor, hint);
	}

	TimetableStopsPanel& m_panel;
	// The open editor has the stored value.
	mutable bool m_loaded = false;
};

TimetableStopsPanel::TimetableStopsPanel(QWidget* parent) : SceneEditorPanel(parent) {
	setObjectName("timetableStopsPanel");
	QVBoxLayout* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	// In a narrow dock the time mode goes below its label.
	auto* timeModeLayout = new QFormLayout();
	timeModeLayout->setRowWrapPolicy(QFormLayout::WrapLongRows);
	m_timeModeCombo = new QComboBox(this);
	m_timeModeCombo->setObjectName("timetableTimeModeCombo");
	m_timeModeCombo->addItem("Elapsed offsets (s)", false);
	m_timeModeCombo->addItem("Clock time", true);
	timeModeLayout->addRow("Planned time display", m_timeModeCombo);
	m_timeBaseLabel = new QLabel(this);
	m_timeBaseLabel->setObjectName("timetableTimeBaseLabel");
	m_timeBaseLabel->setWordWrap(true);
	layout->addLayout(timeModeLayout);
	layout->addWidget(m_timeBaseLabel);
	m_emptyLabel = EditorLayout::emptyStateLabel(this);
	m_emptyLabel->setObjectName("timetableEmptyStateLabel");
	layout->addWidget(m_emptyLabel);
	m_table = new QTableWidget(this);
	m_table->setObjectName("timetableStopTable");
	m_table->setColumnCount(ColumnCount);
	m_table->setAccessibleName("Timetable stops");
	// The headers have two lines, so that the five columns fit the width of the dock.
	m_table->setHorizontalHeaderLabels({"Station", "Stop\nplatform", "Minimum\ndwell (s)", "Planned\narrival", "Planned\ndeparture"});
	// A narrow column cuts its header, so each header carries its whole text as a tooltip.
	for (int column = 0; column < m_table->columnCount(); ++column) {
		QTableWidgetItem* header = m_table->horizontalHeaderItem(column);
		header->setToolTip(header->text().replace(QLatin1Char('\n'), QLatin1Char(' ')));
	}
	// The keys and the click that open the selected cell are connected below. SelectedClicked would wait for a double click
	// first, and the table would search its rows for what is typed meanwhile.
	m_table->setEditTriggers(QAbstractItemView::CurrentChanged | QAbstractItemView::AnyKeyPressed);
	m_cellDelegate = new CellDelegate(*this, m_table);
	m_table->setItemDelegate(m_cellDelegate);
	m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_table->setSelectionMode(QAbstractItemView::SingleSelection);
	m_table->setAlternatingRowColors(true);
	// Tab leaves the table and the arrow keys move between the cells.
	m_table->setTabKeyNavigation(false);
	m_table->setWordWrap(false);
	m_table->setTextElideMode(Qt::ElideRight);
	m_table->verticalHeader()->setVisible(false);
	// fitColumns sets the widths, so that the station takes the width that the other columns leave.
	m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
	m_table->installEventFilter(this);
	m_table->viewport()->installEventFilter(this);
	m_table->verticalScrollBar()->installEventFilter(this);
	m_table->horizontalHeader()->installEventFilter(this);
	layout->addWidget(m_table);
	m_statusLabel = new QLabel(this);
	m_statusLabel->setObjectName("timetableStatusLabel");
	DialogLayout::setStatus(m_statusLabel, DialogLayout::Severity::Neutral, QString());
	layout->addWidget(m_statusLabel);
	QGridLayout* buttonLayout = new QGridLayout();
	m_addButton = new QPushButton("Add Stop", this);
	m_addButton->setObjectName("addTimetableStopButton");
	m_insertAfterButton = new QPushButton("Insert After Selected", this);
	m_insertAfterButton->setObjectName("insertTimetableStopAfterButton");
	m_removeButton = new QPushButton("Remove Stop", this);
	m_removeButton->setObjectName("removeTimetableStopButton");
	m_moveUpButton = new QPushButton("Move Up", this);
	m_moveUpButton->setObjectName("moveTimetableStopUpButton");
	m_moveDownButton = new QPushButton("Move Down", this);
	m_moveDownButton->setObjectName("moveTimetableStopDownButton");
	// Two columns, so that the buttons fit a narrow dock.
	buttonLayout->addWidget(m_addButton, 0, 0);
	buttonLayout->addWidget(m_removeButton, 0, 1);
	buttonLayout->addWidget(m_insertAfterButton, 1, 0, 1, 2);
	buttonLayout->addWidget(m_moveUpButton, 2, 0);
	buttonLayout->addWidget(m_moveDownButton, 2, 1);
	QWidget::setTabOrder(m_addButton, m_removeButton);
	layout->addLayout(buttonLayout);

	// The key of the table that opens a cell differs between the systems, so the panel takes all of them. The selected cell
	// can be out of view.
	for (const auto key : {Qt::Key_Return, Qt::Key_Enter, Qt::Key_F2}) {
		auto* shortcut = new QShortcut(QKeySequence(key), m_table);
		shortcut->setContext(Qt::WidgetShortcut);
		connect(shortcut, &QShortcut::activated, this, [this] {
			m_table->scrollTo(m_table->currentIndex());
			openCell(m_table->currentRow(), m_table->currentColumn());
		});
	}
	connect(m_table, &QTableWidget::cellPressed, this, [this](int row, int column) {
		if (!m_cellDelegate->openEditor())
			openCell(row, column);
	});
	connect(m_table, &QTableWidget::currentCellChanged, this, &TimetableStopsPanel::updateActions);
	// The line under the table takes its height from the table, which keeps the open cell in view.
	connect(m_table->verticalScrollBar(), &QScrollBar::rangeChanged, this, [this] {
		if (m_cellDelegate->openEditor())
			m_table->scrollTo(m_table->currentIndex());
	});
	connect(m_addButton, &QPushButton::clicked, this, &TimetableStopsPanel::addStop);
	connect(m_insertAfterButton, &QPushButton::clicked, this, &TimetableStopsPanel::insertStopAfterSelected);
	connect(m_removeButton, &QPushButton::clicked, this, &TimetableStopsPanel::removeStop);
	connect(m_moveUpButton, &QPushButton::clicked, this, &TimetableStopsPanel::moveStopUp);
	connect(m_moveDownButton, &QPushButton::clicked, this, &TimetableStopsPanel::moveStopDown);
	connect(m_timeModeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
		if (index < 0)
			return;
		// The time that is being typed is one of the display that is left.
		forgetRefusal();
		commitPendingEditors();
		m_clockMode = m_timeModeCombo->itemData(index).toBool();
		refresh();
	});
	TimetableStopsPanel::refresh();
}

TimetableStopsPanel::~TimetableStopsPanel() {
	// A cell that loses the focus later in the teardown edits nothing.
	m_cellDelegate->dropOpenEditor();
}

void TimetableStopsPanel::documentReplaced() {
	m_cellDelegate->dropOpenEditor();
	m_draft.reset();
	m_refusal.clear();
	refresh();
}

void TimetableStopsPanel::documentChanged(SceneDocument::ChangeKinds kinds) {
	// The base time sets the planned times, and the infrastructure decides where a stop is on its route.
	if (!(kinds & (SceneDocument::CaseSettings | SceneDocument::Infrastructure)))
		return;
	takePendingText();
	refresh();
}

void TimetableStopsPanel::setServiceId(const QString& serviceId) {
	const std::string id = serviceId.toStdString();
	// The service panel shows the same service again while it or another panel is in the middle of an edit, such as another
	// route, which gives the open cell other stations.
	if (id == m_serviceId) {
		takePendingText();
	} else {
		forgetRefusal();
		commitPendingEditors();
	}
	m_serviceId = id;
	refresh();
}

int TimetableStopsPanel::serviceRow() const {
	if (!hasScene() || m_serviceId.empty())
		return -1;
	const auto& services = m_document->model().services;
	const auto found = std::find_if(services.begin(), services.end(), [this](const SceneService& service) { return service.id == m_serviceId; });
	return found == services.end() ? -1 : static_cast<int>(found - services.begin());
}

std::size_t TimetableStopsPanel::stopPosition(int row) const {
	return static_cast<std::size_t>(m_draft && m_draft->adding && row > m_draft->row ? row - 1 : row);
}

const SceneStop& TimetableStopsPanel::shownStop(const SceneService& service, int row) const {
	return m_draft && m_draft->row == row ? m_draft->stop : service.stops[stopPosition(row)];
}

SceneRouteTraversal TimetableStopsPanel::stopVisits(const SceneModel& model, const SceneService& service, int row, std::string& problem) const {
	if (isNewRow(row))
		return TimetableStops::insertionVisits(model, service, stopPosition(row), problem);
	SceneRouteTraversal visits = sceneRemainingStopTraversal(model, service, stopPosition(row));
	if (visits.visits.empty())
		problem = sceneStopInsertionWindow(model, service, stopPosition(row)).problem;
	return visits;
}

std::vector<ChoiceCellDelegate::Choice> TimetableStopsPanel::cellChoices(int row, int column) const {
	const int serviceIndex = serviceRow();
	if (serviceIndex < 0 || (column != StationColumn && column != PlatformColumn))
		return {};
	const SceneModel& model = m_document->model();
	const SceneService& service = model.services[static_cast<std::size_t>(serviceIndex)];
	std::string problem;
	const SceneRouteTraversal visits = stopVisits(model, service, row, problem);
	const SceneStop& stop = shownStop(service, row);
	return column == StationColumn ? TimetableStops::stationChoices(model, visits, stop)
								   : TimetableStops::platformChoices(visits, stop, problem.empty());
}

void TimetableStopsPanel::refresh() {
	const int serviceIndex = serviceRow();
	const bool hasService = serviceIndex >= 0;
	const bool editorAvailable = hasService && canEdit();
	if (!editorAvailable) {
		m_cellDelegate->dropOpenEditor();
		m_draft.reset();
	}
	const SceneModel noScene;
	const SceneModel& model = m_document ? m_document->model() : noScene;
	m_timeBaseLabel->setText(hasService ? TimetableStops::baseTimeText(model, m_clockMode) : QString());
	m_timeBaseLabel->setVisible(!m_timeBaseLabel->text().isEmpty());
	m_timeModeCombo->setEnabled(editorAvailable);
	const int stopCount = hasService ? static_cast<int>(model.services[static_cast<std::size_t>(serviceIndex)].stops.size()) : 0;
	const int rowCount = stopCount + (m_draft && m_draft->adding ? 1 : 0);
	QString emptyText;
	if (!hasScene())
		emptyText = QStringLiteral("Open a case to edit services.");
	else if (!model.services.empty() && !hasService)
		emptyText = QStringLiteral("Select a service to edit its timetable.");
	else if (!hasService)
		emptyText = canEdit() ? QStringLiteral("No services. Use Add Service.") : QStringLiteral("No services.");
	else if (rowCount == 0)
		emptyText = editorAvailable ? QStringLiteral("No stops. Use Add Stop.") : QStringLiteral("No stops.");
	DialogLayout::setHelp(m_emptyLabel, emptyText);
	{
		const QSignalBlocker blocker(m_table);
		const ClosedCells closed(m_table);
		const int previousRow = m_table->currentRow();
		const int previousColumn = m_table->currentColumn();
		m_table->setRowCount(rowCount);
		m_resolutions.assign(static_cast<std::size_t>(rowCount), SceneStopResolutionStatus::Resolved);
		if (hasService) {
			const SceneService& service = model.services[static_cast<std::size_t>(serviceIndex)];
			const std::vector<SceneStopResolution> resolutions = resolveSceneServiceStops(model, service, sceneServiceTraversal(model, service));
			for (int row = 0; row < rowCount; ++row) {
				SceneStopResolutionStatus& status = m_resolutions[static_cast<std::size_t>(row)];
				if (!m_draft || m_draft->row != row)
					status = resolutions[stopPosition(row)].status;
				else if (!m_draft->stop.stationId.empty())
					status = SceneStopResolutionStatus::AmbiguousPlatform;
				showStop(model, service, row);
			}
		}
		m_table->setEnabled(editorAvailable);
		if (rowCount > 0)
			m_table->setCurrentCell(std::clamp(previousRow, 0, rowCount - 1), std::max(previousColumn, 0));
		else
			m_table->clearSelection();
	}
	callAfterEvent(&TimetableStopsPanel::fitColumns);
	updateActions();
	emit timetableRefreshed();
}

void TimetableStopsPanel::showStop(const SceneModel& model, const SceneService& service, int row) {
	const SceneStop& stop = shownStop(service, row);
	const bool draft = m_draft && m_draft->row == row;
	const bool unchosen = draft && stop.stationId.empty();
	const QString station = unchosen ? QString() : TimetableStops::stationDisplayName(model, stop.stationId);
	const QString stationId = QString::fromStdString(stop.stationId);
	const QString platformId = QString::fromStdString(stop.platformId);
	const StopDraftFields fields = stopDraftFields(stop, m_clockMode, TimetableStops::baseTimeToSeconds(model.baseTime));
	// A stop that the minimum dwell of its station makes longer shows both dwells and says why.
	const auto stopStation = std::find_if(model.stations.begin(), model.stations.end(),
		[&stop](const SceneStation& candidate) { return candidate.id == stop.stationId; });
	const bool raised = stopStation != model.stations.end() && sceneStationMinimumDwellSeconds(*stopStation, service.id) > stop.dwellSeconds;
	const std::array<QString, ColumnCount> values = {stationId, platformId, fields.dwellText, fields.arrivalText, fields.departureText};
	std::array<QString, ColumnCount> shown = values;
	shown[StationColumn] = station;
	if (raised)
		shown[DwellColumn] += QStringLiteral(" \u2192 %1").arg(stopStation->minimumDwellSeconds);
	for (const Column column : {PlatformColumn, ArrivalColumn, DepartureColumn})
		if (shown[column].isEmpty())
			shown[column] = noValueText();

	const SceneStopResolutionStatus status = m_resolutions[static_cast<std::size_t>(row)];
	const QString problem = TimetableStops::stopResolutionText(status);
	QStringList notes = {problem};
	if (raised)
		notes << QString::fromStdString(sceneStationMinimumDwellText(*stopStation));
	notes.removeAll(QString());
	// A stop with a problem has the colours of the callout that names it (egtrain.qss).
	QBrush background;
	QBrush foreground;
	if (const auto severity = TimetableStops::stopResolutionSeverity(status)) {
		const bool warning = *severity == DialogLayout::Severity::Warning;
		background = QColor(warning ? QStringLiteral("#f5eadc") : QStringLiteral("#f7e8e6"));
		foreground = QColor(warning ? QStringLiteral("#74451c") : QStringLiteral("#81352d"));
	}
	for (int column = 0; column < ColumnCount; ++column) {
		QTableWidgetItem* item = m_table->item(row, column);
		if (!item) {
			item = new StopCell;
			m_table->setItem(row, column, item);
		}
		const QString& text = shown[static_cast<std::size_t>(column)];
		item->setText(text);
		item->setData(Qt::UserRole, values[static_cast<std::size_t>(column)]);
		QStringList lines = notes;
		lines << (column == StationColumn && !unchosen ? QString("Station %1 [%2]").arg(station, stationId) : text);
		item->setToolTip(lines.join(QLatin1Char('\n')));
		item->setData(Qt::AccessibleDescriptionRole, problem);
		item->setBackground(background);
		item->setForeground(foreground);
		// Until a draft is complete, only what it still needs can be edited.
		const bool editable = !draft || column == StationColumn || (column == PlatformColumn && !unchosen);
		if (item->flags().testFlag(Qt::ItemIsEditable) != editable)
			item->setFlags(item->flags().setFlag(Qt::ItemIsEditable, editable));
	}
}

bool TimetableStopsPanel::eventFilter(QObject* watched, QEvent* event) {
	const bool onCells = watched == m_table->viewport();
	switch (event->type()) {
		case QEvent::FontChange:
			if (watched == m_table->horizontalHeader())
				fitColumns();
			break;
		case QEvent::Resize:
			if (onCells)
				fitColumns();
			break;
		case QEvent::MouseButtonPress:
			if (onCells) {
				const auto* press = static_cast<QMouseEvent*>(event);
				const QPoint position = press->position().toPoint();
				// An open cell passes on a press that it has no use for, such as one on the edge of its combo. The cells behind it
				// do not get that press.
				const QWidget* editor = m_cellDelegate->openEditor();
				if (editor && editor->geometry().contains(position))
					return true;
				m_pressedCell = m_table->indexAt(position);
				m_pressTime = press->timestamp();
			}
			break;
		// The cells can move once a press has opened one: the row of a new stop goes, or the line under the table appears. The
		// rest of the click is for the cell that is open, and not for the one that is under the pointer by then.
		case QEvent::MouseMove:
		case QEvent::MouseButtonRelease:
			if (onCells)
				return true;
			break;
		case QEvent::MouseButtonDblClick: {
			// The second press closes the open cell when it lands beside it, also on the frame or the scroll bar of the table.
			// Where the first press only closed a list, as on macOS, the second one is an ordinary press.
			const auto* press = static_cast<QMouseEvent*>(event);
			const bool second = press->timestamp() - m_pressTime < static_cast<quint64>(QApplication::doubleClickInterval());
			if (!second && !onCells)
				break;
			const QModelIndex cell = second ? QModelIndex(m_pressedCell) : m_table->indexAt(press->position().toPoint());
			// The filter also gets the clicks on a table that is disabled.
			if (cell.isValid() && m_table->isEnabled() && !m_cellDelegate->openEditor())
				openCell(cell.row(), cell.column());
			return true;
		}
		default: break;
	}
	return SceneEditorPanel::eventFilter(watched, event);
}

void TimetableStopsPanel::callAfterEvent(void (TimetableStopsPanel::*change)()) {
	QMetaObject::invokeMethod(this, change, Qt::QueuedConnection);
}

void TimetableStopsPanel::fitColumns() {
	const QHeaderView* header = m_table->horizontalHeader();
	const QFontMetrics metrics(m_table->font());
	// The space that a cell keeps around its text.
	const int margin = 2 * (m_table->style()->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, m_table) + 1);
	QStyleOptionViewItem option;
	option.initFrom(m_table);
	option.widget = m_table;
	option.font = m_table->font();
	option.fontMetrics = metrics;
	const int minimum = header->minimumSectionSize();
	const int typicalValue = metrics.horizontalAdvance(QString(kTypicalValueChars, QLatin1Char('0'))) + margin;
	const int minimumStation = std::max(minimum, metrics.horizontalAdvance(QString(kMinimumStationChars, QLatin1Char('0'))) + margin);
	std::array<int, ColumnCount> widths{};
	int wanted = 0;
	// A clock time is hard to read when it is elided, so its column is as wide as the longest time, with any day prefix,
	// and the other columns give up room first.
	const auto isClockTime = [this](int column) { return m_clockMode && column >= ArrivalColumn; };
	int kept = 0;
	for (int column = PlatformColumn; column < ColumnCount; ++column) {
		const bool clockTime = isClockTime(column);
		int widest = 0;
		for (int row = 0; row < m_table->rowCount(); ++row) {
			// The delegate reports what its style needs to draw the text whole, which can be more than the advance of the text.
			const QModelIndex cell = m_table->model()->index(row, column);
			widest = std::max(widest, m_table->itemDelegate()->sizeHint(option, cell).width());
		}
		int& width = widths[static_cast<std::size_t>(column)];
		width = std::max(header->sectionSizeHint(column), clockTime ? widest : std::min(widest, typicalValue));
		wanted += width;
		if (clockTime)
			kept += width;
	}
	const int available = m_table->viewport()->width();
	// The station keeps its whole header where the other columns can give up the room for it and the clock times stay whole,
	// and six digits otherwise.
	std::array<int, ColumnCount> fitted{};
	for (const int station : {std::max(minimumStation, header->sectionSizeHint(StationColumn)), minimumStation}) {
		const int room = std::max(available - station, 0);
		// While the kept columns fit, only the others are shortened.
		const bool keepClockTimes = wanted > room && kept < room;
		int used = 0;
		fitted = widths;
		for (int column = PlatformColumn; column < ColumnCount; ++column) {
			int& width = fitted[static_cast<std::size_t>(column)];
			if (keepClockTimes) {
				if (!isClockTime(column))
					width = std::max(width * (room - kept) / (wanted - kept), minimum);
			} else if (wanted > room) {
				width = std::max(width * room / wanted, minimum);
			}
			used += width;
		}
		fitted[StationColumn] = std::max(available - used, station);
		if (used <= room && kept < room)
			break;
	}
	for (int column = 0; column < ColumnCount; ++column)
		m_table->setColumnWidth(column, fitted[static_cast<std::size_t>(column)]);
}

void TimetableStopsPanel::updateActions() {
	const bool editorAvailable = serviceRow() >= 0 && canEdit();
	const int selectedRow = m_table->currentRow();
	const bool hasSelection = editorAvailable && selectedRow >= 0 && selectedRow < m_table->rowCount() && !isNewRow(selectedRow);
	m_addButton->setEnabled(editorAvailable);
	m_insertAfterButton->setEnabled(hasSelection);
	m_removeButton->setEnabled(hasSelection);
	m_moveUpButton->setEnabled(hasSelection && selectedRow > 0);
	m_moveDownButton->setEnabled(hasSelection && selectedRow + 1 < m_table->rowCount());
	callAfterEvent(&TimetableStopsPanel::updateStatus);
}

void TimetableStopsPanel::updateStatus() {
	// The document has another revision after an edit, also after Undo. An edit by the click or the key that led to the refusal
	// does not count, so that the user sees why the value was not taken: on Windows a button takes the focus from the open cell
	// with the press, and moves the stop with the release.
	const quint64 revision = m_document ? m_document->revision() : 0;
	if (m_refusalRevision.value_or(revision) != revision)
		m_refusal.clear();
	if (QApplication::mouseButtons() == Qt::NoButton)
		m_refusalRevision = revision;
	else if (!m_refusalRevision)
		QTimer::singleShot(kClickCheckInterval, this, &TimetableStopsPanel::updateStatus);
	const int row = m_table->currentRow();
	const SceneStopResolutionStatus status = row >= 0 && row < static_cast<int>(m_resolutions.size())
		? m_resolutions[static_cast<std::size_t>(row)]
		: SceneStopResolutionStatus::Resolved;
	if (m_refusal.isEmpty())
		DialogLayout::setStatus(m_statusLabel, TimetableStops::stopResolutionSeverity(status).value_or(DialogLayout::Severity::Neutral),
			TimetableStops::stopResolutionText(status));
	else
		DialogLayout::setStatus(m_statusLabel, DialogLayout::Severity::Error, m_refusal);
}

void TimetableStopsPanel::refuse(const QString& message) {
	if (message.isEmpty() && m_refusal.isEmpty())
		return;
	m_refusal = message;
	m_refusalRevision.reset();
	callAfterEvent(&TimetableStopsPanel::updateStatus);
}

void TimetableStopsPanel::forgetRefusal() {
	if (m_refusalRevision)
		refuse(QString());
}

void TimetableStopsPanel::selectCell(int row, int column) {
	const ClosedCells closed(m_table);
	m_table->setCurrentCell(row, column);
}

void TimetableStopsPanel::openCell(int row, int column) {
	m_cellDelegate->dropOpenEditor();
	selectCell(row, column);
	QTableWidgetItem* item = m_table->item(row, column);
	if (item && item->flags().testFlag(Qt::ItemIsEditable))
		m_table->editItem(item);
}

void TimetableStopsPanel::openChoices(int row, int column) {
	// The list opens at the place of its cell, so what moves the cell comes first.
	m_cellDelegate->dropOpenEditor();
	selectCell(row, column);
	fitColumns();
	updateStatus();
	layout()->activate();
	m_table->scrollTo(m_table->currentIndex());
	openCell(row, column);
	auto* combo = qobject_cast<QComboBox*>(m_cellDelegate->openEditor());
	if (!combo)
		return;
	combo->showPopup();
	// The first item of a platform cell has no id: it stands for no platform.
	combo->view()->setCurrentIndex(combo->model()->index(combo->itemData(0).toString().isEmpty() ? 1 : 0, combo->modelColumn()));
}

void TimetableStopsPanel::beginStop(int row) {
	Draft draft;
	draft.row = row;
	draft.adding = true;
	draft.returnTo = m_table->currentIndex();
	{
		const ClosedCells closed(m_table);
		m_table->insertRow(row);
	}
	m_draft = std::move(draft);
	refresh();
	openChoices(row, StationColumn);
}

void TimetableStopsPanel::dropDraft() {
	if (!m_draft)
		return;
	const Draft draft = *m_draft;
	m_draft.reset();
	if (draft.adding) {
		const ClosedCells closed(m_table);
		const bool selected = m_table->currentRow() == draft.row;
		m_table->removeRow(draft.row);
		if (selected && draft.returnTo.isValid())
			m_table->setCurrentIndex(draft.returnTo);
	}
	refresh();
}

void TimetableStopsPanel::cancelCell() {
	m_cellDelegate->dropOpenEditor();
	refuse(QString());
	dropDraft();
}

void TimetableStopsPanel::commitPendingEditors() {
	// The window answers changed() by taking the text of every panel, also while the panel tells an edit of its own. The
	// open cell has just given its value then, and closes once the edit is told.
	if (m_editing)
		return;
	m_cellDelegate->commitOpenEditor();
	dropDraft();
}

TimetableStopsPanel::Take TimetableStopsPanel::takeCell(int row, int column, const QString& value, bool offered) {
	const int serviceIndex = serviceRow();
	if (m_editing || !canEdit() || serviceIndex < 0)
		return Take::Refused;
	const SceneModel& model = m_document->model();
	const SceneService& service = model.services[static_cast<std::size_t>(serviceIndex)];
	const bool adding = isNewRow(row);
	const std::size_t position = stopPosition(row);
	SceneStop stop = shownStop(service, row);
	StopDraftFields fields = stopDraftFields(stop, m_clockMode, TimetableStops::baseTimeToSeconds(model.baseTime));
	std::string problem;
	if (!offered) {
		stopVisits(model, service, row, problem);
		if (!problem.empty())
			refuse(QString::fromStdString(problem));
		else
			refuse((column == StationColumn ? QStringLiteral("The route does not reach '%1' here. Choose a station from the list.")
											: QStringLiteral("The route does not use platform '%1' here. Choose a platform from the list."))
					.arg(value));
		return Take::Refused;
	}
	switch (column) {
		case StationColumn: {
			const std::string station = value.toStdString();
			if (station == stop.stationId)
				break;
			stop.stationId = station;
			// The stop keeps its platform where the route reaches it at the new station too, and else takes the only one.
			const std::vector<std::string> platforms = TimetableStops::platformsAt(stopVisits(model, service, row, problem), station);
			if (std::find(platforms.begin(), platforms.end(), stop.platformId) == platforms.end())
				stop.platformId = platforms.size() == 1 ? platforms.front() : std::string();
			break;
		}
		case PlatformColumn: stop.platformId = value.toStdString(); break;
		case DwellColumn: fields.dwellText = value; break;
		case ArrivalColumn: fields.arrivalText = value; break;
		default: fields.departureText = value; break;
	}
	const StopDraftCheck check = validateStopDraft(model, service, position, adding, stop, fields);
	if (!check.ok && column == StationColumn && check.field == StopDraftField::Platform) {
		if (!m_draft)
			m_draft.emplace();
		m_draft->row = row;
		m_draft->stop = std::move(stop);
		refuse(QString());
		refresh();
		return Take::NeedsPlatform;
	}
	if (!check.ok) {
		refuse(check.message);
		return Take::Refused;
	}
	if (!adding && TimetableStops::sameStop(check.stop, service.stops[position]))
		return Take::Taken;
	m_refusal.clear();
	const bool edited = editStops(adding ? QStringLiteral("Add timetable stop") : QStringLiteral("Edit timetable stop"),
		[&check, position, adding](const SceneModel& scene, SceneService& shown) {
			if (adding)
				insertSceneStop(scene, shown, position, check.stop);
			else
				shown.stops[position] = check.stop;
		});
	if (!edited)
		return Take::Refused;
	return adding ? Take::Added : Take::Taken;
}

void TimetableStopsPanel::leaveCell(int row, int column, const QString& value, bool offered) {
	// A new stop without a station leaves nothing to tell.
	const bool nothingChosen = isNewRow(row) && column == StationColumn && value.isEmpty();
	if (!nothingChosen && takeCell(row, column, value, offered) == Take::NeedsPlatform)
		refuse(TimetableStops::stopResolutionText(SceneStopResolutionStatus::AmbiguousPlatform));
	if (!m_draft)
		return;
	if (!m_draft->adding) {
		dropDraft();
		return;
	}
	// The table is in the middle of leaving the cell, so the row of a new stop goes after that, unless another cell of the
	// row is open then.
	QMetaObject::invokeMethod(
		this, [this] {
			if (m_draft && !(m_cellDelegate->openEditor() && isNewRow(m_table->currentRow())))
				dropDraft();
		},
		Qt::QueuedConnection);
}

bool TimetableStopsPanel::editStops(const QString& label, const std::function<void(const SceneModel&, SceneService&)>& apply, int selectRow) {
	const int serviceIndex = serviceRow();
	const QScopedValueRollback<bool> editing(m_editing, true);
	if (!m_document->edit(SceneDocument::Services, label,
			[serviceIndex, &apply](SceneModel& model) { apply(model, model.services[static_cast<std::size_t>(serviceIndex)]); }))
		return false;
	// The stop of the draft is in the service now.
	m_draft.reset();
	refresh();
	if (selectRow >= 0)
		selectCell(selectRow, m_table->currentColumn());
	emit changed();
	return true;
}

void TimetableStopsPanel::addStop() {
	forgetRefusal();
	// On macOS a button does not take the focus, so a field can still hold typed text when Add Stop is clicked. The window
	// takes that text now, before the row opens. It can rename the service, which is looked up after it.
	emit commitPendingEditsRequested();
	commitPendingEditors();
	const int serviceIndex = serviceRow();
	if (!canEdit() || serviceIndex < 0)
		return;
	const SceneModel& model = m_document->model();
	const SceneService& service = model.services[static_cast<std::size_t>(serviceIndex)];
	for (std::size_t position = service.stops.size() + 1; position-- > 0;) {
		std::string problem;
		if (!TimetableStops::insertionVisits(model, service, position, problem).visits.empty()) {
			beginStop(static_cast<int>(position));
			return;
		}
	}
	refuse("No station on the route is left to stop at. Check the route and the stop order.");
}

void TimetableStopsPanel::insertStopAfterSelected() {
	forgetRefusal();
	emit commitPendingEditsRequested();
	commitPendingEditors();
	const int serviceIndex = serviceRow();
	const int row = m_table->currentRow();
	if (!canEdit() || serviceIndex < 0 || row < 0)
		return;
	const SceneModel& model = m_document->model();
	std::string problem;
	TimetableStops::insertionVisits(model, model.services[static_cast<std::size_t>(serviceIndex)], static_cast<std::size_t>(row) + 1, problem);
	if (problem.empty())
		beginStop(row + 1);
	else
		refuse(QString::fromStdString(problem));
}

void TimetableStopsPanel::removeStop() {
	commitPendingEditors();
	const int row = m_table->currentRow();
	if (!canEdit() || serviceRow() < 0 || row < 0)
		return;
	// A value that was refused goes with the stop.
	m_refusal.clear();
	editStops("Remove timetable stop", [row](const SceneModel&, SceneService& service) { service.stops.erase(service.stops.begin() + row); });
}

void TimetableStopsPanel::moveStopUp() {
	moveStop(-1, "Move timetable stop up");
}

void TimetableStopsPanel::moveStopDown() {
	moveStop(1, "Move timetable stop down");
}

void TimetableStopsPanel::moveStop(int offset, const QString& label) {
	commitPendingEditors();
	const int row = m_table->currentRow();
	const int target = row + offset;
	if (!canEdit() || serviceRow() < 0 || row < 0 || target < 0 || target >= m_table->rowCount())
		return;
	editStops(
		label, [row, target](const SceneModel&, SceneService& service) {
			std::swap(service.stops[static_cast<std::size_t>(row)], service.stops[static_cast<std::size_t>(target)]);
		},
		target);
}
