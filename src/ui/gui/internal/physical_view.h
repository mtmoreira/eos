// PhysicalView: the Layout subwindow's canvas stack (Qt only).
//
// The other half of the pre-U1 CenterView (GUI refactor U1
// split the center stack in two): the floorplan, placement,
// route, and GDS canvases under one page-choice rule, plus a
// placeholder page for the state where no physical stage has
// run yet. When the user has chosen the floorplan stage (a
// successful floorplan dispatch takes them there, the
// Floorplan step takes them there, a hierarchy navigation
// takes them back) and the floorplan model is loaded, the
// stack shows the floorplan canvas: the die outline, the
// core outline, the rows, and the IO pins, with the payload
// counts beside the canvas. Placement wins over floorplan
// while its model is loaded, route wins over placement, and
// GDS wins over route: each is the later stage, so a
// successful run takes the user past the earlier canvas. The
// unified LayoutView of U6a replaces this stack; until then
// it hosts the four existing canvas widgets unchanged.

#pragma once

#include <QStackedWidget>
#include <QWidget>
#include <functional>

#include "eos/ui/gui.h"
#include "floorplan_diagram.h"
#include "gds_diagram.h"
#include "placement_diagram.h"
#include "route_diagram.h"

class QLabel;

namespace eos::ui {

class PhysicalView : public QWidget {
 public:
  explicit PhysicalView(SessionView& view, QWidget* parent = nullptr);

  // Refreshes all four pages from the session and shows the
  // page for the current state: the GDS canvas when the user
  // chose the GDS stage and the GDS model is loaded, the
  // routing canvas when the user chose the route stage and
  // the route model is loaded, the placement canvas when the
  // user chose the placement stage and the placement model
  // is loaded, the floorplan canvas when the user chose the
  // floorplan stage and the floorplan model is loaded, and
  // the placeholder otherwise.
  void Refresh();

  bool ShowingFloorplan() const { return showing_floorplan_; }
  bool ShowingPlacement() const { return showing_placement_; }
  bool ShowingRoute() const { return showing_route_; }
  bool ShowingGds() const { return showing_gds_; }
  FloorplanDiagram* Floorplan() { return floorplan_; }
  PlacementDiagram* Placement() { return placement_; }
  RouteDiagram* Route() { return route_; }
  GdsDiagram* Gds() { return gds_; }

 private:
  SessionView& view_;
  QStackedWidget* stack_;
  QLabel* placeholder_;
  FloorplanDiagram* floorplan_;
  PlacementDiagram* placement_;
  RouteDiagram* route_;
  GdsDiagram* gds_;
  bool showing_floorplan_ = false;
  bool showing_placement_ = false;
  bool showing_route_ = false;
  bool showing_gds_ = false;
};

}  // namespace eos::ui
