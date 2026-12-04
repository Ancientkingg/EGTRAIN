#include "widgets/ShortTurnDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTest>

/// The dialog of a short turn taken by hand: the station, the return train and the turnaround.
class TestShortTurnDialog : public QObject {
	Q_OBJECT

private slots:
	/// The return trains follow the chosen station.
	void listsReturnsOfStation();
	/// Without a station the dialog cannot be confirmed.
	void refusesWithoutStations();
	/// The turnaround of the case is the default; 0 s can be chosen instead.
	void choosesTurnaround();
};

void TestShortTurnDialog::listsReturnsOfStation() {
	ShortTurnDialog dialog("Q1-1", {"B", "C"}, {{"Q2-1", "Q2-2"}, {"Q4-1"}}, 420);
	QCOMPARE(dialog.stationCombo()->count(), 2);
	QCOMPARE(dialog.returnCombo()->count(), 2);
	QCOMPARE(dialog.stationIndex(), 0);
	QCOMPARE(dialog.returnIndex(), 0);
	dialog.returnCombo()->setCurrentIndex(1);
	QCOMPARE(dialog.returnIndex(), 1);
	dialog.stationCombo()->setCurrentIndex(1);
	QCOMPARE(dialog.returnCombo()->count(), 1);
	QCOMPARE(dialog.returnCombo()->currentText(), QString("Q4-1"));
	QCOMPARE(dialog.stationIndex(), 1);
	QCOMPARE(dialog.returnIndex(), 0);
	QVERIFY(dialog.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
}

void TestShortTurnDialog::refusesWithoutStations() {
	ShortTurnDialog dialog("Q1-1", {}, {}, 420);
	QCOMPARE(dialog.returnCombo()->count(), 0);
	QCOMPARE(dialog.stationIndex(), -1);
	QCOMPARE(dialog.returnIndex(), -1);
	QVERIFY(!dialog.buttons()->button(QDialogButtonBox::Ok)->isEnabled());
}

void TestShortTurnDialog::choosesTurnaround() {
	ShortTurnDialog dialog("Q1-1", {"B"}, {{"Q2-1"}}, 300);
	QCOMPARE(dialog.turnaroundSeconds(), -1);
	QVERIFY(!dialog.turnaroundSpin()->isEnabled());
	QCOMPARE(dialog.turnaroundSpin()->value(), 300);
	dialog.defaultTurnaroundCheck()->setChecked(false);
	QVERIFY(dialog.turnaroundSpin()->isEnabled());
	QCOMPARE(dialog.turnaroundSeconds(), 300);
	dialog.turnaroundSpin()->setValue(0);
	QCOMPARE(dialog.turnaroundSeconds(), 0);
	dialog.defaultTurnaroundCheck()->setChecked(true);
	QCOMPARE(dialog.turnaroundSeconds(), -1);
}

QTEST_MAIN(TestShortTurnDialog)
#include "test_shortturndialog.moc"
