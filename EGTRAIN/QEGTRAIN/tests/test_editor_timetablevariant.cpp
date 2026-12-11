#include "editors/ServicePanel.h"
#include "editors/TimetableVariantPanel.h"
#include "support/EditHistory.h"
#include "support/FakePrompts.h"

#include <QComboBox>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QString>
#include <QStringList>
#include <QTableWidget>
#include <QTest>

#include <cstddef>
#include <string>
#include <vector>

static SceneService service(const char* id) {
	SceneService result;
	result.id = id;
	return result;
}

// The services s1, s2 and s3 over a case of one hour, without timetable variants.
static SceneModel variantScene() {
	SceneModel scene;
	scene.name = "Variants";
	scene.settings.hasDuration = true;
	scene.settings.durationSeconds = 3600.0;
	scene.services = {service("s1"), service("s2"), service("s3")};
	return scene;
}

// The texts of the entries of a combo.
static QStringList entries(const QComboBox* combo) {
	QStringList result;
	for (int index = 0; index < combo->count(); ++index)
		result << combo->itemText(index);
	return result;
}

// The services of the list that the filter shows.
static QStringList shownItems(const QListWidget* list) {
	QStringList result;
	for (int row = 0; row < list->count(); ++row)
		if (!list->item(row)->isHidden())
			result << list->item(row)->text();
	return result;
}

// A timetable variant panel and a service panel on one document that shows variantScene().
struct VariantFixture {
	SceneDocument document;
	TimetableVariantPanel panel;
	ServicePanel services;
	FakePrompts prompts;
	RunSelection selection;
	QStringList status;

	VariantFixture() {
		panel.setPrompts(&prompts);
		panel.setDocument(&document);
		services.setPrompts(&prompts);
		services.setRunSelection(&selection);
		services.setDocument(&document);
		document.replace(variantScene(), false);
		QObject::connect(&panel, &TimetableVariantPanel::statusMessage, &panel, [this](const QString& text, int) { status << text; });
	}

	// The panels are hidden while the fixture is whole, as in the other editor tests.
	~VariantFixture() {
		panel.hide();
		services.hide();
	}
};

class TestTimetableVariantPanel : public QObject {
	Q_OBJECT

private slots:
	/// Without a scene the table and the buttons are off, and the actions change nothing.
	void showsNothingWithoutScene();
	/// Adds, renames, deletes and chooses the replaced services of timetable variants, refuses an empty or used id and the
	/// delete of a variant that a service is in, and supports undo. The Timetable field and the filter of the Services tab
	/// follow these edits, and the Replaces column follows a rename of a service there.
	void editsTimetableVariants();
};

void TestTimetableVariantPanel::showsNothingWithoutScene() {
	TimetableVariantPanel panel;
	QCOMPARE(panel.variantTable()->rowCount(), 0);
	QVERIFY(!panel.addVariantButton()->isEnabled());
	QVERIFY(!panel.variantReplacesButton()->isEnabled());
	QVERIFY(!panel.deleteVariantButton()->isEnabled());
	SceneDocument document;
	panel.setDocument(&document);
	panel.addVariant();
	panel.editVariantReplaces();
	panel.deleteVariant();
	QCOMPARE(document.revision(), quint64(0));
}

void TestTimetableVariantPanel::editsTimetableVariants() {
	VariantFixture f;
	EditHistory history(f.document, f.selection, f.panel);
	// The window shows a restored scene in every editor.
	const auto undo = [&history, &f] {
		const bool undone = history.undo();
		f.services.refresh();
		return undone;
	};
	TimetableVariantPanel& panel = f.panel;
	ServicePanel& services = f.services;
	QTableWidget* table = panel.variantTable();
	QCOMPARE(table->rowCount(), 0);
	QVERIFY(panel.addVariantButton()->isEnabled());
	QVERIFY(!panel.deleteVariantButton()->isEnabled());
	QVERIFY(services.timetableFilterCombo()->isHidden());

	panel.addVariantButton()->click();
	QCOMPARE(f.document.model().timetables.size(), std::size_t(1));
	QCOMPARE(f.document.model().timetables[0].id, std::string("new_variant"));
	QCOMPARE(f.document.model().timetables[0].name, std::string("New variant"));
	QCOMPARE(table->rowCount(), 1);
	QCOMPARE(table->item(0, 2)->text(), "All regular services");
	QVERIFY(panel.deleteVariantButton()->isEnabled());
	QVERIFY(!services.timetableFilterCombo()->isHidden());
	QCOMPARE(entries(services.timetableCombo()), QStringList({"Regular", "New variant"}));

	// s3 goes into the variant, and a rename of the variant reaches it.
	services.listWidget()->setCurrentRow(2);
	services.timetableCombo()->setCurrentIndex(1);
	QCOMPARE(f.document.model().services[2].timetable, std::string("new_variant"));
	table->item(0, 0)->setText("closure");
	QCOMPARE(f.document.model().timetables[0].id, std::string("closure"));
	QCOMPARE(f.document.model().services[2].timetable, std::string("closure"));
	table->item(0, 1)->setText("Closure");
	QCOMPARE(f.document.model().timetables[0].name, std::string("Closure"));
	QCOMPARE(entries(services.timetableFilterCombo()), QStringList({"All timetables", "Regular timetable", "Closure"}));
	QCOMPARE(services.timetableCombo()->currentText(), "Closure");

	// An empty or used id is refused, and the cell shows the old id again.
	panel.addVariant();
	QCOMPARE(table->rowCount(), 2);
	table->item(1, 0)->setText("closure");
	QCOMPARE(f.prompts.errorTitle, "Duplicate Variant ID");
	QCOMPARE(table->item(1, 0)->text(), "new_variant");
	table->item(1, 0)->setText(" ");
	QCOMPARE(f.prompts.errorTitle, "Invalid Variant ID");
	QCOMPARE(f.document.model().timetables[1].id, std::string("new_variant"));

	// Replaces offers the regular services, checks those that the variant replaces and takes the answer.
	table->setCurrentCell(0, 0);
	f.prompts.chosenItems = QStringList({"s1"});
	panel.variantReplacesButton()->click();
	QCOMPARE(f.prompts.offeredChoices.size(), std::size_t(2));
	QCOMPARE(f.prompts.offeredChoices[0].id, "s1");
	QCOMPARE(f.prompts.offeredChoices[1].id, "s2");
	QVERIFY(f.prompts.offeredChecked.isEmpty());
	QCOMPARE(f.document.model().timetables[0].replaces, std::vector<std::string>({"s1"}));
	QCOMPARE(table->item(0, 2)->text(), "s1");

	// A variant that a service is in cannot be deleted; one without services can, and Undo brings it back.
	const int errors = f.prompts.errorCount;
	panel.deleteVariantButton()->click();
	QCOMPARE(f.prompts.errorCount, errors + 1);
	QCOMPARE(f.prompts.errorTitle, "Cannot Delete Variant");
	QVERIFY(f.prompts.errorMessage.contains("service 's3'"));
	QCOMPARE(f.document.model().timetables.size(), std::size_t(2));
	table->setCurrentCell(1, 0);
	panel.deleteVariant();
	QCOMPARE(f.document.model().timetables.size(), std::size_t(1));
	QCOMPARE(table->rowCount(), 1);
	QCOMPARE(entries(services.timetableCombo()), QStringList({"Regular", "Closure"}));
	QVERIFY(f.status.last().contains("timetable variant 'new_variant'"));
	QVERIFY(undo());
	QCOMPARE(f.document.model().timetables.size(), std::size_t(2));
	QCOMPARE(table->rowCount(), 2);
	QCOMPARE(entries(services.timetableCombo()), QStringList({"Regular", "Closure", "New variant"}));

	// A service that a variant replaces cannot be deleted.
	services.listWidget()->setCurrentRow(0);
	services.deleteService();
	QCOMPARE(f.prompts.errorTitle, "Cannot Delete Service");
	QVERIFY(f.prompts.errorMessage.contains("timetable variant 'closure'"));
	// A rename of the service on the Services tab shows in the services that the variant replaces.
	services.idEdit()->setText("s1b");
	services.commitIdEdit();
	QCOMPARE(f.document.model().timetables[0].replaces, std::vector<std::string>({"s1b"}));
	QCOMPARE(table->item(0, 2)->text(), "s1b");
	QVERIFY(undo());
	QCOMPARE(table->item(0, 2)->text(), "s1");

	// The filter goes on showing a variant that is renamed, and one that stays when another is deleted. Undo puts back
	// the old id, which the filter does not know, so it shows every timetable again, and the list shows every service.
	QComboBox* filter = services.timetableFilterCombo();
	filter->setCurrentIndex(2);
	QCOMPARE(shownItems(services.listWidget()), QStringList({"s3"}));
	table->item(0, 0)->setText("works");
	QCOMPARE(f.document.model().services[2].timetable, std::string("works"));
	QCOMPARE(filter->currentIndex(), 2);
	QCOMPARE(filter->currentData().toString(), "works");
	QCOMPARE(shownItems(services.listWidget()), QStringList({"s3"}));
	table->setCurrentCell(1, 0);
	panel.deleteVariant();
	QCOMPARE(entries(filter), QStringList({"All timetables", "Regular timetable", "Closure"}));
	QCOMPARE(filter->currentData().toString(), "works");
	QVERIFY(undo());
	QVERIFY(undo());
	QCOMPARE(f.document.model().timetables[0].id, std::string("closure"));
	QCOMPARE(table->item(0, 0)->text(), "closure");
	QCOMPARE(filter->currentIndex(), 0);
	QCOMPARE(entries(filter), QStringList({"All timetables", "Regular timetable", "Closure", "New variant"}));
	QCOMPARE(shownItems(services.listWidget()), QStringList({"s1", "s2", "s3"}));

	f.document.setEditable(false);
	panel.refresh();
	QVERIFY(!panel.addVariantButton()->isEnabled());
	QVERIFY(!panel.variantTable()->isEnabled());
	QVERIFY(!panel.deleteVariantButton()->isEnabled());
	panel.addVariant();
	QCOMPARE(f.document.model().timetables.size(), std::size_t(2));
}

QTEST_MAIN(TestTimetableVariantPanel)
#include "test_editor_timetablevariant.moc"
