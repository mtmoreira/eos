// gui: the unified layout canvas widget (Qt only).
#include "layout_view.h"

#include <QBrush>
#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QGraphicsPolygonItem>
#include <QGraphicsRectItem>
#include <QGraphicsSimpleTextItem>
#include <QHBoxLayout>
#include <QLabel>
#include <QPen>
#include <QPolygonF>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

#include "eos/ui/floorplan.h"
#include "eos/ui/gds.h"
#include "eos/ui/placement.h"
#include "eos/ui/route.h"

namespace eos::ui {

namespace {

// The scene rectangle of a database rectangle: the Y axis is
// flipped so the database's north stays at the top of the
// canvas (see the header).
QRectF ToScene(const std::array<int, 4>& rect) {
  return QRectF(rect[0], -rect[3], rect[2] - rect[0], rect[3] - rect[1]);
}

QPointF ToScenePoint(int x, int y) { return QPointF(x, -y); }

QColor RowColor(const LayoutLayerRow& row, int alpha) {
  QColor color(row.color[0], row.color[1], row.color[2]);
  color.setAlpha(alpha);
  return color;
}

// A name label for a small rectangle (a pin, an instance):
// white text just inside the die from the nearest edge, so
// it never covers the die outline. Labels scale with the
// die: one thirtieth of the die height.
void AddLabelNearRect(QGraphicsScene* scene, const std::string& text,
                      const QRectF& rect, const QRectF& die_rect,
                      int die_height, const QColor& color) {
  QFont label_font;
  label_font.setPixelSize(std::max(1, die_height / 30));
  const QFontMetrics label_metrics(label_font);
  const int text_width =
      label_metrics.horizontalAdvance(QString::fromStdString(text));
  const int text_height = label_metrics.height();
  auto* label = scene->addSimpleText(QString::fromStdString(text));
  label->setFont(label_font);
  label->setBrush(QBrush(color));
  const qreal gap = std::max(1, die_height / 100);
  const qreal left_gap = rect.left() - die_rect.left();
  const qreal right_gap = die_rect.right() - rect.right();
  const qreal top_gap = rect.top() - die_rect.top();
  const qreal bottom_gap = die_rect.bottom() - rect.bottom();
  if (left_gap <= right_gap && left_gap <= top_gap &&
      left_gap <= bottom_gap) {
    label->setPos(rect.right() + gap,
                  rect.center().y() - text_height / 2);
  } else if (right_gap <= top_gap && right_gap <= bottom_gap) {
    label->setPos(rect.left() - gap - text_width,
                  rect.center().y() - text_height / 2);
  } else if (top_gap <= bottom_gap) {
    label->setPos(rect.center().x() - text_width / 2,
                  rect.bottom() + gap);
  } else {
    label->setPos(rect.center().x() - text_width / 2,
                  rect.top() - gap - text_height);
  }
}

}  // namespace

LayoutView::LayoutView(SessionView& view, LayoutLayerModel& layers,
                       QWidget* parent)
    : QWidget(parent), view_(view), layers_(layers) {
  auto* layout = new QVBoxLayout(this);
  auto* header = new QWidget(this);
  auto* header_layout = new QHBoxLayout(header);
  header_layout->setContentsMargins(0, 0, 0, 0);
  header_layout->addWidget(new QLabel("Source:", header));
  source_selector_ = new QComboBox(header);
  source_selector_->addItem("Routed DB");
  source_selector_->addItem("GDS export");
  header_layout->addWidget(source_selector_);
  header_layout->addStretch();
  layout->addWidget(header);
  scene_ = new QGraphicsScene(this);
  view_widget_ = new QGraphicsView(scene_, this);
  view_widget_->setRenderHint(QPainter::Antialiasing);
  view_widget_->setDragMode(QGraphicsView::ScrollHandDrag);
  view_widget_->installEventFilter(this);
  layout->addWidget(view_widget_, 1);
  connect(source_selector_,
          QOverload<int>::of(&QComboBox::currentIndexChanged), [this]() {
            source_ = source_selector_->currentIndex() == 1
                          ? Source::kGds
                          : Source::kRouted;
            RebuildScene();
          });
}

void LayoutView::Refresh() {
  RebuildScene();
  FitView();
}

void LayoutView::FitView() {
  // No fit for an empty scene: the placeholder is one text
  // item, and fitting it would scale that text to fill the
  // view. RebuildScene sets the scene rect for real geometry.
  if (!view_.Route().Loaded() && !view_.Gds().Loaded() &&
      !view_.Floorplan().Loaded() && !view_.Placement().Loaded()) {
    return;
  }
  view_widget_->fitInView(scene_->sceneRect(), Qt::KeepAspectRatio);
}

void LayoutView::SetSource(Source source) {
  if (source == source_) return;
  source_ = source;
  const QSignalBlocker block(source_selector_);
  source_selector_->setCurrentIndex(source == Source::kGds ? 1 : 0);
  RebuildScene();
}

void LayoutView::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  FitView();
}

void LayoutView::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  FitView();
}

bool LayoutView::eventFilter(QObject* watched, QEvent* event) {
  if (watched == view_widget_ && event->type() == QEvent::Resize) {
    FitView();
    return QWidget::eventFilter(watched, event);
  }
  if (watched == view_widget_ && event->type() == QEvent::Wheel) {
    // Wheel zoom, centered on the cursor: one notch is a
    // 1.15x step in either direction.
    auto* wheel = static_cast<QWheelEvent*>(event);
    const double factor =
        std::pow(1.15, -wheel->angleDelta().y() / 120.0);
    view_widget_->setTransformationAnchor(
        QGraphicsView::AnchorUnderMouse);
    view_widget_->scale(factor, factor);
    return true;
  }
  return QWidget::eventFilter(watched, event);
}

const LayoutLayerRow* LayoutView::RowFor(const std::string& group,
                                         const std::string& name) const {
  return layers_.Find(group, name);
}

bool LayoutView::RowVisible(const std::string& group,
                            const std::string& name) const {
  // Geometry the palette never listed stays visible: a row
  // is missing only when its model is not loaded, and the
  // geometry itself is the only record then.
  const LayoutLayerRow* row = RowFor(group, name);
  return row == nullptr || row->visible;
}

void LayoutView::RebuildScene() {
  scene_->clear();
  const RouteModel& route = view_.Route();
  const GdsModel& gds = view_.Gds();
  const FloorplanModel& floorplan = view_.Floorplan();
  const PlacementModel& placement = view_.Placement();
  if (!route.Loaded() && !gds.Loaded() && !floorplan.Loaded() &&
      !placement.Loaded()) {
    auto* placeholder = scene_->addSimpleText(
        "(no layout yet: run floorplan, place, route, or finish "
        "to see the layout.)");
    placeholder->setBrush(QBrush(Qt::white));
    scene_->setSceneRect(placeholder->boundingRect());
    return;
  }
  // The die and core come from the route model when it is
  // loaded, else from the floorplan model, else from the
  // placement model; the annotation rows gate them.
  const std::array<int, 4>* die = nullptr;
  const std::array<int, 4>* core = nullptr;
  if (route.Loaded()) {
    die = &route.DieArea();
    core = &route.CoreArea();
  } else if (floorplan.Loaded()) {
    die = &floorplan.DieArea();
    core = &floorplan.CoreArea();
  } else if (placement.Loaded()) {
    die = &placement.DieArea();
    core = &placement.CoreArea();
  }
  DrawAnnotation(die, core);
  if (source_ == Source::kGds) {
    if (gds.Loaded()) {
      DrawGds();
    } else {
      auto* placeholder = scene_->addSimpleText(
          "(no GDS export yet: run finish or write_gds to see it.)");
      placeholder->setBrush(QBrush(Qt::white));
    }
  } else if (route.Loaded()) {
    DrawRouted();
  }
  if (gds.Loaded() && source_ == Source::kGds && gds.HasBoundingBox()) {
    const std::array<int, 4> box = gds.BoundingBox();
    scene_->setSceneRect(
        QRectF(box[0], -box[3], box[2] - box[0], box[3] - box[1])
            .adjusted(-20, -20, 20, 20));
  } else {
    scene_->setSceneRect(
        scene_->itemsBoundingRect().adjusted(-20, -20, 20, 20));
  }
  FitView();
}

void LayoutView::DrawAnnotation(const std::array<int, 4>* die,
                                const std::array<int, 4>* core) {
  const FloorplanModel& floorplan = view_.Floorplan();
  const PlacementModel& placement = view_.Placement();
  // Die first, heavier: the frame of the canvas.
  if (die != nullptr && RowVisible("Floorplan+Annotation", "die")) {
    const LayoutLayerRow* row = RowFor("Floorplan+Annotation", "die");
    const QColor color =
        row != nullptr ? RowColor(*row, 255) : QColor(Qt::white);
    auto* die_item = scene_->addRect(ToScene(*die));
    die_item->setPen(QPen(color, 2));
    die_item->setBrush(Qt::NoBrush);
  }
  if (core != nullptr && RowVisible("Floorplan+Annotation", "core")) {
    const LayoutLayerRow* row = RowFor("Floorplan+Annotation", "core");
    const QColor color =
        row != nullptr ? RowColor(*row, 255) : QColor(Qt::white);
    auto* core_item = scene_->addRect(ToScene(*core));
    core_item->setPen(QPen(color, 1));
    core_item->setBrush(Qt::NoBrush);
  }
  if (floorplan.Loaded() && RowVisible("Floorplan+Annotation", "rows")) {
    const LayoutLayerRow* row = RowFor("Floorplan+Annotation", "rows");
    const QColor color =
        row != nullptr ? RowColor(*row, 255) : QColor(Qt::gray);
    for (const FloorplanRect& floorplan_row : floorplan.Rows()) {
      auto* row_item = scene_->addRect(ToScene(floorplan_row));
      row_item->setPen(QPen(color, 1));
      row_item->setBrush(Qt::NoBrush);
    }
  }
  if (floorplan.Loaded() && RowVisible("Floorplan+Annotation", "pins") &&
      die != nullptr) {
    const LayoutLayerRow* row = RowFor("Floorplan+Annotation", "pins");
    const QColor color =
        row != nullptr ? RowColor(*row, 255) : QColor(Qt::white);
    const int die_height = (*die)[3] - (*die)[1];
    const QRectF die_rect = ToScene(*die);
    for (const FloorplanPin& pin : floorplan.Pins()) {
      if (!pin.placed) continue;
      const QRectF rect = ToScene(pin.rect);
      // A placed pin with no geometry has no marker.
      if (rect.width() <= 0 || rect.height() <= 0) continue;
      auto* pin_item = scene_->addRect(rect);
      pin_item->setPen(QPen(color, 1));
      pin_item->setBrush(Qt::NoBrush);
      auto* hover = scene_->addRect(rect);
      hover->setPen(Qt::NoPen);
      hover->setBrush(Qt::NoBrush);
      hover->setToolTip(QString::fromStdString(
          pin.name + " (" + pin.direction + "), placed"));
      AddLabelNearRect(scene_, pin.name, rect, die_rect, die_height, color);
    }
  }
  if (placement.Loaded() &&
      RowVisible("Floorplan+Annotation", "instances") &&
      die != nullptr) {
    const LayoutLayerRow* row =
        RowFor("Floorplan+Annotation", "instances");
    const QColor color =
        row != nullptr ? RowColor(*row, 255) : QColor(160, 160, 160);
    const int die_height = (*die)[3] - (*die)[1];
    const QRectF die_rect = ToScene(*die);
    for (const PlacementInstance& instance : placement.Instances()) {
      const QRectF rect = ToScene(instance.rect);
      if (rect.width() <= 0 || rect.height() <= 0) continue;
      auto* item = scene_->addRect(rect);
      item->setPen(QPen(color, 1));
      QColor fill = color;
      fill.setAlpha(64);
      item->setBrush(QBrush(fill));
      item->setToolTip(QString::fromStdString(
          instance.name + " (" + instance.master + ")"));
      AddLabelNearRect(scene_, instance.name, rect, die_rect, die_height,
                       QColor(Qt::white));
    }
  }
}

void LayoutView::DrawRouted() {
  const RouteModel& model = view_.Route();
  // One polyline per wire segment, in its layer's color, at
  // its recorded width; one small square per via, in its via
  // row's color. A hidden layer row hides its segments, and
  // a hidden via row hides its vias.
  for (const RouteSegment& segment : model.Segments()) {
    if (!RowVisible("BEOL", segment.layer)) continue;
    QPolygonF polyline;
    for (const auto& point : segment.points) {
      polyline << ToScenePoint(point.first, point.second);
    }
    if (polyline.size() < 2) continue;
    auto* item = scene_->addPolygon(polyline);
    const LayoutLayerRow* row = RowFor("BEOL", segment.layer);
    const QColor color =
        row != nullptr ? RowColor(*row, 255) : QColor(Qt::white);
    item->setPen(QPen(color, segment.width));
    item->setBrush(Qt::NoBrush);
    item->setToolTip(QString::fromStdString(segment.net + " (" +
                                            segment.layer + ")"));
  }
  // Via squares are sized from the die height, so they read
  // at any zoom: one two-hundredth of the die height, at
  // least 1 database unit.
  const int die_height = model.DieArea()[3] - model.DieArea()[1];
  const qreal via_size = std::max<qreal>(1, die_height / 200.0);
  for (const RouteViaPoint& via : model.Vias()) {
    const std::string via_row = LayoutViaRowName(via.lower_layer);
    if (!via_row.empty() && !RowVisible("BEOL", via_row)) continue;
    const QPointF at = ToScenePoint(via.x, via.y);
    auto* item = scene_->addRect(
        QRectF(at.x() - via_size / 2, at.y() - via_size / 2, via_size,
               via_size));
    const LayoutLayerRow* row =
        via_row.empty() ? nullptr : RowFor("BEOL", via_row);
    const QColor color =
        row != nullptr ? RowColor(*row, 255) : QColor(Qt::white);
    item->setPen(QPen(color, 1));
    QColor fill = color;
    fill.setAlpha(128);
    item->setBrush(QBrush(fill));
    item->setToolTip(QString::fromStdString(
        via.net + " (" + via.lower_layer + "-" + via.upper_layer + ")"));
  }
}

void LayoutView::DrawGds() {
  const GdsModel& model = view_.Gds();
  for (const GdsBoundaryShape& shape : model.Boundaries()) {
    const std::string display =
        LayoutGdsRowName(shape.layer_name, shape.gds_layer);
    if (!RowVisible("BEOL", display)) continue;
    QPolygonF polygon;
    for (const auto& point : shape.points) {
      polygon << ToScenePoint(point[0], point[1]);
    }
    if (polygon.size() < 3) continue;
    auto* item = scene_->addPolygon(polygon);
    const LayoutLayerRow* row = RowFor("BEOL", display);
    const QColor color =
        row != nullptr ? RowColor(*row, 255) : QColor(Qt::white);
    item->setPen(QPen(color, 1));
    QColor fill = color;
    fill.setAlpha(96);
    item->setBrush(QBrush(fill));
    item->setToolTip(QString::fromStdString(shape.structure + " (" +
                                            display + ")"));
  }
  for (const GdsPathShape& shape : model.Paths()) {
    const std::string display =
        LayoutGdsRowName(shape.layer_name, shape.gds_layer);
    if (!RowVisible("BEOL", display)) continue;
    QPolygonF polyline;
    for (const auto& point : shape.points) {
      polyline << ToScenePoint(point[0], point[1]);
    }
    if (polyline.size() < 2) continue;
    auto* item = scene_->addPolygon(polyline);
    const LayoutLayerRow* row = RowFor("BEOL", display);
    const QColor color =
        row != nullptr ? RowColor(*row, 255) : QColor(Qt::white);
    item->setPen(QPen(color, shape.has_width ? std::max(1, shape.width) : 1));
    item->setBrush(Qt::NoBrush);
    item->setToolTip(QString::fromStdString(shape.structure + " (" +
                                            display + ")"));
  }
}

}  // namespace eos::ui
