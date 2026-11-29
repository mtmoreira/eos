// gui: the Edit > Find dialog (internal, Qt only).
//
// Built only when Qt6 is found at configure time. The dialog
// is a thin search box over SessionView's FindModel (GUI
// refactor U2): a wildcard pattern, a scope choice (the whole
// design, or the subtree of the current hierarchy selection),
// one checkbox per result kind, and a results list. Activating
// a result hands the entry to the locate callback; the main
// window locates the object through the session's generalized
// Locate and refreshes, so the tree, the schematic, the
// Inspector, and the status bar all show the found object.
// The dialog itself never touches the session's selection.
//
// Like the rest of this module, the dialog uses plain
// callbacks, never Qt signals of its own: no Q_OBJECT here,
// so no moc step is needed. The dialog is modeless and stays
// open across locates, so a user can walk a result list.
#ifndef EOS_UI_GUI_FIND_DIALOG_H_
#define EOS_UI_GUI_FIND_DIALOG_H_

#include <QDialog>

#include <functional>
#include <string>
#include <vector>

#include "eos/ui/find.h"

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QRadioButton;

namespace eos::ui {

class SessionView;

class FindDialog : public QDialog {
 public:
  explicit FindDialog(SessionView& view, QWidget* parent = nullptr);

  // Called when the user activates a result (double-click or
  // Enter on the list). Set by the main window to locate the
  // entry and refresh. Unset by default, in which case
  // activation does nothing.
  void SetLocateCallback(std::function<void(const FindEntry&)> callback) {
    on_locate_ = std::move(callback);
  }

  // Re-runs the search with the dialog's current inputs
  // against the session's current Find index. The index is
  // rebuilt on every window refresh, so re-running after a
  // dispatch searches the new design.
  void RunSearch();

  // Sets the pattern text, as if typed, and re-runs the
  // search.
  void SetPattern(const std::string& pattern);

  // The current result count, for unit tests.
  int ResultCount() const { return static_cast<int>(results_.size()); }

  // Activates a result row, exactly the list's activation
  // path: the locate callback runs with the entry.
  // Out-of-range indexes are ignored.
  void ActivateResult(int index);

 private:
  SessionView& view_;
  QLineEdit* pattern_ = nullptr;
  QRadioButton* scope_all_ = nullptr;
  QRadioButton* scope_subtree_ = nullptr;
  QCheckBox* kind_instances_ = nullptr;
  QCheckBox* kind_nets_ = nullptr;
  QCheckBox* kind_pins_ = nullptr;
  QCheckBox* kind_files_ = nullptr;
  QListWidget* results_list_ = nullptr;
  QLabel* status_ = nullptr;
  std::vector<FindEntry> results_;
  std::function<void(const FindEntry&)> on_locate_;
};

}  // namespace eos::ui

#endif  // EOS_UI_GUI_FIND_DIALOG_H_
