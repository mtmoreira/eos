// gui: the Timing Paths subwindow (internal, Qt only).
//
// Replaces the transitional Timing host (GUI refactor U5): a
// table of the five closest-to-critical paths from TimingModel
// (worst slack first, across scenes and checks), a per-stage
// delay strip and a slack gauge for the selected path, endpoint
// cross-probe buttons through the shared Locate (U2), and the
// Extraction and ECO sections below, which stay in this tab
// transitionally until U8/U10 move them. The strip draws one
// segment per gap between consecutive capture points, so its
// segment count is the selected path's point count minus one;
// with bottleneck capture off the strip area names the capture
// command instead, and the table still populates from
// TimingModel's worst paths. The table shows at most five rows:
// the payload already caps paths per check per scene, and the
// view keeps the five worst across checks.
//
// Like the rest of this module, the view uses plain callbacks,
// never Qt signals of its own: no Q_OBJECT here, so no moc
// step is needed. Tests reach the view through the
// MainWindow::TimingPaths() seam.
#ifndef EOS_UI_GUI_TIMING_PATHS_VIEW_H_
#define EOS_UI_GUI_TIMING_PATHS_VIEW_H_

#include <QWidget>

#include <functional>
#include <string>
#include <vector>

#include "eos/ui/timing.h"

class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;

namespace eos::ui {

class SessionView;

// One delay-strip segment: the incremental delay of one
// capture point and the pin it arrives at.
class DelayStripWidget : public QWidget {
 public:
  explicit DelayStripWidget(QWidget* parent = nullptr);

  void SetPoints(const std::vector<TimingPathPoint>& points);
  int SegmentCount() const {
    return points_.empty()
               ? 0
               : static_cast<int>(points_.size()) - 1;
  }

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  std::vector<TimingPathPoint> points_;
};

// One slack gauge: the selected path's slack on the scale of
// the table's worst-to-best slack, with a zero tick when zero
// is in range.
class SlackGaugeWidget : public QWidget {
 public:
  explicit SlackGaugeWidget(QWidget* parent = nullptr);

  void SetSlack(double slack_ns, double min_ns, double max_ns,
                bool has_value);
  std::string Text() const;

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  double slack_ns_ = 0.0;
  double min_ns_ = 0.0;
  double max_ns_ = 0.0;
  bool has_value_ = false;
};

class TimingPathsView : public QWidget {
 public:
  explicit TimingPathsView(SessionView& view, QWidget* parent = nullptr);

  // Re-reads the paths table, the strip, the gauge, and the
  // Extraction/ECO text from the session's models. Called by
  // the main window's refresh.
  void Refresh();

  void SetActionCallback(std::function<void()> callback) {
    action_callback_ = std::move(callback);
  }

  // Test seams: the table's row count, the selected row
  // (-1 when none), and selecting a row as if clicked.
  int PathRowCount() const;
  int SelectedRow() const { return selected_row_; }
  void SelectRow(int row);
  // The selected path's strip segment count (points minus
  // one), 0 when no path is selected or it has no points.
  int SelectedStripSegments() const;
  // The state label's text: the capture instruction when
  // capture is off, the no-results text when nothing is
  // loaded, empty otherwise.
  std::string StateText() const;
  std::string GaugeText() const;
  // Whether the endpoint/startpoint locate buttons are
  // enabled for the selected row, and the locate actions
  // themselves (no-ops when disabled).
  bool LocateEndpointEnabled() const;
  bool LocateStartpointEnabled() const;
  void LocateEndpoint();
  void LocateStartpoint();
  // The Extraction + ECO text below the table.
  std::string ExtractEcoText() const;

 private:
  // The five worst paths across scenes and checks, worst
  // slack first. The model already orders worst first per
  // check; the cross-check order is by numeric slack.
  std::vector<const TimingPath*> WorstPaths() const;
  void RebuildTable();
  void RefreshDetail();
  void RefreshButtons();
  // Splits a pin path at its last '/': the instance path and
  // the pin name. False when the pin names no instance.
  static bool SplitPin(const std::string& pin, std::string* instance,
                       std::string* pin_name);
  bool CanLocate(const std::string& pin) const;
  void Locate(const std::string& pin);

  SessionView& view_;
  std::function<void()> action_callback_;
  QLabel* state_label_ = nullptr;
  QTableWidget* table_ = nullptr;
  DelayStripWidget* strip_ = nullptr;
  SlackGaugeWidget* gauge_ = nullptr;
  QPushButton* locate_endpoint_ = nullptr;
  QPushButton* locate_startpoint_ = nullptr;
  QPlainTextEdit* extract_eco_ = nullptr;
  int selected_row_ = -1;
  bool refreshing_ = false;
};

}  // namespace eos::ui

#endif  // EOS_UI_GUI_TIMING_PATHS_VIEW_H_
