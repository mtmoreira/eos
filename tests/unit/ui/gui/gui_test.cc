// gui: SessionView unit tests (Qt-free except the guarded
// splash timing tests below; no engines needed).
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include <memory>
#include <string>
#include <vector>

#include <unistd.h>

#include "eos/ui/gui.h"
#include "eos/ui/clock_network.h"
#include "eos/ui/collateral.h"
#include "eos/ui/console_entry.h"
#include "eos/ui/diagram.h"
#include "eos/ui/find.h"
#include "eos/ui/floorplan.h"
#include "eos/ui/hierarchy.h"
#include "eos/ui/issue_list.h"
#include "eos/ui/analysis.h"
#include "eos/ui/issues.h"
#include "eos/ui/layout_layers.h"
#include "eos/ui/panels.h"
#include "eos/ui/registry.h"
#include "eos/ui/schematic.h"
#include "eos/ui/signoff.h"
#include "eos/ui/timing.h"
#include "eos/analysis/timing.h"
#include "eos/session/ledger.h"
#include "eos/session/reports.h"
#include "gtest/gtest.h"

#ifdef EOS_UI_GUI_HAVE_QT6
#include "splash_screen.h"
#endif

#ifdef EOS_GUI_HAVE_QT6
#include <cmath>

#include <QApplication>
#include <QTabWidget>
#include <QTextCursor>
#include <QLabel>
#include <QLineEdit>
#include <QKeyEvent>
#include <QCheckBox>
#include <QAction>
#include <QGraphicsItem>
#include <QGraphicsLineItem>
#include <QGraphicsPathItem>
#include <QGraphicsPolygonItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsSimpleTextItem>
#include <QGraphicsView>
#include <QHeaderView>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QGraphicsEllipseItem>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTreeWidget>

#include "block_diagram.h"
#include "code_editor_view.h"
#include "issues_view.h"
#include "panel_text.h"
#include "physical_view.h"
#include "reports_view.h"
#include "session_view.h"
#include "layer_palette_view.h"
#include "layout_view.h"
#include "schematic_view.h"
#include "timing_paths_view.h"
#include "hierarchy_browser.h"
#include "find_dialog.h"
#include "analysis_window.h"
#include "main_window.h"
#include "schematic_diagram.h"
#endif

namespace {

using eos::ui::CommandContext;
using eos::ui::CommandRegistry;
using eos::ui::CommandResult;
using eos::ui::BreadcrumbPaths;
using eos::ui::ComputeSchematicLayout;
using eos::ui::ConeNetPaths;
using eos::ui::ConeNetSpokes;
using eos::ui::CodeEditorView;
using eos::ui::CollateralFile;
using eos::ui::CollateralKind;
using eos::ui::CollateralModel;
using eos::ui::CtsModel;
using eos::ui::CtsNet;
using eos::ui::ExtractCompare;
using eos::ui::EcoModel;
using eos::ui::ExtractModel;
using eos::ui::ExtractSlack;
using eos::ui::DiagramBlock;
using eos::ui::DiagramModel;
using eos::ui::DiagramNet;
using eos::ui::DisplayInstance;
using eos::ui::DisplayType;
using eos::ui::FaninCone;
using eos::ui::FanoutCone;
using eos::ui::FindEntry;
using eos::ui::FindModel;
using eos::ui::FindQuery;
using eos::ui::FinishModel;
using eos::ui::FloorplanModel;
using eos::ui::FloorplanRect;
using eos::ui::GdsModel;
using eos::ui::LayerPaletteView;
using eos::ui::LayoutCongestionBin;
using eos::ui::LayoutGdsRowName;
using eos::ui::LayoutLayerModel;
using eos::ui::LayoutLayerRow;
using eos::ui::LayoutProbeEntry;
using eos::ui::LayoutStipple;
using eos::ui::LayoutViaRowName;
using eos::ui::LayoutView;
using eos::ui::PlacementModel;
using eos::ui::PlacementRect;
using eos::ui::RouteLayer;
using eos::ui::RouteModel;
using eos::ui::RouteRect;
using eos::ui::RouteSegment;
using eos::ui::RouteViaPoint;
using eos::ui::GateSymbol;
using eos::ui::GuiIssue;
using eos::ui::HierarchyModel;
using eos::ui::HierarchyNode;
using eos::ui::IssueListModel;
using eos::ui::IssueSource;
using eos::ui::IssuesModel;
using eos::ui::IssuesView;
using eos::ui::ReportsView;
using eos::ui::ListedIssue;
using eos::ui::LiveStatsModel;
using eos::ui::MappedSynthModel;
using eos::ui::NetLabel;
using eos::ui::LogicEquation;
using eos::ui::OperatorGlyph;
using eos::ui::PanelsModel;
using eos::ui::SchematicGate;
using eos::ui::SchematicLayout;
using eos::ui::SchematicLevels;
using eos::ui::SchematicModel;
using eos::ui::SchematicNet;
using eos::ui::SchematicPoint;
using eos::ui::SessionStateView;
using eos::ui::InspectorModel;
using eos::ui::Selection;
using eos::ui::SelectionModel;
using eos::ui::SessionView;
using eos::ui::SignoffDrcFamily;
using eos::ui::SignoffDrcViolation;
using eos::ui::SignoffLvsIssue;
using eos::ui::SignoffLvsPath;
using eos::ui::SignoffLvsResidual;
using eos::ui::SignoffModel;
using eos::ui::StepStatus;
using eos::ui::SymbolForType;
using eos::ui::TimingClock;
using eos::ui::ClockNetworkClock;
using eos::ui::ClockNetworkModel;
using eos::ui::TimingModel;
using eos::ui::TimingScene;
using eos::ui::kSchematicColumnGap;
using eos::ui::kSchematicGateGap;
using eos::ui::kSchematicGateHeight;
using eos::ui::kSchematicGateTop;
using eos::ui::kSchematicGateX;
using eos::ui::kSchematicMinGateWidth;

void RegisterPing(CommandRegistry& registry) {
  auto status = registry.Register(
      "ping", "ping",
      [](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Ok("pong=1");
      });
  EXPECT_TRUE(status.ok());
}

// A floorplan_summary payload for the bridged optloop floorplan:
// one row, six IO pins (four inputs on the left edge, two
// outputs on the right), ten track grids (one per mock routing
// layer). The pin rectangles
// are the small PORT rectangles around the placed points, which
// straddle the die edge.
const char kFloorplanPayload[] =
    "floorplan die=0,0,5000,5000 core=0,0,5000,5000 rows=1 track_grids=10 "
    "io_placed=6 io_total=6\n"
    "row rect=0,0,5000,3200\n"
    "pin name=a dir=in placed=1 rect=-50,950,50,1050\n"
    "pin name=b dir=in placed=1 rect=-50,1950,50,2050\n"
    "pin name=c dir=in placed=1 rect=-50,2950,50,3050\n"
    "pin name=d dir=in placed=1 rect=-50,3950,50,4050\n"
    "pin name=y1 dir=out placed=1 rect=4950,1950,5050,2050\n"
    "pin name=y2 dir=out placed=1 rect=4950,2950,5050,3050\n";

// A signoff_summary payload for the gcd evidence: DRC 0
// violations in 145 categories, LVS NOT CLEAN with D1 and D2
// named on both extraction paths, antenna 0 violations. The
// three DRC families here are a subset of the fourteen in the
// report (their category counts sum to 22, within the 145
// total); the full family list is covered by the registry
// tests, which parse the real documents.
const char kSignoffPayload[] =
    "signoff drc=pass lvs=fail antenna=pass stale=0 drc_categories=145 "
    "drc_violations=0 antenna_net_violations=0 antenna_pin_violations=0 "
    "pv_report=docs/gcd-pv-results.md lvs_report=docs/gcd-lvs-magic.md "
    "fingerprint=0123456789abcdef\n"
    "drc family=m1 categories=8 violations=0\n"
    "drc family=m2 categories=8 violations=0\n"
    "drc family=via categories=6 violations=0\n"
    "lvs path=klayout classes_compared=68 classes_equivalent=67 "
    "verdict=fail\n"
    "lvs path=magic classes_compared=68 classes_equivalent=67 "
    "fingers_extracted=3676 fingers_reference=3676 verdict=fail\n"
    "lvs issue=D1 cell=none kind=extraction_artifact path=klayout\n"
    "lvs issue=D2 cell=sky130_fd_sc_hd__a21oi_2 kind=unresolved "
    "path=klayout\n"
    "lvs issue=D1 cell=none kind=closed path=magic\n"
    "lvs issue=D2 cell=sky130_fd_sc_hd__a21oi_2 kind=resolved_artifact "
    "path=magic\n"
    "lvs_residual cell=sky130_fd_sc_hd__a21oi_2 transistors=4 "
    "instances=2 cause=proven path=magic\n";

// F13 DRC engine: the same signoff shape with the DRC verdicts
// from an in-tree drc_run (drc_source=intree): one failing
// check with one located violation.
const char kSignoffIntreePayload[] =
    "signoff drc=fail lvs=fail antenna=pass stale=0 "
    "drc_source=intree drc_categories=2 drc_violations=1 "
    "antenna_net_violations=0 antenna_pin_violations=0 "
    "pv_report=docs/gcd-pv-results.md lvs_report=docs/gcd-lvs-magic.md "
    "fingerprint=0123456789abcdef\n"
    "drc family=metal1.width categories=1 violations=1\n"
    "drc family=metal1.spacing categories=1 violations=0\n"
    "drc_violation check=metal1.width layer=metal1 net=n_mid "
    "detail=width=30 bbox=2985,6900,3015,7100\n"
    "lvs path=klayout classes_compared=68 classes_equivalent=67 "
    "verdict=fail\n"
    "lvs path=magic classes_compared=68 classes_equivalent=67 "
    "fingers_extracted=3676 fingers_reference=3676 verdict=fail\n"
    "lvs issue=D1 cell=none kind=extraction_artifact path=klayout\n"
    "lvs issue=D2 cell=sky130_fd_sc_hd__a21oi_2 kind=unresolved "
    "path=klayout\n"
    "lvs issue=D1 cell=none kind=closed path=magic\n"
    "lvs issue=D2 cell=sky130_fd_sc_hd__a21oi_2 kind=resolved_artifact "
    "path=magic\n"
    "lvs_residual cell=sky130_fd_sc_hd__a21oi_2 transistors=4 "
    "instances=2 cause=proven path=magic\n";

// F13 LVS engine: the same signoff shape with the LVS
// verdict from an in-tree lvs_run (lvs_source=intree): the
// comparison counts in the header, the three per-kind lines,
// and two located mismatches. The DRC verdicts stay on the
// external report in this payload.
const char kSignoffLvsIntreePayload[] =
    "signoff drc=pass lvs=fail antenna=pass stale=0 "
    "drc_categories=145 drc_violations=0 "
    "lvs_source=intree lvs_nets_compared=185 "
    "lvs_pins_compared=612 lvs_mismatches=2 "
    "antenna_net_violations=0 antenna_pin_violations=0 "
    "pv_report=docs/gcd-pv-results.md lvs_report=docs/gcd-lvs-magic.md "
    "fingerprint=0123456789abcdef\n"
    "drc family=m1 categories=8 violations=0\n"
    "drc family=m2 categories=8 violations=0\n"
    "drc family=via categories=6 violations=0\n"
    "lvs_check kind=open mismatches=1\n"
    "lvs_check kind=short mismatches=1\n"
    "lvs_check kind=floating mismatches=0\n"
    "lvs_mismatch kind=open net=n_mid pin=u_cnt/_800_:CK "
    "bbox=100,200,300,400\n"
    "lvs_mismatch kind=short net=n_a other_net=n_b layer=em2 "
    "bbox=500,600,500,700\n";

// Both engines in-tree: the shape the producer actually emits
// for a session that ran drc_run and lvs_run (the demo runs
// lvs_run last). Both source keys are present and the in-tree
// LVS adds its three count keys, so the header carries 16 keys:
// the shape the 15-key header cap used to reject outright,
// leaving the Signoff panel with no verdicts on every real
// post-lvs_run session.
const char kSignoffBothIntreePayload[] =
    "signoff drc=fail lvs=fail antenna=pass stale=0 "
    "drc_source=intree drc_categories=2 drc_violations=1 "
    "lvs_source=intree lvs_nets_compared=185 "
    "lvs_pins_compared=612 lvs_mismatches=2 "
    "antenna_net_violations=0 antenna_pin_violations=0 "
    "pv_report=docs/gcd-pv-results.md lvs_report=docs/gcd-lvs-magic.md "
    "fingerprint=0123456789abcdef\n"
    "drc family=metal1.width categories=1 violations=1\n"
    "drc family=metal1.spacing categories=1 violations=0\n"
    "drc_violation check=metal1.width layer=metal1 net=n_mid "
    "detail=width=30 bbox=2985,6900,3015,7100\n"
    "lvs_check kind=open mismatches=1\n"
    "lvs_check kind=short mismatches=1\n"
    "lvs_check kind=floating mismatches=0\n"
    "lvs_mismatch kind=open net=n_mid pin=u_cnt/_800_:CK "
    "bbox=100,200,300,400\n"
    "lvs_mismatch kind=short net=n_a other_net=n_b layer=em2 "
    "bbox=500,600,500,700\n";
// U6c: an antenna family with one located violation, so the
// antenna slot renders its marker instead of its empty state.
// (The in-tree DRC never emits an antenna family; this
// payload is hand-built to exercise the rule.)
const char kSignoffAntennaPayload[] =
    "signoff drc=fail lvs=pass antenna=fail stale=0 "
    "drc_source=intree drc_categories=1 drc_violations=1 "
    "antenna_net_violations=1 antenna_pin_violations=0 "
    "pv_report=docs/gcd-pv-results.md lvs_report=docs/gcd-lvs-magic.md "
    "fingerprint=0123456789abcdef\n"
    "drc family=antenna categories=1 violations=1\n"
    "drc_violation check=antenna layer=em1 net=clk "
    "detail=ratio=5 bbox=100,100,200,200\n"
    "lvs path=klayout classes_compared=1 classes_equivalent=1 "
    "verdict=pass\n"
    "lvs path=magic classes_compared=1 classes_equivalent=1 "
    "fingers_extracted=1 fingers_reference=1 verdict=pass\n";

void RegisterSignoffCommand(CommandRegistry& registry,
                            const std::string& payload, bool ok,
                            int* calls = nullptr) {
  auto status = registry.Register(
      "signoff_summary", "signoff_summary",
      [payload, ok, calls](CommandContext&,
                           const std::vector<std::string>&) {
        if (calls != nullptr) ++(*calls);
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "no signoff verdicts");
        }
        return CommandResult::Ok(payload);
      });
  EXPECT_TRUE(status.ok());
}

void RegisterFloorplanCommand(CommandRegistry& registry,
                              const std::string& payload, bool ok,
                              int* calls = nullptr) {
  auto status = registry.Register(
      "floorplan_summary", "floorplan_summary",
      [payload, ok, calls](CommandContext&,
                           const std::vector<std::string>&) {
        if (calls != nullptr) ++(*calls);
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "no floorplan");
        }
        return CommandResult::Ok(payload);
      });
  EXPECT_TRUE(status.ok());
}

// A place_summary payload for the placed optloop design: four
// placed instances (three AND2, one BUF) in a 5000 by 3200
// core, HPWL 12345, no overlaps, and a measured post-place
// slack of 0.05 ns for the func_tt scene. The instance
// rectangles are 460 by 2720, the BUFX2 master size in the
// registry fixture, kept here as the AND2/BUF sizes for the
// demo design.
const char kPlacementPayload[] =
    "placement die=0,0,5000,5000 core=0,0,5000,3200 placed=4 total=4 "
    "hpwl=12345 overlaps=0\n"
    "inst name=u1 master=AND2 x=200 y=200 w=460 h=2720\n"
    "inst name=u2 master=AND2 x=900 y=200 w=460 h=2720\n"
    "inst name=u3 master=AND2 x=1600 y=200 w=460 h=2720\n"
    "inst name=u4 master=BUF x=2300 y=200 w=460 h=2720\n"
    "slack scene=func_tt worst_slack_ns=0.05\n";

void RegisterPlacementCommand(CommandRegistry& registry,
                              const std::string& payload, bool ok,
                              int* calls = nullptr) {
  auto status = registry.Register(
      "place_summary", "place_summary",
      [payload, ok, calls](CommandContext&,
                           const std::vector<std::string>&) {
        if (calls != nullptr) ++(*calls);
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "no placement");
        }
        return CommandResult::Ok(payload);
      });
  EXPECT_TRUE(status.ok());
}

TEST(GuiSessionView, DispatchEchoesAndRuns) {
  CommandRegistry registry;
  RegisterPing(registry);
  CommandContext context;
  SessionView view(registry, context);
  const CommandResult result = view.Dispatch("ping", {});
  EXPECT_TRUE(result.ok);
  EXPECT_EQ(result.payload, "pong=1");
  ASSERT_EQ(view.EchoLog().size(), 2u);
  EXPECT_EQ(view.EchoLog()[0], "eos::ping");
  EXPECT_EQ(view.EchoLog()[1], "ok");
  // The output line goes to the log, not the transcript.
  ASSERT_EQ(view.Log().size(), 2u);
  EXPECT_EQ(view.Log()[0].text, "eos::ping");
  EXPECT_EQ(view.Log()[0].severity, "info");
  EXPECT_EQ(view.Log()[1].text, "pong=1");
  EXPECT_EQ(view.Log()[1].severity, "info");
}

TEST(GuiSessionView, DispatchQuotesArgsWithSpaces) {
  CommandRegistry registry;
  RegisterPing(registry);
  CommandContext context;
  SessionView view(registry, context);
  const CommandResult result = view.Dispatch("ping", {"a b", "plain"});
  EXPECT_TRUE(result.ok);
  ASSERT_EQ(view.EchoLog().size(), 2u);
  EXPECT_EQ(view.EchoLog()[0], "eos::ping \"a b\" plain");
  EXPECT_EQ(view.EchoLog()[1], "ok");
}

TEST(GuiSessionView, DispatchUnknownStillEchoed) {
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  const CommandResult result = view.Dispatch("nope", {});
  EXPECT_FALSE(result.ok);
  ASSERT_EQ(view.EchoLog().size(), 2u);
  EXPECT_EQ(view.EchoLog()[0], "eos::nope");
  EXPECT_EQ(view.EchoLog()[1],
            "eos::nope: EOS invalid_command: unknown command: eos::nope");
}

TEST(GuiSessionView, StepStatesFollowSessionFlags) {
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  EXPECT_EQ(view.ReadStep(), StepStatus::kPending);
  EXPECT_EQ(view.ElaborateStep(), StepStatus::kPending);
  EXPECT_EQ(view.GenericStep(), StepStatus::kPending);
  EXPECT_EQ(view.SynthesisStep(), StepStatus::kPending);
  EXPECT_EQ(view.PlacementStep(), StepStatus::kPending);
  EXPECT_EQ(view.CtsStep(), StepStatus::kPending);
  EXPECT_EQ(view.RouteStep(), StepStatus::kPending);
  EXPECT_EQ(view.ExtractStep(), StepStatus::kPending);
  EXPECT_EQ(view.FinishStep(), StepStatus::kPending);
  EXPECT_EQ(view.GdsStep(), StepStatus::kPending);
  EXPECT_EQ(view.EcoStep(), StepStatus::kPending);
  context.synth.parsed = true;
  EXPECT_EQ(view.ReadStep(), StepStatus::kDone);
  context.synth.elaborated = true;
  EXPECT_EQ(view.ElaborateStep(), StepStatus::kDone);
  context.synth.generic_optimized = true;
  EXPECT_EQ(view.GenericStep(), StepStatus::kDone);
  context.synth.mapped = true;
  EXPECT_EQ(view.SynthesisStep(), StepStatus::kDone);
  context.place.placed = true;
  EXPECT_EQ(view.PlacementStep(), StepStatus::kDone);
  context.cts.nets.push_back(CommandContext::CtsSession::NetResult());
  EXPECT_EQ(view.CtsStep(), StepStatus::kDone);
  context.route.routed = true;
  EXPECT_EQ(view.RouteStep(), StepStatus::kDone);
  context.extract.extracted = true;
  EXPECT_EQ(view.ExtractStep(), StepStatus::kDone);
  context.finish.finished = true;
  EXPECT_EQ(view.FinishStep(), StepStatus::kDone);
  context.gds.written = true;
  EXPECT_EQ(view.GdsStep(), StepStatus::kDone);
  context.eco.ran = true;
  EXPECT_EQ(view.EcoStep(), StepStatus::kDone);
  // F11: FloorplanStep is the one model-based contract (F3
  // gave floorplan no session record): it reads the floorplan
  // model, so it flips when a floorplan_summary payload loads,
  // and it agrees with Floorplan().Loaded() on both sides.
  EXPECT_EQ(view.FloorplanStep(), StepStatus::kPending);
  EXPECT_FALSE(view.Floorplan().Loaded());
  RegisterFloorplanCommand(
      registry,
      "floorplan die=0,0,5000,5000 core=0,0,5000,5000 rows=0 "
      "track_grids=0 io_placed=0 io_total=0",
      true);
  view.RefreshFloorplan();
  EXPECT_TRUE(view.Floorplan().Loaded());
  EXPECT_EQ(view.FloorplanStep(), StepStatus::kDone);
}

TEST(GuiSessionView, DispatchSeesSharedContext) {
  CommandRegistry registry;
  auto status = registry.Register(
      "mark_parsed", "mark_parsed",
      [](CommandContext& ctx, const std::vector<std::string>&) {
        ctx.synth.parsed = true;
        return CommandResult::Ok("");
      });
  EXPECT_TRUE(status.ok());
  CommandContext context;
  SessionView view(registry, context);
  EXPECT_EQ(view.ReadStep(), StepStatus::kPending);
  const CommandResult result = view.Dispatch("mark_parsed", {});
  EXPECT_TRUE(result.ok);
  EXPECT_EQ(view.ReadStep(), StepStatus::kDone);
}

void RegisterOkCommand(CommandRegistry& registry,
                       const std::string& name) {
  auto status = registry.Register(
      name, name,
      [](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Ok("");
      });
  EXPECT_TRUE(status.ok());
}

TEST(GuiSessionView, DispatchNavigatesToCommandResults) {
  using Destination = SessionView::ResultDestination;
  CommandRegistry registry;
  for (const std::string& name :
       {"elaborate", "synth_generic", "synth_map", "synth_blocks",
        "synth_issues", "read_verilog", "run_timing", "report_clock",
        "create_scenario"}) {
    RegisterOkCommand(registry, name);
  }
  CommandContext context;
  SessionView view(registry, context);
  const std::pair<const char*, Destination> cases[] = {
      {"elaborate", Destination::kSynthesis},
      {"synth_generic", Destination::kOptLog},
      {"synth_map", Destination::kResults},
      {"synth_blocks", Destination::kCenter},
      {"synth_issues", Destination::kIssues},
      {"read_verilog", Destination::kSources},
      {"run_timing", Destination::kTiming},
      {"report_clock", Destination::kResults},
      {"create_scenario", Destination::kNone},
  };
  for (const auto& [name, want] : cases) {
    ASSERT_TRUE(view.Dispatch(name, {}).ok) << name;
    EXPECT_EQ(view.TakeNavigation(), want) << name;
    // Consumed once: the next take finds nothing pending.
    EXPECT_EQ(view.TakeNavigation(), Destination::kNone) << name;
  }
}

TEST(GuiSessionView, FailedDispatchNavigatesNowhere) {
  using Destination = SessionView::ResultDestination;
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  ASSERT_FALSE(view.Dispatch("nope", {}).ok);
  EXPECT_EQ(view.TakeNavigation(), Destination::kNone);
}

const char kFlatPayload[] =
    "top=optloop\n"
    "node path=optloop module=optloop ports=a,b,c,d,y1,y2\n";

const char kNestedPayload[] =
    "top=top\n"
    "node path=top module=top ports=a,b,sel,y\n"
    "node path=top/u_ctrl module=ctrl ports=sel,op\n"
    "node path=top/u_mid module=mid ports=a,b,y\n"
    "node path=top/u_mid/u_add module=adder ports=a,b,y\n";

TEST(HierarchyModel, ParsesFlatPayload) {
  HierarchyModel model;
  ASSERT_TRUE(model.LoadPayload(kFlatPayload));
  EXPECT_FALSE(model.Empty());
  const HierarchyNode* root = model.Root();
  ASSERT_NE(root, nullptr);
  EXPECT_EQ(root->path, "optloop");
  EXPECT_EQ(root->module, "optloop");
  EXPECT_EQ(root->ports,
            std::vector<std::string>({"a", "b", "c", "d", "y1", "y2"}));
  EXPECT_TRUE(root->children.empty());
  EXPECT_EQ(model.Find("optloop"), root);
  EXPECT_EQ(model.Find("optloop/nope"), nullptr);
}

TEST(HierarchyModel, ParsesNestedPayload) {
  HierarchyModel model;
  ASSERT_TRUE(model.LoadPayload(kNestedPayload));
  const HierarchyNode* root = model.Root();
  ASSERT_NE(root, nullptr);
  ASSERT_EQ(root->children.size(), 2u);
  EXPECT_EQ(root->children[0].path, "top/u_ctrl");
  EXPECT_EQ(root->children[1].path, "top/u_mid");
  ASSERT_EQ(root->children[1].children.size(), 1u);
  EXPECT_EQ(root->children[1].children[0].path, "top/u_mid/u_add");
  EXPECT_EQ(model.Find("top/u_mid/u_add"), &root->children[1].children[0]);
  EXPECT_EQ(model.Find("top/u_mid/nope"), nullptr);
  EXPECT_EQ(model.Find(""), nullptr);
  EXPECT_EQ(model.Find("other"), nullptr);
}

TEST(HierarchyModel, RejectsMalformedPayloads) {
  const char* bad[] = {
      // No top line.
      "node path=top module=top ports=a\n",
      // Empty top.
      "top=\nnode path=top module=top ports=a\n",
      // Unknown key.
      "top=top\nnode path=top module=top ports=a extra=1\n",
      // Missing ports.
      "top=top\nnode path=top module=top\n",
      // Duplicate path.
      "top=top\nnode path=top module=top ports=a\n"
      "node path=top module=top ports=a\n",
      // Child without parent.
      "top=top\nnode path=top/u_mid module=mid ports=a\n",
      // Empty path component.
      "top=top\nnode path=top/ module=top ports=a\n",
      // Root path does not match top.
      "top=top\nnode path=other module=other ports=a\n",
  };
  for (const char* payload : bad) {
    HierarchyModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << "payload: " << payload;
    EXPECT_TRUE(model.Empty());
  }
}

TEST(HierarchyModel, SelectionFollowsTheTree) {
  HierarchyModel model;
  ASSERT_TRUE(model.LoadPayload(kNestedPayload));
  EXPECT_FALSE(model.HasSelection());
  EXPECT_FALSE(model.Select("top/nope"));
  EXPECT_FALSE(model.HasSelection());
  ASSERT_TRUE(model.Select("top/u_mid/u_add"));
  EXPECT_EQ(model.SelectedPath(), "top/u_mid/u_add");
  model.ClearSelection();
  EXPECT_FALSE(model.HasSelection());
  // A reload that drops the selected path clears the selection.
  ASSERT_TRUE(model.Select("top/u_ctrl"));
  ASSERT_TRUE(model.LoadPayload(kFlatPayload));
  EXPECT_FALSE(model.HasSelection());
}

// U3: the collateral fixture: the filelist, two RTL files with
// their modules, and the SDC, which declares no modules.
const char kCollateralPayload[] =
    "top=clk_top\n"
    "file path=/tmp/design.f kind=filelist modules=\n"
    "file path=/tmp/rtl/clk_top.v kind=rtl modules=clk_top\n"
    "file path=/tmp/rtl/clk_div.v kind=rtl modules=clk_div\n"
    "file path=/tmp/clk_top.sdc kind=sdc modules=\n";

TEST(CollateralModel, ParsesPayloadAndGroupsByModule) {
  CollateralModel model;
  ASSERT_TRUE(model.LoadPayload(kCollateralPayload));
  EXPECT_FALSE(model.Empty());
  EXPECT_EQ(model.Top(), "clk_top");
  ASSERT_EQ(model.Files().size(), 4u);
  // The top block owns its RTL plus the design-level files
  // (filelist and SDC, which declare no modules).
  const std::vector<const CollateralFile*> top_files =
      model.FilesForModule("clk_top");
  ASSERT_EQ(top_files.size(), 3u);
  EXPECT_EQ(top_files[0]->path, "/tmp/design.f");
  EXPECT_EQ(top_files[1]->path, "/tmp/rtl/clk_top.v");
  EXPECT_EQ(top_files[2]->path, "/tmp/clk_top.sdc");
  // A leaf owns only its own RTL.
  const std::vector<const CollateralFile*> div_files =
      model.FilesForModule("clk_div");
  ASSERT_EQ(div_files.size(), 1u);
  EXPECT_EQ(div_files[0]->path, "/tmp/rtl/clk_div.v");
  EXPECT_EQ(model.KindCount("clk_top", CollateralKind::kRtl), 1);
  EXPECT_EQ(model.KindCount("clk_top", CollateralKind::kSdc), 1);
  EXPECT_EQ(model.KindCount("clk_top", CollateralKind::kFilelist), 1);
  EXPECT_EQ(model.KindCount("clk_div", CollateralKind::kSdc), 0);
  EXPECT_EQ(model.KindCount("clk_div", CollateralKind::kUpf), 0);
}

TEST(CollateralModel, DisabledReasonsDistinguishBlockFromGlobal) {
  CollateralModel model;
  ASSERT_TRUE(model.LoadPayload(kCollateralPayload));
  // SDC exists in the model but not for the leaf: a block-level
  // reason.
  EXPECT_EQ(model.DisabledReason("clk_div", CollateralKind::kSdc),
            "no SDC collateral for this block");
  // UPF and Tcl appear nowhere: the global reason.
  EXPECT_EQ(model.DisabledReason("clk_div", CollateralKind::kUpf),
            "EOS has no UPF collateral");
  EXPECT_EQ(model.DisabledReason("clk_div", CollateralKind::kTcl),
            "EOS has no Tcl collateral");
  // An available kind carries no reason.
  EXPECT_EQ(model.DisabledReason("clk_top", CollateralKind::kSdc), "");
  // Badges are the non-RTL kinds, in toggle order.
  EXPECT_EQ(model.BadgeKinds("clk_top"),
            std::vector<CollateralKind>(
                {CollateralKind::kSdc, CollateralKind::kFilelist}));
  EXPECT_TRUE(model.BadgeKinds("clk_div").empty());
}

TEST(CollateralModel, RejectsMalformedPayloads) {
  const char* bad[] = {
      "",
      // No top line.
      "file path=/tmp/a.v kind=rtl modules=a\n",
      // Unknown kind (UPF has no producer).
      "top=t\nfile path=/tmp/a.v kind=upf modules=\n",
      // Duplicate path.
      "top=t\n"
      "file path=/tmp/a.v kind=rtl modules=a\n"
      "file path=/tmp/a.v kind=rtl modules=a\n",
      // Duplicate module in one file.
      "top=t\nfile path=/tmp/a.v kind=rtl modules=a,a\n",
      // Not a plain identifier.
      "top=t\nfile path=/tmp/a.v kind=rtl modules=a-b\n",
      // Wrong key order.
      "top=t\nfile path=/tmp/a.v modules=a kind=rtl\n",
      // Trailing comma in the module list.
      "top=t\nfile path=/tmp/a.v kind=rtl modules=a,\n",
      // Garbage.
      "garbage\n",
  };
  for (const char* payload : bad) {
    CollateralModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << "payload: " << payload;
    EXPECT_TRUE(model.Empty());
  }
  // A malformed reload keeps the previous files.
  CollateralModel model;
  ASSERT_TRUE(model.LoadPayload(kCollateralPayload));
  EXPECT_FALSE(model.LoadPayload("garbage\n"));
  EXPECT_EQ(model.Top(), "clk_top");
  ASSERT_EQ(model.Files().size(), 4u);
  // A good reload replaces them.
  ASSERT_TRUE(model.LoadPayload(
      "top=other\n"
      "file path=/tmp/other.v kind=rtl modules=other\n"));
  EXPECT_EQ(model.Top(), "other");
  ASSERT_EQ(model.Files().size(), 1u);
  model.Clear();
  EXPECT_TRUE(model.Empty());
}

void RegisterHierarchyCommand(CommandRegistry& registry,
                              const std::string& payload, bool ok) {
  auto status = registry.Register(
      "synth_hierarchy", "synth_hierarchy",
      [payload, ok](CommandContext&, const std::vector<std::string>&) {
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "no elaborated design");
        }
        return CommandResult::Ok(payload);
      });
  EXPECT_TRUE(status.ok());
}

TEST(GuiSessionView, RefreshHierarchyPopulatesModelWithoutEcho) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshHierarchy();
  EXPECT_FALSE(view.Hierarchy().Empty());
  ASSERT_NE(view.Hierarchy().Root(), nullptr);
  EXPECT_EQ(view.Hierarchy().Root()->path, "top");
  ASSERT_TRUE(view.SelectHierarchyPath("top/u_mid"));
  EXPECT_EQ(view.SelectedHierarchyPath(), "top/u_mid");
  EXPECT_FALSE(view.SelectHierarchyPath("top/nope"));
  EXPECT_EQ(view.SelectedHierarchyPath(), "top/u_mid");
  EXPECT_TRUE(view.EchoLog().empty());
}

TEST(GuiSessionView, RefreshHierarchyClearsWhenNotElaborated) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshHierarchy();
  ASSERT_FALSE(view.Hierarchy().Empty());
  ASSERT_TRUE(view.SelectHierarchyPath("top/u_ctrl"));
  context.synth.elaborated = false;
  view.RefreshHierarchy();
  EXPECT_TRUE(view.Hierarchy().Empty());
  EXPECT_FALSE(view.Hierarchy().HasSelection());
}

TEST(GuiSessionView, RefreshHierarchyStaysEmptyOnFailedQuery) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshHierarchy();
  ASSERT_FALSE(view.Hierarchy().Empty());
  // A failing query clears the model: use a fresh registry whose
  // command fails, since a second registration is rejected.
  CommandRegistry failing;
  RegisterHierarchyCommand(failing, "", false);
  CommandContext failing_ctx;
  failing_ctx.synth.elaborated = true;
  SessionView failing_view(failing, failing_ctx);
  failing_view.RefreshHierarchy();
  EXPECT_TRUE(failing_view.Hierarchy().Empty());
}

TEST(GuiSessionView, RefreshHierarchyClearsOnMalformedPayload) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, "garbage\n", true);
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshHierarchy();
  EXPECT_TRUE(view.Hierarchy().Empty());
}

// U3: the stub synth_files command. The payload is held by
// shared pointer so a test can flip it between a good payload
// and garbage and watch the model keep its last good record.
void RegisterSynthFilesCommand(
    CommandRegistry& registry,
    const std::shared_ptr<std::string>& payload, bool ok) {
  auto status = registry.Register(
      "synth_files", "synth_files",
      [payload, ok](CommandContext&, const std::vector<std::string>&) {
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "no file list");
        }
        return CommandResult::Ok(*payload);
      });
  EXPECT_TRUE(status.ok());
}

TEST(GuiSessionView, RefreshCollateralPopulatesModelWithoutEcho) {
  CommandRegistry registry;
  auto payload = std::make_shared<std::string>(kCollateralPayload);
  RegisterSynthFilesCommand(registry, payload, true);
  CommandContext context;
  context.synth.filelist_path = "/tmp/design.f";
  SessionView view(registry, context);
  view.RefreshCollateral();
  EXPECT_FALSE(view.Collateral().Empty());
  EXPECT_EQ(view.Collateral().Top(), "clk_top");
  EXPECT_EQ(view.Collateral().KindCount("clk_div", CollateralKind::kRtl),
            1);
  EXPECT_TRUE(view.EchoLog().empty());
}

TEST(GuiSessionView, RefreshCollateralClearsWithoutFilelist) {
  CommandRegistry registry;
  auto payload = std::make_shared<std::string>(kCollateralPayload);
  RegisterSynthFilesCommand(registry, payload, true);
  CommandContext context;
  context.synth.filelist_path = "/tmp/design.f";
  SessionView view(registry, context);
  view.RefreshCollateral();
  ASSERT_FALSE(view.Collateral().Empty());
  // A read_verilog session has no list to group by: the model
  // clears silently, like the hierarchy when not elaborated.
  context.synth.filelist_path.clear();
  view.RefreshCollateral();
  EXPECT_TRUE(view.Collateral().Empty());
}

TEST(GuiSessionView, RefreshCollateralKeepsPreviousOnMalformedPayload) {
  CommandRegistry registry;
  auto payload = std::make_shared<std::string>(kCollateralPayload);
  RegisterSynthFilesCommand(registry, payload, true);
  CommandContext context;
  context.synth.filelist_path = "/tmp/design.f";
  SessionView view(registry, context);
  view.RefreshCollateral();
  ASSERT_FALSE(view.Collateral().Empty());
  *payload = "garbage\n";
  view.RefreshCollateral();
  EXPECT_EQ(view.Collateral().Top(), "clk_top");
  ASSERT_EQ(view.Collateral().Files().size(), 4u);
}

const char kDiagramTopPayload[] =
    "module=top\n"
    "parent port=a direction=in\n"
    "parent port=b direction=in\n"
    "parent port=sel direction=in\n"
    "parent port=y direction=out\n"
    "block instance=u_ctrl module=ctrl ports=sel:in,op:out\n"
    "block instance=u_mid module=mid ports=a:in,b:in,y:out\n"
    "net name=a blocks=u_mid:a terminals=a\n"
    "net name=b blocks=u_mid:b terminals=b\n"
    "net name=m blocks=u_mid:y terminals=\n"
    "net name=op blocks=u_ctrl:op terminals=\n"
    "net name=sel blocks=u_ctrl:sel terminals=sel\n"
    "net name=y blocks= terminals=y\n";

const char kDiagramMidPayload[] =
    "module=mid\n"
    "parent port=a direction=in\n"
    "parent port=b direction=in\n"
    "parent port=y direction=out\n"
    "block instance=u_add module=adder ports=a:in,b:in,y:out\n"
    "net name=a blocks=u_add:a terminals=a\n"
    "net name=b blocks=u_add:b terminals=b\n"
    "net name=y blocks=u_add:y terminals=y\n";

// A cone fixture: u_ctrl drives u_mid through op, u_mid drives
// u_out through y, op also feeds the sibling u_side, and sel
// also feeds u_other, so the cone of u_mid has sibling branches
// that must stay out.
const char kDiagramConePayload[] =
    "module=top\n"
    "parent port=a direction=in\n"
    "parent port=b direction=in\n"
    "parent port=sel direction=in\n"
    "parent port=y direction=out\n"
    "parent port=q direction=out\n"
    "block instance=u_ctrl module=ctrl ports=sel:in,op:out\n"
    "block instance=u_mid module=mid ports=op:in,a:in,y:out\n"
    "block instance=u_out module=out ports=y:in,done:out\n"
    "block instance=u_side module=side ports=op:in,q:out\n"
    "block instance=u_other module=other ports=sel:in,r:out\n"
    "net name=a blocks=u_mid:a terminals=a\n"
    "net name=b blocks= terminals=b\n"
    "net name=sel blocks=u_ctrl:sel,u_other:sel terminals=sel\n"
    "net name=op blocks=u_ctrl:op,u_mid:op,u_side:op terminals=\n"
    "net name=y blocks=u_mid:y,u_out:y terminals=\n"
    "net name=done blocks=u_out:done terminals=y\n"
    "net name=q blocks=u_side:q terminals=q\n"
    "net name=r blocks=u_other:r terminals=\n";

const char kDiagramLeafPayload[] =
    "module=adder\n"
    "parent port=a direction=in\n"
    "parent port=b direction=in\n"
    "parent port=y direction=out\n"
    "net name=a blocks= terminals=a\n"
    "net name=b blocks= terminals=b\n"
    "net name=y blocks= terminals=y\n";

const char kDiagramFlatPayload[] =
    "module=optloop\n"
    "parent port=a direction=in\n"
    "parent port=b direction=in\n"
    "parent port=c direction=in\n"
    "parent port=d direction=in\n"
    "parent port=y1 direction=out\n"
    "parent port=y2 direction=out\n"
    "net name=a blocks= terminals=a\n"
    "net name=b blocks= terminals=b\n"
    "net name=c blocks= terminals=c\n"
    "net name=d blocks= terminals=d\n"
    "net name=y1 blocks= terminals=y1\n"
    "net name=y2 blocks= terminals=y2\n";

// The U4 styled payload: a clock net (width 1, kind=clock) and
// two buses (width 8), one of them with an explicit kind=signal.
const char kDiagramStyledPayload[] =
    "module=top\n"
    "parent port=clk direction=in\n"
    "parent port=data direction=in\n"
    "parent port=y direction=out\n"
    "block instance=u_div module=div ports=clk:in,q:out\n"
    "block instance=u_reg module=reg ports=clk:in,d:in,q:out\n"
    "net name=clk blocks=u_div:clk,u_reg:clk terminals=clk width=1 "
    "kind=clock\n"
    "net name=data blocks=u_reg:d terminals=data width=8\n"
    "net name=q blocks=u_div:q,u_reg:q terminals=y width=8 kind=signal\n";

TEST(DiagramModel, ParsesTopPayload) {
  DiagramModel model;
  ASSERT_TRUE(model.LoadPayload(kDiagramTopPayload));
  EXPECT_FALSE(model.Empty());
  EXPECT_EQ(model.Module(), "top");
  ASSERT_EQ(model.ParentPorts().size(), 4u);
  EXPECT_EQ(model.ParentPorts()[0].name, "a");
  EXPECT_EQ(model.ParentPorts()[0].direction, "in");
  EXPECT_EQ(model.ParentPorts()[3].name, "y");
  EXPECT_EQ(model.ParentPorts()[3].direction, "out");
  ASSERT_EQ(model.Blocks().size(), 2u);
  EXPECT_EQ(model.Blocks()[0].instance, "u_ctrl");
  EXPECT_EQ(model.Blocks()[0].module, "ctrl");
  ASSERT_EQ(model.Blocks()[0].ports.size(), 2u);
  EXPECT_EQ(model.Blocks()[0].ports[0].name, "sel");
  EXPECT_EQ(model.Blocks()[0].ports[1].direction, "out");
  EXPECT_EQ(model.Blocks()[1].instance, "u_mid");
  const DiagramBlock* mid = model.FindBlock("u_mid");
  ASSERT_NE(mid, nullptr);
  EXPECT_EQ(mid->module, "mid");
  EXPECT_EQ(model.FindBlock("u_nope"), nullptr);
  ASSERT_EQ(model.Nets().size(), 6u);
  const DiagramNet& m = model.Nets()[2];
  EXPECT_EQ(m.name, "m");
  ASSERT_EQ(m.endpoints.size(), 1u);
  EXPECT_EQ(m.endpoints[0].block, "u_mid");
  EXPECT_EQ(m.endpoints[0].port, "y");
  EXPECT_TRUE(m.terminals.empty());
  const DiagramNet& y = model.Nets()[5];
  EXPECT_EQ(y.name, "y");
  EXPECT_TRUE(y.endpoints.empty());
  ASSERT_EQ(y.terminals.size(), 1u);
  EXPECT_EQ(y.terminals[0], "y");
}

TEST(DiagramModel, ParsesLeafAndFlatPayloads) {
  DiagramModel leaf;
  ASSERT_TRUE(leaf.LoadPayload(kDiagramLeafPayload));
  EXPECT_EQ(leaf.Module(), "adder");
  EXPECT_TRUE(leaf.Blocks().empty());
  ASSERT_EQ(leaf.Nets().size(), 3u);
  EXPECT_TRUE(leaf.Nets()[0].endpoints.empty());
  DiagramModel flat;
  ASSERT_TRUE(flat.LoadPayload(kDiagramFlatPayload));
  EXPECT_EQ(flat.Module(), "optloop");
  EXPECT_TRUE(flat.Blocks().empty());
  ASSERT_EQ(flat.ParentPorts().size(), 6u);
  ASSERT_EQ(flat.Nets().size(), 6u);
}

TEST(DiagramModel, ParsesWidthAndKindFields) {
  DiagramModel model;
  ASSERT_TRUE(model.LoadPayload(kDiagramStyledPayload));
  ASSERT_EQ(model.Nets().size(), 3u);
  EXPECT_EQ(model.Nets()[0].name, "clk");
  EXPECT_EQ(model.Nets()[0].width, 1);
  EXPECT_TRUE(model.Nets()[0].clock);
  EXPECT_EQ(DiagramNetLabel(model.Nets()[0]), "clk");
  EXPECT_EQ(model.Nets()[1].name, "data");
  EXPECT_EQ(model.Nets()[1].width, 8);
  EXPECT_FALSE(model.Nets()[1].clock);
  EXPECT_EQ(DiagramNetLabel(model.Nets()[1]), "data [8]");
  EXPECT_EQ(model.Nets()[2].name, "q");
  EXPECT_EQ(model.Nets()[2].width, 8);
  EXPECT_FALSE(model.Nets()[2].clock);
  EXPECT_EQ(DiagramNetLabel(model.Nets()[2]), "q [8]");
  // A payload from before the fields existed still parses:
  // the width reads unknown (0), no net is a clock, and the
  // label is the bare name.
  DiagramModel old;
  ASSERT_TRUE(old.LoadPayload(kDiagramLeafPayload));
  EXPECT_EQ(old.Nets()[0].width, 0);
  EXPECT_FALSE(old.Nets()[0].clock);
  EXPECT_EQ(DiagramNetLabel(old.Nets()[0]), "a");
}

TEST(DiagramModel, RejectsMalformedWidthAndKind) {
  const char* bad[] = {
      // Width of zero: no wire carries it.
      "module=top\nparent port=a direction=in\n"
      "net name=n blocks= terminals=a width=0\n",
      // Width that is not a number.
      "module=top\nparent port=a direction=in\n"
      "net name=n blocks= terminals=a width=wide\n",
      // Empty width value.
      "module=top\nparent port=a direction=in\n"
      "net name=n blocks= terminals=a width=\n",
      // A kind that is neither clock nor signal.
      "module=top\nparent port=a direction=in\n"
      "net name=n blocks= terminals=a width=1 kind=reset\n",
      // The width key twice.
      "module=top\nparent port=a direction=in\n"
      "net name=n blocks= terminals=a width=1 width=2\n",
      // An unknown key is not an optional field.
      "module=top\nparent port=a direction=in\n"
      "net name=n blocks= terminals=a foo=1\n",
  };
  for (const char* payload : bad) {
    DiagramModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << payload;
    EXPECT_TRUE(model.Empty());
  }
}

TEST(DiagramModel, RejectsMalformedPayloads) {
  const char* bad[] = {
      // No module line.
      "parent port=a direction=in\n",
      // Empty module.
      "module=\n",
      // Unknown key.
      "module=top\nblock instance=x module=m ports=a:in extra=1\n",
      // Duplicate block.
      "module=top\nblock instance=x module=m ports=a:in\n"
      "block instance=x module=m ports=a:in\n",
      // Duplicate net.
      "module=top\nparent port=a direction=in\n"
      "net name=n blocks= terminals=a\n"
      "net name=n blocks= terminals=a\n",
      // Endpoint on an unknown block.
      "module=top\nparent port=a direction=in\n"
      "net name=n blocks=nope:a terminals=\n",
      // Endpoint on an unknown port.
      "module=top\nblock instance=x module=m ports=a:in\n"
      "net name=n blocks=x:nope terminals=\n",
      // Terminal on an unknown parent port.
      "module=top\nnet name=n blocks= terminals=nope\n",
      // Unknown direction.
      "module=top\nparent port=a direction=sideways\n",
      // Port without a direction.
      "module=top\nblock instance=x module=m ports=a\n",
      // Net with neither endpoints nor terminals.
      "module=top\nnet name=n blocks= terminals=\n",
      // Empty net name.
      "module=top\nnet name= blocks= terminals=a\n",
  };
  for (const char* payload : bad) {
    DiagramModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << "payload: " << payload;
    EXPECT_TRUE(model.Empty());
  }
}

TEST(DiagramModel, RejectsMalformedKeepsPreviousDiagram) {
  DiagramModel model;
  ASSERT_TRUE(model.LoadPayload(kDiagramTopPayload));
  EXPECT_FALSE(model.LoadPayload("garbage\n"));
  EXPECT_EQ(model.Module(), "top");
  EXPECT_EQ(model.Blocks().size(), 2u);
}

TEST(DiagramModel, ReloadReplacesPreviousDiagram) {
  DiagramModel model;
  ASSERT_TRUE(model.LoadPayload(kDiagramTopPayload));
  ASSERT_TRUE(model.LoadPayload(kDiagramLeafPayload));
  EXPECT_EQ(model.Module(), "adder");
  EXPECT_TRUE(model.Blocks().empty());
}

TEST(DiagramModel, FaninFanoutCones) {
  DiagramModel model;
  ASSERT_TRUE(model.LoadPayload(kDiagramConePayload));
  EXPECT_EQ(FaninCone(model, "u_mid"), std::set<std::string>({"u_ctrl"}));
  EXPECT_EQ(FanoutCone(model, "u_mid"), std::set<std::string>({"u_out"}));
  EXPECT_TRUE(FaninCone(model, "u_ctrl").empty());
  EXPECT_EQ(FanoutCone(model, "u_ctrl"),
            (std::set<std::string>{"u_mid", "u_out", "u_side"}));
  EXPECT_TRUE(FaninCone(model, "nope").empty());
  EXPECT_TRUE(FanoutCone(model, "nope").empty());
}

TEST(DiagramModel, ConeNetSpokesHighlightsOnlyConeSpokes) {
  DiagramModel model;
  ASSERT_TRUE(model.LoadPayload(kDiagramConePayload));
  // The op spoke to u_mid is in the cone, the sibling spoke to
  // u_side is not; the sel spoke to the sel terminal is in the
  // cone, the sibling spoke to u_other is not.
  EXPECT_EQ(ConeNetSpokes(model, "u_mid"),
            (std::set<std::pair<std::string, std::size_t>>{
                {"a", 1}, {"sel", 2}, {"op", 1}, {"y", 1}, {"done", 1}}));
  EXPECT_EQ(ConeNetSpokes(model, "u_ctrl"),
            (std::set<std::pair<std::string, std::size_t>>{
                {"sel", 2},
                {"op", 1},
                {"op", 2},
                {"y", 1},
                {"done", 1},
                {"q", 1}}));
  EXPECT_TRUE(ConeNetSpokes(model, "nope").empty());
}

TEST(BreadcrumbPaths, BuildsPrefixes) {
  EXPECT_EQ(BreadcrumbPaths("top/u_mid/u_add"),
            std::vector<std::string>(
                {"top", "top/u_mid", "top/u_mid/u_add"}));
  EXPECT_EQ(BreadcrumbPaths("top"), std::vector<std::string>({"top"}));
  EXPECT_TRUE(BreadcrumbPaths("").empty());
  EXPECT_TRUE(BreadcrumbPaths("top//x").empty());
  EXPECT_TRUE(BreadcrumbPaths("/top").empty());
  // A trailing slash yields no empty component under the
  // getline split, so it is ignored: "top/" crumbs to "top".
  EXPECT_EQ(BreadcrumbPaths("top/"), std::vector<std::string>({"top"}));
}

TEST(FindModel, WildcardMatchBasics) {
  using eos::ui::FindModel;
  EXPECT_TRUE(FindModel::WildcardMatch("u_add", "u_add"));
  EXPECT_TRUE(FindModel::WildcardMatch("*u_add*", "top_u_add_x"));
  EXPECT_TRUE(FindModel::WildcardMatch("top/*", "top/u_mid"));
  EXPECT_TRUE(FindModel::WildcardMatch("u_?dd", "u_add"));
  EXPECT_TRUE(FindModel::WildcardMatch("*", ""));
  EXPECT_TRUE(FindModel::WildcardMatch("", ""));
  EXPECT_FALSE(FindModel::WildcardMatch("u_add", "u_adder"));
  EXPECT_FALSE(FindModel::WildcardMatch("u_?dd", "u_ad"));
  EXPECT_FALSE(FindModel::WildcardMatch("top/*", "top"));
  EXPECT_FALSE(FindModel::WildcardMatch("", "x"));
  // Case-sensitive: names in the session are.
  EXPECT_FALSE(FindModel::WildcardMatch("U_ADD", "u_add"));
}

// The Find index over the nested hierarchy, the top diagram,
// and a filelist panels record: the same fixtures the session
// tests use, loaded into the models directly.
struct FindFixture {
  HierarchyModel hierarchy;
  DiagramModel diagram;
  SchematicModel schematic;
  PanelsModel panels;
  FindModel find;
  FindFixture() {
    EXPECT_TRUE(hierarchy.LoadPayload(kNestedPayload));
    EXPECT_TRUE(diagram.LoadPayload(kDiagramTopPayload));
    panels.parsed = true;
    panels.top = "top";
    panels.filelist_path = "design.f";
    panels.filelist_files = {"rtl/top.v", "rtl/mid.v"};
    find.Build(hierarchy, diagram, "top", schematic, panels);
  }
};

int CountKind(const std::vector<FindEntry>& results, FindEntry::Kind kind) {
  int count = 0;
  for (const FindEntry& entry : results) {
    if (entry.kind == kind) ++count;
  }
  return count;
}

TEST(FindModel, FindsInstanceByNameAndByPath) {
  FindFixture fixture;
  FindQuery by_name;
  by_name.pattern = "*u_add*";
  const std::vector<FindEntry> named = fixture.find.Search(by_name);
  ASSERT_EQ(named.size(), 1u);
  EXPECT_EQ(named[0].kind, FindEntry::Kind::kInstance);
  EXPECT_EQ(named[0].name, "u_add");
  EXPECT_EQ(named[0].path, "top/u_mid/u_add");
  EXPECT_EQ(named[0].detail, "adder");
  // A full-path pattern matches the path, not the name.
  FindQuery by_path;
  by_path.pattern = "top/u_mid/*";
  const std::vector<FindEntry> pathed = fixture.find.Search(by_path);
  ASSERT_EQ(pathed.size(), 1u);
  EXPECT_EQ(pathed[0].path, "top/u_mid/u_add");
}

TEST(FindModel, FindsNetsAndPinsWithOwners) {
  FindFixture fixture;
  FindQuery query;
  query.pattern = "sel";
  const std::vector<FindEntry> results = fixture.find.Search(query);
  // The net sel at the top level, then the pin sel on top and
  // on u_ctrl (the diagram's duplicates of the hierarchy's
  // ports collapse into the hierarchy's entries).
  ASSERT_EQ(results.size(), 3u);
  EXPECT_EQ(results[0].kind, FindEntry::Kind::kNet);
  EXPECT_EQ(results[0].path, "top");
  EXPECT_EQ(results[1].kind, FindEntry::Kind::kPin);
  EXPECT_EQ(results[1].path, "top");
  EXPECT_EQ(results[2].kind, FindEntry::Kind::kPin);
  EXPECT_EQ(results[2].path, "top/u_ctrl");
}

TEST(FindModel, KindFiltersAndScope) {
  FindFixture fixture;
  FindQuery instances_only;
  instances_only.pattern = "*";
  instances_only.nets = false;
  instances_only.pins = false;
  instances_only.files = false;
  EXPECT_EQ(fixture.find.Search(instances_only).size(), 4u);

  // Scoped to u_mid's subtree: its two instances and their
  // six pins; no nets (the diagram is the top level), no
  // files (files live outside the hierarchy).
  FindQuery scoped;
  scoped.pattern = "*";
  scoped.scope_path = "top/u_mid";
  const std::vector<FindEntry> results = fixture.find.Search(scoped);
  EXPECT_EQ(results.size(), 8u);
  EXPECT_EQ(CountKind(results, FindEntry::Kind::kInstance), 2);
  EXPECT_EQ(CountKind(results, FindEntry::Kind::kPin), 6);
  EXPECT_EQ(CountKind(results, FindEntry::Kind::kFile), 0);
}

TEST(FindModel, FindsFilesByNameAndPath) {
  FindFixture fixture;
  FindQuery by_extension;
  by_extension.pattern = "*.v";
  by_extension.instances = false;
  by_extension.nets = false;
  by_extension.pins = false;
  const std::vector<FindEntry> results = fixture.find.Search(by_extension);
  ASSERT_EQ(results.size(), 2u);
  EXPECT_EQ(results[0].path, "rtl/top.v");
  EXPECT_EQ(results[0].detail, "filelist entry");
  EXPECT_EQ(results[1].path, "rtl/mid.v");
  FindQuery by_name;
  by_name.pattern = "design.f";
  const std::vector<FindEntry> named = fixture.find.Search(by_name);
  ASSERT_EQ(named.size(), 1u);
  EXPECT_EQ(named[0].kind, FindEntry::Kind::kFile);
  EXPECT_EQ(named[0].detail, "filelist");
}

TEST(FindModel, NoMatchAndEmptyPattern) {
  FindFixture fixture;
  FindQuery query;
  query.pattern = "zzz*";
  EXPECT_TRUE(fixture.find.Search(query).empty());
  query.pattern = "";
  EXPECT_TRUE(fixture.find.Search(query).empty());
}

void RegisterBlocksCommand(CommandRegistry& registry,
                           std::vector<std::string>* seen_module) {
  auto status = registry.Register(
      "synth_blocks", "synth_blocks <module>",
      [seen_module](CommandContext&,
                    const std::vector<std::string>& args) {
        if (args.size() != 1) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "need a module");
        }
        if (seen_module != nullptr) *seen_module = args;
        if (args[0] == "mid") return CommandResult::Ok(kDiagramMidPayload);
        if (args[0] == "top") return CommandResult::Ok(kDiagramTopPayload);
        if (args[0] == "optloop") {
          return CommandResult::Ok(kDiagramFlatPayload);
        }
        // A leaf module has no sub-blocks: the real command
        // returns an empty diagram, not a failure, so the
        // center shows the no-diagram placeholder.
        if (args[0] == "adder") {
          return CommandResult::Ok("module=adder\n");
        }
        return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                   "unknown module");
      });
  EXPECT_TRUE(status.ok());
}

void RegisterStyledBlocksCommand(CommandRegistry& registry) {
  auto status = registry.Register(
      "synth_blocks", "synth_blocks <module>",
      [](CommandContext&, const std::vector<std::string>& args) {
        if (args.size() == 1 && args[0] == "top") {
          return CommandResult::Ok(kDiagramStyledPayload);
        }
        return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                   "unknown module");
      });
  EXPECT_TRUE(status.ok());
}

void RegisterMutableHierarchyCommand(CommandRegistry& registry,
                                     std::string& payload) {
  auto status = registry.Register(
      "synth_hierarchy", "synth_hierarchy",
      [&payload](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Ok(payload);
      });
  EXPECT_TRUE(status.ok());
}

TEST(GuiSessionView, RefreshDiagramPopulatesModelWithoutEcho) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  std::vector<std::string> seen_module;
  RegisterBlocksCommand(registry, &seen_module);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshHierarchy();
  ASSERT_TRUE(view.SetDiagramLevel("top/u_mid"));
  view.RefreshDiagram();
  EXPECT_EQ(view.DiagramLevel(), "top/u_mid");
  EXPECT_EQ(view.Diagram().Module(), "mid");
  ASSERT_EQ(seen_module.size(), 1u);
  EXPECT_EQ(seen_module[0], "mid");
  EXPECT_TRUE(view.EchoLog().empty());
}

TEST(GuiSessionView, RefreshDiagramFallsBackToRootWhenLevelDrops) {
  CommandRegistry registry;
  std::string hierarchy_payload = kNestedPayload;
  RegisterMutableHierarchyCommand(registry, hierarchy_payload);
  RegisterBlocksCommand(registry, nullptr);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshHierarchy();
  ASSERT_TRUE(view.SetDiagramLevel("top/u_mid"));
  view.RefreshDiagram();
  EXPECT_EQ(view.Diagram().Module(), "mid");
  hierarchy_payload = kFlatPayload;
  view.RefreshHierarchy();
  EXPECT_FALSE(view.Hierarchy().HasSelection());
  view.RefreshDiagram();
  EXPECT_EQ(view.DiagramLevel(), "optloop");
  EXPECT_EQ(view.Diagram().Module(), "optloop");
}

TEST(GuiSessionView, RefreshDiagramClearsWhenNotElaborated) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  RegisterBlocksCommand(registry, nullptr);
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshHierarchy();
  ASSERT_TRUE(view.SetDiagramLevel("top/u_mid"));
  view.RefreshDiagram();
  ASSERT_FALSE(view.Diagram().Empty());
  context.synth.elaborated = false;
  view.RefreshDiagram();
  EXPECT_TRUE(view.Diagram().Empty());
  EXPECT_TRUE(view.DiagramLevel().empty());
}

TEST(GuiSessionView, RefreshDiagramStaysEmptyOnFailedQuery) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  RegisterBlocksCommand(registry, nullptr);
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshHierarchy();
  ASSERT_TRUE(view.SetDiagramLevel("top/u_mid"));
  view.RefreshDiagram();
  ASSERT_FALSE(view.Diagram().Empty());
  CommandRegistry failing;
  RegisterHierarchyCommand(failing, kNestedPayload, true);
  auto status = failing.Register(
      "synth_blocks", "synth_blocks <module>",
      [](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                   "no elaborated design");
      });
  EXPECT_TRUE(status.ok());
  CommandContext failing_ctx;
  failing_ctx.synth.elaborated = true;
  SessionView failing_view(failing, failing_ctx);
  failing_view.RefreshHierarchy();
  ASSERT_TRUE(failing_view.SetDiagramLevel("top/u_mid"));
  failing_view.RefreshDiagram();
  EXPECT_TRUE(failing_view.Diagram().Empty());
  EXPECT_EQ(failing_view.DiagramLevel(), "top/u_mid");
}

TEST(GuiSessionView, RefreshDiagramClearsOnMalformedPayload) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  auto status = registry.Register(
      "synth_blocks", "synth_blocks <module>",
      [](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Ok("garbage\n");
      });
  EXPECT_TRUE(status.ok());
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshHierarchy();
  ASSERT_TRUE(view.SetDiagramLevel("top/u_mid"));
  view.RefreshDiagram();
  EXPECT_TRUE(view.Diagram().Empty());
}

const char kSchematicLeafPayload[] =
    "module=leaf\n"
    "parent port=a direction=in\n"
    "parent port=b direction=in\n"
    "parent port=y direction=out\n"
    "gate instance=g1 type=$and ports=A:in,B:in,Y:out\n"
    "gate instance=g2 type=$not ports=A:in,Y:out\n"
    "net name=a gates=g1:A terminals=a\n"
    "net name=b gates=g1:B terminals=b\n"
    "net name=n gates=g1:Y,g2:A terminals=\n"
    "net name=y gates=g2:Y terminals=y\n";

const char kSchematicAdderPayload[] =
    "module=adder\n"
    "parent port=a direction=in\n"
    "parent port=b direction=in\n"
    "parent port=y direction=out\n"
    "gate instance=add type=$add ports=A:in,B:in,Y:out\n"
    "net name=a gates=add:A terminals=a\n"
    "net name=b gates=add:B terminals=b\n"
    "net name=y gates=add:Y terminals=y\n";

const char kSchematicFlatPayload[] =
    "module=optloop\n"
    "parent port=a direction=in\n"
    "parent port=b direction=in\n"
    "parent port=c direction=in\n"
    "parent port=d direction=in\n"
    "parent port=y1 direction=out\n"
    "parent port=y2 direction=out\n"
    "gate instance=g_ab type=$and ports=A:in,B:in,Y:out\n"
    "gate instance=g_abc type=$and ports=A:in,B:in,Y:out\n"
    "gate instance=g_y1 type=$and ports=A:in,B:in,Y:out\n"
    "net name=a gates=g_ab:A terminals=a\n"
    "net name=b gates=g_ab:B terminals=b\n"
    "net name=ab gates=g_ab:Y,g_abc:A terminals=\n"
    "net name=c gates=g_abc:B terminals=c\n"
    "net name=abc gates=g_abc:Y,g_y1:A terminals=\n"
    "net name=d gates=g_y1:B terminals=d\n"
    "net name=y1 gates=g_y1:Y terminals=y1\n"
    "net name=y2 gates= terminals=y2\n";

// A sequential source: a flip-flop whose Q feeds an AND, so
// the flop is level 0 and the AND is level 1 even though the
// flop's own data input comes from a parent terminal.
const char kSchematicSeqPayload[] =
    "module=seq\n"
    "parent port=clk direction=in\n"
    "parent port=d direction=in\n"
    "parent port=q direction=out\n"
    "gate instance=ff type=$adff ports=D:in,CLK:in,Q:out\n"
    "gate instance=g1 type=$and ports=A:in,B:in,Y:out\n"
    "net name=clk gates=ff:CLK terminals=clk\n"
    "net name=d gates=ff:D terminals=d\n"
    "net name=qff gates=ff:Q,g1:A terminals=\n"
    "net name=y gates=g1:Y terminals=q\n";

// A barycenter case: two level-0 gates feed two level-1 gates
// crosswise in model order, so the level-1 order must flip to
// line each gate up with its driver.
const char kSchematicBaryPayload[] =
    "module=bary\n"
    "parent port=a direction=in\n"
    "parent port=b direction=in\n"
    "parent port=y direction=out\n"
    "parent port=z direction=out\n"
    "gate instance=g_top type=$and ports=A:in,B:in,Y:out\n"
    "gate instance=g_bot type=$and ports=A:in,B:in,Y:out\n"
    "gate instance=g_x type=$and ports=A:in,B:in,Y:out\n"
    "gate instance=g_y type=$and ports=A:in,B:in,Y:out\n"
    "net name=a gates=g_top:A terminals=a\n"
    "net name=b gates=g_bot:A terminals=b\n"
    "net name=t gates=g_top:Y,g_y:A terminals=\n"
    "net name=u gates=g_bot:Y,g_x:A terminals=\n"
    "net name=y gates=g_y:Y terminals=y\n"
    "net name=z gates=g_x:Y terminals=z\n";

// A fanout case: one AND drives two NOTs, so its output net
// branches and needs exactly one branch dot.
const char kSchematicFanoutPayload[] =
    "module=fan\n"
    "parent port=a direction=in\n"
    "parent port=b direction=in\n"
    "parent port=y direction=out\n"
    "parent port=z direction=out\n"
    "gate instance=g1 type=$and ports=A:in,B:in,Y:out\n"
    "gate instance=g2 type=$not ports=A:in,Y:out\n"
    "gate instance=g3 type=$not ports=A:in,Y:out\n"
    "net name=a gates=g1:A terminals=a\n"
    "net name=b gates=g1:B terminals=b\n"
    "net name=n gates=g1:Y,g2:A,g3:A terminals=\n"
    "net name=y gates=g2:Y terminals=y\n"
    "net name=z gates=g3:Y terminals=z\n";

// A hier_alu-shaped case: one shared input net feeds the
// selected ADD and three sibling gates, and all four feed one
// PMUX, so clicking ADD must light only the ADD branch of
// each shared net, the ADD branch into the PMUX, and the
// PMUX output, while the sibling branches stay out.
const char kSchematicAluPayload[] =
    "module=alu\n"
    "parent port=op direction=in\n"
    "parent port=x direction=in\n"
    "parent port=y direction=in\n"
    "parent port=z direction=out\n"
    "gate instance=add type=$add ports=A:in,B:in,Y:out\n"
    "gate instance=and type=$and ports=A:in,B:in,Y:out\n"
    "gate instance=sub type=$sub ports=A:in,B:in,Y:out\n"
    "gate instance=xor type=$xor ports=A:in,B:in,Y:out\n"
    "gate instance=mux type=$pmux ports=A:in,B:in,C:in,D:in,S:in,Y:out\n"
    "net name=op gates=mux:S terminals=op\n"
    "net name=x gates=add:A,and:A,sub:A,xor:A terminals=x\n"
    "net name=y gates=add:B,and:B,sub:B,xor:B terminals=y\n"
    "net name=sadd gates=add:Y,mux:A terminals=\n"
    "net name=sand gates=and:Y,mux:B terminals=\n"
    "net name=ssub gates=sub:Y,mux:C terminals=\n"
    "net name=sxor gates=xor:Y,mux:D terminals=\n"
    "net name=z gates=mux:Y terminals=z\n";

TEST(SchematicModel, ParsesLeafPayload) {
  SchematicModel model;
  ASSERT_TRUE(model.LoadPayload(kSchematicLeafPayload));
  EXPECT_FALSE(model.Empty());
  EXPECT_EQ(model.Module(), "leaf");
  ASSERT_EQ(model.ParentPorts().size(), 3u);
  EXPECT_EQ(model.ParentPorts()[2].name, "y");
  EXPECT_EQ(model.ParentPorts()[2].direction, "out");
  ASSERT_EQ(model.Gates().size(), 2u);
  EXPECT_EQ(model.Gates()[0].instance, "g1");
  EXPECT_EQ(model.Gates()[0].type, "$and");
  ASSERT_EQ(model.Gates()[0].ports.size(), 3u);
  EXPECT_EQ(model.Gates()[0].ports[2].name, "Y");
  EXPECT_EQ(model.Gates()[0].ports[2].direction, "out");
  const SchematicGate* g2 = model.FindGate("g2");
  ASSERT_NE(g2, nullptr);
  EXPECT_EQ(g2->type, "$not");
  EXPECT_EQ(model.FindGate("g_nope"), nullptr);
  ASSERT_EQ(model.Nets().size(), 4u);
  const SchematicNet& n = model.Nets()[2];
  EXPECT_EQ(n.name, "n");
  ASSERT_EQ(n.endpoints.size(), 2u);
  EXPECT_EQ(n.endpoints[0].gate, "g1");
  EXPECT_EQ(n.endpoints[0].port, "Y");
  EXPECT_EQ(n.endpoints[1].gate, "g2");
  EXPECT_TRUE(n.terminals.empty());
  const SchematicNet& y = model.Nets()[3];
  EXPECT_EQ(y.name, "y");
  ASSERT_EQ(y.terminals.size(), 1u);
  EXPECT_EQ(y.terminals[0], "y");
}

TEST(SchematicModel, ParsesAdderAndFlatPayloads) {
  SchematicModel adder;
  ASSERT_TRUE(adder.LoadPayload(kSchematicAdderPayload));
  EXPECT_EQ(adder.Module(), "adder");
  ASSERT_EQ(adder.Gates().size(), 1u);
  EXPECT_EQ(adder.Gates()[0].type, "$add");
  ASSERT_EQ(adder.Nets().size(), 3u);
  SchematicModel flat;
  ASSERT_TRUE(flat.LoadPayload(kSchematicFlatPayload));
  EXPECT_EQ(flat.Module(), "optloop");
  ASSERT_EQ(flat.Gates().size(), 3u);
  ASSERT_EQ(flat.Nets().size(), 8u);
  // A net with no gate endpoints, only a terminal, is legal:
  // y2 is a pass-through parent port in this payload.
  EXPECT_TRUE(flat.Nets()[7].endpoints.empty());
}

TEST(SchematicModel, ParsesAutoNamedGatesWithColons) {
  // Yosys auto-generates primitive cell names that contain
  // colons (file:line form), so endpoints split at the last
  // colon: the gate keeps its colons, the port is the tail.
  SchematicModel model;
  ASSERT_TRUE(model.LoadPayload(
      "module=optloop\n"
      "parent port=a direction=in\n"
      "parent port=y1 direction=out\n"
      "gate instance=$and$optloop.v:4$1 type=$and "
      "ports=A:in,B:in,Y:out\n"
      "gate instance=$and$optloop.v:4$2 type=$and "
      "ports=A:in,B:in,Y:out\n"
      "net name=a gates=$and$optloop.v:4$1:A terminals=a\n"
      "net name=n gates=$and$optloop.v:4$1:Y,$and$optloop.v:4$2:A "
      "terminals=\n"
      "net name=y1 gates=$and$optloop.v:4$2:Y terminals=y1\n"));
  ASSERT_EQ(model.Gates().size(), 2u);
  EXPECT_EQ(model.Gates()[0].instance, "$and$optloop.v:4$1");
  ASSERT_EQ(model.Nets().size(), 3u);
  const SchematicNet& n = model.Nets()[1];
  EXPECT_EQ(n.name, "n");
  ASSERT_EQ(n.endpoints.size(), 2u);
  EXPECT_EQ(n.endpoints[0].gate, "$and$optloop.v:4$1");
  EXPECT_EQ(n.endpoints[0].port, "Y");
  EXPECT_EQ(n.endpoints[1].gate, "$and$optloop.v:4$2");
  EXPECT_EQ(n.endpoints[1].port, "A");
}

TEST(SchematicDisplay, SymbolSelectionPerType) {
  EXPECT_EQ(SymbolForType("$and"), GateSymbol::kAnd);
  EXPECT_EQ(SymbolForType("$nand"), GateSymbol::kNand);
  EXPECT_EQ(SymbolForType("$or"), GateSymbol::kOr);
  EXPECT_EQ(SymbolForType("$nor"), GateSymbol::kNor);
  EXPECT_EQ(SymbolForType("$xor"), GateSymbol::kXor);
  EXPECT_EQ(SymbolForType("$xnor"), GateSymbol::kXnor);
  EXPECT_EQ(SymbolForType("$not"), GateSymbol::kNot);
  EXPECT_EQ(SymbolForType("$inv"), GateSymbol::kNot);
  EXPECT_EQ(SymbolForType("$buf"), GateSymbol::kBuf);
  EXPECT_EQ(SymbolForType("$AND"), GateSymbol::kAnd);
  EXPECT_EQ(SymbolForType("and"), GateSymbol::kAnd);
  EXPECT_EQ(SymbolForType("$mux"), GateSymbol::kMux);
  EXPECT_EQ(SymbolForType("$pmux"), GateSymbol::kMux);
  EXPECT_EQ(SymbolForType("$dff"), GateSymbol::kDff);
  EXPECT_EQ(SymbolForType("$adff"), GateSymbol::kDff);
  EXPECT_EQ(SymbolForType("$aldff"), GateSymbol::kDff);
  EXPECT_EQ(SymbolForType("$sdff"), GateSymbol::kDff);
  EXPECT_EQ(SymbolForType("$dffe"), GateSymbol::kDff);
  EXPECT_EQ(SymbolForType("$dlatch"), GateSymbol::kLatch);
  EXPECT_EQ(SymbolForType("$sr"), GateSymbol::kLatch);
  EXPECT_EQ(SymbolForType("$logic_and"), GateSymbol::kAnd);
  EXPECT_EQ(SymbolForType("$logic_or"), GateSymbol::kOr);
  EXPECT_EQ(SymbolForType("$logic_not"), GateSymbol::kNot);
  EXPECT_EQ(SymbolForType("$reduce_and"), GateSymbol::kAnd);
  EXPECT_EQ(SymbolForType("$reduce_or"), GateSymbol::kOr);
  EXPECT_EQ(SymbolForType("$reduce_xor"), GateSymbol::kXor);
  EXPECT_EQ(SymbolForType("$reduce_xnor"), GateSymbol::kXnor);
  EXPECT_EQ(SymbolForType("$tribuf"), GateSymbol::kBuf);
  EXPECT_EQ(SymbolForType("$pos"), GateSymbol::kBuf);
  // Arithmetic and comparison cells keep the rectangle
  // shape; their operator glyph is a text line, not a shape.
  EXPECT_EQ(SymbolForType("$add"), GateSymbol::kGeneric);
  EXPECT_EQ(SymbolForType("$eq"), GateSymbol::kGeneric);
  EXPECT_EQ(SymbolForType("$mem"), GateSymbol::kGeneric);
  EXPECT_EQ(SymbolForType(""), GateSymbol::kGeneric);
}

TEST(SchematicDisplay, OperatorGlyphs) {
  EXPECT_EQ(OperatorGlyph("$add"), "+");
  EXPECT_EQ(OperatorGlyph("$sub"), "-");
  EXPECT_EQ(OperatorGlyph("$neg"), "-");
  EXPECT_EQ(OperatorGlyph("$mul"), "x");
  EXPECT_EQ(OperatorGlyph("$div"), "/");
  EXPECT_EQ(OperatorGlyph("$mod"), "%");
  EXPECT_EQ(OperatorGlyph("$eq"), "=");
  EXPECT_EQ(OperatorGlyph("$ne"), "!=");
  EXPECT_EQ(OperatorGlyph("$lt"), "<");
  EXPECT_EQ(OperatorGlyph("$gt"), ">");
  EXPECT_EQ(OperatorGlyph("$le"), "<=");
  EXPECT_EQ(OperatorGlyph("$ge"), ">=");
  EXPECT_EQ(OperatorGlyph("$shl"), "<<");
  EXPECT_EQ(OperatorGlyph("$sshl"), "<<");
  EXPECT_EQ(OperatorGlyph("$shr"), ">>");
  EXPECT_EQ(OperatorGlyph("$sshr"), ">>");
  EXPECT_EQ(OperatorGlyph("$ADD"), "+");
  EXPECT_EQ(OperatorGlyph("add"), "+");
  EXPECT_EQ(OperatorGlyph("$and"), "");
  EXPECT_EQ(OperatorGlyph("$mux"), "");
  EXPECT_EQ(OperatorGlyph("$dff"), "");
  EXPECT_EQ(OperatorGlyph("$mem"), "");
  EXPECT_EQ(OperatorGlyph(""), "");
}

TEST(SchematicDisplay, LogicEquations) {
  EXPECT_EQ(LogicEquation("$mem"), "Q = mem[A]");
  EXPECT_EQ(LogicEquation("$memrd"), "Q = mem[A]");
  EXPECT_EQ(LogicEquation("$memwr"), "mem[A] = D");
  EXPECT_EQ(LogicEquation("$fsm"), "Y = f(state, in)");
  EXPECT_EQ(LogicEquation("$lut"), "Y = lut(A)");
  EXPECT_EQ(LogicEquation("$pow"), "Y = A ** B");
  EXPECT_EQ(LogicEquation("$shift"), "Y = shift(A, B)");
  EXPECT_EQ(LogicEquation("$MEM"), "Q = mem[A]");
  EXPECT_EQ(LogicEquation("mem"), "Q = mem[A]");
  EXPECT_EQ(LogicEquation("$and"), "");
  EXPECT_EQ(LogicEquation("$add"), "");
  EXPECT_EQ(LogicEquation("$mux"), "");
  EXPECT_EQ(LogicEquation("$dff"), "");
  EXPECT_EQ(LogicEquation(""), "");
}

TEST(SchematicDisplay, NoTypeHasBothGlyphAndEquation) {
  // The third text line is one or the other, never both.
  const std::vector<std::string> types = {
      "$and", "$nand", "$or", "$nor", "$xor", "$xnor", "$not", "$buf",
      "$mux", "$pmux", "$dff", "$adff", "$aldff", "$sdff", "$dlatch",
      "$sr", "$logic_and", "$logic_or", "$logic_not", "$reduce_and",
      "$reduce_or", "$reduce_xor", "$tribuf", "$pos", "$add", "$sub",
      "$neg", "$mul", "$div", "$mod", "$eq", "$ne", "$lt", "$gt",
      "$le", "$ge", "$shl", "$shr", "$sshl", "$sshr", "$mem",
      "$memrd", "$memwr", "$fsm", "$lut", "$pow", "$shift"};
  for (const std::string& type : types) {
    EXPECT_TRUE(OperatorGlyph(type).empty() ||
                LogicEquation(type).empty())
        << "type: " << type;
  }
}

TEST(SchematicDisplay, TypeLabelsDropDollarPrefix) {
  EXPECT_EQ(DisplayType("$and"), "AND");
  EXPECT_EQ(DisplayType("$not"), "NOT");
  EXPECT_EQ(DisplayType("$add"), "ADD");
  EXPECT_EQ(DisplayType("and"), "AND");
  EXPECT_EQ(DisplayType("$xnor"), "XNOR");
  EXPECT_EQ(DisplayType("$buf"), "BUF");
}

TEST(SchematicDisplay, InstanceLabelsKeepPlainNames) {
  EXPECT_EQ(DisplayInstance("g1"), "g1");
  EXPECT_EQ(DisplayInstance("g_abc"), "g_abc");
  EXPECT_EQ(DisplayInstance("add"), "add");
}

TEST(SchematicDisplay, InstanceLabelsDropAutoNamePaths) {
  // The owner's failing case: a synth temp path as the
  // auto-name file. No path, temp name, or line survives.
  EXPECT_EQ(
      DisplayInstance(
          "$and$/var/folders/kmj_qby98x6hv_n7918dfp7mcw000gn/T/"
          "eos_synth_generic_49994_1v:1085"),
      "");
  EXPECT_EQ(
      DisplayInstance(
          "$and$/var/folders/kmj_qby98x6hv_n7918dfp7mcw000gn/T/"
          "eos_synth_generic_49994_1v:1085$3"),
      "#3");
  // A real source file drops the same way: only the counter.
  EXPECT_EQ(DisplayInstance("$and$optloop.v:4$1"), "#1");
  EXPECT_EQ(DisplayInstance("$and$optloop.v:4"), "");
  // A non-auto path shows its basename without the line.
  EXPECT_EQ(DisplayInstance("a/b/c"), "c");
  EXPECT_EQ(DisplayInstance("a/b/eos_synth_x:12"), "");
  // No display label ever contains a path separator, a temp
  // marker, or a dollar prefix.
  for (const char* raw :
       {"$and$/var/folders/x/eos_synth_generic_1v:9",
        "$or$/tmp/y.v:2$7", "$xor$optloop.v:4$2"}) {
    const std::string label = DisplayInstance(raw);
    EXPECT_EQ(label.find('/'), std::string::npos);
    EXPECT_EQ(label.find("eos_synth"), std::string::npos);
    EXPECT_EQ(label.find('$'), std::string::npos);
  }
}

TEST(SchematicModel, ParsesNetWidth) {
  SchematicModel model;
  ASSERT_TRUE(model.LoadPayload(
      "module=m\n"
      "parent port=a direction=in\n"
      "parent port=y direction=out\n"
      "gate instance=g type=$and ports=A:in,Y:out\n"
      "net name=a gates=g:A terminals=a width=8\n"
      "net name=y gates=g:Y terminals=y\n"));
  ASSERT_EQ(model.Nets().size(), 2u);
  EXPECT_EQ(model.Nets()[0].width, 8);
  EXPECT_EQ(model.Nets()[1].width, 1);
  EXPECT_EQ(NetLabel(model.Nets()[0]), "a [8]");
  EXPECT_EQ(NetLabel(model.Nets()[1]), "y");
}

TEST(SchematicModel, RejectsBadNetWidth) {
  const char* bad[] = {
      // Zero width.
      "module=m\n"
      "parent port=a direction=in\n"
      "gate instance=g type=$and ports=A:in,Y:out\n"
      "net name=a gates=g:A terminals=a width=0\n",
      // Negative width.
      "module=m\n"
      "parent port=a direction=in\n"
      "gate instance=g type=$and ports=A:in,Y:out\n"
      "net name=a gates=g:A terminals=a width=-1\n",
      // Non-numeric width.
      "module=m\n"
      "parent port=a direction=in\n"
      "gate instance=g type=$and ports=A:in,Y:out\n"
      "net name=a gates=g:A terminals=a width=abc\n",
      // Fractional width.
      "module=m\n"
      "parent port=a direction=in\n"
      "gate instance=g type=$and ports=A:in,Y:out\n"
      "net name=a gates=g:A terminals=a width=1.5\n",
      // Empty width.
      "module=m\n"
      "parent port=a direction=in\n"
      "gate instance=g type=$and ports=A:in,Y:out\n"
      "net name=a gates=g:A terminals=a width=\n",
      // Unknown fourth field.
      "module=m\n"
      "parent port=a direction=in\n"
      "gate instance=g type=$and ports=A:in,Y:out\n"
      "net name=a gates=g:A terminals=a foo=1\n",
  };
  for (const char* payload : bad) {
    SchematicModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << "payload: " << payload;
    EXPECT_TRUE(model.Empty());
  }
}

TEST(SchematicDisplay, NetLabelsCarryWidth) {
  SchematicNet bus;
  bus.name = "acc";
  bus.width = 8;
  EXPECT_EQ(NetLabel(bus), "acc [8]");
  SchematicNet single;
  single.name = "n";
  single.width = 1;
  EXPECT_EQ(NetLabel(single), "n");
}

TEST(SchematicLayout, LevelsChainOnOptloop) {
  SchematicModel model;
  ASSERT_TRUE(model.LoadPayload(kSchematicFlatPayload));
  const std::map<std::string, int> levels = SchematicLevels(model);
  ASSERT_EQ(levels.size(), 3u);
  EXPECT_EQ(levels.at("g_ab"), 0);
  EXPECT_EQ(levels.at("g_abc"), 1);
  EXPECT_EQ(levels.at("g_y1"), 2);
}

TEST(SchematicLayout, SequentialOutputsAreSources) {
  SchematicModel model;
  ASSERT_TRUE(model.LoadPayload(kSchematicSeqPayload));
  const std::map<std::string, int> levels = SchematicLevels(model);
  ASSERT_EQ(levels.size(), 2u);
  EXPECT_EQ(levels.at("ff"), 0);
  EXPECT_EQ(levels.at("g1"), 1);
  EXPECT_EQ(FaninCone(model, "g1"), std::set<std::string>({"ff"}));
  EXPECT_EQ(FanoutCone(model, "ff"), std::set<std::string>({"g1"}));
}

TEST(SchematicLayout, BarycenterOrdersSharedDrivers) {
  SchematicModel model;
  ASSERT_TRUE(model.LoadPayload(kSchematicBaryPayload));
  const SchematicLayout layout =
      ComputeSchematicLayout(model, kSchematicMinGateWidth);
  ASSERT_EQ(layout.gates.size(), 4u);
  const auto* g_y = [&layout]() {
    for (const auto& gate : layout.gates) {
      if (gate.instance == "g_y") return &gate;
    }
    return static_cast<const decltype(&layout.gates[0])>(nullptr);
  }();
  const auto* g_x = [&layout]() {
    for (const auto& gate : layout.gates) {
      if (gate.instance == "g_x") return &gate;
    }
    return static_cast<const decltype(&layout.gates[0])>(nullptr);
  }();
  ASSERT_NE(g_y, nullptr);
  ASSERT_NE(g_x, nullptr);
  EXPECT_EQ(g_y->level, 1);
  EXPECT_EQ(g_x->level, 1);
  // g_y is driven by g_top (level-0 row 0) and g_x by g_bot
  // (level-0 row 1), so g_y takes the upper row even though
  // the payload lists g_x first.
  EXPECT_EQ(g_y->row, 0);
  EXPECT_EQ(g_x->row, 1);
}

TEST(SchematicLayout, ColumnsFollowLevels) {
  SchematicModel model;
  ASSERT_TRUE(model.LoadPayload(kSchematicFlatPayload));
  const SchematicLayout layout =
      ComputeSchematicLayout(model, kSchematicMinGateWidth);
  ASSERT_EQ(layout.gates.size(), 3u);
  // One gate per level, so model order is level order here.
  EXPECT_EQ(layout.gates[0].instance, "g_ab");
  EXPECT_EQ(layout.gates[0].level, 0);
  EXPECT_EQ(layout.gates[0].x, kSchematicGateX);
  EXPECT_EQ(layout.gates[1].instance, "g_abc");
  EXPECT_EQ(layout.gates[1].level, 1);
  EXPECT_EQ(layout.gates[1].x,
            kSchematicGateX + kSchematicMinGateWidth +
                kSchematicColumnGap);
  EXPECT_EQ(layout.gates[2].instance, "g_y1");
  EXPECT_EQ(layout.gates[2].level, 2);
  EXPECT_EQ(layout.gates[2].x,
            kSchematicGateX + 2 * (kSchematicMinGateWidth +
                                   kSchematicColumnGap));
  for (const auto& gate : layout.gates) {
    EXPECT_EQ(gate.row, 0);
    EXPECT_EQ(gate.height, kSchematicGateHeight);
  }
  // Output terminals sit one column gap past the last column.
  EXPECT_EQ(layout.output_x, layout.gates[2].x + kSchematicMinGateWidth +
                                  kSchematicColumnGap);
  // Input terminals face right from the left edge, output
  // terminals face left from the output column.
  ASSERT_EQ(layout.terminals.size(), 6u);
  EXPECT_EQ(layout.terminals[0].name, "a");
  EXPECT_TRUE(layout.terminals[0].input_side);
  EXPECT_EQ(layout.terminals[4].name, "y1");
  EXPECT_FALSE(layout.terminals[4].input_side);
  EXPECT_EQ(layout.terminals[4].x, layout.output_x);
}

namespace {

// Whether two route segments cross: a proper perpendicular
// crossing, or a collinear overlap with positive length.
// Touching at a shared endpoint does not count.
bool SegmentsCross(const SchematicPoint& a, const SchematicPoint& b,
                   const SchematicPoint& c, const SchematicPoint& d) {
  const bool ab_vertical = a.x == b.x;
  const bool cd_vertical = c.x == d.x;
  if (ab_vertical != cd_vertical) {
    const double x = ab_vertical ? a.x : c.x;
    const double y = ab_vertical ? c.y : a.y;
    const double hx0 = std::min(ab_vertical ? c.x : a.x,
                                ab_vertical ? d.x : b.x);
    const double hx1 = std::max(ab_vertical ? c.x : a.x,
                                ab_vertical ? d.x : b.x);
    const double vy0 = std::min(ab_vertical ? a.y : c.y,
                                ab_vertical ? b.y : d.y);
    const double vy1 = std::max(ab_vertical ? a.y : c.y,
                                ab_vertical ? b.y : d.y);
    return x > hx0 && x < hx1 && y > vy0 && y < vy1;
  }
  if (ab_vertical) {
    if (a.x != c.x) return false;
    return std::max(std::min(a.y, b.y), std::min(c.y, d.y)) <
           std::min(std::max(a.y, b.y), std::max(c.y, d.y));
  }
  if (a.y != c.y) return false;
  return std::max(std::min(a.x, b.x), std::min(c.x, d.x)) <
         std::min(std::max(a.x, b.x), std::max(c.x, d.x));
}

}  // namespace

TEST(SchematicLayout, NoCrossingsOnOptloop) {
  SchematicModel model;
  ASSERT_TRUE(model.LoadPayload(kSchematicFlatPayload));
  const SchematicLayout layout =
      ComputeSchematicLayout(model, kSchematicMinGateWidth);
  // Every routed segment is orthogonal, and no segment of one
  // net crosses a segment of another: on the 3-gate optloop
  // design the level layout has no avoidable crossings.
  for (const auto& route : layout.nets) {
    for (const auto& path : route.paths) {
      for (std::size_t i = 1; i < path.size(); ++i) {
        EXPECT_TRUE(path[i - 1].x == path[i].x ||
                    path[i - 1].y == path[i].y)
            << "route " << route.name << " has a diagonal segment";
      }
    }
  }
  for (std::size_t i = 0; i < layout.nets.size(); ++i) {
    for (std::size_t j = i + 1; j < layout.nets.size(); ++j) {
      for (const auto& first : layout.nets[i].paths) {
        for (std::size_t a = 1; a < first.size(); ++a) {
          for (const auto& second : layout.nets[j].paths) {
            for (std::size_t b = 1; b < second.size(); ++b) {
              EXPECT_FALSE(SegmentsCross(first[a - 1], first[a],
                                         second[b - 1], second[b]))
                  << "routes " << layout.nets[i].name << " and "
                  << layout.nets[j].name << " cross";
            }
          }
        }
      }
    }
  }
}

TEST(SchematicLayout, BranchDotsMarkFanout) {
  SchematicModel model;
  ASSERT_TRUE(model.LoadPayload(kSchematicFanoutPayload));
  const SchematicLayout layout =
      ComputeSchematicLayout(model, kSchematicMinGateWidth);
  const auto* fanout = [&layout]() {
    for (const auto& route : layout.nets) {
      if (route.name == "n") return &route;
    }
    return static_cast<const decltype(&layout.nets[0])>(nullptr);
  }();
  ASSERT_NE(fanout, nullptr);
  ASSERT_EQ(fanout->paths.size(), 2u);
  // One branch point: where the shared trunk meets the two
  // load branches, at the trunk x and the driver output y.
  ASSERT_EQ(fanout->branch_dots.size(), 1u);
  EXPECT_EQ(fanout->branch_dots[0].x,
            kSchematicGateX + kSchematicMinGateWidth +
                kSchematicColumnGap / 2);
  EXPECT_EQ(fanout->branch_dots[0].y,
            kSchematicGateTop + kSchematicGateHeight / 2);
  const auto* single = [&layout]() {
    for (const auto& route : layout.nets) {
      if (route.name == "a") return &route;
    }
    return static_cast<const decltype(&layout.nets[0])>(nullptr);
  }();
  ASSERT_NE(single, nullptr);
  EXPECT_TRUE(single->branch_dots.empty());
}

TEST(SchematicLayout, FaninFanoutCones) {
  SchematicModel model;
  ASSERT_TRUE(model.LoadPayload(kSchematicFlatPayload));
  EXPECT_EQ(FaninCone(model, "g_y1"),
            std::set<std::string>({"g_ab", "g_abc"}));
  EXPECT_EQ(FanoutCone(model, "g_ab"),
            std::set<std::string>({"g_abc", "g_y1"}));
  EXPECT_TRUE(FaninCone(model, "g_ab").empty());
  EXPECT_TRUE(FanoutCone(model, "g_y1").empty());
  EXPECT_TRUE(FaninCone(model, "nope").empty());
  EXPECT_TRUE(FanoutCone(model, "nope").empty());
}

TEST(SchematicLayout, ConeNetPathsHighlightsOnlyConePaths) {
  SchematicModel model;
  ASSERT_TRUE(model.LoadPayload(kSchematicAluPayload));
  const SchematicLayout layout =
      ComputeSchematicLayout(model, kSchematicMinGateWidth);
  // The layout records one path end per path, in path order.
  const auto* x_route = [&layout]() {
    for (const auto& route : layout.nets) {
      if (route.name == "x") return &route;
    }
    return static_cast<const decltype(&layout.nets[0])>(nullptr);
  }();
  ASSERT_NE(x_route, nullptr);
  ASSERT_EQ(x_route->paths.size(), 4u);
  ASSERT_EQ(x_route->path_ends.size(), 4u);
  EXPECT_EQ(x_route->path_ends[0].driver_terminal, "x");
  EXPECT_EQ(x_route->path_ends[0].load_gate, "add");
  EXPECT_EQ(x_route->path_ends[1].load_gate, "and");
  EXPECT_EQ(x_route->path_ends[2].load_gate, "sub");
  EXPECT_EQ(x_route->path_ends[3].load_gate, "xor");
  // Clicking ADD: only the ADD branch of each shared input
  // net, the ADD branch into the PMUX, and the PMUX output.
  // The sibling branches, the sibling branches into the PMUX,
  // and the op select into the PMUX stay out.
  EXPECT_EQ(ConeNetPaths(model, layout, "add"),
            (std::set<std::pair<std::string, std::size_t>>{
                {"sadd", 0}, {"x", 0}, {"y", 0}, {"z", 0}}));
  // Clicking the PMUX lights its whole fanin: every input
  // branch, including the shared nets' sibling branches.
  std::set<std::pair<std::string, std::size_t>> mux_paths;
  for (const char* net : {"op", "x", "y", "sadd", "sand", "ssub",
                          "sxor", "z"}) {
    const auto* route = [&layout, net]() {
      for (const auto& candidate : layout.nets) {
        if (candidate.name == net) return &candidate;
      }
      return static_cast<const decltype(&layout.nets[0])>(nullptr);
    }();
    ASSERT_NE(route, nullptr) << "net: " << net;
    for (std::size_t i = 0; i < route->paths.size(); ++i) {
      mux_paths.insert({net, i});
    }
  }
  EXPECT_EQ(ConeNetPaths(model, layout, "mux"), mux_paths);
  EXPECT_TRUE(ConeNetPaths(model, layout, "nope").empty());
}

TEST(SchematicModel, RejectsMalformedPayloads) {
  const char* bad[] = {
      // No module line.
      "parent port=a direction=in\n",
      // Empty module.
      "module=\n",
      // Unknown key.
      "module=leaf\n"
      "gate instance=g type=$and ports=A:in extra=1\n",
      // Duplicate gate.
      "module=leaf\n"
      "gate instance=g type=$and ports=A:in,Y:out\n"
      "gate instance=g type=$and ports=A:in,Y:out\n",
      // Duplicate net.
      "module=leaf\n"
      "parent port=a direction=in\n"
      "net name=n gates= terminals=a\n"
      "net name=n gates= terminals=a\n",
      // Empty gate type.
      "module=leaf\n"
      "gate instance=g type= ports=A:in\n",
      // Endpoint on an unknown gate.
      "module=leaf\n"
      "parent port=a direction=in\n"
      "net name=n gates=nope:A terminals=\n",
      // Endpoint on an unknown port.
      "module=leaf\n"
      "gate instance=g type=$and ports=A:in\n"
      "net name=n gates=g:nope terminals=\n",
      // Terminal on an unknown parent port.
      "module=leaf\n"
      "net name=n gates= terminals=nope\n",
      // Unknown direction on a parent port.
      "module=leaf\n"
      "parent port=a direction=sideways\n",
      // Gate ports use in and out only, never inout.
      "module=leaf\n"
      "gate instance=g type=$and ports=A:inout\n",
      // Port without a direction.
      "module=leaf\n"
      "gate instance=g type=$and ports=A\n",
      // Net with neither endpoints nor terminals.
      "module=leaf\n"
      "net name=n gates= terminals=\n",
      // Empty net name.
      "module=leaf\n"
      "net name= gates= terminals=a\n",
  };
  for (const char* payload : bad) {
    SchematicModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << "payload: " << payload;
    EXPECT_TRUE(model.Empty());
  }
}

TEST(SchematicModel, RejectsMalformedKeepsPreviousSchematic) {
  SchematicModel model;
  ASSERT_TRUE(model.LoadPayload(kSchematicLeafPayload));
  EXPECT_FALSE(model.LoadPayload("garbage\n"));
  EXPECT_EQ(model.Module(), "leaf");
  EXPECT_EQ(model.Gates().size(), 2u);
}

TEST(SchematicModel, ReloadReplacesPreviousSchematic) {
  SchematicModel model;
  ASSERT_TRUE(model.LoadPayload(kSchematicLeafPayload));
  ASSERT_TRUE(model.LoadPayload(kSchematicAdderPayload));
  EXPECT_EQ(model.Module(), "adder");
  EXPECT_EQ(model.Gates().size(), 1u);
}

void RegisterSchematicCommand(CommandRegistry& registry,
                              std::vector<std::string>* seen_module) {
  auto status = registry.Register(
      "synth_schematic", "synth_schematic <module>",
      [seen_module](CommandContext&,
                    const std::vector<std::string>& args) {
        if (args.size() != 1) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "need a module");
        }
        if (seen_module != nullptr) *seen_module = args;
        if (args[0] == "adder") {
          return CommandResult::Ok(kSchematicAdderPayload);
        }
        if (args[0] == "optloop") {
          return CommandResult::Ok(kSchematicFlatPayload);
        }
        return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                   "unknown module");
      });
  EXPECT_TRUE(status.ok());
}

TEST(GuiSessionView, DiagramLevelIsLeafFollowsTheTree) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  EXPECT_FALSE(view.DiagramLevelIsLeaf());
  view.RefreshHierarchy();
  ASSERT_TRUE(view.SetDiagramLevel("top"));
  EXPECT_FALSE(view.DiagramLevelIsLeaf());
  ASSERT_TRUE(view.SetDiagramLevel("top/u_mid"));
  EXPECT_FALSE(view.DiagramLevelIsLeaf());
  ASSERT_TRUE(view.SetDiagramLevel("top/u_mid/u_add"));
  EXPECT_TRUE(view.DiagramLevelIsLeaf());
}

TEST(GuiSessionView, RefreshSchematicPopulatesModelWithoutEcho) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  RegisterBlocksCommand(registry, nullptr);
  std::vector<std::string> seen_module;
  RegisterSchematicCommand(registry, &seen_module);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshHierarchy();
  ASSERT_TRUE(view.SetDiagramLevel("top/u_mid/u_add"));
  view.RefreshDiagram();
  view.RefreshSchematic();
  EXPECT_TRUE(view.DiagramLevelIsLeaf());
  EXPECT_EQ(view.Schematic().Module(), "adder");
  ASSERT_EQ(view.Schematic().Gates().size(), 1u);
  EXPECT_EQ(view.Schematic().Gates()[0].type, "$add");
  ASSERT_EQ(seen_module.size(), 1u);
  EXPECT_EQ(seen_module[0], "adder");
  EXPECT_TRUE(view.EchoLog().empty());
}

TEST(GuiSessionView, RefreshSchematicClearsWhenLevelIsNotLeaf) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  RegisterBlocksCommand(registry, nullptr);
  RegisterSchematicCommand(registry, nullptr);
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshHierarchy();
  ASSERT_TRUE(view.SetDiagramLevel("top/u_mid/u_add"));
  view.RefreshSchematic();
  ASSERT_FALSE(view.Schematic().Empty());
  ASSERT_TRUE(view.SetDiagramLevel("top/u_mid"));
  view.RefreshSchematic();
  EXPECT_TRUE(view.Schematic().Empty());
}

TEST(GuiSessionView, RefreshSchematicFallsBackToRootWhenLevelDrops) {
  CommandRegistry registry;
  std::string hierarchy_payload = kNestedPayload;
  RegisterMutableHierarchyCommand(registry, hierarchy_payload);
  RegisterBlocksCommand(registry, nullptr);
  RegisterSchematicCommand(registry, nullptr);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshHierarchy();
  ASSERT_TRUE(view.SetDiagramLevel("top/u_mid/u_add"));
  view.RefreshSchematic();
  EXPECT_EQ(view.Schematic().Module(), "adder");
  hierarchy_payload = kFlatPayload;
  view.RefreshHierarchy();
  view.RefreshSchematic();
  EXPECT_EQ(view.DiagramLevel(), "optloop");
  EXPECT_EQ(view.Schematic().Module(), "optloop");
  EXPECT_TRUE(view.DiagramLevelIsLeaf());
}

TEST(GuiSessionView, RefreshSchematicClearsWhenNotElaborated) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  RegisterBlocksCommand(registry, nullptr);
  RegisterSchematicCommand(registry, nullptr);
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshHierarchy();
  ASSERT_TRUE(view.SetDiagramLevel("top/u_mid/u_add"));
  view.RefreshSchematic();
  ASSERT_FALSE(view.Schematic().Empty());
  context.synth.elaborated = false;
  view.RefreshSchematic();
  EXPECT_TRUE(view.Schematic().Empty());
  EXPECT_TRUE(view.DiagramLevel().empty());
}

TEST(GuiSessionView, RefreshSchematicStaysEmptyOnFailedQuery) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  RegisterBlocksCommand(registry, nullptr);
  RegisterSchematicCommand(registry, nullptr);
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshHierarchy();
  ASSERT_TRUE(view.SetDiagramLevel("top/u_mid/u_add"));
  view.RefreshSchematic();
  ASSERT_FALSE(view.Schematic().Empty());
  CommandRegistry failing;
  RegisterHierarchyCommand(failing, kNestedPayload, true);
  auto status = failing.Register(
      "synth_schematic", "synth_schematic <module>",
      [](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                   "no elaborated design");
      });
  EXPECT_TRUE(status.ok());
  CommandContext failing_ctx;
  failing_ctx.synth.elaborated = true;
  SessionView failing_view(failing, failing_ctx);
  failing_view.RefreshHierarchy();
  ASSERT_TRUE(failing_view.SetDiagramLevel("top/u_mid/u_add"));
  failing_view.RefreshSchematic();
  EXPECT_TRUE(failing_view.Schematic().Empty());
  EXPECT_EQ(failing_view.DiagramLevel(), "top/u_mid/u_add");
}

TEST(GuiSessionView, RefreshSchematicClearsOnMalformedPayload) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  auto status = registry.Register(
      "synth_schematic", "synth_schematic <module>",
      [](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Ok("garbage\n");
      });
  EXPECT_TRUE(status.ok());
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshHierarchy();
  ASSERT_TRUE(view.SetDiagramLevel("top/u_mid/u_add"));
  view.RefreshSchematic();
  EXPECT_TRUE(view.Schematic().Empty());
}

TEST(GuiSessionView, SetDiagramLevelValidatesAgainstTheTree) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshHierarchy();
  EXPECT_TRUE(view.DiagramLevel().empty());
  EXPECT_FALSE(view.SetDiagramLevel("top/nope"));
  EXPECT_TRUE(view.DiagramLevel().empty());
  EXPECT_FALSE(view.SetDiagramLevel(""));
  ASSERT_TRUE(view.SetDiagramLevel("top/u_mid/u_add"));
  EXPECT_EQ(view.DiagramLevel(), "top/u_mid/u_add");
  EXPECT_FALSE(view.SetDiagramLevel("top/nope"));
  EXPECT_EQ(view.DiagramLevel(), "top/u_mid/u_add");
}

const char kStatsPayload[] =
    "module=optloop\n"
    "cells=6 wires=10 depth=3 sequential=0\n"
    "type $and 6\n";

const char kStatsEmptyPayload[] =
    "module=empty\n"
    "cells=0 wires=0 depth=0 sequential=0\n";

TEST(LiveStatsModel, ParsesPayload) {
  LiveStatsModel model;
  ASSERT_TRUE(model.LoadPayload(kStatsPayload));
  EXPECT_FALSE(model.Empty());
  EXPECT_EQ(model.Module(), "optloop");
  EXPECT_EQ(model.Cells(), 6);
  EXPECT_EQ(model.Wires(), 10);
  EXPECT_EQ(model.Depth(), 3);
  EXPECT_EQ(model.Sequential(), 0);
  ASSERT_EQ(model.Types().size(), 1u);
  EXPECT_EQ(model.Types()[0].type, "$and");
  EXPECT_EQ(model.Types()[0].count, 6);
}

TEST(LiveStatsModel, ParsesEmptyDesign) {
  LiveStatsModel model;
  ASSERT_TRUE(model.LoadPayload(kStatsEmptyPayload));
  EXPECT_EQ(model.Module(), "empty");
  EXPECT_EQ(model.Cells(), 0);
  EXPECT_TRUE(model.Types().empty());
}

TEST(LiveStatsModel, RejectsMalformedPayloads) {
  const char* bad[] = {
      "",
      "module=optloop\n",
      "cells=6 wires=10 depth=3 sequential=0\n",
      "module=optloop\ncells=6 wires=10 depth=3\ntype $and 6\n",
      "module=optloop\ncells=6 wires=10 depth=3 sequential=x\n",
      "module=optloop\ncells=6 wires=10 depth=-3 sequential=0\n",
      "module=optloop\ncells=6 wires=10 depth=3 sequential=0\n"
      "type $and\n",
      "module=optloop\ncells=6 wires=10 depth=3 sequential=0\n"
      "type $and 6 extra\n",
      "module=optloop\ncells=6 wires=10 depth=3 sequential=0\n"
      "type $and 6\ntype $and 1\n",
      "module=optloop\ncells=6 wires=10 depth=3 sequential=0\n"
      "type $dff 2\ntype $and 6\n",
      "module=optloop\ncells=6 wires=10 depth=3 sequential=0\n"
      "gate $and 6\n",
      "module=optloop\ncells=6 wires=10 depth=3 sequential=0\n\n"
      "type $and 6\n",
  };
  for (const char* payload : bad) {
    LiveStatsModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << "payload: " << payload;
    EXPECT_TRUE(model.Empty());
  }
}

TEST(LiveStatsModel, RejectsMalformedKeepsPrevious) {
  LiveStatsModel model;
  ASSERT_TRUE(model.LoadPayload(kStatsPayload));
  EXPECT_FALSE(model.LoadPayload("garbage\n"));
  EXPECT_EQ(model.Module(), "optloop");
  EXPECT_EQ(model.Cells(), 6);
  ASSERT_EQ(model.Types().size(), 1u);
  EXPECT_EQ(model.Types()[0].type, "$and");
}

TEST(LiveStatsModel, ReloadReplacesPrevious) {
  LiveStatsModel model;
  ASSERT_TRUE(model.LoadPayload(kStatsPayload));
  ASSERT_TRUE(model.LoadPayload(kStatsEmptyPayload));
  EXPECT_EQ(model.Module(), "empty");
  EXPECT_EQ(model.Cells(), 0);
  EXPECT_TRUE(model.Types().empty());
}

// F1: the full demo chain numbers, as synth_summary reports
// them: mapped 4 cells at -0.35 ns, loop winner classic at
// +0.05 ns, equivalence equivalent.
const char kSummaryPayload[] =
    "mapped target=area liberty=demo/synth/cells.lib "
    "verilog=/tmp/mapped.v cells=4 types=AND2:3,BUF:1 judged=true "
    "worst_slack_ns=-0.35 tns_ns=-0.35\n"
    "opt run=true winner=classic iterations=1 verilog=/tmp/out.v "
    "cells=4 types=AND2:4 worst_slack_ns=0.05 tns_ns=0\n"
    "equiv run=true verdict=equivalent first=/tmp/mapped.v "
    "second=/tmp/out.v\n";

const char kSummaryMappedOnlyPayload[] =
    "mapped target=area liberty=demo/synth/cells.lib "
    "verilog=/tmp/mapped.v cells=4 types=AND2:3,BUF:1 judged=true "
    "worst_slack_ns=-0.35 tns_ns=-0.35\n"
    "opt run=false winner=none iterations=0 verilog=none cells=0 "
    "types=none worst_slack_ns=none tns_ns=none\n"
    "equiv run=false verdict=none first=none second=none\n";

const char kSummaryUnjudgedPayload[] =
    "mapped target=area liberty=demo/synth/cells.lib "
    "verilog=/tmp/mapped.v cells=3 types=AND2:3 judged=false "
    "worst_slack_ns=none tns_ns=none\n"
    "opt run=false winner=none iterations=0 verilog=none cells=0 "
    "types=none worst_slack_ns=none tns_ns=none\n"
    "equiv run=false verdict=none first=none second=none\n";

TEST(MappedSynthModel, ParsesFullPayload) {
  MappedSynthModel model;
  ASSERT_TRUE(model.LoadPayload(kSummaryPayload));
  EXPECT_FALSE(model.Empty());
  EXPECT_EQ(model.Target(), "area");
  EXPECT_EQ(model.Liberty(), "demo/synth/cells.lib");
  EXPECT_EQ(model.Verilog(), "/tmp/mapped.v");
  EXPECT_EQ(model.Cells(), 4);
  ASSERT_EQ(model.Types().size(), 2u);
  EXPECT_EQ(model.Types()[0].type, "AND2");
  EXPECT_EQ(model.Types()[0].count, 3);
  EXPECT_EQ(model.Types()[1].type, "BUF");
  EXPECT_EQ(model.Types()[1].count, 1);
  EXPECT_TRUE(model.Judged());
  EXPECT_NEAR(model.WorstSlackNs(), -0.35, 1e-9);
  EXPECT_NEAR(model.TnsNs(), -0.35, 1e-9);
  EXPECT_TRUE(model.OptRun());
  EXPECT_EQ(model.OptWinner(), "classic");
  EXPECT_EQ(model.OptIterations(), 1);
  EXPECT_EQ(model.OptVerilog(), "/tmp/out.v");
  EXPECT_EQ(model.OptCells(), 4);
  ASSERT_EQ(model.OptTypes().size(), 1u);
  EXPECT_EQ(model.OptTypes()[0].type, "AND2");
  EXPECT_EQ(model.OptTypes()[0].count, 4);
  EXPECT_NEAR(model.OptWorstSlackNs(), 0.05, 1e-9);
  EXPECT_NEAR(model.OptTnsNs(), 0.0, 1e-9);
  EXPECT_TRUE(model.EquivRun());
  EXPECT_EQ(model.EquivVerdict(), "equivalent");
  EXPECT_EQ(model.EquivFirst(), "/tmp/mapped.v");
  EXPECT_EQ(model.EquivSecond(), "/tmp/out.v");
}

TEST(MappedSynthModel, ParsesMappedOnlyPayload) {
  MappedSynthModel model;
  ASSERT_TRUE(model.LoadPayload(kSummaryMappedOnlyPayload));
  EXPECT_FALSE(model.Empty());
  EXPECT_EQ(model.Target(), "area");
  EXPECT_EQ(model.Cells(), 4);
  EXPECT_TRUE(model.Judged());
  EXPECT_FALSE(model.OptRun());
  EXPECT_FALSE(model.EquivRun());
}

TEST(MappedSynthModel, ParsesUnjudgedPayload) {
  MappedSynthModel model;
  ASSERT_TRUE(model.LoadPayload(kSummaryUnjudgedPayload));
  EXPECT_FALSE(model.Judged());
  EXPECT_EQ(model.Cells(), 3);
  EXPECT_NEAR(model.WorstSlackNs(), 0.0, 1e-9);
  EXPECT_NEAR(model.TnsNs(), 0.0, 1e-9);
}

TEST(MappedSynthModel, RejectsMalformedPayloads) {
  const char* bad[] = {
      "",
      "mapped target=area\n",
      "mapped target=area liberty=demo/synth/cells.lib "
      "verilog=/tmp/mapped.v cells=4 types=AND2:3,BUF:1 judged=true "
      "worst_slack_ns=-0.35 tns_ns=-0.35\n"
      "opt run=true winner=classic iterations=1 verilog=/tmp/out.v "
      "cells=4 types=AND2:4 worst_slack_ns=0.05 tns_ns=0\n",
      "map target=area liberty=demo/synth/cells.lib "
      "verilog=/tmp/mapped.v cells=4 types=AND2:3,BUF:1 judged=true "
      "worst_slack_ns=-0.35 tns_ns=-0.35\n"
      "opt run=true winner=classic iterations=1 verilog=/tmp/out.v "
      "cells=4 types=AND2:4 worst_slack_ns=0.05 tns_ns=0\n"
      "equiv run=true verdict=equivalent first=/tmp/mapped.v "
      "second=/tmp/out.v\n",
      "mapped cells=4 target=area liberty=demo/synth/cells.lib "
      "verilog=/tmp/mapped.v types=AND2:3,BUF:1 judged=true "
      "worst_slack_ns=-0.35 tns_ns=-0.35\n"
      "opt run=true winner=classic iterations=1 verilog=/tmp/out.v "
      "cells=4 types=AND2:4 worst_slack_ns=0.05 tns_ns=0\n"
      "equiv run=true verdict=equivalent first=/tmp/mapped.v "
      "second=/tmp/out.v\n",
      "mapped target=area liberty=demo/synth/cells.lib "
      "verilog=/tmp/mapped.v cells=4 types=AND2:3,BUF:1 judged=true "
      "worst_slack_ns=none tns_ns=-0.35\n"
      "opt run=true winner=classic iterations=1 verilog=/tmp/out.v "
      "cells=4 types=AND2:4 worst_slack_ns=0.05 tns_ns=0\n"
      "equiv run=true verdict=equivalent first=/tmp/mapped.v "
      "second=/tmp/out.v\n",
      "mapped target=area liberty=demo/synth/cells.lib "
      "verilog=/tmp/mapped.v cells=4 types=AND2:3,BUF:1 judged=false "
      "worst_slack_ns=-0.35 tns_ns=none\n"
      "opt run=true winner=classic iterations=1 verilog=/tmp/out.v "
      "cells=4 types=AND2:4 worst_slack_ns=0.05 tns_ns=0\n"
      "equiv run=true verdict=equivalent first=/tmp/mapped.v "
      "second=/tmp/out.v\n",
      "mapped target=area liberty=demo/synth/cells.lib "
      "verilog=/tmp/mapped.v cells=4 types=AND2:3,BUF:1 judged=true "
      "worst_slack_ns=-0.35 tns_ns=-0.35\n"
      "opt run=false winner=classic iterations=1 verilog=/tmp/out.v "
      "cells=4 types=AND2:4 worst_slack_ns=0.05 tns_ns=0\n"
      "equiv run=true verdict=equivalent first=/tmp/mapped.v "
      "second=/tmp/out.v\n",
      "mapped target=area liberty=demo/synth/cells.lib "
      "verilog=/tmp/mapped.v cells=4 types=AND2:3,BUF:1 judged=true "
      "worst_slack_ns=-0.35 tns_ns=-0.35\n"
      "opt run=true winner=classic iterations=1 verilog=none "
      "cells=4 types=AND2:4 worst_slack_ns=0.05 tns_ns=0\n"
      "equiv run=true verdict=equivalent first=/tmp/mapped.v "
      "second=/tmp/out.v\n",
      "mapped target=area liberty=demo/synth/cells.lib "
      "verilog=/tmp/mapped.v cells=4 types=AND2:3,BUF:1 judged=true "
      "worst_slack_ns=-0.35 tns_ns=-0.35\n"
      "opt run=true winner=classic iterations=1 verilog=/tmp/out.v "
      "cells=4 types=AND2:4 worst_slack_ns=0.05 tns_ns=0\n"
      "equiv run=true verdict=bogus first=/tmp/mapped.v "
      "second=/tmp/out.v\n",
      "mapped target=area liberty=demo/synth/cells.lib "
      "verilog=/tmp/mapped.v cells=4 types=AND2:3,BUF:1 judged=true "
      "worst_slack_ns=-0.35 tns_ns=-0.35\n"
      "opt run=true winner=classic iterations=1 verilog=/tmp/out.v "
      "cells=4 types=AND2:4 worst_slack_ns=0.05 tns_ns=0\n"
      "equiv run=false verdict=equivalent first=/tmp/mapped.v "
      "second=/tmp/out.v\n",
      "mapped target=area liberty=demo/synth/cells.lib "
      "verilog=/tmp/mapped.v cells=4 types=BUF:1,AND2:3 judged=true "
      "worst_slack_ns=-0.35 tns_ns=-0.35\n"
      "opt run=true winner=classic iterations=1 verilog=/tmp/out.v "
      "cells=4 types=AND2:4 worst_slack_ns=0.05 tns_ns=0\n"
      "equiv run=true verdict=equivalent first=/tmp/mapped.v "
      "second=/tmp/out.v\n",
      "mapped target=area liberty=demo/synth/cells.lib "
      "verilog=/tmp/mapped.v cells=-4 types=AND2:3,BUF:1 judged=true "
      "worst_slack_ns=-0.35 tns_ns=-0.35\n"
      "opt run=true winner=classic iterations=1 verilog=/tmp/out.v "
      "cells=4 types=AND2:4 worst_slack_ns=0.05 tns_ns=0\n"
      "equiv run=true verdict=equivalent first=/tmp/mapped.v "
      "second=/tmp/out.v\n",
      "mapped target=area liberty=demo/synth/cells.lib "
      "verilog=/tmp/mapped.v cells=4 types=AND2:3,BUF:1 judged=true "
      "worst_slack_ns=soon tns_ns=-0.35\n"
      "opt run=true winner=classic iterations=1 verilog=/tmp/out.v "
      "cells=4 types=AND2:4 worst_slack_ns=0.05 tns_ns=0\n"
      "equiv run=true verdict=equivalent first=/tmp/mapped.v "
      "second=/tmp/out.v\n",
      "mapped  target=area liberty=demo/synth/cells.lib "
      "verilog=/tmp/mapped.v cells=4 types=AND2:3,BUF:1 judged=true "
      "worst_slack_ns=-0.35 tns_ns=-0.35\n"
      "opt run=true winner=classic iterations=1 verilog=/tmp/out.v "
      "cells=4 types=AND2:4 worst_slack_ns=0.05 tns_ns=0\n"
      "equiv run=true verdict=equivalent first=/tmp/mapped.v "
      "second=/tmp/out.v\n",
  };
  for (const char* payload : bad) {
    MappedSynthModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << "payload: " << payload;
    EXPECT_TRUE(model.Empty());
  }
}

TEST(MappedSynthModel, RejectsMalformedKeepsPrevious) {
  MappedSynthModel model;
  ASSERT_TRUE(model.LoadPayload(kSummaryPayload));
  EXPECT_FALSE(model.LoadPayload("garbage\n"));
  EXPECT_EQ(model.Target(), "area");
  EXPECT_EQ(model.Cells(), 4);
  EXPECT_TRUE(model.OptRun());
}

TEST(MappedSynthModel, ReloadReplacesPrevious) {
  MappedSynthModel model;
  ASSERT_TRUE(model.LoadPayload(kSummaryPayload));
  ASSERT_TRUE(model.LoadPayload(kSummaryMappedOnlyPayload));
  EXPECT_EQ(model.Target(), "area");
  EXPECT_EQ(model.Cells(), 4);
  EXPECT_FALSE(model.OptRun());
  EXPECT_FALSE(model.EquivRun());
}

void RegisterStatsCommand(CommandRegistry& registry,
                          const std::string& payload, bool ok) {
  auto status = registry.Register(
      "synth_stats", "synth_stats",
      [payload, ok](CommandContext&, const std::vector<std::string>&) {
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "no elaborated design");
        }
        return CommandResult::Ok(payload);
      });
  EXPECT_TRUE(status.ok());
}

// F1: the synth_summary stub, failing fast when the session
// holds no mapped design, like the real command.
void RegisterSummaryCommand(CommandRegistry& registry,
                            const std::string& payload, bool ok) {
  auto status = registry.Register(
      "synth_summary", "synth_summary",
      [payload, ok](CommandContext& context,
                    const std::vector<std::string>&) {
        if (!ok || !context.synth.mapped) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "no mapped design");
        }
        return CommandResult::Ok(payload);
      });
  EXPECT_TRUE(status.ok());
}

// The clock_network_summary stub for the view tests: returns
// the payload while ok, fails like a broken query otherwise.
void RegisterClockNetworkCommand(CommandRegistry& registry,
                                 const std::string& payload, bool ok) {
  auto status = registry.Register(
      "clock_network_summary", "clock_network_summary",
      [payload, ok](CommandContext&, const std::vector<std::string>&) {
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "query broken");
        }
        return CommandResult::Ok(payload);
      });
  EXPECT_TRUE(status.ok());
}

// F5: the recorded CTS runs as cts_summary reports them: one
// net with a finite slack line, one with the STA unavailable
// note (the clocked demo's posture under the ruling of
// 2026-11-14). div_q names both sink counts: 9 load pins, 8
// of them flop clock pins.
const char kCtsSummaryPayload[] =
    "cts nets=2\n"
    "net name=clk roots=1 buffers=3 sinks=23 clock_sinks=23 "
    "subnets=3 liberty_corner=tt\n"
    "slack scene=func_tt worst_slack_ns=1.25\n"
    "net name=div_q roots=1 buffers=3 sinks=9 clock_sinks=8 "
    "subnets=3 liberty_corner=tt\n"
    "sta_note sta_slack_ns=unavailable (scene func_tt: could not "
    "read SDC file)\n";

void RegisterCtsSummaryCommand(CommandRegistry& registry,
                               const std::string& payload, bool ok) {
  auto status = registry.Register(
      "cts_summary", "cts_summary",
      [payload, ok](CommandContext&, const std::vector<std::string>&) {
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "query broken");
        }
        return CommandResult::Ok(payload);
      });
  EXPECT_TRUE(status.ok());
}

// F6: the recorded route run as route_summary reports it: 3
// routed of 3 total on two layers, with one multi-point wire
// segment per clock net, one via between the layers, and a
// finite slack line (the clocked demo's posture is the
// unavailable note instead; see kRouteSummaryNoSlackPayload).
const char kRouteSummaryPayload[] =
    "route routed=3 total=3 guides=12 overflow=0 violations=0 "
    "detailed_iterations=2 detailed_bound=64 stopped_at_bound=false "
    "liberty_corner=tt die=0,0,5000,5000 core=0,0,5000,5000\n"
    "layer number=1 name=em1 capacity=100 usage=40 overflow=0\n"
    "layer number=2 name=em2 capacity=100 usage=30 overflow=0\n"
    "wire net=clk layer=em1 width=200 "
    "points=100,100,400,100,400,400\n"
    "wire net=div_q layer=em2 width=200 points=200,200,200,500\n"
    "via net=clk layers=em1-em2 x=400 y=100\n"
    "slack scene=func_tt worst_slack_ns=1.25\n";

// U6b: the same run with the units and site grid U6b added
// to the header, and one unwired net with its pin centers:
// the layout canvas snaps rulers to the site grid and draws
// the unwired net's flight lines from the pins.
const char kRouteSummaryUnitsPayload[] =
    "route routed=2 total=3 guides=12 overflow=0 violations=0 "
    "detailed_iterations=2 detailed_bound=64 stopped_at_bound=false "
    "liberty_corner=tt die=0,0,5000,5000 core=0,0,5000,5000 "
    "dbu_per_micron=1000 site=460,2720\n"
    "layer number=1 name=em1 capacity=100 usage=40 overflow=0\n"
    "layer number=2 name=em2 capacity=100 usage=30 overflow=0\n"
    "wire net=clk layer=em1 width=200 "
    "points=100,100,400,100,400,400\n"
    "wire net=div_q layer=em2 width=200 points=200,200,200,500\n"
    "via net=clk layers=em1-em2 x=400 y=100\n"
    "unwired net=n_dangling pins=3360,1150\n"
    "slack scene=func_tt worst_slack_ns=1.25\n";

// F6: the same run with the STA unavailable note instead of a
// slack line, the posture the clocked demo reports until the
// SDC pin-resolution fix lands.
const char kRouteSummaryNoSlackPayload[] =
    "route routed=3 total=3 guides=12 overflow=0 violations=0 "
    "detailed_iterations=2 detailed_bound=64 stopped_at_bound=false "
    "liberty_corner=tt die=0,0,5000,5000 core=0,0,5000,5000\n"
    "layer number=1 name=em1 capacity=100 usage=40 overflow=0\n"
    "layer number=2 name=em2 capacity=100 usage=30 overflow=0\n"
    "wire net=clk layer=em1 width=200 "
    "points=100,100,400,100,400,400\n"
    "wire net=div_q layer=em2 width=200 points=200,200,200,500\n"
    "via net=clk layers=em1-em2 x=400 y=100\n"
    "sta_note sta_slack_ns=unavailable (scene func_tt: could not "
    "read SDC file)\n";

// F6: the clocked demo's route shape: the full ten-metal
// stack (em1..em10, 185 of 185 nets routed, 520 guides), two
// wires and one via, for the palette model tests. The routed
// count is the run's net count, not the wire count, so it
// stands with two wire lines and no unwired lines.
const char kDemoStackRoutePayload[] =
    "route routed=185 total=185 guides=520 overflow=0 violations=0 "
    "detailed_iterations=2 detailed_bound=64 stopped_at_bound=false "
    "liberty_corner=tt die=0,0,86000,86000 core=0,0,86000,83200\n"
    "layer number=1 name=em1 capacity=1720 usage=155 overflow=0\n"
    "layer number=2 name=em2 capacity=424 usage=109 overflow=0\n"
    "layer number=3 name=em3 capacity=424 usage=0 overflow=0\n"
    "layer number=4 name=em4 capacity=424 usage=0 overflow=0\n"
    "layer number=5 name=em5 capacity=424 usage=0 overflow=0\n"
    "layer number=6 name=em6 capacity=424 usage=0 overflow=0\n"
    "layer number=7 name=em7 capacity=424 usage=0 overflow=0\n"
    "layer number=8 name=em8 capacity=424 usage=0 overflow=0\n"
    "layer number=9 name=em9 capacity=424 usage=0 overflow=0\n"
    "layer number=10 name=em10 capacity=424 usage=0 overflow=0\n"
    "wire net=clk layer=em1 width=200 "
    "points=100,100,400,100,400,400\n"
    "wire net=div_q layer=em2 width=200 points=200,200,200,500\n"
    "via net=clk layers=em1-em2 x=400 y=100\n"
    "slack scene=func_tt worst_slack_ns=1.25\n";

// F7: the recorded extract run as extract_summary reports
// it before the extracted comparison exists: the header with
// the counts and both paths, and the run's finite estimated
// slack line.
const char kExtractSummaryPayload[] =
    "extract nets=185 rsegs=4200 cap_nodes=2600 cc_segs=120 "
    "spef=clk_top.spef model=eos_mock.rules\n"
    "slack scene=func_tt worst_slack_ns=3.292352835\n";

// F7: the same run after the extracted run_timing, with the
// compare line pairing the estimated and extracted scenes.
const char kExtractSummaryComparePayload[] =
    "extract nets=185 rsegs=4200 cap_nodes=2600 cc_segs=120 "
    "spef=clk_top.spef model=eos_mock.rules\n"
    "slack scene=func_tt worst_slack_ns=3.292352835\n"
    "compare mode=func corner=tt estimate_scene=func_tt "
    "extracted_scene=func_tt_ext "
    "estimated_worst_slack_ns=3.292352835 "
    "extracted_worst_slack_ns=3.105 "
    "estimated_worst_hold_slack_ns=0.1642400105 "
    "extracted_worst_hold_slack_ns=0.15\n";

// F7: the same run with the STA unavailable note instead of
// a slack line.
const char kExtractSummaryNotePayload[] =
    "extract nets=185 rsegs=4200 cap_nodes=2600 cc_segs=120 "
    "spef=clk_top.spef model=eos_mock.rules\n"
    "sta_note sta_slack_ns=unavailable (scene func_tt: could "
    "not read SDC file)\n";

void RegisterExtractSummaryCommand(CommandRegistry& registry,
                                   const std::string& payload,
                                   bool ok) {
  auto status = registry.Register(
      "extract_summary", "extract_summary",
      [payload, ok](CommandContext&, const std::vector<std::string>&) {
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "query broken");
        }
        return CommandResult::Ok(payload);
      });
  EXPECT_TRUE(status.ok());
}

void RegisterRouteSummaryCommand(CommandRegistry& registry,
                                 const std::string& payload, bool ok) {
  auto status = registry.Register(
      "route_summary", "route_summary",
      [payload, ok](CommandContext&, const std::vector<std::string>&) {
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "query broken");
        }
        return CommandResult::Ok(payload);
      });
  EXPECT_TRUE(status.ok());
}

// F8: the recorded finish run as finish_summary reports it:
// the finish payload's four values under the finish lead
// word, on the bare-finish posture.
const char kFinishSummaryPayload[] =
    "finish fillers=12 grid_shapes=0 metal_fills=0 pdn=false";

// F9: the recorded closure run as eco_summary reports it:
// closed in one accepted sizing iteration, two scene lines
// (the second carrying an absent initial metric as "none"),
// one step line, and the stop_reason and note lines verbatim.
const char kEcoSummaryPayload[] =
    "eco closed=1 iterations=1 candidates_tried=3 "
    "candidates_rejected=2 candidates_skipped_stale=1 "
    "candidates_skipped_memory=0 max_iterations=5\n"
    "scene name=func_tt initial_worst_slack_ns=-0.1 "
    "initial_worst_hold_slack_ns=0.02 worst_slack_ns=0.5 "
    "total_negative_slack_ns=0 worst_hold_slack_ns=0.03 "
    "total_negative_hold_slack_ns=0\n"
    "scene name=func_ss initial_worst_slack_ns=none "
    "initial_worst_hold_slack_ns=none worst_slack_ns=1.5 "
    "total_negative_slack_ns=0 worst_hold_slack_ns=0.25 "
    "total_negative_hold_slack_ns=0\n"
    "step size u1 BUF_X1 -> BUF_X2\n"
    "stop_reason the timing gate was met in every required "
    "scene\n"
    "note all closure metrics are a full re-analysis of every "
    "required scene at estimate parasitics fidelity\n";

// F8: the recorded export as gds_summary reports it: a
// two-structure file (one master with a single pin
// boundary, a top with two boundaries and one path) whose
// top references the master three times. The layer lines
// count the file's elements (the master's boundary counts
// once, however many SREFs pull it in); the boundary lines
// are the flattened top: the top's own two, then one
// transformed copy of the master's boundary per SREF
// (placed, reflected at 90 degrees, at 180 degrees).
const char kGdsSummaryPayload[] =
    "gds path=clk_top.gds size=4321 instances=3 structures=2 "
    "library=EOSMOCK dbu_per_micron=1000\n"
    "structure name=BUF_X1 top=0 boundaries=1 paths=0 srefs=0\n"
    "structure name=top top=1 boundaries=2 paths=1 srefs=3\n"
    "layer gds=1 name=em1 datatype=0 boundaries=2 paths=0\n"
    "layer gds=2 name=via1 datatype=0 boundaries=1 paths=0\n"
    "layer gds=3 name=em2 datatype=0 boundaries=0 paths=1\n"
    "boundary structure=top layer=em1 gds_layer=1 datatype=0 "
    "points=0,0,400,0,400,400,0,400\n"
    "boundary structure=top layer=via1 gds_layer=2 datatype=0 "
    "points=90,90,150,90,150,150,90,150\n"
    "boundary structure=BUF_X1 layer=em1 gds_layer=1 datatype=0 "
    "points=1000,2000,1100,2000,1100,2100,1000,2100\n"
    "boundary structure=BUF_X1 layer=em1 gds_layer=1 datatype=0 "
    "points=2000,2000,2000,2100,2100,2100,2100,2000\n"
    "boundary structure=BUF_X1 layer=em1 gds_layer=1 datatype=0 "
    "points=3000,2000,2900,2000,2900,1900,3000,1900\n"
    "path structure=top layer=em2 gds_layer=3 datatype=0 "
    "width=50 points=0,0,500,0\n"
    "sref structure=top target=BUF_X1 x=1000 y=2000 reflect=0 "
    "angle=none\n"
    "sref structure=top target=BUF_X1 x=2000 y=2000 reflect=1 "
    "angle=90\n"
    "sref structure=top target=BUF_X1 x=3000 y=2000 reflect=0 "
    "angle=180\n";

void RegisterFinishSummaryCommand(CommandRegistry& registry,
                                  const std::string& payload,
                                  bool ok) {
  auto status = registry.Register(
      "finish_summary", "finish_summary",
      [payload, ok](CommandContext&, const std::vector<std::string>&) {
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "query broken");
        }
        return CommandResult::Ok(payload);
      });
  EXPECT_TRUE(status.ok());
}

// The gds_summary stub counts its dispatches: the keyed
// RefreshGds test judges the refresh by how often the
// query actually ran.
void RegisterGdsSummaryCommand(CommandRegistry& registry,
                               const std::string& payload, bool ok,
                               int* calls) {
  auto status = registry.Register(
      "gds_summary", "gds_summary",
      [payload, ok, calls](CommandContext&,
                           const std::vector<std::string>&) {
        if (calls != nullptr) ++*calls;
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "query broken");
        }
        return CommandResult::Ok(payload);
      });
  EXPECT_TRUE(status.ok());
}

void FillPanelsContext(CommandContext& context) {
  context.synth.parsed = true;
  context.synth.top_cell = "optloop";
  context.synth.verilog_path = "demo/synth/optloop.v";
  context.synth.elaborated = true;
  context.synth.elaborated_cells = 6;
  context.synth.elaborated_wires = 10;
  context.synth.elaborated_depth = 3;
  context.synth.generic_optimized = true;
  context.synth.generic_script = "default";
  context.synth.generic_before_and = 6;
  context.synth.generic_before_levels = 3;
  context.synth.generic_after_and = 3;
  context.synth.generic_after_levels = 2;
  context.synth.generic_verilog = "demo/synth/optloop_generic.v";
  // F1: the mapped record behind kSummaryPayload.
  context.synth.mapped = true;
  context.synth.mapped_target = "area";
  context.synth.mapped_liberty = "demo/synth/cells.lib";
  context.synth.mapped_verilog = "/tmp/mapped.v";
  context.synth.mapped_cells = 4;
  context.synth.mapped_types = "AND2:3,BUF:1";
  context.synth.mapped_timing_judged = true;
  context.synth.mapped_worst_slack_ns = -0.35;
  context.synth.mapped_total_negative_slack_ns = -0.35;
  context.synth.opt_run = true;
  context.synth.opt_winner = "classic";
  context.synth.opt_iterations = 1;
  context.synth.opt_verilog = "/tmp/out.v";
  context.synth.opt_cells = 4;
  context.synth.opt_types = "AND2:4";
  context.synth.opt_worst_slack_ns = 0.05;
  context.synth.opt_total_negative_slack_ns = 0.0;
  context.synth.equiv_run = true;
  context.synth.equiv_verdict = "equivalent";
  context.synth.equiv_first = "/tmp/mapped.v";
  context.synth.equiv_second = "/tmp/out.v";
}

TEST(GuiSessionView, RefreshPanelsPopulatesFromRecordAndStatsWithoutEcho) {
  CommandRegistry registry;
  RegisterStatsCommand(registry, kStatsPayload, true);
  CommandContext context;
  FillPanelsContext(context);
  SessionView view(registry, context);
  view.RefreshPanels();
  const PanelsModel& panels = view.Panels();
  EXPECT_TRUE(panels.parsed);
  EXPECT_EQ(panels.top, "optloop");
  EXPECT_EQ(panels.verilog_path, "demo/synth/optloop.v");
  EXPECT_TRUE(panels.filelist_path.empty());
  EXPECT_TRUE(panels.filelist_files.empty());
  EXPECT_TRUE(panels.elaborated);
  EXPECT_EQ(panels.elaborated_cells, 6);
  EXPECT_EQ(panels.elaborated_wires, 10);
  EXPECT_EQ(panels.elaborated_depth, 3);
  EXPECT_TRUE(panels.generic_run);
  EXPECT_EQ(panels.generic_script, "default");
  EXPECT_EQ(panels.generic_before_and, 6);
  EXPECT_EQ(panels.generic_before_levels, 3);
  EXPECT_EQ(panels.generic_after_and, 3);
  EXPECT_EQ(panels.generic_after_levels, 2);
  EXPECT_EQ(panels.SavedAnd(), 3);
  EXPECT_EQ(panels.SavedLevels(), 1);
  EXPECT_EQ(panels.generic_verilog, "demo/synth/optloop_generic.v");
  EXPECT_FALSE(panels.live_stats.Empty());
  EXPECT_EQ(panels.live_stats.Module(), "optloop");
  EXPECT_EQ(panels.live_stats.Cells(), 6);
  EXPECT_EQ(panels.live_stats.Wires(), 10);
  EXPECT_EQ(panels.live_stats.Depth(), 3);
  ASSERT_EQ(panels.live_stats.Types().size(), 1u);
  EXPECT_EQ(panels.live_stats.Types()[0].type, "$and");
  EXPECT_EQ(panels.live_stats.Types()[0].count, 6);
  // No synth_summary command is registered here, so the mapped
  // record stays empty even though the context holds one.
  EXPECT_TRUE(panels.mapped_synth.Empty());
  EXPECT_TRUE(view.EchoLog().empty());
  EXPECT_TRUE(view.Messages().empty());
}

TEST(GuiSessionView, RefreshPanelsPopulatesMappedSynthWithoutEcho) {
  CommandRegistry registry;
  RegisterStatsCommand(registry, kStatsPayload, true);
  RegisterSummaryCommand(registry, kSummaryPayload, true);
  CommandContext context;
  FillPanelsContext(context);
  SessionView view(registry, context);
  view.RefreshPanels();
  const PanelsModel& panels = view.Panels();
  EXPECT_FALSE(panels.mapped_synth.Empty());
  EXPECT_EQ(panels.mapped_synth.Target(), "area");
  EXPECT_EQ(panels.mapped_synth.Cells(), 4);
  EXPECT_TRUE(panels.mapped_synth.Judged());
  EXPECT_NEAR(panels.mapped_synth.WorstSlackNs(), -0.35, 1e-9);
  EXPECT_NEAR(panels.mapped_synth.TnsNs(), -0.35, 1e-9);
  EXPECT_TRUE(panels.mapped_synth.OptRun());
  EXPECT_EQ(panels.mapped_synth.OptWinner(), "classic");
  EXPECT_EQ(panels.mapped_synth.OptIterations(), 1);
  EXPECT_NEAR(panels.mapped_synth.OptWorstSlackNs(), 0.05, 1e-9);
  EXPECT_TRUE(panels.mapped_synth.EquivRun());
  EXPECT_EQ(panels.mapped_synth.EquivVerdict(), "equivalent");
  EXPECT_TRUE(view.EchoLog().empty());
  EXPECT_TRUE(view.Messages().empty());
}

TEST(GuiSessionView, RefreshPanelsClearsMappedSynthWhenNotMapped) {
  CommandRegistry registry;
  RegisterStatsCommand(registry, kStatsPayload, true);
  RegisterSummaryCommand(registry, kSummaryPayload, true);
  CommandContext context;
  FillPanelsContext(context);
  SessionView view(registry, context);
  view.RefreshPanels();
  ASSERT_FALSE(view.Panels().mapped_synth.Empty());
  context.synth.mapped = false;
  view.RefreshPanels();
  EXPECT_TRUE(view.Panels().parsed);
  EXPECT_TRUE(view.Panels().elaborated);
  EXPECT_TRUE(view.Panels().generic_run);
  EXPECT_TRUE(view.Panels().mapped_synth.Empty());
}

TEST(GuiSessionView, RefreshPanelsKeepsRecordClearsMappedSynthOnFailedQuery) {
  CommandRegistry registry;
  RegisterStatsCommand(registry, kStatsPayload, true);
  RegisterSummaryCommand(registry, "", false);
  CommandContext context;
  FillPanelsContext(context);
  SessionView view(registry, context);
  view.RefreshPanels();
  EXPECT_TRUE(view.Panels().parsed);
  EXPECT_TRUE(view.Panels().elaborated);
  EXPECT_TRUE(view.Panels().generic_run);
  EXPECT_TRUE(view.Panels().mapped_synth.Empty());
}

TEST(GuiSessionView, RefreshPanelsKeepsRecordClearsMappedSynthOnMalformedPayload) {
  CommandRegistry registry;
  RegisterStatsCommand(registry, kStatsPayload, true);
  RegisterSummaryCommand(registry, "garbage\n", true);
  CommandContext context;
  FillPanelsContext(context);
  SessionView view(registry, context);
  view.RefreshPanels();
  EXPECT_TRUE(view.Panels().parsed);
  EXPECT_TRUE(view.Panels().elaborated);
  EXPECT_TRUE(view.Panels().generic_run);
  EXPECT_TRUE(view.Panels().mapped_synth.Empty());
}

TEST(GuiSessionView, RefreshPanelsFilelistShape) {
  CommandRegistry registry;
  RegisterStatsCommand(registry, kStatsPayload, true);
  CommandContext context;
  context.synth.parsed = true;
  context.synth.top_cell = "top";
  context.synth.filelist_path = "demo/synth/design.f";
  context.synth.filelist_files = {"a.v", "b.v"};
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshPanels();
  const PanelsModel& panels = view.Panels();
  EXPECT_TRUE(panels.parsed);
  EXPECT_EQ(panels.top, "top");
  EXPECT_TRUE(panels.verilog_path.empty());
  EXPECT_EQ(panels.filelist_path, "demo/synth/design.f");
  ASSERT_EQ(panels.filelist_files.size(), 2u);
  EXPECT_EQ(panels.filelist_files[0], "a.v");
  EXPECT_EQ(panels.filelist_files[1], "b.v");
}

TEST(GuiSessionView, RefreshPanelsClearsWhenNotParsed) {
  CommandRegistry registry;
  RegisterStatsCommand(registry, kStatsPayload, true);
  CommandContext context;
  FillPanelsContext(context);
  SessionView view(registry, context);
  view.RefreshPanels();
  ASSERT_TRUE(view.Panels().parsed);
  context.synth.parsed = false;
  view.RefreshPanels();
  EXPECT_FALSE(view.Panels().parsed);
  EXPECT_FALSE(view.Panels().elaborated);
  EXPECT_FALSE(view.Panels().generic_run);
  EXPECT_TRUE(view.Panels().live_stats.Empty());
}

TEST(GuiSessionView, RefreshPanelsClearsLiveStatsWhenNotElaborated) {
  CommandRegistry registry;
  RegisterStatsCommand(registry, kStatsPayload, true);
  CommandContext context;
  FillPanelsContext(context);
  SessionView view(registry, context);
  view.RefreshPanels();
  ASSERT_FALSE(view.Panels().live_stats.Empty());
  context.synth.elaborated = false;
  view.RefreshPanels();
  EXPECT_TRUE(view.Panels().parsed);
  EXPECT_FALSE(view.Panels().elaborated);
  EXPECT_FALSE(view.Panels().generic_run);
  EXPECT_TRUE(view.Panels().live_stats.Empty());
}

TEST(GuiSessionView, RefreshPanelsKeepsRecordClearsLiveStatsOnFailedQuery) {
  CommandRegistry registry;
  RegisterStatsCommand(registry, "", false);
  CommandContext context;
  FillPanelsContext(context);
  SessionView view(registry, context);
  view.RefreshPanels();
  EXPECT_TRUE(view.Panels().parsed);
  EXPECT_TRUE(view.Panels().elaborated);
  EXPECT_EQ(view.Panels().elaborated_cells, 6);
  EXPECT_TRUE(view.Panels().generic_run);
  EXPECT_TRUE(view.Panels().live_stats.Empty());
}

TEST(GuiSessionView, RefreshPanelsKeepsRecordClearsLiveStatsOnMalformedPayload) {
  CommandRegistry registry;
  RegisterStatsCommand(registry, "garbage\n", true);
  CommandContext context;
  FillPanelsContext(context);
  SessionView view(registry, context);
  view.RefreshPanels();
  EXPECT_TRUE(view.Panels().parsed);
  EXPECT_TRUE(view.Panels().elaborated);
  EXPECT_TRUE(view.Panels().generic_run);
  EXPECT_TRUE(view.Panels().live_stats.Empty());
}

TEST(GuiSessionView, DispatchRecordsMessageOnFailure) {
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  const CommandResult result = view.Dispatch("nope", {});
  EXPECT_FALSE(result.ok);
  ASSERT_EQ(view.Messages().size(), 1u);
  EXPECT_EQ(view.Messages()[0],
            "eos::nope: EOS invalid_command: unknown command: eos::nope");
  ASSERT_EQ(view.EchoLog().size(), 2u);
  EXPECT_EQ(view.EchoLog()[0], "eos::nope");
  EXPECT_EQ(view.EchoLog()[1], view.Messages()[0]);
}

TEST(GuiSessionView, DispatchRecordsNoMessageOnSuccess) {
  CommandRegistry registry;
  RegisterPing(registry);
  CommandContext context;
  SessionView view(registry, context);
  const CommandResult result = view.Dispatch("ping", {});
  EXPECT_TRUE(result.ok);
  EXPECT_TRUE(view.Messages().empty());
}

TEST(GuiSessionView, MessagesSurviveRefreshPanels) {
  CommandRegistry registry;
  RegisterStatsCommand(registry, kStatsPayload, true);
  CommandContext context;
  FillPanelsContext(context);
  SessionView view(registry, context);
  ASSERT_FALSE(view.Dispatch("nope", {}).ok);
  ASSERT_EQ(view.Messages().size(), 1u);
  view.RefreshPanels();
  ASSERT_EQ(view.Messages().size(), 1u);
  EXPECT_EQ(view.Messages()[0],
            "eos::nope: EOS invalid_command: unknown command: eos::nope");
}

TEST(ConsoleEntry, ParsesPlainAndPrefixedNames) {
  const eos::ui::ConsoleLine plain = eos::ui::ParseConsoleLine("ping a b");
  EXPECT_TRUE(plain.ok);
  EXPECT_EQ(plain.name, "ping");
  ASSERT_EQ(plain.args.size(), 2u);
  EXPECT_EQ(plain.args[0], "a");
  EXPECT_EQ(plain.args[1], "b");
  const eos::ui::ConsoleLine prefixed =
      eos::ui::ParseConsoleLine("eos::ping a");
  EXPECT_TRUE(prefixed.ok);
  EXPECT_EQ(prefixed.name, "ping");
  ASSERT_EQ(prefixed.args.size(), 1u);
  EXPECT_EQ(prefixed.args[0], "a");
}

TEST(ConsoleEntry, ParsesQuotedArgsAndEscapes) {
  const eos::ui::ConsoleLine parsed =
      eos::ui::ParseConsoleLine("ping \"a b\" \"c\\\"d\" \"e\\\\f\"");
  EXPECT_TRUE(parsed.ok);
  EXPECT_EQ(parsed.name, "ping");
  ASSERT_EQ(parsed.args.size(), 3u);
  EXPECT_EQ(parsed.args[0], "a b");
  EXPECT_EQ(parsed.args[1], "c\"d");
  EXPECT_EQ(parsed.args[2], "e\\f");
}

TEST(ConsoleEntry, BlankAndCommentLinesAreNoOps) {
  const eos::ui::ConsoleLine blank = eos::ui::ParseConsoleLine("   ");
  EXPECT_TRUE(blank.ok);
  EXPECT_TRUE(blank.name.empty());
  const eos::ui::ConsoleLine comment = eos::ui::ParseConsoleLine("  # hello");
  EXPECT_TRUE(comment.ok);
  EXPECT_TRUE(comment.name.empty());
}

TEST(ConsoleEntry, UnterminatedQuoteFails) {
  const eos::ui::ConsoleLine parsed = eos::ui::ParseConsoleLine("ping \"abc");
  EXPECT_FALSE(parsed.ok);
  EXPECT_EQ(parsed.error, "unterminated quote");
}

TEST(GuiSessionView, DispatchEntryRunsAndEchoes) {
  CommandRegistry registry;
  RegisterPing(registry);
  CommandContext context;
  SessionView view(registry, context);
  const CommandResult result =
      view.DispatchEntry("eos::ping \"a b\" plain");
  EXPECT_TRUE(result.ok);
  ASSERT_EQ(view.EchoLog().size(), 2u);
  EXPECT_EQ(view.EchoLog()[0], "eos::ping \"a b\" plain");
  EXPECT_EQ(view.EchoLog()[1], "ok");
}

TEST(GuiSessionView, DispatchEntryBlankRecordsNothing) {
  CommandRegistry registry;
  RegisterPing(registry);
  CommandContext context;
  SessionView view(registry, context);
  EXPECT_TRUE(view.DispatchEntry("   ").ok);
  EXPECT_TRUE(view.EchoLog().empty());
  EXPECT_TRUE(view.Messages().empty());
}

TEST(GuiSessionView, DispatchEntryMalformedEchoesAndMessages) {
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  const CommandResult result = view.DispatchEntry("ping \"abc");
  EXPECT_FALSE(result.ok);
  ASSERT_EQ(view.EchoLog().size(), 2u);
  EXPECT_EQ(view.EchoLog()[0], "ping \"abc");
  EXPECT_EQ(view.EchoLog()[1],
            "ping \"abc: EOS invalid_command: unterminated quote");
  ASSERT_EQ(view.Messages().size(), 1u);
  EXPECT_EQ(view.Messages()[0],
            "ping \"abc: EOS invalid_command: unterminated quote");
}

TEST(GuiSessionView, DispatchEntryMultiLineRunsEach) {
  CommandRegistry registry;
  RegisterPing(registry);
  CommandContext context;
  SessionView view(registry, context);
  const CommandResult result =
      view.DispatchEntry("eos::ping a\neos::ping b");
  EXPECT_TRUE(result.ok);
  ASSERT_EQ(view.EchoLog().size(), 4u);
  EXPECT_EQ(view.EchoLog()[0], "eos::ping a");
  EXPECT_EQ(view.EchoLog()[1], "ok");
  EXPECT_EQ(view.EchoLog()[2], "eos::ping b");
  EXPECT_EQ(view.EchoLog()[3], "ok");
}

TEST(GuiSessionView, DispatchEntryPastedBlobRunsEach) {
  CommandRegistry registry;
  RegisterPing(registry);
  CommandContext context;
  SessionView view(registry, context);
  const CommandResult result =
      view.DispatchEntry("eos::ping a eos::ping b eos::ping c");
  EXPECT_TRUE(result.ok);
  ASSERT_EQ(view.EchoLog().size(), 6u);
  EXPECT_EQ(view.EchoLog()[0], "eos::ping a");
  EXPECT_EQ(view.EchoLog()[1], "ok");
  EXPECT_EQ(view.EchoLog()[2], "eos::ping b");
  EXPECT_EQ(view.EchoLog()[3], "ok");
  EXPECT_EQ(view.EchoLog()[4], "eos::ping c");
  EXPECT_EQ(view.EchoLog()[5], "ok");
}

TEST(GuiSessionView, DispatchEntryContinuesPastFailure) {
  CommandRegistry registry;
  RegisterPing(registry);
  CommandContext context;
  SessionView view(registry, context);
  const CommandResult result =
      view.DispatchEntry("eos::ping a\neos::nope\neos::ping b");
  EXPECT_FALSE(result.ok);
  // The aggregate is the first failure: later segments still
  // ran, but the entry reports the failure that stopped the
  // streak.
  EXPECT_EQ(result.diag, eos::ui::Diag::kInvalidCommand);
  EXPECT_NE(result.message.find("unknown command: eos::nope"),
            std::string::npos);
  ASSERT_EQ(view.EchoLog().size(), 6u);
  EXPECT_EQ(view.EchoLog()[0], "eos::ping a");
  EXPECT_EQ(view.EchoLog()[1], "ok");
  EXPECT_EQ(view.EchoLog()[2], "eos::nope");
  EXPECT_EQ(view.EchoLog()[3],
            "eos::nope: EOS invalid_command: unknown command: eos::nope");
  EXPECT_EQ(view.EchoLog()[4], "eos::ping b");
  EXPECT_EQ(view.EchoLog()[5], "ok");
}

TEST(GuiSessionView, DispatchEntryBareMultiCommandReportsError) {
  CommandRegistry registry;
  auto status = registry.Register(
      "one", "one <arg>",
      [](CommandContext&, const std::vector<std::string>& args) {
        if (args.size() != 1) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidCommand,
                                     "want 1 arg");
        }
        return CommandResult::Ok("got=" + args[0]);
      });
  EXPECT_TRUE(status.ok());
  CommandContext context;
  SessionView view(registry, context);
  // Bare command names never start a segment, so the blob parses
  // as one command with too many arguments: it must fail loudly
  // in the transcript, never silently do nothing.
  const CommandResult result = view.DispatchEntry("one a one b");
  EXPECT_FALSE(result.ok);
  ASSERT_EQ(view.EchoLog().size(), 2u);
  EXPECT_EQ(view.EchoLog()[0], "eos::one a one b");
  EXPECT_EQ(view.EchoLog()[1],
            "eos::one a one b: EOS invalid_command: want 1 arg");
}

TEST(GuiSessionView, DispatchEntrySendsMultiLinePayloadToLog) {
  CommandRegistry registry;
  auto status = registry.Register(
      "multi", "multi",
      [](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Ok("a=1\nb=2\n");
      });
  EXPECT_TRUE(status.ok());
  CommandContext context;
  SessionView view(registry, context);
  EXPECT_TRUE(view.DispatchEntry("multi").ok);
  // The transcript keeps the echo plus one outcome line; the
  // output lines live in the log.
  ASSERT_EQ(view.EchoLog().size(), 2u);
  EXPECT_EQ(view.EchoLog()[0], "eos::multi");
  EXPECT_EQ(view.EchoLog()[1], "ok");
  ASSERT_EQ(view.Log().size(), 3u);
  EXPECT_EQ(view.Log()[0].text, "eos::multi");
  EXPECT_EQ(view.Log()[1].text, "a=1");
  EXPECT_EQ(view.Log()[2].text, "b=2");
}

// The history sink gets every successfully parsed console line in
// normalized eos:: form (the echo line), including a dispatch the
// registry rejects, so the terminal REPL can recall it; a bare
// name is prefixed, since it would fail as Tcl.
TEST(GuiSessionView, DispatchEntryFeedsHistorySinkNormalized) {
  CommandRegistry registry;
  RegisterPing(registry);
  CommandContext context;
  SessionView view(registry, context);
  std::vector<std::string> fed;
  view.SetHistorySink(
      [&fed](const std::string& line) { fed.push_back(line); });
  EXPECT_TRUE(view.DispatchEntry("ping \"a b\" plain").ok);
  EXPECT_TRUE(view.DispatchEntry("eos::ping").ok);
  EXPECT_FALSE(view.DispatchEntry("nope").ok);
  ASSERT_EQ(fed.size(), 3u);
  EXPECT_EQ(fed[0], "eos::ping \"a b\" plain");
  EXPECT_EQ(fed[1], "eos::ping");
  EXPECT_EQ(fed[2], "eos::nope");
}

// Blank, comment, and malformed lines never reach the sink: only
// a line parsed into a command is shared.
TEST(GuiSessionView, DispatchEntrySkipsSinkForBlankCommentAndMalformed) {
  CommandRegistry registry;
  RegisterPing(registry);
  CommandContext context;
  SessionView view(registry, context);
  std::vector<std::string> fed;
  view.SetHistorySink(
      [&fed](const std::string& line) { fed.push_back(line); });
  EXPECT_TRUE(view.DispatchEntry("   ").ok);
  EXPECT_TRUE(view.DispatchEntry("# comment").ok);
  EXPECT_FALSE(view.DispatchEntry("ping \"abc").ok);
  EXPECT_TRUE(fed.empty());
}

void RegisterCheckpointStubs(CommandRegistry& registry) {
  auto one_arg = [](CommandContext&, const std::vector<std::string>& args) {
    if (args.size() != 1) {
      return CommandResult::Fail(eos::ui::Diag::kInvalidCommand, "want 1 arg");
    }
    return CommandResult::Ok("ok=1");
  };
  auto no_arg = [](CommandContext&, const std::vector<std::string>& args) {
    if (!args.empty()) {
      return CommandResult::Fail(eos::ui::Diag::kInvalidCommand, "want 0 args");
    }
    return CommandResult::Ok("ok=1");
  };
  EXPECT_TRUE(registry.Register("checkpoint", "checkpoint <path>", one_arg)
                  .ok());
  EXPECT_TRUE(
      registry.Register("restore", "restore <path>", one_arg).ok());
  EXPECT_TRUE(
      registry.Register("close_design", "close_design", no_arg).ok());
}

TEST(GuiSessionView, CheckpointNameTracksSuccessfulDispatches) {
  CommandRegistry registry;
  RegisterCheckpointStubs(registry);
  CommandContext context;
  SessionView view(registry, context);
  EXPECT_TRUE(view.CheckpointName().empty());
  EXPECT_TRUE(view.Dispatch("checkpoint", {"/tmp/a.ckpt"}).ok);
  EXPECT_EQ(view.CheckpointName(), "/tmp/a.ckpt");
  EXPECT_TRUE(view.Dispatch("restore", {"/tmp/b.ckpt"}).ok);
  EXPECT_EQ(view.CheckpointName(), "/tmp/b.ckpt");
  EXPECT_TRUE(view.Dispatch("close_design", {}).ok);
  EXPECT_TRUE(view.CheckpointName().empty());
}

TEST(GuiSessionView, CheckpointNameIgnoresFailures) {
  CommandRegistry registry;
  RegisterCheckpointStubs(registry);
  CommandContext context;
  SessionView view(registry, context);
  EXPECT_TRUE(view.Dispatch("checkpoint", {"/tmp/a.ckpt"}).ok);
  EXPECT_FALSE(view.Dispatch("checkpoint", {}).ok);
  EXPECT_EQ(view.CheckpointName(), "/tmp/a.ckpt");
}

TEST(ConsoleHistory, EmptyHistoryNavigatesNowhere) {
  eos::ui::ConsoleHistory history;
  EXPECT_FALSE(history.Up("draft").has_value());
  EXPECT_FALSE(history.Down().has_value());
}

TEST(ConsoleHistory, UpDownCyclesAndRestoresDraft) {
  eos::ui::ConsoleHistory history;
  history.Add("create_scenario func_tt func tt estimate");
  history.Add("elaborate");
  EXPECT_EQ(history.Up("draft").value_or(""), "elaborate");
  EXPECT_EQ(history.Up("draft").value_or(""), "create_scenario func_tt func tt estimate");
  EXPECT_EQ(history.Up("draft").value_or(""), "create_scenario func_tt func tt estimate");
  EXPECT_EQ(history.Down().value_or(""), "elaborate");
  EXPECT_EQ(history.Down().value_or(""), "draft");
  EXPECT_FALSE(history.Down().has_value());
}

TEST(ConsoleHistory, AddIgnoresEmptyAndConsecutiveDuplicates) {
  eos::ui::ConsoleHistory history;
  history.Add("");
  history.Add("elaborate");
  history.Add("elaborate");
  EXPECT_EQ(history.Up("draft").value_or(""), "elaborate");
  EXPECT_EQ(history.Up("draft").value_or(""), "elaborate");
  history.Add("synth_generic");
  EXPECT_EQ(history.Up("draft").value_or(""), "synth_generic");
  EXPECT_EQ(history.Up("draft").value_or(""), "elaborate");
}

TEST(ConsoleCompletion, MatchesBarePrefix) {
  const std::vector<std::string> names = {"create_scenario", "elaborate",
                                          "read_verilog", "synth_generic"};
  const std::vector<std::string> got =
      eos::ui::CompleteConsoleCommand(names, "ela");
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0], "elaborate");
}

TEST(ConsoleCompletion, KeepsEosPrefix) {
  const std::vector<std::string> names = {"create_scenario", "elaborate",
                                          "read_verilog", "synth_generic"};
  const std::vector<std::string> got =
      eos::ui::CompleteConsoleCommand(names, "eos::syn");
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0], "eos::synth_generic");
}

TEST(ConsoleCompletion, EmptyWordMatchesAllAndArgumentsMatchNone) {
  const std::vector<std::string> names = {"elaborate", "read_verilog"};
  EXPECT_EQ(eos::ui::CompleteConsoleCommand(names, "").size(), 2u);
  EXPECT_TRUE(eos::ui::CompleteConsoleCommand(names, "elaborate foo").empty());
  EXPECT_TRUE(eos::ui::CompleteConsoleCommand(names, "zzz").empty());
}

#ifdef EOS_UI_GUI_HAVE_QT6
// The splash minimum-visible seam is pure arithmetic on the
// SplashScreen class, so it is testable without constructing
// a widget (no QApplication needed here). The full close path
// (timer fires, splash finishes and deletes itself) runs only
// inside RunGui on the real event loop.
TEST(SplashMinimumVisible, WaitsTheFullMinimumWhenJustShown) {
  EXPECT_EQ(eos::ui::SplashScreen::kMinimumVisibleMs, 2000);
  EXPECT_EQ(eos::ui::SplashScreen::RemainingVisibleMs(0), 2000);
  EXPECT_EQ(eos::ui::SplashScreen::RemainingVisibleMs(1), 1999);
  EXPECT_EQ(eos::ui::SplashScreen::RemainingVisibleMs(500), 1500);
}

TEST(SplashMinimumVisible, ClosesAtOnceAfterTheMinimum) {
  EXPECT_EQ(eos::ui::SplashScreen::RemainingVisibleMs(1999), 1);
  EXPECT_EQ(eos::ui::SplashScreen::RemainingVisibleMs(2000), 0);
  EXPECT_EQ(eos::ui::SplashScreen::RemainingVisibleMs(2001), 0);
  EXPECT_EQ(eos::ui::SplashScreen::RemainingVisibleMs(60000), 0);
}

TEST(SplashMinimumVisible, NegativeElapsedCountsAsZero) {
  EXPECT_EQ(eos::ui::SplashScreen::RemainingVisibleMs(-5), 2000);
}
#endif

TEST(ConsoleEntry, SplitSegmentsOnNewlines) {
  const std::vector<std::string> names = {"ping", "elaborate"};
  const std::vector<std::string> got = eos::ui::SplitConsoleSegments(
      "eos::ping a\neos::elaborate\n", names);
  ASSERT_EQ(got.size(), 2u);
  EXPECT_EQ(got[0], "eos::ping a");
  EXPECT_EQ(got[1], "eos::elaborate");
}

TEST(ConsoleEntry, SplitSegmentsOnEosMarkers) {
  const std::vector<std::string> names = {"ping", "elaborate"};
  const std::vector<std::string> got = eos::ui::SplitConsoleSegments(
      "eos::ping a eos::elaborate", names);
  ASSERT_EQ(got.size(), 2u);
  EXPECT_EQ(got[0], "eos::ping a");
  EXPECT_EQ(got[1], "eos::elaborate");
}

TEST(ConsoleEntry, SplitSegmentsIgnoresQuotedMarkers) {
  const std::vector<std::string> names = {"ping", "elaborate"};
  const std::vector<std::string> got = eos::ui::SplitConsoleSegments(
      "ping \"eos::elaborate\" eos::ping", names);
  ASSERT_EQ(got.size(), 2u);
  EXPECT_EQ(got[0], "ping \"eos::elaborate\"");
  EXPECT_EQ(got[1], "eos::ping");
}

TEST(ConsoleEntry, SplitSegmentsIgnoresUnknownMarkers) {
  const std::vector<std::string> names = {"ping"};
  const std::vector<std::string> got = eos::ui::SplitConsoleSegments(
      "eos::nope eos::ping", names);
  ASSERT_EQ(got.size(), 2u);
  EXPECT_EQ(got[0], "eos::nope");
  EXPECT_EQ(got[1], "eos::ping");
}

TEST(ConsoleEntry, SplitSegmentsIgnoresBareNames) {
  const std::vector<std::string> names = {"ping", "elaborate"};
  const std::vector<std::string> got =
      eos::ui::SplitConsoleSegments("ping a elaborate", names);
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0], "ping a elaborate");
}

TEST(ConsoleEntry, SplitSegmentsDropsBlanks) {
  const std::vector<std::string> names = {"ping"};
  EXPECT_TRUE(eos::ui::SplitConsoleSegments("   \n\n", names).empty());
  const std::vector<std::string> got =
      eos::ui::SplitConsoleSegments("\neos::ping\n\n", names);
  ASSERT_EQ(got.size(), 1u);
  EXPECT_EQ(got[0], "eos::ping");
}

// U1: the SelectionModel publishes one shared selection;
// every publish replaces the whole record and bumps the
// revision, and Clear on an empty selection is a no-op.
TEST(SelectionModel, PublishesAndClearsWithRevision) {
  SelectionModel model;
  EXPECT_TRUE(model.Current().Empty());
  EXPECT_EQ(model.Current().revision, 0u);
  model.SelectInstance("top/u_mid");
  EXPECT_EQ(model.Current().kind, Selection::Kind::kInstance);
  EXPECT_EQ(model.Current().path, "top/u_mid");
  EXPECT_EQ(model.Current().revision, 1u);
  model.SelectInstance("top/u_mid");
  EXPECT_EQ(model.Current().revision, 2u);
  model.SelectRegion("top/u_mid", 0, 0, 100, 200);
  EXPECT_EQ(model.Current().kind, Selection::Kind::kIssueRegion);
  EXPECT_EQ(model.Current().x2, 100);
  EXPECT_EQ(model.Current().y2, 200);
  EXPECT_EQ(model.Current().revision, 3u);
  model.Clear();
  EXPECT_TRUE(model.Current().Empty());
  EXPECT_EQ(model.Current().revision, 4u);
  model.Clear();
  EXPECT_EQ(model.Current().revision, 4u);
}

// U1: selecting a hierarchy path in the session publishes
// the shared selection, and the Inspector renders the
// selected node's module and ports from the hierarchy.
TEST(GuiSessionView, InspectorRendersSelectedInstance) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshHierarchy();
  ASSERT_FALSE(view.Hierarchy().Empty());
  EXPECT_TRUE(view.Inspector().Empty());
  ASSERT_TRUE(view.SelectHierarchyPath("top/u_mid"));
  EXPECT_EQ(view.Selection().Current().kind, Selection::Kind::kInstance);
  EXPECT_EQ(view.Selection().Current().path, "top/u_mid");
  view.RefreshInspector();
  const std::string text = view.Inspector().Text();
  EXPECT_NE(text.find("Instance top/u_mid"), std::string::npos);
  EXPECT_NE(text.find("module: mid"), std::string::npos);
  EXPECT_NE(text.find("ports: a, b, y"), std::string::npos);
  EXPECT_EQ(view.Inspector().Summary(), "top/u_mid");
}

// The clocked demo's models at fixture scale, for the
// palette model tests: the ten-metal route, the GDS census,
// the floorplan, the placement, and the signoff verdicts.
struct LayoutDemoModels {
  RouteModel route;
  GdsModel gds;
  FloorplanModel floorplan;
  PlacementModel placement;
  SignoffModel signoff;
  LayoutDemoModels() {
    EXPECT_TRUE(route.LoadPayload(kDemoStackRoutePayload));
    EXPECT_TRUE(gds.LoadPayload(kGdsSummaryPayload));
    EXPECT_TRUE(floorplan.LoadPayload(kFloorplanPayload));
    EXPECT_TRUE(placement.LoadPayload(kPlacementPayload));
    EXPECT_TRUE(signoff.LoadPayload(kSignoffPayload));
  }
  LayoutLayerModel Layers() const {
    LayoutLayerModel layers;
    layers.Rebuild(route, gds, floorplan, placement, signoff);
    return layers;
  }
};

std::vector<std::string> LayerRowNames(const LayoutLayerModel& layers,
                                       const std::string& group) {
  std::vector<std::string> names;
  for (const LayoutLayerRow* row : layers.RowsInGroup(group)) {
    names.push_back(row->name);
  }
  return names;
}

std::vector<std::string> VisibleRowNames(const LayoutLayerModel& layers) {
  std::vector<std::string> names;
  for (const LayoutLayerRow& row : layers.Rows()) {
    if (row.visible) names.push_back(row.group + "/" + row.name);
  }
  return names;
}

// U6a: the palette model generates the clocked demo's rows
// from the session's models, in stack order, with no FEOL
// group (the mock tech carries no FEOL layers).
TEST(LayoutLayerModel, DemoStackRowsInOrder) {
  LayoutDemoModels models;
  LayoutLayerModel layers = models.Layers();
  EXPECT_EQ(layers.GroupNames(),
            (std::vector<std::string>{"BEOL", "Floorplan+Annotation",
                                      "Verification"}));
  EXPECT_EQ(LayerRowNames(layers, "BEOL"),
            (std::vector<std::string>{
                "em1", "via1", "em2", "via2", "em3", "via3", "em4",
                "via4", "em5", "via5", "em6", "via6", "em7", "via7",
                "em8", "via8", "em9", "via9", "em10"}));
  EXPECT_EQ(LayerRowNames(layers, "Floorplan+Annotation"),
            (std::vector<std::string>{"die", "core", "rows", "pins",
                                      "instances"}));
  EXPECT_EQ(LayerRowNames(layers, "Verification"),
            (std::vector<std::string>{"m1", "m2", "via", "lvs"}));
  EXPECT_EQ(layers.Rows().size(), 28u);
  EXPECT_EQ(layers.Preset(), "");
  // Every row is visible by default; metals are solid, vias
  // are cross-hatched, annotation rows are outlines.
  for (const LayoutLayerRow& row : layers.Rows()) {
    EXPECT_TRUE(row.visible) << row.group << "/" << row.name;
    EXPECT_TRUE(row.selectable) << row.group << "/" << row.name;
    EXPECT_FALSE(row.locked) << row.group << "/" << row.name;
  }
  const LayoutLayerRow* em1 = layers.Find("BEOL", "em1");
  ASSERT_NE(em1, nullptr);
  EXPECT_EQ(em1->kind, "metal");
  EXPECT_EQ(em1->stipple, LayoutStipple::kSolid);
  const LayoutLayerRow* via1 = layers.Find("BEOL", "via1");
  ASSERT_NE(via1, nullptr);
  EXPECT_EQ(via1->kind, "via");
  EXPECT_EQ(via1->stipple, LayoutStipple::kCross);
  const LayoutLayerRow* rows = layers.Find("Floorplan+Annotation", "rows");
  ASSERT_NE(rows, nullptr);
  EXPECT_EQ(rows->stipple, LayoutStipple::kOutline);
  EXPECT_EQ(layers.Find("FEOL", "m1"), nullptr);
}

// U6a: the presets flip exactly their judged row sets, an
// unknown preset changes nothing, and a manual visibility
// change clears the preset to custom.
TEST(LayoutLayerModel, PresetsFlipExactRowSets) {
  LayoutDemoModels models;
  LayoutLayerModel layers = models.Layers();
  ASSERT_TRUE(layers.ApplyPreset("floorplan"));
  EXPECT_EQ(layers.Preset(), "floorplan");
  EXPECT_EQ(VisibleRowNames(layers),
            (std::vector<std::string>{
                "Floorplan+Annotation/die", "Floorplan+Annotation/core",
                "Floorplan+Annotation/rows",
                "Floorplan+Annotation/pins"}));
  ASSERT_TRUE(layers.ApplyPreset("placed"));
  EXPECT_EQ(layers.Preset(), "placed");
  EXPECT_EQ(VisibleRowNames(layers),
            (std::vector<std::string>{
                "Floorplan+Annotation/die", "Floorplan+Annotation/core",
                "Floorplan+Annotation/rows",
                "Floorplan+Annotation/pins",
                "Floorplan+Annotation/instances"}));
  ASSERT_TRUE(layers.ApplyPreset("routed"));
  EXPECT_EQ(layers.Preset(), "routed");
  EXPECT_EQ(VisibleRowNames(layers).size(), 28u);
  ASSERT_TRUE(layers.ApplyPreset("gds"));
  EXPECT_EQ(layers.Preset(), "gds");
  EXPECT_EQ(VisibleRowNames(layers).size(), 27u);
  EXPECT_FALSE(
      layers.Find("Floorplan+Annotation", "rows")->visible);
  ASSERT_TRUE(layers.ApplyPreset("drc"));
  EXPECT_EQ(layers.Preset(), "drc");
  EXPECT_EQ(VisibleRowNames(layers).size(), 25u);
  EXPECT_TRUE(layers.Find("Floorplan+Annotation", "die")->visible);
  EXPECT_TRUE(layers.Find("Floorplan+Annotation", "core")->visible);
  EXPECT_FALSE(
      layers.Find("Floorplan+Annotation", "rows")->visible);
  EXPECT_FALSE(
      layers.Find("Floorplan+Annotation", "pins")->visible);
  EXPECT_FALSE(
      layers.Find("Floorplan+Annotation", "instances")->visible);
  EXPECT_TRUE(layers.Find("BEOL", "em1")->visible);
  EXPECT_TRUE(layers.Find("Verification", "m1")->visible);
  EXPECT_TRUE(layers.Find("Verification", "lvs")->visible);
  EXPECT_FALSE(layers.ApplyPreset("bogus"));
  EXPECT_EQ(layers.Preset(), "drc");
  ASSERT_TRUE(layers.SetVisible("BEOL", "em1", false));
  EXPECT_EQ(layers.Preset(), "");
  EXPECT_FALSE(layers.Find("BEOL", "em1")->visible);
}

// U6a: AV/NV/AS/NS over every row, solo with restore, and
// the entry layer.
TEST(LayoutLayerModel, AvNvAsNsAndSolo) {
  LayoutDemoModels models;
  LayoutLayerModel layers = models.Layers();
  layers.NoneVisible();
  EXPECT_EQ(layers.Preset(), "");
  for (const LayoutLayerRow& row : layers.Rows()) {
    EXPECT_FALSE(row.visible) << row.group << "/" << row.name;
  }
  layers.AllVisible();
  for (const LayoutLayerRow& row : layers.Rows()) {
    EXPECT_TRUE(row.visible) << row.group << "/" << row.name;
  }
  layers.NoneSelectable();
  for (const LayoutLayerRow& row : layers.Rows()) {
    EXPECT_FALSE(row.selectable) << row.group << "/" << row.name;
  }
  layers.AllSelectable();
  for (const LayoutLayerRow& row : layers.Rows()) {
    EXPECT_TRUE(row.selectable) << row.group << "/" << row.name;
  }
  ASSERT_TRUE(layers.SetSolo("BEOL", "em2"));
  EXPECT_TRUE(layers.SoloActive());
  EXPECT_EQ(VisibleRowNames(layers),
            (std::vector<std::string>{"BEOL/em2"}));
  layers.ClearSolo();
  EXPECT_FALSE(layers.SoloActive());
  EXPECT_EQ(VisibleRowNames(layers).size(), 28u);
  EXPECT_FALSE(layers.SetSolo("BEOL", "em99"));
  EXPECT_FALSE(layers.SoloActive());
  ASSERT_TRUE(layers.SetEntryLayer("em2"));
  EXPECT_EQ(layers.EntryLayer(), "em2");
  EXPECT_FALSE(layers.SetEntryLayer("em99"));
  EXPECT_EQ(layers.EntryLayer(), "em2");
  layers.ClearEntryLayer();
  EXPECT_EQ(layers.EntryLayer(), "");
}

// U6a: a rebuild preserves per-row state, applies the
// active preset to new rows only, and drops the entry layer
// when its row goes away.
TEST(LayoutLayerModel, RebuildPreservesState) {
  RouteModel two_layer;
  ASSERT_TRUE(two_layer.LoadPayload(kRouteSummaryPayload));
  LayoutLayerModel layers;
  layers.Rebuild(two_layer, GdsModel(), FloorplanModel(),
                 PlacementModel(), SignoffModel());
  EXPECT_EQ(LayerRowNames(layers, "BEOL"),
            (std::vector<std::string>{"em1", "via1", "em2"}));
  ASSERT_TRUE(layers.SetVisible("BEOL", "em2", false));
  EXPECT_EQ(layers.Preset(), "");
  // The ten-metal rebuild: em2 keeps its manual hide, the
  // new rows take the default (visible, no preset active).
  RouteModel ten_layer;
  ASSERT_TRUE(ten_layer.LoadPayload(kDemoStackRoutePayload));
  layers.Rebuild(ten_layer, GdsModel(), FloorplanModel(),
                 PlacementModel(), SignoffModel());
  EXPECT_FALSE(layers.Find("BEOL", "em2")->visible);
  EXPECT_TRUE(layers.Find("BEOL", "em3")->visible);
  EXPECT_TRUE(layers.Find("BEOL", "via2")->visible);
  // A preset applies to the surviving rows, and the rebuild
  // keeps it: back on two layers, every row is visible.
  ASSERT_TRUE(layers.ApplyPreset("routed"));
  layers.Rebuild(two_layer, GdsModel(), FloorplanModel(),
                 PlacementModel(), SignoffModel());
  EXPECT_EQ(layers.Preset(), "routed");
  EXPECT_EQ(LayerRowNames(layers, "BEOL"),
            (std::vector<std::string>{"em1", "via1", "em2"}));
  for (const LayoutLayerRow& row : layers.Rows()) {
    EXPECT_TRUE(row.visible) << row.group << "/" << row.name;
  }
  // The entry layer survives a rebuild that keeps its row,
  // and clears when the rows go away.
  ASSERT_TRUE(layers.SetEntryLayer("em2"));
  layers.Rebuild(ten_layer, GdsModel(), FloorplanModel(),
                 PlacementModel(), SignoffModel());
  EXPECT_EQ(layers.EntryLayer(), "em2");
  layers.Rebuild(RouteModel(), GdsModel(), FloorplanModel(),
                 PlacementModel(), SignoffModel());
  EXPECT_TRUE(layers.Rows().empty());
  EXPECT_EQ(layers.EntryLayer(), "");
}

// U6a: the via name derivation and the GDS display name,
// the two names the model and the canvas share.
TEST(LayoutLayerModel, ViaAndGdsRowNames) {
  EXPECT_EQ(LayoutViaRowName("em1"), "via1");
  EXPECT_EQ(LayoutViaRowName("em10"), "via10");
  EXPECT_EQ(LayoutViaRowName("metal"), "");
  EXPECT_EQ(LayoutGdsRowName("em1", 1), "em1");
  EXPECT_EQ(LayoutGdsRowName("", 7), "gds7");
}

// U6a: with no route model, the BEOL rows come from the GDS
// census alone, in GDS number order.
TEST(LayoutLayerModel, GdsOnlyRows) {
  GdsModel gds;
  ASSERT_TRUE(gds.LoadPayload(kGdsSummaryPayload));
  LayoutLayerModel layers;
  layers.Rebuild(RouteModel(), gds, FloorplanModel(), PlacementModel(),
                 SignoffModel());
  EXPECT_EQ(layers.GroupNames(), (std::vector<std::string>{"BEOL"}));
  EXPECT_EQ(LayerRowNames(layers, "BEOL"),
            (std::vector<std::string>{"em1", "via1", "em2"}));
}

#ifdef EOS_GUI_HAVE_QT6

using eos::ui::BlockDiagram;
using eos::ui::FindDialog;
using eos::ui::AnalysisModel;
using eos::ui::AnalysisWindow;
using eos::ui::MainWindow;
using eos::ui::PhysicalView;
using eos::ui::RenderExtractText;
using eos::ui::RenderResultsText;
using eos::ui::RenderTimingText;
using eos::ui::SchematicView;
using eos::ui::SchematicDiagram;
using eos::ui::TimingPathsView;
using eos::ui::HierarchyBrowser;

// Widget rendering tests: both diagrams sit on a dark
// background, so every shape is a white contour with no fill
// and every label is white text. These tests need a
// QApplication; the offscreen platform keeps them headless in
// CI. They compile out without Qt.
QApplication* OutlineTestApp() {
  static int argc = 1;
  static char arg0[] = "eda_ui_gui_unit_test";
  static char* argv[] = {arg0, nullptr};
  qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
  // Heap-allocated and deliberately never deleted: destroying a
  // static QApplication at exit segfaults while tearing down its
  // QPointingDevice children (Qt 6.4, offscreen). The process
  // reclaims it; no test outlives the process.
  static QApplication* app = new QApplication(argc, argv);
  return app;
}

template <typename T>
std::vector<T*> OutlineSceneItems(const QGraphicsScene* scene) {
  std::vector<T*> found;
  for (QGraphicsItem* item : scene->items()) {
    if (auto* typed = qgraphicsitem_cast<T*>(item)) {
      found.push_back(typed);
    }
  }
  return found;
}

bool OutlineRectNear(const QRectF& a, const QRectF& b) {
  return std::abs(a.left() - b.left()) < 0.01 &&
         std::abs(a.top() - b.top()) < 0.01 &&
         std::abs(a.width() - b.width()) < 0.01 &&
         std::abs(a.height() - b.height()) < 0.01;
}

// A SessionView whose schematic holds the flat optloop payload:
// three AND gates, four input terminals, two output terminals.
struct OutlineSchematicView {
  CommandRegistry registry;
  CommandContext context;
  SessionView view;
  OutlineSchematicView() : view(registry, context) {
    OutlineTestApp();
    RegisterHierarchyCommand(registry, kFlatPayload, true);
    RegisterSchematicCommand(registry, nullptr);
    context.synth.elaborated = true;
    view.RefreshHierarchy();
    view.RefreshSchematic();
  }
};

// A SessionView whose block diagram holds the top payload:
// two hier blocks, three input terminals, one output terminal.
struct OutlineBlockView {
  CommandRegistry registry;
  CommandContext context;
  SessionView view;
  OutlineBlockView() : view(registry, context) {
    OutlineTestApp();
    RegisterHierarchyCommand(registry, kNestedPayload, true);
    RegisterBlocksCommand(registry, nullptr);
    context.synth.elaborated = true;
    view.RefreshHierarchy();
    view.RefreshDiagram();
  }
};

// A SessionView whose block diagram holds the U4 styled
// payload: a clock net and two buses over two blocks.
struct StyledBlockView {
  CommandRegistry registry;
  CommandContext context;
  SessionView view;
  StyledBlockView() : view(registry, context) {
    OutlineTestApp();
    RegisterHierarchyCommand(registry, kNestedPayload, true);
    RegisterStyledBlocksCommand(registry);
    context.synth.elaborated = true;
    view.RefreshHierarchy();
    view.RefreshDiagram();
  }
};

const char kOutlineTwoGateHierarchy[] =
    "top=two\n"
    "node path=two module=two ports=a,b,c,d,y1,y2\n";

// Two disconnected AND gates, so selecting one dims the other.
const char kOutlineTwoGateSchematic[] =
    "module=two\n"
    "parent port=a direction=in\n"
    "parent port=b direction=in\n"
    "parent port=c direction=in\n"
    "parent port=d direction=in\n"
    "parent port=y1 direction=out\n"
    "parent port=y2 direction=out\n"
    "gate instance=g1 type=$and ports=A:in,B:in,Y:out\n"
    "gate instance=g2 type=$and ports=A:in,B:in,Y:out\n"
    "net name=a gates=g1:A terminals=a\n"
    "net name=b gates=g1:B terminals=b\n"
    "net name=c gates=g2:A terminals=c\n"
    "net name=d gates=g2:B terminals=d\n"
    "net name=y1 gates=g1:Y terminals=y1\n"
    "net name=y2 gates=g2:Y terminals=y2\n";

void RegisterTwoGateSchematic(CommandRegistry& registry) {
  auto status = registry.Register(
      "synth_schematic", "synth_schematic <module>",
      [](CommandContext&, const std::vector<std::string>& args) {
        if (args.size() == 1 && args[0] == "two") {
          return CommandResult::Ok(kOutlineTwoGateSchematic);
        }
        return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                   "unknown module");
      });
  EXPECT_TRUE(status.ok());
}

const char kOutlineAluHierarchy[] =
    "top=alu\n"
    "node path=alu module=alu ports=op,x,y,z\n";

void RegisterAluSchematic(CommandRegistry& registry) {
  auto status = registry.Register(
      "synth_schematic", "synth_schematic <module>",
      [](CommandContext&, const std::vector<std::string>& args) {
        if (args.size() == 1 && args[0] == "alu") {
          return CommandResult::Ok(kSchematicAluPayload);
        }
        return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                   "unknown module");
      });
  EXPECT_TRUE(status.ok());
}

// A leaf module exercising the newer symbols: a $mux, a $adff
// flip-flop, a $eq comparator, a $mem box with its equation,
// and a $shl box with its glyph.
const char kSchematicSymsPayload[] =
    "module=syms\n"
    "parent port=a direction=in\n"
    "parent port=b direction=in\n"
    "parent port=clk direction=in\n"
    "parent port=en direction=in\n"
    "parent port=y direction=out\n"
    "parent port=q direction=out\n"
    "parent port=e direction=out\n"
    "parent port=s direction=out\n"
    "gate instance=mux1 type=$mux ports=A:in,B:in,S:in,Y:out\n"
    "gate instance=ff1 type=$adff ports=ARST:in,CLK:in,D:in,Q:out\n"
    "gate instance=eq1 type=$eq ports=A:in,B:in,Y:out\n"
    "gate instance=mem1 type=$mem "
    "ports=RD_ADDR:in,RD_DATA:out,WR_DATA:in,WR_EN:in,CLK:in\n"
    "gate instance=sh1 type=$shl ports=A:in,B:in,Y:out\n"
    "net name=a gates=mux1:A,eq1:A,mem1:RD_ADDR,sh1:A terminals=a\n"
    "net name=b gates=mux1:B,eq1:B,mem1:WR_DATA,sh1:B terminals=b\n"
    "net name=clk gates=ff1:CLK,mem1:CLK terminals=clk\n"
    "net name=en gates=mux1:S,ff1:ARST,mem1:WR_EN terminals=en\n"
    "net name=m gates=mux1:Y,ff1:D terminals=\n"
    "net name=y gates=ff1:Q terminals=y\n"
    "net name=q gates=mem1:RD_DATA terminals=q\n"
    "net name=e gates=eq1:Y terminals=e\n"
    "net name=s gates=sh1:Y terminals=s\n";

const char kOutlineSymsHierarchy[] =
    "top=syms\n"
    "node path=syms module=syms ports=a,b,clk,en,y,q,e,s\n";

void RegisterSymsSchematic(CommandRegistry& registry) {
  auto status = registry.Register(
      "synth_schematic", "synth_schematic <module>",
      [](CommandContext&, const std::vector<std::string>& args) {
        if (args.size() == 1 && args[0] == "syms") {
          return CommandResult::Ok(kSchematicSymsPayload);
        }
        return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                   "unknown module");
      });
  EXPECT_TRUE(status.ok());
}

// Builds the syms schematic in a diagram and returns the
// scene, following the ClickHighlights fixture pattern.
const QGraphicsScene* BuildSymsScene(CommandRegistry& registry,
                                     CommandContext& context,
                                     SessionView& view,
                                     SchematicDiagram& diagram) {
  RegisterHierarchyCommand(registry, kOutlineSymsHierarchy, true);
  RegisterSymsSchematic(registry);
  context.synth.elaborated = true;
  view.RefreshHierarchy();
  view.RefreshSchematic();
  if (view.Schematic().Empty()) return nullptr;
  diagram.show();
  QApplication::processEvents();
  diagram.Refresh();
  QApplication::processEvents();
  return diagram.Scene();
}

// The gate outline holding a type label: generic gates draw
// as outlined rects, shaped gates as paths, both 64 high.
QRectF SymsGateRectForLabel(const QGraphicsScene* scene,
                            const std::string& label) {
  QPointF at;
  bool found = false;
  for (const QGraphicsSimpleTextItem* text :
       OutlineSceneItems<QGraphicsSimpleTextItem>(scene)) {
    if (text->text().toStdString() == label) {
      at = text->pos();
      found = true;
      break;
    }
  }
  if (!found) return QRectF();
  for (const QGraphicsRectItem* rect :
       OutlineSceneItems<QGraphicsRectItem>(scene)) {
    if (rect->pen().style() == Qt::NoPen) continue;
    if (std::abs(rect->rect().height() - 64) > 0.01) continue;
    if (rect->rect().contains(at)) return rect->rect();
  }
  for (const QGraphicsPathItem* path :
       OutlineSceneItems<QGraphicsPathItem>(scene)) {
    const QRectF bounds = path->path().boundingRect();
    if (std::abs(bounds.height() - 64) > 0.01) continue;
    if (bounds.contains(at)) return bounds;
  }
  return QRectF();
}

// The text item with exactly this text, or nullptr.
const QGraphicsSimpleTextItem* SymsTextItem(
    const QGraphicsScene* scene, const std::string& text) {
  for (const QGraphicsSimpleTextItem* item :
       OutlineSceneItems<QGraphicsSimpleTextItem>(scene)) {
    if (item->text().toStdString() == text) return item;
  }
  return nullptr;
}

// Panel rework: the issues model parses a synth_issues
// payload, sorts by severity, and counts per severity. The
// payload lists the issues out of order on purpose: the
// warning comes first, then the error, then the info.
const char kIssuesPayload[] =
    "checked=hierarchy resolution, multiple drivers, undriven "
    "nets, combinational loops, inferred latches, unknown cell "
    "types, unconnected ports, top ports, empty modules\n"
    "netlist=elaborated\n"
    "issue severity=warning code=unconnected_port module=top "
    "path=top/u_mid target=u_add file= line=0 message=Port Y of cell "
    "u_add is unconnected\n"
    "issue severity=error code=unresolved_reference module=broken_top "
    "path=broken_top target=u_missing file=broken.v line=2 "
    "message=Module does_not_exist instantiated at broken_top/u_missing "
    "is not defined\n"
    "issue severity=info code=empty_module module=top path=top "
    "target= file= line=0 message=Module top has no cells\n";

TEST(IssuesModel, ParsesPayloadSortsBySeverityAndCounts) {
  IssuesModel model;
  ASSERT_TRUE(model.LoadPayload(kIssuesPayload));
  EXPECT_TRUE(model.Loaded());
  EXPECT_EQ(model.Netlist(), "elaborated");
  EXPECT_NE(model.Checked().find("multiple drivers"), std::string::npos);
  ASSERT_EQ(model.Issues().size(), 3u);
  EXPECT_EQ(model.ErrorCount(), 1);
  EXPECT_EQ(model.WarningCount(), 1);
  EXPECT_EQ(model.InfoCount(), 1);
  EXPECT_EQ(model.Issues()[0].severity, "error");
  EXPECT_EQ(model.Issues()[0].code, "unresolved_reference");
  EXPECT_EQ(model.Issues()[0].target, "u_missing");
  EXPECT_EQ(model.Issues()[0].file, "broken.v");
  EXPECT_EQ(model.Issues()[0].line, 2);
  EXPECT_EQ(IssuesModel::DisplayPath(model.Issues()[0]),
            "broken_top/u_missing");
  EXPECT_EQ(model.Issues()[1].severity, "warning");
  EXPECT_EQ(model.Issues()[1].code, "unconnected_port");
  EXPECT_TRUE(model.Issues()[1].file.empty());
  EXPECT_EQ(model.Issues()[1].line, 0);
  EXPECT_EQ(IssuesModel::DisplayPath(model.Issues()[1]), "top/u_mid/u_add");
  EXPECT_EQ(model.Issues()[2].severity, "info");
  EXPECT_EQ(model.Issues()[2].code, "empty_module");
  EXPECT_TRUE(model.Issues()[2].target.empty());
  EXPECT_EQ(IssuesModel::DisplayPath(model.Issues()[2]), "top");
}

TEST(IssuesModel, ParsesEmptyPayload) {
  IssuesModel model;
  ASSERT_TRUE(model.LoadPayload(
      "checked=hierarchy resolution, multiple drivers, undriven "
      "nets, combinational loops, inferred latches, unknown cell "
      "types, unconnected ports, top ports, empty modules\n"
      "netlist=generic\n"));
  EXPECT_TRUE(model.Loaded());
  EXPECT_EQ(model.Netlist(), "generic");
  EXPECT_TRUE(model.Issues().empty());
  EXPECT_EQ(model.ErrorCount(), 0);
  EXPECT_EQ(model.WarningCount(), 0);
  EXPECT_EQ(model.InfoCount(), 0);
}

TEST(IssuesModel, RejectsMalformedPayloads) {
  IssuesModel model;
  ASSERT_TRUE(model.LoadPayload(kIssuesPayload));
  const std::string good_checked = model.Checked();
  // Bad netlist value.
  EXPECT_FALSE(model.LoadPayload(
      "checked=hierarchy resolution\nnetlist=bogus\n"));
  // Missing checked line.
  EXPECT_FALSE(model.LoadPayload("netlist=elaborated\n"));
  // Unknown severity.
  EXPECT_FALSE(model.LoadPayload(
      "checked=hierarchy resolution\nnetlist=elaborated\n"
      "issue severity=fatal code=x module=m path=p target= file= "
      "line=0 message=bad\n"));
  // Missing message field.
  EXPECT_FALSE(model.LoadPayload(
      "checked=hierarchy resolution\nnetlist=elaborated\n"
      "issue severity=error code=x module=m path=p target= file= "
      "line=0\n"));
  // Negative line number.
  EXPECT_FALSE(model.LoadPayload(
      "checked=hierarchy resolution\nnetlist=elaborated\n"
      "issue severity=error code=x module=m path=p target= file= "
      "line=-1 message=bad\n"));
  // Empty code.
  EXPECT_FALSE(model.LoadPayload(
      "checked=hierarchy resolution\nnetlist=elaborated\n"
      "issue severity=error code= module=m path=p target= file= "
      "line=0 message=bad\n"));
  // A malformed load keeps the previous issues.
  EXPECT_EQ(model.Checked(), good_checked);
  ASSERT_EQ(model.Issues().size(), 3u);
}

TEST(IssuesModel, ReloadReplacesPreviousIssues) {
  IssuesModel model;
  ASSERT_TRUE(model.LoadPayload(kIssuesPayload));
  ASSERT_EQ(model.Issues().size(), 3u);
  ASSERT_TRUE(model.LoadPayload(
      "checked=hierarchy resolution\nnetlist=elaborated\n"));
  EXPECT_TRUE(model.Issues().empty());
  model.Clear();
  EXPECT_FALSE(model.Loaded());
  EXPECT_TRUE(model.Issues().empty());
}

// U7: the merged list over elaboration issues plus the
// in-tree DRC violations: sources labeled, severity order
// stable (the elaboration error and the DRC error first, in
// source order, then the warning, then the info), DRC rows
// carrying the check, net, layer, and bbox.
TEST(IssueListModel, MergesElaborationAndDrcWithSourcesLabeled) {
  IssuesModel issues;
  ASSERT_TRUE(issues.LoadPayload(kIssuesPayload));
  SignoffModel signoff;
  ASSERT_TRUE(signoff.LoadPayload(kSignoffIntreePayload));
  ASSERT_EQ(signoff.DrcViolationList().size(), 1u);
  IssueListModel list;
  list.Build(issues, signoff);
  ASSERT_EQ(list.Rows().size(), 4u);
  EXPECT_EQ(list.ElaborationCount(), 3u);
  EXPECT_EQ(list.DrcCount(), 1u);
  EXPECT_EQ(list.LvsCount(), 0u);
  EXPECT_EQ(list.ErrorCount(), 2);
  EXPECT_EQ(list.WarningCount(), 1);
  EXPECT_EQ(list.InfoCount(), 1);
  EXPECT_EQ(list.Rows()[0].source, IssueSource::kElaboration);
  EXPECT_EQ(list.Rows()[0].severity, "error");
  EXPECT_EQ(list.Rows()[0].code, "unresolved_reference");
  EXPECT_EQ(list.Rows()[1].source, IssueSource::kDrc);
  EXPECT_EQ(list.Rows()[1].severity, "error");
  EXPECT_EQ(list.Rows()[1].code, "metal1.width");
  EXPECT_EQ(list.Rows()[1].message, "width=30");
  EXPECT_EQ(list.Rows()[1].object, "n_mid");
  EXPECT_EQ(list.Rows()[1].layer, "metal1");
  EXPECT_EQ(list.Rows()[1].net, "n_mid");
  EXPECT_TRUE(list.Rows()[1].has_bbox);
  EXPECT_EQ(list.Rows()[1].x1, 2985);
  EXPECT_EQ(list.Rows()[1].y1, 6900);
  EXPECT_EQ(list.Rows()[1].x2, 3015);
  EXPECT_EQ(list.Rows()[1].y2, 7100);
  EXPECT_EQ(list.Rows()[2].severity, "warning");
  EXPECT_EQ(list.Rows()[2].code, "unconnected_port");
  EXPECT_EQ(list.Rows()[3].severity, "info");
  EXPECT_EQ(list.Rows()[3].code, "empty_module");
  // The elaboration rows keep their locate references; the
  // DRC row carries none.
  EXPECT_EQ(list.Rows()[2].path, "top/u_mid");
  EXPECT_EQ(list.Rows()[2].target, "u_add");
  EXPECT_TRUE(list.Rows()[1].path.empty());
  EXPECT_TRUE(list.Rows()[1].target.empty());
  EXPECT_FALSE(list.Rows()[0].has_bbox);
  list.Clear();
  EXPECT_TRUE(list.Rows().empty());
  EXPECT_EQ(list.ElaborationCount(), 0u);
}

// U7: the merged list over elaboration issues plus the
// in-tree LVS mismatches: both mismatch kinds labeled, with
// their nets, pins, layers, and bboxes.
TEST(IssueListModel, MergesElaborationAndLvsWithSourcesLabeled) {
  IssuesModel issues;
  ASSERT_TRUE(issues.LoadPayload(kIssuesPayload));
  SignoffModel signoff;
  ASSERT_TRUE(signoff.LoadPayload(kSignoffLvsIntreePayload));
  ASSERT_EQ(signoff.LvsMismatchList().size(), 2u);
  IssueListModel list;
  list.Build(issues, signoff);
  ASSERT_EQ(list.Rows().size(), 5u);
  EXPECT_EQ(list.ElaborationCount(), 3u);
  EXPECT_EQ(list.DrcCount(), 0u);
  EXPECT_EQ(list.LvsCount(), 2u);
  EXPECT_EQ(list.ErrorCount(), 3);
  EXPECT_EQ(list.Rows()[0].source, IssueSource::kElaboration);
  EXPECT_EQ(list.Rows()[1].source, IssueSource::kLvs);
  EXPECT_EQ(list.Rows()[1].code, "open");
  EXPECT_EQ(list.Rows()[1].object, "n_mid");
  EXPECT_EQ(list.Rows()[1].net, "n_mid");
  EXPECT_NE(list.Rows()[1].message.find("pin=u_cnt/_800_:CK"),
            std::string::npos);
  EXPECT_TRUE(list.Rows()[1].layer.empty());
  EXPECT_TRUE(list.Rows()[1].has_bbox);
  EXPECT_EQ(list.Rows()[1].x1, 100);
  EXPECT_EQ(list.Rows()[1].y1, 200);
  EXPECT_EQ(list.Rows()[1].x2, 300);
  EXPECT_EQ(list.Rows()[1].y2, 400);
  EXPECT_EQ(list.Rows()[2].source, IssueSource::kLvs);
  EXPECT_EQ(list.Rows()[2].code, "short");
  EXPECT_EQ(list.Rows()[2].object, "n_a");
  EXPECT_EQ(list.Rows()[2].layer, "em2");
  EXPECT_NE(list.Rows()[2].message.find("other_net=n_b"),
            std::string::npos);
  EXPECT_EQ(list.Rows()[2].x1, 500);
  EXPECT_EQ(list.Rows()[2].y2, 700);
  EXPECT_EQ(list.Rows()[3].severity, "warning");
  EXPECT_EQ(list.Rows()[4].severity, "info");
  // A rebuild replaces the rows whole: an unloaded signoff
  // leaves the elaboration rows alone.
  SignoffModel empty_signoff;
  list.Build(issues, empty_signoff);
  ASSERT_EQ(list.Rows().size(), 3u);
  EXPECT_EQ(list.DrcCount(), 0u);
  EXPECT_EQ(list.LvsCount(), 0u);
  // Source names as the view renders them.
  EXPECT_EQ(IssueListModel::SourceName(IssueSource::kElaboration),
            "elaboration");
  EXPECT_EQ(IssueListModel::SourceName(IssueSource::kDrc), "drc");
  EXPECT_EQ(IssueListModel::SourceName(IssueSource::kLvs), "lvs");
}

// A full timing_summary payload for the optloop acceptance
// chain: one scene at worst slack +0.05 ns, the vclk clock
// row, five violator rows, three worst paths, the coverage
// summary, and the QoR rows.
const char kTimingPayload[] =
    "source=verilog scenes=1 revision=3\n"
    "clock name=vclk generated=0 period=1.25 rise=0 fall=0.625 "
    "attrs= skew=none sources={-}\n"
    "scene=func_tt mode=func corner=tt parasitics=estimate "
    "worst_slack_ns=0.05 total_negative_slack_ns=0 "
    "worst_hold_slack_ns=0.45 total_negative_hold_slack_ns=0 "
    "max_transition_ns=0 max_transition_violations=0 "
    "max_capacitance_pf=0 max_capacitance_violations=0 max_fanout=0 "
    "max_fanout_violations=0\n"
    "scene=func_tt class=max_delay violator=- slack=0.05 cost=0 "
    "weight=1 violations=0\n"
    "scene=func_tt class=min_delay violator=- slack=0.45 cost=0 "
    "weight=1 violations=0\n"
    "scene=func_tt class=max_transition violator=- limit=none "
    "weight=1 violations=0\n"
    "scene=func_tt class=max_capacitance violator=- limit=none "
    "weight=1 violations=0\n"
    "scene=func_tt class=max_fanout violator=- limit=none weight=1 "
    "violations=0\n"
    "path scene=func_tt check=setup endpoint=y1 startpoint=a "
    "slack=0.05 arrival=1.2 required=1.25\n"
    "path scene=func_tt check=setup endpoint=y2 startpoint=a "
    "slack=0.05 arrival=1.2 required=1.25\n"
    "path scene=func_tt check=hold endpoint=y1 startpoint=a "
    "slack=0.45 arrival=0.8 required=0.35\n"
    "coverage scene=func_tt checks=4 tested=4 untested=0\n"
    "coverage scene=func_tt type=setup tested=2 untested=0 "
    "percent=100.0\n"
    "coverage scene=func_tt type=hold tested=2 untested=0 "
    "percent=100.0\n"
    "qor scene=func_tt setup_groups=1 hold_groups=1 union_tns=0 "
    "union_endpoints=0 every_group_tns=0 every_group_endpoints=0 "
    "hold_union_tns=0 hold_union_endpoints=0 hold_every_group_tns=0 "
    "hold_every_group_endpoints=0 cells=4 area=8 compile_cpu_s=0.01\n"
    "qor scene=func_tt group=vclk check=setup wns=0.05 tns=0 "
    "violating_paths=0\n"
    "qor scene=func_tt group=vclk check=hold wns=0.45 tns=0 "
    "violating_paths=0\n"
    "qor scene=func_tt cell=AND2 count=4 area=8\n"
    "qor scene=func_tt drc=max_transition violations=0 "
    "worst_slack=none\n"
    "qor scene=func_tt drc=max_capacitance violations=0 "
    "worst_slack=none\n"
    "qor scene=func_tt drc=max_fanout violations=0 worst_slack=none\n";

// U5: the same scene with bottleneck capture on: the capture
// line, waived fields on the violator and path rows, per-point
// lines for the worst path, and the unmatched-waivers line.
const char kTimingCapturePayload[] =
    "source=verilog scenes=1 revision=3\n"
    "capture enabled=1\n"
    "clock name=vclk generated=0 period=1.25 rise=0 fall=0.625 "
    "attrs= skew=none sources={-}\n"
    "scene=func_tt mode=func corner=tt parasitics=estimate "
    "worst_slack_ns=-0.1 total_negative_slack_ns=0.1 "
    "worst_hold_slack_ns=0.45 total_negative_hold_slack_ns=0 "
    "max_transition_ns=0 max_transition_violations=0 "
    "max_capacitance_pf=0 max_capacitance_violations=0 max_fanout=0 "
    "max_fanout_violations=0\n"
    "scene=func_tt class=max_delay violator=y1 slack=-0.1 cost=0.1 "
    "weight=1 violations=1 waived=1\n"
    "scene=func_tt class=min_delay violator=- slack=0.45 cost=0 "
    "weight=1 violations=0 waived=0\n"
    "scene=func_tt class=max_transition violator=- limit=none "
    "weight=1 violations=0 waived=0\n"
    "scene=func_tt class=max_capacitance violator=- limit=none "
    "weight=1 violations=0 waived=0\n"
    "scene=func_tt class=max_fanout violator=- limit=none weight=1 "
    "violations=0 waived=0\n"
    "path scene=func_tt check=setup endpoint=y1 startpoint=a "
    "slack=-0.1 arrival=1.35 required=1.25 waived=-\n"
    "point scene=func_tt check=setup endpoint=y1 index=0 pin=a "
    "instance=- cell=- edge=- fanout=1 cap=-1 slew=0.05 incr=0.1 "
    "arrival=0.1\n"
    "point scene=func_tt check=setup endpoint=y1 index=1 pin=g1/A "
    "instance=g1 cell=BUF_X1 edge=rise fanout=1 cap=0.01 slew=0.06 "
    "incr=0.5 arrival=0.6\n"
    "point scene=func_tt check=setup endpoint=y1 index=2 pin=g1/Y "
    "instance=g1 cell=BUF_X1 edge=rise fanout=2 cap=0.02 slew=0.07 "
    "incr=0.75 arrival=1.35\n"
    "path scene=func_tt check=setup endpoint=y2 startpoint=a "
    "slack=0.05 arrival=1.2 required=1.25 waived=w-timing\n"
    "scene=func_tt waivers_unmatched=-\n"
    "coverage scene=func_tt checks=4 tested=4 untested=0\n"
    "coverage scene=func_tt type=setup tested=2 untested=0 "
    "percent=100.0\n"
    "coverage scene=func_tt type=hold tested=2 untested=0 "
    "percent=100.0\n"
    "qor scene=func_tt setup_groups=1 hold_groups=1 union_tns=0.1 "
    "union_endpoints=1 every_group_tns=0.1 every_group_endpoints=1 "
    "hold_union_tns=0 hold_union_endpoints=0 hold_every_group_tns=0 "
    "hold_every_group_endpoints=0 cells=4 area=8 compile_cpu_s=0.01\n"
    "qor scene=func_tt group=vclk check=setup wns=-0.1 tns=0.1 "
    "violating_paths=1\n"
    "qor scene=func_tt group=vclk check=hold wns=0.45 tns=0 "
    "violating_paths=0\n"
    "qor scene=func_tt cell=AND2 count=4 area=8\n"
    "qor scene=func_tt drc=max_transition violations=0 "
    "worst_slack=none\n"
    "qor scene=func_tt drc=max_capacitance violations=0 "
    "worst_slack=none\n"
    "qor scene=func_tt drc=max_fanout violations=0 worst_slack=none\n";

// U5: the capture payload with hierarchy endpoints, for the
// Timing Paths widget tests: the worst path runs from a
// hierarchy pin to a hierarchy pin.
const char kTimingWidgetPayload[] =
    "source=verilog scenes=1 revision=3\n"
    "capture enabled=1\n"
    "clock name=vclk generated=0 period=1.25 rise=0 fall=0.625 "
    "attrs= skew=none sources={-}\n"
    "scene=func_tt mode=func corner=tt parasitics=estimate "
    "worst_slack_ns=-0.1 total_negative_slack_ns=0.1 "
    "worst_hold_slack_ns=0.45 total_negative_hold_slack_ns=0 "
    "max_transition_ns=0 max_transition_violations=0 "
    "max_capacitance_pf=0 max_capacitance_violations=0 max_fanout=0 "
    "max_fanout_violations=0\n"
    "scene=func_tt class=max_delay violator=y1 slack=-0.1 cost=0.1 "
    "weight=1 violations=1 waived=1\n"
    "scene=func_tt class=min_delay violator=- slack=0.45 cost=0 "
    "weight=1 violations=0 waived=0\n"
    "scene=func_tt class=max_transition violator=- limit=none "
    "weight=1 violations=0 waived=0\n"
    "scene=func_tt class=max_capacitance violator=- limit=none "
    "weight=1 violations=0 waived=0\n"
    "scene=func_tt class=max_fanout violator=- limit=none weight=1 "
    "violations=0 waived=0\n"
    "path scene=func_tt check=setup endpoint=clk_top/u_div/q "
    "startpoint=clk_top/u_div/d slack=-0.1 arrival=1.35 "
    "required=1.25 waived=-\n"
    "point scene=func_tt check=setup endpoint=clk_top/u_div/q "
    "index=0 pin=clk_top/u_div/d instance=clk_top/u_div cell=- "
    "edge=- fanout=1 cap=-1 slew=0.05 incr=0.1 arrival=0.1\n"
    "point scene=func_tt check=setup endpoint=clk_top/u_div/q "
    "index=1 pin=g1/A instance=g1 cell=BUF_X1 edge=rise fanout=1 "
    "cap=0.01 slew=0.06 incr=0.5 arrival=0.6\n"
    "point scene=func_tt check=setup endpoint=clk_top/u_div/q "
    "index=2 pin=g1/Y instance=g1 cell=BUF_X1 edge=rise fanout=2 "
    "cap=0.02 slew=0.07 incr=0.75 arrival=1.35\n"
    "path scene=func_tt check=setup endpoint=y2 startpoint=a "
    "slack=0.05 arrival=1.2 required=1.25 waived=w-timing\n"
    "scene=func_tt waivers_unmatched=-\n"
    "coverage scene=func_tt checks=4 tested=4 untested=0\n"
    "coverage scene=func_tt type=setup tested=2 untested=0 "
    "percent=100.0\n"
    "coverage scene=func_tt type=hold tested=2 untested=0 "
    "percent=100.0\n"
    "qor scene=func_tt setup_groups=1 hold_groups=1 union_tns=0.1 "
    "union_endpoints=1 every_group_tns=0.1 every_group_endpoints=1 "
    "hold_union_tns=0 hold_union_endpoints=0 hold_every_group_tns=0 "
    "hold_every_group_endpoints=0 cells=4 area=8 compile_cpu_s=0.01\n"
    "qor scene=func_tt group=vclk check=setup wns=-0.1 tns=0.1 "
    "violating_paths=1\n"
    "qor scene=func_tt group=vclk check=hold wns=0.45 tns=0 "
    "violating_paths=0\n"
    "qor scene=func_tt cell=AND2 count=4 area=8\n"
    "qor scene=func_tt drc=max_transition violations=0 "
    "worst_slack=none\n"
    "qor scene=func_tt drc=max_capacitance violations=0 "
    "worst_slack=none\n"
    "qor scene=func_tt drc=max_fanout violations=0 worst_slack=none\n";

TEST(TimingModel, ParsesFullPayload) {
  TimingModel model;
  ASSERT_TRUE(model.LoadPayload(kTimingPayload));
  EXPECT_TRUE(model.Loaded());
  EXPECT_EQ(model.Source(), "verilog");
  ASSERT_EQ(model.Scenes().size(), 1u);
  const TimingScene& scene = model.Scenes()[0];
  EXPECT_EQ(scene.scene, "func_tt");
  EXPECT_EQ(scene.mode, "func");
  EXPECT_EQ(scene.corner, "tt");
  EXPECT_EQ(scene.parasitics, "estimate");
  EXPECT_EQ(scene.worst_slack_ns, "0.05");
  EXPECT_EQ(scene.total_negative_slack_ns, "0");
  EXPECT_EQ(scene.worst_hold_slack_ns, "0.45");
  EXPECT_EQ(scene.max_transition_violations, 0u);
  ASSERT_EQ(model.Clocks().size(), 1u);
  const TimingClock& clock = model.Clocks()[0];
  EXPECT_EQ(clock.name, "vclk");
  EXPECT_FALSE(clock.generated);
  EXPECT_EQ(clock.period, "1.25");
  EXPECT_EQ(clock.rise, "0");
  EXPECT_EQ(clock.fall, "0.625");
  EXPECT_EQ(clock.skew, "none");
  EXPECT_EQ(clock.sources, "{-}");
  EXPECT_TRUE(model.GeneratedClocks().empty());
  EXPECT_TRUE(model.BindClocks().empty());
  ASSERT_EQ(model.Violators().size(), 5u);
  EXPECT_EQ(model.Violators()[0].klass, "max_delay");
  EXPECT_EQ(model.Violators()[0].violator, "-");
  EXPECT_EQ(model.Violators()[0].slack, "0.05");
  EXPECT_EQ(model.Violators()[0].cost, "0");
  EXPECT_EQ(model.Violators()[0].violations, 0u);
  EXPECT_TRUE(model.Violators()[0].has_limit);
  EXPECT_EQ(model.Violators()[2].klass, "max_transition");
  EXPECT_FALSE(model.Violators()[2].has_limit);
  ASSERT_EQ(model.Paths().size(), 3u);
  EXPECT_EQ(model.Paths()[0].check, "setup");
  EXPECT_EQ(model.Paths()[0].endpoint, "y1");
  EXPECT_EQ(model.Paths()[0].startpoint, "a");
  EXPECT_EQ(model.Paths()[0].slack, "0.05");
  EXPECT_EQ(model.Paths()[2].check, "hold");
  ASSERT_EQ(model.CoverageTotals().size(), 1u);
  EXPECT_EQ(model.CoverageTotals()[0].checks, 4u);
  EXPECT_EQ(model.CoverageTotals()[0].tested, 4u);
  EXPECT_EQ(model.CoverageTotals()[0].untested, 0u);
  ASSERT_EQ(model.CoverageTypes().size(), 2u);
  EXPECT_EQ(model.CoverageTypes()[0].type, "setup");
  EXPECT_EQ(model.CoverageTypes()[0].percent, "100.0");
  ASSERT_EQ(model.QorScenes().size(), 1u);
  EXPECT_EQ(model.QorScenes()[0].cells, 4u);
  EXPECT_EQ(model.QorScenes()[0].area, "8");
  EXPECT_EQ(model.QorScenes()[0].compile_cpu_s, "0.01");
  ASSERT_EQ(model.QorGroups().size(), 2u);
  EXPECT_EQ(model.QorGroups()[0].group, "vclk");
  EXPECT_EQ(model.QorGroups()[0].wns, "0.05");
  ASSERT_EQ(model.QorCells().size(), 1u);
  EXPECT_EQ(model.QorCells()[0].cell, "AND2");
  EXPECT_EQ(model.QorCells()[0].count, 4u);
  ASSERT_EQ(model.QorDrcs().size(), 3u);
  EXPECT_EQ(model.QorDrcs()[0].drc, "max_transition");
  EXPECT_EQ(model.QorDrcs()[0].worst_slack, "none");
}

TEST(TimingModel, RejectsMalformedPayloads) {
  const char* bad[] = {
      // No header.
      "scene=func_tt mode=func corner=tt parasitics=estimate "
      "worst_slack_ns=0.05 total_negative_slack_ns=0 "
      "worst_hold_slack_ns=0.45 total_negative_hold_slack_ns=0 "
      "max_transition_ns=0 max_transition_violations=0 "
      "max_capacitance_pf=0 max_capacitance_violations=0 max_fanout=0 "
      "max_fanout_violations=0\n",
      // Unknown source.
      "source=odb2 scenes=1 revision=3\n",
      // Scene count mismatch.
      "source=verilog scenes=2 revision=3\n"
      "scene=func_tt mode=func corner=tt parasitics=estimate "
      "worst_slack_ns=0.05 total_negative_slack_ns=0 "
      "worst_hold_slack_ns=0.45 total_negative_hold_slack_ns=0 "
      "max_transition_ns=0 max_transition_violations=0 "
      "max_capacitance_pf=0 max_capacitance_violations=0 max_fanout=0 "
      "max_fanout_violations=0\n",
      // A clock with a non-numeric skew: skew is a number or
      // none (a wired set_clock_uncertainty value loads; see
      // AcceptsNumericSkew below).
      "source=verilog scenes=1 revision=3\n"
      "clock name=vclk generated=0 period=1.25 rise=0 fall=0.625 "
      "attrs= skew=abc sources={-}\n",
      // A path naming a scene the payload never summarized.
      "source=verilog scenes=1 revision=3\n"
      "scene=func_tt mode=func corner=tt parasitics=estimate "
      "worst_slack_ns=0.05 total_negative_slack_ns=0 "
      "worst_hold_slack_ns=0.45 total_negative_hold_slack_ns=0 "
      "max_transition_ns=0 max_transition_violations=0 "
      "max_capacitance_pf=0 max_capacitance_violations=0 max_fanout=0 "
      "max_fanout_violations=0\n"
      "path scene=func_xx check=setup endpoint=y1 startpoint=a "
      "slack=0.05 arrival=1.2 required=1.25\n",
      // An unknown key on a scene line.
      "source=verilog scenes=1 revision=3\n"
      "scene=func_tt mode=func corner=tt parasitics=estimate "
      "worst_slack_ns=0.05 total_negative_slack_ns=0 "
      "worst_hold_slack_ns=0.45 total_negative_hold_slack_ns=0 "
      "max_transition_ns=0 max_transition_violations=0 "
      "max_capacitance_pf=0 max_capacitance_violations=0 max_fanout=0 "
      "max_fanout_violations=0 extra=1\n",
      // A two-token worst_slack: the value must be one token.
      "source=verilog scenes=1 revision=3\n"
      "scene=func_tt mode=func corner=tt parasitics=estimate "
      "worst_slack_ns=0.05 total_negative_slack_ns=0 "
      "worst_hold_slack_ns=0.45 total_negative_hold_slack_ns=0 "
      "max_transition_ns=0 max_transition_violations=0 "
      "max_capacitance_pf=0 max_capacitance_violations=0 max_fanout=0 "
      "max_fanout_violations=0\n"
      "scene=func_tt class=max_delay violator=- slack=0.05 cost=0 "
      "weight=1 violations=0\n"
      "scene=func_tt class=min_delay violator=- slack=0.45 cost=0 "
      "weight=1 violations=0\n"
      "scene=func_tt class=max_transition violator=- limit=none "
      "weight=1 violations=0\n"
      "scene=func_tt class=max_capacitance violator=- limit=none "
      "weight=1 violations=0\n"
      "scene=func_tt class=max_fanout violator=- limit=none weight=1 "
      "violations=0\n"
      "coverage scene=func_tt checks=0 tested=0 untested=0\n"
      "qor scene=func_tt setup_groups=0 hold_groups=0 union_tns=0 "
      "union_endpoints=0 every_group_tns=0 every_group_endpoints=0 "
      "hold_union_tns=0 hold_union_endpoints=0 hold_every_group_tns=0 "
      "hold_every_group_endpoints=0 cells=0 area=0 compile_cpu_s=n/a\n"
      "qor scene=func_tt drc=max_transition violations=0 "
      "worst_slack=no limit\n",
  };
  for (const char* payload : bad) {
    TimingModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << "payload: " << payload;
    EXPECT_FALSE(model.Loaded());
  }
  // A malformed load keeps the previous timing, and a payload
  // missing one violator class is malformed.
  TimingModel model;
  ASSERT_TRUE(model.LoadPayload(kTimingPayload));
  EXPECT_FALSE(model.LoadPayload("garbage\n"));
  EXPECT_EQ(model.Scenes().size(), 1u);
  EXPECT_EQ(model.Scenes()[0].worst_slack_ns, "0.05");
  const std::string missing_class =
      std::string(kTimingPayload).substr(
          0, std::string(kTimingPayload).find(
                 "scene=func_tt class=max_fanout"));
  EXPECT_FALSE(model.LoadPayload(missing_class));
  EXPECT_EQ(model.Scenes().size(), 1u);
}

// The skew column carries the setup uncertainty read_sdc
// wired onto the clock rows: a number loads, "none" loads, a
// non-number is malformed (clock-network design section 2.5).
TEST(TimingModel, AcceptsNumericSkew) {
  const auto with_skew = [](const std::string& skew) {
    std::string payload = kTimingPayload;
    const std::string token = "skew=none";
    const std::size_t at = payload.find(token);
    EXPECT_NE(at, std::string::npos);
    if (at != std::string::npos) {
      payload.replace(at, token.size(), "skew=" + skew);
    }
    return payload;
  };
  TimingModel model;
  ASSERT_TRUE(model.LoadPayload(with_skew("0.1")));
  ASSERT_EQ(model.Clocks().size(), 1u);
  EXPECT_EQ(model.Clocks()[0].skew, "0.1");
  ASSERT_TRUE(model.LoadPayload(with_skew("none")));
  EXPECT_EQ(model.Clocks()[0].skew, "none");
  EXPECT_FALSE(model.LoadPayload(with_skew("abc")));
  // The failed load kept the previous model.
  EXPECT_EQ(model.Clocks()[0].skew, "none");
}

// U5: the capture payload loads its points, waived fields,
// and unmatched waivers, and reports capture on.
TEST(TimingModel, ParsesCapturePayloadWithPoints) {
  TimingModel model;
  ASSERT_TRUE(model.LoadPayload(kTimingCapturePayload));
  EXPECT_TRUE(model.CaptureEnabled());
  ASSERT_EQ(model.Paths().size(), 2u);
  EXPECT_EQ(model.Paths()[0].waived, "-");
  ASSERT_EQ(model.Paths()[0].points.size(), 3u);
  EXPECT_EQ(model.Paths()[0].points[0].pin, "a");
  EXPECT_EQ(model.Paths()[0].points[0].instance, "-");
  EXPECT_EQ(model.Paths()[0].points[0].cell, "-");
  EXPECT_EQ(model.Paths()[0].points[0].edge, "-");
  EXPECT_EQ(model.Paths()[0].points[0].incr_ns, "0.1");
  EXPECT_EQ(model.Paths()[0].points[1].pin, "g1/A");
  EXPECT_EQ(model.Paths()[0].points[1].instance, "g1");
  EXPECT_EQ(model.Paths()[0].points[1].cell, "BUF_X1");
  EXPECT_EQ(model.Paths()[0].points[1].edge, "rise");
  EXPECT_EQ(model.Paths()[0].points[1].incr_ns, "0.5");
  EXPECT_EQ(model.Paths()[0].points[2].pin, "g1/Y");
  EXPECT_EQ(model.Paths()[0].points[2].arrival_ns, "1.35");
  EXPECT_TRUE(model.Paths()[1].points.empty());
  EXPECT_EQ(model.Paths()[1].waived, "w-timing");
  ASSERT_EQ(model.Violators().size(), 5u);
  EXPECT_EQ(model.Violators()[0].waived_count, 1u);
  EXPECT_EQ(model.Violators()[1].waived_count, 0u);
  ASSERT_EQ(model.WaiversUnmatched().size(), 1u);
  EXPECT_EQ(model.WaiversUnmatched()[0].scene, "func_tt");
  EXPECT_EQ(model.WaiversUnmatched()[0].names, "-");
}

// U5: a pre-capture payload (no capture line, no waived
// fields, no point lines) still loads, with capture off and
// no points: the producer's new fields are optional.
TEST(TimingModel, CaptureOffAndNoPointsWithoutCaptureLine) {
  TimingModel model;
  ASSERT_TRUE(model.LoadPayload(kTimingPayload));
  EXPECT_FALSE(model.CaptureEnabled());
  ASSERT_EQ(model.Paths().size(), 3u);
  EXPECT_TRUE(model.Paths()[0].points.empty());
  EXPECT_EQ(model.Paths()[0].waived, "-");
  EXPECT_TRUE(model.WaiversUnmatched().empty());
}

// U5: malformed point and capture rows fail closed, keeping
// the previous model.
TEST(TimingModel, RejectsMalformedPointRows) {
  const auto replaced = [](const std::string& from,
                           const std::string& to) {
    std::string payload = kTimingCapturePayload;
    const std::size_t at = payload.find(from);
    EXPECT_NE(at, std::string::npos) << "needle missing: " << from;
    if (at != std::string::npos) {
      payload.replace(at, from.size(), to);
    }
    return payload;
  };
  // A point naming an endpoint the payload never pathed.
  const std::string unknown_endpoint =
      replaced("endpoint=y1 index=0", "endpoint=y9 index=0");
  // A point with a skipped index.
  const std::string skipped_index =
      replaced("index=1 pin=g1/A", "index=5 pin=g1/A");
  // A point with a non-numeric arrival.
  const std::string bad_arrival =
      replaced("arrival=0.6", "arrival=abc");
  // A second capture line.
  const std::string duplicate_capture =
      std::string(kTimingCapturePayload) + "capture enabled=1\n";
  // A capture line with a value outside 0|1.
  const std::string bad_capture =
      replaced("capture enabled=1", "capture enabled=2");
  // A point before its path: the first point line moved
  // ahead of the path line it belongs to.
  std::string point_first = kTimingCapturePayload;
  const std::string path_line =
      "path scene=func_tt check=setup endpoint=y1 startpoint=a "
      "slack=-0.1 arrival=1.35 required=1.25 waived=-\n";
  const std::string point_line =
      "point scene=func_tt check=setup endpoint=y1 index=0 pin=a "
      "instance=- cell=- edge=- fanout=1 cap=-1 slew=0.05 incr=0.1 "
      "arrival=0.1\n";
  const std::size_t path_at = point_first.find(path_line);
  ASSERT_NE(path_at, std::string::npos);
  point_first.erase(path_at, path_line.size());
  const std::size_t point_at = point_first.find(point_line);
  ASSERT_NE(point_at, std::string::npos);
  point_first.insert(point_at + point_line.size(), path_line);
  // A path with an empty waived value.
  const std::string empty_waived =
      replaced("required=1.25 waived=-", "required=1.25 waived=");
  // A violator with a non-count waived value.
  const std::string bad_waived =
      replaced("violations=1 waived=1", "violations=1 waived=x");
  TimingModel model;
  ASSERT_TRUE(model.LoadPayload(kTimingCapturePayload));
  for (const std::string& payload :
       {unknown_endpoint, skipped_index, bad_arrival, duplicate_capture,
        bad_capture, point_first, empty_waived, bad_waived}) {
    EXPECT_FALSE(model.LoadPayload(payload)) << "payload: " << payload;
    EXPECT_TRUE(model.CaptureEnabled());
    ASSERT_EQ(model.Paths().size(), 2u);
    ASSERT_EQ(model.Paths()[0].points.size(), 3u);
  }
}

// The A6 elaborated-stage payload for the clocked design, as
// clock_network_summary emits it (measured sink counts: 23
// and 16, design S14).
const char kClockNetworkPayload[] =
    "stage=elaborated clocks=2\n"
    "clock name=clk generated=0 period=5 rise=0 fall=2.5 skew=0.1 "
    "source={clk} sinks=23 latency=- master=- modification=- "
    "tree=leaves\n"
    "node clock=clk depth=0 kind=source name={clk} pin=- count=- "
    "generates=-\n"
    "node clock=clk depth=1 kind=divider name={clk_top/u_div "
    "(clk_div)} pin=- count=1 generates=clk_div\n"
    "node clock=clk depth=1 kind=leaf name={clk_top/u_ctrl "
    "(clk_ctrl)} pin=- count=6 generates=-\n"
    "node clock=clk depth=1 kind=leaf name={clk_top/u_bank "
    "(clk_bank)} pin=- count=8 generates=-\n"
    "node clock=clk depth=1 kind=leaf name={clk_top/u_acc "
    "(clk_acc)} pin=- count=8 generates=-\n"
    "clock name=clk_div generated=1 period=10 rise=0 fall=5 "
    "skew=0.1 source={u_div/q} sinks=16 latency=- master=clk "
    "modification={divide_by(2)} tree=leaves\n"
    "node clock=clk_div depth=0 kind=source name={u_div/q} pin=- "
    "count=- generates=-\n"
    "node clock=clk_div depth=1 kind=leaf name={clk_top/u_cnt "
    "(clk_cnt)} pin=- count=8 generates=-\n"
    "node clock=clk_div depth=1 kind=leaf name={clk_top/u_cap "
    "(clk_cap)} pin=- count=8 generates=-\n"
    "note text={latency comes from post-CTS STA and is not shown "
    "by this view.}\n";

// A mapped-stage payload: per-pin trees, a buffer node, and
// a shared-sinks line.
const char kClockNetworkMappedPayload[] =
    "stage=mapped clocks=2\n"
    "clock name=clk generated=0 period=5 rise=0 fall=2.5 skew=0.1 "
    "source={clk} sinks=3 latency=- master=- modification=- "
    "tree=pins\n"
    "node clock=clk depth=0 kind=source name={clk} pin=- count=- "
    "generates=-\n"
    "node clock=clk depth=1 kind=buffer name={u_buf} pin=A "
    "count=- generates=-\n"
    "node clock=clk depth=2 kind=sink name={u_f1} pin=CK count=- "
    "generates=-\n"
    "node clock=clk depth=2 kind=sink name={u_f2} pin=CK count=- "
    "generates=clk_div\n"
    "clock name=clk_div generated=1 period=10 rise=0 fall=5 "
    "skew=0.1 source={u_f2/Q} sinks=1 latency=- master=clk "
    "modification={divide_by(2)} tree=pins\n"
    "node clock=clk_div depth=0 kind=source name={u_f2/Q} pin=- "
    "count=- generates=-\n"
    "node clock=clk_div depth=1 kind=sink name={u_g1} pin=CK "
    "count=- generates=-\n"
    "shared clock=clk_div other=clk count=1\n"
    "note text={latency comes from post-CTS STA and is not shown "
    "by this view.}\n";

TEST(ClockNetworkModel, ParsesFullPayload) {
  ClockNetworkModel model;
  ASSERT_TRUE(model.LoadPayload(kClockNetworkMappedPayload));
  EXPECT_TRUE(model.Loaded());
  EXPECT_EQ(model.stage(), "mapped");
  ASSERT_EQ(model.clocks().size(), 2u);
  const ClockNetworkClock& clk = model.clocks()[0];
  EXPECT_EQ(clk.name, "clk");
  EXPECT_FALSE(clk.generated);
  EXPECT_EQ(clk.period, "5");
  EXPECT_EQ(clk.skew, "0.1");
  EXPECT_EQ(clk.sources, "{clk}");
  EXPECT_EQ(clk.sinks, "3");
  EXPECT_EQ(clk.tree, "pins");
  ASSERT_EQ(clk.nodes.size(), 4u);
  EXPECT_EQ(clk.nodes[1].kind, "buffer");
  EXPECT_EQ(clk.nodes[1].name, "u_buf");
  EXPECT_EQ(clk.nodes[1].pin, "A");
  EXPECT_EQ(clk.nodes[3].kind, "sink");
  EXPECT_EQ(clk.nodes[3].generates, "clk_div");
  const ClockNetworkClock& div = model.clocks()[1];
  EXPECT_TRUE(div.generated);
  EXPECT_EQ(div.master, "clk");
  EXPECT_EQ(div.modification, "{divide_by(2)}");
  EXPECT_EQ(div.sinks, "1");
  ASSERT_EQ(model.shared().size(), 1u);
  EXPECT_EQ(model.shared()[0].clock, "clk_div");
  EXPECT_EQ(model.shared()[0].other, "clk");
  EXPECT_EQ(model.shared()[0].count, 1u);
  ASSERT_EQ(model.notes().size(), 1u);
  EXPECT_EQ(model.notes()[0],
            "latency comes from post-CTS STA and is not shown by "
            "this view.");
  // The elaborated payload parses too.
  ASSERT_TRUE(model.LoadPayload(kClockNetworkPayload));
  EXPECT_EQ(model.stage(), "elaborated");
  ASSERT_EQ(model.clocks()[0].nodes.size(), 5u);
  EXPECT_EQ(model.clocks()[0].nodes[1].kind, "divider");
}

TEST(ClockNetworkModel, RejectsMalformedPayloads) {
  const char* bad[] = {
      // No header.
      "clock name=clk generated=0 period=5 rise=0 fall=2.5 "
      "skew=none source={clk} sinks=- latency=- master=- "
      "modification=- tree=none\n",
      // Clock count mismatch (truncated payload).
      "stage=elaborated clocks=2\n"
      "clock name=clk generated=0 period=5 rise=0 fall=2.5 "
      "skew=none source={clk} sinks=- latency=- master=- "
      "modification=- tree=none\n",
      // Unknown line kind.
      "stage=constraints clocks=0\n"
      "bogus x=1\n",
      // A clock line missing a key.
      "stage=constraints clocks=1\n"
      "clock name=clk generated=0 period=5 rise=0 fall=2.5 "
      "skew=none source={clk} sinks=- latency=- master=- "
      "modification=-\n",
      // A bad number.
      "stage=constraints clocks=1\n"
      "clock name=clk generated=0 period=abc rise=0 fall=2.5 "
      "skew=none source={clk} sinks=- latency=- master=- "
      "modification=- tree=none\n",
      // A node for a clock the payload never defined.
      "stage=constraints clocks=0\n"
      "node clock=ghost depth=0 kind=source name={x} pin=- "
      "count=- generates=-\n",
      // An unknown stage.
      "stage=placed clocks=0\n",
  };
  for (const char* payload : bad) {
    ClockNetworkModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << "payload: " << payload;
    EXPECT_FALSE(model.Loaded());
  }
  // A malformed load keeps the previous model.
  ClockNetworkModel model;
  ASSERT_TRUE(model.LoadPayload(kClockNetworkPayload));
  EXPECT_FALSE(model.LoadPayload("garbage\n"));
  EXPECT_EQ(model.clocks().size(), 2u);
}

TEST(CtsModel, ParsesRecordedRuns) {
  CtsModel model;
  ASSERT_TRUE(model.LoadPayload(kCtsSummaryPayload));
  EXPECT_TRUE(model.Loaded());
  ASSERT_EQ(model.Nets().size(), 2u);
  const CtsNet& clk = model.Nets()[0];
  EXPECT_EQ(clk.name, "clk");
  EXPECT_EQ(clk.roots, 1u);
  EXPECT_EQ(clk.buffers, 3u);
  EXPECT_EQ(clk.sinks, 23u);
  EXPECT_EQ(clk.clock_sinks, 23u);
  EXPECT_EQ(clk.subnets, 3u);
  EXPECT_EQ(clk.liberty_corner, "tt");
  ASSERT_EQ(clk.slacks.size(), 1u);
  EXPECT_EQ(clk.slacks[0].scene, "func_tt");
  EXPECT_DOUBLE_EQ(clk.slacks[0].worst_slack_ns, 1.25);
  EXPECT_TRUE(clk.sta_note.empty());
  const CtsNet& div_q = model.Nets()[1];
  EXPECT_EQ(div_q.name, "div_q");
  EXPECT_EQ(div_q.sinks, 9u);
  EXPECT_EQ(div_q.clock_sinks, 8u);
  EXPECT_TRUE(div_q.slacks.empty());
  EXPECT_EQ(div_q.sta_note,
            "sta_slack_ns=unavailable (scene func_tt: could not "
            "read SDC file)");
}

TEST(CtsModel, RejectsMalformedPayloads) {
  const char* bad[] = {
      // No header.
      "net name=clk roots=1 buffers=3 sinks=23 clock_sinks=23 "
      "subnets=3 liberty_corner=tt\n",
      // Net count mismatch (truncated payload).
      "cts nets=2\n"
      "net name=clk roots=1 buffers=3 sinks=23 clock_sinks=23 "
      "subnets=3 liberty_corner=tt\n",
      // A net line missing a key (no clock_sinks).
      "cts nets=1\n"
      "net name=clk roots=1 buffers=3 sinks=23 subnets=3 "
      "liberty_corner=tt\n",
      // A bad number.
      "cts nets=1\n"
      "net name=clk roots=x buffers=3 sinks=23 clock_sinks=23 "
      "subnets=3 liberty_corner=tt\n",
      // A slack line before any net line.
      "cts nets=1\n"
      "slack scene=func_tt worst_slack_ns=1.25\n"
      "net name=clk roots=1 buffers=3 sinks=23 clock_sinks=23 "
      "subnets=3 liberty_corner=tt\n",
      // A sta_note after slack lines on the same net.
      "cts nets=1\n"
      "net name=clk roots=1 buffers=3 sinks=23 clock_sinks=23 "
      "subnets=3 liberty_corner=tt\n"
      "slack scene=func_tt worst_slack_ns=1.25\n"
      "sta_note sta_slack_ns=unavailable (x)\n",
      // An unknown line kind.
      "cts nets=1\n"
      "net name=clk roots=1 buffers=3 sinks=23 clock_sinks=23 "
      "subnets=3 liberty_corner=tt\n"
      "bogus x=1\n",
  };
  for (const char* payload : bad) {
    CtsModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << "payload: " << payload;
    EXPECT_FALSE(model.Loaded());
  }
  // A malformed load keeps the previous model.
  CtsModel model;
  ASSERT_TRUE(model.LoadPayload(kCtsSummaryPayload));
  EXPECT_FALSE(model.LoadPayload("garbage\n"));
  EXPECT_EQ(model.Nets().size(), 2u);
}

TEST(RouteModel, ParsesRecordedRun) {
  RouteModel model;
  ASSERT_TRUE(model.LoadPayload(kRouteSummaryPayload));
  EXPECT_TRUE(model.Loaded());
  EXPECT_EQ(model.Routed(), 3u);
  EXPECT_EQ(model.Total(), 3u);
  EXPECT_EQ(model.Guides(), 12u);
  EXPECT_EQ(model.Overflow(), 0);
  EXPECT_EQ(model.Violations(), 0u);
  EXPECT_EQ(model.DetailedIterations(), 2u);
  EXPECT_EQ(model.DetailedBound(), 64u);
  EXPECT_FALSE(model.StoppedAtBound());
  EXPECT_EQ(model.LibertyCorner(), "tt");
  EXPECT_EQ(model.DieArea(), (RouteRect{0, 0, 5000, 5000}));
  EXPECT_EQ(model.CoreArea(), (RouteRect{0, 0, 5000, 5000}));
  ASSERT_EQ(model.Layers().size(), 2u);
  EXPECT_EQ(model.Layers()[0].number, 1);
  EXPECT_EQ(model.Layers()[0].name, "em1");
  EXPECT_EQ(model.Layers()[0].capacity, 100);
  EXPECT_EQ(model.Layers()[0].usage, 40);
  EXPECT_EQ(model.Layers()[0].overflow, 0);
  EXPECT_EQ(model.Layers()[1].number, 2);
  EXPECT_EQ(model.Layers()[1].name, "em2");
  ASSERT_EQ(model.Segments().size(), 2u);
  const RouteSegment& clk = model.Segments()[0];
  EXPECT_EQ(clk.net, "clk");
  EXPECT_EQ(clk.layer, "em1");
  EXPECT_EQ(clk.width, 200);
  ASSERT_EQ(clk.points.size(), 3u);
  EXPECT_EQ(clk.points[0], (std::pair<int, int>{100, 100}));
  EXPECT_EQ(clk.points[1], (std::pair<int, int>{400, 100}));
  EXPECT_EQ(clk.points[2], (std::pair<int, int>{400, 400}));
  EXPECT_EQ(model.WiresForLayer("em1").size(), 1u);
  EXPECT_EQ(model.WiresForLayer("em2").size(), 1u);
  EXPECT_TRUE(model.WiresForLayer("em3").empty());
  ASSERT_EQ(model.Vias().size(), 1u);
  const RouteViaPoint& via = model.Vias()[0];
  EXPECT_EQ(via.net, "clk");
  EXPECT_EQ(via.lower_layer, "em1");
  EXPECT_EQ(via.upper_layer, "em2");
  EXPECT_EQ(via.x, 400);
  EXPECT_EQ(via.y, 100);
  EXPECT_EQ(model.ViasForLayer("em1").size(), 1u);
  EXPECT_EQ(model.ViasForLayer("em2").size(), 1u);
  EXPECT_TRUE(model.ViasForLayer("em3").empty());
  EXPECT_TRUE(model.UnwiredNets().empty());
  ASSERT_EQ(model.Slacks().size(), 1u);
  EXPECT_EQ(model.Slacks()[0].scene, "func_tt");
  EXPECT_DOUBLE_EQ(model.Slacks()[0].worst_slack_ns, 1.25);
  EXPECT_TRUE(model.StaNote().empty());

  // The no-slack form carries the unavailable statement
  // verbatim instead of slack lines.
  RouteModel noted;
  ASSERT_TRUE(noted.LoadPayload(kRouteSummaryNoSlackPayload));
  EXPECT_TRUE(noted.Slacks().empty());
  EXPECT_EQ(noted.StaNote(),
            "sta_slack_ns=unavailable (scene func_tt: could not "
            "read SDC file)");
}

TEST(RouteModel, RejectsMalformedPayloads) {
  const char* bad[] = {
      // No header.
      "layer number=1 name=em1 capacity=100 usage=40 overflow=0\n",
      // A header line missing a key (no core).
      "route routed=3 total=3 guides=12 overflow=0 violations=0 "
      "detailed_iterations=2 detailed_bound=64 stopped_at_bound=false "
      "liberty_corner=tt die=0,0,5000,5000\n",
      // Routed above total (the header gap is the unwired
      // count, so this is a count mismatch).
      "route routed=4 total=3 guides=12 overflow=0 violations=0 "
      "detailed_iterations=2 detailed_bound=64 stopped_at_bound=false "
      "liberty_corner=tt die=0,0,5000,5000 core=0,0,5000,5000\n",
      // A layer line after a wire line.
      "route routed=3 total=3 guides=12 overflow=0 violations=0 "
      "detailed_iterations=2 detailed_bound=64 stopped_at_bound=false "
      "liberty_corner=tt die=0,0,5000,5000 core=0,0,5000,5000\n"
      "wire net=clk layer=em1 width=200 points=100,100,400,100\n"
      "layer number=1 name=em1 capacity=100 usage=40 overflow=0\n",
      // A duplicate layer number.
      "route routed=3 total=3 guides=12 overflow=0 violations=0 "
      "detailed_iterations=2 detailed_bound=64 stopped_at_bound=false "
      "liberty_corner=tt die=0,0,5000,5000 core=0,0,5000,5000\n"
      "layer number=1 name=em1 capacity=100 usage=40 overflow=0\n"
      "layer number=1 name=em2 capacity=100 usage=30 overflow=0\n",
      // A wire line naming an unknown layer.
      "route routed=3 total=3 guides=12 overflow=0 violations=0 "
      "detailed_iterations=2 detailed_bound=64 stopped_at_bound=false "
      "liberty_corner=tt die=0,0,5000,5000 core=0,0,5000,5000\n"
      "layer number=1 name=em1 capacity=100 usage=40 overflow=0\n"
      "wire net=clk layer=em9 width=200 points=100,100,400,100\n",
      // A points list with an odd count.
      "route routed=3 total=3 guides=12 overflow=0 violations=0 "
      "detailed_iterations=2 detailed_bound=64 stopped_at_bound=false "
      "liberty_corner=tt die=0,0,5000,5000 core=0,0,5000,5000\n"
      "layer number=1 name=em1 capacity=100 usage=40 overflow=0\n"
      "wire net=clk layer=em1 width=200 points=100,100,400\n",
      // A bad number.
      "route routed=3 total=3 guides=12 overflow=0 violations=0 "
      "detailed_iterations=2 detailed_bound=64 stopped_at_bound=false "
      "liberty_corner=tt die=0,0,5000,5000 core=0,0,5000,5000\n"
      "layer number=x name=em1 capacity=100 usage=40 overflow=0\n",
      // A sta_note after slack lines on the same run.
      "route routed=3 total=3 guides=12 overflow=0 violations=0 "
      "detailed_iterations=2 detailed_bound=64 stopped_at_bound=false "
      "liberty_corner=tt die=0,0,5000,5000 core=0,0,5000,5000\n"
      "layer number=1 name=em1 capacity=100 usage=40 overflow=0\n"
      "slack scene=func_tt worst_slack_ns=1.25\n"
      "sta_note sta_slack_ns=unavailable (x)\n",
      // An unknown line kind.
      "route routed=3 total=3 guides=12 overflow=0 violations=0 "
      "detailed_iterations=2 detailed_bound=64 stopped_at_bound=false "
      "liberty_corner=tt die=0,0,5000,5000 core=0,0,5000,5000\n"
      "bogus x=1\n",
      // The unwired count does not match the header gap
      // (routed 2 of 3 total, no unwired line).
      "route routed=2 total=3 guides=12 overflow=0 violations=0 "
      "detailed_iterations=2 detailed_bound=64 stopped_at_bound=false "
      "liberty_corner=tt die=0,0,5000,5000 core=0,0,5000,5000\n"
      "layer number=1 name=em1 capacity=100 usage=40 overflow=0\n",
  };
  for (const char* payload : bad) {
    RouteModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << "payload: " << payload;
    EXPECT_FALSE(model.Loaded());
  }
  // A malformed load keeps the previous model.
  RouteModel model;
  ASSERT_TRUE(model.LoadPayload(kRouteSummaryPayload));
  EXPECT_FALSE(model.LoadPayload("garbage\n"));
  EXPECT_EQ(model.Segments().size(), 2u);
}

// U6b: the header's units and site grid, and the unwired
// net's pin centers, parse; a payload without the new keys
// still parses, with unknown units and no site grid.
TEST(RouteModel, ParsesUnitsSiteAndUnwiredPins) {
  RouteModel model;
  ASSERT_TRUE(model.LoadPayload(kRouteSummaryUnitsPayload));
  EXPECT_DOUBLE_EQ(model.DbuPerMicron(), 1000.0);
  ASSERT_TRUE(model.HasSite());
  EXPECT_EQ(model.SiteSize(), (std::array<int, 2>{460, 2720}));
  ASSERT_EQ(model.UnwiredPins().size(), 1u);
  EXPECT_EQ(model.UnwiredPins()[0].net, "n_dangling");
  ASSERT_EQ(model.UnwiredPins()[0].pins.size(), 1u);
  EXPECT_EQ(model.UnwiredPins()[0].pins[0],
            (std::pair<int, int>{3360, 1150}));
  ASSERT_EQ(model.UnwiredNets().size(), 1u);
  EXPECT_EQ(model.UnwiredNets()[0], "n_dangling");

  RouteModel old;
  ASSERT_TRUE(old.LoadPayload(kRouteSummaryPayload));
  EXPECT_DOUBLE_EQ(old.DbuPerMicron(), 0.0);
  EXPECT_FALSE(old.HasSite());
  EXPECT_TRUE(old.UnwiredPins().empty());
}

// U6b: a bad scale or site, an unknown header key, or a bad
// pins list fails the load instead of rendering with a wrong
// one.
TEST(RouteModel, RejectsMalformedUnitsSiteAndPins) {
  const std::string header =
      "route routed=2 total=3 guides=12 overflow=0 violations=0 "
      "detailed_iterations=2 detailed_bound=64 stopped_at_bound=false "
      "liberty_corner=tt die=0,0,5000,5000 core=0,0,5000,5000 ";
  const std::string rest =
      "\n"
      "layer number=1 name=em1 capacity=100 usage=40 overflow=0\n"
      "wire net=clk layer=em1 width=200 points=100,100,400,100\n"
      "unwired net=n_dangling\n";
  const std::string geometry =
      "layer number=1 name=em1 capacity=100 usage=40 overflow=0\n"
      "wire net=clk layer=em1 width=200 points=100,100,400,100\n";
  const std::string bad[] = {
      header + "dbu_per_micron=0" + rest,
      header + "dbu_per_micron=-1000" + rest,
      header + "dbu_per_micron=abc" + rest,
      header + "site=0,2720" + rest,
      header + "site=460,0" + rest,
      header + "site=460" + rest,
      header + "site=460,2720,100" + rest,
      header + "site=abc,2720" + rest,
      header + "bogus=1" + rest,
      // An odd pin count on the unwired line.
      header + "\n" + geometry +
          "unwired net=n_dangling pins=3360\n",
      // An empty pins value.
      header + "\n" + geometry + "unwired net=n_dangling pins=\n",
  };
  for (const std::string& payload : bad) {
    RouteModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << "payload: " << payload;
    EXPECT_FALSE(model.Loaded());
  }
}

TEST(ExtractModel, ParsesRecordedRun) {
  ExtractModel model;
  ASSERT_TRUE(model.LoadPayload(kExtractSummaryPayload));
  EXPECT_TRUE(model.Loaded());
  EXPECT_EQ(model.Nets(), 185u);
  EXPECT_EQ(model.Rsegs(), 4200u);
  EXPECT_EQ(model.CapNodes(), 2600u);
  EXPECT_EQ(model.CcSegs(), 120u);
  EXPECT_EQ(model.SpefPath(), "clk_top.spef");
  EXPECT_EQ(model.ModelPath(), "eos_mock.rules");
  ASSERT_EQ(model.Slacks().size(), 1u);
  EXPECT_EQ(model.Slacks()[0].scene, "func_tt");
  EXPECT_DOUBLE_EQ(model.Slacks()[0].worst_slack_ns, 3.292352835);
  EXPECT_TRUE(model.StaNote().empty());
  EXPECT_TRUE(model.Compares().empty());

  ExtractModel compared;
  ASSERT_TRUE(compared.LoadPayload(kExtractSummaryComparePayload));
  ASSERT_EQ(compared.Compares().size(), 1u);
  const ExtractCompare& compare = compared.Compares()[0];
  EXPECT_EQ(compare.mode, "func");
  EXPECT_EQ(compare.corner, "tt");
  EXPECT_EQ(compare.estimate_scene, "func_tt");
  EXPECT_EQ(compare.extracted_scene, "func_tt_ext");
  EXPECT_DOUBLE_EQ(compare.estimated_worst_slack_ns, 3.292352835);
  EXPECT_DOUBLE_EQ(compare.extracted_worst_slack_ns, 3.105);
  EXPECT_DOUBLE_EQ(compare.estimated_worst_hold_slack_ns,
                   0.1642400105);
  EXPECT_DOUBLE_EQ(compare.extracted_worst_hold_slack_ns, 0.15);

  ExtractModel noted;
  ASSERT_TRUE(noted.LoadPayload(kExtractSummaryNotePayload));
  EXPECT_TRUE(noted.Slacks().empty());
  EXPECT_EQ(noted.StaNote(),
            "sta_slack_ns=unavailable (scene func_tt: could not "
            "read SDC file)");
}

TEST(ExtractModel, RejectsMalformedPayloads) {
  const char* bad[] = {
      // No header.
      "slack scene=func_tt worst_slack_ns=1.25\n",
      // A header line missing a key (no model).
      "extract nets=185 rsegs=4200 cap_nodes=2600 cc_segs=120 "
      "spef=clk_top.spef\n",
      // An unknown key in the header.
      "extract nets=185 rsegs=4200 cap_nodes=2600 cc_segs=120 "
      "spef=clk_top.spef model=eos_mock.rules bogus=1\n",
      // A bad number.
      "extract nets=x rsegs=4200 cap_nodes=2600 cc_segs=120 "
      "spef=clk_top.spef model=eos_mock.rules\n",
      // A duplicate slack scene.
      "extract nets=185 rsegs=4200 cap_nodes=2600 cc_segs=120 "
      "spef=clk_top.spef model=eos_mock.rules\n"
      "slack scene=func_tt worst_slack_ns=1.25\n"
      "slack scene=func_tt worst_slack_ns=1.5\n",
      // A sta_note beside slack lines.
      "extract nets=185 rsegs=4200 cap_nodes=2600 cc_segs=120 "
      "spef=clk_top.spef model=eos_mock.rules\n"
      "slack scene=func_tt worst_slack_ns=1.25\n"
      "sta_note sta_slack_ns=unavailable (x)\n",
      // A duplicate compare (mode, corner) pair.
      "extract nets=185 rsegs=4200 cap_nodes=2600 cc_segs=120 "
      "spef=clk_top.spef model=eos_mock.rules\n"
      "compare mode=func corner=tt estimate_scene=func_tt "
      "extracted_scene=func_tt_ext estimated_worst_slack_ns=1 "
      "extracted_worst_slack_ns=2 estimated_worst_hold_slack_ns=3 "
      "extracted_worst_hold_slack_ns=4\n"
      "compare mode=func corner=tt estimate_scene=func_tt "
      "extracted_scene=func_tt_ext estimated_worst_slack_ns=1 "
      "extracted_worst_slack_ns=2 estimated_worst_hold_slack_ns=3 "
      "extracted_worst_hold_slack_ns=4\n",
      // A slack line after a compare line.
      "extract nets=185 rsegs=4200 cap_nodes=2600 cc_segs=120 "
      "spef=clk_top.spef model=eos_mock.rules\n"
      "compare mode=func corner=tt estimate_scene=func_tt "
      "extracted_scene=func_tt_ext estimated_worst_slack_ns=1 "
      "extracted_worst_slack_ns=2 estimated_worst_hold_slack_ns=3 "
      "extracted_worst_hold_slack_ns=4\n"
      "slack scene=func_tt worst_slack_ns=1.25\n",
      // An unknown line kind.
      "extract nets=185 rsegs=4200 cap_nodes=2600 cc_segs=120 "
      "spef=clk_top.spef model=eos_mock.rules\n"
      "bogus x=1\n",
  };
  for (const char* payload : bad) {
    ExtractModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << "payload: " << payload;
    EXPECT_FALSE(model.Loaded());
  }
  // A malformed load keeps the previous model.
  ExtractModel model;
  ASSERT_TRUE(model.LoadPayload(kExtractSummaryComparePayload));
  EXPECT_FALSE(model.LoadPayload("garbage\n"));
  EXPECT_EQ(model.Compares().size(), 1u);
}

TEST(FinishModel, ParsesRecordedRun) {
  FinishModel model;
  ASSERT_TRUE(model.LoadPayload(kFinishSummaryPayload));
  EXPECT_TRUE(model.Loaded());
  EXPECT_EQ(model.Fillers(), 12u);
  EXPECT_EQ(model.GridShapes(), 0u);
  EXPECT_EQ(model.MetalFills(), 0u);
  EXPECT_FALSE(model.Pdn());

  FinishModel pdn;
  ASSERT_TRUE(pdn.LoadPayload(
      "finish fillers=3 grid_shapes=40 metal_fills=7 pdn=true"));
  EXPECT_TRUE(pdn.Pdn());
  EXPECT_EQ(pdn.GridShapes(), 40u);
  EXPECT_EQ(pdn.MetalFills(), 7u);
}

TEST(FinishModel, RejectsMalformedPayloads) {
  const char* bad[] = {
      // No header lead word.
      "fillers=12 grid_shapes=0 metal_fills=0 pdn=false\n",
      // A missing key.
      "finish fillers=12 grid_shapes=0 metal_fills=0\n",
      // An unknown key.
      "finish fillers=12 grid_shapes=0 metal_fills=0 pdn=false "
      "bogus=1\n",
      // A bad number.
      "finish fillers=x grid_shapes=0 metal_fills=0 pdn=false\n",
      // A pdn value that is not true or false.
      "finish fillers=12 grid_shapes=0 metal_fills=0 pdn=yes\n",
      // A second line: the payload is the header alone.
      "finish fillers=12 grid_shapes=0 metal_fills=0 pdn=false\n"
      "finish fillers=1 grid_shapes=0 metal_fills=0 pdn=false\n",
  };
  for (const char* payload : bad) {
    FinishModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << "payload: " << payload;
    EXPECT_FALSE(model.Loaded());
  }
  // A malformed load keeps the previous model.
  FinishModel model;
  ASSERT_TRUE(model.LoadPayload(kFinishSummaryPayload));
  EXPECT_FALSE(model.LoadPayload("garbage\n"));
  EXPECT_EQ(model.Fillers(), 12u);
}

TEST(EcoModel, ParsesRecordedRun) {
  EcoModel model;
  ASSERT_TRUE(model.LoadPayload(kEcoSummaryPayload));
  EXPECT_TRUE(model.Loaded());
  EXPECT_TRUE(model.Closed());
  EXPECT_EQ(model.Iterations(), 1u);
  EXPECT_EQ(model.CandidatesTried(), 3u);
  EXPECT_EQ(model.CandidatesRejected(), 2u);
  EXPECT_EQ(model.CandidatesSkippedStale(), 1u);
  EXPECT_EQ(model.CandidatesSkippedMemory(), 0u);
  EXPECT_EQ(model.MaxIterations(), 5u);
  ASSERT_EQ(model.Scenes().size(), 2u);
  EXPECT_EQ(model.Scenes()[0].name, "func_tt");
  ASSERT_TRUE(model.Scenes()[0].initial_worst_slack_ns.has_value());
  EXPECT_DOUBLE_EQ(*model.Scenes()[0].initial_worst_slack_ns, -0.1);
  EXPECT_DOUBLE_EQ(*model.Scenes()[0].worst_slack_ns, 0.5);
  EXPECT_DOUBLE_EQ(*model.Scenes()[0].worst_hold_slack_ns, 0.03);
  // An absent metric stays absent: the payload's "none" is
  // not a fabricated zero.
  EXPECT_FALSE(model.Scenes()[1].initial_worst_slack_ns.has_value());
  EXPECT_FALSE(
      model.Scenes()[1].initial_worst_hold_slack_ns.has_value());
  ASSERT_TRUE(model.Scenes()[1].worst_slack_ns.has_value());
  EXPECT_DOUBLE_EQ(*model.Scenes()[1].worst_slack_ns, 1.5);
  ASSERT_EQ(model.Steps().size(), 1u);
  EXPECT_EQ(model.Steps()[0], "size u1 BUF_X1 -> BUF_X2");
  EXPECT_EQ(model.StopReason(),
            "the timing gate was met in every required scene");
  EXPECT_EQ(model.Note(),
            "all closure metrics are a full re-analysis of every "
            "required scene at estimate parasitics fidelity");
}

TEST(EcoModel, RejectsMalformedPayloads) {
  const std::string header =
      "eco closed=1 iterations=1 candidates_tried=3 "
      "candidates_rejected=2 candidates_skipped_stale=1 "
      "candidates_skipped_memory=0 max_iterations=5\n";
  const std::string scene =
      "scene name=func_tt initial_worst_slack_ns=-0.1 "
      "initial_worst_hold_slack_ns=0.02 worst_slack_ns=0.5 "
      "total_negative_slack_ns=0 worst_hold_slack_ns=0.03 "
      "total_negative_hold_slack_ns=0\n";
  const std::string close =
      "stop_reason done\nnote noted\n";
  const char* bad_headers[] = {
      // No header lead word.
      "closed=1 iterations=1 candidates_tried=3 "
      "candidates_rejected=2 candidates_skipped_stale=1 "
      "candidates_skipped_memory=0 max_iterations=5\n",
      // An unknown key in the header.
      "eco closed=1 iterations=1 candidates_tried=3 "
      "candidates_rejected=2 candidates_skipped_stale=1 "
      "candidates_skipped_memory=0 max_iterations=5 bogus=1\n",
      // A closed value that is not 0 or 1.
      "eco closed=yes iterations=1 candidates_tried=3 "
      "candidates_rejected=2 candidates_skipped_stale=1 "
      "candidates_skipped_memory=0 max_iterations=5\n",
      // A bad number in the header.
      "eco closed=1 iterations=x candidates_tried=3 "
      "candidates_rejected=2 candidates_skipped_stale=1 "
      "candidates_skipped_memory=0 max_iterations=5\n",
  };
  for (const char* payload : bad_headers) {
    EcoModel model;
    EXPECT_FALSE(model.LoadPayload(std::string(payload) + scene + close))
        << "payload: " << payload;
    EXPECT_FALSE(model.Loaded());
  }
  const std::string bad_bodies[] = {
      // An unknown key on a scene line.
      header +
          "scene name=func_tt initial_worst_slack_ns=-0.1 "
          "initial_worst_hold_slack_ns=0.02 worst_slack_ns=0.5 "
          "total_negative_slack_ns=0 worst_hold_slack_ns=0.03 "
          "total_negative_hold_slack_ns=0 bogus=1\n" +
          close,
      // A duplicate scene name.
      header + scene + scene + close,
      // A bad number on a scene line.
      header +
          "scene name=func_tt initial_worst_slack_ns=-0.1 "
          "initial_worst_hold_slack_ns=0.02 worst_slack_ns=x "
          "total_negative_slack_ns=0 worst_hold_slack_ns=0.03 "
          "total_negative_hold_slack_ns=0\n" +
          close,
      // A scene line after a step line.
      header + "step size u1 BUF_X1 -> BUF_X2\n" + scene + close,
      // An unknown line kind.
      header + "bogus x=1\n" + close,
      // No stop_reason or note close.
      header + scene,
      // A step line after the stop reason.
      header + scene + "stop_reason done\n" +
          "step size u1 BUF_X1 -> BUF_X2\nnote noted\n",
  };
  for (const std::string& payload : bad_bodies) {
    EcoModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << "payload: " << payload;
    EXPECT_FALSE(model.Loaded());
  }
  // A malformed load keeps the previous model.
  EcoModel model;
  ASSERT_TRUE(model.LoadPayload(kEcoSummaryPayload));
  EXPECT_FALSE(model.LoadPayload("garbage\n"));
  EXPECT_EQ(model.Scenes().size(), 2u);
  EXPECT_TRUE(model.Closed());
}

TEST(GdsModel, ParsesRecordedExport) {
  GdsModel model;
  ASSERT_TRUE(model.LoadPayload(kGdsSummaryPayload));
  EXPECT_TRUE(model.Loaded());
  EXPECT_EQ(model.Path(), "clk_top.gds");
  EXPECT_EQ(model.Size(), 4321u);
  EXPECT_EQ(model.Instances(), 3u);
  EXPECT_EQ(model.Structures(), 2u);
  EXPECT_EQ(model.Library(), "EOSMOCK");
  EXPECT_DOUBLE_EQ(model.DbuPerMicron(), 1000.0);
  ASSERT_EQ(model.StructureInfos().size(), 2u);
  EXPECT_EQ(model.StructureInfos()[0].name, "BUF_X1");
  EXPECT_FALSE(model.StructureInfos()[0].top);
  EXPECT_EQ(model.StructureInfos()[1].name, "top");
  EXPECT_TRUE(model.StructureInfos()[1].top);
  EXPECT_EQ(model.StructureInfos()[1].srefs, 3u);
  ASSERT_EQ(model.LayerInfos().size(), 3u);
  EXPECT_EQ(model.LayerInfos()[0].gds_layer, 1);
  EXPECT_EQ(model.LayerInfos()[0].name, "em1");
  EXPECT_EQ(model.LayerInfos()[0].boundaries, 2u);
  EXPECT_EQ(model.LayerInfos()[2].name, "em2");
  EXPECT_EQ(model.LayerInfos()[2].paths, 1u);
  ASSERT_EQ(model.Boundaries().size(), 5u);
  EXPECT_EQ(model.Boundaries()[0].structure, "top");
  EXPECT_EQ(model.Boundaries()[2].structure, "BUF_X1");
  ASSERT_EQ(model.Paths().size(), 1u);
  EXPECT_TRUE(model.Paths()[0].has_width);
  EXPECT_EQ(model.Paths()[0].width, 50);
  ASSERT_EQ(model.Srefs().size(), 3u);
  EXPECT_FALSE(model.Srefs()[0].has_angle);
  EXPECT_TRUE(model.Srefs()[1].reflect);
  ASSERT_TRUE(model.Srefs()[1].has_angle);
  EXPECT_DOUBLE_EQ(model.Srefs()[1].angle_degrees, 90.0);
  EXPECT_EQ(model.BoundariesForLayer("em1").size(), 4u);
  EXPECT_EQ(model.BoundariesForLayer("via1").size(), 1u);
  EXPECT_TRUE(model.PathsForLayer("em1").empty());
  EXPECT_EQ(model.PathsForLayer("em2").size(), 1u);
  ASSERT_TRUE(model.HasBoundingBox());
  EXPECT_EQ(model.BoundingBox(),
            (std::array<int, 4>{0, 0, 3000, 2100}));
}

TEST(GdsModel, RejectsMalformedPayloads) {
  const char* bad[] = {
      // No header.
      "structure name=top top=1 boundaries=0 paths=0 srefs=0\n",
      // A header missing a key (no library).
      "gds path=clk_top.gds size=4321 instances=3 structures=2 "
      "dbu_per_micron=1000\n",
      // The structure recount disagrees with the header.
      "gds path=clk_top.gds size=4321 instances=0 structures=2 "
      "library=EOSMOCK dbu_per_micron=1000\n"
      "structure name=top top=1 boundaries=0 paths=0 srefs=0\n",
      // The sref recount disagrees with the header instances.
      "gds path=clk_top.gds size=4321 instances=2 structures=2 "
      "library=EOSMOCK dbu_per_micron=1000\n"
      "structure name=BUF_X1 top=0 boundaries=1 paths=0 srefs=0\n"
      "structure name=top top=1 boundaries=0 paths=0 srefs=3\n"
      "sref structure=top target=BUF_X1 x=0 y=0 reflect=0 "
      "angle=none\n"
      "sref structure=top target=BUF_X1 x=1 y=1 reflect=0 "
      "angle=none\n"
      "sref structure=top target=BUF_X1 x=2 y=2 reflect=0 "
      "angle=none\n",
      // A duplicate structure name.
      "gds path=clk_top.gds size=4321 instances=0 structures=2 "
      "library=EOSMOCK dbu_per_micron=1000\n"
      "structure name=top top=1 boundaries=0 paths=0 srefs=0\n"
      "structure name=top top=0 boundaries=0 paths=0 srefs=0\n",
      // Layer pairs out of ascending order.
      "gds path=clk_top.gds size=4321 instances=0 structures=1 "
      "library=EOSMOCK dbu_per_micron=1000\n"
      "structure name=top top=1 boundaries=0 paths=0 srefs=0\n"
      "layer gds=3 name=em2 datatype=0 boundaries=0 paths=0\n"
      "layer gds=1 name=em1 datatype=0 boundaries=0 paths=0\n",
      // A boundary naming an undeclared structure.
      "gds path=clk_top.gds size=4321 instances=0 structures=1 "
      "library=EOSMOCK dbu_per_micron=1000\n"
      "structure name=top top=1 boundaries=1 paths=0 srefs=0\n"
      "layer gds=1 name=em1 datatype=0 boundaries=1 paths=0\n"
      "boundary structure=ghost layer=em1 gds_layer=1 datatype=0 "
      "points=0,0,10,0,10,10\n",
      // A boundary naming an undeclared layer pair.
      "gds path=clk_top.gds size=4321 instances=0 structures=1 "
      "library=EOSMOCK dbu_per_micron=1000\n"
      "structure name=top top=1 boundaries=1 paths=0 srefs=0\n"
      "layer gds=1 name=em1 datatype=0 boundaries=1 paths=0\n"
      "boundary structure=top layer=em9 gds_layer=9 datatype=0 "
      "points=0,0,10,0,10,10\n",
      // A boundary whose layer name disagrees with the census.
      "gds path=clk_top.gds size=4321 instances=0 structures=1 "
      "library=EOSMOCK dbu_per_micron=1000\n"
      "structure name=top top=1 boundaries=1 paths=0 srefs=0\n"
      "layer gds=1 name=em1 datatype=0 boundaries=1 paths=0\n"
      "boundary structure=top layer=em2 gds_layer=1 datatype=0 "
      "points=0,0,10,0,10,10\n",
      // A boundary with too few points.
      "gds path=clk_top.gds size=4321 instances=0 structures=1 "
      "library=EOSMOCK dbu_per_micron=1000\n"
      "structure name=top top=1 boundaries=1 paths=0 srefs=0\n"
      "layer gds=1 name=em1 datatype=0 boundaries=1 paths=0\n"
      "boundary structure=top layer=em1 gds_layer=1 datatype=0 "
      "points=0,0,10,0\n",
      // An unknown line kind.
      "gds path=clk_top.gds size=4321 instances=0 structures=1 "
      "library=EOSMOCK dbu_per_micron=1000\n"
      "structure name=top top=1 boundaries=0 paths=0 srefs=0\n"
      "bogus x=1\n",
  };
  for (const char* payload : bad) {
    GdsModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << "payload: " << payload;
    EXPECT_FALSE(model.Loaded());
  }
  // A malformed load keeps the previous model.
  GdsModel model;
  ASSERT_TRUE(model.LoadPayload(kGdsSummaryPayload));
  EXPECT_FALSE(model.LoadPayload("garbage\n"));
  EXPECT_EQ(model.Boundaries().size(), 5u);
}

// Writes one SDC text to a fresh temp file and removes it on
// destruction: the session tests below read it through the
// real registry.
struct ClockTempSdc {
  std::string path;
  explicit ClockTempSdc(const std::string& text) {
    path = (std::filesystem::temp_directory_path() /
            "eos_gui_clock_test.sdc")
               .string();
    std::ofstream out(path);
    out << text;
  }
  ~ClockTempSdc() {
    std::error_code ec;
    std::filesystem::remove(path, ec);
  }
};

// The clocked demo's SDC statements as text (the demo file's
// substance), for the real-registry session tests.
const char kClockedSdcText[] =
    "create_clock -name clk -period 5 -waveform {0 2.5} "
    "[get_ports clk]\n"
    "create_generated_clock -name clk_div -source [get_ports clk] "
    "-divide_by 2 [get_pins u_div/q]\n"
    "set_clock_uncertainty -setup 0.1 [all_clocks]\n";

TEST(TimingModel, ReloadReplacesPreviousTiming) {
  TimingModel model;
  ASSERT_TRUE(model.LoadPayload(kTimingPayload));
  ASSERT_EQ(model.Scenes().size(), 1u);
  ASSERT_TRUE(model.LoadPayload(
      "source=verilog scenes=1 revision=4\n"
      "scene=func_tt mode=func corner=tt parasitics=estimate "
      "worst_slack_ns=0.1 total_negative_slack_ns=0 "
      "worst_hold_slack_ns=0.5 total_negative_hold_slack_ns=0 "
      "max_transition_ns=0 max_transition_violations=0 "
      "max_capacitance_pf=0 max_capacitance_violations=0 max_fanout=0 "
      "max_fanout_violations=0\n"
      "scene=func_tt class=max_delay violator=- slack=0.1 cost=0 "
      "weight=1 violations=0\n"
      "scene=func_tt class=min_delay violator=- slack=0.5 cost=0 "
      "weight=1 violations=0\n"
      "scene=func_tt class=max_transition violator=- limit=none "
      "weight=1 violations=0\n"
      "scene=func_tt class=max_capacitance violator=- limit=none "
      "weight=1 violations=0\n"
      "scene=func_tt class=max_fanout violator=- limit=none weight=1 "
      "violations=0\n"
      "coverage scene=func_tt checks=0 tested=0 untested=0\n"
      "qor scene=func_tt setup_groups=0 hold_groups=0 union_tns=0 "
      "union_endpoints=0 every_group_tns=0 every_group_endpoints=0 "
      "hold_union_tns=0 hold_union_endpoints=0 hold_every_group_tns=0 "
      "hold_every_group_endpoints=0 cells=0 area=0 compile_cpu_s=n/a\n"));
  EXPECT_EQ(model.Scenes()[0].worst_slack_ns, "0.1");
  EXPECT_TRUE(model.Paths().empty());
  model.Clear();
  EXPECT_FALSE(model.Loaded());
  EXPECT_TRUE(model.Scenes().empty());
}

TEST(FloorplanModel, ParsesFullPayload) {
  FloorplanModel model;
  ASSERT_TRUE(model.LoadPayload(kFloorplanPayload));
  EXPECT_TRUE(model.Loaded());
  EXPECT_EQ(model.DieArea(), (FloorplanRect{0, 0, 5000, 5000}));
  EXPECT_EQ(model.CoreArea(), (FloorplanRect{0, 0, 5000, 5000}));
  EXPECT_EQ(model.TrackGridCount(), 10u);
  EXPECT_EQ(model.IoPlaced(), 6u);
  EXPECT_EQ(model.IoTotal(), 6u);
  ASSERT_EQ(model.Rows().size(), 1u);
  EXPECT_EQ(model.Rows()[0], (FloorplanRect{0, 0, 5000, 3200}));
  ASSERT_EQ(model.Pins().size(), 6u);
  EXPECT_EQ(model.Pins()[0].name, "a");
  EXPECT_EQ(model.Pins()[0].direction, "in");
  EXPECT_TRUE(model.Pins()[0].placed);
  EXPECT_EQ(model.Pins()[0].rect, (FloorplanRect{-50, 950, 50, 1050}));
  EXPECT_EQ(model.Pins()[4].name, "y1");
  EXPECT_EQ(model.Pins()[4].direction, "out");
  EXPECT_TRUE(model.Pins()[4].placed);
  EXPECT_EQ(model.Pins()[4].rect, (FloorplanRect{4950, 1950, 5050, 2050}));
}

TEST(FloorplanModel, RejectsMalformedPayloads) {
  const char* bad[] = {
      // No header.
      "row rect=0,0,5000,3200\n",
      // Wrong tag.
      "timing die=0,0,5000,5000 core=0,0,5000,5000 rows=1 track_grids=10 "
      "io_placed=6 io_total=6\n",
      // Unknown header key.
      "floorplan die=0,0,5000,5000 core=0,0,5000,5000 rows=1 track_grids=10 "
      "io_placed=6 io_total=6 extra=1\n",
      // Missing header key.
      "floorplan die=0,0,5000,5000 core=0,0,5000,5000 rows=1 track_grids=10 "
      "io_placed=6\n",
      // Row count mismatch.
      "floorplan die=0,0,5000,5000 core=0,0,5000,5000 rows=2 track_grids=10 "
      "io_placed=6 io_total=6\n"
      "row rect=0,0,5000,3200\n"
      "pin name=a dir=in placed=1 rect=-50,950,50,1050\n"
      "pin name=b dir=in placed=1 rect=-50,1950,50,2050\n"
      "pin name=c dir=in placed=1 rect=-50,2950,50,3050\n"
      "pin name=d dir=in placed=1 rect=-50,3950,50,4050\n"
      "pin name=y1 dir=out placed=1 rect=4950,1950,5050,2050\n"
      "pin name=y2 dir=out placed=1 rect=4950,2950,5050,3050\n",
      // IO total mismatch.
      "floorplan die=0,0,5000,5000 core=0,0,5000,5000 rows=1 track_grids=10 "
      "io_placed=6 io_total=5\n"
      "row rect=0,0,5000,3200\n"
      "pin name=a dir=in placed=1 rect=-50,950,50,1050\n"
      "pin name=b dir=in placed=1 rect=-50,1950,50,2050\n"
      "pin name=c dir=in placed=1 rect=-50,2950,50,3050\n"
      "pin name=d dir=in placed=1 rect=-50,3950,50,4050\n"
      "pin name=y1 dir=out placed=1 rect=4950,1950,5050,2050\n"
      "pin name=y2 dir=out placed=1 rect=4950,2950,5050,3050\n",
      // IO placed mismatch.
      "floorplan die=0,0,5000,5000 core=0,0,5000,5000 rows=1 track_grids=10 "
      "io_placed=5 io_total=6\n"
      "row rect=0,0,5000,3200\n"
      "pin name=a dir=in placed=1 rect=-50,950,50,1050\n"
      "pin name=b dir=in placed=1 rect=-50,1950,50,2050\n"
      "pin name=c dir=in placed=1 rect=-50,2950,50,3050\n"
      "pin name=d dir=in placed=1 rect=-50,3950,50,4050\n"
      "pin name=y1 dir=out placed=1 rect=4950,1950,5050,2050\n"
      "pin name=y2 dir=out placed=1 rect=4950,2950,5050,3050\n",
      // Unknown direction.
      "floorplan die=0,0,5000,5000 core=0,0,5000,5000 rows=1 track_grids=10 "
      "io_placed=6 io_total=6\n"
      "row rect=0,0,5000,3200\n"
      "pin name=a dir=sideways placed=1 rect=-50,950,50,1050\n",
      // Duplicate pin name.
      "floorplan die=0,0,5000,5000 core=0,0,5000,5000 rows=1 track_grids=10 "
      "io_placed=2 io_total=2\n"
      "row rect=0,0,5000,3200\n"
      "pin name=a dir=in placed=1 rect=-50,950,50,1050\n"
      "pin name=a dir=in placed=1 rect=-50,1950,50,2050\n",
      // Empty die rectangle.
      "floorplan die=0,0,0,0 core=0,0,5000,5000 rows=1 track_grids=10 "
      "io_placed=6 io_total=6\n",
      // Empty row rectangle.
      "floorplan die=0,0,5000,5000 core=0,0,5000,5000 rows=1 track_grids=10 "
      "io_placed=6 io_total=6\n"
      "row rect=0,0,5000,0\n",
      // Non-integer count.
      "floorplan die=0,0,5000,5000 core=0,0,5000,5000 rows=one "
      "track_grids=10 io_placed=6 io_total=6\n",
      // Short rectangle.
      "floorplan die=0,0,5000 core=0,0,5000,5000 rows=1 track_grids=10 "
      "io_placed=6 io_total=6\n",
      // Unknown line tag.
      "floorplan die=0,0,5000,5000 core=0,0,5000,5000 rows=1 track_grids=10 "
      "io_placed=6 io_total=6\n"
      "net name=n1\n",
      // Empty line in the middle.
      "floorplan die=0,0,5000,5000 core=0,0,5000,5000 rows=1 track_grids=10 "
      "io_placed=6 io_total=6\n"
      "\n"
      "row rect=0,0,5000,3200\n",
  };
  for (const char* payload : bad) {
    FloorplanModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << payload;
    EXPECT_FALSE(model.Loaded());
  }
}

TEST(FloorplanModel, ReloadReplacesPreviousFloorplan) {
  FloorplanModel model;
  ASSERT_TRUE(model.LoadPayload(kFloorplanPayload));
  ASSERT_EQ(model.Rows().size(), 1u);
  ASSERT_TRUE(model.LoadPayload(
      "floorplan die=0,0,10000,10000 core=0,0,10000,10000 rows=3 "
      "track_grids=2 io_placed=2 io_total=2\n"
      "row rect=0,0,10000,2720\n"
      "row rect=0,2720,10000,5440\n"
      "row rect=0,5440,10000,8160\n"
      "pin name=in1 dir=in placed=1 rect=-50,4950,50,5050\n"
      "pin name=out1 dir=out placed=1 rect=9950,4950,10050,5050\n"));
  EXPECT_EQ(model.DieArea(), (FloorplanRect{0, 0, 10000, 10000}));
  EXPECT_EQ(model.Rows().size(), 3u);
  EXPECT_EQ(model.Pins().size(), 2u);
  EXPECT_EQ(model.Pins()[1].name, "out1");
  // A malformed reload leaves the previous floorplan untouched.
  EXPECT_FALSE(model.LoadPayload("garbage\n"));
  EXPECT_TRUE(model.Loaded());
  EXPECT_EQ(model.Rows().size(), 3u);
  model.Clear();
  EXPECT_FALSE(model.Loaded());
  EXPECT_TRUE(model.Rows().empty());
  EXPECT_TRUE(model.Pins().empty());
}

TEST(PlacementModel, ParsesFullPayload) {
  PlacementModel model;
  ASSERT_TRUE(model.LoadPayload(kPlacementPayload));
  EXPECT_TRUE(model.Loaded());
  EXPECT_EQ(model.DieArea(), (PlacementRect{0, 0, 5000, 5000}));
  EXPECT_EQ(model.CoreArea(), (PlacementRect{0, 0, 5000, 3200}));
  EXPECT_EQ(model.Placed(), 4u);
  EXPECT_EQ(model.Total(), 4u);
  EXPECT_EQ(model.Hpwl(), 12345);
  EXPECT_EQ(model.Overlaps(), 0u);
  ASSERT_EQ(model.Instances().size(), 4u);
  EXPECT_EQ(model.Instances()[0].name, "u1");
  EXPECT_EQ(model.Instances()[0].master, "AND2");
  EXPECT_EQ(model.Instances()[0].rect, (PlacementRect{200, 200, 660, 2920}));
  EXPECT_EQ(model.Instances()[3].name, "u4");
  EXPECT_EQ(model.Instances()[3].master, "BUF");
  EXPECT_EQ(model.Instances()[3].rect,
            (PlacementRect{2300, 200, 2760, 2920}));
  ASSERT_EQ(model.Slacks().size(), 1u);
  EXPECT_EQ(model.Slacks()[0].scene, "func_tt");
  EXPECT_DOUBLE_EQ(model.Slacks()[0].worst_slack_ns, 0.05);
}

TEST(PlacementModel, ParsesPayloadWithoutSlack) {
  PlacementModel model;
  ASSERT_TRUE(model.LoadPayload(
      "placement die=0,0,5000,5000 core=0,0,5000,3200 placed=2 total=2 "
      "hpwl=100 overlaps=0\n"
      "inst name=u1 master=BUFX2 x=1000 y=1000 w=460 h=2720\n"
      "inst name=u2 master=BUFX2 x=2000 y=1000 w=460 h=2720\n"));
  EXPECT_TRUE(model.Loaded());
  EXPECT_EQ(model.Instances().size(), 2u);
  EXPECT_TRUE(model.Slacks().empty());
}

TEST(PlacementModel, RejectsMalformedPayloads) {
  const char* bad[] = {
      // No header.
      "inst name=u1 master=AND2 x=200 y=200 w=460 h=2720\n",
      // Wrong tag.
      "floorplan die=0,0,5000,5000 core=0,0,5000,3200 placed=4 total=4 "
      "hpwl=12345 overlaps=0\n",
      // Unknown header key.
      "placement die=0,0,5000,5000 core=0,0,5000,3200 placed=4 total=4 "
      "hpwl=12345 overlaps=0 extra=1\n",
      // Missing header key.
      "placement die=0,0,5000,5000 core=0,0,5000,3200 placed=4 total=4 "
      "hpwl=12345\n",
      // Placed exceeds total.
      "placement die=0,0,5000,5000 core=0,0,5000,3200 placed=5 total=4 "
      "hpwl=12345 overlaps=0\n",
      // Instance count mismatch.
      "placement die=0,0,5000,5000 core=0,0,5000,3200 placed=4 total=4 "
      "hpwl=12345 overlaps=0\n"
      "inst name=u1 master=AND2 x=200 y=200 w=460 h=2720\n",
      // Duplicate instance name.
      "placement die=0,0,5000,5000 core=0,0,5000,3200 placed=2 total=2 "
      "hpwl=100 overlaps=0\n"
      "inst name=u1 master=AND2 x=200 y=200 w=460 h=2720\n"
      "inst name=u1 master=BUF x=900 y=200 w=460 h=2720\n",
      // Empty die rectangle.
      "placement die=0,0,0,0 core=0,0,5000,3200 placed=4 total=4 "
      "hpwl=12345 overlaps=0\n",
      // Empty instance rectangle.
      "placement die=0,0,5000,5000 core=0,0,5000,3200 placed=1 total=1 "
      "hpwl=100 overlaps=0\n"
      "inst name=u1 master=AND2 x=200 y=200 w=0 h=2720\n",
      // Non-integer HPWL.
      "placement die=0,0,5000,5000 core=0,0,5000,3200 placed=4 total=4 "
      "hpwl=many overlaps=0\n",
      // Short rectangle.
      "placement die=0,0,5000 core=0,0,5000,3200 placed=4 total=4 "
      "hpwl=12345 overlaps=0\n",
      // Unknown line tag.
      "placement die=0,0,5000,5000 core=0,0,5000,3200 placed=4 total=4 "
      "hpwl=12345 overlaps=0\n"
      "net name=n1\n",
      // Duplicate slack scene.
      "placement die=0,0,5000,5000 core=0,0,5000,3200 placed=1 total=1 "
      "hpwl=100 overlaps=0\n"
      "inst name=u1 master=AND2 x=200 y=200 w=460 h=2720\n"
      "slack scene=func_tt worst_slack_ns=0.05\n"
      "slack scene=func_tt worst_slack_ns=0.06\n",
      // Non-numeric slack.
      "placement die=0,0,5000,5000 core=0,0,5000,3200 placed=1 total=1 "
      "hpwl=100 overlaps=0\n"
      "inst name=u1 master=AND2 x=200 y=200 w=460 h=2720\n"
      "slack scene=func_tt worst_slack_ns=fast\n",
      // Empty line in the middle.
      "placement die=0,0,5000,5000 core=0,0,5000,3200 placed=4 total=4 "
      "hpwl=12345 overlaps=0\n"
      "\n"
      "inst name=u1 master=AND2 x=200 y=200 w=460 h=2720\n",
  };
  for (const char* payload : bad) {
    PlacementModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << payload;
    EXPECT_FALSE(model.Loaded());
  }
}
TEST(SignoffModel, ParsesFullPayload) {
  SignoffModel model;
  ASSERT_TRUE(model.LoadPayload(kSignoffPayload));
  EXPECT_TRUE(model.Loaded());
  EXPECT_TRUE(model.DrcPass());
  EXPECT_FALSE(model.LvsPass());
  EXPECT_TRUE(model.AntennaPass());
  EXPECT_FALSE(model.Stale());
  EXPECT_EQ(model.DrcCategories(), 145u);
  EXPECT_EQ(model.DrcViolations(), 0u);
  EXPECT_EQ(model.AntennaNetViolations(), 0u);
  EXPECT_EQ(model.AntennaPinViolations(), 0u);
  EXPECT_EQ(model.PvReport(), "docs/gcd-pv-results.md");
  EXPECT_EQ(model.LvsReport(), "docs/gcd-lvs-magic.md");
  EXPECT_EQ(model.Fingerprint(), "0123456789abcdef");
  // No drc_source key: an older payload reads as "report".
  EXPECT_EQ(model.DrcSource(), "report");
  EXPECT_TRUE(model.DrcViolationList().empty());
  // No lvs_source key either: "report", no in-tree data.
  EXPECT_EQ(model.LvsSource(), "report");
  EXPECT_TRUE(model.LvsMismatchList().empty());
  ASSERT_EQ(model.DrcFamilies().size(), 3u);
  EXPECT_EQ(model.DrcFamilies()[0].family, "m1");
  EXPECT_EQ(model.DrcFamilies()[0].categories, 8u);
  EXPECT_EQ(model.DrcFamilies()[0].violations, 0u);
  ASSERT_EQ(model.LvsPaths().size(), 2u);
  EXPECT_EQ(model.LvsPaths()[0].path, "klayout");
  EXPECT_EQ(model.LvsPaths()[0].classes_compared, 68u);
  EXPECT_EQ(model.LvsPaths()[0].classes_equivalent, 67u);
  EXPECT_FALSE(model.LvsPaths()[0].has_fingers);
  EXPECT_FALSE(model.LvsPaths()[0].pass);
  EXPECT_EQ(model.LvsPaths()[1].path, "magic");
  EXPECT_TRUE(model.LvsPaths()[1].has_fingers);
  EXPECT_EQ(model.LvsPaths()[1].fingers_extracted, 3676u);
  EXPECT_EQ(model.LvsPaths()[1].fingers_reference, 3676u);
  ASSERT_EQ(model.LvsIssues().size(), 4u);
  EXPECT_EQ(model.LvsIssues()[0].issue, "D1");
  EXPECT_EQ(model.LvsIssues()[0].cell, "none");
  EXPECT_EQ(model.LvsIssues()[0].kind, "extraction_artifact");
  EXPECT_EQ(model.LvsIssues()[0].path, "klayout");
  EXPECT_EQ(model.LvsIssues()[1].issue, "D2");
  EXPECT_EQ(model.LvsIssues()[1].cell, "sky130_fd_sc_hd__a21oi_2");
  EXPECT_EQ(model.LvsIssues()[1].kind, "unresolved");
  EXPECT_TRUE(model.HasResidual());
  EXPECT_EQ(model.Residual().cell, "sky130_fd_sc_hd__a21oi_2");
  EXPECT_EQ(model.Residual().transistors, 4u);
  EXPECT_EQ(model.Residual().instances, 2u);
  EXPECT_EQ(model.Residual().cause, "proven");
}

TEST(SignoffModel, RejectsMalformedPayloads) {
  const std::string header =
      "signoff drc=pass lvs=fail antenna=pass stale=0 drc_categories=145 "
      "drc_violations=0 antenna_net_violations=0 antenna_pin_violations=0 "
      "pv_report=docs/gcd-pv-results.md lvs_report=docs/gcd-lvs-magic.md "
      "fingerprint=0123456789abcdef\n";
  const std::string body =
      "drc family=m1 categories=8 violations=0\n"
      "lvs path=klayout classes_compared=68 classes_equivalent=67 "
      "verdict=fail\n"
      "lvs path=magic classes_compared=68 classes_equivalent=67 "
      "fingers_extracted=3676 fingers_reference=3676 verdict=fail\n"
      "lvs issue=D1 cell=none kind=extraction_artifact path=klayout\n"
      "lvs issue=D2 cell=sky130_fd_sc_hd__a21oi_2 kind=unresolved "
      "path=klayout\n"
      "lvs_residual cell=sky130_fd_sc_hd__a21oi_2 transistors=4 "
      "instances=2 cause=proven path=magic\n";
  const std::string bad[] = {
      // No header.
      "drc family=m1 categories=8 violations=0\n",
      // Wrong tag.
      "floorplan drc=pass lvs=fail antenna=pass stale=0 "
      "drc_categories=145 drc_violations=0 antenna_net_violations=0 "
      "antenna_pin_violations=0 pv_report=docs/gcd-pv-results.md "
      "lvs_report=docs/gcd-lvs-magic.md fingerprint=0123456789abcdef\n",
      // Unknown header key.
      header.substr(0, header.size() - 1) + " extra=1\n" + body,
      // Missing header key (no fingerprint).
      "signoff drc=pass lvs=fail antenna=pass stale=0 drc_categories=145 "
      "drc_violations=0 antenna_net_violations=0 antenna_pin_violations=0 "
      "pv_report=docs/gcd-pv-results.md lvs_report=docs/gcd-lvs-magic.md\n" +
          body,
      // DRC verdict says pass but a family has a violation.
      header +
          "drc family=m1 categories=8 violations=1\n"
          "lvs path=klayout classes_compared=68 classes_equivalent=67 "
          "verdict=fail\n"
          "lvs path=magic classes_compared=68 classes_equivalent=67 "
          "fingers_extracted=3676 fingers_reference=3676 verdict=fail\n",
      // LVS verdict says pass but both paths fail.
      "signoff drc=pass lvs=pass antenna=pass stale=0 drc_categories=145 "
      "drc_violations=0 antenna_net_violations=0 antenna_pin_violations=0 "
      "pv_report=docs/gcd-pv-results.md lvs_report=docs/gcd-lvs-magic.md "
      "fingerprint=0123456789abcdef\n" +
          body,
      // Family category sum over the header total.
      header +
          "drc family=m1 categories=200 violations=0\n"
          "lvs path=klayout classes_compared=68 classes_equivalent=67 "
          "verdict=fail\n"
          "lvs path=magic classes_compared=68 classes_equivalent=67 "
          "fingers_extracted=3676 fingers_reference=3676 verdict=fail\n",
      // Path rows in the wrong order (magic first).
      header +
          "lvs path=magic classes_compared=68 classes_equivalent=67 "
          "fingers_extracted=3676 fingers_reference=3676 verdict=fail\n"
          "lvs path=klayout classes_compared=68 classes_equivalent=67 "
          "verdict=fail\n",
      // Duplicate path row.
      header +
          "lvs path=klayout classes_compared=68 classes_equivalent=67 "
          "verdict=fail\n"
          "lvs path=klayout classes_compared=68 classes_equivalent=67 "
          "verdict=fail\n",
      // Magic path row without finger totals (the magic row
      // always carries both).
      header +
          "lvs path=klayout classes_compared=68 classes_equivalent=67 "
          "verdict=fail\n"
          "lvs path=magic classes_compared=68 classes_equivalent=67 "
          "verdict=fail\n",
      // Duplicate issue (issue, path) pair.
      header + body +
          "lvs issue=D1 cell=none kind=extraction_artifact path=klayout\n",
      // Unknown line tag.
      header + body + "net name=n1\n",
      // Empty line in the middle.
      header + "\n" + body,
      // Non-integer count.
      "signoff drc=pass lvs=fail antenna=pass stale=0 "
      "drc_categories=one drc_violations=0 antenna_net_violations=0 "
      "antenna_pin_violations=0 pv_report=docs/gcd-pv-results.md "
      "lvs_report=docs/gcd-lvs-magic.md fingerprint=0123456789abcdef\n" +
          body,
      // Short fingerprint.
      "signoff drc=pass lvs=fail antenna=pass stale=0 drc_categories=145 "
      "drc_violations=0 antenna_net_violations=0 antenna_pin_violations=0 "
      "pv_report=docs/gcd-pv-results.md lvs_report=docs/gcd-lvs-magic.md "
      "fingerprint=abc\n" +
          body,
      // Residual on the wrong path.
      header +
          "lvs path=klayout classes_compared=68 classes_equivalent=67 "
          "verdict=fail\n"
          "lvs path=magic classes_compared=68 classes_equivalent=67 "
          "fingers_extracted=3676 fingers_reference=3676 verdict=fail\n"
          "lvs_residual cell=sky130_fd_sc_hd__a21oi_2 transistors=4 "
          "instances=2 cause=proven path=klayout\n",
  };
  for (const std::string& payload : bad) {
    SignoffModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << payload;
    EXPECT_FALSE(model.Loaded());
  }
}

// F13 DRC engine: an in-tree payload parses its located
// violations.
TEST(SignoffModel, ParsesIntreePayload) {
  SignoffModel model;
  ASSERT_TRUE(model.LoadPayload(kSignoffIntreePayload));
  EXPECT_TRUE(model.Loaded());
  EXPECT_EQ(model.DrcSource(), "intree");
  EXPECT_FALSE(model.DrcPass());
  EXPECT_EQ(model.DrcCategories(), 2u);
  EXPECT_EQ(model.DrcViolations(), 1u);
  ASSERT_EQ(model.DrcFamilies().size(), 2u);
  EXPECT_EQ(model.DrcFamilies()[0].family, "metal1.width");
  EXPECT_EQ(model.DrcFamilies()[0].categories, 1u);
  EXPECT_EQ(model.DrcFamilies()[0].violations, 1u);
  EXPECT_EQ(model.DrcFamilies()[1].family, "metal1.spacing");
  EXPECT_EQ(model.DrcFamilies()[1].violations, 0u);
  ASSERT_EQ(model.DrcViolationList().size(), 1u);
  EXPECT_EQ(model.DrcViolationList()[0].check, "metal1.width");
  EXPECT_EQ(model.DrcViolationList()[0].layer, "metal1");
  EXPECT_EQ(model.DrcViolationList()[0].net, "n_mid");
  EXPECT_EQ(model.DrcViolationList()[0].detail, "width=30");
  EXPECT_EQ(model.DrcViolationList()[0].x1, 2985);
  EXPECT_EQ(model.DrcViolationList()[0].y1, 6900);
  EXPECT_EQ(model.DrcViolationList()[0].x2, 3015);
  EXPECT_EQ(model.DrcViolationList()[0].y2, 7100);
  // LVS still comes from the external report.
  EXPECT_FALSE(model.LvsPass());
  EXPECT_EQ(model.LvsSource(), "report");
  ASSERT_EQ(model.LvsPaths().size(), 2u);
}

// F13 LVS engine: an in-tree LVS payload parses its counts
// and located mismatches.
TEST(SignoffModel, ParsesIntreeLvsPayload) {
  SignoffModel model;
  ASSERT_TRUE(model.LoadPayload(kSignoffLvsIntreePayload));
  EXPECT_TRUE(model.Loaded());
  EXPECT_EQ(model.LvsSource(), "intree");
  EXPECT_FALSE(model.LvsPass());
  EXPECT_EQ(model.LvsNetsCompared(), 185u);
  EXPECT_EQ(model.LvsPinsCompared(), 612u);
  EXPECT_EQ(model.LvsMismatches(), 2u);
  EXPECT_EQ(model.LvsKindCount("open"), 1u);
  EXPECT_EQ(model.LvsKindCount("short"), 1u);
  EXPECT_EQ(model.LvsKindCount("floating"), 0u);
  // The report LVS rows are gone in the in-tree shape.
  EXPECT_TRUE(model.LvsPaths().empty());
  EXPECT_TRUE(model.LvsIssues().empty());
  EXPECT_FALSE(model.HasResidual());
  ASSERT_EQ(model.LvsMismatchList().size(), 2u);
  EXPECT_EQ(model.LvsMismatchList()[0].kind, "open");
  EXPECT_EQ(model.LvsMismatchList()[0].net, "n_mid");
  EXPECT_EQ(model.LvsMismatchList()[0].pin, "u_cnt/_800_:CK");
  EXPECT_EQ(model.LvsMismatchList()[0].x1, 100);
  EXPECT_EQ(model.LvsMismatchList()[0].y1, 200);
  EXPECT_EQ(model.LvsMismatchList()[0].x2, 300);
  EXPECT_EQ(model.LvsMismatchList()[0].y2, 400);
  EXPECT_EQ(model.LvsMismatchList()[1].kind, "short");
  EXPECT_EQ(model.LvsMismatchList()[1].net, "n_a");
  EXPECT_EQ(model.LvsMismatchList()[1].other_net, "n_b");
  EXPECT_EQ(model.LvsMismatchList()[1].layer, "em2");
  EXPECT_EQ(model.LvsMismatchList()[1].x1, 500);
  EXPECT_EQ(model.LvsMismatchList()[1].y2, 700);
  // DRC still comes from the external report.
  EXPECT_EQ(model.DrcSource(), "report");
  EXPECT_TRUE(model.DrcPass());
}

// Both engines in-tree: the producer's real post-lvs_run shape
// (16 header keys) parses and yields both the DRC rows and the
// LVS rows. Regression for the 15-key header cap, which rejected
// this payload and left the model unloaded.
TEST(SignoffModel, ParsesBothIntreePayload) {
  SignoffModel model;
  ASSERT_TRUE(model.LoadPayload(kSignoffBothIntreePayload));
  EXPECT_TRUE(model.Loaded());
  EXPECT_FALSE(model.DrcPass());
  EXPECT_FALSE(model.LvsPass());
  EXPECT_TRUE(model.AntennaPass());
  // DRC rows from the in-tree engine.
  EXPECT_EQ(model.DrcSource(), "intree");
  EXPECT_EQ(model.DrcCategories(), 2u);
  EXPECT_EQ(model.DrcViolations(), 1u);
  ASSERT_EQ(model.DrcFamilies().size(), 2u);
  EXPECT_EQ(model.DrcFamilies()[0].family, "metal1.width");
  EXPECT_EQ(model.DrcFamilies()[0].violations, 1u);
  EXPECT_EQ(model.DrcFamilies()[1].family, "metal1.spacing");
  EXPECT_EQ(model.DrcFamilies()[1].violations, 0u);
  ASSERT_EQ(model.DrcViolationList().size(), 1u);
  EXPECT_EQ(model.DrcViolationList()[0].check, "metal1.width");
  EXPECT_EQ(model.DrcViolationList()[0].x1, 2985);
  EXPECT_EQ(model.DrcViolationList()[0].y1, 6900);
  EXPECT_EQ(model.DrcViolationList()[0].x2, 3015);
  EXPECT_EQ(model.DrcViolationList()[0].y2, 7100);
  // LVS rows from the in-tree engine.
  EXPECT_EQ(model.LvsSource(), "intree");
  EXPECT_EQ(model.LvsNetsCompared(), 185u);
  EXPECT_EQ(model.LvsPinsCompared(), 612u);
  EXPECT_EQ(model.LvsMismatches(), 2u);
  EXPECT_EQ(model.LvsKindCount("open"), 1u);
  EXPECT_EQ(model.LvsKindCount("short"), 1u);
  EXPECT_EQ(model.LvsKindCount("floating"), 0u);
  ASSERT_EQ(model.LvsMismatchList().size(), 2u);
  EXPECT_EQ(model.LvsMismatchList()[0].kind, "open");
  EXPECT_EQ(model.LvsMismatchList()[0].x1, 100);
  EXPECT_EQ(model.LvsMismatchList()[0].y1, 200);
  EXPECT_EQ(model.LvsMismatchList()[0].x2, 300);
  EXPECT_EQ(model.LvsMismatchList()[0].y2, 400);
  EXPECT_EQ(model.LvsMismatchList()[1].kind, "short");
  EXPECT_EQ(model.LvsMismatchList()[1].x1, 500);
  EXPECT_EQ(model.LvsMismatchList()[1].y1, 600);
  EXPECT_EQ(model.LvsMismatchList()[1].x2, 500);
  EXPECT_EQ(model.LvsMismatchList()[1].y2, 700);
}

// F13 LVS engine: malformed in-tree LVS payloads are
// rejected and leave the model unchanged.
TEST(SignoffModel, RejectsMalformedIntreeLvsPayloads) {
  const auto replaced = [](std::string text, const std::string& from,
                           const std::string& to) {
    const std::size_t at = text.find(from);
    EXPECT_NE(at, std::string::npos) << "missing " << from;
    text.replace(at, from.size(), to);
    return text;
  };
  const std::string good = kSignoffLvsIntreePayload;
  const std::string bad[] = {
      // The verdict says pass but the total is two.
      replaced(good, "lvs=fail", "lvs=pass"),
      // The kind counts do not sum to the total.
      replaced(good, "lvs_check kind=open mismatches=1",
               "lvs_check kind=open mismatches=2"),
      // A mismatch line is missing for the short count.
      replaced(good,
               "lvs_mismatch kind=short net=n_a other_net=n_b "
               "layer=em2 bbox=500,600,500,700\n",
               ""),
      // A kind line is missing.
      replaced(good, "lvs_check kind=floating mismatches=0\n", ""),
      // A duplicate kind line.
      good + "lvs_check kind=open mismatches=1\n",
      // A duplicate mismatch line.
      good +
          "lvs_mismatch kind=open net=n_mid pin=u_cnt/_800_:CK "
          "bbox=100,200,300,400\n",
      // Check and mismatch lines with a report source.
      replaced(good, "lvs_source=intree lvs_nets_compared=185 "
                     "lvs_pins_compared=612 lvs_mismatches=2",
               "lvs_source=report"),
      // Report path rows with an in-tree source.
      good +
          "lvs path=klayout classes_compared=68 "
          "classes_equivalent=67 verdict=fail\n",
      // An unknown mismatch kind.
      replaced(good, "lvs_mismatch kind=open", "lvs_mismatch kind=via"),
      // An open without its pin.
      replaced(good, " pin=u_cnt/_800_:CK", ""),
      // In-tree counts with no lvs_source key at all.
      replaced(good, "lvs_source=intree ", ""),
  };
  for (const std::string& payload : bad) {
    SignoffModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << payload;
    EXPECT_FALSE(model.Loaded());
  }
  // A malformed reload leaves the previous signoff untouched.
  SignoffModel model;
  ASSERT_TRUE(model.LoadPayload(kSignoffPayload));
  EXPECT_FALSE(model.LoadPayload(bad[0]));
  EXPECT_TRUE(model.Loaded());
  EXPECT_EQ(model.LvsSource(), "report");
}

// F13 DRC engine: malformed in-tree payloads are rejected
// and leave the model unchanged.
TEST(SignoffModel, RejectsMalformedIntreePayloads) {
  const std::string header =
      "signoff drc=fail lvs=fail antenna=pass stale=0 "
      "drc_source=intree drc_categories=2 drc_violations=1 "
      "antenna_net_violations=0 antenna_pin_violations=0 "
      "pv_report=docs/gcd-pv-results.md lvs_report=docs/gcd-lvs-magic.md "
      "fingerprint=0123456789abcdef\n";
  const std::string families =
      "drc family=metal1.width categories=1 violations=1\n"
      "drc family=metal1.spacing categories=1 violations=0\n";
  const std::string violation =
      "drc_violation check=metal1.width layer=metal1 net=n_mid "
      "detail=width=30 bbox=2985,6900,3015,7100\n";
  const std::string lvs =
      "lvs path=klayout classes_compared=68 classes_equivalent=67 "
      "verdict=fail\n"
      "lvs path=magic classes_compared=68 classes_equivalent=67 "
      "fingers_extracted=3676 fingers_reference=3676 verdict=fail\n"
      "lvs issue=D1 cell=none kind=extraction_artifact path=klayout\n"
      "lvs issue=D2 cell=sky130_fd_sc_hd__a21oi_2 kind=unresolved "
      "path=klayout\n"
      "lvs issue=D1 cell=none kind=closed path=magic\n"
      "lvs issue=D2 cell=sky130_fd_sc_hd__a21oi_2 kind=resolved_artifact "
      "path=magic\n"
      "lvs_residual cell=sky130_fd_sc_hd__a21oi_2 transistors=4 "
      "instances=2 cause=proven path=magic\n";
  const auto replaced = [](std::string text, const std::string& from,
                           const std::string& to) {
    const std::size_t at = text.find(from);
    EXPECT_NE(at, std::string::npos) << "missing " << from;
    text.replace(at, from.size(), to);
    return text;
  };
  const std::string good = header + families + violation + lvs;
  const std::string bad[] = {
      // A violation line with a report source.
      replaced(good, "drc_source=intree", "drc_source=report"),
      // An unknown DRC source.
      replaced(good, "drc_source=intree", "drc_source=live"),
      // A violation naming an unknown check.
      replaced(good, "check=metal1.width", "check=metal1.bogus"),
      // A violation count mismatch: the family claims one
      // violation but no line carries it.
      header + families + lvs,
      // A violation count mismatch: two lines for one claimed
      // violation.
      header + families + violation +
          "drc_violation check=metal1.width layer=metal1 net=n_mid "
          "detail=width=40 bbox=100,100,200,200\n" +
          lvs,
      // A duplicate violation line.
      header + families + violation + violation + lvs,
      // A bbox with three values.
      replaced(good, "bbox=2985,6900,3015,7100", "bbox=2985,6900,3015"),
      // An inverted bbox.
      replaced(good, "bbox=2985,6900,3015,7100",
               "bbox=3015,6900,2985,7100"),
      // A non-numeric bbox.
      replaced(good, "bbox=2985,6900,3015,7100",
               "bbox=2985,6900,3015,abc"),
  };
  for (const std::string& payload : bad) {
    SignoffModel model;
    EXPECT_FALSE(model.LoadPayload(payload)) << payload;
    EXPECT_FALSE(model.Loaded());
  }
}

TEST(PlacementModel, ReloadReplacesPreviousPlacement) {
  PlacementModel model;
  ASSERT_TRUE(model.LoadPayload(kPlacementPayload));
  ASSERT_EQ(model.Instances().size(), 4u);
  ASSERT_TRUE(model.LoadPayload(
      "placement die=0,0,10000,10000 core=0,0,9660,8160 placed=2 total=2 "
      "hpwl=100 overlaps=0\n"
      "inst name=u1 master=BUFX2 x=1000 y=1000 w=460 h=2720\n"
      "inst name=u2 master=BUFX2 x=2000 y=1000 w=460 h=2720\n"));
  EXPECT_EQ(model.DieArea(), (PlacementRect{0, 0, 10000, 10000}));
  EXPECT_EQ(model.Instances().size(), 2u);
  EXPECT_EQ(model.Instances()[1].name, "u2");
  EXPECT_TRUE(model.Slacks().empty());
  // A malformed reload leaves the previous placement untouched.
  EXPECT_FALSE(model.LoadPayload("garbage\n"));
  EXPECT_TRUE(model.Loaded());
  EXPECT_EQ(model.Instances().size(), 2u);
  model.Clear();
  EXPECT_FALSE(model.Loaded());
  EXPECT_TRUE(model.Instances().empty());
  EXPECT_TRUE(model.Slacks().empty());
}
TEST(SignoffModel, ReloadReplacesPreviousVerdicts) {
  SignoffModel model;
  ASSERT_TRUE(model.LoadPayload(kSignoffPayload));
  ASSERT_TRUE(model.LvsIssues().size() == 4u);
  ASSERT_TRUE(model.LoadPayload(
      "signoff drc=fail lvs=fail antenna=fail stale=1 drc_categories=10 "
      "drc_violations=3 antenna_net_violations=2 antenna_pin_violations=1 "
      "pv_report=pv.md lvs_report=lvs.md fingerprint=fedcba9876543210\n"
      "drc family=m1 categories=10 violations=3\n"
      "lvs path=klayout classes_compared=5 classes_equivalent=4 "
      "verdict=fail\n"
      "lvs path=magic classes_compared=5 classes_equivalent=4 "
      "fingers_extracted=100 fingers_reference=100 verdict=fail\n"));
  EXPECT_FALSE(model.DrcPass());
  EXPECT_TRUE(model.Stale());
  EXPECT_EQ(model.DrcViolations(), 3u);
  ASSERT_EQ(model.LvsPaths().size(), 2u);
  EXPECT_TRUE(model.LvsPaths()[1].has_fingers);
  EXPECT_EQ(model.LvsPaths()[1].fingers_extracted, 100u);
  EXPECT_TRUE(model.LvsIssues().empty());
  EXPECT_FALSE(model.HasResidual());
  // A malformed reload leaves the previous verdicts untouched.
  EXPECT_FALSE(model.LoadPayload("garbage\n"));
  EXPECT_TRUE(model.Loaded());
  EXPECT_EQ(model.DrcViolations(), 3u);
  model.Clear();
  EXPECT_FALSE(model.Loaded());
  EXPECT_TRUE(model.DrcFamilies().empty());
  EXPECT_TRUE(model.DrcViolationList().empty());
  EXPECT_EQ(model.DrcSource(), "report");
  EXPECT_TRUE(model.LvsPaths().empty());
  EXPECT_TRUE(model.LvsIssues().empty());
  EXPECT_FALSE(model.HasResidual());
}

void RegisterIssuesCommand(CommandRegistry& registry,
                           const std::string& payload, bool ok,
                           int* calls = nullptr) {
  auto status = registry.Register(
      "synth_issues", "synth_issues",
      [payload, ok, calls](CommandContext&,
                           const std::vector<std::string>&) {
        if (calls != nullptr) ++(*calls);
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "no elaborated design");
        }
        return CommandResult::Ok(payload);
      });
  EXPECT_TRUE(status.ok());
}

TEST(SchematicOutline, GatesDrawWhiteOutlineWithoutFill) {
  OutlineSchematicView fixture;
  ASSERT_FALSE(fixture.view.Schematic().Empty());
  SchematicDiagram diagram(fixture.view);
  diagram.Refresh();
  const QGraphicsScene* scene = diagram.Scene();
  ASSERT_NE(scene, nullptr);
  const std::vector<QGraphicsPathItem*> paths =
      OutlineSceneItems<QGraphicsPathItem>(scene);
  // Three AND gates plus six terminal arrowheads.
  ASSERT_EQ(paths.size(), 9u);
  std::size_t gates = 0;
  std::size_t arrows = 0;
  for (const QGraphicsPathItem* path : paths) {
    EXPECT_EQ(path->brush().style(), Qt::NoBrush);
    EXPECT_EQ(path->pen().color(), Qt::white);
    const QRectF bounds = path->path().boundingRect();
    if (std::abs(bounds.height() - 64) < 0.01) ++gates;
    if (OutlineRectNear(bounds,
                        QRectF(bounds.left(), bounds.top(), 16, 16))) {
      ++arrows;
    }
  }
  EXPECT_EQ(gates, 3u);
  EXPECT_EQ(arrows, 6u);
}

TEST(SchematicOutline, GenericGateDrawsWhiteOutlineRect) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterHierarchyCommand(
      registry,
      "top=adder\nnode path=adder module=adder ports=a,b,y\n", true);
  RegisterSchematicCommand(registry, nullptr);
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshHierarchy();
  view.RefreshSchematic();
  ASSERT_FALSE(view.Schematic().Empty());
  SchematicDiagram diagram(view);
  diagram.Refresh();
  const QGraphicsScene* scene = diagram.Scene();
  ASSERT_NE(scene, nullptr);
  // The $add gate draws as a rectangle, not a path; the other
  // rect is the transparent hover rect over the gate.
  const std::vector<QGraphicsRectItem*> rects =
      OutlineSceneItems<QGraphicsRectItem>(scene);
  ASSERT_EQ(rects.size(), 2u);
  std::size_t outlined = 0;
  std::size_t hover = 0;
  for (const QGraphicsRectItem* rect : rects) {
    EXPECT_EQ(rect->brush().style(), Qt::NoBrush);
    if (rect->pen().style() == Qt::NoPen) {
      ++hover;
    } else {
      EXPECT_EQ(rect->pen().color(), Qt::white);
      ++outlined;
    }
  }
  EXPECT_EQ(outlined, 1u);
  EXPECT_EQ(hover, 1u);
  // Three terminal arrowheads, all outline-only.
  const std::vector<QGraphicsPathItem*> paths =
      OutlineSceneItems<QGraphicsPathItem>(scene);
  ASSERT_EQ(paths.size(), 3u);
  for (const QGraphicsPathItem* path : paths) {
    EXPECT_EQ(path->brush().style(), Qt::NoBrush);
    EXPECT_EQ(path->pen().color(), Qt::white);
  }
}

TEST(SchematicOutline, TerminalArrowsPointInSignalDirection) {
  OutlineSchematicView fixture;
  ASSERT_FALSE(fixture.view.Schematic().Empty());
  SchematicDiagram diagram(fixture.view);
  diagram.Refresh();
  const QGraphicsScene* scene = diagram.Scene();
  ASSERT_NE(scene, nullptr);
  const std::vector<QGraphicsPathItem*> paths =
      OutlineSceneItems<QGraphicsPathItem>(scene);
  std::size_t inputs = 0;
  std::size_t outputs = 0;
  for (const QGraphicsPathItem* path : paths) {
    const QRectF bounds = path->path().boundingRect();
    if (std::abs(bounds.height() - 64) < 0.01) continue;
    ASSERT_EQ(path->path().elementCount(), 4); // moveTo, two lineTo, plus the closing line from closeSubpath
    const QPointF center(bounds.center().x(), bounds.center().y());
    const QPointF right(bounds.right(), center.y());
    if (bounds.left() < 100) {
      // Input arrowhead: the path starts at the tip, which
      // meets the wire at the anchor.
      EXPECT_EQ(path->path().elementAt(0).x, right.x());
      EXPECT_EQ(path->path().elementAt(0).y, right.y());
      ++inputs;
    } else {
      // Output arrowhead: the path ends at the tip, which
      // points outward away from the design.
      EXPECT_EQ(path->path().elementAt(2).x, right.x());
      EXPECT_EQ(path->path().elementAt(2).y, right.y());
      ++outputs;
    }
  }
  EXPECT_EQ(inputs, 4u);
  EXPECT_EQ(outputs, 2u);
}

// A hierarchy with a long instance name at depth 1 and a child at
// depth 2, mirroring the hier demo shape (hier_top/u_data/u_alu)
// with a longer name, so the Instance column must be wider than
// the default section size to show the name without elision.
const char kHierarchyLongNamePayload[] =
    "top=hier_top\n"
    "node path=hier_top module=hier_top ports=clk,rst_n,start,data,done,result\n"
    "node path=hier_top/u_hier_datapath module=hier_datapath ports=clk,rst_n,data,result\n"
    "node path=hier_top/u_hier_datapath/u_hier_alu module=hier_alu ports=a,b,z\n";

TEST(HierarchyBrowser, InstanceColumnFitsLongNames) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kHierarchyLongNamePayload, true);
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshHierarchy();
  ASSERT_FALSE(view.Hierarchy().Empty());
  HierarchyBrowser browser(view);
  browser.Refresh();
  browser.show();
  QApplication::processEvents();
  QTreeWidget* tree = browser.findChild<QTreeWidget*>();
  ASSERT_NE(tree, nullptr);
  // The fix: the Instance column sizes to its contents, so a long
  // instance name is never elided to "u_...".
  EXPECT_EQ(tree->header()->sectionResizeMode(0),
            QHeaderView::ResizeToContents);
  // Qt sizes a ResizeToContents section from the visible rows, so
  // expand the hierarchy (the state in which the elision showed)
  // before measuring the fit.
  tree->expandAll();
  QApplication::processEvents();
  // The longest instance name plus its tree indent fits.
  const int needed =
      tree->fontMetrics().horizontalAdvance("u_hier_datapath") +
      tree->indentation();
  EXPECT_GE(tree->columnWidth(0), needed);
}

TEST(SchematicOutline, LabelsAreWhite) {
  OutlineSchematicView fixture;
  ASSERT_FALSE(fixture.view.Schematic().Empty());
  SchematicDiagram diagram(fixture.view);
  diagram.Refresh();
  const QGraphicsScene* scene = diagram.Scene();
  ASSERT_NE(scene, nullptr);
  const std::vector<QGraphicsSimpleTextItem*> texts =
      OutlineSceneItems<QGraphicsSimpleTextItem>(scene);
  // Gate labels, terminal labels, and net labels.
  ASSERT_GE(texts.size(), 12u);
  for (const QGraphicsSimpleTextItem* text : texts) {
    EXPECT_EQ(text->brush().color(), Qt::white) << text->text().toStdString();
  }
}

TEST(SchematicOutline, EmptyPlaceholderIsWhite) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  SchematicDiagram diagram(view);
  diagram.Refresh();
  const std::vector<QGraphicsSimpleTextItem*> texts =
      OutlineSceneItems<QGraphicsSimpleTextItem>(diagram.Scene());
  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(texts[0]->text().toStdString(), "No design loaded.");
  EXPECT_EQ(texts[0]->brush().color(), Qt::white);
}

TEST(SchematicOutline, ClickSelectsGateWithBlueOutline) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kOutlineTwoGateHierarchy, true);
  RegisterTwoGateSchematic(registry);
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshHierarchy();
  view.RefreshSchematic();
  ASSERT_FALSE(view.Schematic().Empty());
  SchematicDiagram diagram(view);
  diagram.show();
  QApplication::processEvents();
  diagram.Refresh();
  QApplication::processEvents();
  const QGraphicsScene* scene = diagram.Scene();
  ASSERT_NE(scene, nullptr);
  auto* graphics_view = diagram.findChild<QGraphicsView*>();
  ASSERT_NE(graphics_view, nullptr);
  const std::vector<QGraphicsPathItem*> before =
      OutlineSceneItems<QGraphicsPathItem>(scene);
  const QGraphicsPathItem* target = nullptr;
  for (const QGraphicsPathItem* path : before) {
    if (std::abs(path->path().boundingRect().height() - 64) < 0.01) {
      target = path;
      break;
    }
  }
  ASSERT_NE(target, nullptr);
  const QPointF center = target->path().boundingRect().center();
  const QPoint viewport_point = graphics_view->mapFromScene(center);
  QMouseEvent press(QEvent::MouseButtonPress, QPointF(viewport_point),
                    Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(graphics_view->viewport(), &press);
  // The click rebuilds the scene, so re-collect the items.
  const std::vector<QGraphicsPathItem*> after =
      OutlineSceneItems<QGraphicsPathItem>(scene);
  std::size_t blue = 0;
  std::size_t gray = 0;
  for (const QGraphicsPathItem* path : after) {
    if (std::abs(path->path().boundingRect().height() - 64) > 0.01) {
      continue;
    }
    EXPECT_EQ(path->brush().style(), Qt::NoBrush);
    if (path->pen().color() == Qt::blue) {
      ++blue;
      EXPECT_EQ(path->pen().widthF(), 2);
    } else if (path->pen().color() == Qt::gray) {
      ++gray;
    }
  }
  EXPECT_EQ(blue, 1u);
  EXPECT_EQ(gray, 1u);
}

TEST(SchematicOutline, ClickHighlightsOnlyConeWiresAndPins) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kOutlineAluHierarchy, true);
  RegisterAluSchematic(registry);
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshHierarchy();
  view.RefreshSchematic();
  ASSERT_FALSE(view.Schematic().Empty());
  SchematicDiagram diagram(view);
  diagram.show();
  QApplication::processEvents();
  diagram.Refresh();
  QApplication::processEvents();
  diagram.HighlightGate("add");
  const QGraphicsScene* scene = diagram.Scene();
  ASSERT_NE(scene, nullptr);
  // The gate outline holding a type label: generic gates draw
  // as outlined rects, shaped gates as paths, both 64 high.
  auto gate_rect_for_label = [&](const std::string& label) {
    QPointF at;
    bool found = false;
    for (const QGraphicsSimpleTextItem* text :
         OutlineSceneItems<QGraphicsSimpleTextItem>(scene)) {
      if (text->text().toStdString() == label) {
        at = text->pos();
        found = true;
        break;
      }
    }
    EXPECT_TRUE(found) << "label: " << label;
    if (!found) return QRectF();
    for (const QGraphicsRectItem* rect :
         OutlineSceneItems<QGraphicsRectItem>(scene)) {
      if (rect->pen().style() == Qt::NoPen) continue;
      if (std::abs(rect->rect().height() - 64) > 0.01) continue;
      if (rect->rect().contains(at)) return rect->rect();
    }
    for (const QGraphicsPathItem* path :
         OutlineSceneItems<QGraphicsPathItem>(scene)) {
      const QRectF bounds = path->path().boundingRect();
      if (std::abs(bounds.height() - 64) > 0.01) continue;
      if (bounds.contains(at)) return bounds;
    }
    EXPECT_TRUE(false) << "no gate outline holds label: " << label;
    return QRectF();
  };
  const QRectF add_rect = gate_rect_for_label("ADD");
  const QRectF and_rect = gate_rect_for_label("AND");
  const QRectF sub_rect = gate_rect_for_label("SUB");
  const QRectF xor_rect = gate_rect_for_label("XOR");
  const QRectF mux_rect = gate_rect_for_label("PMUX");
  ASSERT_FALSE(add_rect.isNull());
  ASSERT_FALSE(and_rect.isNull());
  ASSERT_FALSE(sub_rect.isNull());
  ASSERT_FALSE(xor_rect.isNull());
  ASSERT_FALSE(mux_rect.isNull());
  const std::vector<QGraphicsLineItem*> lines =
      OutlineSceneItems<QGraphicsLineItem>(scene);
  std::size_t blue = 0;
  std::size_t grey = 0;
  for (const QGraphicsLineItem* line : lines) {
    if (line->pen().color() == Qt::blue) {
      ++blue;
    } else if (line->pen().color() == Qt::lightGray) {
      ++grey;
    }
  }
  EXPECT_GT(blue, 0u);
  EXPECT_GT(grey, 0u);
  auto touches = [](const QGraphicsLineItem* line, const QRectF& rect) {
    return rect.contains(line->line().p1()) ||
           rect.contains(line->line().p2());
  };
  // No blue wire touches a sibling gate: the shared input nets
  // light only their ADD branch, and only the ADD branch into
  // the PMUX lights.
  for (const QGraphicsLineItem* line : lines) {
    if (line->pen().color() != Qt::blue) continue;
    for (const QRectF& sibling : {and_rect, sub_rect, xor_rect}) {
      EXPECT_FALSE(touches(line, sibling))
          << "blue line touches a sibling gate";
    }
  }
  // A blue wire reaches ADD and the PMUX.
  bool blue_reaches_add = false;
  bool blue_reaches_mux = false;
  for (const QGraphicsLineItem* line : lines) {
    if (line->pen().color() != Qt::blue) continue;
    if (touches(line, add_rect)) blue_reaches_add = true;
    if (touches(line, mux_rect)) blue_reaches_mux = true;
  }
  EXPECT_TRUE(blue_reaches_add);
  EXPECT_TRUE(blue_reaches_mux);
  // Terminal pins follow the same cone: x and y feed ADD, z is
  // driven by the PMUX, op only selects the PMUX from outside
  // the cone. Input arrowheads are 16 high at the top of
  // their row; the output arrowhead is the only one past the
  // gate columns.
  const double row_pitch = kSchematicGateHeight + kSchematicGateGap;
  auto terminal_color = [&](double top, bool output_side) {
    for (const QGraphicsPathItem* path :
         OutlineSceneItems<QGraphicsPathItem>(scene)) {
      const QRectF bounds = path->path().boundingRect();
      if (std::abs(bounds.height() - 16) > 0.01) continue;
      if (output_side) {
        if (bounds.left() < 300) continue;
      } else {
        // Input arrowheads sit at the left edge; the output
        // arrowhead shares the first row's top, so the left
        // edge is what tells them apart.
        if (bounds.left() > 100) continue;
        if (std::abs(bounds.top() - top) > 0.01) continue;
      }
      return path->pen().color();
    }
    return QColor();
  };
  EXPECT_EQ(terminal_color(kSchematicGateTop, false), Qt::gray);
  EXPECT_EQ(terminal_color(kSchematicGateTop + row_pitch, false),
            Qt::blue);
  EXPECT_EQ(terminal_color(kSchematicGateTop + 2 * row_pitch, false),
            Qt::blue);
  EXPECT_EQ(terminal_color(0, true), Qt::blue);
}

// A SessionView whose floorplan holds the bridged optloop
// payload: one row, six IO pins.
struct OutlineFloorplanView {
  CommandRegistry registry;
  CommandContext context;
  SessionView view;
  OutlineFloorplanView() : view(registry, context) {
    OutlineTestApp();
    RegisterFloorplanCommand(registry, kFloorplanPayload, true);
    view.RefreshFloorplan();
  }
};

// Builds the palette model for a session view: the same
// rebuild PhysicalView runs on refresh. The model outlives
// the canvas, which reads it by reference.
LayoutLayerModel LayoutLayersFor(SessionView& view) {
  LayoutLayerModel layers;
  layers.Rebuild(view.Route(), view.Gds(), view.Floorplan(),
                 view.Placement(), view.Signoff());
  return layers;
}

TEST(LayoutView, DrawsDieCoreRowsAndPins) {
  OutlineFloorplanView fixture;
  ASSERT_TRUE(fixture.view.Floorplan().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(fixture.view);
  LayoutView canvas(fixture.view, layers);
  canvas.show();
  QApplication::processEvents();
  canvas.Refresh();
  QApplication::processEvents();
  const QGraphicsScene* scene = canvas.Scene();
  ASSERT_NE(scene, nullptr);
  const std::vector<QGraphicsRectItem*> rects =
      OutlineSceneItems<QGraphicsRectItem>(scene);
  // Die, core, one row, six pin outlines, six pin hover rects.
  EXPECT_EQ(rects.size(), 15u);
  std::size_t die = 0;
  std::size_t core = 0;
  std::size_t rows = 0;
  std::size_t pins = 0;
  std::size_t hover = 0;
  for (const QGraphicsRectItem* rect : rects) {
    EXPECT_EQ(rect->brush().style(), Qt::NoBrush);
    if (rect->pen().style() == Qt::NoPen) {
      ++hover;
      continue;
    }
    // Rows are grey by design; die, core, and pins are white.
    // The rows row carries the palette color (128,128,128):
    // QColor(Qt::gray) is (160,160,164) on this Qt6 build,
    // so the test asserts the model's exact color, not the
    // Qt enum.
    if (rect->pen().color() == QColor(128, 128, 128) &&
        OutlineRectNear(rect->rect(), QRectF(0, -3200, 5000, 3200))) {
      ++rows;
      continue;
    }
    EXPECT_EQ(rect->pen().color(), Qt::white);
    if (rect->pen().widthF() == 2 &&
        OutlineRectNear(rect->rect(), QRectF(0, -5000, 5000, 5000))) {
      ++die;
    } else if (rect->pen().widthF() == 1 &&
               OutlineRectNear(rect->rect(),
                               QRectF(0, -5000, 5000, 5000))) {
      ++core;
    } else if (rect->pen().widthF() == 1 &&
               std::abs(rect->rect().width() - 100) < 0.01 &&
               std::abs(rect->rect().height() - 100) < 0.01) {
      ++pins;
    }
  }
  EXPECT_EQ(die, 1u);
  EXPECT_EQ(core, 1u);
  EXPECT_EQ(rows, 1u);
  EXPECT_EQ(pins, 6u);
  EXPECT_EQ(hover, 6u);
  // Every pin is labelled by name, in white text.
  const std::vector<QGraphicsSimpleTextItem*> texts =
      OutlineSceneItems<QGraphicsSimpleTextItem>(scene);
  ASSERT_EQ(texts.size(), 6u);
  for (const QGraphicsSimpleTextItem* text : texts) {
    EXPECT_EQ(text->brush().color(), Qt::white) << text->text().toStdString();
  }
  std::vector<std::string> names;
  for (const QGraphicsSimpleTextItem* text : texts) {
    names.push_back(text->text().toStdString());
  }
  std::sort(names.begin(), names.end());
  EXPECT_EQ(names, (std::vector<std::string>{"a", "b", "c", "d", "y1", "y2"}));
}

TEST(LayoutView, EmptyPlaceholderIsWhite) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.Refresh();
  const std::vector<QGraphicsSimpleTextItem*> texts =
      OutlineSceneItems<QGraphicsSimpleTextItem>(canvas.Scene());
  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(texts[0]->text().toStdString(),
            "(no layout yet: run floorplan, place, route, or finish "
            "to see the layout.)");
  EXPECT_EQ(texts[0]->brush().color(), Qt::white);
}

struct OutlinePlacementView {
  CommandRegistry registry;
  CommandContext context;
  SessionView view;
  OutlinePlacementView() : view(registry, context) {
    OutlineTestApp();
    RegisterPlacementCommand(registry, kPlacementPayload, true);
    view.RefreshPlacement();
  }
};

TEST(LayoutView, DrawsDieCoreAndInstances) {
  OutlinePlacementView fixture;
  ASSERT_TRUE(fixture.view.Placement().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(fixture.view);
  LayoutView canvas(fixture.view, layers);
  canvas.show();
  QApplication::processEvents();
  canvas.Refresh();
  QApplication::processEvents();
  const QGraphicsScene* scene = canvas.Scene();
  ASSERT_NE(scene, nullptr);
  const std::vector<QGraphicsRectItem*> rects =
      OutlineSceneItems<QGraphicsRectItem>(scene);
  // Die, core, four instance outlines. The instances share
  // the palette row's color now: the row is the color
  // authority, so the per-master colors of the retired
  // placement canvas are gone by design.
  EXPECT_EQ(rects.size(), 6u);
  std::size_t die = 0;
  std::size_t core = 0;
  std::size_t instances = 0;
  for (const QGraphicsRectItem* rect : rects) {
    if (rect->pen().widthF() == 2 &&
        OutlineRectNear(rect->rect(), QRectF(0, -5000, 5000, 5000))) {
      EXPECT_EQ(rect->pen().color(), Qt::white);
      EXPECT_EQ(rect->brush().style(), Qt::NoBrush);
      ++die;
    } else if (rect->pen().widthF() == 1 &&
               OutlineRectNear(rect->rect(),
                               QRectF(0, -3200, 5000, 3200))) {
      EXPECT_EQ(rect->pen().color(), Qt::white);
      EXPECT_EQ(rect->brush().style(), Qt::NoBrush);
      ++core;
    } else if (rect->pen().widthF() == 1 &&
               std::abs(rect->rect().width() - 460) < 0.01 &&
               std::abs(rect->rect().height() - 2720) < 0.01) {
      // Instance rectangles carry the instances row's color
      // on the outline and a light fill of the same color.
      EXPECT_EQ(rect->pen().color(), QColor(160, 160, 160));
      EXPECT_EQ(rect->brush().color().alpha(), 64);
      EXPECT_EQ(rect->brush().color().rgb(),
                rect->pen().color().rgb());
      ++instances;
    }
  }
  EXPECT_EQ(die, 1u);
  EXPECT_EQ(core, 1u);
  EXPECT_EQ(instances, 4u);
  // Every instance is labelled by name, in white text.
  const std::vector<QGraphicsSimpleTextItem*> texts =
      OutlineSceneItems<QGraphicsSimpleTextItem>(scene);
  ASSERT_EQ(texts.size(), 4u);
  for (const QGraphicsSimpleTextItem* text : texts) {
    EXPECT_EQ(text->brush().color(), Qt::white) << text->text().toStdString();
  }
  std::vector<std::string> names;
  for (const QGraphicsSimpleTextItem* text : texts) {
    names.push_back(text->text().toStdString());
  }
  std::sort(names.begin(), names.end());
  EXPECT_EQ(names, (std::vector<std::string>{"u1", "u2", "u3", "u4"}));
}

TEST(SchematicOutline, HighlightGatePublishesSelectionForRefresh) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kOutlineAluHierarchy, true);
  RegisterAluSchematic(registry);
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshHierarchy();
  view.RefreshSchematic();
  ASSERT_FALSE(view.Schematic().Empty());
  SchematicDiagram diagram(view);
  diagram.show();
  QApplication::processEvents();
  diagram.Refresh();
  QApplication::processEvents();
  EXPECT_TRUE(view.Selection().Empty());
  diagram.HighlightGate("add");
  // The highlight is published to the shared selection: a
  // kGate selection for the current level naming the gate.
  const Selection& selection = view.Selection().Current();
  ASSERT_EQ(selection.kind, Selection::Kind::kGate);
  EXPECT_EQ(selection.path, view.DiagramLevel());
  EXPECT_EQ(selection.target, "add");
  // A full refresh re-derives the highlight from the shared
  // selection: exactly one gate outline (the adder's, a
  // generic rect 64 high) is blue afterwards.
  diagram.Refresh();
  QApplication::processEvents();
  std::size_t blue = 0;
  for (const QGraphicsRectItem* rect :
       OutlineSceneItems<QGraphicsRectItem>(diagram.Scene())) {
    if (rect->pen().style() == Qt::NoPen) continue;
    if (std::abs(rect->rect().height() - 64) > 0.01) continue;
    if (rect->pen().color() == Qt::blue) ++blue;
  }
  for (const QGraphicsPathItem* path :
       OutlineSceneItems<QGraphicsPathItem>(diagram.Scene())) {
    if (std::abs(path->path().boundingRect().height() - 64) > 0.01) {
      continue;
    }
    if (path->pen().color() == Qt::blue) ++blue;
  }
  EXPECT_EQ(blue, 1u);
}

TEST(SchematicOutline, MuxDrawsTrapezoid) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  SchematicDiagram diagram(view);
  const QGraphicsScene* scene =
      BuildSymsScene(registry, context, view, diagram);
  ASSERT_NE(scene, nullptr);
  const QRectF mux_rect = SymsGateRectForLabel(scene, "MUX");
  ASSERT_FALSE(mux_rect.isNull());
  // The trapezoid: full height on the input (left) edge, a
  // short centered segment on the output (right) edge. No
  // point of the shape sits at the top or bottom of the
  // right edge, and the left edge spans the full height.
  bool found_shape = false;
  for (const QGraphicsPathItem* path :
       OutlineSceneItems<QGraphicsPathItem>(scene)) {
    const QPainterPath& p = path->path();
    if (std::abs(p.boundingRect().height() - 64) > 0.01) continue;
    if (!p.boundingRect().contains(mux_rect.center())) continue;
    found_shape = true;
    std::set<std::pair<double, double>> points;
    for (int i = 0; i < p.elementCount(); ++i) {
      const QPainterPath::Element e = p.elementAt(i);
      points.insert({e.x, e.y});
    }
    const double left = mux_rect.left();
    const double right = mux_rect.right();
    const double top = mux_rect.top();
    const double bottom = mux_rect.bottom();
    const double middle = mux_rect.center().y();
    EXPECT_TRUE(points.count({left, top}) != 0);
    EXPECT_TRUE(points.count({left, bottom}) != 0);
    EXPECT_TRUE(points.count({right, middle - 12}) != 0);
    EXPECT_TRUE(points.count({right, middle + 12}) != 0);
    EXPECT_TRUE(points.count({right, top}) == 0);
    EXPECT_TRUE(points.count({right, bottom}) == 0);
    EXPECT_EQ(path->brush().style(), Qt::NoBrush);
    EXPECT_EQ(path->pen().color(), Qt::white);
  }
  EXPECT_TRUE(found_shape);
}

TEST(SchematicOutline, DffDrawsClockTriangle) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  SchematicDiagram diagram(view);
  const QGraphicsScene* scene =
      BuildSymsScene(registry, context, view, diagram);
  ASSERT_NE(scene, nullptr);
  const QRectF ff_rect = SymsGateRectForLabel(scene, "ADFF");
  ASSERT_FALSE(ff_rect.isNull());
  // The flip-flop itself is a rectangle; the clock triangle
  // is the only small triangular path in the scene: 10 wide,
  // 12 high, its base on the left edge of the ADFF rect.
  bool found_triangle = false;
  for (const QGraphicsPathItem* path :
       OutlineSceneItems<QGraphicsPathItem>(scene)) {
    const QRectF bounds = path->path().boundingRect();
    if (std::abs(bounds.width() - 10) > 0.01) continue;
    if (std::abs(bounds.height() - 12) > 0.01) continue;
    EXPECT_EQ(bounds.left(), ff_rect.left());
    EXPECT_GE(bounds.center().y(), ff_rect.top());
    EXPECT_LE(bounds.center().y(), ff_rect.bottom());
    EXPECT_EQ(path->path().elementCount(), 4);
    EXPECT_EQ(path->brush().style(), Qt::NoBrush);
    EXPECT_EQ(path->pen().color(), Qt::white);
    found_triangle = true;
  }
  EXPECT_TRUE(found_triangle);
}

TEST(SchematicOutline, OperatorGlyphAndEquationThirdLines) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  SchematicDiagram diagram(view);
  const QGraphicsScene* scene =
      BuildSymsScene(registry, context, view, diagram);
  ASSERT_NE(scene, nullptr);
  auto third_line_in_rect = [&](const std::string& text,
                                const QRectF& rect) {
    const QGraphicsSimpleTextItem* item = SymsTextItem(scene, text);
    EXPECT_NE(item, nullptr) << "missing third line: " << text;
    if (item == nullptr) return;
    EXPECT_TRUE(rect.contains(item->pos()))
        << "third line outside its gate: " << text;
    EXPECT_LE(item->sceneBoundingRect().bottom(), rect.bottom() + 0.01)
        << "third line overflows its gate: " << text;
    EXPECT_EQ(item->brush().color(), Qt::white);
  };
  // Comparator glyph, memory equation, shift glyph: each on
  // the third line of its own gate, inside the gate rect.
  const QRectF eq_rect = SymsGateRectForLabel(scene, "EQ");
  const QRectF mem_rect = SymsGateRectForLabel(scene, "MEM");
  const QRectF shl_rect = SymsGateRectForLabel(scene, "SHL");
  ASSERT_FALSE(eq_rect.isNull());
  ASSERT_FALSE(mem_rect.isNull());
  ASSERT_FALSE(shl_rect.isNull());
  third_line_in_rect("=", eq_rect);
  third_line_in_rect("Q = mem[A]", mem_rect);
  third_line_in_rect("<<", shl_rect);
}

TEST(SchematicOutline, ArithmeticGlyphsOnAluBoxes) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kOutlineAluHierarchy, true);
  RegisterAluSchematic(registry);
  CommandContext context;
  context.synth.elaborated = true;
  SessionView view(registry, context);
  view.RefreshHierarchy();
  view.RefreshSchematic();
  ASSERT_FALSE(view.Schematic().Empty());
  SchematicDiagram diagram(view);
  diagram.show();
  QApplication::processEvents();
  diagram.Refresh();
  QApplication::processEvents();
  const QGraphicsScene* scene = diagram.Scene();
  ASSERT_NE(scene, nullptr);
  const QRectF add_rect = SymsGateRectForLabel(scene, "ADD");
  const QRectF sub_rect = SymsGateRectForLabel(scene, "SUB");
  ASSERT_FALSE(add_rect.isNull());
  ASSERT_FALSE(sub_rect.isNull());
  const QGraphicsSimpleTextItem* plus = SymsTextItem(scene, "+");
  const QGraphicsSimpleTextItem* minus = SymsTextItem(scene, "-");
  ASSERT_NE(plus, nullptr);
  ASSERT_NE(minus, nullptr);
  EXPECT_TRUE(add_rect.contains(plus->pos()));
  EXPECT_TRUE(sub_rect.contains(minus->pos()));
  EXPECT_LE(plus->sceneBoundingRect().bottom(), add_rect.bottom() + 0.01);
  EXPECT_LE(minus->sceneBoundingRect().bottom(), sub_rect.bottom() + 0.01);
}

TEST(BlockOutline, BlocksDrawWhiteOutlineWithoutFill) {
  OutlineBlockView fixture;
  ASSERT_FALSE(fixture.view.Diagram().Empty());
  BlockDiagram diagram(fixture.view);
  diagram.Refresh();
  const QGraphicsScene* scene = diagram.Scene();
  ASSERT_NE(scene, nullptr);
  const std::vector<QGraphicsRectItem*> rects =
      OutlineSceneItems<QGraphicsRectItem>(scene);
  ASSERT_EQ(rects.size(), 2u);
  for (const QGraphicsRectItem* rect : rects) {
    EXPECT_EQ(rect->brush().style(), Qt::NoBrush);
    EXPECT_EQ(rect->pen().color(), Qt::white);
  }
  const std::vector<QGraphicsSimpleTextItem*> texts =
      OutlineSceneItems<QGraphicsSimpleTextItem>(scene);
  ASSERT_FALSE(texts.empty());
  for (const QGraphicsSimpleTextItem* text : texts) {
    EXPECT_EQ(text->brush().color(), Qt::white) << text->text().toStdString();
  }
}

TEST(BlockOutline, HighlightedBlockOutlinesBlueWithoutFill) {
  OutlineBlockView fixture;
  ASSERT_FALSE(fixture.view.Diagram().Empty());
  ASSERT_TRUE(fixture.view.SelectHierarchyPath("top/u_ctrl"));
  BlockDiagram diagram(fixture.view);
  diagram.Refresh();
  const QGraphicsScene* scene = diagram.Scene();
  ASSERT_NE(scene, nullptr);
  const std::vector<QGraphicsRectItem*> rects =
      OutlineSceneItems<QGraphicsRectItem>(scene);
  ASSERT_EQ(rects.size(), 2u);
  for (const QGraphicsRectItem* rect : rects) {
    EXPECT_EQ(rect->brush().style(), Qt::NoBrush);
    // u_ctrl is the first block row (y 40), u_mid the second.
    // u_mid sits outside u_ctrl's cone (the two blocks share
    // no net), so it outlines grey while u_ctrl is traced.
    if (std::abs(rect->rect().top() - 40) < 0.01) {
      EXPECT_EQ(rect->pen().color(), Qt::blue);
      EXPECT_EQ(rect->pen().widthF(), 3);
    } else {
      EXPECT_EQ(rect->pen().color(), Qt::gray);
    }
  }
}

TEST(BlockOutline, TerminalArrowsPointInSignalDirection) {
  OutlineBlockView fixture;
  ASSERT_FALSE(fixture.view.Diagram().Empty());
  BlockDiagram diagram(fixture.view);
  diagram.Refresh();
  const QGraphicsScene* scene = diagram.Scene();
  ASSERT_NE(scene, nullptr);
  const std::vector<QGraphicsPathItem*> paths =
      OutlineSceneItems<QGraphicsPathItem>(scene);
  // Three input terminals (a, b, sel) and one output (y).
  ASSERT_EQ(paths.size(), 4u);
  std::size_t inputs = 0;
  std::size_t outputs = 0;
  for (const QGraphicsPathItem* path : paths) {
    EXPECT_EQ(path->brush().style(), Qt::NoBrush);
    EXPECT_EQ(path->pen().color(), Qt::white);
    ASSERT_EQ(path->path().elementCount(), 4); // moveTo, two lineTo, plus the closing line from closeSubpath
    const QRectF bounds = path->path().boundingRect();
    EXPECT_TRUE(OutlineRectNear(
        bounds, QRectF(bounds.left(), bounds.top(), 16, 16)));
    const QPointF right(bounds.right(), bounds.center().y());
    if (bounds.left() < 100) {
      EXPECT_EQ(path->path().elementAt(0).x, right.x());
      EXPECT_EQ(path->path().elementAt(0).y, right.y());
      ++inputs;
    } else {
      // Block arrowheads use one triangle on both sides, so the
      // tip is element 0 here too; the input/output difference
      // is the attach point, covered by NetLinesAttachAtArrowheadPoints.
      EXPECT_EQ(path->path().elementAt(0).x, right.x());
      EXPECT_EQ(path->path().elementAt(0).y, right.y());
      ++outputs;
    }
  }
  EXPECT_EQ(inputs, 3u);
  EXPECT_EQ(outputs, 1u);
}

TEST(BlockOutline, NetLinesAttachAtArrowheadPoints) {
  OutlineBlockView fixture;
  ASSERT_FALSE(fixture.view.Diagram().Empty());
  BlockDiagram diagram(fixture.view);
  diagram.Refresh();
  const QGraphicsScene* scene = diagram.Scene();
  ASSERT_NE(scene, nullptr);
  const std::vector<QGraphicsLineItem*> lines =
      OutlineSceneItems<QGraphicsLineItem>(scene);
  // Net a attaches at the input arrowhead tip (56, 48); the
  // lone output net y stubs out from the output arrowhead tip
  // (656, 48) to (684, 48).
  bool input_attach = false;
  bool output_stub = false;
  for (const QGraphicsLineItem* line : lines) {
    const QLineF segment = line->line();
    if (segment.p1() == QPointF(56, 48) ||
        segment.p2() == QPointF(56, 48)) {
      input_attach = true;
    }
    if ((segment.p1() == QPointF(656, 48) &&
         segment.p2() == QPointF(684, 48)) ||
        (segment.p1() == QPointF(684, 48) &&
         segment.p2() == QPointF(656, 48))) {
      output_stub = true;
    }
  }
  EXPECT_TRUE(input_attach);
  EXPECT_TRUE(output_stub);
  // A lone block anchor stubs from the block edge itself: the
  // m net leaves the right edge of u_mid, with no gap.
  const std::vector<QGraphicsRectItem*> rects =
      OutlineSceneItems<QGraphicsRectItem>(scene);
  const QGraphicsRectItem* umid = nullptr;
  for (const QGraphicsRectItem* rect : rects) {
    if (std::abs(rect->rect().top() - 152) < 0.01) umid = rect;
  }
  ASSERT_NE(umid, nullptr);
  const QPointF edge(umid->rect().right(), umid->rect().top() + 32);
  bool block_stub = false;
  for (const QGraphicsLineItem* line : lines) {
    if (line->line().p1() == edge || line->line().p2() == edge) {
      block_stub = true;
    }
  }
  EXPECT_TRUE(block_stub);
}

TEST(BlockOutline, ClockNetDrawsGreenAndBusLabelsCarryWidth) {
  StyledBlockView fixture;
  ASSERT_FALSE(fixture.view.Diagram().Empty());
  BlockDiagram diagram(fixture.view);
  diagram.Refresh();
  const QGraphicsScene* scene = diagram.Scene();
  ASSERT_NE(scene, nullptr);
  // Five spokes in all: the clock net has two, the q bus two,
  // the data bus one. The clock's spokes draw green at width
  // 2; the buses draw black.
  const std::vector<QGraphicsLineItem*> lines =
      OutlineSceneItems<QGraphicsLineItem>(scene);
  ASSERT_EQ(lines.size(), 5u);
  std::size_t green = 0;
  std::size_t black = 0;
  for (const QGraphicsLineItem* line : lines) {
    if (line->pen().color() == Qt::green) {
      ++green;
      EXPECT_EQ(line->pen().widthF(), 2);
    } else if (line->pen().color() == Qt::black) {
      ++black;
    }
  }
  EXPECT_EQ(green, 2u);
  EXPECT_EQ(black, 3u);
  // The clock net's label is green (its terminal label stays
  // white, so exactly one green "clk" text exists); the bus
  // labels carry their widths.
  std::size_t green_clk_labels = 0;
  bool data_label = false;
  bool q_label = false;
  for (const QGraphicsSimpleTextItem* text :
       OutlineSceneItems<QGraphicsSimpleTextItem>(scene)) {
    if (text->text().toStdString() == "clk" &&
        text->brush().color() == Qt::green) {
      ++green_clk_labels;
    }
    if (text->text().toStdString() == "data [8]") data_label = true;
    if (text->text().toStdString() == "q [8]") q_label = true;
  }
  EXPECT_EQ(green_clk_labels, 1u);
  EXPECT_TRUE(data_label);
  EXPECT_TRUE(q_label);
}

TEST(BlockOutline, NetClassFilterHidesOtherClasses) {
  StyledBlockView fixture;
  ASSERT_FALSE(fixture.view.Diagram().Empty());
  BlockDiagram diagram(fixture.view);
  diagram.Refresh();
  auto lines = [&]() {
    return OutlineSceneItems<QGraphicsLineItem>(diagram.Scene());
  };
  auto has_text = [&](const std::string& wanted) {
    for (const QGraphicsSimpleTextItem* text :
         OutlineSceneItems<QGraphicsSimpleTextItem>(diagram.Scene())) {
      if (text->text().toStdString() == wanted) return true;
    }
    return false;
  };
  EXPECT_EQ(diagram.GetNetFilter(), BlockDiagram::NetFilter::kAll);
  EXPECT_EQ(lines().size(), 5u);
  // Clocks only: the clock net's two spokes, both green, and
  // no bus labels.
  diagram.SetNetFilter(BlockDiagram::NetFilter::kClocks);
  ASSERT_EQ(lines().size(), 2u);
  for (const QGraphicsLineItem* line : lines()) {
    EXPECT_EQ(line->pen().color(), Qt::green);
  }
  EXPECT_FALSE(has_text("data [8]"));
  EXPECT_FALSE(has_text("q [8]"));
  // Buses only: three spokes (data one, q two), none green,
  // both width labels present.
  diagram.SetNetFilter(BlockDiagram::NetFilter::kBuses);
  ASSERT_EQ(lines().size(), 3u);
  for (const QGraphicsLineItem* line : lines()) {
    EXPECT_NE(line->pen().color(), Qt::green);
  }
  EXPECT_TRUE(has_text("data [8]"));
  EXPECT_TRUE(has_text("q [8]"));
  // Back to all: every net returns.
  diagram.SetNetFilter(BlockDiagram::NetFilter::kAll);
  EXPECT_EQ(lines().size(), 5u);
}

TEST(BlockOutline, EmptyPlaceholderIsWhite) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  BlockDiagram diagram(view);
  diagram.Refresh();
  const std::vector<QGraphicsSimpleTextItem*> texts =
      OutlineSceneItems<QGraphicsSimpleTextItem>(diagram.Scene());
  ASSERT_EQ(texts.size(), 1u);
  EXPECT_EQ(texts[0]->text().toStdString(), "No design loaded.");
  EXPECT_EQ(texts[0]->brush().color(), Qt::white);
}

TEST(BlockOutline, SingleClickSelectsBlockWithoutDescending) {
  OutlineBlockView fixture;
  ASSERT_FALSE(fixture.view.Diagram().Empty());
  ASSERT_EQ(fixture.view.DiagramLevel(), "top");
  BlockDiagram diagram(fixture.view);
  diagram.Refresh();
  const QGraphicsScene* scene = diagram.Scene();
  ASSERT_NE(scene, nullptr);
  // u_ctrl is the first block row (y 40): click its center.
  // The press is dispatched to the scene directly: a synthetic
  // viewport mouse event never reaches the scene on the
  // offscreen platform (the view swallows it unaccepted), while
  // the scene event is exactly what the block item handles.
  const QGraphicsRectItem* target = nullptr;
  for (const QGraphicsRectItem* rect :
       OutlineSceneItems<QGraphicsRectItem>(scene)) {
    if (std::abs(rect->rect().top() - 40) < 0.01) target = rect;
  }
  ASSERT_NE(target, nullptr);
  QGraphicsSceneMouseEvent press(QEvent::GraphicsSceneMousePress);
  press.setScenePos(target->rect().center());
  press.setButton(Qt::LeftButton);
  press.setButtons(Qt::LeftButton);
  QApplication::sendEvent(const_cast<QGraphicsScene*>(scene), &press);
  // The click updates the model only; the refresh rebuilds the
  // scene, as the main window does through the action callback.
  diagram.Refresh();
  EXPECT_EQ(fixture.view.SelectedHierarchyPath(), "top/u_ctrl");
  EXPECT_EQ(fixture.view.DiagramLevel(), "top");
  // The trace lights only u_ctrl's cone: its sel input spoke
  // and its op output stub. The four other lines stay grey,
  // and no blue line touches the sibling u_mid.
  const std::vector<QGraphicsLineItem*> lines =
      OutlineSceneItems<QGraphicsLineItem>(scene);
  ASSERT_EQ(lines.size(), 6u);
  std::size_t blue = 0;
  std::size_t grey = 0;
  for (const QGraphicsLineItem* line : lines) {
    if (line->pen().color() == Qt::blue) {
      ++blue;
      EXPECT_EQ(line->pen().widthF(), 2);
    } else if (line->pen().color() == Qt::lightGray) {
      ++grey;
    }
  }
  EXPECT_EQ(blue, 2u);
  EXPECT_EQ(grey, 4u);
  const QGraphicsRectItem* umid = nullptr;
  for (const QGraphicsRectItem* rect :
       OutlineSceneItems<QGraphicsRectItem>(scene)) {
    if (std::abs(rect->rect().top() - 152) < 0.01) umid = rect;
  }
  ASSERT_NE(umid, nullptr);
  for (const QGraphicsLineItem* line : lines) {
    if (line->pen().color() != Qt::blue) continue;
    EXPECT_FALSE(umid->rect().contains(line->line().p1()));
    EXPECT_FALSE(umid->rect().contains(line->line().p2()));
  }
}

TEST(BlockOutline, DoubleClickDescendsIntoBlock) {
  OutlineBlockView fixture;
  ASSERT_FALSE(fixture.view.Diagram().Empty());
  ASSERT_EQ(fixture.view.DiagramLevel(), "top");
  BlockDiagram diagram(fixture.view);
  diagram.Refresh();
  const QGraphicsScene* scene = diagram.Scene();
  ASSERT_NE(scene, nullptr);
  const QGraphicsRectItem* target = nullptr;
  for (const QGraphicsRectItem* rect :
       OutlineSceneItems<QGraphicsRectItem>(scene)) {
    if (std::abs(rect->rect().top() - 40) < 0.01) target = rect;
  }
  ASSERT_NE(target, nullptr);
  const QPointF center = target->rect().center();
  // A real double-click is a press followed by a double-click
  // event: the press selects, the double-click descends.
  QGraphicsSceneMouseEvent press(QEvent::GraphicsSceneMousePress);
  press.setScenePos(center);
  press.setButton(Qt::LeftButton);
  press.setButtons(Qt::LeftButton);
  QApplication::sendEvent(const_cast<QGraphicsScene*>(scene), &press);
  QGraphicsSceneMouseEvent double_click(
      QEvent::GraphicsSceneMouseDoubleClick);
  double_click.setScenePos(center);
  double_click.setButton(Qt::LeftButton);
  double_click.setButtons(Qt::LeftButton);
  QApplication::sendEvent(const_cast<QGraphicsScene*>(scene),
                          &double_click);
  EXPECT_EQ(fixture.view.SelectedHierarchyPath(), "top/u_ctrl");
  EXPECT_EQ(fixture.view.DiagramLevel(), "top/u_ctrl");
}

// A SessionView whose registry runs fake elaborate and run_timing
// commands, so the main window's auto-navigation can be driven
// without a live design.
struct AutoNavView {
  CommandRegistry registry;
  CommandContext context;
  SessionView view;
  // The stub signoff_summary fails until the test flips this:
  // the Signoff stage button starts disabled and only enables
  // once verdicts load.
  bool signoff_ok = false;
  // The stub floorplan_summary fails until the test flips
  // this: floorplan's state is its model, which loads only
  // once the summary answers.
  bool floorplan_ok = false;
  AutoNavView() : view(registry, context) {
    OutlineTestApp();
    auto elaborate = registry.Register(
        "elaborate", "elaborate",
        [](CommandContext& ctx, const std::vector<std::string>&) {
          ctx.synth.elaborated = true;
          return CommandResult::Ok("");
        });
    EXPECT_TRUE(elaborate.ok());
    RegisterOkCommand(registry, "run_timing");
    // F5: the stub cts records a run on clk; the stub
    // cts_summary fails until the record is non-empty, like
    // the real query.
    auto cts = registry.Register(
        "cts", "cts",
        [](CommandContext& ctx, const std::vector<std::string>&) {
          CommandContext::CtsSession::NetResult entry;
          entry.net = "clk";
          entry.roots = 1;
          entry.buffers = 3;
          entry.sinks = 23;
          entry.clock_sinks = 23;
          entry.subnets = 3;
          entry.liberty_corner = "tt";
          ctx.cts.nets.push_back(entry);
          return CommandResult::Ok("");
        });
    EXPECT_TRUE(cts.ok());
    auto cts_summary = registry.Register(
        "cts_summary", "cts_summary",
        [](CommandContext& ctx, const std::vector<std::string>&) {
          if (ctx.cts.nets.empty()) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration,
                "no clock tree: eos::cts first");
          }
          return CommandResult::Ok(
              "cts nets=1\n"
              "net name=clk roots=1 buffers=3 sinks=23 "
              "clock_sinks=23 subnets=3 liberty_corner=tt\n"
              "slack scene=func_tt worst_slack_ns=1.25");
        });
    EXPECT_TRUE(cts_summary.ok());
    // F6: the stub route records a run; the stub
    // route_summary fails until the record is set, like the
    // real query.
    auto route = registry.Register(
        "route", "route",
        [](CommandContext& ctx, const std::vector<std::string>&) {
          ctx.route.routed = true;
          return CommandResult::Ok(
              "route routed=3 total=3 guides=12 overflow=0 "
              "violations=0 detailed_iterations=2 detailed_bound=64 "
              "stopped_at_bound=false liberty_corner=tt");
        });
    EXPECT_TRUE(route.ok());
    auto route_summary = registry.Register(
        "route_summary", "route_summary",
        [](CommandContext& ctx, const std::vector<std::string>&) {
          if (!ctx.route.routed) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration,
                "no routing: eos::route first");
          }
          return CommandResult::Ok(kRouteSummaryPayload);
        });
    EXPECT_TRUE(route_summary.ok());
    // F7: the stub extract_parasitics records a run; the stub
    // extract_summary fails until the record is set, like the
    // real query.
    auto extract = registry.Register(
        "extract_parasitics", "extract_parasitics",
        [](CommandContext& ctx, const std::vector<std::string>&) {
          ctx.extract.extracted = true;
          ctx.extract.nets_extracted = 185;
          return CommandResult::Ok(
              "nets=185 rsegs=4200 cap_nodes=2600 cc_segs=120 "
              "spef=clk_top.spef");
        });
    EXPECT_TRUE(extract.ok());
    auto extract_summary = registry.Register(
        "extract_summary", "extract_summary",
        [](CommandContext& ctx, const std::vector<std::string>&) {
          if (!ctx.extract.extracted) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration,
                "no extraction: eos::extract_parasitics first");
          }
          return CommandResult::Ok(kExtractSummaryPayload);
        });
    EXPECT_TRUE(extract_summary.ok());
    // F8: the stub finish records a run; the stub
    // finish_summary fails until the record is set, like
    // the real query. The stub write_gds records an export
    // (and fails until finish has run, like the real
    // command); the stub gds_summary fails until the
    // export record is set.
    auto finish = registry.Register(
        "finish", "finish",
        [](CommandContext& ctx, const std::vector<std::string>&) {
          ctx.finish.finished = true;
          ctx.finish.filler_count = 12;
          return CommandResult::Ok(
              "fillers=12 grid_shapes=0 metal_fills=0 pdn=false");
        });
    EXPECT_TRUE(finish.ok());
    auto finish_summary = registry.Register(
        "finish_summary", "finish_summary",
        [](CommandContext& ctx, const std::vector<std::string>&) {
          if (!ctx.finish.finished) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration,
                "no finish: eos::finish first");
          }
          return CommandResult::Ok(kFinishSummaryPayload);
        });
    EXPECT_TRUE(finish_summary.ok());
    auto write_gds = registry.Register(
        "write_gds", "write_gds",
        [](CommandContext& ctx, const std::vector<std::string>& args) {
          if (!ctx.finish.finished) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidState,
                "finish has not run on this design");
          }
          ctx.gds.written = true;
          ctx.gds.path = args.empty() ? "" : args[0];
          ctx.gds.size_bytes = 4321;
          ctx.gds.instance_count = 3;
          ctx.gds.structure_count = 2;
          return CommandResult::Ok(
              "gds=" + ctx.gds.path +
              " size=4321 instances=3 structures=2");
        });
    EXPECT_TRUE(write_gds.ok());
    auto gds_summary = registry.Register(
        "gds_summary", "gds_summary",
        [](CommandContext& ctx, const std::vector<std::string>&) {
          if (!ctx.gds.written) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration,
                "no gds: eos::write_gds first");
          }
          return CommandResult::Ok(kGdsSummaryPayload);
        });
    EXPECT_TRUE(gds_summary.ok());
    // F9: the stub close_timing records a run (it sets the
    // ECO record's fields directly, like the real handler);
    // the stub eco_summary fails until the record is set,
    // like the real query.
    auto close_timing = registry.Register(
        "close_timing", "close_timing",
        [](CommandContext& ctx, const std::vector<std::string>&) {
          ctx.eco.ran = true;
          ctx.eco.closed = true;
          ctx.eco.max_iterations = 5;
          ctx.eco.candidates_tried = 3;
          ctx.eco.candidates_rejected = 2;
          ctx.eco.candidates_skipped_stale = 1;
          CommandContext::EcoSession::SceneLine scene;
          scene.name = "func_tt";
          scene.initial_worst_slack_ns = -0.1;
          scene.initial_worst_hold_slack_ns = 0.02;
          scene.worst_slack_ns = 0.5;
          scene.total_negative_slack_ns = 0.0;
          scene.worst_hold_slack_ns = 0.03;
          scene.total_negative_hold_slack_ns = 0.0;
          ctx.eco.scenes.push_back(scene);
          CommandContext::EcoSession::SceneLine second;
          second.name = "func_ss";
          second.worst_slack_ns = 1.5;
          second.total_negative_slack_ns = 0.0;
          second.worst_hold_slack_ns = 0.25;
          second.total_negative_hold_slack_ns = 0.0;
          ctx.eco.scenes.push_back(second);
          ctx.eco.steps.push_back("size u1 BUF_X1 -> BUF_X2");
          ctx.eco.stop_reason =
              "the timing gate was met in every required scene";
          ctx.eco.parasitics_note =
              "all closure metrics are a full re-analysis of every "
              "required scene at estimate parasitics fidelity";
          return CommandResult::Ok(
              "closed=1 iterations=1 candidates_tried=3 "
              "candidates_rejected=2 revision=1 "
              "report=timing_closure");
        });
    EXPECT_TRUE(close_timing.ok());
    auto eco_summary = registry.Register(
        "eco_summary", "eco_summary",
        [](CommandContext& ctx, const std::vector<std::string>&) {
          if (!ctx.eco.ran) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration,
                "no timing closure: eos::close_timing first");
          }
          return CommandResult::Ok(kEcoSummaryPayload);
        });
    EXPECT_TRUE(eco_summary.ok());
    // F11: the stub synth_map records a mapped design, like
    // the real command; the stub place records a run and the
    // stub place_summary fails until the record is set, like
    // the real query. The stub floorplan_summary answers with
    // the optloop floorplan payload: floorplan's state is its
    // model, so the summary is the model's only source.
    auto synth_map = registry.Register(
        "synth_map", "synth_map",
        [](CommandContext& ctx, const std::vector<std::string>&) {
          ctx.synth.mapped = true;
          return CommandResult::Ok("cells=4 types=AND2:3,BUF:1");
        });
    EXPECT_TRUE(synth_map.ok());
    auto place = registry.Register(
        "place", "place",
        [](CommandContext& ctx, const std::vector<std::string>&) {
          ctx.place.placed = true;
          return CommandResult::Ok(
              "placed=4 total=4 hpwl=12345 overlaps=0");
        });
    EXPECT_TRUE(place.ok());
    auto place_summary = registry.Register(
        "place_summary", "place_summary",
        [](CommandContext& ctx, const std::vector<std::string>&) {
          if (!ctx.place.placed) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration,
                "no placement: eos::place first");
          }
          return CommandResult::Ok(kPlacementPayload);
        });
    EXPECT_TRUE(place_summary.ok());
    auto floorplan_summary = registry.Register(
        "floorplan_summary", "floorplan_summary",
        [this](CommandContext&, const std::vector<std::string>&) {
          if (!floorplan_ok) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration, "no floorplan");
          }
          return CommandResult::Ok(kFloorplanPayload);
        });
    EXPECT_TRUE(floorplan_summary.ok());
    auto signoff = registry.Register(
        "signoff_summary", "signoff_summary",
        [this](CommandContext&, const std::vector<std::string>&) {
          if (!signoff_ok) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration,
                "no signoff verdicts");
          }
          return CommandResult::Ok(kSignoffPayload);
        });
    EXPECT_TRUE(signoff.ok());
  }
};

QPushButton* AutoNavButtonWithPrefix(MainWindow& window,
                                     const std::string& prefix) {
  for (QPushButton* button : window.findChildren<QPushButton*>()) {
    if (button->text().toStdString().rfind(prefix, 0) == 0) {
      return button;
    }
  }
  return nullptr;
}

// U10: the stepper folded into the Analysis Summary
// checklist (ruling Q1). The helpers below find a checklist
// row by its step name, for the MainWindowAutoNav tests:
// the row text is the step name plus ": Done" or
// ": Pending", the stepper's texts verbatim, so a search by
// name finds the row in either state.
int AutoNavChecklistRow(MainWindow& window,
                        const std::string& step) {
  AnalysisWindow* analysis = window.OpenAnalysisWindow();
  for (int i = 0; i < analysis->ChecklistCount(); ++i) {
    const std::string text = analysis->ChecklistText(i);
    if (text == step + ": Pending" || text == step + ": Done") {
      return i;
    }
  }
  return -1;
}

std::string AutoNavStepText(MainWindow& window,
                            const std::string& step) {
  AnalysisWindow* analysis = window.OpenAnalysisWindow();
  const int row = AutoNavChecklistRow(window, step);
  return row < 0 ? std::string() : analysis->ChecklistText(row);
}

// Activates a checklist row, which runs the destination
// switch the retired stepper button ran (ShowStepSurface).
void AutoNavChecklistClick(MainWindow& window,
                           const std::string& step) {
  AnalysisWindow* analysis = window.OpenAnalysisWindow();
  const int row = AutoNavChecklistRow(window, step);
  ASSERT_NE(row, -1) << "no checklist row for step " << step;
  analysis->ActivateChecklistRow(row);
}

// U1: finds a menu action by its text, for the navigation
// legs the retired stage buttons used to provide (the Window
// menu's Schematic action clears the center flags like the
// Elaboration stage button did).
QAction* AutoNavActionWithText(MainWindow& window,
                               const std::string& text) {
  for (QAction* action : window.findChildren<QAction*>()) {
    if (action->text().toStdString() == text) return action;
  }
  return nullptr;
}

TEST(MainWindowAutoNav, ElaborateShowsReportsTab) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  EXPECT_EQ(window.CurrentTab(), 0);
  ASSERT_TRUE(fixture.view.Dispatch("elaborate", {}).ok);
  EXPECT_EQ(fixture.view.ElaborateStep(), StepStatus::kDone);
  window.Refresh();
  // U1 re-pin: synthesis results live in the Reports
  // subwindow (the pre-U1 Results panel tab, index 2). The
  // stage bar's SynthesisEnabled seam retired with the bar;
  // the enablement fact is the Elaborate step contract above.
  EXPECT_EQ(window.CurrentTab(), 5);
}

TEST(MainWindowAutoNav, RunTimingShowsTimingTab) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  EXPECT_EQ(window.CurrentTab(), 0);
  ASSERT_TRUE(fixture.view.Dispatch("run_timing", {}).ok);
  window.Refresh();
  // U1: the Timing Paths subwindow is index 3, as the Timing
  // panel tab was.
  EXPECT_EQ(window.CurrentTab(), 3);
}

TEST(MainWindowAutoNav, SynthesisStepShowsReportsTab) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  ASSERT_TRUE(fixture.view.Dispatch("elaborate", {}).ok);
  window.Refresh();
  ASSERT_EQ(window.CurrentTab(), 5);
  // U10 re-pin: the Synthesis stage button retired with
  // the stage bar, and the stepper folded into the Analysis
  // Summary checklist; the Synthesis checklist row lands
  // where the step landed. Move away through the
  // checklist's Read row (Code Editor tab), then take the
  // Synthesis row back to Reports.
  AutoNavChecklistClick(window, "Read");
  EXPECT_EQ(window.CurrentTab(), 0);
  AutoNavChecklistClick(window, "Synthesis");
  EXPECT_EQ(window.CurrentTab(), 5);
}

// The owner's exact console sequence from the Mac demo
// 2026-11-08: after elaborate the Synthesis button must be
// enabled, the window must end on the Results tab, and
// clicking Synthesis from the Opt log tab must take the user
// back to Results. Drives the console-entry path
// (DispatchEntry), not Dispatch, since that is what the GUI
// console submits.
// The owner's exact console sequence from the Mac demo
// 2026-11-08: after elaborate the window must end on the
// synthesis results, and clicking Synthesis from the Opt log
// must take the user back to them. Drives the console-entry
// path (DispatchEntry), not Dispatch, since that is what the
// GUI console submits. U1 re-pin: Results and the Opt log
// are both hosted by the Reports subwindow (index 5); the
// Synthesis stage button's leg is the Synthesis step's.
TEST(MainWindowAutoNav, ConsoleEntrySequenceEndsOnReports) {
  AutoNavView fixture;
  RegisterOkCommand(fixture.registry, "create_scenario");
  RegisterOkCommand(fixture.registry, "read_filelist");
  RegisterOkCommand(fixture.registry, "synth_hierarchy");
  RegisterOkCommand(fixture.registry, "synth_blocks");
  RegisterOkCommand(fixture.registry, "synth_schematic");
  RegisterOkCommand(fixture.registry, "synth_stats");
  MainWindow window(fixture.view);
  const char* entries[] = {
      "eos::create_scenario func_tt func tt estimate",
      "eos::read_filelist design.f hier_top",
      "eos::elaborate",
      "eos::synth_hierarchy",
      "eos::synth_blocks hier_datapath",
      "eos::synth_schematic hier_datapath",
      "eos::synth_stats",
  };
  for (const char* entry : entries) {
    ASSERT_TRUE(fixture.view.DispatchEntry(entry).ok) << entry;
    window.Refresh();
  }
  EXPECT_EQ(fixture.view.ElaborateStep(), StepStatus::kDone);
  EXPECT_EQ(window.CurrentTab(), 5);
  // Move away through the checklist's Read row (Code
  // Editor), then take the Generic synth row to Reports
  // (the Opt log host), and the Synthesis row stays on
  // Reports.
  AutoNavChecklistClick(window, "Read");
  EXPECT_EQ(window.CurrentTab(), 0);
  AutoNavChecklistClick(window, "Generic synth");
  EXPECT_EQ(window.CurrentTab(), 5);
  AutoNavChecklistClick(window, "Synthesis");
  EXPECT_EQ(window.CurrentTab(), 5);
}
TEST(MainWindowAutoNav, SignoffSummaryShowsSignoffTab) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  EXPECT_FALSE(fixture.view.Signoff().Loaded());
  EXPECT_EQ(window.CurrentTab(), 0);
  EXPECT_EQ(window.Analysis(), nullptr);
  fixture.signoff_ok = true;
  ASSERT_TRUE(fixture.view.Dispatch("signoff_summary", {}).ok);
  window.Refresh();
  EXPECT_TRUE(fixture.view.Signoff().Loaded());
  // U10 re-pin: signoff lives in the Analysis window's
  // Signoff tab; the dispatch opens that window on the tab.
  // U11 re-pin: the Signoff tab is index 2 now (Timing
  // Closure took index 1), and the right column the Clocks
  // tab lived in is deleted, so its seam retired with it.
  // The seven-tab strip keeps its selection.
  AnalysisWindow* analysis = window.Analysis();
  ASSERT_NE(analysis, nullptr);
  EXPECT_TRUE(analysis->isVisible());
  EXPECT_EQ(analysis->CurrentTab(), 2);
}

TEST(MainWindowAutoNav, SignoffStepNavigation) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  fixture.signoff_ok = true;
  ASSERT_TRUE(fixture.view.Dispatch("signoff_summary", {}).ok);
  window.Refresh();
  AnalysisWindow* analysis = window.Analysis();
  ASSERT_NE(analysis, nullptr);
  ASSERT_EQ(analysis->CurrentTab(), 2);
  // U10 re-pin: the Signoff stage button retired with the
  // stage bar, and its tab moved to the Analysis window.
  // Move the Analysis window back to Summary, then to the
  // Timing Closure tab through the CTS checklist row (the
  // CTS step's destination since U11), then a fresh signoff
  // dispatch takes the Analysis window back to Signoff.
  for (QTabWidget* tabs :
       analysis->findChildren<QTabWidget*>()) {
    tabs->setCurrentIndex(0);
  }
  AutoNavChecklistClick(window, "CTS");
  EXPECT_EQ(analysis->CurrentTab(), 1);
  ASSERT_TRUE(fixture.view.Dispatch("signoff_summary", {}).ok);
  window.Refresh();
  EXPECT_EQ(analysis->CurrentTab(), 2);
}

// F5: a console cts lands on the Clocks surface, and the
// CTS step shows it too. U11 re-pin: the Clocks surface is
// the Analysis window's Timing Closure tab (index 1); the
// right column that hosted the Clocks tab is deleted, and
// its CurrentRightTab seam retired with it. The enablement
// fact is Cts().Loaded().
TEST(MainWindowAutoNav, CtsRunShowsTimingClosureTab) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  EXPECT_FALSE(fixture.view.Cts().Loaded());
  EXPECT_EQ(window.CurrentTab(), 0);
  // Show the signoff surface first (the Analysis window's
  // Signoff tab, index 2 since U11), so the cts navigation
  // has somewhere to move from.
  fixture.signoff_ok = true;
  ASSERT_TRUE(fixture.view.Dispatch("signoff_summary", {}).ok);
  window.Refresh();
  ASSERT_NE(window.Analysis(), nullptr);
  EXPECT_EQ(window.Analysis()->CurrentTab(), 2);
  ASSERT_TRUE(fixture.view.Dispatch("cts", {"-clock", "clk"}).ok);
  window.Refresh();
  EXPECT_TRUE(fixture.view.Cts().Loaded());
  EXPECT_EQ(fixture.view.CtsStep(), StepStatus::kDone);
  EXPECT_EQ(window.Analysis()->CurrentTab(), 1);
  // A fresh signoff dispatch shows the Analysis Signoff
  // tab again, then the CTS checklist row takes the
  // Analysis window back to Timing Closure.
  ASSERT_TRUE(fixture.view.Dispatch("signoff_summary", {}).ok);
  window.Refresh();
  ASSERT_EQ(window.Analysis()->CurrentTab(), 2);
  AutoNavChecklistClick(window, "CTS");
  EXPECT_EQ(window.Analysis()->CurrentTab(), 1);
}

// F6: the Route stage button starts disabled, enables once a
// run is recorded, a console route lands on the center routing
// canvas, and the stage button shows the routing canvas too.
// F6: a console route lands on the center routing canvas
// (the Layout subwindow), and the Route step shows the
// routing canvas too. U1 re-pin: the Route stage button and
// its RouteEnabled seam retired with the stage bar; the
// Window menu's Schematic action clears the center flags
// like the Elaboration stage button did.
TEST(MainWindowAutoNav, RouteRunShowsRouteCanvas) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  EXPECT_FALSE(fixture.view.Route().Loaded());
  EXPECT_EQ(window.CurrentTab(), 0);
  ASSERT_TRUE(fixture.view.Dispatch("route", {}).ok);
  window.Refresh();
  EXPECT_TRUE(fixture.view.Route().Loaded());
  EXPECT_EQ(fixture.view.RouteStep(), StepStatus::kDone);
  EXPECT_TRUE(fixture.view.ShowingRoute());
  EXPECT_EQ(window.CurrentTab(), 2);
  // U6a re-pin: the route dispatch activates the Layout
  // subwindow with the routed preset and the routed source.
  EXPECT_EQ(window.Physical()->Preset(), "routed");
  EXPECT_EQ(window.Physical()->Layout()->ViewSource(),
            LayoutView::Source::kRouted);
  // Move away through the Window menu's Schematic action
  // (it clears the center flags), then take the Route step
  // back to the routing canvas.
  QAction* schematic = AutoNavActionWithText(window, "Schematic");
  ASSERT_NE(schematic, nullptr);
  schematic->trigger();
  EXPECT_FALSE(fixture.view.ShowingRoute());
  // U10 re-pin: the Route step is the checklist's Route row.
  AutoNavChecklistClick(window, "Route");
  EXPECT_TRUE(fixture.view.ShowingRoute());
  EXPECT_EQ(window.Physical()->Preset(), "routed");
}

// F7: a console extract_parasitics lands on the Timing
// Paths subwindow, and the Extract step shows it too. U1
// re-pin: Timing Paths is subwindow index 3, as the Timing
// panel tab was; the ExtractEnabled seam retired with the
// stage bar, its fact is Extract().Loaded().
TEST(MainWindowAutoNav, ExtractRunShowsTimingTab) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  EXPECT_FALSE(fixture.view.Extract().Loaded());
  EXPECT_EQ(window.CurrentTab(), 0);
  ASSERT_TRUE(fixture.view
                  .Dispatch("extract_parasitics",
                            {"clk_top.spef", "-model", "eos_mock.rules"})
                  .ok);
  window.Refresh();
  EXPECT_TRUE(fixture.view.Extract().Loaded());
  EXPECT_EQ(fixture.view.ExtractStep(), StepStatus::kDone);
  EXPECT_EQ(window.CurrentTab(), 3);
  // Move away through the checklist's Read row (Code
  // Editor tab), then take the Extract row back to Timing
  // Paths.
  AutoNavChecklistClick(window, "Read");
  EXPECT_EQ(window.CurrentTab(), 0);
  AutoNavChecklistClick(window, "Extract");
  EXPECT_EQ(window.CurrentTab(), 3);
}

// F8: a console finish lands on the center GDS canvas
// (the finish record loads the counts column; the canvas
// itself waits for an export's geometry).
TEST(MainWindowAutoNav, FinishRunShowsGdsCanvas) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  EXPECT_FALSE(fixture.view.Finish().Loaded());
  ASSERT_TRUE(fixture.view.Dispatch("finish", {}).ok);
  window.Refresh();
  // U1: the FinishEnabled seam retired with the stage bar;
  // its fact is Finish().Loaded(), asserted just below.
  EXPECT_EQ(fixture.view.FinishStep(), StepStatus::kDone);
  EXPECT_TRUE(fixture.view.Finish().Loaded());
  EXPECT_TRUE(fixture.view.ShowingGds());
  // U6a re-pin: the finish dispatch activates the Layout
  // subwindow with the gds preset and the GDS source, even
  // before the export lands (the canvas shows the GDS
  // placeholder until write_gds runs).
  EXPECT_EQ(window.CurrentTab(), 2);
  EXPECT_EQ(window.Physical()->Preset(), "gds");
  EXPECT_EQ(window.Physical()->Layout()->ViewSource(),
            LayoutView::Source::kGds);
}

// F8: a console write_gds lands on the center GDS canvas
// with the export loaded, and the GDS step reports done.
TEST(MainWindowAutoNav, WriteGdsShowsGdsCanvas) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  ASSERT_TRUE(fixture.view.Dispatch("finish", {}).ok);
  ASSERT_TRUE(
      fixture.view.Dispatch("write_gds", {"clk_top.gds"}).ok);
  window.Refresh();
  EXPECT_EQ(fixture.view.GdsStep(), StepStatus::kDone);
  EXPECT_TRUE(fixture.view.Gds().Loaded());
  EXPECT_TRUE(fixture.view.ShowingGds());
  // U6a re-pin: the export lands on the GDS preset and the
  // GDS source.
  EXPECT_EQ(window.Physical()->Preset(), "gds");
  EXPECT_EQ(window.Physical()->Layout()->ViewSource(),
            LayoutView::Source::kGds);
}

// F8: the Finish stage button shows the GDS canvas too:
// after moving away through the Elaboration stage button
// (it clears the center flags), the Finish button takes
// the user back to the canvas.
// F8: the Finish step shows the GDS canvas too: after
// moving away through the Window menu's Schematic action
// (it clears the center flags, as the Elaboration stage
// button did), the Finish step takes the user back to the
// canvas. U1 re-pin: the Finish stage button retired with
// the stage bar.
TEST(MainWindowAutoNav, FinishStepShowsGdsCanvas) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  ASSERT_TRUE(fixture.view.Dispatch("finish", {}).ok);
  ASSERT_TRUE(
      fixture.view.Dispatch("write_gds", {"clk_top.gds"}).ok);
  window.Refresh();
  EXPECT_TRUE(fixture.view.ShowingGds());
  QAction* schematic = AutoNavActionWithText(window, "Schematic");
  ASSERT_NE(schematic, nullptr);
  schematic->trigger();
  EXPECT_FALSE(fixture.view.ShowingGds());
  // U10 re-pin: the Finish step is the checklist's Finish
  // row.
  AutoNavChecklistClick(window, "Finish");
  EXPECT_TRUE(fixture.view.ShowingGds());
  EXPECT_EQ(window.Physical()->Preset(), "gds");
  EXPECT_EQ(window.Physical()->Layout()->ViewSource(),
            LayoutView::Source::kGds);
}

// F11: the stepper covers the whole flow: eleven step
// buttons, all Pending on a fresh window, each flipping to
// Done as its stage's record lands, and all back to Pending
// when the session clears.
// F9: the ECO stage button starts disabled, enables once a
// close_timing run is recorded, and a console close_timing
// lands on the Timing tab where the ECO section lives; the
// ECO stage button's click and the ECO step's click land on
// the same tab.
// F9: a console close_timing lands on the Timing Paths
// subwindow where the ECO section lives, and the ECO step
// lands on the same tab. U1 re-pin: the ECO stage button
// and its EcoEnabled seam retired with the stage bar.
TEST(MainWindowAutoNav, EcoRunShowsTimingTab) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  EXPECT_FALSE(fixture.view.Eco().Loaded());
  EXPECT_EQ(window.CurrentTab(), 0);
  ASSERT_TRUE(fixture.view.Dispatch("close_timing", {"5"}).ok);
  window.Refresh();
  EXPECT_TRUE(fixture.view.Eco().Loaded());
  EXPECT_EQ(fixture.view.EcoStep(), StepStatus::kDone);
  EXPECT_EQ(window.CurrentTab(), 3);
  // Move away through the checklist's Read row (Code
  // Editor tab), then take the ECO row back to Timing
  // Paths.
  AutoNavChecklistClick(window, "Read");
  EXPECT_EQ(window.CurrentTab(), 0);
  AutoNavChecklistClick(window, "ECO");
  EXPECT_EQ(window.CurrentTab(), 3);
}

// U10 re-pin: the stepper's coverage lives on as the
// Analysis Summary checklist's: twelve rows, the text
// sequence for a full demo run, and close_design returning
// every row to Pending (ruling Q1: the texts are the
// stepper's verbatim).
TEST(MainWindowAutoNav, ChecklistCoversTheFlow) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  const char* steps[12] = {"Read",    "Elaborate", "Generic synth",
                           "Synthesis", "Floorplan", "Place",
                           "CTS",     "Route",     "Extract",
                           "Finish",  "GDS export", "ECO"};
  window.Refresh();
  for (const char* step : steps) {
    EXPECT_EQ(AutoNavStepText(window, step),
              std::string(step) + ": Pending")
        << step;
  }
  fixture.context.synth.parsed = true;
  window.Refresh();
  EXPECT_EQ(AutoNavStepText(window, "Read"), "Read: Done");
  ASSERT_TRUE(fixture.view.Dispatch("elaborate", {}).ok);
  window.Refresh();
  EXPECT_EQ(AutoNavStepText(window, "Elaborate"), "Elaborate: Done");
  fixture.context.synth.generic_optimized = true;
  window.Refresh();
  EXPECT_EQ(AutoNavStepText(window, "Generic synth"),
            "Generic synth: Done");
  ASSERT_TRUE(fixture.view.Dispatch("synth_map", {}).ok);
  window.Refresh();
  EXPECT_EQ(AutoNavStepText(window, "Synthesis"), "Synthesis: Done");
  // Floorplan's step is model-based: once the fixture's
  // summary stub answers, the model loads on refresh, and the
  // step reads Done exactly when the Floorplan stage button
  // is enabled (both read Floorplan().Loaded()).
  fixture.floorplan_ok = true;
  window.Refresh();
  ASSERT_TRUE(fixture.view.Floorplan().Loaded());
  EXPECT_EQ(AutoNavStepText(window, "Floorplan"), "Floorplan: Done");
  // U1: the Floorplan stage button retired with the stage
  // bar; its enablement was this same Floorplan().Loaded()
  // fact, asserted above.
  ASSERT_TRUE(fixture.view.Dispatch("place", {}).ok);
  window.Refresh();
  EXPECT_EQ(AutoNavStepText(window, "Place"), "Place: Done");
  ASSERT_TRUE(fixture.view.Dispatch("cts", {"-clock", "clk"}).ok);
  window.Refresh();
  EXPECT_EQ(AutoNavStepText(window, "CTS"), "CTS: Done");
  ASSERT_TRUE(fixture.view.Dispatch("route", {}).ok);
  window.Refresh();
  EXPECT_EQ(AutoNavStepText(window, "Route"), "Route: Done");
  ASSERT_TRUE(fixture.view
                  .Dispatch("extract_parasitics",
                            {"clk_top.spef", "-model", "eos_mock.rules"})
                  .ok);
  window.Refresh();
  EXPECT_EQ(AutoNavStepText(window, "Extract"), "Extract: Done");
  ASSERT_TRUE(fixture.view.Dispatch("finish", {}).ok);
  window.Refresh();
  EXPECT_EQ(AutoNavStepText(window, "Finish"), "Finish: Done");
  ASSERT_TRUE(fixture.view.Dispatch("write_gds", {"clk_top.gds"}).ok);
  window.Refresh();
  EXPECT_EQ(AutoNavStepText(window, "GDS export"), "GDS export: Done");
  ASSERT_TRUE(fixture.view.Dispatch("close_timing", {"5"}).ok);
  window.Refresh();
  EXPECT_EQ(AutoNavStepText(window, "ECO"), "ECO: Done");
  // Clearing the session returns all twelve to Pending. The
  // stub close_design resets the record fields the way the
  // real command's ResetProject does; Dispatch's own
  // close_design branch clears the models and center flags.
  auto close_design = fixture.registry.Register(
      "close_design", "close_design",
      [](CommandContext& ctx, const std::vector<std::string>&) {
        ctx.synth = CommandContext::SynthSession();
        ctx.place = CommandContext::PlaceSession();
        ctx.cts = CommandContext::CtsSession();
        ctx.route = CommandContext::RouteSession();
        ctx.extract = CommandContext::ExtractSession();
        ctx.finish = CommandContext::FinishSession();
        ctx.gds = CommandContext::GdsSession();
        ctx.eco = CommandContext::EcoSession();
        return CommandResult::Ok("");
      });
  ASSERT_TRUE(close_design.ok());
  ASSERT_TRUE(fixture.view.Dispatch("close_design", {}).ok);
  // The cleared design has no floorplan: the summary fails
  // fast again, as the real query does without rows.
  fixture.floorplan_ok = false;
  window.Refresh();
  for (const char* step : steps) {
    EXPECT_EQ(AutoNavStepText(window, step),
              std::string(step) + ": Pending")
        << step;
  }
}

// F11: the tab steps land where their stage buttons landed:
// the three original steps on Sources, Issues, and the Opt
// log, Synthesis on Results, CTS on Clocks, Extract on
// Timing. U1 re-pin: those surfaces are the Code Editor (0),
// Issues (4), and Reports (5) subwindows, the right column's
// Clocks tab (0), and the Timing Paths subwindow (3); the
// stage buttons themselves retired with the stage bar. U10
// re-pin: the steps are the Analysis Summary checklist's
// rows now (ruling Q1). U11 re-pin: the CTS step lands on
// the Analysis window's Timing Closure tab (index 1); the
// right column is deleted.
TEST(MainWindowAutoNav, ChecklistTabRowClicksLand) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  window.Refresh();
  AutoNavChecklistClick(window, "Read");
  EXPECT_EQ(window.CurrentTab(), 0);
  AutoNavChecklistClick(window, "Elaborate");
  EXPECT_EQ(window.CurrentTab(), 4);
  AutoNavChecklistClick(window, "Generic synth");
  EXPECT_EQ(window.CurrentTab(), 5);
  AutoNavChecklistClick(window, "Synthesis");
  EXPECT_EQ(window.CurrentTab(), 5);
  // Show the Analysis Signoff tab through a signoff
  // dispatch, then the CTS checklist row takes the Analysis
  // window to Timing Closure.
  fixture.signoff_ok = true;
  ASSERT_TRUE(fixture.view.Dispatch("signoff_summary", {}).ok);
  window.Refresh();
  ASSERT_EQ(window.Analysis()->CurrentTab(), 2);
  AutoNavChecklistClick(window, "CTS");
  EXPECT_EQ(window.Analysis()->CurrentTab(), 1);
  ASSERT_TRUE(fixture.view
                  .Dispatch("extract_parasitics",
                            {"clk_top.spef", "-model", "eos_mock.rules"})
                  .ok);
  window.Refresh();
  AutoNavChecklistClick(window, "Extract");
  EXPECT_EQ(window.CurrentTab(), 3);
}

// F11: the canvas steps land where their stage buttons land:
// each step click sets the same Showing* flag as the stage
// button's click from the same posture, with the stage's
// model loaded.
// F11: the canvas steps land where their stage buttons
// landed: each step click sets the same Showing* flag as
// the stage button's click from the same posture, with the
// stage's model loaded. U1 re-pin: the stage buttons
// retired with the stage bar; the Window menu's Schematic
// action clears the flags between legs, as the Elaboration
// stage button did.
// U10 re-pin: the canvas steps are the checklist's rows
// now; each row activation sets the same Showing* flag as
// the step click did, from the same posture.
TEST(MainWindowAutoNav, ChecklistCanvasRowClicksLand) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  QAction* schematic = AutoNavActionWithText(window, "Schematic");
  ASSERT_NE(schematic, nullptr);
  fixture.floorplan_ok = true;
  window.Refresh();
  ASSERT_TRUE(fixture.view.Floorplan().Loaded());
  AutoNavChecklistClick(window, "Floorplan");
  EXPECT_TRUE(fixture.view.ShowingFloorplan());
  // U6a re-pin: each canvas step click applies its stage's
  // preset to the Layout subwindow.
  EXPECT_EQ(window.Physical()->Preset(), "floorplan");
  EXPECT_EQ(window.Physical()->Layout()->ViewSource(),
            LayoutView::Source::kRouted);
  schematic->trigger();
  EXPECT_FALSE(fixture.view.ShowingFloorplan());
  AutoNavChecklistClick(window, "Floorplan");
  EXPECT_TRUE(fixture.view.ShowingFloorplan());
  EXPECT_EQ(window.Physical()->Preset(), "floorplan");

  ASSERT_TRUE(fixture.view.Dispatch("place", {}).ok);
  window.Refresh();
  ASSERT_TRUE(fixture.view.Placement().Loaded());
  schematic->trigger();
  EXPECT_FALSE(fixture.view.ShowingPlacement());
  AutoNavChecklistClick(window, "Place");
  EXPECT_TRUE(fixture.view.ShowingPlacement());
  EXPECT_EQ(window.Physical()->Preset(), "placed");

  ASSERT_TRUE(fixture.view.Dispatch("route", {}).ok);
  window.Refresh();
  ASSERT_TRUE(fixture.view.Route().Loaded());
  schematic->trigger();
  EXPECT_FALSE(fixture.view.ShowingRoute());
  AutoNavChecklistClick(window, "Route");
  EXPECT_TRUE(fixture.view.ShowingRoute());
  EXPECT_EQ(window.Physical()->Preset(), "routed");

  ASSERT_TRUE(fixture.view.Dispatch("finish", {}).ok);
  window.Refresh();
  ASSERT_TRUE(fixture.view.Finish().Loaded());
  schematic->trigger();
  EXPECT_FALSE(fixture.view.ShowingGds());
  AutoNavChecklistClick(window, "Finish");
  EXPECT_TRUE(fixture.view.ShowingGds());
  EXPECT_EQ(window.Physical()->Preset(), "gds");
  EXPECT_EQ(window.Physical()->Layout()->ViewSource(),
            LayoutView::Source::kGds);
  schematic->trigger();
  EXPECT_FALSE(fixture.view.ShowingGds());
  AutoNavChecklistClick(window, "GDS export");
  EXPECT_TRUE(fixture.view.ShowingGds());
  EXPECT_EQ(window.Physical()->Preset(), "gds");
}
// U1 acceptance: the frame itself. The seven subwindow tabs
// stand in working order, the dock carries Console, Log, and
// Inspector, the console entry dispatches end to end, the
// Log severity toggles filter, the Inspector renders the
// selected node's module and ports, and clicking a log line
// that names a block selects it.
TEST(MainWindowFrame, DockConsoleLogAndInspector) {
  AutoNavView fixture;
  RegisterHierarchyCommand(fixture.registry, kNestedPayload, true);
  auto probe_status = fixture.registry.Register(
      "probe", "probe",
      [](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Ok(
            "node path=top/u_mid/u_add module=adder\n");
      });
  ASSERT_TRUE(probe_status.ok());
  fixture.context.synth.elaborated = true;
  fixture.context.synth.top_cell = "top";
  MainWindow window(fixture.view);
  window.Refresh();
  auto* subwindows = window.findChild<QTabWidget*>("subwindows");
  ASSERT_NE(subwindows, nullptr);
  ASSERT_EQ(subwindows->count(), 7);
  const char* tab_names[] = {"Code Editor", "Schematic", "Layout",
                             "Timing Paths", "Issues", "Reports",
                             "Session"};
  for (int i = 0; i < 7; ++i) {
    EXPECT_EQ(subwindows->tabText(i).toStdString(), tab_names[i]);
  }
  auto* dock = window.findChild<QTabWidget*>("dock");
  ASSERT_NE(dock, nullptr);
  ASSERT_EQ(dock->count(), 3);
  EXPECT_EQ(dock->tabText(0).toStdString(), "Console");
  EXPECT_EQ(dock->tabText(1).toStdString(), "Log");
  EXPECT_EQ(dock->tabText(2).toStdString(), "Inspector");
  EXPECT_EQ(window.CurrentDockTab(), 0);
  EXPECT_EQ(window.CurrentTab(), 0);

  // The dock console entry dispatches end to end: typing
  // eos::elaborate and pressing Return runs the command and
  // auto-navigates to Reports.
  QLineEdit* entry = nullptr;
  for (QLineEdit* candidate : window.findChildren<QLineEdit*>()) {
    if (candidate->placeholderText() == "eos::elaborate") {
      entry = candidate;
    }
  }
  ASSERT_NE(entry, nullptr);
  entry->setText("eos::elaborate");
  QKeyEvent key_press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
  QApplication::sendEvent(entry, &key_press);
  EXPECT_EQ(fixture.view.ElaborateStep(), StepStatus::kDone);
  EXPECT_EQ(window.CurrentTab(), 5);

  // The Inspector renders the selected node's module and
  // ports, and the status bar names the selection.
  ASSERT_TRUE(fixture.view.SelectHierarchyPath("top/u_mid"));
  window.Refresh();
  EXPECT_NE(window.InspectorText().find("Instance top/u_mid"),
            std::string::npos);
  EXPECT_NE(window.InspectorText().find("module: mid"),
            std::string::npos);
  EXPECT_NE(window.InspectorText().find("ports: a, b, y"),
            std::string::npos);
  EXPECT_NE(window.StatusText().find("top/u_mid"),
            std::string::npos);

  // The Log severity toggles filter: a failed dispatch logs
  // an error line; unchecking Errors hides it.
  ASSERT_FALSE(fixture.view.Dispatch("bogus_cmd", {}).ok);
  window.Refresh();
  auto* log_edit =
      dock->widget(1)->findChild<QPlainTextEdit*>();
  ASSERT_NE(log_edit, nullptr);
  EXPECT_NE(log_edit->toPlainText().toStdString().find(": EOS "),
            std::string::npos);
  QCheckBox* errors_box = nullptr;
  for (QCheckBox* candidate : window.findChildren<QCheckBox*>()) {
    if (candidate->text() == "Errors") errors_box = candidate;
  }
  ASSERT_NE(errors_box, nullptr);
  errors_box->setChecked(false);
  window.Refresh();
  EXPECT_EQ(log_edit->toPlainText().toStdString().find(": EOS "),
            std::string::npos);
  errors_box->setChecked(true);

  // Clicking a log line that names a block selects it: the
  // probe payload line names top/u_mid/u_add.
  ASSERT_TRUE(fixture.view.Dispatch("probe", {}).ok);
  window.Refresh();
  QTextCursor cursor = log_edit->document()->find(
      "top/u_mid/u_add");
  ASSERT_FALSE(cursor.isNull());
  log_edit->setTextCursor(cursor);
  EXPECT_EQ(fixture.view.SelectedHierarchyPath(),
            "top/u_mid/u_add");
  EXPECT_EQ(fixture.view.Selection().Current().kind,
            Selection::Kind::kInstance);
}


// A SessionView with the nested hierarchy, so the center
// stacks can switch between the block diagram (non-leaf
// levels) and the schematic (the leaf adder module). (Named
// for the pre-U1 CenterView; U1 split it into SchematicView
// and PhysicalView, which share this fixture.)
struct CenterViewFixture {
  CommandRegistry registry;
  CommandContext context;
  SessionView view;
  CenterViewFixture() : view(registry, context) {
    OutlineTestApp();
    RegisterHierarchyCommand(registry, kNestedPayload, true);
    RegisterBlocksCommand(registry, nullptr);
    RegisterSchematicCommand(registry, nullptr);
    context.synth.elaborated = true;
    context.synth.top_cell = "top";
    view.RefreshHierarchy();
    view.RefreshDiagram();
    view.RefreshSchematic();
  }
  void RefreshToLevel(const std::string& level) {
    ASSERT_TRUE(view.SetDiagramLevel(level));
    view.RefreshDiagram();
    view.RefreshSchematic();
  }
};

std::string CenterPlaceholderText(const QGraphicsScene* scene) {
  const std::vector<QGraphicsSimpleTextItem*> texts =
      OutlineSceneItems<QGraphicsSimpleTextItem>(scene);
  if (texts.empty()) return "";
  return texts[0]->text().toStdString();
}

TEST(SchematicView, ShowsBlockDiagramForNonLeafLevel) {
  CenterViewFixture fixture;
  fixture.RefreshToLevel("top");
  SchematicView center(fixture.view);
  center.Refresh();
  EXPECT_FALSE(center.ShowingSchematic());
  // The block diagram page renders the top level's blocks.
  EXPECT_FALSE(OutlineSceneItems<QGraphicsPathItem>(
                   center.Diagram()->Scene())
                   .empty());
  // The schematic page is the non-leaf placeholder.
  EXPECT_EQ(CenterPlaceholderText(center.Schematic()->Scene()),
            "No schematic for this level.");
}

TEST(SchematicView, ShowsSchematicForLeafLevel) {
  CenterViewFixture fixture;
  fixture.RefreshToLevel("top/u_mid/u_add");
  SchematicView center(fixture.view);
  center.Refresh();
  EXPECT_TRUE(center.ShowingSchematic());
  // The schematic page renders the adder gate: a generic $add
  // draws as an outlined rectangle 64 high (the other rect is
  // the transparent hover rect). The block diagram page has
  // no diagram for the leaf module, so it shows its
  // placeholder.
  std::size_t outlined_gates = 0;
  for (const QGraphicsRectItem* rect :
       OutlineSceneItems<QGraphicsRectItem>(center.Schematic()->Scene())) {
    if (rect->pen().style() == Qt::NoPen) continue;
    if (std::abs(rect->rect().height() - 64) < 0.01) ++outlined_gates;
  }
  EXPECT_EQ(outlined_gates, 1u);
  EXPECT_EQ(CenterPlaceholderText(center.Diagram()->Scene()),
            "No diagram for this level.");
}

TEST(SchematicView, SwitchingBackToNonLeafRestoresBlockDiagram) {
  CenterViewFixture fixture;
  fixture.RefreshToLevel("top/u_mid/u_add");
  SchematicView center(fixture.view);
  center.Refresh();
  ASSERT_TRUE(center.ShowingSchematic());
  fixture.RefreshToLevel("top/u_mid");
  center.Refresh();
  EXPECT_FALSE(center.ShowingSchematic());
  EXPECT_FALSE(OutlineSceneItems<QGraphicsPathItem>(
                   center.Diagram()->Scene())
                   .empty());
}

// U6a: the unified canvas renders the route model's segment
// count when every row is visible: one polygon per wire
// segment.
TEST(LayoutView, RoutedSourceShowsRouteSegments) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterRouteSummaryCommand(registry, kRouteSummaryPayload, true);
  view.RefreshRoute();
  ASSERT_TRUE(view.Route().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.Refresh();
  EXPECT_EQ(canvas.ViewSource(), LayoutView::Source::kRouted);
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas.Scene())
                .size(),
            view.Route().Segments().size());
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas.Scene())
                .size(),
            2u);
}

// U6a: the source switch to GDS renders the GDS model's
// boundary count: one polygon per flattened boundary and
// one per flattened path.
TEST(LayoutView, GdsSourceShowsGdsBoundaries) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterGdsSummaryCommand(registry, kGdsSummaryPayload, true, nullptr);
  context.gds.written = true;
  context.gds.path = "clk_top.gds";
  context.gds.size_bytes = 4321;
  view.RefreshGds();
  ASSERT_TRUE(view.Gds().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.SetSource(LayoutView::Source::kGds);
  canvas.Refresh();
  EXPECT_EQ(canvas.ViewSource(), LayoutView::Source::kGds);
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas.Scene())
                .size(),
            view.Gds().Boundaries().size() + view.Gds().Paths().size());
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas.Scene())
                .size(),
            6u);
}

// U6a: hiding a palette row hides its geometry on the
// canvas: one segment per layer, one via square per via.
TEST(LayoutView, PaletteRowHidesItsGeometry) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterRouteSummaryCommand(registry, kRouteSummaryPayload, true);
  view.RefreshRoute();
  ASSERT_TRUE(view.Route().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.Refresh();
  ASSERT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas.Scene())
                .size(),
            2u);
  // Die, core, one via square.
  ASSERT_EQ(OutlineSceneItems<QGraphicsRectItem>(canvas.Scene())
                .size(),
            3u);
  layers.SetVisible("BEOL", "em1", false);
  canvas.Refresh();
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas.Scene())
                .size(),
            1u);
  layers.SetVisible("BEOL", "via1", false);
  canvas.Refresh();
  EXPECT_EQ(OutlineSceneItems<QGraphicsRectItem>(canvas.Scene())
                .size(),
            2u);
  layers.AllVisible();
  canvas.Refresh();
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas.Scene())
                .size(),
            2u);
  EXPECT_EQ(OutlineSceneItems<QGraphicsRectItem>(canvas.Scene())
                .size(),
            3u);
}

// U6b: tracing a net highlights its wire and via in yellow,
// dims the other net's geometry, and draws the traced net's
// flight line; clearing the trace restores the row colors.
TEST(LayoutView, TraceHighlightsNetAndDimsOthers) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterRouteSummaryCommand(registry, kRouteSummaryUnitsPayload, true);
  view.RefreshRoute();
  ASSERT_TRUE(view.Route().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.Refresh();
  ASSERT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas.Scene())
                .size(),
            2u);
  for (const QGraphicsPolygonItem* wire :
       OutlineSceneItems<QGraphicsPolygonItem>(canvas.Scene())) {
    EXPECT_NE(wire->pen().color(), Qt::yellow);
  }
  // The unwired net's single pin draws as a marker dot.
  EXPECT_EQ(OutlineSceneItems<QGraphicsEllipseItem>(canvas.Scene())
                .size(),
            1u);
  EXPECT_TRUE(
      OutlineSceneItems<QGraphicsLineItem>(canvas.Scene()).empty());

  canvas.TraceNet("clk");
  std::size_t yellow_wires = 0;
  std::size_t dimmed_wires = 0;
  for (const QGraphicsPolygonItem* wire :
       OutlineSceneItems<QGraphicsPolygonItem>(canvas.Scene())) {
    if (wire->toolTip().toStdString() == "clk (em1)") {
      EXPECT_EQ(wire->pen().color(), Qt::yellow);
      ++yellow_wires;
    } else {
      EXPECT_EQ(wire->toolTip().toStdString(), "div_q (em2)");
      EXPECT_EQ(wire->pen().color().alpha(), 64);
      ++dimmed_wires;
    }
  }
  EXPECT_EQ(yellow_wires, 1u);
  EXPECT_EQ(dimmed_wires, 1u);
  // The traced via draws yellow; the traced net's flight
  // line joins its wire endpoints.
  std::size_t yellow_vias = 0;
  for (const QGraphicsRectItem* rect :
       OutlineSceneItems<QGraphicsRectItem>(canvas.Scene())) {
    if (rect->toolTip().toStdString() == "clk (em1-em2)") {
      EXPECT_EQ(rect->pen().color(), Qt::yellow);
      ++yellow_vias;
    }
  }
  EXPECT_EQ(yellow_vias, 1u);
  EXPECT_EQ(OutlineSceneItems<QGraphicsLineItem>(canvas.Scene())
                .size(),
            1u);

  canvas.TraceNet("");
  for (const QGraphicsPolygonItem* wire :
       OutlineSceneItems<QGraphicsPolygonItem>(canvas.Scene())) {
    EXPECT_NE(wire->pen().color(), Qt::yellow);
  }
  EXPECT_TRUE(
      OutlineSceneItems<QGraphicsLineItem>(canvas.Scene()).empty());
}

// U6b: a ruler snaps both ends to the site grid from the
// route payload and reports the DBU distance with the
// payload's µm conversion.
TEST(LayoutView, RulerSnapsToSiteGridAndReportsMicrons) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterRouteSummaryCommand(registry, kRouteSummaryUnitsPayload, true);
  view.RefreshRoute();
  ASSERT_TRUE(view.Route().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.Refresh();
  EXPECT_DOUBLE_EQ(canvas.DbuPerMicron(), 1000.0);
  // (100,100) snaps to the (0,0) grid point, (1000,100) to
  // (920,0): the site is 460 by 2720 from the die origin.
  const std::size_t ruler =
      canvas.AddRuler(QPointF(100, 100), QPointF(1000, 100));
  EXPECT_EQ(canvas.RulerText(ruler),
            "920 DBU (0.920 µm), dx=920, dy=0");
  EXPECT_EQ(canvas.CursorText(920, 0), "920, 0 DBU (0.920, 0.000 µm)");
  EXPECT_EQ(OutlineSceneItems<QGraphicsLineItem>(canvas.Scene())
                .size(),
            1u);
  canvas.ClearRulers();
  EXPECT_EQ(canvas.RulerText(ruler), "");
  EXPECT_TRUE(
      OutlineSceneItems<QGraphicsLineItem>(canvas.Scene()).empty());
}

// U6b: a bookmark restores the view and the visible rows it
// was taken with.
TEST(LayoutView, BookmarkRoundTripRestoresViewAndRows) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterRouteSummaryCommand(registry, kRouteSummaryPayload, true);
  view.RefreshRoute();
  ASSERT_TRUE(view.Route().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.show();
  QApplication::processEvents();
  canvas.Refresh();
  QApplication::processEvents();
  layers.SetVisible("BEOL", "em1", false);
  canvas.Refresh();
  const QPointF center_before = canvas.View()->mapToScene(
      canvas.View()->viewport()->rect().center());
  const double scale_before = canvas.View()->transform().m11();
  canvas.AddBookmark("no-em1");
  EXPECT_EQ(canvas.BookmarkNames(),
            std::vector<std::string>{"no-em1"});
  layers.AllVisible();
  canvas.Refresh();
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas.Scene())
                .size(),
            2u);
  canvas.ZoomToBox(QRectF(0, -5000, 2500, 2500));
  EXPECT_GT(canvas.View()->transform().m11(), scale_before);
  ASSERT_TRUE(canvas.ApplyBookmark("no-em1"));
  EXPECT_FALSE(layers.Find("BEOL", "em1")->visible);
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas.Scene())
                .size(),
            1u);
  const QPointF center_after = canvas.View()->mapToScene(
      canvas.View()->viewport()->rect().center());
  // centerOn scrolls in whole viewport pixels, so the
  // restored center lands within a couple of pixels of the
  // bookmarked one, not exactly on it.
  EXPECT_NEAR(center_after.x(), center_before.x(), 25.0);
  EXPECT_NEAR(center_after.y(), center_before.y(), 25.0);
  EXPECT_DOUBLE_EQ(canvas.View()->transform().m11(), scale_before);
}

// U6b: probing a via point lists the via and its net (and
// the wire under it), most-specific first.
TEST(LayoutView, ProbeListsViaAndNetAtViaPoint) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterRouteSummaryCommand(registry, kRouteSummaryPayload, true);
  view.RefreshRoute();
  ASSERT_TRUE(view.Route().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.show();
  QApplication::processEvents();
  canvas.Refresh();
  const std::vector<LayoutProbeEntry> entries =
      canvas.ProbeAt(QPointF(400, 100));
  bool saw_via = false;
  bool saw_wire = false;
  for (const LayoutProbeEntry& entry : entries) {
    if (entry.kind == "via" && entry.net == "clk") saw_via = true;
    if (entry.kind == "wire" && entry.net == "clk") saw_wire = true;
  }
  EXPECT_TRUE(saw_via);
  EXPECT_TRUE(saw_wire);
  ASSERT_FALSE(entries.empty());
  // The via is the most specific object at the point.
  EXPECT_EQ(entries.front().kind, "via");
}

// U6b: depth 0 shows the top structure's shapes only (2
// boundaries + 1 path); depth 1 and up show the full
// flatten (6 polygons).
TEST(LayoutView, DepthZeroShowsTopStructureOnly) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterGdsSummaryCommand(registry, kGdsSummaryPayload, true, nullptr);
  context.gds.written = true;
  context.gds.path = "clk_top.gds";
  context.gds.size_bytes = 4321;
  view.RefreshGds();
  ASSERT_TRUE(view.Gds().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.SetSource(LayoutView::Source::kGds);
  canvas.SetDepth(0);
  canvas.Refresh();
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas.Scene())
                .size(),
            3u);
  canvas.SetDepth(1);
  canvas.Refresh();
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas.Scene())
                .size(),
            6u);
}

// U6b: back/forward walk the navigation history: a zoom
// then Back restores the fitted transform, Forward re-applies
// the zoom.
TEST(LayoutView, HistoryBackRestoresTransform) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterRouteSummaryCommand(registry, kRouteSummaryPayload, true);
  view.RefreshRoute();
  ASSERT_TRUE(view.Route().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.show();
  QApplication::processEvents();
  canvas.Refresh();
  QApplication::processEvents();
  const double fitted = canvas.View()->transform().m11();
  EXPECT_FALSE(canvas.CanGoBack());
  EXPECT_FALSE(canvas.CanGoForward());
  canvas.ZoomToBox(QRectF(0, -5000, 2500, 2500));
  const double zoomed = canvas.View()->transform().m11();
  EXPECT_GT(zoomed, fitted);
  EXPECT_TRUE(canvas.CanGoBack());
  EXPECT_FALSE(canvas.CanGoForward());
  canvas.GoBack();
  EXPECT_DOUBLE_EQ(canvas.View()->transform().m11(), fitted);
  EXPECT_FALSE(canvas.CanGoBack());
  EXPECT_TRUE(canvas.CanGoForward());
  canvas.GoForward();
  EXPECT_DOUBLE_EQ(canvas.View()->transform().m11(), zoomed);
}

// U6b: the minimap shows the visible viewport as a rect
// inside the die: after zooming to a quarter of the die,
// the rect is smaller than the scene and covers the zoomed
// box's center.
TEST(LayoutView, MinimapShowsViewportRect) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterRouteSummaryCommand(registry, kRouteSummaryPayload, true);
  view.RefreshRoute();
  ASSERT_TRUE(view.Route().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.show();
  QApplication::processEvents();
  canvas.Refresh();
  QApplication::processEvents();
  canvas.ZoomToBox(QRectF(0, -5000, 2500, 2500));
  const QRectF viewport = canvas.MinimapViewportRect();
  const QRectF scene = canvas.Scene()->sceneRect();
  EXPECT_FALSE(viewport.isNull());
  EXPECT_TRUE(viewport.contains(QPointF(1250, -3750)));
  // The zoomed view shows a strict subset of the scene: it
  // cannot cover the whole scene, and at least one axis is
  // zoomed in. Which axis depends on the viewport aspect:
  // fitInView is limited by one side of the square box, so
  // the other side shows extra context and may exceed the
  // scene on that axis alone.
  EXPECT_FALSE(viewport.contains(scene));
  EXPECT_TRUE(viewport.width() < scene.width() ||
              viewport.height() < scene.height());
}

// U6b: moving the mouse over the canvas fires the cursor
// callback with the DBU position under the cursor.
TEST(LayoutView, CursorCallbackFiresWithDbuCoords) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterRouteSummaryCommand(registry, kRouteSummaryPayload, true);
  view.RefreshRoute();
  ASSERT_TRUE(view.Route().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.show();
  QApplication::processEvents();
  canvas.Refresh();
  QApplication::processEvents();
  int seen_x = 0;
  int seen_y = 0;
  bool fired = false;
  canvas.SetCursorCallback([&](int x, int y) {
    seen_x = x;
    seen_y = y;
    fired = true;
  });
  auto* viewport = canvas.View()->viewport();
  // Move over the die center: map it to viewport coordinates
  // rather than assuming the fit centers it exactly, since
  // fitInView's scrollbar rounding shifts the center by up
  // to a viewport pixel. The tolerance is about two viewport
  // pixels at the fit scale (one pixel of quantization in
  // each mapping direction).
  const QPoint center =
      canvas.View()->mapFromScene(QPointF(2500, -2500));
  QMouseEvent move(QEvent::MouseMove, QPointF(center), Qt::NoButton,
                   Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(viewport, &move);
  EXPECT_TRUE(fired);
  EXPECT_NEAR(seen_x, 2500, 20);
  EXPECT_NEAR(seen_y, 2500, 20);
}

// U6b: a wheel event on the viewport zooms the canvas (U6a
// installed the handler on the view, where wheel events
// never arrive, so wheel zoom never worked).
TEST(LayoutView, WheelZoomOnViewportChangesScale) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterRouteSummaryCommand(registry, kRouteSummaryPayload, true);
  view.RefreshRoute();
  ASSERT_TRUE(view.Route().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.show();
  QApplication::processEvents();
  canvas.Refresh();
  QApplication::processEvents();
  const double before = canvas.View()->transform().m11();
  auto* viewport = canvas.View()->viewport();
  const QPointF center(viewport->rect().center());
  QWheelEvent wheel(center, center, QPoint(0, 0), QPoint(0, 120),
                    Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase,
                    false);
  QApplication::sendEvent(viewport, &wheel);
  // Scrolling up zooms in.
  EXPECT_GT(canvas.View()->transform().m11(), before);
}

// U6c: the congestion overlay bins are one per routing layer
// from the route model, with the measured demand against
// capacity. (The route model carries per-layer sums only;
// there is no per-gcell congestion in EOS.)
TEST(LayoutView, CongestionBinsEqualRouteLayers) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterRouteSummaryCommand(registry, kRouteSummaryPayload, true);
  view.RefreshRoute();
  ASSERT_TRUE(view.Route().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  const std::vector<LayoutCongestionBin> bins = canvas.CongestionBins();
  ASSERT_EQ(bins.size(), 2u);
  EXPECT_EQ(bins[0].layer, "em1");
  EXPECT_EQ(bins[0].capacity, 100);
  EXPECT_EQ(bins[0].usage, 40);
  EXPECT_EQ(bins[0].overflow, 0);
  EXPECT_DOUBLE_EQ(bins[0].ratio, 0.4);
  EXPECT_EQ(bins[1].layer, "em2");
  EXPECT_EQ(bins[1].capacity, 100);
  EXPECT_EQ(bins[1].usage, 30);
  EXPECT_EQ(bins[1].overflow, 0);
  EXPECT_DOUBLE_EQ(bins[1].ratio, 0.3);
  // No route model, no bins.
  CommandRegistry empty_registry;
  CommandContext empty_context;
  SessionView empty_view(empty_registry, empty_context);
  LayoutLayerModel empty_layers = LayoutLayersFor(empty_view);
  LayoutView empty_canvas(empty_view, empty_layers);
  EXPECT_TRUE(empty_canvas.CongestionBins().empty());
}

// U6c: selecting a congestion layer tints the die with that
// layer's utilization and the legend carries its numbers; an
// unknown layer is rejected and Off clears the tint.
TEST(LayoutView, CongestionSelectorTintsSelectedLayer) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterRouteSummaryCommand(registry, kRouteSummaryPayload, true);
  view.RefreshRoute();
  ASSERT_TRUE(view.Route().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.Refresh();
  auto tint_count = [&canvas]() {
    std::size_t count = 0;
    for (const QGraphicsItem* item : canvas.Scene()->items()) {
      if (item->data(Qt::UserRole).toString() == "congestion-tint") {
        ++count;
      }
    }
    return count;
  };
  EXPECT_EQ(canvas.CongestionLayer(), "");
  EXPECT_EQ(canvas.CongestionLegendText(),
            "Congestion: off (select a layer to tint the die by "
            "utilization)");
  EXPECT_EQ(tint_count(), 0u);
  ASSERT_TRUE(canvas.SetCongestionLayer("em1"));
  EXPECT_EQ(canvas.CongestionLayer(), "em1");
  EXPECT_EQ(canvas.CongestionLegendText(),
            "Congestion em1: 40/100 (40.0%), overflow 0");
  EXPECT_EQ(tint_count(), 1u);
  EXPECT_FALSE(canvas.SetCongestionLayer("em9"));
  EXPECT_EQ(canvas.CongestionLayer(), "em1");
  EXPECT_EQ(tint_count(), 1u);
  ASSERT_TRUE(canvas.SetCongestionLayer(""));
  EXPECT_EQ(canvas.CongestionLayer(), "");
  EXPECT_EQ(tint_count(), 0u);
}

// U6c: the marker overlay draws one marker per located DRC
// violation, gated on its family's Verification row.
// NOTE: the DRC and LVS markers are judged on their separate
// intree fixtures, not one combined payload: the signoff
// parser's header guard caps at 15 keys while the producer
// emits 16 whenever lvs_source=intree, so a both-intree
// payload does not parse (pre-existing defect, see the U6c
// build notes; the one-line fix is a separate unit).
TEST(LayoutView, MarkersShowLocatedDrcViolations) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterRouteSummaryCommand(registry, kRouteSummaryPayload, true);
  view.RefreshRoute();
  RegisterSignoffCommand(registry, kSignoffIntreePayload, true);
  view.RefreshSignoff();
  ASSERT_TRUE(view.Signoff().Loaded());
  ASSERT_EQ(view.Signoff().DrcViolationList().size(), 1u);
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.Refresh();
  EXPECT_EQ(canvas.MarkerItemCount(), 1u);
  EXPECT_EQ(canvas.MarkerItemCount(),
            view.Signoff().DrcViolationList().size() +
                view.Signoff().LvsMismatchList().size());
  layers.SetVisible("Verification", "metal1.width", false);
  canvas.Refresh();
  EXPECT_EQ(canvas.MarkerItemCount(), 0u);
  layers.AllVisible();
  canvas.Refresh();
  EXPECT_EQ(canvas.MarkerItemCount(), 1u);
}

// U6c: the marker overlay draws one marker per located LVS
// mismatch, gated on the "lvs" Verification row.
TEST(LayoutView, MarkersShowLocatedLvsMismatches) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterRouteSummaryCommand(registry, kRouteSummaryPayload, true);
  view.RefreshRoute();
  RegisterSignoffCommand(registry, kSignoffLvsIntreePayload, true);
  view.RefreshSignoff();
  ASSERT_TRUE(view.Signoff().Loaded());
  ASSERT_EQ(view.Signoff().LvsMismatchList().size(), 2u);
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.Refresh();
  EXPECT_EQ(canvas.MarkerItemCount(), 2u);
  EXPECT_EQ(canvas.MarkerItemCount(),
            view.Signoff().DrcViolationList().size() +
                view.Signoff().LvsMismatchList().size());
  layers.SetVisible("Verification", "lvs", false);
  canvas.Refresh();
  EXPECT_EQ(canvas.MarkerItemCount(), 0u);
  layers.AllVisible();
  canvas.Refresh();
  EXPECT_EQ(canvas.MarkerItemCount(), 2u);
}

// U6c: clicking a marker publishes the mismatch's region
// selection with its exact bbox (driven through the
// viewport, like the cursor test).
TEST(LayoutView, MarkerClickPublishesRegion) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterRouteSummaryCommand(registry, kRouteSummaryPayload, true);
  view.RefreshRoute();
  RegisterSignoffCommand(registry, kSignoffLvsIntreePayload, true);
  view.RefreshSignoff();
  ASSERT_TRUE(view.Signoff().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.show();
  QApplication::processEvents();
  canvas.Refresh();
  QApplication::processEvents();
  auto* viewport = canvas.View()->viewport();
  // The open mismatch bbox is 100,200,300,400 DBU; its
  // center maps to the scene point (200,-300).
  const QPoint at =
      canvas.View()->mapFromScene(QPointF(200, -300));
  QMouseEvent press(QEvent::MouseButtonPress, QPointF(at),
                   Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(viewport, &press);
  QMouseEvent release(QEvent::MouseButtonRelease, QPointF(at),
                     Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
  QApplication::sendEvent(viewport, &release);
  const Selection& selection = view.Selection().Current();
  EXPECT_EQ(selection.kind, Selection::Kind::kIssueRegion);
  EXPECT_EQ(selection.x1, 100);
  EXPECT_EQ(selection.y1, 200);
  EXPECT_EQ(selection.x2, 300);
  EXPECT_EQ(selection.y2, 400);
}

// U6c: density, IR drop, and antenna render their honest
// empty states when their data does not exist (the report
// source fixture carries no antenna family).
TEST(LayoutView, DensityIrAndAntennaEmptyStates) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterSignoffCommand(registry, kSignoffPayload, true);
  view.RefreshSignoff();
  ASSERT_TRUE(view.Signoff().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  EXPECT_EQ(canvas.DensityText(),
            "Density: no window-density data (EOS computes no "
            "window density)");
  EXPECT_EQ(canvas.IrText(),
            "IR drop: no rail-analysis engine (no IR data)");
  EXPECT_EQ(canvas.AntennaText(),
            "Antenna: no antenna family in the signoff payload");
  EXPECT_EQ(canvas.MarkerItemCount(), 0u);
}

// U6c: an antenna family in the signoff payload renders its
// located violation as an antenna marker instead of the
// empty state.
TEST(LayoutView, AntennaFamilyRendersMarkers) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterRouteSummaryCommand(registry, kRouteSummaryPayload, true);
  view.RefreshRoute();
  RegisterSignoffCommand(registry, kSignoffAntennaPayload, true);
  view.RefreshSignoff();
  ASSERT_TRUE(view.Signoff().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  canvas.Refresh();
  EXPECT_EQ(canvas.AntennaText(),
            "Antenna: 1 violation(s), 1 located marker(s)");
  EXPECT_EQ(canvas.MarkerItemCount(), 1u);
  std::size_t antenna_markers = 0;
  for (const QGraphicsItem* item : canvas.Scene()->items()) {
    if (item->data(Qt::UserRole).toString() == "antenna-marker") {
      ++antenna_markers;
    }
  }
  // One rect plus two cross lines carry the kind.
  EXPECT_EQ(antenna_markers, 3u);
}

// U6c: the compare panel's mode label, loaded-databases
// strip, and ECO diff empty state, on a loaded session and
// on an empty one.
TEST(LayoutView, ModeDatabasesAndEcoDiff) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  RegisterRouteSummaryCommand(registry, kRouteSummaryPayload, true);
  view.RefreshRoute();
  RegisterGdsSummaryCommand(registry, kGdsSummaryPayload, true,
                            nullptr);
  context.gds.written = true;
  context.gds.path = "clk_top.gds";
  context.gds.size_bytes = 4321;
  view.RefreshGds();
  RegisterExtractSummaryCommand(registry, kExtractSummaryPayload,
                                true);
  view.RefreshExtract();
  ASSERT_TRUE(view.Route().Loaded());
  ASSERT_TRUE(view.Gds().Loaded());
  ASSERT_TRUE(view.Extract().Loaded());
  LayoutLayerModel layers = LayoutLayersFor(view);
  LayoutView canvas(view, layers);
  EXPECT_EQ(canvas.ModeText(), "Mode: read-only");
  EXPECT_EQ(canvas.DatabasesText(),
            "Databases: DEF loaded | GDS clk_top.gds | SPEF "
            "clk_top.spef | Liberty tt");
  EXPECT_EQ(canvas.EcoDiffText(),
            "ECO diff: no comparison loaded (geometric diff "
            "needs two live databases; restore replaces the "
            "single live DB)");
  CommandRegistry empty_registry;
  CommandContext empty_context;
  SessionView empty_view(empty_registry, empty_context);
  LayoutLayerModel empty_layers = LayoutLayersFor(empty_view);
  LayoutView empty_canvas(empty_view, empty_layers);
  EXPECT_EQ(empty_canvas.ModeText(), "Mode: read-only");
  EXPECT_EQ(empty_canvas.DatabasesText(),
            "Databases: DEF not loaded | GDS not exported | SPEF "
            "not written | Liberty none");
  EXPECT_EQ(empty_canvas.EcoDiffText(), canvas.EcoDiffText());
}

// U6a: the palette widget shows the demo session's rows,
// filters by name, applies presets through the combo, clears
// the preset on a manual eye toggle, and solos one row.
TEST(LayerPaletteView, RowsFilterPresetsAndSolo) {
  OutlineTestApp();
  LayoutDemoModels models;
  LayoutLayerModel layers = models.Layers();
  LayerPaletteView palette(layers);
  palette.show();
  QApplication::processEvents();
  palette.Refresh();
  QApplication::processEvents();
  EXPECT_EQ(palette.RowCount(), 28);
  EXPECT_EQ(palette.CurrentPreset(), "");
  EXPECT_EQ(palette.EntryLayerText(), "Entry layer: (none)");
  palette.SetFilter("em1");
  EXPECT_EQ(palette.RowCount(), 2);
  palette.SetFilter("");
  EXPECT_EQ(palette.RowCount(), 28);
  palette.ApplyPreset("floorplan");
  EXPECT_EQ(palette.CurrentPreset(), "floorplan");
  EXPECT_FALSE(palette.RowVisible("BEOL", "em1"));
  EXPECT_TRUE(palette.RowVisible("Floorplan+Annotation", "die"));
  EXPECT_FALSE(palette.RowVisible("Floorplan+Annotation", "instances"));
  palette.SetRowVisible("BEOL", "em1", true);
  EXPECT_EQ(palette.CurrentPreset(), "");
  EXPECT_TRUE(palette.RowVisible("BEOL", "em1"));
  palette.SoloRow("BEOL", "em2");
  EXPECT_TRUE(palette.RowVisible("BEOL", "em2"));
  EXPECT_FALSE(palette.RowVisible("BEOL", "em1"));
  EXPECT_FALSE(palette.RowVisible("Floorplan+Annotation", "die"));
  ASSERT_TRUE(layers.SetEntryLayer("em2"));
  palette.Refresh();
  EXPECT_EQ(palette.EntryLayerText(), "Entry layer: em2");
}

TEST(PhysicalView, ShowsFloorplanWhenFloorplanStageChosen) {
  CenterViewFixture fixture;
  RegisterFloorplanCommand(fixture.registry, kFloorplanPayload, true);
  fixture.view.RefreshFloorplan();
  ASSERT_TRUE(fixture.view.Floorplan().Loaded());
  PhysicalView center(fixture.view);
  center.Refresh();
  EXPECT_FALSE(center.ShowingPhysical());
  // A successful floorplan dispatch chooses the floorplan
  // stage: the center shows the canvas, and the floorplan
  // preset applies.
  fixture.view.ShowFloorplan(true);
  center.Refresh();
  center.ApplyStagePreset();
  EXPECT_TRUE(center.ShowingPhysical());
  EXPECT_EQ(center.Preset(), "floorplan");
  EXPECT_EQ(center.Layout()->ViewSource(), LayoutView::Source::kRouted);
  // The canvas renders the die outline: a white 2px rect
  // over the die rectangle.
  bool die_found = false;
  for (const QGraphicsRectItem* rect :
       OutlineSceneItems<QGraphicsRectItem>(center.Layout()->Scene())) {
    if (rect->pen().color() == Qt::white &&
        rect->pen().widthF() == 2 &&
        OutlineRectNear(rect->rect(), QRectF(0, -5000, 5000, 5000))) {
      die_found = true;
    }
  }
  EXPECT_TRUE(die_found);
  // Hierarchy navigation clears the stage: the center shows
  // the hierarchy views again.
  fixture.view.ShowFloorplan(false);
  center.Refresh();
  EXPECT_FALSE(center.ShowingPhysical());
}

// F6: the center shows the routing canvas when the route
// stage is chosen: the die outline, one polygon per wire
// segment, and one square per via.
TEST(PhysicalView, ShowsRouteWhenRouteStageChosen) {
  CenterViewFixture fixture;
  RegisterRouteSummaryCommand(fixture.registry, kRouteSummaryPayload, true);
  fixture.view.RefreshRoute();
  ASSERT_TRUE(fixture.view.Route().Loaded());
  PhysicalView center(fixture.view);
  center.Refresh();
  EXPECT_FALSE(center.ShowingPhysical());
  // A successful route dispatch chooses the route stage: the
  // center shows the canvas, and the routed preset applies.
  fixture.view.ShowRoute(true);
  center.Refresh();
  center.ApplyStagePreset();
  EXPECT_TRUE(center.ShowingPhysical());
  EXPECT_EQ(center.Preset(), "routed");
  EXPECT_EQ(center.Layout()->ViewSource(), LayoutView::Source::kRouted);
  // The canvas renders the die outline: a white 2px rect
  // over the die rectangle.
  bool die_found = false;
  for (const QGraphicsRectItem* rect :
       OutlineSceneItems<QGraphicsRectItem>(center.Layout()->Scene())) {
    if (rect->pen().color() == Qt::white &&
        rect->pen().widthF() == 2 &&
        OutlineRectNear(rect->rect(), QRectF(0, -5000, 5000, 5000))) {
      die_found = true;
    }
  }
  EXPECT_TRUE(die_found);
  // One polygon per wire segment (2 in the fixture payload),
  // and one via square (a 25 by 25 rect: one two-hundredth
  // of the 5000 die height).
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(
                center.Layout()->Scene())
                .size(),
            2u);
  std::size_t vias = 0;
  for (const QGraphicsRectItem* rect :
       OutlineSceneItems<QGraphicsRectItem>(center.Layout()->Scene())) {
    if (std::abs(rect->rect().width() - 25) < 0.01 &&
        std::abs(rect->rect().height() - 25) < 0.01) {
      ++vias;
    }
  }
  EXPECT_EQ(vias, 1u);
  // Hierarchy navigation clears the stage: the center shows
  // the hierarchy views again.
  fixture.view.ShowRoute(false);
  center.Refresh();
  EXPECT_FALSE(center.ShowingPhysical());
}

// F8: the center shows the GDS canvas when the GDS stage
// is chosen: one polygon per flattened boundary and one
// polyline per flattened path. The GDS page wins over the
// route page when both stages are chosen and both models
// are loaded (the later stage takes the center).
TEST(PhysicalView, ShowsGdsWhenGdsStageChosen) {
  CenterViewFixture fixture;
  RegisterRouteSummaryCommand(fixture.registry, kRouteSummaryPayload,
                              true);
  RegisterFinishSummaryCommand(fixture.registry,
                               kFinishSummaryPayload, true);
  int gds_calls = 0;
  RegisterGdsSummaryCommand(fixture.registry, kGdsSummaryPayload,
                            true, &gds_calls);
  fixture.view.RefreshRoute();
  fixture.context.gds.written = true;
  fixture.context.gds.path = "clk_top.gds";
  fixture.context.gds.size_bytes = 4321;
  fixture.view.RefreshGds();
  ASSERT_TRUE(fixture.view.Route().Loaded());
  ASSERT_TRUE(fixture.view.Gds().Loaded());
  PhysicalView center(fixture.view);
  center.Refresh();
  EXPECT_FALSE(center.ShowingPhysical());
  // Both stages chosen: the GDS canvas wins over route, and
  // the gds preset applies with the GDS source.
  fixture.view.ShowRoute(true);
  fixture.view.ShowGds(true);
  center.Refresh();
  center.ApplyStagePreset();
  EXPECT_TRUE(center.ShowingPhysical());
  EXPECT_EQ(center.Preset(), "gds");
  EXPECT_EQ(center.Layout()->ViewSource(), LayoutView::Source::kGds);
  // Five flattened boundaries and one flattened path, each
  // drawn as one polygon item.
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(
                center.Layout()->Scene())
                .size(),
            6u);
  // Hierarchy navigation clears the GDS stage: the route
  // stage still shows, and its preset applies on the next
  // navigation.
  fixture.view.ShowGds(false);
  center.Refresh();
  center.ApplyStagePreset();
  EXPECT_TRUE(center.ShowingPhysical());
  EXPECT_EQ(center.Preset(), "routed");
  EXPECT_EQ(center.Layout()->ViewSource(), LayoutView::Source::kRouted);
}

// F8: hiding a palette row hides its geometry on the
// canvas: the em1 row carries four of the six polygons, the
// via1 row one, the em2 row one.
TEST(PhysicalView, PaletteRowHidesGdsGeometry) {
  CenterViewFixture fixture;
  RegisterFinishSummaryCommand(fixture.registry,
                               kFinishSummaryPayload, true);
  int gds_calls = 0;
  RegisterGdsSummaryCommand(fixture.registry, kGdsSummaryPayload,
                            true, &gds_calls);
  fixture.view.RefreshFinish();
  fixture.context.gds.written = true;
  fixture.context.gds.path = "clk_top.gds";
  fixture.context.gds.size_bytes = 4321;
  fixture.view.RefreshGds();
  PhysicalView center(fixture.view);
  fixture.view.ShowGds(true);
  center.Refresh();
  center.ApplyStagePreset();
  ASSERT_EQ(center.Preset(), "gds");
  LayerPaletteView* palette = center.Palette();
  LayoutView* canvas = center.Layout();
  ASSERT_NE(palette, nullptr);
  ASSERT_NE(canvas, nullptr);
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas->Scene())
                .size(),
            6u);
  palette->SetRowVisible("BEOL", "em1", false);
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas->Scene())
                .size(),
            2u);
  palette->SetRowVisible("BEOL", "via1", false);
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas->Scene())
                .size(),
            1u);
  palette->SetRowVisible("BEOL", "em1", true);
  palette->SetRowVisible("BEOL", "via1", true);
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas->Scene())
                .size(),
            6u);
}

// F6: hiding a palette row hides its segments and its via
// squares on the canvas.
TEST(PhysicalView, PaletteRowHidesRouteSegments) {
  CenterViewFixture fixture;
  RegisterRouteSummaryCommand(fixture.registry, kRouteSummaryPayload, true);
  fixture.view.RefreshRoute();
  PhysicalView center(fixture.view);
  fixture.view.ShowRoute(true);
  center.Refresh();
  center.ApplyStagePreset();
  ASSERT_EQ(center.Preset(), "routed");
  LayerPaletteView* palette = center.Palette();
  LayoutView* canvas = center.Layout();
  ASSERT_NE(palette, nullptr);
  ASSERT_NE(canvas, nullptr);
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas->Scene())
                .size(),
            2u);
  palette->SetRowVisible("BEOL", "em1", false);
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas->Scene())
                .size(),
            1u);
  palette->SetRowVisible("BEOL", "em2", false);
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas->Scene())
                .size(),
            0u);
  palette->SetRowVisible("BEOL", "em1", true);
  palette->SetRowVisible("BEOL", "em2", true);
  EXPECT_EQ(OutlineSceneItems<QGraphicsPolygonItem>(canvas->Scene())
                .size(),
            2u);
  // Die, core, one via square.
  EXPECT_EQ(OutlineSceneItems<QGraphicsRectItem>(canvas->Scene())
                .size(),
            3u);
  palette->SetRowVisible("BEOL", "via1", false);
  EXPECT_EQ(OutlineSceneItems<QGraphicsRectItem>(canvas->Scene())
                .size(),
            2u);
}

TEST(SchematicView, HighlightGateForwardsToSchematicOnlyWhenLeaf) {
  CenterViewFixture fixture;
  fixture.RefreshToLevel("top/u_mid/u_add");
  SchematicView center(fixture.view);
  center.show();
  QApplication::processEvents();
  center.Refresh();
  QApplication::processEvents();
  center.HighlightGate("add");
  // The adder gate is a generic box, so its highlight is the
  // blue outline on its rectangle, not a path.
  std::size_t blue = 0;
  for (const QGraphicsRectItem* rect :
       OutlineSceneItems<QGraphicsRectItem>(center.Schematic()->Scene())) {
    if (rect->pen().style() == Qt::NoPen) continue;
    if (std::abs(rect->rect().height() - 64) > 0.01) continue;
    if (rect->pen().color() == Qt::blue) {
      ++blue;
      EXPECT_EQ(rect->pen().widthF(), 2);
    }
  }
  EXPECT_EQ(blue, 1u);
  // At a non-leaf level the highlight is a no-op: the
  // schematic stays on its placeholder.
  fixture.RefreshToLevel("top");
  center.Refresh();
  center.HighlightGate("add");
  EXPECT_EQ(CenterPlaceholderText(center.Schematic()->Scene()),
            "No schematic for this level.");
}

// U11: the TimingModel reads the timing payload's
// per-endpoint slacks (the endpoints summary and its rows),
// and rejects a payload whose rows disagree with the
// summary, arrive before it, name an unknown scene, or
// claim more shown rows than the cap allows.
TEST(TimingModel, ParsesEndpointSlacks) {
  TimingModel model;
  const std::string payload =
      std::string(kTimingPayload) +
      "endpoints scene=func_tt check=setup total=2 shown=2 "
      "cap=100\n"
      "endpoint scene=func_tt check=setup pin=y1 slack=0.05\n"
      "endpoint scene=func_tt check=setup pin=y2 slack=0.05\n";
  ASSERT_TRUE(model.LoadPayload(payload));
  ASSERT_EQ(model.EndpointSummaries().size(), 1u);
  EXPECT_EQ(model.EndpointSummaries()[0].scene, "func_tt");
  EXPECT_EQ(model.EndpointSummaries()[0].check, "setup");
  EXPECT_EQ(model.EndpointSummaries()[0].total, 2u);
  EXPECT_EQ(model.EndpointSummaries()[0].shown, 2u);
  EXPECT_EQ(model.EndpointSummaries()[0].cap, 100u);
  ASSERT_EQ(model.Endpoints().size(), 2u);
  EXPECT_EQ(model.Endpoints()[0].pin, "y1");
  EXPECT_EQ(model.Endpoints()[0].slack, "0.05");
  EXPECT_EQ(model.Endpoints()[1].pin, "y2");
}

TEST(TimingModel, RejectsEndpointSlackDisagreements) {
  TimingModel model;
  // The row count disagrees with the summary's shown count.
  EXPECT_FALSE(model.LoadPayload(
      std::string(kTimingPayload) +
      "endpoints scene=func_tt check=setup total=2 shown=2 "
      "cap=100\n"
      "endpoint scene=func_tt check=setup pin=y1 slack=0.05\n"));
  // A row before its scene's summary.
  EXPECT_FALSE(model.LoadPayload(
      std::string(kTimingPayload) +
      "endpoint scene=func_tt check=setup pin=y1 slack=0.05\n"
      "endpoints scene=func_tt check=setup total=1 shown=1 "
      "cap=100\n"));
  // An unknown scene.
  EXPECT_FALSE(model.LoadPayload(
      std::string(kTimingPayload) +
      "endpoints scene=func_xx check=setup total=0 shown=0 "
      "cap=100\n"));
  // Shown rows beyond the cap.
  EXPECT_FALSE(model.LoadPayload(
      std::string(kTimingPayload) +
      "endpoints scene=func_tt check=setup total=3 shown=3 "
      "cap=2\n"
      "endpoint scene=func_tt check=setup pin=y1 slack=0.05\n"
      "endpoint scene=func_tt check=setup pin=y2 slack=0.05\n"
      "endpoint scene=func_tt check=setup pin=y3 slack=0.05\n"));
  // A row whose check disagrees with the summary's.
  EXPECT_FALSE(model.LoadPayload(
      std::string(kTimingPayload) +
      "endpoints scene=func_tt check=setup total=1 shown=1 "
      "cap=100\n"
      "endpoint scene=func_tt check=hold pin=y1 slack=0.05\n"));
}

// U11: a mapped-stage clock network whose sink nodes carry
// the per-sink insertion latency field. The producer emits
// "-" only (the 2026-12-06 ruling); the model also admits a
// numeric token, the field's future shape.
const char kClockNetworkLatencyPayload[] =
    "stage=mapped clocks=1\n"
    "clock name=clk generated=0 period=5 rise=0 fall=2.5 "
    "skew=0.1 source={clk} sinks=2 latency=- master=- "
    "modification=- tree=pins\n"
    "node clock=clk depth=0 kind=source name={clk} pin=- "
    "count=- generates=-\n"
    "node clock=clk depth=1 kind=sink name={u_a} pin=CK "
    "count=- generates=- latency=-\n"
    "node clock=clk depth=1 kind=sink name={u_b} pin=CK "
    "count=- generates=- latency=1.25\n";

TEST(ClockNetworkModel, ParsesNodeLatency) {
  ClockNetworkModel model;
  ASSERT_TRUE(model.LoadPayload(kClockNetworkLatencyPayload));
  ASSERT_EQ(model.clocks().size(), 1u);
  const auto& nodes = model.clocks()[0].nodes;
  ASSERT_EQ(nodes.size(), 3u);
  // The source node carries no latency key: the model
  // defaults it to the unavailable token.
  EXPECT_EQ(nodes[0].latency, "-");
  EXPECT_EQ(nodes[1].latency, "-");
  EXPECT_EQ(nodes[2].latency, "1.25");
  // A non-numeric, non-dash latency is not a payload.
  ClockNetworkModel broken;
  EXPECT_FALSE(broken.LoadPayload(
      "stage=mapped clocks=1\n"
      "clock name=clk generated=0 period=5 rise=0 fall=2.5 "
      "skew=0.1 source={clk} sinks=1 latency=- master=- "
      "modification=- tree=pins\n"
      "node clock=clk depth=1 kind=sink name={u_a} pin=CK "
      "count=- generates=- latency=soon\n"));
}

// U11: the two-scene timing payload the Timing Closure tab
// tests drive: func_tt violating (WNS -0.3), func_ss clean
// (WNS +0.1), each with its coverage, QoR groups, and
// endpoint slacks.
const char kTimingClosurePayload[] =
    "source=verilog scenes=2 revision=3\n"
    "clock name=vclk generated=0 period=1.25 rise=0 fall=0.625 "
    "attrs= skew=none sources={-}\n"
    "scene=func_tt mode=func corner=tt parasitics=estimate "
    "worst_slack_ns=-0.3 total_negative_slack_ns=0.5 "
    "worst_hold_slack_ns=0.45 total_negative_hold_slack_ns=0 "
    "max_transition_ns=0 max_transition_violations=0 "
    "max_capacitance_pf=0 max_capacitance_violations=0 "
    "max_fanout=0 max_fanout_violations=0\n"
    "scene=func_tt class=max_delay violator=u_b/D slack=-0.3 "
    "cost=0.5 weight=1 violations=2\n"
    "scene=func_tt class=min_delay violator=- slack=0.45 "
    "cost=0 weight=1 violations=0\n"
    "scene=func_tt class=max_transition violator=- limit=none "
    "weight=1 violations=0\n"
    "scene=func_tt class=max_capacitance violator=- limit=none "
    "weight=1 violations=0\n"
    "scene=func_tt class=max_fanout violator=- limit=none "
    "weight=1 violations=0\n"
    "path scene=func_tt check=setup endpoint=u_b/D "
    "startpoint=u_a/Q slack=-0.3 arrival=1.3 required=1\n"
    "path scene=func_tt check=setup endpoint=y2 "
    "startpoint=u_a/Q slack=-0.1 arrival=1.1 required=1.2\n"
    "path scene=func_tt check=hold endpoint=u_b/D "
    "startpoint=u_a/Q slack=0.45 arrival=0.5 required=0.05\n"
    "coverage scene=func_tt checks=4 tested=3 untested=1\n"
    "coverage scene=func_tt type=setup tested=2 untested=0 "
    "percent=100.0\n"
    "coverage scene=func_tt type=hold tested=1 untested=1 "
    "percent=50.0\n"
    "qor scene=func_tt setup_groups=1 hold_groups=1 "
    "union_tns=0.5 union_endpoints=2 every_group_tns=0.5 "
    "every_group_endpoints=2 hold_union_tns=0 "
    "hold_union_endpoints=0 hold_every_group_tns=0 "
    "hold_every_group_endpoints=0 cells=4 area=8 "
    "compile_cpu_s=0.01\n"
    "qor scene=func_tt group=vclk check=setup wns=-0.3 "
    "tns=0.5 violating_paths=2\n"
    "qor scene=func_tt group=vclk check=hold wns=0.45 tns=0 "
    "violating_paths=0\n"
    "qor scene=func_tt cell=AND2 count=4 area=8\n"
    "qor scene=func_tt drc=max_transition violations=0 "
    "worst_slack=none\n"
    "qor scene=func_tt drc=max_capacitance violations=0 "
    "worst_slack=none\n"
    "qor scene=func_tt drc=max_fanout violations=0 "
    "worst_slack=none\n"
    "endpoints scene=func_tt check=setup total=3 shown=3 "
    "cap=100\n"
    "endpoint scene=func_tt check=setup pin=u_b/D slack=-0.3\n"
    "endpoint scene=func_tt check=setup pin=y2 slack=-0.1\n"
    "endpoint scene=func_tt check=setup pin=y1 slack=0.05\n"
    "scene=func_tt waivers_unmatched={waive_a}\n"
    "scene=func_ss mode=func corner=ss parasitics=estimate "
    "worst_slack_ns=0.1 total_negative_slack_ns=0 "
    "worst_hold_slack_ns=0.2 total_negative_hold_slack_ns=0 "
    "max_transition_ns=0 max_transition_violations=0 "
    "max_capacitance_pf=0 max_capacitance_violations=0 "
    "max_fanout=0 max_fanout_violations=0\n"
    "scene=func_ss class=max_delay violator=- slack=0.1 "
    "cost=0 weight=1 violations=0\n"
    "scene=func_ss class=min_delay violator=- slack=0.2 "
    "cost=0 weight=1 violations=0\n"
    "scene=func_ss class=max_transition violator=- limit=none "
    "weight=1 violations=0\n"
    "scene=func_ss class=max_capacitance violator=- limit=none "
    "weight=1 violations=0\n"
    "scene=func_ss class=max_fanout violator=- limit=none "
    "weight=1 violations=0\n"
    "path scene=func_ss check=setup endpoint=y1 startpoint=a "
    "slack=0.1 arrival=1.15 required=1.25\n"
    "coverage scene=func_ss checks=2 tested=2 untested=0\n"
    "coverage scene=func_ss type=setup tested=1 untested=0 "
    "percent=100.0\n"
    "coverage scene=func_ss type=hold tested=1 untested=0 "
    "percent=100.0\n"
    "qor scene=func_ss setup_groups=1 hold_groups=1 "
    "union_tns=0 union_endpoints=0 every_group_tns=0 "
    "every_group_endpoints=0 hold_union_tns=0 "
    "hold_union_endpoints=0 hold_every_group_tns=0 "
    "hold_every_group_endpoints=0 cells=4 area=8 "
    "compile_cpu_s=0.02\n"
    "qor scene=func_ss group=vclk check=setup wns=0.1 tns=0 "
    "violating_paths=0\n"
    "qor scene=func_ss group=vclk check=hold wns=0.2 tns=0 "
    "violating_paths=0\n"
    "qor scene=func_ss cell=AND2 count=4 area=8\n"
    "qor scene=func_ss drc=max_transition violations=0 "
    "worst_slack=none\n"
    "qor scene=func_ss drc=max_capacitance violations=0 "
    "worst_slack=none\n"
    "qor scene=func_ss drc=max_fanout violations=0 "
    "worst_slack=none\n"
    "endpoints scene=func_ss check=setup total=2 shown=2 "
    "cap=100\n"
    "endpoint scene=func_ss check=setup pin=y1 slack=0.1\n"
    "endpoint scene=func_ss check=setup pin=y2 slack=0.3\n";

// U11: a session with a two-scene timing run, the latency
// clock network, and the CTS record loaded, for the Timing
// Closure tab tests.
struct TimingClosureFixture {
  CommandRegistry registry;
  CommandContext context;
  SessionView view;

  TimingClosureFixture() : view(registry, context) {
    OutlineTestApp();
    auto run_timing = registry.Register(
        "run_timing", "run_timing",
        [](CommandContext& ctx,
           const std::vector<std::string>&) {
          eos::analysis::SceneResult tt;
          tt.scenario.name = "func_tt";
          tt.scenario.mode = "func";
          tt.scenario.corner = "tt";
          eos::analysis::SceneResult ss;
          ss.scenario.name = "func_ss";
          ss.scenario.mode = "func";
          ss.scenario.corner = "ss";
          ctx.timing.last_results = {tt, ss};
          return CommandResult::Ok("");
        });
    EXPECT_TRUE(run_timing.ok());
    auto timing_summary = registry.Register(
        "timing_summary", "timing_summary",
        [](CommandContext&, const std::vector<std::string>&) {
          return CommandResult::Ok(
              std::string(kTimingClosurePayload));
        });
    EXPECT_TRUE(timing_summary.ok());
    RegisterClockNetworkCommand(registry,
                                kClockNetworkLatencyPayload, true);
    RegisterCtsSummaryCommand(registry, kCtsSummaryPayload,
                              true);
  }

  void Load() {
    ASSERT_TRUE(view.Dispatch("run_timing", {}).ok);
    view.RefreshTiming();
    view.RefreshClockNetwork();
    view.RefreshCts();
  }
};

// U11: the Timing Closure tab before anything runs: the
// honest empty states (no timing, no clock network), and
// the constraint-audit section already names the deferred
// exception reporting.
TEST(AnalysisWindow, TimingClosureEmptyStates) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  AnalysisWindow window(view);
  window.Refresh();
  EXPECT_EQ(window.TimingSceneCount(), 0);
  EXPECT_EQ(window.TimingScene(), "");
  EXPECT_NE(window.TimingKpiText().find("no timing results yet"),
            std::string::npos);
  EXPECT_NE(window.HistogramLabel().find("no timing results yet"),
            std::string::npos);
  EXPECT_TRUE(window.HistogramBuckets().empty());
  EXPECT_NE(window.ClockStageText().find("no clock network yet"),
            std::string::npos);
  EXPECT_EQ(window.ClockRowCount(), 0);
  EXPECT_EQ(window.SinkRowCount(), 0);
  EXPECT_EQ(window.GroupRowCount(), 0);
  EXPECT_EQ(window.PathRowCount(), 0);
  EXPECT_EQ(window.MatrixRowCount(), 0);
  EXPECT_NE(window.CoverageText().find(
                "Constraint exceptions: none reported."),
            std::string::npos);
  EXPECT_NE(window.CoverageText().find("report_exceptions"),
            std::string::npos);
}

// U11: the Timing Closure tab renders the selected scene's
// rows across every widget, and switching the scene
// re-renders every widget from the other scene's rows (the
// design's acceptance, asserted on the two fixture scenes).
// The histogram's bucket counts sum to the payload's shown
// endpoint count for the scene, and the matrix's cells are
// the TimingModel's scene set.
TEST(AnalysisWindow, TimingClosureRendersAndSwitchesScenes) {
  TimingClosureFixture fixture;
  fixture.Load();
  AnalysisWindow window(fixture.view);
  window.Refresh();
  window.ShowTiming();
  EXPECT_EQ(window.CurrentTab(), 1);
  ASSERT_EQ(window.TimingSceneCount(), 2);
  EXPECT_EQ(window.TimingScene(), "func_tt");
  // KPIs from the func_tt QoR.
  EXPECT_NE(window.TimingKpiText().find("WNS -0.3 ns"),
            std::string::npos);
  EXPECT_NE(window.TimingKpiText().find(
                "TNS 0.5 ns over 2 violating endpoints"),
            std::string::npos);
  EXPECT_NE(window.TimingKpiText().find("Hold WNS 0.45 ns"),
            std::string::npos);
  // The histogram: buckets over {-0.3, -0.1, 0.05}, labeled
  // with the payload's shown, total, and cap; the counts
  // sum to the shown endpoint count.
  EXPECT_EQ(window.HistogramLabel(),
            "Worst-endpoint slacks (setup), worst first: "
            "showing worst 3 of 3 endpoints (cap 100)");
  int bucket_sum = 0;
  for (int count : window.HistogramBuckets()) bucket_sum += count;
  EXPECT_EQ(bucket_sum, 3);
  ASSERT_EQ(window.HistogramBuckets().size(), 10u);
  EXPECT_EQ(window.HistogramBuckets()[0], 1);
  EXPECT_EQ(window.HistogramBuckets()[5], 1);
  EXPECT_EQ(window.HistogramBuckets()[9], 1);
  // The per-clock table: the clock network's period, sinks,
  // and skew, the CTS record's func_tt slack, and the
  // unavailable insertion latency.
  EXPECT_EQ(window.ClockStageText(), "Stage: mapped design");
  ASSERT_EQ(window.ClockRowCount(), 1);
  EXPECT_EQ(window.ClockCell(0, 0), "clk");
  EXPECT_EQ(window.ClockCell(0, 1), "5");
  EXPECT_EQ(window.ClockCell(0, 2), "2");
  EXPECT_EQ(window.ClockCell(0, 3), "0.1");
  EXPECT_EQ(window.ClockCell(0, 4), "1.25");
  // The fixture's two sinks carry "-" and a numeric token:
  // the cell names both, distinctly. (The producer emits
  // "-" only, so a real clock's cell reads "-" alone.)
  EXPECT_EQ(window.ClockCell(0, 5), "-, 1.25");
  // The sink table: one row per sink node, latency from the
  // payload ("-" under the ruling).
  ASSERT_EQ(window.SinkRowCount(), 2);
  EXPECT_EQ(window.SinkCell(0, 0), "clk");
  EXPECT_EQ(window.SinkCell(0, 1), "u_a");
  EXPECT_EQ(window.SinkCell(0, 2), "CK");
  EXPECT_EQ(window.SinkCell(0, 3), "-");
  EXPECT_EQ(window.SinkCell(1, 1), "u_b");
  // The path groups of func_tt.
  ASSERT_EQ(window.GroupRowCount(), 2);
  EXPECT_EQ(window.GroupCell(0, 0), "vclk");
  EXPECT_EQ(window.GroupCell(0, 1), "setup");
  EXPECT_EQ(window.GroupCell(0, 2), "-0.3");
  EXPECT_EQ(window.GroupCell(0, 3), "0.5");
  EXPECT_EQ(window.GroupCell(0, 4), "2");
  EXPECT_EQ(window.GroupCell(1, 1), "hold");
  // Coverage: totals, the per-type rows, the unmatched
  // waivers, and the exceptions empty state.
  EXPECT_NE(window.CoverageText().find(
                "Coverage: 4 checks, 3 tested, 1 untested"),
            std::string::npos);
  EXPECT_NE(window.CoverageText().find(
                "hold: 1 tested, 1 untested (50.0%)"),
            std::string::npos);
  EXPECT_NE(window.CoverageText().find(
                "Unmatched waivers: {waive_a}"),
            std::string::npos);
  EXPECT_NE(window.CoverageText().find(
                "Constraint exceptions: none reported."),
            std::string::npos);
  // The near-critical paths, setup and hold merged worst
  // first.
  ASSERT_EQ(window.PathRowCount(), 3);
  EXPECT_EQ(window.PathCell(0, 0), "setup");
  EXPECT_EQ(window.PathCell(0, 1), "u_b/D");
  EXPECT_EQ(window.PathCell(0, 3), "-0.3");
  EXPECT_EQ(window.PathCell(1, 1), "y2");
  EXPECT_EQ(window.PathCell(2, 0), "hold");
  // The matrix equals the TimingModel's scene set.
  ASSERT_EQ(window.MatrixRowCount(),
            static_cast<int>(fixture.view.Timing().Scenes().size()));
  EXPECT_EQ(window.MatrixCell(0, 0), "func_tt");
  EXPECT_EQ(window.MatrixCell(0, 1), "func");
  EXPECT_EQ(window.MatrixCell(0, 2), "tt");
  EXPECT_EQ(window.MatrixCell(0, 4), "-0.3");
  EXPECT_EQ(window.MatrixCell(0, 5), "0.45");
  EXPECT_EQ(window.MatrixCell(1, 0), "func_ss");
  EXPECT_EQ(window.MatrixCell(1, 2), "ss");
  EXPECT_EQ(window.MatrixCell(1, 4), "0.1");

  // Switching the scene re-renders every widget from
  // func_ss's rows.
  window.SelectTimingScene(1);
  EXPECT_EQ(window.TimingScene(), "func_ss");
  EXPECT_NE(window.TimingKpiText().find("WNS 0.1 ns"),
            std::string::npos);
  EXPECT_NE(window.TimingKpiText().find(
                "TNS 0 ns over 0 violating endpoints"),
            std::string::npos);
  EXPECT_EQ(window.HistogramLabel(),
            "Worst-endpoint slacks (setup), worst first: "
            "showing worst 2 of 2 endpoints (cap 100)");
  bucket_sum = 0;
  for (int count : window.HistogramBuckets()) bucket_sum += count;
  EXPECT_EQ(bucket_sum, 2);
  // The CTS record holds no func_ss slack for clk.
  EXPECT_EQ(window.ClockCell(0, 4), "-");
  ASSERT_EQ(window.GroupRowCount(), 2);
  EXPECT_EQ(window.GroupCell(0, 2), "0.1");
  EXPECT_EQ(window.GroupCell(0, 4), "0");
  EXPECT_NE(window.CoverageText().find(
                "Coverage: 2 checks, 2 tested, 0 untested"),
            std::string::npos);
  EXPECT_EQ(window.CoverageText().find("Unmatched waivers"),
            std::string::npos);
  ASSERT_EQ(window.PathRowCount(), 1);
  EXPECT_EQ(window.PathCell(0, 1), "y1");
  // Out-of-range selections are ignored.
  window.SelectTimingScene(7);
  EXPECT_EQ(window.TimingScene(), "func_ss");
}

// U11: activating a near-critical paths row runs the locate
// callback with the row's endpoint (the cross-probe to the
// Design window's schematic).
TEST(AnalysisWindow, TimingClosurePathRowLocatesEndpoint) {
  TimingClosureFixture fixture;
  fixture.Load();
  AnalysisWindow window(fixture.view);
  std::string located;
  window.SetLocateCallback(
      [&located](const std::string& endpoint) {
        located = endpoint;
      });
  window.Refresh();
  window.ActivatePathRow(0);
  EXPECT_EQ(located, "u_b/D");
  window.ActivatePathRow(99);
  EXPECT_EQ(located, "u_b/D");
}

// F7: the Timing tab appends the Extraction section from
// the record when the Extract model is loaded, and shows
// nothing extra when it is empty.
// F8, U10 re-pin: the Analysis window's Signoff tab
// carries the Finish and GDS export cards: each card shows
// its not-run-yet line before any run, and a recorded
// finish and export render their values in place of the
// lines (the PanelsView Signoff tab's sections, verbatim).
TEST(AnalysisWindow, SignoffCardsShowFinishAndGds) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterFinishSummaryCommand(registry, kFinishSummaryPayload,
                               true);
  int gds_calls = 0;
  RegisterGdsSummaryCommand(registry, kGdsSummaryPayload, true,
                            &gds_calls);
  CommandContext context;
  SessionView view(registry, context);
  AnalysisWindow bare(view);
  EXPECT_NE(bare.CardText("Finish")
                .find("(no finish run yet: run eos::finish "
                      "first)"),
            std::string::npos);
  EXPECT_NE(bare.CardText("GDS export")
                .find("(no GDS exported yet: run "
                      "eos::write_gds first)"),
            std::string::npos);
  view.RefreshFinish();
  context.gds.written = true;
  context.gds.path = "clk_top.gds";
  context.gds.size_bytes = 4321;
  view.RefreshGds();
  AnalysisWindow window(view);
  const std::string finish = window.CardText("Finish");
  EXPECT_NE(finish.find("fillers 12, grid shapes 0, metal "
                        "fills 0, pdn false"),
            std::string::npos);
  EXPECT_NE(window.CardText("GDS export")
                .find("GDS: clk_top.gds (4321 bytes), 2 "
                      "structures, 3 instances, library EOSMOCK"),
            std::string::npos);
  EXPECT_EQ(finish.find("(no finish run yet"), std::string::npos);
}

// F13 LVS engine, U10 re-pin: the Analysis window's LVS
// card renders the in-tree connectivity section (heading,
// verdict, counts, per-kind counts, mismatch rows) when the
// signoff record carries an lvs_run record.
TEST(AnalysisWindow, SignoffCardShowsIntreeLvsSection) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterSignoffCommand(registry, kSignoffLvsIntreePayload, true);
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshSignoff();
  AnalysisWindow window(view);
  const std::string text = window.CardText("LVS");
  EXPECT_NE(text.find("LVS (connectivity, in-tree): FAIL, 2 "
                      "mismatches, 185 nets compared, 612 pins "
                      "compared (live-database)"),
            std::string::npos);
  EXPECT_NE(text.find("  open: 1 mismatches"), std::string::npos);
  EXPECT_NE(text.find("  short: 1 mismatches"), std::string::npos);
  EXPECT_NE(text.find("  floating: 0 mismatches"),
            std::string::npos);
  EXPECT_NE(text.find("  open net=n_mid pin=u_cnt/_800_:CK "
                      "bbox 100,200,300,400"),
            std::string::npos);
  EXPECT_NE(text.find("  short net=n_a other_net=n_b layer=em2 "
                      "bbox 500,600,500,700"),
            std::string::npos);
  // The report shape's LVS rows are not rendered.
  EXPECT_EQ(text.find("classes equivalent"), std::string::npos);
}


// U10: a session whose run_timing records a result carrying
// the fixture's current WNS and whose timing_summary serves
// a payload built from the same WNS, so the session's
// timing key changes exactly when the WNS does.
struct AnalysisTimingFixture {
  CommandRegistry registry;
  CommandContext context;
  SessionView view;
  double wns = 0.05;

  AnalysisTimingFixture() : view(registry, context) {
    OutlineTestApp();
    auto run_timing = registry.Register(
        "run_timing", "run_timing",
        [this](CommandContext& ctx,
               const std::vector<std::string>&) {
          eos::analysis::SceneResult result;
          result.scenario.name = "func_tt";
          result.scenario.mode = "func";
          result.scenario.corner = "tt";
          eos::analysis::TimingMetric metric;
          metric.value = wns;
          metric.unit = "ns";
          result.metrics["wns"] = metric;
          ctx.timing.last_results = {result};
          return CommandResult::Ok("");
        });
    EXPECT_TRUE(run_timing.ok());
    auto timing_summary = registry.Register(
        "timing_summary", "timing_summary",
        [this](CommandContext&, const std::vector<std::string>&) {
          return CommandResult::Ok(TimingPayloadFor(wns));
        });
    EXPECT_TRUE(timing_summary.ok());
  }

  static std::string FormatNumber(double value) {
    std::ostringstream out;
    out << std::setprecision(10) << value;
    return out.str();
  }

  static std::string ReplaceAll(std::string text,
                                const std::string& from,
                                const std::string& to) {
    std::string::size_type at = 0;
    while ((at = text.find(from, at)) != std::string::npos) {
      text.replace(at, from.size(), to);
      at += to.size();
    }
    return text;
  }

  // The kTimingPayload shape with the WNS-dependent fields
  // substituted: worst slack, TNS, the setup violator, and
  // the setup path's slack.
  static std::string TimingPayloadFor(double wns_value) {
    const std::string w = FormatNumber(wns_value);
    const bool violating = wns_value < 0;
    const std::string tns =
        violating ? FormatNumber(-wns_value) : "0";
    std::string payload =
        "source=verilog scenes=1 revision=3\n"
        "clock name=vclk generated=0 period=1.25 rise=0 "
        "fall=0.625 attrs= skew=none sources={-}\n"
        "scene=func_tt mode=func corner=tt "
        "parasitics=estimate worst_slack_ns=@W@ "
        "total_negative_slack_ns=@T@ worst_hold_slack_ns=0.45 "
        "total_negative_hold_slack_ns=0 max_transition_ns=0 "
        "max_transition_violations=0 max_capacitance_pf=0 "
        "max_capacitance_violations=0 max_fanout=0 "
        "max_fanout_violations=0\n"
        "scene=func_tt class=max_delay violator=@V@ slack=@W@ "
        "cost=@T@ weight=1 violations=@N@\n"
        "scene=func_tt class=min_delay violator=- slack=0.45 "
        "cost=0 weight=1 violations=0\n"
        "scene=func_tt class=max_transition violator=- "
        "limit=none weight=1 violations=0\n"
        "scene=func_tt class=max_capacitance violator=- "
        "limit=none weight=1 violations=0\n"
        "scene=func_tt class=max_fanout violator=- "
        "limit=none weight=1 violations=0\n"
        "path scene=func_tt check=setup endpoint=y1 "
        "startpoint=a slack=@W@ arrival=1.2 required=1.25\n"
        "coverage scene=func_tt checks=4 tested=4 untested=0\n"
        "coverage scene=func_tt type=setup tested=2 "
        "untested=0 percent=100.0\n"
        "coverage scene=func_tt type=hold tested=2 untested=0 "
        "percent=100.0\n"
        "qor scene=func_tt setup_groups=1 hold_groups=1 "
        "union_tns=@T@ union_endpoints=@N@ every_group_tns=@T@ "
        "every_group_endpoints=@N@ hold_union_tns=0 "
        "hold_union_endpoints=0 hold_every_group_tns=0 "
        "hold_every_group_endpoints=0 cells=4 area=8 "
        "compile_cpu_s=0.01\n"
        "qor scene=func_tt group=vclk check=setup wns=@W@ "
        "tns=@T@ violating_paths=@N@\n"
        "qor scene=func_tt group=vclk check=hold wns=0.45 "
        "tns=0 violating_paths=0\n"
        "qor scene=func_tt cell=AND2 count=4 area=8\n"
        "qor scene=func_tt drc=max_transition violations=0 "
        "worst_slack=none\n"
        "qor scene=func_tt drc=max_capacitance violations=0 "
        "worst_slack=none\n"
        "qor scene=func_tt drc=max_fanout violations=0 "
        "worst_slack=none\n";
    payload = ReplaceAll(payload, "@W@", w);
    payload = ReplaceAll(payload, "@T@", tns);
    payload = ReplaceAll(payload, "@V@", violating ? "y1" : "-");
    payload = ReplaceAll(payload, "@N@", violating ? "1" : "0");
    return payload;
  }
};

// Finds a readiness row by domain in the Analysis window,
// for the U10 tests.
int AnalysisReadinessRow(const AnalysisWindow& analysis,
                         const std::string& domain) {
  for (int i = 0; i < analysis.ReadinessCount(); ++i) {
    if (analysis.ReadinessDomain(i) == domain) return i;
  }
  return -1;
}

// U10: the AnalysisModel's snapshots on an empty session:
// every step Pending, every data row "no data", the Power
// row "no engine", and no WNS history.
TEST(AnalysisModel, EmptySessionSnapshots) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  AnalysisModel model;
  const auto checklist = model.Checklist(view);
  ASSERT_EQ(checklist.size(), 12u);
  EXPECT_EQ(checklist[0].text, "Read: Pending");
  EXPECT_EQ(checklist[6].text, "CTS: Pending");
  EXPECT_EQ(checklist[11].text, "ECO: Pending");
  const auto readiness = model.Readiness(view);
  ASSERT_EQ(readiness.size(), 8u);
  EXPECT_EQ(readiness[0].domain, "Timing");
  EXPECT_EQ(readiness[0].state, "no data");
  EXPECT_EQ(readiness[1].domain, "DRC");
  EXPECT_EQ(readiness[1].state, "no data");
  EXPECT_EQ(readiness[7].domain, "Power");
  EXPECT_EQ(readiness[7].state, "no engine");
  const auto kpis = model.Kpis(view);
  ASSERT_FALSE(kpis.empty());
  EXPECT_EQ(kpis[0].label, "WNS");
  EXPECT_EQ(kpis[0].value, "no data");
  EXPECT_TRUE(model.WnsHistory().empty());
}

// U10 acceptance: the readiness matrix rows match the
// models: Timing clean iff every scene's WNS >= 0, DRC/LVS
// from the SignoffModel verdicts, Power "no engine"; the
// headline KPIs carry the same numbers.
TEST(AnalysisWindow, ReadinessAndKpisFollowModels) {
  AnalysisTimingFixture fixture;
  RegisterSignoffCommand(fixture.registry, kSignoffPayload,
                         true);
  MainWindow window(fixture.view);
  AnalysisWindow* analysis = window.OpenAnalysisWindow();
  ASSERT_TRUE(fixture.view.Dispatch("run_timing", {}).ok);
  window.Refresh();
  ASSERT_TRUE(fixture.view.Timing().Loaded());
  ASSERT_TRUE(fixture.view.Signoff().Loaded());
  const int timing = AnalysisReadinessRow(*analysis, "Timing");
  ASSERT_NE(timing, -1);
  EXPECT_EQ(analysis->ReadinessState(timing), "clean");
  EXPECT_EQ(analysis->ReadinessDetail(timing),
            "WNS 0.05 ns (scene func_tt)");
  const int drc = AnalysisReadinessRow(*analysis, "DRC");
  ASSERT_NE(drc, -1);
  EXPECT_EQ(analysis->ReadinessState(drc), "clean");
  const int lvs = AnalysisReadinessRow(*analysis, "LVS");
  ASSERT_NE(lvs, -1);
  EXPECT_EQ(analysis->ReadinessState(lvs), "failing");
  const int antenna =
      AnalysisReadinessRow(*analysis, "Antenna");
  ASSERT_NE(antenna, -1);
  EXPECT_EQ(analysis->ReadinessState(antenna), "clean");
  const int power = AnalysisReadinessRow(*analysis, "Power");
  ASSERT_NE(power, -1);
  EXPECT_EQ(analysis->ReadinessState(power), "no engine");
  EXPECT_NE(analysis->KpiText().find("WNS: 0.05 ns"),
            std::string::npos);
  // A violating run flips the Timing row.
  fixture.wns = -0.25;
  ASSERT_TRUE(fixture.view.Dispatch("run_timing", {}).ok);
  window.Refresh();
  EXPECT_EQ(analysis->ReadinessState(timing), "violating");
  EXPECT_EQ(analysis->ReadinessDetail(timing),
            "WNS -0.25 ns (scene func_tt)");
}

// U10 acceptance: the WNS history (the sparkline's points)
// gains one point per run_timing with a changed WNS, and no
// point for a re-run at the same WNS.
TEST(AnalysisWindow, WnsHistoryGainsOnePointPerChangedRun) {
  AnalysisTimingFixture fixture;
  MainWindow window(fixture.view);
  AnalysisWindow* analysis = window.OpenAnalysisWindow();
  EXPECT_EQ(analysis->WnsPointCount(), 0);
  ASSERT_TRUE(fixture.view.Dispatch("run_timing", {}).ok);
  window.Refresh();
  ASSERT_EQ(analysis->WnsPointCount(), 1);
  EXPECT_DOUBLE_EQ(analysis->WnsPoint(0), 0.05);
  ASSERT_TRUE(fixture.view.Dispatch("run_timing", {}).ok);
  window.Refresh();
  EXPECT_EQ(analysis->WnsPointCount(), 1);
  fixture.wns = -0.25;
  ASSERT_TRUE(fixture.view.Dispatch("run_timing", {}).ok);
  window.Refresh();
  ASSERT_EQ(analysis->WnsPointCount(), 2);
  EXPECT_DOUBLE_EQ(analysis->WnsPoint(1), -0.25);
}

// U10 acceptance: opening the Analysis window and
// dispatching from the Design window's console refreshes
// both windows (the refresh fan-out).
TEST(AnalysisWindow, DesignConsoleDispatchRefreshesBoth) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  AnalysisWindow* analysis = window.OpenAnalysisWindow();
  ASSERT_EQ(analysis->ChecklistCount(), 12);
  EXPECT_EQ(analysis->ChecklistText(1), "Elaborate: Pending");
  QLineEdit* entry = nullptr;
  for (QLineEdit* candidate : window.findChildren<QLineEdit*>()) {
    if (candidate->placeholderText() == "eos::elaborate") {
      entry = candidate;
    }
  }
  ASSERT_NE(entry, nullptr);
  entry->setText("eos::elaborate");
  QKeyEvent key_press(QEvent::KeyPress, Qt::Key_Return,
                      Qt::NoModifier);
  QApplication::sendEvent(entry, &key_press);
  EXPECT_EQ(fixture.view.ElaborateStep(), StepStatus::kDone);
  EXPECT_EQ(analysis->ChecklistText(1), "Elaborate: Done");
}

// U10: the Analysis window hides on close (the main
// window's semantics) and reopening returns the same window
// on the same session.
TEST(AnalysisWindow, HideOnCloseReopensSameWindow) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  AnalysisWindow* analysis = window.OpenAnalysisWindow();
  ASSERT_TRUE(analysis->isVisible());
  analysis->close();
  EXPECT_FALSE(analysis->isVisible());
  EXPECT_EQ(window.OpenAnalysisWindow(), analysis);
  EXPECT_TRUE(analysis->isVisible());
}

// U10: the Design window's stepper row is gone (no button
// carries a step text), and the Window menu carries the
// Analysis action that opens the window.
TEST(MainWindowFrame, NoStepperRowAndAnalysisMenuAction) {
  AutoNavView fixture;
  MainWindow window(fixture.view);
  window.Refresh();
  for (QPushButton* button :
       window.findChildren<QPushButton*>()) {
    const std::string text = button->text().toStdString();
    EXPECT_EQ(text.find(": Pending"), std::string::npos) << text;
    EXPECT_EQ(text.find(": Done"), std::string::npos) << text;
  }
  QAction* analysis_action =
      AutoNavActionWithText(window, "Analysis");
  ASSERT_NE(analysis_action, nullptr);
  EXPECT_EQ(window.Analysis(), nullptr);
  analysis_action->trigger();
  ASSERT_NE(window.Analysis(), nullptr);
  EXPECT_TRUE(window.Analysis()->isVisible());
}

// F7: the Timing rendering appends the Extraction section
// from the record when the Extract model is loaded, and
// shows nothing extra when it is empty. U1: the rendering
// moved to panel_text (the Timing Paths subwindow's
// transitional host renders it); the assertions are the
// pre-U1 tab's, unchanged.
TEST(PanelText, TimingAppendsExtractSection) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterExtractSummaryCommand(registry,
                                kExtractSummaryComparePayload, true);
  CommandContext context;
  SessionView view(registry, context);
  EXPECT_EQ(RenderExtractText(view.Extract()).find(
                "Extraction (post-route):"),
            std::string::npos);
  view.RefreshExtract();
  const std::string text = RenderTimingText(view.Timing()) +
                           RenderExtractText(view.Extract());
  EXPECT_NE(text.find("Extraction (post-route):"),
            std::string::npos);
  EXPECT_NE(text.find(" nets 185, RSEGs 4200, capacitance "
                      "nodes 2600, coupling segments 120"),
            std::string::npos);
  EXPECT_NE(text.find(" SPEF: clk_top.spef"), std::string::npos);
  EXPECT_NE(text.find(" model: eos_mock.rules"),
            std::string::npos);
  EXPECT_NE(text.find(" post-route estimated worst slack "
                      "(func_tt): 3.292352835 ns"),
            std::string::npos);
  EXPECT_NE(text.find(" func/tt: estimated 3.292352835 ns "
                      "(scene func_tt) vs extracted 3.105 ns "
                      "(scene func_tt_ext); hold 0.1642400105 "
                      "ns vs 0.15 ns"),
            std::string::npos);
}

// F1: the Results tab carries the mapped synthesis section from
// the synth_summary query, with the demo chain numbers.
// F1: the Results rendering carries the mapped synthesis
// section from the synth_summary query, with the demo chain
// numbers. U1: the rendering moved to panel_text (the
// Reports subwindow's transitional host renders it); the
// assertions are the pre-U1 tab's, unchanged.
TEST(PanelText, ResultsShowsMappedSynthesis) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterStatsCommand(registry, kStatsPayload, true);
  RegisterSummaryCommand(registry, kSummaryPayload, true);
  CommandContext context;
  FillPanelsContext(context);
  SessionView view(registry, context);
  view.RefreshPanels();
  const std::string text = RenderResultsText(view.Panels());
  EXPECT_NE(text.find("Mapped: target=area cells=4 worst slack=-0.35 ns, "
                      "TNS=-0.35 ns"),
            std::string::npos);
  EXPECT_NE(text.find("AND2: 3"), std::string::npos);
  EXPECT_NE(text.find("BUF: 1"), std::string::npos);
  EXPECT_NE(text.find("Loop: winner=classic iterations=1 cells=4 "
                      "worst slack=0.05 ns, TNS=0 ns"),
            std::string::npos);
  EXPECT_NE(text.find("AND2: 4"), std::string::npos);
  EXPECT_NE(text.find("Equivalence: equivalent"), std::string::npos);
}

// One issue on the leaf adder module (the PanelsView-era
// fixture for the leaf-locate test, kept verbatim).
const char kLeafIssuePayload[] =
    "checked=hierarchy resolution\n"
    "netlist=elaborated\n"
    "issue severity=warning code=unconnected_port module=adder "
    "path=top/u_mid/u_add target=add file= line=0 message=Port Y "
    "of cell add is unconnected\n";

// An issue on the leaf adder module, so locating its row
// must highlight its gate in the center schematic (U7: the
// PanelsView-era LocateIssue test, driven against the new
// IssuesView with identical assertions).
TEST(IssuesView, LocateElaborationIssueHighlightsGateInCenterSchematic) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  RegisterBlocksCommand(registry, nullptr);
  RegisterSchematicCommand(registry, nullptr);
  RegisterIssuesCommand(registry, kLeafIssuePayload, true);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshHierarchy();
  view.RefreshIssues();
  view.RefreshIssueList();
  ASSERT_EQ(view.IssueList().Rows().size(), 1u);
  IssuesView issues(view);
  std::string highlighted;
  issues.SetHighlightGateCallback(
      [&highlighted](const std::string& target) { highlighted = target; });
  bool refreshed = false;
  issues.SetActionCallback([&refreshed]() { refreshed = true; });
  issues.LocateRow(0);
  EXPECT_EQ(view.DiagramLevel(), "top/u_mid/u_add");
  EXPECT_TRUE(view.DiagramLevelIsLeaf());
  EXPECT_EQ(highlighted, "add");
  EXPECT_TRUE(refreshed);
}

// The same locate on a non-leaf level skips the highlight
// (U7: the PanelsView-era test, against the new view; the
// warning row of the issues fixture sits on top/u_mid).
TEST(IssuesView, LocateElaborationIssueSkipsHighlightForNonLeafLevel) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  RegisterBlocksCommand(registry, nullptr);
  RegisterSchematicCommand(registry, nullptr);
  RegisterIssuesCommand(registry, kIssuesPayload, true);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshHierarchy();
  view.RefreshIssues();
  view.RefreshIssueList();
  ASSERT_EQ(view.IssueList().Rows().size(), 3u);
  IssuesView issues(view);
  std::string highlighted;
  issues.SetHighlightGateCallback(
      [&highlighted](const std::string& target) { highlighted = target; });
  bool refreshed = false;
  issues.SetActionCallback([&refreshed]() { refreshed = true; });
  // Row 1 is the warning on path top/u_mid (the severity
  // sort puts the error first).
  issues.LocateRow(1);
  EXPECT_EQ(view.DiagramLevel(), "top/u_mid");
  EXPECT_FALSE(view.DiagramLevelIsLeaf());
  EXPECT_TRUE(highlighted.empty());
  EXPECT_TRUE(refreshed);
}

// U7: locating a DRC row publishes the violation's region
// selection with its exact bbox and fires the layout
// callback (not the schematic action callback).
TEST(IssuesView, LocateDrcRowPublishesRegionAndShowsLayout) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  RegisterIssuesCommand(registry, kIssuesPayload, true);
  RegisterSignoffCommand(registry, kSignoffIntreePayload, true);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshHierarchy();
  view.RefreshIssues();
  view.RefreshSignoff();
  view.RefreshIssueList();
  ASSERT_EQ(view.IssueList().Rows().size(), 4u);
  IssuesView issues(view);
  bool layout_shown = false;
  issues.SetLayoutCallback([&layout_shown]() { layout_shown = true; });
  bool action_fired = false;
  issues.SetActionCallback([&action_fired]() { action_fired = true; });
  // Row 1 is the DRC error (the elaboration error is row 0).
  issues.LocateRow(1);
  EXPECT_EQ(view.Selection().Current().kind,
            Selection::Kind::kIssueRegion);
  EXPECT_EQ(view.Selection().Current().net, "n_mid");
  EXPECT_EQ(view.Selection().Current().x1, 2985);
  EXPECT_EQ(view.Selection().Current().y1, 6900);
  EXPECT_EQ(view.Selection().Current().x2, 3015);
  EXPECT_EQ(view.Selection().Current().y2, 7100);
  EXPECT_TRUE(layout_shown);
  EXPECT_FALSE(action_fired);
}

// U7: locating an LVS row publishes the mismatch's region
// selection with its exact bbox.
TEST(IssuesView, LocateLvsRowPublishesRegionAndShowsLayout) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  RegisterIssuesCommand(registry, kIssuesPayload, true);
  RegisterSignoffCommand(registry, kSignoffLvsIntreePayload, true);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshHierarchy();
  view.RefreshIssues();
  view.RefreshSignoff();
  view.RefreshIssueList();
  ASSERT_EQ(view.IssueList().Rows().size(), 5u);
  IssuesView issues(view);
  bool layout_shown = false;
  issues.SetLayoutCallback([&layout_shown]() { layout_shown = true; });
  // Row 1 is the open mismatch (the elaboration error is row
  // 0, the short is row 2).
  issues.LocateRow(1);
  EXPECT_EQ(view.Selection().Current().kind,
            Selection::Kind::kIssueRegion);
  EXPECT_EQ(view.Selection().Current().net, "n_mid");
  EXPECT_EQ(view.Selection().Current().x1, 100);
  EXPECT_EQ(view.Selection().Current().y1, 200);
  EXPECT_EQ(view.Selection().Current().x2, 300);
  EXPECT_EQ(view.Selection().Current().y2, 400);
  EXPECT_TRUE(layout_shown);
  // Row 2 is the short on n_a.
  issues.LocateRow(2);
  EXPECT_EQ(view.Selection().Current().net, "n_a");
  EXPECT_EQ(view.Selection().Current().x1, 500);
  EXPECT_EQ(view.Selection().Current().y2, 700);
}

// U7: the severity filter hides rows by severity, and the
// header and tab label count the merged rows.
TEST(IssuesView, SeverityFilterHidesRowsAndCountsAreMerged) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  RegisterIssuesCommand(registry, kIssuesPayload, true);
  RegisterSignoffCommand(registry, kSignoffIntreePayload, true);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshHierarchy();
  view.RefreshIssues();
  view.RefreshSignoff();
  view.RefreshIssueList();
  IssuesView issues(view);
  ASSERT_EQ(issues.RowCount(), 4);
  EXPECT_EQ(issues.TabText(), "Issues (2 errors, 1 warning, 1 info)");
  EXPECT_NE(issues.HeaderText().find("2 errors"), std::string::npos);
  EXPECT_NE(issues.HeaderText().find("DRC: 1"), std::string::npos);
  EXPECT_NE(issues.HeaderText().find("Elaboration: 3"),
            std::string::npos);
  EXPECT_NE(issues.HeaderText().find("Checked: hierarchy resolution"),
            std::string::npos);
  issues.SetSeverityFilter(true, false, false);
  EXPECT_EQ(issues.RowCount(), 2);
  issues.SetSeverityFilter(false, true, false);
  EXPECT_EQ(issues.RowCount(), 1);
  issues.SetSeverityFilter(false, false, true);
  EXPECT_EQ(issues.RowCount(), 1);
  issues.SetSeverityFilter(false, false, false);
  EXPECT_EQ(issues.RowCount(), 0);
  issues.SetSeverityFilter(true, true, true);
  EXPECT_EQ(issues.RowCount(), 4);
}

// U7: with nothing loaded the view is empty and says so.
TEST(IssuesView, EmptyStateWhenNothingLoaded) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshIssueList();
  IssuesView issues(view);
  EXPECT_EQ(issues.RowCount(), 0);
  EXPECT_EQ(issues.TabText(), "Issues");
  EXPECT_NE(issues.HeaderText().find("No elaborated design yet"),
            std::string::npos);
  // Locating no row changes nothing.
  issues.LocateRow(0);
  EXPECT_TRUE(view.Selection().Empty());
}

// Edit > Find, end to end (U2): a Find for an instance path,
// driven through the real dialog, selects the instance in
// the hierarchy, fills the Inspector with its module, and
// lands the window on the Schematic subwindow.
TEST(MainWindowFind, FindInstanceSelectsItAndFillsInspector) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  RegisterBlocksCommand(registry, nullptr);
  RegisterSchematicCommand(registry, nullptr);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  MainWindow window(view);
  FindDialog* dialog = window.OpenFindDialog();
  ASSERT_NE(dialog, nullptr);
  dialog->SetPattern("top/u_mid/u_add");
  ASSERT_EQ(dialog->ResultCount(), 1);
  dialog->ActivateResult(0);
  EXPECT_EQ(view.SelectedHierarchyPath(), "top/u_mid/u_add");
  EXPECT_EQ(view.Selection().Current().kind, Selection::Kind::kInstance);
  EXPECT_EQ(view.Selection().Current().path, "top/u_mid/u_add");
  EXPECT_NE(window.InspectorText().find("module: adder"),
            std::string::npos);
  EXPECT_EQ(window.CurrentTab(), 1);
}

// U3: a scratch directory under the system temp dir, unique
// per process (the parallel-ctest TimingTempDir collision: a
// per-process counter in the name is shared by parallel
// processes, so the pid makes it unique).
class CodeEditorTempDir {
 public:
  CodeEditorTempDir()
      : path_(std::filesystem::temp_directory_path() /
              ("eos_gui_code_editor_test_" +
               std::to_string(static_cast<long long>(::getpid())))) {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
    std::filesystem::create_directories(path_);
  }
  ~CodeEditorTempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }
  std::string Write(const std::string& name,
                    const std::string& text) const {
    const std::filesystem::path file = path_ / name;
    std::ofstream out(file);
    out << text;
    out.close();
    return file.string();
  }

 private:
  std::filesystem::path path_;
};

// U3: the code editor over a stub registry: a two-level
// hierarchy (clk_top with u_div/clk_div) and a synth_files
// payload naming real temp files, so the editor reads real
// contents from disk.
struct CodeEditorFixture {
  CommandRegistry registry;
  CommandContext context;
  SessionView view;
  CodeEditorTempDir dir;
  std::string top_v;
  std::string div_v;
  std::string sdc;
  std::string list;
  CodeEditorFixture() : view(registry, context) {
    OutlineTestApp();
    top_v = dir.Write(
        "clk_top.v",
        "module clk_top (clk, rst_n);\n  input clk;\n  input rst_n;\n"
        "endmodule\n");
    div_v = dir.Write(
        "clk_div.v",
        "module clk_div (clk, div);\n  input clk;\n  output div;\n"
        "endmodule\n");
    sdc = dir.Write("clk_top.sdc",
                    "create_clock -period 10 [get_ports clk]\n");
    list = dir.Write("design.f", "clk_top.v\nclk_div.v\n");
    RegisterHierarchyCommand(
        registry,
        "top=clk_top\n"
        "node path=clk_top module=clk_top ports=clk,rst_n\n"
        "node path=clk_top/u_div module=clk_div ports=clk,div\n",
        true);
    auto payload = std::make_shared<std::string>(
        "top=clk_top\n"
        "file path=" +
        list +
        " kind=filelist modules=\n"
        "file path=" +
        top_v +
        " kind=rtl modules=clk_top\n"
        "file path=" +
        div_v +
        " kind=rtl modules=clk_div\n"
        "file path=" +
        sdc + " kind=sdc modules=\n");
    RegisterSynthFilesCommand(registry, payload, true);
    context.synth.elaborated = true;
    context.synth.parsed = true;
    context.synth.top_cell = "clk_top";
    context.synth.filelist_path = list;
  }
};

CodeEditorView* CodeEditorOf(MainWindow& window) {
  return window.CodeEditor();
}

TEST(CodeEditorView, FollowsHierarchySelection) {
  CodeEditorFixture fixture;
  MainWindow window(fixture.view);
  window.Refresh();
  CodeEditorView* editor = CodeEditorOf(window);
  ASSERT_NE(editor, nullptr);
  // No selection: the top block, RTL default.
  EXPECT_EQ(editor->CurrentKind(), CollateralKind::kRtl);
  EXPECT_NE(editor->EditorText().find("module clk_top"),
            std::string::npos);
  ASSERT_TRUE(fixture.view.SelectHierarchyPath("clk_top/u_div"));
  window.Refresh();
  EXPECT_NE(editor->EditorText().find("module clk_div"),
            std::string::npos);
  EXPECT_EQ(editor->EditorText().find("module clk_top"),
            std::string::npos);
  // The file chip for the block is present, and the breadcrumb
  // names the block and the file.
  bool chip_found = false;
  for (QPushButton* button : editor->findChildren<QPushButton*>()) {
    if (button->text().toStdString() == "clk_div.v") chip_found = true;
  }
  EXPECT_TRUE(chip_found);
  QLabel* breadcrumb =
      editor->findChild<QLabel*>("code_editor_breadcrumb");
  ASSERT_NE(breadcrumb, nullptr);
  EXPECT_EQ(breadcrumb->text().toStdString(), "clk_top/u_div : clk_div.v");
}

TEST(CodeEditorView, SdcToggleShowsSdcOnTopBlock) {
  CodeEditorFixture fixture;
  MainWindow window(fixture.view);
  window.Refresh();
  CodeEditorView* editor = CodeEditorOf(window);
  ASSERT_NE(editor, nullptr);
  EXPECT_TRUE(editor->KindEnabled(CollateralKind::kSdc));
  editor->SelectKind(CollateralKind::kSdc);
  window.Refresh();
  EXPECT_EQ(editor->CurrentKind(), CollateralKind::kSdc);
  EXPECT_NE(editor->EditorText().find("create_clock"),
            std::string::npos);
}

TEST(CodeEditorView, LeafBlockShowsSdcDisabledWithReason) {
  CodeEditorFixture fixture;
  MainWindow window(fixture.view);
  ASSERT_TRUE(fixture.view.SelectHierarchyPath("clk_top/u_div"));
  window.Refresh();
  CodeEditorView* editor = CodeEditorOf(window);
  ASSERT_NE(editor, nullptr);
  EXPECT_FALSE(editor->KindEnabled(CollateralKind::kSdc));
  QLabel* note = editor->findChild<QLabel*>("code_editor_note");
  ASSERT_NE(note, nullptr);
  EXPECT_NE(note->text().toStdString().find(
                "no SDC collateral for this block"),
            std::string::npos);
  // UPF and Tcl are disabled everywhere, with the global reason.
  EXPECT_FALSE(editor->KindEnabled(CollateralKind::kUpf));
  EXPECT_FALSE(editor->KindEnabled(CollateralKind::kTcl));
  EXPECT_NE(note->text().toStdString().find("EOS has no UPF collateral"),
            std::string::npos);
}

TEST(CodeEditorView, HierarchyBadgesShowNonRtlCollateral) {
  CodeEditorFixture fixture;
  MainWindow window(fixture.view);
  window.Refresh();
  // The hierarchy tree, not the first QTreeWidget in the
  // window: the Layout palette (U6a) is a QTreeWidget too, and
  // it is empty on a schematic-only session, so a bare
  // findChild would land on it instead of the hierarchy.
  // (findChild<HierarchyBrowser*> cannot scope it: the
  // browser carries no Q_OBJECT, so its meta-object is
  // QWidget's and the cast matches any QWidget. The palette
  // tree is named "layer_palette_tree", so the hierarchy tree
  // is the window's other QTreeWidget.)
  QTreeWidget* tree = nullptr;
  for (QTreeWidget* candidate : window.findChildren<QTreeWidget*>()) {
    if (candidate->objectName() != "layer_palette_tree") {
      tree = candidate;
    }
  }
  ASSERT_NE(tree, nullptr);
  tree->expandAll();
  QApplication::processEvents();
  QTreeWidgetItem* top = tree->topLevelItem(0);
  ASSERT_NE(top, nullptr);
  EXPECT_EQ(top->text(2).toStdString(), "SDC Filelist");
  ASSERT_EQ(top->childCount(), 1);
  EXPECT_EQ(top->child(0)->text(2).toStdString(), "");
}

TEST(CodeEditorView, VanishedFileRendersAnHonestError) {
  CodeEditorFixture fixture;
  MainWindow window(fixture.view);
  ASSERT_TRUE(fixture.view.SelectHierarchyPath("clk_top/u_div"));
  window.Refresh();
  CodeEditorView* editor = CodeEditorOf(window);
  ASSERT_NE(editor, nullptr);
  ASSERT_NE(editor->EditorText().find("module clk_div"),
            std::string::npos);
  std::error_code ec;
  std::filesystem::remove(fixture.div_v, ec);
  ASSERT_FALSE(ec);
  window.Refresh();
  EXPECT_NE(editor->EditorText().find("cannot read " + fixture.div_v),
            std::string::npos);
}

// U5: the Timing Paths view over a stub registry: a two-level
// hierarchy and a capture timing payload whose worst path
// endpoints are hierarchy pins.
struct TimingPathsFixture {
  CommandRegistry registry;
  CommandContext context;
  SessionView view;
  explicit TimingPathsFixture(
      const std::string& payload = kTimingWidgetPayload)
      : view(registry, context) {
    OutlineTestApp();
    RegisterHierarchyCommand(
        registry,
        "top=clk_top\n"
        "node path=clk_top module=clk_top ports=clk,rst_n\n"
        "node path=clk_top/u_div module=clk_div ports=clk,div\n",
        true);
    auto status = registry.Register(
        "timing_summary", "timing_summary",
        [payload](CommandContext&,
                  const std::vector<std::string>&) {
          return CommandResult::Ok(payload);
        });
    EXPECT_TRUE(status.ok());
    // The ECO section stays in this tab: load its record
    // too, so the section renders. The Extraction section
    // moved to the Reports tab in U8; its record is still
    // loaded here because the same session view feeds the
    // Reports tab's Extraction entry.
    RegisterExtractSummaryCommand(registry, kExtractSummaryPayload,
                                  true);
    auto eco_status = registry.Register(
        "eco_summary", "eco_summary",
        [](CommandContext&, const std::vector<std::string>&) {
          return CommandResult::Ok(std::string(kEcoSummaryPayload));
        });
    EXPECT_TRUE(eco_status.ok());
    context.synth.elaborated = true;
    context.synth.parsed = true;
    context.synth.top_cell = "clk_top";
    eos::analysis::SceneResult result;
    result.scenario.name = "func_tt";
    result.scenario.mode = "func";
    result.scenario.corner = "tt";
    result.scenario.parasitics = eos::db::ParasiticsLevel::kEstimate;
    result.metrics["worst_slack_ns"] =
        eos::analysis::TimingMetric{-0.1, "ns"};
    result.metrics["total_negative_slack_ns"] =
        eos::analysis::TimingMetric{0.1, "ns"};
    result.metrics["worst_hold_slack_ns"] =
        eos::analysis::TimingMetric{0.45, "ns"};
    result.metrics["total_negative_hold_slack_ns"] =
        eos::analysis::TimingMetric{0.0, "ns"};
    context.timing.last_results.push_back(result);
  }
};

TimingPathsView* TimingPathsOf(MainWindow& window) {
  return window.TimingPaths();
}

TEST(TimingPathsView, TableShowsWorstPathsStripAndGauge) {
  TimingPathsFixture fixture;
  MainWindow window(fixture.view);
  window.Refresh();
  TimingPathsView* paths = TimingPathsOf(window);
  ASSERT_NE(paths, nullptr);
  EXPECT_EQ(paths->PathRowCount(), 2);
  EXPECT_EQ(paths->SelectedRow(), 0);
  // The worst path carries three capture points: two strip
  // segments.
  EXPECT_EQ(paths->SelectedStripSegments(), 2);
  EXPECT_NE(paths->GaugeText().find("slack -0.100 ns"),
            std::string::npos);
  EXPECT_TRUE(paths->StateText().empty());
  // The second row has no points: selecting it empties the
  // strip and moves the gauge.
  paths->SelectRow(1);
  EXPECT_EQ(paths->SelectedStripSegments(), 0);
  EXPECT_NE(paths->GaugeText().find("slack 0.050 ns"),
            std::string::npos);
}

TEST(TimingPathsView, CaptureOffShowsInstructionAndKeepsTable) {
  std::string payload = kTimingWidgetPayload;
  const std::string enabled = "capture enabled=1";
  ASSERT_NE(payload.find(enabled), std::string::npos);
  payload.replace(payload.find(enabled), enabled.size(),
                  "capture enabled=0");
  // Drop the point lines: the producer emits none when
  // capture is off.
  std::size_t at = 0;
  while ((at = payload.find("\npoint ", at)) != std::string::npos) {
    const std::size_t end = payload.find('\n', at + 1);
    payload.erase(at, end - at);
  }
  TimingPathsFixture fixture(payload);
  MainWindow window(fixture.view);
  window.Refresh();
  TimingPathsView* paths = TimingPathsOf(window);
  ASSERT_NE(paths, nullptr);
  EXPECT_EQ(paths->PathRowCount(), 2);
  EXPECT_NE(paths->StateText().find("set_bottleneck_capture"),
            std::string::npos);
  EXPECT_EQ(paths->SelectedStripSegments(), 0);
}

TEST(TimingPathsView, EndpointButtonPublishesPinSelection) {
  TimingPathsFixture fixture;
  MainWindow window(fixture.view);
  window.Refresh();
  TimingPathsView* paths = TimingPathsOf(window);
  ASSERT_NE(paths, nullptr);
  ASSERT_EQ(paths->SelectedRow(), 0);
  EXPECT_TRUE(paths->LocateEndpointEnabled());
  EXPECT_TRUE(paths->LocateStartpointEnabled());
  paths->LocateEndpoint();
  EXPECT_EQ(fixture.view.Selection().Current().kind,
            Selection::Kind::kPin);
  EXPECT_EQ(fixture.view.Selection().Current().path, "clk_top/u_div");
  EXPECT_EQ(fixture.view.Selection().Current().target, "q");
  paths->LocateStartpoint();
  EXPECT_EQ(fixture.view.Selection().Current().kind,
            Selection::Kind::kPin);
  EXPECT_EQ(fixture.view.Selection().Current().path, "clk_top/u_div");
  EXPECT_EQ(fixture.view.Selection().Current().target, "d");
}

TEST(TimingPathsView, EcoSectionStaysInTab) {
  TimingPathsFixture fixture;
  MainWindow window(fixture.view);
  window.Refresh();
  TimingPathsView* paths = TimingPathsOf(window);
  ASSERT_NE(paths, nullptr);
  // U8: the Extraction section moved to the Reports tab;
  // the ECO section stays below the table, with the
  // closure verdict.
  EXPECT_EQ(paths->EcoText().find("Extraction (post-route):"),
            std::string::npos);
  EXPECT_EQ(paths->EcoText().find("nets 185"), std::string::npos);
  EXPECT_NE(paths->EcoText().find("ECO (timing closure):"),
            std::string::npos);
  EXPECT_NE(paths->EcoText().find("closed, iterations 1 of 5"),
            std::string::npos);
}

// U8: the Reports subwindow replaces the transitional
// Results and Opt log hosts with the report browser: the
// Synthesis results, the Opt log, and the Extraction
// section as report entries, the on-demand report commands,
// and the report registry's bindings.
TEST(ReportsView, ModelEntriesMatchPanelsEraRenderings) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterStatsCommand(registry, kStatsPayload, true);
  RegisterSummaryCommand(registry, kSummaryPayload, true);
  RegisterExtractSummaryCommand(registry, kExtractSummaryPayload,
                                true);
  CommandContext context;
  FillPanelsContext(context);
  SessionView view(registry, context);
  view.RefreshPanels();
  view.RefreshExtract();
  ReportsView reports(view);
  // Three model entries, then the five on-demand report
  // commands, then the registry bindings (none here).
  ASSERT_EQ(reports.EntryCount(), 8);
  EXPECT_EQ(reports.EntryTitle(0), "Synthesis");
  EXPECT_EQ(reports.EntryTitle(1), "Opt log");
  EXPECT_EQ(reports.EntryTitle(2), "Extraction");
  // The entry text is the same Render*Text output the
  // PanelsView era showed for the same session state.
  EXPECT_EQ(reports.EntryText(0), RenderResultsText(view.Panels()));
  EXPECT_EQ(reports.EntryText(1), RenderOptLogText(view.Panels()));
  EXPECT_EQ(reports.EntryText(2), RenderExtractText(view.Extract()));
  EXPECT_FALSE(reports.EntryText(0).empty());
  EXPECT_FALSE(reports.EntryText(1).empty());
  EXPECT_FALSE(reports.EntryText(2).empty());
  // The on-demand entries start un-run.
  EXPECT_EQ(reports.EntryTitle(3), "report_clock");
  EXPECT_EQ(reports.EntryTitle(4), "report_constraint");
  EXPECT_EQ(reports.EntryTitle(5), "report_analysis_coverage");
  EXPECT_EQ(reports.EntryTitle(6), "report_qor");
  EXPECT_EQ(reports.EntryTitle(7), "report_bottleneck");
  EXPECT_NE(reports.EntryText(3).find("not run yet"),
            std::string::npos);
  reports.SelectRow(0);
  EXPECT_EQ(reports.SelectedText(), RenderResultsText(view.Panels()));
}

TEST(ReportsView, OnDemandRunRendersPayloadInFull) {
  OutlineTestApp();
  CommandRegistry registry;
  const std::string clock_payload =
      "clock clk period=10.0ns skew=0.12ns\n";
  auto clock_status = registry.Register(
      "report_clock", "report_clock",
      [clock_payload](CommandContext&,
                      const std::vector<std::string>&) {
        return CommandResult::Ok(clock_payload);
      });
  EXPECT_TRUE(clock_status.ok());
  auto qor_status = registry.Register(
      "report_qor", "report_qor",
      [](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Fail(
            eos::ui::Diag::kInvalidConfiguration,
            "no timing: run_timing first");
      });
  EXPECT_TRUE(qor_status.ok());
  CommandContext context;
  SessionView view(registry, context);
  ReportsView reports(view);
  ASSERT_EQ(reports.EntryCount(), 8);
  reports.SelectRow(3);
  EXPECT_NE(reports.SelectedText().find("not run yet"),
            std::string::npos);
  reports.RunSelected();
  EXPECT_EQ(reports.SelectedText(), clock_payload);
  // The run result survives a refresh, and the selection
  // survives it too.
  reports.Refresh();
  EXPECT_EQ(reports.SelectedRow(), 3);
  EXPECT_EQ(reports.SelectedText(), clock_payload);
  // A failing dispatch renders its failure honestly,
  // instead of an empty entry.
  reports.SelectRow(6);
  reports.RunSelected();
  EXPECT_NE(reports.SelectedText().find("report failed"),
            std::string::npos);
  EXPECT_NE(reports.SelectedText().find("no timing: run_timing first"),
            std::string::npos);
  // A command that is not an on-demand entry is a no-op.
  reports.RunReport("report_timing");
  EXPECT_EQ(reports.EntryCount(), 8);
}

TEST(ReportsView, BindingRendersCurrentThenStale) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  context.project.design.emplace("top");
  context.project.scenarios.Create("func_tt", "func", "tt_025c",
                                   eos::db::ParasiticsLevel::kEstimate);
  const auto id = context.reports.RegisterReport(
      context.project, "timing", eos::session::ProofStatus::kPass,
      "NLDM", "build-42");
  ASSERT_TRUE(id.ok());
  SessionView view(registry, context);
  ReportsView reports(view);
  ASSERT_EQ(reports.EntryCount(), 9);
  EXPECT_EQ(reports.EntryTitle(8), "timing");
  EXPECT_NE(reports.EntryText(8).find("current"),
            std::string::npos);
  EXPECT_EQ(reports.EntryText(8).find("STALE"), std::string::npos);
  // One committed transaction bumps the ledger revision, so
  // the binding's inputs changed since it was registered:
  // the entry now renders its stale status.
  eos::session::TransactionSpec spec;
  spec.input_revision = context.project.ledger.current_revision();
  spec.label = "step";
  spec.tool_build = "eos-test";
  context.project.ledger.BeginTransaction(spec);
  context.project.ledger.CommitPending(eos::session::ProofStatus::kPass);
  reports.Refresh();
  EXPECT_NE(reports.EntryText(8).find("STALE"),
            std::string::npos);
  EXPECT_NE(reports.EntryText(8).find("bound revision:"),
            std::string::npos);
}

TEST(ReportsView, MainWindowWiringShowsReportsTab) {
  OutlineTestApp();
  CommandRegistry registry;
  RegisterStatsCommand(registry, kStatsPayload, true);
  RegisterSummaryCommand(registry, kSummaryPayload, true);
  RegisterExtractSummaryCommand(registry, kExtractSummaryPayload,
                                true);
  CommandContext context;
  FillPanelsContext(context);
  SessionView view(registry, context);
  view.RefreshPanels();
  view.RefreshExtract();
  MainWindow window(view);
  window.Refresh();
  ReportsView* reports = window.Reports();
  ASSERT_NE(reports, nullptr);
  ASSERT_EQ(reports->EntryCount(), 8);
  EXPECT_EQ(reports->EntryTitle(0), "Synthesis");
  EXPECT_EQ(reports->EntryText(0), RenderResultsText(view.Panels()));
  EXPECT_EQ(reports->EntryTitle(2), "Extraction");
  EXPECT_EQ(reports->EntryText(2), RenderExtractText(view.Extract()));
}

// U9: the Session subwindow replaces the transitional session host
// with the project summary, the stage-record presence grid, the
// checkpoint state with save/restore, and the ECO closure record.
// The fixture registers every stage's summary command. Floorplan,
// Place, and Signoff always answer: they are the checkpointed
// records. The six later stages (CTS, Route, Extract, Finish,
// GDS, ECO) answer from flags the test flips, so a restore can
// return the grid to the checkpointed state the way a restored
// database would: their summaries fail, and the refresh keeps
// those models empty.
struct SessionFixture {
  CommandRegistry registry;
  CommandContext context;
  SessionView view;
  bool floorplan_ok = true;
  bool place_ok = true;
  bool signoff_ok = true;
  bool cts_ok = true;
  bool route_ok = true;
  bool extract_ok = true;
  bool finish_ok = true;
  bool gds_ok = true;
  bool eco_ok = true;
  SessionFixture() : view(registry, context) {
    OutlineTestApp();
    RegisterStatsCommand(registry, kStatsPayload, true);
    RegisterSummaryCommand(registry, kSummaryPayload, true);
    FillPanelsContext(context);
    context.synth.filelist_path = "demo/clocked/filelist.f";
    context.synth.filelist_files = {"clk_top.v", "clk_div.v"};
    // The GDS refresh is keyed on the export record: without
    // a written record it never dispatches, so the fixture
    // records the export the GDS payload describes.
    context.gds.written = true;
    context.gds.path = "clk_top.gds";
    context.gds.size_bytes = 4321;
    context.project.scenarios.Create(
        "func_tt", "func", "tt", eos::db::ParasiticsLevel::kEstimate);
    RegisterCheckpointStubs(registry);
    auto floorplan_summary = registry.Register(
        "floorplan_summary", "floorplan_summary",
        [this](CommandContext&, const std::vector<std::string>&) {
          if (!floorplan_ok) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration, "no floorplan");
          }
          return CommandResult::Ok(kFloorplanPayload);
        });
    EXPECT_TRUE(floorplan_summary.ok());
    auto place_summary = registry.Register(
        "place_summary", "place_summary",
        [this](CommandContext&, const std::vector<std::string>&) {
          if (!place_ok) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration, "no placement");
          }
          return CommandResult::Ok(kPlacementPayload);
        });
    EXPECT_TRUE(place_summary.ok());
    auto cts_summary = registry.Register(
        "cts_summary", "cts_summary",
        [this](CommandContext&, const std::vector<std::string>&) {
          if (!cts_ok) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration, "no cts run");
          }
          return CommandResult::Ok(kCtsSummaryPayload);
        });
    EXPECT_TRUE(cts_summary.ok());
    auto route_summary = registry.Register(
        "route_summary", "route_summary",
        [this](CommandContext&, const std::vector<std::string>&) {
          if (!route_ok) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration, "no route run");
          }
          return CommandResult::Ok(kRouteSummaryPayload);
        });
    EXPECT_TRUE(route_summary.ok());
    auto extract_summary = registry.Register(
        "extract_summary", "extract_summary",
        [this](CommandContext&, const std::vector<std::string>&) {
          if (!extract_ok) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration, "no extract run");
          }
          return CommandResult::Ok(kExtractSummaryPayload);
        });
    EXPECT_TRUE(extract_summary.ok());
    auto finish_summary = registry.Register(
        "finish_summary", "finish_summary",
        [this](CommandContext&, const std::vector<std::string>&) {
          if (!finish_ok) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration, "no finish run");
          }
          return CommandResult::Ok(kFinishSummaryPayload);
        });
    EXPECT_TRUE(finish_summary.ok());
    auto gds_summary = registry.Register(
        "gds_summary", "gds_summary",
        [this](CommandContext&, const std::vector<std::string>&) {
          if (!gds_ok) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration, "no gds export");
          }
          return CommandResult::Ok(kGdsSummaryPayload);
        });
    EXPECT_TRUE(gds_summary.ok());
    auto eco_summary = registry.Register(
        "eco_summary", "eco_summary",
        [this](CommandContext&, const std::vector<std::string>&) {
          if (!eco_ok) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration, "no eco run");
          }
          return CommandResult::Ok(kEcoSummaryPayload);
        });
    EXPECT_TRUE(eco_summary.ok());
    auto signoff_summary = registry.Register(
        "signoff_summary", "signoff_summary",
        [this](CommandContext&, const std::vector<std::string>&) {
          if (!signoff_ok) {
            return CommandResult::Fail(
                eos::ui::Diag::kInvalidConfiguration,
                "no signoff verdicts");
          }
          return CommandResult::Ok(kSignoffPayload);
        });
    EXPECT_TRUE(signoff_summary.ok());
  }

  // Runs every stage refresh, so the session holds the full
  // demo sequence's records.
  void RefreshAll() {
    view.RefreshPanels();
    view.RefreshFloorplan();
    view.RefreshPlacement();
    view.RefreshCts();
    view.RefreshRoute();
    view.RefreshExtract();
    view.RefreshFinish();
    view.RefreshGds();
    view.RefreshEco();
    view.RefreshSignoff();
  }
};

TEST(SessionStateView, GridShowsAllTwelveRecordsAfterFullSequence) {
  SessionFixture fixture;
  fixture.RefreshAll();
  SessionStateView session(fixture.view);
  session.Refresh();
  // Twelve step records, in the stepper's order, plus the
  // Signoff record the transitional host showed.
  ASSERT_EQ(session.RecordCount(), 13);
  const char* names[13] = {"Read",       "Elaborate", "Generic synth",
                           "Synthesis",  "Floorplan", "Place",
                           "CTS",        "Route",     "Extract",
                           "Finish",     "GDS export", "ECO",
                           "Signoff"};
  for (int i = 0; i < 13; ++i) {
    EXPECT_EQ(session.RecordName(i), names[i]);
    EXPECT_EQ(session.RecordState(i), "recorded");
  }
  EXPECT_NE(session.ProjectText().find("Top: optloop"),
            std::string::npos);
  EXPECT_NE(session.ProjectText().find(
                "Filelist: demo/clocked/filelist.f (2 files)"),
            std::string::npos);
  EXPECT_NE(session.ProjectText().find("func_tt (func/tt/estimate)"),
            std::string::npos);
  EXPECT_EQ(session.CheckpointText(), "Checkpoint: none");
  // The ECO section is EcoModel's render, the same text the
  // Timing Paths tab shows.
  EXPECT_EQ(session.EcoText(), RenderEcoText(fixture.view.Eco()));
  EXPECT_NE(session.EcoText().find("ECO (timing closure):"),
            std::string::npos);
  EXPECT_NE(session.EcoText().find("closed, iterations 1 of 5"),
            std::string::npos);
}

TEST(SessionStateView, RestoreReturnsGridToCheckpointedState) {
  SessionFixture fixture;
  // Checkpointed state: the four synth rows plus Floorplan,
  // Place, and Signoff. The six later stages have not run.
  fixture.view.RefreshPanels();
  fixture.view.RefreshFloorplan();
  fixture.view.RefreshPlacement();
  fixture.view.RefreshSignoff();
  SessionStateView session(fixture.view);
  session.Refresh();
  ASSERT_EQ(session.RecordCount(), 13);
  EXPECT_EQ(session.RecordState(4), "recorded");      // Floorplan
  EXPECT_EQ(session.RecordState(5), "recorded");      // Place
  EXPECT_EQ(session.RecordState(6), "not recorded");  // CTS
  EXPECT_EQ(session.RecordState(12), "recorded");     // Signoff
  ASSERT_TRUE(session.SaveCheckpoint("/tmp/u9.ckpt"));
  EXPECT_EQ(session.CheckpointText(), "Checkpoint: /tmp/u9.ckpt");
  EXPECT_EQ(fixture.view.CheckpointName(), "/tmp/u9.ckpt");
  // More work happens after the checkpoint: the six later
  // stages run, and the grid shows all twelve records.
  fixture.view.RefreshCts();
  fixture.view.RefreshRoute();
  fixture.view.RefreshExtract();
  fixture.view.RefreshFinish();
  fixture.view.RefreshGds();
  fixture.view.RefreshEco();
  session.Refresh();
  for (int i = 0; i < 13; ++i) {
    EXPECT_EQ(session.RecordState(i), "recorded");
  }
  // Restore: the restored database lacks the six later
  // records, so their summaries fail from here on. A full
  // window refresh re-queries every stage, and the grid
  // returns to the checkpointed state. Signoff stays
  // recorded: restore deliberately does not clear it (it
  // renders recorded verdicts), and it was loaded at the
  // checkpoint, so it agrees with the checkpointed state.
  fixture.cts_ok = false;
  fixture.route_ok = false;
  fixture.extract_ok = false;
  fixture.finish_ok = false;
  fixture.gds_ok = false;
  fixture.eco_ok = false;
  ASSERT_TRUE(session.RestoreCheckpoint("/tmp/u9.ckpt"));
  EXPECT_EQ(session.CheckpointText(), "Checkpoint: /tmp/u9.ckpt");
  MainWindow window(fixture.view);
  window.Refresh();
  SessionStateView* restored = window.Session();
  ASSERT_NE(restored, nullptr);
  ASSERT_EQ(restored->RecordCount(), 13);
  const char* states[13] = {"recorded",     "recorded", "recorded",
                            "recorded",     "recorded", "recorded",
                            "not recorded", "not recorded",
                            "not recorded", "not recorded",
                            "not recorded", "not recorded",
                            "recorded"};
  for (int i = 0; i < 13; ++i) {
    EXPECT_EQ(restored->RecordState(i), states[i]);
  }
}

TEST(SessionStateView, MainWindowWiringShowsSessionTab) {
  SessionFixture fixture;
  fixture.RefreshAll();
  MainWindow window(fixture.view);
  window.Refresh();
  SessionStateView* session = window.Session();
  ASSERT_NE(session, nullptr);
  ASSERT_EQ(session->RecordCount(), 13);
  for (int i = 0; i < 13; ++i) {
    EXPECT_EQ(session->RecordState(i), "recorded");
  }
  EXPECT_EQ(session->EcoText(), RenderEcoText(fixture.view.Eco()));
}

TEST(SessionStateView, EmptySessionShowsNotRecordedAndEcoEmptyState) {
  OutlineTestApp();
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  SessionStateView session(view);
  ASSERT_EQ(session.RecordCount(), 13);
  for (int i = 0; i < 13; ++i) {
    EXPECT_EQ(session.RecordState(i), "not recorded");
  }
  EXPECT_EQ(session.CheckpointText(), "Checkpoint: none");
  EXPECT_NE(session.ProjectText().find("Top: (none)"),
            std::string::npos);
  EXPECT_NE(session.ProjectText().find("Scenarios: (none)"),
            std::string::npos);
  EXPECT_NE(session.EcoText().find("not run yet"), std::string::npos);
}

#endif  // EOS_GUI_HAVE_QT6

TEST(GuiSessionView, RefreshIssuesPopulatesModelWithoutEcho) {
  CommandRegistry registry;
  RegisterIssuesCommand(registry, kIssuesPayload, true);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshIssues();
  EXPECT_TRUE(view.Issues().Loaded());
  ASSERT_EQ(view.Issues().Issues().size(), 3u);
  EXPECT_EQ(view.Issues().ErrorCount(), 1);
  EXPECT_TRUE(view.EchoLog().empty());
}

// U7: RefreshIssueList merges the elaboration issues and
// the signoff rows the session holds, without an echo line.
TEST(GuiSessionView, RefreshIssueListMergesSourcesWithoutEcho) {
  CommandRegistry registry;
  RegisterIssuesCommand(registry, kIssuesPayload, true);
  RegisterSignoffCommand(registry, kSignoffIntreePayload, true);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshIssues();
  view.RefreshSignoff();
  view.RefreshIssueList();
  ASSERT_EQ(view.IssueList().Rows().size(), 4u);
  EXPECT_EQ(view.IssueList().DrcCount(), 1u);
  EXPECT_EQ(view.IssueList().LvsCount(), 0u);
  EXPECT_TRUE(view.EchoLog().empty());
  // With nothing loaded the list is empty.
  CommandRegistry empty_registry;
  CommandContext empty_context;
  SessionView empty_view(empty_registry, empty_context);
  empty_view.RefreshIssueList();
  EXPECT_TRUE(empty_view.IssueList().Rows().empty());
}

// The generalized Locate (U2): LocateInstance is the
// navigation PanelsView::LocateIssue used to do inline, so
// its observable state is the same state those tests judge.
TEST(GuiSessionView, LocateInstanceNavigatesAndSelects) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  RegisterBlocksCommand(registry, nullptr);
  RegisterSchematicCommand(registry, nullptr);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshHierarchy();
  EXPECT_TRUE(view.LocateInstance("top/u_mid/u_add"));
  EXPECT_EQ(view.DiagramLevel(), "top/u_mid/u_add");
  EXPECT_TRUE(view.DiagramLevelIsLeaf());
  EXPECT_EQ(view.SelectedHierarchyPath(), "top/u_mid/u_add");
  EXPECT_EQ(view.Selection().Current().kind, Selection::Kind::kInstance);
  EXPECT_EQ(view.Selection().Current().path, "top/u_mid/u_add");
  // An unknown path changes nothing.
  EXPECT_FALSE(view.LocateInstance("top/nope"));
  EXPECT_EQ(view.DiagramLevel(), "top/u_mid/u_add");
  EXPECT_EQ(view.SelectedHierarchyPath(), "top/u_mid/u_add");
}

TEST(GuiSessionView, LocateNetPublishesNetSelection) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  RegisterBlocksCommand(registry, nullptr);
  RegisterSchematicCommand(registry, nullptr);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshHierarchy();
  view.RefreshDiagram();
  EXPECT_TRUE(view.LocateNet("top", "m"));
  // The hierarchy keeps the owning level; the shared
  // selection is the net itself.
  EXPECT_EQ(view.SelectedHierarchyPath(), "top");
  EXPECT_EQ(view.Selection().Current().kind, Selection::Kind::kNet);
  EXPECT_EQ(view.Selection().Current().net, "m");
  EXPECT_FALSE(view.LocateNet("top/nope", "m"));
  EXPECT_EQ(view.Selection().Current().net, "m");
}

TEST(GuiSessionView, LocatePinPublishesPinSelection) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  RegisterBlocksCommand(registry, nullptr);
  RegisterSchematicCommand(registry, nullptr);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshHierarchy();
  EXPECT_TRUE(view.LocatePin("top/u_mid", "y"));
  EXPECT_EQ(view.SelectedHierarchyPath(), "top/u_mid");
  EXPECT_EQ(view.Selection().Current().kind, Selection::Kind::kPin);
  EXPECT_EQ(view.Selection().Current().path, "top/u_mid");
  EXPECT_EQ(view.Selection().Current().target, "y");
  EXPECT_FALSE(view.LocatePin("top/nope", "y"));
}

TEST(GuiSessionView, RefreshFindBuildsIndexFromModels) {
  CommandRegistry registry;
  RegisterHierarchyCommand(registry, kNestedPayload, true);
  RegisterBlocksCommand(registry, nullptr);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshHierarchy();
  view.RefreshDiagram();
  view.RefreshFind();
  FindQuery query;
  query.pattern = "*u_add*";
  const std::vector<FindEntry> results = view.Find().Search(query);
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results[0].path, "top/u_mid/u_add");
}

TEST(GuiSessionView, RefreshIssuesRunsCheckOncePerDesign) {
  CommandRegistry registry;
  int calls = 0;
  RegisterIssuesCommand(registry, kIssuesPayload, true, &calls);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshIssues();
  EXPECT_EQ(calls, 1);
  view.RefreshIssues();
  EXPECT_EQ(calls, 1);
  view.RefreshIssues();
  EXPECT_EQ(calls, 1);
}

TEST(GuiSessionView, RefreshIssuesRerunsAfterDesignChangingDispatch) {
  CommandRegistry registry;
  int calls = 0;
  RegisterIssuesCommand(registry, kIssuesPayload, true, &calls);
  auto status = registry.Register(
      "elaborate", "elaborate",
      [](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Ok("");
      });
  ASSERT_TRUE(status.ok());
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshIssues();
  EXPECT_EQ(calls, 1);
  view.RefreshIssues();
  EXPECT_EQ(calls, 1);
  ASSERT_TRUE(view.Dispatch("elaborate", {}).ok);
  view.RefreshIssues();
  EXPECT_EQ(calls, 2);
}

TEST(GuiSessionView, RefreshIssuesClearsWhenNotElaborated) {
  CommandRegistry registry;
  RegisterIssuesCommand(registry, kIssuesPayload, true);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshIssues();
  ASSERT_TRUE(view.Issues().Loaded());
  context.synth.elaborated = false;
  view.RefreshIssues();
  EXPECT_FALSE(view.Issues().Loaded());
  EXPECT_TRUE(view.Issues().Issues().empty());
}

TEST(GuiSessionView, RefreshIssuesStaysEmptyOnFailedQuery) {
  CommandRegistry registry;
  RegisterIssuesCommand(registry, "", false);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshIssues();
  EXPECT_FALSE(view.Issues().Loaded());
  EXPECT_TRUE(view.Issues().Issues().empty());
}

TEST(GuiSessionView, RefreshIssuesClearsOnMalformedPayload) {
  CommandRegistry registry;
  RegisterIssuesCommand(registry, "garbage\n", true);
  CommandContext context;
  context.synth.elaborated = true;
  context.synth.top_cell = "top";
  SessionView view(registry, context);
  view.RefreshIssues();
  EXPECT_FALSE(view.Issues().Loaded());
}

void RegisterTimingCommand(CommandRegistry& registry,
                           const std::string& payload, bool ok,
                           int* calls = nullptr) {
  auto status = registry.Register(
      "timing_summary", "timing_summary",
      [payload, ok, calls](CommandContext&,
                           const std::vector<std::string>&) {
        if (calls != nullptr) ++(*calls);
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "no timing results");
        }
        return CommandResult::Ok(payload);
      });
  EXPECT_TRUE(status.ok());
}

// One fabricated last run: the func_tt scene at worst slack
// +0.05 ns, so RefreshTiming has timing inputs to key on.
eos::analysis::SceneResult FakeTimingResult(double worst_slack_ns) {
  eos::analysis::SceneResult result;
  result.scenario.name = "func_tt";
  result.scenario.mode = "func";
  result.scenario.corner = "tt";
  result.scenario.parasitics = eos::db::ParasiticsLevel::kEstimate;
  result.metrics["worst_slack_ns"] =
      eos::analysis::TimingMetric{worst_slack_ns, "ns"};
  result.metrics["total_negative_slack_ns"] =
      eos::analysis::TimingMetric{0.0, "ns"};
  result.metrics["worst_hold_slack_ns"] =
      eos::analysis::TimingMetric{0.45, "ns"};
  result.metrics["total_negative_hold_slack_ns"] =
      eos::analysis::TimingMetric{0.0, "ns"};
  return result;
}

TEST(GuiSessionView, RefreshTimingPopulatesModelWithoutEcho) {
  CommandRegistry registry;
  RegisterTimingCommand(registry, kTimingPayload, true);
  CommandContext context;
  context.timing.last_results.push_back(FakeTimingResult(0.05));
  SessionView view(registry, context);
  view.RefreshTiming();
  EXPECT_TRUE(view.Timing().Loaded());
  ASSERT_EQ(view.Timing().Scenes().size(), 1u);
  EXPECT_EQ(view.Timing().Scenes()[0].worst_slack_ns, "0.05");
  EXPECT_TRUE(view.EchoLog().empty());
}

// U5: RefreshTiming loads the capture payload's points into
// the model: the worst path holds its per-point delays.
TEST(GuiSessionView, RefreshTimingLoadsCapturePoints) {
  CommandRegistry registry;
  RegisterTimingCommand(registry, kTimingCapturePayload, true);
  CommandContext context;
  context.timing.last_results.push_back(FakeTimingResult(-0.1));
  SessionView view(registry, context);
  view.RefreshTiming();
  ASSERT_TRUE(view.Timing().Loaded());
  EXPECT_TRUE(view.Timing().CaptureEnabled());
  ASSERT_EQ(view.Timing().Paths().size(), 2u);
  ASSERT_EQ(view.Timing().Paths()[0].points.size(), 3u);
  EXPECT_EQ(view.Timing().Paths()[0].points[2].pin, "g1/Y");
  EXPECT_EQ(view.Timing().Paths()[0].points[2].incr_ns, "0.75");
  EXPECT_TRUE(view.EchoLog().empty());
}

TEST(GuiSessionView, RefreshTimingRunsQueryOncePerInputs) {
  CommandRegistry registry;
  int calls = 0;
  RegisterTimingCommand(registry, kTimingPayload, true, &calls);
  CommandContext context;
  context.timing.last_results.push_back(FakeTimingResult(0.05));
  SessionView view(registry, context);
  view.RefreshTiming();
  EXPECT_EQ(calls, 1);
  view.RefreshTiming();
  EXPECT_EQ(calls, 1);
  // A new run with a different worst slack changes the key, so
  // the query runs again.
  context.timing.last_results[0] = FakeTimingResult(0.1);
  view.RefreshTiming();
  EXPECT_EQ(calls, 2);
}

TEST(GuiSessionView, RefreshTimingClearsWhenNoResults) {
  CommandRegistry registry;
  RegisterTimingCommand(registry, kTimingPayload, true);
  CommandContext context;
  context.timing.last_results.push_back(FakeTimingResult(0.05));
  SessionView view(registry, context);
  view.RefreshTiming();
  ASSERT_TRUE(view.Timing().Loaded());
  context.timing.last_results.clear();
  view.RefreshTiming();
  EXPECT_FALSE(view.Timing().Loaded());
  EXPECT_TRUE(view.Timing().Scenes().empty());
}

TEST(GuiSessionView, RefreshTimingStaysEmptyOnFailedQuery) {
  CommandRegistry registry;
  RegisterTimingCommand(registry, "", false);
  CommandContext context;
  context.timing.last_results.push_back(FakeTimingResult(0.05));
  SessionView view(registry, context);
  view.RefreshTiming();
  EXPECT_FALSE(view.Timing().Loaded());
}

TEST(GuiSessionView, RefreshTimingClearsOnMalformedPayload) {
  CommandRegistry registry;
  RegisterTimingCommand(registry, "garbage\n", true);
  CommandContext context;
  context.timing.last_results.push_back(FakeTimingResult(0.05));
  SessionView view(registry, context);
  view.RefreshTiming();
  EXPECT_FALSE(view.Timing().Loaded());
  ASSERT_EQ(view.Messages().size(), 1u);
  EXPECT_EQ(view.Messages()[0],
            "timing_summary: refresh failed: malformed payload");
}

TEST(GuiSessionView, RefreshFloorplanPopulatesModelWithoutEcho) {
  CommandRegistry registry;
  RegisterFloorplanCommand(registry, kFloorplanPayload, true);
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshFloorplan();
  EXPECT_TRUE(view.Floorplan().Loaded());
  ASSERT_EQ(view.Floorplan().Rows().size(), 1u);
  EXPECT_EQ(view.Floorplan().Rows()[0], (FloorplanRect{0, 0, 5000, 3200}));
  ASSERT_EQ(view.Floorplan().Pins().size(), 6u);
  EXPECT_EQ(view.Floorplan().Pins()[0].name, "a");
  EXPECT_TRUE(view.EchoLog().empty());
}

TEST(GuiSessionView, RefreshFloorplanRunsQueryOnEveryRefresh) {
  CommandRegistry registry;
  int calls = 0;
  RegisterFloorplanCommand(registry, kFloorplanPayload, true, &calls);
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshFloorplan();
  EXPECT_EQ(calls, 1);
  // No timing-key guard here: the query is a cheap database
  // walk, so it runs on every refresh, like the hierarchy
  // refresh.
  view.RefreshFloorplan();
  EXPECT_EQ(calls, 2);
}

TEST(GuiSessionView, RefreshFloorplanStaysEmptyOnFailedQuery) {
  CommandRegistry registry;
  RegisterFloorplanCommand(registry, "", false);
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshFloorplan();
  EXPECT_FALSE(view.Floorplan().Loaded());
}

TEST(GuiSessionView, RefreshFloorplanClearsOnMalformedPayload) {
  CommandRegistry registry;
  RegisterFloorplanCommand(registry, "garbage\n", true);
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshFloorplan();
  EXPECT_FALSE(view.Floorplan().Loaded());
  ASSERT_EQ(view.Messages().size(), 1u);
  EXPECT_EQ(view.Messages()[0],
            "floorplan_summary: refresh failed: malformed payload");
}

TEST(GuiSessionView, RefreshFloorplanKeepsModelWhenQueryStartsFailing) {
  CommandRegistry registry;
  std::string payload = kFloorplanPayload;
  bool ok = true;
  auto status = registry.Register(
      "floorplan_summary", "floorplan_summary",
      [&payload, &ok](CommandContext&,
                      const std::vector<std::string>&) {
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "no floorplan");
        }
        return CommandResult::Ok(payload);
      });
  ASSERT_TRUE(status.ok());
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshFloorplan();
  ASSERT_TRUE(view.Floorplan().Loaded());
  ok = false;
  view.RefreshFloorplan();
  EXPECT_TRUE(view.Floorplan().Loaded());
  ASSERT_EQ(view.Floorplan().Rows().size(), 1u);
  EXPECT_EQ(view.Floorplan().Rows()[0], (FloorplanRect{0, 0, 5000, 3200}));
  ASSERT_EQ(view.Messages().size(), 1u);
  EXPECT_EQ(view.Messages()[0],
            "floorplan_summary: EOS invalid_configuration: no floorplan");
}

TEST(GuiSessionView, RefreshTimingKeepsModelWhenQueryStartsFailing) {
  CommandRegistry registry;
  std::string payload = kTimingPayload;
  bool ok = true;
  auto status = registry.Register(
      "timing_summary", "timing_summary",
      [&payload, &ok](CommandContext&,
                      const std::vector<std::string>&) {
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "no timing results");
        }
        return CommandResult::Ok(payload);
      });
  ASSERT_TRUE(status.ok());
  CommandContext context;
  context.timing.last_results.push_back(FakeTimingResult(0.05));
  SessionView view(registry, context);
  view.RefreshTiming();
  ASSERT_TRUE(view.Timing().Loaded());
  ASSERT_EQ(view.Timing().Scenes().size(), 1u);
  EXPECT_EQ(view.Timing().Scenes()[0].worst_slack_ns, "0.05");
  // New timing inputs force a re-run; the query now fails, so
  // the last good model stays and the error is logged.
  context.timing.last_results.clear();
  context.timing.last_results.push_back(FakeTimingResult(0.1));
  ok = false;
  view.RefreshTiming();
  EXPECT_TRUE(view.Timing().Loaded());
  ASSERT_EQ(view.Timing().Scenes().size(), 1u);
  EXPECT_EQ(view.Timing().Scenes()[0].worst_slack_ns, "0.05");
  ASSERT_EQ(view.Messages().size(), 1u);
  EXPECT_EQ(view.Messages()[0],
            "timing_summary: EOS invalid_configuration: no timing results");
}

// The clock-network refresh dispatches on every refresh with
// no echo: a session that read the clocked SDC through the
// real registry populates the model at the constraints stage.
TEST(GuiSessionView, RefreshClockNetworkPopulatesWithoutEcho) {
  CommandRegistry registry;
  eos::ui::RegisterCoreCommands(registry);
  CommandContext context;
  SessionView view(registry, context);
  ClockTempSdc sdc(kClockedSdcText);
  const CommandResult read =
      registry.Dispatch(context, "read_sdc", {sdc.path});
  ASSERT_TRUE(read.ok) << read.message;
  view.RefreshClockNetwork();
  EXPECT_TRUE(view.ClockNetwork().Loaded());
  EXPECT_EQ(view.ClockNetwork().stage(), "constraints");
  ASSERT_EQ(view.ClockNetwork().clocks().size(), 2u);
  EXPECT_EQ(view.ClockNetwork().clocks()[0].name, "clk");
  EXPECT_EQ(view.ClockNetwork().clocks()[0].skew, "0.1");
  EXPECT_EQ(view.ClockNetwork().clocks()[1].name, "clk_div");
  EXPECT_TRUE(view.EchoLog().empty());
}

// A failure after a successful load keeps the last good model
// and logs through the unguarded-refresh path.
TEST(GuiSessionView, RefreshClockNetworkKeepsModelOnFailure) {
  CommandRegistry registry;
  bool ok = true;
  auto status = registry.Register(
      "clock_network_summary", "clock_network_summary",
      [&ok](CommandContext&, const std::vector<std::string>&) {
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "query broken");
        }
        return CommandResult::Ok(kClockNetworkPayload);
      });
  ASSERT_TRUE(status.ok());
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshClockNetwork();
  ASSERT_TRUE(view.ClockNetwork().Loaded());
  ASSERT_EQ(view.ClockNetwork().clocks().size(), 2u);
  ok = false;
  view.RefreshClockNetwork();
  EXPECT_TRUE(view.ClockNetwork().Loaded());
  EXPECT_EQ(view.ClockNetwork().clocks().size(), 2u);
  ASSERT_EQ(view.Messages().size(), 1u);
  EXPECT_EQ(view.Messages()[0],
            "clock_network_summary: EOS invalid_configuration: "
            "query broken");
}

// F5: the CTS refresh populates the model from the
// cts_summary query with no echo, and the CTS step follows
// the session record (not the model).
TEST(GuiSessionView, RefreshCtsPopulatesModelWithoutEcho) {
  CommandRegistry registry;
  RegisterCtsSummaryCommand(registry, kCtsSummaryPayload, true);
  CommandContext context;
  SessionView view(registry, context);
  EXPECT_EQ(view.CtsStep(), StepStatus::kPending);
  view.RefreshCts();
  EXPECT_TRUE(view.Cts().Loaded());
  ASSERT_EQ(view.Cts().Nets().size(), 2u);
  EXPECT_EQ(view.Cts().Nets()[0].name, "clk");
  EXPECT_EQ(view.Cts().Nets()[1].name, "div_q");
  EXPECT_TRUE(view.EchoLog().empty());
  EXPECT_EQ(view.CtsStep(), StepStatus::kPending);
  context.cts.nets.push_back(CommandContext::CtsSession::NetResult());
  EXPECT_EQ(view.CtsStep(), StepStatus::kDone);
}

// F5: in a fresh session the query fails fast, so the model
// stays empty and no message is logged (the guarded refresh
// posture every stage view shares).
TEST(GuiSessionView, RefreshCtsStaysEmptyOnFailedQuery) {
  CommandRegistry registry;
  RegisterCtsSummaryCommand(registry, kCtsSummaryPayload, false);
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshCts();
  EXPECT_FALSE(view.Cts().Loaded());
  EXPECT_TRUE(view.Messages().empty());
}

// F6: RefreshRoute populates the Route model from the
// recorded route run without echoing the query, and the
// route step stays pending until the session record says a
// run happened.
TEST(GuiSessionView, RefreshRoutePopulatesModelWithoutEcho) {
  CommandRegistry registry;
  RegisterRouteSummaryCommand(registry, kRouteSummaryPayload, true);
  CommandContext context;
  SessionView view(registry, context);
  EXPECT_EQ(view.RouteStep(), StepStatus::kPending);
  view.RefreshRoute();
  EXPECT_TRUE(view.Route().Loaded());
  EXPECT_EQ(view.Route().Routed(), 3u);
  EXPECT_EQ(view.Route().Total(), 3u);
  EXPECT_EQ(view.Route().Segments().size(), 2u);
  EXPECT_TRUE(view.EchoLog().empty());
  EXPECT_EQ(view.RouteStep(), StepStatus::kPending);
  context.route.routed = true;
  EXPECT_EQ(view.RouteStep(), StepStatus::kDone);
}

// F6: in a fresh session the query fails fast, so the model
// stays empty and no message is logged (the guarded refresh
// posture every stage view shares).
TEST(GuiSessionView, RefreshRouteStaysEmptyOnFailedQuery) {
  CommandRegistry registry;
  RegisterRouteSummaryCommand(registry, kRouteSummaryPayload, false);
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshRoute();
  EXPECT_FALSE(view.Route().Loaded());
  EXPECT_TRUE(view.Messages().empty());
}

// F7: RefreshExtract populates the Extract model from the
// recorded extract run without echoing the query, and the
// extract step stays pending until the session record says a
// run happened.
TEST(GuiSessionView, RefreshExtractPopulatesModelWithoutEcho) {
  CommandRegistry registry;
  RegisterExtractSummaryCommand(registry,
                                kExtractSummaryComparePayload, true);
  CommandContext context;
  SessionView view(registry, context);
  EXPECT_EQ(view.ExtractStep(), StepStatus::kPending);
  view.RefreshExtract();
  EXPECT_TRUE(view.Extract().Loaded());
  EXPECT_EQ(view.Extract().Nets(), 185u);
  EXPECT_EQ(view.Extract().Compares().size(), 1u);
  EXPECT_TRUE(view.EchoLog().empty());
  EXPECT_EQ(view.ExtractStep(), StepStatus::kPending);
  context.extract.extracted = true;
  EXPECT_EQ(view.ExtractStep(), StepStatus::kDone);
}

// F7: in a fresh session the query fails fast, so the model
// stays empty and no message is logged (the guarded refresh
// posture every stage view shares).
TEST(GuiSessionView, RefreshExtractStaysEmptyOnFailedQuery) {
  CommandRegistry registry;
  RegisterExtractSummaryCommand(registry, kExtractSummaryPayload,
                                false);
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshExtract();
  EXPECT_FALSE(view.Extract().Loaded());
  EXPECT_TRUE(view.Messages().empty());
}

// F8: RefreshFinish populates the Finish model from the
// recorded finish run without echoing the query, and the
// finish step stays pending until the session record says
// a run happened.
TEST(GuiSessionView, RefreshFinishPopulatesModelWithoutEcho) {
  CommandRegistry registry;
  RegisterFinishSummaryCommand(registry, kFinishSummaryPayload,
                               true);
  CommandContext context;
  SessionView view(registry, context);
  EXPECT_EQ(view.FinishStep(), StepStatus::kPending);
  view.RefreshFinish();
  EXPECT_TRUE(view.Finish().Loaded());
  EXPECT_EQ(view.Finish().Fillers(), 12u);
  EXPECT_TRUE(view.EchoLog().empty());
  EXPECT_EQ(view.FinishStep(), StepStatus::kPending);
  context.finish.finished = true;
  EXPECT_EQ(view.FinishStep(), StepStatus::kDone);
}

// F8: in a fresh session the query fails fast, so the model
// stays empty and no message is logged.
TEST(GuiSessionView, RefreshFinishStaysEmptyOnFailedQuery) {
  CommandRegistry registry;
  RegisterFinishSummaryCommand(registry, kFinishSummaryPayload,
                               false);
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshFinish();
  EXPECT_FALSE(view.Finish().Loaded());
  EXPECT_TRUE(view.Messages().empty());
}

// F8: RefreshGds is keyed on the GDS record's (path, size):
// with no record it never dispatches; the first refresh
// over a record dispatches once and loads the model; a
// second refresh over the same record dispatches nothing;
// a record whose size changed dispatches again. The GDS
// step stays pending until the record says an export
// happened.
TEST(GuiSessionView, RefreshGdsIsKeyedOnTheRecord) {
  CommandRegistry registry;
  int calls = 0;
  RegisterGdsSummaryCommand(registry, kGdsSummaryPayload, true,
                            &calls);
  CommandContext context;
  SessionView view(registry, context);
  EXPECT_EQ(view.GdsStep(), StepStatus::kPending);
  view.RefreshGds();
  EXPECT_EQ(calls, 0);
  EXPECT_FALSE(view.Gds().Loaded());
  context.gds.written = true;
  context.gds.path = "clk_top.gds";
  context.gds.size_bytes = 4321;
  EXPECT_EQ(view.GdsStep(), StepStatus::kDone);
  view.RefreshGds();
  EXPECT_EQ(calls, 1);
  EXPECT_TRUE(view.Gds().Loaded());
  EXPECT_EQ(view.Gds().Size(), 4321u);
  EXPECT_TRUE(view.EchoLog().empty());
  view.RefreshGds();
  EXPECT_EQ(calls, 1);
  context.gds.size_bytes = 5000;
  view.RefreshGds();
  EXPECT_EQ(calls, 2);
}

// F8: a failed gds_summary over a record leaves the model
// empty, logs nothing (the unguarded posture while empty),
// and does not take the key: the next refresh retries the
// dispatch instead of treating the failure as loaded.
TEST(GuiSessionView, RefreshGdsFailureDoesNotTakeTheKey) {
  CommandRegistry registry;
  int calls = 0;
  RegisterGdsSummaryCommand(registry, kGdsSummaryPayload, false,
                            &calls);
  CommandContext context;
  SessionView view(registry, context);
  context.gds.written = true;
  context.gds.path = "clk_top.gds";
  context.gds.size_bytes = 4321;
  view.RefreshGds();
  EXPECT_EQ(calls, 1);
  EXPECT_FALSE(view.Gds().Loaded());
  EXPECT_TRUE(view.Messages().empty());
  view.RefreshGds();
  EXPECT_EQ(calls, 2);
  EXPECT_FALSE(view.Gds().Loaded());
}

// A4: with clocks wired but no timing run, RefreshTiming
// populates the Timing model from the clocks-only summary:
// the two clock rows agree with the Clocks tab, and no scene
// rows are invented.
TEST(GuiSessionView, RefreshTimingShowsClocksWithoutResults) {
  CommandRegistry registry;
  eos::ui::RegisterCoreCommands(registry);
  CommandContext context;
  SessionView view(registry, context);
  ClockTempSdc sdc(kClockedSdcText);
  const CommandResult read =
      registry.Dispatch(context, "read_sdc", {sdc.path});
  ASSERT_TRUE(read.ok) << read.message;
  ASSERT_TRUE(context.timing.last_results.empty());
  view.RefreshTiming();
  EXPECT_TRUE(view.Timing().Loaded());
  EXPECT_TRUE(view.Timing().Scenes().empty());
  ASSERT_EQ(view.Timing().Clocks().size(), 2u);
  EXPECT_EQ(view.Timing().Clocks()[0].name, "clk");
  EXPECT_EQ(view.Timing().Clocks()[0].skew, "0.1");
  EXPECT_EQ(view.Timing().Clocks()[1].name, "clk_div");
  ASSERT_EQ(view.Timing().GeneratedClocks().size(), 1u);
  EXPECT_EQ(view.Timing().GeneratedClocks()[0].master_clock, "clk");
}

TEST(GuiSessionView, RefreshPlacementPopulatesModelWithoutEcho) {
  CommandRegistry registry;
  RegisterPlacementCommand(registry, kPlacementPayload, true);
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshPlacement();
  EXPECT_TRUE(view.Placement().Loaded());
  ASSERT_EQ(view.Placement().Instances().size(), 4u);
  EXPECT_EQ(view.Placement().Instances()[0].name, "u1");
  ASSERT_EQ(view.Placement().Slacks().size(), 1u);
  EXPECT_EQ(view.Placement().Slacks()[0].scene, "func_tt");
  EXPECT_TRUE(view.EchoLog().empty());
}

TEST(GuiSessionView, RefreshPlacementRunsQueryOnEveryRefresh) {
  CommandRegistry registry;
  int calls = 0;
  RegisterPlacementCommand(registry, kPlacementPayload, true, &calls);
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshPlacement();
  EXPECT_EQ(calls, 1);
  // No timing-key guard here: the query is a cheap database
  // walk plus the stored place record, so it runs on every
  // refresh, like the floorplan refresh.
  view.RefreshPlacement();
  EXPECT_EQ(calls, 2);
}

TEST(GuiSessionView, RefreshPlacementStaysEmptyOnFailedQuery) {
  CommandRegistry registry;
  RegisterPlacementCommand(registry, "", false);
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshPlacement();
  EXPECT_FALSE(view.Placement().Loaded());
}

TEST(GuiSessionView, RefreshPlacementClearsOnMalformedPayload) {
  CommandRegistry registry;
  RegisterPlacementCommand(registry, "garbage\n", true);
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshPlacement();
  EXPECT_FALSE(view.Placement().Loaded());
}

TEST(GuiSessionView, RefreshPlacementKeepsModelWhenQueryStartsFailing) {
  CommandRegistry registry;
  std::string payload = kPlacementPayload;
  bool ok = true;
  auto status = registry.Register(
      "place_summary", "place_summary",
      [&payload, &ok](CommandContext&,
                      const std::vector<std::string>&) {
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "no placement");
        }
        return CommandResult::Ok(payload);
      });
  ASSERT_TRUE(status.ok());
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshPlacement();
  ASSERT_TRUE(view.Placement().Loaded());
  ok = false;
  view.RefreshPlacement();
  EXPECT_TRUE(view.Placement().Loaded());
  ASSERT_EQ(view.Placement().Instances().size(), 4u);
  ASSERT_EQ(view.Messages().size(), 1u);
  EXPECT_EQ(view.Messages()[0],
            "place_summary: EOS invalid_configuration: no placement");
}

TEST(GuiSessionView, DispatchPlaceShowsPlacementCenter) {
  CommandRegistry registry;
  auto place_status = registry.Register(
      "place", "place",
      [](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Ok("placed=4 total=4 hpwl=12345 overlaps=0");
      });
  ASSERT_TRUE(place_status.ok());
  auto close_status = registry.Register(
      "close_design", "close_design",
      [](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Ok("");
      });
  ASSERT_TRUE(close_status.ok());
  CommandContext context;
  SessionView view(registry, context);
  EXPECT_FALSE(view.ShowingPlacement());
  ASSERT_TRUE(view.Dispatch("place", {}).ok);
  EXPECT_TRUE(view.ShowingPlacement());
  ASSERT_TRUE(view.Dispatch("close_design", {}).ok);
  EXPECT_FALSE(view.ShowingPlacement());
}
TEST(GuiSessionView, RefreshSignoffPopulatesModelWithoutEcho) {
  CommandRegistry registry;
  RegisterSignoffCommand(registry, kSignoffPayload, true);
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshSignoff();
  EXPECT_TRUE(view.Signoff().Loaded());
  EXPECT_TRUE(view.Signoff().DrcPass());
  EXPECT_FALSE(view.Signoff().LvsPass());
  ASSERT_EQ(view.Signoff().LvsIssues().size(), 4u);
  EXPECT_EQ(view.Signoff().LvsIssues()[1].cell,
            "sky130_fd_sc_hd__a21oi_2");
  EXPECT_TRUE(view.Signoff().HasResidual());
  EXPECT_TRUE(view.EchoLog().empty());
}

TEST(GuiSessionView, RefreshSignoffRunsQueryOnEveryRefresh) {
  CommandRegistry registry;
  int calls = 0;
  RegisterSignoffCommand(registry, kSignoffPayload, true, &calls);
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshSignoff();
  EXPECT_EQ(calls, 1);
  // No key guard here: the query parses two evidence documents
  // and walks the live design for its fingerprint, so it runs
  // on every refresh, like the floorplan refresh.
  view.RefreshSignoff();
  EXPECT_EQ(calls, 2);
}

TEST(GuiSessionView, RefreshSignoffStaysEmptyOnFailedQuery) {
  CommandRegistry registry;
  RegisterSignoffCommand(registry, "", false);
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshSignoff();
  EXPECT_FALSE(view.Signoff().Loaded());
}

TEST(GuiSessionView, RefreshSignoffClearsOnMalformedPayload) {
  CommandRegistry registry;
  RegisterSignoffCommand(registry, "garbage\n", true);
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshSignoff();
  EXPECT_FALSE(view.Signoff().Loaded());
}

TEST(GuiSessionView, RefreshSignoffKeepsModelWhenQueryStartsFailing) {
  CommandRegistry registry;
  std::string payload = kSignoffPayload;
  bool ok = true;
  auto status = registry.Register(
      "signoff_summary", "signoff_summary",
      [&payload, &ok](CommandContext&,
                      const std::vector<std::string>&) {
        if (!ok) {
          return CommandResult::Fail(eos::ui::Diag::kInvalidConfiguration,
                                     "no signoff verdicts");
        }
        return CommandResult::Ok(payload);
      });
  ASSERT_TRUE(status.ok());
  CommandContext context;
  SessionView view(registry, context);
  view.RefreshSignoff();
  ASSERT_TRUE(view.Signoff().Loaded());
  ok = false;
  view.RefreshSignoff();
  EXPECT_TRUE(view.Signoff().Loaded());
  ASSERT_EQ(view.Messages().size(), 1u);
  EXPECT_EQ(view.Messages()[0],
            "signoff_summary: EOS invalid_configuration: no signoff "
            "verdicts");
}

TEST(GuiSessionView, DispatchFloorplanShowsFloorplanCenter) {
  CommandRegistry registry;
  auto floorplan_status = registry.Register(
      "floorplan", "floorplan",
      [](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Ok("die_area=0,0,5000,5000");
      });
  ASSERT_TRUE(floorplan_status.ok());
  auto close_status = registry.Register(
      "close_design", "close_design",
      [](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Ok("");
      });
  ASSERT_TRUE(close_status.ok());
  CommandContext context;
  SessionView view(registry, context);
  EXPECT_FALSE(view.ShowingFloorplan());
  ASSERT_TRUE(view.Dispatch("floorplan", {}).ok);
  EXPECT_TRUE(view.ShowingFloorplan());
  ASSERT_TRUE(view.Dispatch("close_design", {}).ok);
  EXPECT_FALSE(view.ShowingFloorplan());
}

// Panel rework: the log window's entries. A dispatch logs its
// command line as info plus its output lines as info; a failed
// dispatch logs the diagnostic as an error as well.
TEST(GuiSessionView, DispatchLogsCommandAndFailure) {
  CommandRegistry registry;
  RegisterPing(registry);
  CommandContext context;
  SessionView view(registry, context);
  ASSERT_TRUE(view.Dispatch("ping", {}).ok);
  ASSERT_EQ(view.Log().size(), 2u);
  EXPECT_EQ(view.Log()[0].severity, "info");
  EXPECT_EQ(view.Log()[0].text, "eos::ping");
  ASSERT_EQ(view.Log()[0].timestamp.size(), 8u);
  EXPECT_EQ(view.Log()[1].severity, "info");
  EXPECT_EQ(view.Log()[1].text, "pong=1");
  EXPECT_FALSE(view.Dispatch("nope", {}).ok);
  ASSERT_EQ(view.Log().size(), 4u);
  EXPECT_EQ(view.Log()[2].severity, "info");
  EXPECT_EQ(view.Log()[2].text, "eos::nope");
  EXPECT_EQ(view.Log()[3].severity, "error");
  // The Log window holds the identical error line as the
  // transcript and the Messages tab.
  EXPECT_EQ(view.Log()[3].text,
            "eos::nope: EOS invalid_command: unknown command: eos::nope");
}

// Console/log routing: a command that prints output leaves
// the transcript with only the echo plus one outcome line,
// while the log keeps every output line in order.
TEST(GuiSessionView, DispatchPayloadGoesToLogNotTranscript) {
  CommandRegistry registry;
  auto status = registry.Register(
      "report", "report",
      [](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Ok("line1\nline2\nline3\n");
      });
  EXPECT_TRUE(status.ok());
  CommandContext context;
  SessionView view(registry, context);
  ASSERT_TRUE(view.Dispatch("report", {}).ok);
  ASSERT_EQ(view.EchoLog().size(), 2u);
  EXPECT_EQ(view.EchoLog()[0], "eos::report");
  EXPECT_EQ(view.EchoLog()[1], "ok");
  for (const std::string& line : view.EchoLog()) {
    EXPECT_EQ(line.find("line"), std::string::npos) << line;
  }
  ASSERT_EQ(view.Log().size(), 4u);
  EXPECT_EQ(view.Log()[0].text, "eos::report");
  EXPECT_EQ(view.Log()[1].text, "line1");
  EXPECT_EQ(view.Log()[2].text, "line2");
  EXPECT_EQ(view.Log()[3].text, "line3");
}

// Console/log routing: a failing command shows its one-line
// diagnostic in the transcript, the same line in Messages,
// and the diagnostic as an error in the log.
TEST(GuiSessionView, DispatchFailureShowsOneLineOutcomeInTranscript) {
  CommandRegistry registry;
  CommandContext context;
  SessionView view(registry, context);
  EXPECT_FALSE(view.Dispatch("nope", {}).ok);
  ASSERT_EQ(view.EchoLog().size(), 2u);
  EXPECT_EQ(view.EchoLog()[0], "eos::nope");
  EXPECT_EQ(view.EchoLog()[1],
            "eos::nope: EOS invalid_command: unknown command: eos::nope");
  ASSERT_EQ(view.Messages().size(), 1u);
  EXPECT_EQ(view.Messages()[0], view.EchoLog()[1]);
  ASSERT_EQ(view.Log().size(), 2u);
  EXPECT_EQ(view.Log()[0].text, "eos::nope");
  EXPECT_EQ(view.Log()[1].severity, "error");
  EXPECT_EQ(view.Log()[1].text, view.EchoLog()[1]);
}

// The engine-log drain: RefreshLog moves the context's engine
// lines into log entries, classifying severity by the Yosys
// prefix, and clears the context field so a second refresh
// adds nothing.
TEST(GuiSessionView, RefreshLogDrainsEngineLinesWithSeverity) {
  CommandRegistry registry;
  CommandContext context;
  context.engine_log_lines = {
      "1. Executing HIERARCHY pass (hierarchy, ...).",
      "Warning: Cell top.u_x has unknown internal type $foo.",
      "ERROR: something failed."};
  SessionView view(registry, context);
  view.RefreshLog();
  ASSERT_EQ(view.Log().size(), 3u);
  EXPECT_EQ(view.Log()[0].severity, "info");
  EXPECT_EQ(view.Log()[0].text,
            "1. Executing HIERARCHY pass (hierarchy, ...).");
  EXPECT_EQ(view.Log()[1].severity, "warning");
  EXPECT_EQ(view.Log()[2].severity, "error");
  EXPECT_TRUE(context.engine_log_lines.empty());
  view.RefreshLog();
  EXPECT_EQ(view.Log().size(), 3u);
}

}  // namespace
