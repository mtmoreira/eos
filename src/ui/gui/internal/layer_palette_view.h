// layer_palette_view: the layout palette widget (Qt only).
//
// The left half of the Layout subwindow: the layer list the
// canvas draws from. Rows are grouped (BEOL, Floorplan+
// Annotation, Verification, and the FEOL/MOL/System groups
// when a tech carries them), each with an eye (visible), a
// selectable flag, a lock, a color swatch, and a stipple.
// The filter narrows rows by name; the preset combo applies
// a named visibility state (Custom when the state was edited
// by hand); AV/NV/AS/NS are Virtuoso's visibility and
// selectability shortcuts; the S button solos one row (a
// second click restores). The footer shows the entry layer:
// double-click a row to make it the entry layer for the
// probe tool. Every change goes through the palette model
// and calls the change callback, so the canvas refreshes
// from the same model it reads. Viewer-first (ruling Q3):
// the palette changes only display state, never the DB.
#pragma once

#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QTreeWidget>
#include <QWidget>
#include <functional>
#include <string>

#include "eos/ui/layout_layers.h"

namespace eos::ui {

class LayerPaletteView : public QWidget {
 public:
  explicit LayerPaletteView(LayoutLayerModel& layers, QWidget* parent = nullptr);

  // Rebuilds the tree from the model, keeping the filter
  // text and the preset combo's selection.
  void Refresh();

  // Called after any change the user makes in the palette
  // (eye, selectable, lock, solo, preset, filter), so the
  // canvas refreshes from the same model.
  void SetChangeCallback(std::function<void()> callback);

  // Test seams: the number of layer rows currently shown
  // (group headers excluded), the eye state of one row, the
  // preset the combo shows, and the footer text.
  int RowCount() const;
  bool RowVisible(const std::string& group, const std::string& name) const;
  std::string CurrentPreset() const;
  std::string EntryLayerText() const;

  // Drive the widgets the way a user would: set the eye of
  // one row, pick a preset, set the filter, solo one row.
  void SetRowVisible(const std::string& group, const std::string& name,
                     bool visible);
  void ApplyPreset(const std::string& name);
  void SetFilter(const std::string& text);
  void SoloRow(const std::string& group, const std::string& name);

 private:
  void RebuildTree();
  void OnItemChanged(QTreeWidgetItem* item, int column);
  void OnSoloClicked(QTreeWidgetItem* item);
  void OnPresetChosen(int index);
  QTreeWidgetItem* FindRow(const std::string& group,
                           const std::string& name) const;

  LayoutLayerModel& layers_;
  QLineEdit* filter_;
  QComboBox* preset_selector_;
  QTreeWidget* tree_;
  QLabel* entry_label_;
  std::function<void()> on_change_;
};

}  // namespace eos::ui
