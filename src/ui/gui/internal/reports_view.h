// gui: the Reports subwindow (internal, Qt only).
//
// Replaces the transitional Results and Opt log hosts
// (GUI refactor U8): the report browser over the session's
// generated reports. Three kinds of entry, in order:
//
//   - Model entries: the Synthesis results, the Opt log, and
//     the Extraction section, rendered by the same Render*
//     functions the PanelsView era used, so the text is the
//     same text for the same session state.
//   - On-demand entries: the report commands whose results
//     live on this tab (report_clock, report_constraint,
//     report_analysis_coverage, report_qor,
//     report_bottleneck). Each shows "(not run yet)" until
//     its Run button dispatches it through the session view,
//     then the dispatched payload in full. report_timing is
//     not one of these: its results are rendered by the
//     Timing Paths tab, and dispatching it here would move
//     the user to that tab on refresh.
//   - Registry bindings: one entry per binding in the
//     session's ReportRegistry, in registration order,
//     showing the binding's found/valid/current status, so
//     a stale report is labeled stale.
//
// The entry list rebuilds only when the entry signature
// changes, so the selection survives a refresh. Like the
// rest of this module, the view uses plain callbacks, never
// Qt signals of its own: no Q_OBJECT here, so no moc step
// is needed. Tests reach the view through the
// MainWindow::Reports() seam.
#ifndef EOS_UI_GUI_REPORTS_VIEW_H_
#define EOS_UI_GUI_REPORTS_VIEW_H_

#include <QWidget>

#include <functional>
#include <map>
#include <string>
#include <vector>

class QListWidget;
class QPlainTextEdit;
class QPushButton;

namespace eos::ui {

class SessionView;

class ReportsView : public QWidget {
 public:
  explicit ReportsView(SessionView& view, QWidget* parent = nullptr);

  // Re-reads the entries from the session's models, the
  // on-demand run results, and the report registry. Called
  // by the main window's refresh.
  void Refresh();

  // Called after a report is run: the main window refreshes
  // the console and the log, which the dispatch wrote to.
  // Unset by default: without it a run only updates the
  // entry text.
  void SetActionCallback(std::function<void()> callback) {
    action_callback_ = std::move(callback);
  }

  // Dispatches the named report command through the session
  // view and stores its payload (or its failure text) as
  // that entry's body. A no-op for an unknown command name.
  void RunReport(const std::string& command);

  // Runs the selected entry when it is an on-demand report
  // entry; a no-op otherwise.
  void RunSelected();

  // Test seams: the visible entry count, the entry title
  // and body at a row, the selected row (-1 when none),
  // selecting a row as if clicked, and the selected entry's
  // body.
  int EntryCount() const;
  std::string EntryTitle(int row) const;
  std::string EntryText(int row) const;
  int SelectedRow() const { return selected_row_; }
  void SelectRow(int row);
  std::string SelectedText() const;

 private:
  // One entry in the list: its kind, its title, and the
  // body text shown when it is selected. On-demand entries
  // carry their command name; binding entries carry their
  // binding name.
  struct Entry {
    enum class Kind { kModel, kOnDemand, kBinding };
    Kind kind = Kind::kModel;
    std::string title;
    std::string body;
    std::string command;
    std::string binding;
  };

  // The entries for the current session state, in display
  // order.
  std::vector<Entry> BuildEntries() const;
  void RebuildList(const std::vector<Entry>& entries);
  void ShowSelected();

  SessionView& view_;
  std::function<void()> action_callback_;
  QListWidget* list_ = nullptr;
  QPlainTextEdit* text_ = nullptr;
  QPushButton* run_button_ = nullptr;
  // The last dispatched payload (or failure text) per
  // on-demand command, kept across refreshes.
  std::map<std::string, std::string> run_results_;
  std::vector<Entry> entries_;
  int selected_row_ = -1;
  std::string signature_;
  bool refreshing_ = false;
};

}  // namespace eos::ui

#endif  // EOS_UI_GUI_REPORTS_VIEW_H_
