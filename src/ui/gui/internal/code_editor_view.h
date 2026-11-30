// gui: the code editor subwindow (internal, Qt only).
//
// Built only when Qt6 is found at configure time. The editor
// (GUI refactor U3) is a read-only viewer over the session's
// CollateralModel: it follows the hierarchy selection, shows
// the selected block's files as chips, and renders the chosen
// file with Verilog/SDC keyword highlighting. The segmented
// toggle offers RTL/SDC/UPF/Filelist/Tcl with per-kind counts;
// kinds with no files for the block are greyed and carry their
// reason as a tooltip and in the note line. File contents are
// read from disk at display time, using the paths the session
// recorded; a vanished file renders an honest error state.
// No editing, no save, no language server (design section 8:
// "we will elaborate on this editor later, keep it simple").
//
// Like the rest of this module, the view uses plain callbacks,
// never Qt signals of its own: no Q_OBJECT here, so no moc
// step is needed. Tests reach the view through the
// MainWindow::CodeEditor() seam: findChild<CodeEditorView*>
// cannot identify it without a Q_OBJECT meta-object.
#ifndef EOS_UI_GUI_CODE_EDITOR_VIEW_H_
#define EOS_UI_GUI_CODE_EDITOR_VIEW_H_

#include <QWidget>

#include <string>

#include "eos/ui/collateral.h"

class QLabel;
class QPlainTextEdit;
class QPushButton;

namespace eos::ui {

class SessionView;

// The active highlighter. Declared here so the view can track it by
// pointer; defined in code_editor_view.cc.
class CodeHighlighter;

class CodeEditorView : public QWidget {
 public:
  explicit CodeEditorView(SessionView& view, QWidget* parent = nullptr);

  // Re-reads the selection, the toggle, the chips, and the
  // editor text from the session's CollateralModel. Called by
  // the main window's refresh.
  void Refresh();

  // Test seams: the current kind, the current file path, and
  // the editor text.
  CollateralKind CurrentKind() const { return kind_; }
  const std::string& CurrentFile() const { return file_; }
  std::string EditorText() const;
  // Whether a kind's toggle button is enabled, for unit tests.
  bool KindEnabled(CollateralKind kind) const;
  // Selects a kind as if clicked, for unit tests. Ignored when
  // the kind has no files for the current block.
  void SelectKind(CollateralKind kind);
  // Selects a file chip as if clicked, for unit tests. Ignored
  // when the path is not among the current block's files of the
  // current kind.
  void SelectFile(const std::string& path);

 private:
  void RebuildToggle();
  void RebuildChips();
  void LoadEditor();

  // The selected block's module: the hierarchy selection's
  // module, or the collateral top when nothing is selected.
  std::string SelectedModule() const;

  SessionView& view_;
  QLabel* breadcrumb_ = nullptr;
  QLabel* note_ = nullptr;
  QPushButton* kind_buttons_[5] = {nullptr, nullptr, nullptr, nullptr,
                                   nullptr};
  QWidget* chips_row_ = nullptr;
  QPlainTextEdit* editor_ = nullptr;
  // The active highlighter, owned by the editor's document. Tracked
  // directly: findChild cannot tell one QSyntaxHighlighter subclass from
  // another without a Q_OBJECT meta-object on the subclass.
  CodeHighlighter* highlighter_ = nullptr;
  CollateralKind kind_ = CollateralKind::kRtl;
  std::string file_;
};

}  // namespace eos::ui

#endif  // EOS_UI_GUI_CODE_EDITOR_VIEW_H_
