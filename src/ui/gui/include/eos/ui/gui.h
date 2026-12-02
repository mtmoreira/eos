// gui: the GUI adapter over the command registry (L6 interface).
//
// The GUI is thin over the one command registry: every GUI action
// issues a registry command and renders its machine-readable result,
// so the CLI and the GUI cannot drift. This header holds the
// Qt-free part of that adapter: the session view every widget
// reads, and the application entry point the eos-gui binary calls.
// Widget code lives in the module's internal/ and src/ directories
// and is built only when Qt6 is found at configure time.
#ifndef EOS_UI_GUI_H_
#define EOS_UI_GUI_H_

#include <functional>
#include <string>
#include <vector>

#include "eos/ui/clock_network.h"
#include "eos/ui/collateral.h"
#include "eos/ui/cts.h"
#include "eos/ui/eco.h"
#include "eos/ui/extract.h"
#include "eos/ui/diagram.h"
#include "eos/ui/console_entry.h"
#include "eos/ui/find.h"
#include "eos/ui/finish.h"
#include "eos/ui/floorplan.h"
#include "eos/ui/gds.h"
#include "eos/ui/hierarchy.h"
#include "eos/ui/inspector.h"
#include "eos/ui/issue_list.h"
#include "eos/ui/issues.h"
#include "eos/ui/panels.h"
#include "eos/ui/placement.h"
#include "eos/ui/registry.h"
#include "eos/ui/route.h"
#include "eos/ui/schematic.h"
#include "eos/ui/selection.h"
#include "eos/ui/signoff.h"
#include "eos/ui/timing.h"

namespace eos::ui {

enum class StepStatus {
  kPending,
  kDone,
};

// The Elaboration stage as the GUI sees it: the registry and the
// shared command context, plus the console echo log, the
// hierarchy model, the diagram model with its level plus
// the schematic model for a leaf level, and the right panels
// model with the dispatch message log. Dispatching a command runs it on the shared
// context (so widgets reading the context see the effect) and
// records the echo line plus one outcome line in the console
// transcript: "ok" on success, the diagnostic line on
// failure. The command's output lines go to the log window
// instead, shown and saved there, so a long report never
// floods the console the command was typed in. A rejected dispatch also records
// the diagnostic line in Messages, so the Messages panel shows
// the failure and its diagnostic, and the transcript shows it
// too: the console reports every outcome where the user typed
// the command, never only in another tab.
class SessionView {
 public:
  SessionView(CommandRegistry& registry, CommandContext& context)
      : registry_(registry), context_(context) {}

  CommandResult Dispatch(const std::string& name,
                         const std::vector<std::string>& args);

  // Dispatches one submitted console text (U6): splits it into
  // command segments with SplitConsoleSegments and dispatches
  // each, so a multi-command paste runs every line instead of
  // jamming them into one command's arguments, and a lone
  // command runs exactly as before. A blank or comment segment
  // is a no-op and records nothing. A malformed segment echoes
  // the raw segment and records its diagnostic, exactly like a
  // rejected dispatch. Returns the first failure when any
  // segment fails, else the last segment's result; Ok with an
  // empty payload when no segment ran.
  CommandResult DispatchEntry(const std::string& line);

  // History sink: when set, every successfully parsed console
  // line is handed to it in normalized "eos::<name> ..." form
  // (the echo line), so the terminal REPL can recall it with
  // up-arrow. The GUI entry point sets it to the shell's shared
  // history; unset, the console keeps its own in-session history
  // only. Blank, comment, and malformed lines never reach the
  // sink: only a line parsed into a command is shared, whether
  // or not the dispatch itself succeeds.
  using HistorySink = std::function<void(const std::string&)>;
  void SetHistorySink(HistorySink sink) { history_sink_ = std::move(sink); }

  // Registry command names in registry order, for the console
  // entry's tab completion.
  std::vector<std::string> CommandNames() const {
    return registry_.Names();
  }

  // Current checkpoint path (U6 indicator): the path of the last
  // successful checkpoint or restore dispatch, empty when no
  // checkpoint is current. A failed checkpoint or restore leaves
  // it where it was; a successful close_design clears it, since
  // the design it belonged to is gone.
  const std::string& CheckpointName() const { return checkpoint_; }

  // The console transcript: one echo line per dispatched
  // command, each followed by one outcome line ("ok" on
  // success, the diagnostic line on failure), in dispatch
  // order. A command's output lines never appear here: they
  // go to the log window (see Log). RefreshConsole renders
  // this verbatim, so the transcript is the record of what
  // was attempted and what came of it, one line per outcome.
  const std::vector<std::string>& EchoLog() const { return echo_; }
  CommandContext& context() { return context_; }
  const CommandContext& context() const { return context_; }

  // Hierarchy model, refreshed from the live session (see
  // RefreshHierarchy). The block diagram (U3) consumes the
  // selection, so U2 exposes it here rather than in the widget:
  // the widget only displays the model and reports clicks.
  const HierarchyModel& Hierarchy() const { return hierarchy_; }

  // Re-reads the hierarchy from the live session: dispatches
  // synth_hierarchy WITHOUT an echo line (a model refresh is not
  // a user action) and rebuilds the model when elaborated;
  // clears it otherwise. A failed query or a malformed payload
  // keeps the last good model and logs the error to Messages,
  // so a failed refresh never blanks the panel.
  void RefreshHierarchy();

  // Selection the block diagram (U3) consumes. Only a path in
  // the model can be selected; Select returns false otherwise.
  // A successful select also publishes the instance to the
  // shared SelectionModel (GUI refactor U1): instance
  // selection is hierarchy selection, so the two never drift.
  bool SelectHierarchyPath(const std::string& path) {
    if (!hierarchy_.Select(path)) return false;
    selection_.SelectInstance(path);
    return true;
  }
  const std::string& SelectedHierarchyPath() const {
    return hierarchy_.SelectedPath();
  }

  // Block diagram model, refreshed from the live session (see
  // RefreshDiagram). The diagram shows one hierarchy level: the
  // diagram level, which is a path in the model, not the
  // selection. Tree clicks, double-clicks, and breadcrumb
  // clicks move both the selection and the level together; a
  // single block click moves only the selection, so the diagram
  // keeps its level and highlights the block.
  const DiagramModel& Diagram() const { return diagram_; }
  const std::string& DiagramLevel() const { return diagram_level_; }

  // Sets the diagram level. Only a path in the model can become
  // the level; SetDiagramLevel returns false otherwise.
  bool SetDiagramLevel(const std::string& path) {
    if (hierarchy_.Find(path) == nullptr) return false;
    diagram_level_ = path;
    return true;
  }

  // Re-reads the block diagram from the live session: dispatches
  // synth_blocks WITHOUT an echo line (a model refresh is not a
  // user action) for the level node's module, and rebuilds the
  // model; clears it when not elaborated or when the level is
  // absent. A failed query or a malformed payload keeps the last
  // good model and logs the error to Messages. A level
  // that is empty or no longer in the tree falls back to the
  // root, so the diagram never shows a stale level.
  void RefreshDiagram();

  // Gate-level schematic model, refreshed from the live session
  // (see RefreshSchematic). The center panel shows the
  // schematic when the diagram level is a leaf; otherwise the
  // model is empty and the center shows the block diagram.
  const SchematicModel& Schematic() const { return schematic_; }

  // Whether the diagram level is a leaf: its hierarchy node
  // exists and has no children. A level with no node, or no
  // level at all, is not a leaf.
  bool DiagramLevelIsLeaf() const {
    const HierarchyNode* node =
        diagram_level_.empty() ? nullptr : hierarchy_.Find(diagram_level_);
    return node != nullptr && node->children.empty();
  }

  // Re-reads the gate-level schematic from the live session:
  // dispatches synth_schematic WITHOUT an echo line (a model
  // refresh is not a user action) for the level node's module,
  // but only when the level is a leaf; clears the model when
  // not elaborated, when the level is absent, or when the level
  // is not a leaf. A failed query or a malformed payload keeps
  // the last good model and logs the error to Messages, so a
  // failed refresh never blanks the panel. A level that is empty
  // or no longer in the tree falls back to the root, exactly as
  // RefreshDiagram does, so a flat design whose root is a leaf
  // shows its schematic.
  void RefreshSchematic();

  // Right panels model, refreshed from the live session (see
  // RefreshPanels). The panels snapshot the session record:
  // sources from the Read step, elaborated totals from the
  // Elaborate step, the generic record from the Generic synth
  // step, the live cell-type breakdown from a synth_stats
  // query, and the mapped synthesis record from a synth_summary
  // query. The snapshot clears when no design is parsed. A
  // failed live-stats query or a malformed payload keeps the
  // last good record and logs the error to Messages; a failed
  // mapped-synthesis query on an empty record stays silent
  // (synth_map has not run yet), and otherwise keeps the
  // record and logs the same way.
  const PanelsModel& Panels() const { return panels_; }

  // Re-reads the right panels from the live session: copies
  // the session record and dispatches synth_stats and
  // synth_summary WITHOUT an echo line (a model refresh is not
  // a user action). A failed query keeps the last good record
  // and logs the error to Messages, except a failed
  // synth_summary on an empty record, which stays silent.
  void RefreshPanels();

  // Source-collateral model, refreshed from the live session
  // (see RefreshCollateral). The code editor (GUI refactor U3)
  // reads it: the design's source files grouped by the module
  // each file declares.
  const CollateralModel& Collateral() const { return collateral_; }

  // Re-reads the source collateral from the live session:
  // dispatches synth_files WITHOUT an echo line (a model
  // refresh is not a user action) when a filelist was loaded;
  // clears the model otherwise (a read_verilog session has no
  // list to group by, which is the normal "not run yet" state,
  // not an error). A failed query or a malformed payload keeps
  // the last good record and logs the error to Messages.
  void RefreshCollateral();

  // Dispatch and refresh message log: one line per rejected
  // dispatch and per failed refresh, in order, as
  // "eos::<command> ...: EOS <diag>: <message>" (a malformed
  // refresh payload reads "<command>: refresh failed:
  // malformed payload"). Successful dispatches record nothing:
  // messages are diagnostics, and the echo log is the
  // transcript. Since GUI refactor U1 there is no separate
  // Messages panel: the window's Log tab renders the log
  // entries (see Log), and refresh failures are mirrored
  // there as error entries; this vector remains the record
  // the refresh paths append to.
  const std::vector<std::string>& Messages() const { return messages_; }

  // Elaboration issues model, refreshed from the live session
  // (see RefreshIssues). The issues panel reads this: real
  // elaboration diagnostics, severity ordered, with the
  // instance path and source location of each problem. Issues
  // are design problems; dispatch history lives in Messages,
  // never here.
  const IssuesModel& Issues() const { return issues_; }

  // Re-reads the elaboration issues from the live session:
  // dispatches synth_issues WITHOUT an echo line (a model
  // refresh is not a user action) and rebuilds the model when
  // elaborated; clears it otherwise. A failed query or a
  // malformed payload keeps the last good model and logs the
  // error to Messages. The check pass runs only when the design
  // changed (a new top, or a new generic state, or a
  // design-changing dispatch since the last refresh), so a plain
  // refresh never pays for a check it already ran; a failed
  // refresh is tried once per design state (the key is kept on
  // failure), so the message does not repeat on every refresh
  // cycle.
  void RefreshIssues();

  // Unified issues list (GUI refactor U7): the merged
  // elaboration, DRC, and LVS rows the Issues subwindow
  // reads, rebuilt from the two source models (see
  // RefreshIssueList). A row keeps its source, object
  // reference, and bounding box where one exists, so the
  // view can locate it.
  const IssueListModel& IssueList() const { return issue_list_; }

  // Rebuilds the unified issues list from the elaboration
  // issues and the signoff models: a pure merge, so it runs
  // on every refresh and cannot fail. The window calls it
  // after RefreshIssues and RefreshSignoff, so both sources
  // are current.
  void RefreshIssueList();

  // Timing model, refreshed from the live session (see
  // RefreshTiming). The Timing panel reads this: the per-scene
  // slack summary from the last run_timing, the clock table,
  // the worst-violator table, the worst paths, the coverage
  // summary, and the QoR numbers.
  const TimingModel& Timing() const { return timing_; }

  // Re-reads the timing model from the live session:
  // dispatches timing_summary WITHOUT an echo line (a model
  // refresh is not a user action) and rebuilds the model when
  // a timing run exists; clears it otherwise. A failed query
  // or a malformed payload keeps the last good model and logs
  // the error to Messages. The query runs fresh STA sessions for
  // the paths, coverage, and QoR rows, so it runs only when the
  // timing inputs changed since the last refresh (a new run, a
  // new SDC, a new scenario, or a new synthesis record),
  // exactly like the issues check-pass guard; a failed refresh
  // is tried once per timing state (the key is kept on
  // failure), so the message does not repeat on every refresh
  // cycle.
  void RefreshTiming();

  // Floorplan model, refreshed from the live session (see
  // RefreshFloorplan). The floorplan canvas reads this: the
  // die and core rectangles, one rectangle per row, and one
  // entry per IO pin, plus the counts the floorplan payload
  // reports.
  const FloorplanModel& Floorplan() const { return floorplan_; }

  // Re-reads the floorplan model from the live session:
  // dispatches floorplan_summary WITHOUT an echo line (a model
  // refresh is not a user action) and rebuilds the model when
  // the database holds a floorplan. A failed query or a
  // malformed payload keeps the last good model and logs the
  // error to Messages, except a failed query on an empty model,
  // which is the not-run-yet state and stays silent. The query
  // fails fast with no technology, no mapped design, or no
  // floorplan, so the refresh needs no gate of its own; and the
  // query itself is a cheap database walk (rows, track grids,
  // block terminals), so it runs on every refresh, like the
  // hierarchy refresh, and a persistent failure logs once per
  // refresh cycle by design.
  void RefreshFloorplan();

  // Placement model, refreshed from the live session (see
  // RefreshPlacement). The placement canvas reads this: the
  // die and core rectangles, the placed and total counts,
  // HPWL, and overlap count, one rectangle per instance, and
  // one post-place slack per scene the place run measured.
  const PlacementModel& Placement() const { return placement_; }

  // Re-reads the placement model from the live session:
  // dispatches place_summary WITHOUT an echo line (a model
  // refresh is not a user action) and rebuilds the model when
  // a place run has succeeded. A failed query or a malformed
  // payload keeps the last good model and logs the error to
  // Messages, except a failed query on an empty model, which is
  // the not-run-yet state and stays silent. The query fails
  // fast with no technology, no mapped design, or no placement,
  // so the refresh needs no gate of its own; and the query
  // itself is a cheap database walk plus the stored place
  // record, so it runs on every refresh, like the floorplan
  // refresh, and a persistent failure logs once per refresh
  // cycle by design.
  void RefreshPlacement();

  // Clock-network model, refreshed from the live session (see
  // RefreshClockNetwork). The Clocks panel reads this: the
  // stage, one entry per clock with its tree (per-leaf sink
  // groups on the elaborated design, per-pin nodes on the
  // mapped one, source nodes only on constraint rows), the
  // shared-sink lines, and the notes.
  const ClockNetworkModel& ClockNetwork() const { return clock_network_; }

  // Re-reads the clock-network model from the live session:
  // dispatches clock_network_summary WITHOUT an echo line (a
  // model refresh is not a user action) and rebuilds the model
  // from the payload. The query returns Ok in every ordinary
  // state (it never fails for a missing database), so the
  // refresh runs on every refresh with no gate, like the
  // floorplan and placement refreshes; a failed query or a
  // malformed payload keeps the last good model and reports
  // through the unguarded-refresh path, which stays silent
  // while the model is empty.
  void RefreshClockNetwork();

  // CTS model, refreshed from the live session (see
  // RefreshCts). The Clocks panel's CTS section reads this:
  // one entry per clock net the session ran cts on, with the
  // engine's counts (sinks counting every load pin,
  // clock_sinks the flop clock pins among them) and the run's
  // post-CTS STA outcome (per-scene slacks, or the payload's
  // unavailable statement when the run could not analyze).
  const CtsModel& Cts() const { return cts_; }

  // Re-reads the CTS model from the live session: dispatches
  // cts_summary WITHOUT an echo line (a model refresh is not
  // a user action) and rebuilds the model when a cts run has
  // been recorded. A failed query or a malformed payload
  // keeps the last good model and reports through the
  // unguarded-refresh path, which stays silent while the
  // model is empty. The query fails fast with no recorded
  // run, so the refresh needs no gate of its own; and the
  // query itself reads only the stored CTS record, so it
  // runs on every refresh, like the placement refresh.
  void RefreshCts();

  // Route model, refreshed from the live session (see
  // RefreshRoute). The routing canvas reads this: the
  // recorded route run with the per-layer congestion sums
  // and the live routed geometry, plus the run's post-route
  // STA outcome (per-scene slacks, or the payload's
  // unavailable statement when the run could not analyze).
  const RouteModel& Route() const { return route_; }

  // Re-reads the route model from the live session:
  // dispatches route_summary WITHOUT an echo line (a model
  // refresh is not a user action) and rebuilds the model
  // when a route run has been recorded. A failed query or a
  // malformed payload keeps the last good model and reports
  // through the unguarded-refresh path, which stays silent
  // while the model is empty. The query fails fast with no
  // recorded run, so the refresh needs no gate of its own;
  // and the query reads only the stored route record plus a
  // live wire walk, so it runs on every refresh, like the
  // placement refresh.
  void RefreshRoute();

  // Extract model, refreshed from the live session (see
  // RefreshExtract). The Timing panel's Extraction section
  // reads this: the recorded extract run with the engine's
  // counts, the SPEF and model paths, the run's post-route
  // estimated STA outcome, and the estimated-versus-
  // extracted comparison paired from the latest run_timing.
  const ExtractModel& Extract() const { return extract_; }

  // Re-reads the extract model from the live session:
  // dispatches extract_summary WITHOUT an echo line (a model
  // refresh is not a user action) and rebuilds the model
  // when an extract run has been recorded. A failed query
  // or a malformed payload keeps the last good model and
  // reports through the unguarded-refresh path, which stays
  // silent while the model is empty. The query fails fast
  // with no recorded run, so the refresh needs no gate of
  // its own; and the query itself reads only the stored
  // extract record plus last_results, so it runs on every
  // refresh, like the placement refresh.
  void RefreshExtract();

  // Finish model, refreshed from the live session (see
  // RefreshFinish). The Signoff panel's Finish section and
  // the GDS canvas's counts column read this: the recorded
  // finish run's four values.
  const FinishModel& Finish() const { return finish_; }

  // Re-reads the finish model from the live session:
  // dispatches finish_summary WITHOUT an echo line (a model
  // refresh is not a user action) and rebuilds the model
  // when a finish run has been recorded. A failed query or
  // a malformed payload keeps the last good model and
  // reports through the unguarded-refresh path, which stays
  // silent while the model is empty. The query fails fast
  // with no recorded run, so the refresh needs no gate of
  // its own; and the query itself reads only the stored
  // finish record, so it runs on every refresh, like the
  // extract refresh.
  void RefreshFinish();

  // GDS model, refreshed from the live session (see
  // RefreshGds). The GDS canvas reads this: the recorded
  // export's header, the file's structure and layer
  // censuses, the flattened top-structure geometry, and the
  // top's SREFs.
  const GdsModel& Gds() const { return gds_; }

  // Re-reads the GDS model from the live session:
  // dispatches gds_summary WITHOUT an echo line (a model
  // refresh is not a user action), but only when the model
  // is empty or the GDS record's (path, size) pair differs
  // from the pair the loaded model was built from: the
  // query re-reads and re-flattens the whole file, so
  // re-dispatching it on every refresh would re-read the
  // file for nothing (the keyed-refresh precedent of the
  // issues and timing models). The key is updated only
  // after a successful load, so a failed query or a
  // malformed payload keeps the last good model and is
  // retried on the next refresh; failures report through
  // the unguarded-refresh path, which stays silent while
  // the model is empty.
  void RefreshGds();

  // ECO model, refreshed from the live session (see
  // RefreshEco). The Timing panel's ECO section reads this:
  // the recorded close_timing run's outcome, its per-scene
  // slacks before and after, its accepted edits, and its
  // stop reason.
  const EcoModel& Eco() const { return eco_; }

  // Re-reads the ECO model from the live session: dispatches
  // eco_summary WITHOUT an echo line (a model refresh is not
  // a user action) and rebuilds the model when a close_timing
  // run has been recorded. A failed query or a malformed
  // payload keeps the last good model and reports through
  // the unguarded-refresh path, which stays silent while the
  // model is empty. The query fails fast with no recorded
  // run, so the refresh needs no gate of its own; and the
  // query itself reads only the stored ECO record, so it
  // runs on every refresh, like the extract refresh.
  void RefreshEco();

  // Signoff model, refreshed from the live session (see
  // RefreshSignoff). The Signoff panel reads this: the DRC,
  // LVS, and antenna verdicts parsed from the external PV
  // evidence reports, with the stale flag, the report paths,
  // and the design fingerprint.
  const SignoffModel& Signoff() const { return signoff_; }

  // Re-reads the signoff model from the live session:
  // dispatches signoff_summary WITHOUT an echo line (a model
  // refresh is not a user action) and rebuilds the model when
  // the reports parse. A failed query or a malformed payload
  // keeps the last good model and logs the error to Messages,
  // except a failed query on an empty model, which is the
  // not-run-yet state and stays silent. The query parses
  // two evidence documents and walks the live design for its
  // fingerprint, so it runs on every refresh, like the
  // floorplan refresh, and a persistent failure logs once per
  // refresh cycle by design.
  void RefreshSignoff();

  // The shared selection (GUI refactor design section 5):
  // every view publishes the object it selected and consumes
  // the kinds it can show. Instance publications go through
  // SelectHierarchyPath, which keeps the hierarchy model's
  // selection and this model in step; the other kinds are
  // published by the views that own them (issues, layout,
  // timing paths) from U2 on. The model is not payload-fed.
  const SelectionModel& Selection() const { return selection_; }
  SelectionModel& Selection() { return selection_; }

  // Inspector model, refreshed from the shared selection (see
  // RefreshInspector). The dock Inspector renders this: the
  // selected instance's module, ports, and children from the
  // hierarchy model, or the selection's own fields for the
  // net, pin, and region kinds.
  const InspectorModel& Inspector() const { return inspector_; }

  // Rebuilds the inspector model from the current selection
  // and hierarchy. Runs on every window refresh; the build is
  // a tree lookup, so it needs no gate of its own.
  void RefreshInspector();

  // Find model (GUI refactor U2): the searchable index of
  // instances, nets, pins, and files behind the Edit > Find
  // dialog, rebuilt from the hierarchy, diagram, schematic,
  // and panels models. It dispatches nothing: the index is a
  // pure function of models the refresh already rebuilt, so
  // the rebuild runs on every refresh and cannot fail.
  const FindModel& Find() const { return find_; }
  void RefreshFind();

  // Generalized locate (GUI refactor U2, design section 5):
  // the navigation the pre-U2 PanelsView::LocateIssue did
  // inline, lifted to the session so Find, Issues (U7), and
  // the timing-path endpoint buttons (U5) share one path.
  // LocateInstance selects the path in the hierarchy (which
  // publishes the instance selection), descends the diagram
  // to it, clears the floorplan, route, and GDS center flags
  // so the center shows the level's diagram or schematic, and
  // refreshes the schematic for a leaf level. It returns
  // false, changing nothing, when the hierarchy does not hold
  // the path. The widget-side half of a locate (highlighting
  // a gate, refreshing the window) stays with the caller, so
  // each surface keeps the behavior it already judged.
  bool LocateInstance(const std::string& path);

  // Locates a net: navigates to the level that owns it, as
  // LocateInstance, then publishes the net selection, which
  // replaces the instance selection the navigation published;
  // the hierarchy model's selection keeps the level, so the
  // tree still shows where the net lives. An empty level path
  // publishes the net selection with no navigation. Returns
  // false when a named level is not in the hierarchy.
  bool LocateNet(const std::string& level_path, const std::string& net);

  // Locates a pin on an instance: navigates as LocateInstance,
  // then publishes the pin selection. Returns false when the
  // path is not in the hierarchy.
  bool LocatePin(const std::string& path, const std::string& pin);

  // Where a just-run command's results live, for the window to
  // navigate to after the command: the panel tab or center view
  // that shows them, or nowhere when the command's results have
  // no surface of their own. Set by Dispatch on success, from
  // the command name; the window consumes it once on the next
  // refresh, so a later refresh never yanks the user back to a
  // tab they already left. A failed command sets nothing. The
  // terminal REPL dispatches through the Tcl shell, not through
  // Dispatch, so terminal commands never navigate.
  enum class ResultDestination {
    kNone,
    kIssues,
    kSources,
    kResults,
    kTiming,
    kClocks,
    kOptLog,
    kSynthesis,
    kCenter,
    kSignoff,
    kGds,
  };

  // Returns the pending navigation and clears it.
  ResultDestination TakeNavigation() {
    const ResultDestination next = pending_navigation_;
    pending_navigation_ = ResultDestination::kNone;
    return next;
  }

  // Whether the center shows the floorplan canvas instead of
  // the hierarchy views. A successful floorplan dispatch takes
  // the user there; a hierarchy navigation or a successful
  // close_design takes them back to the hierarchy views. The
  // center shows the canvas only while the floorplan model is
  // loaded, so a stale flag never shows a floorplan that no
  // longer exists.
  bool ShowingFloorplan() const { return center_floorplan_; }
  void ShowFloorplan(bool show) { center_floorplan_ = show; }

  // Whether the center shows the placement canvas instead of
  // the hierarchy views or the floorplan canvas. A successful
  // place dispatch takes the user there; a hierarchy
  // navigation, the Floorplan stage button, or a successful
  // close_design takes them back. The center shows the canvas
  // only while the placement model is loaded, so a stale flag
  // never shows a placement that no longer exists.
  bool ShowingPlacement() const { return center_placement_; }
  void ShowPlacement(bool show) { center_placement_ = show; }

  // Whether the center shows the routing canvas instead of
  // the hierarchy views, the floorplan canvas, or the
  // placement canvas. A successful route dispatch takes the
  // user there; a hierarchy navigation, the Floorplan, Place,
  // or CTS stage button, or a successful close_design takes
  // them back. The center shows the canvas only while the
  // route model is loaded, so a stale flag never shows a
  // route that no longer exists.
  bool ShowingRoute() const { return center_route_; }
  void ShowRoute(bool show) { center_route_ = show; }

  // Whether the center shows the GDS canvas instead of the
  // hierarchy views or the floorplan, placement, or routing
  // canvases. A successful finish or write_gds dispatch
  // takes the user there; a hierarchy navigation, a stage
  // button for an earlier canvas, or a successful
  // close_design takes them back. The center shows the
  // canvas only while the GDS model is loaded, so a stale
  // flag never shows an export that no longer exists.
  bool ShowingGds() const { return center_gds_; }
  void ShowGds(bool show) { center_gds_ = show; }

  // One engine log line for the log window: the local time the
  // line was drained, its severity ("error" for a line
  // carrying "ERROR:", "warning" for one carrying "Warning:",
  // "info" otherwise), and the line itself. The log window
  // colors lines by severity and filters on it.
  struct LogEntry {
    std::string timestamp;
    std::string severity;
    std::string text;
  };

  // Log window entries, in drain order. The window appends
  // them as RefreshLog drains the context's engine lines; a
  // refresh never re-reads lines already shown. A dispatched
  // command's echo line and output lines land here too, as
  // info entries, so the log is the saved record of what a
  // command printed, while the transcript keeps only the echo
  // plus one outcome line.
  const std::vector<LogEntry>& Log() const { return log_; }

  // Drains the context's engine log lines into log entries
  // (see RefreshLog's note on the context field) and clears
  // the context field, so the next refresh only shows new
  // lines. The drain is the single choke point: Dispatch
  // never drains, so a command's lines appear exactly once,
  // on the next refresh after the command.
  void RefreshLog();

  // Stepper state, read straight from the synthesis session record:
  // Read is done once a design is parsed, Elaborate once it is
  // elaborated, Generic synth once generic optimization ran. A
  // failed command leaves the flags where they were, so a step
  // never reports Done for work that did not happen.
  StepStatus ReadStep() const {
    return context_.synth.parsed ? StepStatus::kDone : StepStatus::kPending;
  }
  StepStatus ElaborateStep() const {
    return context_.synth.elaborated ? StepStatus::kDone
                                     : StepStatus::kPending;
  }
  StepStatus GenericStep() const {
    return context_.synth.generic_optimized ? StepStatus::kDone
                                            : StepStatus::kPending;
  }
  // Mapped synthesis (full-flow GUI unit F1): Done once a
  // mapped design exists. The stepper widget itself is F11's;
  // this is the state contract it wires.
  StepStatus SynthesisStep() const {
    return context_.synth.mapped ? StepStatus::kDone
                                 : StepStatus::kPending;
  }
  // Floorplan (full-flow GUI unit F11): floorplan keeps no
  // session record (F3 made its state database-derived,
  // answered by floorplan_summary from the live database),
  // so this contract is the one model-based exception: Done
  // once a floorplan model is loaded for the current design.
  // It reads the same source as the Floorplan stage button's
  // enablement, so the step reads Done exactly when that
  // button is enabled. The stepper widget itself is F11's;
  // this is the state contract it wires.
  StepStatus FloorplanStep() const {
    return floorplan_.Loaded() ? StepStatus::kDone : StepStatus::kPending;
  }
  // Placement (full-flow GUI unit F4): Done once a place run
  // has succeeded in this session. The stepper widget itself
  // is F11's; this is the state contract it wires.
  StepStatus PlacementStep() const {
    return context_.place.placed ? StepStatus::kDone
                                 : StepStatus::kPending;
  }
  // CTS (full-flow GUI unit F5): Done once a cts run has
  // succeeded in this session (the CTS record is non-empty).
  // The stepper widget itself is F11's; this is the state
  // contract it wires.
  StepStatus CtsStep() const {
    return context_.cts.nets.empty() ? StepStatus::kPending
                                     : StepStatus::kDone;
  }
  // Route (full-flow GUI unit F6): Done once a route run has
  // succeeded in this session (the route record is set).
  // The stepper widget itself is F11's; this is the state
  // contract it wires.
  StepStatus RouteStep() const {
    return context_.route.routed ? StepStatus::kDone
                                 : StepStatus::kPending;
  }
  // Extract (full-flow GUI unit F7): Done once an extract
  // run has succeeded in this session (the extract record
  // is set). The stepper widget itself is F11's; this is
  // the state contract it wires.
  StepStatus ExtractStep() const {
    return context_.extract.extracted ? StepStatus::kDone
                                      : StepStatus::kPending;
  }
  // Finish (full-flow GUI unit F8): Done once a finish run
  // has succeeded in this session (the finish record is
  // set). The stepper widget itself is F11's; this is the
  // state contract it wires.
  StepStatus FinishStep() const {
    return context_.finish.finished ? StepStatus::kDone
                                    : StepStatus::kPending;
  }
  // GDS export (full-flow GUI unit F8): Done once a
  // write_gds run has succeeded in this session (the GDS
  // record is set). The stepper widget itself is F11's;
  // this is the state contract it wires.
  StepStatus GdsStep() const {
    return context_.gds.written ? StepStatus::kDone
                                : StepStatus::kPending;
  }
  // ECO (full-flow GUI unit F9): Done once a close_timing
  // run has completed in this session (the ECO record is
  // set). The stepper extension that wires this contract is
  // this unit's, per F11 section 12 item 1; this is the
  // state contract it wires.
  StepStatus EcoStep() const {
    return context_.eco.ran ? StepStatus::kDone
                            : StepStatus::kPending;
  }

 private:
  static std::string EchoLine(const std::string& name,
                              const std::vector<std::string>& args);

  CommandRegistry& registry_;
  CommandContext& context_;
  HistorySink history_sink_;
  std::vector<std::string> echo_;
  std::vector<std::string> messages_;
  std::vector<LogEntry> log_;
  std::string checkpoint_;
  HierarchyModel hierarchy_;
  DiagramModel diagram_;
  SchematicModel schematic_;
  PanelsModel panels_;
  CollateralModel collateral_;
  IssuesModel issues_;
  // The design the issues model was last built from: the top
  // plus the generic state, as "top|elaborated" or
  // "top|generic". Empty when no issues are loaded. Cleared
  // by a design-changing dispatch (see Dispatch), so the next
  // refresh re-runs the check on the new design.
  std::string issues_key_;
  TimingModel timing_;
  // The timing inputs the timing model was last built from
  // (see RefreshTiming). Empty when no timing is loaded.
  std::string timing_key_;
  FloorplanModel floorplan_;
  PlacementModel placement_;
  ClockNetworkModel clock_network_;
  CtsModel cts_;
  RouteModel route_;
  ExtractModel extract_;
  FinishModel finish_;
  GdsModel gds_;
  EcoModel eco_;
  // The GDS record's (path, size) pair the loaded GDS model
  // was built from (see RefreshGds). Empty when no GDS
  // model is loaded.
  std::string gds_key_;
  SignoffModel signoff_;
  // The merged issues list, rebuilt by RefreshIssueList from
  // issues_ and signoff_ (see the accessor above).
  IssueListModel issue_list_;
  SelectionModel selection_;
  InspectorModel inspector_;
  FindModel find_;
  // The center view the user last chose: true for the
  // floorplan canvas, false for the hierarchy views. Set by a
  // successful floorplan dispatch and by explicit stage
  // navigation; cleared by a successful close_design.
  bool center_floorplan_ = false;
  // The center view the user last chose: true for the
  // placement canvas, false otherwise. Set by a successful
  // place dispatch and by explicit stage navigation; cleared
  // by a successful close_design, by hierarchy navigation,
  // and by the Floorplan stage button. It wins over
  // center_floorplan_ while the placement model is loaded:
  // placement is the later stage, so a successful place takes
  // the user past the floorplan canvas.
  bool center_placement_ = false;
  // The center view the user last chose: true for the
  // routing canvas, false otherwise. Set by a successful
  // route dispatch and by explicit stage navigation; cleared
  // by a successful close_design, by hierarchy navigation,
  // and by the Floorplan, Place, and CTS stage buttons. It
  // wins over center_floorplan_ and center_placement_ while
  // the route model is loaded: route is the later stage, so
  // a successful route takes the user past the placement
  // canvas.
  bool center_route_ = false;
  // The center view the user last chose: true for the GDS
  // canvas, false otherwise. Set by a successful finish or
  // write_gds dispatch and by explicit stage navigation;
  // cleared by a successful close_design, by hierarchy
  // navigation, and by the Floorplan, Place, and Route
  // stage buttons. It wins over center_route_ while the
  // GDS model is loaded: the export is the later stage, so
  // a successful finish or export takes the user past the
  // routing canvas.
  bool center_gds_ = false;
  // The navigation a just-run command asked for, consumed once
  // by the window on the next refresh (see ResultDestination).
  ResultDestination pending_navigation_ = ResultDestination::kNone;
  std::string diagram_level_;
};

// Runs the Qt GUI application on the given registry and context.
// Defined only in a Qt build; the eos-gui app target is created
// only when Qt6 is found at configure time.
//
// The shell argument (U6) is the terminal REPL: when non-null,
// the same process keeps a REPL on stdin while the window is
// open, and every terminal line is evaluated on the GUI thread
// through that shell, so terminal and GUI console commands can
// never race on the session. A null shell means no terminal
// REPL (a build without Tcl); the GUI console still works, since
// it dispatches registry commands directly. The window owns no
// session lifetime: closing it hides it, and the terminal
// reopen command shows it again.
class TclShell;
int RunGui(int argc, char** argv, CommandRegistry& registry,
           CommandContext& context, TclShell* shell);

}  // namespace eos::ui

#endif  // EOS_UI_GUI_H_
