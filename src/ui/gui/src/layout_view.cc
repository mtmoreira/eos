// gui: the unified layout canvas widget (Qt only).
#include "layout_view.h"

#include <QBrush>
#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QGraphicsEllipseItem>
#include <QGraphicsLineItem>
#include <QGraphicsPolygonItem>
#include <QGraphicsRectItem>
#include <QGraphicsSimpleTextItem>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPen>
#include <QPolygonF>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <set>
#include <sstream>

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

// Item data roles: what a scene item is, which net it
// belongs to, which model index it is, and its name for
// instance/pin/structure kinds.
constexpr int kKindRole = Qt::UserRole;
constexpr int kNetRole = Qt::UserRole + 1;
constexpr int kIndexRole = Qt::UserRole + 2;
constexpr int kTargetRole = Qt::UserRole + 3;

// Formats a double at full useful precision (the registry's
// FormatNumber rule: ostringstream at precision 10).
std::string NumberText(double value) {
  std::ostringstream out;
  out << std::setprecision(10) << value;
  return out.str();
}

// The distance from a point to a segment, in scene units.
double PointSegmentDistance(const QPointF& p, const QPointF& a,
                            const QPointF& b) {
  const double dx = b.x() - a.x();
  const double dy = b.y() - a.y();
  const double len2 = dx * dx + dy * dy;
  double t = 0.0;
  if (len2 > 0.0) {
    t = ((p.x() - a.x()) * dx + (p.y() - a.y()) * dy) / len2;
    t = std::max(0.0, std::min(1.0, t));
  }
  const double cx = a.x() + t * dx;
  const double cy = a.y() + t * dy;
  return std::hypot(p.x() - cx, p.y() - cy);
}

}  // namespace

LayoutView::LayoutView(SessionView& view, LayoutLayerModel& layers,
                       QWidget* parent)
    : QWidget(parent), view_(view), layers_(layers) {
  auto* layout = new QVBoxLayout(this);
  // Toolbar row: source, tools, depth, history, clear, ascend.
  auto* toolbar = new QWidget(this);
  auto* toolbar_layout = new QHBoxLayout(toolbar);
  toolbar_layout->setContentsMargins(0, 0, 0, 0);
  toolbar_layout->addWidget(new QLabel("Source:", toolbar));
  source_selector_ = new QComboBox(toolbar);
  source_selector_->addItem("Routed DB");
  source_selector_->addItem("GDS export");
  toolbar_layout->addWidget(source_selector_);
  toolbar_layout->addWidget(new QLabel("Tool:", toolbar));
  const std::pair<Tool, const char*> tools[] = {
      {Tool::kSelect, "Select"},
      {Tool::kBox, "Box"},
      {Tool::kRuler, "Ruler"},
      {Tool::kProbe, "Probe"},
      {Tool::kTrace, "Trace"},
  };
  for (const auto& entry : tools) {
    auto* button = new QPushButton(entry.second, toolbar);
    button->setCheckable(true);
    button->setChecked(entry.first == Tool::kSelect);
    tool_buttons_[static_cast<int>(entry.first)] = button;
    toolbar_layout->addWidget(button);
    connect(button, &QPushButton::clicked,
            [this, tool = entry.first]() { SetTool(tool); });
  }
  toolbar_layout->addWidget(new QLabel("Depth:", toolbar));
  depth_spin_ = new QSpinBox(toolbar);
  depth_spin_->setRange(0, 16);
  depth_spin_->setValue(1);
  depth_spin_->setToolTip(
      "GDS hierarchy depth: 0 shows the top structure only");
  toolbar_layout->addWidget(depth_spin_);
  connect(depth_spin_, QOverload<int>::of(&QSpinBox::valueChanged),
          [this](int depth) { SetDepth(depth); });
  back_button_ = new QPushButton("Back", toolbar);
  forward_button_ = new QPushButton("Forward", toolbar);
  toolbar_layout->addWidget(back_button_);
  toolbar_layout->addWidget(forward_button_);
  connect(back_button_, &QPushButton::clicked, [this]() { GoBack(); });
  connect(forward_button_, &QPushButton::clicked,
          [this]() { GoForward(); });
  auto* clear_rulers = new QPushButton("Clear rulers", toolbar);
  toolbar_layout->addWidget(clear_rulers);
  connect(clear_rulers, &QPushButton::clicked,
          [this]() { ClearRulers(); });
  auto* ascend = new QPushButton("Ascend", toolbar);
  toolbar_layout->addWidget(ascend);
  connect(ascend, &QPushButton::clicked, [this]() { Ascend(); });
  toolbar_layout->addStretch();
  layout->addWidget(toolbar);
  // Bookmark row.
  auto* bookmark_row = new QWidget(this);
  auto* bookmark_layout = new QHBoxLayout(bookmark_row);
  bookmark_layout->setContentsMargins(0, 0, 0, 0);
  bookmark_layout->addWidget(new QLabel("Bookmark:", bookmark_row));
  bookmark_combo_ = new QComboBox(bookmark_row);
  bookmark_layout->addWidget(bookmark_combo_, 1);
  bookmark_name_ = new QLineEdit(bookmark_row);
  bookmark_name_->setPlaceholderText("bookmark name");
  bookmark_layout->addWidget(bookmark_name_, 1);
  auto* add_bookmark = new QPushButton("Add bookmark", bookmark_row);
  bookmark_layout->addWidget(add_bookmark);
  connect(add_bookmark, &QPushButton::clicked, [this]() {
    const std::string name = bookmark_name_->text().toStdString();
    if (!name.empty()) {
      AddBookmark(name);
      bookmark_name_->clear();
    }
  });
  connect(bookmark_combo_,
          QOverload<int>::of(&QComboBox::currentIndexChanged),
          [this]() {
            const std::string name =
                bookmark_combo_->currentText().toStdString();
            if (!name.empty()) ApplyBookmark(name);
          });
  layout->addWidget(bookmark_row);
  // U6c overlays row: the congestion layer selector and its
  // legend. The selector lists Off plus one entry per routing
  // layer; the legend carries the selected layer's measured
  // numbers (RefreshOverlayLabels keeps it current).
  auto* overlays_row = new QWidget(this);
  auto* overlays_layout = new QHBoxLayout(overlays_row);
  overlays_layout->setContentsMargins(0, 0, 0, 0);
  overlays_layout->addWidget(new QLabel("Congestion:", overlays_row));
  congestion_selector_ = new QComboBox(overlays_row);
  congestion_selector_->addItem("Off");
  overlays_layout->addWidget(congestion_selector_);
  congestion_legend_ = new QLabel(overlays_row);
  congestion_legend_->setText(
      QString::fromStdString(CongestionLegendText()));
  overlays_layout->addWidget(congestion_legend_, 1);
  connect(congestion_selector_,
          QOverload<int>::of(&QComboBox::currentIndexChanged),
          [this]() {
            const std::string name =
                congestion_selector_->currentText().toStdString();
            SetCongestionLayer(name == "Off" ? "" : name);
          });
  layout->addWidget(overlays_row);
  // U6c overlay slots row: density, IR drop, and antenna are
  // honest empty states unless their data exists (antenna
  // only when the signoff payload carries an antenna family).
  auto* slots_row = new QWidget(this);
  auto* slots_layout = new QHBoxLayout(slots_row);
  slots_layout->setContentsMargins(0, 0, 0, 0);
  density_label_ = new QLabel(slots_row);
  density_label_->setText(QString::fromStdString(DensityText()));
  slots_layout->addWidget(density_label_, 1);
  ir_label_ = new QLabel(slots_row);
  ir_label_->setText(QString::fromStdString(IrText()));
  slots_layout->addWidget(ir_label_, 1);
  antenna_label_ = new QLabel(slots_row);
  antenna_label_->setText(QString::fromStdString(AntennaText()));
  slots_layout->addWidget(antenna_label_, 1);
  layout->addWidget(slots_row);
  scene_ = new QGraphicsScene(this);
  view_widget_ = new QGraphicsView(scene_, this);
  // The canvas needs a usable size even when the view is
  // shown standalone: without it the toolbar rows squeeze
  // the canvas into a thin strip and fit-zoom collapses.
  view_widget_->setMinimumSize(640, 480);
  view_widget_->setRenderHint(QPainter::Antialiasing);
  view_widget_->setDragMode(QGraphicsView::ScrollHandDrag);
  view_widget_->setMouseTracking(true);
  view_widget_->viewport()->setMouseTracking(true);
  view_widget_->installEventFilter(this);
  view_widget_->viewport()->installEventFilter(this);
  layout->addWidget(view_widget_, 1);
  connect(source_selector_,
          QOverload<int>::of(&QComboBox::currentIndexChanged), [this]() {
            source_ = source_selector_->currentIndex() == 1
                          ? Source::kGds
                          : Source::kRouted;
            RebuildScene();
          });
  // Probe list, under the canvas.
  probe_list_ = new QListWidget(this);
  probe_list_->setMaximumHeight(96);
  layout->addWidget(probe_list_);
  connect(probe_list_, &QListWidget::itemDoubleClicked,
          [this](QListWidgetItem* item) {
            const int row = probe_list_->row(item);
            if (row < 0 ||
                row >= static_cast<int>(probe_entries_.size())) {
              return;
            }
            const LayoutProbeEntry& entry = probe_entries_[row];
            if (entry.kind == "wire" || entry.kind == "via") {
              TraceNet(entry.net);
            } else if (entry.kind == "instance") {
              if (!view_.SelectHierarchyPath(entry.target)) {
                view_.Selection().SelectInstance(entry.target);
              }
              SetTrace("", false);
            }
          });
  RefreshProbeList();
  // U6c compare panel: the mode label (the canvas is always
  // a read-only viewer; "working copy" when a checkpoint
  // exists to return to), the loaded-databases strip, and
  // the ECO diff empty state (a geometric diff needs two
  // live databases; restore replaces the single live DB).
  auto* compare = new QWidget(this);
  auto* compare_layout = new QVBoxLayout(compare);
  compare_layout->setContentsMargins(0, 0, 0, 0);
  mode_label_ = new QLabel(compare);
  mode_label_->setText(QString::fromStdString(ModeText()));
  compare_layout->addWidget(mode_label_);
  databases_label_ = new QLabel(compare);
  databases_label_->setText(QString::fromStdString(DatabasesText()));
  compare_layout->addWidget(databases_label_);
  eco_diff_label_ = new QLabel(compare);
  eco_diff_label_->setText(QString::fromStdString(EcoDiffText()));
  eco_diff_label_->setWordWrap(true);
  compare_layout->addWidget(eco_diff_label_);
  layout->addWidget(compare);
  // Minimap: a small overview over the canvas, bottom-right.
  minimap_scene_ = new QGraphicsScene(this);
  minimap_ = new QGraphicsView(minimap_scene_, view_widget_);
  minimap_->setFixedSize(180, 135);
  minimap_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  minimap_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  minimap_->setMouseTracking(true);
  minimap_->viewport()->installEventFilter(this);
  UpdateNavButtons();
}

void LayoutView::Refresh() {
  RefreshCongestionSelector();
  RebuildScene();
  FitView();
  ApplySharedSelection();
  RefreshOverlayLabels();
}

void LayoutView::FitView() {
  // No fit for an empty scene: the placeholder is one text
  // item, and fitting it would scale that text to fill the
  // view. RebuildScene sets the scene rect for real geometry.
  if (!view_.Route().Loaded() && !view_.Gds().Loaded() &&
      !view_.Floorplan().Loaded() && !view_.Placement().Loaded()) {
    UpdateMinimap();
    return;
  }
  view_widget_->fitInView(scene_->sceneRect(), Qt::KeepAspectRatio);
  UpdateMinimap();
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
  minimap_->move(view_widget_->width() - 190,
                 view_widget_->height() - 145);
  FitView();
}

void LayoutView::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  minimap_->move(view_widget_->width() - 190,
                 view_widget_->height() - 145);
  FitView();
}

bool LayoutView::eventFilter(QObject* watched, QEvent* event) {
  // Qt delivers parent/child events to this filter while the
  // canvas and minimap are still under construction (creating
  // the view with this widget as its parent already routes
  // events here), when both pointers are still null: base
  // handling only, until the widgets exist.
  if (view_widget_ == nullptr || minimap_ == nullptr) {
    return QWidget::eventFilter(watched, event);
  }
  if (watched == view_widget_ && event->type() == QEvent::Resize) {
    FitView();
    return QWidget::eventFilter(watched, event);
  }
  if (watched == minimap_->viewport() &&
      event->type() == QEvent::MouseButtonPress) {
    // Click-to-center on the overview: the minimap scene
    // shares the main scene's coordinates, so the clicked
    // point is a main-scene point.
    auto* mouse = static_cast<QMouseEvent*>(event);
    const QPointF scene_point =
        minimap_->mapToScene(mouse->position().toPoint());
    view_widget_->centerOn(scene_point);
    UpdateMinimap();
    return true;
  }
  if (watched != view_widget_->viewport()) {
    return QWidget::eventFilter(watched, event);
  }
  switch (event->type()) {
    case QEvent::Wheel: {
      // U6a installed this handler on the view, where wheel
      // events never arrive (they go to the viewport), so
      // wheel zoom never worked; U6b handles it here.
      auto* wheel = static_cast<QWheelEvent*>(event);
      // Scrolling up zooms in: a positive delta grows the
      // scale.
      const double factor =
          std::pow(1.15, wheel->angleDelta().y() / 120.0);
      BeginNavigation();
      view_widget_->setTransformationAnchor(
          QGraphicsView::AnchorUnderMouse);
      view_widget_->scale(factor, factor);
      EndNavigation();
      UpdateMinimap();
      return true;
    }
    case QEvent::MouseMove: {
      auto* mouse = static_cast<QMouseEvent*>(event);
      QPointF dbu;
      if (ViewportToDbu(mouse->position(), &dbu) &&
          cursor_callback_ != nullptr) {
        cursor_callback_(static_cast<int>(std::lround(dbu.x())),
                         static_cast<int>(std::lround(dbu.y())));
      }
      if ((mouse->buttons() & Qt::LeftButton) != 0 &&
          (mouse->position() - press_viewport_).manhattanLength() > 4) {
        press_moved_ = true;
      }
      return QWidget::eventFilter(watched, event);
    }
    case QEvent::MouseButtonPress: {
      auto* mouse = static_cast<QMouseEvent*>(event);
      if (mouse->button() != Qt::LeftButton) {
        return QWidget::eventFilter(watched, event);
      }
      QPointF dbu;
      if (!ViewportToDbu(mouse->position(), &dbu)) {
        return QWidget::eventFilter(watched, event);
      }
      press_dbu_ = dbu;
      press_viewport_ = mouse->position();
      press_moved_ = false;
      switch (tool_) {
        case Tool::kSelect:
          // The press may start a hand-drag pan; the click
          // is judged on release.
          break;
        case Tool::kBox:
          return true;
        case Tool::kRuler: {
          const QPointF snapped = SnapPoint(dbu);
          if (ruler_pending_) {
            AddRuler(ruler_start_, snapped);
            ruler_pending_ = false;
          } else {
            ruler_pending_ = true;
            ruler_start_ = snapped;
          }
          return true;
        }
        case Tool::kProbe:
          ProbeAt(dbu);
          return true;
        case Tool::kTrace: {
          QGraphicsItem* item = ItemAtDbu(dbu);
          if (item != nullptr) {
            const std::string kind =
                item->data(kKindRole).toString().toStdString();
            if (kind == "wire" || kind == "via") {
              TraceNet(item->data(kNetRole).toString().toStdString());
            } else {
              SetTrace("", false);
            }
          } else {
            SetTrace("", false);
          }
          return true;
        }
      }
      return QWidget::eventFilter(watched, event);
    }
    case QEvent::MouseButtonRelease: {
      auto* mouse = static_cast<QMouseEvent*>(event);
      if (mouse->button() != Qt::LeftButton) {
        return QWidget::eventFilter(watched, event);
      }
      QPointF dbu;
      const bool inside = ViewportToDbu(mouse->position(), &dbu);
      switch (tool_) {
        case Tool::kSelect:
          if (!press_moved_ && inside) {
            PublishItemSelection(ItemAtDbu(dbu));
          }
          break;
        case Tool::kBox:
          if (press_moved_ && inside) {
            const QPointF start_scene = view_widget_->mapToScene(
                press_viewport_.toPoint());
            const QPointF end_scene = view_widget_->mapToScene(
                mouse->position().toPoint());
            const QRectF box(start_scene, end_scene);
            if (box.width() > 1 && box.height() > 1) {
              ZoomToBox(box.normalized());
            }
          }
          return true;
        case Tool::kRuler:
          if (press_moved_ && ruler_pending_ && inside) {
            AddRuler(ruler_start_, SnapPoint(dbu));
            ruler_pending_ = false;
          }
          return true;
        default:
          break;
      }
      return QWidget::eventFilter(watched, event);
    }
    case QEvent::MouseButtonDblClick: {
      auto* mouse = static_cast<QMouseEvent*>(event);
      if (mouse->button() != Qt::LeftButton) {
        return QWidget::eventFilter(watched, event);
      }
      QPointF dbu;
      if (!ViewportToDbu(mouse->position(), &dbu)) {
        return QWidget::eventFilter(watched, event);
      }
      QGraphicsItem* item = ItemAtDbu(dbu);
      if (item != nullptr) {
        const std::string kind =
            item->data(kKindRole).toString().toStdString();
        if (kind == "gds-boundary" || kind == "gds-path") {
          DescendInto(item->data(kTargetRole).toString().toStdString());
          return true;
        }
      }
      BeginNavigation();
      FitView();
      EndNavigation();
      return true;
    }
    case QEvent::KeyPress: {
      auto* key = static_cast<QKeyEvent*>(event);
      if (key->key() == Qt::Key_Delete && selected_ruler_ >= 0 &&
          selected_ruler_ < static_cast<int>(rulers_.size())) {
        rulers_.erase(rulers_.begin() + selected_ruler_);
        selected_ruler_ = -1;
        RebuildScene();
        return true;
      }
      return QWidget::eventFilter(watched, event);
    }
    default:
      return QWidget::eventFilter(watched, event);
  }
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
  DrawCongestionTint();
  DrawMarkers();
  DrawRulers();
  DrawFlightLines();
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
  // Annotation dims while a trace is active so the traced
  // net stands out; the frame stays readable. The rest is
  // U6a's drawing, unchanged: die heavier than core, pins
  // as unfilled outlines with a hover rect each, instances
  // under the Floorplan+Annotation instances row with a
  // light fill and white labels.
  const int alpha = traced_net_.empty() ? 255 : 128;
  // Die first, heavier: the frame of the canvas.
  if (die != nullptr && RowVisible("Floorplan+Annotation", "die")) {
    const LayoutLayerRow* row = RowFor("Floorplan+Annotation", "die");
    const QColor color =
        row != nullptr ? RowColor(*row, alpha) : QColor(Qt::white);
    auto* die_item = scene_->addRect(ToScene(*die));
    die_item->setPen(QPen(color, 2));
    die_item->setBrush(Qt::NoBrush);
    die_item->setData(kKindRole, "die");
  }
  if (core != nullptr && RowVisible("Floorplan+Annotation", "core")) {
    const LayoutLayerRow* row = RowFor("Floorplan+Annotation", "core");
    const QColor color =
        row != nullptr ? RowColor(*row, alpha) : QColor(Qt::white);
    auto* core_item = scene_->addRect(ToScene(*core));
    core_item->setPen(QPen(color, 1));
    core_item->setBrush(Qt::NoBrush);
    core_item->setData(kKindRole, "core");
  }
  if (floorplan.Loaded() && RowVisible("Floorplan+Annotation", "rows")) {
    const LayoutLayerRow* row = RowFor("Floorplan+Annotation", "rows");
    const QColor color =
        row != nullptr ? RowColor(*row, alpha) : QColor(Qt::gray);
    for (std::size_t i = 0; i < floorplan.Rows().size(); ++i) {
      auto* row_item = scene_->addRect(ToScene(floorplan.Rows()[i]));
      row_item->setPen(QPen(color, 1));
      row_item->setBrush(Qt::NoBrush);
      row_item->setData(kKindRole, "row");
      row_item->setData(kIndexRole, static_cast<int>(i));
    }
  }
  if (floorplan.Loaded() && RowVisible("Floorplan+Annotation", "pins") &&
      die != nullptr) {
    const LayoutLayerRow* row = RowFor("Floorplan+Annotation", "pins");
    const QColor color =
        row != nullptr ? RowColor(*row, alpha) : QColor(Qt::white);
    const int die_height = (*die)[3] - (*die)[1];
    const QRectF die_rect = ToScene(*die);
    for (std::size_t i = 0; i < floorplan.Pins().size(); ++i) {
      const FloorplanPin& pin = floorplan.Pins()[i];
      if (!pin.placed) continue;
      const QRectF rect = ToScene(pin.rect);
      // A placed pin with no geometry has no marker.
      if (rect.width() <= 0 || rect.height() <= 0) continue;
      auto* pin_item = scene_->addRect(rect);
      pin_item->setPen(QPen(color, 1));
      pin_item->setBrush(Qt::NoBrush);
      pin_item->setData(kKindRole, "pin");
      pin_item->setData(kTargetRole, QString::fromStdString(pin.name));
      pin_item->setData(kIndexRole, static_cast<int>(i));
      auto* hover = scene_->addRect(rect);
      hover->setPen(Qt::NoPen);
      hover->setBrush(Qt::NoBrush);
      hover->setToolTip(QString::fromStdString(
          pin.name + " (" + pin.direction + "), placed"));
      hover->setData(kKindRole, "pin");
      hover->setData(kTargetRole, QString::fromStdString(pin.name));
      hover->setData(kIndexRole, static_cast<int>(i));
      AddLabelNearRect(scene_, pin.name, rect, die_rect, die_height, color);
    }
  }
  if (placement.Loaded() &&
      RowVisible("Floorplan+Annotation", "instances") &&
      die != nullptr) {
    const LayoutLayerRow* row =
        RowFor("Floorplan+Annotation", "instances");
    const QColor color =
        row != nullptr ? RowColor(*row, alpha) : QColor(160, 160, 160);
    const int die_height = (*die)[3] - (*die)[1];
    const QRectF die_rect = ToScene(*die);
    for (std::size_t i = 0; i < placement.Instances().size(); ++i) {
      const PlacementInstance& instance = placement.Instances()[i];
      const QRectF rect = ToScene(instance.rect);
      if (rect.width() <= 0 || rect.height() <= 0) continue;
      auto* item = scene_->addRect(rect);
      item->setPen(QPen(color, 1));
      QColor fill = color;
      fill.setAlpha(64);
      item->setBrush(QBrush(fill));
      item->setToolTip(QString::fromStdString(
          instance.name + " (" + instance.master + ")"));
      item->setData(kKindRole, "instance");
      item->setData(kTargetRole, QString::fromStdString(instance.name));
      item->setData(kIndexRole, static_cast<int>(i));
      AddLabelNearRect(scene_, instance.name, rect, die_rect, die_height,
                       QColor(Qt::white));
    }
  }
}

void LayoutView::DrawRouted() {
  const RouteModel& model = view_.Route();
  const bool tracing = !traced_net_.empty();
  for (std::size_t i = 0; i < model.Segments().size(); ++i) {
    const RouteSegment& segment = model.Segments()[i];
    if (!RowVisible("BEOL", segment.layer)) continue;
    QPolygonF polyline;
    for (const auto& point : segment.points) {
      polyline << ToScenePoint(point.first, point.second);
    }
    if (polyline.size() < 2) continue;
    auto* item = scene_->addPolygon(polyline);
    const LayoutLayerRow* row = RowFor("BEOL", segment.layer);
    const bool traced = tracing && segment.net == traced_net_;
    QColor color =
        row != nullptr ? RowColor(*row, 255) : QColor(Qt::white);
    if (traced) {
      // The trace highlight: a yellow pen at the drawn width.
      item->setPen(QPen(Qt::yellow, segment.width));
    } else {
      if (tracing) color.setAlpha(64);
      item->setPen(QPen(color, segment.width));
    }
    item->setBrush(Qt::NoBrush);
    item->setToolTip(QString::fromStdString(
        segment.net + " (" + segment.layer + ")"));
    item->setData(kKindRole, "wire");
    item->setData(kNetRole, QString::fromStdString(segment.net));
    item->setData(kIndexRole, static_cast<int>(i));
  }
  // Via squares are sized from the die height, so they read
  // at any zoom: one two-hundredth of the die height, at
  // least 1 database unit. A via lives on its via row, named
  // from its lower metal: hiding that row hides the via.
  for (std::size_t i = 0; i < model.Vias().size(); ++i) {
    const RouteViaPoint& via = model.Vias()[i];
    const std::string via_row = LayoutViaRowName(via.lower_layer);
    if (!via_row.empty() && !RowVisible("BEOL", via_row)) continue;
    const int die_height = model.DieArea()[3] - model.DieArea()[1];
    const qreal half = std::max<qreal>(1, die_height / 200.0) / 2;
    auto* item = scene_->addRect(
        QRectF(via.x - half, -via.y - half, half * 2, half * 2));
    const LayoutLayerRow* row =
        via_row.empty() ? nullptr : RowFor("BEOL", via_row);
    const bool traced = tracing && via.net == traced_net_;
    QColor color =
        row != nullptr ? RowColor(*row, 255) : QColor(Qt::white);
    if (traced) {
      item->setPen(QPen(Qt::yellow, 1));
      QColor fill(Qt::yellow);
      fill.setAlpha(192);
      item->setBrush(QBrush(fill));
    } else {
      if (tracing) color.setAlpha(64);
      item->setPen(QPen(color, 1));
      QColor fill = color;
      fill.setAlpha(tracing ? 32 : 128);
      item->setBrush(QBrush(fill));
    }
    item->setToolTip(QString::fromStdString(
        via.net + " (" + via.lower_layer + "-" + via.upper_layer + ")"));
    item->setData(kKindRole, "via");
    item->setData(kNetRole, QString::fromStdString(via.net));
    item->setData(kIndexRole, static_cast<int>(i));
  }
}

void LayoutView::DrawGds() {
  const GdsModel& model = view_.Gds();
  // GDS shapes are gated on their BEOL row, as in U6a: a
  // GDS boundary on em1 hides with the em1 palette row.
  // The U6b deltas are the depth filter and the data roles.
  for (std::size_t i = 0; i < model.Boundaries().size(); ++i) {
    const GdsBoundaryShape& shape = model.Boundaries()[i];
    if (!GdsStructureShown(shape.structure)) continue;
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
    item->setData(kKindRole, "gds-boundary");
    item->setData(kTargetRole, QString::fromStdString(shape.structure));
    item->setData(kIndexRole, static_cast<int>(i));
  }
  for (std::size_t i = 0; i < model.Paths().size(); ++i) {
    const GdsPathShape& shape = model.Paths()[i];
    if (!GdsStructureShown(shape.structure)) continue;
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
    item->setPen(QPen(color, shape.has_width ? std::max(1, shape.width)
                                             : 1));
    item->setBrush(Qt::NoBrush);
    item->setToolTip(QString::fromStdString(shape.structure + " (" +
                                            display + ")"));
    item->setData(kKindRole, "gds-path");
    item->setData(kTargetRole, QString::fromStdString(shape.structure));
    item->setData(kIndexRole, static_cast<int>(i));
  }
}

void LayoutView::DrawMarkers() {
  const SignoffModel& signoff = view_.Signoff();
  if (!signoff.Loaded()) return;
  // Markers are bright and always findable: a cosmetic
  // 2-pixel outline plus an X through the box, drawn after
  // the geometry so they sit on top of everything. The
  // palette's Verification rows gate them (one row per DRC
  // family, one "lvs" row), so hiding a row hides its
  // markers. Antenna-family violations draw as their own
  // kind in orange; the rest of the DRC violations draw red.
  auto draw_marker = [this](const std::array<int, 4>& bbox,
                           const QColor& color, const std::string& kind,
                           const std::string& net,
                           const std::string& target, int index,
                           const std::string& tooltip) {
    const QRectF rect = ToScene(bbox);
    QPen pen(color, 2);
    pen.setCosmetic(true);
    auto* item = scene_->addRect(rect, pen);
    item->setBrush(Qt::NoBrush);
    item->setToolTip(QString::fromStdString(tooltip));
    item->setData(kKindRole, QString::fromStdString(kind));
    item->setData(kNetRole, QString::fromStdString(net));
    item->setData(kTargetRole, QString::fromStdString(target));
    item->setData(kIndexRole, index);
    auto* cross = scene_->addLine(
        QLineF(rect.topLeft(), rect.bottomRight()), pen);
    cross->setData(kKindRole, QString::fromStdString(kind));
    cross->setData(kNetRole, QString::fromStdString(net));
    cross->setData(kTargetRole, QString::fromStdString(target));
    cross->setData(kIndexRole, index);
    auto* cross2 = scene_->addLine(
        QLineF(rect.topRight(), rect.bottomLeft()), pen);
    cross2->setData(kKindRole, QString::fromStdString(kind));
    cross2->setData(kNetRole, QString::fromStdString(net));
    cross2->setData(kTargetRole, QString::fromStdString(target));
    cross2->setData(kIndexRole, index);
  };
  const std::vector<SignoffDrcViolation>& violations =
      signoff.DrcViolationList();
  for (std::size_t i = 0; i < violations.size(); ++i) {
    const SignoffDrcViolation& violation = violations[i];
    if (!RowVisible("Verification", violation.check)) continue;
    const bool antenna = violation.check == "antenna";
    const QColor color =
        antenna ? QColor(255, 165, 0) : QColor(255, 0, 0);
    draw_marker({violation.x1, violation.y1, violation.x2,
                 violation.y2},
                color, antenna ? "antenna-marker" : "drc-marker",
                violation.net, violation.check, static_cast<int>(i),
                violation.check + " " + violation.layer + " " +
                    violation.net + " " + violation.detail);
  }
  if (RowVisible("Verification", "lvs")) {
    const std::vector<SignoffLvsMismatch>& mismatches =
        signoff.LvsMismatchList();
    for (std::size_t i = 0; i < mismatches.size(); ++i) {
      const SignoffLvsMismatch& mismatch = mismatches[i];
      QColor color(Qt::yellow);
      if (mismatch.kind == "short") {
        color = QColor(255, 0, 255);
      } else if (mismatch.kind == "floating") {
        color = QColor(0, 255, 255);
      }
      std::string tooltip = mismatch.kind + " " + mismatch.net;
      if (mismatch.kind == "short") {
        tooltip += " vs " + mismatch.other_net + " " + mismatch.layer;
      } else if (mismatch.kind == "open") {
        tooltip += " pin " + mismatch.pin;
      } else if (mismatch.kind == "floating") {
        tooltip += " " + mismatch.layer;
      }
      draw_marker({mismatch.x1, mismatch.y1, mismatch.x2,
                   mismatch.y2},
                  color, "lvs-marker", mismatch.net, mismatch.kind,
                  static_cast<int>(i), tooltip);
    }
  }
}

void LayoutView::DrawCongestionTint() {
  if (congestion_layer_.empty()) return;
  const RouteModel& route = view_.Route();
  if (!route.Loaded()) return;
  // Keep the bins in a local: taking a pointer into the
  // temporary CongestionBins() returns would dangle once
  // the loop ends.
  const std::vector<LayoutCongestionBin> bins = CongestionBins();
  const LayoutCongestionBin* bin = nullptr;
  for (const LayoutCongestionBin& candidate : bins) {
    if (candidate.layer == congestion_layer_) {
      bin = &candidate;
      break;
    }
  }
  if (bin == nullptr) return;
  const std::array<int, 4>* die = OverlayDie();
  if (die == nullptr) return;
  // The tint is a whole-die wash because the data is
  // per-layer, not per-gcell: it says how loaded this layer
  // is across the design, not where. Green below 80%,
  // amber to 100%, red past it or on any overflow.
  QColor color(0, 200, 0);
  if (bin->overflow > 0 || bin->ratio > 1.0) {
    color = QColor(255, 0, 0);
  } else if (bin->ratio >= 0.8) {
    color = QColor(255, 165, 0);
  }
  color.setAlpha(64);
  auto* item = scene_->addRect(ToScene(*die));
  item->setPen(Qt::NoPen);
  item->setBrush(QBrush(color));
  item->setToolTip(QString::fromStdString(CongestionLegendText()));
  item->setData(kKindRole, "congestion-tint");
  item->setData(kTargetRole, QString::fromStdString(bin->layer));
}

void LayoutView::DrawRulers() {
  const RouteModel& route = view_.Route();
  const int die_height =
      route.Loaded() ? route.DieArea()[3] - route.DieArea()[1] : 0;
  QFont label_font;
  label_font.setPixelSize(std::max(1, die_height / 50));
  for (std::size_t i = 0; i < rulers_.size(); ++i) {
    const LayoutRuler& ruler = rulers_[i];
    const QPointF a = ToScenePoint(static_cast<int>(std::lround(ruler.a.x())),
                                   static_cast<int>(std::lround(ruler.a.y())));
    const QPointF b = ToScenePoint(static_cast<int>(std::lround(ruler.b.x())),
                                   static_cast<int>(std::lround(ruler.b.y())));
    QPen pen(Qt::white, 2);
    pen.setCosmetic(true);
    auto* line = scene_->addLine(QLineF(a, b), pen);
    line->setData(kKindRole, "ruler");
    line->setData(kIndexRole, static_cast<int>(i));
    auto* label = scene_->addSimpleText(
        QString::fromStdString(RulerText(i)));
    label->setFont(label_font);
    label->setBrush(QBrush(Qt::white));
    label->setPos((a + b) / 2);
  }
  if (ruler_pending_) {
    // A pending ruler start: a small "+" at the snapped point.
    const QPointF at = ToScenePoint(
        static_cast<int>(std::lround(ruler_start_.x())),
        static_cast<int>(std::lround(ruler_start_.y())));
    auto* marker = scene_->addSimpleText("+");
    marker->setFont(label_font);
    marker->setBrush(QBrush(Qt::white));
    marker->setPos(at);
  }
}

void LayoutView::DrawFlightLines() {
  if (source_ != Source::kRouted) return;
  const RouteModel& model = view_.Route();
  if (!model.Loaded()) return;
  const bool tracing = !traced_net_.empty();
  const int die_height = model.DieArea()[3] - model.DieArea()[1];
  const qreal dot_half = std::max<qreal>(1, die_height / 200.0) / 2;
  // The traced routed net: a dashed star joining its wire
  // endpoints (the rat's nest view of the net).
  if (tracing) {
    std::set<std::pair<int, int>> endpoints;
    for (const RouteSegment& segment : model.Segments()) {
      if (segment.net != traced_net_ || segment.points.size() < 2) {
        continue;
      }
      endpoints.insert(segment.points.front());
      endpoints.insert(segment.points.back());
    }
    if (endpoints.size() >= 2) {
      const std::pair<int, int> first = *endpoints.begin();
      QPen pen(Qt::yellow, 2, Qt::DashLine);
      pen.setCosmetic(true);
      for (auto it = std::next(endpoints.begin());
           it != endpoints.end(); ++it) {
        auto* line = scene_->addLine(
            QLineF(ToScenePoint(first.first, first.second),
                   ToScenePoint(it->first, it->second)),
            pen);
        line->setData(kKindRole, "flight");
        line->setData(kNetRole, QString::fromStdString(traced_net_));
      }
    }
  }
  // Unwired nets: dashed lines joining the pin centers; a
  // single pin is a marker dot. The traced unwired net
  // draws yellow; the rest draw cyan. These always render:
  // they are the net's only canvas presence.
  for (const RouteUnwiredNet& unwired : model.UnwiredPins()) {
    if (unwired.pins.empty()) continue;
    const bool traced = tracing && unwired.net == traced_net_;
    const QColor color = traced ? Qt::yellow : Qt::cyan;
    QPen pen(color, 2, Qt::DashLine);
    pen.setCosmetic(true);
    if (unwired.pins.size() == 1) {
      const QPointF at = ToScenePoint(unwired.pins[0].first,
                                     unwired.pins[0].second);
      auto* dot = scene_->addEllipse(
          QRectF(at.x() - dot_half, at.y() - dot_half, dot_half * 2,
                 dot_half * 2),
          pen, QBrush(color));
      dot->setData(kKindRole, "unwired-flight");
      dot->setData(kNetRole, QString::fromStdString(unwired.net));
      continue;
    }
    for (std::size_t i = 1; i < unwired.pins.size(); ++i) {
      auto* line = scene_->addLine(
          QLineF(ToScenePoint(unwired.pins[i - 1].first,
                              unwired.pins[i - 1].second),
                 ToScenePoint(unwired.pins[i].first,
                              unwired.pins[i].second)),
          pen);
      line->setData(kKindRole, "unwired-flight");
      line->setData(kNetRole, QString::fromStdString(unwired.net));
    }
  }
}

void LayoutView::SetTool(Tool tool) {
  tool_ = tool;
  ruler_pending_ = false;
  for (int i = 0; i < 5; ++i) {
    if (tool_buttons_[i] != nullptr) {
      const QSignalBlocker block(tool_buttons_[i]);
      tool_buttons_[i]->setChecked(i == static_cast<int>(tool));
    }
  }
  view_widget_->setDragMode(tool == Tool::kSelect
                                ? QGraphicsView::ScrollHandDrag
                                : QGraphicsView::NoDrag);
}

double LayoutView::DbuPerMicron() const {
  const double route_units = view_.Route().DbuPerMicron();
  if (route_units > 0.0) return route_units;
  return view_.Gds().DbuPerMicron();
}

QPointF LayoutView::SnapPoint(const QPointF& dbu) const {
  const RouteModel& route = view_.Route();
  if (!route.Loaded() || !route.HasSite()) return dbu;
  const std::array<int, 2> origin = {route.DieArea()[0],
                                     route.DieArea()[1]};
  const std::array<int, 2> site = route.SiteSize();
  const double snapped_x =
      origin[0] + std::llround((dbu.x() - origin[0]) / site[0]) * site[0];
  const double snapped_y =
      origin[1] + std::llround((dbu.y() - origin[1]) / site[1]) * site[1];
  return QPointF(snapped_x, snapped_y);
}

std::size_t LayoutView::AddRuler(const QPointF& a_dbu,
                                 const QPointF& b_dbu) {
  LayoutRuler ruler;
  ruler.a = SnapPoint(a_dbu);
  ruler.b = SnapPoint(b_dbu);
  rulers_.push_back(ruler);
  RebuildScene();
  return rulers_.size() - 1;
}

void LayoutView::ClearRulers() {
  rulers_.clear();
  selected_ruler_ = -1;
  ruler_pending_ = false;
  RebuildScene();
}

std::string LayoutView::RulerText(std::size_t index) const {
  if (index >= rulers_.size()) return "";
  const LayoutRuler& ruler = rulers_[index];
  const double dx = ruler.b.x() - ruler.a.x();
  const double dy = ruler.b.y() - ruler.a.y();
  const double length = std::hypot(dx, dy);
  std::string text = NumberText(length) + " DBU";
  const double dbu = DbuPerMicron();
  if (dbu > 0.0) {
    std::ostringstream um;
    um << std::fixed << std::setprecision(3) << length / dbu;
    text += " (" + um.str() + " µm)";
  }
  text += ", dx=" + NumberText(dx) + ", dy=" + NumberText(dy);
  return text;
}

std::string LayoutView::CursorText(int x_dbu, int y_dbu) const {
  std::string text =
      std::to_string(x_dbu) + ", " + std::to_string(y_dbu) + " DBU";
  const double dbu = DbuPerMicron();
  if (dbu > 0.0) {
    std::ostringstream um;
    um << std::fixed << std::setprecision(3) << x_dbu / dbu << ", "
       << y_dbu / dbu;
    text += " (" + um.str() + " µm)";
  }
  return text;
}

std::vector<LayoutCongestionBin> LayoutView::CongestionBins() const {
  std::vector<LayoutCongestionBin> bins;
  const RouteModel& route = view_.Route();
  if (!route.Loaded()) return bins;
  for (const RouteLayer& layer : route.Layers()) {
    LayoutCongestionBin bin;
    bin.layer = layer.name;
    bin.capacity = layer.capacity;
    bin.usage = layer.usage;
    bin.overflow = layer.overflow;
    bin.ratio = layer.capacity > 0
                    ? static_cast<double>(layer.usage) /
                          static_cast<double>(layer.capacity)
                    : 0.0;
    bins.push_back(bin);
  }
  return bins;
}

bool LayoutView::SetCongestionLayer(const std::string& layer) {
  if (layer.empty()) {
    if (congestion_layer_.empty()) return true;
    congestion_layer_.clear();
    if (congestion_selector_ != nullptr) {
      const QSignalBlocker block(congestion_selector_);
      congestion_selector_->setCurrentIndex(0);
    }
    RebuildScene();
    RefreshOverlayLabels();
    return true;
  }
  bool found = false;
  for (const LayoutCongestionBin& bin : CongestionBins()) {
    if (bin.layer == layer) {
      found = true;
      break;
    }
  }
  if (!found) return false;
  if (layer == congestion_layer_) return true;
  congestion_layer_ = layer;
  if (congestion_selector_ != nullptr) {
    const QSignalBlocker block(congestion_selector_);
    const int index = congestion_selector_->findText(
        QString::fromStdString(layer));
    if (index >= 0) congestion_selector_->setCurrentIndex(index);
  }
  RebuildScene();
  RefreshOverlayLabels();
  return true;
}

std::string LayoutView::CongestionLegendText() const {
  if (congestion_layer_.empty()) {
    return "Congestion: off (select a layer to tint the die by "
           "utilization)";
  }
  for (const LayoutCongestionBin& bin : CongestionBins()) {
    if (bin.layer != congestion_layer_) continue;
    std::ostringstream out;
    out << "Congestion " << bin.layer << ": " << bin.usage << "/"
        << bin.capacity << " (" << std::fixed << std::setprecision(1)
        << bin.ratio * 100.0 << "%), overflow " << bin.overflow;
    return out.str();
  }
  return "Congestion: off (select a layer to tint the die by "
         "utilization)";
}

std::string LayoutView::DensityText() const {
  return "Density: no window-density data (EOS computes no "
         "window density)";
}

std::string LayoutView::IrText() const {
  return "IR drop: no rail-analysis engine (no IR data)";
}

std::string LayoutView::AntennaText() const {
  const SignoffModel& signoff = view_.Signoff();
  std::size_t family_violations = 0;
  bool has_family = false;
  for (const SignoffDrcFamily& family : signoff.DrcFamilies()) {
    if (family.family != "antenna") continue;
    has_family = true;
    family_violations = family.violations;
    break;
  }
  if (!has_family) {
    return "Antenna: no antenna family in the signoff payload";
  }
  std::size_t located = 0;
  for (const SignoffDrcViolation& violation :
       signoff.DrcViolationList()) {
    if (violation.check == "antenna") ++located;
  }
  return "Antenna: " + std::to_string(family_violations) +
         " violation(s), " + std::to_string(located) +
         " located marker(s)";
}

std::string LayoutView::ModeText() const {
  std::string text = "Mode: read-only";
  const std::string& checkpoint = view_.CheckpointName();
  if (!checkpoint.empty()) {
    text += " (working copy, checkpoint: " + checkpoint + ")";
  }
  return text;
}

std::string LayoutView::DatabasesText() const {
  std::string text = "Databases:";
  const bool def_loaded = view_.Floorplan().Loaded() ||
                          view_.Placement().Loaded() ||
                          view_.Route().Loaded();
  text += def_loaded ? " DEF loaded" : " DEF not loaded";
  if (view_.Gds().Loaded()) {
    text += " | GDS " + view_.Gds().Path();
  } else {
    text += " | GDS not exported";
  }
  if (view_.Extract().Loaded()) {
    text += " | SPEF ";
    text += view_.Extract().SpefPath().empty()
                ? "loaded"
                : view_.Extract().SpefPath();
  } else {
    text += " | SPEF not written";
  }
  if (view_.Route().Loaded()) {
    text += " | Liberty " + view_.Route().LibertyCorner();
  } else {
    text += " | Liberty none";
  }
  return text;
}

std::string LayoutView::EcoDiffText() const {
  return "ECO diff: no comparison loaded (geometric diff needs "
         "two live databases; restore replaces the single live "
         "DB)";
}

std::size_t LayoutView::MarkerItemCount() const {
  // One rect per marker; the two cross lines carry the same
  // kind but are not counted.
  std::size_t count = 0;
  if (scene_ == nullptr) return count;
  for (const QGraphicsItem* item : scene_->items()) {
    if (dynamic_cast<const QGraphicsRectItem*>(item) == nullptr) {
      continue;
    }
    const std::string kind =
        item->data(kKindRole).toString().toStdString();
    if (kind == "drc-marker" || kind == "lvs-marker" ||
        kind == "antenna-marker") {
      ++count;
    }
  }
  return count;
}

const std::array<int, 4>* LayoutView::OverlayDie() const {
  const RouteModel& route = view_.Route();
  if (route.Loaded()) return &route.DieArea();
  const FloorplanModel& floorplan = view_.Floorplan();
  if (floorplan.Loaded()) return &floorplan.DieArea();
  const PlacementModel& placement = view_.Placement();
  if (placement.Loaded()) return &placement.DieArea();
  return nullptr;
}

void LayoutView::RefreshCongestionSelector() {
  if (congestion_selector_ == nullptr) return;
  const QSignalBlocker block(congestion_selector_);
  congestion_selector_->clear();
  congestion_selector_->addItem("Off");
  for (const LayoutCongestionBin& bin : CongestionBins()) {
    congestion_selector_->addItem(QString::fromStdString(bin.layer));
  }
  if (congestion_layer_.empty()) {
    congestion_selector_->setCurrentIndex(0);
    return;
  }
  const int index = congestion_selector_->findText(
      QString::fromStdString(congestion_layer_));
  if (index < 0) {
    // The selected layer no longer exists: the overlay
    // turns off (RebuildScene follows in Refresh).
    congestion_layer_.clear();
    congestion_selector_->setCurrentIndex(0);
    return;
  }
  congestion_selector_->setCurrentIndex(index);
}

void LayoutView::RefreshOverlayLabels() {
  if (congestion_legend_ != nullptr) {
    congestion_legend_->setText(
        QString::fromStdString(CongestionLegendText()));
  }
  if (density_label_ != nullptr) {
    density_label_->setText(QString::fromStdString(DensityText()));
  }
  if (ir_label_ != nullptr) {
    ir_label_->setText(QString::fromStdString(IrText()));
  }
  if (antenna_label_ != nullptr) {
    antenna_label_->setText(QString::fromStdString(AntennaText()));
  }
  if (mode_label_ != nullptr) {
    mode_label_->setText(QString::fromStdString(ModeText()));
  }
  if (databases_label_ != nullptr) {
    databases_label_->setText(
        QString::fromStdString(DatabasesText()));
  }
  if (eco_diff_label_ != nullptr) {
    eco_diff_label_->setText(QString::fromStdString(EcoDiffText()));
  }
}

void LayoutView::SetTrace(const std::string& net, bool record_history) {
  if (net == traced_net_) return;
  traced_net_ = net;
  RebuildScene();
  if (net.empty()) return;
  // Center on the net's geometry without changing the zoom.
  const RouteModel& model = view_.Route();
  bool found = false;
  QRectF bounds;
  auto extend = [&bounds, &found](int x, int y) {
    const QPointF at = ToScenePoint(x, y);
    if (!found) {
      bounds = QRectF(at, at);
      found = true;
    } else {
      bounds = bounds.united(QRectF(at, at));
    }
  };
  for (const RouteSegment& segment : model.Segments()) {
    if (segment.net != net) continue;
    for (const auto& point : segment.points) {
      extend(point.first, point.second);
    }
  }
  for (const RouteViaPoint& via : model.Vias()) {
    if (via.net != net) continue;
    extend(via.x, via.y);
  }
  for (const RouteUnwiredNet& unwired : model.UnwiredPins()) {
    if (unwired.net != net) continue;
    for (const auto& pin : unwired.pins) {
      extend(pin.first, pin.second);
    }
  }
  if (!found) return;
  if (record_history) BeginNavigation();
  view_widget_->centerOn(bounds.center());
  if (record_history) EndNavigation();
  UpdateMinimap();
}

void LayoutView::TraceNet(const std::string& net) {
  if (net == traced_net_) return;
  SetTrace(net, true);
  if (!net.empty()) {
    view_.Selection().SelectNet(net);
  }
}

std::vector<LayoutProbeEntry> LayoutView::ProbeAt(const QPointF& dbu) {
  probe_entries_.clear();
  const double scale = view_widget_->transform().m11();
  const double tol = scale > 0 ? 5.0 / scale : 100.0;
  const QPointF p(dbu.x(), dbu.y());
  // Most specific first: rulers, vias, wires, unwired pins,
  // instances, pins, GDS shapes, rows, core, die.
  for (std::size_t i = 0; i < rulers_.size(); ++i) {
    if (PointSegmentDistance(p, rulers_[i].a, rulers_[i].b) <= tol) {
      probe_entries_.push_back(
          {"ruler " + RulerText(i), "ruler", "", "",
           static_cast<int>(i)});
    }
  }
  const RouteModel& route = view_.Route();
  if (route.Loaded()) {
    const int die_height = route.DieArea()[3] - route.DieArea()[1];
    const double via_half =
        std::max<double>(1, die_height / 200.0) / 2 + tol;
    for (std::size_t i = 0; i < route.Vias().size(); ++i) {
      const RouteViaPoint& via = route.Vias()[i];
      if (std::abs(p.x() - via.x) <= via_half &&
          std::abs(p.y() - via.y) <= via_half) {
        probe_entries_.push_back(
            {"via " + via.net + " " + via.lower_layer + "-" +
                 via.upper_layer + " @ (" + std::to_string(via.x) +
                 ", " + std::to_string(via.y) + ")",
             "via", via.net, "", static_cast<int>(i)});
      }
    }
    for (std::size_t i = 0; i < route.Segments().size(); ++i) {
      const RouteSegment& segment = route.Segments()[i];
      bool hit = false;
      for (std::size_t k = 1; k < segment.points.size(); ++k) {
        const QPointF a(segment.points[k - 1].first,
                        segment.points[k - 1].second);
        const QPointF b(segment.points[k].first,
                        segment.points[k].second);
        if (PointSegmentDistance(p, a, b) <=
            segment.width / 2.0 + tol) {
          hit = true;
          break;
        }
      }
      if (hit) {
        probe_entries_.push_back({"wire " + segment.net + " " +
                                     segment.layer,
                                 "wire", segment.net, "",
                                 static_cast<int>(i)});
      }
    }
    // U6c: DRC/LVS markers probe like any other object, most
    // specific first (after wires, before unwired pins).
    const SignoffModel& signoff = view_.Signoff();
    if (signoff.Loaded()) {
      for (std::size_t i = 0; i < signoff.DrcViolationList().size();
           ++i) {
        const SignoffDrcViolation& violation =
            signoff.DrcViolationList()[i];
        if (p.x() >= violation.x1 && p.x() <= violation.x2 &&
            p.y() >= violation.y1 && p.y() <= violation.y2) {
          probe_entries_.push_back(
              {"drc " + violation.check + " " + violation.net + " " +
                   violation.detail,
               "drc-marker", violation.net, violation.check,
               static_cast<int>(i)});
        }
      }
      for (std::size_t i = 0; i < signoff.LvsMismatchList().size();
           ++i) {
        const SignoffLvsMismatch& mismatch =
            signoff.LvsMismatchList()[i];
        if (p.x() >= mismatch.x1 && p.x() <= mismatch.x2 &&
            p.y() >= mismatch.y1 && p.y() <= mismatch.y2) {
          probe_entries_.push_back(
              {"lvs " + mismatch.kind + " " + mismatch.net,
               "lvs-marker", mismatch.net, mismatch.kind,
               static_cast<int>(i)});
        }
      }
    }
    for (const RouteUnwiredNet& unwired : route.UnwiredPins()) {
      for (const auto& pin : unwired.pins) {
        if (std::hypot(p.x() - pin.first, p.y() - pin.second) <= tol) {
          probe_entries_.push_back(
              {"unwired pin " + unwired.net + " @ (" +
                   std::to_string(pin.first) + ", " +
                   std::to_string(pin.second) + ")",
               "unwired", unwired.net, "", -1});
          break;
        }
      }
    }
  }
  const PlacementModel& placement = view_.Placement();
  if (placement.Loaded()) {
    for (std::size_t i = 0; i < placement.Instances().size(); ++i) {
      const PlacementInstance& instance = placement.Instances()[i];
      if (p.x() >= instance.rect[0] && p.x() <= instance.rect[2] &&
          p.y() >= instance.rect[1] && p.y() <= instance.rect[3]) {
        probe_entries_.push_back({"instance " + instance.name + " (" +
                                     instance.master + ")",
                                 "instance", "", instance.name,
                                 static_cast<int>(i)});
      }
    }
  }
  const FloorplanModel& floorplan = view_.Floorplan();
  if (floorplan.Loaded()) {
    for (std::size_t i = 0; i < floorplan.Pins().size(); ++i) {
      const FloorplanPin& pin = floorplan.Pins()[i];
      if (!pin.placed) continue;
      if (p.x() >= pin.rect[0] && p.x() <= pin.rect[2] &&
          p.y() >= pin.rect[1] && p.y() <= pin.rect[3]) {
        probe_entries_.push_back({"pin " + pin.name + " " +
                                     pin.direction,
                                 "pin", "", pin.name,
                                 static_cast<int>(i)});
      }
    }
    for (std::size_t i = 0; i < floorplan.Rows().size(); ++i) {
      const FloorplanRect& row = floorplan.Rows()[i];
      if (p.x() >= row[0] && p.x() <= row[2] && p.y() >= row[1] &&
          p.y() <= row[3]) {
        probe_entries_.push_back(
            {"row " + std::to_string(row[0]) + "," +
                 std::to_string(row[1]) + "," + std::to_string(row[2]) +
                 "," + std::to_string(row[3]),
             "row", "", "", static_cast<int>(i)});
        break;  // One row is enough: rows tile the core.
      }
    }
  }
  const GdsModel& gds = view_.Gds();
  if (gds.Loaded()) {
    for (std::size_t i = 0; i < gds.Boundaries().size(); ++i) {
      const GdsBoundaryShape& shape = gds.Boundaries()[i];
      QPolygonF polygon;
      for (const auto& point : shape.points) {
        polygon << QPointF(point[0], point[1]);
      }
      if (polygon.containsPoint(p, Qt::OddEvenFill)) {
        probe_entries_.push_back(
            {"gds " + shape.structure + " " +
                 LayoutGdsRowName(shape.layer_name, shape.gds_layer) +
                 " boundary",
             "gds", "", shape.structure, static_cast<int>(i)});
      }
    }
    for (std::size_t i = 0; i < gds.Paths().size(); ++i) {
      const GdsPathShape& shape = gds.Paths()[i];
      bool hit = false;
      const double half = (shape.has_width ? shape.width : 1) / 2.0 + tol;
      for (std::size_t k = 1; k < shape.points.size(); ++k) {
        const QPointF a(shape.points[k - 1][0], shape.points[k - 1][1]);
        const QPointF b(shape.points[k][0], shape.points[k][1]);
        if (PointSegmentDistance(p, a, b) <= half) {
          hit = true;
          break;
        }
      }
      if (hit) {
        probe_entries_.push_back(
            {"gds " + shape.structure + " " +
                 LayoutGdsRowName(shape.layer_name, shape.gds_layer) +
                 " path",
             "gds", "", shape.structure, static_cast<int>(i)});
      }
    }
  }
  // Die and core last: the least specific.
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
  if (core != nullptr && p.x() >= (*core)[0] && p.x() <= (*core)[2] &&
      p.y() >= (*core)[1] && p.y() <= (*core)[3]) {
    probe_entries_.push_back(
        {"core " + std::to_string((*core)[0]) + "," +
             std::to_string((*core)[1]) + "," +
             std::to_string((*core)[2]) + "," +
             std::to_string((*core)[3]),
         "core", "", "", -1});
  }
  if (die != nullptr && p.x() >= (*die)[0] && p.x() <= (*die)[2] &&
      p.y() >= (*die)[1] && p.y() <= (*die)[3]) {
    probe_entries_.push_back(
        {"die " + std::to_string((*die)[0]) + "," +
             std::to_string((*die)[1]) + "," + std::to_string((*die)[2]) +
             "," + std::to_string((*die)[3]),
         "die", "", "", -1});
  }
  RefreshProbeList();
  return probe_entries_;
}

void LayoutView::RefreshProbeList() {
  if (probe_list_ == nullptr) return;
  const QSignalBlocker block(probe_list_);
  probe_list_->clear();
  if (probe_entries_.empty()) {
    probe_list_->addItem(
        "(probe: switch to the Probe tool and click the canvas.)");
    return;
  }
  for (const LayoutProbeEntry& entry : probe_entries_) {
    probe_list_->addItem(QString::fromStdString(entry.text));
  }
}

void LayoutView::GoBack() {
  if (!CanGoBack()) return;
  --history_pos_;
  RestoreState(history_[history_pos_]);
  UpdateNavButtons();
}

void LayoutView::GoForward() {
  if (!CanGoForward()) return;
  ++history_pos_;
  RestoreState(history_[history_pos_]);
  UpdateNavButtons();
}

bool LayoutView::CanGoBack() const { return history_pos_ > 0; }

bool LayoutView::CanGoForward() const {
  return history_pos_ >= 0 &&
         history_pos_ + 1 < static_cast<int>(history_.size());
}

void LayoutView::AddBookmark(const std::string& name) {
  Bookmark bookmark;
  bookmark.name = name;
  const ViewState state = CurrentState();
  bookmark.transform = state.transform;
  bookmark.center = state.center;
  for (const LayoutLayerRow& row : layers_.Rows()) {
    if (row.visible) bookmark.visible.push_back({row.group, row.name});
  }
  bookmark.source = source_;
  bookmark.depth = depth_;
  bookmark.descended = descended_structure_;
  for (Bookmark& existing : bookmarks_) {
    if (existing.name == name) {
      existing = bookmark;
      RefreshBookmarkCombo();
      return;
    }
  }
  bookmarks_.push_back(std::move(bookmark));
  RefreshBookmarkCombo();
}

bool LayoutView::ApplyBookmark(const std::string& name) {
  const Bookmark* found = nullptr;
  for (const Bookmark& bookmark : bookmarks_) {
    if (bookmark.name == name) {
      found = &bookmark;
      break;
    }
  }
  if (found == nullptr) return false;
  const Bookmark bookmark = *found;
  // Restore the palette state first: every row not in the
  // bookmark's visible set hides. The palette preset
  // becomes custom; the bookmark stores the visible set,
  // not the preset name.
  for (const LayoutLayerRow& row : layers_.Rows()) {
    bool visible = false;
    for (const auto& entry : bookmark.visible) {
      if (entry.first == row.group && entry.second == row.name) {
        visible = true;
        break;
      }
    }
    layers_.SetVisible(row.group, row.name, visible);
  }
  {
    const QSignalBlocker block(depth_spin_);
    depth_spin_->setValue(bookmark.depth);
  }
  depth_ = bookmark.depth;
  descended_structure_ = bookmark.descended;
  SetSource(bookmark.source);
  RebuildScene();
  BeginNavigation();
  RestoreState(ViewState{bookmark.transform, bookmark.center});
  EndNavigation();
  if (layers_changed_callback_ != nullptr) layers_changed_callback_();
  return true;
}

std::vector<std::string> LayoutView::BookmarkNames() const {
  std::vector<std::string> names;
  for (const Bookmark& bookmark : bookmarks_) {
    names.push_back(bookmark.name);
  }
  return names;
}

void LayoutView::RefreshBookmarkCombo() {
  if (bookmark_combo_ == nullptr) return;
  const QSignalBlocker block(bookmark_combo_);
  bookmark_combo_->clear();
  for (const Bookmark& bookmark : bookmarks_) {
    bookmark_combo_->addItem(QString::fromStdString(bookmark.name));
  }
  bookmark_combo_->setCurrentIndex(-1);
}

void LayoutView::SetDepth(int depth) {
  if (depth == depth_) return;
  depth_ = std::max(0, depth);
  // Keep the toolbar spinbox showing the applied depth: a
  // programmatic set (a test, a bookmark) must not leave it
  // showing the old value.
  if (depth_spin_ != nullptr) {
    const QSignalBlocker block(depth_spin_);
    depth_spin_->setValue(depth_);
  }
  RebuildScene();
}

void LayoutView::DescendInto(const std::string& structure) {
  if (structure == descended_structure_) return;
  descended_structure_ = structure;
  RebuildScene();
}

void LayoutView::Ascend() {
  if (descended_structure_.empty()) return;
  descended_structure_.clear();
  RebuildScene();
}

std::string LayoutView::TopStructureName() const {
  for (const GdsStructureInfo& info : view_.Gds().StructureInfos()) {
    if (info.top) return info.name;
  }
  return "";
}

bool LayoutView::GdsStructureShown(const std::string& structure) const {
  if (!descended_structure_.empty()) {
    return structure == descended_structure_;
  }
  if (depth_ == 0) {
    const std::string top = TopStructureName();
    if (top.empty()) return true;
    return structure == top;
  }
  return true;
}

void LayoutView::ZoomToBox(const QRectF& scene_box) {
  BeginNavigation();
  view_widget_->fitInView(scene_box, Qt::KeepAspectRatio);
  EndNavigation();
  UpdateMinimap();
}

// SetCursorCallback, SetLayersChangedCallback, and Minimap
// are defined inline in the header; only View is defined
// out of line here.
const QGraphicsView* LayoutView::View() const { return view_widget_; }

QRectF LayoutView::MinimapViewportRect() const {
  return minimap_viewport_ != nullptr ? minimap_viewport_->rect()
                                      : QRectF();
}

LayoutView::ViewState LayoutView::CurrentState() const {
  ViewState state;
  state.transform = view_widget_->transform();
  state.center = view_widget_->mapToScene(
      view_widget_->viewport()->rect().center());
  return state;
}

void LayoutView::RestoreState(const ViewState& state) {
  view_widget_->setTransform(state.transform);
  view_widget_->centerOn(state.center);
  UpdateMinimap();
}

void LayoutView::BeginNavigation() {
  if (history_.empty()) {
    history_.push_back(CurrentState());
    history_pos_ = 0;
  }
}

void LayoutView::EndNavigation() {
  history_.erase(history_.begin() + history_pos_ + 1, history_.end());
  history_.push_back(CurrentState());
  history_pos_ = static_cast<int>(history_.size()) - 1;
  UpdateNavButtons();
}

void LayoutView::UpdateNavButtons() {
  if (back_button_ != nullptr) back_button_->setEnabled(CanGoBack());
  if (forward_button_ != nullptr) {
    forward_button_->setEnabled(CanGoForward());
  }
}

void LayoutView::UpdateMinimap() {
  if (minimap_scene_ == nullptr || minimap_ == nullptr) return;
  minimap_scene_->clear();
  minimap_viewport_ = nullptr;
  const RouteModel& route = view_.Route();
  const FloorplanModel& floorplan = view_.Floorplan();
  const PlacementModel& placement = view_.Placement();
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
  if (die != nullptr) {
    auto* die_item = minimap_scene_->addRect(ToScene(*die));
    die_item->setPen(QPen(Qt::white, 0));
    die_item->setBrush(Qt::NoBrush);
  }
  if (core != nullptr) {
    auto* core_item = minimap_scene_->addRect(ToScene(*core));
    core_item->setPen(QPen(Qt::gray, 0));
    core_item->setBrush(Qt::NoBrush);
  }
  const QRectF visible = view_widget_->mapToScene(
                                 view_widget_->viewport()->rect())
                             .boundingRect();
  minimap_viewport_ = minimap_scene_->addRect(visible);
  minimap_viewport_->setPen(QPen(Qt::yellow, 0));
  minimap_viewport_->setBrush(Qt::NoBrush);
  minimap_scene_->setSceneRect(scene_->sceneRect());
  minimap_->fitInView(minimap_scene_->sceneRect(), Qt::KeepAspectRatio);
}

void LayoutView::ApplySharedSelection() {
  const Selection& selection = view_.Selection().Current();
  if (selection.revision == applied_selection_revision_) return;
  applied_selection_revision_ = selection.revision;
  switch (selection.kind) {
    case Selection::Kind::kNet:
      SetTrace(selection.net, false);
      break;
    case Selection::Kind::kInstance: {
      SetTrace("", false);
      const PlacementModel& placement = view_.Placement();
      for (const PlacementInstance& instance : placement.Instances()) {
        if (instance.name != selection.path) continue;
        view_widget_->centerOn(ToScene(instance.rect).center());
        UpdateMinimap();
        break;
      }
      break;
    }
    case Selection::Kind::kIssueRegion: {
      SetTrace("", false);
      const QRectF box(QPointF(selection.x1, -selection.y2),
                       QPointF(selection.x2, -selection.y1));
      view_widget_->centerOn(box.center());
      UpdateMinimap();
      break;
    }
    default:
      SetTrace("", false);
      break;
  }
}

bool LayoutView::ViewportToDbu(const QPointF& viewport_point,
                               QPointF* dbu) const {
  const QPointF scene = view_widget_->mapToScene(
      viewport_point.toPoint());
  if (!scene_->sceneRect().contains(scene)) return false;
  *dbu = QPointF(scene.x(), -scene.y());
  return true;
}

QGraphicsItem* LayoutView::ItemAtDbu(const QPointF& dbu) const {
  const QList<QGraphicsItem*> items =
      scene_->items(QPointF(dbu.x(), -dbu.y()));
  for (QGraphicsItem* item : items) {
    if (!item->data(kKindRole).toString().isEmpty()) return item;
  }
  return nullptr;
}

void LayoutView::PublishItemSelection(QGraphicsItem* item) {
  if (item == nullptr) return;
  const std::string kind =
      item->data(kKindRole).toString().toStdString();
  const std::string net =
      item->data(kNetRole).toString().toStdString();
  const std::string target =
      item->data(kTargetRole).toString().toStdString();
  const int index = item->data(kIndexRole).toInt();
  if (kind == "wire" || kind == "via") {
    view_.Selection().SelectNet(net);
    SetTrace(net, false);
  } else if (kind == "instance") {
    if (!view_.SelectHierarchyPath(target)) {
      view_.Selection().SelectInstance(target);
    }
    SetTrace("", false);
  } else if (kind == "pin") {
    view_.Selection().SelectPin("", target);
    SetTrace("", false);
  } else if (kind == "gds-boundary" || kind == "gds-path") {
    // A region selection in DBU coordinates: scene y is
    // negated DBU y, so y1 is the negated bottom.
    const QRectF bounds = item->mapRectToScene(item->boundingRect());
    view_.Selection().SelectRegion(
        "", static_cast<int>(std::lround(bounds.left())),
        static_cast<int>(std::lround(-bounds.bottom())),
        static_cast<int>(std::lround(bounds.right())),
        static_cast<int>(std::lround(-bounds.top())));
    SetTrace("", false);
  } else if (kind == "drc-marker" || kind == "antenna-marker") {
    // A click on a DRC marker publishes the violation's
    // region (from the model, so the selection is exact even
    // where the drawn rect is degenerate) and centers it:
    // the results-browser loop is click, zoom to marker.
    const std::vector<SignoffDrcViolation>& violations =
        view_.Signoff().DrcViolationList();
    if (index >= 0 &&
        index < static_cast<int>(violations.size())) {
      const SignoffDrcViolation& violation = violations[index];
      view_.Selection().SelectRegion("", violation.x1, violation.y1,
                                     violation.x2, violation.y2);
      view_widget_->centerOn(ToScenePoint(
          (violation.x1 + violation.x2) / 2,
          (violation.y1 + violation.y2) / 2));
      UpdateMinimap();
    }
    SetTrace("", false);
  } else if (kind == "lvs-marker") {
    const std::vector<SignoffLvsMismatch>& mismatches =
        view_.Signoff().LvsMismatchList();
    if (index >= 0 &&
        index < static_cast<int>(mismatches.size())) {
      const SignoffLvsMismatch& mismatch = mismatches[index];
      view_.Selection().SelectRegion("", mismatch.x1, mismatch.y1,
                                     mismatch.x2, mismatch.y2);
      view_widget_->centerOn(ToScenePoint(
          (mismatch.x1 + mismatch.x2) / 2,
          (mismatch.y1 + mismatch.y2) / 2));
      UpdateMinimap();
    }
    SetTrace("", false);
  } else if (kind == "ruler") {
    // A click on a ruler selects it: Delete removes it.
    selected_ruler_ = index;
  }
}

}  // namespace eos::ui
