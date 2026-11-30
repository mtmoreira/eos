// gui: the gate-level schematic widget (internal, Qt only).
//
// Built only when Qt6 is found at configure time. The widget is
// thin over the SchematicModel: it renders the level SessionView
// reports when that level is a leaf, and reports breadcrumb
// clicks to SessionView, and keeps no design state of its own.
// Like the rest of this module, the widget uses plain callbacks,
// never Qt signals, so no Q_OBJECT here and no moc step is
// needed. Gates are clickable: clicking one highlights its
// fanin and fanout cones and dims the rest, clicking empty
// space clears the highlight. The schematic lives in the
// center panel when the level is a leaf (the block diagram
// shows for non-leaf levels), so only the breadcrumb ascends.
#ifndef EOS_UI_GUI_SCHEMATIC_DIAGRAM_H_
#define EOS_UI_GUI_SCHEMATIC_DIAGRAM_H_

#include <QRectF>
#include <QWidget>

#include <functional>
#include <map>
#include <string>

class QGraphicsScene;
class QGraphicsView;
class QHBoxLayout;
class QLabel;

namespace eos::ui {

class SessionView;

class SchematicDiagram : public QWidget {
 public:
  explicit SchematicDiagram(SessionView& view, QWidget* parent = nullptr);

  // Rebuilds the breadcrumb and the scene from the model.
  // Called after any session change, via MainWindow::Refresh.
  void Refresh();

  // Test seam: the scene this widget renders, for unit tests to
  // inspect the drawn items. Read-only; the widget owns it.
  const QGraphicsScene* Scene() const { return scene_; }

  // Highlights one gate by its raw instance name, as the
  // issues panel's locate does: the gate is selected, so its
  // fanin and fanout cones highlight and the rest dims. The
  // gate is also published to the shared SelectionModel as a
  // kGate selection for the current level, and Refresh
  // re-derives the highlight from that model, so the
  // highlight survives later refreshes of the same module. An
  // instance the model does not hold does nothing.
  void HighlightGate(const std::string& instance);

  // Called after a breadcrumb click changes the selection or
  // the level, so the main window can refresh. Unset by
  // default: without it the diagram only updates the model.
  void SetActionCallback(std::function<void()> callback) {
    on_action_ = std::move(callback);
  }

 protected:
  // Refit on resize, so the schematic fills the view after the
  // window is shown or resized, not just when its content
  // changes. Without this, the fit computed before show (when
  // the view has no real size yet) sticks, and the schematic
  // renders tiny in the middle of a large window.
  void resizeEvent(QResizeEvent* event) override;

  // Refit on show as well: a widget resized before show gets
  // no resize event at show time (its size does not change),
  // so resize alone does not cover the first paint.
  void showEvent(QShowEvent* event) override;

  // Watch the view itself: the layout gives the view its real
  // size during show, after showEvent, without resizing this
  // widget, so only the view's own resize covers the first
  // paint in every case. Plain override, no signals, no moc.
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void RebuildBreadcrumb();
  void RebuildScene();
  void FitView();
  void OnCrumbClicked(const std::string& path);

  SessionView& view_;
  QLabel* source_label_ = nullptr;
  QWidget* crumbs_ = nullptr;
  QHBoxLayout* crumbs_layout_ = nullptr;
  QGraphicsScene* scene_ = nullptr;
  QGraphicsView* view_widget_ = nullptr;
  std::function<void()> on_action_;
  // Gate rects from the last rebuild, for click hit-testing,
  // and the selected gate (empty when nothing is selected).
  // The selection clears when the schematic module changes.
  std::map<std::string, QRectF> gate_rects_;
  std::string selected_;
  std::string selected_module_;
};

}  // namespace eos::ui

#endif  // EOS_UI_GUI_SCHEMATIC_DIAGRAM_H_
