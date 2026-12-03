// analysis: the GUI's analysis model (Qt-free).
//
// See analysis.h. The checklist, readiness, and KPI snapshots
// are computed from the session's models on demand; the WNS
// history is appended by ObserveTiming, which the Analysis
// window calls on every refresh after the session's timing
// refresh has run.
#include "eos/ui/analysis.h"

#include <algorithm>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

#include "eos/ui/eco.h"
#include "eos/ui/finish.h"
#include "eos/ui/gds.h"
#include "eos/ui/gui.h"
#include "eos/ui/signoff.h"
#include "eos/ui/timing.h"

namespace eos::ui {

namespace {

// Parses a payload number token in full; false when the token
// is not one number (the timing payload's "-" placeholders
// land here, and a readiness row must not judge them).
bool ParseNumber(const std::string& token, double* value) {
  if (token.empty()) return false;
  std::istringstream in(token);
  double parsed = 0.0;
  in >> parsed;
  if (in.fail() || !in.eof()) return false;
  *value = parsed;
  return true;
}

// Formats a slack the way the registry payloads do, so the
// snapshot shows exactly the number the query reported (the
// panels' FormatSlack spelling).
std::string FormatNumber(double value) {
  std::ostringstream out;
  out << std::setprecision(10) << value;
  return out.str();
}

// The session's current QoR WNS: the minimum setup worst
// slack across the timing model's scenes, with the scene
// that holds it. False when the model carries no scene with
// a parseable WNS (unloaded, or clocks only).
bool CurrentWns(const TimingModel& timing, double* wns,
                std::string* scene) {
  bool found = false;
  double worst = 0.0;
  std::string worst_scene;
  for (const TimingScene& candidate : timing.Scenes()) {
    double value = 0.0;
    if (!ParseNumber(candidate.worst_slack_ns, &value)) continue;
    if (!found || value < worst) {
      found = true;
      worst = value;
      worst_scene = candidate.scene;
    }
  }
  if (!found) return false;
  *wns = worst;
  *scene = worst_scene;
  return true;
}

}  // namespace

std::vector<AnalysisStepRow> AnalysisModel::Checklist(
    const SessionView& view) const {
  // The twelve steps in flow order, spelled as the retired
  // stepper spelled them (main_window's kStepNames before
  // U10): the three original steps, then one per stage with
  // a step contract, ECO last (state order, not script
  // order; see the F9 design, section 6.1).
  const StepStatus states[12] = {
      view.ReadStep(),      view.ElaborateStep(), view.GenericStep(),
      view.SynthesisStep(), view.FloorplanStep(), view.PlacementStep(),
      view.CtsStep(),       view.RouteStep(),     view.ExtractStep(),
      view.FinishStep(),    view.GdsStep(),       view.EcoStep()};
  const char* names[12] = {"Read",    "Elaborate", "Generic synth",
                           "Synthesis", "Floorplan", "Place",
                           "CTS",     "Route",     "Extract",
                           "Finish",  "GDS export", "ECO"};
  std::vector<AnalysisStepRow> rows;
  for (int i = 0; i < 12; ++i) {
    AnalysisStepRow row;
    row.name = names[i];
    row.done = states[i] == StepStatus::kDone;
    row.text = row.name + (row.done ? ": Done" : ": Pending");
    rows.push_back(row);
  }
  return rows;
}

std::vector<AnalysisReadinessRow> AnalysisModel::Readiness(
    const SessionView& view) const {
  std::vector<AnalysisReadinessRow> rows;
  const auto add = [&rows](const std::string& domain,
                           const std::string& state,
                           const std::string& detail) {
    rows.push_back(AnalysisReadinessRow{domain, state, detail});
  };

  // Timing: clean exactly when every scene's WNS is >= 0
  // (U10 acceptance). A scene whose WNS does not parse is
  // not judged: the row reports no data rather than guessing.
  const TimingModel& timing = view.Timing();
  {
    double wns = 0.0;
    std::string scene;
    bool parseable = timing.Loaded() && !timing.Scenes().empty();
    if (parseable) {
      for (const TimingScene& candidate : timing.Scenes()) {
        double value = 0.0;
        if (!ParseNumber(candidate.worst_slack_ns, &value)) {
          parseable = false;
          break;
        }
      }
    }
    if (!parseable) {
      add("Timing", "no data", "no timing run yet");
    } else {
      CurrentWns(timing, &wns, &scene);
      const std::string detail =
          "WNS " + FormatNumber(wns) + " ns (scene " + scene + ")";
      add("Timing", wns >= 0.0 ? "clean" : "violating", detail);
    }
  }

  // DRC, LVS, Antenna: the SignoffModel verdicts, with the
  // counts behind them. Unloaded verdicts read "no data",
  // never clean (design section 7).
  const SignoffModel& signoff = view.Signoff();
  if (!signoff.Loaded()) {
    add("DRC", "no data", "no signoff run yet");
    add("LVS", "no data", "no signoff run yet");
    add("Antenna", "no data", "no signoff run yet");
  } else {
    std::string stale;
    if (signoff.Stale()) stale = " (stale)";
    add("DRC", signoff.DrcPass() ? "clean" : "failing",
        std::to_string(signoff.DrcViolations()) + " violations in " +
            std::to_string(signoff.DrcCategories()) + " categories" +
            stale);
    if (signoff.LvsSource() == "intree") {
      add("LVS", signoff.LvsPass() ? "clean" : "failing",
          std::to_string(signoff.LvsMismatches()) + " mismatches, " +
              std::to_string(signoff.LvsNetsCompared()) +
              " nets compared, " +
              std::to_string(signoff.LvsPinsCompared()) +
              " pins compared" + stale);
    } else {
      std::string detail;
      for (const SignoffLvsPath& path : signoff.LvsPaths()) {
        if (!detail.empty()) detail += "; ";
        detail += path.path + ": " +
                  std::to_string(path.classes_equivalent) + " of " +
                  std::to_string(path.classes_compared) +
                  " classes equivalent";
      }
      if (detail.empty()) detail = "no comparison paths";
      add("LVS", signoff.LvsPass() ? "clean" : "failing", detail + stale);
    }
    add("Antenna", signoff.AntennaPass() ? "clean" : "failing",
        std::to_string(signoff.AntennaNetViolations()) +
            " net violations, " +
            std::to_string(signoff.AntennaPinViolations()) +
            " pin violations" + stale);
  }

  // ECO: the closure record's own verdict.
  const EcoModel& eco = view.Eco();
  if (!eco.Loaded()) {
    add("ECO", "no data", "no timing closure run yet");
  } else {
    add("ECO", eco.Closed() ? "closed" : "not closed",
        std::to_string(eco.Steps().size()) + " accepted steps, " +
            std::to_string(eco.Iterations()) + " iterations");
  }

  // Finish and GDS export: the two records.
  const FinishModel& finish = view.Finish();
  if (!finish.Loaded()) {
    add("Finish", "no data", "no finish run yet");
  } else {
    add("Finish", "done",
        std::to_string(finish.Fillers()) + " fillers, " +
            std::to_string(finish.GridShapes()) + " grid shapes, " +
            std::to_string(finish.MetalFills()) + " metal fills");
  }
  const GdsModel& gds = view.Gds();
  if (!gds.Loaded()) {
    add("GDS export", "no data", "no GDS exported yet");
  } else {
    add("GDS export", "done",
        gds.Path() + " (" + std::to_string(gds.Size()) + " bytes)");
  }

  // Power: EOS has no power engine (design section 7), so
  // the row names the gap instead of inventing a verdict.
  add("Power", "no engine", "no power engine in EOS");
  return rows;
}

std::vector<AnalysisKpi> AnalysisModel::Kpis(
    const SessionView& view) const {
  std::vector<AnalysisKpi> kpis;
  const auto add = [&kpis](const std::string& label,
                           const std::string& value) {
    kpis.push_back(AnalysisKpi{label, value});
  };
  const TimingModel& timing = view.Timing();
  double wns = 0.0;
  std::string scene;
  if (CurrentWns(timing, &wns, &scene)) {
    add("WNS", FormatNumber(wns) + " ns");
    double hold = 0.0;
    bool hold_found = false;
    double tns = 0.0;
    for (const TimingScene& candidate : timing.Scenes()) {
      double value = 0.0;
      if (ParseNumber(candidate.worst_hold_slack_ns, &value) &&
          (!hold_found || value < hold)) {
        hold_found = true;
        hold = value;
      }
      double negative = 0.0;
      if (ParseNumber(candidate.total_negative_slack_ns, &negative)) {
        tns += negative;
      }
    }
    add("Hold WNS",
        hold_found ? FormatNumber(hold) + " ns" : "no data");
    add("TNS", FormatNumber(tns) + " ns");
  } else {
    add("WNS", "no data");
    add("Hold WNS", "no data");
    add("TNS", "no data");
  }
  if (!timing.QorScenes().empty()) {
    add("Cells", std::to_string(timing.QorScenes().front().cells));
    add("Area", timing.QorScenes().front().area);
  } else {
    add("Cells", "no data");
    add("Area", "no data");
  }
  const SignoffModel& signoff = view.Signoff();
  add("DRC violations",
      signoff.Loaded() ? std::to_string(signoff.DrcViolations())
                       : "no data");
  add("LVS mismatches",
      signoff.Loaded() ? std::to_string(signoff.LvsMismatches())
                       : "no data");
  const FinishModel& finish = view.Finish();
  add("Fillers",
      finish.Loaded() ? std::to_string(finish.Fillers()) : "no data");
  return kpis;
}

void AnalysisModel::ObserveTiming(const TimingModel& timing) {
  double wns = 0.0;
  std::string scene;
  if (!CurrentWns(timing, &wns, &scene)) {
    // No timing to observe: the trajectory belongs to the
    // design that produced it, so an unloaded model (a fresh
    // or cleared session) starts a new one.
    wns_history_.clear();
    has_last_wns_ = false;
    return;
  }
  if (!has_last_wns_ || wns != last_wns_) {
    wns_history_.push_back(wns);
    last_wns_ = wns;
    has_last_wns_ = true;
  }
}

}  // namespace eos::ui
