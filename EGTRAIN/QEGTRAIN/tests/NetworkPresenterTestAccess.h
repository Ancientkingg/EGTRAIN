#ifndef NETWORKPRESENTERTESTACCESS_H
#define NETWORKPRESENTERTESTACCESS_H

#include "graphics/NetworkPresenter.h"
#include "graphics/items/SignalItem.h"

#include <QStringList>

#include <map>

// The friend of NetworkPresenter for the tests of the canvas and the scripted GUI runs. It holds what no product code
// reads: the registries that only the presenter uses, and the writes with which a test puts items in them. The
// functions take a const or a non-const presenter and return the field with the same constness.
class NetworkPresenterTestAccess {
public:
	template <typename Presenter>
	static auto& allTrains(Presenter& presenter) { return presenter.allTrains; }
	template <typename Presenter>
	static auto& trainBadges(Presenter& presenter) { return presenter.m_trainBadges; }
	template <typename Presenter>
	static auto& allSignals(Presenter& presenter) { return presenter.allSignals; }
	template <typename Presenter>
	static auto& signalsByAheadId(Presenter& presenter) { return presenter.m_signalsByAheadId; }
	template <typename Presenter>
	static auto& signalDecorations(Presenter& presenter) { return presenter.m_signalDecorations; }
	template <typename Presenter>
	static auto& allArcs(Presenter& presenter) { return presenter.allArcs; }
	template <typename Presenter>
	static auto& tracksBySectionId(Presenter& presenter) { return presenter.m_tracksBySectionId; }
	template <typename Presenter>
	static auto& arcsByStart(Presenter& presenter) { return presenter.m_arcsByStart; }
	template <typename Presenter>
	static auto& connectionsByTracks(Presenter& presenter) { return presenter.m_connectionsByTracks; }
	template <typename Presenter>
	static auto& activeTrackItems(Presenter& presenter) { return presenter.m_activeTrackItems; }
	template <typename Presenter>
	static auto& occupiedConnections(Presenter& presenter) { return presenter.m_occupiedConnections; }
	template <typename Presenter>
	static auto& allPlatforms(Presenter& presenter) { return presenter.allPlatforms; }
	template <typename Presenter>
	static auto& stationOverlays(Presenter& presenter) { return presenter.m_stationOverlays; }
	template <typename Presenter>
	static auto& stationDecorations(Presenter& presenter) { return presenter.m_stationDecorations; }
	template <typename Presenter>
	static auto& stationLabels(Presenter& presenter) { return presenter.m_stationLabels; }
	template <typename Presenter>
	static auto& stationPictures(Presenter& presenter) { return presenter.m_stationPictures; }
	template <typename Presenter>
	static auto& stationTrackSpacing(Presenter& presenter) { return presenter.m_stationTrackSpacing; }
	template <typename Presenter>
	static auto& vcMessageItems(Presenter& presenter) { return presenter.m_vcMessageItems; }
	template <typename Presenter>
	static auto& trainPaxItem(Presenter& presenter) { return presenter.trainPaxItem; }
	template <typename Presenter>
	static auto& trainPaxInfoItem(Presenter& presenter) { return presenter.trainPaxInfoItem; }
	template <typename Presenter>
	static auto& paxIconItem(Presenter& presenter) { return presenter.paxIconItem; }
	template <typename Presenter>
	static auto& paxIconInfoItem(Presenter& presenter) { return presenter.paxIconInfoItem; }
	template <typename Presenter>
	static auto& effect(Presenter& presenter) { return presenter.effect; }
	template <typename Presenter>
	static auto& inspectedSignal(Presenter& presenter) { return presenter.m_inspectedSignal; }
	template <typename Presenter>
	static auto& trackPreview(Presenter& presenter) { return presenter.m_cachedTrackPreview; }
	template <typename Presenter>
	static auto& stationCounts(Presenter& presenter) { return presenter.m_stationCounts; }
	template <typename Presenter>
	static auto& view(Presenter& presenter) { return presenter.m_view; }
	template <typename Presenter>
	static auto& passengerPixmap(Presenter& presenter) { return presenter.m_passengerFigures[0][PassengerWait::FirstPlan]; }
	template <typename Presenter>
	static auto& stationLayerVisible(Presenter& presenter) { return presenter.m_stationLayerVisible; }
	template <typename Presenter>
	static auto& stationNamesVisible(Presenter& presenter) { return presenter.m_stationNamesVisible; }
	template <typename Presenter>
	static auto& passengerLayerVisible(Presenter& presenter) { return presenter.m_passengerLayerVisible; }

	static void setStationNearLook(NetworkPresenter& presenter, bool nearLook) { presenter.setStationNearLook(nearLook); }
	static void applyPlatformVisibility(NetworkPresenter& presenter) { presenter.applyPlatformVisibility(); }

	// What stands at each border between two sections of a network of one track, by its chainage: the signal that faces left
	// and the one that faces right, each a "head", a "board", a "failed" head or "none", such as "4 km: head, board". A
	// signal whose post does not show with it is marked "without its post" or "leaves its post".
	static QStringList borderMarks(const NetworkPresenter& presenter) {
		std::map<double, QStringList> marks;
		for (const QGraphicsItem* item : presenter.m_signalDecorations) {
			const auto* signal = qgraphicsitem_cast<const SignalItem*>(item);
			if (!signal)
				continue;
			QString mark = signal->shownMark() == SignalMark::MarkerBoard ? "board" : signal->failed() ? "failed"
																									   : "head";
			if (!signal->isVisible())
				mark = "none";
			if (!signal->post || signal->post->isVisible() != signal->isVisible())
				mark += signal->isVisible() ? " without its post" : " leaves its post";
			QStringList& border = marks[signal->X];
			if (signal->reversedDirection)
				border.prepend(mark);
			else
				border.append(mark);
		}
		QStringList lines;
		for (const auto& [km, border] : marks)
			lines << QString("%1 km: %2").arg(km).arg(border.join(", "));
		return lines;
	}

	// How many strokes across the track show at the borders between two sections, one for each signal.
	static int shownTicks(const NetworkPresenter& presenter) {
		int ticks = 0;
		for (const QGraphicsItem* item : presenter.m_signalDecorations)
			ticks += item->isVisible() && !qgraphicsitem_cast<const SignalItem*>(item);
		for (const QGraphicsItem* item : presenter.m_signalDecorations)
			if (const auto* signal = qgraphicsitem_cast<const SignalItem*>(item); signal && signal->post)
				ticks -= signal->post->isVisible();
		return ticks;
	}
};

using PresenterAccess = NetworkPresenterTestAccess;

#endif // NETWORKPRESENTERTESTACCESS_H
