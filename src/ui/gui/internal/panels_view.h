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
// the dock Log (design section 4). Issue location moved with
// the Issues subwindow to IssuesView in U7: this widget keeps
// no LocateIssue and no callbacks. The schematic is not a tab
// here: it lives in the center panel when the diagram level is
// a leaf. Like the rest of this module, the widget uses plain
// callbacks, never Qt signals, so no Q_OBJECT here and no moc
// step is needed.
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

 private:
  SessionView& view_;
  QPlainTextEdit* clocks_ = nullptr;
  QPlainTextEdit* signoff_ = nullptr;
};

}  // namespace eos::ui

#endif  // EOS_UI_GUI_PANELS_VIEW_H_
