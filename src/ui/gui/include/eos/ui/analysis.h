// analysis: the GUI's analysis model (L6 interface, Qt-free).
//
// The model the Analysis window reads (GUI refactor U10, design
// sections 2.2, 3.9, and 7): the twelve-step checklist from the
// SessionView step contracts, the signoff-readiness rows, the
// headline KPI snapshot, and the in-session WNS history the
// Summary sparkline draws. The checklist, readiness, and KPI
// snapshots are pure functions of the session's models, computed
// on demand; the WNS history is the model's one piece of state,
// appended when a refresh observes a changed QoR WNS (the worst
// setup slack across the timing model's scenes), so the
// trajectory holds one point per run_timing that moved the
// number. The history is session-local by design (section 7):
// it resets when the timing model unloads, and it is never
// persisted.
#ifndef EOS_UI_ANALYSIS_H_
#define EOS_UI_ANALYSIS_H_

#include <string>
#include <vector>

namespace eos::ui {

class SessionView;
class TimingModel;

// One checklist row: the step's name, whether its contract
// reports Done, and the rendered text, spelled exactly as the
// retired stepper spelled it ("Read: Done", "Read: Pending").
struct AnalysisStepRow {
  std::string name;
  bool done = false;
  std::string text;
};

// One readiness row: the domain, its state, and the measured
// detail behind the state. States are "clean", "failing",
// "violating", "closed", "not closed", "done", "no data", and
// "no engine"; a row never reads clean for work that has not
// run (design section 7's honesty rule).
struct AnalysisReadinessRow {
  std::string domain;
  std::string state;
  std::string detail;
};

// One headline KPI: a label and its rendered value ("no data"
// while the KPI's source model is unloaded).
struct AnalysisKpi {
  std::string label;
  std::string value;
};

class AnalysisModel {
 public:
  // The twelve checklist rows in flow order, read from the
  // session's step contracts: the same names, states, and
  // texts the Design window's stepper showed before U10
  // folded it into this checklist (ruling Q1).
  std::vector<AnalysisStepRow> Checklist(const SessionView& view) const;

  // The readiness rows in display order: Timing, DRC, LVS,
  // Antenna, ECO, Finish, GDS export, Power. Timing is clean
  // exactly when every scene's WNS is >= 0; DRC, LVS, and
  // Antenna read the SignoffModel verdicts; Power always
  // reads "no engine" (EOS has no power engine, section 7).
  std::vector<AnalysisReadinessRow> Readiness(
      const SessionView& view) const;

  // The headline KPIs: WNS, hold WNS, TNS, cells, area, DRC
  // violations, LVS mismatches, fillers. Values are the
  // models' own numbers, formatted as the panels format them.
  std::vector<AnalysisKpi> Kpis(const SessionView& view) const;

  // Records the timing model's current QoR WNS (the minimum
  // setup worst slack across its scenes): appends one history
  // point when the value differs from the last recorded one,
  // and clears the history when the timing model is unloaded
  // (a new design starts a new trajectory). Called on every
  // Analysis refresh, after the session's RefreshTiming has
  // run, so a run_timing is observed exactly once.
  void ObserveTiming(const TimingModel& timing);

  const std::vector<double>& WnsHistory() const { return wns_history_; }

 private:
  std::vector<double> wns_history_;
  bool has_last_wns_ = false;
  double last_wns_ = 0.0;
};

}  // namespace eos::ui

#endif  // EOS_UI_ANALYSIS_H_
