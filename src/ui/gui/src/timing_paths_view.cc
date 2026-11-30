// gui: the Timing Paths subwindow (internal, Qt only).
#include "timing_paths_view.h"

#include <QBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTableWidgetItem>

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "eos/ui/gui.h"
#include "panel_text.h"

namespace eos::ui {

namespace {

// Parses a payload token as a double. The model validates
// numerics on load, so a failure here means a hand-built
// model: treat it as zero rather than crashing the view.
double ToDouble(const std::string& text) {
  if (text.empty()) return 0.0;
  char* end = nullptr;
  const double value = std::strtod(text.c_str(), &end);
  return end != nullptr && *end == '\0' ? value : 0.0;
}

std::string FormatSlack(double value) {
  char buffer[64];
  std::snprintf(buffer, sizeof(buffer), "%.3f", value);
  return buffer;
}

}  // namespace

DelayStripWidget::DelayStripWidget(QWidget* parent) : QWidget(parent) {
  setMinimumHeight(72);
}

void DelayStripWidget::SetPoints(
    const std::vector<TimingPathPoint>& points) {
  points_ = points;
  update();
}

void DelayStripWidget::paintEvent(QPaintEvent* /*event*/) {
  QPainter painter(this);
  painter.fillRect(rect(), palette().base());
  if (points_.size() < 2) {
    painter.setPen(palette().placeholderText().color());
    painter.drawText(rect(), Qt::AlignCenter,
                     "No per-point delays for this path");
    return;
  }
  // The strip spans the path's total arrival: each segment's
  // width is its incremental delay over that total. A
  // non-positive total (a hand-built model) falls back to
  // equal widths so the strip still draws.
  const double total = ToDouble(points_.back().arrival_ns);
  const int width = this->width();
  const int height = this->height();
  const int bar_top = 8;
  const int bar_height = 28;
  double x = 0.0;
  for (std::size_t i = 1; i < points_.size(); ++i) {
    double share = 0.0;
    if (total > 0.0) {
      share = ToDouble(points_[i].incr_ns) / total;
    } else {
      share = 1.0 / static_cast<double>(points_.size() - 1);
    }
    if (share < 0.0) share = 0.0;
    const double segment_width = share * static_cast<double>(width);
    const QRect segment(static_cast<int>(x), bar_top,
                        std::max(1, static_cast<int>(segment_width)),
                        bar_height);
    painter.fillRect(segment, i % 2 == 0
                                  ? QColor(120, 170, 220)
                                  : QColor(170, 205, 240));
    painter.setPen(Qt::black);
    painter.drawRect(segment);
    // The arriving pin's name under its segment, when it
    // fits; long names elide rather than overlapping.
    const QString label =
        QString::fromStdString(points_[i].pin);
    const QRect label_rect(segment.x(), bar_top + bar_height + 4,
                           segment.width(), 20);
    painter.setPen(palette().text().color());
    painter.drawText(label_rect, Qt::AlignLeft | Qt::AlignTop,
                     painter.fontMetrics().elidedText(
                         label, Qt::ElideRight, segment.width()));
    x += segment_width;
  }
  painter.setPen(palette().text().color());
  painter.drawText(QRect(0, bar_top + bar_height + 24, width, 20),
                   Qt::AlignRight | Qt::AlignTop,
                   QString("arrival %1 ns")
                       .arg(QString::fromStdString(
                           points_.back().arrival_ns)));
}

SlackGaugeWidget::SlackGaugeWidget(QWidget* parent) : QWidget(parent) {
  setMinimumHeight(48);
}

void SlackGaugeWidget::SetSlack(double slack_ns, double min_ns,
                                double max_ns, bool has_value) {
  slack_ns_ = slack_ns;
  min_ns_ = min_ns;
  max_ns_ = max_ns;
  has_value_ = has_value;
  update();
}

std::string SlackGaugeWidget::Text() const {
  if (!has_value_) return "";
  return "slack " + FormatSlack(slack_ns_) + " ns (worst " +
         FormatSlack(min_ns_) + ", best " + FormatSlack(max_ns_) + ")";
}

void SlackGaugeWidget::paintEvent(QPaintEvent* /*event*/) {
  QPainter painter(this);
  painter.fillRect(rect(), palette().base());
  if (!has_value_) {
    painter.setPen(palette().placeholderText().color());
    painter.drawText(rect(), Qt::AlignCenter, "No path selected");
    return;
  }
  double low = min_ns_;
  double high = max_ns_;
  if (low == high) {
    low -= 1.0;
    high += 1.0;
  }
  const int width = this->width();
  const int bar_top = 10;
  const int bar_height = 16;
  const auto to_x = [&](double value) {
    return static_cast<int>((value - low) / (high - low) *
                            static_cast<double>(width));
  };
  painter.fillRect(0, bar_top, width, bar_height, QColor(220, 220, 220));
  // The zero tick, when zero is in range: negative slack
  // left of it, positive right.
  if (low <= 0.0 && 0.0 <= high) {
    const int zero_x = to_x(0.0);
    painter.setPen(Qt::black);
    painter.drawLine(zero_x, bar_top, zero_x, bar_top + bar_height);
  }
  const int marker_x = to_x(slack_ns_);
  painter.setPen(QPen(slack_ns_ < 0.0 ? Qt::red : Qt::darkGreen, 3));
  painter.drawLine(marker_x, bar_top - 4, marker_x,
                   bar_top + bar_height + 4);
  painter.setPen(palette().text().color());
  painter.drawText(QRect(0, bar_top + bar_height + 4, width, 20),
                   Qt::AlignLeft | Qt::AlignTop,
                   QString::fromStdString(Text()));
}

TimingPathsView::TimingPathsView(SessionView& view, QWidget* parent)
    : QWidget(parent), view_(view) {
  auto* layout = new QVBoxLayout(this);
  state_label_ = new QLabel(this);
  state_label_->setObjectName("timing_paths_state");
  state_label_->setWordWrap(true);
  layout->addWidget(state_label_);
  table_ = new QTableWidget(this);
  table_->setObjectName("timing_paths_table");
  table_->setColumnCount(8);
  table_->setHorizontalHeaderLabels(
      {"Scene", "Check", "Endpoint", "Startpoint", "Slack (ns)",
       "Arrival (ns)", "Required (ns)", "Waived"});
  table_->setEditTriggers(QTableWidget::NoEditTriggers);
  table_->setSelectionBehavior(QTableWidget::SelectRows);
  table_->setSelectionMode(QTableWidget::SingleSelection);
  table_->horizontalHeader()->setStretchLastSection(true);
  layout->addWidget(table_, 1);
  connect(table_, &QTableWidget::itemSelectionChanged, [this]() {
    if (refreshing_) return;
    const QList<QTableWidgetSelectionRange> ranges =
        table_->selectedRanges();
    selected_row_ =
        ranges.isEmpty() ? -1 : ranges.front().topRow();
    RefreshDetail();
  });
  strip_ = new DelayStripWidget(this);
  strip_->setObjectName("timing_paths_strip");
  layout->addWidget(strip_);
  gauge_ = new SlackGaugeWidget(this);
  gauge_->setObjectName("timing_paths_gauge");
  layout->addWidget(gauge_);
  auto* buttons = new QWidget(this);
  auto* buttons_layout = new QHBoxLayout(buttons);
  buttons_layout->setContentsMargins(0, 0, 0, 0);
  locate_endpoint_ = new QPushButton("Locate endpoint", buttons);
  locate_endpoint_->setObjectName("timing_paths_locate_endpoint");
  locate_startpoint_ = new QPushButton("Locate startpoint", buttons);
  locate_startpoint_->setObjectName("timing_paths_locate_startpoint");
  buttons_layout->addWidget(locate_endpoint_);
  buttons_layout->addWidget(locate_startpoint_);
  buttons_layout->addStretch(1);
  layout->addWidget(buttons);
  connect(locate_endpoint_, &QPushButton::clicked,
          [this]() { LocateEndpoint(); });
  connect(locate_startpoint_, &QPushButton::clicked,
          [this]() { LocateStartpoint(); });
  // The Extraction and ECO sections stay in this tab
  // transitionally until U8/U10 move them: the same text the
  // transitional host rendered.
  extract_eco_ = new QPlainTextEdit(this);
  extract_eco_->setObjectName("timing_paths_extract_eco");
  extract_eco_->setReadOnly(true);
  layout->addWidget(extract_eco_, 1);
}

std::vector<const TimingPath*> TimingPathsView::WorstPaths() const {
  std::vector<const TimingPath*> paths;
  for (const TimingPath& path : view_.Timing().Paths()) {
    paths.push_back(&path);
  }
  std::stable_sort(paths.begin(), paths.end(),
                   [](const TimingPath* a, const TimingPath* b) {
                     return ToDouble(a->slack) < ToDouble(b->slack);
                   });
  if (paths.size() > 5) paths.resize(5);
  return paths;
}

void TimingPathsView::Refresh() {
  refreshing_ = true;
  const TimingModel& timing = view_.Timing();
  if (!timing.Loaded()) {
    state_label_->setText(
        "No timing results: run eos::run_timing.");
  } else if (!timing.CaptureEnabled()) {
    state_label_->setText(
        "Per-point delays need bottleneck capture: run "
        "eos::set_bottleneck_capture on, then eos::run_timing.");
  } else {
    state_label_->setText("");
  }
  // Keep the selection on the same path across rebuilds
  // (same scene, check, endpoint), else fall back to the
  // worst row.
  std::string selected_key;
  const std::vector<const TimingPath*> before = WorstPaths();
  if (selected_row_ >= 0 &&
      selected_row_ < static_cast<int>(before.size())) {
    const TimingPath* path = before[selected_row_];
    selected_key =
        path->scene + "|" + path->check + "|" + path->endpoint;
  }
  RebuildTable();
  const std::vector<const TimingPath*> paths = WorstPaths();
  selected_row_ = -1;
  for (std::size_t i = 0; i < paths.size(); ++i) {
    const TimingPath* path = paths[i];
    if (path->scene + "|" + path->check + "|" + path->endpoint ==
        selected_key) {
      selected_row_ = static_cast<int>(i);
      break;
    }
  }
  if (selected_row_ < 0 && !paths.empty()) selected_row_ = 0;
  if (selected_row_ >= 0) {
    table_->selectRow(selected_row_);
  } else {
    table_->clearSelection();
  }
  extract_eco_->setPlainText(QString::fromStdString(
      RenderExtractText(view_.Extract()) +
      RenderEcoText(view_.Eco())));
  refreshing_ = false;
  RefreshDetail();
}

void TimingPathsView::RebuildTable() {
  const std::vector<const TimingPath*> paths = WorstPaths();
  table_->setRowCount(static_cast<int>(paths.size()));
  int row = 0;
  for (const TimingPath* path : paths) {
    const auto set = [&](int column, const std::string& text) {
      table_->setItem(row, column,
                      new QTableWidgetItem(QString::fromStdString(text)));
    };
    set(0, path->scene);
    set(1, path->check);
    set(2, path->endpoint);
    set(3, path->startpoint);
    set(4, path->slack);
    set(5, path->arrival);
    set(6, path->required);
    set(7, path->waived);
    ++row;
  }
}

void TimingPathsView::RefreshDetail() {
  const std::vector<const TimingPath*> paths = WorstPaths();
  const TimingPath* selected = nullptr;
  if (selected_row_ >= 0 &&
      selected_row_ < static_cast<int>(paths.size())) {
    selected = paths[selected_row_];
  }
  if (selected == nullptr) {
    strip_->SetPoints({});
    gauge_->SetSlack(0.0, 0.0, 0.0, false);
  } else {
    strip_->SetPoints(selected->points);
    double low = 0.0;
    double high = 0.0;
    bool first = true;
    for (const TimingPath* path : paths) {
      const double slack = ToDouble(path->slack);
      if (first || slack < low) low = slack;
      if (first || slack > high) high = slack;
      first = false;
    }
    gauge_->SetSlack(ToDouble(selected->slack), low, high, true);
  }
  RefreshButtons();
}

void TimingPathsView::RefreshButtons() {
  locate_endpoint_->setEnabled(LocateEndpointEnabled());
  locate_startpoint_->setEnabled(LocateStartpointEnabled());
}

bool TimingPathsView::SplitPin(const std::string& pin,
                               std::string* instance,
                               std::string* pin_name) {
  const std::size_t slash = pin.rfind('/');
  if (slash == std::string::npos || slash == 0 ||
      slash + 1 >= pin.size()) {
    return false;
  }
  *instance = pin.substr(0, slash);
  *pin_name = pin.substr(slash + 1);
  return true;
}

bool TimingPathsView::CanLocate(const std::string& pin) const {
  std::string instance;
  std::string pin_name;
  if (!SplitPin(pin, &instance, &pin_name)) return false;
  return view_.Hierarchy().Find(instance) != nullptr;
}

void TimingPathsView::Locate(const std::string& pin) {
  std::string instance;
  std::string pin_name;
  if (!SplitPin(pin, &instance, &pin_name)) return;
  if (!view_.LocatePin(instance, pin_name)) return;
  if (action_callback_ != nullptr) action_callback_();
}

bool TimingPathsView::LocateEndpointEnabled() const {
  const std::vector<const TimingPath*> paths = WorstPaths();
  if (selected_row_ < 0 ||
      selected_row_ >= static_cast<int>(paths.size())) {
    return false;
  }
  return CanLocate(paths[selected_row_]->endpoint);
}

bool TimingPathsView::LocateStartpointEnabled() const {
  const std::vector<const TimingPath*> paths = WorstPaths();
  if (selected_row_ < 0 ||
      selected_row_ >= static_cast<int>(paths.size())) {
    return false;
  }
  return CanLocate(paths[selected_row_]->startpoint);
}

void TimingPathsView::LocateEndpoint() {
  const std::vector<const TimingPath*> paths = WorstPaths();
  if (selected_row_ < 0 ||
      selected_row_ >= static_cast<int>(paths.size())) {
    return;
  }
  Locate(paths[selected_row_]->endpoint);
}

void TimingPathsView::LocateStartpoint() {
  const std::vector<const TimingPath*> paths = WorstPaths();
  if (selected_row_ < 0 ||
      selected_row_ >= static_cast<int>(paths.size())) {
    return;
  }
  Locate(paths[selected_row_]->startpoint);
}

int TimingPathsView::PathRowCount() const {
  return table_->rowCount();
}

void TimingPathsView::SelectRow(int row) {
  if (row < 0 || row >= table_->rowCount()) return;
  table_->selectRow(row);
  selected_row_ = row;
  RefreshDetail();
}

int TimingPathsView::SelectedStripSegments() const {
  return strip_->SegmentCount();
}

std::string TimingPathsView::StateText() const {
  return state_label_->text().toStdString();
}

std::string TimingPathsView::GaugeText() const {
  return gauge_->Text();
}

std::string TimingPathsView::ExtractEcoText() const {
  return extract_eco_->toPlainText().toStdString();
}

}  // namespace eos::ui
