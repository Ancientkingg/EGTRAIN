#include "diagrams/DiagramWindow.h"
#include "diagrams/BlockSectionOverlay.h"
#include "diagrams/ResultFrame.h"
#include "diagrams/TrainColors.h"
#include "diagrams/TrainKeyList.h"
#include "util/TimeFormat.h"
#include "widgets/DialogLayout.h"
#include "widgets/PlainToolTip.h"

#include <QApplication>
#include <QClipboard>
#include <QGraphicsLayout>
#include <QGraphicsObject>
#include <QGraphicsScene>
#include <QGraphicsTextItem>
#include <QTextDocument>
#include <QFontMetricsF>
#include <QWheelEvent>
#include <QNativeGestureEvent>
#include <QGestureEvent>
#include <QKeyEvent>
#include <QPinchGesture>
#include <QShortcut>
#include <QStatusBar>
#include <QToolButton>
#include <QtCharts/QScatterSeries>
#include <QtCharts/QAreaSeries>
#include <algorithm>
#include <QColor>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QTreeWidget>
#include <QScreen>
#include <QVariant>
#include <QVBoxLayout>
#include <QtCharts/QAbstractSeries>
#include <QtCharts/QCategoryAxis>
#include <QtCharts/QLegend>
#include <QtCharts/QValueAxis>
#include <QtCharts/QXYSeries>

#include <cmath>
#include <limits>
namespace {

// A colour of something that is not the pinned train: mixed with the background as an alpha of 60 would show it, and
// opaque, because a chart draws a solid line in short pieces, and on a dense line their overlaps would add a
// transparent colour up to nearly the full colour.
QColor mutedColour(const QColor& color, const QColor& background) {
	const auto mix = [](int line, int back) { return (line * 60 + back * 195 + 127) / 255; };
	return QColor(mix(color.red(), background.red()), mix(color.green(), background.green()), mix(color.blue(), background.blue()));
}

// Pen for lines that are not the pinned train.
QPen mutedPen(const QPen& base, const QColor& background) {
	QPen pen = base;
	pen.setColor(mutedColour(base.color(), background));
	return pen;
}

// Clip a stroke to the visible plot before hit-testing. The returned fractions
// still refer to its original endpoints, so inspection keeps the sample index.
bool clippedSegment(const QRectF& plot, const QPointF& a, const QPointF& b,
	double& first, double& last) {
	first = 0;
	last = 1;
	const QPointF d = b - a;
	const auto edge = [&](double p, double q) {
		if (p == 0) return q >= 0;
		const double t = q / p;
		if (p < 0) first = std::max(first, t);
		else last = std::min(last, t);
		return first <= last;
	};
	return edge(-d.x(), a.x() - plot.left()) && edge(d.x(), plot.right() - a.x())
		&& edge(-d.y(), a.y() - plot.top()) && edge(d.y(), plot.bottom() - a.y());
}

// Emphasised pen for the pinned train.
QPen emphasisedPen(const QPen& base) {
	QPen pen = base;
	QColor color = pen.color();
	color.setAlpha(255);
	pen.setColor(color);
	pen.setWidthF(base.widthF() + 1.5);
	return pen;
}

// Planned series are drawn dashed and have their own Key entry; both rules use this one test: SeriesMeta::planned of the
// series. The name does not count, because it holds the id of a train, which the user chose.
bool isPlannedSeries(const QAbstractSeries* series) {
	return seriesMeta(series).planned;
}

// The planned points of a series are open circles, as wide as this, in the colour of its pen on white.
constexpr double kPlannedMarkerSize = 7;

// The open circle that a planned series draws at its points: a ring of 1.4 px in the colour of `pen` around `fill`, both
// with the alpha of the pen. At two pixels per pixel, for a screen of two.
QImage plannedMarker(const QPen& pen, const QColor& fill = Qt::white) {
	constexpr qreal ratio = 2;
	QImage image(QSize(qRound(kPlannedMarkerSize * ratio), qRound(kPlannedMarkerSize * ratio)), QImage::Format_ARGB32_Premultiplied);
	image.setDevicePixelRatio(ratio);
	image.fill(Qt::transparent);
	QPainter painter(&image);
	painter.setRenderHint(QPainter::Antialiasing);
	QColor inside = fill;
	inside.setAlpha(pen.color().alpha());
	painter.setPen(QPen(pen.color(), 1.4));
	painter.setBrush(inside);
	painter.drawEllipse(QRectF(0.7, 0.7, kPlannedMarkerSize - 1.4, kPlannedMarkerSize - 1.4));
	return image;
}

// Inside a box a click selects a line rather than the box only within this many pixels of the line: the half width of an
// emphasised line of 3.5 px and room for the pointer. Further from the line the click is on the box.
constexpr double kLineOverBox = 4;

// The outline of a selected blocking time.
const QColor kSelectionOutline(36, 49, 58);

// The nearest sample found so far of one kind of hit. A candidate replaces it only when strictly closer, so of samples as
// near as each other the first stays.
struct NearestSample {
	explicit NearestSample(double start) : distance(start) {}

	double distance;
	QXYSeries* series = nullptr;
	QPointF sample;
	int index = -1;

	void offer(double candidateDistance, QXYSeries* candidateSeries, const QPointF& candidateSample, int candidateIndex) {
		if (candidateDistance < distance) {
			distance = candidateDistance;
			series = candidateSeries;
			sample = candidateSample;
			index = candidateIndex;
		}
	}
};

// Puts the ticks of a numeric axis on round values (roundTickPlan), labelled with as many decimals as the step has.
void roundTicks(QValueAxis* axis) {
	const auto plan = roundTickPlan(axis->min(), axis->max());
	if (!plan) return;
	axis->setTickType(QValueAxis::TicksDynamic);
	axis->setTickInterval(plan->interval);
	axis->setTickAnchor(plan->anchor);
	axis->setLabelFormat(QStringLiteral("%.%1f").arg(plan->decimals));
}

// Widens the range of a numeric axis to round ticks past its ends (widenedTickRange).
void widenToRoundTicks(QValueAxis* axis) {
	if (const auto range = widenedTickRange(axis->min(), axis->max())) axis->setRange(range->first, range->second);
}

// A dark outline of what was selected inside, as the chart maps it at the moment and cut at the edges of the plot: around the
// box of a blocking time, 1.5 px outside it, and along the edge of a shape with more corners, such as a part of a safety margin.
// The property "outline" gives the rectangle around the box or the shape, for the tests.
class SelectionOutline : public QGraphicsObject {
	Q_OBJECT
	Q_PROPERTY(QRectF outline READ outlineRect)
public:
	SelectionOutline(QChart* chart, QXYSeries* series)
		: QGraphicsObject(chart), m_chart(chart), m_series(series) {
		QObject::setParent(chart);
		setObjectName("diagramSelectionOutline");
		setAcceptedMouseButtons(Qt::NoButton);
		setZValue(90); // over the series, under the section strip
		connect(chart, &QChart::plotAreaChanged, this, [this] {
			prepareGeometryChange();
			update();
		});
		for (QAbstractAxis* axis : chart->axes())
			if (auto* value = qobject_cast<QValueAxis*>(axis)) connect(value, &QValueAxis::rangeChanged, this, [this] { update(); });
	}
	QRectF boundingRect() const override { return m_chart->plotArea(); }
	void paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) override {
		if (!m_series) return;
		painter->save();
		painter->setClipRect(m_chart->plotArea());
		painter->setRenderHint(QPainter::Antialiasing);
		painter->setPen(QPen(kSelectionOutline, 2));
		painter->setBrush(Qt::NoBrush);
		// The outline of a box has four corners and ends on the first.
		if (m_series->count() > 5)
			painter->drawPolygon(corners());
		else
			painter->drawRoundedRect(outlineRect(), 1, 1);
		painter->restore();
	}

private:
	QPolygonF corners() const {
		QPolygonF mapped;
		for (const QPointF& point : m_series->points()) mapped << m_chart->mapToPosition(point, m_series);
		return mapped;
	}
	QRectF outlineRect() const { return m_series ? corners().boundingRect().adjusted(-1.5, -1.5, 1.5, 1.5) : QRectF(); }

	QChart* m_chart;
	QPointer<QXYSeries> m_series;
};

// The line that a chart without series shows in the middle of its plot, such as "No arrival delays at stations of route8". Its text
// is in the dynamic property "text", for the tests.
class EmptyChartNote : public QGraphicsObject {
public:
	EmptyChartNote(QChart* chart, const QString& text, const QFont& font, const QColor& colour)
		: QGraphicsObject(chart), m_chart(chart), m_text(text), m_font(font), m_colour(colour) {
		QObject::setParent(chart);
		setObjectName("diagramEmptyNote");
		setProperty("text", text);
		setAcceptedMouseButtons(Qt::NoButton);
		setZValue(100);
		connect(chart, &QChart::plotAreaChanged, this, [this] {
			prepareGeometryChange();
			update();
		});
	}
	QRectF boundingRect() const override { return m_chart->plotArea(); }
	void paint(QPainter* painter, const QStyleOptionGraphicsItem*, QWidget*) override {
		painter->save();
		painter->setFont(m_font);
		painter->setPen(m_colour);
		painter->drawText(m_chart->plotArea(), Qt::AlignCenter, m_text);
		painter->restore();
	}

private:
	QChart* m_chart;
	QString m_text;
	QFont m_font;
	QColor m_colour;
};

// The order of the kinds in the Key; a kind that is not listed comes after these, in the order of the series.
const QStringList kKeyOrder{QStringLiteral("Blocking time"), QStringLiteral("Critical block"), QStringLiteral("Conflict"),
	QStringLiteral("Planned"), QStringLiteral("Simulated"), QStringLiteral("Stop"), QStringLiteral("Dwell"),
	QStringLiteral("Separation"), QStringLiteral("Safety margin"), QStringLiteral("Braking part"), QStringLiteral("Speed-dependent part"),
	QStringLiteral("Control delay part"), QStringLiteral("Communication delay part"), QStringLiteral("Position error part"),
	QStringLiteral("Constant part"), QStringLiteral("Station section"), QStringLiteral("Switch section")};

// Removes `axis` from `chart` with what it drew. QChart hides the items of a removed axis only when it deletes them, on
// the next turn of the event loop, and until then they follow the visibility of the axis. So the axis hides first, and
// its old items stop following it: a picture taken before that turn shows one axis on that side, and showing the axis
// again in a chart shows only its new items.
void removeAxisNow(QChart* chart, QAbstractAxis* axis) {
	axis->hide();
	chart->removeAxis(axis);
	QObject::disconnect(axis, &QAbstractAxis::visibleChanged, nullptr, nullptr);
}

// A category axis keeps one category for each text and drops a later one with the same text, so the k-th repeat of a
// text gets k zero-width spaces, which draw nothing.
QStringList uniqueCategoryTexts(const QStringList& texts) {
	QHash<QString, int> seen;
	QStringList unique;
	for (const QString& text : texts) {
		const int repeat = seen[text]++;
		unique << text + QString(repeat, QChar(0x200B));
	}
	return unique;
}

// A category axis that takes the place of `numeric` along its edge, with its range, direction and look, and with the
// series of `numeric` attached in its place. `numeric` leaves the chart and becomes a child of `owner`, which keeps it
// for the way back; its full bounds go to the new axis.
QCategoryAxis* replaceWithCategoryAxis(QChart* chart, QValueAxis* numeric, const QString& title, QObject* owner,
	QHash<QAbstractAxis*, QPair<double, double>>& fullBounds, const QBrush& textBrush) {
	auto* category = new QCategoryAxis(chart);
	category->setLabelsPosition(QCategoryAxis::AxisLabelsPositionOnValue);
	category->setStartValue(numeric->min() - 1);
	category->setReverse(numeric->isReverse());
	category->setMin(numeric->min());
	category->setMax(numeric->max());
	category->setTitleText(title);
	category->setGridLinePen(numeric->gridLinePen());
	category->setGridLineVisible(numeric->isGridLineVisible());
	category->setMinorGridLineVisible(numeric->isMinorGridLineVisible());
	category->setLinePen(numeric->linePen());
	category->setLabelsFont(numeric->labelsFont());
	category->setTitleFont(numeric->titleFont());
	category->setLabelsBrush(textBrush);
	category->setTitleBrush(textBrush);
	QList<QAbstractSeries*> attached;
	for (auto* series : chart->series())
		if (series->attachedAxes().contains(numeric)) attached.append(series);
	const auto alignment = numeric->alignment();
	const auto bounds = fullBounds.take(numeric);
	removeAxisNow(chart, numeric);
	numeric->setParent(owner); // keep the original numeric ticks and grid for the roundtrip
	chart->addAxis(category, alignment);
	fullBounds.insert(category, bounds);
	for (QAbstractSeries* series : attached) series->attachAxis(category);
	return category;
}

// Puts `numeric` back in the place of the category axis `category`, with the range and direction the category axis has
// then, and deletes the category axis.
void restoreNumericAxis(QChart* chart, QCategoryAxis* category, QValueAxis* numeric,
	QHash<QAbstractAxis*, QPair<double, double>>& fullBounds) {
	const auto alignment = category->alignment();
	const auto bounds = fullBounds.take(category);
	numeric->setRange(category->min(), category->max());
	numeric->setReverse(category->isReverse());
	QList<QAbstractSeries*> attached;
	for (auto* series : chart->series())
		if (series->attachedAxes().contains(category)) attached.append(series);
	removeAxisNow(chart, category);
	category->deleteLater();
	numeric->show();
	chart->addAxis(numeric, alignment);
	for (auto* series : attached) series->attachAxis(numeric);
	fullBounds.insert(numeric, bounds);
}

} // namespace

DiagramWindow::DiagramWindow(const QString& title, QWidget* parent)
	: QDialog(parent) {
	setModal(false);
	setProperty("dialogPresentation", true);
	setWindowTitle(title);
	const QRect available = screen() ? screen()->availableGeometry() : QRect(0, 0, 1280, 800);
	setMaximumSize(available.width() * 9 / 10, available.height() * 4 / 5);
	resize(qMin(1200, maximumWidth()), qMin(720, maximumHeight()));

	m_view = new QChartView(this);
	// The hatches are textures at twice the pixels, which a screen of one pixel per pixel scales down smoothly.
	m_view->setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
	m_view->setMouseTracking(true);
	m_view->viewport()->setMouseTracking(true);
	m_view->viewport()->installEventFilter(this);
	m_view->viewport()->grabGesture(Qt::PinchGesture);
	m_view->setFocusPolicy(Qt::StrongFocus);
	m_tooltip = new QLabel(this);
	m_tooltip->setObjectName("diagramTooltip");
	m_tooltip->setTextFormat(Qt::PlainText);
	m_tooltip->setForegroundRole(QPalette::ToolTipText);
	m_tooltip->setBackgroundRole(QPalette::ToolTipBase);
	m_tooltip->setAutoFillBackground(true);
	m_tooltip->setMargin(6);
	m_tooltip->setFrameShape(QFrame::StyledPanel);
	m_tooltip->setAttribute(Qt::WA_TransparentForMouseEvents);
	m_tooltip->hide();
	installEventFilter(this);
	m_view->setFrameShape(QFrame::NoFrame);
	const auto zoomAtCentre = [this](double factor) { navigate(factor, m_view->chart()->plotArea().center()); };
	// The shortcuts belong to the chart view, so they only take keys while the chart has focus.
	for (const auto key : {Qt::Key_Plus, Qt::Key_Equal, Qt::Key_Minus, Qt::Key_0, Qt::Key_Home,
			 Qt::Key_Left, Qt::Key_Right, Qt::Key_Up, Qt::Key_Down}) {
		auto* shortcut = new QShortcut(QKeySequence(key), m_view);
		shortcut->setContext(Qt::WidgetWithChildrenShortcut);
		connect(shortcut, &QShortcut::activated, this, [this, key, zoomAtCentre] {
			if (key == Qt::Key_0 || key == Qt::Key_Home) {
				resetZoom();
				return;
			}
			QPointF pan;
			if (key == Qt::Key_Left) pan.setX(40);
			if (key == Qt::Key_Right) pan.setX(-40);
			if (key == Qt::Key_Up) pan.setY(40);
			if (key == Qt::Key_Down) pan.setY(-40);
			if (pan.isNull())
				zoomAtCentre(key == Qt::Key_Minus ? 1 / 1.2 : 1.2);
			else
				navigate(1, m_view->chart()->plotArea().center(), pan);
		});
	}
	// Copy takes the figure while the chart has the focus; a text field with the focus keeps Copy for its text.
	auto* copy = new QShortcut(QKeySequence::Copy, m_view);
	copy->setContext(Qt::WidgetWithChildrenShortcut);
	connect(copy, &QShortcut::activated, this, &DiagramWindow::copyFigure);
	// Drag a rectangle to zoom; filter state is unaffected by zoom or pan.
	m_view->setRubberBand(QChartView::RectangleRubberBand);

	m_frame = new ResultFrame(m_view, "diagram", this);
	m_contextLabel = m_frame->contextLabel();
	// The header buttons, each with its name and key as tooltip.
	QToolButton* zoomOut = m_frame->addHeaderButton("diagramZoomOut", "Zoom Out", ":/icons/zoom-out.svg", "Zoom out (-)");
	connect(zoomOut, &QToolButton::clicked, this, [zoomAtCentre] { zoomAtCentre(1 / 1.2); });
	QToolButton* zoomIn = m_frame->addHeaderButton("diagramZoomIn", "Zoom In", ":/icons/zoom-in.svg", "Zoom in (+)");
	connect(zoomIn, &QToolButton::clicked, this, [zoomAtCentre] { zoomAtCentre(1.2); });
	QToolButton* fit = m_frame->addHeaderButton("diagramFit", "Fit", ":/icons/fit.svg", "Fit (0)");
	connect(fit, &QToolButton::clicked, this, &DiagramWindow::resetZoom);

	// A warning, such as a curve cut off at 0 kN, has the look of a warning of the table windows, inside the margins of
	// the main area.
	m_warningArea = new QWidget(this);
	m_warningArea->setObjectName("diagramWarningArea");
	auto* warningLayout = new QVBoxLayout(m_warningArea);
	warningLayout->setContentsMargins(16, 8, 12, 0);
	m_warningLabel = new QLabel(m_warningArea);
	m_warningLabel->setObjectName("diagramWarning");
	m_warningLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft);
	warningLayout->addWidget(m_warningLabel);
	DialogLayout::setStatus(m_warningLabel, DialogLayout::Severity::Warning, QString());
	QSizePolicy warningPolicy = m_warningLabel->sizePolicy();
	warningPolicy.setVerticalPolicy(QSizePolicy::Minimum);
	warningPolicy.setHeightForWidth(true);
	m_warningLabel->setSizePolicy(warningPolicy);
	m_warningArea->hide();
	m_frame->addAboveMain(m_warningArea);

	// The panel: the controls of addDisplayControls, the trains, the key, the selected item, the exports and the readout.
	ResultPanel* panel = m_frame->panel();
	m_displayModesBox = new QWidget(this);
	m_displayModesBox->setObjectName("diagramDisplayModes");
	auto* modesLayout = new QVBoxLayout(m_displayModesBox);
	modesLayout->setContentsMargins(0, 0, 0, 0);
	modesLayout->setSpacing(4);
	m_displaySection = panel->addSection("Display", m_displayModesBox);
	panel->setSectionVisible(m_displaySection, false);

	m_trainList = new TrainKeyList(this);
	connect(m_trainList, &TrainKeyList::visibilityChanged, this, &DiagramWindow::applyTrainVisibility);
	m_trainsSection = panel->addSection("Trains", m_trainList, m_trainList->countLabel());

	// Shown while the chart draws a kind of mark.
	m_key = new DiagramKey(this);
	m_keySection = panel->addSection("Key", m_key);
	panel->setSectionVisible(m_keySection, false);

	m_clearPinButton = new QPushButton("Clear", this);
	m_clearPinButton->setObjectName("diagramClearSelection");
	m_clearPinButton->setAccessibleName("Clear selection");
	m_clearPinButton->setToolTip("Clear the selection (Escape)");
	connect(m_clearPinButton, &QPushButton::clicked, this, &DiagramWindow::clearPin);
	auto* selected = new QWidget(this);
	auto* selectedColumn = new QVBoxLayout(selected);
	selectedColumn->setContentsMargins(0, 0, 0, 0);
	selectedColumn->setSpacing(2);
	m_pinTitle = new QLabel(selected);
	m_pinTitle->setObjectName("diagramSelectedTitle");
	m_pinLabel = new QLabel(selected);
	m_pinLabel->setObjectName("diagramPinLabel");
	for (QLabel* label : {m_pinTitle.data(), m_pinLabel.data()}) {
		label->setTextFormat(Qt::PlainText);
		label->setWordWrap(true);
		label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		selectedColumn->addWidget(label);
	}
	QFont titleFont = m_pinTitle->font();
	titleFont.setBold(true);
	m_pinTitle->setFont(titleFont);
	// Shown only while something is selected.
	m_selectedSection = panel->addSection("Selected", selected, m_clearPinButton);
	panel->setSectionVisible(m_selectedSection, false);

	auto* exports = new QWidget(this);
	auto* exportRow = new QHBoxLayout(exports);
	exportRow->setContentsMargins(0, 0, 0, 0);
	exportRow->setSpacing(8);
	auto* pngButton = new QPushButton("PNG...", exports);
	pngButton->setObjectName("diagramExportPng");
	pngButton->setAccessibleName("Export PNG");
	pngButton->setToolTip("Save the chart as an image");
	connect(pngButton, &QPushButton::clicked, this, &DiagramWindow::exportPng);
	m_csvButton = new QPushButton("CSV...", exports);
	m_csvButton->setObjectName("diagramExportCsv");
	m_csvButton->setAccessibleName("Export CSV");
	m_csvButton->setToolTip("Save the visible trains as CSV");
	// Without a CSV export the PNG button keeps its half of the row.
	QSizePolicy csvPolicy = m_csvButton->sizePolicy();
	csvPolicy.setRetainSizeWhenHidden(true);
	m_csvButton->setSizePolicy(csvPolicy);
	m_csvButton->hide();
	connect(m_csvButton, &QPushButton::clicked, this, &DiagramWindow::exportCsv);
	exportRow->addWidget(pngButton, 1);
	exportRow->addWidget(m_csvButton, 1);
	panel->addSection("Export", exports);
	m_readout = panel->readout();

	// No button of the window is a default button, so Enter presses none. The buttons of the panel lie deeper than the
	// direct children of the window, so the search takes every descendant.
	for (QPushButton* button : findChildren<QPushButton*>())
		button->setAutoDefault(false);
	// Tab goes through the header, the chart, then the panel from top to bottom.
	QList<QWidget*> order{zoomOut, zoomIn, fit, m_frame->panelButton(), m_view};
	order << m_trainList->focusChain() << m_clearPinButton << pngButton << m_csvButton;
	for (int i = 1; i < order.size(); ++i)
		QWidget::setTabOrder(order[i - 1], order[i]);
	// The window opens with the chart in focus, so that its keys work at once.
	m_view->setFocus();

	auto* layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->addWidget(m_frame);
}

void DiagramWindow::setPresentation(const QString& heading, const QString& context,
	const QString& warning, const QString& contextToolTip, const QString& warningToolTip) {
	setWindowTitle(heading);
	DialogLayout::setStatus(m_warningLabel, DialogLayout::Severity::Warning, warning);
	m_warningLabel->setToolTip(plainToolTip(warningToolTip));
	m_warningArea->setVisible(!warning.isEmpty());
	m_frame->setContext(context, contextToolTip);
}

void DiagramWindow::setEmptyText(const QString& text) {
	m_emptyText = text;
	refreshEmptyNote();
}

// The note of an empty chart is shown while the chart has no series.
void DiagramWindow::refreshEmptyNote() {
	delete m_emptyNote.data();
	QChart* chart = m_view ? m_view->chart() : nullptr;
	if (!chart || !chart->series().isEmpty() || m_emptyText.isEmpty()) return;
	QColor colour = palette().color(QPalette::WindowText);
	colour.setAlpha(170);
	m_emptyNote = new EmptyChartNote(chart, m_emptyText, font(), colour);
}

void DiagramWindow::setFigureFileName(const QString& fileName) {
	m_figureFileName = fileName;
}

void DiagramWindow::offerPassengerLoadMode(bool loadAvailable, const std::function<void(bool passengerLoad)>& onChanged) {
	auto* paths = new QRadioButton(QStringLiteral("Train paths"), m_displayModesBox);
	paths->setObjectName(QStringLiteral("diagramMode_paths"));
	paths->setToolTip(plainToolTip(QStringLiteral("Colour each line by train or service")));
	paths->setChecked(true);
	auto* load = new QRadioButton(QStringLiteral("Passenger load"), m_displayModesBox);
	load->setObjectName(QStringLiteral("diagramMode_load"));
	load->setEnabled(loadAvailable);
	load->setToolTip(plainToolTip(loadAvailable ? QStringLiteral("Colour each section by on-board passenger occupancy against capacity")
												: QStringLiteral("No passengers were simulated in this run")));
	// The two buttons exclude each other, so the state of Passenger load names the mode.
	if (onChanged) connect(load, &QRadioButton::toggled, this, onChanged);
	addDisplayControls({paths, load});
}

void DiagramWindow::addDisplayControls(const QList<QWidget*>& controls) {
	QWidget* previous = m_view;
	for (QWidget* control : controls) {
		m_displayModesBox->layout()->addWidget(control);
		if (control->focusPolicy() == Qt::NoFocus) continue; // a label
		QWidget::setTabOrder(previous, control);
		previous = control;
	}
	if (!m_trainList->focusChain().isEmpty()) QWidget::setTabOrder(previous, m_trainList->focusChain().first());
	m_frame->panel()->setSectionVisible(m_displaySection, true);
}

void DiagramWindow::setLoadScale(std::optional<DiagramLoadScale> scale) {
	m_loadScale = scale;
	if (m_key) m_key->setLoadScale(m_loadScale);
	applyColourPlan();
	refreshKey();
}

void DiagramWindow::setRollingStockSubject(const QString& unitId) {
	m_rollingStockSubject = unitId;
	refreshTrainsSection();
	refreshSelected();
	refreshKey();
}

// The Trains section is shown while the chart has trains, and never for rolling stock input.
void DiagramWindow::refreshTrainsSection() {
	if (m_trainsSection) m_frame->panel()->setSectionVisible(m_trainsSection, m_rollingStockSubject.isEmpty() && !m_groups.isEmpty());
}

// The kinds of mark that the shown series draw, as the class comment describes them, and those of the section strip.
QVector<DiagramKeyEntry> DiagramWindow::keyEntries() const {
	QVector<DiagramKeyEntry> entries;
	QChart* chart = m_view ? m_view->chart() : nullptr;
	if (!chart) return entries;
	const auto entryNamed = [&entries](const QString& name) {
		return std::find_if(entries.begin(), entries.end(), [&name](const DiagramKeyEntry& entry) { return entry.name == name; });
	};
	const auto series = chart->series();
	if (!m_rollingStockSubject.isEmpty()) {
		for (QAbstractSeries* one : series) {
			const auto* xy = qobject_cast<QXYSeries*>(one);
			if (xy && xy->isVisible() && !one->name().isEmpty() && entryNamed(one->name()) == entries.end())
				entries.push_back({one->name(), DiagramKeyEntry::Shape::Line, m_basePens.value(one, xy->pen()), QBrush()});
		}
		return entries;
	}
	// The fill of a box is the brush of the first shown area series of its kind.
	QHash<QString, QBrush> fills;
	for (QAbstractSeries* one : series)
		if (const auto* area = qobject_cast<QAreaSeries*>(one); area && area->isVisible()) {
			const QString kind = seriesMeta(one).keyKind.value_or(QString());
			if (!kind.isEmpty() && !fills.contains(kind)) fills.insert(kind, m_baseBrushes.value(one, area->brush()));
		}
	const QColor text = palette().color(QPalette::WindowText);
	for (QAbstractSeries* one : series) {
		const auto* xy = qobject_cast<QXYSeries*>(one);
		if (!xy || !xy->isVisible()) continue;
		const SeriesMeta meta = seriesMeta(one);
		QString name = meta.keyKind.value_or(meta.layer);
		if (!meta.keyKind && name.isEmpty()) name = isPlannedSeries(one) ? QStringLiteral("planned") : QStringLiteral("simulated");
		// The points of a planned series are open circles, as the chart draws them, and those of another series dots.
		const bool planned = isPlannedSeries(one);
		const QString marker = xy->pointsVisible() ? meta.keyMarker : QString();
		if (!marker.isEmpty()) {
			const auto known = entryNamed(marker);
			if (known == entries.end())
				entries.push_back({marker, DiagramKeyEntry::Shape::Marker, QPen(text, 1.5), planned ? QBrush(Qt::white) : QBrush(text)});
			else if (!planned)
				known->brush = QBrush(text); // a kind with dots draws as a dot, also when its first series is planned
		}
		if (name.isEmpty()) continue;
		name[0] = name[0].toUpper();
		const QPen pen = m_basePens.value(one, xy->pen());
		DiagramKeyEntry entry;
		entry.name = name;
		if (meta.inspectionFilled) {
			// The keyPen of the outline, when it has one, draws the kind alike for every train.
			entry.shape = DiagramKeyEntry::Shape::Box;
			entry.pen = meta.keyPen.value_or(pen);
			entry.brush = fills.value(name, QBrush(Qt::NoBrush));
		} else {
			// The colour of a line belongs to its train, so the sample takes the text colour unless the series keeps its own.
			entry.shape = meta.keyUpright ? DiagramKeyEntry::Shape::Tick : DiagramKeyEntry::Shape::Line;
			entry.pen = meta.keyPen.value_or(QPen(meta.ownColour ? pen.color() : text, pen.widthF(), pen.style()));
			// A planned line shows its points as open circles, also those that the Key names as a kind of their own.
			entry.marker = xy->pointsVisible() && (marker.isEmpty() || planned);
			if (entry.marker && !planned) entry.brush = QBrush(text);
		}
		const auto known = entryNamed(name);
		if (known == entries.end())
			entries.push_back(entry);
		else if (entry.shape == DiagramKeyEntry::Shape::Box && known->shape != DiagramKeyEntry::Shape::Box)
			*known = entry; // a kind with a box draws as a box, also when its first series is a line of no width
	}
	// Every line is simulated unless another kind of line says otherwise.
	const auto lines = std::count_if(entries.begin(), entries.end(), [](const DiagramKeyEntry& entry) {
		return entry.shape == DiagramKeyEntry::Shape::Line;
	});
	if (lines == 1) {
		const auto simulated = entryNamed(QStringLiteral("Simulated"));
		if (simulated != entries.end() && simulated->shape == DiagramKeyEntry::Shape::Line) entries.erase(simulated);
	}
	if (const auto* overlay = m_sectionOverlay.data()) entries << overlay->keyEntries();
	std::stable_sort(entries.begin(), entries.end(), [](const DiagramKeyEntry& a, const DiagramKeyEntry& b) {
		const auto rank = [](const QString& name) {
			const auto index = kKeyOrder.indexOf(name);
			return index < 0 ? kKeyOrder.size() : index;
		};
		return rank(a.name) < rank(b.name);
	});
	return entries;
}

void DiagramWindow::refreshKey() {
	if (!m_key) return;
	QVector<DiagramKeyEntry> entries = keyEntries();
	const bool any = !entries.isEmpty() || m_loadScale.has_value();
	m_key->setEntries(std::move(entries));
	m_frame->panel()->setSectionVisible(m_keySection, any);
}

void DiagramWindow::setTrainColors(const QHash<QString, QColor>& colors) {
	m_serviceColours = colors;
	applyColourPlan();
}

void DiagramWindow::setTrainServices(const QHash<QString, QString>& services) {
	m_trainServices = services;
	refreshTrainList();
	applyColourPlan();
}

void DiagramWindow::setTrainCopies(const QHash<QString, QString>& copyOf) {
	m_trainCopies = copyOf;
	applyColourPlan();
}

// The colour rule needs the trains that the list shows, so the list keeps its check states and takes the colours of the
// rule in its line samples only.
void DiagramWindow::applyColourPlan() {
	if (m_trainList && m_rollingStockSubject.isEmpty()) {
		QVector<TrainColourInput> trains;
		trains.reserve(m_groups.size());
		for (const SeriesGroup& group : m_groups)
			trains.append({group.trainId, m_trainServices.value(group.trainId), m_trainList->isTrainVisible(group.trainId),
				m_trainCopies.value(group.trainId)});
		m_planColours = trainColourPlan(trains, m_serviceColours, m_pinnedTrainId).colours;
		// The base look of a series takes the colour of its train and keeps its widths, dash patterns and the alpha of an
		// area fill.
		for (const SeriesGroup& group : m_groups) {
			const QColor colour = m_planColours.value(group.trainId);
			for (QAbstractSeries* series : group.members) {
				if (!colour.isValid() || seriesMeta(series).ownColour) continue;
				if (qobject_cast<QXYSeries*>(series) && m_basePens.contains(series)) {
					m_basePens[series].setColor(colour);
				} else if (auto* area = qobject_cast<QAreaSeries*>(series); area && m_baseBrushes.contains(series)) {
					QBrush& brush = m_baseBrushes[series];
					QColor fill = colour;
					fill.setAlpha(brush.color().alpha());
					brush.setColor(fill);
					QPen pen = area->pen();
					pen.setColor(colour);
					area->setPen(pen);
				}
			}
		}
		m_trainList->setColours(m_loadScale ? QHash<QString, QColor>() : m_planColours);
	}
	refreshEmphasis();
}

void DiagramWindow::setChart(QChart* chart) {
	if (m_view && m_view->chart() == chart) return;
	clearTooltip();
	m_loadScale.reset();
	if (m_key) m_key->setLoadScale(std::nullopt);
	m_sectionOverlay = nullptr;	 // the old chart owns and deletes it
	delete m_numericAxis.data(); // detached axis belongs to this window, not the old chart
	m_numericAxis = nullptr;
	delete m_positionNumericAxis.data();
	m_positionNumericAxis = nullptr;
	m_positionAxis = nullptr;
	m_positionScale = PositionScale();
	m_fullBounds.clear();
	m_builderBounds.clear();
	m_clockAxis = nullptr;
	m_stationAxis = nullptr;
	m_stations.clear();
	// A new chart ends the selection; the old chart deletes the outline and the note of an empty chart.
	m_selectionOutline = nullptr;
	m_emptyNote = nullptr;
	m_selectedBox = nullptr;
	m_pinnedTrainId.clear();
	m_selectedLines.clear();
	m_hoveredSections.clear();
	refreshMarkedSections();
	if (m_trainList) m_trainList->setSelectedTrain(QString());
	refreshSelected();
	// The base look of the old series is of no use, and a new series can take the address of an old one.
	m_basePens.clear();
	m_baseBrushes.clear();
	if (m_readout) m_readout->clear();
	if (chart) {
		// The window title and the export name the chart, so the plot has no title of its own.
		chart->setTitle(QString());
		applyChartStyle(chart);
	}
	QChart* previous = m_view->chart();
	if (previous != chart)
		m_view->setChart(chart); // QChartView takes ownership of the new chart
	if (previous && previous != chart)
		delete previous; // setChart releases, rather than deletes, the old chart
	// The train dropdown replaces the built-in legend, which collapses to "..."
	// once many trains are present.
	if (chart && chart->legend())
		chart->legend()->hide();
	rebuildFilterGroups();
	// The trains of the old chart that were hidden stay hidden, and the Key follows.
	applyTrainVisibility();
	if (chart) {
		for (auto* axis : chart->axes())
			if (auto* value = qobject_cast<QValueAxis*>(axis)) {
				// Round ticks for every numeric axis whose ticks the chart builder left as Qt sets them, within the range of the
				// builder where it asks for that range exactly.
				if (qobject_cast<QCategoryAxis*>(axis) || value->tickType() != QValueAxis::TicksFixed) continue;
				m_builderBounds.insert(axis, {value->min(), value->max()});
				if (!axisMeta(value).exactRange) widenToRoundTicks(value);
				roundTicks(value);
				connect(value, &QValueAxis::rangeChanged, value, [value] { roundTicks(value); });
			}
		// Taken once every axis is widened, since an axis that shares a series with a widened one follows its range.
		for (auto* axis : chart->axes())
			if (auto* value = qobject_cast<QValueAxis*>(axis)) m_fullBounds.insert(axis, {value->min(), value->max()});
	}
	applyTimeAxis();
	refreshEmptyNote();
}

void DiagramWindow::setTimeAxisX(bool on, long long startOffsetSeconds) {
	clearTooltip();
	m_timeOrientation = Qt::Horizontal;
	m_timeAxis = on;
	m_startOffset = startOffsetSeconds;
	applyTimeAxis();
}

void DiagramWindow::setTimeAxisY(bool on, long long startOffsetSeconds) {
	clearTooltip();
	m_timeOrientation = Qt::Vertical;
	m_timeAxis = on;
	m_startOffset = startOffsetSeconds;
	applyTimeAxis();
}

void DiagramWindow::setCsvProvider(std::function<std::string(const QStringList&)> provider,
	const QString& suggestedFileName, const QStringList& trainIds) {
	m_csvProvider = std::move(provider);
	const QStringList ids = m_csvProvider ? trainIds : QStringList();
	if (ids != m_csvTrainIds) {
		m_csvTrainIds = ids;
		rebuildFilterGroups();
		applyTrainVisibility();
	}
	m_csvSuggestedName = suggestedFileName;
	if (m_csvButton)
		m_csvButton->setVisible(static_cast<bool>(m_csvProvider));
}

void DiagramWindow::setStationAxis(QCategoryAxis* axis, std::vector<StationTick> stations) {
	QChart* chart = m_view ? m_view->chart() : nullptr;
	if (!axis || !chart) return;
	m_stationAxis = axis;
	m_stations = std::move(stations);
	const auto queue = [this] { queueLayout(m_stationLayoutPending, &DiagramWindow::layoutStationAxis); };
	connect(axis, &QValueAxis::rangeChanged, this, queue);
	connect(chart, &QChart::plotAreaChanged, this, queue);
	layoutStationAxis();
}

// The chart is laid out when it is shown and whenever its plot area changes, and an axis must not change in the middle of
// that, so `layout` runs once the layout is done, and once for a burst of range and plot changes. It clears `pending`.
void DiagramWindow::queueLayout(bool& pending, void (DiagramWindow::*layout)()) {
	if (pending) return;
	pending = true;
	QMetaObject::invokeMethod(this, [this, layout] { (this->*layout)(); }, Qt::QueuedConnection);
}

void DiagramWindow::layoutStationAxis() {
	m_stationLayoutPending = false;
	QChart* chart = m_view ? m_view->chart() : nullptr;
	if (!m_stationAxis || !chart) return;
	QCategoryAxis* axis = m_stationAxis;
	// The axes start inside the margins of the chart and of its layout, which depend on the style.
	qreal contentsLeft = 0, contentsTop = 0, contentsRight = 0, contentsBottom = 0;
	if (chart->layout()) chart->layout()->getContentsMargins(&contentsLeft, &contentsTop, &contentsRight, &contentsBottom);
	const QFontMetricsF metrics(axis->labelsFont());
	const auto textWidth = [&metrics](const QString& text) { return metrics.horizontalAdvance(text); };
	const auto elide = [&metrics](const QString& text, double width) { return metrics.elidedText(text, Qt::ElideRight, width); };
	const auto shown = labelledStations(m_stations, axis->min(), axis->max(), axis->isReverse(), chart->plotArea(),
		contentsLeft + chart->margins().left(), chart->size().width(), textWidth, elide);
	QStringList labels;
	for (const auto& station : shown) labels << station.second.toHtmlEscaped();
	if (labels == axis->categoriesLabels()) return;
	const QStringList old = axis->categoriesLabels();
	for (const QString& label : old) axis->remove(label);
	axis->setStartValue(axis->min() - 1);
	for (const auto& station : shown) axis->append(station.second.toHtmlEscaped(), station.first);
}

// When the pointer is on an axis text that the chart has shortened, the whole axis title; empty otherwise.
QString DiagramWindow::elidedAxisTextAt(const QPointF& chartPosition) const {
	QChart* chart = m_view->chart();
	const QPointF scenePosition = chart->mapToScene(chartPosition);
	for (QGraphicsItem* item : m_view->scene()->items(scenePosition)) {
		const auto* text = qgraphicsitem_cast<QGraphicsTextItem*>(item);
		if (!text || !text->toPlainText().endsWith(QLatin1String("..."))) continue;
		const QString shown = text->toPlainText().chopped(3);
		for (QAbstractAxis* axis : chart->axes()) {
			QTextDocument title;
			title.setHtml(axis->titleText());
			if (title.toPlainText().size() > shown.size() && title.toPlainText().startsWith(shown)) return title.toPlainText();
		}
	}
	return {};
}

void DiagramWindow::setBlockSections(std::vector<BlockSectionExtent> sections, std::vector<BlockSectionMarks> marks) {
	clearTooltip();
	delete m_sectionOverlay.data();
	auto* chart = m_view->chart();
	auto* overlay = new BlockSectionOverlay(chart, std::move(sections), std::move(marks), font(), palette());
	m_sectionOverlay = overlay;
	if (m_positionAxis) overlay->setJumps(m_positionScale.jumps());
	// QChart lays a top legend out above the plot area, so an invisible legend as tall as the strip moves the plot
	// down and leaves the strip its room.
	auto* legend = chart->legend();
	legend->setAlignment(Qt::AlignTop);
	legend->setOpacity(0); // markers return whenever a train is shown again
	legend->setEnabled(false);
	legend->show();
	reserveStripRoom();
	refreshKey();
	// The sections come from the new strip.
	setHoveredSections({});
}

// The invisible top legend takes the height of the strip.
void DiagramWindow::reserveStripRoom() {
	const auto* overlay = m_sectionOverlay.data();
	QChart* chart = m_view ? m_view->chart() : nullptr;
	if (!overlay || !chart) return;
	auto* legend = chart->legend();
	const int height = static_cast<int>(std::ceil(overlay->headerHeight()));
	if (legend->minimumHeight() == height && legend->maximumHeight() == height) return;
	legend->setMinimumHeight(0);
	legend->setMaximumHeight(height);
	legend->setMinimumHeight(height);
}

std::string DiagramWindow::csvContent() const {
	return m_csvProvider ? m_csvProvider(visibleTrainIds()) : std::string();
}

void DiagramWindow::setProvenanceWriter(
	std::function<QString(const QString&, const char*, const std::string&)> writer) {
	m_provenanceWriter = std::move(writer);
}

// Shared look for every diagram: the look of the result charts, and a line weight that survives PNG export.
void DiagramWindow::applyChartStyle(QChart* chart) {
	styleResultChart(chart, palette());

	const auto seriesList = chart->series();
	for (QAbstractSeries* series : seriesList) {
		if (auto* xy = qobject_cast<QXYSeries*>(series)) {
			QPen pen = xy->pen();
			if (isPlannedSeries(series))
				pen.setStyle(Qt::DashLine);
			xy->setPen(pen);
			// A line is at least 2 px wide; the outline of a box keeps its width.
			if (pen.widthF() < 2.0 && !seriesMeta(series).inspectionFilled) {
				pen.setWidthF(2.0);
				xy->setPen(pen);
			}
			// The points of a planned series are open circles in the colour of its pen, which the colour rule and the
			// emphasis change.
			if (isPlannedSeries(series) && xy->pointsVisible()) {
				xy->setMarkerSize(kPlannedMarkerSize);
				xy->setLightMarker(plannedMarker(pen));
				connect(xy, &QXYSeries::penChanged, xy, [xy](const QPen& changed) { xy->setLightMarker(plannedMarker(changed)); });
			}
		}
	}
}

// Keep numeric ranges and orientation when replacing time labels.
void DiagramWindow::applyTimeAxis() {
	QChart* chart = m_view ? m_view->chart() : nullptr;
	if (!chart) return;
	if (m_clockAxis) {
		auto* old = qobject_cast<QCategoryAxis*>(m_clockAxis.data());
		if (!m_numericAxis) return;
		restoreNumericAxis(chart, old, m_numericAxis, m_fullBounds);
		m_numericAxis = nullptr;
		m_clockAxis = nullptr;
	}
	if (auto* overlay = m_sectionOverlay.data()) overlay->watchAxes();
	if (!m_timeAxis) return;
	const auto timeAxes = chart->axes(m_timeOrientation);
	if (timeAxes.isEmpty())
		return;
	auto* seconds = qobject_cast<QValueAxis*>(timeAxes.first());
	if (!seconds)
		return;
	// A clock axis keeps the range the chart builder gave it, since round seconds are no round clock times.
	if (m_builderBounds.contains(seconds)) {
		const auto range = m_builderBounds.value(seconds);
		seconds->setRange(range.first, range.second);
		m_fullBounds.insert(seconds, range);
	}
	const double min = seconds->min();
	const double max = seconds->max();
	const double span = max - min;
	if (!(span > 0.0))
		return;

	auto* clock = replaceWithCategoryAxis(chart, seconds, QStringLiteral("Time (hh:mm)"), this, m_fullBounds,
		palette().brush(QPalette::WindowText));
	m_numericAxis = seconds;
	m_clockAxis = clock;
	const bool vertical = m_timeOrientation == Qt::Vertical;
	// A queued update can come after a chart replacement has deleted the chart and before the axis goes.
	const QPointer<QChart> owner(chart);
	const auto updateLabels = [this, clock, owner, vertical](qreal low, qreal high) {
		for (const QString& label : clock->categoriesLabels()) clock->remove(label);
		const double interval = clockTickInterval(low, high);
		clock->setStartValue(low - interval);
		const QFontMetricsF metrics(clock->labelsFont());
		const QRectF plot = owner ? owner->plotArea() : QRectF();
		const double pixelsPerSecond = (vertical ? plot.height() : plot.width()) / (high - low);
		const auto ticks = clockTicks(low, high, interval, m_startOffset, pixelsPerSecond,
			[&metrics, vertical](const QString& label) { return vertical ? metrics.height() : metrics.horizontalAdvance(label); });
		QStringList texts;
		for (const auto& tick : ticks) texts << tick.second;
		// A day later the clock reads the same again.
		texts = uniqueCategoryTexts(texts);
		for (std::size_t i = 0; i < ticks.size(); ++i) clock->append(texts[static_cast<int>(i)], ticks[i].first);
	};
	connect(clock, &QValueAxis::rangeChanged, this, updateLabels);
	// The plot is laid out when it is shown and whenever it changes size, and an axis must not change in the middle of that.
	connect(chart, &QChart::plotAreaChanged, clock, [clock, updateLabels] { updateLabels(clock->min(), clock->max()); }, Qt::QueuedConnection);
	updateLabels(min, max);
	if (auto* overlay = m_sectionOverlay.data()) overlay->watchAxes();
}

void DiagramWindow::setPositionAxis(PositionScale scale) {
	clearTooltip();
	m_positionScale = std::move(scale);
	applyPositionAxis();
}

// As applyTimeAxis, for the distance along the bottom with the labels of the position scale: the numeric axis leaves the
// chart while the position axis takes its place, and comes back with its range when the scale is empty.
void DiagramWindow::applyPositionAxis() {
	QChart* chart = m_view ? m_view->chart() : nullptr;
	if (!chart) return;
	auto* overlay = m_sectionOverlay.data();
	if (m_positionAxis && m_positionNumericAxis) restoreNumericAxis(chart, m_positionAxis, m_positionNumericAxis, m_fullBounds);
	m_positionAxis = nullptr;
	m_positionNumericAxis = nullptr;
	if (overlay) overlay->setJumps({});
	QValueAxis* distance = nullptr;
	for (QAbstractAxis* axis : chart->axes(Qt::Horizontal))
		if (axis->alignment() == Qt::AlignBottom && !qobject_cast<QCategoryAxis*>(axis)) {
			distance = qobject_cast<QValueAxis*>(axis);
			if (distance) break;
		}
	if (m_positionScale.empty() || !distance || !(distance->max() > distance->min())) {
		if (overlay) overlay->watchAxes();
		return;
	}
	auto* position = replaceWithCategoryAxis(chart, distance, QStringLiteral("Position (km)"), this, m_fullBounds,
		palette().brush(QPalette::WindowText));
	m_positionNumericAxis = distance;
	m_positionAxis = position;
	const auto queue = [this] { queueLayout(m_positionLayoutPending, &DiagramWindow::layoutPositionAxis); };
	connect(position, &QValueAxis::rangeChanged, this, queue);
	connect(chart, &QChart::plotAreaChanged, position, queue);
	layoutPositionAxis();
	if (overlay) {
		overlay->setJumps(m_positionScale.jumps());
		overlay->watchAxes();
	}
}

// The labels of the position axis for the range in view: the round geo X values of the scale at their route distance,
// with the decimals of the step.
void DiagramWindow::layoutPositionAxis() {
	m_positionLayoutPending = false;
	QChart* chart = m_view ? m_view->chart() : nullptr;
	QCategoryAxis* axis = m_positionAxis;
	if (!chart || !axis) return;
	const double width = chart->plotArea().width();
	const auto labels = m_positionScale.roundLabels(axis->min(), axis->max(), width);
	const double step = m_positionScale.labelStepKm(axis->min(), axis->max(), width);
	const int decimals = step > 0 ? roundTickDecimals(step) : 0;
	QStringList texts;
	for (const PositionScale::Label& label : labels)
		texts << QString::number(std::abs(label.geoKm) < 0.5 * std::pow(10.0, -decimals) ? 0.0 : label.geoKm, 'f', decimals);
	texts = uniqueCategoryTexts(texts);
	bool same = texts == axis->categoriesLabels();
	for (int i = 0; same && i < texts.size(); ++i) same = axis->endValue(texts[i]) == labels[static_cast<std::size_t>(i)].routeKm;
	if (same) return;
	for (const QString& label : axis->categoriesLabels()) axis->remove(label);
	axis->setStartValue(axis->min() - 1);
	for (int i = 0; i < texts.size(); ++i) axis->append(texts[i], labels[static_cast<std::size_t>(i)].routeKm);
}

QString DiagramWindow::groupIdForSeries(QAbstractSeries* series) const {
	if (!series)
		return QString();
	const QString trainId = seriesMeta(series).trainId;
	return trainId.isEmpty() ? series->name() : trainId;
}

void DiagramWindow::rebuildFilterGroups() {
	QChart* chart = m_view ? m_view->chart() : nullptr;
	// The rebuild records the series as they are, so first the emphasis of a selected train is undone.
	if (chart)
		for (QAbstractSeries* series : chart->series()) {
			if (auto* xy = qobject_cast<QXYSeries*>(series))
				xy->setPen(m_basePens.value(series, xy->pen()));
			else if (auto* area = qobject_cast<QAreaSeries*>(series))
				area->setBrush(m_baseBrushes.value(series, area->brush()));
		}
	m_groups.clear();
	m_basePens.clear();
	m_baseBrushes.clear();
	if (!chart) {
		refreshTrainList();
		return;
	}

	QHash<QString, int> indexByTrain;
	const auto seriesList = chart->series();
	for (QAbstractSeries* series : seriesList) {
		const QString trainId = groupIdForSeries(series);
		if (auto* xy = qobject_cast<QXYSeries*>(series))
			m_basePens.insert(series, xy->pen());
		if (auto* area = qobject_cast<QAreaSeries*>(series))
			m_baseBrushes.insert(series, area->brush());

		int groupIndex;
		auto it = indexByTrain.find(trainId);
		if (it == indexByTrain.end()) {
			SeriesGroup group;
			group.trainId = trainId;
			m_groups.append(group);
			groupIndex = static_cast<int>(m_groups.size()) - 1;
			indexByTrain.insert(trainId, groupIndex);
		} else {
			groupIndex = it.value();
		}
		m_groups[groupIndex].members.append(series);
	}

	for (const QString& trainId : m_csvTrainIds)
		if (!trainId.isEmpty() && !indexByTrain.contains(trainId)) {
			indexByTrain.insert(trainId, static_cast<int>(m_groups.size()));
			m_groups.append({trainId, {}});
		}
	refreshTrainList();
}

// The line sample of a train has the colour that the colour rule gave it last; applyColourPlan gives the new colours.
void DiagramWindow::refreshTrainList() {
	if (!m_trainList) return;
	QVector<TrainKeyList::Train> trains;
	trains.reserve(m_groups.size());
	for (const SeriesGroup& group : m_groups)
		trains.append({group.trainId, m_planColours.value(group.trainId), m_trainServices.value(group.trainId)});
	m_trainList->setTrains(trains);
	refreshTrainsSection();
}

void DiagramWindow::applyTrainVisibility() {
	clearTooltip();
	if (!m_trainList)
		return;
	for (const SeriesGroup& group : m_groups) {
		const bool visible = m_trainList->isTrainVisible(group.trainId);
		for (QAbstractSeries* series : group.members)
			series->setVisible(visible);
	}
	// Hiding the selected train ends the selection. The trains that are shown give the colours.
	if (!m_pinnedTrainId.isEmpty() && !m_trainList->isTrainVisible(m_pinnedTrainId))
		clearPin();
	else
		applyColourPlan();
	refreshKey();
}

// A click on a line selects its train, which the chart emphasises; a click inside a blocking time or a part of a safety margin
// selects that, which an outline marks, and its train.
void DiagramWindow::select(const ChartHit& hit) {
	QChart* chart = m_view ? m_view->chart() : nullptr;
	if (!hit.series || !chart) return;
	const QString trainId = groupIdForSeries(hit.series);
	m_pinnedTrainId = trainId;
	m_selectedLines = hit.lines + hit.details;
	m_selectedBox = hit.inside ? hit.series : nullptr;
	delete m_selectionOutline.data();
	if (m_selectedBox) m_selectionOutline = new SelectionOutline(chart, m_selectedBox);
	refreshMarkedSections();
	if (m_trainList) m_trainList->setSelectedTrain(trainId);
	raiseTrain(trainId);
	refreshSelected();
	// Among many trains in grey the selected train takes a colour.
	applyColourPlan();
	emit trainSelected(trainId);
}

// QChart draws its series in the order it has them, so the series of the train go to the end, with the axes they had.
void DiagramWindow::raiseTrain(const QString& trainId) {
	QChart* chart = m_view ? m_view->chart() : nullptr;
	const auto group = std::find_if(m_groups.cbegin(), m_groups.cend(), [&trainId](const SeriesGroup& one) { return one.trainId == trainId; });
	if (!chart || group == m_groups.cend()) return;
	const QList<QAbstractSeries*> series = chart->series();
	if (series.size() >= group->members.size()
		&& std::equal(group->members.cbegin(), group->members.cend(), series.cend() - group->members.size()))
		return;
	for (QAbstractSeries* member : group->members) {
		if (!series.contains(member)) continue;
		const QList<QAbstractAxis*> axes = member->attachedAxes();
		chart->removeSeries(member);
		chart->addSeries(member);
		for (QAbstractAxis* axis : axes) member->attachAxis(axis);
	}
}

void DiagramWindow::clearPin() {
	m_pinnedTrainId.clear();
	m_selectedLines.clear();
	m_selectedBox = nullptr;
	delete m_selectionOutline.data();
	refreshMarkedSections();
	if (m_trainList) m_trainList->setSelectedTrain(QString());
	refreshSelected();
	applyColourPlan();
}

// The block of a blocking time box (kBoxBlockProperty), which need not be a section of the strip: a box of a train whose
// route does not run along the reference route covers the sections of the strip that share a resource with its block.
// A box without a block has the sections of the strip that it covers along the route; none without a strip.
QStringList DiagramWindow::boxSections(const QXYSeries* box) const {
	if (!box) return {};
	if (const QString block = box->property(kBoxBlockProperty).toString(); !block.isEmpty()) return {block};
	const auto* overlay = m_sectionOverlay.data();
	if (!overlay) return {};
	const QList<QPointF> points = box->points();
	if (points.isEmpty()) return {};
	const auto [low, high] =
		std::minmax_element(points.cbegin(), points.cend(), [](const QPointF& a, const QPointF& b) { return a.x() < b.x(); });
	return overlay->sectionsBetween(low->x(), high->x());
}

void DiagramWindow::setHoveredSections(const QStringList& sections) {
	m_hoveredSections = sections;
	refreshMarkedSections();
}

// Sends sectionsMarked when what the window points to has changed. A hidden window points to nothing.
void DiagramWindow::refreshMarkedSections() {
	const bool shown = isVisible();
	const QStringList selected = shown ? boxSections(m_selectedBox) : QStringList();
	const QStringList hovered = shown ? m_hoveredSections : QStringList();
	if (selected == m_markedSelected && hovered == m_markedHovered) return;
	m_markedSelected = selected;
	m_markedHovered = hovered;
	emit sectionsMarked(selected, hovered);
}

// Selected shows the lines of the click and the details of a box, the first line in bold, while something is selected in a
// chart with trains.
void DiagramWindow::refreshSelected() {
	if (!m_pinTitle || !m_pinLabel) return;
	m_pinTitle->setText(withBreakOpportunities(m_selectedLines.value(0)));
	m_pinLabel->setText(withBreakOpportunities(m_selectedLines.mid(1).join('\n')));
	m_pinLabel->setVisible(m_selectedLines.size() > 1);
	m_frame->panel()->setSectionVisible(m_selectedSection, m_rollingStockSubject.isEmpty() && !m_selectedLines.isEmpty());
}

// The selected train is drawn wider and the others faint. A selected blocking time has its outline instead, so the
// chart keeps its look.
void DiagramWindow::refreshEmphasis() {
	const bool pinnedActive = !m_pinnedTrainId.isEmpty() && !m_selectedBox;
	for (const SeriesGroup& group : m_groups) {
		const bool isPinned = pinnedActive && group.trainId == m_pinnedTrainId;
		for (QAbstractSeries* series : group.members) {
			auto* xy = qobject_cast<QXYSeries*>(series);
			if (!xy) {
				if (auto* area = qobject_cast<QAreaSeries*>(series)) {
					QBrush brush = m_baseBrushes.value(series, area->brush());
					if (pinnedActive && !isPinned) {
						QColor color = brush.color();
						color.setAlpha(std::min(color.alpha(), 18));
						brush.setColor(color);
					}
					area->setBrush(brush);
				}
				continue;
			}
			const QPen base = m_basePens.value(series, xy->pen());
			if (!pinnedActive)
				xy->setPen(base);
			else if (isPinned)
				xy->setPen(emphasisedPen(base));
			else {
				const QColor background = m_view && m_view->chart() ? m_view->chart()->backgroundBrush().color() : palette().color(QPalette::Base);
				xy->setPen(mutedPen(base, background));
				// The circles of a muted planned line fade with it, their white too.
				if (isPlannedSeries(series) && xy->pointsVisible())
					xy->setLightMarker(plannedMarker(xy->pen(), mutedColour(Qt::white, background)));
			}
		}
	}
}

// The lines of the tooltip of a plotted sample: the identity of its series, and each of its values with the title of
// its axis.
QStringList DiagramWindow::sampleLines(const QPointF& value, const QString& seriesName) const {
	if (!m_view || !m_view->chart())
		return {};

	const QChart* chart = m_view->chart();
	const auto horizontal = chart->axes(Qt::Horizontal);
	const auto vertical = chart->axes(Qt::Vertical);
	// A clock axis is titled "Time (hh:mm)", but the tooltip gives the seconds too, so it says "Time".
	const QString xLabel = m_timeAxis && m_timeOrientation == Qt::Horizontal ? QStringLiteral("Time")
		: horizontal.isEmpty() || horizontal.first()->titleText().isEmpty()	 ? QString("x")
																			 : horizontal.first()->titleText();
	const QString yLabel = m_timeAxis && m_timeOrientation == Qt::Vertical ? QStringLiteral("Time")
		: vertical.isEmpty() || vertical.first()->titleText().isEmpty()	   ? QString("y")
																		   : vertical.first()->titleText();
	const bool positionX = m_positionAxis && !horizontal.isEmpty() && horizontal.first() == m_positionAxis.data();
	const QString xText = m_timeAxis && m_timeOrientation == Qt::Horizontal
		? QString::fromStdString(formatSimTime(static_cast<long long>(value.x()), m_startOffset))
		: positionX ? QString::number(m_positionScale.geoAt(value.x()), 'f', 3)
					: QString::number(value.x(), 'f', 2);
	const QString yText = m_timeAxis && m_timeOrientation == Qt::Vertical
		? QString::fromStdString(formatSimTime(static_cast<long long>(value.y()), m_startOffset))
		: QString::number(value.y(), 'f', 2);
	return {seriesName, QString("%1: %2").arg(xLabel, xText), QString("%1: %2").arg(yLabel, yText)};
}

namespace {

// The shown plot axis along an edge of the chart, or null: the numeric axis or the clock axis in its place.
QValueAxis* edgeAxis(const QChart& chart, Qt::Alignment edge) {
	for (QAbstractAxis* axis : chart.axes())
		if (axis->alignment() == edge && axis->isVisible())
			if (auto* value = qobject_cast<QValueAxis*>(axis)) return value;
	return nullptr;
}

// The unit of an axis: the text in the last round brackets of its title, such as "km" for "Distance (km)".
QString axisUnit(const QAbstractAxis& axis) {
	QTextDocument title;
	title.setHtml(axis.titleText());
	const QString text = title.toPlainText();
	const auto open = text.lastIndexOf(QLatin1Char('('));
	const auto close = open < 0 ? -1 : text.indexOf(QLatin1Char(')'), open);
	return close < 0 ? QString() : text.mid(open + 1, close - open - 1);
}

} // namespace

// The value under the pointer in the units of the axes, to the precision of one pixel of the plot, as the value of the
// left axis at the value of the bottom axis: "07:14:32 at 9.860 km", "100.0 km/h at 07:14:32". A position axis gives the
// geo X. An axis whose AxisMeta has readoutStation reads the station of the station axis at the nearest value
// along it that a shown series has a sample at, "2.5 min at Treviglio", and nothing without one. Empty outside the plot.
void DiagramWindow::updateCursorReadout(const QPointF& chartPosition) {
	if (!m_readout) return;
	const QChart* chart = m_view ? m_view->chart() : nullptr;
	const QRectF plot = chart ? chart->plotArea() : QRectF();
	if (!chart || plot.isEmpty() || !plot.contains(chartPosition)) {
		m_readout->clear();
		return;
	}
	QStringList values; // the value of the left axis, then that of the bottom axis
	for (const Qt::Alignment edge : {Qt::AlignLeft, Qt::AlignBottom}) {
		QValueAxis* const axis = edgeAxis(*chart, edge);
		if (!axis) continue;
		const bool horizontal = edge == Qt::AlignBottom;
		double fraction = horizontal ? (chartPosition.x() - plot.left()) / plot.width() : (plot.bottom() - chartPosition.y()) / plot.height();
		if (axis->isReverse()) fraction = 1 - fraction;
		const double span = axis->max() - axis->min();
		double value = axis->min() + fraction * span;
		if (axis == m_clockAxis.data()) {
			values << QString::fromStdString(formatSimTime(static_cast<long long>(std::floor(value)), m_startOffset));
			continue;
		}
		if (axisMeta(axis).readoutStation) {
			double nearest = std::numeric_limits<double>::quiet_NaN();
			for (QAbstractSeries* series : chart->series()) {
				const auto* xy = qobject_cast<const QXYSeries*>(series);
				if (!xy || !xy->isVisible() || !series->attachedAxes().contains(axis)) continue;
				for (const QPointF& point : xy->points()) {
					const double along = horizontal ? point.x() : point.y();
					if (std::isnan(nearest) || std::abs(along - value) < std::abs(nearest - value)) nearest = along;
				}
			}
			const auto station = std::find_if(m_stations.begin(), m_stations.end(),
				[nearest](const StationTick& tick) { return tick.position == nearest && !tick.spellings.isEmpty(); });
			if (station != m_stations.end()) values << station->spellings.last();
			continue;
		}
		// The position axis reads the geo X at the route distance.
		if (axis == m_positionAxis.data()) value = m_positionScale.geoAt(value);
		const double perPixel = span / (horizontal ? plot.width() : plot.height());
		const int decimals = perPixel > 0 ? std::clamp(static_cast<int>(std::ceil(-std::log10(perPixel))), 0, 6) : 0;
		// A value that rounds to zero reads "0.00", not "-0.00".
		const double shown = std::abs(value) < 0.5 * std::pow(10.0, -decimals) ? 0.0 : value;
		const QString unit = axisUnit(*axis);
		values << QString::number(shown, 'f', decimals) + (unit.isEmpty() ? QString() : QStringLiteral(" ") + unit);
	}
	m_readout->setText(values.join(QStringLiteral(" at ")));
}

std::optional<QPair<double, double>> DiagramWindow::visibleRange(Qt::Orientation orientation) const {
	const QChart* chart = m_view ? m_view->chart() : nullptr;
	if (!chart) return std::nullopt;
	const QValueAxis* axis = edgeAxis(*chart, orientation == Qt::Horizontal ? Qt::AlignBottom : Qt::AlignLeft);
	if (!axis) return std::nullopt;
	return QPair<double, double>{axis->min(), axis->max()};
}

void DiagramWindow::setVisibleRange(Qt::Orientation orientation, double min, double max) {
	QChart* chart = m_view ? m_view->chart() : nullptr;
	if (!chart || !(max > min)) return;
	QValueAxis* axis = edgeAxis(*chart, orientation == Qt::Horizontal ? Qt::AlignBottom : Qt::AlignLeft);
	if (!axis) return;
	double low = min;
	double high = max;
	if (m_fullBounds.contains(axis)) {
		const auto bounds = m_fullBounds.value(axis);
		low = std::clamp(low, bounds.first, bounds.second);
		high = std::clamp(high, bounds.first, bounds.second);
	}
	if (!(high > low)) return;
	axis->setRange(low, high);
	if (orientation == Qt::Horizontal && m_stationAxis)
		m_stationAxis->setRange(low, high);
}

QImage DiagramWindow::figureImage(const FigureColumn& column) const {
	constexpr qreal ratio = 2;
	constexpr int margin = 16;
	const QSize chartSize = m_view->viewport()->size();
	const int width = chartSize.width() + static_cast<int>(std::ceil(std::max(0.0, column.width)));
	// The heading in the bold font a chart title had, 1.25 times the window font, and the context in the window font.
	QFont headingFont = font();
	if (headingFont.pointSizeF() > 0)
		headingFont.setPointSizeF(headingFont.pointSizeF() * 1.25);
	else
		headingFont.setPixelSize(qRound(headingFont.pixelSize() * 1.25));
	headingFont.setBold(true);
	const QFontMetrics headingMetrics(headingFont);
	// The context wraps at its spaces, and a long identifier also after every 32 characters.
	const QString context = m_contextLabel && !m_contextLabel->isHidden() ? withBreakOpportunities(m_contextLabel->text()) : QString();
	const QRect textArea(margin, margin, std::max(1, width - 2 * margin), 100000);
	const QRect contextArea = context.isEmpty()
		? QRect()
		: fontMetrics().boundingRect(textArea.adjusted(0, headingMetrics.height() + 4, 0, 0), Qt::TextWordWrap, context);
	const int contextBottom = contextArea.isEmpty() ? margin + headingMetrics.height() : contextArea.bottom() + 1;
	// The warning of the window, such as a curve cut off at 0 kN, goes with the figure under the context, with its look.
	const bool warning = !m_warningArea->isHidden() && !m_warningLabel->text().isEmpty();
	const QRect warningArea = warning ? QRect(QPoint(margin, contextBottom + 8), m_warningLabel->size()) : QRect();
	const int top = (warningArea.isEmpty() ? contextBottom : warningArea.bottom() + 1) + margin / 2;

	QImage image(QSize(width, top + chartSize.height()) * ratio, QImage::Format_ARGB32_Premultiplied);
	image.setDevicePixelRatio(ratio);
	// One surface with the chart.
	image.fill(m_view->chart() ? m_view->chart()->backgroundBrush().color() : palette().color(QPalette::Base));
	QPainter painter(&image);
	painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
	painter.setFont(headingFont);
	painter.setPen(palette().color(QPalette::WindowText));
	painter.drawText(QRect(textArea.topLeft(), QSize(textArea.width(), headingMetrics.height())), Qt::AlignLeft | Qt::AlignVCenter,
		headingMetrics.elidedText(windowTitle(), Qt::ElideRight, textArea.width()));
	if (!context.isEmpty()) {
		painter.setFont(font());
		painter.setPen(m_contextLabel->palette().color(m_contextLabel->foregroundRole()));
		painter.drawText(contextArea, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, context);
	}
	if (warning) m_warningLabel->render(&painter, warningArea.topLeft(), QRegion(), QWidget::DrawWindowBackground | QWidget::DrawChildren);
	// The scene of the chart, without the widgets over it, the rubber band and the tooltip, and without the outline of a
	// selected blocking time.
	const bool outline = m_selectionOutline && m_selectionOutline->isVisible();
	if (outline) m_selectionOutline->setVisible(false);
	m_view->render(&painter, QRectF(QPointF(0, top), chartSize), m_view->viewport()->rect());
	if (outline) m_selectionOutline->setVisible(true);
	if (column.width > 0 && column.paint)
		column.paint(painter, QRectF(chartSize.width(), top, column.width, chartSize.height()));
	painter.end();
	// Twice the resolution of the screen, so that a viewer shows the image at the size of the window. It is set once the
	// figure is drawn, as text drawn on an image takes its size from the resolution of the image.
	image.setDotsPerMeterX(qRound(ratio * logicalDpiX() / 0.0254));
	image.setDotsPerMeterY(qRound(ratio * logicalDpiY() / 0.0254));
	return image;
}

namespace {
constexpr double kColumnPadding = 16;	 // around the column of an exported figure
constexpr double kColumnHeadingGap = 6;	 // below a heading of the column
constexpr double kColumnSectionGap = 14; // between the Trains and the Key of the column
} // namespace

// The column of an exported figure: a rule, then the shown trains under "Trains", each with its line sample, or each
// service with a shown train while the list groups them, and the Key under "Key". Rows that do not fit end in "N more".
FigureColumn DiagramWindow::panelColumn() const {
	QVector<DiagramKeyEntry> trains;
	if (m_trainList && m_rollingStockSubject.isEmpty())
		for (const auto& row : m_trainList->shownRows())
			trains.push_back({row.first, DiagramKeyEntry::Shape::Line,
				row.second.isValid() ? QPen(row.second, 2.5, Qt::SolidLine, Qt::RoundCap) : QPen(Qt::NoPen), QBrush()});
	const QVector<DiagramKeyEntry> key = m_key ? m_key->entries() : QVector<DiagramKeyEntry>();
	const std::optional<DiagramLoadScale> loadScale = m_loadScale;
	if (trains.isEmpty() && key.isEmpty() && !loadScale) return {};
	QFont headingFont = font();
	headingFont.setBold(true);
	const QFontMetricsF headingMetrics(headingFont);
	const QFontMetricsF rowMetrics(font());
	const double rowHeight = diagramKeyRowHeight(font());
	const bool anyTrainSample = std::any_of(trains.cbegin(), trains.cend(),
		[](const DiagramKeyEntry& entry) { return entry.pen.style() != Qt::NoPen; });
	double trainsWidth = diagramKeyWidth(trains, font());
	if (!anyTrainSample) {
		trainsWidth = 0.0;
		for (const DiagramKeyEntry& entry : trains)
			trainsWidth = std::max(trainsWidth, std::ceil(rowMetrics.horizontalAdvance(entry.name)));
	}
	const double loadWidth = loadScale ? diagramLoadScaleWidth(*loadScale, font()) : 0.0;
	const double loadHeight = loadScale ? diagramLoadScaleHeight(font()) + (key.isEmpty() ? 0.0 : 6.0) : 0.0;
	const double content = std::max({trainsWidth, diagramKeyWidth(key, font()), loadWidth,
		headingMetrics.horizontalAdvance("Trains"), headingMetrics.horizontalAdvance("Key")});
	FigureColumn column;
	column.width = std::clamp(std::ceil(content + 2 * kColumnPadding), 140.0, 280.0);
	const QColor text = palette().color(QPalette::WindowText);
	const QFont rowFont = font();
	column.paint = [trains, anyTrainSample, key, loadScale, loadHeight, headingFont, rowFont, rowHeight, text](QPainter& painter, const QRectF& area) {
		const QFontMetricsF metrics(headingFont);
		const QFontMetricsF textMetrics(rowFont);
		const QRectF inner = area.adjusted(kColumnPadding, kColumnPadding, -kColumnPadding, -kColumnPadding);
		painter.save();
		painter.setPen(QPen(kStripRule, 1));
		painter.drawLine(QPointF(area.left() + 0.5, inner.top()), QPointF(area.left() + 0.5, inner.bottom()));
		double y = inner.top();
		const auto heading = [&](const QString& title) {
			painter.setFont(headingFont);
			painter.setPen(text);
			painter.drawText(QRectF(inner.left(), y, inner.width(), metrics.height()), Qt::AlignLeft | Qt::AlignVCenter, title);
			y += metrics.height() + kColumnHeadingGap;
		};
		const bool hasKey = !key.isEmpty() || loadScale.has_value();
		const double keyHeight = !hasKey ? 0.0
										 : kColumnSectionGap + metrics.height() + kColumnHeadingGap + loadHeight
				+ rowHeight * static_cast<double>(key.size());
		if (!trains.isEmpty()) {
			heading(QStringLiteral("Trains"));
			const int room = std::max(1, static_cast<int>((inner.bottom() - keyHeight - y) / rowHeight));
			const int count = static_cast<int>(trains.size());
			const int drawn = count <= room ? count : std::max(0, room - 1);
			for (int i = 0; i < drawn; ++i) {
				if (anyTrainSample) {
					y += paintKeyRow(painter, QRectF(inner.left(), y, inner.width(), rowHeight), trains[i], rowFont, text);
				} else {
					painter.setFont(rowFont);
					painter.setPen(text);
					painter.drawText(QRectF(inner.left(), y, inner.width(), rowHeight), Qt::AlignLeft | Qt::AlignVCenter,
						textMetrics.elidedText(trains[i].name, Qt::ElideRight, inner.width()));
					y += rowHeight;
				}
			}
			if (drawn < count) {
				const double indent = anyTrainSample ? kKeySampleWidth + kKeySampleGap : 0.0;
				painter.setFont(rowFont);
				painter.setPen(text);
				painter.drawText(QRectF(inner.left() + indent, y, inner.width() - indent, rowHeight), Qt::AlignLeft | Qt::AlignVCenter,
					QStringLiteral("%1 more").arg(count - drawn));
				y += rowHeight;
			}
			y += kColumnSectionGap;
		}
		if (hasKey) {
			heading(QStringLiteral("Key"));
			if (loadScale) {
				y += paintLoadScale(painter, QRectF(inner.left(), y, inner.width(), inner.bottom() - y), *loadScale, rowFont, text);
				if (!key.isEmpty()) y += 6.0;
			}
			for (const DiagramKeyEntry& entry : key)
				y += paintKeyRow(painter, QRectF(inner.left(), y, inner.width(), rowHeight), entry, rowFont, text);
		}
		painter.restore();
	};
	return column;
}

QImage DiagramWindow::exportedFigure() const {
	return figureImage(panelColumn());
}

void DiagramWindow::copyFigure() {
	if (QClipboard* clipboard = QGuiApplication::clipboard())
		clipboard->setImage(exportedFigure());
}

QStringList DiagramWindow::visibleTrainIds() const {
	if (m_trainList)
		return m_trainList->visibleTrainIds();
	return QStringList();
}

void DiagramWindow::resetZoom() {
	clearTooltip();
	if (m_view && m_view->chart()) {
		m_view->chart()->zoomReset();
		for (auto it = m_fullBounds.cbegin(); it != m_fullBounds.cend(); ++it)
			if (auto* axis = qobject_cast<QValueAxis*>(it.key()))
				axis->setRange(it.value().first, it.value().second);
	}
}

void DiagramWindow::exportPng() {
	const auto operation = m_telemetryCapture ? m_telemetryCapture() : telemetry::OperationObservation();
	const QString suggested = !m_figureFileName.isEmpty() ? m_figureFileName
		: m_csvSuggestedName.isEmpty()					  ? QString("diagram.png")
														  : QFileInfo(m_csvSuggestedName).completeBaseName() + ".png";
	const auto png = [this] { return pngBytes(exportedFigure()); };
	saveExportInteractive(this, *m_prompts, telemetry::ExportKind::Png, "Export Diagram", suggested, operation, png, m_provenanceWriter);
}

void DiagramWindow::exportCsv() {
	const auto operation = m_telemetryCapture ? m_telemetryCapture() : telemetry::OperationObservation();
	if (!m_csvProvider)
		return;
	const std::string content = csvContent();
	if (content.empty()) {
		// The window comes back in front once the message closes.
		const KeepInFront front(this);
		m_prompts->showInfo(this, "Nothing to Export", "No visible train has data to export.");
		return;
	}
	const QString suggested = m_csvSuggestedName.isEmpty() ? QString("export.csv") : m_csvSuggestedName;
	const auto csv = [&content]() -> const std::string& { return content; };
	const QString path = saveExportInteractive(this, *m_prompts, telemetry::ExportKind::Csv, "Export Data", suggested, operation, csv,
		m_provenanceWriter);
	if (path.isEmpty())
		return;
	// The window has no status line of its own, so the main window names the saved file.
	if (auto* mainWindow = qobject_cast<QMainWindow*>(parentWidget()))
		mainWindow->statusBar()->showMessage(QStringLiteral("Saved %1").arg(QDir::toNativeSeparators(path)), 8000);
}

void DiagramWindow::clearTooltip() {
	if (m_tooltip) m_tooltip->hide();
}

// What the chart shows at a point, without showing it: the hover of the section strip, the whole text of a shortened
// axis title, inside a box the nearest sample of a shown line within kLineOverBox px, else the box, outside the boxes the
// nearest sample of a shown line within 10 px, else the hover of a section boundary. A sample gives its values, a box its
// title, or else its name, and its context lines only. A shape with a context for each corner gives that of the corner nearest
// along the horizontal axis, since an edge can be so steep that a corner farther along is nearer to the pointer. The lines of
// inspectionInterval after an empty line are details for Selected. A cell of the strip gives its block sections, a box its block.
DiagramWindow::ChartHit DiagramWindow::hitAt(const QPoint& position) const {
	ChartHit hit;
	QChart* chart = m_view ? m_view->chart() : nullptr;
	if (!chart) return hit;
	const QPointF cursor = chart->mapFromScene(m_view->mapToScene(position));
	if (const auto* overlay = m_sectionOverlay.data()) {
		const QString text = overlay->inspect(cursor, true);
		if (!text.isEmpty()) {
			hit.lines = text.split('\n');
			hit.sections = overlay->sectionsAt(cursor);
			return hit;
		}
	}
	if (!chart->plotArea().contains(cursor)) {
		const QString title = elidedAxisTextAt(cursor);
		if (!title.isEmpty()) hit.lines << title;
		return hit;
	}
	NearestSample selected(10);
	// The nearest sample of a line that is not the outline of a box, which inside a box wins only when it is this near.
	NearestSample line(kLineOverBox);
	NearestSample filled(std::numeric_limits<double>::max());
	for (auto* series : chart->series()) {
		auto* xy = qobject_cast<QXYSeries*>(series);
		if (!xy || !xy->isVisible()) continue;
		const auto points = xy->points();
		const SeriesMeta shape = seriesMeta(xy);
		const bool outline = shape.inspectionFilled;
		bool inside = false;
		if (outline && points.size() >= 4
			&& points.first() == points.last() && !qobject_cast<QScatterSeries*>(xy)) {
			QPolygonF polygon;
			for (const auto& point : points) polygon.append(chart->mapToPosition(point, xy));
			inside = polygon.containsPoint(cursor, Qt::OddEvenFill);
		}
		for (int i = 0; i < points.size(); ++i) {
			const QPointF point = chart->mapToPosition(points[i], xy);
			if (inside) {
				filled.offer(shape.inspectionPoints.isEmpty() ? QLineF(cursor, point).length() : std::abs(cursor.x() - point.x()), xy, points[i], i);
				continue;
			}
			if (chart->plotArea().contains(point)) {
				const double distance = QLineF(cursor, point).length();
				selected.offer(distance, xy, points[i], i);
				if (!outline) line.offer(distance, xy, points[i], i);
			}
			if (i == 0 || qobject_cast<QScatterSeries*>(xy)) continue;
			const QPointF previous = chart->mapToPosition(points[i - 1], xy);
			double first, last;
			if (!clippedSegment(chart->plotArea(), previous, point, first, last)) continue;
			const QPointF delta = point - previous;
			const double length2 = QPointF::dotProduct(delta, delta);
			const double t = length2 > 0 ? std::clamp(QPointF::dotProduct(cursor - previous, delta) / length2, first, last) : first;
			const double distance = QLineF(cursor, previous + t * delta).length();
			const int nearest = t < 0.5 ? i - 1 : i;
			selected.offer(distance, xy, points[nearest], nearest);
			if (!outline) line.offer(distance, xy, points[nearest], nearest);
		}
	}
	if (filled.series) {
		hit.inside = !line.series;
		selected = line.series ? line : filled;
	}
	if (!selected.series) {
		if (const auto* overlay = m_sectionOverlay.data()) {
			const QString text = overlay->inspect(cursor, false);
			if (!text.isEmpty()) hit.lines = text.split('\n');
		}
		return hit;
	}
	hit.series = selected.series;
	QString identity = selected.series->name();
	if (!identity.contains(groupIdForSeries(selected.series))) identity.prepend(groupIdForSeries(selected.series) + " ");
	// A box can name itself, such as "IC1723-2 on 12-B0", also near its outline.
	const SeriesMeta meta = seriesMeta(selected.series);
	const QString& title = meta.inspectionTitle;
	if (!title.isEmpty()) identity = title;
	if (meta.inspectionFilled) hit.sections = boxSections(selected.series);
	// The corner of a box nearest the pointer says nothing about the box, so a box gives only its own lines.
	hit.lines = hit.inside || !title.isEmpty() ? QStringList{identity} : sampleLines(selected.sample, identity);
	const QStringList& contexts = meta.inspectionPoints;
	if (selected.index >= 0 && selected.index < contexts.size() && !contexts[selected.index].isEmpty())
		hit.lines << contexts[selected.index].split('\n');
	const QStringList interval = meta.inspectionInterval.isEmpty() ? QStringList() : meta.inspectionInterval.split('\n');
	const auto details = std::find(interval.begin(), interval.end(), QString());
	hit.lines << QStringList(interval.begin(), details);
	if (details != interval.end()) hit.details = QStringList(details + 1, interval.end());
	return hit;
}

// Shows the tooltip of what the chart shows at a point, one fact per line, and gives it back. Its block sections are those
// of the hover.
DiagramWindow::ChartHit DiagramWindow::inspectAt(const QPoint& position) {
	clearTooltip();
	ChartHit hit = hitAt(position);
	setHoveredSections(hit.sections);
	if (!hit.lines.isEmpty()) {
		m_tooltip->setText(hit.lines.join('\n')); // PlainText, so authored ids cannot inject rich text.
		showTooltip(position);
	}
	return hit;
}

// The tooltip takes the width of its widest line, up to 480 px and the width of the window, and wraps only a text wider
// than that. A label that wraps its words would narrow a text of a few lines to half that width.
void DiagramWindow::showTooltip(const QPoint& position) {
	const int widest = std::max(100, std::min(480, width() - 24));
	m_tooltip->setWordWrap(false);
	m_tooltip->setMaximumWidth(QWIDGETSIZE_MAX);
	m_tooltip->adjustSize();
	m_tooltip->setMaximumWidth(widest);
	if (m_tooltip->sizeHint().width() > widest) {
		m_tooltip->setWordWrap(true);
		m_tooltip->resize(widest, m_tooltip->heightForWidth(widest));
	}
	QPoint local = m_view->viewport()->mapTo(this, position) + QPoint(16, 20);
	if (local.x() + m_tooltip->width() > width()) local.setX(local.x() - m_tooltip->width() - 32);
	if (local.y() + m_tooltip->height() > height()) local.setY(local.y() - m_tooltip->height() - 40);
	local.setX(std::clamp(local.x(), 0, std::max(0, width() - m_tooltip->width())));
	local.setY(std::clamp(local.y(), 0, std::max(0, height() - m_tooltip->height())));
	m_tooltip->move(local);
	m_tooltip->show();
	m_tooltip->raise();
}

void DiagramWindow::navigate(double factor, const QPointF& position, const QPointF& pan) {
	clearTooltip();
	if (!std::isfinite(factor) || factor <= 0) return;
	const QRectF plot = m_view->chart()->plotArea();
	if (plot.width() <= 0 || plot.height() <= 0) return;
	QVector<QPair<QValueAxis*, QPair<double, double>>> destinations;
	for (auto it = m_fullBounds.cbegin(); it != m_fullBounds.cend(); ++it) {
		auto* axis = qobject_cast<QValueAxis*>(it.key());
		if (!axis) continue;
		const double full = it.value().second - it.value().first;
		if (!(full > 0)) continue;
		const bool horizontal = axis->orientation() == Qt::Horizontal;
		double fraction = horizontal ? (position.x() - plot.left()) / plot.width() : (plot.bottom() - position.y()) / plot.height();
		fraction = std::clamp(fraction, 0.0, 1.0);
		if (axis->isReverse()) fraction = 1 - fraction;
		const double span = axis->max() - axis->min();
		const double next = std::clamp(span / factor, full / 1000000, full);
		double shift = horizontal ? -pan.x() / plot.width() : pan.y() / plot.height();
		if (axis->isReverse()) shift = -shift;
		const double low = std::clamp(axis->min() + fraction * (span - next) + shift * span,
			it.value().first, it.value().second - next);
		destinations.append({axis, {low, low + next}});
	}
	// Attached axes can synchronize when any range changes. Capture all ranges
	// before the first mutation so each receives exactly one navigation step.
	for (const auto& destination : destinations)
		destination.first->setRange(destination.second.first, destination.second.second);
}

bool DiagramWindow::eventFilter(QObject* obj, QEvent* ev) {
	if (ev->type() == QEvent::Hide || ev->type() == QEvent::Close || ev->type() == QEvent::Leave)
		clearTooltip();
	if (obj == this && (ev->type() == QEvent::Show || ev->type() == QEvent::Hide)) {
		// A hidden window points to nothing, and once shown again only to its selection; a minimised one stays visible.
		if (!isVisible()) m_hoveredSections.clear();
		refreshMarkedSections();
	}
	if (!m_view || obj != m_view->viewport() || !m_view->chart())
		return QDialog::eventFilter(obj, ev);
	const auto chartPosition = [this](const QPoint& p) { return m_view->chart()->mapFromScene(m_view->mapToScene(p)); };
	if (ev->type() == QEvent::Leave) setHoveredSections({});
	if ((ev->type() == QEvent::Leave || ev->type() == QEvent::Resize) && m_readout) {
		// A new size of the chart, as when the panel shows or hides, moves the plot from under the pointer.
		clearTooltip();
		m_readout->clear();
	} else if (ev->type() == QEvent::Enter) {
		// The pointer that comes into the plot reads its value at once, before it moves there.
		updateCursorReadout(chartPosition(static_cast<QEnterEvent*>(ev)->position().toPoint()));
	} else if (ev->type() == QEvent::MouseMove) {
		auto* mouse = static_cast<QMouseEvent*>(ev);
		updateCursorReadout(chartPosition(mouse->pos()));
		if (mouse->buttons() == Qt::NoButton) inspectAt(mouse->pos());
		else {
			clearTooltip();
			setHoveredSections({});
		}
	} else if (ev->type() == QEvent::MouseButtonPress) {
		m_pressPosition = static_cast<QMouseEvent*>(ev)->pos();
		clearTooltip();
	} else if (ev->type() == QEvent::MouseButtonRelease) {
		auto* mouse = static_cast<QMouseEvent*>(ev);
		if (mouse->button() == Qt::LeftButton && (mouse->pos() - m_pressPosition).manhattanLength() < QApplication::startDragDistance()) {
			if (const ChartHit hit = inspectAt(mouse->pos()); hit.series) select(hit);
		} else if (mouse->button() == Qt::LeftButton) {
			// The chart view zooms into the dragged rectangle once it has the release, which changes the value under the pointer.
			QMetaObject::invokeMethod(
				this,
				[this, position = mouse->pos()] {
					if (m_view && m_view->chart()) updateCursorReadout(m_view->chart()->mapFromScene(m_view->mapToScene(position)));
				},
				Qt::QueuedConnection);
		}
	} else if (ev->type() == QEvent::Wheel) {
		auto* wheel = static_cast<QWheelEvent*>(ev);
		const QPoint pixels = wheel->pixelDelta();
		const QPoint angles = wheel->angleDelta();
		if (pixels.isNull() && angles.isNull()) {
			wheel->accept();
			return true;
		}
		if (wheel->modifiers() & (Qt::ControlModifier | Qt::MetaModifier)) {
			const double delta = pixels.isNull()
				? (angles.y() != 0 ? angles.y() : angles.x()) / 120.0
				: (pixels.y() != 0 ? pixels.y() : pixels.x()) / 100.0;
			navigate(std::exp(std::clamp(delta * 0.2, -2.0, 2.0)), chartPosition(wheel->position().toPoint()));
		} else {
			QPointF pan = pixels.isNull() ? QPointF(angles) / 3 : QPointF(pixels);
			if (wheel->modifiers() & Qt::ShiftModifier) pan = QPointF(pan.y(), pan.x());
			navigate(1, chartPosition(wheel->position().toPoint()), pan);
		}
		// The value under the pointer changes with the axes.
		updateCursorReadout(chartPosition(wheel->position().toPoint()));
		wheel->accept();
		return true;
	} else if (ev->type() == QEvent::NativeGesture) {
		auto* gesture = static_cast<QNativeGestureEvent*>(ev);
		if (gesture->gestureType() == Qt::ZoomNativeGesture) {
			navigate(1 + gesture->value(), chartPosition(gesture->position().toPoint()));
			gesture->accept();
			return true;
		}
	} else if (ev->type() == QEvent::Gesture) {
		auto* event = static_cast<QGestureEvent*>(ev);
		if (auto* pinch = static_cast<QPinchGesture*>(event->gesture(Qt::PinchGesture))) {
			if (pinch->changeFlags() & QPinchGesture::ScaleFactorChanged)
				navigate(pinch->scaleFactor(), chartPosition(pinch->centerPoint().toPoint()));
			event->accept(pinch);
			return true;
		}
	}
	return QDialog::eventFilter(obj, ev);
}

void DiagramWindow::keyPressEvent(QKeyEvent* event) {
	if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier && !m_selectedLines.isEmpty()) {
		clearPin();
		event->accept();
		return;
	}
	QDialog::keyPressEvent(event);
}

#include "DiagramWindow.moc"
