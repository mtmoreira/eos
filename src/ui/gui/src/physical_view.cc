// PhysicalView: the Layout subwindow's canvas stack.
// See physical_view.h for the layout contract.

#include "physical_view.h"

#include <QLabel>
#include <QVBoxLayout>

namespace eos::ui {

PhysicalView::PhysicalView(SessionView& view, QWidget* parent)
    : QWidget(parent), view_(view) {
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  stack_ = new QStackedWidget(this);
  placeholder_ = new QLabel(
      "No physical view yet: run floorplan, place, route, or finish "
      "to see the layout.",
      stack_);
  placeholder_->setWordWrap(true);
  floorplan_ = new FloorplanDiagram(view_, stack_);
  placement_ = new PlacementDiagram(view_, stack_);
  route_ = new RouteDiagram(view_, stack_);
  gds_ = new GdsDiagram(view_, stack_);
  stack_->addWidget(placeholder_);
  stack_->addWidget(floorplan_);
  stack_->addWidget(placement_);
  stack_->addWidget(route_);
  stack_->addWidget(gds_);
  layout->addWidget(stack_);
  Refresh();
}

void PhysicalView::Refresh() {
  showing_gds_ = view_.ShowingGds() && view_.Gds().Loaded();
  showing_route_ = !showing_gds_ && view_.ShowingRoute() &&
                   view_.Route().Loaded();
  showing_placement_ = !showing_gds_ && !showing_route_ &&
                       view_.ShowingPlacement() &&
                       view_.Placement().Loaded();
  showing_floorplan_ = !showing_gds_ && !showing_route_ &&
                       !showing_placement_ && view_.ShowingFloorplan() &&
                       view_.Floorplan().Loaded();
  floorplan_->Refresh();
  placement_->Refresh();
  route_->Refresh();
  gds_->Refresh();
  stack_->setCurrentWidget(
      showing_gds_
          ? static_cast<QWidget*>(gds_)
          : (showing_route_
                 ? static_cast<QWidget*>(route_)
                 : (showing_placement_
                        ? static_cast<QWidget*>(placement_)
                        : (showing_floorplan_
                               ? static_cast<QWidget*>(floorplan_)
                               : static_cast<QWidget*>(placeholder_)))));
}

}  // namespace eos::ui
