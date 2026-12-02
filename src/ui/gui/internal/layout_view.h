// layout_view: the unified layout canvas (Qt only).
//
// One canvas for the whole physical flow: floorplan,
// placement, route, and GDS geometry on one scene, driven
// by the palette model. The source switch (Routed DB / GDS
// export) changes only the metal and via geometry source:
// annotation geometry (die, core, rows, pins, instances)
// always comes from the floorplan and placement models when
// loaded and visible. Every shape is drawn exactly when its
// palette row is visible, so the palette and the canvas can
// never disagree: hide a layer row and its geometry leaves
// the canvas. The Y axis is flipped so the database's north
// stays at the top of the canvas. Viewer-first (ruling Q3):
// the canvas reads the models and never writes them.
//
// U6b adds the viewer tools on top of the U6a canvas: tool
// modes (select / box / ruler / probe / trace), persistent
// rulers with site-grid snapping and um readout, net trace
// with dim-others and flight lines, flight lines for unwired
// nets, view history and bookmarks, a minimap, hierarchy
// depth control over GDS structures, and a probe list. All
// tool state is widget-side: the palette model gains nothing.
//
// U6c adds the overlays on top of the U6b canvas: a
// per-layer congestion tint with a legend and a per-layer
// selector, DRC/LVS marker overlays from the signoff model
// with click-to-select, honest empty-state slots for density,
// IR drop, and antenna, and a compare panel (mode label,
// loaded-databases strip, ECO diff empty state). All overlay
// state is widget-side: the models gain nothing.
#pragma once

#include <QComboBox>
#include <QEvent>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPushButton>
#include <QResizeEvent>
#include <QShowEvent>
#include <QSpinBox>
#include <QTransform>
#include <QWidget>
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "eos/ui/gui.h"
#include "eos/ui/layout_layers.h"

namespace eos::ui {

// One persistent ruler: its endpoints in database units,
// already snapped to the site grid when the grid is known.
struct LayoutRuler {
  QPointF a;
  QPointF b;
};

// One probe hit: the display line plus what it refers to,
// so a double-click can publish the object's selection.
struct LayoutProbeEntry {
  std::string text;
  std::string kind;    // wire, via, instance, pin, gds, row, core, die, ruler
  std::string net;     // net name for wire/via kinds
  std::string target;  // instance name, pin name, or structure name
  int index = -1;      // index into the model's vector, when any
};

// One congestion bin: one routing layer's measured demand
// against capacity, as the route payload recorded it. The
// ratio is usage/capacity (0 when the capacity is 0); the
// overlay colors the bin by ratio. The route model carries
// per-layer sums only (no per-gcell data exists anywhere in
// EOS), so the overlay bins are per-layer by construction.
struct LayoutCongestionBin {
  std::string layer;
  long long capacity = 0;
  long long usage = 0;
  long long overflow = 0;
  double ratio = 0.0;
};

class LayoutView : public QWidget {
 public:
  // The metal and via geometry source: the live routed
  // database, or the exported GDS. The annotation geometry
  // is the same either way.
  enum class Source {
    kRouted,
    kGds,
  };

  // The canvas tool. Select clicks publish the object's
  // selection; Box drags zoom to the dragged rectangle;
  // Ruler clicks (or a drag) add a persistent ruler; Probe
  // clicks list everything under the cursor; Trace clicks
  // trace the clicked net.
  enum class Tool {
    kSelect,
    kBox,
    kRuler,
    kProbe,
    kTrace,
  };

  explicit LayoutView(SessionView& view, LayoutLayerModel& layers,
                      QWidget* parent = nullptr);

  // Rebuilds the scene from the session models and the
  // palette model, then fits the view.
  void Refresh();
  void FitView();

  Source ViewSource() const { return source_; }
  void SetSource(Source source);

  const QGraphicsScene* Scene() const { return scene_; }

  // The canvas view, for unit tests to assert the transform
  // and drive input events through its viewport.
  const QGraphicsView* View() const;

  // The active tool (Select by default) and its setter.
  // The setter also swaps the view's drag mode: Select keeps
  // the hand-drag pan, the other tools take the press for
  // their own gesture.
  Tool CurrentTool() const { return tool_; }
  void SetTool(Tool tool);

  // Database units per micron for the readout: the route
  // payload's units when the route model carries them, else
  // the GDS payload's, else 0.0 (unknown: the ruler reports
  // DBU only, never a converted number from an assumed
  // scale).
  double DbuPerMicron() const;

  // Snaps a database point to the site grid (from the route
  // payload's site, origin at the die origin); the point
  // unchanged when the grid is unknown.
  QPointF SnapPoint(const QPointF& dbu) const;

  // Adds a persistent ruler between two database points
  // (snapped when the grid is known) and returns its index.
  // Rulers survive Refresh; ClearRulers removes them all.
  std::size_t AddRuler(const QPointF& a_dbu, const QPointF& b_dbu);
  void ClearRulers();
  const std::vector<LayoutRuler>& Rulers() const { return rulers_; }
  // The ruler's label: length and dx/dy in DBU, plus the um
  // conversion when the units are known.
  std::string RulerText(std::size_t index) const;
  // The formatted cursor readout for a database point, for
  // the status bar: "x, y DBU" plus "(x, y um)" when the
  // units are known.
  std::string CursorText(int x_dbu, int y_dbu) const;

  // Traces a net: its segments and vias highlight, everything
  // else dims, its flight lines draw, and the net selection
  // publishes. An empty name clears the trace. Tracing an
  // unwired net highlights its flight lines (it has no wire).
  void TraceNet(const std::string& net);
  const std::string& TracedNet() const { return traced_net_; }

  // Probes a database point against the loaded models and
  // returns the entries, most specific first. Also fills the
  // probe list widget.
  std::vector<LayoutProbeEntry> ProbeAt(const QPointF& dbu);
  const std::vector<LayoutProbeEntry>& ProbeEntries() const {
    return probe_entries_;
  }

  // View history over explicit navigations (wheel zoom, fit
  // to a box, trace centering): Back/Forward restore the
  // recorded transform and center.
  void GoBack();
  void GoForward();
  bool CanGoBack() const;
  bool CanGoForward() const;

  // Bookmarks: named, session-local. A bookmark stores the
  // view transform and center, the palette's visible-row set,
  // the source, and the depth. AddBookmark records the
  // current state; ApplyBookmark restores it (a no-op that
  // returns false for an unknown name).
  void AddBookmark(const std::string& name);
  bool ApplyBookmark(const std::string& name);
  std::vector<std::string> BookmarkNames() const;

  // Hierarchy depth over GDS structures: 0 shows only the
  // top structure's shapes, 1 or more shows the whole
  // flatten (the model records only the top's SREFs, so
  // depth beyond 1 is the full flatten by construction).
  // Applies to the GDS source only; the routed database is
  // flat.
  void SetDepth(int depth);
  int Depth() const { return depth_; }

  // Descends into one GDS structure (only its shapes show)
  // and ascends back to the depth-filtered view.
  void DescendInto(const std::string& structure);
  void Ascend();
  const std::string& DescendedStructure() const {
    return descended_structure_;
  }

  // Zooms to a scene rectangle (the Box tool's gesture).
  void ZoomToBox(const QRectF& scene_rect);

  // The cursor callback: invoked with database coordinates
  // on every mouse move over the canvas. MainWindow wires it
  // to the status bar.
  void SetCursorCallback(std::function<void(int, int)> callback) {
    cursor_callback_ = std::move(callback);
  }
  // The layers-changed callback: invoked when this view
  // changes palette visibility (a bookmark apply), so the
  // palette widget can refresh. PhysicalView wires it.
  void SetLayersChangedCallback(std::function<void()> callback) {
    layers_changed_callback_ = std::move(callback);
  }

  // Congestion overlay: one bin per routing layer from the
  // route model, in payload order. Empty when the route
  // model is not loaded.
  std::vector<LayoutCongestionBin> CongestionBins() const;
  // The congestion layer currently tinting the canvas, or
  // empty when the overlay is off. SetCongestionLayer
  // returns false (nothing changed) for an unknown layer
  // name; "" turns the overlay off.
  const std::string& CongestionLayer() const {
    return congestion_layer_;
  }
  bool SetCongestionLayer(const std::string& layer);
  // The congestion legend for the overlay row: the selected
  // layer's measured numbers, or the off state.
  std::string CongestionLegendText() const;
  // The density overlay slot: an honest empty state, since
  // no engine computes window density in EOS.
  std::string DensityText() const;
  // The IR-drop overlay slot: an honest empty state, since
  // no rail-analysis engine exists in EOS.
  std::string IrText() const;
  // The antenna overlay slot: the located antenna markers
  // when the signoff payload carries an antenna family, else
  // its honest empty state. The in-tree DRC never emits an
  // antenna family, so real sessions read the empty state.
  std::string AntennaText() const;
  // The mode label: the canvas is always a read-only viewer
  // (ruling Q3); "working copy" when a checkpoint exists to
  // return to.
  std::string ModeText() const;
  // The loaded-databases strip: DEF by loaded state (no DEF
  // path is recorded anywhere), GDS and SPEF by the paths
  // their models record, Liberty by the route payload's
  // corner name.
  std::string DatabasesText() const;
  // The ECO diff panel: an honest empty state, since a
  // geometric diff needs two live databases and restore
  // replaces the single live DB.
  std::string EcoDiffText() const;
  // The marker items currently on the canvas (DRC, LVS, and
  // antenna markers together).
  std::size_t MarkerItemCount() const;

  QGraphicsView* Minimap() const { return minimap_; }
  // The minimap's viewport indicator, in scene coordinates.
  QRectF MinimapViewportRect() const;

  // U6c overlay state (widget-side, like the tools): the
  // congestion layer tinting the canvas, or empty for off.
  std::string congestion_layer_;
  QComboBox* congestion_selector_ = nullptr;
  QLabel* congestion_legend_ = nullptr;
  QLabel* density_label_ = nullptr;
  QLabel* ir_label_ = nullptr;
  QLabel* antenna_label_ = nullptr;
  QLabel* mode_label_ = nullptr;
  QLabel* databases_label_ = nullptr;
  QLabel* eco_diff_label_ = nullptr;

 protected:
  void resizeEvent(QResizeEvent* event) override;
  void showEvent(QShowEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  struct ViewState {
    QTransform transform;
    QPointF center;
  };
  struct Bookmark {
    std::string name;
    QTransform transform;
    QPointF center;
    std::vector<std::pair<std::string, std::string>> visible;
    Source source = Source::kRouted;
    int depth = 1;
    std::string descended;
  };

  void RebuildScene();
  void DrawAnnotation(const std::array<int, 4>* die = nullptr,
                      const std::array<int, 4>* core = nullptr);
  void DrawRouted();
  void DrawGds();
  void DrawMarkers();
  void DrawCongestionTint();
  void DrawRulers();
  void DrawFlightLines();
  const LayoutLayerRow* RowFor(const std::string& group,
                               const std::string& name) const;
  bool RowVisible(const std::string& group,
                  const std::string& name) const;

  // The database point under a viewport point, or false when
  // the point is outside the scene.
  bool ViewportToDbu(const QPointF& viewport_point, QPointF* dbu) const;
  // The topmost scene item at a database point that carries
  // an object identity, or nullptr.
  QGraphicsItem* ItemAtDbu(const QPointF& dbu) const;
  // Publishes the selection for a scene item's stored
  // identity (no-op for items without one).
  void PublishItemSelection(QGraphicsItem* item);
  // Applies the shared selection to this view: a net
  // selection traces that net, an instance selection centers
  // it, a region selection centers its bbox.
  void ApplySharedSelection();
  // Sets the traced net (rebuild + center), with or without
  // recording the centering as a history navigation.
  // TraceNet is the publishing wrapper around this.
  void SetTrace(const std::string& net, bool record_history);
  // Records the pre-navigation state on the first navigation
  // (so Back can return to it), then the post-navigation
  // state, truncating any forward states.
  void BeginNavigation();
  void EndNavigation();
  ViewState CurrentState() const;
  void RestoreState(const ViewState& state);
  void UpdateNavButtons();
  void UpdateMinimap();
  void RefreshProbeList();
  void RefreshBookmarkCombo();
  // Refreshes the congestion selector's layer list from the
  // route model, preserving the selection; a selected layer
  // that no longer exists turns the overlay off.
  void RefreshCongestionSelector();
  // Refreshes the overlay-row and compare-panel labels from
  // the text accessors.
  void RefreshOverlayLabels();
  // The die rectangle the overlays tint and the markers
  // frame against, or nullptr when no model carries one.
  const std::array<int, 4>* OverlayDie() const;
  // The top structure's name from the GDS model, or empty
  // when the model names none.
  std::string TopStructureName() const;
  // Whether a GDS shape's structure shows under the current
  // depth and descend filter.
  bool GdsStructureShown(const std::string& structure) const;

  SessionView& view_;
  LayoutLayerModel& layers_;
  QGraphicsScene* scene_ = nullptr;
  QGraphicsView* view_widget_ = nullptr;
  QComboBox* source_selector_ = nullptr;
  Source source_ = Source::kRouted;

  Tool tool_ = Tool::kSelect;
  QPushButton* tool_buttons_[5] = {};
  QPushButton* back_button_ = nullptr;
  QPushButton* forward_button_ = nullptr;
  QSpinBox* depth_spin_ = nullptr;
  QComboBox* bookmark_combo_ = nullptr;
  QLineEdit* bookmark_name_ = nullptr;
  std::string traced_net_;
  std::vector<LayoutRuler> rulers_;
  std::vector<LayoutProbeEntry> probe_entries_;
  QListWidget* probe_list_ = nullptr;
  QGraphicsView* minimap_ = nullptr;
  QGraphicsScene* minimap_scene_ = nullptr;
  QGraphicsRectItem* minimap_viewport_ = nullptr;
  int depth_ = 1;
  std::string descended_structure_;

  std::vector<ViewState> history_;
  int history_pos_ = -1;
  std::vector<Bookmark> bookmarks_;

  bool ruler_pending_ = false;
  QPointF ruler_start_;
  QPointF press_dbu_;
  QPointF press_viewport_;
  bool press_moved_ = false;
  int selected_ruler_ = -1;
  std::uint64_t applied_selection_revision_ = 0;

  std::function<void(int, int)> cursor_callback_;
  std::function<void()> layers_changed_callback_;
};

}  // namespace eos::ui
