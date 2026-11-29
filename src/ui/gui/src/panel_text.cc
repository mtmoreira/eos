// gui: the moved panels' text renderings (Qt only).
#include "panel_text.h"

#include <iomanip>
#include <optional>
#include <sstream>

namespace eos::ui {

// Formats a slack the way the registry payloads do, so the panel
// shows exactly the number the query reported.
std::string FormatSlack(double value) {
  std::ostringstream out;
  out << std::setprecision(10) << value;
  return out.str();
}

std::string RenderSourcesText(const PanelsModel& panels) {
  if (!panels.parsed) return "(no design read yet)";
  std::string out = "Top: " + panels.top + "\n";
  if (!panels.filelist_path.empty()) {
    out += "File list: " + panels.filelist_path + "\n";
    for (const std::string& file : panels.filelist_files) {
      out += "  " + file + "\n";
    }
  } else {
    out += "Verilog: " + panels.verilog_path + "\n";
  }
  return out;
}

std::string RenderResultsText(const PanelsModel& panels) {
  std::string out;
  if (panels.elaborated) {
    out += "Elaborated: cells=" +
           std::to_string(panels.elaborated_cells) +
           " wires=" + std::to_string(panels.elaborated_wires) +
           " depth=" + std::to_string(panels.elaborated_depth) + "\n";
  } else {
    out += "Elaborated: not run yet\n";
  }
  if (panels.generic_run) {
    out += "Generic: script=" + panels.generic_script +
           " before_and=" + std::to_string(panels.generic_before_and) +
           " before_levels=" +
           std::to_string(panels.generic_before_levels) +
           " after_and=" + std::to_string(panels.generic_after_and) +
           " after_levels=" + std::to_string(panels.generic_after_levels) +
           " saved_and=" + std::to_string(panels.SavedAnd()) +
           " saved_levels=" + std::to_string(panels.SavedLevels()) + "\n";
    out += "Generic netlist: " + panels.generic_verilog + "\n";
  } else {
    out += "Generic: not run yet\n";
  }
  if (!panels.live_stats.Empty()) {
    out += "Live cell types (" +
           std::string(panels.generic_run ? "generic netlist"
                                          : "elaborated design") +
           "): module=" + panels.live_stats.Module() +
           " cells=" + std::to_string(panels.live_stats.Cells()) +
           " wires=" + std::to_string(panels.live_stats.Wires()) +
           " depth=" + std::to_string(panels.live_stats.Depth()) +
           " sequential=" + std::to_string(panels.live_stats.Sequential()) +
           "\n";
    for (const PanelCellType& type : panels.live_stats.Types()) {
      out += "  " + type.type + ": " + std::to_string(type.count) + "\n";
    }
  } else if (panels.elaborated) {
    out += "Live cell types: unavailable\n";
  }
  // Mapped synthesis (full-flow GUI unit F1): the synth_map
  // record, the loop record, and the equivalence verdict, from
  // the synth_summary query. Each section names its own "not
  // run yet" state instead of hiding, so the panel never looks
  // like a mapped design when the stage has not run.
  const MappedSynthModel& mapped = panels.mapped_synth;
  if (!mapped.Empty()) {
    out += "Mapped: target=" + mapped.Target() +
           " cells=" + std::to_string(mapped.Cells());
    if (mapped.Judged()) {
      out += " worst slack=" + FormatSlack(mapped.WorstSlackNs()) +
             " ns, TNS=" + FormatSlack(mapped.TnsNs()) + " ns";
    } else {
      out += " worst slack=n/a, TNS=n/a";
    }
    out += "\n";
    for (const PanelCellType& type : mapped.Types()) {
      out += "  " + type.type + ": " + std::to_string(type.count) + "\n";
    }
    if (mapped.OptRun()) {
      out += "Loop: winner=" + mapped.OptWinner() +
             " iterations=" +
             std::to_string(mapped.OptIterations()) +
             " cells=" + std::to_string(mapped.OptCells()) +
             " worst slack=" + FormatSlack(mapped.OptWorstSlackNs()) +
             " ns, TNS=" + FormatSlack(mapped.OptTnsNs()) + " ns\n";
      for (const PanelCellType& type : mapped.OptTypes()) {
        out += "  " + type.type + ": " + std::to_string(type.count) +
               "\n";
      }
    } else {
      out += "Loop: not run yet\n";
    }
    if (mapped.EquivRun()) {
      out += "Equivalence: " + mapped.EquivVerdict() + "\n";
    } else {
      out += "Equivalence: not run yet\n";
    }
  } else if (panels.elaborated) {
    out += "Mapped: not run yet\n";
  }
  return out;
}

std::string RenderOptLogText(const PanelsModel& panels) {
  if (!panels.generic_run) return "(generic synthesis not run yet)";
  std::string out = "Script: " + panels.generic_script + "\n";
  out += "Before: " + std::to_string(panels.generic_before_and) +
         " ANDs, " + std::to_string(panels.generic_before_levels) +
         " levels\n";
  out += "After: " + std::to_string(panels.generic_after_and) +
         " ANDs, " + std::to_string(panels.generic_after_levels) +
         " levels\n";
  out += "Saved: " + std::to_string(panels.SavedAnd()) + " ANDs, " +
         std::to_string(panels.SavedLevels()) + " levels\n";
  out += "Verilog: " + panels.generic_verilog + "\n";
  return out;
}

std::string RenderTimingText(const TimingModel& timing) {
  if (!timing.Loaded()) {
    return "(no timing results yet: run eos::run_timing first)";
  }
  std::string out;
  for (const TimingScene& scene : timing.Scenes()) {
    out += "Scene " + scene.scene + " (" + scene.mode + "/" +
           scene.corner + "/" + scene.parasitics + "): worst slack " +
           scene.worst_slack_ns + " ns, TNS " +
           scene.total_negative_slack_ns + " ns, worst hold slack " +
           scene.worst_hold_slack_ns + " ns, hold TNS " +
           scene.total_negative_hold_slack_ns + " ns\n";
    out += "  max_transition: worst " + scene.max_transition_ns +
           " ns, " +
           std::to_string(scene.max_transition_violations) +
           " violations; max_capacitance: worst " +
           scene.max_capacitance_pf + " pF, " +
           std::to_string(scene.max_capacitance_violations) +
           " violations; max_fanout: worst " + scene.max_fanout +
           ", " + std::to_string(scene.max_fanout_violations) +
           " violations\n";
  }
  if (!timing.Clocks().empty() || !timing.GeneratedClocks().empty() ||
      !timing.BindClocks().empty()) {
    out += "Clocks:\n";
    for (const TimingClock& clock : timing.Clocks()) {
      const std::string period =
          clock.period == "-" ? "-" : clock.period + " ns";
      const std::string waveform =
          (clock.rise == "-" || clock.fall == "-")
              ? "-"
              : "{" + clock.rise + " " + clock.fall + "}";
      out += "  " + clock.name + ": period " + period +
             ", waveform " + waveform + ", attrs " + clock.attrs +
             ", skew " + clock.skew + ", sources " + clock.sources +
             "\n";
    }
    for (const TimingGeneratedClock& gen : timing.GeneratedClocks()) {
      out += "  " + gen.name + " (generated): master " +
             gen.master_clock + ", master source " + gen.master_source +
             ", modification " + gen.modification + ", sources " +
             gen.sources + "\n";
    }
    for (const TimingBindClock& bind : timing.BindClocks()) {
      out += "  " + bind.name + " (construction record, no period): " +
             bind.target + "\n";
    }
  } else {
    out += "Clocks: none defined\n";
  }
  out += "Worst violators:\n";
  for (const TimingViolator& row : timing.Violators()) {
    out += "  " + row.scene + " " + row.klass + ": violator " +
           row.violator + ", slack " + row.slack + ", cost " +
           row.cost + ", weight 1, violations " +
           std::to_string(row.violations);
    if (!row.has_limit) out += " (no limit defined)";
    out += "\n";
  }
  bool any_paths = false;
  for (const TimingPath& path : timing.Paths()) {
    if (!any_paths) {
      out += "Worst paths:\n";
      any_paths = true;
    }
    out += "  " + path.scene + " " + path.check + ": " +
           path.endpoint + " from " + path.startpoint + ", slack " +
           path.slack + " ns, arrival " + path.arrival +
           " ns, required " + path.required + " ns\n";
  }
  if (!any_paths) out += "Worst paths: none\n";
  out += "Coverage:\n";
  for (const TimingCoverageTotal& total : timing.CoverageTotals()) {
    out += "  " + total.scene + ": " +
           std::to_string(total.checks) + " checks, " +
           std::to_string(total.tested) + " tested, " +
           std::to_string(total.untested) + " untested\n";
    for (const TimingCoverageType& type : timing.CoverageTypes()) {
      if (type.scene != total.scene) continue;
      out += "    " + type.type + ": " +
             std::to_string(type.tested) + " tested, " +
             std::to_string(type.untested) + " untested (" +
             type.percent + "%)\n";
    }
  }
  out += "QoR:\n";
  for (const TimingQor& qor : timing.QorScenes()) {
    out += "  " + qor.scene + ": cells " +
           std::to_string(qor.cells) + ", area " + qor.area +
           ", compile CPU " + qor.compile_cpu_s + " s\n";
    out += "    setup: union TNS " + qor.union_tns + " ns (" +
           std::to_string(qor.union_endpoints) +
           " endpoints), every-group TNS " + qor.every_group_tns +
           " ns (" + std::to_string(qor.every_group_endpoints) +
           " endpoints)\n";
    out += "    hold: union TNS " + qor.hold_union_tns + " ns (" +
           std::to_string(qor.hold_union_endpoints) +
           " endpoints), every-group TNS " +
           qor.hold_every_group_tns + " ns (" +
           std::to_string(qor.hold_every_group_endpoints) +
           " endpoints)\n";
    for (const TimingQorGroup& group : timing.QorGroups()) {
      if (group.scene != qor.scene) continue;
      out += "    group " + group.group + " (" + group.check +
             "): WNS " + group.wns + " ns, TNS " + group.tns +
             " ns, " + std::to_string(group.violating_paths) +
             " violating paths\n";
    }
    for (const TimingQorCell& cell : timing.QorCells()) {
      if (cell.scene != qor.scene) continue;
      out += "    cell " + cell.cell + ": " +
             std::to_string(cell.count) + ", area " + cell.area + "\n";
    }
    for (const TimingQorDrc& drc : timing.QorDrcs()) {
      if (drc.scene != qor.scene) continue;
      out += "    " + drc.drc + ": " +
             std::to_string(drc.violations) + " violations, worst slack " +
             drc.worst_slack + "\n";
    }
  }
  return out;
}

// The Timing tab's Extraction section (full-flow GUI unit
// F7): the recorded extract run under the per-scene timing
// lines it pairs, in its own labeled block so the section
// stands on its own rather than joining the blocks (the F5
// shape). Counts are the record's. A run whose STA leg could
// not analyze shows its unavailable statement verbatim
// instead of a slack line. The comparison lines pair the
// estimated and extracted worst slacks per (mode, corner);
// when no pair has run yet the section says so, so the panel
// never implies a comparison that has not run. The word is
// "extracted", never a signoff word: the mock model's values
// are invented fixture values.
std::string RenderExtractText(const ExtractModel& model) {
  if (!model.Loaded()) return "";
  std::string out = "\nExtraction (post-route):\n";
  out += "  nets " + std::to_string(model.Nets()) + ", RSEGs " +
         std::to_string(model.Rsegs()) + ", capacitance nodes " +
         std::to_string(model.CapNodes()) +
         ", coupling segments " + std::to_string(model.CcSegs()) +
         "\n";
  out += "  SPEF: " + model.SpefPath() + "\n";
  out += "  model: " + model.ModelPath() + "\n";
  for (const ExtractSlack& slack : model.Slacks()) {
    out += "  post-route estimated worst slack (" + slack.scene +
           "): " + FormatSlack(slack.worst_slack_ns) + " ns\n";
  }
  if (!model.StaNote().empty()) {
    out += "  " + model.StaNote() + "\n";
  }
  if (model.Compares().empty()) {
    out += "  extracted comparison: not run yet (create the "
           "extracted scenario, set_spef, and run_timing)\n";
  }
  for (const ExtractCompare& compare : model.Compares()) {
    out += "  " + compare.mode + "/" + compare.corner +
           ": estimated " +
           FormatSlack(compare.estimated_worst_slack_ns) +
           " ns (scene " + compare.estimate_scene +
           ") vs extracted " +
           FormatSlack(compare.extracted_worst_slack_ns) +
           " ns (scene " + compare.extracted_scene + "); hold " +
           FormatSlack(compare.estimated_worst_hold_slack_ns) +
           " ns vs " +
           FormatSlack(compare.extracted_worst_hold_slack_ns) +
           " ns\n";
  }
  return out;
}

// Formats one ECO scene metric the way the tab's other slack
// lines format theirs, with the payload's own word for a
// metric the analysis did not produce.
std::string FormatEcoMetric(const std::optional<double>& value) {
  if (!value.has_value()) return "none";
  return FormatSlack(*value);
}

std::string RenderEcoText(const EcoModel& model) {
  if (!model.Loaded()) return "";
  std::string out = "\nECO (timing closure):\n";
  out += std::string("  ") + (model.Closed() ? "closed" : "not closed") +
         ", iterations " + std::to_string(model.Iterations()) + " of " +
         std::to_string(model.MaxIterations()) + ", candidates tried " +
         std::to_string(model.CandidatesTried()) + ", rejected " +
         std::to_string(model.CandidatesRejected()) + ", skipped stale " +
         std::to_string(model.CandidatesSkippedStale()) +
         ", skipped memory " +
         std::to_string(model.CandidatesSkippedMemory()) + "\n";
  for (const EcoSceneLine& scene : model.Scenes()) {
    out += "  " + scene.name + ": worst slack " +
           FormatEcoMetric(scene.initial_worst_slack_ns) + " ns -> " +
           FormatEcoMetric(scene.worst_slack_ns) + " ns; worst hold slack " +
           FormatEcoMetric(scene.initial_worst_hold_slack_ns) + " ns -> " +
           FormatEcoMetric(scene.worst_hold_slack_ns) + " ns\n";
  }
  if (model.Steps().empty()) {
    out += "  no edits were accepted\n";
  } else {
    out += "  accepted edits:\n";
    for (const std::string& step : model.Steps()) {
      out += "    " + step + "\n";
    }
  }
  out += "  stop reason: " + model.StopReason() + "\n";
  return out;
}

}  // namespace eos::ui
