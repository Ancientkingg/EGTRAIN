#pragma once

#include <QDoubleSpinBox>
#include <QEvent>
#include <QFocusEvent>
#include <QHelpEvent>
#include <QLineEdit>
#include <QLocale>
#include <QToolTip>
#include <cmath>
#include <limits>

#include "widgets/FocusWheel.h"

/// Compact when browsing, full precision when editing. Merely visiting a field
/// must not commit its rounded display representation to the canonical model. The wheel changes the value
/// only while the field has keyboard focus. The compact text has six significant digits, except that a value from
/// 1e6 up to 1e15 shows all its integer digits without exponent. While the field is not focused, the tooltip shows
/// the value with its fewest exact digits, after the tooltip of the field, when the compact text is not it. A special value
/// text shows in place of the minimum, with or without the focus. An accessibility client steps the value by the single step, as
/// the arrow keys do.
class CompactDoubleSpinBox : public QDoubleSpinBox {
public:
	/// A spin box whose wheel is guarded by FocusWheel, which also gives it the stepSize property.
	explicit CompactDoubleSpinBox(QWidget* parent = nullptr)
		: QDoubleSpinBox(parent) {
		FocusWheel::guard(this);
	}

	/// Sets the single step, by which the arrows, the arrow keys and the wheel change the value, and the stepSize property
	/// that FocusWheel::guard gives the field, so that an accessibility client steps by it as well. It hides
	/// QDoubleSpinBox::setSingleStep, which does not change the property.
	void setSingleStep(double step) {
		QDoubleSpinBox::setSingleStep(step);
		setProperty("stepSize", singleStep());
	}

	/// The full text, the fewest digits that read back as the value, while the field has focus, else the compact text.
	QString textFromValue(double value) const override {
		return hasFocus() ? fullText(value) : compactText(value);
	}

	/// The current value while the text is the unedited compact or full text of it, so that visiting the field does not
	/// round the value; otherwise the value that the text reads as.
	double valueFromText(const QString& text) const override {
		if (!lineEdit()->isModified()
			&& (isCurrentText(text, compactText(value())) || isCurrentText(text, fullText(value()))))
			return value();
		return QDoubleSpinBox::valueFromText(text);
	}

	/// The compact text of a value, as the field shows it while it does not have the focus.
	static QString compactText(double value) {
		const double magnitude = std::fabs(value);
		// Six significant digits round 999999.5 and up to 1e+06, so the plain form starts there.
		if (magnitude >= 999999.5 && magnitude < 1e15)
			return QString::number(value, 'f', 0);
		return QString::number(value, 'g', 6);
	}

	/// The value with the fewest digits that read back as the same number, such as "8.333333333". From 1e-4 up to 1e15 it
	/// has no exponent, and other non-zero numbers have one, such as "1e-07".
	static QString fullText(double value) {
		const double magnitude = std::fabs(value);
		const bool plain = magnitude >= 1e-4 && magnitude < 1e15;
		return QString::number(value, plain ? 'f' : 'g', QLocale::FloatingPointShortest);
	}

protected:
	/// While the field is not focused and shows a text other than the shortest exact text of the value, shows that text
	/// after the tooltip of the field.
	bool event(QEvent* event) override {
		if (event->type() == QEvent::ToolTip && !hasFocus() && !showsSpecialValue()) {
			const QString shown = shortestValueText();
			if (shown != text()) {
				const QString base = toolTip();
				QToolTip::showText(static_cast<QHelpEvent*>(event)->globalPos(),
					base.isEmpty() ? shown : base + QLatin1Char('\n') + shown, this);
				return true;
			}
		}
		return QDoubleSpinBox::event(event);
	}

	/// Replaces an unedited compact text with the full text.
	void focusInEvent(QFocusEvent* focusEvent) override {
		if (!lineEdit()->isModified() && isCurrentText(lineEdit()->text(), compactText(value())))
			lineEdit()->setText(prefix() + fullText(value()) + suffix());
		QDoubleSpinBox::focusInEvent(focusEvent);
	}

	/// Shows the compact text again.
	void focusOutEvent(QFocusEvent* focusEvent) override {
		QDoubleSpinBox::focusOutEvent(focusEvent);
		if (!showsSpecialValue())
			lineEdit()->setText(prefix() + textFromValue(value()) + suffix());
	}

private:
	// Whether the special value text stands in place of the value.
	bool showsSpecialValue() const { return !specialValueText().isEmpty() && value() == minimum(); }

	// The full text with the prefix and the suffix of the field.
	QString shortestValueText() const { return prefix() + fullText(value()) + suffix(); }

	bool isCurrentText(const QString& text, const QString& number) const {
		return text == number || text == prefix() + number + suffix();
	}
};
