// gui: the EOS main window (Qt only).
#include "main_window.h"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QColor>
#include <QCompleter>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QStatusBar>
#include <QStringListModel>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QVBoxLayout>
#include <QWidget>

#include <optional>
#include <string>
#include <vector>

#include "eos/ui/gui.h"
#include "eos/ui/issues.h"
#include "block_diagram.h"
#include "code_editor_view.h"
#include "find_dialog.h"
#include "hierarchy_browser.h"
#include "panel_text.h"
#include "panels_view.h"
#include "physical_view.h"
#include "schematic_view.h"
#include "timing_paths_view.h"

namespace eos::ui {

namespace {

// The seven subwindow tabs in working order (GUI refactor
// design section 2.1): 0 Code Editor, 1 Schematic, 2 Layout,
// 3 Timing Paths, 4 Issues, 5 Reports, 6 Session. Every
// ShowSubwindow argument in this file uses these constants.
const int kCodeEditorTab = 0;
const int kSchematicTab = 1;
const int kLayoutTab = 2;
const int kTimingPathsTab = 3;
const int kIssuesTab = 4;
const int kReportsTab = 5;
const int kSessionTab = 6;

// The transitional right column's tabs, in PanelsView's
// construction order: 0 Clocks, 1 Signoff.
const int kClocksTab = 0;
const int kSignoffTab = 1;

// The dock's tabs: 0 Console, 1 Log, 2 Inspector.
const int kConsoleDock = 0;
const int kLogDock = 1;
const int kInspectorDock = 2;

// The stepper's twelve steps in flow order (full-flow GUI
// unit F11; ECO appended by unit F9): the three original
// steps, then one per stage with a step contract, spelled as
// the stage bar spelled them, with GDS export from its
// contract's comment. ECO sits last: the list is state order,
// not script order (the demo runs its ECO commands mid-flow;
// see the F9 design, section 6.1).
const char* kStepNames[12] = {"Read",    "Elaborate", "Generic synth",
                              "Synthesis", "Floorplan", "Place",
                              "CTS",     "Route",     "Extract",
                              "Finish",  "GDS export", "ECO"};

std::string StepText(const char* name, StepStatus status) {
  return std::string(name) +
         (status == StepStatus::kDone ? ": Done" : ": Pending");
}

// The issues tab label: "Issues" when there is nothing to
// count, else the nonzero counts in severity order, so the
// counts are always visible on the tab itself. (The pre-U1
// PanelsView Issues tab label, unchanged.)
std::string IssuesTabText(const IssuesModel& issues) {
  const int errors = issues.ErrorCount();
  const int warnings = issues.WarningCount();
  const int infos = issues.InfoCount();
  if (errors == 0 && warnings == 0 && infos == 0) return "Issues";
  std::string text = "Issues (";
  bool first = true;
  auto add = [&](int count, const char* word) {
    if (count == 0) return;
    if (!first) text += ", ";
    first = false;
    text += std::to_string(count);
    text += " ";
    text += word;
    if (count != 1) text += "s";
  };
  add(errors, "error");
  add(warnings, "warning");
  add(infos, "info");
  text += ")";
  return text;
}

// The issues header: the counts plus what was checked, so the
// empty state states what was checked. When no design is
// elaborated the model is not loaded, and the header says so.
std::string IssuesHeaderText(const IssuesModel& issues) {
  if (!issues.Loaded()) {
    return "No elaborated design yet. Run eos::elaborate to check "
           "the design.";
  }
  const int errors = issues.ErrorCount();
  const int warnings = issues.WarningCount();
  const int infos = issues.InfoCount();
  std::string text;
  if (errors == 0 && warnings == 0 && infos == 0) {
    text = "No issues. ";
  } else {
    text = std::to_string(errors) + " error" +
           (errors == 1 ? "" : "s") + ", " + std::to_string(warnings) +
           " warning" + (warnings == 1 ? "" : "s") + ", " +
           std::to_string(infos) + " info. ";
  }
  text += "Checked: " + issues.Checked() + " (" + issues.Netlist() +
          " netlist).";
  return text;
}

// The content signature of the issues model: the checked list,
// the netlist, and every issue's fields. A refresh whose
// signature matches the table's skips the rebuild, so the row
// selection survives.
std::string IssuesSignature(const IssuesModel& issues) {
  std::string signature = issues.Checked();
  signature += "|";
  signature += issues.Netlist();
  for (const GuiIssue& issue : issues.Issues()) {
    signature += "|";
    signature += issue.severity;
    signature += ",";
    signature += issue.code;
    signature += ",";
    signature += issue.module;
    signature += ",";
    signature += issue.path;
    signature += ",";
    signature += issue.target;
    signature += ",";
    signature += issue.file;
    signature += ",";
    signature += std::to_string(issue.line);
    signature += ",";
    signature += issue.message;
  }
  return signature;
}

std::string IssueSourceText(const GuiIssue& issue) {
  if (issue.file.empty()) return "(no location)";
  if (issue.line == 0) return issue.file;
  return issue.file + ":" + std::to_string(issue.line);
}

// The Session tab's transitional host (until U9): the
// checkpoint state and which stage records the session holds,
// read from the step contracts and the models' Loaded states.
std::string RenderSessionHost(const SessionView& view) {
  std::string out = "Checkpoint: ";
  out += view.CheckpointName().empty() ? "none" : view.CheckpointName();
  out += "\n\nStage records:\n";
  const auto line = [&out](const char* name, bool present) {
    out += "  ";
    out += name;
    out += present ? ": recorded\n" : ": not recorded\n";
  };
  line("Read", view.ReadStep() == StepStatus::kDone);
  line("Elaborate", view.ElaborateStep() == StepStatus::kDone);
  line("Generic synth", view.GenericStep() == StepStatus::kDone);
  line("Synthesis", view.SynthesisStep() == StepStatus::kDone);
  line("Floorplan", view.Floorplan().Loaded());
  line("Place", view.Placement().Loaded());
  line("CTS", view.Cts().Loaded());
  line("Route", view.Route().Loaded());
  line("Extract", view.Extract().Loaded());
  line("Finish", view.Finish().Loaded());
  line("GDS export", view.Gds().Loaded());
  line("ECO", view.Eco().Loaded());
  line("Signoff", view.Signoff().Loaded());
  return out;
}

// Finds the longest hierarchy path appearing in `line`,
// walking the tree from `node`; empty when the line names no
// block in the tree.
void LongestPathInLine(const HierarchyNode& node, const std::string& line,
                       std::string* best) {
  if (!node.path.empty() &&
      line.find(node.path) != std::string::npos &&
      node.path.size() > best->size()) {
    *best = node.path;
  }
  for (const HierarchyNode& child : node.children) {
    LongestPathInLine(child, line, best);
  }
}

}  // namespace

MainWindow::MainWindow(SessionView& view, QWidget* parent)
    : QMainWindow(parent), view_(view) {
  auto* root = new QWidget(this);
  auto* layout = new QVBoxLayout(root);

  BuildMenus();

  // Stepper: flow progress, state as text from the step
  // contracts. A step click takes the user to the surface the
  // retired stage bar's button showed (GUI refactor U1): the
  // first three steps show their outputs (Read the Code
  // Editor, Elaborate the Issues tab, Generic synth the
  // Reports tab's Opt log), Synthesis shows Reports, CTS shows
  // the right column's Clocks tab, Extract and ECO show Timing
  // Paths, and the canvas steps activate the Layout tab with
  // the same center flags their stage buttons set. Step buttons
  // are always enabled: state is carried by the text, not by
  // gating. The row leaves the window in U10, when the Analysis
  // Summary checklist lands rendering the identical contracts
  // (ruling Q1).
  auto* stepper = new QWidget(root);
  auto* stepper_layout = new QHBoxLayout(stepper);
  for (int i = 0; i < 12; ++i) {
    step_buttons_[i] = new QPushButton(kStepNames[i], stepper);
    stepper_layout->addWidget(step_buttons_[i]);
    connect(step_buttons_[i], &QPushButton::clicked, [this, i]() {
      // The tab widgets are created below; clicks only happen
      // after construction, so they are set by then.
      switch (i) {
        case 0:  // Read
          ShowSubwindow(kCodeEditorTab);
          break;
        case 1:  // Elaborate
          ShowSubwindow(kIssuesTab);
          break;
        case 2:  // Generic synth
          ShowSubwindow(kReportsTab);
          break;
        case 3:  // Synthesis
          ShowSubwindow(kReportsTab);
          break;
        case 4:  // Floorplan
          view_.ShowPlacement(false);
          view_.ShowRoute(false);
          view_.ShowGds(false);
          view_.ShowFloorplan(true);
          physical_view_->ApplyStagePreset();
          ShowSubwindow(kLayoutTab);
          break;
        case 5:  // Place
          view_.ShowFloorplan(false);
          view_.ShowRoute(false);
          view_.ShowGds(false);
          view_.ShowPlacement(true);
          physical_view_->ApplyStagePreset();
          ShowSubwindow(kLayoutTab);
          break;
        case 6:  // CTS
          panels_->ShowTab(kClocksTab);
          break;
        case 7:  // Route
          view_.ShowFloorplan(false);
          view_.ShowPlacement(false);
          view_.ShowGds(false);
          view_.ShowRoute(true);
          physical_view_->ApplyStagePreset();
          ShowSubwindow(kLayoutTab);
          break;
        case 8:  // Extract
          ShowSubwindow(kTimingPathsTab);
          break;
        case 9:   // Finish
        case 10:  // GDS export
          view_.ShowFloorplan(false);
          view_.ShowPlacement(false);
          view_.ShowRoute(false);
          view_.ShowGds(true);
          physical_view_->ApplyStagePreset();
          ShowSubwindow(kLayoutTab);
          break;
        case 11:  // ECO
          ShowSubwindow(kTimingPathsTab);
          break;
      }
      Refresh();
    });
  }
  stepper_layout->addStretch();
  // Checkpoint indicator (U6): the current checkpoint path
  // only, no compare UI. It sits at the right of the stepper
  // row and refreshes with the step states.
  checkpoint_label_ = new QLabel("Checkpoint: none", stepper);
  stepper_layout->addWidget(checkpoint_label_);
  layout->addWidget(stepper);

  // Middle row: hierarchy browser left (the permanent rail),
  // the seven subwindow tabs center, the transitional right
  // column (Clocks and Signoff) right. The browser is U2; the
  // Schematic tab is the block diagram for a non-leaf level
  // and the gate-level schematic for a leaf level, and
  // consumes the browser's selection. Clicking a block
  // descends into it, and when the new level is a leaf the
  // schematic stack switches to the schematic.
  auto* middle = new QSplitter(root);
  middle_ = middle;
  browser_ = new HierarchyBrowser(view_, middle);
  browser_->SetSelectionCallback([this]() {
    // Hierarchy navigation shows the hierarchy views: it
    // clears the floorplan, placement, and route stages, so a
    // click in the tree never leaves the user on a floorplan,
    // placement, or routing canvas for a different level, and
    // it activates the Schematic tab those views live in.
    view_.ShowFloorplan(false);
    view_.ShowPlacement(false);
    view_.ShowRoute(false);
    view_.ShowGds(false);
    view_.SetDiagramLevel(view_.SelectedHierarchyPath());
    ShowSubwindow(kSchematicTab);
    Refresh();
  });
  middle->addWidget(browser_);

  subwindows_ = new QTabWidget(middle);
  subwindows_->setObjectName("subwindows");
  // Code Editor tab: the real editor (GUI refactor U3),
  // following the hierarchy selection with the collateral
  // toggle and file chips. It replaced the transitional
  // Sources host, whose text rendering retired with it.
  code_editor_view_ = new CodeEditorView(view_, subwindows_);
  subwindows_->addTab(code_editor_view_, "Code Editor");
  schematic_view_ = new SchematicView(view_, subwindows_);
  schematic_view_->SetActionCallback([this]() { Refresh(); });
  subwindows_->addTab(schematic_view_, "Schematic");
  physical_view_ = new PhysicalView(view_, subwindows_);
  // U6b: the layout canvas reports its cursor position for
  // the status bar; the callback only records it, and
  // RefreshStatusBar decides whether to show it.
  physical_view_->Layout()->SetCursorCallback(
      [this](int x_dbu, int y_dbu) {
        cursor_x_dbu_ = x_dbu;
        cursor_y_dbu_ = y_dbu;
        cursor_known_ = true;
        RefreshStatusBar();
      });
  subwindows_->addTab(physical_view_, "Layout");
  // Timing Paths tab: the real paths view (GUI refactor U5):
  // the five closest-to-critical paths, the delay strip and
  // slack gauge, endpoint locate buttons, and the Extraction
  // and ECO sections below until U8/U10 move them.
  timing_paths_view_ = new TimingPathsView(view_, subwindows_);
  timing_paths_view_->SetActionCallback([this]() { Refresh(); });
  subwindows_->addTab(timing_paths_view_, "Timing Paths");
  // Issues tab: the header and table that were PanelsView's
  // Issues tab, with identical rendering. Clicking a row
  // locates the issue through PanelsView::LocateIssue: the
  // instance is selected in the hierarchy and the offending
  // gate is highlighted in the schematic.
  auto* issues_tab = new QWidget(subwindows_);
  auto* issues_layout = new QVBoxLayout(issues_tab);
  issues_header_ = new QLabel(issues_tab);
  issues_header_->setWordWrap(true);
  issues_layout->addWidget(issues_header_);
  issues_table_ = new QTableWidget(issues_tab);
  issues_table_->setColumnCount(6);
  issues_table_->setHorizontalHeaderLabels(
      {"Severity", "Code", "Message", "Source", "Instance path",
       "Module"});
  issues_table_->setEditTriggers(QTableWidget::NoEditTriggers);
  issues_table_->setSelectionBehavior(QTableWidget::SelectRows);
  issues_table_->setSelectionMode(QTableWidget::SingleSelection);
  issues_layout->addWidget(issues_table_, 1);
  subwindows_->addTab(issues_tab, "Issues");
  connect(issues_table_, &QTableWidget::cellClicked,
          [this](int row, int) {
            const std::vector<GuiIssue>& issues = view_.Issues().Issues();
            if (row < 0 ||
                row >= static_cast<int>(issues.size())) {
              return;
            }
            panels_->LocateIssue(issues[row].path, issues[row].target);
          });
  // Reports tab: the transitional Results and Opt log hosts
  // in a vertical splitter, until U8 restructures them as
  // report entries.
  auto* reports_split = new QSplitter(Qt::Vertical, subwindows_);
  results_host_ = new QPlainTextEdit(reports_split);
  results_host_->setReadOnly(true);
  optlog_host_ = new QPlainTextEdit(reports_split);
  optlog_host_->setReadOnly(true);
  reports_split->addWidget(results_host_);
  reports_split->addWidget(optlog_host_);
  subwindows_->addTab(reports_split, "Reports");
  // Session tab: the transitional session host until U9.
  session_host_ = new QPlainTextEdit(subwindows_);
  session_host_->setReadOnly(true);
  subwindows_->addTab(session_host_, "Session");
  middle->addWidget(subwindows_);
  // Right column: the Clocks and Signoff panels, hosted
  // transitionally until they move to the Analysis window
  // (U10/U11). An issue click highlights the offending gate
  // in the center schematic; a schematic breadcrumb click
  // refreshes the window through the action callback.
  panels_ = new PanelsView(view_, middle);
  panels_->SetActionCallback([this]() {
    ShowSubwindow(kSchematicTab);
    Refresh();
  });
  panels_->SetHighlightGateCallback([this](const std::string& target) {
    schematic_view_->HighlightGate(target);
  });
  middle->addWidget(panels_);
  middle->setStretchFactor(1, 1);
  layout->addWidget(middle, 1);

  // Bottom dock: Console, Log, and Inspector tabs. The
  // console entry takes one registry command per Return,
  // dispatches it through the session, and refreshes the
  // window, so each effect is visible live; a pasted
  // submission holding several commands runs each in turn,
  // and the transcript shows every command with its outcome.
  // The entry takes registry commands only, not Tcl; the
  // terminal REPL keeps full Tcl. Up and down cycle the
  // entry's own command history; Tab completes the registry
  // command name, with a popup when several names match. The
  // Log tab is the single log window: all engine output and
  // the dispatch messages (the pre-U1 Messages panel merged
  // here in U1), severity-filtered. Clicking a log line that
  // names a block selects that block.
  dock_ = new QTabWidget(root);
  dock_->setObjectName("dock");
  dock_->setMinimumHeight(180);
  auto* console_side = new QWidget(dock_);
  auto* console_layout = new QVBoxLayout(console_side);
  console_ = new QPlainTextEdit(console_side);
  console_->setReadOnly(true);
  console_layout->addWidget(console_, 1);
  entry_ = new QLineEdit(console_side);
  entry_->setPlaceholderText("eos::elaborate");
  entry_completer_ = new QCompleter(entry_);
  entry_completion_model_ = new QStringListModel(entry_completer_);
  entry_completer_->setModel(entry_completion_model_);
  entry_completer_->setCompletionMode(QCompleter::UnfilteredPopupCompletion);
  entry_completer_->setWidget(entry_);
  connect(entry_completer_,
          QOverload<const QString&>::of(&QCompleter::activated),
          [this](const QString& text) { entry_->setText(text); });
  entry_->installEventFilter(this);
  connect(entry_, &QLineEdit::textChanged, [this]() {
    // A typed character invalidates the list Tab computed, so
    // the popup never offers stale candidates.
    if (entry_completer_->popup()->isVisible()) {
      entry_completer_->popup()->hide();
    }
  });
  console_layout->addWidget(entry_);
  dock_->addTab(console_side, "Console");
  auto* log_side = new QWidget(dock_);
  auto* log_layout = new QVBoxLayout(log_side);
  auto* log_header = new QWidget(log_side);
  auto* log_header_layout = new QHBoxLayout(log_header);
  log_header_layout->addWidget(new QLabel("Log", log_header));
  log_search_ = new QLineEdit(log_header);
  log_search_->setPlaceholderText("Search log");
  log_header_layout->addWidget(log_search_, 1);
  connect(log_search_, &QLineEdit::returnPressed, [this]() {
    FindNextLogMatch();
  });
  log_errors_ = new QCheckBox("Errors", log_header);
  log_errors_->setChecked(true);
  log_warnings_ = new QCheckBox("Warnings", log_header);
  log_warnings_->setChecked(true);
  log_infos_ = new QCheckBox("Info", log_header);
  log_infos_->setChecked(true);
  auto mark_filters_dirty = [this]() { log_filters_dirty_ = true; };
  connect(log_errors_, &QCheckBox::toggled, mark_filters_dirty);
  connect(log_warnings_, &QCheckBox::toggled, mark_filters_dirty);
  connect(log_infos_, &QCheckBox::toggled, mark_filters_dirty);
  log_header_layout->addWidget(log_errors_);
  log_header_layout->addWidget(log_warnings_);
  log_header_layout->addWidget(log_infos_);
  log_layout->addWidget(log_header);
  log_ = new QPlainTextEdit(log_side);
  log_->setReadOnly(true);
  connect(log_, &QPlainTextEdit::cursorPositionChanged, [this]() {
    SelectBlockNamedInLogLine();
  });
  log_layout->addWidget(log_, 1);
  dock_->addTab(log_side, "Log");
  inspector_ = new QPlainTextEdit(dock_);
  inspector_->setReadOnly(true);
  dock_->addTab(inspector_, "Inspector");
  layout->addWidget(dock_);

  status_label_ = new QLabel(this);
  statusBar()->addWidget(status_label_, 1);

  setCentralWidget(root);
  setWindowTitle("EOS Elaboration");
  Refresh();
}

void MainWindow::BuildMenus() {
  QMenu* file_menu = menuBar()->addMenu("File");
  auto* checkpoint_action = new QAction("Checkpoint...", this);
  connect(checkpoint_action, &QAction::triggered, [this]() {
    bool ok = false;
    const QString path = QInputDialog::getText(
        this, "Checkpoint", "Checkpoint path:", QLineEdit::Normal,
        QString::fromStdString(view_.CheckpointName()), &ok);
    if (!ok || path.isEmpty()) return;
    view_.Dispatch("checkpoint", {path.toStdString()});
    Refresh();
  });
  file_menu->addAction(checkpoint_action);
  auto* restore_action = new QAction("Restore...", this);
  connect(restore_action, &QAction::triggered, [this]() {
    bool ok = false;
    const QString path = QInputDialog::getText(
        this, "Restore", "Checkpoint path:", QLineEdit::Normal,
        QString::fromStdString(view_.CheckpointName()), &ok);
    if (!ok || path.isEmpty()) return;
    view_.Dispatch("restore", {path.toStdString()});
    Refresh();
  });
  file_menu->addAction(restore_action);
  auto* export_log_action = new QAction("Export Log...", this);
  connect(export_log_action, &QAction::triggered, [this]() {
    const QString path = QFileDialog::getSaveFileName(
        this, "Export Log", QString(), "Log files (*.log);;All files (*)");
    if (path.isEmpty()) return;
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) return;
    file.write(log_->toPlainText().toUtf8());
  });
  file_menu->addAction(export_log_action);
  file_menu->addSeparator();
  auto* close_action = new QAction("Close", this);
  connect(close_action, &QAction::triggered, [this]() { close(); });
  file_menu->addAction(close_action);

  QMenu* edit_menu = menuBar()->addMenu("Edit");
  // Find (U2): the action opens the Find dialog, a wildcard
  // search over the session's instances, nets, pins, and
  // files whose results locate through the session's
  // generalized Locate. (In U1 the same action focused the
  // dock Log's search box, the only search the window had;
  // the log search itself is unchanged and still lives in
  // the Log tab.)
  auto* find_action = new QAction("Find", this);
  find_action->setShortcut(QKeySequence::Find);
  connect(find_action, &QAction::triggered, [this]() { OpenFindDialog(); });
  edit_menu->addAction(find_action);

  QMenu* view_menu = menuBar()->addMenu("View");
  toggle_rail_action_ = new QAction("Hierarchy Browser", this);
  toggle_rail_action_->setCheckable(true);
  toggle_rail_action_->setChecked(true);
  connect(toggle_rail_action_, &QAction::triggered, [this](bool checked) {
    browser_->setVisible(checked);
  });
  view_menu->addAction(toggle_rail_action_);
  toggle_dock_action_ = new QAction("Dock", this);
  toggle_dock_action_->setCheckable(true);
  toggle_dock_action_->setChecked(true);
  connect(toggle_dock_action_, &QAction::triggered, [this](bool checked) {
    dock_->setVisible(checked);
  });
  view_menu->addAction(toggle_dock_action_);

  QMenu* window_menu = menuBar()->addMenu("Window");
  const char* names[7] = {"Code Editor", "Schematic", "Layout",
                          "Timing Paths", "Issues",    "Reports",
                          "Session"};
  for (int i = 0; i < 7; ++i) {
    auto* action = new QAction(names[i], this);
    connect(action, &QAction::triggered, [this, i]() {
      if (i == kSchematicTab) {
        // The Schematic action is the hierarchy home: it
        // clears the physical center flags, as the retired
        // Elaboration stage button did, so the schematic
        // stack shows the current level's diagram.
        view_.ShowFloorplan(false);
        view_.ShowPlacement(false);
        view_.ShowRoute(false);
        view_.ShowGds(false);
      }
      ShowSubwindow(i);
      Refresh();
    });
    window_menu->addAction(action);
  }
}

FindDialog* MainWindow::OpenFindDialog() {
  if (find_dialog_ == nullptr) {
    find_dialog_ = new FindDialog(view_, this);
    // A Find result activation locates the object through
    // the session's generalized Locate (U2) and refreshes, so
    // the tree, the schematic, the Inspector, and the status
    // bar all land on the found object. An instance, net, or
    // pin lives on the Schematic surface (the level's diagram
    // or leaf schematic); a file lives in the Code Editor.
    find_dialog_->SetLocateCallback([this](const FindEntry& entry) {
      switch (entry.kind) {
        case FindEntry::Kind::kInstance:
          view_.LocateInstance(entry.path);
          ShowSubwindow(kSchematicTab);
          break;
        case FindEntry::Kind::kNet:
          view_.LocateNet(entry.path, entry.name);
          ShowSubwindow(kSchematicTab);
          break;
        case FindEntry::Kind::kPin:
          view_.LocatePin(entry.path, entry.name);
          ShowSubwindow(kSchematicTab);
          break;
        case FindEntry::Kind::kFile:
          ShowSubwindow(kCodeEditorTab);
          break;
      }
      Refresh();
    });
  }
  find_dialog_->RunSearch();
  find_dialog_->show();
  find_dialog_->raise();
  find_dialog_->activateWindow();
  return find_dialog_;
}

void MainWindow::ShowSubwindow(int index) {
  if (subwindows_ == nullptr) return;
  if (index < 0 || index >= subwindows_->count()) return;
  subwindows_->setCurrentIndex(index);
}

void MainWindow::ShowDockTab(int index) {
  if (dock_ == nullptr) return;
  if (index < 0 || index >= dock_->count()) return;
  dock_->setCurrentIndex(index);
}

void MainWindow::ShowAgain() {
  show();
  raise();
  activateWindow();
}

// Test seams (see main_window.h): defined here, where the
// full tab widget types are visible.
int MainWindow::CurrentTab() const { return subwindows_->currentIndex(); }

CodeEditorView* MainWindow::CodeEditor() const {
  return code_editor_view_;
}

TimingPathsView* MainWindow::TimingPaths() const {
  return timing_paths_view_;
}

PhysicalView* MainWindow::Physical() const { return physical_view_; }

int MainWindow::CurrentRightTab() const {
  return panels_->currentIndex();
}

int MainWindow::CurrentDockTab() const { return dock_->currentIndex(); }

std::string MainWindow::StatusText() const {
  return status_label_->text().toStdString();
}

std::string MainWindow::InspectorText() const {
  return inspector_->toPlainText().toStdString();
}

void MainWindow::NoteStdinClosed() {
  stdin_closed_ = true;
  if (!isVisible()) QCoreApplication::quit();
}

void MainWindow::closeEvent(QCloseEvent* event) {
  if (stdin_closed_) {
    event->accept();
    QCoreApplication::quit();
    return;
  }
  hide();
  event->ignore();
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
  if (watched != entry_ || event->type() != QEvent::KeyPress) {
    return QMainWindow::eventFilter(watched, event);
  }
  const auto* key = static_cast<QKeyEvent*>(event);
  // Return always submits the entry, even while the completion
  // popup is open: the completer would otherwise accept the
  // highlighted completion and swallow the key, leaving the
  // submission silently unrun. Tab is the completion key, and
  // the popup is hidden first so it never lingers over the
  // refreshed transcript.
  if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
    if (entry_completer_->popup()->isVisible()) {
      entry_completer_->popup()->hide();
    }
    SubmitEntry();
    return true;
  }
  // While the completion popup is open, its own keys navigate
  // and accept; this filter stays out of the way.
  if (entry_completer_->popup()->isVisible()) {
    return QMainWindow::eventFilter(watched, event);
  }
  if (key->key() == Qt::Key_Up) {
    std::optional<std::string> older =
        entry_history_.Up(entry_->text().toStdString());
    if (older.has_value()) entry_->setText(QString::fromStdString(*older));
    return true;
  }
  if (key->key() == Qt::Key_Down) {
    std::optional<std::string> newer = entry_history_.Down();
    if (newer.has_value()) entry_->setText(QString::fromStdString(*newer));
    return true;
  }
  if (key->key() == Qt::Key_Tab) {
    const std::vector<std::string> candidates = CompleteConsoleCommand(
        view_.CommandNames(), entry_->text().toStdString());
    if (candidates.empty()) return true;
    if (candidates.size() == 1) {
      entry_->setText(QString::fromStdString(candidates[0]));
      return true;
    }
    QStringList list;
    for (const std::string& candidate : candidates) {
      list << QString::fromStdString(candidate);
    }
    entry_completion_model_->setStringList(list);
    entry_completer_->complete();
    return true;
  }
  return QMainWindow::eventFilter(watched, event);
}

void MainWindow::Refresh() {
  // A just-run command's results take the user to their
  // surface, once: the destination is consumed here, so a
  // later refresh never yanks the user back to a tab they
  // already left. The tab and center flags are set before the
  // refreshes below render them. Destinations name subwindow
  // tabs since U1 (the stage bar's retirement): synthesis
  // results live in Reports, the clock network in the right
  // column's Clocks tab, signoff in its Signoff tab.
  switch (view_.TakeNavigation()) {
    case SessionView::ResultDestination::kNone:
      break;
    case SessionView::ResultDestination::kIssues:
      ShowSubwindow(kIssuesTab);
      break;
    case SessionView::ResultDestination::kSources:
      ShowSubwindow(kCodeEditorTab);
      break;
    case SessionView::ResultDestination::kResults:
    case SessionView::ResultDestination::kSynthesis:
      ShowSubwindow(kReportsTab);
      break;
    case SessionView::ResultDestination::kTiming:
      ShowSubwindow(kTimingPathsTab);
      break;
    case SessionView::ResultDestination::kClocks:
      panels_->ShowTab(kClocksTab);
      break;
    case SessionView::ResultDestination::kOptLog:
      ShowSubwindow(kReportsTab);
      break;
    case SessionView::ResultDestination::kSignoff:
      panels_->ShowTab(kSignoffTab);
      break;
    case SessionView::ResultDestination::kCenter:
      ShowSubwindow(kLayoutTab);
      view_.ShowFloorplan(false);
      view_.ShowPlacement(false);
      break;
    case SessionView::ResultDestination::kGds:
      ShowSubwindow(kLayoutTab);
      view_.ShowFloorplan(false);
      view_.ShowPlacement(false);
      view_.ShowRoute(false);
      break;
  }
  view_.RefreshHierarchy();
  view_.RefreshDiagram();
  view_.RefreshSchematic();
  view_.RefreshPanels();
  view_.RefreshCollateral();
  view_.RefreshFind();
  view_.RefreshIssues();
  view_.RefreshTiming();
  view_.RefreshFloorplan();
  view_.RefreshPlacement();
  view_.RefreshClockNetwork();
  view_.RefreshCts();
  view_.RefreshRoute();
  view_.RefreshExtract();
  view_.RefreshEco();
  view_.RefreshFinish();
  view_.RefreshGds();
  view_.RefreshSignoff();
  view_.RefreshLog();
  view_.RefreshInspector();
  browser_->Refresh();
  code_editor_view_->Refresh();
  schematic_view_->Refresh();
  physical_view_->Refresh();
  timing_paths_view_->Refresh();
  // A dispatch that changed the physical stage applies the
  // stage's preset (and the matching canvas source) to the
  // Layout subwindow: the stage is judged by its name, so a
  // preset the user picked by hand in the palette survives
  // later refreshes of the same stage.
  const std::string stage_preset = physical_view_->StagePresetName();
  if (!stage_preset.empty() && stage_preset != layout_stage_preset_) {
    physical_view_->ApplyPreset(stage_preset);
  }
  layout_stage_preset_ = stage_preset;
  // floorplan and place ask for no navigation destination
  // (their center flags predate the tab structure): when a
  // physical canvas newly shows, take the user to the Layout
  // tab, once per raising, like a destination would.
  const bool physical_showing = physical_view_->ShowingPhysical();
  if (physical_showing && !physical_was_showing_) {
    ShowSubwindow(kLayoutTab);
  }
  physical_was_showing_ = physical_showing;
  panels_->Refresh();
  RefreshSteps();
  RefreshIssues();
  RefreshHosts();
  RefreshStatusBar();
  RefreshConsole();
  RefreshLogWindow();
}

void MainWindow::RefreshSteps() {
  const StepStatus states[12] = {
      view_.ReadStep(),      view_.ElaborateStep(), view_.GenericStep(),
      view_.SynthesisStep(), view_.FloorplanStep(), view_.PlacementStep(),
      view_.CtsStep(),       view_.RouteStep(),     view_.ExtractStep(),
      view_.FinishStep(),    view_.GdsStep(),       view_.EcoStep()};
  for (int i = 0; i < 12; ++i) {
    step_buttons_[i]->setText(
        QString::fromStdString(StepText(kStepNames[i], states[i])));
  }
  const std::string& checkpoint = view_.CheckpointName();
  checkpoint_label_->setText(QString::fromStdString(
      checkpoint.empty() ? "Checkpoint: none"
                         : "Checkpoint: " + checkpoint));
}

void MainWindow::RefreshIssues() {
  const IssuesModel& issues = view_.Issues();
  issues_header_->setText(
      QString::fromStdString(IssuesHeaderText(issues)));
  subwindows_->setTabText(
      kIssuesTab, QString::fromStdString(IssuesTabText(issues)));
  const std::string signature = IssuesSignature(issues);
  if (signature == issues_signature_) return;
  issues_signature_ = signature;
  issues_table_->setRowCount(
      static_cast<int>(issues.Issues().size()));
  int row = 0;
  for (const GuiIssue& issue : issues.Issues()) {
    issues_table_->setItem(
        row, 0, new QTableWidgetItem(QString::fromStdString(
                     issue.severity)));
    issues_table_->setItem(
        row, 1, new QTableWidgetItem(QString::fromStdString(issue.code)));
    issues_table_->setItem(
        row, 2,
        new QTableWidgetItem(QString::fromStdString(issue.message)));
    issues_table_->setItem(
        row, 3,
        new QTableWidgetItem(
            QString::fromStdString(IssueSourceText(issue))));
    issues_table_->setItem(
        row, 4,
        new QTableWidgetItem(QString::fromStdString(
            IssuesModel::DisplayPath(issue))));
    issues_table_->setItem(
        row, 5,
        new QTableWidgetItem(QString::fromStdString(issue.module)));
    ++row;
  }
}

void MainWindow::RefreshHosts() {
  const PanelsModel& panels = view_.Panels();
  results_host_->setPlainText(
      QString::fromStdString(RenderResultsText(panels)));
  optlog_host_->setPlainText(
      QString::fromStdString(RenderOptLogText(panels)));
  session_host_->setPlainText(
      QString::fromStdString(RenderSessionHost(view_)));
  inspector_->setPlainText(
      QString::fromStdString(view_.Inspector().Text()));
}

void MainWindow::RefreshStatusBar() {
  std::string text = view_.Inspector().Summary();
  if (text.empty()) text = "No selection";
  const IssuesModel& issues = view_.Issues();
  text += " | " + std::to_string(issues.ErrorCount()) + " errors, " +
          std::to_string(issues.WarningCount()) + " warnings";
  if (!view_.Timing().Scenes().empty()) {
    text += " | scenario " + view_.Timing().Scenes().front().scene;
  }
  // U6b: the layout cursor readout, only while the Layout
  // tab is active and a cursor position is known.
  if (cursor_known_ && physical_view_ != nullptr &&
      subwindows_ != nullptr &&
      subwindows_->currentIndex() == kLayoutTab) {
    text += " | cursor " +
            physical_view_->Layout()->CursorText(cursor_x_dbu_,
                                                 cursor_y_dbu_);
  }
  status_label_->setText(QString::fromStdString(text));
}

void MainWindow::RefreshConsole() {
  const std::vector<std::string>& log = view_.EchoLog();
  if (log.empty()) {
    console_->setPlainText("(no commands yet)");
    return;
  }
  std::string text;
  for (const std::string& line : log) {
    text += line;
    text += '\n';
  }
  console_->setPlainText(QString::fromStdString(text));
}

void MainWindow::SubmitEntry() {
  const std::string text = entry_->text().toStdString();
  entry_history_.Add(text);
  view_.DispatchEntry(text);
  entry_->clear();
  Refresh();
}

void MainWindow::RefreshLogWindow() {
  log_rendering_ = true;
  const std::vector<SessionView::LogEntry>& log = view_.Log();
  if (log_filters_dirty_) {
    log_filters_dirty_ = false;
    log_shown_ = 0;
    log_->clear();
  }
  while (log_shown_ < log.size()) {
    const SessionView::LogEntry& entry = log[log_shown_++];
    if (!LogSeverityEnabled(entry.severity)) continue;
    AppendLogLine(entry);
  }
  log_rendering_ = false;
}

void MainWindow::AppendLogLine(const SessionView::LogEntry& entry) {
  QTextCursor cursor(log_->document());
  cursor.movePosition(QTextCursor::End);
  QTextCharFormat format;
  if (entry.severity == "error") {
    format.setForeground(Qt::red);
  } else if (entry.severity == "warning") {
    format.setForeground(QColor(176, 112, 0));
  }
  cursor.setCharFormat(format);
  cursor.insertText(QString::fromStdString("[" + entry.timestamp + "] " +
                                           entry.text + "\n"));
  log_->moveCursor(QTextCursor::End);
}

bool MainWindow::LogSeverityEnabled(const std::string& severity) const {
  if (severity == "error") return log_errors_->isChecked();
  if (severity == "warning") return log_warnings_->isChecked();
  return log_infos_->isChecked();
}

void MainWindow::FindNextLogMatch() {
  const QString needle = log_search_->text();
  if (needle.isEmpty()) return;
  // Search forward from the cursor; wrap to the top when the
  // match is past the end, so Enter keeps cycling through
  // matches.
  if (log_->find(needle)) return;
  QTextCursor cursor(log_->document());
  cursor.movePosition(QTextCursor::Start);
  log_->setTextCursor(cursor);
  log_->find(needle);
}

void MainWindow::SelectBlockNamedInLogLine() {
  if (log_rendering_) return;
  const HierarchyNode* root = view_.Hierarchy().Root();
  if (root == nullptr) return;
  QTextCursor cursor = log_->textCursor();
  cursor.select(QTextCursor::LineUnderCursor);
  const std::string line = cursor.selectedText().toStdString();
  std::string best;
  LongestPathInLine(*root, line, &best);
  if (best.empty()) return;
  if (view_.SelectHierarchyPath(best)) Refresh();
}

}  // namespace eos::ui
