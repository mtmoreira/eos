// gui: the Analysis window (internal, Qt only).
//
// The second top-level window (GUI refactor U10, design
// sections 2.2 and 3.9): a QMainWindow sharing the Design
// window's SessionView, opened from the Design window's
// Window menu, with the Summary and Signoff tabs from U10
// and the Timing Closure tab from U11 (PD / PV, Power,
// PI / SI, and Test & Closure land in U12 to U14). Summary
// carries the twelve-step checklist the stepper folded into
// (ruling Q1), the headline KPIs, the readiness matrix, and
// the WNS sparkline, all from the Qt-free AnalysisModel;
// Signoff carries the per-domain cards whose renderings
// moved from the retired right column's Signoff tab.
// Timing Closure (U11) carries the scene switcher, the KPI
// row, the worst-endpoint slack histogram, the per-clock
// and clock-sink tables, the path-group table, the coverage
// and constraint-audit section, the near-critical paths
// table, and the corner x mode matrix, all from the
// Timing, ClockNetwork, and Cts models; it is the surface
// the retired right column's Clocks tab moved to, and the
// column itself is deleted in this unit. Closing the window
// hides it, like the main window's U6 semantics; it never
// kills the session.
//
// The checklist's rows navigate: activating a row asks the
// Design window, through the navigate callback the main
// window installs, to show the surface the retired stepper
// button for that step showed, so flow progress and flow
// navigation stay in one place. The near-critical paths
// cross-probe the same way, through the locate callback.
// Like the rest of this module, the widget uses plain
// callbacks, never Qt signals of its own: no Q_OBJECT here,
// so no moc step is needed. Tests reach the window through
// MainWindow::Analysis().
#ifndef EOS_UI_GUI_ANALYSIS_WINDOW_H_
#define EOS_UI_GUI_ANALYSIS_WINDOW_H_

#include <QMainWindow>

#include <array>
#include <functional>
#include <string>
#include <vector>

#include "eos/ui/analysis.h"

class QCloseEvent;
class QComboBox;
class QLabel;
class QPlainTextEdit;
class QTabWidget;
class QTableWidget;

namespace eos::ui {

class SessionView;
class SlackHistogram;
class WnsSparkline;

class AnalysisWindow : public QMainWindow {
 public:
  explicit AnalysisWindow(SessionView& view, QWidget* parent = nullptr);

  // Re-reads the checklist, KPIs, readiness matrix, WNS
  // history, and signoff cards from the session's models.
  // Called by the main window's refresh fan-out after any
  // session change, so a dispatch in either window's console
  // (or the terminal) refreshes both windows.
  void Refresh();

  // Shows a hidden window again, on the same session.
  void ShowAgain();

  // Shows the window on its Signoff tab: the signoff
  // dispatch destination since U10 (the right column's
  // Signoff tab it replaces retired in that unit).
  void ShowSignoff();

  // Shows the window on its Timing Closure tab: the cts
  // dispatch destination since U11 (the right column's
  // Clocks tab it replaces retired in this unit), and the
  // CTS checklist row's destination.
  void ShowTiming();

  // Installs the checklist navigation callback: the main
  // window's step-surface switch, invoked with the step's
  // index (0 to 11, flow order) when a checklist row is
  // activated. Unset by default: without it a row activation
  // only selects the row.
  void SetNavigateCallback(std::function<void(int)> callback) {
    navigate_callback_ = std::move(callback);
  }

  // Activates a checklist row, exactly as clicking it does:
  // runs the navigate callback with the row's step index.
  // Out-of-range rows are ignored.
  void ActivateChecklistRow(int row);

  // Installs the near-critical paths' locate callback: the
  // main window's pin locate, invoked with the path row's
  // endpoint when a row is activated. Unset by default:
  // without it a row activation only selects the row.
  void SetLocateCallback(
      std::function<void(const std::string&)> callback) {
    locate_callback_ = std::move(callback);
  }

  // Activates a near-critical paths row, exactly as
  // double-clicking it does: runs the locate callback with
  // the row's endpoint. Out-of-range rows are ignored.
  void ActivatePathRow(int row);

  // Test seams: the current tab index (0 Summary, 1 Timing
  // Closure, 2 Signoff), the checklist rows, the readiness
  // rows, the KPI text, the WNS history points, and the
  // signoff card texts by domain ("DRC", "LVS", "Antenna",
  // "Finish", "GDS export"; empty for an unknown domain).
  int CurrentTab() const;
  int ChecklistCount() const;
  std::string ChecklistText(int row) const;
  int ReadinessCount() const;
  std::string ReadinessDomain(int row) const;
  std::string ReadinessState(int row) const;
  std::string ReadinessDetail(int row) const;
  std::string KpiText() const;
  int WnsPointCount() const;
  double WnsPoint(int index) const;
  std::string CardText(const std::string& domain) const;

  // Test seams for the Timing Closure tab: the scene
  // switcher (count, the current scene's name, selecting a
  // scene by index, exactly as the combo does), the KPI
  // text, the histogram (bucket counts and the label naming
  // the shown count, the total, and the cap), the per-clock
  // table (columns: Clock, Period, Sinks, Skew, CTS slack,
  // Insertion latency), the clock-sink table (Clock, Sink,
  // Pin, Latency), the path-group table (Group, Check, WNS,
  // TNS, Violating), the coverage text, the near-critical
  // paths table (Check, Endpoint, Startpoint, Slack,
  // Arrival, Required), and the corner x mode matrix
  // (Scene, Mode, Corner, Parasitics, WNS, Hold WNS). Cell
  // accessors answer "" for an out-of-range row or column.
  int TimingSceneCount() const;
  std::string TimingScene() const;
  void SelectTimingScene(int index);
  std::string TimingKpiText() const;
  std::vector<int> HistogramBuckets() const;
  std::string HistogramLabel() const;
  std::string ClockStageText() const;
  int ClockRowCount() const;
  std::string ClockCell(int row, int column) const;
  int SinkRowCount() const;
  std::string SinkCell(int row, int column) const;
  int GroupRowCount() const;
  std::string GroupCell(int row, int column) const;
  std::string CoverageText() const;
  int PathRowCount() const;
  std::string PathCell(int row, int column) const;
  int MatrixRowCount() const;
  std::string MatrixCell(int row, int column) const;

 protected:
  // Closing the window hides it; it never kills the
  // session, and it never quits the application (that is
  // the Design window's and the terminal's business).
  void closeEvent(QCloseEvent* event) override;

 private:
  // Re-renders the Timing Closure tab from the session's
  // Timing, ClockNetwork, and Cts models for the selected
  // scene. Called by Refresh and by the scene switcher.
  void RefreshTimingTab();

  SessionView& view_;
  AnalysisModel model_;
  std::function<void(int)> navigate_callback_;
  std::function<void(const std::string&)> locate_callback_;
  QTabWidget* tabs_ = nullptr;
  QTableWidget* checklist_ = nullptr;
  QPlainTextEdit* kpis_ = nullptr;
  QTableWidget* readiness_ = nullptr;
  WnsSparkline* sparkline_ = nullptr;
  QComboBox* scene_switcher_ = nullptr;
  QPlainTextEdit* timing_kpis_ = nullptr;
  QLabel* histogram_label_ = nullptr;
  SlackHistogram* histogram_ = nullptr;
  QLabel* clocks_stage_ = nullptr;
  QTableWidget* clocks_ = nullptr;
  QTableWidget* sinks_ = nullptr;
  QTableWidget* groups_ = nullptr;
  QPlainTextEdit* coverage_ = nullptr;
  QTableWidget* paths_ = nullptr;
  QTableWidget* matrix_ = nullptr;
  QPlainTextEdit* card_drc_ = nullptr;
  QPlainTextEdit* card_lvs_ = nullptr;
  QPlainTextEdit* card_antenna_ = nullptr;
  QPlainTextEdit* card_finish_ = nullptr;
  QPlainTextEdit* card_gds_ = nullptr;
  // The last rendered rows and texts, kept so the seams
  // answer without reading widget state back.
  std::vector<AnalysisStepRow> checklist_rows_;
  std::vector<AnalysisReadinessRow> readiness_rows_;
  std::string kpi_text_;
  std::string card_drc_text_;
  std::string card_lvs_text_;
  std::string card_antenna_text_;
  std::string card_finish_text_;
  std::string card_gds_text_;
  // The Timing Closure tab's rendered state: the selected
  // scene's name (kept across refreshes while the scene
  // exists), the KPI text, the histogram label and bucket
  // counts, the coverage text, and the tables' rows in the
  // column orders the seam comments name.
  std::string timing_scene_;
  std::string timing_kpi_text_;
  std::string clock_stage_text_;
  std::string histogram_label_text_;
  std::vector<int> histogram_buckets_;
  std::string coverage_text_;
  std::vector<std::array<std::string, 6>> clock_rows_;
  std::vector<std::array<std::string, 4>> sink_rows_;
  std::vector<std::array<std::string, 5>> group_rows_;
  std::vector<std::array<std::string, 6>> path_rows_;
  std::vector<std::string> path_endpoints_;
  std::vector<std::array<std::string, 6>> matrix_rows_;
};

}  // namespace eos::ui

#endif  // EOS_UI_GUI_ANALYSIS_WINDOW_H_
