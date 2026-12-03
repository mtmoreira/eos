// gui: the Analysis window (internal, Qt only).
//
// The second top-level window (GUI refactor U10, design
// sections 2.2 and 3.9): a QMainWindow sharing the Design
// window's SessionView, opened from the Design window's
// Window menu, with the Summary and Signoff tabs in this
// unit (Timing Closure, PD / PV, Power, PI / SI, and Test &
// Closure land in U11 to U14). Summary carries the
// twelve-step checklist the stepper folded into (ruling
// Q1), the headline KPIs, the readiness matrix, and the WNS
// sparkline, all from the Qt-free AnalysisModel; Signoff
// carries the per-domain cards whose renderings moved from
// PanelsView's retired Signoff tab. Closing the window
// hides it, like the main window's U6 semantics; it never
// kills the session.
//
// The checklist's rows navigate: activating a row asks the
// Design window, through the navigate callback the main
// window installs, to show the surface the retired stepper
// button for that step showed, so flow progress and flow
// navigation stay in one place. Like the rest of this
// module, the widget uses plain callbacks, never Qt signals
// of its own: no Q_OBJECT here, so no moc step is needed.
// Tests reach the window through MainWindow::Analysis().
#ifndef EOS_UI_GUI_ANALYSIS_WINDOW_H_
#define EOS_UI_GUI_ANALYSIS_WINDOW_H_

#include <QMainWindow>

#include <functional>
#include <string>
#include <vector>

#include "eos/ui/analysis.h"

class QCloseEvent;
class QPlainTextEdit;
class QTabWidget;
class QTableWidget;

namespace eos::ui {

class SessionView;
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
  // dispatch destination since U10 (the PanelsView Signoff
  // tab it replaces retired in this unit).
  void ShowSignoff();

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

  // Test seams: the current tab index (0 Summary, 1
  // Signoff), the checklist rows, the readiness rows, the
  // KPI text, the WNS history points, and the signoff card
  // texts by domain ("DRC", "LVS", "Antenna", "Finish",
  // "GDS export"; empty for an unknown domain).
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

 protected:
  // Closing the window hides it; it never kills the
  // session, and it never quits the application (that is
  // the Design window's and the terminal's business).
  void closeEvent(QCloseEvent* event) override;

 private:
  SessionView& view_;
  AnalysisModel model_;
  std::function<void(int)> navigate_callback_;
  QTabWidget* tabs_ = nullptr;
  QTableWidget* checklist_ = nullptr;
  QPlainTextEdit* kpis_ = nullptr;
  QTableWidget* readiness_ = nullptr;
  WnsSparkline* sparkline_ = nullptr;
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
};

}  // namespace eos::ui

#endif  // EOS_UI_GUI_ANALYSIS_WINDOW_H_
