#ifndef SERVICEPANEL_H
#define SERVICEPANEL_H

#include "editors/SceneEditorPanel.h"

#include <QString>

#include <functional>

class ColorChoiceButton;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTabWidget;
class QTableWidget;
class QTableWidgetItem;
class QVBoxLayout;

/// The services of the scene: a list to pick one and four tabs. The first holds the fields of the selected service,
/// the second the place for its timetable, the third lists the occurrences the services generate and lets the
/// user leave some out of the next run, and the fourth lists the timetable variants. Once the case has a variant, a
/// filter above the list shows the services of one timetable. Renaming a service or a variant rewrites the entities that
/// refer to it, and deleting one that is referred to is refused. The entry time and the headway are whole seconds, the
/// entry time counted from the base time; the performance is in percent and the maximum speed in km/h.
class ServicePanel : public SceneEditorPanel {
	Q_OBJECT

public:
	/// Makes the widgets, empty until a loaded document is set.
	explicit ServicePanel(QWidget* parent = nullptr);

	/// Puts the timetable of the selected service on the Timetable tab. The widget becomes a child of the panel.
	void setTimetableWidget(QWidget* widget);
	/// Lists the services again and shows the selected one.
	void refresh() override;
	/// Takes the id and the fields that are being edited into the document.
	void commitPendingEditors() override;
	/// Shows the fields of the selected service again.
	void updateDetail();
	/// Lists the occurrences again.
	void refreshOccurrencePreview();
	/// Shows again what the train of the selected service continues as or is formed from.
	void refreshRollingStock();

	/// Appends a service with a new unique id and default values, in the timetable variant that the filter shows, and
	/// selects it.
	void addService();
	/// Inserts a copy of the selected service, with a new unique id, after it.
	void duplicateService();
	/// Deletes the selected service and says in the status line that Undo restores it; refused while something refers to it.
	void deleteService();
	/// Takes the id from the field. An empty or used id is dropped and the field shows the old id again.
	void commitIdEdit();
	/// Takes the service code (the operating code) from its field, trimmed.
	void commitOperatingCode();
	/// Takes the category at `index` of its combo; the empty category is none.
	void commitCategory(int index);
	/// Takes the display colour, "#rrggbb" or empty for the default.
	void commitVisualizationColor(const QString& text);
	/// Takes the composition id.
	void commitComposition(const QString& text);
	/// Takes the route at `index` of the route combo.
	void commitRoute(int index);
	/// Takes the timetable at `index` of its combo: the regular timetable or a timetable variant.
	void commitTimetable(int index);
	/// Sets whether the service waits for a short turn to form its trains.
	void commitStandby(bool checked);
	/// Sets whether the service has an entry time.
	void commitHasEntryTime(bool checked);
	/// Takes the entry time from its field, in whole seconds from the base time; text that is no number counts as 0.
	void commitEntryTimeSeconds();
	/// Sets whether the service repeats. A service that stops repeating loses its repeat count and code step.
	void commitHasRepeat(bool checked);
	/// Takes the headway between occurrences from its field, in whole seconds; text that is no number counts as 0.
	void commitHeadwaySeconds();
	/// Sets whether the number of occurrences is given; it is at least 1.
	void commitHasRepeatCount(bool checked);
	/// Takes the number of occurrences, including the first, from its field; text that is no number counts as 1.
	void commitRepeatCount();
	/// Takes the running performance in percent, held between 1 and 100.
	void commitPerformancePercent(double value);
	/// Sets whether the service has a maximum speed; one that has none gets 100 km/h.
	void commitHasMaximumSpeed(bool checked);
	/// Takes the maximum speed in km/h from its field.
	void commitMaximumSpeed();
	/// Sets whether the service code grows by a step with each occurrence; a step of 0 becomes 1.
	void commitHasOperatingCodeStep(bool checked);
	/// Takes the step of the service code from its field; text that is no number, and 0, become 1.
	void commitOperatingCodeStep();
	/// Includes every occurrence in the next run.
	void selectAllOccurrences();
	/// Leaves every occurrence out of the next run. Nothing happens when there are more occurrences than the table lists.
	void selectNoneOccurrences();
	/// Appends a timetable variant with a new unique id that replaces every regular service, and selects it.
	void addVariant();
	/// Asks which regular services the selected timetable variant replaces; none checked replaces them all.
	void editVariantReplaces();
	/// Deletes the selected timetable variant and says in the status line that Undo restores it; refused while a service
	/// belongs to it.
	void deleteVariant();

	/// The summary above the occurrence table, such as "3 of 5 selected, 2 in the run period". The run period part is left
	/// out when every selected occurrence is in the period. When the table shows only the first `shown` of the `total`
	/// occurrences, a second line says so.
	static QString occurrenceSummaryText(int total, int selected, int selectedInPeriod, int shown);

	/// The services, by id. Row n is service n of the scene; the filter hides the rows of other timetables.
	QListWidget* listWidget() const { return m_listWidget; }
	/// Which services the list shows: every timetable (no data), the regular timetable (an empty id) or one timetable
	/// variant (its id). Hidden while the case has no variant.
	QComboBox* timetableFilterCombo() const { return m_timetableFilterCombo; }
	/// The field of the id of the selected service.
	QLineEdit* idEdit() const { return m_idEdit; }
	/// The field of the service code (the operating code).
	QLineEdit* operatingCodeEdit() const { return m_operatingCodeEdit; }
	/// The categories, with the category text as the data and "No category" for none.
	QComboBox* categoryCombo() const { return m_categoryCombo; }
	/// The display colour of the service.
	ColorChoiceButton* colorButton() const { return m_colorButton; }
	/// The compositions of the scene, by id. A composition that the scene lacks is still shown.
	QComboBox* compositionCombo() const { return m_compositionCombo; }
	/// The routes of the scene, with the route id as the data.
	QComboBox* routeCombo() const { return m_routeCombo; }
	/// The timetable of the service: "Regular" with an empty id as the data, then the timetable variants, with their ids.
	QComboBox* timetableCombo() const { return m_timetableCombo; }
	/// Whether the service runs only as the return of a short turn.
	QCheckBox* standbyCheck() const { return m_standbyCheck; }
	/// Whether the service has an entry time.
	QCheckBox* hasEntryTimeCheck() const { return m_hasEntryTimeCheck; }
	/// The entry time in seconds from the base time.
	QDoubleSpinBox* entryTimeSecondsEdit() const { return m_entryTimeSecondsEdit; }
	/// Whether the service repeats.
	QCheckBox* hasRepeatCheck() const { return m_hasRepeatCheck; }
	/// The headway between occurrences in seconds.
	QDoubleSpinBox* headwaySecondsEdit() const { return m_headwaySecondsEdit; }
	/// Whether the number of occurrences is given.
	QCheckBox* hasRepeatCountCheck() const { return m_hasRepeatCountCheck; }
	/// The number of occurrences, including the first.
	QLineEdit* repeatCountEdit() const { return m_repeatCountEdit; }
	/// The running performance in percent, 1 to 100.
	QDoubleSpinBox* performancePercentEdit() const { return m_performancePercentEdit; }
	/// Whether the service has a maximum speed.
	QCheckBox* hasMaximumSpeedCheck() const { return m_hasMaximumSpeedCheck; }
	/// The maximum speed of the service in km/h, 0.1 to 1000.
	QDoubleSpinBox* maximumSpeedKmhEdit() const { return m_maximumSpeedKmhEdit; }
	/// Whether the service code grows by a step with each occurrence.
	QCheckBox* hasOperatingCodeStepCheck() const { return m_hasOperatingCodeStepCheck; }
	/// The step of the service code, a whole number other than 0.
	QLineEdit* operatingCodeStepEdit() const { return m_operatingCodeStepEdit; }
	/// What the train of the selected service continues as or is formed from, read-only; empty without a selection.
	QLabel* rollingStockLabel() const { return m_rollingStockLabel; }
	/// The button of addService().
	QPushButton* addButton() const { return m_addButton; }
	/// The button of duplicateService().
	QPushButton* duplicateButton() const { return m_duplicateButton; }
	/// The button of deleteService().
	QPushButton* deleteButton() const { return m_deleteButton; }
	/// The Service, Timetable, Run occurrences and Variants tabs.
	QTabWidget* pages() const { return m_pages; }
	/// The occurrences of all services, one row each, with a check box that includes the occurrence in the next run.
	QTableWidget* occurrenceTable() const { return m_occurrenceTable; }
	/// The button of selectAllOccurrences().
	QPushButton* selectAllButton() const { return m_selectAllButton; }
	/// The button of selectNoneOccurrences().
	QPushButton* selectNoneButton() const { return m_selectNoneButton; }
	/// The counts of the occurrences and of those that the next run includes.
	QLabel* occurrenceSelectionLabel() const { return m_occurrenceSelectionLabel; }
	/// The message above the fields when no service can be shown, hidden otherwise.
	QLabel* emptyStateLabel() const { return m_emptyLabel; }
	/// The timetable variants, one row each: the id and the name, which the user edits in place, and the services that the
	/// variant replaces.
	QTableWidget* variantTable() const { return m_variantTable; }
	/// The button of addVariant().
	QPushButton* addVariantButton() const { return m_addVariantButton; }
	/// The button of editVariantReplaces().
	QPushButton* variantReplacesButton() const { return m_variantReplacesButton; }
	/// The button of deleteVariant().
	QPushButton* deleteVariantButton() const { return m_deleteVariantButton; }

Q_SIGNALS:
	/// The service has got another id and the entities that referred to it have followed. Emitted after the document
	/// is marked changed.
	void serviceRenamed(const QString& oldId, const QString& newId);
	/// The occurrences are listed again, so what is built from them, the entrance delays and the targets of the
	/// incidents, is out of date.
	void occurrencesChanged();
	/// The timetable of this service, or of none when the id is empty, has to be shown again: another service is
	/// selected, or the id or the route of the selected one has changed.
	void selectedServiceChanged(const QString& serviceId);

protected:
	/// Shows the choices of the fields again when the infrastructure or the compositions change, and the occurrences when the
	/// case settings change.
	void documentChanged(SceneDocument::ChangeKinds kinds) override;

private:
	// The selected service, or -1.
	int selectedRow() const;
	// The selected service, or null.
	const SceneService* selectedService() const;
	// Applies `mutate` to the selected service, which there must be, in one edit of the document. False when the document
	// refuses the edit.
	bool editService(const QString& label, const std::function<void(SceneService&)>& mutate);
	// As editService(), and shows the occurrences again and emits changed().
	void editSelectedService(const QString& label, const std::function<void(SceneService&)>& mutate);
	void updateOccurrenceSelection(QTableWidgetItem* item);
	/// Lists the timetable variants again in the table and in the filter, and applies the filter.
	void refreshVariants();
	/// Writes the names of the timetable variants in the filter again, keeps the timetable it shows, and applies it.
	void refreshTimetableFilter();
	/// Hides the services of the list that the filter leaves out. A selected service that is hidden gives its place to
	/// the first one shown.
	void applyTimetableFilter();
	/// Takes the id or the name of a timetable variant that the user has typed in its cell. An empty or used id is
	/// refused, and the cell shows the old id again.
	void commitVariantCell(QTableWidgetItem* item);
	/// The selected timetable variant, or -1.
	int selectedVariantRow() const;
	/// Enables the buttons that act on the selected timetable variant.
	void updateVariantButtons();

	bool m_updatingOccurrencePreview = false;
	bool m_updatingVariantTable = false; ///< True while the panel itself writes the cells of the variant table.

	QComboBox* m_timetableFilterCombo = nullptr; ///< The filter above the list of services.
	QListWidget* m_listWidget = nullptr;
	QPushButton* m_addButton = nullptr;
	QPushButton* m_duplicateButton = nullptr;
	QPushButton* m_deleteButton = nullptr;
	QLineEdit* m_idEdit = nullptr;
	QLineEdit* m_operatingCodeEdit = nullptr;
	QComboBox* m_categoryCombo = nullptr;
	ColorChoiceButton* m_colorButton = nullptr;
	QComboBox* m_compositionCombo = nullptr;
	QComboBox* m_routeCombo = nullptr;
	QComboBox* m_timetableCombo = nullptr; ///< The timetable of the selected service.
	QCheckBox* m_standbyCheck = nullptr;   ///< The standby service check box.
	QCheckBox* m_hasEntryTimeCheck = nullptr;
	QDoubleSpinBox* m_entryTimeSecondsEdit = nullptr;
	QCheckBox* m_hasRepeatCheck = nullptr;
	QDoubleSpinBox* m_headwaySecondsEdit = nullptr;
	QCheckBox* m_hasRepeatCountCheck = nullptr;
	QLineEdit* m_repeatCountEdit = nullptr;
	QDoubleSpinBox* m_performancePercentEdit = nullptr;
	QCheckBox* m_hasMaximumSpeedCheck = nullptr;
	QDoubleSpinBox* m_maximumSpeedKmhEdit = nullptr;
	QCheckBox* m_hasOperatingCodeStepCheck = nullptr;
	QLineEdit* m_operatingCodeStepEdit = nullptr;
	QLabel* m_rollingStockLabel = nullptr;
	QLabel* m_emptyLabel = nullptr;
	QVBoxLayout* m_timetableLayout = nullptr;
	QTabWidget* m_pages = nullptr;
	QTableWidget* m_occurrenceTable = nullptr;
	QPushButton* m_selectAllButton = nullptr;
	QPushButton* m_selectNoneButton = nullptr;
	QLabel* m_occurrenceSelectionLabel = nullptr;
	QTableWidget* m_variantTable = nullptr;			///< The timetable variants.
	QPushButton* m_addVariantButton = nullptr;		///< Adds a timetable variant.
	QPushButton* m_variantReplacesButton = nullptr; ///< Chooses the services that the selected variant replaces.
	QPushButton* m_deleteVariantButton = nullptr;	///< Deletes the selected timetable variant.
};

#endif // SERVICEPANEL_H
