#ifndef NETWORKPRESENTER_H
#define NETWORKPRESENTER_H

#include <QElapsedTimer>
#include <QGraphicsScene>
#include <QLineF>
#include <QList>
#include <QMap>
#include <QPen>
#include <QPixmap>
#include <QPointF>
#include <QPointer>
#include <QPolygonF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <array>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "simulation/GuiSimulationSnapshot.h"
#include "graphics/NetworkView.h"
#include "graphics/items/HighlightEffect.h"
#include "graphics/items/PassengerItem.h"
#include "graphics/items/TrackOverlayItem.h"
#include "scene/SectionLabels.h"
#include "scene/TrackPreview.h"

class Arc;
class ConnectionItem;
class Connections;
class NetworkMarkItem;
class Node;
class PassengerItem;
class PlatformItem;
class QGraphicsItem;
class QGraphicsItemGroup;
class QGraphicsPathItem;
class QGraphicsSimpleTextItem;
class QGraphicsPixmapItem;
class RuntimeGeometrySource;
class Section;
class SignalItem;
class StationCalloutItem;
struct StationCalloutContent;
class StationOverlayItem;
class TrackLineItem;
class TrainBadgeItem;
class TrainBodyItem;
class TrainItemGroup;
struct GuiPassengerState;
struct GuiPlatformState;
struct GuiSignalState;
struct SceneIncident;
struct SceneModel;
struct SceneSectionDescriptor;
struct SceneSectionInventory;
struct SceneStationView;
struct StationVisual;

/// Draws the track preview and the items of a run on the network canvas and keeps track of the items on
/// it. The scene owns every item; the lists, maps and pointers of the class only observe them and are never
/// used to delete one. Only this class fills them: callers read them through const getters and change them through
/// named actions.
///
/// clear() deletes every item of the scene and then forgets all the pointers to them. A pointer
/// that stays after the scene is cleared would dangle, so the registries belong with the code that
/// clears the scene.
///
/// Positions and sizes are in scene units. The preview puts a track line at the normalized coordinates
/// of the track preview. A run without the preview puts it between its stations, which are projected
/// from their latitude and longitude or else placed at their position in kilometres times 1000. A track
/// line in a region of fewer than two stations is at its position in kilometres times 1000. A scene unit
/// therefore has no fixed length in metres. A train is given by its index in the run.
class NetworkPresenter {
public:
	/// What the preview needs to know besides the model.
	struct PreviewOptions {
		/// The facet of the row that the infrastructure panel selects, one of InfrastructurePanel::facetKeys(), such as
		/// "tracks" or "station_boundaries". Empty without one.
		std::string selectedFacet;
		/// The id of that row; for a platform the station id and the platform id with a newline between them, and for a
		/// block dependency, a single-track restriction or a station boundary, which have no id, the row number. Empty
		/// without one.
		std::string selectedId;
		/// For a route, the index into SceneRoute::blocks of the section chosen under Route sections; -1 without one.
		int selectedRouteSection = -1;
		/// The model generation (SceneDocument::modelGeneration()) of the model that is drawn; none when the caller does
		/// not know it. markPreviewSelection() marks only on a preview drawn from the same generation.
		std::optional<quint64> modelGeneration;
	};

	/// What showPreview drew.
	struct PreviewOutcome {
		/// The model has track lines to preview.
		bool available = false;
		/// The number of track lines that have a drawable shape: at least two points, all finite.
		int trackLines = 0;
		/// The view was fitted to the drawn track lines.
		bool fitted = false;
	};

	/// What a snapshot is a step of.
	enum class Playback {
		Live,  ///< the run that is being simulated
		Replay ///< the replay of a finished run
	};

	/// The parts of a frame that are not on the canvas: the follow camera, the legend and the signal inspector.
	/// apply() calls them at the points of a frame where they belong. Without a host no train is selected or followed.
	class FrameHost {
	public:
		virtual ~FrameHost() = default;

		/// The overlay of the train is drawn in full, because the train is selected or followed.
		virtual bool isTrainOverlayPromoted(int train) const = 0;
		/// A train of the snapshot is about to be updated. The frame can be one in which the train has already left.
		virtual void trainWillUpdate(int train) = 0;
		/// The train has the place and the shape of the frame; center is trainCenter() of the train: where it is
		/// drawn now, on its way to the place of the frame in a live run, or at that place. Tells whether this moved
		/// the camera to the train.
		virtual bool trainPlaced(int train, const QPointF& center) = 0;
		/// A step of the motion of a live train whose overlay is promoted moved it; center is trainCenter() of the
		/// train as it is drawn now.
		virtual void trainMoved(int train, const QPointF& center) = 0;
		/// The train has left the network and is hidden.
		virtual void trainHidden(int train) = 0;
		/// The train was added to the canvas; firstLiveTrain is true for the first train of a live run.
		/// Tells whether this moved the camera to the train.
		virtual bool trainAdded(int train, bool firstLiveTrain) = 0;
		/// The signals show the aspects of the frame.
		virtual void signalsApplied() = 0;
		/// Every train has been updated. anyAdded tells whether a train was added, cameraMoved whether the
		/// camera moved to the followed train.
		virtual void trainsApplied(bool anyAdded, bool cameraMoved) = 0;
		/// Something that has a row in the map key appeared on the canvas or left it: an active track stretch overlay, or
		/// the head of a failed signal where no light signal stands.
		virtual void legendChanged() {}
	};

	/// Draws on scene and fits view, which may be null. The presenter owns neither and holds both through
	/// QPointer.
	NetworkPresenter(QGraphicsScene* scene, NetworkView* view);
	/// Stops the motion of the trains.
	~NetworkPresenter();

	/// Sets who takes the parts of a frame that are not on the canvas. The presenter does not own the host.
	/// Null restores a host that selects and follows nothing.
	void setFrameHost(FrameHost* host);

	/// Stops the motion of the trains, deletes every item of the scene and empties every registry. The
	/// signal under inspection is forgotten first, so nothing reads it while the scene deletes its items.
	void clear();

	/// Sets where the items of a run take the infrastructure from, and takes ownership of it. Without a
	/// source nothing of a run is drawn.
	void setGeometrySource(std::unique_ptr<RuntimeGeometrySource> source);
	/// What the events of a passenger say about its journey at the displayed step, by the ID of the passenger, or none.
	using PassengerJourneyLookup = std::function<std::optional<PassengerJourneyNote>(const std::string& id)>;
	/// Sets where the details of a passenger take its journey from, and what to call when the details close. Without a lookup,
	/// they show what the snapshot lists.
	void setPassengerJourneyLookup(PassengerJourneyLookup lookup, std::function<void()> closed = {}) {
		m_passengerJourney = std::move(lookup);
		m_passengerJourneyClosed = std::move(closed);
	}

	/// Lays out the stations of the run and draws its connections, track lines, nodes, station
	/// overlays, platforms and signals on the scene, which holds no item. It then indexes the signals
	/// and the track lines. The caller clears the scene first. A drawn item points to its arc, node
	/// or connection in the source, which therefore keeps them until the next clear(). The caller also
	/// keeps sceneModel until then: the trains that apply() adds take their service colour from it.
	void showRuntime(const SceneModel& sceneModel);

	/// Shows one step of a run: the signal aspects and the trains, and with the passenger GUI the platforms and the
	/// passenger information. The signals, the track lines and the platforms of the run are on the canvas by showRuntime.
	void apply(const GuiSimulationSnapshot& snapshot, Playback playback);

	/// Adds, moves and hides the trains of the snapshot at step t, in seconds from the start of the run, and shows on the
	/// track lines and the connections the state of the sections and which of them the trains occupy. apply() does this; it
	/// is public so that the trains can be updated alone.
	///
	/// A live train glides along its route at an even speed from where it is drawn to its new place, drawn wagon by
	/// wagon where it is at the moment, as getTrainPolygon() draws it at an update, with its badge and its callouts.
	/// The glide lasts several recent update intervals, up to a bound, so that the next update, which starts the next
	/// glide from where the train is then drawn, gives it a speed close to the one before, also when the updates come
	/// unevenly or bring uneven steps of simulated time; the speed still changes a little at each update. An update
	/// does not move a train on its way that the last step drew: the next glide starts where that step drew it, at the
	/// time of that step, so that on screen only the steps of stepTrains() move it, each as far as the time since the
	/// step before. A train that the last step did not draw, as when the event loop is busy or the train is far
	/// outside the visible scene, goes on from where its glide is at the update. The train trails its newest
	/// place by a few updates. At the highest speeds that is a long way, so the occupied track and the signal aspects,
	/// which show the newest state, can run well ahead of the drawn train. An update that leaves the train at its place
	/// keeps the glide that runs, and without a new update, as at a pause, the train also goes on to that place; it
	/// stops there when the glide ends. A train that has just appeared, has another route or direction, runs backwards,
	/// or has moved further than the visible view since its last update is placed at once. So is every train of a
	/// replay, unless setReplayGlideMs() is above 0: then a replay train glides under the same rules, over that time, and
	/// the motion timer runs for it.
	void updateTrainPosition(const GuiSimulationSnapshot& snapshot, int t, Playback playback);

	/// The glide of a replay train from one step of Play to the next, in milliseconds; 0 places every replay train at once,
	/// as a seek does.
	void setReplayGlideMs(qint64 ms);

	/// Moves every train that is in motion to where it is at the moment, and tells the host where a promoted one
	/// is drawn. A train far outside the visible scene is drawn again only at the next update or when it stops. A
	/// timer of the presenter calls it about once a frame while a train moves, at a pace that the updates do not
	/// change. A live update does not move a train on its way that the last step drew; a test calls it with the clock
	/// of setClock().
	void stepTrains();
	/// Whether the train moves towards the place of its last update, so that stepTrains() still moves it.
	bool trainMoving(int train) const;
	/// Whether a train moves.
	bool trainsMoving() const;

	/// A clock that returns a time in milliseconds.
	using Clock = std::function<qint64()>;
	/// Replaces the millisecond clock of the motion of the trains and of the time between live updates. An empty
	/// function restores the real clock. What was measured on the old clock is forgotten, and every train goes to the
	/// place of its last update at the next step.
	void setClock(Clock clock);

	/// Brings the passenger information of the selected train up to date, or hides it while the passenger layer is
	/// hidden.
	void updateTrainPaxInfo();
	/// Brings the passenger information of the selected passenger icon up to date, or hides it while the passenger layer
	/// is hidden; it goes when the icon has gone. The snapshot gives the details of the passenger and can be null. When
	/// the passenger layer is shown after steps were applied while it was hidden, the snapshot also brings the platforms
	/// up to date.
	void updatePaxIconInfo(const GuiSimulationSnapshot* snapshot, Playback playback);
	/// Deletes the passenger information of the selected train. The train stays selected.
	void removeTrainPaxInfoIcon();
	/// Deletes the passenger information of the selected passenger icon. The icon stays selected.
	void removePaxInfoIcon();

	/// Sets every track line and connection back to the free state.
	void clearOperationalTrackStates();

	/// Stops the motion of one train: it stays where it is drawn, and the next update places it at once.
	void stopTrainAnimation(int train);
	/// Stops the motion of every train as stopTrainAnimation() does.
	void stopTrainAnimations();

	/// Whether the platforms show the figures of their passengers and the "+N" chips instead of the counts: the
	/// passengers on the platforms show (platformPassengersVisible()) and a figure is at least 18 pixels high on the screen.
	bool paxFiguresVisible() const;

	/// The line of the preview that the track line with this index in the run is drawn on, or null.
	const TrackPreviewLine* cachedTrackLine(int track) const;
	/// The id in the scene of the track line with this index in the run; empty when the run has none for it.
	std::string sceneTrackId(int track) const;

	/// Adds a train of the run with train.wagonCount + 1 bodies of equal length, the first at the head, and its badge
	/// at its centre, as trainCenter() finds it. The train is promoted when it is selected or followed.
	void paintTrain(const GuiTrainState& train, const SceneModel& sceneModel, bool promoted);
	/// The train group of the run with this index, or null.
	TrainItemGroup* trainGroup(int train) const;
	/// The centre of the train as it is drawn, in scene coordinates: the centre of the drawn track under the part of the
	/// train that is on its route, each piece of track weighted by its drawn length, or the centre of its bodies when it
	/// has no place on its route. Where the track under the train bends, that centre lies inside the bend, off the track.
	/// It moves with the train without a jump, also where the drawn track under it steps from one track to another
	/// between two sections. A null point for a train that is not on the canvas.
	QPointF trainCenter(int train) const;

	/// Gives each body of the list the shape of its wagon at the present position of the train, and
	/// tells whether one of them has a shape.
	bool getTrainPolygonItemList(QList<TrainBodyItem*>* trainPolygonItemList, const GuiTrainState& train);

	/// The shape, in scene coordinates, of one body of a train, counted from 0 at the head: the drawn track under the
	/// part of the wagon that is on its route, stroked at the width of a body with flat ends and mitred corners. Its
	/// corners run from the front of the body along its right side to the back and along its left side back to the
	/// front, so the first and the last are the corners of the front. The polygon stays empty when the train has no
	/// route, the wagon has no position or no part on its route, or the track under it is not drawn.
	void getTrainPolygon(QPolygonF* trainPolygon, int wagon, const GuiTrainState& train);

	/// Adds the square of a station node of a track line, centred on coord. size is its side in scene
	/// units, times the presentation scale when the track line has a line in the preview. The item points
	/// to node, which belongs to the run. The node is darker at the end of a line when its platform
	/// is known.
	void paintStationNode(QPointF coord, int size, int track, const Node* node, bool lineEnd);

	/// Shows the passengers on board above the front of a train, or below it when they would reach above the view, and
	/// selects the train. A train without a shape shows none, and the passenger information is deleted. The group of the
	/// information is made once and then reused.
	void paintTrainPassengerInfo(TrainItemGroup* trainItem);
	/// Shows the details of a passenger in words above its icon, or below it when they would reach above the view, and
	/// selects the icon. A passenger on a platform waits at it, such as "Waiting at Guingamp, platform 2", one on a train
	/// is on board, and one outside the network has arrived. The next train and destination come from the snapshot, else from
	/// the journey lookup, which also gives the latest event; a replay without one says that the journey is not shown. The
	/// group of the details is made once and then reused.
	void paintPassengerInfoIcon(PassengerItem* paxItem, const GuiPassengerState& passenger, bool replayActive);
	/// Shows the message of a virtual coupling above a train, in a group that is made once for the train.
	void paintVCouplingMsg(TrainItemGroup* trainItem, const std::string& message);

	/// Draws the track lines, the connections, the nodes, the station overlays and the signals of the
	/// model on the scene, which holds no item, and fits the view to them. The caller clears the
	/// scene first.
	PreviewOutcome showPreview(const SceneModel& sceneModel);
	/// The same, and marks the row of the infrastructure panel that options selects (see markPreviewSelection()).
	PreviewOutcome showPreview(const SceneModel& sceneModel, const PreviewOptions& options);
	/// Marks the row of the infrastructure panel that options selects on the preview that is shown, in place of the mark
	/// of the row before, and leaves the rest of the scene and the view as they are. A view that shows no part of the
	/// new mark is centred on the point of the mark nearest to its centre, at the same zoom. The mark of each kind of
	/// row: the whole drawn track of a track, a ring around a node, the line between its ends for an arc and a
	/// connection, the course of its section for a block (previewSectionCourse()), rings on the station mark and the
	/// squares of the platform nodes of a station, rings on the squares and halos on the bars of a platform, the
	/// courses of the sections of a route in travel order with a disc at its start and an arrowhead at its end when its
	/// direction is known, rings on the heads or the marker boards of a signal or the course of its section where none
	/// stands, the kilometres of a signalling area on its track or on every track, and the courses of the sections that a
	/// single-track restriction, a station boundary or a block dependency names; for a single-track restriction also the
	/// block sections between its start and its end. The section chosen under Route sections is drawn over the route in the
	/// second colour. Returns false and changes nothing when no preview is shown or options has no model generation or
	/// another one than the preview: the caller draws the preview again. A hidden mark (setSelectionMarkShown()) leaves the
	/// view as it is.
	bool markPreviewSelection(const SceneModel& sceneModel, const PreviewOptions& options);
	/// The scene shows a preview with track lines: showPreview() drew one and neither clear() nor showRuntime() ran since.
	bool previewShown() const { return m_previewShown; }
	/// The mark of the selected row of the infrastructure panel; null without one.
	const NetworkMarkItem* selectionMark() const { return m_selectionMark; }
	/// Shows or hides the mark of the selected row, the one that is placed now and the ones that are placed later, and
	/// leaves the rest of the scene and the view as they are. A hidden mark keeps its row, so showing it again draws the
	/// same mark. The mark is shown until this hides it.
	void setSelectionMarkShown(bool shown);
	/// The mark of the selected row is shown (setSelectionMarkShown()).
	bool selectionMarkShown() const { return m_selectionMarkShown; }
	/// Marks block sections of the run that the canvas shows, such as the stretch of a scope dialog or a block of a
	/// blocking time window: the courses of sectionIds on the track preview that the run is drawn on
	/// (previewSectionCourses()) as the band of a NetworkMarkItem, and the courses of emphasisIds as its emphasis. The ids
	/// are runtime section ids of the scene of the run. The mark replaces the one of the call before; it goes when no id
	/// has a course. The view, the follow camera and the rest of the scene stay as they are. Does nothing without a run;
	/// clear() removes the mark.
	void markRunSections(const QStringList& sectionIds, const QStringList& emphasisIds);
	/// The mark of markRunSections(); null without one.
	const NetworkMarkItem* runSectionMark() const { return m_runSectionMark; }

	/// Draws a stretch overlay (hatched band along the track and midpoint marker) for the given section references
	/// in style with label and optional tooltip (defaults to label), for track closures and speed restrictions. Returns the
	/// created band item, or null when no section has
	/// drawable geometry. The scene owns the items; clearTrackOverlays(style) and clear() remove them.
	TrackOverlayItem* drawSectionOverlay(const std::vector<std::string>& sections, TrackOverlayStyle style,
		const QString& label, const QString& toolTip = QString(), const SceneSectionInventory* inventory = nullptr);
	/// Removes all runtime stretch overlays of style added by drawSectionOverlay() or apply().
	void clearTrackOverlays(TrackOverlayStyle style);
	/// Marks the selected track closure or speed restriction from the Scenarios editor on the track preview canvas.
	/// Does nothing while a run or replay is shown; passing null or another incident type clears the preview overlay.
	void setSelectedClosureOverlay(const SceneModel& sceneModel, const SceneIncident* closure);
	/// Removes the Scenarios editor preview overlay for a selected track closure or speed restriction.
	void clearSelectedClosureOverlay();
	/// Shows which signals fail in incidents, the ones of a scenario, on the track preview: the signals of a section with a
	/// signal failure show the head of a failed signal in place of a marker board, or where no signal stands. A signal head
	/// keeps its look. Does nothing while a run or replay is shown.
	void showPlannedSignalFailures(const SceneModel& sceneModel, const std::vector<SceneIncident>& incidents);
	/// True when any runtime or editor-selected track overlay is currently drawn on the canvas.
	bool hasTrackOverlays() const;
	/// True when any runtime or editor-selected track overlay of style is currently drawn on the canvas.
	bool hasTrackOverlay(TrackOverlayStyle style) const;
	/// The runtime track overlay bands of style currently drawn on the canvas.
	const QList<TrackOverlayItem*>& trackOverlays(TrackOverlayStyle style) const;
	/// The runtime track overlay markers of style currently drawn on the canvas.
	const QList<TrackOverlayMarkerItem*>& trackOverlayMarkers(TrackOverlayStyle style) const;
	/// The editor-selected track closure or speed restriction overlay band, or null.
	const TrackOverlayItem* selectedClosureOverlay() const { return m_selectedClosureOverlay; }
	/// The editor-selected track closure or speed restriction overlay marker, or null.
	const TrackOverlayMarkerItem* selectedClosureMarker() const { return m_selectedClosureMarker; }

	/// Formats a track closure period such as "Closed 09:00 to 11:30" using the scene baseTime ("HH:MM:SS"),
	/// or seconds if baseTime is absent or invalid.
	static QString formatTrackClosurePeriod(const std::string& baseTime, double startSeconds, double endSeconds);
	/// Formats the hover tooltip for a track closure: incident id, period and closed section labels. With a maxSpeedKmh, also
	/// one that is not valid, it is the tooltip of a speed restriction, such as "Speed restriction r1", "40 km/h from 09:00 to
	/// 11:30" and the section labels.
	static QString formatTrackClosureToolTip(const std::string& id, const std::vector<std::string>& sectionIds,
		const SceneSectionLabels& labels, const std::string& baseTime, double startSeconds, double endSeconds,
		std::optional<double> maxSpeedKmh = std::nullopt);
	/// The label of a speed restriction on the canvas and in its marker, such as "40 km/h".
	static QString formatSpeedRestrictionLabel(double maxSpeedKmh);

	/// Forgets the fit and the selection of the last preview; the preview itself stays.
	void resetPreviewFit();

	/// How the view fits the preview.
	struct PreviewFit {
		/// The scene rectangle, margins included, that the view fits the preview to; empty without one.
		QRectF bounds;
		/// The point of the drawn track lines nearest to the centre of the preview, in scene coordinates.
		QPointF zoomFocus;
	};
	/// The fit of the last preview.
	PreviewFit previewFit() const { return {m_previewFitBounds, m_previewZoomFocus}; }
	/// Puts back a fit that previewFit() returned, after a clear that the view of a run must not see.
	void restorePreviewFit(const PreviewFit& fit);
	/// The preview that the scene shows.
	const TrackPreviewResult& trackPreview() const { return m_cachedTrackPreview; }
	/// The preview shows the mark of a selected track.
	bool previewHasSelectedTrack() const { return m_previewHasSelectedTrack && m_selectionMarkShown; }

	/// The canvas shows something that clear() has to remove: an item that a registry holds, or a train in motion. A
	/// preview of track lines alone is not such content.
	bool hasContent() const;
	/// The train groups of the run, in the order in which they were added.
	const QList<TrainItemGroup*>& runTrains() const { return allTrains; }
	/// The signals of the run, also the ones that show nothing (SignalItem::shownMark()).
	const QList<SignalItem*>& runSignals() const { return allSignals; }
	/// What the signals of the preview or of the run show, for the rows of the map key.
	struct SignalMarks {
		bool heads = false;		   ///< Signal heads that can show an aspect.
		bool markerBoards = false; ///< Marker boards.
		bool failures = false;	   ///< Heads of failed signals where the level puts a marker board or no signal.
	};
	/// The kinds of signals on the canvas, also while the signal layer is hidden.
	SignalMarks signalMarks() const;
	/// The station overlays of the preview and of the run.
	const QList<StationOverlayItem*>& stationOverlays() const { return m_stationOverlays; }

	/// Shows or hides the station layer: the overlays, their pictures and their names.
	void setStationLayerVisible(bool visible);
	/// Shows or hides the station names.
	void setStationNamesVisible(bool visible);
	/// Shows or hides the train layer. Shown, a train and its badge appear when present tells that the train has a place
	/// at the step on the canvas.
	void setTrainLayerVisible(bool visible, const std::function<bool(const TrainItemGroup&)>& present);
	/// The train layer is shown.
	bool trainLayerVisible() const { return m_trainLayerVisible; }
	/// Shows or hides the speed on the badges of the trains.
	void setTrainSpeedLabelsVisible(bool visible);
	/// Tells the presenter whether the case has passengers. The badges of the trains show the passengers on board only
	/// for a case that has passengers, while the passenger layer is on. A new presenter assumes no passengers.
	void setCaseHasPassengers(bool hasPassengers);
	/// The load of a train as text: "212 / 600" for 212 passengers on board and a capacity of 600, and "212" for a capacity
	/// of 0 or less.
	static QString trainLoadText(int onboard, int capacity);
	/// Sets whether the signal layer is shown. updateSignalCues() shows or hides the signals.
	void setSignalLayerVisible(bool visible);
	/// Shows or hides the passenger layer: the passengers on the platforms and the passenger information of the
	/// selected train.
	void setPassengerLayerVisible(bool visible);
	/// The passenger layer is shown.
	bool passengerLayerVisible() const { return m_passengerLayerVisible; }

	/// Brings the station overlays, the highlight and the trains up to the view: each overlay is marked selected as
	/// selected tells and followed when it is followed, the items take the scale of the view, the marks and the platform
	/// bars take the near look when the tracks of a station are far enough apart on screen, the names take their spots
	/// inside what the view shows at Fit where they can (NetworkView::paddedTopologyBounds()), and names that collide go.
	/// Does nothing without a view.
	void updateViewOverlays(const std::function<bool(const StationOverlayItem*)>& selected, const StationOverlayItem* followed);
	/// Shows or hides the signal heads, posts and bases by the signal layer and puts each head back at its anchor.
	void updateSignalCues();
	/// Gives each train badge the look of the zoom of the view, promoted for a train that the frame host promotes. Does
	/// nothing without a view.
	void updateTrainBadges();

	/// Puts the highlight on item, which replaces it on any other item. The item keeps it until it is deleted.
	void setHighlight(QGraphicsItem* item);
	/// Removes the highlight from its item.
	void clearHighlight();
	/// An item has the highlight.
	bool hasHighlight() const { return !effect.isNull(); }

	/// The signal whose details are shown, or null, also for a signal that is no longer on the canvas.
	SignalItem* inspectedSignal() const;
	/// Sets the signal whose details are shown, or none for null.
	void setInspectedSignal(SignalItem* signal);
	/// The track line whose details are shown, or null, also once clear() has removed it.
	const TrackLineItem* inspectedTrack() const { return m_inspectedTrack; }
	/// Sets the track line whose details are shown, or none for null.
	void setInspectedTrack(const TrackLineItem* track) { m_inspectedTrack = track; }
	/// The selected train, or null.
	TrainItemGroup* selectedTrain() const { return trainPaxItem; }
	/// Forgets the selected train. Its passenger information stays until removeTrainPaxInfoIcon().
	void clearSelectedTrain();
	/// The passenger information of the selected train is on the canvas.
	bool hasTrainPaxInfo() const { return trainPaxInfoItem != nullptr; }
	/// Forgets the selected passenger icon. Its information stays until removePaxInfoIcon().
	void clearSelectedPassengerIcon();

	/// Opens the card of the station with this name, filled from snapshot, beside the mark of the station. It does nothing
	/// without a snapshot, without passengers, while the passenger layer is off, or for a name that has no mark. A card that
	/// is open stays open, so that several stations can show theirs at once. apply() keeps the open cards up to date.
	void openStationCallout(const QString& stationName, const GuiSimulationSnapshot* snapshot);
	/// Closes the card of the station, if it is open.
	void closeStationCallout(const QString& stationName);
	/// Closes every card of a station.
	void closeStationCallouts();
	/// The card of the station while it is open, else null.
	StationCalloutItem* stationCallout(const QString& stationName) const;
	/// Sets what a click on "List passengers" in the card of a station calls, with the name of the station. Without it the
	/// cards have no such link.
	void setStationPassengerList(std::function<void(const std::string& station)> list) { m_stationPassengerList = std::move(list); }

	/// Marks the passenger with this ID with a ring in the colour of the selection: around its figure on the platform of
	/// `station` and `platform` while the figures show, else around the bar of that platform, else at the mark of the station.
	/// apply(), updateViewOverlays() and setPassengerLayerVisible() keep the ring in place. An empty ID, a station without a
	/// place on the canvas and the passenger layer off remove it, and clear() forgets the passenger. Returns the centre of the
	/// ring, or nothing without one.
	std::optional<QPointF> markPassenger(const std::string& id, const std::string& station, const std::string& platform);
	/// The ring of markPassenger, or null while there is none.
	const QGraphicsPathItem* passengerMark() const { return m_passengerMark; }


	/// An item that Find offers.
	struct FindTarget {
		/// Its name with its kind and enough context to tell it apart.
		QString label;
		/// The item that a click on it selects.
		QGraphicsItem* item;
		/// The point of the scene to centre on.
		QPointF center;
		/// More text that finds the item without being shown: the section ids and labels of a signal.
		QString keys;
	};
	/// The stations, the signals and the trains on the canvas, sorted by label, each label once. The items belong to
	/// the scene and are only valid until it changes.
	QList<FindTarget> findTargets() const;

	/// The line of the preview with this track id in the scene, or null.
	const TrackPreviewLine* trackLine(const std::string& sceneTrackId) const;
	/// The signal of the preview on this track that protects this section in this direction, or null.
	const TrackPreviewSignal* previewSignal(const std::string& trackId, const std::string& sectionId, bool reversed) const;
	/// The factor from the historical presentation distances to the scene coordinates of the preview; 1 when
	/// the preview does not project every visible line from the authored station views.
	qreal presentationScale() const { return m_cachedTrackPreview.presentationScale; }

	/// Adds the overlay of a station at coord with its picture and name. scale is the item scale of the
	/// picture and the name, and decorationOffset, in scene units, moves only the picture and the name;
	/// the overlay stays at the position of the station. StationOverlayItem::applyViewScale() then places the
	/// picture and the name by the station nodes instead. More platforms rank a name higher when names collide.
	void paintStationOverlay(QPointF coord, const StationVisual& visual, const std::string& sname,
		qreal scale = 1.0, QPointF decorationOffset = QPointF(), int platformCount = 0);
	/// Gives each station overlay the station nodes that belong to it: the nearest overlay with the name of the node. Its
	/// source identities then name them, its picture hangs on the nearest of them, and its mark and area are placed by
	/// them and their platform bars. Then measures the track spacing of the stations. showRuntime() has drawn the items.
	void bindStationOverlaySources();
	/// Gives each station overlay the highest number of drawn track lines and connections that end at a node of it. The
	/// look of a station without a preview follows from it.
	void updateStationOverlayDegrees();

	/// The move in scene units of the picture and the name of a station from its anchor on line: the
	/// stationDecorationOffset() times the presentation scale. On a schematic line, whose points come from the
	/// station views and whose display offset holds its level, the move counts from level 0, as in the original, and
	/// a station with a named offset has its offset in units of track_separation, the spacing of the original levels,
	/// so its picture and name stay between the levels that offset was made for.
	QPointF stationArtworkOffset(const TrackPreviewLine& line, const std::vector<SceneStationView>& views,
		const std::string& stationId, const std::string& name) const;

	// scene item sizes
	/// The factor of the sizes below.
	static constexpr int global_scale = 10;
	/// The diameter of a node and of a signal head in scene units: 20. It was once written as 2.8 times
	/// global_scale with a cast that truncated 2.8 to 2.
	static constexpr int node_size = 2 * global_scale;
	/// The side of the square of a station node in scene units: 40. It was once written as 2.5 times node_size
	/// with a cast that truncated 2.5 to 2.
	static constexpr int station_node_size = 2 * node_size;
	/// The multiple of track_separation by which a run without the preview moves the picture and the name of a
	/// station along the shift of its region; negative puts them on the side opposite the shifted track lines.
	static constexpr int station_name_graphID = -8;
	/// The width in pixels of the cosmetic pens of connections, signal posts and callout lines, and the smallest
	/// width of a track line.
	static constexpr int line_width = 2;
	/// The distance in scene units between two display levels of track lines. Signal posts, train bodies and
	/// callout lines are sized from it.
	static constexpr int track_separation = 15 * global_scale;
	/// The height of a station picture in scene units. A station name uses a font of a fifth of it in pixels,
	/// the labels of platforms and the passenger information a fifteenth.
	static constexpr int station_size = 30 * global_scale;
	/// The factor of the Mercator projection that places a station with a latitude and longitude in a run
	/// without the preview. The projection also uses the width and height of the view in pixels.
	static constexpr int geo_scale = 80000 * global_scale;

private:
	// the tests of the canvas and the scripted GUI runs in tests/e2e
	friend class NetworkPresenterTestAccess;

	// The train groups of the run, in the order in which they were added.
	QList<TrainItemGroup*> allTrains;
	// The badge of each train by train index.
	QMap<int, TrainBadgeItem*> m_trainBadges;

	// The signals of a run.
	QList<SignalItem*> allSignals;
	// The signals of a run by the id of the section ahead of them.
	std::unordered_map<std::string, QList<SignalItem*>> m_signalsByAheadId;
	// The heads, posts and bases of the signals of the preview and of a run.
	QList<QGraphicsItem*> m_signalDecorations;
	// How many signals show the head of a failure where the level puts a marker board or no signal.
	qsizetype m_failedMarks = 0;
	// Shows the head and the post of a signal while it shows a mark and the signal layer is shown, and hides them otherwise.
	void showSignalMark(SignalItem* signal);
	// Starts or ends the failure of a signal, and shows or hides its head and its post with it.
	void setSignalFailed(SignalItem* signal, bool failed);

	// The track lines of a run.
	QList<TrackLineItem*> allArcs;
	// The track lines of each signalling section by section id.
	std::map<std::string, std::vector<TrackLineItem*>> m_tracksBySectionId;
	// The item of each arc by track line index and the X of the start node of the arc in kilometres.
	std::map<std::pair<int, double>, TrackLineItem*> m_arcsByStart;
	// The connections of a run by the indexes of the first and the second track line that they join.
	std::multimap<std::pair<int, int>, ConnectionItem*> m_connectionsByTracks;
	// The track lines whose state is not free.
	std::set<TrackLineItem*> m_activeTrackItems;
	// The connections that are shown as occupied.
	std::set<ConnectionItem*> m_occupiedConnections;

	// The platforms of a run.
	QList<PlatformItem*> allPlatforms;
	// The station overlays of the preview and of a run.
	QList<StationOverlayItem*> m_stationOverlays;
	// Everything that the station layer shows.
	QList<QGraphicsItem*> m_stationDecorations;
	// The station names.
	QList<QGraphicsItem*> m_stationLabels;
	// The picture of each overlay.
	QMap<StationOverlayItem*, QGraphicsPixmapItem*> m_stationPictures;
	// The spacing of the tracks at the stations in scene units, which chooses the look of the station marks:
	// the median, over the stations with two or more station nodes, of the smallest distance between two of
	// their nodes. measureStationTrackSpacing() sets it and clear() resets it to 0.
	qreal m_stationTrackSpacing = 0.0;
	// Measures m_stationTrackSpacing from the node centres of the station marks; track_separation times the
	// presentation scale when no station has two nodes.
	void measureStationTrackSpacing();
	// The station marks are in the near look, in which the platform bars show. setStationNearLook() sets it and clear()
	// resets it to false.
	bool m_stationNearLook = false;
	// Sets m_stationNearLook and shows or hides the platform bars and the passengers on them (applyPlatformVisibility()).
	void setStationNearLook(bool nearLook);
	// Shows or hides the platform bars by platformBarsVisible(), and on each platform the gauge by
	// platformPassengersVisible(), the figures and the chip by paxFiguresVisible() and the count in their place. Call it
	// after a change of a layer or of the zoom; updateViewOverlays() does so at every change of the view.
	void applyPlatformVisibility();
	// Shows or hides the gauge, the count, the figures and the chip of one platform as applyPlatformVisibility() does.
	void applyPlatformPassengerVisibility(PlatformItem* platform);
	// The count pill of a station, which shows in the far look beside the mark of the station: the passengers waiting
	// at all its platforms, in the colour of the most crowded of them. The scene owns the items; the entries are made
	// once for each station name by updateStationCounts() and cleared by clear().
	struct StationCount {
		StationOverlayItem* overlay = nullptr;
		QGraphicsPathItem* pill = nullptr;
		QGraphicsSimpleTextItem* text = nullptr;
		std::string station;
		int waiting = 0;
	};
	std::vector<StationCount> m_stationCounts;

	// The card of a station that was opened. The item is made when the station is first opened, belongs to the scene, and
	// stays in the list, hidden, while the card is closed; clear() empties the list.
	struct StationCallout {
		std::string station;
		StationCalloutItem* item = nullptr;
	};
	std::vector<StationCallout> m_stationCallouts;
	// Fills the open cards from the snapshot and places them.
	void updateStationCallouts(const GuiSimulationSnapshot& snapshot);
	// Puts every open card at the mark of its station, above it or, where it would leave the view, below it.
	void placeStationCallouts();
	// The first overlay of the station with this name, which carries its pill and its card; with withMark, the first that
	// has a picture of the mark, or null.
	StationOverlayItem* stationOverlay(const std::string& station, bool withMark) const;
	// Works out the waiting passengers and the crowding of every station from its platforms and gives them to the pills.
	void updateStationCounts();
	// Shows the pills in the far look with the passengers and the stations, and puts them beside their marks.
	void refreshStationCounts();

	// The virtual coupling message of each train by train index.
	QMap<int, QGraphicsItemGroup*> m_vcMessageItems;

	// The signal whose details are shown, or null.
	SignalItem* m_inspectedSignal = nullptr;
	// The track line whose details are shown, or null.
	const TrackLineItem* m_inspectedTrack = nullptr;
	// The selected train, or null.
	TrainItemGroup* trainPaxItem = nullptr;
	// The group that shows the passenger information of the selected train, or null.
	QGraphicsItemGroup* trainPaxInfoItem = nullptr;
	// The selected passenger icon, or null.
	PassengerItem* paxIconItem = nullptr;
	// The group that shows the information of the selected passenger icon, or null.
	QGraphicsItemGroup* paxIconInfoItem = nullptr;

	// The effect on the item selected last. The item deletes it with itself.
	QPointer<HighlightEffect> effect;

	// The preview that the scene shows.
	TrackPreviewResult m_cachedTrackPreview;
	// The scene rectangle, margins included, that the view fits the preview to; empty without one.
	QRectF m_previewFitBounds;
	// The point of the drawn track lines nearest to the centre of the preview, in scene coordinates.
	QPointF m_previewZoomFocus;
	// The preview marks a selected track.
	bool m_previewHasSelectedTrack = false;
	// showPreview() drew track lines, and neither clear() nor showRuntime() ran since.
	bool m_previewShown = false;
	// The model generation of the preview, from PreviewOptions::modelGeneration.
	std::optional<quint64> m_previewGeneration;
	// The item of each node of the preview, by node id.
	std::map<std::string, QGraphicsItem*> m_previewNodeItems;
	// The platform bar of each station node of the preview, by node id.
	std::map<std::string, const PlatformItem*> m_previewPlatformBars;
	// The mark of the selected row of the infrastructure panel, or null.
	NetworkMarkItem* m_selectionMark = nullptr;
	// The mark of the selected row is shown.
	bool m_selectionMarkShown = true;

	// The stages of showPreview(), in the order in which it runs them, and what they share. Between drawPreviewStations()
	// and drawPreviewSignals() it also runs measureStationTrackSpacing(), declared above, and after fitPreview() it places
	// the mark of the selected row with placeSelectionMark().
	struct PreviewDrawing;
	void collectPreviewLines(PreviewDrawing& drawing) const;
	void drawPreviewConnections(PreviewDrawing& drawing);
	void drawPreviewTrackLines(const SceneModel& sceneModel, const PreviewDrawing& drawing);
	void drawPreviewNodes(const SceneModel& sceneModel, PreviewDrawing& drawing);
	void drawPreviewStations(const SceneModel& sceneModel, const PreviewDrawing& drawing);
	void drawPreviewSignals(const SceneModel& sceneModel, const PreviewDrawing& drawing);
	void fitPreview(const PreviewDrawing& drawing);
	// Replaces the mark of the selected row by the mark of the row that options selects, at the scale of the view, and sets
	// m_previewHasSelectedTrack.
	void placeSelectionMark(const SceneModel& sceneModel, const PreviewOptions& options);

	/// Platform figures indexed by crowding and waiting group.
	std::array<std::array<QPixmap, PassengerWait::NoService + 1>, 3> m_passengerFigures;

	// The station layer is shown.
	bool m_stationLayerVisible = true;
	// The station names are shown.
	bool m_stationNamesVisible = true;
	// The train layer is shown.
	bool m_trainLayerVisible = true;
	// The badges of the trains hold their speed.
	bool m_trainSpeedLabelsVisible = true;
	bool m_caseHasPassengers = false; ///< The case has passengers, so the badges can show the load.
	// The signal layer is shown.
	bool m_signalLayerVisible = true;
	// The passenger layer is shown.
	bool m_passengerLayerVisible = true;
	// A platform bar shows with the stations in the near look.
	bool platformBarsVisible() const { return m_stationLayerVisible && m_stationNearLook; }
	// The passengers on a platform show where its bar shows, with the passenger layer.
	bool platformPassengersVisible() const { return platformBarsVisible() && m_passengerLayerVisible; }

	QPointer<QGraphicsScene> m_scene;
	QPointer<NetworkView> m_view;

	// Where the items of a run take the infrastructure from, and the stations of each region ordered by
	// position along the track.
	std::unique_ptr<RuntimeGeometrySource> m_source;
	std::vector<std::vector<int>> m_regionStations;
	/// Where the details of a passenger take its journey from.
	PassengerJourneyLookup m_passengerJourney;
	/// Called when the details of a passenger close.
	std::function<void()> m_passengerJourneyClosed;
	/// Called with the station when "List passengers" in the card of a station is clicked.
	std::function<void(const std::string&)> m_stationPassengerList;
	/// The passenger that markPassenger marks: its ID, station and platform.
	std::string m_markedPassenger;
	std::string m_markedStation;						///< The station of the marked passenger.
	std::string m_markedPlatform;						///< The platform of the marked passenger.
	QGraphicsPathItem* m_passengerMark = nullptr;		///< The ring of the marked passenger, which the scene owns, or null.
	QGraphicsPathItem* m_passengerMarkCasing = nullptr; ///< The dark casing under the ring, a child of the ring.
	/// Puts the ring of the marked passenger in place for the view as it is, and returns its centre.
	std::optional<QPointF> updatePassengerMark();

	// The layout of a station on the canvas of a run, for the places that no line of the preview covers: its point, its
	// display regions, those of the source or else region 0, with its position in kilometres in each, and per region the
	// unit vector along which the display levels of the tracks shift at the station and the one along which the signals
	// stand beside the track.
	struct StationLayout {
		double graphX = 0.0;
		double graphY = 0.0;
		std::vector<int> regions;
		std::map<int, double> regionX;
		std::map<int, double> shiftX, shiftY;
		std::map<int, double> signalDeltaX, signalDeltaY;
	};
	// The layout of the run, which showRuntime() works out from the source and the source does not hold: the display level
	// of each track, the authored level of the source or else the first level free over its span, 0 for a track without
	// arcs, and the layout of each station, both indexed like the source. Each showRuntime() fills them anew and clear()
	// empties them. A station with a latitude and a longitude is projected with the size of the view at that moment, so a
	// later resize of the view does not move it.
	std::vector<int> m_trackLevels;
	std::vector<StationLayout> m_stationLayouts;
	// The display level of the track with this index, or the graphID of the source when the layout has no level for it.
	int trackLevel(int track) const;
	// The layout of the station with this index, or one whose values all read 0 when the layout has none for it.
	const StationLayout& stationLayout(int index) const;

	// The train groups by train index, and the platforms by station id and platform id. paintTrain and
	// paintStationPlatform fill them and clear() empties them.
	std::unordered_map<int, TrainItemGroup*> m_trainsByIndex;
	std::map<std::pair<std::string, std::string>, std::vector<PlatformItem*>> m_platformsById;
	// The icons and the counters of the platforms show an earlier step, because steps were applied while the
	// passenger layer was hidden.
	bool m_platformsStale = false;

	// The scene of the run, which gives the colour of each service for the trains that apply() adds. It is the
	// model that showRuntime drew, and the caller keeps it until the next clear().
	const SceneModel* m_runModel = nullptr;
	// The sections of the scene of the run, which markRunSections() resolves the ids against; null without a run.
	std::unique_ptr<SceneSectionInventory> m_runSections;
	// The mark of markRunSections(), or null.
	NetworkMarkItem* m_runSectionMark = nullptr;
	// Runtime track stretch overlays (band + midpoint marker) keyed by style, drawn by drawSectionOverlay() / apply().
	struct TrackOverlayGroup {
		QList<TrackOverlayItem*> bands;
		QList<TrackOverlayMarkerItem*> markers;
	};
	std::map<TrackOverlayStyle, TrackOverlayGroup> m_trackOverlaysByStyle;
	std::vector<std::string> m_activeClosureIds;
	// Scenarios editor preview overlay for a selected track closure, shown only while the track preview is displayed.
	TrackOverlayItem* m_selectedClosureOverlay = nullptr;
	TrackOverlayMarkerItem* m_selectedClosureMarker = nullptr;
	// Resolves polylines in scene coordinates for section references, using the cached track preview when available
	// and falling back to the runtime TrackLineItems otherwise.
	QList<QPolygonF> resolveSectionCourses(const std::vector<std::string>& sections,
		const SceneSectionInventory* inventory) const;
	// Rebuilds runtime track closure overlays when the active closure set in snapshot changes.
	void updateTrackOverlays(const GuiSimulationSnapshot& snapshot);
	// Who takes the parts of a frame that are not on the canvas. It is never null.
	FrameHost* m_host;

	// The drawn track along a route between two positions: the points in the scene, every corner of the drawn lines
	// between them included, with their positions along the route in metres and the length of the path up to them in
	// scene units.
	struct RoutePath {
		std::vector<QPointF> points;
		std::vector<double> positions;
		std::vector<double> lengths;
	};
	// A train that is drawn on its route: the state of its last update, and its glide from fromHead, the position of its
	// head along the route in metres at the time fromMs, to the head of that state at toMs. It is drawn with its head at
	// drawnHead, from drawn, the state of the last update with its head moved to drawnHead. drawnMs is the time of the
	// last step if that step drew the train and no update came since, and otherwise the oldest time.
	struct TrainMotion {
		GuiTrainState newest;
		GuiTrainState drawn;
		double fromHead = 0.0;
		qint64 fromMs = 0;
		qint64 toMs = 0;
		double drawnHead = 0.0;
		qint64 drawnMs = std::numeric_limits<qint64>::min();
	};
	// The motion of each train that is drawn on its route, by train index.
	std::unordered_map<int, TrainMotion> m_trainMotions;
	// Calls stepTrains() while a train moves.
	QTimer m_motionTimer;
	// The last intervals between two live updates in milliseconds, the oldest first.
	std::vector<qint64> m_updateIntervals;
	// The time of the last live update in milliseconds; negative before the first.
	qint64 m_lastUpdateMs = -1;
	// The glide of a replay train over the current step of Play, in milliseconds; 0 places every replay train at once.
	qint64 m_replayGlideMs = 0;
	Clock m_clock;
	QElapsedTimer m_elapsed;
	// The index of each section of the source by its id. buildTrackIndexes() fills it for the run.
	std::unordered_map<std::string, int> m_sectionIndexById;
	// The ends that switchSectionEnds() read from the id of a section derived at a switch, by that id: the indexes in
	// m_sectionIndexById of the sections of the two tracks, -1 for one that the source lacks, and the X in kilometres of
	// the connection on each. parsed is false for an id of another form. Emptied with m_sectionIndexById.
	struct SwitchEnds {
		bool parsed = false;
		int first = -1;
		int second = -1;
		double firstX = 0.0;
		double secondX = 0.0;
	};
	mutable std::unordered_map<std::string, SwitchEnds> m_switchEnds;
	// The lines of m_cachedTrackPreview by their track id, the first line of each id. showPreview() fills both.
	std::unordered_map<std::string, const TrackPreviewLine*> m_previewLinesById;
	// The drawn track under one wagon and the middle line of its body that getTrainPolygon() works with, and the shapes
	// of the wagons of one train in getTrainPolygonItemList(), kept from wagon to wagon and from frame to frame so that
	// their memory is reused.
	struct WagonScratch {
		RoutePath path;
		std::vector<QPointF> line;
	};
	WagonScratch m_wagonScratch;
	std::vector<QPolygonF> m_wagonPolygons;

	qint64 nowMs() const;
	void noteLiveUpdate();
	qint64 glideDurationMs() const;
	qreal longestGlide() const;
	double middleOnRoute(int routeIndex, double head, double length) const;
	double glideHead(const TrainMotion& motion, qint64 at) const;
	void startGlide(TrainMotion& motion, const GuiTrainState& state, qint64 now, double drawnHead, qint64 glideMs);
	bool drawTrain(TrainItemGroup& trainItem, TrainMotion& motion, double head);
	void moveTrainCallouts(const TrainItemGroup& trainItem);
	// Lets the scene give the view the areas of the items that changed now, rather than from the event loop. When the
	// camera has moved the view in the same frame, the view can otherwise be painted first and then those areas again,
	// a second paint on which no train moves. The timer of the steps calls it after each step, except on Windows. It
	// must not run inside a posted event, such as the one that delivers an update or, on Windows, a short timer: a nested
	// sendPostedEvents() lets the outer one go on with the events posted meanwhile, so a busy run would keep the event
	// loop from timers and input.
	void flushSceneUpdates();
	bool switchSectionEnds(const Section& section, const Section*& first, const Section*& second, double& firstX,
		double& secondX) const;
	bool sectionPointAt(const Section& section, double x, QPointF& point) const;
	void addSectionCorners(const Section& section, double fromX, double toX, std::vector<double>& xs) const;
	bool routePath(int routeIndex, bool reversed, double from, double to, RoutePath& path) const;
	bool centreOnRoute(const GuiTrainState& state, double head, QPointF& centre) const;

	QPointF Coord2ScreenPoint(double x, double y, double factor) const;
	void calculateStationCoordAndShift();
	bool hasTrackGeometry(int track) const;
	void neighbourStations(double X, int tracklineID, int* stationIdx) const;
	QPointF interpolateBetweenStations(int firstIndex, int secondIndex, int region, double X, double level,
		double separation) const;
	void egtrainPoint2Screen(double X, int track, double separation, double& graphX, double& graphY) const;
	QPointF egtrainPoint2Screen(const Node& node, int track, double separation) const;
	QLineF egtrainPoint2Screen(const Connections& connection, int track1, int track2, double separation) const;
	void paintNode(QPointF coord, int size, int track, const Node* node);
	PlatformItem* addPlatformBar(QPointF before, QPointF node, QPointF after, qreal size);
	void paintStationPlatform(QPointF before, QPointF coord, QPointF after, int size, const Node* node);
	void paintArc(QPointF start, QPointF end, int penWidth, int track, const Arc* arc);
	void arcDrawing(QPointF start, QPointF end, int penWidth, int track, const Arc* arc);
	void paintConnection(QPointF start, QPointF end, int penWidth, const Connections* connection);
	void paintSignal(double X, int size, int penWidth, int track, int separation, int sectionIndex,
		const SceneSectionLabels& labels);
	void buildSignalIndex();
	void buildTrackIndexes();
	bool passengerGui() const;
	double platformCrowdingThreshold() const;
	void updateSignalling(const GuiSimulationSnapshot& snapshot);
	void updateSignalAspect(const GuiSignalState& state, std::set<const SignalItem*>& updated);
	void updatePlatforms(const GuiSimulationSnapshot& snapshot);
	void updatePlatform(PlatformItem* platform, const GuiPlatformState& state, std::vector<PassengerItem*>& restack);
	void updatePlatformMore(PlatformItem* platform, int hidden, int shown, qreal spacing);
	void updatePlatformHeld(PlatformItem* platform, int held);
	void stackPassengerIcons(const std::vector<PassengerItem*>& restack);
	// What the trains of a step occupy: the parts of the track lines, in order and joined where they meet, and the connections.
	struct OccupiedTrack {
		std::map<TrackLineItem*, std::vector<std::pair<qreal, qreal>>> parts;
		std::set<ConnectionItem*> connections;
	};
	void addOccupiedLine(int track, double fromX, double toX, OccupiedTrack& occupied) const;
	void addOccupiedSections(const GuiTrainState& train, OccupiedTrack& occupied) const;
	void showTrackStates(const GuiSimulationSnapshot& snapshot, int t);
	void checkVCouplingMsg(TrainItemGroup* trainItem, const GuiTrainState& train, const GuiSimulationSnapshot& snapshot, int t);
};

/// What the card of `station` shows at this snapshot: the passengers waiting at its platforms, by why their first plan failed and
/// by their final destination, and the latest calls of trains. The platforms one by one, the totals of the station since the start
/// of the run and the whole of each call are in the tooltips.
StationCalloutContent stationCalloutContent(const std::string& station, const GuiSimulationSnapshot& snapshot);

/// The details of a passenger in the snapshot; only the id is known when the snapshot is null or does not list the passenger.
GuiPassengerState passengerStateIn(const GuiSimulationSnapshot* snapshot, const std::string& id);

/// The white cosmetic pen of a connection, width pixels wide, shared by the preview before Run and a run.
QPen connectionPen(int width);

/// The outline of a signal head, a hairline at every zoom, shared by the preview before Run and a run.
QPen signalHeadPen();

/// The station and the platform that a node of the preview belongs to.
struct PreviewStationMembership {
	/// The id of the station.
	std::string stationId;
	/// The name of the station, or its id when it has no name.
	std::string name;
	/// The id of the platform; empty for a node that only a station without platforms takes by its position.
	/// Such a station keeps the platform id that an earlier station gave the node.
	std::string platformId;
};
/// The station and the platform of each node of the model by node id. A node belongs to the platforms that list
/// it; a station without platforms takes the nodes at its position, within 1e-8 km. A later station in the model
/// replaces the station id and name of an earlier one.
std::map<std::string, PreviewStationMembership> previewStationMemberships(const SceneModel& model);

/// The point of a preview line at a node, with offset scene units (the display offset of the line) added to its y.
/// Returns false when the line has no such node.
bool previewPointAtNode(const TrackPreviewLine& line, const std::string& nodeId, qreal offset, QPointF& point);
/// The point of a preview line at the position x in kilometres, interpolated between its points, with offset scene
/// units added to its y. Outside the line it is the nearest point. Returns false when there is no finite point.
bool previewPointAtX(const TrackPreviewLine& line, double x, qreal offset, QPointF& point);

/// The course of a section on the preview in scene coordinates, the polyline of trackPreviewSectionCourse(); empty when
/// the course is not on the preview or has a point that is not finite.
QPolygonF previewSectionCourse(const TrackPreviewResult& preview, const SceneSectionDescriptor& section);
/// The courses of sections on the preview in scene coordinates, one per reference in order: the course of the section
/// that the reference resolves to (SceneSectionInventory::resolve), empty for a reference that resolves to none. The
/// preview is the one the canvas shows (NetworkPresenter::trackPreview()), and a NetworkMarkItem draws the courses.
QList<QPolygonF> previewSectionCourses(const TrackPreviewResult& preview, const SceneSectionInventory& inventory,
	const std::vector<std::string>& references);

/// The unit normal of a preview line at the position rawX in kilometres, which tells the side of a signal head.
/// Returns false when no segment of the line covers rawX.
bool previewSignalNormal(const TrackPreviewLine& line, double rawX, QPointF& normal);

/// How far the artwork and the name of a station sit from its anchor, in historical presentation distances: the
/// regional shift of annotationStationShift() plus the named offset of stationNamedYOffset(). The callers multiply
/// it by the presentation scale.
QPointF stationDecorationOffset(const std::vector<SceneStationView>& views, const std::string& stationId,
	const std::string& name);

#endif // NETWORKPRESENTER_H
