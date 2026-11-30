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
#pragma once

#include <QComboBox>
#include <QEvent>
#include <QGraphicsScene>
#include <QGraphicsView>
#include <QResizeEvent>
#include <QShowEvent>
#include <QWidget>
#include <array>
#include <string>

#include "eos/ui/gui.h"
#include "eos/ui/layout_layers.h"

namespace eos::ui {

class LayoutView : public QWidget {
 public:
  // The metal and via geometry source: the live routed
  // database, or the exported GDS. The annotation geometry
  // is the same either way.
  enum class Source {
    kRouted,
    kGds,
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

 protected:
  void resizeEvent(QResizeEvent* event) override;
  void showEvent(QShowEvent* event) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void RebuildScene();
  void DrawAnnotation(const std::array<int, 4>* die,
                      const std::array<int, 4>* core);
  void DrawRouted();
  void DrawGds();
  const LayoutLayerRow* RowFor(const std::string& group,
                               const std::string& name) const;
  bool RowVisible(const std::string& group,
                  const std::string& name) const;

  SessionView& view_;
  LayoutLayerModel& layers_;
  QGraphicsScene* scene_;
  QGraphicsView* view_widget_;
  QComboBox* source_selector_;
  Source source_ = Source::kRouted;
};

}  // namespace eos::ui
