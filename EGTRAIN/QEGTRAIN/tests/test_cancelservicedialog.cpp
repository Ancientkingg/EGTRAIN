// The dialog that asks how a train is cancelled by hand during a run (widgets/CancelServiceDialog.h).

#include "widgets/CancelServiceDialog.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollBar>
#include <QStyle>
#include <QStyleOptionComboBox>
#include <QTest>

class TestCancelServiceDialog : public QObject {
	Q_OBJECT

private slots:
	void startsWithACompleteCancellation();
	void offersEachStationAheadOnce();
	void offersNoStationWithoutStopsAhead();
	/// Covers short and long station names.
	void fitsStationNames_data();
	/// Station names fit the popup even when the field is narrow.
	void fitsStationNames();
};

void TestCancelServiceDialog::startsWithACompleteCancellation() {
	CancelServiceDialog dialog("Q1-1", {"B", "C"});
	QCOMPARE(dialog.windowTitle(), QString("Cancel Service"));
	QVERIFY(dialog.completeButton()->isChecked());
	QVERIFY(!dialog.stationCombo()->isEnabled());
	QCOMPARE(dialog.fromStation(), QString());
	QCOMPARE(dialog.buttons()->button(QDialogButtonBox::Ok)->text(), QString("Cancel Service"));
	QCOMPARE(dialog.buttons()->button(QDialogButtonBox::Cancel)->text(), QString("Keep Running"));
}

void TestCancelServiceDialog::offersEachStationAheadOnce() {
	CancelServiceDialog dialog("Q1-1", {"B", "A", "B", "C"});
	QCOMPARE(dialog.stationCombo()->count(), 3);
	QCOMPARE(dialog.stationCombo()->itemText(1), QString("A"));
	dialog.fromStationButton()->setChecked(true);
	QVERIFY(dialog.stationCombo()->isEnabled());
	QCOMPARE(dialog.fromStation(), QString("B"));
	dialog.stationCombo()->setCurrentIndex(2);
	QCOMPARE(dialog.fromStation(), QString("C"));
	dialog.completeButton()->setChecked(true);
	QVERIFY(!dialog.stationCombo()->isEnabled());
	QCOMPARE(dialog.fromStation(), QString());
}

void TestCancelServiceDialog::offersNoStationWithoutStopsAhead() {
	CancelServiceDialog dialog("Q1-1", {});
	QVERIFY(!dialog.fromStationButton()->isEnabled());
	QVERIFY(dialog.completeButton()->isChecked());
	QCOMPARE(dialog.fromStation(), QString());
}

void TestCancelServiceDialog::fitsStationNames_data() {
	QTest::addColumn<QString>("station");
	QTest::newRow("short") << QStringLiteral("Amsterdam");
	QTest::newRow("long") << QStringLiteral("A station with a long imported name");
}

void TestCancelServiceDialog::fitsStationNames() {
	QFETCH(QString, station);
	CancelServiceDialog dialog("Q1-1", {"B", station});
	QFile qss(QFINDTESTDATA("../resources/styles/egtrain.qss"));
	QVERIFY(qss.open(QIODevice::ReadOnly));
	dialog.setStyleSheet(QString::fromUtf8(qss.readAll()));
	dialog.fromStationButton()->setChecked(true);
	dialog.show();
	QApplication::processEvents();
	QComboBox* box = dialog.stationCombo();
	box->setCurrentIndex(1);
	box->resize(box->sizeHint());
	QStyleOptionComboBox option;
	option.initFrom(box);
	const QRect field = box->style()->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, box);
	QCOMPARE_GE(field.width(), box->fontMetrics().boundingRect(station).width());
	box->resize(100, box->height());
	box->showPopup();
	QApplication::processEvents();
	QAbstractItemView* list = box->view();
	const int requiredWidth = list->sizeHintForColumn(0) + 2 * list->frameWidth() + list->verticalScrollBar()->sizeHint().width();
	const int actualWidth = list->width();
	box->hidePopup();
	QCOMPARE_GE(actualWidth, requiredWidth);
	QCOMPARE(dialog.fromStation(), station);
}

QTEST_MAIN(TestCancelServiceDialog)
#include "test_cancelservicedialog.moc"
