// gui: the Analysis window (Qt only).
//
// See analysis_window.h. The Summary tab renders the
// AnalysisModel's checklist, KPI snapshot, readiness rows,
// and WNS history; the Signoff tab renders one card per
// domain. The card renderings are the PanelsView Signoff
// tab's, moved in this unit (the tab retired; the verdict
// lines keep their formats so the two never disagreed while
// both existed, and the tests re-pin to the cards).
#include "analysis_window.h"

#include <QAbstractItemView>
#include <QCloseEvent>
#include <QGroupBox>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPolygonF>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <string>
#include <vector>

#include "eos/ui/finish.h"
#include "eos/ui/gds.h"
#include "eos/ui/gui.h"
#include "eos/ui/signoff.h"

namespace eos::ui {

namespace {

const int kSummaryTab = 0;
const int kSignoffTab = 1;

std::string IssueKindText(const std::string& kind) {
  if (kind == "extraction_artifact") return "extraction artifact";
  if (kind == "resolved_artifact") {
    return "resolved as an extraction artifact";
  }
  return kind;
}

// The DRC card: the stale banner, the verdict line with its
// counts and source, the family rows, and the located
// violations (in-tree DRC only). The PanelsView Signoff
// tab's DRC block, verbatim.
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

void AnalysisWindow::ActivateChecklistRow(int row) {
  if (row < 0 || row >= static_cast<int>(checklist_rows_.size())) {
    return;
  }
  checklist_->setCurrentCell(row, 0);
  if (navigate_callback_) navigate_callback_(row);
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

}  // namespace eos::ui
