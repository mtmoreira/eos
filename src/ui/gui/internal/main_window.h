// gui: the EOS main window (internal, Qt only).
//
// Built only when Qt6 is found at configure time. Widgets talk to
// the session through SessionView and use plain callbacks, never
// Qt signals: no Q_OBJECT here, so no moc step is needed.
//
// The frame (GUI refactor U1, design sections 2.1 and 4): a menu
// bar (File, Edit, View, Window); a middle splitter with the
// hierarchy browser as the permanent left rail and the seven
// subwindow tabs in the center (Code Editor, Schematic, Layout,
// Timing Paths, Issues, Reports, Session); a bottom dock with
// Console, Log, and Inspector tabs; and a status bar. The
// transitional right column (the Clocks tab, the last of the
// pre-U1 panels) was deleted in U11 when the Clocks surface
// moved to the Analysis window's Timing Closure tab. The
// pre-U1 stage bar is retired: its
// navigation is subsumed by dispatch-driven auto-navigation to
// the subwindow tabs, and its enablement facts survive as the
// SessionView step contracts. The twelve-step stepper row that
// sat above the center until U10 folded into the Analysis
// Summary checklist in that unit (ruling Q1): the Analysis
// window is a second top-level window sharing the session,
// opened from the Window menu, and its checklist rows navigate
// through ShowStepSurface, the stepper buttons' old switch.
#ifndef EOS_UI_GUI_MAIN_WINDOW_H_
#define EOS_UI_GUI_MAIN_WINDOW_H_

#include <QMainWindow>

#include <cstddef>
#include <string>

#include "eos/ui/console_entry.h"
#include "eos/ui/gui.h"

class QAction;
class QCheckBox;
class QCloseEvent;
class QCompleter;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QStringListModel;
class QTabWidget;

namespace eos::ui {

class AnalysisWindow;
class CodeEditorView;
class FindDialog;
class HierarchyBrowser;
class IssuesView;
class PhysicalView;
class ReportsView;
class SchematicView;
class SessionStateView;
class TimingPathsView;

class MainWindow : public QMainWindow {
 public:
  explicit MainWindow(SessionView& view, QWidget* parent = nullptr);
  // Deletes the Analysis window, which is a top-level
  // window with no Qt parent (see analysis_window_ below).
  ~MainWindow() override;

  // Re-reads hierarchy, diagram, schematic, panels,
  // issues, timing, floorplan, placement, and the log into the
  // widgets, and fans out to the Analysis window while it
  // exists. Called after any session change.
  void Refresh();

  // Shows a hidden window again (U6): the terminal reopen
  // command calls this on the GUI thread, so a window closed
  // earlier reappears on the same session.
  void ShowAgain();

  // Test seams: the current subwindow tab index and the
  // current dock tab index, for unit tests to assert
  // auto-navigation without driving the window's menus.
  // Defined out of line in main_window.cc: the bodies call
  // into the tab widgets, which are only forward-declared
  // here. (The pre-U1 stage-button enablement seams retired
  // with the stage bar, and the right-column tab seam
  // retired with the right column in U11; the enablement
  // facts are the SessionView step contracts and Loaded()
  // states, which the tests assert on the view directly.)
  int CurrentTab() const;
  int CurrentDockTab() const;

  // The status bar's selection text and the Inspector dock
  // tab's text, for unit tests.
  std::string StatusText() const;
  std::string InspectorText() const;

  // Opens the Find dialog (Edit > Find, U2): creates it on
  // first use, re-runs its search against the current Find
  // index, and shows it. Returned so unit tests can drive a
  // search end to end through the real dialog.
  FindDialog* OpenFindDialog();

  // Opens the Analysis window (Window > Analysis, U10):
  // creates it on first use, wires its checklist navigation
  // to ShowStepSurface and its near-critical paths' locate
  // to the session's pin locate (U11), refreshes it, and
  // shows it. Returned so unit tests can drive the
  // checklist, readiness matrix, sparkline, signoff cards,
  // and Timing Closure tab through the real window.
  AnalysisWindow* OpenAnalysisWindow();

  // The Analysis window, or null while it has never been
  // opened: the window exists only once the user (or a
  // signoff dispatch) asks for it.
  AnalysisWindow* Analysis() const { return analysis_window_; }

  // The Code Editor subwindow (U3), for unit tests to drive the
  // toggle and chips end to end through the real view.
  CodeEditorView* CodeEditor() const;

  // The Timing Paths subwindow (U5), for unit tests to drive
  // the table, strip, gauge, and locate buttons through the
  // real view.
  TimingPathsView* TimingPaths() const;

  // The Layout subwindow (U6a), for unit tests to assert the
  // palette preset and canvas source after navigation.
  PhysicalView* Physical() const;

  // The Issues subwindow (U7), for unit tests to drive the
  // table, filter, and locate buttons through the real view.
  IssuesView* Issues() const;

  // The Reports subwindow (U8), for unit tests to drive the
  // entry list, the Run button, and the entry text through
  // the real view.
  ReportsView* Reports() const;

  // The Session subwindow (U9), for unit tests to drive the
  // presence grid, the checkpoint buttons, and the ECO
  // section through the real view.
  SessionStateView* Session() const;

  // Records that the terminal stdin reached EOF (U6). A window
  // hidden with no terminal left cannot be reopened, so in that
  // state the application quits instead of lingering headless.
  void NoteStdinClosed();

 protected:
  // Closing the window hides it (U6); it never kills the
  // session. The one exception is a window closed after the
  // terminal stdin closed: with no way back in, the close is
  // accepted and the application quits.
  void closeEvent(QCloseEvent* event) override;

  // Console entry keys: up and down cycle the entry's command
  // history, Tab completes the registry command name (a popup
  // lists multiple matches). Return always submits the entry
  // text, even while the completion popup is open: Tab is the
  // completion key, and letting the completer swallow Return
  // left submissions silently unrun. While the completion popup
  // is open, its other keys navigate and accept, and this filter
  // stays out of the way.
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void BuildMenus();
  void ShowSubwindow(int index);
  void ShowDockTab(int index);
  // Shows the surface a flow step names (the retired
  // stepper buttons' switch, kept verbatim in U10): the
  // Analysis checklist's rows invoke it through the
  // navigate callback, with the step's index in flow order.
  void ShowStepSurface(int step);
  void RefreshHosts();
  void RefreshStatusBar();
  void RefreshConsole();
  // Appends the log entries RefreshLog drained since the last
  // render, in severity colors, skipping severities whose
  // filter toggle is off. A filter change re-renders the whole
  // log from the start.
  void RefreshLogWindow();
  void AppendLogLine(const SessionView::LogEntry& entry);
  bool LogSeverityEnabled(const std::string& severity) const;
  void FindNextLogMatch();
  // Selects the block the log line under the cursor names, if
  // any: the longest hierarchy path appearing in the line
  // wins, so a line naming a parent and a child selects the
  // child. Publishes through SelectHierarchyPath, so the tree,
  // the Inspector, and the status bar follow.
  void SelectBlockNamedInLogLine();

  // Submits the console entry text: records it in the entry's
  // history, dispatches it through the session, clears the
  // entry, and refreshes the window, so each effect is visible
  // live. The one submit path for both the Return key and the
  // completion-popup case.
  void SubmitEntry();

  SessionView& view_;
  FindDialog* find_dialog_ = nullptr;
  // The Analysis window (GUI refactor U10): a second
  // top-level window sharing the session, created lazily by
  // OpenAnalysisWindow and refreshed by Refresh's fan-out
  // while it exists. It has no Qt parent (a QMainWindow
  // cannot be a child widget), so this window owns it and
  // the destructor deletes it.
  AnalysisWindow* analysis_window_ = nullptr;
  QLabel* checkpoint_label_ = nullptr;
  HierarchyBrowser* browser_ = nullptr;
  SchematicView* schematic_view_ = nullptr;
  PhysicalView* physical_view_ = nullptr;
  // The seven subwindow tabs and the three dock tabs.
  QTabWidget* subwindows_ = nullptr;
  QTabWidget* dock_ = nullptr;
  // Transitional hosts (design section 4): the pre-U1 panels'
  // renderings in their new homes, replaced unit by unit. The
  // Code Editor's Sources host retired in U3, replaced by the
  // real editor below; the Timing host retired in U5, replaced
  // by the Timing Paths view below; the Results and Opt log
  // hosts retired in U8, replaced by the Reports view below.
  // The Session subwindow's transitional host retired in U9,
  // replaced by the real Session view below.
  // The Session subwindow (GUI refactor U9): the project
  // summary, the stage-record presence grid, the checkpoint
  // state with save/restore, and the ECO closure record.
  SessionStateView* session_view_ = nullptr;
  // The Reports subwindow (GUI refactor U8): the report
  // browser over the session's generated reports.
  ReportsView* reports_view_ = nullptr;
  // The Code Editor subwindow (GUI refactor U3).
  CodeEditorView* code_editor_view_ = nullptr;
  // The Timing Paths subwindow (GUI refactor U5).
  TimingPathsView* timing_paths_view_ = nullptr;
  // The Issues subwindow (GUI refactor U7): the merged
  // elaboration, DRC, and LVS list. It replaced the
  // transitional header-and-table host in U7.
  IssuesView* issues_view_ = nullptr;
  QPlainTextEdit* inspector_ = nullptr;
  QLabel* status_label_ = nullptr;
  QAction* toggle_rail_action_ = nullptr;
  QAction* toggle_dock_action_ = nullptr;
  QWidget* middle_ = nullptr;
  QPlainTextEdit* console_ = nullptr;
  QLineEdit* entry_ = nullptr;
  QCompleter* entry_completer_ = nullptr;
  QStringListModel* entry_completion_model_ = nullptr;
  ConsoleHistory entry_history_;
  QPlainTextEdit* log_ = nullptr;
  QLineEdit* log_search_ = nullptr;
  QCheckBox* log_errors_ = nullptr;
  QCheckBox* log_warnings_ = nullptr;
  QCheckBox* log_infos_ = nullptr;
  // Log entries already rendered, so a refresh only appends
  // the new ones. A filter change resets this to 0 and clears
  // the view, so the whole log re-renders under the new
  // filters.
  std::size_t log_shown_ = 0;
  bool log_filters_dirty_ = false;
  // True while RefreshLogWindow renders, so the log's cursor
  // signal does not mistake a programmatic cursor move for a
  // user click (see SelectBlockNamedInLogLine).
  bool log_rendering_ = false;
  // Whether the Layout stack showed a physical canvas at the
  // last refresh. floorplan and place dispatches set their
  // center flags with no navigation destination, so Refresh
  // activates the Layout tab when a canvas newly shows, and
  // only then: a later refresh never yanks the user back.
  bool physical_was_showing_ = false;
  // The layout canvas cursor position in DBU, from the
  // LayoutView cursor callback (U6b). The status bar shows
  // it only while the Layout tab is active.
  int cursor_x_dbu_ = 0;
  int cursor_y_dbu_ = 0;
  bool cursor_known_ = false;
  // The stage preset Refresh last applied to the Layout
  // subwindow ("floorplan", "placed", "routed", "gds", or
  // empty when no physical stage was chosen). Refresh
  // applies the stage preset only when the stage changed:
  // a preset the user picked by hand in the palette survives
  // later refreshes of the same stage.
  std::string layout_stage_preset_;
  bool stdin_closed_ = false;
};

}  // namespace eos::ui

#endif  // EOS_UI_GUI_MAIN_WINDOW_H_
