// gui: the Issues subwindow (internal, Qt only).
//
// Replaces the transitional Issues host (GUI refactor U7): the
// unified issue list over the session's IssueListModel
// (elaboration diagnostics, located DRC violations, located
// LVS mismatches), with a severity filter and a Locate button
// per row. Elaboration rows locate exactly as the PanelsView
// era did (select the instance path, descend the diagram,
// highlight the gate on a leaf level, show the Schematic
// tab); DRC/LVS rows publish a region selection and show the
// Layout tab, where the canvas centers the violation's
// bounding box. The table rebuilds only when the merged list
// or the filter changes, so the row selection survives a
// refresh.
//
// Like the rest of this module, the view uses plain
// callbacks, never Qt signals of its own: no Q_OBJECT here,
// so no moc step is needed. Tests reach the view through the
// MainWindow::Issues() seam.
#ifndef EOS_UI_GUI_ISSUES_VIEW_H_
#define EOS_UI_GUI_ISSUES_VIEW_H_

#include <QWidget>

#include <functional>
#include <string>
#include <vector>

#include "eos/ui/issue_list.h"

class QCheckBox;
class QLabel;
class QTableWidget;

namespace eos::ui {

class SessionView;

class IssuesView : public QWidget {
 public:
  explicit IssuesView(SessionView& view, QWidget* parent = nullptr);

  // Re-reads the header and the table from the session's
  // IssueListModel. Called by the main window's refresh.
  void Refresh();

  // Called after an elaboration locate: the main window
  // shows the Schematic tab and refreshes. Unset by
  // default: without it a locate only selects and descends.
  void SetActionCallback(std::function<void()> callback) {
    action_callback_ = std::move(callback);
  }

  // Called after a DRC/LVS locate: the main window shows
  // the Layout tab and refreshes. Unset by default.
  void SetLayoutCallback(std::function<void()> callback) {
    layout_callback_ = std::move(callback);
  }

  // Called when an elaboration locate should highlight a
  // gate in the center schematic. Set by the main window to
  // forward the target to the center view; unset by default,
  // in which case a locate only selects and descends.
  void SetHighlightGateCallback(
      std::function<void(const std::string&)> callback) {
    on_highlight_gate_ = std::move(callback);
  }

  // Test seams: the visible row count, the selected row
  // (-1 when none), selecting a row as if clicked, and
  // locating a row's issue.
  int RowCount() const;
  int SelectedRow() const { return selected_row_; }
  void SelectRow(int row);
  void LocateRow(int row);
  void LocateSelected();
  // The header's text and the Issues tab's label text.
  std::string HeaderText() const;
  std::string TabText() const;
  // The severity filter state, and setting it as if the
  // checkboxes were toggled.
  void SetSeverityFilter(bool errors, bool warnings, bool infos);

 private:
  // The rows the filter shows, in model order.
  std::vector<const ListedIssue*> VisibleRows() const;
  void RebuildTable();
  void Locate(const ListedIssue& row);

  SessionView& view_;
  std::function<void()> action_callback_;
  std::function<void()> layout_callback_;
  std::function<void(const std::string&)> on_highlight_gate_;
  QLabel* header_ = nullptr;
  QCheckBox* errors_box_ = nullptr;
  QCheckBox* warnings_box_ = nullptr;
  QCheckBox* infos_box_ = nullptr;
  QTableWidget* table_ = nullptr;
  int selected_row_ = -1;
  std::string signature_;
  bool refreshing_ = false;
};

}  // namespace eos::ui

#endif  // EOS_UI_GUI_ISSUES_VIEW_H_
