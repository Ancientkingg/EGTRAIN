#pragma once

#include "editors/CountText.h"
#include "editors/SceneDocument.h"
#include "scene/SceneDiagnostic.h"
#include "widgets/CompactDoubleSpinBox.h"
#include "widgets/DisplayPath.h"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QDoubleSpinBox>
#include <QListWidget>
#include <QObject>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

/// Whether the field or a widget inside it has the focus. A number field of a panel takes the text that is typed in it
/// only then, so that committing the pending editors keeps a value that the user did not edit.
inline bool hasEditorFocus(const QWidget* editor) {
	const QWidget* focus = QApplication::focusWidget();
	return editor && (editor->hasFocus() || (focus && editor->isAncestorOf(focus)));
}

/// The value that a number field shows for a stored value. A stored value outside the range is shown at the nearest
/// limit, and committing it from an untouched field is not an edit.
inline double shownValue(const QDoubleSpinBox* edit, double stored) {
	return std::clamp(stored, edit->minimum(), edit->maximum());
}

/// The value that a whole number field shows for a stored value, as shownValue() for a number field with decimals.
inline int shownValue(const QSpinBox* edit, int stored) {
	return std::clamp(stored, edit->minimum(), edit->maximum());
}

/// Shows a stored value in a number field of a settings panel without reporting it as an edit, and enables the field while
/// `enabled`. A value outside the range of the field shows at the nearest limit.
template <typename Field, typename Value>
void showSetting(Field* field, Value value, bool enabled) {
	const QSignalBlocker blocker(field);
	field->setValue(value);
	field->setEnabled(enabled);
}

/// The line above the fields of a settings panel that names the values that the command line replaces in every run of the
/// session, such as "This session uses -b 30 and -c 7 from the command line instead of the values of the case, for every run
/// and every case it opens.", for the options in `overrides` that have a value; empty when none has.
inline QString commandLineOverrideText(std::initializer_list<std::pair<const char*, std::optional<double>>> overrides) {
	QStringList options;
	for (const auto& [option, value] : overrides) {
		if (value)
			options << QStringLiteral("%1 %2").arg(QLatin1String(option)).arg(*value, 0, 'g', 12);
	}
	if (options.isEmpty())
		return {};
	const QString last = options.takeLast();
	const QString listed = options.isEmpty() ? last : options.join(QStringLiteral(", ")) + QStringLiteral(" and ") + last;
	return QStringLiteral("This session uses %1 from the command line instead of the values of the case, for every run and "
						  "every case it opens.")
		.arg(listed);
}

/// A field of a number of 0 or more, such as a time in seconds, that keeps every digit of a stored value. Its value
/// changes when editing finishes, not for each key.
inline CompactDoubleSpinBox* exactNumberEdit(const char* objectName, QWidget* parent) {
	auto* edit = new CompactDoubleSpinBox(parent);
	edit->setObjectName(objectName);
	edit->setRange(0.0, std::numeric_limits<double>::max());
	edit->setDecimals(std::numeric_limits<double>::max_digits10);
	edit->setKeyboardTracking(false);
	return edit;
}

/// A field of a number from `minimum` to `maximum`, as exactNumberEdit(), with the step of its arrows and its tooltip.
inline CompactDoubleSpinBox* rangedNumberEdit(
	const char* objectName, double minimum, double maximum, double step, const QString& toolTip, QWidget* parent) {
	CompactDoubleSpinBox* edit = exactNumberEdit(objectName, parent);
	edit->setRange(minimum, maximum);
	edit->setSingleStep(step);
	edit->setToolTip(toolTip);
	return edit;
}

/// A field of a whole number from `minimum` to `maximum`, with its tooltip. Its value changes when editing finishes, not for
/// each key.
inline QSpinBox* wholeNumberEdit(const char* objectName, int minimum, int maximum, const QString& toolTip, QWidget* parent) {
	auto* edit = new QSpinBox(parent);
	edit->setObjectName(objectName);
	edit->setRange(minimum, maximum);
	edit->setKeyboardTracking(false);
	edit->setToolTip(toolTip);
	return edit;
}

/// Calls `edited` in the context of `receiver` each time the value of a whole number field or a number field changes: when
/// editing finishes, and for each step of its arrows.
template <typename Function>
void connectValueChanged(QAbstractSpinBox* field, QObject* receiver, Function edited) {
	if (auto* whole = qobject_cast<QSpinBox*>(field))
		QObject::connect(whole, QOverload<int>::of(&QSpinBox::valueChanged), receiver, [edited](int) { edited(); });
	else if (auto* number = qobject_cast<QDoubleSpinBox*>(field))
		QObject::connect(number, QOverload<double>::of(&QDoubleSpinBox::valueChanged), receiver, [edited](double) { edited(); });
}

/// Fills a list with a check box for each entry, an id with the text that the list shows for it, and checks the entries of
/// the ids in `checked`. An id in `checked` that no entry has comes after them, so that it can be unchecked. An entry whose
/// text is not its id has the id as its tooltip. The list reports no edit.
inline void showIdChecks(QListWidget* list, std::vector<std::pair<std::string, QString>> entries, const std::vector<std::string>& checked) {
	const QSignalBlocker blocker(list);
	list->clear();
	for (const std::string& id : checked) {
		if (std::none_of(entries.begin(), entries.end(), [&id](const auto& entry) { return entry.first == id; }))
			entries.emplace_back(id, QString::fromStdString(id));
	}
	for (const auto& [id, text] : entries) {
		const QString idText = QString::fromStdString(id);
		auto* item = new QListWidgetItem(text, list);
		item->setData(Qt::UserRole, idText);
		if (text != idText)
			item->setToolTip(idText);
		item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
		item->setCheckState(std::find(checked.begin(), checked.end(), id) != checked.end() ? Qt::Checked : Qt::Unchecked);
	}
}

/// The ids of the checked entries of a list that showIdChecks() filled, in the order of the list.
inline std::vector<std::string> checkedIds(const QListWidget* list) {
	std::vector<std::string> ids;
	for (int row = 0; row < list->count(); ++row) {
		if (list->item(row)->checkState() == Qt::Checked)
			ids.push_back(list->item(row)->data(Qt::UserRole).toString().toStdString());
	}
	return ids;
}

/// Whether two lists hold the same ids. Their order and repeats do not count, so that a list in another order than the panel
/// shows is not an edit.
inline bool sameIds(std::vector<std::string> left, std::vector<std::string> right) {
	for (std::vector<std::string>* ids : {&left, &right}) {
		std::sort(ids->begin(), ids->end());
		ids->erase(std::unique(ids->begin(), ids->end()), ids->end());
	}
	return left == right;
}

/// The first error among the diagnostics, else the first diagnostic, else null.
inline const SceneDiagnostic* firstDiagnostic(const std::vector<SceneDiagnostic>& diagnostics) {
	const auto error = std::find_if(diagnostics.begin(), diagnostics.end(),
		[](const SceneDiagnostic& diagnostic) { return diagnostic.severity == SceneSeverity::Error; });
	if (error != diagnostics.end())
		return &*error;
	return diagnostics.empty() ? nullptr : &diagnostics.front();
}

/// The message and the fix of firstDiagnostic, for a dialog; empty without a diagnostic.
inline QString firstDiagnosticDialogText(const std::vector<SceneDiagnostic>& diagnostics) {
	const SceneDiagnostic* diagnostic = firstDiagnostic(diagnostics);
	return diagnostic ? QString::fromStdString(toDialogText(*diagnostic)) : QString();
}

/// The text for a box about `diagnostics`: the dialog text of each of the first errors, or of the first diagnostics when
/// none is an error, with the file it is about when the message does not name it and the path in that file, then the
/// count of the rest. Empty without a diagnostic.
inline QString diagnosticsDialogText(const std::vector<SceneDiagnostic>& diagnostics) {
	const std::size_t kShown = 3;
	std::vector<const SceneDiagnostic*> listed;
	for (const SceneDiagnostic& d : diagnostics) {
		if (d.severity == SceneSeverity::Error)
			listed.push_back(&d);
	}
	const bool errors = !listed.empty();
	if (!errors) {
		for (const SceneDiagnostic& d : diagnostics)
			listed.push_back(&d);
	}
	QStringList parts;
	for (std::size_t index = 0; index < std::min(listed.size(), kShown); ++index) {
		const SceneDiagnostic& d = *listed[index];
		QString part = QString::fromStdString(toDialogText(d));
		if (!d.file.empty() && d.message.find(d.file) == std::string::npos)
			part += "\nFile: " + display_path::format(QString::fromStdString(d.file));
		if (!d.path.empty())
			part += "\nPath: " + QString::fromStdString(d.path);
		parts << part;
	}
	if (listed.size() > kShown) {
		const long long rest = static_cast<long long>(listed.size() - kShown);
		parts << (errors ? countText(rest, "more error", "more errors") : countText(rest, "more message", "more messages"));
	}
	return parts.join("\n\n");
}

/// What a generated service is called in lists: its operating code, or the service id when it has none, its route and
/// its scheduled entry in seconds from the base time, such as "1723 (route r1, +600 s)". `occurrence` counts from 1.
inline QString generatedServiceLabel(const SceneService& service, int occurrence) {
	const std::string code = sceneServiceOccurrenceOperatingCode(service, occurrence);
	const double entry = sceneServiceScheduledEntry(service, occurrence);
	const QString entryText = std::isfinite(entry)
		? QString("+%1 s").arg(QString::number(entry, 'g', 12))
		: QStringLiteral("no entry time");
	return QString("%1 (route %2, %3)")
		.arg(QString::fromStdString(code.empty() ? service.id : code), QString::fromStdString(service.route), entryText);
}

/// What a timetable variant is called in lists: its name, or its id when it has none.
inline QString timetableVariantLabel(const SceneTimetableVariant& variant) {
	return QString::fromStdString(variant.name.empty() ? variant.id : variant.name);
}

/// Occurrences as a field of a connection shows them, such as "1, 3".
inline QString occurrencesText(const std::vector<int>& occurrences) {
	QStringList parts;
	for (const int occurrence : occurrences)
		parts << QString::number(occurrence);
	return parts.join(QStringLiteral(", "));
}

/// The occurrences of the text of such a field, or nothing when a part is not a whole number. An empty text gives none.
inline std::optional<std::vector<int>> parseOccurrences(const QString& text) {
	std::vector<int> occurrences;
	for (const QString& part : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
		bool ok = false;
		const int occurrence = part.trimmed().toInt(&ok);
		if (!ok)
			return std::nullopt;
		occurrences.push_back(occurrence);
	}
	return occurrences;
}
