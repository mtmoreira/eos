// gui: the Analysis window (Qt only).
//
// See analysis_window.h. The Summary tab renders the
// AnalysisModel's checklist, KPI snapshot, readiness rows,
// and WNS history; the Signoff tab renders one card per
// domain. The card renderings are the retired right
// column's Signoff tab's, moved in U10 (the tab retired;
// the verdict lines keep their formats so the two never
// disagreed while both existed, and the tests re-pin to
// the cards). The Timing Closure tab (U11) renders the
// Timing, ClockNetwork, and Cts models for the scene the
// switcher selects: the KPI row, the worst-endpoint slack
// histogram over the timing payload's per-endpoint slacks,
// the per-clock table (with the CTS record's slacks and
// the clock network's per-sink insertion latency, "-"
// until an engine reports one), the clock-sink table, the
// path-group table, the coverage and constraint-audit
// section, the near-critical paths, and the corner x mode
// matrix.
#include "analysis_window.h"

#include <QAbstractItemView>
#include <QCloseEvent>
#include <QComboBox>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPolygonF>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

#include "eos/ui/clock_network.h"
#include "eos/ui/cts.h"
#include "eos/ui/finish.h"
#include "eos/ui/gds.h"
#include "eos/ui/gui.h"
#include "eos/ui/signoff.h"
#include "eos/ui/timing.h"

namespace eos::ui {

namespace {

const int kSummaryTab = 0;
const int kTimingTab = 1;
const int kSignoffTab = 2;

std::string IssueKindText(const std::string& kind) {
  if (kind == "extraction_artifact") return "extraction artifact";
  if (kind == "resolved_artifact") {
    return "resolved as an extraction artifact";
  }
  return kind;
}

// The DRC card: the stale banner, the verdict line with its
// counts and source, the family rows, and the located
// violations (in-tree DRC only). The retired Signoff tab's
// DRC block, verbatim.
std::string RenderDrcCard(const SignoffModel& signoff) {
  if (!signoff.Loaded()) {
    return "(no signoff verdicts yet: run eos::signoff_summary first)";
  }
  std::string out;
  if (signoff.Stale()) {
    out += "STALE: the design changed since these verdicts were "
           "recorded. Re-run the checks and refresh.\n";
  }
  out += "DRC: ";
  out += signoff.DrcPass() ? "PASS" : "FAIL";
  out += ", " + std::to_string(signoff.DrcViolations()) +
         " violations in " + std::to_string(signoff.DrcCategories()) +
         " categories (";
  out += signoff.DrcSource() == "intree" ? "live-database"
                                         : signoff.PvReport();
  out += ")\n";
  for (const SignoffDrcFamily& family : signoff.DrcFamilies()) {
    out += "  " + family.family + ": " +
           std::to_string(family.categories) + " categories, " +
           std::to_string(family.violations) + " violations\n";
  }
  for (const SignoffDrcViolation& violation :
       signoff.DrcViolationList()) {
    out += "  " + violation.check + " " + violation.layer + " " +
           violation.net + " " + violation.detail + " bbox " +
           std::to_string(violation.x1) + "," +
           std::to_string(violation.y1) + "," +
           std::to_string(violation.x2) + "," +
           std::to_string(violation.y2) + "\n";
  }
  // The record's fingerprint closed the retired tab's
  // text; it closes the lead card here.
  out += "Fingerprint: " + signoff.Fingerprint() + "\n";
  return out;
}

// The LVS card: the in-tree connectivity block or the
// report block (paths, discrepancies, residual), exactly as
// the retired Signoff tab rendered them.
//
// The Timing Closure helpers (U11) follow the cards.

// Formats a slack the way the registry payloads do, so the
// tab shows exactly the number the query reported.
std::string FormatSlack(double value) {
  std::ostringstream out;
  out << std::setprecision(10) << value;
  return out.str();
}

bool ParseSlack(const std::string& text, double* value) {
  if (text.empty()) return false;
  char* end = nullptr;
  *value = std::strtod(text.c_str(), &end);
  return end != nullptr && *end == '\0';
}

const TimingScene* FindScene(const TimingModel& timing,
                             const std::string& name) {
  for (const TimingScene& scene : timing.Scenes()) {
    if (scene.scene == name) return &scene;
  }
  return nullptr;
}

const TimingQor* FindQor(const TimingModel& timing,
                         const std::string& name) {
  for (const TimingQor& qor : timing.QorScenes()) {
    if (qor.scene == name) return &qor;
  }
  return nullptr;
}

const TimingEndpointSummary* FindEndpointSummary(
    const TimingModel& timing, const std::string& name) {
  for (const TimingEndpointSummary& summary :
       timing.EndpointSummaries()) {
    if (summary.scene == name) return &summary;
  }
  return nullptr;
}

// Buckets the shown endpoint slacks into ten equal-width
// buckets over their own range (one bucket when the range
// is degenerate). The counts always sum to the value count:
// the acceptance the histogram is judged by.
std::vector<int> SlackBuckets(const std::vector<double>& values) {
  if (values.empty()) return {};
  double low = values.front();
  double high = values.front();
  for (double value : values) {
    low = std::min(low, value);
    high = std::max(high, value);
  }
  if (high - low < 1e-12) {
    return {static_cast<int>(values.size())};
  }
  std::vector<int> buckets(10, 0);
  for (double value : values) {
    int index = static_cast<int>((value - low) / (high - low) * 10.0);
    if (index < 0) index = 0;
    if (index > 9) index = 9;
    buckets[static_cast<std::size_t>(index)] += 1;
  }
  return buckets;
}

// The CTS slack cell for one clock in one scene: the
// recorded run's post-CTS worst slack for the scene, the
// payload's unavailable statement rendered as "unavailable"
// when the run's STA leg could not analyze, and "-" when
// the session holds no CTS run for the net. With no scene
// selected (no timing run yet), every recorded scene's
// slack is named, so the cell never hides a measurement.
std::string CtsSlackText(const CtsModel& cts, const std::string& clock,
                         const std::string& scene) {
  const CtsNet* net = nullptr;
  for (const CtsNet& candidate : cts.Nets()) {
    if (candidate.name == clock) net = &candidate;
  }
  if (net == nullptr) return "-";
  if (!scene.empty()) {
    for (const CtsSlack& slack : net->slacks) {
      if (slack.scene == scene) return FormatSlack(slack.worst_slack_ns);
    }
    return net->sta_note.empty() ? "-" : "unavailable";
  }
  if (!net->slacks.empty()) {
    std::string out;
    for (const CtsSlack& slack : net->slacks) {
      if (!out.empty()) out += "; ";
      out += slack.scene + ": " + FormatSlack(slack.worst_slack_ns);
    }
    return out;
  }
  return net->sta_note.empty() ? "-" : "unavailable";
}

// The insertion-latency cell for one clock: the distinct
// latency tokens its sink-carrying nodes carry, in walk
// order ("-" until an engine reports a per-sink insertion
// delay, and "-" when the clock's tree has no sink nodes
// at this stage).
std::string ClockLatencyText(const ClockNetworkClock& clock) {
  std::vector<std::string> tokens;
  for (const ClockNetworkNode& node : clock.nodes) {
    if (node.kind != "sink" && node.kind != "leaf" &&
        node.kind != "divider") {
      continue;
    }
    if (std::find(tokens.begin(), tokens.end(), node.latency) ==
        tokens.end()) {
      tokens.push_back(node.latency);
    }
  }
  std::string out;
  for (const std::string& token : tokens) {
    if (!out.empty()) out += ", ";
    out += token;
  }
  return out.empty() ? "-" : out;
}

QTableWidget* MakeTable(QWidget* parent,
                        std::initializer_list<const char*> headers) {
  auto* table = new QTableWidget(parent);
  table->setColumnCount(static_cast<int>(headers.size()));
  QStringList labels;
  for (const char* header : headers) labels << header;
  table->setHorizontalHeaderLabels(labels);
  table->horizontalHeader()->setStretchLastSection(true);
  table->verticalHeader()->hide();
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->setSelectionBehavior(QAbstractItemView::SelectRows);
  return table;
}

template <std::size_t N>
void FillTable(QTableWidget* table,
               const std::vector<std::array<std::string, N>>& rows) {
  table->setRowCount(static_cast<int>(rows.size()));
  for (std::size_t i = 0; i < rows.size(); ++i) {
    for (std::size_t j = 0; j < N; ++j) {
      table->setItem(static_cast<int>(i), static_cast<int>(j),
                     new QTableWidgetItem(
                         QString::fromStdString(rows[i][j])));
    }
  }
}
std::string RenderLvsCard(const SignoffModel& signoff) {
  if (!signoff.Loaded()) {
    return "(no signoff verdicts yet: run eos::signoff_summary first)";
  }
  std::string out;
  if (signoff.LvsSource() == "intree") {
    out += "LVS (connectivity, in-tree): ";
    out += signoff.LvsPass() ? "PASS" : "FAIL";
    out += ", " + std::to_string(signoff.LvsMismatches()) +
           " mismatches, " +
           std::to_string(signoff.LvsNetsCompared()) +
           " nets compared, " +
           std::to_string(signoff.LvsPinsCompared()) +
           " pins compared (live-database)\n";
    for (const char* kind : {"open", "short", "floating"}) {
      out += "  " + std::string(kind) + ": " +
             std::to_string(signoff.LvsKindCount(kind)) +
             " mismatches\n";
    }
    for (const SignoffLvsMismatch& mismatch :
         signoff.LvsMismatchList()) {
      out += "  " + mismatch.kind + " net=" + mismatch.net;
      if (mismatch.kind == "open") {
        out += " pin=" + mismatch.pin;
      } else if (mismatch.kind == "short") {
        out += " other_net=" + mismatch.other_net +
               " layer=" + mismatch.layer;
      } else {
        out += " layer=" + mismatch.layer;
      }
      out += " bbox " + std::to_string(mismatch.x1) + "," +
             std::to_string(mismatch.y1) + "," +
             std::to_string(mismatch.x2) + "," +
             std::to_string(mismatch.y2) + "\n";
    }
  } else {
    out += "LVS: ";
    out += signoff.LvsPass() ? "PASS" : "NOT CLEAN";
    out += " (" + signoff.PvReport() + ", " + signoff.LvsReport() + ")\n";
    for (const SignoffLvsPath& path : signoff.LvsPaths()) {
      out += "  " + path.path + ": " +
             std::to_string(path.classes_equivalent) + " of " +
             std::to_string(path.classes_compared) +
             " classes equivalent";
      if (path.has_fingers) {
        out += ", " + std::to_string(path.fingers_extracted) +
               " fingers vs " + std::to_string(path.fingers_reference);
      }
      out += path.pass ? ": PASS\n" : ": NOT CLEAN\n";
    }
    for (const SignoffLvsIssue& issue : signoff.LvsIssues()) {
      out += "  " + issue.issue + " (" + issue.path + "): " +
             IssueKindText(issue.kind);
      if (issue.cell != "none") out += ", " + issue.cell;
      out += "\n";
    }
    if (signoff.HasResidual()) {
      const SignoffLvsResidual& residual = signoff.Residual();
      out += "  Residual (magic): " + residual.cell + ", " +
             std::to_string(residual.transistors) + " transistors in " +
             std::to_string(residual.instances) + " instances, cause " +
             residual.cause + "\n";
    }
  }
  return out;
}

// The Antenna card: the verdict line with its counts.
std::string RenderAntennaCard(const SignoffModel& signoff) {
  if (!signoff.Loaded()) {
    return "(no signoff verdicts yet: run eos::signoff_summary first)";
  }
  std::string out = "Antenna: ";
  out += signoff.AntennaPass() ? "PASS" : "FAIL";
  out += ", " + std::to_string(signoff.AntennaNetViolations()) +
         " net violations, " +
         std::to_string(signoff.AntennaPinViolations()) +
         " pin violations (" + signoff.PvReport() + ")\n";
  return out;
}

// The Finish card: the recorded finish run, or its
// not-run-yet line (the retired Signoff tab's Finish
// section, split into its two records' own cards).
std::string RenderFinishCard(const FinishModel& finish) {
  if (!finish.Loaded()) {
    return "(no finish run yet: run eos::finish first)";
  }
  return "fillers " + std::to_string(finish.Fillers()) +
         ", grid shapes " + std::to_string(finish.GridShapes()) +
         ", metal fills " + std::to_string(finish.MetalFills()) +
         ", pdn " + (finish.Pdn() ? "true" : "false");
}

// The GDS card: the recorded export, or its not-run-yet
// line.
std::string RenderGdsCard(const GdsModel& gds) {
  if (!gds.Loaded()) {
    return "(no GDS exported yet: run eos::write_gds first)";
  }
  return "GDS: " + gds.Path() + " (" + std::to_string(gds.Size()) +
         " bytes), " + std::to_string(gds.Structures()) +
         " structures, " + std::to_string(gds.Instances()) +
         " instances, library " + gds.Library();
}

QPlainTextEdit* AddCard(QVBoxLayout* layout, const char* title,
                        QWidget* parent) {
  auto* box = new QGroupBox(title, parent);
  auto* box_layout = new QVBoxLayout(box);
  auto* edit = new QPlainTextEdit(box);
  edit->setReadOnly(true);
  box_layout->addWidget(edit);
  layout->addWidget(box, 1);
  return edit;
}

}  // namespace

// The WNS sparkline: the session's WNS trajectory as one
// polyline, scaled to the recorded range with a dashed zero
// line when the range spans it. An empty history names
// itself instead of drawing a blank plot (design section
// 7: an empty state must read as "not built yet", here "not
// run yet", never as a flat line at zero).
class WnsSparkline : public QWidget {
 public:
  explicit WnsSparkline(QWidget* parent = nullptr) : QWidget(parent) {
    setMinimumHeight(56);
  }

  void SetPoints(const std::vector<double>& points) {
    points_ = points;
    update();
  }

 protected:
  void paintEvent(QPaintEvent* event) override {
    QWidget::paintEvent(event);
    QPainter painter(this);
    if (points_.empty()) {
      painter.drawText(rect(), Qt::AlignCenter,
                       "no timing runs yet this session");
      return;
    }
    double low = points_.front();
    double high = points_.front();
    for (double point : points_) {
      low = std::min(low, point);
      high = std::max(high, point);
    }
    if (high - low < 1e-12) {
      // A flat trajectory still draws: pad the range so the
      // line sits mid-plot instead of on an edge.
      high += 0.5;
      low -= 0.5;
    }
    const QRectF plot = rect().adjusted(6, 6, -6, -6);
    const auto x_at = [&plot, this](std::size_t index) {
      if (points_.size() == 1) return plot.center().x();
      return plot.left() +
             plot.width() * static_cast<double>(index) /
                 static_cast<double>(points_.size() - 1);
    };
    const auto y_at = [&plot, low, high](double value) {
      return plot.bottom() -
             plot.height() * (value - low) / (high - low);
    };
    if (low < 0.0 && high > 0.0) {
      QPen zero_pen(Qt::DashLine);
      zero_pen.setColor(painter.pen().color());
      painter.setPen(zero_pen);
      painter.drawLine(QPointF(plot.left(), y_at(0.0)),
                       QPointF(plot.right(), y_at(0.0)));
    }
    painter.setPen(QPen(painter.pen().color(), 1.5));
    if (points_.size() == 1) {
      painter.setBrush(painter.pen().color());
      painter.drawEllipse(QPointF(x_at(0), y_at(points_.front())), 2.5,
                          2.5);
      return;
    }
    QPolygonF line;
    for (std::size_t i = 0; i < points_.size(); ++i) {
      line << QPointF(x_at(i), y_at(points_[i]));
    }
    painter.drawPolyline(line);
  }

 private:
  std::vector<double> points_;
};

// The worst-endpoint slack histogram (U11): one bar per
// bucket of the selected scene's shown endpoint slacks,
// scaled to the fullest bucket, with the bucket counts
// under the bars. The label above it (a QLabel in the tab)
// names the shown count, the total, and the cap, so the
// plot never reads as more than the payload carried. An
// empty bucket set names itself instead of drawing a blank
// plot.
class SlackHistogram : public QWidget {
 public:
  explicit SlackHistogram(QWidget* parent = nullptr) : QWidget(parent) {
    setMinimumHeight(96);
  }

  void SetBuckets(const std::vector<int>& buckets) {
    buckets_ = buckets;
    update();
  }

 protected:
  void paintEvent(QPaintEvent* event) override {
    QWidget::paintEvent(event);
    QPainter painter(this);
    if (buckets_.empty()) {
      painter.drawText(rect(), Qt::AlignCenter,
                       "no endpoint slacks for this scene");
      return;
    }
    int fullest = 0;
    for (int count : buckets_) fullest = std::max(fullest, count);
    const QRectF plot = rect().adjusted(6, 6, -6, -20);
    const double width =
        plot.width() / static_cast<double>(buckets_.size());
    for (std::size_t i = 0; i < buckets_.size(); ++i) {
      const double x = plot.left() + width * static_cast<double>(i);
      if (buckets_[i] > 0 && fullest > 0) {
        const double height =
            plot.height() * static_cast<double>(buckets_[i]) /
            static_cast<double>(fullest);
        painter.fillRect(
            QRectF(x + 1, plot.bottom() - height, width - 2, height),
            painter.pen().color());
      }
      painter.drawText(
          QRectF(x, plot.bottom() + 2, width, 14), Qt::AlignCenter,
          QString::number(buckets_[i]));
    }
  }

 private:
  std::vector<int> buckets_;
};

AnalysisWindow::AnalysisWindow(SessionView& view, QWidget* parent)
    : QMainWindow(parent), view_(view) {
  setWindowTitle("EOS Analysis");
  tabs_ = new QTabWidget(this);

  auto* summary = new QWidget(tabs_);
  auto* summary_layout = new QVBoxLayout(summary);
  checklist_ = new QTableWidget(summary);
  checklist_->setColumnCount(1);
  checklist_->setHorizontalHeaderLabels({"Step"});
  checklist_->horizontalHeader()->setStretchLastSection(true);
  checklist_->verticalHeader()->hide();
  checklist_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  checklist_->setSelectionBehavior(QAbstractItemView::SelectRows);
  connect(checklist_, &QTableWidget::cellClicked,
          [this](int row, int) { ActivateChecklistRow(row); });
  summary_layout->addWidget(new QLabel("Flow checklist", summary));
  summary_layout->addWidget(checklist_, 1);
  summary_layout->addWidget(new QLabel("Headline KPIs", summary));
  kpis_ = new QPlainTextEdit(summary);
  kpis_->setReadOnly(true);
  summary_layout->addWidget(kpis_, 1);
  summary_layout->addWidget(new QLabel("Readiness", summary));
  readiness_ = new QTableWidget(summary);
  readiness_->setColumnCount(3);
  readiness_->setHorizontalHeaderLabels({"Domain", "State", "Detail"});
  readiness_->horizontalHeader()->setStretchLastSection(true);
  readiness_->verticalHeader()->hide();
  readiness_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  summary_layout->addWidget(readiness_, 1);
  summary_layout->addWidget(
      new QLabel("WNS trajectory (this session)", summary));
  sparkline_ = new WnsSparkline(summary);
  summary_layout->addWidget(sparkline_);
  tabs_->addTab(summary, "Summary");

  // Timing Closure (U11): the scene switcher drives every
  // widget on the tab. The page scrolls: the tab carries
  // seven sections, more than a short window shows at once.
  auto* timing_page = new QWidget(tabs_);
  auto* timing_layout = new QVBoxLayout(timing_page);
  timing_layout->addWidget(new QLabel("Scene (corner x mode)",
                                      timing_page));
  scene_switcher_ = new QComboBox(timing_page);
  connect(scene_switcher_,
          QOverload<int>::of(&QComboBox::currentIndexChanged),
          [this](int index) { SelectTimingScene(index); });
  timing_layout->addWidget(scene_switcher_);
  timing_layout->addWidget(
      new QLabel("Key performance indicators", timing_page));
  timing_kpis_ = new QPlainTextEdit(timing_page);
  timing_kpis_->setReadOnly(true);
  timing_kpis_->setMaximumHeight(110);
  timing_layout->addWidget(timing_kpis_);
  histogram_label_ = new QLabel(timing_page);
  timing_layout->addWidget(histogram_label_);
  histogram_ = new SlackHistogram(timing_page);
  timing_layout->addWidget(histogram_);
  timing_layout->addWidget(new QLabel("Clocks", timing_page));
  clocks_stage_ = new QLabel(timing_page);
  clocks_stage_->setWordWrap(true);
  timing_layout->addWidget(clocks_stage_);
  clocks_ = MakeTable(timing_page, {"Clock", "Period", "Sinks", "Skew",
                                    "CTS slack", "Insertion latency"});
  timing_layout->addWidget(clocks_, 1);
  timing_layout->addWidget(new QLabel("Clock sinks", timing_page));
  sinks_ = MakeTable(timing_page, {"Clock", "Sink", "Pin", "Latency"});
  timing_layout->addWidget(sinks_, 1);
  timing_layout->addWidget(new QLabel("Path groups", timing_page));
  groups_ = MakeTable(timing_page,
                      {"Group", "Check", "WNS", "TNS", "Violating"});
  timing_layout->addWidget(groups_, 1);
  timing_layout->addWidget(
      new QLabel("Coverage and constraint audit", timing_page));
  coverage_ = new QPlainTextEdit(timing_page);
  coverage_->setReadOnly(true);
  timing_layout->addWidget(coverage_, 1);
  timing_layout->addWidget(
      new QLabel("Near-critical paths (double-click a row to locate "
                 "its endpoint)",
                 timing_page));
  paths_ = MakeTable(timing_page, {"Check", "Endpoint", "Startpoint",
                                   "Slack", "Arrival", "Required"});
  connect(paths_, &QTableWidget::cellDoubleClicked,
          [this](int row, int) { ActivatePathRow(row); });
  timing_layout->addWidget(paths_, 1);
  timing_layout->addWidget(
      new QLabel("Corner x mode matrix", timing_page));
  matrix_ = MakeTable(timing_page, {"Scene", "Mode", "Corner",
                                    "Parasitics", "WNS", "Hold WNS"});
  timing_layout->addWidget(matrix_, 1);
  auto* timing_scroll = new QScrollArea(tabs_);
  timing_scroll->setWidgetResizable(true);
  timing_scroll->setWidget(timing_page);
  tabs_->addTab(timing_scroll, "Timing Closure");

  auto* signoff = new QWidget(tabs_);
  auto* signoff_layout = new QVBoxLayout(signoff);
  card_drc_ = AddCard(signoff_layout, "DRC", signoff);
  card_lvs_ = AddCard(signoff_layout, "LVS", signoff);
  card_antenna_ = AddCard(signoff_layout, "Antenna", signoff);
  card_finish_ = AddCard(signoff_layout, "Finish", signoff);
  card_gds_ = AddCard(signoff_layout, "GDS export", signoff);
  tabs_->addTab(signoff, "Signoff");

  setCentralWidget(tabs_);
  Refresh();
}

void AnalysisWindow::Refresh() {
  // The history observes the timing model the session's
  // RefreshTiming just rebuilt (the main window refreshes
  // the session before fanning out to this window).
  model_.ObserveTiming(view_.Timing());

  checklist_rows_ = model_.Checklist(view_);
  checklist_->setRowCount(static_cast<int>(checklist_rows_.size()));
  for (std::size_t i = 0; i < checklist_rows_.size(); ++i) {
    checklist_->setItem(static_cast<int>(i), 0,
                        new QTableWidgetItem(QString::fromStdString(
                            checklist_rows_[i].text)));
  }

  kpi_text_.clear();
  for (const AnalysisKpi& kpi : model_.Kpis(view_)) {
    kpi_text_ += kpi.label + ": " + kpi.value + "\n";
  }
  kpis_->setPlainText(QString::fromStdString(kpi_text_));

  readiness_rows_ = model_.Readiness(view_);
  readiness_->setRowCount(static_cast<int>(readiness_rows_.size()));
  for (std::size_t i = 0; i < readiness_rows_.size(); ++i) {
    const AnalysisReadinessRow& row = readiness_rows_[i];
    readiness_->setItem(static_cast<int>(i), 0,
                        new QTableWidgetItem(
                            QString::fromStdString(row.domain)));
    readiness_->setItem(static_cast<int>(i), 1,
                        new QTableWidgetItem(
                            QString::fromStdString(row.state)));
    readiness_->setItem(static_cast<int>(i), 2,
                        new QTableWidgetItem(
                            QString::fromStdString(row.detail)));
  }

  sparkline_->SetPoints(model_.WnsHistory());

  card_drc_text_ = RenderDrcCard(view_.Signoff());
  card_drc_->setPlainText(QString::fromStdString(card_drc_text_));
  card_lvs_text_ = RenderLvsCard(view_.Signoff());
  card_lvs_->setPlainText(QString::fromStdString(card_lvs_text_));
  card_antenna_text_ = RenderAntennaCard(view_.Signoff());
  card_antenna_->setPlainText(
      QString::fromStdString(card_antenna_text_));
  card_finish_text_ = RenderFinishCard(view_.Finish());
  card_finish_->setPlainText(QString::fromStdString(card_finish_text_));
  card_gds_text_ = RenderGdsCard(view_.Gds());
  card_gds_->setPlainText(QString::fromStdString(card_gds_text_));

  RefreshTimingTab();
}

void AnalysisWindow::RefreshTimingTab() {
  const TimingModel& timing = view_.Timing();
  const ClockNetworkModel& network = view_.ClockNetwork();
  const CtsModel& cts = view_.Cts();

  // The scene switcher: rebuild the items when the scene
  // set changes, keeping the selection by name while the
  // scene exists (a fresh timing run replaces the scenes;
  // the selection follows the name, not the index).
  std::vector<std::string> names;
  for (const eos::ui::TimingScene& scene : timing.Scenes()) {
    names.push_back(scene.scene);
  }
  bool same = scene_switcher_->count() ==
              static_cast<int>(names.size());
  if (same) {
    for (std::size_t i = 0; i < names.size(); ++i) {
      if (scene_switcher_->itemData(static_cast<int>(i)).toString() !=
          QString::fromStdString(names[i])) {
        same = false;
        break;
      }
    }
  }
  if (!same) {
    const QSignalBlocker block(scene_switcher_);
    scene_switcher_->clear();
    for (const eos::ui::TimingScene& scene : timing.Scenes()) {
      scene_switcher_->addItem(
          QString::fromStdString(scene.scene + " (" + scene.mode +
                                 " / " + scene.corner + ")"),
          QString::fromStdString(scene.scene));
    }
  }
  if (FindScene(timing, timing_scene_) == nullptr) {
    timing_scene_ = names.empty() ? "" : names.front();
  }
  for (std::size_t i = 0; i < names.size(); ++i) {
    if (names[i] == timing_scene_) {
      const QSignalBlocker block(scene_switcher_);
      scene_switcher_->setCurrentIndex(static_cast<int>(i));
      break;
    }
  }
  const eos::ui::TimingScene* scene = FindScene(timing, timing_scene_);
  const TimingQor* qor = FindQor(timing, timing_scene_);

  // The KPI row: the scene's headline slacks from the
  // TimingModel QoR (design U11): WNS, TNS, and the hold
  // pair, with the violating-endpoint counts the QoR union
  // measured. Without a QoR row the scene line's own totals
  // stand in; without a scene the tab says what to run.
  if (scene == nullptr) {
    timing_kpi_text_ =
        "(no timing results yet: run eos::run_timing first)";
  } else {
    timing_kpi_text_ = "Scene " + scene->scene + " (" + scene->mode +
                       " / " + scene->corner + ", " +
                       scene->parasitics + ")\n";
    timing_kpi_text_ += "WNS " + scene->worst_slack_ns + " ns\n";
    if (qor != nullptr) {
      timing_kpi_text_ +=
          "TNS " + qor->union_tns + " ns over " +
          std::to_string(qor->union_endpoints) +
          " violating endpoints\n";
    } else {
      timing_kpi_text_ +=
          "TNS " + scene->total_negative_slack_ns + " ns\n";
    }
    timing_kpi_text_ += "Hold WNS " + scene->worst_hold_slack_ns +
                        " ns\n";
    if (qor != nullptr) {
      timing_kpi_text_ +=
          "Hold TNS " + qor->hold_union_tns + " ns over " +
          std::to_string(qor->hold_union_endpoints) +
          " violating endpoints";
    } else {
      timing_kpi_text_ +=
          "Hold TNS " + scene->total_negative_hold_slack_ns + " ns";
    }
  }
  timing_kpis_->setPlainText(QString::fromStdString(timing_kpi_text_));

  // The histogram: the scene's shown endpoint slacks,
  // bucketed; the label names the shown count, the total,
  // and the cap from the payload's own summary.
  histogram_buckets_.clear();
  const TimingEndpointSummary* endpoint_summary =
      FindEndpointSummary(timing, timing_scene_);
  if (endpoint_summary == nullptr) {
    histogram_label_text_ =
        timing.Loaded()
            ? "Worst-endpoint slacks (setup): no endpoint rows "
              "in this payload"
            : "Worst-endpoint slacks (setup): no timing "
              "results yet";
  } else {
    std::vector<double> values;
    for (const TimingEndpointSlack& endpoint : timing.Endpoints()) {
      if (endpoint.scene != timing_scene_) continue;
      double value = 0.0;
      if (ParseSlack(endpoint.slack, &value)) values.push_back(value);
    }
    histogram_buckets_ = SlackBuckets(values);
    histogram_label_text_ =
        "Worst-endpoint slacks (setup), worst first: showing worst " +
        std::to_string(endpoint_summary->shown) + " of " +
        std::to_string(endpoint_summary->total) +
        " endpoints (cap " + std::to_string(endpoint_summary->cap) +
        ")";
  }
  histogram_label_->setText(
      QString::fromStdString(histogram_label_text_));
  histogram_->SetBuckets(histogram_buckets_);

  // The clocks: the stage line and notes, the per-clock
  // table, and the sink table. The clock rows do not depend
  // on the scene; the CTS slack column does (it shows the
  // selected scene's post-CTS slack).
  clock_rows_.clear();
  sink_rows_.clear();
  if (!network.Loaded()) {
    clock_stage_text_ =
        "(no clock network yet: no clocks are defined in this "
        "session. Define one with create_clock or read an SDC "
        "file with read_sdc.)";
  } else {
    if (network.stage() == "constraints") {
      clock_stage_text_ =
          "Stage: constraints only (no design walked yet)";
    } else if (network.stage() == "elaborated") {
      clock_stage_text_ = "Stage: elaborated design";
    } else {
      clock_stage_text_ = "Stage: mapped design";
    }
    for (const std::string& note : network.notes()) {
      clock_stage_text_ += "\nNote: " + note;
    }
    for (const ClockNetworkClock& clock : network.clocks()) {
      clock_rows_.push_back(
          {clock.name, clock.period, clock.sinks, clock.skew,
           CtsSlackText(cts, clock.name, timing_scene_),
           ClockLatencyText(clock)});
      for (const ClockNetworkNode& node : clock.nodes) {
        if (node.kind != "sink" && node.kind != "leaf" &&
            node.kind != "divider") {
          continue;
        }
        sink_rows_.push_back(
            {clock.name, node.name, node.pin, node.latency});
      }
    }
  }
  clocks_stage_->setText(QString::fromStdString(clock_stage_text_));
  FillTable(clocks_, clock_rows_);
  FillTable(sinks_, sink_rows_);

  // The path groups of the selected scene.
  group_rows_.clear();
  for (const TimingQorGroup& group : timing.QorGroups()) {
    if (group.scene != timing_scene_) continue;
    group_rows_.push_back({group.group, group.check, group.wns,
                           group.tns,
                           std::to_string(group.violating_paths)});
  }
  FillTable(groups_, group_rows_);

  // Coverage and constraint audit: the scene's coverage
  // totals and per-type rows, its unmatched waivers, and
  // the exception lists' honest empty state (the deferred
  // report_exceptions work, design section 7 class (b)).
  coverage_text_.clear();
  if (scene == nullptr) {
    coverage_text_ = "(no coverage yet: run eos::run_timing first)";
  } else {
    bool wrote = false;
    for (const TimingCoverageTotal& total : timing.CoverageTotals()) {
      if (total.scene != timing_scene_) continue;
      coverage_text_ += "Coverage: " + std::to_string(total.checks) +
                        " checks, " + std::to_string(total.tested) +
                        " tested, " + std::to_string(total.untested) +
                        " untested\n";
      wrote = true;
    }
    for (const TimingCoverageType& type : timing.CoverageTypes()) {
      if (type.scene != timing_scene_) continue;
      coverage_text_ += "  " + type.type + ": " +
                        std::to_string(type.tested) + " tested, " +
                        std::to_string(type.untested) + " untested (" +
                        type.percent + "%)\n";
      wrote = true;
    }
    if (!wrote) {
      coverage_text_ = "(no coverage rows for this scene)";
    }
    for (const TimingWaiversUnmatched& unmatched :
         timing.WaiversUnmatched()) {
      if (unmatched.scene != timing_scene_) continue;
      coverage_text_ += "Unmatched waivers: " + unmatched.names + "\n";
    }
  }
  coverage_text_ +=
      "Constraint exceptions: none reported.\n"
      "Exception lists (false paths, multicycle paths, case "
      "analysis, max-delay overrides) are not reported yet: "
      "they wait on the deferred report_exceptions work.";
  coverage_->setPlainText(QString::fromStdString(coverage_text_));

  // The near-critical paths of the selected scene: the
  // payload's worst paths, setup and hold merged worst
  // first.
  path_rows_.clear();
  path_endpoints_.clear();
  std::vector<const TimingPath*> scene_paths;
  for (const TimingPath& path : timing.Paths()) {
    if (path.scene == timing_scene_) scene_paths.push_back(&path);
  }
  std::stable_sort(scene_paths.begin(), scene_paths.end(),
                   [](const TimingPath* a, const TimingPath* b) {
                     double slack_a = 0.0;
                     double slack_b = 0.0;
                     const bool ok_a = ParseSlack(a->slack, &slack_a);
                     const bool ok_b = ParseSlack(b->slack, &slack_b);
                     if (ok_a && ok_b) return slack_a < slack_b;
                     return ok_a && !ok_b;
                   });
  for (const TimingPath* path : scene_paths) {
    path_rows_.push_back({path->check, path->endpoint, path->startpoint,
                          path->slack, path->arrival, path->required});
    path_endpoints_.push_back(path->endpoint);
  }
  FillTable(paths_, path_rows_);

  // The corner x mode matrix: one row per scene the timing
  // model holds, the selected scene's row selected.
  matrix_rows_.clear();
  for (const eos::ui::TimingScene& row : timing.Scenes()) {
    matrix_rows_.push_back({row.scene, row.mode, row.corner,
                            row.parasitics, row.worst_slack_ns,
                            row.worst_hold_slack_ns});
  }
  FillTable(matrix_, matrix_rows_);
  for (std::size_t i = 0; i < matrix_rows_.size(); ++i) {
    if (matrix_rows_[i][0] == timing_scene_) {
      matrix_->setCurrentCell(static_cast<int>(i), 0);
      break;
    }
  }
}

void AnalysisWindow::ShowAgain() {
  show();
  raise();
  activateWindow();
}

void AnalysisWindow::ShowSignoff() {
  tabs_->setCurrentIndex(kSignoffTab);
  ShowAgain();
}

void AnalysisWindow::ShowTiming() {
  tabs_->setCurrentIndex(kTimingTab);
  ShowAgain();
}

void AnalysisWindow::ActivateChecklistRow(int row) {
  if (row < 0 || row >= static_cast<int>(checklist_rows_.size())) {
    return;
  }
  checklist_->setCurrentCell(row, 0);
  if (navigate_callback_) navigate_callback_(row);
}

void AnalysisWindow::ActivatePathRow(int row) {
  if (row < 0 || row >= static_cast<int>(path_rows_.size())) {
    return;
  }
  paths_->setCurrentCell(row, 0);
  if (locate_callback_) locate_callback_(path_endpoints_[row]);
}

void AnalysisWindow::SelectTimingScene(int index) {
  const std::vector<eos::ui::TimingScene>& scenes = view_.Timing().Scenes();
  if (index < 0 || index >= static_cast<int>(scenes.size())) return;
  if (timing_scene_ == scenes[static_cast<std::size_t>(index)].scene) {
    return;
  }
  timing_scene_ = scenes[static_cast<std::size_t>(index)].scene;
  RefreshTimingTab();
}

void AnalysisWindow::closeEvent(QCloseEvent* event) {
  // Hide-on-close, like the main window's U6 semantics:
  // the session and the recorded WNS history outlive the
  // window, and the Window menu reopens it on both.
  hide();
  event->ignore();
}

int AnalysisWindow::CurrentTab() const { return tabs_->currentIndex(); }

int AnalysisWindow::ChecklistCount() const {
  return static_cast<int>(checklist_rows_.size());
}

std::string AnalysisWindow::ChecklistText(int row) const {
  if (row < 0 || row >= static_cast<int>(checklist_rows_.size())) {
    return "";
  }
  return checklist_rows_[row].text;
}

int AnalysisWindow::ReadinessCount() const {
  return static_cast<int>(readiness_rows_.size());
}

std::string AnalysisWindow::ReadinessDomain(int row) const {
  if (row < 0 || row >= static_cast<int>(readiness_rows_.size())) {
    return "";
  }
  return readiness_rows_[row].domain;
}

std::string AnalysisWindow::ReadinessState(int row) const {
  if (row < 0 || row >= static_cast<int>(readiness_rows_.size())) {
    return "";
  }
  return readiness_rows_[row].state;
}

std::string AnalysisWindow::ReadinessDetail(int row) const {
  if (row < 0 || row >= static_cast<int>(readiness_rows_.size())) {
    return "";
  }
  return readiness_rows_[row].detail;
}

std::string AnalysisWindow::KpiText() const { return kpi_text_; }

int AnalysisWindow::WnsPointCount() const {
  return static_cast<int>(model_.WnsHistory().size());
}

double AnalysisWindow::WnsPoint(int index) const {
  if (index < 0 ||
      index >= static_cast<int>(model_.WnsHistory().size())) {
    return 0.0;
  }
  return model_.WnsHistory()[index];
}

std::string AnalysisWindow::CardText(const std::string& domain) const {
  if (domain == "DRC") return card_drc_text_;
  if (domain == "LVS") return card_lvs_text_;
  if (domain == "Antenna") return card_antenna_text_;
  if (domain == "Finish") return card_finish_text_;
  if (domain == "GDS export") return card_gds_text_;
  return "";
}

int AnalysisWindow::TimingSceneCount() const {
  return static_cast<int>(view_.Timing().Scenes().size());
}

std::string AnalysisWindow::TimingScene() const { return timing_scene_; }

std::string AnalysisWindow::TimingKpiText() const {
  return timing_kpi_text_;
}

std::vector<int> AnalysisWindow::HistogramBuckets() const {
  return histogram_buckets_;
}

std::string AnalysisWindow::HistogramLabel() const {
  return histogram_label_text_;
}

std::string AnalysisWindow::ClockStageText() const {
  return clock_stage_text_;
}

namespace {

template <std::size_t N>
int RowCount(const std::vector<std::array<std::string, N>>& rows) {
  return static_cast<int>(rows.size());
}

template <std::size_t N>
std::string Cell(const std::vector<std::array<std::string, N>>& rows,
                 int row, int column) {
  if (row < 0 || row >= static_cast<int>(rows.size())) return "";
  if (column < 0 || column >= static_cast<int>(N)) return "";
  return rows[static_cast<std::size_t>(row)]
             [static_cast<std::size_t>(column)];
}

}  // namespace

int AnalysisWindow::ClockRowCount() const {
  return RowCount(clock_rows_);
}

std::string AnalysisWindow::ClockCell(int row, int column) const {
  return Cell(clock_rows_, row, column);
}

int AnalysisWindow::SinkRowCount() const { return RowCount(sink_rows_); }

std::string AnalysisWindow::SinkCell(int row, int column) const {
  return Cell(sink_rows_, row, column);
}

int AnalysisWindow::GroupRowCount() const {
  return RowCount(group_rows_);
}

std::string AnalysisWindow::GroupCell(int row, int column) const {
  return Cell(group_rows_, row, column);
}

std::string AnalysisWindow::CoverageText() const {
  return coverage_text_;
}

int AnalysisWindow::PathRowCount() const { return RowCount(path_rows_); }

std::string AnalysisWindow::PathCell(int row, int column) const {
  return Cell(path_rows_, row, column);
}

int AnalysisWindow::MatrixRowCount() const {
  return RowCount(matrix_rows_);
}

std::string AnalysisWindow::MatrixCell(int row, int column) const {
  return Cell(matrix_rows_, row, column);
}

}  // namespace eos::ui
