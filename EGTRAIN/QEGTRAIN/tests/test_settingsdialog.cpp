#include "widgets/SettingsDialog.h"

#include "graphics/VisualPolish.h"
#include "telemetry/TelemetryConsent.h"
#include "update/UpdateSettings.h"
#include "widgets/DisplayPath.h"

#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QListWidget>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QStyle>
#include <QStyleOptionComboBox>
#include <QStyledItemDelegate>
#include <QTemporaryDir>
#include <QTest>
#include <QTextDocument>

// The text of a list row as the list draws it: the row text elided to the width of the text area of the row.
class RowTextProbe : public QStyledItemDelegate {
public:
	QString drawnText(const QListWidget* list, int row) const {
		const QModelIndex index = list->model()->index(row, 0);
		QStyleOptionViewItem option;
		option.initFrom(list->viewport());
		option.widget = list;
		option.rect = list->visualRect(index);
		option.textElideMode = list->textElideMode();
		initStyleOption(&option, index);
		const QRect textArea = list->style()->subElementRect(QStyle::SE_ItemViewItemText, &option, list);
		return option.fontMetrics.elidedText(option.text, option.textElideMode, textArea.width());
	}
};

// A telemetry build with a collector, so that the window offers the privacy choices.
static TelemetryContext telemetryContext() {
	return TelemetryContext{true, true, true, QStringLiteral("https://example.org/collect"), QStringLiteral("1")};
}

// The Settings window saves what it shows to the user settings and resets it with Restore Defaults, and shows long
// recent paths without scrolling sideways.
class TestSettingsDialog : public QObject {
	Q_OBJECT

private slots:
	void savesSettingsAndRestoresDefaults();
	void savesStationMarkStyle();
	void elidesLongRecentPath();
	/// Station mark choices fit both the styled field and its popup.
	void stationMarksFit();
};

// Each setting changed in the window is read back by a new settings object, and Restore Defaults resets every one of them.
void TestSettingsDialog::savesSettingsAndRestoresDefaults() {
	QTemporaryDir dir;
	QVERIFY(dir.isValid());
	const QString file = dir.filePath(QStringLiteral("settings.ini"));
	const TelemetryContext context = telemetryContext();
	{
		QSettings settings(file, QSettings::IniFormat);
		settings.setValue(kRecentScenesKey, QStringList{QStringLiteral("/cases/a.egscene"), QStringLiteral("/cases/b")});
		settings.sync();
	}

	// Each setting changed in the window is read back by a new settings object.
	{
		QSettings settings(file, QSettings::IniFormat);
		TelemetryConsent consent(settings, context);
		SettingsDialog dialog(settings, consent);
		// The recent cases are listed.
		QCOMPARE(dialog.findChild<QListWidget*>(QStringLiteral("settingsRecentCases"))->count(), 2);
		dialog.findChild<QPushButton*>(QStringLiteral("settingsClearRecentCases"))->click();
		for (const char* name : {"settingsShowPassengers", "settingsAdvancedDetails", "settingsAutomaticUpdateChecks", "settingsUsage",
				 "settingsDiagnostics"})
			dialog.findChild<QCheckBox*>(QString::fromLatin1(name))->setChecked(true);
		dialog.accept();
	}
	{
		QSettings settings(file, QSettings::IniFormat);
		TelemetryConsent consent(settings, context);
		QVERIFY2(!settings.contains(kRecentScenesKey), "Clear removes the recent cases");
		QVERIFY2(settings.value(kShowPassengersKey).toBool(), "show passengers is saved");
		QVERIFY2(settings.value(kAdvancedDetailsKey).toBool(), "advanced details are saved");
		// Automatic update checks are saved.
		QCOMPARE(readUpdateCheckState(settings), UpdateCheckState::Enabled);
		// The privacy choices are saved.
		QVERIFY(consent.usageEnabled());
		QVERIFY(consent.diagnosticsEnabled());
	}

	// Restore Defaults resets every setting of the window.
	{
		QSettings settings(file, QSettings::IniFormat);
		settings.setValue(kRecentScenesKey, QStringList{QStringLiteral("/cases/a.egscene")});
		TelemetryConsent consent(settings, context);
		SettingsDialog dialog(settings, consent);
		// The window lists the saved cases.
		QCOMPARE(dialog.findChild<QListWidget*>(QStringLiteral("settingsRecentCases"))->count(), 1);
		for (const char* name : {"settingsShowPassengers", "settingsAdvancedDetails", "settingsAutomaticUpdateChecks", "settingsUsage",
				 "settingsDiagnostics"})
			QVERIFY2(dialog.findChild<QCheckBox*>(QString::fromLatin1(name))->isChecked(), name);
		dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::RestoreDefaults)->click();
		dialog.accept();
	}
	{
		QSettings settings(file, QSettings::IniFormat);
		TelemetryConsent consent(settings, context);
		QVERIFY2(!settings.contains(kRecentScenesKey), "Restore Defaults clears the recent cases");
		// Restore Defaults turns the display settings off.
		QVERIFY(!settings.value(kShowPassengersKey).toBool());
		QVERIFY(!settings.value(kAdvancedDetailsKey).toBool());
		// Restore Defaults asks about update checks again.
		QCOMPARE(readUpdateCheckState(settings), UpdateCheckState::Unknown);
		// Restore Defaults turns the privacy choices off.
		QVERIFY(!consent.usageEnabled());
		QVERIFY(!consent.diagnosticsEnabled());
	}
}

// Station marks in the Display section offers the four styles. A missing or unknown setting shows as Map pin, the window
// saves the chosen style for the next start, and Restore Defaults sets Map pin again.
void TestSettingsDialog::savesStationMarkStyle() {
	QTemporaryDir dir;
	QVERIFY(dir.isValid());
	const QString file = dir.filePath(QStringLiteral("settings.ini"));
	const TelemetryContext context = telemetryContext();
	const auto marks = [](const SettingsDialog& dialog) {
		return dialog.findChild<QComboBox*>(QStringLiteral("settingsStationMarks"));
	};
	{
		QSettings settings(file, QSettings::IniFormat);
		// Without the setting the station marks are map pins.
		QCOMPARE(readStationMarkStyle(settings), StationMarkStyle::MapPin);
		settings.setValue(kStationMarkStyleKey, QStringLiteral("roundel"));
		// An unknown style is a map pin too.
		QCOMPARE(readStationMarkStyle(settings), StationMarkStyle::MapPin);
		TelemetryConsent consent(settings, context);
		SettingsDialog dialog(settings, consent);
		const QComboBox* box = marks(dialog);
		if (box == nullptr)
			QFAIL("the window has no Station marks");
		QStringList styles;
		for (int index = 0; index < box->count(); ++index)
			styles << box->itemText(index);
		// The four styles are offered, and the window shows a map pin for the unknown style.
		QCOMPARE(styles, QStringList({"Map pin", "Ring and bar", "Class marks", "Plain dot"}));
		QCOMPARE(box->currentText(), QStringLiteral("Map pin"));
	}
	const std::pair<const char*, StationMarkStyle> choices[] = {{"Ring and bar", StationMarkStyle::RingAndBar},
		{"Class marks", StationMarkStyle::ClassMarks}, {"Plain dot", StationMarkStyle::PlainDot},
		{"Map pin", StationMarkStyle::MapPin}};
	for (const auto& [text, style] : choices) {
		{
			QSettings settings(file, QSettings::IniFormat);
			TelemetryConsent consent(settings, context);
			SettingsDialog dialog(settings, consent);
			marks(dialog)->setCurrentText(QString::fromLatin1(text));
			dialog.accept();
		}
		QSettings settings(file, QSettings::IniFormat);
		// The chosen style is saved.
		QCOMPARE(readStationMarkStyle(settings), style);
		TelemetryConsent consent(settings, context);
		SettingsDialog dialog(settings, consent);
		// And the window shows it when it opens again.
		QCOMPARE(marks(dialog)->currentText(), QString::fromLatin1(text));
	}
	{
		QSettings settings(file, QSettings::IniFormat);
		settings.setValue(kStationMarkStyleKey, QStringLiteral("plainDot"));
		TelemetryConsent consent(settings, context);
		SettingsDialog dialog(settings, consent);
		QCOMPARE(marks(dialog)->currentText(), QStringLiteral("Plain dot"));
		dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::RestoreDefaults)->click();
		// Restore Defaults sets Map pin, which OK saves.
		QCOMPARE(marks(dialog)->currentText(), QStringLiteral("Map pin"));
		dialog.accept();
	}
	QSettings settings(file, QSettings::IniFormat);
	QCOMPARE(readStationMarkStyle(settings), StationMarkStyle::MapPin);
}

// A recent path wider than the window shows with its middle elided and the whole path as its tooltip, and nothing
// scrolls sideways. A path that fits shows whole. The other settings start unset, which the window shows as after
// Restore Defaults.
void TestSettingsDialog::elidesLongRecentPath() {
	QTemporaryDir dir;
	QVERIFY(dir.isValid());
	const QString file = dir.filePath(QStringLiteral("settings.ini"));
	const QString shortPath = display_path::format(QStringLiteral("/cases/a.egscene"));
	const QString longPath = display_path::format(QStringLiteral("/cases/") + QString(300, QLatin1Char('x')) + QStringLiteral("/end.egscene"));
	QSettings settings(file, QSettings::IniFormat);
	settings.setValue(kRecentScenesKey, QStringList{shortPath, longPath});
	TelemetryConsent consent(settings, telemetryContext());
	SettingsDialog dialog(settings, consent);
	dialog.show();
	QApplication::processEvents();
	const auto* list = dialog.findChild<QListWidget*>(QStringLiteral("settingsRecentCases"));
	if (list == nullptr)
		QFAIL("the window has no recent case list");
	const RowTextProbe probe;
	const QString drawn = probe.drawnText(list, 1);
	// A long recent path has its middle elided and a short one shows whole.
	QCOMPARE_GT(list->fontMetrics().horizontalAdvance(longPath), dialog.width());
	QCOMPARE(probe.drawnText(list, 0), shortPath);
	QVERIFY(drawn.contains(QChar(0x2026)));
	QVERIFY(drawn.startsWith(longPath.left(8)));
	QVERIFY(drawn.endsWith(longPath.right(12)));
	QTextDocument tip;
	tip.setHtml(list->item(1)->toolTip());
	// The tooltip of a long recent path holds the whole path.
	QCOMPARE(tip.toPlainText().remove(QChar(0x200B)), longPath);
	bool scrolls = false;
	for (const QAbstractScrollArea* area : dialog.findChildren<QAbstractScrollArea*>())
		scrolls = scrolls || area->horizontalScrollBar()->isVisible();
	QVERIFY2(!scrolls, "no horizontal scroll bar shows for a long recent path");
}

void TestSettingsDialog::stationMarksFit() {
	QTemporaryDir dir;
	QVERIFY(dir.isValid());
	QSettings settings(dir.filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
	TelemetryConsent consent(settings, telemetryContext());
	SettingsDialog dialog(settings, consent);
	QFile qss(QFINDTESTDATA("../resources/styles/egtrain.qss"));
	QVERIFY(qss.open(QIODevice::ReadOnly));
	dialog.setStyleSheet(QString::fromUtf8(qss.readAll()));
	dialog.show();
	QApplication::processEvents();
	auto* box = dialog.findChild<QComboBox*>(QStringLiteral("settingsStationMarks"));
	if (box == nullptr)
		QFAIL("the window has no Station marks");
	for (int index = 0; index < box->count(); ++index) {
		box->setCurrentIndex(index);
		box->resize(box->sizeHint());
		QStyleOptionComboBox option;
		option.initFrom(box);
		const QRect field = box->style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, box);
		QCOMPARE_GE(field.width(), box->fontMetrics().boundingRect(box->currentText()).width());
		box->showPopup();
		QApplication::processEvents();
		QAbstractItemView* list = box->view();
		const int requiredWidth = list->sizeHintForColumn(0) + 2 * list->frameWidth() + list->verticalScrollBar()->sizeHint().width();
		const int actualWidth = list->width();
		box->hidePopup();
		QCOMPARE_GE(actualWidth, requiredWidth);
	}
}

QTEST_MAIN(TestSettingsDialog)
#include "test_settingsdialog.moc"
