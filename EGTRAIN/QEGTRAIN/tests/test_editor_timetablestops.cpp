#include "editors/TimetableStopsPanel.h"

#include "scene/StopInsertion.h"
#include "support/EditHistory.h"
#include "util/TimeFormat.h"

#include <QAbstractItemDelegate>
#include <QAbstractItemView>
#include <QApplication>
#include <QBrush>
#include <QColor>
#include <QComboBox>
#include <QCompleter>
#include <QFont>
#include <QFontMetrics>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QMargins>
#include <QModelIndex>
#include <QPoint>
#include <QProxyStyle>
#include <QPushButton>
#include <QRect>
#include <QScopeGuard>
#include <QScrollBar>
#include <QShortcut>
#include <QString>
#include <QStringList>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleOptionViewItem>
#include <QTableWidget>
#include <QTest>
#include <QWindow>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

static SceneStop stop(const std::string& stationId, const std::string& platformId, double arrival, double departure) {
	SceneStop result;
	result.stationId = stationId;
	result.platformId = platformId;
	result.hasPlannedArrival = true;
	result.plannedArrivalSeconds = arrival;
	result.hasPlannedDeparture = true;
	result.plannedDepartureSeconds = departure;
	result.dwellSeconds = departure - arrival;
	return result;
}

// Four platform stations on one track, visited in the order A, B, C and D by one route, and two services on it.
static SceneModel lineScene() {
	SceneModel scene;
	scene.schemaVersion = 1;
	scene.name = "Timetable stops";
	scene.baseTime = "08:00:00";
	scene.tracks.push_back({"track-1"});
	for (int index = 0; index < 4; ++index)
		scene.nodes.push_back({"node-" + std::to_string(index + 1), "track-1", static_cast<double>(index), 0.0});
	for (int index = 1; index < 4; ++index) {
		scene.arcs.push_back({"arc-" + std::to_string(index), "track-1", "node-" + std::to_string(index), "node-" + std::to_string(index + 1), 0.0, 0.0, 40.0});
		scene.blocks.push_back({"block-" + std::to_string(index), "track-1", 1.0});
	}
	const char letters[] = {'a', 'b', 'c', 'd'};
	for (int index = 0; index < 4; ++index) {
		SceneStation station;
		station.id = std::string("station-") + letters[index];
		station.name = std::string(1, static_cast<char>(letters[index] - 'a' + 'A'));
		station.platforms = {{std::string("platform-") + letters[index], {"node-" + std::to_string(index + 1)}}};
		scene.stations.push_back(station);
	}
	SceneRoute route;
	route.id = "route-1";
	route.blocks = {"block-1", "block-2", "block-3"};
	scene.routes.push_back(route);
	SceneService first;
	first.id = "service-1";
	first.route = "route-1";
	first.stops = {stop("station-a", "platform-a", 0.0, 30.0), stop("station-b", "platform-b", 60.0, 90.0), stop("station-c", "platform-c", 120.0, 150.0)};
	SceneService second;
	second.id = "service-2";
	second.route = "route-1";
	second.stops = {stop("station-a", "platform-a", 0.0, 30.0), stop("station-d", "platform-d", 200.0, 230.0)};
	scene.services = {first, second};
	return scene;
}

static QString longName(int length) {
	return QStringLiteral("Stop_abcdefghijklmnopqrstuvwxyz_0123456789_abcdefghijklmnopqrstuvwxyz_0123456789_abcdefghijklmnopqrstuvwxyz").left(length);
}

using Log = std::vector<std::string>;

// The order in which a panel and its document report an edit.
struct Events {
	Log log;
	SceneDocument::ChangeKinds kinds;

	Events(TimetableStopsPanel& panel, SceneDocument& document) {
		QObject::connect(&document, &SceneDocument::changed, &panel, [this](SceneDocument::ChangeKinds changedKinds) {
			log.push_back("documentChanged");
			kinds = changedKinds;
		});
		QObject::connect(&panel, &TimetableStopsPanel::timetableRefreshed, &panel, [this] { log.push_back("refreshed"); });
		QObject::connect(&panel, &TimetableStopsPanel::changed, &panel, [this] { log.push_back("panelChanged"); });
	}
};

static std::vector<std::string> stationsOf(const SceneService& service) {
	std::vector<std::string> result;
	for (const SceneStop& entry : service.stops)
		result.push_back(entry.stationId);
	return result;
}

static QStringList column(const QTableWidget* table, int index) {
	QStringList result;
	for (int row = 0; row < table->rowCount(); ++row)
		result << table->item(row, index)->text();
	return result;
}

static QStringList itemTexts(const QComboBox* combo) {
	QStringList result;
	for (int index = 0; index < combo->count(); ++index)
		result << combo->itemText(index);
	return result;
}

static const Log editLog({"documentChanged", "refreshed", "panelChanged"});

// lineScene() with a second platform at station B on the node of station C, so that a stop at B without a platform is
// ambiguous.
static SceneModel twoPlatformScene() {
	SceneModel scene = lineScene();
	scene.stations[1].platforms.push_back({"platform-b2", {"node-3"}});
	return scene;
}

// The fields of the draft check for `entry`, with the planned times as seconds after the base time of lineScene().
static StopDraftFields fieldsOf(const SceneStop& entry) {
	return stopDraftFields(entry, false, 8 * 3600);
}

// A panel on a document that shows `scene`, and the events of both from the opening of the scene on.
struct StopsFixture {
	SceneDocument document;
	TimetableStopsPanel panel;
	Events events{panel, document};

	explicit StopsFixture(const SceneModel& scene = lineScene()) {
		panel.setDocument(&document);
		events.log.clear();
		document.replace(scene, false);
	}
};

// The macOS style, which flashes the item that is chosen in the list of a combo box before it closes the list.
class MacListStyle : public QProxyStyle {
public:
	MacListStyle() : QProxyStyle(QStringLiteral("Fusion")) {}
	int styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget, QStyleHintReturn* returnData) const override {
		return hint == SH_Menu_FlashTriggeredItem ? 1 : QProxyStyle::styleHint(hint, option, widget, returnData);
	}
};

// The widget that gets the keys of the user: the open list, or else the widget with the focus.
static QWidget* keyTarget() {
	if (QWidget* list = QApplication::activePopupWidget())
		return list->focusWidget() ? list->focusWidget() : list;
	return QApplication::focusWidget();
}

// The panel on the screen with the stops of a service, the edit history of the window, and what the user does in the table.
struct ShownStops : StopsFixture {
	RunSelection selection;
	EditHistory history{document, selection, panel};
	QTableWidget* table = panel.table();

	explicit ShownStops(const SceneModel& scene = lineScene(), const QString& serviceId = QStringLiteral("service-1"))
		: StopsFixture(scene), m_service(serviceId == "service-1" ? 0 : 1) {
		panel.setServiceId(serviceId);
		panel.resize(520, 480);
		panel.show();
		panel.activateWindow();
		if (!QTest::qWaitForWindowActive(&panel))
			QTest::qFail("the panel does not become the active window", __FILE__, __LINE__);
		table->setFocus();
		events.log.clear();
	}

	// The stops of the service that the panel was opened on.
	const std::vector<SceneStop>& stops() const { return document.model().services[m_service].stops; }
	// The column and the row of the current cell.
	QPoint cell() const { return {table->currentColumn(), table->currentRow()}; }
	// The editor that is open on the current cell, or null, with its text and its choices.
	QWidget* editor() const { return table->indexWidget(table->currentIndex()); }
	QComboBox* combo() const { return qobject_cast<QComboBox*>(editor()); }
	QLineEdit* field() const { return combo() ? combo()->lineEdit() : qobject_cast<QLineEdit*>(editor()); }
	// The line under the table; empty while it is hidden. The panel updates it after the event that changes it.
	QString message() {
		settle();
		return panel.statusLabel()->isHidden() ? QString() : panel.statusLabel()->text();
	}
	QString messageRole() const { return panel.statusLabel()->property("dialogStatus").toString(); }

	// The highlighted rows. The buttons work on the stop of the current cell, so it is only the row of that one.
	QList<int> highlightedRows() const {
		QList<int> rows;
		for (const QModelIndex& index : table->selectionModel()->selectedRows())
			rows << index.row();
		return rows;
	}

	QPoint center(int row, int column) const { return table->visualItemRect(table->item(row, column)).center(); }
	// Lets the application handle the last key or click. A window stays active while it has a popup open and after that,
	// but the offscreen platform activates the popup instead.
	void settle() {
		QApplication::processEvents();
		if (QApplication::activeWindow() != &panel) {
			panel.activateWindow();
			QApplication::processEvents();
		}
	}
	void click(int row, int column) {
		QTest::mouseClick(table->viewport(), Qt::LeftButton, Qt::NoModifier, center(row, column));
		settle();
	}
	void click(QPushButton* button) {
		QTest::mouseClick(button, Qt::LeftButton);
		settle();
	}
	// Clicks a point of the table or of another widget as a hand does, twice for a double click: the pointer moves by `slip`,
	// and the application handles its events between the press and the release.
	void clickByHand(const QPoint& point, int clicks = 1, QWidget* target = nullptr, const QPoint& slip = QPoint(1, 0)) {
		QWindow* window = panel.windowHandle();
		const QPoint at = (target ? target : table->viewport())->mapTo(&panel, point);
		for (int index = 1; index <= clicks; ++index) {
			QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, at, 10);
			settle();
			QTest::mouseMove(window, at + slip, 10);
			// After a release without a delay the next click is not a part of this double click.
			QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, at + slip, index < clicks ? 10 : -1);
			settle();
		}
	}
	void press(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
		QTest::keyClick(keyTarget(), key, modifiers);
		settle();
	}
	void type(const QString& text) {
		// The list of completions opens while a name is being typed, and then gets the keys.
		for (const QChar character : text) {
			QTest::keyClick(keyTarget(), character.toLatin1());
			settle();
		}
	}
	void openList() { press(Qt::Key_Down, Qt::AltModifier); }
	void closeList() {
		combo()->hidePopup();
		settle();
	}
	// Opens a cell with a click, or with Return when it is the current one.
	void open(int row, int column) {
		if (cell() == QPoint(column, row)) {
			table->setFocus();
			press(Qt::Key_Return);
		} else {
			click(row, column);
		}
	}
	// Makes the table exactly as high as some of its rows.
	void showRows(int rows) {
		const int height = rows * table->rowHeight(0);
		panel.resize(panel.width(), panel.height() - (table->viewport()->height() - height));
		settle();
		QCOMPARE(table->viewport()->height(), height);
	}

private:
	std::size_t m_service = 0;
};

class TestTimetableStopsPanel : public QObject {
	Q_OBJECT

private slots:
	void showsNothingWithoutScene();
	void serviceWithoutStopsPointsToAddStop();
	void sceneWithoutServicesPointsToAddService();
	void columnsFillTable_data();
	void columnsFillTable();
	void stationHeaderStaysWholeInWindowsStyle();
	void clockTimesStayWhole_data();
	void clockTimesStayWhole();
	void showsStopsOfService();
	void showsClockTimes();
	void followsCaseSettings();
	void showsDwellRaisedByStationMinimum();
	void movesStops();
	void removesStopsAndFollowsService();
	void closesWhileRunUsesScene();
	void detachedPanelIgnoresDocument();
	void showsDashForMissingValues();
	void checksDraftInOrder();
	void refusesPlannedTimesThatDoNotParse();
	void refusesDwellThatIsNotZeroOrMore();
	void refusesAmbiguousPlatformOnlyWhenAssigned();
	void refusesStopThatInsertionRefuses();
	void takesDraftWithAbsentPlannedTime();
	void keepsWhatStopHasAlready();
	void opensCell_data();
	void opensCell();
	void typingFollowsClickAtOnce();
	void typingOpensStationCell();
	void editsEachColumn();
	void tabOpensNextCell();
	void downOpensCellBelow();
	void refusesInvalidText_data();
	void refusesInvalidText();
	void namesStopThatBlocksLaterOnes();
	void leavingCellTakesValidValue();
	void messageGoesWithNextEdit_data();
	void messageGoesWithNextEdit();
	void clickOpensCellUnderPointer_data();
	void clickOpensCellUnderPointer();
	void doubleClickBesideCellsOpensCell_data();
	void doubleClickBesideCellsOpensCell();
	void releaseOverOtherRowKeepsStop();
	void clickOnOpenCellStaysInIt();
	void emptyTimeIsRemoved();
	void unchangedValueMakesNoStep();
	void editsClockTimes();
	void fieldShowsWholeTime();
	void fieldStaysOnItsCell();
	void keysBringCellIntoView();
	void stationKeepsOrTakesPlatform();
	void stationAsksForPlatform();
	void platformLeftOpenKeepsStop_data();
	void platformLeftOpenKeepsStop();
	void addsStop();
	void insertsStopAfterSelected();
	void partOfNameFindsStations();
	void mouseChoosesFromList();
	void tableHasKeysAfterList_data();
	void tableHasKeysAfterList();
	void listOpensAtItsCell_data();
	void listOpensAtItsCell();
	void addsStopBeforeFirst();
	void choosesNameWithSpace();
	void newStopAsksForPlatform();
	void newStopWithoutStationLeavesNoRow_data();
	void newStopWithoutStationLeavesNoRow();
	void saysWhyNoStopCanBeAdded();
	void undoKeepsSelectedCell();
	void takesPendingTextFirst_data();
	void takesPendingTextFirst();
	void takesPendingTextWhenInfrastructureChanges();
	void refusedPendingTextIsTold();
	void windowTakesTextDuringEdit();
	void keepsTypedTextThroughRefresh();
	void newSceneDropsOpenCell();
	void opensNoCellWhileRunUsesScene();
	void takesTextOfOtherPanelsBeforeRowOpens();
	void typingKeepsShortcutsOut();
	void marksStopsWithProblems();
	void messageKeepsCellInView();
	void messageHasRoomAroundText();
	void showsLongNames();
	void destroyedWithOpenCellEditsNothing();
};

// The planned times follow the base time of the case.
void TestTimetableStopsPanel::followsCaseSettings() {
	StopsFixture f;
	f.panel.setServiceId("service-1");
	QCOMPARE(f.panel.timeBaseLabel()->text(), "Seconds after 08:00:00");
	QVERIFY(f.document.edit(SceneDocument::CaseSettings, "Edit case settings", [](SceneModel& model) { model.baseTime = "09:00:00"; }));
	QCOMPARE(f.panel.timeBaseLabel()->text(), "Seconds after 09:00:00");
}

// A stop that the minimum dwell of its station makes longer shows its own dwell and the minimum, and its tooltip says why. A stop
// whose dwell is longer than the minimum, and a service that the station excepts, show their own dwell only.
void TestTimetableStopsPanel::showsDwellRaisedByStationMinimum() {
	StopsFixture f;
	QVERIFY(f.document.edit(SceneDocument::Infrastructure, "Edit station", [](SceneModel& model) {
		model.stations[1].hasMinimumDwell = true;
		model.stations[1].minimumDwellSeconds = 300;
		model.stations[1].minimumDwellReason = "crew change";
		model.stations[2].hasMinimumDwell = true;
		model.stations[2].minimumDwellSeconds = 20;
	}));
	f.panel.setServiceId("service-1");
	const QTableWidget* table = f.panel.table();
	QCOMPARE(column(table, 2), QStringList({"30", QStringLiteral("30 \u2192 300"), "30"}));
	QCOMPARE(table->item(1, 2)->toolTip(), QStringLiteral("Minimum dwell 300 s (crew change)\n30 \u2192 300"));
	QCOMPARE(table->item(1, 0)->toolTip(), "Minimum dwell 300 s (crew change)\nStation B [station-b]");
	QCOMPARE(table->item(2, 0)->toolTip(), "Station C [station-c]");
	QVERIFY(f.document.edit(SceneDocument::Infrastructure, "Edit station",
		[](SceneModel& model) { model.stations[1].minimumDwellExceptServices = {"service-1"}; }));
	QCOMPARE(column(table, 2), QStringList({"30", "30", "30"}));
	QCOMPARE(table->item(1, 0)->toolTip(), "Station B [station-b]");
}

void TestTimetableStopsPanel::showsNothingWithoutScene() {
	TimetableStopsPanel panel;
	// A panel without a document shows nothing and offers nothing.
	QCOMPARE(panel.table()->rowCount(), 0);
	QVERIFY(!panel.table()->isEnabled());
	QVERIFY(!panel.addButton()->isEnabled());
	QVERIFY(!panel.timeModeCombo()->isEnabled());
	QVERIFY(panel.timeBaseLabel()->text().isEmpty());
	// A panel without a document asks to open a case.
	QCOMPARE(panel.emptyStateLabel()->text(), "Open a case to edit services.");
	QVERIFY(panel.emptyStateLabel()->isVisibleTo(&panel));
	SceneDocument document;
	panel.setDocument(&document);
	QVERIFY2(panel.emptyStateLabel()->text() == "Open a case to edit services.", "a document without a scene asks to open a case");
	panel.setServiceId("service-1");
	panel.addStop();
	panel.removeStop();
	panel.moveStopUp();
	panel.insertStopAfterSelected();
	// A panel stays disabled while its document holds no scene, and its actions change nothing.
	QVERIFY(!panel.addButton()->isEnabled());
	QCOMPARE(document.revision(), quint64(0));
	QVERIFY(!document.isDirty());
}

// A service that has no stops.
void TestTimetableStopsPanel::serviceWithoutStopsPointsToAddStop() {
	SceneDocument document;
	TimetableStopsPanel panel;
	panel.setDocument(&document);
	SceneModel scene = lineScene();
	scene.services[0].stops.clear();
	document.replace(scene, false);
	panel.setServiceId("service-1");
	// A service without stops points to Add Stop.
	QCOMPARE(panel.table()->rowCount(), 0);
	QVERIFY(panel.addButton()->isEnabled());
	QCOMPARE(panel.emptyStateLabel()->text(), "No stops. Use Add Stop.");
	QVERIFY(panel.emptyStateLabel()->isVisibleTo(&panel));
	document.setEditable(false);
	panel.refresh();
	// A service without stops does not point to Add Stop while a run uses the scene.
	QVERIFY(!panel.addButton()->isEnabled());
	QCOMPARE(panel.emptyStateLabel()->text(), "No stops.");
	document.setEditable(true);
	panel.refresh();
	panel.setServiceId("service-2");
	QVERIFY2(panel.emptyStateLabel()->isHidden(), "the message goes away when the service has stops");
}

// A scene that has no services.
void TestTimetableStopsPanel::sceneWithoutServicesPointsToAddService() {
	SceneDocument document;
	TimetableStopsPanel panel;
	panel.setDocument(&document);
	SceneModel scene = lineScene();
	scene.services.clear();
	document.replace(scene, false);
	// A scene without services points to Add Service while it can be edited.
	QCOMPARE(panel.emptyStateLabel()->text(), "No services. Use Add Service.");
	QVERIFY(panel.emptyStateLabel()->isVisibleTo(&panel));
	document.setEditable(false);
	panel.refresh();
	QVERIFY2(panel.emptyStateLabel()->text() == "No services.", "a scene without services does not point to Add Service while a run uses it");
}

void TestTimetableStopsPanel::columnsFillTable_data() {
	QTest::addColumn<double>("scale");
	QTest::newRow("1 times the font") << 1.0;
	QTest::newRow("1.25 times the font") << 1.25;
	QTest::newRow("1.5 times the font") << 1.5;
}

// The five columns fill the table without a horizontal scroll bar whatever the font and the width, show their whole
// headers when the table is wide enough for them, and elide a long station or platform name.
void TestTimetableStopsPanel::columnsFillTable() {
	QFETCH(double, scale);
	SceneModel scene = lineScene();
	scene.stations[0].name = longName(95).toStdString();
	scene.services[0].stops[0].platformId = longName(60).toStdString();
	SceneDocument document;
	TimetableStopsPanel panel;
	QFont font = panel.font();
	font.setPointSizeF(font.pointSizeF() * scale);
	panel.setFont(font);
	panel.setDocument(&document);
	document.replace(scene, false);
	panel.setServiceId("service-1");
	const QTableWidget* table = panel.table();
	const QHeaderView* header = table->horizontalHeader();
	const QFontMetrics body(table->font());
	int headers = 0;
	for (int index = 1; index < table->columnCount(); ++index)
		headers += header->sectionSizeHint(index);
	// the headers of the four narrow columns, a station column of twelve digits, the frame and the margins of the panel
	const int wide = headers + body.horizontalAdvance(QString(12, QLatin1Char('0'))) + 2 * table->frameWidth() + 40;
	panel.setMinimumWidth(wide);
	panel.resize(wide, 500);
	panel.show();
	// The panel is hidden before it is destroyed, also when a check fails.
	const auto hide = qScopeGuard([&panel] { panel.hide(); });
	QApplication::processEvents();
	const QString label = QString(" at %1 times the font").arg(scale);
	bool wholeHeaders = true;
	for (int index = 0; index < table->columnCount(); ++index)
		wholeHeaders = wholeHeaders && table->columnWidth(index) >= header->sectionSizeHint(index);
	// The five columns fill the table without a scroll bar.
	QVERIFY(!table->horizontalScrollBar()->isVisible());
	QCOMPARE(header->length(), table->viewport()->width());
	QVERIFY2(wholeHeaders, qPrintable("the five columns show their whole headers when the table fits them" + label));
	QVERIFY2(table->item(0, 0)->text() == longName(95), "the cell of a long station name holds the whole name");
	QVERIFY2(table->item(0, 0)->toolTip().contains(longName(95)), "the tooltip of a long station name holds the whole name");
	// The cell and the tooltip of a long platform name hold the whole name.
	QCOMPARE(table->item(0, 1)->text(), longName(60));
	QVERIFY(table->item(0, 1)->toolTip().endsWith(longName(60)));
	// A long station or platform name does not widen its column.
	QCOMPARE_LT(table->columnWidth(1), body.horizontalAdvance(longName(60)));
	QCOMPARE_LT(table->columnWidth(0), body.horizontalAdvance(longName(95)));

	// a table narrower than the headers shortens the columns instead of scrolling
	panel.setMinimumWidth(0);
	panel.table()->setFixedWidth(headers * 2 / 3 + body.horizontalAdvance(QString(8, QLatin1Char('0'))));
	QApplication::processEvents();
	// A narrow table shortens its columns instead of scrolling.
	QVERIFY(!table->horizontalScrollBar()->isVisible());
	QCOMPARE(header->length(), table->viewport()->width());
	// a cut header is read from its tooltip, which holds the whole text on one line
	const QStringList headerTips = {"Station", "Stop platform", "Minimum dwell (s)", "Planned arrival", "Planned departure"};
	bool wholeTips = table->columnCount() == headerTips.size();
	for (int index = 0; wholeTips && index < table->columnCount(); ++index)
		wholeTips = table->model()->headerData(index, Qt::Horizontal, Qt::ToolTipRole).toString() == headerTips.at(index);
	QVERIFY2(wholeTips, qPrintable("every column header has its whole text as a tooltip" + label));
}

// The Windows style keeps more room around the text of a header than around the text of a cell: where the other columns
// leave the station less than its header, they give up room, so that the Station header stays whole.
void TestTimetableStopsPanel::stationHeaderStaysWholeInWindowsStyle() {
	const std::unique_ptr<QStyle> windowsStyle(QStyleFactory::create("Windows"));
	if (windowsStyle == nullptr)
		QFAIL("Qt has no Windows style");
	SceneDocument document;
	TimetableStopsPanel panel;
	QTableWidget* table = panel.table();
	QHeaderView* header = table->horizontalHeader();
	table->setStyle(windowsStyle.get());
	header->setStyle(windowsStyle.get());
	panel.setDocument(&document);
	document.replace(lineScene(), false);
	panel.setServiceId("service-1");
	table->setFixedWidth(2000);
	panel.show();
	// The panel is hidden before it is destroyed, also when a check fails.
	const auto hide = qScopeGuard([&panel] { panel.hide(); });
	QApplication::processEvents();
	int others = 0;
	for (int index = 1; index < table->columnCount(); ++index)
		others += table->columnWidth(index);
	table->setFixedWidth(others + header->sectionSizeHint(0) - 1 + table->width() - table->viewport()->width());
	QApplication::processEvents();
	// The Station header stays whole where the other columns would leave it one pixel short.
	QVERIFY(!table->horizontalScrollBar()->isVisible());
	QCOMPARE_GE(table->columnWidth(0), header->sectionSizeHint(0));
}

void TestTimetableStopsPanel::clockTimesStayWhole_data() {
	QTest::addColumn<double>("scale");
	QTest::addColumn<bool>("dayPrefix");
	QTest::newRow("1 times the font with a day prefix") << 1.0 << true;
	QTest::newRow("1.5 times the font with a day prefix") << 1.5 << true;
	QTest::newRow("1 times the font without a day prefix") << 1.0 << false;
	QTest::newRow("1.5 times the font without a day prefix") << 1.5 << false;
}

// Clock times, also with a day prefix, are not elided at the width of a docked editor, whatever the platform or the
// station is; without a day prefix, the widest time sets the width of the column.
void TestTimetableStopsPanel::clockTimesStayWhole() {
	QFETCH(double, scale);
	QFETCH(bool, dayPrefix);
	SceneModel scene = lineScene();
	scene.stations[0].name = longName(95).toStdString();
	scene.services[0].stops[0].platformId = longName(60).toStdString();
	if (dayPrefix)
		scene.services[0].stops[2] = stop("station-c", "platform-c", 100000.0, 100030.0);
	SceneDocument document;
	TimetableStopsPanel panel;
	QFont font = panel.font();
	font.setPointSizeF(font.pointSizeF() * scale);
	panel.setFont(font);
	panel.setDocument(&document);
	document.replace(scene, false);
	panel.setServiceId("service-1");
	panel.timeModeCombo()->setCurrentIndex(1);
	panel.table()->setFixedWidth(static_cast<int>(400 * scale));
	panel.show();
	// The panel is hidden before it is destroyed, also when a check fails.
	const auto hide = qScopeGuard([&panel] { panel.hide(); });
	QApplication::processEvents();
	const QTableWidget* table = panel.table();
	const QFontMetrics body(table->font());
	const int margin = 2 * (table->style()->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, table) + 1);
	const QString label = QString(" at %1 times the font%2").arg(scale).arg(dayPrefix ? QString() : QStringLiteral(" without a day prefix"));
	bool whole = true;
	for (int row = 0; row < table->rowCount(); ++row) {
		for (int index = 3; index < 5; ++index)
			whole = whole && body.horizontalAdvance(table->item(row, index)->text()) + margin <= table->columnWidth(index);
	}
	// the width that the delegate itself needs for the widest cell, which a style may round up
	QStyleOptionViewItem option;
	option.initFrom(table);
	option.widget = table;
	option.font = table->font();
	option.fontMetrics = body;
	for (int row = 0; row < table->rowCount(); ++row) {
		for (int index = 3; index < 5; ++index) {
			const QModelIndex cell = table->model()->index(row, index);
			whole = whole && table->itemDelegate()->sizeHint(option, cell).width() <= table->columnWidth(index);
		}
	}
	// The clock times with and without a day prefix are whole in the planned columns.
	QVERIFY(!dayPrefix || column(table, 3).back().startsWith("+1d "));
	QVERIFY(whole);
	// The columns still fill the table without a scroll bar when the clock times keep their width.
	QVERIFY(!table->horizontalScrollBar()->isVisible());
	QCOMPARE(table->horizontalHeader()->length(), table->viewport()->width());
	QVERIFY2(table->columnWidth(0) >= table->horizontalHeader()->minimumSectionSize(), qPrintable("the station column keeps a width" + label));
}

void TestTimetableStopsPanel::showsStopsOfService() {
	StopsFixture f;
	TimetableStopsPanel& panel = f.panel;
	// A scene shows no stops until a service is given.
	QCOMPARE(panel.table()->rowCount(), 0);
	QVERIFY(!panel.table()->isEnabled());
	QVERIFY(!panel.addButton()->isEnabled());
	QVERIFY2(panel.emptyStateLabel()->text() == "Select a service to edit its timetable.", "a scene without a given service asks for a service");
	panel.setServiceId("service-1");
	QVERIFY2(panel.emptyStateLabel()->isHidden(), "the message is hidden while the service has stops");
	// The stops of the service are shown in order with their station, platform, dwell and planned times.
	QCOMPARE(panel.table()->rowCount(), 3);
	QCOMPARE(column(panel.table(), 0), QStringList({"A", "B", "C"}));
	QCOMPARE(column(panel.table(), 1), QStringList({"platform-a", "platform-b", "platform-c"}));
	QCOMPARE(column(panel.table(), 2), QStringList({"30", "30", "30"}));
	QCOMPARE(column(panel.table(), 3), QStringList({"0", "60", "120"}));
	QCOMPARE(column(panel.table(), 4), QStringList({"30", "90", "150"}));
	// The first stop is selected and the buttons follow the selection.
	QVERIFY(panel.table()->isEnabled());
	QVERIFY(panel.timeModeCombo()->isEnabled());
	QCOMPARE(panel.table()->currentRow(), 0);
	QVERIFY(panel.addButton()->isEnabled());
	QVERIFY(panel.insertAfterButton()->isEnabled());
	QVERIFY(panel.removeButton()->isEnabled());
	QVERIFY(!panel.moveUpButton()->isEnabled());
	QVERIFY(panel.moveDownButton()->isEnabled());
	// A stop on the route needs no message, and its station cell names the id of the station.
	QCOMPARE(panel.timeBaseLabel()->text(), "Seconds after 08:00:00");
	QVERIFY(!panel.timeBaseLabel()->isHidden());
	QCOMPARE(panel.table()->item(0, 0)->toolTip(), "Station A [station-a]");
	QVERIFY(panel.statusLabel()->isHidden());
	QVERIFY2(f.events.log == Log({"refreshed", "refreshed"}), "showing a service only shows it");
	// Showing a service does not change the document.
	QVERIFY(!f.document.isDirty());
	QCOMPARE(f.document.revision(), quint64(1));
	panel.table()->setCurrentCell(2, 0);
	// The last stop cannot move down.
	QVERIFY(!panel.moveDownButton()->isEnabled());
	QVERIFY(panel.moveUpButton()->isEnabled());
}

// The time display.
void TestTimetableStopsPanel::showsClockTimes() {
	StopsFixture f;
	TimetableStopsPanel& panel = f.panel;
	panel.setServiceId("service-1");
	panel.table()->setCurrentCell(2, 0);
	panel.timeModeCombo()->setCurrentIndex(1);
	// The planned times can be shown as clock times and the selection stays.
	QCOMPARE(column(panel.table(), 3), QStringList({"08:00:00", "08:01:00", "08:02:00"}));
	QCOMPARE(column(panel.table(), 4).front(), "08:00:30");
	QVERIFY(panel.timeBaseLabel()->text().isEmpty());
	QVERIFY(panel.timeBaseLabel()->isHidden());
	QCOMPARE(panel.table()->currentRow(), 2);
	panel.timeModeCombo()->setCurrentIndex(0);
	QVERIFY2(column(panel.table(), 3) == QStringList({"0", "60", "120"}), "the planned times can be shown as elapsed seconds again");
}

// The stop order.
void TestTimetableStopsPanel::movesStops() {
	StopsFixture f;
	SceneDocument& document = f.document;
	TimetableStopsPanel& panel = f.panel;
	Events& events = f.events;
	panel.setServiceId("service-1");
	events.log.clear();
	panel.table()->setCurrentCell(1, 0);
	panel.moveStopUp();
	// A stop moves up and stays selected.
	QCOMPARE(stationsOf(document.model().services[0]), std::vector<std::string>({"station-b", "station-a", "station-c"}));
	QCOMPARE(panel.table()->currentRow(), 0);
	QCOMPARE(events.log, editLog);
	QCOMPARE(events.kinds, SceneDocument::ChangeKinds(SceneDocument::Services));
	QCOMPARE(document.lastChangeLabel(), "Move timetable stop up");
	QVERIFY(document.isDirty());
	QVERIFY2(panel.table()->item(1, 0)->toolTip().startsWith("The route passes this station before the previous stop.\nStation "),
		"a stop that no longer fits the route order says so");
	events.log.clear();
	panel.moveStopUp();
	// The first stop cannot move up.
	QVERIFY(events.log.empty());
	QCOMPARE(panel.table()->currentRow(), 0);
	panel.moveStopDown();
	// A stop moves down and stays selected.
	QCOMPARE(stationsOf(document.model().services[0]), std::vector<std::string>({"station-a", "station-b", "station-c"}));
	QCOMPARE(panel.table()->currentRow(), 1);
	QCOMPARE(events.log, editLog);
	QCOMPARE(document.lastChangeLabel(), "Move timetable stop down");
	panel.table()->setCurrentCell(2, 0);
	events.log.clear();
	panel.moveStopDown();
	// The last stop cannot move down.
	QVERIFY(events.log.empty());
	QCOMPARE(panel.table()->currentRow(), 2);
}

// Removing every stop of a service, then other services, which see the empty timetable, and another scene, which the
// removals left changed.
void TestTimetableStopsPanel::removesStopsAndFollowsService() {
	StopsFixture f;
	SceneDocument& document = f.document;
	TimetableStopsPanel& panel = f.panel;
	Events& events = f.events;
	panel.setServiceId("service-1");

	// Remove.
	events.log.clear();
	panel.table()->setCurrentCell(1, 0);
	panel.removeStop();
	// A removed stop leaves the next stop selected.
	QCOMPARE(stationsOf(document.model().services[0]), std::vector<std::string>({"station-a", "station-c"}));
	QCOMPARE(panel.table()->currentRow(), 1);
	QCOMPARE(events.log, editLog);
	QCOMPARE(document.lastChangeLabel(), "Remove timetable stop");
	events.log.clear();
	panel.removeStop();
	// Removing the last stop selects the new last stop.
	QCOMPARE(stationsOf(document.model().services[0]), std::vector<std::string>({"station-a"}));
	QCOMPARE(panel.table()->currentRow(), 0);
	QCOMPARE(events.log, editLog);
	panel.removeStop();
	// Removing the only stop leaves an empty timetable that stops can be added to.
	QVERIFY(document.model().services[0].stops.empty());
	QCOMPARE(panel.table()->rowCount(), 0);
	QVERIFY(!panel.removeButton()->isEnabled());
	QVERIFY(panel.addButton()->isEnabled());
	events.log.clear();
	panel.removeStop();
	QVERIFY2(events.log.empty(), "removing without a selected stop changes nothing");

	// The service follows the id.
	panel.setServiceId("service-2");
	// Another service shows its own stops.
	QCOMPARE(column(panel.table(), 0), QStringList({"A", "D"}));
	QVERIFY(stationsOf(document.model().services[0]).empty());
	panel.setServiceId("missing");
	// An unknown service shows nothing.
	QCOMPARE(panel.table()->rowCount(), 0);
	QVERIFY(!panel.table()->isEnabled());
	QVERIFY(!panel.addButton()->isEnabled());
	QVERIFY(!panel.timeModeCombo()->isEnabled());
	QVERIFY(panel.timeBaseLabel()->text().isEmpty());
	// An unknown service asks for a service.
	QCOMPARE(panel.emptyStateLabel()->text(), "Select a service to edit its timetable.");
	QVERIFY(panel.emptyStateLabel()->isVisibleTo(&panel));
	panel.setServiceId("");
	// An empty id shows nothing.
	QCOMPARE(panel.table()->rowCount(), 0);
	QVERIFY(!panel.addButton()->isEnabled());
	panel.setServiceId("service-2");

	// The scene is replaced.
	document.replace(lineScene(), false);
	// A new scene shows the stops of the service that is given, without an edit.
	QCOMPARE(column(panel.table(), 0), QStringList({"A", "D"}));
	QVERIFY(!document.isDirty());
}

// A run closes the timetable.
void TestTimetableStopsPanel::closesWhileRunUsesScene() {
	StopsFixture f;
	SceneDocument& document = f.document;
	TimetableStopsPanel& panel = f.panel;
	panel.setServiceId("service-2");
	document.setEditable(false);
	panel.refresh();
	// The timetable is closed while a run uses the scene.
	QVERIFY(!panel.table()->isEnabled());
	QVERIFY(!panel.addButton()->isEnabled());
	QVERIFY(!panel.insertAfterButton()->isEnabled());
	QVERIFY(!panel.timeModeCombo()->isEnabled());
	f.events.log.clear();
	panel.table()->setCurrentCell(0, 0);
	panel.removeStop();
	panel.moveStopDown();
	panel.moveStopUp();
	panel.addStop();
	panel.insertStopAfterSelected();
	// No stop can be edited while a run uses the scene.
	QVERIFY(f.events.log.empty());
	QCOMPARE(document.model().services[1].stops.size(), std::size_t(2));
	QCOMPARE(panel.table()->rowCount(), 2);
}

void TestTimetableStopsPanel::detachedPanelIgnoresDocument() {
	StopsFixture f;
	f.panel.setServiceId("service-2");
	f.panel.setDocument(nullptr);
	// A detached panel shows nothing.
	QCOMPARE(f.panel.table()->rowCount(), 0);
	QVERIFY(!f.panel.table()->isEnabled());
	const quint64 revisionDetached = f.document.revision();
	f.document.replace(lineScene(), false);
	// A detached panel does not follow the document.
	QCOMPARE(f.panel.table()->rowCount(), 0);
	QCOMPARE(f.document.revision(), revisionDetached + 1);
}

// A stop without a platform or planned times.
void TestTimetableStopsPanel::showsDashForMissingValues() {
	SceneModel scene = lineScene();
	scene.services[0].stops[0].platformId.clear();
	scene.services[0].stops[0].hasPlannedArrival = false;
	scene.services[0].stops[0].hasPlannedDeparture = false;
	SceneDocument document;
	TimetableStopsPanel panel;
	panel.setDocument(&document);
	document.replace(scene, false);
	panel.setServiceId("service-1");
	// A platform or a planned time that a stop does not have is shown as a dash.
	QCOMPARE(panel.table()->item(0, 1)->text(), "-");
	QCOMPARE(panel.table()->item(0, 3)->text(), "-");
	QCOMPARE(panel.table()->item(0, 4)->text(), "-");
	QCOMPARE(panel.table()->item(1, 3)->text(), "60");
}

// The checks of a stop come in a fixed order, and the first problem is reported with the field that it belongs to.
void TestTimetableStopsPanel::checksDraftInOrder() {
	const SceneModel scene = twoPlatformScene();
	const SceneService& service = scene.services[0];
	SceneStop draft = service.stops[1];
	draft.stationId.clear();
	draft.platformId.clear();
	StopDraftFields fields = fieldsOf(service.stops[1]);
	fields.arrivalText = "soon";
	fields.departureText = "later";
	fields.dwellText = "-5";
	StopDraftCheck check = validateStopDraft(scene, service, 1, false, draft, fields);
	QVERIFY(!check.ok);
	QCOMPARE(check.message, "Planned arrival must be seconds after the base time, such as 120.");
	QVERIFY(check.field == StopDraftField::PlannedArrival);
	fields.arrivalText = "60";
	check = validateStopDraft(scene, service, 1, false, draft, fields);
	QCOMPARE(check.message, "Planned departure must be seconds after the base time, such as 120.");
	QVERIFY(check.field == StopDraftField::PlannedDeparture);
	fields.departureText = "90";
	check = validateStopDraft(scene, service, 1, false, draft, fields);
	QCOMPARE(check.message, "Minimum dwell must be 0 or more seconds.");
	QVERIFY(check.field == StopDraftField::Dwell);
	fields.dwellText = "30";
	check = validateStopDraft(scene, service, 1, false, draft, fields);
	QCOMPARE(check.message, "Choose a station for this timetable stop.");
	QVERIFY(check.field == StopDraftField::Station);
	draft.stationId = "station-b";
	check = validateStopDraft(scene, service, 1, false, draft, fields);
	QCOMPARE(check.message, "Choose a platform: the route reaches more than one here.");
	QVERIFY(check.field == StopDraftField::Platform);
	draft.platformId = "platform-b";
	check = validateStopDraft(scene, service, 1, false, draft, fields);
	QVERIFY(check.ok);
	QVERIFY(check.message.isEmpty());

	// A position that offers no station comes before every field.
	StopDraftFields bad;
	bad.arrivalText = "soon";
	bad.dwellText = "-1";
	check = validateStopDraft(scene, service, 1, true, SceneStop(), bad);
	QVERIFY(!check.ok);
	QCOMPARE(check.message, "The route has no station here between the stops before and after.");
	QVERIFY(check.field == StopDraftField::Position);
}

// A planned time must parse as seconds after the base time or as a clock time, as the display shows.
void TestTimetableStopsPanel::refusesPlannedTimesThatDoNotParse() {
	const SceneModel scene = lineScene();
	const SceneService& service = scene.services[0];
	StopDraftFields fields = fieldsOf(service.stops[1]);
	fields.arrivalText = "no time";
	StopDraftCheck check = validateStopDraft(scene, service, 1, false, service.stops[1], fields);
	QVERIFY(!check.ok);
	QCOMPARE(check.message, "Planned arrival must be seconds after the base time, such as 120.");
	QVERIFY(check.field == StopDraftField::PlannedArrival);
	fields.clockMode = true;
	fields.arrivalText = "08:01:00";
	fields.departureText = "eight";
	check = validateStopDraft(scene, service, 1, false, service.stops[1], fields);
	QVERIFY(!check.ok);
	QCOMPARE(check.message, "Planned departure must be a time such as 08:15:00, or +1d 00:10:00 for the next day.");
	QVERIFY(check.field == StopDraftField::PlannedDeparture);
	fields.departureText = "08:01:30";
	check = validateStopDraft(scene, service, 1, false, service.stops[1], fields);
	QVERIFY(check.ok);
	QCOMPARE_EQ(check.stop.plannedArrivalSeconds, 60.0);
	QCOMPARE_EQ(check.stop.plannedDepartureSeconds, 90.0);
}

// The minimum dwell is a finite number of 0 or more.
void TestTimetableStopsPanel::refusesDwellThatIsNotZeroOrMore() {
	const SceneModel scene = lineScene();
	const SceneService& service = scene.services[0];
	StopDraftFields fields = fieldsOf(service.stops[1]);
	for (const char* dwell : {"-1", "inf", "1e999", "thirty", ""}) {
		fields.dwellText = dwell;
		const StopDraftCheck check = validateStopDraft(scene, service, 1, false, service.stops[1], fields);
		QVERIFY2(!check.ok, dwell);
		QCOMPARE(check.message, "Minimum dwell must be 0 or more seconds.");
		QVERIFY(check.field == StopDraftField::Dwell);
	}
	fields.dwellText = " 0 ";
	const StopDraftCheck check = validateStopDraft(scene, service, 1, false, service.stops[1], fields);
	QVERIFY(check.ok);
	QCOMPARE_EQ(check.stop.dwellSeconds, 0.0);
}

// A platform that the route reaches more than once is refused for a new stop and for a stop whose station or platform
// changed, and kept for a stop that has the station and the platform already.
void TestTimetableStopsPanel::refusesAmbiguousPlatformOnlyWhenAssigned() {
	SceneModel scene = twoPlatformScene();
	SceneStop atB = scene.services[0].stops[1];
	atB.platformId.clear();
	StopDraftCheck check = validateStopDraft(scene, scene.services[1], 1, true, atB, fieldsOf(atB));
	QVERIFY(!check.ok);
	QCOMPARE(check.message, "Choose a platform: the route reaches more than one here.");
	QVERIFY(check.field == StopDraftField::Platform);
	check = validateStopDraft(scene, scene.services[0], 1, false, atB, fieldsOf(atB));
	QVERIFY(!check.ok);
	QCOMPARE(check.message, "Choose a platform: the route reaches more than one here.");
	QVERIFY(check.field == StopDraftField::Platform);
	scene.services[0].stops[1].platformId.clear();
	check = validateStopDraft(scene, scene.services[0], 1, false, atB, fieldsOf(atB));
	QVERIFY2(check.ok, qPrintable(check.message));
	QVERIFY(check.stop.platformId.empty());
}

// An added stop that the timetable cannot take is refused with the reason of insertSceneStop, and the service stays as it
// was.
void TestTimetableStopsPanel::refusesStopThatInsertionRefuses() {
	const SceneModel scene = lineScene();
	const SceneService& service = scene.services[0];
	const SceneStop atA = stop("station-a", "platform-a", 200.0, 230.0);
	SceneService copy = service;
	const SceneStopInsertionResult refusal = insertSceneStop(scene, copy, 3, atA);
	QVERIFY(!refusal.inserted);
	const StopDraftCheck check = validateStopDraft(scene, service, 3, true, atA, fieldsOf(atA));
	QVERIFY(!check.ok);
	QVERIFY(!check.message.isEmpty());
	QCOMPARE(check.message, QString::fromStdString(refusal.error));
	QVERIFY(check.field == StopDraftField::None);
	QCOMPARE(stationsOf(service), std::vector<std::string>({"station-a", "station-b", "station-c"}));
}

// A planned time without text is absent, and a time whose text still shows the stored value keeps that value exactly. The
// clock time read back from that text would differ from it in the last digits.
void TestTimetableStopsPanel::takesDraftWithAbsentPlannedTime() {
	SceneModel scene = lineScene();
	scene.services[0].stops[1].plannedDepartureSeconds = 90.123456789;
	const SceneService& service = scene.services[0];
	StopDraftFields fields = fieldsOf(service.stops[1]);
	fields.clockMode = true;
	fields.arrivalText.clear();
	fields.departureText = QString::fromStdString(formatPlannedTime(90.123456789, true, 8 * 3600));
	fields.dwellText = " 35 ";
	StopDraftCheck check = validateStopDraft(scene, service, 1, false, service.stops[1], fields);
	QVERIFY(check.ok);
	QVERIFY(check.message.isEmpty());
	QVERIFY(check.field == StopDraftField::None);
	QVERIFY(!check.stop.hasPlannedArrival);
	QVERIFY(check.stop.hasPlannedDeparture);
	QCOMPARE_EQ(check.stop.plannedDepartureSeconds, 90.123456789);
	QCOMPARE_EQ(check.stop.dwellSeconds, 35.0);
	QCOMPARE(check.stop.stationId, "station-b");
	QCOMPARE(check.stop.platformId, "platform-b");
	fields.arrivalText = "  ";
	check = validateStopDraft(scene, service, 1, false, service.stops[1], fields);
	QVERIFY(check.ok);
	QVERIFY(!check.stop.hasPlannedArrival);
}

// What was wrong with a stop before does not keep another value out: a dwell, a station and a platform that the stop has
// already are not checked again.
void TestTimetableStopsPanel::keepsWhatStopHasAlready() {
	SceneModel scene = lineScene();
	SceneStop& stored = scene.services[0].stops[1];
	stored.dwellSeconds = -5.0;
	stored.stationId.clear();
	const SceneService& service = scene.services[0];
	StopDraftFields fields = fieldsOf(stored);
	fields.arrivalText = "65";
	StopDraftCheck check = validateStopDraft(scene, service, 1, false, stored, fields);
	QVERIFY2(check.ok, qPrintable(check.message));
	QCOMPARE_EQ(check.stop.plannedArrivalSeconds, 65.0);
	QCOMPARE_EQ(check.stop.dwellSeconds, -5.0);
	SceneStop draft = stored;
	draft.stationId = "station-b";
	check = validateStopDraft(scene, service, 1, false, draft, fieldsOf(stored));
	QVERIFY2(check.ok, qPrintable(check.message));
	QCOMPARE(check.stop.stationId, "station-b");
}

// A click, Return, Enter, F2, a double click and typing open the selected cell. Typing replaces its value.
void TestTimetableStopsPanel::opensCell_data() {
	QTest::addColumn<std::function<void(ShownStops&)>>("action");
	QTest::addColumn<QString>("text");
	const auto row = [](const char* name, const char* text, const std::function<void(ShownStops&)>& action) {
		QTest::newRow(name) << action << QString(text);
	};
	row("Return", "60", [](ShownStops& f) { f.press(Qt::Key_Return); });
	row("Enter", "60", [](ShownStops& f) { f.press(Qt::Key_Enter, Qt::KeypadModifier); });
	row("F2", "60", [](ShownStops& f) { f.press(Qt::Key_F2); });
	row("click", "60", [](ShownStops& f) { f.click(1, 3); });
	row("double click", "60", [](ShownStops& f) {
		// The first click opens the cell, so its field gets the second one.
		f.click(1, 3);
		QVERIFY(f.editor());
		QTest::mouseDClick(f.editor(), Qt::LeftButton);
	});
	row("typing", "7", [](ShownStops& f) { f.type("7"); });
}

void TestTimetableStopsPanel::opensCell() {
	QFETCH(std::function<void(ShownStops&)>, action);
	QFETCH(QString, text);
	ShownStops f;
	f.open(1, 3);
	f.press(Qt::Key_Escape);
	QVERIFY(!f.editor());
	QVERIFY(f.table->hasFocus());
	action(f);
	QVERIFY(f.editor());
	QCOMPARE(f.cell(), QPoint(3, 1));
	QCOMPARE(keyTarget(), f.field());
	QCOMPARE(f.field()->text(), text);
	QCOMPARE(f.editor()->accessibleName(), "Planned arrival");
	f.press(Qt::Key_Escape);
	QVERIFY(!f.editor());
	QVERIFY(f.events.log.empty());
}

// A click on the selected cell opens it at once, so what is typed right after the click enters that cell. The table would
// search its rows for a key that comes before the cell is open.
void TestTimetableStopsPanel::typingFollowsClickAtOnce() {
	ShownStops f;
	f.open(1, 3);
	f.press(Qt::Key_Escape);
	f.click(1, 3);
	f.type("125");
	f.press(Qt::Key_Return);
	QCOMPARE(column(f.table, 3), QStringList({"0", "125", "120"}));
	QCOMPARE(f.cell(), QPoint(3, 1));
}

// Typing on a closed station cell looks for a station.
void TestTimetableStopsPanel::typingOpensStationCell() {
	ShownStops f;
	f.open(1, 0);
	f.press(Qt::Key_Escape);
	QVERIFY(!f.editor());
	f.type("d");
	QVERIFY(f.combo());
	QCOMPARE(f.field()->text(), "d");
	f.press(Qt::Key_Return);
	QVERIFY(!f.editor());
	QCOMPARE(f.stops()[1].stationId, "station-d");
	QCOMPARE(f.stops()[1].platformId, "platform-d");
}

// Each column is edited in its cell. Return stores the value as one undo step and stays on the cell.
void TestTimetableStopsPanel::editsEachColumn() {
	ShownStops f;
	const auto edit = [&f](int row, int column, const QString& text, const QString& shown) {
		f.open(row, column);
		f.type(text);
		f.press(Qt::Key_Return);
		QVERIFY(!f.editor());
		QVERIFY(f.table->hasFocus());
		QCOMPARE(f.cell(), QPoint(column, row));
		QCOMPARE(f.table->item(row, column)->text(), shown);
		QCOMPARE(f.events.log, editLog);
		QCOMPARE(f.events.kinds, SceneDocument::ChangeKinds(SceneDocument::Services));
		QCOMPARE(f.document.lastChangeLabel(), "Edit timetable stop");
		f.events.log.clear();
	};
	f.open(2, 0);
	// The route reaches C and D after the stop before.
	QCOMPARE(itemTexts(f.combo()), QStringList({"C", "D"}));
	f.press(Qt::Key_Escape);
	edit(2, 0, "D", "D");
	edit(2, 1, "(no platform)", "-");
	edit(2, 2, "45", "45");
	edit(2, 3, "210", "210");
	edit(2, 4, "255.5", "255.5");
	if (QTest::currentTestFailed())
		return;
	const SceneStop edited = f.stops()[2];
	QCOMPARE(edited.stationId, "station-d");
	QCOMPARE(edited.platformId, "");
	QCOMPARE_EQ(edited.dwellSeconds, 45.0);
	QVERIFY(edited.hasPlannedArrival && edited.hasPlannedDeparture);
	QCOMPARE_EQ(edited.plannedArrivalSeconds, 210.0);
	QCOMPARE_EQ(edited.plannedDepartureSeconds, 255.5);
	int steps = 0;
	while (f.history.undo())
		++steps;
	QCOMPARE(steps, 5);
	QVERIFY(TimetableStops::sameStop(f.stops()[2], lineScene().services[0].stops[2]));
}

// Tab and Shift+Tab take the value and open the next and the previous cell, also in another row.
void TestTimetableStopsPanel::tabOpensNextCell() {
	ShownStops f;
	f.open(0, 3);
	f.type("5");
	f.press(Qt::Key_Tab);
	QCOMPARE(f.cell(), QPoint(4, 0));
	QCOMPARE(f.field()->selectedText(), "30");
	f.type("35");
	f.press(Qt::Key_Tab);
	QCOMPARE(f.cell(), QPoint(0, 1));
	QVERIFY(f.combo());
	QCOMPARE(f.field()->selectedText(), "B");
	f.press(Qt::Key_Backtab, Qt::ShiftModifier);
	QCOMPARE(f.cell(), QPoint(4, 0));
	QCOMPARE(f.field()->text(), "35");
	QCOMPARE_EQ(f.stops()[0].plannedArrivalSeconds, 5.0);
	QCOMPARE_EQ(f.stops()[0].plannedDepartureSeconds, 35.0);
	// The unchanged station of the second row was no edit.
	Log twice = editLog;
	twice.insert(twice.end(), editLog.begin(), editLog.end());
	QCOMPARE(f.events.log, twice);
}

// A column is typed from top to bottom with Down, which takes the value and opens the cell below.
void TestTimetableStopsPanel::downOpensCellBelow() {
	ShownStops f;
	f.open(0, 3);
	for (const char* const time : {"5", "65", "125"}) {
		f.type(time);
		f.press(Qt::Key_Down);
	}
	QCOMPARE(column(f.table, 3), QStringList({"5", "65", "125"}));
	// There is no row below the last one, so its cell stays open with the value selected.
	QCOMPARE(f.cell(), QPoint(3, 2));
	QCOMPARE(f.field()->text(), "125");
	QCOMPARE(f.field()->selectedText(), "125");
	f.press(Qt::Key_Up);
	QCOMPARE(f.cell(), QPoint(3, 1));
	QCOMPARE(f.field()->selectedText(), "65");
	f.press(Qt::Key_Return);
	QCOMPARE(f.events.log.size(), 3 * editLog.size());
}

void TestTimetableStopsPanel::refusesInvalidText_data() {
	QTest::addColumn<int>("key");
	QTest::addColumn<int>("column");
	QTest::addColumn<QString>("text");
	QTest::addColumn<QString>("message");
	const QString arrival = "Planned arrival must be seconds after the base time, such as 120.";
	QTest::newRow("Return") << int(Qt::Key_Return) << 3 << "no time" << arrival;
	QTest::newRow("Enter") << int(Qt::Key_Enter) << 3 << "-5" << arrival;
	QTest::newRow("Tab") << int(Qt::Key_Tab) << 4 << "08:15:00" << "Planned departure must be seconds after the base time, such as 120.";
	QTest::newRow("Shift+Tab") << int(Qt::Key_Backtab) << 2 << "-1" << "Minimum dwell must be 0 or more seconds.";
	QTest::newRow("Down") << int(Qt::Key_Down) << 3 << "7,5" << arrival;
	QTest::newRow("Up") << int(Qt::Key_Up) << 3 << "soon" << arrival;
	QTest::newRow("station") << int(Qt::Key_Down) << 0 << "Elsewhere" << "The route does not reach 'Elsewhere' here. Choose a station from the list.";
	QTest::newRow("station that the route passes earlier") << int(Qt::Key_Return) << 0 << "A" << "The route does not reach 'A' here. Choose a station from the list.";
	QTest::newRow("platform") << int(Qt::Key_Tab) << 1 << "platform-c" << "The route does not use platform 'platform-c' here. Choose a platform from the list.";
}

// A key takes no value that is not valid: the cell stays open with its text selected, and the line under the table says
// what is wrong until something else is typed.
void TestTimetableStopsPanel::refusesInvalidText() {
	QFETCH(int, key);
	QFETCH(int, column);
	QFETCH(QString, text);
	QFETCH(QString, message);
	ShownStops f;
	f.open(1, column);
	const QString stored = f.table->item(1, column)->text();
	f.type(text);
	f.press(static_cast<Qt::Key>(key));
	QCOMPARE(f.cell(), QPoint(column, 1));
	QVERIFY(f.editor());
	QCOMPARE(f.field()->text(), text);
	QCOMPARE(f.field()->selectedText(), text);
	QCOMPARE(f.message(), message);
	QCOMPARE(f.messageRole(), "error");
	f.type("x");
	QCOMPARE(f.field()->text(), "x");
	QCOMPARE(f.message(), "");
	f.press(Qt::Key_Return);
	QVERIFY(!f.message().isEmpty());
	f.press(Qt::Key_Escape);
	// Escape brings the stored value back and takes the message away.
	QVERIFY(!f.editor());
	QVERIFY(f.table->hasFocus());
	QCOMPARE(f.table->item(1, column)->text(), stored);
	QCOMPARE(f.message(), "");
	QVERIFY(f.events.log.empty());
}

// The route is not known behind a stop that has no place on it, so a later stop names that stop instead of refusing the choice itself, and
// its platform is not marked.
void TestTimetableStopsPanel::namesStopThatBlocksLaterOnes() {
	SceneModel scene = lineScene();
	scene.services[0].stops[1].platformId = "platform-b";
	scene.services[0].stops[1].stationId = "gone";
	ShownStops f(scene);
	f.open(2, 1);
	QCOMPARE(itemTexts(f.combo()), QStringList({"(no platform)", "platform-c"}));
	f.press(Qt::Key_Escape);
	f.open(2, 0);
	f.type("D");
	f.press(Qt::Key_Return);
	QCOMPARE(f.message(), "Cannot place a stop after stop 2 (gone): it uses a station that does not exist. Fix that stop first.");
	QVERIFY(f.events.log.empty());
}

// A cell that is left with the mouse takes a valid value. An invalid one gives way to the stored value, and the message
// stays until the next edit.
void TestTimetableStopsPanel::leavingCellTakesValidValue() {
	ShownStops f;
	f.open(1, 3);
	f.type("65");
	f.click(2, 2);
	QCOMPARE_EQ(f.stops()[1].plannedArrivalSeconds, 65.0);
	QCOMPARE(f.events.log, editLog);
	QCOMPARE(f.cell(), QPoint(2, 2));
	f.type("-1");
	f.click(1, 4);
	QCOMPARE(column(f.table, 2), QStringList({"30", "30", "30"}));
	QCOMPARE(f.events.log, editLog);
	QCOMPARE(f.cell(), QPoint(4, 1));
	QVERIFY(f.editor());
	QCOMPARE(f.message(), "Minimum dwell must be 0 or more seconds.");
	QCOMPARE(f.messageRole(), "error");
	f.type("9");
	QCOMPARE(f.message(), "");
	// The focus can also go to another widget, as a button takes it with the mouse on Windows.
	f.type("x");
	f.panel.addButton()->setFocus();
	QVERIFY(!f.editor());
	QCOMPARE(f.table->item(1, 4)->text(), "90");
	QCOMPARE(f.message(), "Planned departure must be seconds after the base time, such as 120.");
	QCOMPARE(f.events.log, editLog);
}

void TestTimetableStopsPanel::messageGoesWithNextEdit_data() {
	QTest::addColumn<std::function<void(ShownStops&)>>("action");
	QTest::addColumn<QString>("message");
	const auto row = [](const char* name, const char* message, const std::function<void(ShownStops&)>& action) {
		QTest::newRow(name) << action << QString(message);
	};
	const char* const problem = "Choose a platform: the route reaches more than one here.";
	row("Move Up", problem, [](ShownStops& f) { f.panel.moveUpButton()->click(); });
	row("undo", problem, [](ShownStops& f) { QVERIFY(f.history.undo()); });
	row("another panel", problem, [](ShownStops& f) {
		QVERIFY(f.document.edit(SceneDocument::Infrastructure, "Rename station", [](SceneModel& model) { model.stations[3].name = "Dee"; }));
	});
	row("other service", problem, [](ShownStops& f) { f.panel.setServiceId("service-2"); });
	row("time display", problem, [](ShownStops& f) { f.panel.timeModeCombo()->setCurrentIndex(1); });
	row("Add Stop", "", [](ShownStops& f) { f.panel.addButton()->click(); });
	row("Insert After Selected", "", [](ShownStops& f) {
		f.click(0, 2);
		f.panel.insertAfterButton()->click();
	});
}

// The reason why a value was refused stays under the table until the next edit, another service or display, or the row of a
// new stop. The line then says what is wrong with the selected stop.
void TestTimetableStopsPanel::messageGoesWithNextEdit() {
	QFETCH(std::function<void(ShownStops&)>, action);
	QFETCH(QString, message);
	SceneModel scene = twoPlatformScene();
	scene.services[0].stops[1].platformId.clear();
	scene.services[1].stops[1] = stop("station-b", "", 200.0, 230.0);
	ShownStops f(scene);
	f.open(2, 2);
	f.type("40");
	f.press(Qt::Key_Return);
	f.open(0, 3);
	f.type("soon");
	f.clickByHand(f.center(1, 2));
	QCOMPARE(f.message(), "Planned arrival must be seconds after the base time, such as 120.");
	// The next edit is one after the click.
	QTest::qWait(150);
	QCOMPARE(f.message(), "Planned arrival must be seconds after the base time, such as 120.");
	action(f);
	QCOMPARE(f.message(), message);
}

void TestTimetableStopsPanel::clickOpensCellUnderPointer_data() {
	QTest::addColumn<std::function<void(ShownStops&)>>("action");
	QTest::addColumn<QPoint>("cell");
	QTest::addColumn<QString>("message");
	const auto row = [](const char* name, const QPoint& cell, const char* message, const std::function<void(ShownStops&)>& action) {
		QTest::newRow(name) << action << cell << QString(message);
	};
	const char* const refusal = "Minimum dwell must be 0 or more seconds.";
	row("the table scrolls to the cell that is left", QPoint(3, 0), refusal, [](ShownStops& f) {
		f.open(2, 2);
		f.type("x");
		f.click(0, 3);
	});
	row("the table scrolls between the clicks of a double click", QPoint(3, 2), refusal, [](ShownStops& f) {
		f.open(0, 2);
		f.type("x");
		// The place under the pointer is still in the table when the line under it has appeared.
		const QRect clicked = f.table->visualItemRect(f.table->item(2, 3));
		f.clickByHand(QPoint(clicked.center().x(), clicked.top() + 2), 2);
	});
	row("the station column gets narrower", QPoint(0, 1), "", [](ShownStops& f) {
		f.panel.timeModeCombo()->setCurrentIndex(1);
		f.open(0, 3);
		f.type("+1d 00:10:00");
		const QRect clicked = f.table->visualItemRect(f.table->item(1, 0));
		f.clickByHand(QPoint(clicked.right() - 2, clicked.center().y()));
	});
	// On macOS a click beside a list only closes the list. The cell is the one of the last click before that.
	row("a double click closes a list", QPoint(3, 1), "", [](ShownStops& f) {
		f.open(1, 3);
		for (int step = 0; step < 3; ++step)
			f.press(Qt::Key_Backtab, Qt::ShiftModifier);
		f.openList();
		f.combo()->view()->window()->setAttribute(Qt::WA_NoMouseReplay);
		f.clickByHand(f.center(1, 3), 2);
	});
}

// A click first takes the value of the open cell, which can move the other cells: the line under the table makes the table
// lower, and a long time makes its column wider. The cell that opens is still the one under the pointer when the click began.
void TestTimetableStopsPanel::clickOpensCellUnderPointer() {
	QFETCH(std::function<void(ShownStops&)>, action);
	QFETCH(QPoint, cell);
	QFETCH(QString, message);
	SceneModel scene = lineScene();
	scene.services[0].stops.push_back(stop("station-d", "platform-d", 200.0, 230.0));
	ShownStops f(scene);
	f.showRows(3);
	action(f);
	QCOMPARE(f.message(), message);
	QCOMPARE(f.cell(), cell);
	QCOMPARE(f.highlightedRows(), QList<int>({cell.y()}));
	QVERIFY(f.editor());
}

void TestTimetableStopsPanel::doubleClickBesideCellsOpensCell_data() {
	QTest::addColumn<bool>("onScrollBar");
	QTest::newRow("on the frame") << false;
	QTest::newRow("on the scroll bar") << true;
}

// When the first press of a double click makes the line under the table appear, the second one can land on the frame of the
// table, which is lower by then, or on its new scroll bar. The cell of the first press is still the one that is open.
void TestTimetableStopsPanel::doubleClickBesideCellsOpensCell() {
	QFETCH(bool, onScrollBar);
	SceneModel scene = lineScene();
	std::vector<SceneStop>& stops = scene.services[0].stops;
	stops.push_back(stop("station-d", "platform-d", 200.0, 230.0));
	for (std::size_t index = 1; index < stops.size(); ++index)
		stops[index].platformId = "not-on-the-route";
	ShownStops f(scene);
	f.showRows(4);
	// The line is there while a stop with a problem is selected.
	f.open(2, 2);
	QVERIFY(!f.message().isEmpty());
	QWidget* beside = onScrollBar ? static_cast<QWidget*>(f.table->verticalScrollBar()) : f.table;
	const QPoint inPanel = beside->mapTo(&f.panel, QPoint(beside->width() / 2, beside->height() - (onScrollBar ? 10 : 1)));
	QCOMPARE(f.panel.childAt(inPanel), beside);
	f.open(0, 2);
	QCOMPARE(f.message(), "");
	QTRY_VERIFY(!f.table->verticalScrollBar()->isVisible());
	const QPoint point = f.table->viewport()->mapFrom(&f.panel, inPanel);
	const QModelIndex clicked = f.table->indexAt(point);
	QCOMPARE_GT(clicked.row(), 0);
	f.clickByHand(point, 2);
	QVERIFY(!f.message().isEmpty());
	QCOMPARE(f.cell(), QPoint(clicked.column(), clicked.row()));
	QVERIFY(f.editor());
	QVERIFY(f.table->viewport()->rect().contains(f.editor()->geometry()));
}

// The press selects a stop. It stays the highlighted one, on which the buttons work, when the mouse is released over another.
void TestTimetableStopsPanel::releaseOverOtherRowKeepsStop() {
	ShownStops f;
	f.open(1, 3);
	f.press(Qt::Key_Escape);
	f.clickByHand(f.center(1, 3), 1, nullptr, f.center(2, 3) - f.center(1, 3));
	QCOMPARE(f.cell(), QPoint(3, 1));
	QCOMPARE(f.highlightedRows(), QList<int>({1}));
	QVERIFY(f.editor());
	f.click(f.panel.removeButton());
	QCOMPARE(stationsOf(f.document.model().services[0]), std::vector<std::string>({"station-a", "station-c"}));
}

// The table gets no click on an open cell, also where the editor has no use for it: on the edge of a list, or with the right
// button on a time. What is typed stays, and a cell behind a wide editor does not open.
void TestTimetableStopsPanel::clickOnOpenCellStaysInIt() {
	SceneModel scene = lineScene();
	scene.stations[1].name = longName(80).toStdString();
	scene.stations[1].platforms[0].id = scene.stations[1].name;
	scene.services[0].stops[1].platformId = scene.stations[1].name;
	ShownStops f(scene);
	for (const int index : {0, 1}) {
		f.open(1, index);
		QCOMPARE_GT(f.editor()->width(), f.table->columnWidth(index));
		f.type("Elsewhere");
		for (const int x : {1, f.editor()->width() - 2}) {
			for (const int clicks : {1, 2}) {
				f.clickByHand(QPoint(x, f.editor()->height() / 2), clicks, f.editor());
				QCOMPARE(f.cell(), QPoint(index, 1));
				QVERIFY(f.combo());
				QCOMPARE(f.field()->text(), "Elsewhere");
			}
		}
		f.press(Qt::Key_Escape);
	}
	f.panel.timeModeCombo()->setCurrentIndex(1);
	f.open(1, 3);
	f.type("+1d 00:10:00");
	QCOMPARE_GT(f.editor()->width(), f.table->columnWidth(3));
	QTest::mouseClick(f.editor(), Qt::RightButton, Qt::NoModifier, f.editor()->rect().bottomRight() - QPoint(2, 2));
	f.settle();
	QCOMPARE(f.cell(), QPoint(3, 1));
	QVERIFY(f.editor());
	QCOMPARE(f.field()->text(), "+1d 00:10:00");
	QCOMPARE(f.message(), "");
}

// A time without text is removed. A dwell has no such state.
void TestTimetableStopsPanel::emptyTimeIsRemoved() {
	ShownStops f;
	f.open(1, 3);
	f.press(Qt::Key_Delete);
	f.press(Qt::Key_Tab);
	QVERIFY(!f.stops()[1].hasPlannedArrival);
	QVERIFY(f.stops()[1].hasPlannedDeparture);
	QCOMPARE(f.table->item(1, 3)->text(), "-");
	QCOMPARE(f.events.log, editLog);
	f.open(1, 3);
	QCOMPARE(f.field()->text(), "");
	f.press(Qt::Key_Return);
	QCOMPARE(f.events.log, editLog);
	f.open(1, 2);
	f.press(Qt::Key_Delete);
	f.press(Qt::Key_Return);
	QCOMPARE(f.message(), "Minimum dwell must be 0 or more seconds.");
	QCOMPARE_EQ(f.stops()[1].dwellSeconds, 30.0);
}

// Going through every cell without a change makes no undo step, whatever the stops hold: a raised dwell, a time that its
// clock time does not show in full, a missing platform or time, and values that are not valid.
void TestTimetableStopsPanel::unchangedValueMakesNoStep() {
	SceneModel scene = twoPlatformScene();
	scene.stations[0].hasMinimumDwell = true;
	scene.stations[0].minimumDwellSeconds = 300;
	std::vector<SceneStop>& stops = scene.services[0].stops;
	stops[0].hasPlannedArrival = false;
	stops[0].plannedDepartureSeconds = 30.123456789;
	stops[1].platformId.clear();
	stops[1].dwellSeconds = -5.0;
	stops[2].stationId = "station-z";
	stops[2].hasPlannedDeparture = false;
	ShownStops f(scene);
	const quint64 revision = f.document.revision();
	QCOMPARE(f.table->item(0, 2)->text(), QStringLiteral("30 \u2192 300"));
	for (const int mode : {0, 1}) {
		f.panel.timeModeCombo()->setCurrentIndex(mode);
		f.open(0, 0);
		for (int index = 0; index < 15; ++index) {
			QCOMPARE(f.cell(), QPoint(index % 5, index / 5));
			QVERIFY(f.editor());
			if (index == 2)
				QCOMPARE(f.field()->text(), "30");
			f.press(Qt::Key_Tab);
		}
		f.press(Qt::Key_Escape);
	}
	f.open(2, 3);
	f.type("08:02:00.0");
	f.press(Qt::Key_Return);
	QVERIFY(!f.editor());
	QCOMPARE(f.document.revision(), revision);
	QCOMPARE(f.message(), "This station does not exist.");
}

// Clock times are typed with the day as they are shown.
void TestTimetableStopsPanel::editsClockTimes() {
	ShownStops f;
	f.panel.timeModeCombo()->setCurrentIndex(1);
	f.open(2, 3);
	QCOMPARE(f.field()->text(), "08:02:00");
	f.type("+1d 00:10:00");
	f.press(Qt::Key_Tab);
	QCOMPARE_EQ(f.stops()[2].plannedArrivalSeconds, 86400.0 + 600.0 - 8 * 3600.0);
	QCOMPARE(f.table->item(2, 3)->text(), "+1d 00:10:00");
	f.type("150");
	f.press(Qt::Key_Return);
	QCOMPARE(f.message(), "Planned departure must be a time such as 08:15:00, or +1d 00:10:00 for the next day.");
	f.type("+1d 00:11:30");
	f.press(Qt::Key_Return);
	QCOMPARE_EQ(f.stops()[2].plannedDepartureSeconds, 86400.0 + 690.0 - 8 * 3600.0);
	QCOMPARE(f.message(), "");
}

// The field of a time shows all of a long time, also in the last column, where it grows to the left, and has the width of
// its cell for a short one.
void TestTimetableStopsPanel::fieldShowsWholeTime() {
	ShownStops f;
	f.panel.timeModeCombo()->setCurrentIndex(1);
	const auto fieldAfter = [&f](const QString& text) {
		f.press(Qt::Key_A, Qt::ControlModifier);
		f.type(text);
		return f.editor()->geometry();
	};
	for (const int index : {3, 4}) {
		f.open(1, index);
		const QRect cell = fieldAfter("9");
		QVERIFY(cell.contains(f.center(1, index)));
		QCOMPARE_LE(cell.width(), f.table->columnWidth(index));
		const QRect grown = fieldAfter("+1d 00:10:00.25");
		QCOMPARE_GT(grown.width(), QFontMetrics(f.editor()->font()).horizontalAdvance("+1d 00:10:00.25"));
		QCOMPARE_GT(grown.width(), cell.width());
		QVERIFY(grown.contains(cell));
		QVERIFY(f.table->viewport()->rect().contains(grown));
		QCOMPARE(fieldAfter("9"), cell);
		f.press(Qt::Key_Escape);
	}
}

// What is typed in an open field leaves the field on its cell, also when the table has scrolled or a column has another width
// since the cell was opened.
void TestTimetableStopsPanel::fieldStaysOnItsCell() {
	SceneModel scene = lineScene();
	scene.services[0].stops.push_back(stop("station-d", "platform-d", 200.0, 230.0));
	ShownStops f(scene);
	f.showRows(3);
	f.open(2, 3);
	const auto cellPlace = [&f] { return f.table->visualItemRect(f.table->currentItem()).topLeft(); };
	const QPoint opened = cellPlace();
	f.table->verticalScrollBar()->setValue(f.table->verticalScrollBar()->maximum());
	f.type("75");
	QCOMPARE_LT(cellPlace().y(), opened.y());
	QCOMPARE(f.editor()->pos(), cellPlace());
	f.table->setColumnWidth(0, f.table->columnWidth(0) - 20);
	// The view gives the field its new place later.
	QTest::keyClick(f.editor(), Qt::Key_5);
	QCOMPARE_LT(cellPlace().x(), opened.x());
	QCOMPARE(f.editor()->pos(), cellPlace());
	QCOMPARE(f.field()->text(), "755");
}

// The table can be scrolled away from the current cell. A key that types in the cell or opens it brings it back into view.
void TestTimetableStopsPanel::keysBringCellIntoView() {
	ShownStops f;
	f.showRows(2);
	const auto cellInView = [&f] { return f.table->viewport()->rect().contains(f.table->visualItemRect(f.table->currentItem())); };
	const auto scrollAway = [&f] { f.table->verticalScrollBar()->setValue(f.table->verticalScrollBar()->maximum()); };
	f.open(0, 2);
	scrollAway();
	QVERIFY(!cellInView());
	f.type("45");
	QVERIFY(cellInView());
	f.press(Qt::Key_Escape);
	scrollAway();
	QVERIFY(!cellInView());
	f.press(Qt::Key_Return);
	QVERIFY(f.editor());
	QVERIFY(cellInView());
}

// Another station keeps the platform when the route reaches it there too, and takes the only platform otherwise.
void TestTimetableStopsPanel::stationKeepsOrTakesPlatform() {
	SceneModel scene = lineScene();
	scene.stations[1].platforms = {{"1", {"node-2"}}};
	scene.stations[2].platforms = {{"1", {"node-3"}}, {"2", {"node-3"}}};
	scene.services[1].stops[0].platformId = "platform-a";
	scene.services[1].stops[1] = stop("station-b", "1", 200.0, 230.0);
	ShownStops f(scene, "service-2");
	f.open(1, 0);
	QCOMPARE(itemTexts(f.combo()), QStringList({"B", "C", "D"}));
	f.type("C");
	f.press(Qt::Key_Return);
	QCOMPARE(f.stops()[1].stationId, "station-c");
	QCOMPARE(f.stops()[1].platformId, "1");
	f.open(1, 0);
	// An item of the list ends the edit as Return does.
	f.openList();
	QVERIFY(f.combo()->view()->isVisible());
	f.press(Qt::Key_Down);
	f.press(Qt::Key_Return);
	QVERIFY(!f.editor());
	QCOMPARE(f.stops()[1].stationId, "station-d");
	QCOMPARE(f.stops()[1].platformId, "platform-d");
	QCOMPARE_EQ(f.stops()[1].plannedArrivalSeconds, 200.0);
	QCOMPARE(f.events.log.size(), 2 * editLog.size());
}

// A station at which the route reaches several platforms asks for one: the edit goes on in the platform cell, and station
// and platform enter the service together.
void TestTimetableStopsPanel::stationAsksForPlatform() {
	ShownStops f(twoPlatformScene(), "service-2");
	f.open(1, 0);
	f.type("B");
	f.press(Qt::Key_Return);
	QCOMPARE(f.cell(), QPoint(1, 1));
	QVERIFY(f.combo());
	QVERIFY(f.combo()->view()->isVisible());
	QCOMPARE(itemTexts(f.combo()), QStringList({"(no platform)", "platform-b", "platform-b2"}));
	QCOMPARE(f.table->item(1, 0)->text(), "B");
	QCOMPARE(f.message(), "Choose a platform: the route reaches more than one here.");
	QCOMPARE(f.messageRole(), "warning");
	QVERIFY(f.events.log.size() == 1 && f.events.log.front() == "refreshed");
	f.events.log.clear();
	f.press(Qt::Key_Down);
	f.press(Qt::Key_Return);
	QVERIFY(!f.editor());
	QCOMPARE(f.cell(), QPoint(1, 1));
	QCOMPARE(f.stops()[1].stationId, "station-b");
	QCOMPARE(f.stops()[1].platformId, "platform-b2");
	QCOMPARE(f.events.log, editLog);
	QCOMPARE(f.message(), "");
	QVERIFY(f.history.undo());
	QCOMPARE(f.stops()[1].stationId, "station-d");
	QVERIFY(!f.history.undo());
}

void TestTimetableStopsPanel::platformLeftOpenKeepsStop_data() {
	QTest::addColumn<std::function<void(ShownStops&)>>("action");
	QTest::addColumn<bool>("told");
	const auto row = [](const char* name, bool told, const std::function<void(ShownStops&)>& action) { QTest::newRow(name) << action << told; };
	row("Escape in the list", false, [](ShownStops& f) { f.press(Qt::Key_Escape); });
	row("Escape in the cell", false, [](ShownStops& f) {
		f.closeList();
		f.press(Qt::Key_Escape);
	});
	row("click in the row", true, [](ShownStops& f) {
		f.closeList();
		f.click(1, 3);
	});
	row("click in another row", true, [](ShownStops& f) {
		f.closeList();
		f.click(0, 2);
	});
	row("other widget", true, [](ShownStops& f) {
		f.closeList();
		f.panel.timeModeCombo()->setFocus();
	});
	row("pending edits", true, [](ShownStops& f) { f.panel.commitPendingEditors(); });
}

// A stop whose new station still needs a platform stays as it was when the choice is left open, and the line under the
// table says so unless the user cancelled it.
void TestTimetableStopsPanel::platformLeftOpenKeepsStop() {
	QFETCH(std::function<void(ShownStops&)>, action);
	QFETCH(bool, told);
	ShownStops f(twoPlatformScene(), "service-2");
	const quint64 revision = f.document.revision();
	f.open(1, 0);
	f.type("B");
	f.press(Qt::Key_Return);
	// No platform is no answer.
	f.closeList();
	f.press(Qt::Key_Return);
	QCOMPARE(f.cell(), QPoint(1, 1));
	QVERIFY(f.editor());
	QCOMPARE(f.messageRole(), "error");
	f.openList();
	action(f);
	f.settle();
	QCOMPARE(column(f.table, 0), QStringList({"A", "D"}));
	QCOMPARE(column(f.table, 1), QStringList({"platform-a", "platform-d"}));
	QCOMPARE(f.document.revision(), revision);
	QCOMPARE(f.message(), told ? "Choose a platform: the route reaches more than one here." : "");
	// The row can be edited again.
	f.open(1, 4);
	f.type("240");
	f.press(Qt::Key_Return);
	QCOMPARE(f.stops()[1].stationId, "station-d");
	QCOMPARE_EQ(f.stops()[1].plannedDepartureSeconds, 240.0);
}

// Add Stop opens a row at the last place with a station. The stop enters the service with its station, and the edit goes
// on in the row.
void TestTimetableStopsPanel::addsStop() {
	ShownStops f;
	f.click(f.panel.addButton());
	QCOMPARE(f.table->rowCount(), 4);
	QCOMPARE(f.cell(), QPoint(0, 3));
	QVERIFY(f.combo());
	QVERIFY(f.combo()->view()->isVisible());
	QCOMPARE(itemTexts(f.combo()), QStringList({"D"}));
	QCOMPARE(f.combo()->currentText(), "");
	QCOMPARE(f.stops().size(), std::size_t(3));
	QVERIFY(!f.document.isDirty());
	// The new stop is not one that can be removed, moved or inserted after yet.
	QVERIFY(f.panel.addButton()->isEnabled());
	QVERIFY(!f.panel.insertAfterButton()->isEnabled());
	QVERIFY(!f.panel.removeButton()->isEnabled());
	QVERIFY(!f.panel.moveUpButton()->isEnabled());
	f.events.log.clear();
	// Without a station there is no stop.
	f.closeList();
	f.press(Qt::Key_Return);
	QCOMPARE(f.table->rowCount(), 4);
	QVERIFY(f.editor());
	QCOMPARE(f.message(), "Choose a station for this timetable stop.");
	QVERIFY(f.events.log.empty());
	f.openList();
	f.press(Qt::Key_Down);
	f.press(Qt::Key_Return);
	QCOMPARE(f.message(), "");
	QCOMPARE(stationsOf(f.document.model().services[0]), std::vector<std::string>({"station-a", "station-b", "station-c", "station-d"}));
	QCOMPARE(f.stops()[3].platformId, "platform-d");
	QCOMPARE(f.events.log, editLog);
	QCOMPARE(f.document.lastChangeLabel(), "Add timetable stop");
	QVERIFY(f.panel.removeButton()->isEnabled());
	QCOMPARE(f.cell(), QPoint(2, 3));
	QCOMPARE(f.field()->selectedText(), "0");
	f.type("20");
	f.press(Qt::Key_Tab);
	f.type("200");
	f.press(Qt::Key_Tab);
	f.type("220");
	f.press(Qt::Key_Return);
	QVERIFY(TimetableStops::sameStop(f.stops()[3], stop("station-d", "platform-d", 200.0, 220.0)));
	// The stop is one step of its own.
	for (int step = 0; step < 3; ++step)
		QVERIFY(f.history.undo());
	QCOMPARE(f.stops().size(), std::size_t(4));
	QVERIFY(f.history.undo());
	QCOMPARE(f.stops().size(), std::size_t(3));
	QVERIFY(!f.history.undo());
}

// Insert After Selected offers the stations between the selected stop and the next one, and a typed name chooses one too.
void TestTimetableStopsPanel::insertsStopAfterSelected() {
	ShownStops f(lineScene(), "service-2");
	f.click(f.panel.insertAfterButton());
	QCOMPARE(f.cell(), QPoint(0, 1));
	QCOMPARE(itemTexts(f.combo()), QStringList({"B", "C"}));
	QCOMPARE(column(f.table, 1), QStringList({"platform-a", "-", "platform-d"}));
	f.press(Qt::Key_Down);
	f.press(Qt::Key_Return);
	QCOMPARE(stationsOf(f.document.model().services[1]), std::vector<std::string>({"station-a", "station-c", "station-d"}));
	QCOMPARE(f.stops()[1].platformId, "platform-c");
	QCOMPARE(f.cell(), QPoint(2, 1));
	f.click(0, 4);
	f.click(f.panel.insertAfterButton());
	QCOMPARE(itemTexts(f.combo()), QStringList({"B"}));
	f.closeList();
	f.type("b");
	f.press(Qt::Key_Return);
	QCOMPARE(stationsOf(f.document.model().services[1]), std::vector<std::string>({"station-a", "station-b", "station-c", "station-d"}));
	QCOMPARE(f.cell(), QPoint(2, 1));
	QVERIFY(f.editor());
}

// A part of a name opens the list of the stations that have it, in which Down and Return choose one. The part alone is no
// station.
void TestTimetableStopsPanel::partOfNameFindsStations() {
	SceneModel scene = lineScene();
	scene.stations[1].name = "North Hill";
	scene.stations[2].name = "Hill Park";
	ShownStops f(scene, "service-2");
	f.open(1, 0);
	f.type("hill");
	const QAbstractItemView* matches = f.combo()->completer()->popup();
	QVERIFY(matches->isVisible());
	QCOMPARE(matches->model()->rowCount(), 2);
	f.press(Qt::Key_Return);
	QVERIFY(!matches->isVisible());
	QCOMPARE(f.message(), "The route does not reach 'hill' here. Choose a station from the list.");
	QCOMPARE(f.field()->selectedText(), "hill");
	f.type("hill");
	QCOMPARE(f.message(), "");
	f.press(Qt::Key_Down);
	f.press(Qt::Key_Down);
	f.press(Qt::Key_Return);
	QVERIFY(!f.editor());
	QCOMPARE(f.stops()[1].stationId, "station-c");
}

// A click in the list chooses as Return does, for the station and for the platform.
void TestTimetableStopsPanel::mouseChoosesFromList() {
	ShownStops f(twoPlatformScene(), "service-2");
	const auto choose = [&f](const QString& label) {
		QAbstractItemView* list = f.combo()->view();
		QVERIFY(list->isVisible());
		const QPoint item = list->visualRect(list->model()->index(f.combo()->findText(label), 0)).center();
		QTest::mouseMove(list->viewport(), item);
		QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier, item);
		f.settle();
	};
	f.click(f.panel.insertAfterButton());
	choose("B");
	QCOMPARE(f.cell(), QPoint(1, 1));
	QCOMPARE(f.stops().size(), std::size_t(2));
	choose("platform-b2");
	QCOMPARE(f.stops().size(), std::size_t(3));
	QCOMPARE(f.stops()[1].stationId, "station-b");
	QCOMPARE(f.stops()[1].platformId, "platform-b2");
	QCOMPARE(f.cell(), QPoint(2, 1));
	QVERIFY(f.editor());
}

void TestTimetableStopsPanel::tableHasKeysAfterList_data() {
	QTest::addColumn<std::function<void(ShownStops&)>>("action");
	QTest::addColumn<QStringList>("cells");
	const auto row = [](const char* name, const QStringList& cells, const std::function<void(ShownStops&)>& action) {
		QTest::newRow(name) << action << cells;
	};
	row("platform", {"D", "-"}, [](ShownStops& f) {
		f.open(1, 1);
		f.openList();
		f.press(Qt::Key_Up);
		f.press(Qt::Key_Return);
	});
	row("station", {"C", "platform-c"}, [](ShownStops& f) {
		f.open(1, 0);
		f.openList();
		f.press(Qt::Key_Up);
		f.press(Qt::Key_Return);
	});
	row("station and platform", {"B", "platform-b"}, [](ShownStops& f) {
		f.open(1, 0);
		f.openList();
		f.press(Qt::Key_Home);
		f.press(Qt::Key_Return);
		f.press(Qt::Key_Return);
	});
	row("Escape in the stations of a new stop", {"D", "platform-d"}, [](ShownStops& f) {
		f.click(f.panel.addButton());
		f.press(Qt::Key_Escape);
	});
	row("Escape in the platforms of a new stop", {"D", "platform-d"}, [](ShownStops& f) {
		f.click(f.panel.insertAfterButton());
		f.press(Qt::Key_Return);
		f.press(Qt::Key_Escape);
	});
}

// Once a choice in a list, or Escape in the list of a new stop, has closed the cell, the table has the keys again. The macOS
// style keeps the list open for a moment after a choice.
void TestTimetableStopsPanel::tableHasKeysAfterList() {
	QFETCH(std::function<void(ShownStops&)>, action);
	QFETCH(QStringList, cells);
	const QString styleName = QApplication::style()->name();
	const auto restoreStyle = qScopeGuard([&styleName] { QApplication::setStyle(styleName); });
	QApplication::setStyle(new MacListStyle);
	ShownStops f(twoPlatformScene(), "service-2");
	action(f);
	QCOMPARE(f.table->rowCount(), 2);
	QCOMPARE(QStringList({f.table->item(1, 0)->text(), f.table->item(1, 1)->text()}), cells);
	QVERIFY(!f.editor());
	QVERIFY(f.table->hasFocus());
	f.press(Qt::Key_F2);
	QVERIFY(f.editor());
}

void TestTimetableStopsPanel::listOpensAtItsCell_data() {
	QTest::addColumn<QString>("platform");
	QTest::newRow("the line under the table appears") << "platform-c";
	// The line tells of the problem already, and the longest name of the column goes with the station.
	QTest::newRow("the column gets narrower") << "not-on-the-route";
}

// The list of platforms opens at its cell, also when the cells move because of the station that was chosen before.
void TestTimetableStopsPanel::listOpensAtItsCell() {
	QFETCH(QString, platform);
	SceneModel scene = lineScene();
	scene.stations[3].platforms.push_back({"platform-d2", {"node-4"}});
	scene.services[0].stops[2].platformId = platform.toStdString();
	scene.services[0].stops.push_back(stop("station-d", "platform-d", 200.0, 230.0));
	ShownStops f(scene);
	f.showRows(3);
	f.open(2, 0);
	f.type("D");
	f.press(Qt::Key_Return);
	QCOMPARE(f.cell(), QPoint(1, 2));
	const auto listPlace = [&f] { return f.combo()->view()->window()->pos() - f.combo()->mapToGlobal(QPoint(0, 0)); };
	QVERIFY(f.combo()->view()->isVisible());
	QVERIFY(f.table->viewport()->rect().contains(f.combo()->geometry()));
	const QPoint place = listPlace();
	f.closeList();
	f.openList();
	QVERIFY(f.combo()->view()->isVisible());
	QCOMPARE(place, listPlace());
}

// A stop comes before the first one as a new stop that is moved to the top and gets its station there. The other stops keep
// their values.
void TestTimetableStopsPanel::addsStopBeforeFirst() {
	SceneModel scene = lineScene();
	scene.services[1].stops = {stop("station-b", "platform-b", 60.0, 90.0), stop("station-d", "platform-d", 200.0, 230.0)};
	scene.services[1].stops[0].dwellSeconds = 25.0;
	ShownStops f(scene, "service-2");
	f.click(f.panel.addButton());
	f.press(Qt::Key_Return);
	f.click(f.panel.moveUpButton());
	f.open(0, 0);
	f.type("A");
	f.press(Qt::Key_Return);
	QCOMPARE(column(f.table, 0), QStringList({"A", "B", "D"}));
	QCOMPARE(column(f.table, 1), QStringList({"platform-a", "platform-b", "platform-d"}));
	QCOMPARE(column(f.table, 2), QStringList({"0", "25", "30"}));
	QCOMPARE(column(f.table, 3), QStringList({"-", "60", "200"}));
	QCOMPARE(column(f.table, 4), QStringList({"-", "90", "230"}));
	QCOMPARE(f.message(), "");
}

// A station whose name ends with a space can be kept and chosen like any other.
void TestTimetableStopsPanel::choosesNameWithSpace() {
	SceneModel scene = lineScene();
	scene.stations[2].name = "C ";
	scene.stations[3].name = "D ";
	ShownStops f(scene);
	f.open(2, 0);
	f.press(Qt::Key_Return);
	QVERIFY(!f.editor());
	QCOMPARE(f.message(), "");
	QVERIFY(f.events.log.empty());
	f.open(2, 0);
	f.openList();
	f.press(Qt::Key_Down);
	f.press(Qt::Key_Return);
	QVERIFY(!f.editor());
	QCOMPARE(f.stops()[2].stationId, "station-d");
}

// A new stop at a station with several platforms enters the service once its platform is chosen, as one step.
void TestTimetableStopsPanel::newStopAsksForPlatform() {
	ShownStops f(twoPlatformScene(), "service-2");
	f.click(f.panel.insertAfterButton());
	f.press(Qt::Key_Return);
	QCOMPARE(f.cell(), QPoint(1, 1));
	QVERIFY(f.combo()->view()->isVisible());
	QCOMPARE(itemTexts(f.combo()), QStringList({"(no platform)", "platform-b", "platform-b2"}));
	QCOMPARE(f.stops().size(), std::size_t(2));
	// Without a platform there is no stop, and its row goes.
	f.press(Qt::Key_Escape);
	QCOMPARE(f.table->rowCount(), 2);
	QCOMPARE(f.cell(), QPoint(0, 0));
	QVERIFY(!f.document.isDirty());
	QCOMPARE(f.message(), "");
	f.click(f.panel.insertAfterButton());
	// Tab in the list takes the marked item along.
	f.press(Qt::Key_Tab);
	QCOMPARE(f.cell(), QPoint(1, 1));
	f.press(Qt::Key_Tab);
	QCOMPARE(stationsOf(f.document.model().services[1]), std::vector<std::string>({"station-a", "station-b", "station-d"}));
	QCOMPARE(f.stops()[1].platformId, "platform-b");
	QCOMPARE(f.cell(), QPoint(2, 1));
	QVERIFY(f.editor());
	QVERIFY(f.history.undo());
	QVERIFY(!f.history.undo());
}

void TestTimetableStopsPanel::newStopWithoutStationLeavesNoRow_data() {
	QTest::addColumn<std::function<void(ShownStops&)>>("action");
	QTest::addColumn<QPoint>("cell");
	QTest::addColumn<QString>("message");
	const auto row = [](const char* name, const QPoint& cell, const char* message, const std::function<void(ShownStops&)>& action) {
		QTest::newRow(name) << action << cell << QString(message);
	};
	// Without another choice of the user the cell that was selected before is selected again.
	const QPoint before(3, 0);
	row("Escape in the list", before, "", [](ShownStops& f) { f.press(Qt::Key_Escape); });
	row("Escape in the cell", before, "", [](ShownStops& f) {
		f.closeList();
		f.press(Qt::Key_Escape);
	});
	row("other widget", before, "", [](ShownStops& f) {
		f.closeList();
		f.panel.timeModeCombo()->setFocus();
	});
	row("pending edits", before, "", [](ShownStops& f) { f.panel.commitPendingEditors(); });
	row("click in the row", before, "", [](ShownStops& f) {
		f.closeList();
		f.click(1, 3);
	});
	row("click in the row by hand", before, "", [](ShownStops& f) {
		f.closeList();
		f.clickByHand(f.center(1, 3));
	});
	row("double click in the row", before, "", [](ShownStops& f) {
		f.closeList();
		f.clickByHand(f.center(1, 3), 2);
	});
	// The stop below is one row further down while the row of the new stop is there.
	row("click below", QPoint(4, 1), "", [](ShownStops& f) {
		f.closeList();
		f.click(2, 4);
	});
	row("click below by hand", QPoint(4, 1), "", [](ShownStops& f) {
		f.closeList();
		f.clickByHand(f.center(2, 4));
	});
	row("double click below", QPoint(4, 1), "", [](ShownStops& f) {
		f.closeList();
		f.clickByHand(f.center(2, 4), 2);
	});
	// On macOS a click beside a list only closes the list.
	row("double click below that closes the list", QPoint(4, 1), "", [](ShownStops& f) {
		f.combo()->view()->window()->setAttribute(Qt::WA_NoMouseReplay);
		f.clickByHand(f.center(2, 4), 2);
	});
	row("unknown station", QPoint(4, 1), "The route does not reach 'Elsewhere' here. Choose a station from the list.", [](ShownStops& f) {
		f.closeList();
		f.type("Elsewhere");
		f.click(2, 4);
	});
}

// The row of a new stop goes again when no station is chosen in it.
void TestTimetableStopsPanel::newStopWithoutStationLeavesNoRow() {
	QFETCH(std::function<void(ShownStops&)>, action);
	QFETCH(QPoint, cell);
	QFETCH(QString, message);
	SceneModel scene = lineScene();
	scene.services[1].stops.insert(scene.services[1].stops.begin() + 1, stop("station-c", "platform-c", 120.0, 150.0));
	ShownStops f(scene, "service-2");
	f.open(0, 3);
	f.press(Qt::Key_Escape);
	f.click(f.panel.insertAfterButton());
	QCOMPARE(f.table->rowCount(), 4);
	action(f);
	QTRY_COMPARE(f.table->rowCount(), 3);
	QCOMPARE(f.cell(), cell);
	QCOMPARE(f.highlightedRows(), QList<int>({cell.y()}));
	QCOMPARE(f.message(), message);
	QVERIFY(!f.document.isDirty());
	QVERIFY(f.panel.removeButton()->isEnabled());
	// A cell that the user clicked is open, and its value goes to its own stop.
	QCOMPARE(f.editor() != nullptr, cell.y() == 1);
	f.open(1, 4);
	f.type("240");
	f.press(Qt::Key_Backtab, Qt::ShiftModifier);
	QCOMPARE(f.cell(), QPoint(3, 1));
	QVERIFY(f.editor());
	QCOMPARE_EQ(f.stops()[1].plannedDepartureSeconds, 240.0);
	QCOMPARE(f.stops().size(), std::size_t(3));
}

// Where the route has no station for a new stop, the line under the table says so and no row opens.
void TestTimetableStopsPanel::saysWhyNoStopCanBeAdded() {
	{
		ShownStops f;
		f.click(f.panel.insertAfterButton());
		QCOMPARE(f.table->rowCount(), 3);
		QCOMPARE(f.message(), "The route has no station here between the stops before and after.");
		QCOMPARE(f.messageRole(), "error");
		// It goes when a row opens at another place.
		f.click(2, 0);
		f.click(f.panel.insertAfterButton());
		QCOMPARE(f.table->rowCount(), 4);
		QCOMPARE(f.message(), "");
	}
	SceneModel scene = lineScene();
	scene.services[0].route = "route-missing";
	ShownStops f(scene);
	f.click(f.panel.addButton());
	QCOMPARE(f.table->rowCount(), 3);
	QVERIFY(!f.editor());
	QCOMPARE(f.message(), "No station on the route is left to stop at. Check the route and the stop order.");
	QCOMPARE(f.messageRole(), "error");
	QVERIFY(!f.document.isDirty());
}

// Undo and Redo show the stop where it is, with the same cell selected as far as it still exists.
void TestTimetableStopsPanel::undoKeepsSelectedCell() {
	ShownStops f;
	f.open(1, 3);
	f.type("70");
	f.press(Qt::Key_Return);
	QVERIFY(f.history.undo());
	QCOMPARE(f.table->item(1, 3)->text(), "60");
	QCOMPARE(f.cell(), QPoint(3, 1));
	QVERIFY(!f.editor());
	QVERIFY(f.history.redo());
	QCOMPARE(f.table->item(1, 3)->text(), "70");
	QCOMPARE(f.cell(), QPoint(3, 1));
	f.click(f.panel.addButton());
	f.press(Qt::Key_Return);
	f.press(Qt::Key_Escape);
	QCOMPARE(f.cell(), QPoint(2, 3));
	QVERIFY(f.history.undo());
	QCOMPARE(f.cell(), QPoint(2, 2));
	QVERIFY(!f.editor());
}

void TestTimetableStopsPanel::takesPendingTextFirst_data() {
	QTest::addColumn<std::function<void(ShownStops&)>>("action");
	QTest::addColumn<int>("steps");
	// A button is clicked without the focus, as on macOS, so the cell is still open.
	const auto row = [](const char* name, int steps, const std::function<void(ShownStops&)>& action) { QTest::newRow(name) << action << steps; };
	row("Remove Stop", 1, [](ShownStops& f) { f.panel.removeButton()->click(); });
	row("Move Up", 1, [](ShownStops& f) { f.panel.moveUpButton()->click(); });
	row("Move Down", 1, [](ShownStops& f) { f.panel.moveDownButton()->click(); });
	row("Add Stop", 0, [](ShownStops& f) { f.panel.addButton()->click(); });
	row("Insert After Selected", 0, [](ShownStops& f) { f.panel.insertAfterButton()->click(); });
	row("time display", 0, [](ShownStops& f) { f.panel.timeModeCombo()->setCurrentIndex(1); });
	row("save or run", 0, [](ShownStops& f) { f.panel.commitPendingEditors(); });
	row("other service", 0, [](ShownStops& f) { f.panel.setServiceId("service-2"); });
	row("same service", 0, [](ShownStops& f) { f.panel.setServiceId("service-1"); });
}

// What is typed in the open cell enters the service before a button, the window or another panel does its part.
void TestTimetableStopsPanel::takesPendingTextFirst() {
	QFETCH(std::function<void(ShownStops&)>, action);
	QFETCH(int, steps);
	ShownStops f;
	f.open(1, 3);
	f.type("70");
	action(f);
	f.settle();
	// Without the steps that follow the typed value, its stop is back where it was.
	for (int step = 0; step < steps; ++step)
		QVERIFY(f.history.undo());
	QCOMPARE_EQ(f.stops()[1].plannedArrivalSeconds, 70.0);
	QCOMPARE(f.stops()[1].stationId, "station-b");
	QVERIFY(f.history.undo());
	QCOMPARE_EQ(f.stops()[1].plannedArrivalSeconds, 60.0);
}

// Another panel can change what the route reaches while a time is being typed. The time is kept.
void TestTimetableStopsPanel::takesPendingTextWhenInfrastructureChanges() {
	ShownStops f;
	f.open(1, 3);
	f.type("70");
	QVERIFY(f.document.edit(SceneDocument::Infrastructure, "Rename station", [](SceneModel& model) { model.stations[1].name = "Bee"; }));
	QVERIFY(!f.editor());
	QCOMPARE_EQ(f.stops()[1].plannedArrivalSeconds, 70.0);
	QCOMPARE(f.table->item(1, 0)->text(), "Bee");
	// The window hears of the change of the infrastructure from the panel that made it.
	QCOMPARE(std::count(f.events.log.begin(), f.events.log.end(), "panelChanged"), 0);
}

// A value that is refused on the way does not stop the button, and its message stays. It does not matter whether the button
// or the list of services takes the focus from the cell first.
void TestTimetableStopsPanel::refusedPendingTextIsTold() {
	const QString message = "Planned arrival must be seconds after the base time, such as 120.";
	ShownStops f;
	f.open(1, 3);
	f.type("soon");
	f.panel.moveUpButton()->click();
	QCOMPARE(column(f.table, 0), QStringList({"B", "A", "C"}));
	QCOMPARE(column(f.table, 3), QStringList({"60", "0", "120"}));
	QCOMPARE(f.message(), message);
	f.open(1, 3);
	f.type("soon");
	QPushButton* button = f.panel.moveDownButton();
	f.clickByHand(button->rect().center(), 1, button);
	QCOMPARE(column(f.table, 0), QStringList({"B", "C", "A"}));
	QCOMPARE(f.message(), message);
	f.open(1, 3);
	f.type("soon");
	f.panel.setServiceId("service-2");
	QCOMPARE(f.message(), message);
	f.open(1, 3);
	f.type("soon");
	f.panel.addButton()->setFocus();
	QVERIFY(!f.editor());
	f.panel.setServiceId("service-1");
	QCOMPARE(f.message(), message);
}

// The window answers changed() by taking the text of every panel, also of the one that tells its own edit.
void TestTimetableStopsPanel::windowTakesTextDuringEdit() {
	ShownStops f;
	QObject::connect(&f.panel, &TimetableStopsPanel::changed, &f.panel, [&f] { f.panel.commitPendingEditors(); });
	f.open(1, 3);
	f.type("70");
	f.press(Qt::Key_Tab);
	QCOMPARE(f.cell(), QPoint(4, 1));
	QCOMPARE(f.field()->text(), "90");
	QCOMPARE(f.events.log, editLog);
	f.press(Qt::Key_Escape);
	f.click(f.panel.addButton());
	f.press(Qt::Key_Return);
	QCOMPARE(f.stops().size(), std::size_t(4));
	QCOMPARE(f.cell(), QPoint(2, 3));
	QVERIFY(f.editor());
}

// Changes that come from elsewhere and do not concern the stops leave an open cell and what is typed in it alone.
void TestTimetableStopsPanel::keepsTypedTextThroughRefresh() {
	ShownStops f;
	f.open(1, 3);
	f.type("70");
	QVERIFY(f.document.edit(SceneDocument::TrainUnits, "Reload linked source", [](SceneModel& model) { model.trainUnits.emplace_back(); }));
	f.panel.refresh();
	QVERIFY(f.editor());
	QCOMPARE(f.field()->text(), "70");
	QCOMPARE_EQ(f.stops()[1].plannedArrivalSeconds, 60.0);
	f.press(Qt::Key_Return);
	QCOMPARE_EQ(f.stops()[1].plannedArrivalSeconds, 70.0);
}

// Another scene starts without the open cell and the message of the one before.
void TestTimetableStopsPanel::newSceneDropsOpenCell() {
	ShownStops f;
	f.open(1, 3);
	f.type("70");
	f.document.replace(lineScene(), false);
	QVERIFY(!f.editor());
	QCOMPARE_EQ(f.stops()[1].plannedArrivalSeconds, 60.0);
	f.open(1, 3);
	f.type("soon");
	f.press(Qt::Key_Return);
	QVERIFY(!f.message().isEmpty());
	f.document.replace(lineScene(), false);
	QCOMPARE(f.message(), "");
	QVERIFY(!f.document.isDirty());
}

// No cell opens while a run uses the scene, and one that is open closes without an edit.
void TestTimetableStopsPanel::opensNoCellWhileRunUsesScene() {
	ShownStops f;
	f.open(1, 3);
	f.type("70");
	f.document.setEditable(false);
	f.panel.refresh();
	QVERIFY(!f.editor());
	f.clickByHand(f.center(2, 3), 2);
	QCOMPARE(f.cell(), QPoint(3, 1));
	QVERIFY(!f.editor());
	f.table->setCurrentCell(0, 2);
	f.table->editItem(f.table->item(0, 2));
	QVERIFY(!f.editor());
	QVERIFY(!f.document.isDirty());
	f.document.setEditable(true);
	f.panel.refresh();
	f.open(1, 3);
	QCOMPARE(f.field()->text(), "60");
}

// The text of the other panels is taken before the row of a new stop opens. Here it renames the service.
void TestTimetableStopsPanel::takesTextOfOtherPanelsBeforeRowOpens() {
	ShownStops f;
	int rows = 0;
	QObject::connect(&f.panel, &TimetableStopsPanel::commitPendingEditsRequested, &f.panel, [&f, &rows] {
		rows = f.table->rowCount();
		if (f.document.model().services[0].id == "renamed")
			return;
		QVERIFY(f.document.edit(SceneDocument::Services, "Edit service", [](SceneModel& model) { model.services[0].id = "renamed"; }));
		f.panel.setServiceId("renamed");
	});
	f.click(f.panel.addButton());
	QCOMPARE(rows, 3);
	QCOMPARE(f.table->rowCount(), 4);
	f.press(Qt::Key_Return);
	QCOMPARE(f.stops().size(), std::size_t(4));
	f.press(Qt::Key_Escape);
	f.open(0, 0);
	f.panel.insertAfterButton()->click();
	QCOMPARE(rows, 4);
}

// The keys that are typed in a cell or in its list do not reach the shortcuts of the window.
void TestTimetableStopsPanel::typingKeepsShortcutsOut() {
	ShownStops f(lineScene(), "service-2");
	int fired = 0;
	for (const QKeySequence& keys : {QKeySequence(Qt::Key_Space), QKeySequence(Qt::Key_C), QKeySequence(Qt::Key_7), QKeySequence(QKeySequence::Undo)}) {
		auto* shortcut = new QShortcut(keys, &f.panel);
		QObject::connect(shortcut, &QShortcut::activated, &f.panel, [&fired] { ++fired; });
		QObject::connect(shortcut, &QShortcut::activatedAmbiguously, &f.panel, [&fired] { ++fired; });
	}
	f.open(0, 3);
	f.type("7 c");
	QCOMPARE(f.field()->text(), "7 c");
	// Undo takes back what is typed.
	f.press(Qt::Key_Z, Qt::ControlModifier);
	QCOMPARE(f.field()->text(), "0");
	QCOMPARE(fired, 0);
	f.press(Qt::Key_Escape);
	f.press(Qt::Key_Z, Qt::ControlModifier);
	QCOMPARE(std::exchange(fired, 0), 1);
	f.click(f.panel.insertAfterButton());
	QVERIFY(f.combo() && f.combo()->view()->isVisible());
	f.type("c");
	f.press(Qt::Key_Return);
	QCOMPARE(f.stops()[1].stationId, "station-c");
	QCOMPARE(fired, 0);
}

// A stop with a problem on its route shows it in the table: its cells have the colours of a warning or an error, and the
// line under the table says what is wrong when the stop is selected.
void TestTimetableStopsPanel::marksStopsWithProblems() {
	SceneModel scene = twoPlatformScene();
	// Station E has no platform node on the route.
	SceneStation off;
	off.id = "station-e";
	off.name = "E";
	off.platforms = {{"platform-e", {}}};
	scene.stations.push_back(off);
	const SceneStop first = stop("station-c", "platform-c", 0.0, 30.0);
	const std::vector<std::pair<std::string, SceneStop>> cases = {
		{"resolved", stop("station-d", "platform-d", 60.0, 90.0)},
		{"ambiguous", stop("station-b", "", 60.0, 90.0)},
		{"off-route", stop("station-e", "", 60.0, 90.0)},
		{"invalid-platform", stop("station-d", "platform-x", 60.0, 90.0)},
		{"unknown-station", stop("station-z", "", 60.0, 90.0)},
		{"out-of-order", stop("station-b", "platform-b", 60.0, 90.0)},
	};
	for (const auto& [id, entry] : cases) {
		SceneService service;
		service.id = id;
		service.route = "route-1";
		service.stops = id == "ambiguous" ? std::vector<SceneStop>{stop("station-a", "platform-a", 0.0, 30.0), entry} : std::vector<SceneStop>{first, entry};
		scene.services.push_back(service);
	}
	ShownStops f(scene);
	QStringList roles;
	QStringList colours;
	for (const auto& entry : cases) {
		f.panel.setServiceId(QString::fromStdString(entry.first));
		const QTableWidgetItem* cell = f.table->item(1, 2);
		colours << (cell->background().style() == Qt::NoBrush ? QString() : cell->background().color().name());
		f.table->setCurrentCell(0, 0);
		QCOMPARE(f.message(), "");
		f.table->setCurrentCell(1, 0);
		roles << (f.message().isEmpty() ? QString() : f.messageRole());
		QCOMPARE(cell->data(Qt::AccessibleDescriptionRole).toString(), f.message());
		QVERIFY(cell->toolTip().startsWith(f.message()));
		f.press(Qt::Key_Escape);
	}
	QCOMPARE(roles, QStringList({"", "warning", "warning", "warning", "error", "error"}));
	QCOMPARE(colours, QStringList({"", "#f5eadc", "#f5eadc", "#f5eadc", "#f7e8e6", "#f7e8e6"}));
}

// The line under the table makes the table lower. The cell that it speaks of stays in view.
void TestTimetableStopsPanel::messageKeepsCellInView() {
	ShownStops f;
	f.showRows(3);
	const int height = f.table->viewport()->height();
	f.open(2, 3);
	f.type("soon");
	f.press(Qt::Key_Return);
	QVERIFY(!f.message().isEmpty());
	QCOMPARE_LT(f.table->viewport()->height(), height);
	QVERIFY(f.table->viewport()->rect().contains(f.editor()->geometry()));
}

// The line under the table is a callout of the style sheet, with room around its text.
void TestTimetableStopsPanel::messageHasRoomAroundText() {
	qApp->setStyleSheet("QLabel[dialogStatus] { padding: 8px; }");
	const auto clearStyleSheet = qScopeGuard([] { qApp->setStyleSheet(QString()); });
	ShownStops f;
	f.open(1, 3);
	f.type("soon");
	f.press(Qt::Key_Return);
	QVERIFY(!f.message().isEmpty());
	QCOMPARE(f.panel.statusLabel()->contentsMargins(), QMargins(8, 8, 8, 8));
}

// In a narrow dock the list of a cell is wide enough for a long name, and the open cell stays inside the table.
void TestTimetableStopsPanel::showsLongNames() {
	SceneModel scene = lineScene();
	scene.stations[2].name = longName(95).toStdString();
	scene.stations[2].platforms[0].id = longName(95).toStdString();
	scene.services[0].stops[2].platformId = scene.stations[2].platforms[0].id;
	ShownStops f(scene);
	f.table->setFixedWidth(320);
	QApplication::processEvents();
	for (const int index : {0, 1}) {
		QCOMPARE(f.table->item(2, index)->text(), longName(95));
		f.open(2, index);
		f.press(Qt::Key_Down, Qt::AltModifier);
		const QAbstractItemView* list = f.combo()->view();
		QVERIFY(list->isVisible());
		QCOMPARE_GE(list->viewport()->width(), QFontMetrics(list->font()).horizontalAdvance(longName(95)));
		QVERIFY(f.table->viewport()->rect().contains(f.editor()->geometry()));
		f.press(Qt::Key_Escape);
		f.press(Qt::Key_Escape);
		QVERIFY(!f.editor());
	}
}

// A panel that is destroyed with an open cell edits nothing.
void TestTimetableStopsPanel::destroyedWithOpenCellEditsNothing() {
	SceneDocument document;
	document.replace(lineScene(), false);
	{
		TimetableStopsPanel panel;
		panel.setDocument(&document);
		panel.setServiceId("service-1");
		panel.show();
		QVERIFY(QTest::qWaitForWindowActive(&panel));
		panel.table()->setCurrentCell(1, 3);
		auto* editor = qobject_cast<QLineEdit*>(panel.table()->indexWidget(panel.table()->currentIndex()));
		QVERIFY(editor);
		editor->setText("70");
	}
	QVERIFY(!document.isDirty());
}

QTEST_MAIN(TestTimetableStopsPanel)
#include "test_editor_timetablestops.moc"
