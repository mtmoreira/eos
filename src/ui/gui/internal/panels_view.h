// gui: the right panels widget (internal, Qt only).
//
// Built only when Qt6 is found at configure time. Since GUI
// refactor U1 the widget is the main window's transitional
// right column: it renders two tabs (Clocks, Signoff) from
// the ClockNetwork, Cts, Signoff, Finish, and Gds models,
// until those tabs move to the Analysis window (U10/U11) and
// the widget is deleted. The other six tabs of the pre-U1
// widget moved: Issues, Sources, Results, Timing, and Opt log
// to the subwindow tabs as transitional hosts, Messages into
// the dock Log (design section 4). The widget also still owns
// LocateIssue, the issue-location path the Issues subwindow's
// table drives. The schematic is not a tab here: it lives in
// the center panel when the diagram level is a leaf. Like the
// rest of this module, the widget uses plain callbacks, never
// Qt signals, so no Q_OBJECT here and no moc step is needed.
#ifndef EOS_UI_GUI_PANELS_VIEW_H_
#define EOS_UI_GUI_PANELS_VIEW_H_

#include <QTabWidget>

#include <functional>
#include <string>

class QPlainTextEdit;

namespace eos::ui {

class SessionView;

class PanelsView : public QTabWidget {
 public:
  explicit PanelsView(SessionView& view, QWidget* parent = nullptr);

  // Re-renders both tabs from the models. Called after any
  // session change, via MainWindow::Refresh.
  void Refresh();

  // Shows one tab by index: 0 Clocks, 1 Signoff. Out-of-range
  // indexes are ignored.
  void ShowTab(int index);

  // Locates an issue: the navigation (select the instance
  // path, descend the diagram, refresh the schematic) is the
  // session's generalized Locate since U2
  // (SessionView::LocateInstance); this widget adds the
  // offending gate's highlight in the center schematic when
  // the level is a leaf, and runs the action callback
  // (MainWindow::Refresh) so the window shows the new state.
  // A path the hierarchy does not hold does nothing.
  void LocateIssue(const std::string& path, const std::string& target);

  // Called after an issue click or a schematic breadcrumb
  // click changes the selection or the level, so the main
  // window can refresh. Unset by default: without it the
  // panels only update their models.
  void SetActionCallback(std::function<void()> callback) {
    on_action_ = std::move(callback);
  }

  // Called when an issue click should highlight a gate in the
  // center schematic. Set by the main window to forward the
  // target to the center view; unset by default, in which
  // case LocateIssue only selects and descends.
  void SetHighlightGateCallback(
      std::function<void(const std::string&)> callback) {
    on_highlight_gate_ = std::move(callback);
  }

 private:
  SessionView& view_;
  QPlainTextEdit* clocks_ = nullptr;
  QPlainTextEdit* signoff_ = nullptr;
  std::function<void()> on_action_;
  std::function<void(const std::string&)> on_highlight_gate_;
};

}  // namespace eos::ui

#endif  // EOS_UI_GUI_PANELS_VIEW_H_
