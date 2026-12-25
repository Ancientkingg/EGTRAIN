#ifndef TRAINUNITPANEL_H
#define TRAINUNITPANEL_H

#include "editors/SceneEditorPanel.h"
#include "widgets/EditorLayout.h"

#include <QString>

#include <array>
#include <optional>

class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QTabWidget;
class QTableWidget;

/// The rolling stock units of the scene: a list to pick one, its id, its traction curve, its nine physical values and
/// the references to the files it came from. The number fields keep text that is not a number out of the model.
///
/// The physical values, in the order of physicalEdits(): traction unit mass (kg), wagon mass (kg), wagon count, maximum
/// speed (m/s), maximum deceleration (m/s²), frontal area (m²), resistance coefficient (the factor of the speed term of
/// the wagon resistance; no unit is stated), jerk (m/s³) and length (m). A traction curve row holds the lower and upper
/// speed of its band in m/s and the coefficients c0, c1 and c2 of the tractive effort c0 + c1 v + c2 v² in N, with v in
/// m/s. The emergency deceleration (m/s²), the control delay (s) and the passenger capacity below the physical values show
/// "Default" when the unit has none. Its trains then take a default emergency deceleration, the control delay of the case and
/// the capacity from the number of wagons.
class TrainUnitPanel : public SceneEditorPanel, public EditorLayout::PreferredWidth {
	Q_OBJECT

public:
	/// The number of physical values of a unit.
	static constexpr int PhysicalFieldCount = 9;

	/// Makes the widgets, empty until a loaded document is set.
	explicit TrainUnitPanel(QWidget* parent = nullptr);

	/// The width of the panel with every column of the traction table in view, which a dock opens with. The panel works in a
	/// narrower dock, where the table scrolls sideways.
	int preferredWidth() const override { return sizeHint().width(); }

	/// Lists the units again and shows the selected one.
	void refresh() override;
	/// Takes the id, the source references, the number field that has focus and the open editor of the traction curve into
	/// the document.
	void commitPendingEditors() override;

	/// Appends a unit with a new unique id and selects it.
	void addUnit();
	/// Lists the units of the bundled cases in a dialog and adds the one the user chooses with addLibraryUnit().
	void addFromLibrary();
	/// Appends a copy of `libraryUnit`, a unit of the library, with its physical values, traction curve and source references,
	/// and with `withComposition` a composition with only that unit, as one edit. When the case has a unit with the same id
	/// and the same values, nothing is copied. A unit with the same id and other values stays as it is, and the copy gets the
	/// next free id. The composition takes the id of the copy, or the next free id when a composition with other units has
	/// it. Selects the unit and says what happened through statusMessage(), and also in a message box when an id was taken.
	void addLibraryUnit(const SceneTrainUnit& libraryUnit, bool withComposition);
	/// Inserts a copy of the selected unit, with a new unique id, after it.
	void duplicateUnit();
	/// Deletes the selected unit and says in the status line that Undo restores it; refused while a composition uses it.
	void deleteUnit();
	/// Takes the id from the field. An empty or used id is dropped and the field shows the old id again.
	void commitIdEdit();
	/// Takes the parameter and traction source references from their fields.
	void commitSources();
	/// Takes the value of the physical field with this index, 0 to PhysicalFieldCount - 1, from its editor. The unit then
	/// has physical values.
	void commitPhysical(int fieldIndex);
	/// Takes the passenger capacity from its field; "Default" removes it from the unit.
	void commitPassengerCapacity();
	/// Appends a traction curve row whose speed band starts at the upper speed of the last row, or at 0 m/s when the
	/// curve is empty, and is 1 m/s wide, with zero coefficients.
	void addTractionRow();
	/// Removes the selected traction curve row.
	void removeTractionRow();
	/// Stores `value` in `column` (0 to 4) of traction curve row `row`: a speed in m/s, or a coefficient of the force in N with the speed in m/s.
	void commitTractionCell(int row, int column, double value);

	/// Selects the unit with this id. False when there is none.
	bool selectUnit(const QString& id);
	/// The shown unit, or null.
	const SceneTrainUnit* selectedUnit() const;
	/// Shows the state of the source link of the shown unit. `traction` chooses the traction file over the parameter
	/// file. `linkedPath` is empty when the source is not linked, and `status` is empty when the link has no status of its
	/// own. A linked file that does not exist is shown as missing, with its path, whatever the status says.
	void setSourceState(bool traction, const QString& linkedPath, const QString& status);

	/// The units, by id.
	QListWidget* listWidget() const { return m_listWidget; }
	/// The field of the id of the shown unit.
	QLineEdit* idEdit() const { return m_idEdit; }
	/// The message shown while a scene is loaded and no unit is selected; empty otherwise.
	QLabel* emptyStateLabel() const { return m_emptyStateLabel; }
	/// The "Traction" and "Physical" pages of the shown unit.
	QTabWidget* tabs() const { return m_tabs; }
	/// The editors of the physical values, in the order and units of the class description.
	const std::array<QDoubleSpinBox*, PhysicalFieldCount>& physicalEdits() const { return m_physicalEdits; }
	/// The emergency deceleration of the unit in m/s²; its minimum, 0, shows "Default" and stands for none.
	QDoubleSpinBox* emergencyDecelerationEdit() const { return m_emergencyDecelerationEdit; }
	/// The control delay of the unit in seconds; its minimum, -1, shows "Default" and stands for none, as any value below 0.
	QDoubleSpinBox* controlDelayEdit() const { return m_controlDelayEdit; }
	/// The passenger capacity of the unit; its minimum, -1, shows "Default" and stands for none.
	QSpinBox* passengerCapacityEdit() const { return m_passengerCapacityEdit; }
	/// The reference to the parameter file of the unit; it may be empty.
	QLineEdit* sourceDataEdit() const { return m_sourceDataEdit; }
	/// The reference to the traction file of the unit; it may be empty.
	QLineEdit* sourceTractionEdit() const { return m_sourceTractionEdit; }
	/// The traction curve, one row per speed band: lower and upper speed in m/s, then c0, c1 and c2.
	QTableWidget* tractionTable() const { return m_tractionTable; }
	/// The button of addUnit().
	QPushButton* addButton() const { return m_addButton; }
	/// The button of addFromLibrary().
	QPushButton* libraryButton() const { return m_libraryButton; }
	/// The button of duplicateUnit().
	QPushButton* duplicateButton() const { return m_duplicateButton; }
	/// The button of deleteUnit().
	QPushButton* deleteButton() const { return m_deleteButton; }
	/// The button of addTractionRow().
	QPushButton* addTractionRowButton() const { return m_addTractionRowButton; }
	/// The button of removeTractionRow().
	QPushButton* removeTractionRowButton() const { return m_removeTractionRowButton; }
	/// The button that asks for the plot of the traction curve of the shown unit.
	QPushButton* plotButton() const { return m_plotButton; }
	/// The button that links the traction file (`traction` true) or the parameter file.
	QPushButton* linkButton(bool traction) const { return traction ? m_linkTractionButton : m_linkDataButton; }
	/// The button that unlinks the traction file (`traction` true) or the parameter file.
	QPushButton* unlinkButton(bool traction) const { return traction ? m_unlinkTractionButton : m_unlinkDataButton; }
	/// The button that takes the linked traction file (`traction` true) or parameter file again.
	QPushButton* retryButton(bool traction) const { return traction ? m_retryTractionButton : m_retryDataButton; }
	/// The state of the link of the traction file (`traction` true) or the parameter file.
	QLabel* sourceStatusLabel(bool traction) const { return traction ? m_sourceTractionStatusLabel : m_sourceDataStatusLabel; }

Q_SIGNALS:
	/// The unit has got another id. Emitted after the document is marked changed.
	void unitRenamed(const QString& oldId, const QString& newId);
	/// The unit is gone from the model. Emitted after the document is marked changed.
	void unitDeleted(const QString& id);
	/// The details of the shown unit are shown again, so the state of its source links has to be shown again too.
	void detailsShown();
	/// The plot of the traction curve of this unit is wanted.
	void tractionPlotRequested(const QString& unitId);
	/// The user asks to link the source of the shown unit. `traction` tells whether it is the traction file or the
	/// parameter file.
	void sourceLinkRequested(bool traction);
	/// The user asks to unlink the traction file (`traction` true) or the parameter file of the shown unit.
	void sourceUnlinkRequested(bool traction);
	/// The user asks to take the linked traction file (`traction` true) or parameter file of the shown unit again.
	void sourceRetryRequested(bool traction);

private:
	// A field of an optional physical value, whose minimum shows "Default", and the value that it edits.
	struct OptionalPhysicalField {
		QDoubleSpinBox* edit = nullptr;
		std::optional<double> SceneTrainPhysical::* value = nullptr;
	};

	// The row of the shown unit, or -1.
	int selectedRow() const;
	// The fields of the emergency deceleration and the control delay.
	std::array<OptionalPhysicalField, 2> optionalPhysicalFields() const;
	// Takes the value of the field into the shown unit, which then has physical values; "Default" removes the value.
	void commitOptionalPhysical(const OptionalPhysicalField& field);
	void updateDetail();
	void refreshTractionTable();

	QListWidget* m_listWidget = nullptr;
	QLineEdit* m_idEdit = nullptr;
	QLabel* m_emptyStateLabel = nullptr;
	QTabWidget* m_tabs = nullptr;
	std::array<QDoubleSpinBox*, PhysicalFieldCount> m_physicalEdits{};
	QDoubleSpinBox* m_emergencyDecelerationEdit = nullptr;
	QDoubleSpinBox* m_controlDelayEdit = nullptr;
	QSpinBox* m_passengerCapacityEdit = nullptr;
	QLineEdit* m_sourceDataEdit = nullptr;
	QLineEdit* m_sourceTractionEdit = nullptr;
	QPushButton* m_linkDataButton = nullptr;
	QPushButton* m_unlinkDataButton = nullptr;
	QPushButton* m_retryDataButton = nullptr;
	QLabel* m_sourceDataStatusLabel = nullptr;
	QPushButton* m_linkTractionButton = nullptr;
	QPushButton* m_unlinkTractionButton = nullptr;
	QPushButton* m_retryTractionButton = nullptr;
	QLabel* m_sourceTractionStatusLabel = nullptr;
	QTableWidget* m_tractionTable = nullptr;
	QPushButton* m_addButton = nullptr;
	QPushButton* m_libraryButton = nullptr;
	QPushButton* m_duplicateButton = nullptr;
	QPushButton* m_deleteButton = nullptr;
	QPushButton* m_addTractionRowButton = nullptr;
	QPushButton* m_removeTractionRowButton = nullptr;
	QPushButton* m_plotButton = nullptr;
};

#endif // TRAINUNITPANEL_H
