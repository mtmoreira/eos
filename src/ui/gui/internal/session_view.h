// gui: the Session subwindow (internal, Qt only).
//
// Replaces the transitional session host (GUI refactor U9): the
// project summary (top, files, scenarios), the stage-record
// presence grid (which of the twelve step records exist, plus
// the Signoff record the host showed), the checkpoint state
// with save/restore buttons, and the ECO closure record
// rendered as the session's ECO diff. The presence grid reads
// exactly the sources the transitional host read (the step
// contracts for Read, Elaborate, Generic synth, and Synthesis;
// the models' Loaded states for the rest), so the grid shows
// the same state the host showed, structured instead of as
// plain text. The ECO section is RenderEcoText, the same
// render the Timing Paths tab shows, so the two agree.
//
// The view uses plain callbacks, never Qt signals of its own:
// no Q_OBJECT here, so no moc step is needed. Tests reach the
// view through the MainWindow::Session() seam.
#ifndef EOS_UI_GUI_SESSION_VIEW_H_
#define EOS_UI_GUI_SESSION_VIEW_H_

#include <QWidget>

#include <functional>
#include <string>
#include <vector>

class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;

namespace eos::ui {

class SessionView;

class SessionStateView : public QWidget {
 public:
  explicit SessionStateView(SessionView& view, QWidget* parent = nullptr);

  // Re-reads the project summary, the presence grid, the
  // checkpoint state, and the ECO section from the session's
  // models. Called by the main window's refresh.
  void Refresh();

  // Called after a checkpoint or restore dispatch: the main
  // window refreshes, so the grid and the checkpoint label
  // show the new state. Unset by default: without it a
  // dispatch only updates this view.
  void SetActionCallback(std::function<void()> callback) {
    action_callback_ = std::move(callback);
  }

  // Dispatches checkpoint/restore through the session view
  // with the given path, refreshes, and runs the action
  // callback. Returns false (and changes nothing) when the
  // dispatch fails; a failed checkpoint or restore leaves
  // the checkpoint name where it was, per the session.
  bool SaveCheckpoint(const std::string& path);
  bool RestoreCheckpoint(const std::string& path);

  // Test seams: the project summary text, the presence grid
  // (row count, the record name and state at a row), the
  // checkpoint label text, and the ECO section text.
  std::string ProjectText() const;
  int RecordCount() const;
  std::string RecordName(int row) const;
  std::string RecordState(int row) const;
  std::string CheckpointText() const;
  std::string EcoText() const;

 private:
  // One presence-grid row: its record name and whether the
  // session holds it, read from the step contracts and the
  // models' Loaded states.
  struct RecordRow {
    std::string name;
    bool present;
  };
  std::vector<RecordRow> BuildRecords() const;
  std::string BuildProjectText() const;
  void RebuildGrid(const std::vector<RecordRow>& rows);

  SessionView& view_;
  std::function<void()> action_callback_;
  QPlainTextEdit* project_text_ = nullptr;
  QTableWidget* records_ = nullptr;
  QLabel* checkpoint_label_ = nullptr;
  QPushButton* checkpoint_button_ = nullptr;
  QPushButton* restore_button_ = nullptr;
  QPlainTextEdit* eco_text_ = nullptr;
  std::vector<RecordRow> rows_;
  std::string signature_;
  bool refreshing_ = false;
};

}  // namespace eos::ui

#endif  // EOS_UI_GUI_SESSION_VIEW_H_
