// gui: SessionView over the command registry (L6 interface).
#include "eos/ui/gui.h"

#include <ctime>
#include <string>
#include <vector>

namespace eos::ui {

namespace {

// Quotes one echo argument for display when it needs it: empty, or
// containing whitespace, a double quote, or a backslash. This is
// display quoting for the console log only; command entry parsing
// (unit U6) owns real replay quoting.
std::string QuoteArg(const std::string& arg) {
  bool needs = arg.empty();
  for (char c : arg) {
    if (c == ' ' || c == '\t' || c == '"' || c == '\\') needs = true;
  }
  if (!needs) return arg;
  std::string out = "\"";
  for (char c : arg) {
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  out += '"';
  return out;
}

// The local time as "%H:%M:%S" for a log entry.
std::string LogTimestamp() {
  const std::time_t now = std::time(nullptr);
  std::tm local{};
  localtime_r(&now, &local);
  char buffer[16];
  std::strftime(buffer, sizeof(buffer), "%H:%M:%S", &local);
  return buffer;
}

// The severity of one engine log line, by its Yosys prefix:
// log_error writes "ERROR: ", log_warning writes "Warning: ",
// and every other line is informational. The prefix may sit
// after a time or source location, so this is a substring
// match, not an anchor: an informational line never carries
// either literal.
std::string ClassifyLogLine(const std::string& line) {
  if (line.find("ERROR:") != std::string::npos) return "error";
  if (line.find("Warning:") != std::string::npos) return "warning";
  return "info";
}

// Appends one result payload to the log, one info entry per
// payload line. A payload is key=value lines; a trailing
// newline leaves no empty line behind, and an empty payload
// appends nothing. The payload is command output: it belongs
// in the log window, never in the console transcript (see
// Dispatch), so the transcript stays one echo line plus one
// outcome line per command.
void AppendPayloadToLog(std::vector<SessionView::LogEntry>& log,
                        const std::string& payload) {
  const std::string timestamp = LogTimestamp();
  std::size_t i = 0;
  const std::size_t n = payload.size();
  while (i < n) {
    std::size_t j = payload.find('\n', i);
    if (j == std::string::npos) j = n;
    if (j > i) {
      log.push_back(SessionView::LogEntry{timestamp, "info",
                                          payload.substr(i, j - i)});
    }
    i = j + 1;
  }
}

// True when the session constraint set holds any clock row:
// an SDC clock row, a generated clock, or a bind_clock
// construction record. Mirrors the registry's clocks-only
// timing_summary gate (clock-network design section 2.7): the
// Timing panel keeps its model for a clocks-only summary
// instead of clearing it.
bool SessionHasClockRows(const CommandContext& context) {
  for (const db::Constraint& constraint :
       context.project.constraints.all()) {
    if (constraint.kind == db::ConstraintKind::kClock ||
        constraint.kind == db::ConstraintKind::kGeneratedClock) {
      return true;
    }
  }
  return false;
}

// The timing inputs as one string: everything the timing
// model shows depends on. A refresh whose key matches the
// last build skips the query, so a plain refresh never pays
// for fresh STA sessions. The key covers the last run's
// results (the summary and violators), the constraint set
// (the clock table), the synthesis CPU record (the QoR
// compile time), and the design source plus active scenarios
// (the paths, coverage, and QoR rows the query re-derives).
// A design source swapped without a new run keeps the last
// run's model, self-consistently, until run_timing runs
// again.
std::string TimingKey(const CommandContext& context) {
  std::string key;
  const auto add = [&key](const std::string& part) {
    key += part;
    key += '|';
  };
  add(context.timing.verilog_path);
  add(context.timing.top_cell);
  add(context.timing.sdc_path);
  add(context.timing.spef_path);
  add(context.timing.odb.has_value() ? "odb" : "verilog");
  for (const auto& entry : context.timing.liberty_by_corner) {
    add(entry.first + "=" + entry.second);
  }
  for (const db::Scenario* scenario :
       context.project.scenarios.ActiveScenarios()) {
    add(scenario->name + "/" + scenario->mode + "/" +
        scenario->corner + "/" +
        (scenario->parasitics == db::ParasiticsLevel::kExtracted
             ? "extracted"
             : "estimate"));
  }
  for (const db::Constraint& constraint :
       context.project.constraints.all()) {
    std::string row = std::to_string(
                          static_cast<int>(constraint.kind)) +
                      "," + constraint.name + "," +
                      constraint.target_spec + "," +
                      std::to_string(
                          static_cast<int>(constraint.status));
    for (const auto& param : constraint.params) {
      row += "," + param.first + "=" + param.second;
    }
    add(row);
  }
  add(context.timing.bottleneck_capture ? "capture" : "nocapture");
  add(context.timing.last_capture_enabled ? "captured" : "notcaptured");
  add(std::to_string(context.synth.mapped_cpu_s));
  add(std::to_string(context.synth.opt_cpu_s));
  const auto add_check = [&add](const analysis::ElectricalCheck& check) {
    add(check.worst_pin + "," + std::to_string(check.worst_value) +
        "," + std::to_string(check.worst_limit) + "," +
        std::to_string(check.worst_slack) + "," +
        std::to_string(check.violation_count) + "," +
        (check.has_limit ? "limit" : "nolimit"));
  };
  const auto add_violators = [&add](
      const std::vector<analysis::ElectricalViolation>& violators) {
    for (const analysis::ElectricalViolation& violation : violators) {
      add(violation.pin + "," + std::to_string(violation.value) + "," +
          std::to_string(violation.limit) + "," +
          std::to_string(violation.slack));
    }
  };
  const auto add_endpoints = [&add](
      const std::vector<analysis::EndpointSlack>& endpoints) {
    for (const analysis::EndpointSlack& endpoint : endpoints) {
      add(endpoint.pin + "," + std::to_string(endpoint.slack_ns));
    }
  };
  for (const analysis::SceneResult& result :
       context.timing.last_results) {
    add(result.scenario.name + "/" + result.scenario.mode + "/" +
        result.scenario.corner + "/" +
        (result.scenario.parasitics == db::ParasiticsLevel::kExtracted
             ? "extracted"
             : "estimate"));
    for (const auto& metric : result.metrics) {
      add(metric.first + "=" + std::to_string(metric.second.value));
    }
    add_endpoints(result.setup_violating_endpoints);
    add_endpoints(result.hold_violating_endpoints);
    add_check(result.max_transition_check);
    add_check(result.max_capacitance_check);
    add_check(result.max_fanout_check);
    add_violators(result.max_transition_violators);
    add_violators(result.max_capacitance_violators);
    add_violators(result.max_fanout_violators);
  }
  return key;
}

// Records a failed refresh in the Messages log. The model keeps its
// last good state (the caller does not clear it): a failed refresh
// never blanks a panel. A failed query logs "<command>: EOS <diag>:
// <message>"; a malformed payload logs "<command>: refresh failed:
// malformed payload". The guarded form is for refreshes whose stage
// guard already passed: the model can exist, so the failure is
// never the not-run-yet state and always logs. Since GUI refactor
// U1 the note also lands in the log window's entries as an error
// line: the Messages panel merged into the dock Log, so a refresh
// failure is visible where the user reads output. (Dispatch
// failures already reach the log directly in Dispatch.)
void NoteRefreshFailure(std::vector<std::string>& messages,
                        std::vector<SessionView::LogEntry>& log,
                        const std::string& command,
                        const CommandResult& result) {
  std::string text;
  if (!result.ok) {
    text = command + ": EOS " + DiagName(result.diag) + ": " +
           result.message;
  } else {
    text = command + ": refresh failed: malformed payload";
  }
  messages.push_back(text);
  log.push_back(SessionView::LogEntry{LogTimestamp(), "error", text});
}

// The unguarded form, for refreshes with no stage gate (floorplan,
// placement, signoff, mapped synthesis): a failed query on an
// empty model is the not-run-yet state and stays silent, while a
// failed query on a populated model and any malformed payload log.
void NoteUnguardedRefreshFailure(
    std::vector<std::string>& messages,
    std::vector<SessionView::LogEntry>& log, const std::string& command,
    const CommandResult& result, bool model_empty) {
  if (!result.ok && model_empty) return;
  NoteRefreshFailure(messages, log, command, result);
}

}  // namespace

std::string SessionView::EchoLine(const std::string& name,
                                  const std::vector<std::string>& args) {
  std::string line = "eos::" + name;
  for (const std::string& arg : args) {
    line += ' ';
    line += QuoteArg(arg);
  }
  return line;
}

// Where a command's results live, by name. Timing commands
// (run_timing, the timing reports, the check-specific reports,
// timing_summary, check_timing) go to the Timing tab, whose
// model renders them; the remaining report commands go to the
// Results tab; synth_map and synth_opt go to the Results tab's
// mapped synthesis section, synth_generic to the Opt log, and
// the hierarchy queries to the center views. The floorplan
// command is not here: the center_floorplan_ flag already
// takes the user to the canvas.
static SessionView::ResultDestination NavigationForCommand(
    const std::string& name) {
  using Destination = SessionView::ResultDestination;
  if (name == "elaborate") return Destination::kSynthesis;
  if (name == "synth_generic") return Destination::kOptLog;
  if (name == "synth_map" || name == "synth_opt" ||
      name == "synth_summary" || name == "synth_stats" ||
      name == "check_equivalence") {
    return Destination::kResults;
  }
  if (name == "synth_hierarchy" || name == "synth_blocks" ||
      name == "synth_schematic") {
    return Destination::kCenter;
  }
  if (name == "synth_issues") return Destination::kIssues;
  if (name == "read_verilog" || name == "read_filelist") {
    return Destination::kSources;
  }
  if (name == "run_timing" || name == "report_timing" ||
      name == "report_global_timing" || name == "report_global_slack" ||
      name == "report_min_period" || name == "report_min_pulse_width" ||
      name == "report_clock_gating_check" || name == "timing_summary" ||
      name == "check_timing") {
    return Destination::kTiming;
  }
  if (name == "cts") return Destination::kClocks;
  if (name == "route") return Destination::kCenter;
  if (name == "extract_parasitics") return Destination::kTiming;
  if (name == "close_timing") return Destination::kTiming;
  if (name == "finish" || name == "write_gds") {
    return Destination::kGds;
  }
  if (name == "signoff_summary") return Destination::kSignoff;
  if (name == "report_clock" || name == "report_constraint" ||
      name == "report_analysis_coverage" || name == "report_qor" ||
      name == "report_bottleneck") {
    return Destination::kResults;
  }
  return Destination::kNone;
}

CommandResult SessionView::Dispatch(const std::string& name,
                                    const std::vector<std::string>& args) {
  const std::string line = EchoLine(name, args);
  echo_.push_back(line);
  log_.push_back(LogEntry{LogTimestamp(), "info", line});
  CommandResult result = registry_.Dispatch(context_, name, args);
  if (!result.ok) {
    const std::string error = line + ": EOS " + DiagName(result.diag) +
                              ": " + result.message;
    messages_.push_back(error);
    echo_.push_back(error);
    log_.push_back(LogEntry{LogTimestamp(), "error", error});
  } else {
    // A command's output goes to the log window, shown and
    // saved there, never to the console transcript: the
    // transcript keeps the echo line plus one outcome line,
    // "ok" on success, so a long report never floods the
    // console the command was typed in.
    AppendPayloadToLog(log_, result.payload);
    echo_.push_back("ok");
    // A successful command asks the window to take the user to
    // its results, once, on the next refresh.
    pending_navigation_ = NavigationForCommand(name);
    if (name == "checkpoint" || name == "restore") {
      if (args.size() == 1) checkpoint_ = args[0];
      if (name == "restore") {
        // restore resets the design: the ODB-backed models hold
        // the old design, so clear them rather than keep a stale
        // model the next refresh would fail to replace and log
        // about on every cycle. The signoff model does not
        // clear: it renders the recorded verdicts, which need
        // no live design.
        floorplan_.Clear();
        placement_.Clear();
        cts_.Clear();
        route_.Clear();
        extract_.Clear();
        finish_.Clear();
        gds_.Clear();
        eco_.Clear();
        gds_key_.clear();
      }
    } else if (name == "close_design") {
      checkpoint_.clear();
      center_floorplan_ = false;
      center_placement_ = false;
      center_route_ = false;
      center_gds_ = false;
      floorplan_.Clear();
      placement_.Clear();
      cts_.Clear();
      route_.Clear();
      extract_.Clear();
      finish_.Clear();
      gds_.Clear();
      eco_.Clear();
      gds_key_.clear();
    } else if (name == "floorplan") {
      // A successful floorplan takes the user to the
      // floorplan canvas: the center shows it on the next
      // refresh, once the model loads. Only one center canvas
      // shows at a time, so this clears the placement and
      // routing flags.
      center_floorplan_ = true;
      center_placement_ = false;
      center_route_ = false;
      center_gds_ = false;
    } else if (name == "place") {
      // A successful place takes the user to the placement
      // canvas: the center shows it on the next refresh, once
      // the model loads. It wins over the floorplan canvas
      // while the placement model is loaded (see
      // CenterView::Refresh); it also clears the routing flag,
      // so a re-place after route shows the new placement.
      center_placement_ = true;
      center_floorplan_ = false;
      center_route_ = false;
      center_gds_ = false;
    } else if (name == "route") {
      // A successful route takes the user to the routing
      // canvas: the center shows it on the next refresh, once
      // the model loads. It wins over the placement canvas
      // while the route model is loaded (see
      // CenterView::Refresh); the kCenter navigation the
      // command asks for clears the floorplan and placement
      // flags on that refresh, and this clears them here too
      // so the view is consistent even without a window.
      center_route_ = true;
      center_floorplan_ = false;
      center_placement_ = false;
      center_gds_ = false;
    } else if (name == "finish" || name == "write_gds") {
      // A successful finish or export takes the user to the
      // GDS canvas: the center shows it on the next refresh,
      // once the model loads. It wins over the routing
      // canvas while the GDS model is loaded (see
      // CenterView::Refresh); the kGds navigation the
      // command asks for clears the other center flags on
      // that refresh, and this clears them here too so the
      // view is consistent even without a window.
      center_gds_ = true;
      center_floorplan_ = false;
      center_placement_ = false;
      center_route_ = false;
    }
  }
  if (result.ok && (name == "read_verilog" || name == "read_filelist" ||
                    name == "elaborate" || name == "synth_generic" ||
                    name == "synth_map")) {
    // A design-changing command: the issues the last refresh
    // built describe the old design, so the next refresh
    // re-runs the check.
    issues_key_.clear();
  }
  return result;
}

CommandResult SessionView::DispatchEntry(const std::string& line) {
  const std::vector<std::string> segments =
      SplitConsoleSegments(line, registry_.Names());
  CommandResult aggregate = CommandResult::Ok("");
  bool saw_failure = false;
  for (const std::string& segment : segments) {
    const ConsoleLine parsed = ParseConsoleLine(segment);
    if (!parsed.ok) {
      const std::string error =
          segment + ": EOS " + DiagName(Diag::kInvalidCommand) + ": " +
          parsed.error;
      echo_.push_back(segment);
      log_.push_back(LogEntry{LogTimestamp(), "info", segment});
      messages_.push_back(error);
      echo_.push_back(error);
      log_.push_back(LogEntry{LogTimestamp(), "error", error});
      if (!saw_failure) {
        aggregate =
            CommandResult::Fail(Diag::kInvalidCommand, parsed.error);
        saw_failure = true;
      }
      continue;
    }
    if (parsed.name.empty()) continue;
    // Feed the shared interactive history before dispatch, so a
    // command is recallable in the terminal REPL even when the
    // registry rejects it. Blank, comment, and malformed lines
    // never reach here.
    if (history_sink_) history_sink_(EchoLine(parsed.name, parsed.args));
    CommandResult result = Dispatch(parsed.name, parsed.args);
    if (!result.ok) {
      if (!saw_failure) {
        aggregate = result;
        saw_failure = true;
      }
    } else if (!saw_failure) {
      aggregate = result;
    }
  }
  return aggregate;
}

void SessionView::RefreshHierarchy() {
  if (!context_.synth.elaborated) {
    hierarchy_.Clear();
    selection_.Clear();
    return;
  }
  const CommandResult result =
      registry_.Dispatch(context_, "synth_hierarchy", {});
  if (!result.ok || !hierarchy_.LoadPayload(result.payload)) {
    NoteRefreshFailure(messages_, log_, "synth_hierarchy", result);
    return;
  }
  // The hierarchy model clears a selection the new tree no
  // longer contains; the shared selection follows it, so no
  // view keeps highlighting an instance that is gone.
  if (!selection_.Empty() &&
      hierarchy_.Find(selection_.Current().path) == nullptr &&
      !selection_.Current().path.empty()) {
    selection_.Clear();
  }
}

void SessionView::RefreshInspector() {
  inspector_.Build(selection_.Current(), hierarchy_);
}

void SessionView::RefreshFind() {
  find_.Build(hierarchy_, diagram_, diagram_level_, schematic_, panels_);
}

bool SessionView::LocateInstance(const std::string& path) {
  if (!SelectHierarchyPath(path)) return false;
  if (!SetDiagramLevel(path)) return false;
  // Locating navigates the hierarchy: it clears the floorplan
  // and route stages, so the center shows the schematic the
  // object belongs to. (The pre-U2 PanelsView::LocateIssue
  // sequence, unchanged.)
  ShowFloorplan(false);
  ShowRoute(false);
  ShowGds(false);
  RefreshSchematic();
  return true;
}

bool SessionView::LocateNet(const std::string& level_path,
                            const std::string& net) {
  if (!level_path.empty() && !LocateInstance(level_path)) return false;
  selection_.SelectNet(net);
  return true;
}

bool SessionView::LocatePin(const std::string& path,
                            const std::string& pin) {
  if (!LocateInstance(path)) return false;
  selection_.SelectPin(path, pin);
  return true;
}

void SessionView::RefreshDiagram() {
  if (!context_.synth.elaborated || hierarchy_.Empty()) {
    diagram_.Clear();
    diagram_level_.clear();
    return;
  }
  if (diagram_level_.empty() ||
      hierarchy_.Find(diagram_level_) == nullptr) {
    diagram_level_ = hierarchy_.Root()->path;
  }
  const HierarchyNode* node = hierarchy_.Find(diagram_level_);
  if (node == nullptr) {
    diagram_.Clear();
    return;
  }
  const CommandResult result =
      registry_.Dispatch(context_, "synth_blocks", {node->module});
  if (!result.ok || !diagram_.LoadPayload(result.payload)) {
    NoteRefreshFailure(messages_, log_, "synth_blocks", result);
  }
}

void SessionView::RefreshSchematic() {
  if (!context_.synth.elaborated || hierarchy_.Empty()) {
    schematic_.Clear();
    diagram_level_.clear();
    return;
  }
  if (diagram_level_.empty() ||
      hierarchy_.Find(diagram_level_) == nullptr) {
    diagram_level_ = hierarchy_.Root()->path;
  }
  const HierarchyNode* node = hierarchy_.Find(diagram_level_);
  if (node == nullptr || !node->children.empty()) {
    schematic_.Clear();
    return;
  }
  const CommandResult result =
      registry_.Dispatch(context_, "synth_schematic", {node->module});
  if (!result.ok || !schematic_.LoadPayload(result.payload)) {
    NoteRefreshFailure(messages_, log_, "synth_schematic", result);
  }
}

void SessionView::RefreshPanels() {
  panels_.Clear();
  if (!context_.synth.parsed) return;
  panels_.parsed = true;
  panels_.top = context_.synth.top_cell;
  panels_.verilog_path = context_.synth.verilog_path;
  panels_.filelist_path = context_.synth.filelist_path;
  panels_.filelist_files = context_.synth.filelist_files;
  if (!context_.synth.elaborated) return;
  panels_.elaborated = true;
  panels_.elaborated_cells = context_.synth.elaborated_cells;
  panels_.elaborated_wires = context_.synth.elaborated_wires;
  panels_.elaborated_depth = context_.synth.elaborated_depth;
  if (context_.synth.generic_optimized) {
    panels_.generic_run = true;
    panels_.generic_script = context_.synth.generic_script;
    panels_.generic_before_and = context_.synth.generic_before_and;
    panels_.generic_before_levels = context_.synth.generic_before_levels;
    panels_.generic_after_and = context_.synth.generic_after_and;
    panels_.generic_after_levels = context_.synth.generic_after_levels;
    panels_.generic_verilog = context_.synth.generic_verilog;
  }
  const CommandResult result =
      registry_.Dispatch(context_, "synth_stats", {});
  if (!result.ok || !panels_.live_stats.LoadPayload(result.payload)) {
    NoteRefreshFailure(messages_, log_, "synth_stats", result);
  }
  // The mapped synthesis record (full-flow GUI unit F1): the
  // query fails fast until synth_map ran, which is the normal
  // "not run yet" state, so a failed query on an empty model
  // stays silent; a failure on a populated model, or a
  // malformed payload, is logged like live_stats.
  const CommandResult summary =
      registry_.Dispatch(context_, "synth_summary", {});
  if (!summary.ok ||
      !panels_.mapped_synth.LoadPayload(summary.payload)) {
    NoteUnguardedRefreshFailure(messages_, log_, "synth_summary", summary,
                                panels_.mapped_synth.Empty());
  }
}

void SessionView::RefreshCollateral() {
  if (context_.synth.filelist_path.empty()) {
    collateral_.Clear();
    return;
  }
  const CommandResult result =
      registry_.Dispatch(context_, "synth_files", {});
  if (!result.ok || !collateral_.LoadPayload(result.payload)) {
    NoteRefreshFailure(messages_, log_, "synth_files", result);
  }
}

void SessionView::RefreshIssues() {
  if (!context_.synth.elaborated) {
    issues_.Clear();
    issues_key_.clear();
    return;
  }
  const std::string key =
      context_.synth.top_cell +
      (context_.synth.generic_optimized ? "|generic" : "|elaborated");
  if (key == issues_key_) return;
  const CommandResult result =
      registry_.Dispatch(context_, "synth_issues", {});
  if (!result.ok || !issues_.LoadPayload(result.payload)) {
    NoteRefreshFailure(messages_, log_, "synth_issues", result);
  }
  issues_key_ = key;
}

void SessionView::RefreshIssueList() {
  issue_list_.Build(issues_, signoff_);
}

void SessionView::RefreshTiming() {
  // The clear is gated on the clock rows as well as the stored
  // results: a session holding clocks but no timing run shows
  // the clocks-only timing_summary (clock-network design
  // section 2.7), not an empty panel.
  if (context_.timing.last_results.empty() &&
      !SessionHasClockRows(context_)) {
    timing_.Clear();
    timing_key_.clear();
    return;
  }
  const std::string key = TimingKey(context_);
  if (key == timing_key_) return;
  const CommandResult result =
      registry_.Dispatch(context_, "timing_summary", {});
  if (!result.ok || !timing_.LoadPayload(result.payload)) {
    NoteRefreshFailure(messages_, log_, "timing_summary", result);
  }
  timing_key_ = key;
}

void SessionView::RefreshFloorplan() {
  const CommandResult result =
      registry_.Dispatch(context_, "floorplan_summary", {});
  if (!result.ok || !floorplan_.LoadPayload(result.payload)) {
    NoteUnguardedRefreshFailure(messages_, log_, "floorplan_summary", result,
                                floorplan_.Empty());
  }
}

void SessionView::RefreshPlacement() {
  const CommandResult result =
      registry_.Dispatch(context_, "place_summary", {});
  if (!result.ok || !placement_.LoadPayload(result.payload)) {
    NoteUnguardedRefreshFailure(messages_, log_, "place_summary", result,
                                placement_.Empty());
  }
}

void SessionView::RefreshClockNetwork() {
  const CommandResult result =
      registry_.Dispatch(context_, "clock_network_summary", {});
  if (!result.ok || !clock_network_.LoadPayload(result.payload)) {
    NoteUnguardedRefreshFailure(messages_, log_, "clock_network_summary",
                                result, !clock_network_.Loaded());
  }
}

void SessionView::RefreshCts() {
  const CommandResult result =
      registry_.Dispatch(context_, "cts_summary", {});
  if (!result.ok || !cts_.LoadPayload(result.payload)) {
    NoteUnguardedRefreshFailure(messages_, log_, "cts_summary", result,
                                cts_.Empty());
  }
}

void SessionView::RefreshRoute() {
  const CommandResult result =
      registry_.Dispatch(context_, "route_summary", {});
  if (!result.ok || !route_.LoadPayload(result.payload)) {
    NoteUnguardedRefreshFailure(messages_, log_, "route_summary", result,
                                route_.Empty());
  }
}

void SessionView::RefreshExtract() {
  const CommandResult result =
      registry_.Dispatch(context_, "extract_summary", {});
  if (!result.ok || !extract_.LoadPayload(result.payload)) {
    NoteUnguardedRefreshFailure(messages_, log_, "extract_summary", result,
                                extract_.Empty());
  }
}

void SessionView::RefreshEco() {
  const CommandResult result =
      registry_.Dispatch(context_, "eco_summary", {});
  if (!result.ok || !eco_.LoadPayload(result.payload)) {
    NoteUnguardedRefreshFailure(messages_, log_, "eco_summary", result,
                                eco_.Empty());
  }
}

void SessionView::RefreshFinish() {
  const CommandResult result =
      registry_.Dispatch(context_, "finish_summary", {});
  if (!result.ok || !finish_.LoadPayload(result.payload)) {
    NoteUnguardedRefreshFailure(messages_, log_, "finish_summary", result,
                                finish_.Empty());
  }
}

void SessionView::RefreshGds() {
  // Keyed refresh (see gui.h): the query re-reads and
  // re-flattens the whole file, so it dispatches only when
  // the GDS record's (path, size) pair differs from the
  // pair the loaded model was built from. With no record
  // there is nothing to load; Dispatch clears the model
  // when the record goes away (close_design, restore).
  if (!context_.gds.written) return;
  const std::string key =
      context_.gds.path + "|" +
      std::to_string(context_.gds.size_bytes);
  if (gds_.Loaded() && key == gds_key_) return;
  const CommandResult result =
      registry_.Dispatch(context_, "gds_summary", {});
  if (!result.ok || !gds_.LoadPayload(result.payload)) {
    NoteUnguardedRefreshFailure(messages_, log_, "gds_summary", result,
                                gds_.Empty());
    return;
  }
  gds_key_ = key;
}

void SessionView::RefreshSignoff() {
  const CommandResult result =
      registry_.Dispatch(context_, "signoff_summary", {});
  if (!result.ok || !signoff_.LoadPayload(result.payload)) {
    NoteUnguardedRefreshFailure(messages_, log_, "signoff_summary", result,
                                signoff_.Empty());
  }
}

void SessionView::RefreshLog() {
  for (const std::string& line : context_.engine_log_lines) {
    log_.push_back(
        LogEntry{LogTimestamp(), ClassifyLogLine(line), line});
  }
  context_.engine_log_lines.clear();
}

}  // namespace eos::ui
