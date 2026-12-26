// SceneModel has a member named signals, so its header comes before the Qt headers,
// which define that word as a macro.
#include "scene/SceneModel.h"

#include "diagrams/TrainColors.h"
#include "diagrams/SeriesMeta.h"
#include "scene/PassengerDwellModel.h"

#include <QBrush>
#include <QImage>
#include <QPainter>
#include <QPen>
#include <QStringList>
#include <QVariant>
#include <QtCharts/QAreaSeries>
#include <QtCharts/QLineSeries>

#include <algorithm>
#include <array>
#include <cmath>

QHash<QString, QColor> trainColorsForRun(const RunResults& run, const SceneModel& scene) {
	QHash<QString, QColor> colors;
	for (const TrainRunResult& train : run.trains) {
		int red = 0, green = 0, blue = 0;
		if (sceneParseVisualizationColor(sceneServiceVisualizationColor(scene, train.serviceId), &red, &green, &blue))
			colors.insert(QString::fromStdString(train.trainId), QColor(red, green, blue));
	}
	return colors;
}

QHash<QString, QString> trainServicesForRun(const RunResults& run) {
	QHash<QString, QString> services;
	for (const TrainRunResult& train : run.trains)
		if (!train.serviceId.empty()) services.insert(QString::fromStdString(train.trainId), QString::fromStdString(train.serviceId));
	return services;
}

namespace {
// The palette of the trains, checked for colour-blind readers in the order given.
const std::array<QColor, 6> kPalette{QColor(0x2a, 0x78, 0xd6), QColor(0xc2, 0x44, 0x8a), QColor(0x4c, 0x8a, 0x12),
	QColor(0x61, 0x27, 0xb1), QColor(0xe3, 0x5b, 0x6b), QColor(0x84, 0x2a, 0x65)};
const QColor kManyTrains(0x8a, 0x97, 0xa1);	 // every shown train while no colour can be keyed
const QColor kHiddenTrain(0xc3, 0xcb, 0xd1); // a hidden train, as its row in the Trains list draws it

constexpr qsizetype kMostKeyed = static_cast<qsizetype>(kPalette.size()); // trains or services up to which colours are keyed
} // namespace

TrainColourPlan trainColourPlan(const QVector<TrainColourInput>& trains, const QHash<QString, QColor>& serviceColours,
	const QString& selectedTrain) {
	QStringList ids;
	for (const TrainColourInput& train : trains) ids << train.id;
	const auto isCopy = [&ids](const TrainColourInput& train) { return !train.copyOf.isEmpty() && ids.contains(train.copyOf); };
	QStringList shownByCopy;
	QString selected = selectedTrain;
	for (const TrainColourInput& train : trains) {
		if (!isCopy(train)) continue;
		if (train.shown) shownByCopy << train.copyOf;
		if (train.id == selectedTrain) selected = train.copyOf;
	}
	QStringList all, shown, allServices, shownServices;
	QHash<QString, QString> serviceOf;
	for (const TrainColourInput& train : trains) {
		if (isCopy(train)) continue;
		const QString service = train.service.isEmpty() ? train.id : train.service;
		all << train.id;
		serviceOf.insert(train.id, service);
		if (!allServices.contains(service)) allServices << service;
		if (!train.shown && !shownByCopy.contains(train.id)) continue;
		shown << train.id;
		if (!shownServices.contains(service)) shownServices << service;
	}
	TrainColourPlan plan;
	for (const QString& id : all) plan.colours.insert(id, kHiddenTrain);
	// The colour of the service in the case wins over the palette.
	const auto colourOf = [&serviceColours](const QString& id, qsizetype slot) {
		const QColor own = serviceColours.value(id);
		return own.isValid() ? own : kPalette[static_cast<std::size_t>(slot)];
	};
	if (shown.size() <= kMostKeyed) {
		plan.mode = TrainColourPlan::Mode::PerTrain;
		const QStringList& order = all.size() <= kMostKeyed ? all : shown;
		for (const QString& id : shown) plan.colours.insert(id, colourOf(id, order.indexOf(id)));
	} else if (shownServices.size() <= kMostKeyed) {
		plan.mode = TrainColourPlan::Mode::PerService;
		const QStringList& order = allServices.size() <= kMostKeyed ? allServices : shownServices;
		for (const QString& id : shown) plan.colours.insert(id, colourOf(id, order.indexOf(serviceOf.value(id))));
	} else {
		plan.mode = TrainColourPlan::Mode::Grey;
		for (const QString& id : shown) plan.colours.insert(id, kManyTrains);
		if (shown.contains(selected)) plan.colours.insert(selected, colourOf(selected, 0));
	}
	// A copy takes the colour of its train, and a hidden train that only its copy showed is light grey again.
	for (const TrainColourInput& train : trains)
		if (isCopy(train)) plan.colours.insert(train.id, train.shown ? plan.colours.value(train.copyOf) : kHiddenTrain);
	for (const TrainColourInput& train : trains)
		if (!isCopy(train) && !train.shown) plan.colours.insert(train.id, kHiddenTrain);
	return plan;
}

namespace {
// The look of the blocking times, from the mock-up of the diagram windows.
const QColor kNeutral(0x5b, 0x68, 0x71);	// the fill of every blocking time and the outline of its sample in the Key
const QColor kAmber(0xe3, 0xa2, 0x1a);		// a critical block
const QColor kAmberBrown(0x8f, 0x62, 0x00); // the hatch and the outline of a critical block
const QColor kConflict(0x9e, 0x1b, 0x1b);	// a conflict, its hatch and its outline

QColor withAlpha(QColor colour, double alpha) {
	colour.setAlphaF(static_cast<float>(alpha));
	return colour;
}

// A hatch: the neutral fill of a blocking time under `fill`, crossed by lines of `line` 0.55 px wide at 45 degrees, up to
// the right, and also down to the right when `cross` is set. The tile is 7 px square at two pixels per pixel, which puts
// the lines 4.9 px apart.
QBrush hatch(const QColor& fill, const QColor& line, bool cross) {
	constexpr double ratio = 2;
	constexpr double size = 7;
	QImage tile(static_cast<int>(size * ratio), static_cast<int>(size * ratio), QImage::Format_ARGB32_Premultiplied);
	tile.setDevicePixelRatio(ratio);
	tile.fill(Qt::transparent);
	QPainter painter(&tile);
	painter.setRenderHint(QPainter::Antialiasing);
	painter.fillRect(QRectF(0, 0, size, size), withAlpha(kNeutral, 0.10));
	painter.fillRect(QRectF(0, 0, size, size), fill);
	painter.setPen(QPen(line, 0.55));
	// Each line and its copies one tile to either side, so that the hatch runs on across the tiles.
	for (const double shift : {-size, 0.0, size}) {
		painter.drawLine(QPointF(shift, size), QPointF(shift + size, 0));
		if (cross) painter.drawLine(QPointF(shift, 0), QPointF(shift + size, size));
	}
	painter.end();
	return QBrush(tile);
}
} // namespace

void styleBlockingTime(QAreaSeries* fill, QLineSeries* outline, BlockingTimeKind kind) {
	QBrush brush(withAlpha(kNeutral, 0.10));
	QPen pen(kNeutral, 1.4);
	QPen keyPen(withAlpha(kNeutral, 0.75), 1.4);
	QString name = QStringLiteral("Blocking time");
	if (kind == BlockingTimeKind::CriticalBlock) {
		brush = hatch(withAlpha(kAmber, 0.42), withAlpha(kAmberBrown, 0.85), false);
		pen = keyPen = QPen(kAmberBrown, 1.3);
		name = QStringLiteral("Critical block");
	} else if (kind == BlockingTimeKind::Conflict) {
		brush = hatch(withAlpha(kConflict, 0.14), withAlpha(kConflict, 0.9), true);
		pen = keyPen = QPen(kConflict, 1.4);
		name = QStringLiteral("Conflict");
	}
	// The outline of an ordinary blocking time takes the colour of its train, its fill stays neutral.
	const bool ownColour = kind != BlockingTimeKind::Ordinary;
	if (fill) {
		fill->setBrush(brush);
		fill->setPen(Qt::NoPen);
		SeriesMeta fillMeta = seriesMeta(fill);
		fillMeta.keyKind = name;
		fillMeta.ownColour = true;
		describeSeries(fill, fillMeta);
	}
	outline->setPen(pen);
	SeriesMeta outlineMeta = seriesMeta(outline);
	outlineMeta.keyKind = name;
	outlineMeta.ownColour = ownColour;
	outlineMeta.keyPen = keyPen;
	describeSeries(outline, outlineMeta);
}

namespace {

QColor blendRgb(const QColor& a, const QColor& b, double t) {
	const double u = std::clamp(t, 0.0, 1.0);
	const auto mix = [u](int from, int to) {
		return static_cast<int>(std::lround(from + (to - from) * u));
	};
	return QColor(mix(a.red(), b.red()), mix(a.green(), b.green()), mix(a.blue(), b.blue()));
}

QColor threeStopRamp(const QColor& low, const QColor& mid, const QColor& high, double t) {
	const double u = std::clamp(t, 0.0, 1.0);
	if (u <= 0.5)
		return blendRgb(low, mid, u * 2.0);
	return blendRgb(mid, high, (u - 0.5) * 2.0);
}

// The neutral colour of a train segment whose passenger capacity is zero or unknown.
QColor passengerLoadNoCapacityColour(bool darkBackground) {
	return darkBackground ? QColor(0x9a, 0xa6, 0xb0) : QColor(0x8a, 0x97, 0xa1);
}

} // namespace

void styleMarginPart(QAreaSeries* fill, QLineSeries* outline, MarginPart part, bool darkBackground) {
	enum class Pattern { Plain,
		Hatch,
		Cross };
	struct Look {
		QColor colour;
		Pattern pattern;
	};
	// The colours keep apart for colour-blind readers. Two parts with the same pattern lie on each other only where the part between
	// them is 0, and there their outlines separate them.
	const auto look = [part]() -> Look {
		switch (part) {
			case MarginPart::PositionError: return {kPalette[2], Pattern::Hatch};
			case MarginPart::CommunicationDelay: return {kPalette[1], Pattern::Cross};
			case MarginPart::ControlDelay: return {kPalette[3], Pattern::Plain};
			case MarginPart::SpeedDependent: return {kPalette[5], Pattern::Hatch};
			case MarginPart::Braking: return {kPalette[4], Pattern::Cross};
			case MarginPart::Constant: break;
		}
		return {kNeutral, Pattern::Plain};
	}();
	const QColor colour = darkBackground ? blendRgb(look.colour, Qt::white, 0.35) : look.colour;
	const QColor area = withAlpha(colour, 0.22);
	fill->setBrush(look.pattern == Pattern::Plain ? QBrush(area) : hatch(area, withAlpha(colour, 0.85), look.pattern == Pattern::Cross));
	fill->setPen(Qt::NoPen);
	outline->setPen(QPen(colour, 1.4));
	for (QAbstractSeries* series : {static_cast<QAbstractSeries*>(fill), static_cast<QAbstractSeries*>(outline)}) {
		SeriesMeta meta = seriesMeta(series);
		meta.ownColour = true;
		describeSeries(series, meta);
	}
}

bool isDarkBackground(const QPalette& palette) {
	return palette.color(QPalette::Base).lightness() < 128;
}

double clampedCrowdingThreshold(double threshold) {
	return std::isfinite(threshold) ? std::clamp(threshold, 0.0, 1.0) : kDefaultPassengerOnboardCrowdingThreshold;
}

QColor passengerLoadColour(double occupancyRate, double crowdingThreshold, bool darkBackground) {
	if (!std::isfinite(occupancyRate) || occupancyRate < 0.0)
		return passengerLoadNoCapacityColour(darkBackground);
	const double threshold = clampedCrowdingThreshold(crowdingThreshold);
	const double rate = std::clamp(occupancyRate, 0.0, 1.0);
	if (rate <= threshold) {
		const double u = threshold > 0.0 ? std::clamp(rate / threshold, 0.0, 1.0) : 0.0;
		if (darkBackground)
			return threeStopRamp(QColor(0x58, 0x78, 0x98), QColor(0x5a, 0x9b, 0xd4), QColor(0x78, 0xbe, 0xff), u);
		return threeStopRamp(QColor(0x7e, 0xa9, 0xce), QColor(0x42, 0x84, 0xbd), QColor(0x1e, 0x5a, 0x96), u);
	}
	const double span = 1.0 - threshold;
	const double u = span > 0.0 ? std::clamp((rate - threshold) / span, 0.0, 1.0) : 1.0;
	if (darkBackground)
		return threeStopRamp(QColor(0xf2, 0xa6, 0x38), QColor(0xf2, 0x6b, 0x4e), QColor(0xf4, 0x4b, 0x82), u);
	return threeStopRamp(QColor(0xe0, 0x8b, 0x1b), QColor(0xc9, 0x3b, 0x2b), QColor(0x7a, 0x0e, 0x3b), u);
}

double passengerLoadLineWidth(double occupancyRate, double crowdingThreshold) {
	if (!std::isfinite(occupancyRate) || occupancyRate < 0.0)
		return 2.0;
	const double threshold = clampedCrowdingThreshold(crowdingThreshold);
	if (occupancyRate >= 1.0)
		return 4.5;
	if (occupancyRate > threshold)
		return 4.0;
	return 2.5;
}
