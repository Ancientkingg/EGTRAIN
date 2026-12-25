#ifndef TRACKPREVIEW_H
#define TRACKPREVIEW_H

#include "scene/SignallingLevel.h"

#include <string>
#include <vector>

/// A point of a preview line. x and y start as the node coordinates in kilometres; a projection from the
/// station views and normalizeTrackPreview replace them with scene coordinates.
struct TrackPreviewPoint {
	double x = 0.0;		///< Horizontal preview coordinate.
	double y = 0.0;		///< Vertical preview coordinate.
	std::string nodeId; ///< The node; empty for an interpolated point.
	double rawX = 0.0;	///< Chainage of the node in kilometres; source x for position-only station lookup.
};

/// The preview of one visible track.
struct TrackPreviewLine {
	std::string id;						   ///< The track.
	std::vector<TrackPreviewPoint> points; ///< The nodes of the track in chain order.
	double displayOffset = 0.0;			   ///< Vertical offset added to every point, in the units of the points.
	/// True when the points come from the station views. Set only after the entire line maps successfully.
	bool authoredStationProjection = false;
	/// The distance between two levels when displayOffset holds the level of the track, in the units of the
	/// points; 0 when it does not.
	double levelSpacing = 0.0;
	/// True when the view of the track draws it as a double switch (SceneTrackView::doubleSwitch): without its first
	/// and last arc.
	bool doubleSwitch = false;
};

/// A connection between two visible tracks.
struct TrackPreviewConnection {
	std::string id;			   ///< Authored connection, including duplicate endpoint pairs.
	std::string firstTrackId;  ///< Track of the from node.
	std::string firstNodeId;   ///< The from node.
	std::string secondTrackId; ///< Track of the to node.
	std::string secondNodeId;  ///< The to node.
};

/// A station on the preview.
struct TrackPreviewStation {
	std::string name;		  ///< Display name; the id when the station has no name.
	std::string nodeId;		  ///< The first platform node on a visible track; empty for a station placed by position.
	double x = 0.0;			  ///< Chainage in kilometres of that node, or the station position.
	bool hasPlatform = false; ///< True when the station is placed at a platform node.
	std::string id;			  ///< The station.
};

/// A signal on the preview, at the border of two block sections. Every border has two, one for each direction.
struct TrackPreviewSignal {
	std::string trackId; ///< The track.
	/// Runtime id of the section that the signal protects, the one ahead of it in its direction: the section that starts
	/// at the border, or for a reversed signal the one that ends there.
	std::string sectionId;
	std::string nodeId;		  ///< The node at the border; empty when none lies there.
	double rawX = 0.0;		  ///< Chainage in kilometres of the border.
	std::string sectionLabel; ///< The label of the section, as sceneSectionLabels gives it.
	/// What names the signal: the ids of the authored signals that protect the section with the label in parentheses,
	/// "sig1 (B0 0.230 to 0.310 km)", or the label alone when no authored signal does.
	std::string label;
	bool reversed = false;			   ///< True for the signal of the reversed direction, which faces left.
	int level = kSignallingLevelUnset; ///< The signalling level that the signalling areas give the section.
};

/// What the network preview draws of a scene.
struct TrackPreviewResult {
	bool normalized = false;		 ///< Set by normalizeTrackPreview. Normalization is idempotent; reload after scene edits.
	double normalizationScale = 1.0; ///< Projected coordinates to normalized scene coordinates.
	/// Historical presentation distances to scene coordinates. Degree-derived conversion requires successful
	/// authored projection on every visible nonempty line; raw/mixed/invalid or degenerate scenes retain one.
	double presentationScale = 1.0;
	std::vector<TrackPreviewLine> lines;			 ///< The visible tracks with at least two nodes.
	std::vector<TrackPreviewConnection> connections; ///< Connections between visible tracks.
	std::vector<TrackPreviewStation> stations;		 ///< Stations on a visible track or with a position.
	/// The signals at the borders of the block sections of the visible tracks, for each border the reversed one first.
	/// The start of the first section of a track and the end of its last one have none.
	std::vector<TrackPreviewSignal> previewSignals;
};

struct SceneModel;
struct SceneSectionDescriptor;

/// True when the station views of the region can place a track: each has a usable position, and they give at least two
/// different chainages of the region, without two places at one chainage. A track in another region is drawn without a
/// layout.
bool regionCanPlaceTracks(const SceneModel& scene, int region);

/// The preview of the visible tracks of the scene, before normalization.
TrackPreviewResult loadTrackPreview(const SceneModel& scene);

// These helpers operate on projected scene coordinates only; rawX remains the
// canonical chainage used to interpolate runtime positions.

/// The point of the line at the node. Returns false when the line has none.
bool trackPreviewPointAtNode(const TrackPreviewLine& line, const std::string& nodeId,
	TrackPreviewPoint& point);
/// The point of the line at chainage rawX in kilometres, interpolated between the points around it, or the
/// closest point when rawX lies outside the line. Returns false for an empty line or a non-finite result.
bool trackPreviewPointAtX(const TrackPreviewLine& line, double rawX,
	TrackPreviewPoint& point);
/// The preview scaled so that its larger extent equals the longest chainage span of a line in metres. A
/// normalized preview is returned unchanged.
TrackPreviewResult normalizeTrackPreview(const TrackPreviewResult& preview);

/// The course of a section on the preview, the points along which the track of the section is drawn: the point at its
/// start chainage, the points of its nodes in order (SceneSectionDescriptor::nodeIds) and the point at its end
/// chainage, each on the line of its own track, with the display offset of that line added to y. An end at a node adds
/// no point of its own. A switch section goes from the line of its first track to the line of its second track at its
/// connection. A double switch is drawn without its first and last arc, so the points on those arcs are left out. Empty
/// when a node or an end of the section is on no line of the preview.
std::vector<TrackPreviewPoint> trackPreviewSectionCourse(const TrackPreviewResult& preview,
	const SceneSectionDescriptor& section);
/// The course of the line from chainage fromKm to toKm in kilometres, in the order of the line: the points at both
/// chainages and the points of the line between them, with the display offset of the line added to y. A range that
/// reaches past the drawn line, which for a double switch ends at its second and its last but one point, is cut at its
/// ends. Empty when the range does not meet the drawn line or is not finite.
std::vector<TrackPreviewPoint> trackPreviewChainageCourse(const TrackPreviewLine& line, double fromKm, double toKm);

#endif
