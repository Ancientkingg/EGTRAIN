#ifndef SHORTTURNDIALOG_H
#define SHORTTURNDIALOG_H

#include <QDialog>
#include <QList>
#include <QStringList>

class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QSpinBox;

/// Asks where a train turns short during a run and which train it continues as: one of the stations ahead where it can turn, one of
/// the return trains that leave from there and have not entered, and the turnaround, by default that of the case.
class ShortTurnDialog : public QDialog {
	Q_OBJECT

public:
	/// A dialog for the train, named as the window names it, with the stations where it can turn and, for each of them in the same
	/// order, the names of the return trains, and the turnaround of the case in seconds. The first station, its first return and
	/// the turnaround of the case are chosen. Without stations the dialog says so and cannot be confirmed.
	ShortTurnDialog(const QString& trainName, const QStringList& stations, const QList<QStringList>& returns, int caseTurnaroundSeconds,
		QWidget* parent = nullptr);

	/// The index of the chosen station in the stations of the constructor, or -1 when there is none.
	int stationIndex() const;
	/// The index of the chosen return train in the returns of the chosen station, or -1 when there is none.
	int returnIndex() const;
	/// The turnaround in seconds, or -1 for that of the case.
	int turnaroundSeconds() const;

	/// The stations where the train can turn.
	QComboBox* stationCombo() const { return m_stationCombo; }
	/// The return trains of the chosen station.
	QComboBox* returnCombo() const { return m_returnCombo; }
	/// Checked to take the turnaround of the case.
	QCheckBox* defaultTurnaroundCheck() const { return m_defaultTurnaround; }
	/// The turnaround in seconds; enabled while defaultTurnaroundCheck is not checked.
	QSpinBox* turnaroundSpin() const { return m_turnaroundSpin; }
	/// The OK and Cancel buttons.
	QDialogButtonBox* buttons() const { return m_buttons; }

private:
	/// Lists the return trains of the chosen station.
	void updateReturns();

	QList<QStringList> m_returns;			  ///< The names of the return trains of each station.
	QComboBox* m_stationCombo = nullptr;	  ///< See stationCombo.
	QComboBox* m_returnCombo = nullptr;		  ///< See returnCombo.
	QCheckBox* m_defaultTurnaround = nullptr; ///< See defaultTurnaroundCheck.
	QSpinBox* m_turnaroundSpin = nullptr;	  ///< See turnaroundSpin.
	QDialogButtonBox* m_buttons = nullptr;	  ///< See buttons.
};

#endif // SHORTTURNDIALOG_H
