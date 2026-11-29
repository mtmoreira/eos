// SchematicView: the Schematic subwindow's stack (Qt only).
//
// One half of the pre-U1 CenterView (GUI refactor U1 split
// the center stack in two): the block diagram for a non-leaf
// hierarchy level and the gate-level schematic for a leaf
// level. The top level keeps its block view, and the
// schematic appears exactly when the user descends to a leaf,
// so the block diagram is never lost: it is the view for
// every level that has children. The physical canvases live
// in PhysicalView under the Layout tab; the two stacks share
// the main window as their coordinator.

#pragma once

#include <QStackedWidget>
#include <QWidget>
#include <functional>
#include <string>

#include "eos/ui/gui.h"
#include "block_diagram.h"
#include "schematic_diagram.h"

namespace eos::ui {

class SchematicView : public QWidget {
 public:
  explicit SchematicView(SessionView& view, QWidget* parent = nullptr);

  // Refreshes both pages from the session and shows the
  // schematic when the diagram level is a leaf, the block
  // diagram otherwise.
  void Refresh();

  // Forwards a gate highlight to the schematic page when it
  // is showing; a no-op for a non-leaf level.
  void HighlightGate(const std::string& instance);

  // Called when either page navigates (block click,
  // breadcrumb, gate click). The main window refreshes on it.
  void SetActionCallback(std::function<void()> callback);

  bool ShowingSchematic() const { return showing_schematic_; }
  BlockDiagram* Diagram() { return diagram_; }
  SchematicDiagram* Schematic() { return schematic_; }

 private:
  SessionView& view_;
  QStackedWidget* stack_;
  BlockDiagram* diagram_;
  SchematicDiagram* schematic_;
  bool showing_schematic_ = false;
  std::function<void()> on_action_;
};

}  // namespace eos::ui
