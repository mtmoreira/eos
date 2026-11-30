// PhysicalView: the Layout subwindow's palette and canvas
// (Qt only).
//
// The other half of the pre-U1 CenterView (GUI refactor U1
// split the center stack in two): the layout palette on the
// left and the unified canvas on the right, under one
// splitter. The palette model is owned here and shared by
// both children, so the palette and the canvas read the same
// rows. The canvas shows the physical layout for the
// session's stage: the later stage wins (GDS over route
// over placement over floorplan), and the matching preset
// applies (gds, routed, placed, floorplan) when the main
// window navigates here. The old four-diagram stack retired
// in U6a: one canvas renders floorplan, placement, route,
// and GDS geometry, and the palette replaces the four layer
// selectors.
#pragma once

#include <QSplitter>
#include <QWidget>
#include <string>

#include "eos/ui/gui.h"
#include "eos/ui/layout_layers.h"
#include "layer_palette_view.h"
#include "layout_view.h"

namespace eos::ui {

class PhysicalView : public QWidget {
 public:
  explicit PhysicalView(SessionView& view, QWidget* parent = nullptr);

  // Rebuilds the palette rows from the session models, then
  // refreshes the palette and the canvas from the same rows.
  void Refresh();

  // Whether any physical stage is showing: the user chose a
  // physical stage and its model is loaded. The main window
  // uses this for its "physical newly shows" navigation.
  bool ShowingPhysical() const { return showing_physical_; }

  // The preset for the current stage (later stage wins:
  // gds, routed, placed, floorplan), or empty when no
  // physical stage is chosen. Applies the preset and the
  // matching canvas source; a no-op when no stage is
  // chosen, so a hierarchy navigation never resets the
  // palette the user set by hand.
  void ApplyStagePreset();
  std::string StagePresetName() const;

  // Applies a named preset and the matching canvas source
  // (gds switches the canvas to the GDS export, every other
  // preset to the routed database), then refreshes both
  // children. Returns false (nothing changed) on an unknown
  // preset name.
  bool ApplyPreset(const std::string& name);
  const std::string& Preset() const { return layers_.Preset(); }

  LayoutLayerModel& Layers() { return layers_; }
  LayerPaletteView* Palette() { return palette_; }
  LayoutView* Layout() { return layout_; }

 private:
  SessionView& view_;
  LayoutLayerModel layers_;
  QSplitter* splitter_;
  LayerPaletteView* palette_;
  LayoutView* layout_;
  bool showing_physical_ = false;
};

}  // namespace eos::ui
