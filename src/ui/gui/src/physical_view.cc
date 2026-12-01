// PhysicalView: the Layout subwindow's palette and canvas.
// See physical_view.h for the layout contract.

#include "physical_view.h"

#include <QHBoxLayout>

namespace eos::ui {

PhysicalView::PhysicalView(SessionView& view, QWidget* parent)
    : QWidget(parent), view_(view) {
  auto* layout = new QHBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  splitter_ = new QSplitter(this);
  palette_ = new LayerPaletteView(layers_, splitter_);
  layout_ = new LayoutView(view_, layers_, splitter_);
  splitter_->addWidget(palette_);
  splitter_->addWidget(layout_);
  splitter_->setStretchFactor(0, 0);
  splitter_->setStretchFactor(1, 1);
  layout->addWidget(splitter_);
  palette_->SetChangeCallback([this]() { layout_->Refresh(); });
  // U6b: a bookmark applied on the canvas can change the
  // palette's visible rows, so the palette refreshes when
  // the canvas says its layers changed.
  layout_->SetLayersChangedCallback([this]() { palette_->Refresh(); });
  Refresh();
}

void PhysicalView::Refresh() {
  showing_physical_ =
      (view_.ShowingGds() && view_.Gds().Loaded()) ||
      (view_.ShowingRoute() && view_.Route().Loaded()) ||
      (view_.ShowingPlacement() && view_.Placement().Loaded()) ||
      (view_.ShowingFloorplan() && view_.Floorplan().Loaded());
  layers_.Rebuild(view_.Route(), view_.Gds(), view_.Floorplan(),
                  view_.Placement(), view_.Signoff());
  palette_->Refresh();
  layout_->Refresh();
}

std::string PhysicalView::StagePresetName() const {
  // The preset follows the chosen stage, not the loaded
  // model: a finish dispatch activates the gds preset even
  // before the export lands (the canvas shows the GDS
  // placeholder until write_gds runs), and the rebuild
  // applies the preset to the export's rows when they
  // arrive. ShowingPhysical, by contrast, gates on Loaded:
  // it means a canvas is actually showing.
  if (view_.ShowingGds()) return "gds";
  if (view_.ShowingRoute()) return "routed";
  if (view_.ShowingPlacement()) return "placed";
  if (view_.ShowingFloorplan()) return "floorplan";
  return "";
}

void PhysicalView::ApplyStagePreset() {
  const std::string preset = StagePresetName();
  if (preset.empty()) return;
  ApplyPreset(preset);
}

bool PhysicalView::ApplyPreset(const std::string& name) {
  if (!layers_.ApplyPreset(name)) return false;
  layout_->SetSource(name == "gds" ? LayoutView::Source::kGds
                                   : LayoutView::Source::kRouted);
  palette_->Refresh();
  layout_->Refresh();
  return true;
}

}  // namespace eos::ui
