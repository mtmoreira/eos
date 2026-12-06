// Unit tests: ui/registry and the core command set.
#include "eos/ui/registry.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>

#include <gtest/gtest.h>

#include "eos/db/odb.h"
#include "eos/io/gds.h"
#include "eos/pd/route.h"

#include "odb/db.h"
#include "odb/dbWireCodec.h"

namespace eos::ui {
namespace {

struct Shell {
  CommandRegistry registry;
  CommandContext ctx;
  Shell() { RegisterCoreCommands(registry); }
  CommandResult Run(const std::string& name,
                    std::vector<std::string> args = {}) {
    return registry.Dispatch(ctx, name, args);
  }
};

TEST(Registry, RegisterAndDispatchCustomCommand) {
  CommandRegistry registry;
  const foundation::Status added = registry.Register(
      "ping", "ping",
      [](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Ok("pong=1");
      });
  ASSERT_TRUE(added.ok());
  const foundation::Status dup = registry.Register(
      "ping", "ping",
      [](CommandContext&, const std::vector<std::string>&) {
        return CommandResult::Ok("pong=2");
      });
  EXPECT_FALSE(dup.ok());
  CommandContext ctx;
  const CommandResult result = registry.Dispatch(ctx, "ping", {});
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.payload, "pong=1");
}

TEST(Registry, UnknownCommandIsAnInvalidCommandDiagnostic) {
  Shell shell;
  const CommandResult result = shell.Run("nope");
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidCommand);
  EXPECT_EQ(std::string(DiagName(result.diag)), "invalid_command");
}

TEST(Registry, CoreSetIsComplete) {
  Shell shell;
  // The count is a contract: adding a command means updating it.
  // S1 adds elaborate and synth_generic; S2 adds synth_map; S3
  // adds synth_opt; S4 adds read_filelist; S7 adds
  // write_verilog, check_equivalence, and synth_report; P1 adds
  // floorplan; U3 adds synth_blocks; U4 adds synth_schematic;
  // U5 adds synth_stats; PR4 adds repair_timing and set_wire_rc;
  // P2 adds place; P3 adds cts; P4 adds route; P6 adds
  // extract_parasitics; P7 adds finish and write_gds; Immediate
  // unit 3 renames create_clock to bind_clock (same slot) and
  // adds create_clock (SDC), create_generated_clock, and the
  // nine M27 commands; Immediate unit 4 adds check_timing;
  // gui_show adds gui_show; Immediate unit 5 adds report_clock.
  // The panel rework adds synth_issues; Immediate unit 6 adds
  // report_constraint; Immediate unit 7 adds
  // report_analysis_coverage; Immediate unit 8 adds write_sdc;
  // Immediate unit 9 adds report_qor, report_bottleneck, and
  // set_bottleneck_capture (three commands: the two reports plus
  // the capture setting the bottleneck report requires before
  // the first timing update).
  // F0 adds write_def, read_lef, and read_def. Immediate unit
  // 10 adds the five check-specific reports:
  // report_global_timing, report_global_slack, report_min_period,
  // report_min_pulse_width and report_clock_gating_check. F2 adds
  // timing_summary. F1 adds synth_summary.
  // Immediate unit 11 adds the twenty collection commands: the
  // C1 vocabulary (get_cells, get_nets, get_pins, get_ports,
  // get_clocks, all_inputs, all_outputs, all_registers,
  // all_clocks), the C2 filter and attribute commands
  // (filter_collection, sort_collection, get_attribute,
  // set_attribute), and the C3 algebra (add_to_collection,
  // append_to_collection, remove_from_collection,
  // compare_collections, index_collection, query_objects,
  // foreach_in_collection). get_objects is the generic alias and
  // exists already, so it adds no pin. F3 adds floorplan_summary.
  // F4 adds place_summary. F13 adds signoff_summary. The
  // waiver-model unit adds set_waiver, list_waivers,
  // remove_waiver, and waiver_coverage (four commands). The
  // F13 DRC engine unit adds drc_run (one command). The
  // per-cell edit unit adds size_cell, swap_cell,
  // insert_buffer, and remove_buffer (four commands).
  // The clock-network unit adds clock_network_summary (one command).
  // The F5 CTS unit adds cts_summary (one command).
  // The F6 route unit adds route_summary (one command).
  // The F7 extract unit adds extract_summary (one command).
  // The F9 ECO unit adds eco_summary (one command).
  // The F13 LVS unit adds lvs_run (one command).
  // The GUI refactor U3 adds synth_files (one command).
  EXPECT_EQ(shell.registry.Names().size(), 132u);
  EXPECT_NE(shell.registry.Find("finish"), nullptr);
  EXPECT_NE(shell.registry.Find("write_gds"), nullptr);
  EXPECT_NE(shell.registry.Find("extract_parasitics"), nullptr);
  EXPECT_NE(shell.registry.Find("bind_clock"), nullptr);
  EXPECT_NE(shell.registry.Find("create_clock"), nullptr);
  EXPECT_NE(shell.registry.Find("create_generated_clock"), nullptr);
  EXPECT_NE(shell.registry.Find("clock_network_summary"), nullptr);
  EXPECT_NE(shell.registry.Find("cts_summary"), nullptr);
  EXPECT_NE(shell.registry.Find("route_summary"), nullptr);
  EXPECT_NE(shell.registry.Find("extract_summary"), nullptr);
  EXPECT_NE(shell.registry.Find("eco_summary"), nullptr);
  EXPECT_NE(shell.registry.Find("lvs_run"), nullptr);
  EXPECT_NE(shell.registry.Find("synth_files"), nullptr);
  EXPECT_NE(shell.registry.Find("gui_show"), nullptr);
  EXPECT_NE(shell.registry.Find("check_timing"), nullptr);
  EXPECT_NE(shell.registry.Find("set_waiver"), nullptr);
  EXPECT_NE(shell.registry.Find("list_waivers"), nullptr);
  EXPECT_NE(shell.registry.Find("remove_waiver"), nullptr);
  EXPECT_NE(shell.registry.Find("waiver_coverage"), nullptr);
  EXPECT_NE(shell.registry.Find("size_cell"), nullptr);
  EXPECT_NE(shell.registry.Find("swap_cell"), nullptr);
  EXPECT_NE(shell.registry.Find("insert_buffer"), nullptr);
  EXPECT_NE(shell.registry.Find("remove_buffer"), nullptr);
  EXPECT_NE(shell.registry.Find("report_clock"), nullptr);
  EXPECT_NE(shell.registry.Find("synth_issues"), nullptr);
  EXPECT_NE(shell.registry.Find("report_constraint"), nullptr);
  EXPECT_NE(shell.registry.Find("report_analysis_coverage"), nullptr);
  EXPECT_NE(shell.registry.Find("report_qor"), nullptr);
  EXPECT_NE(shell.registry.Find("report_bottleneck"), nullptr);
  EXPECT_NE(shell.registry.Find("set_bottleneck_capture"), nullptr);
  EXPECT_NE(shell.registry.Find("report_global_timing"), nullptr);
  EXPECT_NE(shell.registry.Find("report_global_slack"), nullptr);
  EXPECT_NE(shell.registry.Find("report_min_period"), nullptr);
  EXPECT_NE(shell.registry.Find("report_min_pulse_width"), nullptr);
  EXPECT_NE(shell.registry.Find("report_clock_gating_check"), nullptr);
  EXPECT_NE(shell.registry.Find("get_cells"), nullptr);
  EXPECT_NE(shell.registry.Find("get_nets"), nullptr);
  EXPECT_NE(shell.registry.Find("get_pins"), nullptr);
  EXPECT_NE(shell.registry.Find("get_ports"), nullptr);
  EXPECT_NE(shell.registry.Find("get_clocks"), nullptr);
  EXPECT_NE(shell.registry.Find("all_inputs"), nullptr);
  EXPECT_NE(shell.registry.Find("all_outputs"), nullptr);
  EXPECT_NE(shell.registry.Find("all_registers"), nullptr);
  EXPECT_NE(shell.registry.Find("all_clocks"), nullptr);
  EXPECT_NE(shell.registry.Find("filter_collection"), nullptr);
  EXPECT_NE(shell.registry.Find("sort_collection"), nullptr);
  EXPECT_NE(shell.registry.Find("get_attribute"), nullptr);
  EXPECT_NE(shell.registry.Find("set_attribute"), nullptr);
  EXPECT_NE(shell.registry.Find("add_to_collection"), nullptr);
  EXPECT_NE(shell.registry.Find("append_to_collection"), nullptr);
  EXPECT_NE(shell.registry.Find("remove_from_collection"), nullptr);
  EXPECT_NE(shell.registry.Find("compare_collections"), nullptr);
  EXPECT_NE(shell.registry.Find("index_collection"), nullptr);
  EXPECT_NE(shell.registry.Find("query_objects"), nullptr);
  EXPECT_NE(shell.registry.Find("foreach_in_collection"), nullptr);
  EXPECT_NE(shell.registry.Find("floorplan"), nullptr);
  EXPECT_NE(shell.registry.Find("synth_stats"), nullptr);
  EXPECT_NE(shell.registry.Find("synth_summary"), nullptr);
  EXPECT_NE(shell.registry.Find("read_filelist"), nullptr);
  EXPECT_NE(shell.registry.Find("write_verilog"), nullptr);
  EXPECT_NE(shell.registry.Find("check_equivalence"), nullptr);
  EXPECT_NE(shell.registry.Find("synth_report"), nullptr);
  EXPECT_NE(shell.registry.Find("synth_opt"), nullptr);
  EXPECT_NE(shell.registry.Find("create_design"), nullptr);
  EXPECT_NE(shell.registry.Find("restore"), nullptr);
  EXPECT_NE(shell.registry.Find("report_timing"), nullptr);
  EXPECT_NE(shell.registry.Find("synth_map"), nullptr);
  EXPECT_NE(shell.registry.Find("help"), nullptr);
  EXPECT_NE(shell.registry.Find("gui_show"), nullptr);
}

TEST(CoreCommands, DesignLifecycleAndUnclosedDesignDiagnostic) {
  Shell shell;
  const CommandResult no_design = shell.Run("create_net", {"n1"});
  ASSERT_FALSE(no_design.ok);
  EXPECT_EQ(no_design.diag, Diag::kUnclosedDesign);

  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  const CommandResult again = shell.Run("create_design", {"other"});
  ASSERT_FALSE(again.ok);
  EXPECT_EQ(again.diag, Diag::kInvalidState);

  const CommandResult current = shell.Run("current_design");
  ASSERT_TRUE(current.ok);
  EXPECT_NE(current.payload.find("design=top"), std::string::npos);
  EXPECT_NE(current.payload.find("revision=0"), std::string::npos);
  ASSERT_TRUE(shell.Run("close_design").ok);
  EXPECT_EQ(shell.Run("current_design").diag, Diag::kUnclosedDesign);
}

TEST(CoreCommands, BuildADesignThroughCommands) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_cell", {"dff"}).ok);
  ASSERT_TRUE(shell.Run("create_cell", {"pad", "-macro"}).ok);
  ASSERT_TRUE(shell.Run("create_instance", {"u1", "dff"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_net", {"clk_net"}).ok);
  const CommandResult pin = shell.Run("connect", {"u1", "CK", "clk_net"});
  ASSERT_TRUE(pin.ok);
  EXPECT_NE(pin.payload.find("name=u1/CK"), std::string::npos);

  const CommandResult bad_cell = shell.Run("create_instance", {"u2", "nope"});
  ASSERT_FALSE(bad_cell.ok);
  EXPECT_EQ(bad_cell.diag, Diag::kNotFound);
  const CommandResult bad_dir = shell.Run("create_port", {"x", "sideways"});
  EXPECT_FALSE(bad_dir.ok);
}

TEST(CoreCommands, UnsupportedOptionsAreRejectedNeverIgnored) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  const CommandResult result = shell.Run("create_cell", {"c1", "-bogus"});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidArgument);
  EXPECT_NE(result.message.find("unsupported option"),
            std::string::npos);
  // And the rejected command created nothing.
  EXPECT_TRUE(shell.ctx.project.design
                  ->Find(foundation::ObjectKind::kCell, "c1")
                  .is_null());
}

TEST(CoreCommands, ConstraintsReportTheirBindingHonestly) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  const CommandResult bound = shell.Run("bind_clock", {"c1", "clk"});
  ASSERT_TRUE(bound.ok);
  EXPECT_NE(bound.payload.find("status=bound"), std::string::npos);

  const CommandResult unresolved =
      shell.Run("bind_clock", {"c2", "missing_clk"});
  ASSERT_TRUE(unresolved.ok);  // the command succeeded...
  EXPECT_NE(unresolved.payload.find("status=unresolved"),
            std::string::npos);  // ...and says so, loudly.

  const CommandResult coverage = shell.Run("constraint_coverage");
  ASSERT_TRUE(coverage.ok);
  EXPECT_NE(coverage.payload.find("total=2"), std::string::npos);
  EXPECT_NE(coverage.payload.find("complete=0"), std::string::npos);

  ASSERT_TRUE(shell.Run("create_port", {"missing_clk", "in"}).ok);
  const CommandResult rebound = shell.Run("rebind_constraints");
  ASSERT_TRUE(rebound.ok);
  EXPECT_NE(rebound.payload.find("bound=2"), std::string::npos);
  EXPECT_NE(rebound.payload.find("complete=1"), std::string::npos);
}

TEST(CoreCommands, CollectionsAreLiveHandlesWithGlobMatching) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_net", {"n1"}).ok);
  ASSERT_TRUE(shell.Run("create_net", {"n2"}).ok);
  ASSERT_TRUE(shell.Run("create_net", {"clk_net"}).ok);
  const CommandResult got = shell.Run("get_objects", {"net", "n*"});
  ASSERT_TRUE(got.ok);
  EXPECT_NE(got.payload.find("collection=eos_coll_1"), std::string::npos);
  EXPECT_NE(got.payload.find("count=2"), std::string::npos);
  const CommandResult size = shell.Run("sizeof_collection", {"eos_coll_1"});
  ASSERT_TRUE(size.ok);
  EXPECT_EQ(size.payload, "count=2");
  const CommandResult list = shell.Run("list_collection", {"eos_coll_1"});
  ASSERT_TRUE(list.ok);
  EXPECT_EQ(list.payload, "n1\nn2");
  const CommandResult unknown = shell.Run("sizeof_collection", {"nope"});
  ASSERT_FALSE(unknown.ok);
}

TEST(CoreCommands, TransactionsAndReportsThroughCommands) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  const CommandResult report =
      shell.Run("register_report", {"timing", "pass"});
  ASSERT_TRUE(report.ok);
  EXPECT_NE(report.payload.find("artifact=1"), std::string::npos);

  ASSERT_TRUE(shell.Run("begin_transaction", {"place"}).ok);
  const CommandResult twice = shell.Run("begin_transaction", {"again"});
  EXPECT_FALSE(twice.ok);
  EXPECT_EQ(twice.diag, Diag::kInvalidState);
  EXPECT_NE(twice.message.find("a transaction is already pending"),
            std::string::npos);
  const CommandResult committed = shell.Run("commit_transaction", {"pass"});
  ASSERT_TRUE(committed.ok);
  EXPECT_EQ(committed.payload, "revision=1");

  const CommandResult status = shell.Run("report_status", {"1"});
  ASSERT_TRUE(status.ok);
  EXPECT_NE(status.payload.find("valid=1"), std::string::npos);
  EXPECT_NE(status.payload.find("current=0"), std::string::npos);

  ASSERT_TRUE(shell.Run("rollback", {"0"}).ok);
  EXPECT_EQ(shell.Run("current_revision").payload, "revision=0");
  const CommandResult restored = shell.Run("report_status", {"1"});
  EXPECT_NE(restored.payload.find("current=1"), std::string::npos);
}

TEST(CoreCommands, CheckpointAndRestoreRoundTripTheWholeProject) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(shell.Run("bind_clock", {"c1", "clk"}).ok);
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("begin_transaction", {"place"}).ok);
  ASSERT_TRUE(shell.Run("commit_transaction", {"pass"}).ok);
  ASSERT_TRUE(shell.Run("register_report", {"timing", "pass"}).ok);
  const CommandResult before = shell.Run("current_design");
  ASSERT_TRUE(before.ok);

  const std::string path = "registry_test_project.eosproj";
  std::remove(path.c_str());
  const CommandResult saved = shell.Run("checkpoint", {path});
  ASSERT_TRUE(saved.ok);
  EXPECT_EQ(saved.payload, "checkpoint=" + path);

  // Restore into a fresh context reproduces the project: design,
  // scenarios, constraints and the ledger revision alike.
  Shell fresh;
  const CommandResult restored = fresh.Run("restore", {path});
  ASSERT_TRUE(restored.ok);
  EXPECT_NE(restored.payload.find("design=top"), std::string::npos);
  EXPECT_NE(restored.payload.find("revision=1"), std::string::npos);
  EXPECT_NE(restored.payload.find("unresolved=0"), std::string::npos);
  // The report registered before the checkpoint is project state:
  // its binding restores with the project and the gate passes it in
  // the fresh context (Phase 2 unit 2.0).
  EXPECT_NE(restored.payload.find("bindings_restored=1"), std::string::npos);
  EXPECT_NE(restored.payload.find("bindings_dropped=0"), std::string::npos);
  const CommandResult gate = fresh.Run("export_check", {"timing"});
  ASSERT_TRUE(gate.ok);
  EXPECT_NE(gate.payload.find("export=pass"), std::string::npos);
  const CommandResult after = fresh.Run("current_design");
  ASSERT_TRUE(after.ok);
  EXPECT_EQ(after.payload, before.payload);
  EXPECT_NE(fresh.Run("list_scenarios").payload.find("func_tt"),
            std::string::npos);
  EXPECT_NE(fresh.Run("list_constraints").payload.find("status=bound"),
            std::string::npos);
  const CommandResult report = fresh.Run("report_status", {"1"});
  ASSERT_TRUE(report.ok);
  EXPECT_NE(report.payload.find("current=1"), std::string::npos);

  // A corrupt project file is refused and leaves the live project
  // exactly as it was.
  Shell live;
  ASSERT_TRUE(live.Run("create_design", {"live"}).ok);
  {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    std::string corrupt = buffer.str();
    const std::size_t mid = corrupt.size() / 2;
    corrupt[mid] = corrupt[mid] == 'a' ? 'b' : 'a';
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << corrupt;
  }
  const CommandResult refused = live.Run("restore", {path});
  EXPECT_FALSE(refused.ok);
  EXPECT_EQ(refused.diag, Diag::kInvalidArgument);
  EXPECT_NE(refused.message.find("checksum mismatch"),
            std::string::npos);
  EXPECT_NE(refused.message.find("corrupt"), std::string::npos);
  const CommandResult still = live.Run("current_design");
  ASSERT_TRUE(still.ok);
  EXPECT_NE(still.payload.find("design=live"), std::string::npos);
  std::remove(path.c_str());
}

TEST(CoreCommands, ExportCheckPassesAndNamesEveryBlockerKind) {
  // The passing form: a current, proven report and complete
  // coverage carry the verified_pass diagnostic.
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(shell.Run("bind_clock", {"c1", "clk"}).ok);
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("register_report", {"timing", "pass"}).ok);
  const CommandResult pass = shell.Run("export_check", {"timing"});
  ASSERT_TRUE(pass.ok);
  EXPECT_EQ(pass.diag, Diag::kVerifiedPass);
  EXPECT_EQ(std::string(DiagName(pass.diag)), "verified_pass");
  EXPECT_NE(pass.payload.find("export=pass"), std::string::npos);

  // Missing: proof_unknown, and the blocker names the report.
  const CommandResult missing = shell.Run("export_check", {"nope"});
  ASSERT_FALSE(missing.ok);
  EXPECT_EQ(missing.diag, Diag::kProofUnknown);
  EXPECT_NE(missing.payload.find("blocker=missing"), std::string::npos);
  EXPECT_NE(missing.payload.find("report=nope"), std::string::npos);

  // Stale: a commit that does not invalidate ages the report out.
  ASSERT_TRUE(shell.Run("begin_transaction", {"place"}).ok);
  ASSERT_TRUE(shell.Run("commit_transaction", {"pass"}).ok);
  const CommandResult stale = shell.Run("export_check", {"timing"});
  ASSERT_FALSE(stale.ok);
  EXPECT_EQ(stale.diag, Diag::kProofUnknown);
  EXPECT_NE(stale.payload.find("blocker=stale"), std::string::npos);

  // Coverage: an unresolved constraint blocks even a fresh report.
  Shell uncovered;
  ASSERT_TRUE(uncovered.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(uncovered.Run("bind_clock", {"c1", "missing_clk"}).ok);
  ASSERT_TRUE(uncovered.Run("register_report", {"timing", "pass"}).ok);
  const CommandResult blocked = uncovered.Run("export_check", {"timing"});
  ASSERT_FALSE(blocked.ok);
  EXPECT_NE(blocked.payload.find("blocker=coverage_incomplete"),
            std::string::npos);

  // Proof: a report registered without a pass blocks on its proof.
  Shell unproven;
  ASSERT_TRUE(unproven.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(unproven.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(unproven.Run("bind_clock", {"c1", "clk"}).ok);
  ASSERT_TRUE(unproven.Run("register_report", {"timing"}).ok);
  const CommandResult proof = unproven.Run("export_check", {"timing"});
  ASSERT_FALSE(proof.ok);
  EXPECT_NE(proof.payload.find("blocker=proof_not_pass"),
            std::string::npos);

  // export_check with no reports named is a usage error, and with
  // no design open it is the unclosed-design diagnostic.
  Shell empty;
  const CommandResult no_reports = empty.Run("export_check");
  EXPECT_FALSE(no_reports.ok);
  EXPECT_EQ(no_reports.diag, Diag::kInvalidArgument);
  EXPECT_NE(no_reports.message.find("usage: eos::export_check"),
            std::string::npos);
  const CommandResult no_design = empty.Run("export_check", {"timing"});
  EXPECT_FALSE(no_design.ok);
  EXPECT_EQ(no_design.diag, Diag::kUnclosedDesign);
  EXPECT_NE(no_design.message.find(
                "no design is open (see eos::create_design)"),
            std::string::npos);
}

TEST(CoreCommands, ScenariosAndListCommands) {
  Shell shell;
  const CommandResult made =
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"});
  ASSERT_TRUE(made.ok);
  const CommandResult dup =
      shell.Run("create_scenario", {"other", "func", "tt", "estimate"});
  ASSERT_FALSE(dup.ok);
  const CommandResult list = shell.Run("list_scenarios");
  EXPECT_NE(list.payload.find("func_tt"), std::string::npos);
  const CommandResult commands = shell.Run("list_commands");
  ASSERT_TRUE(commands.ok);
  EXPECT_NE(commands.payload.find("create_design"), std::string::npos);
  EXPECT_NE(commands.payload.find("checkpoint"), std::string::npos);
}

namespace {

// The unit 2.2 STA fixture, reused for the timing commands: the
// reg-to-reg delay is 0.6 ns by construction, so a 10 ns clock
// gives worst slack 9.4 ns (the pinned upstream value).
const char kTimingLiberty[] = R"LIB(library (eos_fixture) {
  delay_model : "table_lookup";
  time_unit : "1ns";
  voltage_unit : "1v";
  capacitive_load_unit (1,pF);
  current_unit : "1mA";
  pulling_resistance_unit : "1kohm";
  leakage_power_unit : "1pW";
  input_threshold_pct_rise : 50;
  input_threshold_pct_fall : 50;
  output_threshold_pct_rise : 50;
  output_threshold_pct_fall : 50;
  slew_lower_threshold_pct_rise : 30;
  slew_lower_threshold_pct_fall : 30;
  slew_upper_threshold_pct_rise : 70;
  slew_upper_threshold_pct_fall : 70;
  slew_derate_from_library : 1.0;
  nom_process : 1.0;
  nom_temperature : 25.0;
  nom_voltage : 1.0;
  cell (DFF) {
    area : 10.0;
    ff (IQ, IQN) {
      next_state : "D";
      clocked_on : "CK";
    }
    pin (D) {
      direction : input;
      capacitance : 0.001;
      timing () {
        related_pin : "CK";
        timing_type : setup_rising;
        rise_constraint (scalar) { values ("0.1"); }
        fall_constraint (scalar) { values ("0.1"); }
      }
      timing () {
        related_pin : "CK";
        timing_type : hold_rising;
        rise_constraint (scalar) { values ("0.05"); }
        fall_constraint (scalar) { values ("0.05"); }
      }
    }
    pin (CK) {
      direction : input;
      capacitance : 0.001;
      clock : true;
    }
    pin (Q) {
      direction : output;
      function : "IQ";
      timing () {
        related_pin : "CK";
        timing_type : rising_edge;
        cell_rise (scalar) { values ("0.2"); }
        cell_fall (scalar) { values ("0.2"); }
        rise_transition (scalar) { values ("0.1"); }
        fall_transition (scalar) { values ("0.1"); }
      }
    }
  }
  cell (BUF) {
    area : 2.0;
    pin (A) {
      direction : input;
      capacitance : 0.001;
    }
    pin (Y) {
      direction : output;
      function : "A";
      timing () {
        related_pin : "A";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.3"); }
        cell_fall (scalar) { values ("0.3"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
    }
  }
}
)LIB";

const char kTimingVerilog[] = R"V(module top (clk, d, q);
  input clk, d;
  output q;
  wire n1, n2;
  DFF r1 (.D(d), .CK(clk), .Q(n1));
  BUF u1 (.A(n1), .Y(n2));
  DFF r2 (.D(n2), .CK(clk), .Q(q));
endmodule
)V";

const char kTimingSdc[] =
    "create_clock -name clk -period 10 [get_ports clk]\n";

// The two-path fixture library for get_timing_paths: the base
// fixture cells plus a MUX whose A input is the slow arc
// (0.4 ns) and whose B input is the fast one (0.1 ns).
const char kTimingLibertyTwoPath[] = R"LIB(library (eos_fixture) {
  delay_model : "table_lookup";
  time_unit : "1ns";
  voltage_unit : "1v";
  capacitive_load_unit (1,pF);
  current_unit : "1mA";
  pulling_resistance_unit : "1kohm";
  leakage_power_unit : "1pW";
  input_threshold_pct_rise : 50;
  input_threshold_pct_fall : 50;
  output_threshold_pct_rise : 50;
  output_threshold_pct_fall : 50;
  slew_lower_threshold_pct_rise : 30;
  slew_lower_threshold_pct_fall : 30;
  slew_upper_threshold_pct_rise : 70;
  slew_upper_threshold_pct_fall : 70;
  slew_derate_from_library : 1.0;
  nom_process : 1.0;
  nom_temperature : 25.0;
  nom_voltage : 1.0;
  cell (DFF) {
    area : 10.0;
    ff (IQ, IQN) {
      next_state : "D";
      clocked_on : "CK";
    }
    pin (D) {
      direction : input;
      capacitance : 0.001;
      timing () {
        related_pin : "CK";
        timing_type : setup_rising;
        rise_constraint (scalar) { values ("0.1"); }
        fall_constraint (scalar) { values ("0.1"); }
      }
      timing () {
        related_pin : "CK";
        timing_type : hold_rising;
        rise_constraint (scalar) { values ("0.05"); }
        fall_constraint (scalar) { values ("0.05"); }
      }
    }
    pin (CK) {
      direction : input;
      capacitance : 0.001;
      clock : true;
    }
    pin (Q) {
      direction : output;
      function : "IQ";
      timing () {
        related_pin : "CK";
        timing_type : rising_edge;
        cell_rise (scalar) { values ("0.2"); }
        cell_fall (scalar) { values ("0.2"); }
        rise_transition (scalar) { values ("0.1"); }
        fall_transition (scalar) { values ("0.1"); }
      }
    }
  }
  cell (BUF) {
    area : 2.0;
    pin (A) {
      direction : input;
      capacitance : 0.001;
    }
    pin (Y) {
      direction : output;
      function : "A";
      timing () {
        related_pin : "A";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.3"); }
        cell_fall (scalar) { values ("0.3"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
    }
  }
  cell (MUX) {
    area : 3.0;
    pin (A) {
      direction : input;
      capacitance : 0.001;
    }
    pin (B) {
      direction : input;
      capacitance : 0.001;
    }
    pin (S) {
      direction : input;
      capacitance : 0.001;
    }
    pin (Y) {
      direction : output;
      function : "(A*S)+(B*!S)";
      timing () {
        related_pin : "A";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.4"); }
        cell_fall (scalar) { values ("0.4"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
      timing () {
        related_pin : "B";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.1"); }
        cell_fall (scalar) { values ("0.1"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
    }
  }
}
)LIB";

// The two-path fixture netlist: two flops drive r2/D through a
// mux, so two distinct paths reach one endpoint. The slow path
// (via r1, u1, m1/A) arrives at 0.2 + 0.3 + 0.4 = 0.9 ns and
// slacks 9.0 ns; the fast path (via r3, u2, m1/B) arrives at
// 0.2 + 0.3 + 0.1 = 0.6 ns and slacks 9.3 ns.
const char kTimingVerilogTwoPath[] = R"V(module top (clk, d, d2, sel, q);
  input clk, d, d2, sel;
  output q;
  wire n1, n2, n3, n4, n5;
  DFF r1 (.D(d), .CK(clk), .Q(n1));
  BUF u1 (.A(n1), .Y(n2));
  DFF r3 (.D(d2), .CK(clk), .Q(n3));
  BUF u2 (.A(n3), .Y(n4));
  MUX m1 (.A(n2), .B(n4), .S(sel), .Y(n5));
  DFF r2 (.D(n5), .CK(clk), .Q(q));
endmodule
)V";

// The placement-query Liberty (full-flow GUI unit F4): the
// single cell the floorplan fixture uses, BUFX2, with a scalar
// 0.3 ns arc, so a timed place run on that fixture measures a
// real post-place slack. The area matches the LEF macro size
// (0.46 by 2.72 microns) used for the rectangle assertions.
const char kPlaceLiberty[] = R"LIB(library (eos_place) {
  delay_model : "table_lookup";
  time_unit : "1ns";
  voltage_unit : "1v";
  capacitive_load_unit (1,pF);
  current_unit : "1mA";
  pulling_resistance_unit : "1kohm";
  leakage_power_unit : "1pW";
  input_threshold_pct_rise : 50;
  input_threshold_pct_fall : 50;
  output_threshold_pct_rise : 50;
  output_threshold_pct_fall : 50;
  slew_lower_threshold_pct_rise : 30;
  slew_lower_threshold_pct_fall : 30;
  slew_upper_threshold_pct_rise : 70;
  slew_upper_threshold_pct_fall : 70;
  slew_derate_from_library : 1.0;
  nom_process : 1.0;
  nom_temperature : 25.0;
  nom_voltage : 1.0;
  cell (BUFX2) {
    area : 2.72;
    pin (A) {
      direction : input;
      capacitance : 0.001;
    }
    pin (Y) {
      direction : output;
      function : "A";
      timing () {
        related_pin : "A";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.3"); }
        cell_fall (scalar) { values ("0.3"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
    }
  }
}
)LIB";

// The placement-query SDC (full-flow GUI unit F4): a virtual
// clock plus input and output delays on the fixture's ports,
// so STA on the combinational two-buffer fixture has a
// constrained path to measure. The fixture has no clock port,
// so a create_clock on a port would fail at analysis time.
const char kPlaceSdc[] =
    "create_clock -name vclk -period 10\n"
    "set_input_delay 1.0 -clock vclk [get_ports in1]\n"
    "set_output_delay 1.0 -clock vclk [get_ports out1]\n";

// The electrical variant of the timing fixture (unit F5):
// the buffer output u1/Y violates all three electrical
// limits by construction; see the note above
// kLibertyElectrical in the STA facade tests for the
// expected values.
const char kTimingLibertyElectrical[] = R"LIB(library (eos_fixture_elec) {
  delay_model : "table_lookup";
  time_unit : "1ns";
  voltage_unit : "1v";
  capacitive_load_unit (1,pF);
  current_unit : "1mA";
  pulling_resistance_unit : "1kohm";
  leakage_power_unit : "1pW";
  input_threshold_pct_rise : 50;
  input_threshold_pct_fall : 50;
  output_threshold_pct_rise : 50;
  output_threshold_pct_fall : 50;
  slew_lower_threshold_pct_rise : 30;
  slew_lower_threshold_pct_fall : 30;
  slew_upper_threshold_pct_rise : 70;
  slew_upper_threshold_pct_fall : 70;
  slew_derate_from_library : 1.0;
  nom_process : 1.0;
  nom_temperature : 25.0;
  nom_voltage : 1.0;

  cell (DFF) {
    area : 10.0;
    ff (IQ, IQN) {
      next_state : "D";
      clocked_on : "CK";
    }
    pin (D) {
      direction : input;
      capacitance : 0.01;
      fanout_load : 2.0;
      timing () {
        related_pin : "CK";
        timing_type : setup_rising;
        rise_constraint (scalar) { values ("0.1"); }
        fall_constraint (scalar) { values ("0.1"); }
      }
      timing () {
        related_pin : "CK";
        timing_type : hold_rising;
        rise_constraint (scalar) { values ("0.05"); }
        fall_constraint (scalar) { values ("0.05"); }
      }
    }
    pin (CK) {
      direction : input;
      capacitance : 0.001;
      clock : true;
    }
    pin (Q) {
      direction : output;
      function : "IQ";
      timing () {
        related_pin : "CK";
        timing_type : rising_edge;
        cell_rise (scalar) { values ("0.2"); }
        cell_fall (scalar) { values ("0.2"); }
        rise_transition (scalar) { values ("0.1"); }
        fall_transition (scalar) { values ("0.1"); }
      }
    }
  }

  cell (BUF) {
    area : 2.0;
    pin (A) {
      direction : input;
      capacitance : 0.001;
    }
    pin (Y) {
      direction : output;
      function : "A";
      max_transition : 0.04;
      max_capacitance : 0.001;
      max_fanout : 1.0;
      timing () {
        related_pin : "A";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.3"); }
        cell_fall (scalar) { values ("0.3"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
    }
  }
}
)LIB";

const char kTimingSdcTight[] =
    "create_clock -name clk -period 0.5 [get_ports clk]\n";

const char kTimingSdcMinPulseWidth[] =
    "create_clock -name clk -period 10 [get_ports clk]\n"
    "set_min_pulse_width 1.0 [get_pins r1/CK]\n"
    "set_min_pulse_width 1.0 [get_pins r2/CK]\n";

// The gated-clock fixture liberty: the timing fixture cells plus
// an AND2, so the second flop's clock can be gated by an AND
// whose enable is a primary input (untested gating checks) or a
// flop output (tested gating checks).
const char kTimingLibertyGated[] = R"LIB(library (eos_fixture_gated) {
  delay_model : "table_lookup";
  time_unit : "1ns";
  voltage_unit : "1v";
  capacitive_load_unit (1,pF);
  current_unit : "1mA";
  pulling_resistance_unit : "1kohm";
  leakage_power_unit : "1pW";
  input_threshold_pct_rise : 50;
  input_threshold_pct_fall : 50;
  output_threshold_pct_rise : 50;
  output_threshold_pct_fall : 50;
  slew_lower_threshold_pct_rise : 30;
  slew_lower_threshold_pct_fall : 30;
  slew_upper_threshold_pct_rise : 70;
  slew_upper_threshold_pct_fall : 70;
  slew_derate_from_library : 1.0;
  nom_process : 1.0;
  nom_temperature : 25.0;
  nom_voltage : 1.0;
  cell (DFF) {
    area : 10.0;
    ff (IQ, IQN) {
      next_state : "D";
      clocked_on : "CK";
    }
    pin (D) {
      direction : input;
      capacitance : 0.001;
      timing () {
        related_pin : "CK";
        timing_type : setup_rising;
        rise_constraint (scalar) { values ("0.1"); }
        fall_constraint (scalar) { values ("0.1"); }
      }
      timing () {
        related_pin : "CK";
        timing_type : hold_rising;
        rise_constraint (scalar) { values ("0.05"); }
        fall_constraint (scalar) { values ("0.05"); }
      }
    }
    pin (CK) {
      direction : input;
      capacitance : 0.001;
      clock : true;
    }
    pin (Q) {
      direction : output;
      function : "IQ";
      timing () {
        related_pin : "CK";
        timing_type : rising_edge;
        cell_rise (scalar) { values ("0.2"); }
        cell_fall (scalar) { values ("0.2"); }
        rise_transition (scalar) { values ("0.1"); }
        fall_transition (scalar) { values ("0.1"); }
      }
    }
  }
  cell (BUF) {
    area : 2.0;
    pin (A) {
      direction : input;
      capacitance : 0.001;
    }
    pin (Y) {
      direction : output;
      function : "A";
      timing () {
        related_pin : "A";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.3"); }
        cell_fall (scalar) { values ("0.3"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
    }
  }
  cell (AND2) {
    area : 4.0;
    pin (A) {
      direction : input;
      capacitance : 0.001;
    }
    pin (B) {
      direction : input;
      capacitance : 0.001;
    }
    pin (Y) {
      direction : output;
      function : "A & B";
      timing () {
        related_pin : "A";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.3"); }
        cell_fall (scalar) { values ("0.3"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
      timing () {
        related_pin : "B";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.3"); }
        cell_fall (scalar) { values ("0.3"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
    }
  }
}
)LIB";

// The gated-clock fixture: the second flop's clock is gated by
// an AND2 whose enable is the unclocked primary input e, so the
// gating checks live on the enable pin of the gate itself
// (g1/B) and are untested with no clocked startpoint.
const char kTimingVerilogGated[] = R"V(module top (clk, e, d, q);
  input clk, e, d;
  output q;
  wire n1, n2, gclk;

  AND2 g1 (.A(clk), .B(e), .Y(gclk));
  DFF r1 (.D(d), .CK(clk), .Q(n1));
  BUF u1 (.A(n1), .Y(n2));
  DFF r2 (.D(n2), .CK(gclk), .Q(q));
endmodule
)V";

// The tested gated-clock fixture: the enable is driven by a
// flop clocked by clk, so a clocked path reaches the enable
// and the coverage marks the gating checks tested. Note the
// engine produces no gated-clock path end for this session,
// so the gating report lists the checks with unmeasured
// slacks (see ReportClockGatingCheck.TestedEnableReportsNoMeasuredSlack);
// the 9.8/0.2 ns values a hand calculation gives are NOT
// asserted, because the engine never measures them.
const char kTimingVerilogGatedTested[] = R"V(module top (clk, d, q);
  input clk, d;
  output q;
  wire n1, n2, gclk, e;

  DFF r0 (.D(d), .CK(clk), .Q(e));
  AND2 g1 (.A(clk), .B(e), .Y(gclk));
  DFF r1 (.D(d), .CK(clk), .Q(n1));
  BUF u1 (.A(n1), .Y(n2));
  DFF r2 (.D(n2), .CK(gclk), .Q(q));
endmodule
)V";

const char kTimingLef[] = R"LEF(VERSION 5.8 ;
BUSBITCHARS "[]" ;
DIVIDERCHAR "/" ;
UNITS
  DATABASE MICRONS 1000 ;
END UNITS
MANUFACTURINGGRID 0.005 ;
SITE core
  CLASS CORE ;
  SIZE 0.46 BY 2.72 ;
END core
LAYER metal1
  TYPE ROUTING ;
  DIRECTION HORIZONTAL ;
  PITCH 0.19 ;
  WIDTH 0.065 ;
END metal1
MACRO BUFX2
  CLASS CORE ;
  ORIGIN 0 0 ;
  SIZE 0.46 BY 2.72 ;
  SITE core ;
  PIN A
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END A
  PIN Y
    DIRECTION OUTPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.35 -0.05 0.45 0.05 ;
    END
  END Y
END BUFX2
END LIBRARY
)LEF";

// Route command fixture: kTimingLef plus a second, vertical
// routing layer. kTimingLef itself carries only metal1, so a
// route test built on it can never report layer_2; the shared
// fixture stays untouched and only the route test uses this one.
const char kRouteLef[] = R"LEF(VERSION 5.8 ;
BUSBITCHARS "[]" ;
DIVIDERCHAR "/" ;
UNITS
  DATABASE MICRONS 1000 ;
END UNITS
MANUFACTURINGGRID 0.005 ;
SITE core
  CLASS CORE ;
  SIZE 0.46 BY 2.72 ;
END core
LAYER metal1
  TYPE ROUTING ;
  DIRECTION HORIZONTAL ;
  PITCH 0.19 ;
  WIDTH 0.06 ;
END metal1
LAYER via1
  TYPE CUT ;
  WIDTH 0.06 ;
END via1
LAYER metal2
  TYPE ROUTING ;
  DIRECTION VERTICAL ;
  PITCH 0.19 ;
  WIDTH 0.06 ;
END metal2
VIA VIA12
  LAYER metal1 ;
    RECT -0.05 -0.05 0.05 0.05 ;
  LAYER via1 ;
    RECT -0.03 -0.03 0.03 0.03 ;
  LAYER metal2 ;
    RECT -0.05 -0.05 0.05 0.05 ;
END VIA12
MACRO BUFX2
  CLASS CORE ;
  ORIGIN 0 0 ;
  SIZE 0.46 BY 2.72 ;
  SITE core ;
  PIN A
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT 0.05 0.05 0.25 0.25 ;
    END
  END A
  PIN Y
    DIRECTION OUTPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT 0.26 0.05 0.46 0.25 ;
    END
  END Y
END BUFX2
END LIBRARY
)LEF";

// P7: the route fixture plus filler masters (LEF CLASS CORE
// SPACER), so eos::finish has filler cells to place. The DEF stays
// kFloorplanDef: plain finish needs no supply nets, and the -pdn
// grid path is covered by the pd.finish unit tests.
const char kFinishLef[] = R"LEF(VERSION 5.8 ;
BUSBITCHARS "[]" ;
DIVIDERCHAR "/" ;
UNITS
  DATABASE MICRONS 1000 ;
END UNITS
MANUFACTURINGGRID 0.005 ;
SITE core
  CLASS CORE ;
  SIZE 0.46 BY 2.72 ;
END core
LAYER metal1
  TYPE ROUTING ;
  DIRECTION HORIZONTAL ;
  PITCH 0.19 ;
  WIDTH 0.06 ;
END metal1
LAYER via1
  TYPE CUT ;
  WIDTH 0.06 ;
END via1
LAYER metal2
  TYPE ROUTING ;
  DIRECTION VERTICAL ;
  PITCH 0.19 ;
  WIDTH 0.06 ;
END metal2
VIA VIA12
  LAYER metal1 ;
    RECT -0.05 -0.05 0.05 0.05 ;
  LAYER via1 ;
    RECT -0.03 -0.03 0.03 0.03 ;
  LAYER metal2 ;
    RECT -0.05 -0.05 0.05 0.05 ;
END VIA12
MACRO BUFX2
  CLASS CORE ;
  ORIGIN 0 0 ;
  SIZE 0.46 BY 2.72 ;
  SITE core ;
  PIN A
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT 0.05 0.05 0.25 0.25 ;
    END
  END A
  PIN Y
    DIRECTION OUTPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT 0.26 0.05 0.46 0.25 ;
    END
  END Y
END BUFX2
MACRO FILL1
  CLASS CORE SPACER ;
  ORIGIN 0 0 ;
  SIZE 0.46 BY 2.72 ;
  SITE core ;
END FILL1
MACRO FILL2
  CLASS CORE SPACER ;
  ORIGIN 0 0 ;
  SIZE 0.92 BY 2.72 ;
  SITE core ;
END FILL2
END LIBRARY
)LEF";

const char kTimingDef[] = R"DEF(VERSION 5.8 ;
DIVIDERCHAR "/" ;
BUSBITCHARS "[]" ;
DESIGN top ;
UNITS DISTANCE MICRONS 1000 ;
DIEAREA ( 0 0 ) ( 10000 10000 ) ;
COMPONENTS 2 ;
- u1 BUFX2 + PLACED ( 1000 1000 ) N ;
- u2 BUFX2 + PLACED ( 2000 1000 ) N ;
END COMPONENTS
PINS 2 ;
- in1 + NET n_in + DIRECTION INPUT + USE SIGNAL + PLACED ( 0 5000 ) N ;
- out1 + NET n_out + DIRECTION OUTPUT + USE SIGNAL + PLACED ( 10000 5000 ) N ;
END PINS
NETS 3 ;
- n_in ( PIN in1 ) ( u1 A ) ;
- n_mid ( u1 Y ) ( u2 A ) ;
- n_out ( u2 Y ) ( PIN out1 ) ;
END NETS
END DESIGN
)DEF";

// The closure fixture (Phase 2 unit 2.5): the sizing chain with
// two drive variants. By construction the weak variant's delay
// (0.8 ns) makes the setup slack -0.1 ns at the 1 ns clock and
// the strong variant's (0.2 ns) makes it +0.5 ns, so one
// close_timing iteration must close it. The variant names follow
// the trailing-drive-number convention the command derives
// families from.
const char kClosureLef[] = R"LEF(VERSION 5.8 ;
BUSBITCHARS "[]" ;
DIVIDERCHAR "/" ;
UNITS
  DATABASE MICRONS 1000 ;
END UNITS
MANUFACTURINGGRID 0.005 ;
SITE core
  CLASS CORE ;
  SIZE 0.46 BY 2.72 ;
END core
LAYER metal1
  TYPE ROUTING ;
  DIRECTION HORIZONTAL ;
  PITCH 0.19 ;
  WIDTH 0.065 ;
END metal1
MACRO DFF
  CLASS CORE ;
  ORIGIN 0 0 ;
  SIZE 0.46 BY 2.72 ;
  SITE core ;
  PIN D
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END D
  PIN CK
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END CK
  PIN Q
    DIRECTION OUTPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END Q
END DFF
MACRO BUF_X1
  CLASS CORE ;
  ORIGIN 0 0 ;
  SIZE 0.46 BY 2.72 ;
  SITE core ;
  PIN A
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END A
  PIN Y
    DIRECTION OUTPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END Y
END BUF_X1
MACRO BUF_X2
  CLASS CORE ;
  ORIGIN 0 0 ;
  SIZE 0.46 BY 2.72 ;
  SITE core ;
  PIN A
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END A
  PIN Y
    DIRECTION OUTPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END Y
END BUF_X2
END LIBRARY
)LEF";

const char kClosureDef[] = R"DEF(VERSION 5.8 ;
DIVIDERCHAR "/" ;
BUSBITCHARS "[]" ;
DESIGN top ;
UNITS DISTANCE MICRONS 1000 ;
DIEAREA ( 0 0 ) ( 10000 10000 ) ;
COMPONENTS 3 ;
- r1 DFF + PLACED ( 1000 1000 ) N ;
- u1 BUF_X1 + PLACED ( 2000 1000 ) N ;
- r2 DFF + PLACED ( 3000 1000 ) N ;
END COMPONENTS
PINS 3 ;
- clk + NET clk + DIRECTION INPUT + USE SIGNAL + PLACED ( 0 5000 ) N ;
- d + NET d + DIRECTION INPUT + USE SIGNAL + PLACED ( 0 6000 ) N ;
- q + NET q + DIRECTION OUTPUT + USE SIGNAL + PLACED ( 10000 5000 ) N ;
END PINS
NETS 5 ;
- clk ( PIN clk ) ( r1 CK ) ( r2 CK ) ;
- d ( PIN d ) ( r1 D ) ;
- n1 ( r1 Q ) ( u1 A ) ;
- n2 ( u1 Y ) ( r2 D ) ;
- q ( r2 Q ) ( PIN q ) ;
END NETS
END DESIGN
)DEF";

const char kClosureLiberty[] = R"LIB(library (eos_closure_fixture) {
  delay_model : "table_lookup";
  time_unit : "1ns";
  voltage_unit : "1v";
  capacitive_load_unit (1,pF);
  current_unit : "1mA";
  pulling_resistance_unit : "1kohm";
  leakage_power_unit : "1pW";
  input_threshold_pct_rise : 50;
  input_threshold_pct_fall : 50;
  output_threshold_pct_rise : 50;
  output_threshold_pct_fall : 50;
  slew_lower_threshold_pct_rise : 30;
  slew_lower_threshold_pct_fall : 30;
  slew_upper_threshold_pct_rise : 70;
  slew_upper_threshold_pct_fall : 70;
  slew_derate_from_library : 1.0;
  nom_process : 1.0;
  nom_temperature : 25.0;
  nom_voltage : 1.0;

  cell (DFF) {
    area : 10.0;
    ff (IQ, IQN) {
      next_state : "D";
      clocked_on : "CK";
    }
    pin (D) {
      direction : input;
      capacitance : 0.001;
      timing () {
        related_pin : "CK";
        timing_type : setup_rising;
        rise_constraint (scalar) { values ("0.1"); }
        fall_constraint (scalar) { values ("0.1"); }
      }
      timing () {
        related_pin : "CK";
        timing_type : hold_rising;
        rise_constraint (scalar) { values ("0.05"); }
        fall_constraint (scalar) { values ("0.05"); }
      }
    }
    pin (CK) {
      direction : input;
      capacitance : 0.001;
      clock : true;
    }
    pin (Q) {
      direction : output;
      function : "IQ";
      timing () {
        related_pin : "CK";
        timing_type : rising_edge;
        cell_rise (scalar) { values ("0.2"); }
        cell_fall (scalar) { values ("0.2"); }
        rise_transition (scalar) { values ("0.1"); }
        fall_transition (scalar) { values ("0.1"); }
      }
    }
  }
  cell (BUF_X1) {
    area : 2.0;
    pin (A) {
      direction : input;
      capacitance : 0.001;
    }
    pin (Y) {
      direction : output;
      function : "A";
      timing () {
        related_pin : "A";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.8"); }
        cell_fall (scalar) { values ("0.8"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
    }
  }
  cell (BUF_X2) {
    area : 2.0;
    pin (A) {
      direction : input;
      capacitance : 0.001;
    }
    pin (Y) {
      direction : output;
      function : "A";
      timing () {
        related_pin : "A";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.2"); }
        cell_fall (scalar) { values ("0.2"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
    }
  }
}
)LIB";

const char kClosureSdc[] =
    "create_clock -name clk -period 1 [get_ports clk]\n";

class TimingTempDir {
 public:
  TimingTempDir()
      : path_(std::filesystem::temp_directory_path() /
              ("eos_registry_timing_test_" + std::to_string(counter_++))) {
    std::filesystem::create_directories(path_);
  }
  ~TimingTempDir() {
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
  std::string Path(const std::string& name) const {
    return (path_ / name).string();
  }

 private:
  static inline int counter_ = 0;
  std::filesystem::path path_;
};

}  // namespace

TEST(CoreCommands, TimingRunRegistersPerSceneReports) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kTimingLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kTimingSdc)}).ok);
  const CommandResult run = shell.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  EXPECT_NE(run.payload.find("source=verilog scenes=1"), std::string::npos);
  EXPECT_NE(run.payload.find("scene=func_tt"), std::string::npos);
  // The payload carries the measured values at float precision
  // (9.399999... for the fixture's 9.4 ns), so parse and compare
  // numerically rather than matching a rounded string.
  const auto payload_number = [&run](const std::string& key) {
    const std::size_t at = run.payload.find(key + "=");
    EXPECT_NE(at, std::string::npos) << "missing " << key;
    if (at == std::string::npos) return 0.0;
    return std::stod(run.payload.substr(at + key.size() + 1));
  };
  EXPECT_NEAR(payload_number("worst_slack_ns"), 9.4, 1e-6);
  EXPECT_NEAR(payload_number("worst_hold_slack_ns"), 0.45, 1e-6);
  EXPECT_NE(run.payload.find("report=timing_func_tt"), std::string::npos);
  EXPECT_NE(shell.ctx.reports.FindByName(shell.ctx.project,
                                         "timing_func_tt"),
            nullptr);
  ASSERT_EQ(shell.ctx.timing.last_results.size(), 1u);
  const std::size_t first_artifact_at = run.payload.find("artifact=");
  ASSERT_NE(first_artifact_at, std::string::npos);
  const std::uint64_t first_artifact =
      std::stoull(run.payload.substr(first_artifact_at + 9));
  // A second run overwrites the same report names (repeatable
  // reports, Immediate unit 1): it succeeds with a new artifact id,
  // and exactly one live binding remains per name.
  const CommandResult again = shell.Run("run_timing");
  ASSERT_TRUE(again.ok) << again.message;
  EXPECT_NE(again.payload.find("report=timing_func_tt"), std::string::npos);
  const std::size_t second_artifact_at = again.payload.find("artifact=");
  ASSERT_NE(second_artifact_at, std::string::npos);
  EXPECT_NE(std::stoull(again.payload.substr(second_artifact_at + 9)),
            first_artifact);
  EXPECT_EQ(shell.ctx.reports.bindings(shell.ctx.project).size(), 1u);
  ASSERT_EQ(shell.ctx.timing.last_results.size(), 1u);
}

TEST(CoreCommands, RepeatReportTimingOverwritesItsBinding) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kTimingLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kTimingSdc)}).ok);
  const CommandResult first = shell.Run("report_timing", {});
  ASSERT_TRUE(first.ok) << first.message;
  const std::size_t first_at = first.payload.find("artifact=");
  ASSERT_NE(first_at, std::string::npos);
  const std::uint64_t first_artifact =
      std::stoull(first.payload.substr(first_at + 9));
  const CommandResult second = shell.Run("report_timing", {});
  ASSERT_TRUE(second.ok) << second.message;
  const std::size_t second_at = second.payload.find("artifact=");
  ASSERT_NE(second_at, std::string::npos);
  EXPECT_NE(std::stoull(second.payload.substr(second_at + 9)),
            first_artifact);
  EXPECT_EQ(shell.ctx.reports.bindings(shell.ctx.project).size(), 1u);
  EXPECT_NE(shell.ctx.reports.FindByName(shell.ctx.project,
                                         "timing_report_func_tt"),
            nullptr);
}

TEST(CoreCommands, TimingRepeatAfterRestoreOverwritesRestoredBinding) {
  TimingTempDir dir;
  Shell shell;
  // Checkpoint needs a project design open; the timing session
  // design from read_verilog is a separate store, so open one first.
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  const std::string lib = dir.Write("cells.lib", kTimingLiberty);
  const std::string verilog = dir.Write("top.v", kTimingVerilog);
  const std::string sdc = dir.Write("top.sdc", kTimingSdc);
  ASSERT_TRUE(shell.Run("read_liberty", {"tt", lib}).ok);
  ASSERT_TRUE(shell.Run("read_verilog", {verilog, "top"}).ok);
  ASSERT_TRUE(shell.Run("read_sdc", {sdc}).ok);
  const CommandResult first = shell.Run("run_timing");
  ASSERT_TRUE(first.ok) << first.message;
  const std::size_t first_at = first.payload.find("artifact=");
  ASSERT_NE(first_at, std::string::npos);
  const std::uint64_t first_artifact =
      std::stoull(first.payload.substr(first_at + 9));
  const std::string path = dir.Path("imm1_project.eosproj");
  const CommandResult saved = shell.Run("checkpoint", {path});
  ASSERT_TRUE(saved.ok) << saved.message;

  Shell fresh;
  const CommandResult restored = fresh.Run("restore", {path});
  ASSERT_TRUE(restored.ok) << restored.message;
  EXPECT_NE(restored.payload.find("bindings_restored=1"),
            std::string::npos);
  // Project state restores; the timing session does not, so
  // re-establish it, then repeat the run: the restored binding is
  // overwritten, not duplicated.
  ASSERT_TRUE(fresh.Run("read_liberty", {"tt", lib}).ok);
  ASSERT_TRUE(fresh.Run("read_verilog", {verilog, "top"}).ok);
  ASSERT_TRUE(fresh.Run("read_sdc", {sdc}).ok);
  const CommandResult again = fresh.Run("run_timing");
  ASSERT_TRUE(again.ok) << again.message;
  const std::size_t again_at = again.payload.find("artifact=");
  ASSERT_NE(again_at, std::string::npos);
  EXPECT_NE(std::stoull(again.payload.substr(again_at + 9)), first_artifact);
  EXPECT_EQ(fresh.ctx.reports.bindings(fresh.ctx.project).size(), 1u);
}

TEST(CoreCommands, TimingRunOverwritesACollidingExplicitBinding) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kTimingLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kTimingSdc)}).ok);
  // A binding from another source under run_timing's name does not
  // block the run: the run overwrites it, it is not duplicated.
  ASSERT_TRUE(shell.Run("register_report", {"timing_func_tt", "pass"}).ok);
  EXPECT_EQ(shell.ctx.reports.bindings(shell.ctx.project).size(), 1u);
  const CommandResult run = shell.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  EXPECT_EQ(shell.ctx.reports.bindings(shell.ctx.project).size(), 1u);
  const auto* binding = shell.ctx.reports.FindByName(shell.ctx.project,
                                                     "timing_func_tt");
  ASSERT_NE(binding, nullptr);
  const std::size_t at = run.payload.find("artifact=");
  ASSERT_NE(at, std::string::npos);
  EXPECT_EQ(binding->artifact_id, std::stoull(run.payload.substr(at + 9)));
}

TEST(CoreCommands, TimingRunDiagnostics) {
  Shell shell;
  // No scenarios yet: a configuration failure, before any source
  // question.
  const CommandResult no_scenarios = shell.Run("run_timing");
  ASSERT_FALSE(no_scenarios.ok);
  EXPECT_EQ(no_scenarios.diag, Diag::kInvalidConfiguration);
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  // A scenario but no design source: the unclosed-design
  // diagnostic.
  const CommandResult no_source = shell.Run("run_timing");
  ASSERT_FALSE(no_source.ok);
  EXPECT_EQ(no_source.diag, Diag::kUnclosedDesign);
  // A source but no Liberty for the scene's corner names the
  // corner.
  TimingTempDir dir;
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kTimingSdc)}).ok);
  const CommandResult no_liberty = shell.Run("run_timing");
  ASSERT_FALSE(no_liberty.ok);
  EXPECT_EQ(no_liberty.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(no_liberty.message.find("tt"), std::string::npos);
}

// The S1 synthesis fixtures: the registered adder from the
// Yosys facade tests, and a combinational design with duplicate
// and doubly-inverted logic, the form a generic script improves.
// After elaboration (hierarchy, process lowering, FSM and memory
// identification, no optimization) the combinational design is
// five cells at depth 4 at the pinned Yosys 0.70: its proc pass
// folds the double inversion, so the OR sits on the duplicated
// product and the output chain is two ANDs deep from it.
const char kSynthOptDemo[] = R"V(module optdemo (a, b, c, d, y);
  input a, b, c, d;
  output y;
  wire n1, n2, n3, n4;
  assign n1 = a & b;
  assign n2 = a & b;
  assign n3 = ~~n1;
  assign n4 = n2 | n3;
  assign y = (n4 & c) & d;
endmodule
)V";

const char kSynthDemo[] = R"V(module demo (clk, rst, a, b, y);
  input clk, rst;
  input [3:0] a, b;
  output reg [3:0] y;
  reg [3:0] sum;
  always @(posedge clk) begin
    if (rst) sum <= 4'd0;
    else sum <= a + b;
  end
  always @* y = sum;
endmodule
)V";

TEST(CoreCommands, ReadVerilogParsesAndElaborateReportsStats) {
  TimingTempDir dir;
  Shell shell;
  const CommandResult read = shell.Run(
      "read_verilog", {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"});
  ASSERT_TRUE(read.ok) << read.message;
  EXPECT_NE(read.payload.find("modules=optdemo"), std::string::npos);
  EXPECT_TRUE(shell.ctx.synth.parsed);
  EXPECT_TRUE(shell.ctx.timing.verilog_path.find("optdemo.v") !=
              std::string::npos);
  const CommandResult elaborated = shell.Run("elaborate");
  ASSERT_TRUE(elaborated.ok) << elaborated.message;
  EXPECT_NE(elaborated.payload.find("module=optdemo"), std::string::npos);
  EXPECT_NE(elaborated.payload.find("cells=5"), std::string::npos);
  EXPECT_NE(elaborated.payload.find("depth=4"), std::string::npos);
  EXPECT_EQ(shell.ctx.synth.elaborated_cells, 5);
  EXPECT_EQ(shell.ctx.synth.elaborated_depth, 4);
}

// The hierarchy fixture for synth_hierarchy: three levels, top
// instantiates mid and ctrl, mid instantiates adder. Expected
// payload lines are fixture construction facts, in pre-order
// with children sorted by path.
const char kHierarchyVerilog[] = R"V(module adder (a, b, y);
  input [3:0] a, b;
  output [3:0] y;
  assign y = a + b;
endmodule
module ctrl (sel, op);
  input sel;
  output op;
  assign op = sel;
endmodule
module mid (a, b, y);
  input [3:0] a, b;
  output [3:0] y;
  adder u_add (.a(a), .b(b), .y(y));
endmodule
module top (a, b, sel, y);
  input [3:0] a, b;
  input sel;
  output [3:0] y;
  wire [3:0] m;
  wire op;
  mid u_mid (.a(a), .b(b), .y(m));
  ctrl u_ctrl (.sel(sel), .op(op));
  assign y = op ? m : a;
endmodule
)V";

TEST(CoreCommands, SynthHierarchyFailsFastWhenNotElaborated) {
  Shell shell;
  const CommandResult fresh = shell.Run("synth_hierarchy");
  EXPECT_FALSE(fresh.ok);
  EXPECT_EQ(fresh.diag, Diag::kInvalidConfiguration);
  TimingTempDir dir;
  Shell parsed;
  ASSERT_TRUE(parsed
                  .Run("read_verilog",
                       {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"})
                  .ok);
  const CommandResult unelaborated = parsed.Run("synth_hierarchy");
  EXPECT_FALSE(unelaborated.ok);
  EXPECT_EQ(unelaborated.diag, Diag::kInvalidConfiguration);
}

TEST(CoreCommands, SynthHierarchyFlatReportsRootOnly) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell
                  .Run("read_verilog",
                       {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult hierarchy = shell.Run("synth_hierarchy");
  ASSERT_TRUE(hierarchy.ok) << hierarchy.message;
  EXPECT_EQ(hierarchy.payload,
            "top=optdemo\n"
            "node path=optdemo module=optdemo ports=a,b,c,d,y\n");
}

TEST(CoreCommands, SynthHierarchyMultiModuleReportsNestedTree) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell
                  .Run("read_verilog",
                       {dir.Write("top.v", kHierarchyVerilog), "top"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult hierarchy = shell.Run("synth_hierarchy");
  ASSERT_TRUE(hierarchy.ok) << hierarchy.message;
  EXPECT_EQ(hierarchy.payload,
            "top=top\n"
            "node path=top module=top ports=a,b,sel,y\n"
            "node path=top/u_ctrl module=ctrl ports=sel,op\n"
            "node path=top/u_mid module=mid ports=a,b,y\n"
            "node path=top/u_mid/u_add module=adder ports=a,b,y\n");
}

TEST(CoreCommands, SynthBlocksFailsFastWhenNotElaborated) {
  Shell shell;
  const CommandResult fresh = shell.Run("synth_blocks", {"top"});
  EXPECT_FALSE(fresh.ok);
  EXPECT_EQ(fresh.diag, Diag::kInvalidConfiguration);
  TimingTempDir dir;
  Shell parsed;
  ASSERT_TRUE(parsed
                  .Run("read_verilog",
                       {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"})
                  .ok);
  const CommandResult unelaborated = parsed.Run("synth_blocks", {"optdemo"});
  EXPECT_FALSE(unelaborated.ok);
  EXPECT_EQ(unelaborated.diag, Diag::kInvalidConfiguration);
}

TEST(CoreCommands, SynthBlocksRejectsBadArguments) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell
                  .Run("read_verilog",
                       {dir.Write("top.v", kHierarchyVerilog), "top"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  EXPECT_FALSE(shell.Run("synth_blocks").ok);
  EXPECT_FALSE(shell.Run("synth_blocks", {"top", "extra"}).ok);
  EXPECT_FALSE(shell.Run("synth_blocks", {"nope"}).ok);
  EXPECT_FALSE(shell.Run("synth_blocks", {"bad name"}).ok);
}

TEST(CoreCommands, SynthBlocksTopReportsBlocksAndNets) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell
                  .Run("read_verilog",
                       {dir.Write("top.v", kHierarchyVerilog), "top"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult blocks = shell.Run("synth_blocks", {"top"});
  ASSERT_TRUE(blocks.ok) << blocks.message;
  EXPECT_EQ(blocks.payload,
            "module=top\n"
            "parent port=a direction=in\n"
            "parent port=b direction=in\n"
            "parent port=sel direction=in\n"
            "parent port=y direction=out\n"
            "block instance=u_ctrl module=ctrl ports=sel:in,op:out\n"
            "block instance=u_mid module=mid ports=a:in,b:in,y:out\n"
            "net name=a blocks=u_mid:a terminals=a width=4\n"
            "net name=b blocks=u_mid:b terminals=b width=4\n"
            "net name=m blocks=u_mid:y terminals= width=4\n"
            "net name=op blocks=u_ctrl:op terminals= width=1\n"
            "net name=sel blocks=u_ctrl:sel terminals=sel width=1\n"
            "net name=y blocks= terminals=y width=4\n");
}

TEST(CoreCommands, SynthBlocksLeafReportsParentsOnly) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell
                  .Run("read_verilog",
                       {dir.Write("top.v", kHierarchyVerilog), "top"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult blocks = shell.Run("synth_blocks", {"adder"});
  ASSERT_TRUE(blocks.ok) << blocks.message;
  EXPECT_EQ(blocks.payload,
            "module=adder\n"
            "parent port=a direction=in\n"
            "parent port=b direction=in\n"
            "parent port=y direction=out\n"
            "net name=a blocks= terminals=a width=4\n"
            "net name=b blocks= terminals=b width=4\n"
            "net name=y blocks= terminals=y width=4\n");
}

#if defined(EOS_CLOCKED_DEMO_DIR) && defined(EOS_MOCK_PDK_DIR)
// U4 acceptance: on the clocked demo, the top's clock nets
// carry kind=clock (clk from its create_clock port target,
// div_q from the generated clock's u_div/q pin target) and
// the buses carry their widths (data 8, result 16).
TEST(CoreCommands, SynthBlocksClockedDemoMarksClocksAndWidths) {
  const std::string demo_dir = EOS_CLOCKED_DEMO_DIR;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_filelist", {demo_dir + "/design.f", "clk_top"})
                  .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {demo_dir + "/clk_top.sdc"}).ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult blocks = shell.Run("synth_blocks", {"clk_top"});
  ASSERT_TRUE(blocks.ok) << blocks.message;
  EXPECT_NE(blocks.payload.find("net name=clk blocks="),
            std::string::npos);
  EXPECT_NE(blocks.payload.find("terminals=clk width=1 kind=clock\n"),
            std::string::npos);
  // div_q's endpoints: the divider's q output and the divided
  // counter's clock input. (The capture instance u_cap is
  // pruned at elaboration: its only output is unconnected.)
  EXPECT_NE(blocks.payload.find("net name=div_q blocks=u_cnt:clk,"
                                "u_div:q terminals= width=1 "
                                "kind=clock\n"),
            std::string::npos);
  EXPECT_NE(blocks.payload.find("net name=data blocks="),
            std::string::npos);
  EXPECT_NE(blocks.payload.find("terminals=data width=8\n"),
            std::string::npos);
  EXPECT_NE(blocks.payload.find("net name=result blocks="),
            std::string::npos);
  EXPECT_NE(blocks.payload.find("terminals=result width=16\n"),
            std::string::npos);
  // No other net is a clock: exactly two kind=clock marks.
  std::size_t clocks = 0;
  for (std::size_t at = blocks.payload.find("kind=clock");
       at != std::string::npos;
       at = blocks.payload.find("kind=clock", at + 1)) {
    ++clocks;
  }
  EXPECT_EQ(clocks, 2u);
}
#endif  // EOS_CLOCKED_DEMO_DIR && EOS_MOCK_PDK_DIR

TEST(CoreCommands, SynthSchematicFailsFastWhenNotElaborated) {
  Shell shell;
  const CommandResult fresh = shell.Run("synth_schematic", {"top"});
  EXPECT_FALSE(fresh.ok);
  EXPECT_EQ(fresh.diag, Diag::kInvalidConfiguration);
  TimingTempDir dir;
  Shell parsed;
  ASSERT_TRUE(parsed
                  .Run("read_verilog",
                       {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"})
                  .ok);
  const CommandResult unelaborated =
      parsed.Run("synth_schematic", {"optdemo"});
  EXPECT_FALSE(unelaborated.ok);
  EXPECT_EQ(unelaborated.diag, Diag::kInvalidConfiguration);
}

TEST(CoreCommands, SynthSchematicRejectsBadArguments) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell
                  .Run("read_verilog",
                       {dir.Write("top.v", kHierarchyVerilog), "top"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  EXPECT_FALSE(shell.Run("synth_schematic").ok);
  EXPECT_FALSE(shell.Run("synth_schematic", {"top", "extra"}).ok);
  EXPECT_FALSE(shell.Run("synth_schematic", {"nope"}).ok);
  EXPECT_FALSE(shell.Run("synth_schematic", {"bad name"}).ok);
}

TEST(CoreCommands, ReadVerilogUnknownTopRecordsNothing) {
  TimingTempDir dir;
  Shell shell;
  const CommandResult read = shell.Run(
      "read_verilog", {dir.Write("optdemo.v", kSynthOptDemo), "nope"});
  EXPECT_FALSE(read.ok);
  EXPECT_EQ(read.diag, Diag::kNotFound);
  EXPECT_TRUE(shell.ctx.timing.verilog_path.empty());
  EXPECT_FALSE(shell.ctx.synth.parsed);
}

TEST(CoreCommands, ElaborateRequiresAParsedDesign) {
  Shell shell;
  const CommandResult elaborated = shell.Run("elaborate");
  EXPECT_FALSE(elaborated.ok);
  EXPECT_EQ(elaborated.diag, Diag::kInvalidConfiguration);
  const CommandResult generic = shell.Run("synth_generic");
  EXPECT_FALSE(generic.ok);
  EXPECT_EQ(generic.diag, Diag::kInvalidConfiguration);
}

TEST(CoreCommands, SynthGenericImprovesTheDemo) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult generic = shell.Run("synth_generic");
  ASSERT_TRUE(generic.ok) << generic.message;
  EXPECT_NE(generic.payload.find("script=default"), std::string::npos);
  // The generic script, judged against the unoptimized
  // elaborated netlist: five cells at depth 4 become three cells
  // at depth 2, the duplicated product folded away and the
  // remaining four-input AND balanced into a two-level tree.
  // The ABC script itself must not worsen either of its own
  // numbers.
  EXPECT_NE(generic.payload.find("elaborated_cells=5"), std::string::npos);
  EXPECT_NE(generic.payload.find("elaborated_depth=4"), std::string::npos);
  EXPECT_NE(generic.payload.find("cells=3"), std::string::npos);
  EXPECT_NE(generic.payload.find("depth=2"), std::string::npos);
  EXPECT_TRUE(shell.ctx.synth.generic_optimized);
  EXPECT_LE(shell.ctx.synth.generic_after_and,
            shell.ctx.synth.generic_before_and);
  EXPECT_LE(shell.ctx.synth.generic_after_levels,
            shell.ctx.synth.generic_before_levels);
  std::ifstream in(shell.ctx.synth.generic_verilog);
  EXPECT_TRUE(in.good());
}

TEST(CoreCommands, SynthGenericRejectsBadOptions) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  EXPECT_FALSE(shell.Run("synth_generic", {"-bogus", "1"}).ok);
  EXPECT_FALSE(shell.Run("synth_generic", {"-script"}).ok);
  EXPECT_FALSE(
      shell.Run("synth_generic", {"-script", "default", "-script", "balance"})
          .ok);
  EXPECT_FALSE(shell.Run("synth_generic", {"-script", "sideways"}).ok);
  // Every rejection above happened before any engine ran, so the
  // elaborated state is untouched and a valid run still works.
  EXPECT_TRUE(shell.ctx.synth.elaborated);
  ASSERT_TRUE(shell.Run("synth_generic", {"-script", "balance"}).ok);
}

TEST(CoreCommands, SynthGenericOnTheRegisteredAdder) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("read_verilog", {dir.Write("demo.v", kSynthDemo), "demo"})
          .ok);
  const CommandResult elaborated = shell.Run("elaborate");
  ASSERT_TRUE(elaborated.ok) << elaborated.message;
  EXPECT_NE(elaborated.payload.find("cells=3"), std::string::npos);
  EXPECT_NE(elaborated.payload.find("depth=2"), std::string::npos);
  const CommandResult generic = shell.Run("synth_generic");
  ASSERT_TRUE(generic.ok) << generic.message;
  EXPECT_TRUE(shell.ctx.synth.generic_optimized);
  // The adder is sequential (a 4-bit register), so it takes
  // the `abc -dff` path, and its before/after numbers are the
  // live design's cell counts and logic depths, not ABC
  // print_stats. The depth is reported, not asserted to
  // shrink: ABC's area-oriented default script may deepen the
  // network while shrinking it.
  EXPECT_LE(shell.ctx.synth.generic_after_and,
            shell.ctx.synth.generic_before_and);
}

// The sequential synth_generic fixtures (unit F12): the same
// 4-bit $adff counter the Yosys facade tests use, plus a
// sequential design with an unresolved reference for the
// pre-gate. Each test binary carries its own copies, as the S1
// fixtures do.
const char kSeqCounter[] = R"V(module cnt (clk, rst_n, en, q);
  input clk, rst_n, en;
  output reg [3:0] q;
  always @(posedge clk or negedge rst_n) begin
    if (!rst_n) q <= 4'd0;
    else if (en) q <= q + 4'd1;
  end
endmodule
)V";

const char kSeqUnresolved[] = R"V(module badseq (clk, rst_n, en, q);
  input clk, rst_n, en;
  output reg [3:0] q;
  missing_cell u_missing (.clk(clk));
  always @(posedge clk or negedge rst_n) begin
    if (!rst_n) q <= 4'd0;
    else if (en) q <= q + 4'd1;
  end
endmodule
)V";

// Repo root, derived from this file's own path, so the test
// finds demo/hier no matter which directory it runs from.
std::filesystem::path RepoRoot() {
  std::filesystem::path dir =
      std::filesystem::absolute(__FILE__).parent_path();
  // tests/unit/ui/registry -> repo root is four levels up.
  for (int i = 0; i < 4; ++i) dir = dir.parent_path();
  return dir;
}

TEST(CoreCommands, SynthGenericOnSequentialCounter) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("cnt.v", kSeqCounter), "cnt"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult generic = shell.Run("synth_generic");
  ASSERT_TRUE(generic.ok) << generic.message;
  EXPECT_NE(generic.payload.find("script=default"), std::string::npos);
  EXPECT_TRUE(shell.ctx.synth.generic_optimized);
  // The -dff path reads its before/after numbers from the live
  // design's cell counts, not ABC print_stats: the incrementer
  // logic shrinks while the four flops stay. The depth is
  // reported, not asserted to shrink: ABC's area-oriented
  // default script may deepen the network while shrinking it
  // (here 5 levels before, 6 after).
  EXPECT_LT(shell.ctx.synth.generic_after_and,
            shell.ctx.synth.generic_before_and);
  std::ifstream in(shell.ctx.synth.generic_verilog);
  ASSERT_TRUE(in.good());
  std::stringstream verilog;
  verilog << in.rdbuf();
  EXPECT_NE(verilog.str().find("rst_n"), std::string::npos);
  EXPECT_NE(verilog.str().find("clk"), std::string::npos);
  EXPECT_NE(verilog.str().find("negedge rst_n"), std::string::npos);
}

TEST(CoreCommands, SynthGenericOnHierTop) {
  Shell shell;
  const std::filesystem::path list =
      RepoRoot() / "demo" / "hier" / "design.f";
  ASSERT_TRUE(
      shell.Run("read_filelist", {list.string(), "hier_top"}).ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult generic = shell.Run("synth_generic");
  ASSERT_TRUE(generic.ok) << generic.message;
  EXPECT_TRUE(shell.ctx.synth.generic_optimized);
  std::ifstream in(shell.ctx.synth.generic_verilog);
  ASSERT_TRUE(in.good());
  std::stringstream verilog;
  verilog << in.rdbuf();
  EXPECT_NE(verilog.str().find("rst_n"), std::string::npos);
  EXPECT_NE(verilog.str().find("clk"), std::string::npos);
}

TEST(CoreCommands, SynthGenericBrokenVariantStillFails) {
  Shell shell;
  const std::filesystem::path broken =
      RepoRoot() / "demo" / "hier" / "broken" / "unresolved_top.v";
  ASSERT_TRUE(shell.Run("read_verilog",
                        {broken.string(), "unresolved_top"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult generic = shell.Run("synth_generic");
  EXPECT_FALSE(generic.ok);
  // The message names the failing step: ABC reads the BLIF
  // bridge with its unresolved .subckt reference, and the
  // structural-hashing step is where the missing model fails.
  // AbcEngine reports the step and the command, not ABC's own
  // error text. ABC's exact error ("Cannot find the model for
  // subcircuit does_not_exist_anywhere") is printed to the
  // console output during the run, as the demo/hier README
  // documents.
  EXPECT_NE(generic.message.find("structural hashing"),
            std::string::npos);
  // The failure names the recovery: the session was cleared,
  // so read_verilog and elaborate must run again.
  EXPECT_NE(generic.message.find(
                "the synth session was cleared, re-run "
                "eos::read_verilog and eos::elaborate"),
            std::string::npos);
  // The failure happens after aigmap mutates the design, so the
  // synth state is cleared and the recovery is read_verilog
  // followed by elaborate.
  EXPECT_FALSE(shell.ctx.synth.elaborated);
}

TEST(CoreCommands, SynthGenericSequentialWithUnresolvedReferenceFailsAtPreGate) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("badseq.v", kSeqUnresolved), "badseq"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult generic = shell.Run("synth_generic");
  EXPECT_FALSE(generic.ok);
  EXPECT_NE(generic.message.find("missing_cell"), std::string::npos);
  // The pre-gate runs before any mutation, so the elaborated
  // state is untouched: the design is still the elaborated one.
  EXPECT_TRUE(shell.ctx.synth.elaborated);
}

// The S4 file-list fixtures: the same leaf and top modules as
// the Yosys facade file-list tests (each test binary carries
// its own copies, as the S1 fixtures do), plus the single-file
// form of the same design: the sub module, then the top module
// with the header wire inlined and the WIDE branch taken
// unconditionally. Elaborating the list (with -I and -D) and
// the single file must report byte-identical stats.
const char kFilelistSub[] = R"V(module sub(a, b, y);
  input a, b;
  output y;
  assign y = a & b;
endmodule
)V";

const char kFilelistTop[] = R"V(module filetop(a, b, c, d, y);
  input a, b, c, d;
  output y;
`include "defs.vh"
  sub u_sub(.a(a), .b(b), .y(s));
`ifdef WIDE
  wire t;
  assign t = s & c;
  assign y = t & d;
`else
  assign y = s;
`endif
endmodule
)V";

const char kFilelistDefs[] = "wire s;\n";

const char kFilelistSingle[] = R"V(module sub(a, b, y);
  input a, b;
  output y;
  assign y = a & b;
endmodule
module filetop(a, b, c, d, y);
  input a, b, c, d;
  output y;
  wire s;
  sub u_sub(.a(a), .b(b), .y(s));
  wire t;
  assign t = s & c;
  assign y = t & d;
endmodule
)V";

TEST(CoreCommands, ReadFilelistReproducesSingleFileElaboration) {
  TimingTempDir dir;
  std::filesystem::create_directories(dir.Path("inc"));
  const std::string sub = dir.Write("sub.v", kFilelistSub);
  (void)sub;
  dir.Write("filetop.v", kFilelistTop);
  dir.Write("inc/defs.vh", kFilelistDefs);
  const std::string list = dir.Write(
      "design.f",
      "# a comment line\n// another comment\n\nsub.v\nfiletop.v\n");
  Shell filelist_shell;
  const CommandResult read = filelist_shell.Run(
      "read_filelist",
      {list, "filetop", "-I", dir.Path("inc"), "-D", "WIDE"});
  ASSERT_TRUE(read.ok) << read.message;
  EXPECT_NE(read.payload.find("files=2"), std::string::npos);
  EXPECT_NE(read.payload.find("top=filetop"), std::string::npos);
  EXPECT_NE(read.payload.find("entries=sub.v,filetop.v"),
            std::string::npos);
  EXPECT_TRUE(filelist_shell.ctx.synth.parsed);
  EXPECT_EQ(filelist_shell.ctx.synth.filelist_path, list);
  ASSERT_EQ(filelist_shell.ctx.synth.filelist_files.size(), 2u);
  const CommandResult elaborated = filelist_shell.Run("elaborate");
  ASSERT_TRUE(elaborated.ok) << elaborated.message;
  Shell single_shell;
  ASSERT_TRUE(single_shell.Run(
      "read_verilog",
      {dir.Write("single.v", kFilelistSingle), "filetop"}).ok);
  const CommandResult single_elaborated = single_shell.Run("elaborate");
  ASSERT_TRUE(single_elaborated.ok) << single_elaborated.message;
  // Exact reproduction: same cells, wires, depth, and cell
  // types, not just the same top name.
  EXPECT_EQ(elaborated.payload, single_elaborated.payload);
}

TEST(CoreCommands, ReadFilelistAcceptsAttachedAndRepeatedFlags) {
  TimingTempDir dir;
  std::filesystem::create_directories(dir.Path("inc"));
  dir.Write("sub.v", kFilelistSub);
  dir.Write("filetop.v", kFilelistTop);
  dir.Write("inc/defs.vh", kFilelistDefs);
  const std::string list =
      dir.Write("design.f", "sub.v\nfiletop.v\n");
  Shell shell;
  // Attached forms, a repeated -I (an unused directory first,
  // the real one second), and a repeated -D.
  const CommandResult read = shell.Run(
      "read_filelist",
      {list, "filetop", "-I" + dir.Path("no_such_dir"),
       "-I" + dir.Path("inc"), "-DWIDE", "-DOTHER=1"});
  ASSERT_TRUE(read.ok) << read.message;
  const CommandResult elaborated = shell.Run("elaborate");
  ASSERT_TRUE(elaborated.ok) << elaborated.message;
  EXPECT_NE(elaborated.payload.find("cells=3"), std::string::npos);
}

TEST(CoreCommands, ReadFilelistMissingEntryNamesListAndEntry) {
  TimingTempDir dir;
  dir.Write("sub.v", kFilelistSub);
  const std::string list =
      dir.Write("design.f", "sub.v\nmissing.v\n");
  Shell shell;
  // A good design first: a pre-engine failure must leave it
  // alone, because the live Yosys design is untouched.
  ASSERT_TRUE(shell.Run(
      "read_verilog",
      {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"}).ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult read =
      shell.Run("read_filelist", {list, "filetop"});
  EXPECT_FALSE(read.ok);
  EXPECT_EQ(read.diag, Diag::kIoError);
  EXPECT_NE(read.message.find(list), std::string::npos);
  EXPECT_NE(read.message.find("missing.v"), std::string::npos);
  EXPECT_TRUE(shell.ctx.synth.elaborated);
}

TEST(CoreCommands, ReadFilelistRejectsBadOptionsAndInputs) {
  TimingTempDir dir;
  std::filesystem::create_directories(dir.Path("inc"));
  dir.Write("sub.v", kFilelistSub);
  dir.Write("filetop.v", kFilelistTop);
  dir.Write("inc/defs.vh", kFilelistDefs);
  const std::string list =
      dir.Write("design.f", "sub.v\nfiletop.v\n");
  const std::string empty_list =
      dir.Write("empty.f", "# only a comment\n\n");
  Shell shell;
  ASSERT_TRUE(shell.Run(
      "read_verilog",
      {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"}).ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  // Every rejection here happens before any engine runs, so
  // the elaborated state is untouched afterwards.
  EXPECT_FALSE(
      shell.Run("read_filelist", {list, "filetop", "-bogus", "1"}).ok);
  EXPECT_FALSE(
      shell.Run("read_filelist", {list, "filetop", "-I"}).ok);
  EXPECT_FALSE(
      shell.Run("read_filelist", {list, "filetop", "-D"}).ok);
  EXPECT_FALSE(
      shell.Run("read_filelist", {list, "filetop", "-I", ""}).ok);
  EXPECT_FALSE(
      shell.Run("read_filelist",
                {list, "filetop", "-D", "1BAD"}).ok);
  EXPECT_FALSE(shell.Run("read_filelist", {list}).ok);
  const CommandResult empty =
      shell.Run("read_filelist", {empty_list, "filetop"});
  EXPECT_FALSE(empty.ok);
  EXPECT_NE(empty.message.find(empty_list), std::string::npos);
  const CommandResult unreadable = shell.Run(
      "read_filelist", {dir.Path("no_such.f"), "filetop"});
  EXPECT_FALSE(unreadable.ok);
  EXPECT_EQ(unreadable.diag, Diag::kIoError);
  EXPECT_TRUE(shell.ctx.synth.elaborated);
  // An unknown top parses the list, so the live design is no
  // longer the old one: the session is cleared and nothing is
  // recorded, and a valid read still works afterwards. The
  // case passes -I, so the parse itself succeeds and only the
  // top check fails: without -I the list's `include would
  // abort the process (upstream log_error), which is not a
  // testable failure here.
  const CommandResult unknown_top = shell.Run(
      "read_filelist",
      {list, "nope", "-I", dir.Path("inc"), "-D", "WIDE"});
  EXPECT_FALSE(unknown_top.ok);
  EXPECT_NE(unknown_top.message.find("nope"), std::string::npos);
  EXPECT_FALSE(shell.ctx.synth.parsed);
  ASSERT_TRUE(shell.Run(
      "read_filelist",
      {list, "filetop", "-I", dir.Path("inc"), "-D", "WIDE"}).ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
}

// The S2 mapping fixtures: a Liberty with the cells the
// optdemo maps to, plus a sequential cell the converter must
// skip, and the combinational SDC that judges the mapped
// netlist: a virtual 10 ns clock with zero input and output
// delay, so the mapped path delay is the arrival and the slack
// is 10 ns minus that delay.
const char kSynthMapLiberty[] = R"LIB(library (eos_map_fixture) {
  delay_model : "table_lookup";
  time_unit : "1ns";
  voltage_unit : "1v";
  capacitive_load_unit (1,pF);
  current_unit : "1mA";
  pulling_resistance_unit : "1kohm";
  leakage_power_unit : "1pW";
  input_threshold_pct_rise : 50;
  input_threshold_pct_fall : 50;
  output_threshold_pct_rise : 50;
  output_threshold_pct_fall : 50;
  slew_lower_threshold_pct_rise : 30;
  slew_lower_threshold_pct_fall : 30;
  slew_upper_threshold_pct_rise : 70;
  slew_upper_threshold_pct_fall : 70;
  slew_derate_from_library : 1.0;
  nom_process : 1.0;
  nom_temperature : 25.0;
  nom_voltage : 1.0;
  cell (AND2) {
    area : 2.0;
    pin (A) { direction : input; capacitance : 0.001; }
    pin (B) { direction : input; capacitance : 0.001; }
    pin (Y) {
      direction : output;
      function : "A*B";
      timing () {
        related_pin : "A";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.6"); }
        cell_fall (scalar) { values ("0.6"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
    }
  }
  cell (OR2) {
    area : 2.0;
    pin (A) { direction : input; capacitance : 0.001; }
    pin (B) { direction : input; capacitance : 0.001; }
    pin (Y) {
      direction : output;
      function : "A+B";
      timing () {
        related_pin : "A";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.6"); }
        cell_fall (scalar) { values ("0.6"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
    }
  }
  cell (INV) {
    area : 1.0;
    pin (A) { direction : input; capacitance : 0.001; }
    pin (Y) {
      direction : output;
      function : "!A";
      timing () {
        related_pin : "A";
        timing_sense : negative_unate;
        cell_rise (scalar) { values ("0.5"); }
        cell_fall (scalar) { values ("0.5"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
    }
  }
  cell (BUF) {
    area : 1.0;
    pin (A) { direction : input; capacitance : 0.001; }
    pin (Y) {
      direction : output;
      function : "A";
      timing () {
        related_pin : "A";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.4"); }
        cell_fall (scalar) { values ("0.4"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
    }
  }
  cell (DFF) {
    area : 10.0;
    ff (IQ, IQN) {
      next_state : "D";
      clocked_on : "CK";
    }
    pin (D) {
      direction : input;
      capacitance : 0.001;
      timing () {
        related_pin : "CK";
        timing_type : setup_rising;
        rise_constraint (scalar) { values ("0.1"); }
        fall_constraint (scalar) { values ("0.1"); }
      }
    }
    pin (CK) {
      direction : input;
      capacitance : 0.001;
      clock : true;
    }
    pin (Q) {
      direction : output;
      function : "IQ";
      timing () {
        related_pin : "CK";
        timing_type : rising_edge;
        cell_rise (scalar) { values ("0.2"); }
        cell_fall (scalar) { values ("0.2"); }
        rise_transition (scalar) { values ("0.1"); }
        fall_transition (scalar) { values ("0.1"); }
      }
    }
  }
}
)LIB";

const char kSynthMapSdc[] =
    "create_clock -name vclk -period 10\n"
    "set_input_delay -clock vclk 0 [all_inputs]\n"
    "set_output_delay -clock vclk 0 [all_outputs]\n";

TEST(CoreCommands, SynthMapDelayJudgedByStaAndRunTimingReproducesIt) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kSynthMapLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kSynthMapSdc)})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok);
  const CommandResult mapped = shell.Run("synth_map");
  ASSERT_TRUE(mapped.ok) << mapped.message;
  EXPECT_NE(mapped.payload.find("target=delay"), std::string::npos);
  EXPECT_NE(mapped.payload.find("genlib_cells=AND2,BUF,INV,OR2"),
            std::string::npos);
  EXPECT_NE(mapped.payload.find("cells=3"), std::string::npos);
  EXPECT_NE(mapped.payload.find("types=AND2:3"), std::string::npos);
  EXPECT_NE(mapped.payload.find("scene=func_tt"), std::string::npos);
  EXPECT_NE(mapped.payload.find("electrical_violations=0"),
            std::string::npos);
  EXPECT_TRUE(shell.ctx.synth.mapped);
  EXPECT_EQ(shell.ctx.synth.mapped_target, "delay");
  EXPECT_TRUE(shell.ctx.synth.mapped_timing_judged);
  // Immediate unit 9: the successful mapping records its CPU
  // time for report_qor's compile CPU.
  EXPECT_GE(shell.ctx.synth.mapped_cpu_s, 0.0);
  EXPECT_EQ(shell.ctx.timing.verilog_path,
            shell.ctx.synth.mapped_verilog);
  std::ifstream genlib_in(shell.ctx.synth.mapped_genlib);
  ASSERT_TRUE(genlib_in.good());
  std::stringstream genlib_text;
  genlib_text << genlib_in.rdbuf();
  EXPECT_NE(genlib_text.str().find("GATE AND2 2 Y=A*B;"),
            std::string::npos);
  std::ifstream mapped_in(shell.ctx.synth.mapped_verilog);
  ASSERT_TRUE(mapped_in.good());
  std::stringstream mapped_text;
  mapped_text << mapped_in.rdbuf();
  EXPECT_NE(mapped_text.str().find("AND2"), std::string::npos);
  // The mapped netlist is three AND2 cells at logic depth 2
  // (the balanced four-input AND tree), so the arrival is
  // 2 * 0.6 = 1.2 ns against the 10 ns virtual clock: worst
  // slack 8.8 ns, no negative slack. The payload number is
  // parsed, not string-matched, as in the timing tests.
  const auto payload_number = [&mapped](const std::string& key) {
    const std::size_t at = mapped.payload.find(key + "=");
    EXPECT_NE(at, std::string::npos) << "missing " << key;
    if (at == std::string::npos) return 0.0;
    return std::stod(mapped.payload.substr(at + key.size() + 1));
  };
  EXPECT_NEAR(payload_number("worst_slack_ns"), 8.8, 1e-6);
  EXPECT_NEAR(payload_number("total_negative_slack_ns"), 0.0, 1e-6);
  // The next run_timing is the end-to-end STA on the mapped
  // netlist, and must reproduce the mapping record exactly.
  const CommandResult run = shell.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  const auto run_number = [&run](const std::string& key) {
    const std::size_t at = run.payload.find(key + "=");
    EXPECT_NE(at, std::string::npos) << "missing " << key;
    if (at == std::string::npos) return 0.0;
    return std::stod(run.payload.substr(at + key.size() + 1));
  };
  EXPECT_NEAR(run_number("worst_slack_ns"),
              payload_number("worst_slack_ns"), 1e-6);
  EXPECT_NEAR(run_number("total_negative_slack_ns"), 0.0, 1e-6);
  // Immediate unit 9: report_qor after the mapping records a
  // compile CPU instead of n/a.
  const CommandResult qor = shell.Run("report_qor", {});
  ASSERT_TRUE(qor.ok) << qor.message;
  EXPECT_NE(qor.payload.find("compile_cpu_s="), std::string::npos);
  EXPECT_EQ(qor.payload.find("compile_cpu_s=n/a"), std::string::npos);
}

TEST(CoreCommands, SynthMapAreaWithExplicitLibertyAndNoTiming) {
  TimingTempDir dir;
  Shell shell;
  const std::string liberty = dir.Write("cells.lib", kSynthMapLiberty);
  ASSERT_TRUE(shell.Run("read_liberty", {"tt", liberty}).ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult mapped =
      shell.Run("synth_map", {"-target", "area", "-liberty", liberty});
  ASSERT_TRUE(mapped.ok) << mapped.message;
  EXPECT_NE(mapped.payload.find("target=area"), std::string::npos);
  EXPECT_NE(mapped.payload.find("cells=3"), std::string::npos);
  EXPECT_NE(mapped.payload.find("types=AND2:3"), std::string::npos);
  EXPECT_NE(mapped.payload.find("timing=not_run"), std::string::npos);
  EXPECT_TRUE(shell.ctx.synth.mapped);
  EXPECT_FALSE(shell.ctx.synth.mapped_timing_judged);
  EXPECT_EQ(shell.ctx.timing.verilog_path,
            shell.ctx.synth.mapped_verilog);
}

TEST(CoreCommands, SynthMapRejectsBadOptionsAndLeavesState) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  EXPECT_FALSE(shell.Run("synth_map", {"-bogus", "1"}).ok);
  EXPECT_FALSE(shell.Run("synth_map", {"-target"}).ok);
  EXPECT_FALSE(shell.Run("synth_map", {"-target", "sideways"}).ok);
  EXPECT_FALSE(
      shell.Run("synth_map", {"-target", "delay", "-target", "area"}).ok);
  const CommandResult missing_liberty = shell.Run(
      "synth_map", {"-liberty", dir.Path("no_such.lib")});
  EXPECT_FALSE(missing_liberty.ok);
  EXPECT_EQ(missing_liberty.diag, Diag::kIoError);
  // No Liberty recorded yet: the mapping fails naming it, and
  // every rejection above left the elaborated state untouched.
  EXPECT_FALSE(shell.Run("synth_map").ok);
  EXPECT_TRUE(shell.ctx.synth.elaborated);
  EXPECT_FALSE(shell.ctx.synth.mapped);
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kSynthMapLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("synth_map").ok);
}

TEST(CoreCommands, SynthMapRequiresAnElaboratedDesign) {
  Shell shell;
  const CommandResult bare = shell.Run("synth_map");
  EXPECT_FALSE(bare.ok);
  EXPECT_EQ(bare.diag, Diag::kInvalidConfiguration);
  TimingTempDir dir;
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"})
                    .ok);
  const CommandResult parsed_only = shell.Run("synth_map");
  EXPECT_FALSE(parsed_only.ok);
  EXPECT_EQ(parsed_only.diag, Diag::kInvalidConfiguration);
}

// Before the sequential unit, this test (under the name
// SynthMapRejectsSequentialDesigns) pinned the combinational-
// only guard, which refused every sequential design before
// the bridge. The guard is gone: the demo design maps. Its
// register resets synchronously, which elaboration's proc
// decomposes into a feedback mux in front of plain flops (the
// same decomposition a clock enable gets), so the four
// register bits map onto the fixture library's DFF cell and
// the reset lives on in the mux cloud, the exact hardware the
// RTL describes. A design carrying a shape with no mapped
// form (a negedge clock, a latch with async reset, a coarse
// $dffe/$sdff cell from structural input) is still refused;
// the refusal tests below pin those.
TEST(CoreCommands, SynthMapMapsSequentialDemoDesign) {
  TimingTempDir dir;
  Shell shell;
  const std::string liberty = dir.Write("cells.lib", kSynthMapLiberty);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("demo.v", kSynthDemo), "demo"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  EXPECT_EQ(shell.ctx.synth.elaborated_cells, 3);
  const CommandResult mapped =
      shell.Run("synth_map", {"-liberty", liberty});
  ASSERT_TRUE(mapped.ok) << mapped.message;
  EXPECT_NE(mapped.payload.find("DFF:4"), std::string::npos);
  EXPECT_TRUE(shell.ctx.synth.mapped);
}

// Sequential synth_map fixtures (design doc section 6): small
// embedded designs mapped against the mock library, one per
// shape family. The hierarchical register keeps its flops in
// a leaf, the case the old top-only guard could not count.
const char kHierFlopVerilog[] = R"V(module leaf_reg (clk, rst_n, d, q);
  input clk, rst_n;
  input [3:0] d;
  output reg [3:0] q;
  always @(posedge clk or negedge rst_n) begin
    if (!rst_n) q <= 4'd0;
    else q <= d;
  end
endmodule
module hier_top (clk, rst_n, d, q);
  input clk, rst_n;
  input [3:0] d;
  output [3:0] q;
  leaf_reg u_reg (.clk(clk), .rst_n(rst_n), .d(d), .q(q));
endmodule
)V";

const char kResetToOneVerilog[] = R"V(module rst_one (clk, rst_n, d, q);
  input clk, rst_n, d;
  output reg q;
  always @(posedge clk or negedge rst_n) begin
    if (!rst_n) q <= 1'b1;
    else q <= d;
  end
endmodule
)V";

const char kLatchVerilog[] = R"V(module latch_leaf (en, d, q);
  input en, d;
  output reg q;
  always @* begin
    if (en) q = d;
  end
endmodule
)V";

const char kEnableFlopVerilog[] = R"V(module en_leaf (clk, en, d, q);
  input clk, en, d;
  output reg q;
  always @(posedge clk) begin
    if (en) q <= d;
  end
endmodule
module en_top (clk, en, d, q);
  input clk, en, d;
  output q;
  en_leaf u_leaf (.clk(clk), .en(en), .d(d), .q(q));
endmodule
)V";

const char kNegedgeVerilog[] = R"V(module neg_leaf (clk, rst_n, d, q);
  input clk, rst_n, d;
  output reg q;
  always @(negedge clk or negedge rst_n) begin
    if (!rst_n) q <= 1'b0;
    else q <= d;
  end
endmodule
module neg_top (clk, rst_n, d, q);
  input clk, rst_n, d;
  output q;
  neg_leaf u_leaf (.clk(clk), .rst_n(rst_n), .d(d), .q(q));
endmodule
)V";

const char kMemoryVerilog[] = R"V(module mem_leaf (clk, we, addr, din, dout);
  input clk, we;
  input [1:0] addr;
  input [7:0] din;
  output reg [7:0] dout;
  reg [7:0] mem [0:3];
  always @(posedge clk) begin
    if (we) mem[addr] <= din;
    dout <= mem[addr];
  end
endmodule
module mem_top (clk, we, addr, din, dout);
  input clk, we;
  input [1:0] addr;
  input [7:0] din;
  output [7:0] dout;
  mem_leaf u_mem (.clk(clk), .we(we), .addr(addr), .din(din), .dout(dout));
endmodule
)V";

#ifdef EOS_MOCK_PDK_DIR
// The leaf's four async-reset flops map under the area target:
// the record's types= carries the leaf's flop count as
// EM_DFFR_X1, and the design is marked mapped.
TEST(CoreCommands, SynthMapSequentialAreaTargetMaps) {
  TimingTempDir dir;
  Shell shell;
  const std::string liberty =
      std::string(EOS_MOCK_PDK_DIR) + "/eos_mock.lib";
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("hier.v", kHierFlopVerilog),
                         "hier_top"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult mapped = shell.Run(
      "synth_map", {"-target", "area", "-liberty", liberty});
  ASSERT_TRUE(mapped.ok) << mapped.message;
  EXPECT_NE(mapped.payload.find("target=area"), std::string::npos);
  EXPECT_NE(mapped.payload.find("EM_DFFR_X1:4"), std::string::npos);
  EXPECT_TRUE(shell.ctx.synth.mapped);
  EXPECT_EQ(shell.ctx.synth.mapped_target, "area");
}

// A single flop that resets to 1: the shape exists in the real
// design exactly once (the one-hot IDLE bit), and legalization
// turns the library's clear-to-0 into a reset-to-1 with
// inverters on D and Q.
TEST(CoreCommands, SynthMapSequentialResetToOneMaps) {
  TimingTempDir dir;
  Shell shell;
  const std::string liberty =
      std::string(EOS_MOCK_PDK_DIR) + "/eos_mock.lib";
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("rst_one.v", kResetToOneVerilog),
                         "rst_one"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult mapped =
      shell.Run("synth_map", {"-liberty", liberty});
  ASSERT_TRUE(mapped.ok) << mapped.message;
  EXPECT_NE(mapped.payload.find("EM_DFFR_X1:1"), std::string::npos);
  EXPECT_TRUE(shell.ctx.synth.mapped);
}

// An inferred latch maps to the library's latch cell.
TEST(CoreCommands, SynthMapLatchDesignMaps) {
  TimingTempDir dir;
  Shell shell;
  const std::string liberty =
      std::string(EOS_MOCK_PDK_DIR) + "/eos_mock.lib";
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("latch.v", kLatchVerilog),
                         "latch_leaf"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult mapped =
      shell.Run("synth_map", {"-liberty", liberty});
  ASSERT_TRUE(mapped.ok) << mapped.message;
  EXPECT_NE(mapped.payload.find("EM_LATCH:1"), std::string::npos);
  EXPECT_TRUE(shell.ctx.synth.mapped);
}

// A clock-enable flop maps: elaboration's proc decomposes
// the enable into a feedback mux in front of a plain flop
// (measured with synth_stats on this fixture's leaf: type
// $dff 1, type $mux 1), so no $_DFFE shape ever reaches the
// shape screen from RTL input, and the mapped form (mux cloud
// plus EM_DFF_X1) is the exact same hardware. The design
// doc's plan expected a tier 2 refusal here, on the
// assumption that the enable survives to the screen as a fine
// shape; in this pipeline it does not, so this test pins the
// behavior the pipeline actually has. A design that carries
// a $dffe or $_DFFE cell itself (structural input) is still
// refused by name at the screen.
TEST(CoreCommands, SynthMapEnableFlopDesignMaps) {
  TimingTempDir dir;
  Shell shell;
  const std::string liberty =
      std::string(EOS_MOCK_PDK_DIR) + "/eos_mock.lib";
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("en.v", kEnableFlopVerilog),
                         "en_top"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult mapped =
      shell.Run("synth_map", {"-liberty", liberty});
  ASSERT_TRUE(mapped.ok) << mapped.message;
  EXPECT_NE(mapped.payload.find("EM_DFF_X1:1"), std::string::npos);
  EXPECT_TRUE(shell.ctx.synth.mapped);
}

// A negedge-clock flop is refused by name rather than
// legalized with an inverter in the clock path: tier 2
// refusal, session cleared.
TEST(CoreCommands, SynthMapRefusesNegedgeDesign) {
  TimingTempDir dir;
  Shell shell;
  const std::string liberty =
      std::string(EOS_MOCK_PDK_DIR) + "/eos_mock.lib";
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("neg.v", kNegedgeVerilog),
                         "neg_top"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult mapped =
      shell.Run("synth_map", {"-liberty", liberty});
  ASSERT_FALSE(mapped.ok);
  EXPECT_EQ(mapped.diag, Diag::kUnsupportedFeature);
  EXPECT_NE(mapped.message.find("$_DFF_N"), std::string::npos);
  EXPECT_FALSE(shell.ctx.synth.elaborated);
  EXPECT_FALSE(shell.ctx.synth.mapped);
  EXPECT_FALSE(shell.Run("synth_stats").ok);
}

// An inferred memory maps: elaboration's memory pass
// converts it into storage flops and mux logic before the
// census ever sees it (measured in the elaboration log:
// "created 4 $dff cells and 0 static cells of width 8" for
// this fixture's leaf), so there is no $mem for tier 1 to
// refuse, and the storage lands in the record as plain flops.
// The design doc's plan expected a tier 1 refusal here, on
// the assumption that the memory survives elaboration as a
// $mem cell; in this pipeline it does not. Tier 1 (section 3)
// still refuses $mem, $fsm, and $sr cells by name whenever a
// design carries one into the census, e.g. a structural
// netlist that bypassed the memory pass; no RTL fixture in
// this pipeline produces one, so that posture is pinned by
// the guard's code and this note, not by a test.
TEST(CoreCommands, SynthMapMemoryDesignMaps) {
  TimingTempDir dir;
  Shell shell;
  const std::string liberty =
      std::string(EOS_MOCK_PDK_DIR) + "/eos_mock.lib";
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("mem.v", kMemoryVerilog),
                         "mem_top"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult mapped =
      shell.Run("synth_map", {"-liberty", liberty});
  ASSERT_TRUE(mapped.ok) << mapped.message;
  EXPECT_NE(mapped.payload.find("EM_DFF_X1:"), std::string::npos);
  EXPECT_TRUE(shell.ctx.synth.mapped);
}

// No Liberty anywhere on a sequential design: the failure is
// the configuration error the combinational path gives today,
// proving the configuration checks still run before any
// sequential work.
TEST(CoreCommands, SynthMapSequentialNoLibertyFailsAsBefore) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("hier.v", kHierFlopVerilog),
                         "hier_top"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult mapped = shell.Run("synth_map");
  ASSERT_FALSE(mapped.ok);
  EXPECT_EQ(mapped.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(mapped.message.find("no Liberty for mapping"),
            std::string::npos);
  EXPECT_TRUE(shell.ctx.synth.elaborated);
  EXPECT_FALSE(shell.ctx.synth.mapped);
}
#endif  // EOS_MOCK_PDK_DIR

#if defined(EOS_CLOCKED_DEMO_DIR) && defined(EOS_MOCK_PDK_DIR)
// The acceptance run as a CI test (design doc A1 to A3): the
// real clocked demo design maps end to end. All 39 elaborated
// flops carry an asynchronous reset, so the record must show
// EM_DFFR_X1:39 and no other sequential cell; the run is
// STA-judged with a finite worst slack (not the
// 1.000000015e+39 no-path value the unmapped design reports),
// and run_timing reproduces it on the mapped netlist. The
// area target runs in a fresh session, as A1 states.
TEST(CoreCommands, SynthMapClockedDemoMapsEndToEnd) {
  const std::string demo_dir = EOS_CLOCKED_DEMO_DIR;
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  const auto run_sequence = [&](Shell& shell,
                                const std::vector<std::string>&
                                    map_args,
                                CommandResult* mapped) {
    ASSERT_TRUE(
        shell
            .Run("create_scenario",
                 {"func_tt", "func", "tt", "estimate"})
            .ok);
    ASSERT_TRUE(shell.Run("read_liberty",
                          {"tt", mock_dir + "/eos_mock.lib"})
                      .ok);
    ASSERT_TRUE(shell.Run("read_filelist",
                          {demo_dir + "/design.f", "clk_top"})
                      .ok);
    ASSERT_TRUE(
        shell.Run("read_sdc", {demo_dir + "/clk_top.sdc"}).ok);
    ASSERT_TRUE(shell.Run("elaborate").ok);
    *mapped = shell.Run("synth_map", map_args);
  };
  const auto payload_number = [](const CommandResult& result,
                                 const std::string& key) {
    const std::string field = key + "=";
    const std::size_t at = result.payload.find(field);
    EXPECT_NE(at, std::string::npos) << "missing " << key;
    if (at == std::string::npos) return 0.0;
    return std::stod(result.payload.substr(at + field.size()));
  };
  Shell shell;
  CommandResult mapped;
  run_sequence(shell, {}, &mapped);
  ASSERT_TRUE(mapped.ok) << mapped.message;
  EXPECT_NE(mapped.payload.find("EM_DFFR_X1:39"), std::string::npos);
  EXPECT_EQ(mapped.payload.find("EM_DFF_X1:"), std::string::npos);
  EXPECT_EQ(mapped.payload.find("EM_DFF_SLEW:"), std::string::npos);
  EXPECT_EQ(mapped.payload.find("EM_LATCH:"), std::string::npos);
  EXPECT_TRUE(shell.ctx.synth.mapped);
  EXPECT_TRUE(shell.ctx.synth.mapped_timing_judged);
  const double slack = payload_number(mapped, "worst_slack_ns");
  EXPECT_TRUE(std::isfinite(slack));
  EXPECT_LT(std::fabs(slack), 1e30);
  // A3: run_timing on the mapped netlist reproduces the slack.
  const CommandResult run = shell.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  EXPECT_NEAR(payload_number(run, "worst_slack_ns"), slack, 1e-6);
  // A1, area target, fresh session.
  Shell area_shell;
  CommandResult area_mapped;
  run_sequence(area_shell, {"-target", "area"}, &area_mapped);
  ASSERT_TRUE(area_mapped.ok) << area_mapped.message;
  EXPECT_NE(area_mapped.payload.find("EM_DFFR_X1:39"),
            std::string::npos);
  EXPECT_TRUE(area_shell.ctx.synth.mapped);
}
#endif  // EOS_CLOCKED_DEMO_DIR && EOS_MOCK_PDK_DIR

// The S3 loop fixtures: a two-output design whose outputs both
// compute the same four-input AND (AND is commutative, so ABC's
// structural hashing shares the tree), a Liberty with a slow
// cheap AND2 and a fast expensive AND2_FAST for the same
// function, plus INV and BUF. Area mapping shares the tree and
// drives y2 from y1 through a buffer (three AND2 cells plus one
// BUF, arrivals 1.2 ns on y1 and 1.6 ns on y2), and the classic
// strategy duplicates the tree instead (four AND2 cells,
// arrival 1.2 ns on both endpoints). The fast cell is in the
// library so the delay strategies have a faster cover to choose
// from, but ABC's map does not in fact pick it here (measured:
// the classic candidate is four AND2 cells); the loop's
// improvement comes from the buffer removal, and the tests
// assert the measured numbers, not the hoped-for ones. Both
// input pins of each two-input cell carry a timing arc at the
// same delay, so the STA arrival does not depend on which pin
// ABC's mapper wires the deep net to. The library also carries
// INV: ABC's map aborts on a library that yields exactly one
// root function, and INV is a second root here, so the loop's
// strategies run instead of hitting that upstream abort (the
// abort itself is covered by the facade's single-function
// refusal test).
const char kSynthOptLoopDemo[] = R"V(module optloop (a, b, c, d, y1, y2);
  input a, b, c, d;
  output y1, y2;
  assign y1 = ((a & b) & c) & d;
  assign y2 = ((a & c) & b) & d;
endmodule
)V";

TEST(CoreCommands, SynthBlocksFlatReportsPortsOnly) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell
                  .Run("read_verilog",
                       {dir.Write("optloop.v", kSynthOptLoopDemo), "optloop"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult blocks = shell.Run("synth_blocks", {"optloop"});
  ASSERT_TRUE(blocks.ok) << blocks.message;
  EXPECT_EQ(blocks.payload,
            "module=optloop\n"
            "parent port=a direction=in\n"
            "parent port=b direction=in\n"
            "parent port=c direction=in\n"
            "parent port=d direction=in\n"
            "parent port=y1 direction=out\n"
            "parent port=y2 direction=out\n"
            "net name=a blocks= terminals=a width=1\n"
            "net name=b blocks= terminals=b width=1\n"
            "net name=c blocks= terminals=c width=1\n"
            "net name=d blocks= terminals=d width=1\n"
            "net name=y1 blocks= terminals=y1 width=1\n"
            "net name=y2 blocks= terminals=y2 width=1\n");
}

// The schematic for the flat optloop, from the live elaborated
// design: six $and gates in two unshared chains of three, with
// Yosys auto-generated instance names (file:line form, so the
// names contain colons) and internal wires named after their
// driving gate. Yosys's auto-name counter is process-global, so
// the numeric suffix depends on which designs this process
// elaborated before; the test takes the gate names from the
// payload itself and pins everything else exactly: the file
// and line each chain comes from, the chain order, the types,
// the ports, the net names, the endpoint topology, and the
// terminals.
TEST(CoreCommands, SynthSchematicFlatReportsGatesAndNets) {
  TimingTempDir dir;
  Shell shell;
  const std::string path = dir.Write("optloop.v", kSynthOptLoopDemo);
  ASSERT_TRUE(shell.Run("read_verilog", {path, "optloop"}).ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult schematic = shell.Run("synth_schematic", {"optloop"});
  ASSERT_TRUE(schematic.ok) << schematic.message;
  std::vector<std::string> gates;
  {
    std::istringstream in(schematic.payload);
    std::string line;
    const std::string prefix = "gate instance=";
    while (std::getline(in, line)) {
      if (line.rfind(prefix, 0) != 0) continue;
      const std::size_t space = line.find(' ', prefix.size());
      ASSERT_NE(space, std::string::npos);
      gates.push_back(line.substr(prefix.size(), space - prefix.size()));
    }
  }
  ASSERT_EQ(gates.size(), 6u);
  for (std::size_t i = 0; i < 3; ++i) {
    EXPECT_NE(gates[i].find("$and$" + path + ":4$"), std::string::npos)
        << "y1 chain gate " << i << ": " << gates[i];
    EXPECT_NE(gates[i + 3].find("$and$" + path + ":5$"),
              std::string::npos)
        << "y2 chain gate " << i << ": " << gates[i + 3];
  }
  const std::string& g1 = gates[0];
  const std::string& g2 = gates[1];
  const std::string& g3 = gates[2];
  const std::string& g4 = gates[3];
  const std::string& g5 = gates[4];
  const std::string& g6 = gates[5];
  EXPECT_EQ(schematic.payload,
            "module=optloop\n"
            "parent port=a direction=in\n"
            "parent port=b direction=in\n"
            "parent port=c direction=in\n"
            "parent port=d direction=in\n"
            "parent port=y1 direction=out\n"
            "parent port=y2 direction=out\n"
            "gate instance=" + g1 + " type=$and ports=A:in,B:in,Y:out\n" +
            "gate instance=" + g2 + " type=$and ports=A:in,B:in,Y:out\n" +
            "gate instance=" + g3 + " type=$and ports=A:in,B:in,Y:out\n" +
            "gate instance=" + g4 + " type=$and ports=A:in,B:in,Y:out\n" +
            "gate instance=" + g5 + " type=$and ports=A:in,B:in,Y:out\n" +
            "gate instance=" + g6 + " type=$and ports=A:in,B:in,Y:out\n" +
            "net name=" + g1 + "_Y gates=" + g1 + ":Y," + g2 + ":A terminals= width=1\n" +
            "net name=" + g2 + "_Y gates=" + g2 + ":Y," + g3 + ":A terminals= width=1\n" +
            "net name=" + g4 + "_Y gates=" + g4 + ":Y," + g5 + ":A terminals= width=1\n" +
            "net name=" + g5 + "_Y gates=" + g5 + ":Y," + g6 + ":A terminals= width=1\n" +
            "net name=a gates=" + g1 + ":A," + g4 + ":A terminals=a width=1\n" +
            "net name=b gates=" + g1 + ":B," + g5 + ":B terminals=b width=1\n" +
            "net name=c gates=" + g2 + ":B," + g4 + ":B terminals=c width=1\n" +
            "net name=d gates=" + g3 + ":B," + g6 + ":B terminals=d width=1\n" +
            "net name=y1 gates=" + g3 + ":Y terminals=y1 width=1\n" +
            "net name=y2 gates=" + g6 + ":Y terminals=y2 width=1\n");
}

// The schematic for a nested leaf, from the live elaborated
// design: the adder is a single $add gate. A non-leaf module
// reports parents only: its only primitives are none, and its
// submodule wires are not schematic nets.
TEST(CoreCommands, SynthSchematicLeafReportsAdderGate) {
  TimingTempDir dir;
  Shell shell;
  const std::string path = dir.Write("top.v", kHierarchyVerilog);
  ASSERT_TRUE(shell.Run("read_verilog", {path, "top"}).ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult schematic = shell.Run("synth_schematic", {"adder"});
  ASSERT_TRUE(schematic.ok) << schematic.message;
  // The gate name carries Yosys's process-global auto-name
  // counter, so only its file-and-line prefix is pinned; the
  // rest of the payload is exact.
  std::string gate;
  {
    std::istringstream in(schematic.payload);
    std::string line;
    const std::string prefix = "gate instance=";
    while (std::getline(in, line)) {
      if (line.rfind(prefix, 0) != 0) continue;
      const std::size_t space = line.find(' ', prefix.size());
      ASSERT_NE(space, std::string::npos);
      gate = line.substr(prefix.size(), space - prefix.size());
    }
  }
  EXPECT_NE(gate.find("$add$" + path + ":4$"), std::string::npos)
      << "adder gate: " << gate;
  EXPECT_EQ(schematic.payload,
            "module=adder\n"
            "parent port=a direction=in\n"
            "parent port=b direction=in\n"
            "parent port=y direction=out\n"
            "gate instance=" + gate + " type=$add ports=A:in,B:in,Y:out\n" +
            "net name=a gates=" + gate + ":A terminals=a width=4\n" +
            "net name=b gates=" + gate + ":B terminals=b width=4\n" +
            "net name=y gates=" + gate + ":Y terminals=y width=4\n");
  const CommandResult mid = shell.Run("synth_schematic", {"mid"});
  ASSERT_TRUE(mid.ok) << mid.message;
  EXPECT_EQ(mid.payload,
            "module=mid\n"
            "parent port=a direction=in\n"
            "parent port=b direction=in\n"
            "parent port=y direction=out\n"
            "net name=a gates= terminals=a width=4\n"
            "net name=b gates= terminals=b width=4\n"
            "net name=y gates= terminals=y width=4\n");
}

// Why U4 reads the elaborated design, not the post-generic
// netlist: synth_generic replaces the live design with a
// flattened optimized netlist, so the hierarchy collapses to
// the root and a nested leaf module no longer exists to query.
// The flat case keeps working after generic (three shared
// $and gates, y2 driven from the shared tree), but the nested
// leaf is gone, so the schematic must come from the design the
// hierarchy itself reads.
TEST(CoreCommands, SynthSchematicNestedLeafFailsAfterGeneric) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell
                  .Run("read_verilog",
                       {dir.Write("top.v", kHierarchyVerilog), "top"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok) << "synth_generic failed";
  const CommandResult hierarchy = shell.Run("synth_hierarchy");
  ASSERT_TRUE(hierarchy.ok) << hierarchy.message;
  // The hierarchy collapses to the root, and its ports are
  // bit-blasted by the ABC netlist round trip.
  EXPECT_EQ(hierarchy.payload,
            "top=top\n"
            "node path=top module=top "
            "ports=a[0],a[1],a[2],a[3],b[0],b[1],b[2],b[3],sel,"
            "y[0],y[1],y[2],y[3]\n");
  EXPECT_FALSE(shell.Run("synth_schematic", {"adder"}).ok);
}

TEST(CoreCommands, SynthSchematicFlatAfterGenericReportsSharedTree) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell
                  .Run("read_verilog",
                       {dir.Write("optloop.v", kSynthOptLoopDemo), "optloop"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok) << "synth_generic failed";
  const CommandResult schematic = shell.Run("synth_schematic", {"optloop"});
  ASSERT_TRUE(schematic.ok) << schematic.message;
  // Three shared $and gates, not six: ABC hashes the two
  // logically equal AND trees into one, and y2 is driven from
  // the shared tree. The gate instance names embed a
  // process-specific temp path, so only the count and the y2
  // pass-through shape are asserted exactly.
  std::size_t gates = 0;
  std::size_t at = 0;
  while ((at = schematic.payload.find("gate instance=", at)) !=
         std::string::npos) {
    ++gates;
    ++at;
  }
  EXPECT_EQ(gates, 3u);
  EXPECT_NE(schematic.payload.find("net name=y2 gates= terminals=y2"),
            std::string::npos);
}

const char kSynthOptLiberty[] = R"LIB(library (eos_opt_fixture) {
  delay_model : "table_lookup";
  time_unit : "1ns";
  voltage_unit : "1v";
  capacitive_load_unit (1,pF);
  current_unit : "1mA";
  pulling_resistance_unit : "1kohm";
  leakage_power_unit : "1pW";
  input_threshold_pct_rise : 50;
  input_threshold_pct_fall : 50;
  output_threshold_pct_rise : 50;
  output_threshold_pct_fall : 50;
  slew_lower_threshold_pct_rise : 30;
  slew_lower_threshold_pct_fall : 30;
  slew_upper_threshold_pct_rise : 70;
  slew_upper_threshold_pct_fall : 70;
  slew_derate_from_library : 1.0;
  nom_process : 1.0;
  nom_temperature : 25.0;
  nom_voltage : 1.0;
  cell (AND2) {
    area : 2.0;
    pin (A) { direction : input; capacitance : 0.001; }
    pin (B) { direction : input; capacitance : 0.001; }
    pin (Y) {
      direction : output;
      function : "A*B";
      timing () {
        related_pin : "A";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.6"); }
        cell_fall (scalar) { values ("0.6"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
      timing () {
        related_pin : "B";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.6"); }
        cell_fall (scalar) { values ("0.6"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
    }
  }
  cell (AND2_FAST) {
    area : 4.0;
    pin (A) { direction : input; capacitance : 0.001; }
    pin (B) { direction : input; capacitance : 0.001; }
    pin (Y) {
      direction : output;
      function : "A*B";
      timing () {
        related_pin : "A";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.3"); }
        cell_fall (scalar) { values ("0.3"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
      timing () {
        related_pin : "B";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.3"); }
        cell_fall (scalar) { values ("0.3"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
    }
  }
  cell (INV) {
    area : 1.0;
    pin (A) { direction : input; capacitance : 0.001; }
    pin (Y) {
      direction : output;
      function : "!A";
      timing () {
        related_pin : "A";
        timing_sense : negative_unate;
        cell_rise (scalar) { values ("0.5"); }
        cell_fall (scalar) { values ("0.5"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
    }
  }
  cell (BUF) {
    area : 1.0;
    pin (A) { direction : input; capacitance : 0.001; }
    pin (Y) {
      direction : output;
      function : "A";
      timing () {
        related_pin : "A";
        timing_sense : positive_unate;
        cell_rise (scalar) { values ("0.4"); }
        cell_fall (scalar) { values ("0.4"); }
        rise_transition (scalar) { values ("0.05"); }
        fall_transition (scalar) { values ("0.05"); }
      }
    }
  }
}
)LIB";

const char kSynthOptSdcTight[] =
    "create_clock -name vclk -period 1\n"
    "set_input_delay -clock vclk 0 [all_inputs]\n"
    "set_output_delay -clock vclk 0 [all_outputs]\n";

// The clears case: a 1.25 ns virtual clock. The area incumbent
// arrives at 1.2 ns on y1 (slack +0.05 ns, inside the 0.1 ns
// margin, so y1 is in the working set) and at 1.6 ns on y2
// (slack -0.35 ns, violating), and the classic strategy's
// duplicate-tree candidate arrives at 1.2 ns on both, clearing
// every working-set endpoint in one iteration.
const char kSynthOptSdcClear[] =
    "create_clock -name vclk -period 1.25\n"
    "set_input_delay -clock vclk 0 [all_inputs]\n"
    "set_output_delay -clock vclk 0 [all_outputs]\n";

const char kSynthOptSdcRelaxed[] =
    "create_clock -name vclk -period 10\n"
    "set_input_delay -clock vclk 0 [all_inputs]\n"
    "set_output_delay -clock vclk 0 [all_outputs]\n";

// Runs the S3 fixture flow to an area-mapped design under the
// given SDC: scenario, Liberty, Verilog, SDC, elaborate,
// generic, area mapping. Returns false when any step fails.
bool SynthOptFlowToMapped(Shell& shell, TimingTempDir& dir,
                          const char* sdc) {
  if (!shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
           .ok) {
    return false;
  }
  if (!shell.Run("read_liberty",
                 {"tt", dir.Write("cells.lib", kSynthOptLiberty)})
           .ok) {
    return false;
  }
  if (!shell.Run("read_verilog",
                 {dir.Write("optloop.v", kSynthOptLoopDemo), "optloop"})
           .ok) {
    return false;
  }
  if (!shell.Run("read_sdc", {dir.Write("top.sdc", sdc)}).ok) {
    return false;
  }
  if (!shell.Run("elaborate").ok) return false;
  if (!shell.Run("synth_generic").ok) return false;
  return shell.Run("synth_map", {"-target", "area"}).ok;
}

double SynthPayloadNumber(const CommandResult& result,
                          const std::string& key) {
  const std::size_t at = result.payload.find(key + "=");
  EXPECT_NE(at, std::string::npos) << "missing " << key;
  if (at == std::string::npos) return 0.0;
  return std::stod(result.payload.substr(at + key.size() + 1));
}

TEST(CoreCommands, SynthOptClearsEveryWorkingSetEndpoint) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcClear));
  EXPECT_TRUE(shell.ctx.synth.mapped);
  EXPECT_EQ(shell.ctx.synth.mapped_target, "area");
  // The area incumbent shares one AND tree between the outputs
  // (both outputs compute the same four-input AND) and drives
  // y2 from y1 through a buffer: three AND2 cells plus one BUF,
  // arrivals 1.2 ns on y1 and 1.6 ns on y2. The classic
  // candidate duplicates the tree instead (four AND2 cells),
  // arriving at 1.2 ns on both endpoints.
  EXPECT_EQ(shell.ctx.synth.mapped_cells, 4);
  EXPECT_NE(shell.ctx.synth.mapped_types.find("AND2:3"),
            std::string::npos);
  EXPECT_NE(shell.ctx.synth.mapped_types.find("BUF:1"),
            std::string::npos);
  const CommandResult loop =
      shell.Run("synth_opt", {"-strategies", "classic"});
  ASSERT_TRUE(loop.ok) << loop.message;
  EXPECT_NE(loop.payload.find("iterations=1"), std::string::npos);
  EXPECT_NE(loop.payload.find("winner=classic"), std::string::npos);
  EXPECT_NE(loop.payload.find("committed=classic"), std::string::npos);
  EXPECT_NE(loop.payload.find("sta_sessions=1"), std::string::npos);
  EXPECT_NE(loop.payload.find("sta_evaluations=2"), std::string::npos);
  EXPECT_NE(loop.payload.find("still_violating=none"),
            std::string::npos);
  EXPECT_NE(loop.payload.find("equivalence_rejected=0"),
            std::string::npos);
  EXPECT_NE(loop.payload.find("failed_strategies=none"),
            std::string::npos);
  EXPECT_NEAR(SynthPayloadNumber(loop, "baseline_worst_slack_ns"),
              -0.35, 1e-4);
  EXPECT_NEAR(
      SynthPayloadNumber(loop, "baseline_total_negative_slack_ns"),
      -0.35, 1e-4);
  EXPECT_NEAR(SynthPayloadNumber(loop, "final_worst_slack_ns"), 0.05,
              1e-4);
  EXPECT_NEAR(
      SynthPayloadNumber(loop, "final_total_negative_slack_ns"),
      0.0, 1e-4);
  // Two working-set endpoints, both cleared: the endpoints list
  // carries two pin:slack entries.
  const std::size_t endpoints_at =
      loop.payload.find("endpoints=");
  ASSERT_NE(endpoints_at, std::string::npos);
  const std::size_t endpoints_end =
      loop.payload.find(' ', endpoints_at);
  const std::string endpoints = loop.payload.substr(
      endpoints_at + 10,
      endpoints_end == std::string::npos
          ? std::string::npos
          : endpoints_end - endpoints_at - 10);
  EXPECT_EQ(std::count(endpoints.begin(), endpoints.end(), ','), 1);
  EXPECT_TRUE(shell.ctx.synth.opt_run);
  EXPECT_EQ(shell.ctx.synth.opt_winner, "classic");
  EXPECT_EQ(shell.ctx.synth.opt_iterations, 1);
  EXPECT_TRUE(shell.ctx.synth.opt_still_violating.empty());
  EXPECT_EQ(shell.ctx.synth.opt_cells, 4);
  EXPECT_NE(shell.ctx.synth.opt_types.find("AND2:4"),
            std::string::npos);
  EXPECT_EQ(shell.ctx.timing.verilog_path,
            shell.ctx.synth.opt_verilog);
  // The next run_timing is the STA on the optimized netlist and
  // must reproduce the loop's final record.
  const CommandResult run = shell.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  EXPECT_NEAR(SynthPayloadNumber(run, "worst_slack_ns"), 0.05, 1e-4);
  EXPECT_NEAR(SynthPayloadNumber(run, "total_negative_slack_ns"),
              0.0, 1e-4);
}

// The improves-but-does-not-clear case, at the tight 1 ns clock:
// the same classic candidate improves every working-set endpoint
// (y2 from -0.6 ns to -0.2 ns, y1 held at -0.2 ns, no regression)
// without clearing either, so a second iteration finds no
// further improvement and the loop reports exactly which
// endpoints still violate. This is the acceptance's second
// branch: improve every endpoint, or report the rest exactly.
TEST(CoreCommands, SynthOptImprovesEveryEndpointAndReportsTheRest) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcTight));
  const CommandResult loop =
      shell.Run("synth_opt", {"-strategies", "classic"});
  ASSERT_TRUE(loop.ok) << loop.message;
  EXPECT_NE(loop.payload.find("iterations=2"), std::string::npos);
  EXPECT_NE(loop.payload.find("winner=classic"), std::string::npos);
  EXPECT_NE(loop.payload.find("committed=classic"), std::string::npos);
  EXPECT_NE(loop.payload.find("sta_sessions=1"), std::string::npos);
  EXPECT_NE(loop.payload.find("sta_evaluations=3"), std::string::npos);
  EXPECT_NE(loop.payload.find("equivalence_rejected=0"),
            std::string::npos);
  EXPECT_NE(loop.payload.find("failed_strategies=none"),
            std::string::npos);
  EXPECT_EQ(loop.payload.find("still_violating=none"),
            std::string::npos);
  EXPECT_NEAR(SynthPayloadNumber(loop, "baseline_worst_slack_ns"),
              -0.6, 1e-4);
  EXPECT_NEAR(
      SynthPayloadNumber(loop, "baseline_total_negative_slack_ns"),
      -0.8, 1e-4);
  EXPECT_NEAR(SynthPayloadNumber(loop, "final_worst_slack_ns"), -0.2,
              1e-4);
  EXPECT_NEAR(
      SynthPayloadNumber(loop, "final_total_negative_slack_ns"),
      -0.4, 1e-4);
  EXPECT_TRUE(shell.ctx.synth.opt_run);
  EXPECT_EQ(shell.ctx.synth.opt_winner, "classic");
  EXPECT_EQ(shell.ctx.synth.opt_iterations, 2);
  EXPECT_EQ(shell.ctx.synth.opt_still_violating.size(), 2u);
  EXPECT_EQ(shell.ctx.synth.opt_cells, 4);
  EXPECT_NE(shell.ctx.synth.opt_types.find("AND2:4"),
            std::string::npos);
  EXPECT_EQ(shell.ctx.timing.verilog_path,
            shell.ctx.synth.opt_verilog);
  const CommandResult run = shell.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  EXPECT_NEAR(SynthPayloadNumber(run, "worst_slack_ns"), -0.2, 1e-4);
  EXPECT_NEAR(SynthPayloadNumber(run, "total_negative_slack_ns"),
              -0.4, 1e-4);
}

TEST(CoreCommands, SynthOptLeavesACleanDesignAlone) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcRelaxed));
  // At the relaxed clock the area incumbent meets timing with
  // 8.8 ns of slack, so the working set is empty and no strategy
  // runs: the one STA evaluation is the baseline alone.
  const CommandResult loop = shell.Run("synth_opt");
  ASSERT_TRUE(loop.ok) << loop.message;
  EXPECT_NE(loop.payload.find("iterations=0"), std::string::npos);
  EXPECT_NE(loop.payload.find("winner=none"), std::string::npos);
  EXPECT_NE(loop.payload.find("working_set=none"), std::string::npos);
  EXPECT_NE(loop.payload.find("sta_evaluations=1"), std::string::npos);
  EXPECT_NE(loop.payload.find("sta_sessions=1"), std::string::npos);
  EXPECT_NE(loop.payload.find("still_violating=none"),
            std::string::npos);
  EXPECT_EQ(shell.ctx.synth.opt_iterations, 0);
  EXPECT_TRUE(shell.ctx.synth.opt_winner.empty());
  EXPECT_EQ(shell.ctx.synth.opt_verilog,
            shell.ctx.synth.mapped_verilog);
}

TEST(CoreCommands, SynthOptReportsStillViolatingAtTheCap) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcTight));
  // The area strategy on the area incumbent cannot improve it,
  // so the single allowed iteration ends with both endpoints
  // still violating, named exactly, and the incumbent untouched.
  const CommandResult loop = shell.Run(
      "synth_opt", {"-strategies", "area", "-max_iterations", "1"});
  ASSERT_TRUE(loop.ok) << loop.message;
  EXPECT_NE(loop.payload.find("iterations=1"), std::string::npos);
  EXPECT_NE(loop.payload.find("winner=none"), std::string::npos);
  EXPECT_NE(loop.payload.find("committed=none"), std::string::npos);
  EXPECT_NE(loop.payload.find("failed_strategies=none"),
            std::string::npos);
  EXPECT_NE(loop.payload.find("equivalence_rejected=0"),
            std::string::npos);
  EXPECT_EQ(loop.payload.find("still_violating=none"),
            std::string::npos);
  const std::size_t at = loop.payload.find("still_violating=");
  ASSERT_NE(at, std::string::npos);
  const std::size_t end = loop.payload.find(' ', at);
  const std::string still = loop.payload.substr(
      at + 16,
      end == std::string::npos ? std::string::npos : end - at - 16);
  EXPECT_EQ(std::count(still.begin(), still.end(), ','), 1);
  EXPECT_TRUE(shell.ctx.synth.opt_still_violating.size() == 2u);
  EXPECT_EQ(shell.ctx.synth.opt_verilog,
            shell.ctx.synth.mapped_verilog);
}

TEST(CoreCommands, SynthOptRejectsBadOptionsAndLeavesState) {
  Shell shell;
  EXPECT_FALSE(shell.Run("synth_opt").ok);
  TimingTempDir dir;
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("optloop.v", kSynthOptLoopDemo), "optloop"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  EXPECT_FALSE(shell.Run("synth_opt", {"-bogus", "1"}).ok);
  EXPECT_FALSE(shell.Run("synth_opt", {"-strategies"}).ok);
  EXPECT_FALSE(
      shell.Run("synth_opt", {"-strategies", "sideways"}).ok);
  EXPECT_FALSE(
      shell.Run("synth_opt", {"-strategies", "classic,classic"})
          .ok);
  EXPECT_FALSE(shell.Run("synth_opt", {"-strategies", ""}).ok);
  EXPECT_FALSE(shell.Run("synth_opt", {"-margin"}).ok);
  EXPECT_FALSE(shell.Run("synth_opt", {"-margin", "-1"}).ok);
  EXPECT_FALSE(shell.Run("synth_opt", {"-margin", "abc"}).ok);
  EXPECT_FALSE(shell.Run("synth_opt", {"-max_iterations"}).ok);
  EXPECT_FALSE(shell.Run("synth_opt", {"-max_iterations", "0"}).ok);
  EXPECT_FALSE(shell.Run("synth_opt", {"-max_iterations", "x"}).ok);
  EXPECT_FALSE(shell.Run("synth_opt", {"-margin", "0.1", "-margin",
                                       "0.2"})
                   .ok);
  // Every rejection happened before any engine ran, and none of
  // them mapped the design, so the elaborated state is untouched.
  EXPECT_TRUE(shell.ctx.synth.elaborated);
  EXPECT_FALSE(shell.ctx.synth.mapped);
  EXPECT_FALSE(shell.ctx.synth.opt_run);
}

TEST(CoreCommands, SynthOptRequiresAnSdc) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kSynthOptLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("optloop.v", kSynthOptLoopDemo), "optloop"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_map", {"-liberty", dir.Path("cells.lib")})
                    .ok);
  EXPECT_TRUE(shell.ctx.synth.mapped);
  const CommandResult loop = shell.Run("synth_opt");
  EXPECT_FALSE(loop.ok);
  EXPECT_NE(loop.message.find("SDC"), std::string::npos);
}

// S7: the exit report reads at any stage, and a stage not
// reached reports "none" rather than failing the report.
TEST(CoreCommands, SynthReportBeforeAnyStage) {
  Shell shell;
  const CommandResult report = shell.Run("synth_report");
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("stages=none"), std::string::npos);
  EXPECT_NE(report.payload.find("winner=none"), std::string::npos);
  EXPECT_NE(report.payload.find("deliverable=none"),
            std::string::npos);
  EXPECT_NE(report.payload.find("equivalence=not_run"),
            std::string::npos);
  EXPECT_NE(report.payload.find("strategies=none"),
            std::string::npos);
  EXPECT_FALSE(shell.Run("synth_report", {"extra"}).ok);
}

// S7: write_verilog copies the current netlist byte for byte:
// the mapped netlist before the loop, the loop winner after
// it, and a failed write leaves the previous record alone.
TEST(CoreCommands, SynthWriteVerilogWritesMappedThenOptWinner) {
  TimingTempDir dir;
  Shell shell;
  EXPECT_FALSE(shell.Run("write_verilog", {dir.Path("out.v")}).ok);
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcClear));
  const std::string mapped = shell.ctx.synth.mapped_verilog;
  const std::string dest1 = dir.Path("mapped_out.v");
  const CommandResult written = shell.Run("write_verilog", {dest1});
  ASSERT_TRUE(written.ok) << written.message;
  EXPECT_NE(written.payload.find("source=mapped"), std::string::npos);
  EXPECT_NE(written.payload.find(
                "cells=" + std::to_string(shell.ctx.synth.mapped_cells)),
            std::string::npos);
  {
    std::ifstream in_mapped(mapped, std::ios::binary);
    std::ostringstream mapped_text;
    mapped_text << in_mapped.rdbuf();
    std::ifstream in_out(dest1, std::ios::binary);
    std::ostringstream out_text;
    out_text << in_out.rdbuf();
    EXPECT_EQ(out_text.str(), mapped_text.str());
  }
  EXPECT_FALSE(shell.Run("write_verilog").ok);
  EXPECT_FALSE(
      shell.Run("write_verilog", {dest1, "extra"}).ok);
  EXPECT_FALSE(shell.Run("write_verilog",
                         {dir.Path("no_dir/out.v")})
                   .ok);
  EXPECT_EQ(shell.ctx.synth.output_verilog, dest1);
  EXPECT_EQ(shell.ctx.synth.output_source, "mapped");
  const CommandResult loop =
      shell.Run("synth_opt", {"-strategies", "classic"});
  ASSERT_TRUE(loop.ok) << loop.message;
  EXPECT_EQ(shell.ctx.synth.opt_winner, "classic");
  const std::string dest2 = dir.Path("opt_out.v");
  const CommandResult written2 = shell.Run("write_verilog", {dest2});
  ASSERT_TRUE(written2.ok) << written2.message;
  EXPECT_NE(written2.payload.find("source=opt"), std::string::npos);
  EXPECT_EQ(shell.ctx.synth.output_verilog, dest2);
  EXPECT_EQ(shell.ctx.synth.output_source, "opt");
  {
    std::ifstream in_opt(shell.ctx.synth.opt_verilog,
                         std::ios::binary);
    std::ostringstream opt_text;
    opt_text << in_opt.rdbuf();
    std::ifstream in_out(dest2, std::ios::binary);
    std::ostringstream out_text;
    out_text << in_out.rdbuf();
    EXPECT_EQ(out_text.str(), opt_text.str());
  }
  const CommandResult report = shell.Run("synth_report");
  ASSERT_TRUE(report.ok);
  EXPECT_NE(report.payload.find("stages="), std::string::npos);
  EXPECT_NE(report.payload.find("mapped"), std::string::npos);
  EXPECT_NE(report.payload.find("opt"), std::string::npos);
  EXPECT_NE(report.payload.find("output"), std::string::npos);
  EXPECT_NE(report.payload.find("winner=classic"), std::string::npos);
  EXPECT_NE(report.payload.find("output=" + dest2),
            std::string::npos);
  EXPECT_NE(report.payload.find("deliverable=" + dest2),
            std::string::npos);
}

// S7: the loop's per-strategy record carries each commit's
// own STA numbers and its equivalence proof, and the report
// names the winner by the lexicographic rule.
TEST(CoreCommands, SynthReportNamesWinnerAndPerStrategyMetrics) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcClear));
  const CommandResult loop =
      shell.Run("synth_opt", {"-strategies", "classic"});
  ASSERT_TRUE(loop.ok) << loop.message;
  ASSERT_EQ(shell.ctx.synth.opt_strategy_records.size(), 1u);
  EXPECT_NE(shell.ctx.synth.opt_strategy_records[0].find("classic:"),
            std::string::npos);
  EXPECT_NE(shell.ctx.synth.opt_strategy_records[0].find(
                "proof=equivalent"),
            std::string::npos);
  const CommandResult report = shell.Run("synth_report");
  ASSERT_TRUE(report.ok);
  EXPECT_NE(report.payload.find("winner=classic"), std::string::npos);
  EXPECT_NE(report.payload.find("strategies=classic:"),
            std::string::npos);
  EXPECT_NE(report.payload.find("proof=equivalent"),
            std::string::npos);
  EXPECT_NE(report.payload.find(
                "winner_rule=lexicographic:worst_slack_ns,"),
            std::string::npos);
  EXPECT_NEAR(SynthPayloadNumber(report, "opt_worst_slack_ns"), 0.05,
              1e-4);
  EXPECT_NEAR(
      SynthPayloadNumber(report, "opt_total_negative_slack_ns"), 0.0,
      1e-4);
  EXPECT_NE(report.payload.find("opt_still_violating=none"),
            std::string::npos);
}

// The changed-function design for the S7 equivalence tests:
// same ports as optloop, but y2 differs (OR in place of the
// second AND), so its mapped netlist must prove NOT
// equivalent to the optloop mapping.
const char kSynthOptLoopChanged[] = R"V(module optloop (a, b, c, d, y1, y2);
  input a, b, c, d;
  output y1, y2;
  assign y1 = ((a & b) & c) & d;
  assign y2 = ((a | c) & b) & d;
endmodule
)V";

// S7: check_equivalence proves the winner against the mapped
// netlist, rejects a changed function, reports an
// unconcludable proof as unknown, and leaves the session
// record untouched when a precondition fails.
TEST(CoreCommands, SynthCheckEquivalenceProvesWinnerAndRejects) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcClear));
  const CommandResult loop =
      shell.Run("synth_opt", {"-strategies", "classic"});
  ASSERT_TRUE(loop.ok) << loop.message;
  const std::string mapped = shell.ctx.synth.mapped_verilog;
  const std::string winner = shell.ctx.synth.opt_verilog;
  const std::string genlib = shell.ctx.synth.mapped_genlib;
  const CommandResult proof =
      shell.Run("check_equivalence", {mapped, winner});
  ASSERT_TRUE(proof.ok) << proof.message;
  EXPECT_NE(proof.payload.find("verdict=equivalent"),
            std::string::npos);
  EXPECT_TRUE(shell.ctx.synth.equiv_run);
  EXPECT_EQ(shell.ctx.synth.equiv_verdict, "equivalent");
  const CommandResult explicit_genlib = shell.Run(
      "check_equivalence", {mapped, winner, "-genlib", genlib});
  ASSERT_TRUE(explicit_genlib.ok) << explicit_genlib.message;
  // Precondition failures leave the record at the last proof.
  EXPECT_FALSE(shell.Run("check_equivalence", {mapped}).ok);
  EXPECT_FALSE(
      shell.Run("check_equivalence", {mapped, winner, "extra"}).ok);
  EXPECT_FALSE(shell.Run("check_equivalence",
                         {mapped, winner, "-bogus", "1"})
                   .ok);
  EXPECT_FALSE(shell.Run("check_equivalence",
                         {mapped, winner, "-genlib"})
                   .ok);
  EXPECT_FALSE(shell.Run("check_equivalence",
                         {mapped, winner, "-genlib", genlib,
                          "-genlib", genlib})
                   .ok);
  EXPECT_FALSE(shell.Run("check_equivalence",
                         {mapped, dir.Path("missing.v")})
                   .ok);
  EXPECT_EQ(shell.ctx.synth.equiv_verdict, "equivalent");
  // No genlib anywhere: a fresh shell with two readable
  // files still cannot prove without a library.
  {
    Shell bare;
    const std::string first = dir.Write("a.v", kSynthOptLoopDemo);
    const std::string second = dir.Write("b.v", kSynthOptLoopDemo);
    const CommandResult no_genlib =
        bare.Run("check_equivalence", {first, second});
    EXPECT_FALSE(no_genlib.ok);
    EXPECT_NE(no_genlib.message.find("genlib"), std::string::npos);
  }
  // A changed function proves not equivalent.
  {
    TimingTempDir dir2;
    Shell other;
    ASSERT_TRUE(other.Run("create_scenario",
                          {"func_tt", "func", "tt", "estimate"})
                    .ok);
    ASSERT_TRUE(other.Run("read_liberty",
                          {"tt", dir2.Write("cells.lib",
                                            kSynthOptLiberty)})
                    .ok);
    ASSERT_TRUE(other.Run("read_verilog",
                          {dir2.Write("optloop.v",
                                      kSynthOptLoopChanged),
                           "optloop"})
                    .ok);
    ASSERT_TRUE(
        other.Run("read_sdc",
                  {dir2.Write("top.sdc", kSynthOptSdcClear)})
            .ok);
    ASSERT_TRUE(other.Run("elaborate").ok);
    ASSERT_TRUE(other.Run("synth_generic").ok);
    ASSERT_TRUE(other.Run("synth_map", {"-target", "area"}).ok);
    const CommandResult changed = shell.Run(
        "check_equivalence",
        {mapped, other.ctx.synth.mapped_verilog});
    EXPECT_FALSE(changed.ok);
    EXPECT_NE(changed.message.find("not_equivalent"),
              std::string::npos);
    EXPECT_EQ(changed.diag, Diag::kProofUnknown);
    EXPECT_EQ(shell.ctx.synth.equiv_verdict, "not_equivalent");
  }
  // A file the prover cannot read at all is unknown, never a
  // pass, and the session records the unknown verdict.
  const std::string garbage = dir.Write("garbage.v", "not verilog\n");
  const CommandResult unknown =
      shell.Run("check_equivalence", {mapped, garbage});
  EXPECT_FALSE(unknown.ok);
  EXPECT_NE(unknown.message.find("unknown"), std::string::npos);
  EXPECT_EQ(unknown.diag, Diag::kProofUnknown);
  EXPECT_EQ(shell.ctx.synth.equiv_verdict, "unknown");
  const CommandResult report = shell.Run("synth_report");
  ASSERT_TRUE(report.ok);
  EXPECT_NE(report.payload.find("equivalence=unknown"),
            std::string::npos);
}

// S7, measured limit: ABC's mapped reader cannot convert
// assign-based RTL (the conversion fails with an empty
// network), so proving the RTL file against the mapped
// netlist is unknown, never a pass. The command reports
// exactly that, and the session records it. The proof that
// does stand for a strategy output is the loop's own gate:
// every committed candidate was proven kEquivalent against
// its incumbent, transitively from the mapped netlist.
TEST(CoreCommands, SynthCheckEquivalenceRtlVersusMappedIsUnknown) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcClear));
  const CommandResult loop =
      shell.Run("synth_opt", {"-strategies", "classic"});
  ASSERT_TRUE(loop.ok) << loop.message;
  const std::string rtl = dir.Write("rtl.v", kSynthOptLoopDemo);
  const CommandResult proof = shell.Run(
      "check_equivalence", {rtl, shell.ctx.synth.opt_verilog});
  EXPECT_FALSE(proof.ok);
  EXPECT_NE(proof.message.find("unknown"), std::string::npos);
  EXPECT_EQ(proof.diag, Diag::kProofUnknown);
  EXPECT_EQ(shell.ctx.synth.equiv_verdict, "unknown");
}

TEST(CoreCommands, ImportOdbLoadsTheDatabase) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kTimingDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());

  Shell shell;
  const CommandResult imported = shell.Run("import_odb", {db_path});
  ASSERT_TRUE(imported.ok) << imported.message;
  EXPECT_NE(imported.payload.find("design=top"), std::string::npos);
  EXPECT_NE(imported.payload.find("instances=2"), std::string::npos);
  EXPECT_NE(imported.payload.find("nets=3"), std::string::npos);
  ASSERT_TRUE(shell.ctx.timing.odb.has_value());
  const CommandResult missing =
      shell.Run("import_odb", {dir.Path("no_such.odb")});
  EXPECT_FALSE(missing.ok);
  EXPECT_EQ(missing.diag, Diag::kIoError);
}

TEST(CoreCommands, CollateralReadsFailFastOnMissingFiles) {
  TimingTempDir dir;
  Shell shell;
  // A missing collateral file is an io_error at the read command,
  // not a deferred surprise at run_timing time, and it records
  // nothing.
  const CommandResult liberty =
      shell.Run("read_liberty", {"tt", dir.Path("no_such.lib")});
  EXPECT_FALSE(liberty.ok);
  EXPECT_EQ(liberty.diag, Diag::kIoError);
  EXPECT_TRUE(shell.ctx.timing.liberty_by_corner.empty());
  const CommandResult verilog =
      shell.Run("read_verilog", {dir.Path("no_such.v"), "top"});
  EXPECT_FALSE(verilog.ok);
  EXPECT_EQ(verilog.diag, Diag::kIoError);
  EXPECT_TRUE(shell.ctx.timing.verilog_path.empty());
  const CommandResult sdc =
      shell.Run("read_sdc", {dir.Path("no_such.sdc")});
  EXPECT_FALSE(sdc.ok);
  EXPECT_EQ(sdc.diag, Diag::kIoError);
  EXPECT_TRUE(shell.ctx.timing.sdc_path.empty());
  const CommandResult spef =
      shell.Run("set_spef", {dir.Path("no_such.spef")});
  EXPECT_FALSE(spef.ok);
  EXPECT_EQ(spef.diag, Diag::kIoError);
  EXPECT_TRUE(shell.ctx.timing.spef_path.empty());
  // A directory is not a readable collateral file either.
  const CommandResult dir_as_liberty =
      shell.Run("read_liberty", {"tt", dir.Path("")});
  EXPECT_FALSE(dir_as_liberty.ok);
  EXPECT_EQ(dir_as_liberty.diag, Diag::kIoError);
}

TEST(CoreCommands, ReportTimingFullTable) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kTimingLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kTimingSdc)}).ok);
  const CommandResult report = shell.Run("report_timing", {});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=func_tt"), std::string::npos);
  EXPECT_NE(report.payload.find("paths=1"), std::string::npos);
  EXPECT_NE(report.payload.find("report=timing_report_func_tt"),
            std::string::npos);
  EXPECT_NE(report.payload.find("Startpoint: r1/Q"), std::string::npos);
  EXPECT_NE(report.payload.find("Endpoint: r2/D"), std::string::npos);
  EXPECT_NE(report.payload.find("slack (MET): 9.400"), std::string::npos);
  EXPECT_NE(report.payload.find("u1/Y"), std::string::npos);
  EXPECT_NE(report.payload.find("Fanout"), std::string::npos);
  EXPECT_NE(shell.ctx.reports.FindByName(shell.ctx.project,
                                         "timing_report_func_tt"),
            nullptr);
}

TEST(CoreCommands, ReportTimingHoldAndColumns) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kTimingLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kTimingSdc)}).ok);
  const CommandResult report = shell.Run(
      "report_timing", {"-delay_type", "min", "-columns", "point,arrival"});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("slack (MET): 0.450"), std::string::npos);
  EXPECT_NE(report.payload.find("Point"), std::string::npos);
  EXPECT_NE(report.payload.find("Arrival"), std::string::npos);
  EXPECT_EQ(report.payload.find("Fanout"), std::string::npos);
  EXPECT_EQ(report.payload.find("Cap"), std::string::npos);
}

TEST(CoreCommands, ReportTimingPathTypeEnd) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kTimingLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kTimingSdc)}).ok);
  const CommandResult report =
      shell.Run("report_timing", {"-path_type", "end"});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("Endpoint: r2/D"), std::string::npos);
  // The end type prints no startpoint and no point table.
  EXPECT_EQ(report.payload.find("Startpoint:"), std::string::npos);
  EXPECT_EQ(report.payload.find("u1/Y"), std::string::npos);
}

TEST(CoreCommands, ReportTimingToEndpoint) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kTimingLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kTimingSdc)}).ok);
  const CommandResult report =
      shell.Run("report_timing", {"-to", "r2/D"});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("paths=1"), std::string::npos);
  const CommandResult unknown =
      shell.Run("report_timing", {"-to", "r9/D"});
  EXPECT_FALSE(unknown.ok);
}

TEST(CoreCommands, ReportTimingFile) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kTimingLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kTimingSdc)}).ok);
  const std::string file = dir.Path("report.txt");
  const CommandResult report =
      shell.Run("report_timing", {"-file", file});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("file=" + file), std::string::npos);
  std::ifstream in(file);
  ASSERT_TRUE(in);
  std::stringstream contents;
  contents << in.rdbuf();
  EXPECT_NE(contents.str().find("Endpoint: r2/D"), std::string::npos);
  EXPECT_NE(contents.str().find("u1/Y"), std::string::npos);
}

TEST(CoreCommands, ReportTimingRejectsBadOptions) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kTimingLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kTimingSdc)}).ok);
  EXPECT_FALSE(shell.Run("report_timing", {"-bogus", "1"}).ok);
  EXPECT_FALSE(shell.Run("report_timing", {"-columns", "point,bogus"}).ok);
  EXPECT_FALSE(
      shell.Run("report_timing", {"-delay_type", "sideways"}).ok);
  // -to with -max_paths above 1 still fails fast, as before:
  // per-endpoint enumeration is not implemented.
  const CommandResult to_many =
      shell.Run("report_timing", {"-to", "r2/D", "-max_paths", "2"});
  EXPECT_FALSE(to_many.ok);
  EXPECT_EQ(to_many.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(to_many.message.find("does not implement yet"),
            std::string::npos);
  EXPECT_FALSE(shell.Run("report_timing", {"-max_paths", "0"}).ok);
  EXPECT_FALSE(shell.Run("report_timing", {"-path_type", "wide"}).ok);
}

// ---- report_constraint (Immediate unit 6, review item I3) ----------
// The worst-violator tier: the per-class summary rows, the
// critical-range tables, the -verbose paths and pin tables, the
// tier 2 fail-fast, the scene selection, the file form, and the
// no-session failures.

// Sets up the two-flop timing fixture in the shell: one estimate
// scenario, the given Liberty, the netlist and the given SDC.
void BuildReportConstraintDesign(Shell& shell, const TimingTempDir& dir,
                                 const char* liberty, const char* sdc) {
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(
      shell.Run("read_liberty", {"tt", dir.Write("cells.lib", liberty)})
          .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", sdc)}).ok);
}

TEST(ReportConstraint, CleanDesignReportsZeroViolations) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const CommandResult report = shell.Run("report_constraint", {});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("source=verilog"), std::string::npos);
  EXPECT_NE(report.payload.find("scenes=1"), std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt violations=0 "
                                "worst_slack_ns=9.4"),
            std::string::npos);
  EXPECT_NE(report.payload.find("report=constraint_report_func_tt"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt class=max_delay "
                                "violator=- slack=9.4 cost=0 weight=1 "
                                "violations=0"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt class=min_delay "
                                "violator=- slack=0.45 cost=0 weight=1 "
                                "violations=0"),
            std::string::npos);
  // The plain fixture library carries no electrical limit: every
  // DRC class reports limit=none, never a clean worst value.
  EXPECT_NE(report.payload.find("scene=func_tt class=max_transition "
                                "violator=- limit=none weight=1 "
                                "violations=0"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt class=max_capacitance "
                                "violator=- limit=none weight=1 "
                                "violations=0"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt class=max_fanout "
                                "violator=- limit=none weight=1 "
                                "violations=0"),
            std::string::npos);
  EXPECT_NE(report.payload.find("max_transition: no limit defined "
                                "for this design."),
            std::string::npos);
  // No violations means no critical-range section at all.
  EXPECT_EQ(report.payload.find("Critical range"), std::string::npos);
  EXPECT_NE(shell.ctx.reports.FindByName(shell.ctx.project,
                                         "constraint_report_func_tt"),
            nullptr);
}

TEST(ReportConstraint, TightClockSetupViolation) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty,
                              kTimingSdcTight);
  const CommandResult report = shell.Run("report_constraint", {});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=func_tt violations=1 "
                                "worst_slack_ns=-0.1"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt class=max_delay "
                                "violator=r2/D slack=-0.1 cost=0.1 "
                                "weight=1 violations=1"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt class=min_delay "
                                "violator=- slack=0.45 cost=0 weight=1 "
                                "violations=0"),
            std::string::npos);
  EXPECT_NE(report.payload.find("Critical range (max_delay)"),
            std::string::npos);
  EXPECT_NE(report.payload.find("r2/D"), std::string::npos);
  // The default form shows no worst path: that is -verbose.
  EXPECT_EQ(report.payload.find("Worst max_delay path"),
            std::string::npos);
}

TEST(ReportConstraint, VerboseShowsWorstSetupPath) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty,
                              kTimingSdcTight);
  const CommandResult report =
      shell.Run("report_constraint", {"-verbose"});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("Worst max_delay path (r2/D):"),
            std::string::npos);
  EXPECT_NE(report.payload.find("Startpoint: r1/Q"), std::string::npos);
  EXPECT_NE(report.payload.find("slack (VIOLATED): -0.100"),
            std::string::npos);
  // No hold violator, so no hold path even in verbose form.
  EXPECT_EQ(report.payload.find("Worst min_delay path"),
            std::string::npos);
}

TEST(ReportConstraint, ElectricalViolations) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLibertyElectrical,
                              kTimingSdc);
  const CommandResult report = shell.Run("report_constraint", {});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=func_tt violations=3"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt class=max_transition "
                                "violator=u1/Y slack=-0.01 cost=0.01 "
                                "weight=1 violations=1"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt class=max_capacitance "
                                "violator=u1/Y slack=-0.009 cost=0.009 "
                                "weight=1 violations=1"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt class=max_fanout "
                                "violator=u1/Y slack=-1 cost=1 "
                                "weight=1 violations=1"),
            std::string::npos);
  EXPECT_NE(report.payload.find("Critical range (max_transition)"),
            std::string::npos);
  EXPECT_NE(report.payload.find("u1/Y"), std::string::npos);
  // The default DRC rows carry pin and slack only: the
  // value/limit columns are the -verbose form.
  EXPECT_EQ(report.payload.find("Value (ns)"), std::string::npos);
  EXPECT_EQ(report.payload.find("Limit (ns)"), std::string::npos);
}

TEST(ReportConstraint, VerboseShowsDrcPinTables) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLibertyElectrical,
                              kTimingSdc);
  const CommandResult report =
      shell.Run("report_constraint", {"-verbose"});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("Value (ns)"), std::string::npos);
  EXPECT_NE(report.payload.find("Limit (ns)"), std::string::npos);
  EXPECT_NE(report.payload.find("0.04"), std::string::npos);
  EXPECT_NE(report.payload.find("Value (pF)"), std::string::npos);
  EXPECT_NE(report.payload.find("Limit (pF)"), std::string::npos);
  EXPECT_NE(report.payload.find("0.001"), std::string::npos);
  EXPECT_NE(report.payload.find("Value (fanout)"), std::string::npos);
  EXPECT_NE(report.payload.find("Limit (fanout)"), std::string::npos);
}

TEST(ReportConstraint, AllViolatorsFailsFastWithTierTwoMessage) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const CommandResult report =
      shell.Run("report_constraint", {"-all_violators"});
  EXPECT_FALSE(report.ok);
  EXPECT_EQ(report.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(report.message.find("tier 2"), std::string::npos);
}

TEST(ReportConstraint, RejectsBadOptions) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  EXPECT_FALSE(shell.Run("report_constraint", {"-bogus"}).ok);
  EXPECT_FALSE(shell.Run("report_constraint", {"top"}).ok);
  EXPECT_FALSE(
      shell.Run("report_constraint", {"-scene", "func_xx"}).ok);
}

TEST(ReportConstraint, SceneSelectsOneScenario) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_ss", "func", "ss", "estimate"})
          .ok);
  const std::string liberty = dir.Write("cells.lib", kTimingLiberty);
  ASSERT_TRUE(shell.Run("read_liberty", {"tt", liberty}).ok);
  ASSERT_TRUE(shell.Run("read_liberty", {"ss", liberty}).ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kTimingSdc)}).ok);
  const CommandResult report =
      shell.Run("report_constraint", {"-scene", "func_ss"});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scenes=1"), std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_ss"), std::string::npos);
  EXPECT_EQ(report.payload.find("scene=func_tt"), std::string::npos);
}

TEST(ReportConstraint, FileWritesReport) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty,
                              kTimingSdcTight);
  const std::string file = dir.Path("constraint.txt");
  const CommandResult report =
      shell.Run("report_constraint", {"-file", file});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("file=" + file), std::string::npos);
  std::ifstream in(file);
  ASSERT_TRUE(in);
  std::stringstream contents;
  contents << in.rdbuf();
  EXPECT_NE(contents.str().find("Constraint"), std::string::npos);
  EXPECT_NE(contents.str().find("r2/D"), std::string::npos);
  EXPECT_NE(contents.str().find("max_delay"), std::string::npos);
}

TEST(ReportConstraint, NoTimingSessionFails) {
  Shell shell;
  EXPECT_FALSE(shell.Run("report_constraint", {}).ok);
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  EXPECT_FALSE(shell.Run("report_constraint", {}).ok);
}

// ---- report_analysis_coverage (Immediate unit 7, review item I4) ---
// The per-type summary and the per-pin detail form on the clean
// two-flop fixture: r1/D setup and hold untested (no clocked
// startpoint), r2/D setup and hold tested. The filters, the file
// form, and the no-session failures.

// The fixture design for the coverage command: the same
// BuildReportConstraintDesign setup, one estimate scenario.
TEST(ReportAnalysisCoverage, CleanDesignReportsSummaryAndDetail) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const CommandResult report = shell.Run("report_analysis_coverage", {});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("source=verilog"), std::string::npos);
  EXPECT_NE(report.payload.find("scenes=1"), std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt checks=4 tested=2 "
                                "untested=2 report=coverage_report_"
                                "func_tt"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt type=setup tested=1 "
                                "untested=1 percent=50.0"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt type=hold tested=1 "
                                "untested=1 percent=50.0"),
            std::string::npos);
  EXPECT_NE(report.payload.find(
                "scene=func_tt pin=r1/D related=r1/CK type=setup "
                "status=untested reason=no_startpoint_clock"),
            std::string::npos);
  EXPECT_NE(report.payload.find(
                "scene=func_tt pin=r1/D related=r1/CK type=hold "
                "status=untested reason=no_startpoint_clock"),
            std::string::npos);
  EXPECT_NE(report.payload.find(
                "scene=func_tt pin=r2/D related=r2/CK type=setup "
                "status=tested reason=-"),
            std::string::npos);
  EXPECT_NE(report.payload.find(
                "scene=func_tt pin=r2/D related=r2/CK type=hold "
                "status=tested reason=-"),
            std::string::npos);
  // The clean fixture defines no other check type.
  EXPECT_NE(report.payload.find(
                "No checks defined: out_setup, out_hold, recovery, "
                "removal, clock_gating_setup, clock_gating_hold, "
                "no-change, min_pulse_width."),
            std::string::npos);
  EXPECT_NE(shell.ctx.reports.FindByName(shell.ctx.project,
                                         "coverage_report_func_tt"),
            nullptr);
}

TEST(ReportAnalysisCoverage, StatusDetailsFiltersDetailRows) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const CommandResult tested = shell.Run(
      "report_analysis_coverage", {"-status_details", "tested"});
  ASSERT_TRUE(tested.ok) << tested.message;
  EXPECT_NE(tested.payload.find("pin=r2/D"), std::string::npos);
  EXPECT_EQ(tested.payload.find("pin=r1/D"), std::string::npos);
  // The summary still counts the untested rows.
  EXPECT_NE(tested.payload.find("scene=func_tt checks=4 tested=2 "
                                "untested=2"),
            std::string::npos);
  const CommandResult untested = shell.Run(
      "report_analysis_coverage", {"-status_details", "untested"});
  ASSERT_TRUE(untested.ok) << untested.message;
  EXPECT_NE(untested.payload.find("pin=r1/D"), std::string::npos);
  EXPECT_EQ(untested.payload.find("pin=r2/D"), std::string::npos);
}

TEST(ReportAnalysisCoverage, CheckTypeFiltersDetailRows) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const CommandResult report = shell.Run("report_analysis_coverage",
                                         {"-check_type", "hold"});
  ASSERT_TRUE(report.ok) << report.message;
  // The detail rows are filtered to hold only; the summary payload
  // lines still count every type.
  EXPECT_NE(report.payload.find("type=hold status="),
            std::string::npos);
  EXPECT_EQ(report.payload.find("type=setup status="),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt checks=4 tested=2 "
                                "untested=2"),
            std::string::npos);
}

TEST(ReportAnalysisCoverage, ExcludeUntestedDropsUntestedRows) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const CommandResult report =
      shell.Run("report_analysis_coverage", {"-exclude_untested"});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("pin=r2/D"), std::string::npos);
  EXPECT_EQ(report.payload.find("pin=r1/D"), std::string::npos);
  // The summary still counts the untested rows.
  EXPECT_NE(report.payload.find("scene=func_tt checks=4 tested=2 "
                                "untested=2"),
            std::string::npos);
}

TEST(ReportAnalysisCoverage, RejectsBadOptions) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  EXPECT_FALSE(shell.Run("report_analysis_coverage", {"-bogus"}).ok);
  EXPECT_FALSE(shell.Run("report_analysis_coverage", {"top"}).ok);
  EXPECT_FALSE(shell.Run("report_analysis_coverage",
                         {"-status_details", "all"})
                   .ok);
  EXPECT_FALSE(shell.Run("report_analysis_coverage",
                         {"-check_type", "max_skew"})
                   .ok);
  EXPECT_FALSE(shell.Run("report_analysis_coverage",
                         {"-scene", "func_xx"})
                   .ok);
}

TEST(ReportAnalysisCoverage, SceneSelectsOneScenario) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_ss", "func", "ss", "estimate"})
          .ok);
  const std::string liberty = dir.Write("cells.lib", kTimingLiberty);
  ASSERT_TRUE(shell.Run("read_liberty", {"tt", liberty}).ok);
  ASSERT_TRUE(shell.Run("read_liberty", {"ss", liberty}).ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kTimingSdc)}).ok);
  const CommandResult report =
      shell.Run("report_analysis_coverage", {"-scene", "func_ss"});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scenes=1"), std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_ss"), std::string::npos);
  EXPECT_EQ(report.payload.find("scene=func_tt"), std::string::npos);
}

TEST(ReportAnalysisCoverage, FileWritesReport) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const std::string file = dir.Path("coverage.txt");
  const CommandResult report =
      shell.Run("report_analysis_coverage", {"-file", file});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("file=" + file), std::string::npos);
  std::ifstream in(file);
  ASSERT_TRUE(in);
  std::stringstream contents;
  contents << in.rdbuf();
  EXPECT_NE(contents.str().find("Check Type"), std::string::npos);
  EXPECT_NE(contents.str().find("r1/D"), std::string::npos);
  EXPECT_NE(contents.str().find("no_startpoint_clock"),
            std::string::npos);
}

TEST(ReportAnalysisCoverage, NoTimingSessionFails) {
  Shell shell;
  EXPECT_FALSE(shell.Run("report_analysis_coverage", {}).ok);
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  EXPECT_FALSE(shell.Run("report_analysis_coverage", {}).ok);
}

// QoR and bottleneck reports (Immediate unit 9, review item I9).
TEST(ReportQor, CleanDesignReportsGroupsCellsAndDrc) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const CommandResult report = shell.Run("report_qor", {});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=func_tt setup_groups=1 "
                                "hold_groups=1 union_tns=0 "
                                "union_endpoints=0 every_group_tns=0 "
                                "every_group_endpoints=0 "
                                "hold_union_tns=0 hold_union_endpoints=0 "
                                "hold_every_group_tns=0 "
                                "hold_every_group_endpoints=0 cells=3 "
                                "area=22 compile_cpu_s=n/a "
                                "report=qor_report_func_tt"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt group=clk check=setup "
                                "wns=9.4 tns=0 violating_paths=0"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt group=clk check=hold "
                                "wns=0.45 tns=0 violating_paths=0"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt cell=DFF count=2 "
                                "area=20"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt cell=BUF count=1 "
                                "area=2"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt drc=max_transition "
                                "violations=0 worst_slack=no limit"),
            std::string::npos);
  EXPECT_NE(report.payload.find("Path groups (setup):"),
            std::string::npos);
  EXPECT_NE(report.payload.find("Cells: 3, total area 22"),
            std::string::npos);
  EXPECT_NE(report.payload.find("Compile CPU: n/a (no synthesis run "
                                "in this session)"),
            std::string::npos);
  EXPECT_NE(shell.ctx.reports.FindByName(shell.ctx.project,
                                         "qor_report_func_tt"),
            nullptr);
}

TEST(ReportQor, TightClockUnionVsEveryGroup) {
  // Two group_path commands both matching r2/D: the union TNS
  // counts the endpoint once (-0.1), the every-group TNS once
  // per group (-0.2).
  TimingTempDir dir;
  Shell shell;
  const std::string sdc =
      std::string(kTimingSdcTight) +
      "group_path -name fast -to [get_pins r2/D]\n"
      "group_path -name slow -to [get_pins r2/D]\n";
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, sdc.c_str());
  const CommandResult report = shell.Run("report_qor", {});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("union_tns=-0.1 union_endpoints=1 "
                                "every_group_tns=-0.2 "
                                "every_group_endpoints=2"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt group=fast check=setup "
                                "wns=-0.1 tns=-0.1 violating_paths=1"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt group=slow check=setup "
                                "wns=-0.1 tns=-0.1 violating_paths=1"),
            std::string::npos);
  // No clock-group row: the group_path exceptions take precedence.
  EXPECT_EQ(report.payload.find("group=clk check=setup"),
            std::string::npos);
}

TEST(ReportQor, RejectsBadOptions) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  EXPECT_FALSE(shell.Run("report_qor", {"-bogus"}).ok);
  EXPECT_FALSE(shell.Run("report_qor", {"top"}).ok);
  EXPECT_FALSE(shell.Run("report_qor", {"-scene", "func_xx"}).ok);
}

TEST(ReportQor, SceneSelectsOneScenario) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_ss", "func", "ss", "estimate"})
          .ok);
  const std::string liberty = dir.Write("cells.lib", kTimingLiberty);
  ASSERT_TRUE(shell.Run("read_liberty", {"tt", liberty}).ok);
  ASSERT_TRUE(shell.Run("read_liberty", {"ss", liberty}).ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kTimingSdc)}).ok);
  const CommandResult report =
      shell.Run("report_qor", {"-scene", "func_ss"});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=func_ss"), std::string::npos);
  EXPECT_EQ(report.payload.find("scene=func_tt"), std::string::npos);
}

TEST(ReportQor, FileWritesReport) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const std::string file = dir.Path("qor.txt");
  const CommandResult report = shell.Run("report_qor", {"-file", file});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("file=" + file), std::string::npos);
  std::ifstream in(file);
  ASSERT_TRUE(in);
  std::stringstream contents;
  contents << in.rdbuf();
  EXPECT_NE(contents.str().find("Path groups (setup):"),
            std::string::npos);
  EXPECT_NE(contents.str().find("Cells: 3, total area 22"),
            std::string::npos);
}

TEST(SetBottleneckCapture, AcceptsOnOffAndRejectsOther) {
  Shell shell;
  const CommandResult on = shell.Run("set_bottleneck_capture", {"on"});
  ASSERT_TRUE(on.ok) << on.message;
  EXPECT_NE(on.payload.find("bottleneck_capture=on"), std::string::npos);
  EXPECT_TRUE(shell.ctx.timing.bottleneck_capture);
  const CommandResult off = shell.Run("set_bottleneck_capture", {"off"});
  ASSERT_TRUE(off.ok) << off.message;
  EXPECT_NE(off.payload.find("bottleneck_capture=off"),
            std::string::npos);
  EXPECT_FALSE(shell.ctx.timing.bottleneck_capture);
  EXPECT_FALSE(shell.Run("set_bottleneck_capture", {"yes"}).ok);
  EXPECT_FALSE(shell.Run("set_bottleneck_capture", {}).ok);
  EXPECT_FALSE(shell.Run("set_bottleneck_capture", {"on", "off"}).ok);
}

TEST(ReportBottleneck, RequiresCaptureOn) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdcTight);
  const CommandResult run = shell.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  const CommandResult report = shell.Run("report_bottleneck", {});
  ASSERT_FALSE(report.ok);
  EXPECT_NE(report.message.find("bottleneck capture was off"),
            std::string::npos);
}

TEST(ReportBottleneck, RequiresTimingRun) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdcTight);
  ASSERT_TRUE(shell.Run("set_bottleneck_capture", {"on"}).ok);
  const CommandResult report = shell.Run("report_bottleneck", {});
  ASSERT_FALSE(report.ok);
  EXPECT_NE(report.message.find("no timing results"),
            std::string::npos);
}

TEST(ReportBottleneck, RanksViolatingCells) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdcTight);
  ASSERT_TRUE(shell.Run("set_bottleneck_capture", {"on"}).ok);
  const CommandResult run = shell.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  const CommandResult report = shell.Run("report_bottleneck", {});
  ASSERT_TRUE(report.ok) << report.message;
  // One violating path, through r1, u1 and r2: all three rank
  // with one path each, ties broken by worst slack then name.
  EXPECT_NE(report.payload.find("scene=all delay_type=max paths=1 "
                                "cells=3 report=bottleneck_report_all"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=all rank=1 cell=r1 type=DFF "
                                "paths=1 worst_slack=-0.1"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=all rank=2 cell=r2 type=DFF "
                                "paths=1 worst_slack=-0.1"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=all rank=3 cell=u1 type=BUF "
                                "paths=1 worst_slack=-0.1"),
            std::string::npos);
  EXPECT_NE(shell.ctx.reports.FindByName(shell.ctx.project,
                                         "bottleneck_report_all"),
            nullptr);
}

TEST(ReportBottleneck, MaxCellsLimitsRanking) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdcTight);
  ASSERT_TRUE(shell.Run("set_bottleneck_capture", {"on"}).ok);
  const CommandResult run = shell.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  const CommandResult report =
      shell.Run("report_bottleneck", {"-max_cells", "1"});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("paths=1 cells=1"), std::string::npos);
  EXPECT_NE(report.payload.find("rank=1 cell=r1"), std::string::npos);
  EXPECT_EQ(report.payload.find("rank=2"), std::string::npos);
}

TEST(ReportBottleneck, HoldKindWithNoViolationsRanksEmpty) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdcTight);
  ASSERT_TRUE(shell.Run("set_bottleneck_capture", {"on"}).ok);
  const CommandResult run = shell.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  const CommandResult report =
      shell.Run("report_bottleneck", {"-delay_type", "min"});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("delay_type=min paths=0 cells=0"),
            std::string::npos);
  EXPECT_NE(report.payload.find("(no violating paths captured)"),
            std::string::npos);
}

TEST(ReportBottleneck, CaptureOffClearsStoredPaths) {
  // A second run_timing with the capture off clears the saved
  // paths, so the report fails instead of ranking stale data.
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdcTight);
  ASSERT_TRUE(shell.Run("set_bottleneck_capture", {"on"}).ok);
  ASSERT_TRUE(shell.Run("run_timing").ok);
  ASSERT_TRUE(shell.Run("set_bottleneck_capture", {"off"}).ok);
  ASSERT_TRUE(shell.Run("run_timing").ok);
  const CommandResult report = shell.Run("report_bottleneck", {});
  ASSERT_FALSE(report.ok);
  EXPECT_NE(report.message.find("bottleneck capture was off"),
            std::string::npos);
}

TEST(ReportBottleneck, RejectsBadOptions) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdcTight);
  ASSERT_TRUE(shell.Run("set_bottleneck_capture", {"on"}).ok);
  ASSERT_TRUE(shell.Run("run_timing").ok);
  EXPECT_FALSE(shell.Run("report_bottleneck", {"-delay_type", "ave"}).ok);
  EXPECT_FALSE(shell.Run("report_bottleneck", {"-max_cells", "0"}).ok);
  EXPECT_FALSE(shell.Run("report_bottleneck", {"-max_cells", "x"}).ok);
  EXPECT_FALSE(shell.Run("report_bottleneck", {"-scene", "func_xx"}).ok);
  EXPECT_FALSE(shell.Run("report_bottleneck", {"top"}).ok);
}

// Check-specific reports (Immediate unit 10, review item T8).
void BuildGatedCheckDesign(Shell& shell, const TimingTempDir& dir,
                           const char* verilog) {
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kTimingLibertyGated)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", verilog), "top"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kTimingSdc)}).ok);
}

TEST(ReportGlobalTiming, CleanDesignReportsWorstPaths) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const CommandResult report = shell.Run("report_global_timing", {});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=func_tt setup_wns=9.4 "
                                "setup_tns=0 setup_violating=0 "
                                "hold_wns=0.45 hold_tns=0 "
                                "hold_violating=0 report="
                                "global_timing_report_func_tt"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt group=clk check=setup "
                                "endpoint=r2/D startpoint=r1/Q "
                                "slack=9.4"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt group=clk check=hold "
                                "endpoint=r2/D startpoint=r1/Q "
                                "slack=0.45"),
            std::string::npos);
  EXPECT_NE(report.payload.find("Global timing (scene func_tt):"),
            std::string::npos);
  EXPECT_NE(report.payload.find("Worst paths (setup):"),
            std::string::npos);
  EXPECT_NE(report.payload.find("Worst paths (hold):"),
            std::string::npos);
  EXPECT_NE(shell.ctx.reports.FindByName(shell.ctx.project,
                                         "global_timing_report_func_tt"),
            nullptr);
}

TEST(ReportGlobalTiming, DelayTypeSelectsKind) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const CommandResult report =
      shell.Run("report_global_timing", {"-delay_type", "min"});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("check=hold"), std::string::npos);
  EXPECT_EQ(report.payload.find("check=setup"), std::string::npos);
  EXPECT_EQ(report.payload.find("Worst paths (setup):"),
            std::string::npos);
  EXPECT_NE(report.payload.find("Worst paths (hold):"),
            std::string::npos);
}

TEST(ReportGlobalTiming, RejectsBadOptions) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  EXPECT_FALSE(shell.Run("report_global_timing", {"-bogus"}).ok);
  EXPECT_FALSE(shell.Run("report_global_timing", {"top"}).ok);
  EXPECT_FALSE(
      shell.Run("report_global_timing", {"-delay_type", "ave"}).ok);
  EXPECT_FALSE(
      shell.Run("report_global_timing", {"-scene", "func_xx"}).ok);
}

TEST(ReportGlobalTiming, FileWritesReport) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const std::string file = dir.Path("global-timing.txt");
  const CommandResult report =
      shell.Run("report_global_timing", {"-file", file});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("file=" + file), std::string::npos);
  std::ifstream in(file);
  ASSERT_TRUE(in);
  std::stringstream contents;
  contents << in.rdbuf();
  EXPECT_NE(contents.str().find("Global timing (scene func_tt):"),
            std::string::npos);
  EXPECT_NE(contents.str().find("r2/D"), std::string::npos);
}

TEST(ReportGlobalSlack, CleanDesignListsEveryEndpoint) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const CommandResult report = shell.Run("report_global_slack", {});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=func_tt check=setup pin=r2/D "
                                "slack=9.4"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt check=hold pin=r2/D "
                                "slack=0.45"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt check=setup "
                                "endpoints=1 violating=0"),
            std::string::npos);
  EXPECT_NE(report.payload.find("Global slack (scene func_tt):"),
            std::string::npos);
  EXPECT_NE(shell.ctx.reports.FindByName(shell.ctx.project,
                                         "global_slack_report_func_tt"),
            nullptr);
}

TEST(ReportGlobalSlack, SlackCeilingFilters) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const CommandResult report = shell.Run(
      "report_global_slack", {"-slack_lesser_than", "1.0"});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=func_tt check=hold pin=r2/D "
                                "slack=0.45"),
            std::string::npos);
  EXPECT_EQ(report.payload.find("check=setup pin=r2/D"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt check=setup "
                                "endpoints=0 violating=0"),
            std::string::npos);
}

TEST(ReportGlobalSlack, RejectsBadOptions) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  EXPECT_FALSE(shell.Run("report_global_slack", {"-bogus"}).ok);
  EXPECT_FALSE(shell.Run("report_global_slack", {"top"}).ok);
  EXPECT_FALSE(
      shell.Run("report_global_slack", {"-delay_type", "ave"}).ok);
  EXPECT_FALSE(shell.Run("report_global_slack",
                         {"-slack_lesser_than", "x"})
                   .ok);
  EXPECT_FALSE(
      shell.Run("report_global_slack", {"-scene", "func_xx"}).ok);
}

TEST(ReportGlobalSlack, NoTimingSessionFails) {
  Shell shell;
  EXPECT_FALSE(shell.Run("report_global_slack", {}).ok);
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  EXPECT_FALSE(shell.Run("report_global_slack", {}).ok);
}

TEST(ReportMinPeriod, CleanDesignReportsClockRow) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const CommandResult report = shell.Run("report_min_period", {});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=func_tt checks=1 violating=0 "
                                "worst_slack=9.4 report="
                                "min_period_report_func_tt"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt clock=clk period=10 "
                                "min_period=0.6 slack=9.4 "
                                "worst_pin=r2/D"),
            std::string::npos);
  EXPECT_NE(report.payload.find("Minimum period (scene func_tt):"),
            std::string::npos);
  EXPECT_NE(shell.ctx.reports.FindByName(shell.ctx.project,
                                         "min_period_report_func_tt"),
            nullptr);
}

TEST(ReportMinPeriod, VerboseListsPinChecks) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const CommandResult report =
      shell.Run("report_min_period", {"-verbose"});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=func_tt pin=r2/D clock=clk "
                                "period=10 min_period=0.6 slack=9.4"),
            std::string::npos);
}

TEST(ReportMinPeriod, TightClockReportsViolation) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdcTight);
  const CommandResult report = shell.Run("report_min_period", {});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=func_tt clock=clk period=0.5 "
                                "min_period=0.6 slack=-0.1 "
                                "worst_pin=r2/D"),
            std::string::npos);
}

TEST(ReportMinPeriod, RejectsBadOptions) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  EXPECT_FALSE(shell.Run("report_min_period", {"-bogus"}).ok);
  EXPECT_FALSE(shell.Run("report_min_period", {"top"}).ok);
  EXPECT_FALSE(shell.Run("report_min_period", {"-scene", "func_xx"}).ok);
}

TEST(ReportMinPulseWidth, ReportsWidths) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty,
                              kTimingSdcMinPulseWidth);
  const CommandResult report = shell.Run("report_min_pulse_width", {});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=func_tt checks=4 violating=0 "
                                "worst_slack=4 unevaluated=0 report="
                                "min_pulse_width_report_func_tt"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt pin=r1/CK "
                                "transition=rise width=5 min_width=1 "
                                "slack=4"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt pin=r2/CK "
                                "transition=fall width=5 min_width=1 "
                                "slack=4"),
            std::string::npos);
  EXPECT_NE(report.payload.find("Minimum pulse width (scene func_tt):"),
            std::string::npos);
  EXPECT_NE(shell.ctx.reports.FindByName(
                shell.ctx.project, "min_pulse_width_report_func_tt"),
            nullptr);
}

TEST(ReportMinPulseWidth, ViolatorsOnlyEmptyOnClean) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty,
                              kTimingSdcMinPulseWidth);
  const CommandResult report =
      shell.Run("report_min_pulse_width", {"-violators"});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("(no checks pass the selection)"),
            std::string::npos);
  EXPECT_EQ(report.payload.find("pin=r1/CK"), std::string::npos);
}

TEST(ReportMinPulseWidth, NoConstraintReportsEmpty) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const CommandResult report = shell.Run("report_min_pulse_width", {});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=func_tt checks=0 violating=0 "
                                "worst_slack=- unevaluated=0"),
            std::string::npos);
  EXPECT_NE(report.payload.find("(no checks pass the selection)"),
            std::string::npos);
}

TEST(ReportMinPulseWidth, RejectsBadOptions) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty,
                              kTimingSdcMinPulseWidth);
  EXPECT_FALSE(shell.Run("report_min_pulse_width", {"-bogus"}).ok);
  EXPECT_FALSE(shell.Run("report_min_pulse_width", {"top"}).ok);
  EXPECT_FALSE(
      shell.Run("report_min_pulse_width", {"-scene", "func_xx"}).ok);
}

TEST(ReportClockGatingCheck, UntestedEnableReportsReason) {
  TimingTempDir dir;
  Shell shell;
  BuildGatedCheckDesign(shell, dir, kTimingVerilogGated);
  const CommandResult report =
      shell.Run("report_clock_gating_check", {});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=func_tt checks=1 tested=0 "
                                "violating=0 report="
                                "clock_gating_check_report_func_tt"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt enable=g1/B clock=g1/A "
                                "setup_slack=- hold_slack=- "
                                "status=untested: no_startpoint_clock"),
            std::string::npos);
  EXPECT_NE(report.payload.find("Clock gating checks (scene func_tt):"),
            std::string::npos);
  EXPECT_NE(shell.ctx.reports.FindByName(
                shell.ctx.project,
                "clock_gating_check_report_func_tt"),
            nullptr);
}

TEST(ReportClockGatingCheck, TestedEnableReportsNoMeasuredSlack) {
  // The enable is driven by a flop clocked by clk, so the
  // coverage marks the check tested. But the engine produces
  // no gated-clock path end for this session (verified with
  // and without an explicit set_clock_gating_check in the
  // SDC), so there is no measured slack to report: the report
  // lists the check as tested with unmeasured slacks, never
  // as passing. If the engine ever produces a gated-clock
  // end, the slack columns will carry its values.
  TimingTempDir dir;
  Shell shell;
  BuildGatedCheckDesign(shell, dir, kTimingVerilogGatedTested);
  const CommandResult report =
      shell.Run("report_clock_gating_check", {});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=func_tt checks=1 tested=1 "
                                "violating=0"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt enable=g1/B clock=g1/A "
                                "setup_slack=- hold_slack=- "
                                "status=tested"),
            std::string::npos);
  EXPECT_NE(report.payload.find("no measured slack"),
            std::string::npos);
}

TEST(ReportClockGatingCheck, NoGateReportsEmpty) {
  TimingTempDir dir;
  Shell shell;
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  const CommandResult report =
      shell.Run("report_clock_gating_check", {});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=func_tt checks=0 tested=0 "
                                "violating=0"),
            std::string::npos);
  EXPECT_NE(report.payload.find("No clock-gating checks defined: no "
                                "gated-clock enable in the design."),
            std::string::npos);
}

TEST(ReportClockGatingCheck, RejectsBadOptions) {
  TimingTempDir dir;
  Shell shell;
  BuildGatedCheckDesign(shell, dir, kTimingVerilogGated);
  EXPECT_FALSE(shell.Run("report_clock_gating_check", {"-bogus"}).ok);
  EXPECT_FALSE(shell.Run("report_clock_gating_check", {"top"}).ok);
  EXPECT_FALSE(
      shell.Run("report_clock_gating_check", {"-scene", "func_xx"}).ok);
}

// The timing_summary payload on the optloop acceptance chain:
// mapped, loop winner classic at worst slack +0.05 ns, run_timing
// on the optimized netlist. The payload carries the scene summary
// from the last run, the worst-violator rows, worst paths across
// endpoints, the coverage summary, and the QoR numbers, and
// registers no report binding of its own. The clock table is
// empty in the read_sdc-only flow (see below); the row rendering
// itself is covered by ShowsSessionClockRow.
TEST(TimingSummary, ReportsOptloopAcceptanceNumbers) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcClear));
  const CommandResult loop =
      shell.Run("synth_opt", {"-strategies", "classic"});
  ASSERT_TRUE(loop.ok) << loop.message;
  const CommandResult run = shell.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  const std::size_t bindings_before =
      shell.ctx.reports.bindings(shell.ctx.project).size();
  const CommandResult summary = shell.Run("timing_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  // A query, not a report: no binding is registered.
  EXPECT_EQ(shell.ctx.reports.bindings(shell.ctx.project).size(),
            bindings_before);
  EXPECT_NE(summary.payload.find("source=verilog scenes=1"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("scene=func_tt mode=func corner=tt "
                                 "parasitics=estimate"),
            std::string::npos);
  EXPECT_NEAR(SynthPayloadNumber(summary, "worst_slack_ns"), 0.05,
              1e-4);
  EXPECT_NEAR(SynthPayloadNumber(summary, "total_negative_slack_ns"),
              0.0, 1e-4);
  // The clock row IS present since the clock-network unit:
  // read_sdc wires the file's create_clock into the session
  // constraint set (the F2 fix), so the vclk the file defines
  // renders here as an unresolved (targetless, kEmpty) row.
  // Before that fix this assertion read find("clock name=") ==
  // npos; it moved only because the flow's own SDC now wires
  // its clock. ShowsSessionClockRow below covers the bound,
  // interactive form of the same row.
  EXPECT_NE(summary.payload.find(
                "clock name=vclk generated=0 period=1.25 rise=0 "
                "fall=0.625 attrs=u skew=none sources={}"),
            std::string::npos);
  // No violations anywhere, so the timing classes name no
  // violator and cost zero, and the DRC classes carry no limit.
  EXPECT_NE(summary.payload.find("scene=func_tt class=max_delay "
                                 "violator=- slack=0.05 cost=0 weight=1 "
                                 "violations=0"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("scene=func_tt class=min_delay "
                                 "violator=-"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("scene=func_tt class=max_transition "
                                 "violator=- limit=none weight=1 "
                                 "violations=0"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("scene=func_tt class=max_capacitance "
                                 "violator=- limit=none weight=1 "
                                 "violations=0"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("scene=func_tt class=max_fanout "
                                 "violator=- limit=none weight=1 "
                                 "violations=0"),
            std::string::npos);
  // Worst paths across endpoints, worst first: both outputs
  // arrive at 1.2 ns against the 1.25 ns clock.
  EXPECT_NE(summary.payload.find(
                "path scene=func_tt check=setup endpoint=y1"),
            std::string::npos);
  EXPECT_NE(summary.payload.find(
                "path scene=func_tt check=setup endpoint=y2"),
            std::string::npos);
  // Coverage totals: every defined check is counted, tested
  // plus untested.
  const std::size_t coverage_at =
      summary.payload.find("coverage scene=func_tt checks=");
  ASSERT_NE(coverage_at, std::string::npos);
  const std::size_t coverage_end =
      summary.payload.find('\n', coverage_at);
  const std::string coverage_line = summary.payload.substr(
      coverage_at,
      coverage_end == std::string::npos
          ? std::string::npos
          : coverage_end - coverage_at);
  const auto coverage_number = [&coverage_line](const char* key) {
    const std::size_t at = coverage_line.find(key);
    EXPECT_NE(at, std::string::npos) << "missing " << key;
    if (at == std::string::npos) return 0u;
    return static_cast<unsigned>(
        std::stoul(coverage_line.substr(at + std::strlen(key))));
  };
  const unsigned checks = coverage_number("checks=");
  const unsigned tested = coverage_number("tested=");
  const unsigned untested = coverage_number("untested=");
  EXPECT_GT(checks, 0u);
  EXPECT_EQ(tested + untested, checks);
  // QoR: the classic winner's four AND2 cells, area 8, and the
  // vclk setup group at WNS +0.05 ns with no violations.
  EXPECT_NE(summary.payload.find("qor scene=func_tt"), std::string::npos);
  EXPECT_NE(summary.payload.find("cells=4 area=8"), std::string::npos);
  EXPECT_NE(summary.payload.find("compile_cpu_s="), std::string::npos);
  EXPECT_EQ(summary.payload.find("compile_cpu_s=n/a"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("qor scene=func_tt group=vclk "
                                 "check=setup wns=0.05 tns=0 "
                                 "violating_paths=0"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("qor scene=func_tt cell=AND2 count=4 "
                                 "area=8"),
            std::string::npos);
}

// U11: timing_summary carries the per-endpoint slacks: an
// endpoints summary line per scene (total, shown, cap) and
// the shown endpoint rows, worst first, the setup groups'
// endpoint union by pin. On the optloop chain both outputs
// are endpoints of the vclk setup group at the WNS slack.
TEST(TimingSummary, EmitsEndpointSlacksWorstFirst) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcClear));
  ASSERT_TRUE(shell.Run("synth_opt", {"-strategies", "classic"}).ok);
  ASSERT_TRUE(shell.Run("run_timing").ok);
  const CommandResult summary = shell.Run("timing_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  const std::size_t at = summary.payload.find(
      "endpoints scene=func_tt check=setup total=");
  ASSERT_NE(at, std::string::npos) << summary.payload;
  const std::size_t line_end = summary.payload.find('\n', at);
  const std::string line = summary.payload.substr(at, line_end - at);
  const auto field = [&line](const char* key) {
    const std::size_t key_at = line.find(key);
    EXPECT_NE(key_at, std::string::npos) << "missing " << key;
    if (key_at == std::string::npos) return 0;
    return std::stoi(line.substr(key_at + std::strlen(key)));
  };
  const int total = field("total=");
  const int shown = field("shown=");
  const int cap = field("cap=");
  EXPECT_GE(total, 2);
  EXPECT_EQ(shown, std::min(total, cap));
  EXPECT_GT(cap, 0);
  // The endpoint rows: exactly `shown` of them, slacks
  // non-decreasing (worst first), both outputs present, and
  // the worst row at the scene's WNS.
  std::vector<std::pair<std::string, double>> rows;
  std::size_t scan = 0;
  while (true) {
    const std::size_t row_at =
        summary.payload.find("\nendpoint scene=func_tt ", scan);
    if (row_at == std::string::npos) break;
    const std::size_t row_end = summary.payload.find('\n', row_at + 1);
    const std::string row = summary.payload.substr(
        row_at + 1, row_end == std::string::npos
                        ? std::string::npos
                        : row_end - row_at - 1);
    const std::size_t pin_at = row.find("pin=");
    const std::size_t slack_at = row.find(" slack=");
    rows.emplace_back(
        row.substr(pin_at + 4, slack_at - pin_at - 4),
        std::stod(row.substr(slack_at + 7)));
    scan = row_at + 1;
  }
  ASSERT_EQ(rows.size(), static_cast<std::size_t>(shown));
  bool saw_y1 = false;
  bool saw_y2 = false;
  for (std::size_t i = 0; i < rows.size(); ++i) {
    if (i > 0) EXPECT_LE(rows[i - 1].second, rows[i].second);
    saw_y1 = saw_y1 || rows[i].first == "y1";
    saw_y2 = saw_y2 || rows[i].first == "y2";
  }
  EXPECT_TRUE(saw_y1);
  EXPECT_TRUE(saw_y2);
  EXPECT_NEAR(rows.front().second, 0.05, 1e-4);
}

// U5: builds the closure fixture's imported-ODB session and
// runs timing on it, so the capture tests below share one
// setup: the LEF/DEF design, the closure Liberty, and the 1 ns
// clock SDC, with the weak BUF_X1 in place (setup slack -0.1).
static bool BuildClosureTimingSession(Shell& shell, TimingTempDir& dir) {
  db::OdbDatabase database;
  if (!database.ReadLef(dir.Write("cells.lef", kClosureLef)).ok()) {
    return false;
  }
  if (!database.ReadDef(dir.Write("top.def", kClosureDef)).ok()) {
    return false;
  }
  const std::string db_path = dir.Path("top.odb");
  if (!database.WriteDb(db_path).ok()) return false;
  if (!shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
           .ok) {
    return false;
  }
  if (!shell.Run("read_liberty",
                 {"tt", dir.Write("cells.lib", kClosureLiberty)})
           .ok) {
    return false;
  }
  if (!shell.Run("import_odb", {db_path}).ok) return false;
  if (!shell.Run("read_sdc", {dir.Write("top.sdc", kClosureSdc)}).ok) {
    return false;
  }
  return true;
}

// U5: with bottleneck capture on over the closure fixture,
// timing_summary carries the capture line and per-point lines
// for the worst path: the payload the Timing Paths strip draws
// from. The closure fixture's worst setup path violates
// (-0.1 ns at the 1 ns clock), so the capture holds it.
TEST(TimingSummary, EmitsCapturePointsForWorstPath) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(BuildClosureTimingSession(shell, dir));
  ASSERT_TRUE(shell.Run("set_bottleneck_capture", {"on"}).ok);
  const CommandResult run = shell.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  const CommandResult summary = shell.Run("timing_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find("capture enabled=1"),
            std::string::npos);
  // The worst setup path is the payload's first setup path
  // line; its slack is the fixture's measured -0.1 ns.
  const std::string path_key =
      "path scene=func_tt check=setup endpoint=";
  const std::size_t path_at = summary.payload.find(path_key);
  ASSERT_NE(path_at, std::string::npos);
  const std::size_t ep_start = path_at + path_key.size();
  const std::size_t ep_end = summary.payload.find(' ', ep_start);
  ASSERT_NE(ep_end, std::string::npos);
  const std::string endpoint =
      summary.payload.substr(ep_start, ep_end - ep_start);
  EXPECT_EQ(endpoint, "r2/D");
  EXPECT_NEAR(SynthPayloadNumber(summary, "worst_slack_ns"), -0.1,
              1e-6);
  // Its point lines follow it in order, index 0 first, and
  // there are at least two points: a strip needs a segment.
  const std::string point_key = "point scene=func_tt check=setup "
                                "endpoint=" +
                                endpoint + " index=0 ";
  EXPECT_NE(summary.payload.find(point_key), std::string::npos);
  std::size_t point_count = 0;
  std::size_t at = 0;
  const std::string point_prefix = "point scene=func_tt check=setup "
                                   "endpoint=" +
                                   endpoint + " ";
  while ((at = summary.payload.find(point_prefix, at)) !=
         std::string::npos) {
    ++point_count;
    ++at;
  }
  EXPECT_GE(point_count, 2u);
  // The point lines carry the per-stage delays the strip
  // draws: the pin, instance, cell, edge, and the incr and
  // arrival pair.
  EXPECT_NE(summary.payload.find("point scene=func_tt check=setup "
                                 "endpoint=" +
                                 endpoint + " index=0 pin="),
            std::string::npos);
  EXPECT_NE(summary.payload.find(" incr="), std::string::npos);
}

// U5: with capture off (the default), the payload says so and
// carries no point lines: the strip's instruction state.
TEST(TimingSummary, OmitsPointsWhenCaptureOff) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(BuildClosureTimingSession(shell, dir));
  const CommandResult run = shell.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  const CommandResult summary = shell.Run("timing_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find("capture enabled=0"),
            std::string::npos);
  EXPECT_EQ(summary.payload.find("\npoint "), std::string::npos);
}

// The clock row rendering, on a session that has both timing
// results and a session-defined clock. The interactive
// create_clock is a disjoint system from the SDC file
// (docs/read-sdc-audit.md section 5): it needs an open design,
// which the synth flow never opens, so the design is opened and
// the clock defined on its port BEFORE the flow runs, because
// create_design resets the timing session. Defining the clock
// does not disturb the STA run, it only adds the row to the
// session constraint set, and the query then renders it at
// 1.25 ns with the default waveform {0 0.625} and no uncertainty.
TEST(TimingSummary, ShowsSessionClockRow) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  const CommandResult clock = shell.Run(
      "create_clock", {"-period", "1.25", "-name", "vclk", "clk"});
  ASSERT_TRUE(clock.ok) << clock.message;
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcClear));
  const CommandResult loop =
      shell.Run("synth_opt", {"-strategies", "classic"});
  ASSERT_TRUE(loop.ok) << loop.message;
  const CommandResult run = shell.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  const std::size_t bindings_before =
      shell.ctx.reports.bindings(shell.ctx.project).size();
  const CommandResult summary = shell.Run("timing_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_EQ(shell.ctx.reports.bindings(shell.ctx.project).size(),
            bindings_before);
  EXPECT_NE(summary.payload.find(
                "clock name=vclk generated=0 period=1.25 rise=0 "
                "fall=0.625 attrs= skew=none sources="),
            std::string::npos);
  // The timing rows are untouched by the session clock.
  EXPECT_NEAR(SynthPayloadNumber(summary, "worst_slack_ns"), 0.05,
              1e-4);
}

// Rewritten by the clock-network unit (design S7): the gate
// keys on the constraint set, not on whether read_sdc ran. A
// flow whose SDC defines no clocks keeps the original failure,
// byte-identical.
TEST(TimingSummary, RequiresTimingRunWithoutClocks) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  const std::string sdc = dir.Write(
      "noclocks.sdc", "# constraints without clocks\nset_units -time ns\n");
  const CommandResult read = shell.Run("read_sdc", {sdc});
  ASSERT_TRUE(read.ok) << read.message;
  EXPECT_NE(read.payload.find("clocks=0"), std::string::npos);
  const CommandResult summary = shell.Run("timing_summary");
  ASSERT_FALSE(summary.ok);
  EXPECT_EQ(summary.message,
            "no timing results: run eos::run_timing first");
}

// The companion: the original SDC (targetless vclk) wires its
// clock, so with no timing run the summary is the clocks-only
// payload (header plus clock rows, scenes=0), and -scene names
// its own failure.
TEST(TimingSummary, ClocksOnlySummaryWithoutTimingRun) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcClear));
  const CommandResult summary = shell.Run("timing_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find("scenes=0"), std::string::npos);
  EXPECT_NE(summary.payload.find(
                "clock name=vclk generated=0 period=1.25 rise=0 "
                "fall=0.625 attrs=u skew=none sources={}"),
            std::string::npos);
  const CommandResult scene =
      shell.Run("timing_summary", {"-scene", "func_tt"});
  ASSERT_FALSE(scene.ok);
  EXPECT_EQ(scene.message,
            "timing_summary: scene has no timing results: func_tt");
}

TEST(TimingSummary, RejectsBadOptions) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcClear));
  ASSERT_TRUE(
      shell.Run("synth_opt", {"-strategies", "classic"}).ok);
  ASSERT_TRUE(shell.Run("run_timing").ok);
  EXPECT_FALSE(shell.Run("timing_summary", {"-max_paths", "0"}).ok);
  EXPECT_FALSE(shell.Run("timing_summary", {"-max_paths", "x"}).ok);
  EXPECT_FALSE(shell.Run("timing_summary", {"-scene", "func_xx"}).ok);
  EXPECT_FALSE(shell.Run("timing_summary", {"top"}).ok);
  const CommandResult one =
      shell.Run("timing_summary", {"-scene", "func_tt"});
  ASSERT_TRUE(one.ok) << one.message;
  EXPECT_NE(one.payload.find("source=verilog scenes=1"),
            std::string::npos);
  EXPECT_EQ(one.payload.find("scene=func_xx"), std::string::npos);
}

TEST(CoreCommands, HelpListsAndDescribesCommands) {
  Shell shell;
  const CommandResult all = shell.Run("help", {});
  ASSERT_TRUE(all.ok) << all.message;
  EXPECT_NE(all.payload.find("report_timing"), std::string::npos);
  EXPECT_NE(all.payload.find("-columns"), std::string::npos);
  const CommandResult one = shell.Run("help", {"report_timing"});
  ASSERT_TRUE(one.ok) << one.message;
  EXPECT_NE(one.payload.find("report_timing [-delay_type"),
            std::string::npos);
  // The ::eos:: prefix is accepted and stripped.
  const CommandResult prefixed =
      shell.Run("help", {"eos::report_timing"});
  ASSERT_TRUE(prefixed.ok) << prefixed.message;
  EXPECT_EQ(prefixed.payload, one.payload);
  const CommandResult unknown = shell.Run("help", {"bogus"});
  EXPECT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kInvalidCommand);
  EXPECT_NE(unknown.message.find("unknown command: bogus"),
            std::string::npos);
  const CommandResult too_many = shell.Run("help", {"a", "b"});
  EXPECT_FALSE(too_many.ok);
  EXPECT_EQ(too_many.diag, Diag::kInvalidArgument);
  EXPECT_NE(too_many.message.find("usage: eos::help"),
            std::string::npos);
}

TEST(CoreCommands, HelpWildcardPatterns) {
  Shell shell;
  const auto lines = [](const std::string& payload) {
    return static_cast<std::size_t>(
               std::count(payload.begin(), payload.end(), '\n')) +
           1;
  };
  // "*tim*" matches every command whose name contains "tim", in
  // registry order, one "name usage" line each.
  const CommandResult tim = shell.Run("help", {"*tim*"});
  ASSERT_TRUE(tim.ok) << tim.message;
  EXPECT_EQ(lines(tim.payload), 9u);
  for (const char* name :
       {"check_timing", "close_timing", "report_timing", "run_timing",
        "set_max_time_borrow", "repair_timing",
        "report_global_timing", "timing_summary", "get_timing_paths"}) {
    EXPECT_NE(tim.payload.find(name), std::string::npos) << name;
  }
  EXPECT_EQ(tim.payload.find("create_clock"), std::string::npos);
  // A trailing star only: names ending in "_timing" lose
  // set_max_time_borrow, which ends in "borrow".
  const CommandResult suffix = shell.Run("help", {"*_timing"});
  ASSERT_TRUE(suffix.ok) << suffix.message;
  EXPECT_EQ(lines(suffix.payload), 6u);
  EXPECT_EQ(suffix.payload.find("set_max_time_borrow"),
            std::string::npos);
  EXPECT_NE(suffix.payload.find("repair_timing"), std::string::npos);
  EXPECT_NE(suffix.payload.find("check_timing"), std::string::npos);
  EXPECT_NE(suffix.payload.find("report_global_timing"),
            std::string::npos);
  // "?" matches exactly one character.
  const CommandResult one_char = shell.Run("help", {"?eport_timing"});
  ASSERT_TRUE(one_char.ok) << one_char.message;
  EXPECT_EQ(lines(one_char.payload), 1u);
  EXPECT_NE(one_char.payload.find("report_timing [-delay_type"),
            std::string::npos);
  // "*" alone lists everything, same as no argument.
  const CommandResult all = shell.Run("help", {});
  const CommandResult star = shell.Run("help", {"*"});
  ASSERT_TRUE(star.ok) << star.message;
  EXPECT_EQ(star.payload, all.payload);
  // The "eos::" prefix is stripped before matching.
  const CommandResult prefixed = shell.Run("help", {"eos::*tim*"});
  ASSERT_TRUE(prefixed.ok) << prefixed.message;
  EXPECT_EQ(prefixed.payload, tim.payload);
  // No match fails with the no-match message.
  const CommandResult none = shell.Run("help", {"bogus*"});
  EXPECT_FALSE(none.ok);
  EXPECT_EQ(none.diag, Diag::kInvalidCommand);
  EXPECT_NE(none.message.find("no commands match: bogus*"),
            std::string::npos);
  // A pattern without a leading star is a prefix glob: "tim*"
  // matches only timing_summary, the one command starting with
  // "tim".
  const CommandResult leading = shell.Run("help", {"tim*"});
  ASSERT_TRUE(leading.ok) << leading.message;
  EXPECT_EQ(lines(leading.payload), 1u);
  EXPECT_NE(leading.payload.find("timing_summary"),
            std::string::npos);
  // "floorplan*" matches the floorplan command and its query,
  // floorplan_summary, and nothing else.
  const CommandResult floorplan = shell.Run("help", {"floorplan*"});
  ASSERT_TRUE(floorplan.ok) << floorplan.message;
  EXPECT_EQ(lines(floorplan.payload), 2u);
  EXPECT_NE(floorplan.payload.find("floorplan [-die_area"),
            std::string::npos);
  EXPECT_NE(floorplan.payload.find("floorplan_summary"),
            std::string::npos);
}

TEST(CoreCommands, ReportTimingHelpFlags) {
  Shell shell;
  for (const char* flag : {"-help", "--help", "-h"}) {
    const CommandResult help = shell.Run("report_timing", {flag});
    ASSERT_TRUE(help.ok) << help.message;
    EXPECT_NE(help.payload.find("-columns"), std::string::npos);
    EXPECT_NE(help.payload.find("-path_type"), std::string::npos);
  }
  // A help flag wins over other arguments without running anything.
  const CommandResult mixed =
      shell.Run("report_timing", {"-delay_type", "sideways", "-help"});
  ASSERT_TRUE(mixed.ok) << mixed.message;
}

TEST(CoreCommands, CloseTimingClosesTheImportedDesign) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kClosureLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kClosureDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());

  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kClosureLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kClosureSdc)}).ok);
  const CommandResult closed = shell.Run("close_timing", {"5"});
  ASSERT_TRUE(closed.ok) << closed.message;
  EXPECT_EQ(closed.diag, Diag::kVerifiedPass);
  EXPECT_NE(closed.payload.find("closed=1"), std::string::npos);
  EXPECT_NE(closed.payload.find("iterations=1"), std::string::npos);
  EXPECT_NE(closed.payload.find("report=timing_closure"),
            std::string::npos);
  const auto payload_number = [&closed](const std::string& key) {
    const std::size_t at = closed.payload.find(key + "=");
    EXPECT_NE(at, std::string::npos) << "missing " << key;
    if (at == std::string::npos) return 0.0;
    return std::stod(closed.payload.substr(at + key.size() + 1));
  };
  EXPECT_NEAR(payload_number("initial_worst_slack_ns"), -0.1, 1e-6);
  EXPECT_NEAR(payload_number("worst_slack_ns"), 0.5, 1e-6);
  // The accepted iteration is a ledger transaction and the loop's
  // report binding is registered at the final revision.
  EXPECT_EQ(shell.ctx.project.ledger.current_revision(), 1u);
  EXPECT_NE(shell.ctx.reports.FindByName(shell.ctx.project,
                                         "timing_closure"),
            nullptr);
  ASSERT_TRUE(shell.ctx.timing.odb.has_value());
  db::OdbInstanceInfo info;
  ASSERT_TRUE(shell.ctx.timing.odb->FindInstance("u1", &info));
  EXPECT_EQ(info.master, "BUF_X2");
}

TEST(CoreCommands, CloseTimingDiagnostics) {
  Shell shell;
  // A malformed bound is a configuration failure, before any
  // design question.
  const CommandResult bad_bound = shell.Run("close_timing", {"zero"});
  ASSERT_FALSE(bad_bound.ok);
  EXPECT_EQ(bad_bound.diag, Diag::kInvalidArgument);
  const CommandResult zero_bound = shell.Run("close_timing", {"0"});
  ASSERT_FALSE(zero_bound.ok);
  EXPECT_EQ(zero_bound.diag, Diag::kInvalidArgument);
  // A well-formed bound but no ODB design: closure edits the
  // physical database, so this is the unclosed-design diagnostic.
  const CommandResult no_design = shell.Run("close_timing", {"3"});
  ASSERT_FALSE(no_design.ok);
  EXPECT_EQ(no_design.diag, Diag::kUnclosedDesign);
}

// F9 A1: eco_summary fails fast before any closure run, and
// after the closure fixture's run closes the design it
// reports the recorded run: the verdict, the iteration bound,
// the scene line's initial and final worst slacks (the
// closure test's measured -0.1 and +0.5), and one step line
// naming the accepted sizing edit.
// Defined with the F6 route acceptance helpers below; the
// end-to-end ECO test here builds on it.
static void BuildRoutedClockedDemoSession(Shell& shell,
                                          TimingTempDir& dir);

TEST(CoreCommands, EcoSummaryReportsRecordedRun) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kClosureLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kClosureDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());

  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kClosureLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kClosureSdc)}).ok);
  const CommandResult before = shell.Run("eco_summary");
  ASSERT_FALSE(before.ok);
  EXPECT_EQ(before.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(before.message.find("no timing closure: eos::close_timing first"),
            std::string::npos);
  EXPECT_FALSE(shell.ctx.eco.ran);

  const CommandResult closed = shell.Run("close_timing", {"5"});
  ASSERT_TRUE(closed.ok) << closed.message;
  ASSERT_TRUE(shell.ctx.eco.ran);
  EXPECT_TRUE(shell.ctx.eco.closed);
  EXPECT_EQ(shell.ctx.eco.max_iterations, 5u);
  ASSERT_EQ(shell.ctx.eco.steps.size(), 1u);
  EXPECT_EQ(shell.ctx.eco.steps[0], "size u1 BUF_X1 -> BUF_X2");

  const CommandResult summary = shell.Run("eco_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find("eco closed=1 iterations=1 "),
            std::string::npos);
  EXPECT_NE(summary.payload.find("max_iterations=5"), std::string::npos);
  EXPECT_NE(summary.payload.find("scene name=func_tt "), std::string::npos);
  // The leading space anchors the key: the scene line's
  // initial_worst_slack_ns contains worst_slack_ns as a
  // substring, so an unanchored find would read the initial
  // value for the final key.
  const auto payload_number = [&summary](const std::string& key) {
    const std::size_t at = summary.payload.find(" " + key + "=");
    EXPECT_NE(at, std::string::npos) << "missing " << key;
    if (at == std::string::npos) return 0.0;
    return std::stod(summary.payload.substr(at + key.size() + 2));
  };
  EXPECT_NEAR(payload_number("initial_worst_slack_ns"), -0.1, 1e-6);
  EXPECT_NEAR(payload_number("worst_slack_ns"), 0.5, 1e-6);
  EXPECT_NE(summary.payload.find("\nstep size u1 BUF_X1 -> BUF_X2"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("\nstop_reason "), std::string::npos);
  EXPECT_NE(summary.payload.find("\nnote "), std::string::npos);
}

// F9 A3: a failed close_timing writes no record. The
// extracted-scenario session gets the closure's
// extracted-parasitics refusal verbatim and eco_summary
// still fails fast afterward; the diagnostics legs (bad
// bound, no design) likewise leave the record empty.
TEST(CoreCommands, EcoFailedRunsLeaveNoRecord) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kClosureLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kClosureDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());

  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(
      shell
          .Run("create_scenario", {"func_tt_ext", "func", "tt", "extracted"})
          .ok);
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kClosureLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kClosureSdc)}).ok);
  const CommandResult refused = shell.Run("close_timing", {"5"});
  ASSERT_FALSE(refused.ok);
  EXPECT_NE(refused.message.find("is at extracted parasitics; after an "
                                 "edit its SPEF no longer describes the "
                                 "design, so closure acceptance runs at "
                                 "estimate fidelity only"),
            std::string::npos);
  EXPECT_FALSE(shell.ctx.eco.ran);
  const CommandResult summary = shell.Run("eco_summary");
  ASSERT_FALSE(summary.ok);
  EXPECT_EQ(summary.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(summary.message.find("no timing closure: eos::close_timing first"),
            std::string::npos);

  Shell fresh;
  ASSERT_FALSE(fresh.Run("close_timing", {"zero"}).ok);
  EXPECT_FALSE(fresh.ctx.eco.ran);
  ASSERT_FALSE(fresh.Run("close_timing", {"3"}).ok);
  EXPECT_FALSE(fresh.ctx.eco.ran);
  ASSERT_FALSE(fresh.Run("eco_summary").ok);
}

// F9 A4: a second close_timing on the closed fixture design
// replaces the record (the already-closed run, no accepted
// steps); a restore clears it, and close_design leaves the
// context record at its default.
TEST(CoreCommands, EcoRerunReplacesAndRestoreClears) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kClosureLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kClosureDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());

  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kClosureLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kClosureSdc)}).ok);
  ASSERT_TRUE(shell.Run("close_timing", {"5"}).ok);
  ASSERT_EQ(shell.ctx.eco.steps.size(), 1u);

  const CommandResult rerun = shell.Run("close_timing", {"5"});
  ASSERT_TRUE(rerun.ok) << rerun.message;
  ASSERT_TRUE(shell.ctx.eco.ran);
  EXPECT_TRUE(shell.ctx.eco.closed);
  EXPECT_TRUE(shell.ctx.eco.steps.empty());
  EXPECT_NE(shell.ctx.eco.stop_reason.find("already met"),
            std::string::npos);
  const CommandResult summary = shell.Run("eco_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find("eco closed=1 iterations=0 "),
            std::string::npos);

  // The checkpoint file: a small project saved by a helper
  // shell (the construction of the restore tests).
  const std::string checkpoint_path = dir.Path("eco.eosproj");
  {
    Shell helper;
    ASSERT_TRUE(helper.Run("create_design", {"top"}).ok);
    ASSERT_TRUE(helper.Run("create_port", {"clk", "in"}).ok);
    ASSERT_TRUE(helper.Run("bind_clock", {"c1", "clk"}).ok);
    ASSERT_TRUE(
        helper
            .Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
            .ok);
    ASSERT_TRUE(helper.Run("checkpoint", {checkpoint_path}).ok);
  }
  const CommandResult restored = shell.Run("restore", {checkpoint_path});
  ASSERT_TRUE(restored.ok) << restored.message;
  EXPECT_FALSE(shell.ctx.eco.ran);
  const CommandResult after_restore = shell.Run("eco_summary");
  ASSERT_FALSE(after_restore.ok);
  EXPECT_NE(after_restore.message.find(
                "no timing closure: eos::close_timing first"),
            std::string::npos);

  // close_design resets the project (ResetProject), the ECO
  // record with it: judged on a design-holding shell whose
  // record is set, the same direct-field construction the
  // step-contract tests use.
  Shell closing;
  ASSERT_TRUE(closing.Run("create_design", {"top"}).ok);
  closing.ctx.eco.ran = true;
  closing.ctx.eco.closed = true;
  ASSERT_TRUE(closing.Run("close_design").ok);
  EXPECT_FALSE(closing.ctx.eco.ran);
  EXPECT_FALSE(closing.ctx.eco.closed);
}

// F9 A2: on the routed clocked demo, close_timing runs
// through the session's recorded SDC pin map (the D4
// plumbing) and closes with no edits: the demo's timing is
// already closed at the post-route numbers the F6 and F7
// units recorded. Without the plumbing this test fails at
// the closure's first analysis, on the SDC read.
TEST(CoreCommands, EcoRunsClockedDemoEndToEnd) {
  TimingTempDir dir;
  Shell shell;
  BuildRoutedClockedDemoSession(shell, dir);
  const CommandResult closed = shell.Run("close_timing", {"5"});
  ASSERT_TRUE(closed.ok) << closed.message;
  EXPECT_NE(closed.payload.find("closed=1"), std::string::npos);
  EXPECT_NE(closed.payload.find("iterations=0"), std::string::npos);
  ASSERT_TRUE(shell.ctx.eco.ran);
  EXPECT_TRUE(shell.ctx.eco.closed);
  EXPECT_EQ(shell.ctx.eco.candidates_tried, 0u);

  const CommandResult summary = shell.Run("eco_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find("eco closed=1 iterations=0 "),
            std::string::npos);
  EXPECT_NE(summary.payload.find("candidates_tried=0"), std::string::npos);
  EXPECT_NE(summary.payload.find("scene name=func_tt "), std::string::npos);
  // The leading space anchors the key: the scene line's
  // initial_worst_slack_ns contains worst_slack_ns as a
  // substring, so an unanchored find would read the initial
  // value for the final key.
  const auto payload_number = [&summary](const std::string& key) {
    const std::size_t at = summary.payload.find(" " + key + "=");
    EXPECT_NE(at, std::string::npos) << "missing " << key;
    if (at == std::string::npos) return 0.0;
    return std::stod(summary.payload.substr(at + key.size() + 2));
  };
  EXPECT_NEAR(payload_number("worst_slack_ns"), 3.292352835, 1e-9);
  EXPECT_NEAR(payload_number("worst_hold_slack_ns"), 0.1642400105, 1e-9);
  EXPECT_NEAR(payload_number("initial_worst_slack_ns"), 3.292352835, 1e-9);
  EXPECT_NEAR(payload_number("initial_worst_hold_slack_ns"), 0.1642400105,
              1e-9);
}

// P1: eos::floorplan runs on the imported design, reports rows,
// tracks and placed IO, and fails fast on bad options and on
// missing session state. The DEF pins carry PORT rectangles:
// odb creates a placed BPin only from port geometry, so the
// shared kTimingDef pins (placement without a PORT) would report
// io_placed=0. This local DEF is kTimingDef with ports added;
// nothing else in the shared fixture is changed.
const char kFloorplanDef[] = R"DEF(VERSION 5.8 ;
DIVIDERCHAR "/" ;
BUSBITCHARS "[]" ;
DESIGN top ;
UNITS DISTANCE MICRONS 1000 ;
DIEAREA ( 0 0 ) ( 10000 10000 ) ;
COMPONENTS 2 ;
- u1 BUFX2 + PLACED ( 1000 1000 ) N ;
- u2 BUFX2 + PLACED ( 2000 1000 ) N ;
END COMPONENTS
PINS 2 ;
- in1 + NET n_in + DIRECTION INPUT + USE SIGNAL
  + PORT
  + LAYER metal1 ( -50 -50 ) ( 50 50 )
  + PLACED ( 0 5000 ) N ;
- out1 + NET n_out + DIRECTION OUTPUT + USE SIGNAL
  + PORT
  + LAYER metal1 ( -50 -50 ) ( 50 50 )
  + PLACED ( 10000 5000 ) N ;
END PINS
NETS 3 ;
- n_in ( PIN in1 ) ( u1 A ) ;
- n_mid ( u1 Y ) ( u2 A ) ;
- n_out ( u2 Y ) ( PIN out1 ) ;
END NETS
END DESIGN
)DEF";

// U6b: the floorplan fixture with one dangling net: u3's Y
// pin connects to nothing, so the route run leaves
// n_dangling unwired and route_summary reports its pin
// center.
const char kFloorplanDanglingDef[] = R"DEF(VERSION 5.8 ;
DIVIDERCHAR "/" ;
BUSBITCHARS "[]" ;
DESIGN top ;
UNITS DISTANCE MICRONS 1000 ;
DIEAREA ( 0 0 ) ( 10000 10000 ) ;
COMPONENTS 3 ;
- u1 BUFX2 + PLACED ( 1000 1000 ) N ;
- u2 BUFX2 + PLACED ( 2000 1000 ) N ;
- u3 BUFX2 + PLACED ( 3000 1000 ) N ;
END COMPONENTS
PINS 2 ;
- in1 + NET n_in + DIRECTION INPUT + USE SIGNAL
  + PORT
  + LAYER metal1 ( -50 -50 ) ( 50 50 )
  + PLACED ( 0 5000 ) N ;
- out1 + NET n_out + DIRECTION OUTPUT + USE SIGNAL
  + PORT
  + LAYER metal1 ( -50 -50 ) ( 50 50 )
  + PLACED ( 10000 5000 ) N ;
END PINS
NETS 4 ;
- n_in ( PIN in1 ) ( u1 A ) ;
- n_mid ( u1 Y ) ( u2 A ) ;
- n_out ( u2 Y ) ( PIN out1 ) ;
- n_dangling ( u3 Y ) ;
END NETS
END DESIGN
)DEF";

TEST(CoreCommands, FloorplanRunsOnImportedDesign) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());

  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  const CommandResult result = shell.Run(
      "floorplan",
      {"-die_area", "0", "0", "10000", "10000", "-core_area", "0", "0",
       "10000", "10000", "-site", "core"});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("die_area=0,0,10000,10000"),
            std::string::npos);
  EXPECT_NE(result.payload.find("core_area=0,0,10000,10000"),
            std::string::npos);
  EXPECT_NE(result.payload.find("io_placed=2"), std::string::npos);
  EXPECT_NE(result.payload.find("io_total=2"), std::string::npos);
  // Rows exist and the default run (no areas, no site) works too.
  EXPECT_NE(result.payload.find("rows="), std::string::npos);
  const CommandResult again = shell.Run("floorplan", {});
  ASSERT_TRUE(again.ok) << again.message;
}

TEST(CoreCommands, FloorplanFailsFastWithoutTechnology) {
  Shell shell;
  const CommandResult result = shell.Run("floorplan", {});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no technology data"), std::string::npos);
}

TEST(CoreCommands, FloorplanFailsFastWithoutMappedDesign) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  Shell shell;
  shell.ctx.timing.odb = std::move(database);
  const CommandResult result = shell.Run("floorplan", {});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kUnclosedDesign);
  EXPECT_NE(result.message.find("no mapped design"), std::string::npos);
}

// F3: the floorplan_summary query over the imported-design
// floorplan: the header carries the die and core rectangles
// and the counts, one "row" line per row, one "pin" line per
// IO pin, and the counts match the lines. The track-grid count
// matches the floorplan payload's own count, so the query and
// the engine agree on the source.
TEST(CoreCommands, FloorplanSummaryReadsImportedFloorplan) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());

  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  const CommandResult floorplan = shell.Run(
      "floorplan",
      {"-die_area", "0", "0", "10000", "10000", "-core_area", "0", "0",
       "10000", "10000", "-site", "core"});
  ASSERT_TRUE(floorplan.ok) << floorplan.message;
  const CommandResult summary = shell.Run("floorplan_summary", {});
  ASSERT_TRUE(summary.ok) << summary.message;
  // The die is the requested die. The core is the extent the rows
  // cover, not the requested core: 21 sites of 460 DBU wide and
  // 3 rows of 2720 DBU tall, so 9660 by 8160. The floorplan
  // payload's core_area is the requested core instead.
  EXPECT_NE(summary.payload.find(
                "floorplan die=0,0,10000,10000 core=0,0,9660,8160"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("io_placed=2"), std::string::npos);
  EXPECT_NE(summary.payload.find("io_total=2"), std::string::npos);
  // Rows: the site is 2.72 microns tall in a 10000 DBU core,
  // so three rows fit.
  EXPECT_NE(summary.payload.find("rows=3"), std::string::npos);
  const auto count_lines = [](const std::string& payload,
                              const std::string& prefix) {
    std::size_t count = 0;
    std::size_t at = 0;
    while ((at = payload.find(prefix, at)) != std::string::npos) {
      ++count;
      at += prefix.size();
    }
    return count;
  };
  EXPECT_EQ(count_lines(summary.payload, "\nrow rect="), 3u);
  EXPECT_EQ(count_lines(summary.payload, "\npin name="), 2u);
  // The two pins are the DEF's IO, each with its placed pin
  // rectangle (the 100 by 100 PORT rect around its PLACED
  // point, which straddles the die edge).
  EXPECT_NE(summary.payload.find(
                "pin name=in1 dir=in placed=1 rect=-50,4950,50,5050"),
            std::string::npos);
  EXPECT_NE(summary.payload.find(
                "pin name=out1 dir=out placed=1 rect=9950,4950,10050,5050"),
            std::string::npos);
  const auto track_grids = [](const std::string& payload) {
    const std::size_t at = payload.find("track_grids=");
    if (at == std::string::npos) return std::string();
    const std::size_t start = at + std::string("track_grids=").size();
    const std::size_t end = payload.find(' ', start);
    return payload.substr(start, end - start);
  };
  ASSERT_FALSE(track_grids(floorplan.payload).empty());
  EXPECT_NE(summary.payload.find("track_grids=" +
                                 track_grids(floorplan.payload)),
            std::string::npos);
}

// F3: floorplan_summary fails fast before any floorplan runs,
// with the same preconditions as floorplan itself.
TEST(CoreCommands, FloorplanSummaryFailsFastWithoutFloorplan) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());

  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  const CommandResult result = shell.Run("floorplan_summary", {});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidState);
  EXPECT_NE(result.message.find("no floorplan"), std::string::npos);
}

TEST(CoreCommands, FloorplanSummaryFailsFastWithoutTechnology) {
  Shell shell;
  const CommandResult result = shell.Run("floorplan_summary", {});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no technology data"), std::string::npos);
}

TEST(CoreCommands, FloorplanSummaryFailsFastWithoutMappedDesign) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  Shell shell;
  shell.ctx.timing.odb = std::move(database);
  const CommandResult result = shell.Run("floorplan_summary", {});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kUnclosedDesign);
  EXPECT_NE(result.message.find("no mapped design"), std::string::npos);
}

TEST(CoreCommands, FloorplanSummaryRejectsBadOptions) {
  Shell shell;
  const CommandResult result =
      shell.Run("floorplan_summary", {"-bogus"});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidArgument);
  EXPECT_NE(result.message.find("floorplan_summary"), std::string::npos);
}

// F13: the signoff_summary query fixtures. Minimal PV and LVS
// evidence documents in the docs/gcd-pv-results.md and
// docs/gcd-lvs-magic.md shapes: same headings, result
// sentences, discrepancy paragraphs, and summary tables, with
// two DRC families instead of fourteen.
const char kSignoffPv[] =
    "# PV results (test fixture)\n"
    "\n"
    "## 2. DRC\n"
    "\n"
    "Result: the report database holds 3 rule categories and 0 "
    "violations.\n"
    "Coverage by rule family (categories per family): metal layers "
    "m1 2, m2 1; every remaining family is a single category.\n"
    "\n"
    "## 3. LVS\n"
    "\n"
    "### 3.4 Results\n"
    "\n"
    "68 cell classes compared. Every stdcell class gcd uses is "
    "topologically equivalent to its CDL definition except "
    "`sky130_fd_sc_hd__a21oi_2` (Section 3.5).\n"
    "\n"
    "### 3.5 The named discrepancies\n"
    "\n"
    "D1. Substrate net model (extraction artifact, named, not a "
    "layout error): the runset forces the substrate to a global "
    "net.\n"
    "\n"
    "D2. `sky130_fd_sc_hd__a21oi_2` (a real extraction-level "
    "difference, cause not fully resolved): inside the extracted "
    "cell the VGND net appears as two nets.\n"
    "\n"
    "### 3.6 LVS verdict\n"
    "\n"
    "LVS does not pass clean on gcd at this pin.\n"
    "\n"
    "## 4. Antenna\n"
    "\n"
    "Result: 0 net violations, 0 pin violations.\n"
    "\n"
    "## 5. Summary and tier position\n"
    "\n"
    "| Check | Verdict | Evidence |\n"
    "|---|---|---|\n"
    "| DRC (KLayout deck, 3 categories) | PASS, 0 violations | "
    "Section 2 |\n"
    "| Antenna (final geometry) | PASS, 0 net and 0 pin violations | "
    "Section 4 |\n"
    "| LVS (KLayout extraction + Netgen) | NOT CLEAN | Sections 3.4 "
    "to 3.6 |\n";

const char kSignoffLvs[] =
    "# LVS by the Magic extraction path (test fixture)\n"
    "\n"
    "## 4. Results\n"
    "\n"
    "Netgen compared 68 standard cell classes and the gcd top "
    "level. 67 of the 68 classes are topologically equivalent "
    "to their CDL definitions, with cell pin lists equivalent "
    "in every class. The single exception is "
    "`sky130_fd_sc_hd__a21oi_2` (Section 5).\n"
    "\n"
    "Top level: the flat totals agree exactly: 3,676 fingers "
    "extracted against 3,676 in the reference.\n"
    "\n"
    "## 5. D2 resolved at the cell level, and the successor residual\n"
    "\n"
    "### 5.2 Decision on D2\n"
    "\n"
    "D2 as recorded in unit 3.1 does not exist in this cell's "
    "geometry under the Magic extraction model. By the judging "
    "rule of Section 2, D2 is decided a modeling artifact of the "
    "KLayout extraction path.\n"
    "\n"
    "## 6. D1, and the LVS verdict for this path\n"
    "\n"
    "D1 is closed under this extraction model.\n"
    "\n"
    "LVS verdict for the Magic extraction path, as measured: "
    "NOT CLEAN, with one named residual. 67 of 68 standard "
    "cell classes are equivalent, and there are no property "
    "errors. The single residual is the a21oi_2 series midpoint "
    "representation of Section 5.3 (4 transistors in 2 instances, "
    "cause proven by controlled diagnostic).\n"
    "\n"
    "## 7. Summary\n"
    "\n"
    "| Item | Unit 3.1 (KLayout path) | Unit F3 (Magic path) |\n"
    "|---|---|---|\n"
    "| Cell classes equivalent | 67 of 68 (a21oi_2 excepted) | 67 of "
    "68 (a21oi_2 excepted) |\n"
    "| Flat devices (extracted vs reference) | 2,941 vs 2,937 | 3,676 "
    "vs 3,676 fingers |\n"
    "| D1 substrate split | Present (extraction artifact) | Closed "
    "(no split) |\n"
    "| D2 | VGND split in a21oi_2, cause unresolved | VGND split "
    "absent; decided KLayout modeling artifact |\n"
    "| Remaining residual | D1 and D2 | a21oi_2 series midpoint "
    "representation, cause proven |\n"
    "| Verdict | NOT CLEAN | NOT CLEAN, one named residual |\n";

// F13: signoff_summary parses the two reports into the
// machine-readable payload: the header verdicts and counts,
// one DRC row per family, one LVS row per path, one row per
// named discrepancy, and the successor residual. The first run
// baselines, so it is not stale.
TEST(CoreCommands, SignoffSummaryParsesReports) {
  TimingTempDir dir;
  const std::string pv = dir.Write("pv.md", kSignoffPv);
  const std::string lvs = dir.Write("lvs.md", kSignoffLvs);
  Shell shell;
  const CommandResult result =
      shell.Run("signoff_summary", {"-pv", pv, "-lvs", lvs});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("signoff drc=pass lvs=fail "
                                "antenna=pass stale=0"),
            std::string::npos);
  EXPECT_NE(result.payload.find("drc_categories=3 drc_violations=0"),
            std::string::npos);
  EXPECT_NE(result.payload.find("antenna_net_violations=0 "
                                "antenna_pin_violations=0"),
            std::string::npos);
  EXPECT_NE(result.payload.find("pv_report=" + pv), std::string::npos);
  EXPECT_NE(result.payload.find("lvs_report=" + lvs),
            std::string::npos);
  EXPECT_NE(result.payload.find("fingerprint="), std::string::npos);
  EXPECT_NE(result.payload.find("drc family=m1 categories=2 "
                                "violations=0"),
            std::string::npos);
  EXPECT_NE(result.payload.find("drc family=m2 categories=1 "
                                "violations=0"),
            std::string::npos);
  EXPECT_NE(result.payload.find("lvs path=klayout classes_compared=68 "
                                "classes_equivalent=67 verdict=fail"),
            std::string::npos);
  EXPECT_NE(result.payload.find("lvs path=magic classes_compared=68 "
                                "classes_equivalent=67 "
                                "fingers_extracted=3676 "
                                "fingers_reference=3676 verdict=fail"),
            std::string::npos);
  EXPECT_NE(result.payload.find("lvs issue=D1 cell=none "
                                "kind=extraction_artifact path=klayout"),
            std::string::npos);
  EXPECT_NE(result.payload.find("lvs issue=D2 "
                                "cell=sky130_fd_sc_hd__a21oi_2 "
                                "kind=unresolved path=klayout"),
            std::string::npos);
  EXPECT_NE(result.payload.find("lvs issue=D1 cell=none kind=closed "
                                "path=magic"),
            std::string::npos);
  EXPECT_NE(result.payload.find("lvs issue=D2 "
                                "cell=sky130_fd_sc_hd__a21oi_2 "
                                "kind=resolved_artifact path=magic"),
            std::string::npos);
  EXPECT_NE(result.payload.find("lvs_residual "
                                "cell=sky130_fd_sc_hd__a21oi_2 "
                                "transistors=4 instances=2 cause=proven "
                                "path=magic"),
            std::string::npos);
}

// F13: a missing report fails fast with the path named, never
// with a silent empty panel.
TEST(CoreCommands, SignoffSummaryFailsFastOnMissingReport) {
  TimingTempDir dir;
  const std::string lvs = dir.Write("lvs.md", kSignoffLvs);
  const std::string missing = dir.Path("no-such-pv.md");
  Shell shell;
  const CommandResult result = shell.Run(
      "signoff_summary", {"-pv", missing, "-lvs", lvs});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kIoError);
  EXPECT_NE(result.message.find(missing), std::string::npos);
}

// F13: the default report paths are the gcd evidence documents
// relative to the working directory. Under ctest the working
// directory is the build tree, where they do not exist, so the
// failure names the default PV path. From the repository root
// they resolve, and the run parses the recorded gcd verdicts.
TEST(CoreCommands, SignoffSummaryDefaultPathsAreGcdEvidence) {
  Shell shell;
  const bool docs_present = std::ifstream("docs/gcd-pv-results.md") &&
                            std::ifstream("docs/gcd-lvs-magic.md");
  const CommandResult result = shell.Run("signoff_summary", {});
  if (!docs_present) {
    ASSERT_FALSE(result.ok);
    EXPECT_EQ(result.diag, Diag::kIoError);
    EXPECT_NE(result.message.find("docs/gcd-pv-results.md"),
              std::string::npos);
    return;
  }
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("drc_categories=145"),
            std::string::npos);
}

// F13: an unparseable report fails fast with the path named.
TEST(CoreCommands, SignoffSummaryFailsFastOnUnparseableReport) {
  TimingTempDir dir;
  const std::string pv = dir.Write("pv.md", "# not a PV report\n");
  const std::string lvs = dir.Write("lvs.md", kSignoffLvs);
  Shell shell;
  const CommandResult result =
      shell.Run("signoff_summary", {"-pv", pv, "-lvs", lvs});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find(pv), std::string::npos);
}

TEST(CoreCommands, SignoffSummaryRejectsBadOptions) {
  TimingTempDir dir;
  const std::string pv = dir.Write("pv.md", kSignoffPv);
  const std::string lvs = dir.Write("lvs.md", kSignoffLvs);
  Shell shell;
  const CommandResult bogus =
      shell.Run("signoff_summary", {"-bogus"});
  ASSERT_FALSE(bogus.ok);
  EXPECT_EQ(bogus.diag, Diag::kInvalidArgument);
  EXPECT_NE(bogus.message.find("signoff_summary"), std::string::npos);
  const CommandResult positional = shell.Run(
      "signoff_summary", {"-pv", pv, "-lvs", lvs, "extra"});
  ASSERT_FALSE(positional.ok);
  EXPECT_EQ(positional.diag, Diag::kInvalidArgument);
  const CommandResult twice = shell.Run(
      "signoff_summary",
      {"-pv", pv, "-pv", pv, "-lvs", lvs});
  ASSERT_FALSE(twice.ok);
  EXPECT_EQ(twice.diag, Diag::kInvalidArgument);
  const CommandResult spaced = shell.Run(
      "signoff_summary",
      {"-pv", "/tmp/has a space.md", "-lvs", lvs});
  ASSERT_FALSE(spaced.ok);
  EXPECT_EQ(spaced.diag, Diag::kInvalidArgument);
  EXPECT_NE(spaced.message.find("space"), std::string::npos);
}

// F13: the stale flag. The first run baselines with no design,
// so it is not stale. Loading a design adopts the baseline
// instead of flagging it stale. Changing the design after that
// is stale until the reports are re-run: rewriting a report
// (any byte change, even a trailing newline) re-baselines.
TEST(CoreCommands, SignoffSummaryStaleAfterDesignChange) {
  TimingTempDir dir;
  const std::string pv = dir.Write("pv.md", kSignoffPv);
  const std::string lvs = dir.Write("lvs.md", kSignoffLvs);
  Shell shell;
  const auto run = [&shell, &pv, &lvs]() {
    return shell.Run("signoff_summary", {"-pv", pv, "-lvs", lvs});
  };
  const CommandResult first = run();
  ASSERT_TRUE(first.ok) << first.message;
  EXPECT_NE(first.payload.find("stale=0"), std::string::npos);
  shell.ctx.synth.verilog_path = dir.Path("one.v");
  shell.ctx.synth.top_cell = "one";
  const CommandResult adopted = run();
  ASSERT_TRUE(adopted.ok) << adopted.message;
  EXPECT_NE(adopted.payload.find("stale=0"), std::string::npos);
  EXPECT_NE(adopted.payload.find("fingerprint="), std::string::npos);
  EXPECT_EQ(adopted.payload.find(first.payload.substr(
                first.payload.find("fingerprint="), 27)),
            std::string::npos);
  shell.ctx.synth.verilog_path = dir.Path("two.v");
  shell.ctx.synth.top_cell = "two";
  const CommandResult stale = run();
  ASSERT_TRUE(stale.ok) << stale.message;
  EXPECT_NE(stale.payload.find("stale=1"), std::string::npos);
  EXPECT_FALSE(dir.Write("pv.md", std::string(kSignoffPv) + "\n").empty());
  const CommandResult rerun = run();
  ASSERT_TRUE(rerun.ok) << rerun.message;
  EXPECT_NE(rerun.payload.find("stale=0"), std::string::npos);
}

// F13: close_design clears the signoff baseline, so the next
// run baselines fresh instead of reporting the old design stale.
TEST(CoreCommands, SignoffSummaryClearsOnCloseDesign) {
  TimingTempDir dir;
  const std::string pv = dir.Write("pv.md", kSignoffPv);
  const std::string lvs = dir.Write("lvs.md", kSignoffLvs);
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  const auto run = [&shell, &pv, &lvs]() {
    return shell.Run("signoff_summary", {"-pv", pv, "-lvs", lvs});
  };
  shell.ctx.synth.verilog_path = dir.Path("one.v");
  shell.ctx.synth.top_cell = "one";
  ASSERT_TRUE(run().ok);
  shell.ctx.synth.verilog_path = dir.Path("two.v");
  shell.ctx.synth.top_cell = "two";
  const CommandResult stale = run();
  ASSERT_TRUE(stale.ok) << stale.message;
  EXPECT_NE(stale.payload.find("stale=1"), std::string::npos);
  ASSERT_TRUE(shell.Run("close_design", {}).ok);
  const CommandResult fresh = run();
  ASSERT_TRUE(fresh.ok) << fresh.message;
  EXPECT_NE(fresh.payload.find("stale=0"), std::string::npos);
}

// F13 DRC engine: the shapes the registry DRC tests build on
// the timing fixture. The timing LEF carries no DRC rules
// except the width default (MINWIDTH falls back to the layer
// WIDTH, 65 DBU), so only the metal1.width check is formed.
enum class DrcShape { kNone, kWire, kNarrowPatch };

void ImportDrcDatabase(Shell& shell, TimingTempDir& dir,
                       DrcShape shape) {
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef))
                  .ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kTimingDef))
                  .ok());
  odb::dbBlock* block =
      database.RawDatabase()->getChip()->getBlock();
  odb::dbTechLayer* metal1 =
      database.RawDatabase()->getTech()->findLayer("metal1");
  ASSERT_NE(metal1, nullptr);
  if (shape != DrcShape::kNone) {
    odb::dbNet* net = block->findNet("n_mid");
    ASSERT_NE(net, nullptr);
    odb::dbWire* wire = odb::dbWire::create(net);
    odb::dbWireEncoder encoder;
    encoder.begin(wire);
    encoder.newPath(metal1, odb::dbWireType::ROUTED);
    if (shape == DrcShape::kWire) {
      encoder.addPoint(1000, 1000);
      encoder.addPoint(2000, 1000);
    } else {
      // A 0.03 x 0.2 patch rect: min dimension 30 < MINWIDTH
      // 65, so exactly one width violation, clear of the pins.
      encoder.addPoint(3000, 7000);
      encoder.addRect(-15, -100, 15, 100);
    }
    encoder.end();
  }
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  const CommandResult imported = shell.Run("import_odb", {db_path});
  ASSERT_TRUE(imported.ok) << imported.message;
}

// F13 DRC engine: drc_run fails fast with no technology.
TEST(CoreCommands, DrcRunFailsFastWithNoTechnology) {
  Shell shell;
  const CommandResult result = shell.Run("drc_run", {});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no technology data loaded"),
            std::string::npos);
  EXPECT_FALSE(shell.ctx.drc.has_record);
}

// F13 DRC engine: drc_run fails fast with no routed design.
TEST(CoreCommands, DrcRunFailsFastWithNoRoutedDesign) {
  TimingTempDir dir;
  Shell shell;
  ImportDrcDatabase(shell, dir, DrcShape::kNone);
  const CommandResult result = shell.Run("drc_run", {});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no routed design"),
            std::string::npos);
  EXPECT_FALSE(shell.ctx.drc.has_record);
}

// F13 DRC engine: drc_run succeeds on a routed design and
// stores the record.
TEST(CoreCommands, DrcRunSucceedsOnRoutedDesign) {
  TimingTempDir dir;
  Shell shell;
  ImportDrcDatabase(shell, dir, DrcShape::kWire);
  const CommandResult result = shell.Run("drc_run", {});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("drc source=live-database"),
            std::string::npos);
  EXPECT_NE(result.payload.find("total_violations=0"),
            std::string::npos);
  EXPECT_NE(result.payload.find(
                "drc_check check=metal1.width layer=metal1 rule=65 "
                "violations=0"),
            std::string::npos);
  EXPECT_TRUE(shell.ctx.drc.has_record);
  EXPECT_EQ(shell.ctx.drc.record.TotalViolations(), 0u);
}

// F13 DRC engine: drc_run reports a located violation.
TEST(CoreCommands, DrcRunReportsViolation) {
  TimingTempDir dir;
  Shell shell;
  ImportDrcDatabase(shell, dir, DrcShape::kNarrowPatch);
  const CommandResult result = shell.Run("drc_run", {});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("total_violations=1"),
            std::string::npos);
  EXPECT_NE(result.payload.find(
                "drc_violation check=metal1.width layer=metal1 "
                "net=n_mid detail=width=30 "
                "bbox=2985,6900,3015,7100"),
            std::string::npos);
  EXPECT_TRUE(shell.ctx.drc.has_record);
  EXPECT_EQ(shell.ctx.drc.record.TotalViolations(), 1u);
}

// F13 DRC engine: signoff_summary uses the in-tree DRC record
// when one exists, and the LVS verdict still comes from the
// external report.
TEST(CoreCommands, SignoffSummaryUsesIntreeDrc) {
  TimingTempDir dir;
  const std::string pv = dir.Write("pv.md", kSignoffPv);
  const std::string lvs = dir.Write("lvs.md", kSignoffLvs);
  Shell shell;
  ImportDrcDatabase(shell, dir, DrcShape::kNarrowPatch);
  ASSERT_TRUE(shell.Run("drc_run", {}).ok);
  const CommandResult result =
      shell.Run("signoff_summary", {"-pv", pv, "-lvs", lvs});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("drc_source=intree"),
            std::string::npos);
  EXPECT_NE(result.payload.find("drc=fail"), std::string::npos);
  EXPECT_NE(result.payload.find("drc_violations=1"),
            std::string::npos);
  EXPECT_NE(result.payload.find("drc_categories=1"),
            std::string::npos);
  EXPECT_NE(result.payload.find("drc family=metal1.width"),
            std::string::npos);
  EXPECT_NE(result.payload.find(
                "drc_violation check=metal1.width layer=metal1 "
                "net=n_mid detail=width=30"),
            std::string::npos);
  // LVS still comes from the external report.
  EXPECT_NE(result.payload.find("lvs=fail"), std::string::npos);
}

// F13 DRC engine: without a drc_run, signoff_summary reports
// the DRC verdicts from the external report.
TEST(CoreCommands, SignoffSummaryReportsDrcSourceWithoutRun) {
  TimingTempDir dir;
  const std::string pv = dir.Write("pv.md", kSignoffPv);
  const std::string lvs = dir.Write("lvs.md", kSignoffLvs);
  Shell shell;
  const CommandResult result =
      shell.Run("signoff_summary", {"-pv", pv, "-lvs", lvs});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("drc_source=report"),
            std::string::npos);
  EXPECT_NE(result.payload.find("drc=pass"), std::string::npos);
  EXPECT_NE(result.payload.find("drc_violations=0"),
            std::string::npos);
}

// F13 DRC engine: the in-tree DRC evidence goes stale when
// the design changes after the run.
TEST(CoreCommands, SignoffSummaryStaleAfterDrcRunDesignChange) {
  TimingTempDir dir;
  const std::string pv = dir.Write("pv.md", kSignoffPv);
  const std::string lvs = dir.Write("lvs.md", kSignoffLvs);
  Shell shell;
  ImportDrcDatabase(shell, dir, DrcShape::kWire);
  ASSERT_TRUE(shell.Run("drc_run", {}).ok);
  const auto run = [&shell, &pv, &lvs]() {
    return shell.Run("signoff_summary", {"-pv", pv, "-lvs", lvs});
  };
  const CommandResult fresh = run();
  ASSERT_TRUE(fresh.ok) << fresh.message;
  EXPECT_NE(fresh.payload.find("stale=0"), std::string::npos);
  EXPECT_NE(fresh.payload.find("drc_source=intree"),
            std::string::npos);
  shell.ctx.synth.verilog_path = dir.Path("two.v");
  shell.ctx.synth.top_cell = "two";
  const CommandResult stale = run();
  ASSERT_TRUE(stale.ok) << stale.message;
  EXPECT_NE(stale.payload.find("stale=1"), std::string::npos);
  EXPECT_NE(stale.payload.find("drc_source=intree"),
            std::string::npos);
}

// F0: LEF and tech LEF for the synth-to-PD bridge tests. The cell
// LEF mirrors the kSynthMapLiberty cells (AND2, OR2, INV, BUF)
// with the same pin names, one site, and one routing layer for
// pin geometry; the tech LEF carries the database units and two
// routing layers. kBridgeLefNoBuf is the same LEF without the
// BUF macro, for the missing-macro failure test.
const char kBridgeLef[] = R"LEF(VERSION 5.8 ;
BUSBITCHARS "[]" ;
DIVIDERCHAR "/" ;
SITE core
  CLASS CORE ;
  SIZE 0.46 BY 2.72 ;
END core
MACRO AND2
  CLASS CORE ;
  ORIGIN 0 0 ;
  SIZE 0.92 BY 2.72 ;
  SITE core ;
  PIN A
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END A
  PIN B
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END B
  PIN Y
    DIRECTION OUTPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT 0.35 -0.05 0.45 0.05 ;
    END
  END Y
END AND2
MACRO OR2
  CLASS CORE ;
  ORIGIN 0 0 ;
  SIZE 0.92 BY 2.72 ;
  SITE core ;
  PIN A
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END A
  PIN B
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END B
  PIN Y
    DIRECTION OUTPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT 0.35 -0.05 0.45 0.05 ;
    END
  END Y
END OR2
MACRO INV
  CLASS CORE ;
  ORIGIN 0 0 ;
  SIZE 0.92 BY 2.72 ;
  SITE core ;
  PIN A
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END A
  PIN Y
    DIRECTION OUTPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT 0.35 -0.05 0.45 0.05 ;
    END
  END Y
END INV
MACRO BUF
  CLASS CORE ;
  ORIGIN 0 0 ;
  SIZE 0.92 BY 2.72 ;
  SITE core ;
  PIN A
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END A
  PIN Y
    DIRECTION OUTPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT 0.35 -0.05 0.45 0.05 ;
    END
  END Y
END BUF
END LIBRARY
)LEF";

const char kBridgeTlef[] = R"TLEF(VERSION 5.8 ;
BUSBITCHARS "[]" ;
DIVIDERCHAR "/" ;
UNITS
  DATABASE MICRONS 1000 ;
END UNITS
LAYER metal1
  TYPE ROUTING ;
  DIRECTION HORIZONTAL ;
  PITCH 0.19 ;
  WIDTH 0.065 ;
END metal1
LAYER metal2
  TYPE ROUTING ;
  DIRECTION VERTICAL ;
  PITCH 0.19 ;
  WIDTH 0.065 ;
END metal2
END LIBRARY
)TLEF";

// The demo/synth optloop design, byte-identical to demo/synth/
// optloop.v: a four-input AND through two association orders,
// so the mapped netlist shares gates between the outputs.
const char kBridgeOptloop[] = R"V(module optloop (a, b, c, d, y1, y2);
  input a, b, c, d;
  output y1, y2;
  assign y1 = ((a & b) & c) & d;
  assign y2 = ((a & c) & b) & d;
endmodule
)V";

// F0: the full bridge chain on embedded fixtures. synth_map with
// the fixture Liberty gives the README numbers (4 cells, AND2:3
// and BUF:1); write_def turns that netlist into DEF with a die
// area computed from the LEF macro sizes (4 gates at 0.92 by
// 2.72 um, 60 percent utilization, 1000 database units per
// micron: a 5 by 5 um die); read_lef plus read_def load it; and
// floorplan runs on the loaded database with no import_odb step.
TEST(CoreCommands, BridgeWritesDefAndFloorplanRuns) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kSynthMapLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("optloop.v", kBridgeOptloop),
                         "optloop"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok);
  const CommandResult mapped =
      shell.Run("synth_map", {"-target", "area"});
  ASSERT_TRUE(mapped.ok) << mapped.message;
  EXPECT_NE(mapped.payload.find("cells=4"), std::string::npos);
  EXPECT_NE(mapped.payload.find("types=AND2:3,BUF:1"),
            std::string::npos);
  const std::string lef = dir.Write("cells.lef", kBridgeLef);
  const std::string tlef = dir.Write("tech.lef", kBridgeTlef);
  const std::string def_path = dir.Path("optloop.def");
  const CommandResult def = shell.Run(
      "write_def", {def_path, "-lef", lef, "-tlef", tlef});
  ASSERT_TRUE(def.ok) << def.message;
  EXPECT_NE(def.payload.find("design=optloop"), std::string::npos);
  EXPECT_NE(def.payload.find("cells=4"), std::string::npos);
  EXPECT_NE(def.payload.find("types=AND2:3,BUF:1"),
            std::string::npos);
  EXPECT_NE(def.payload.find("die_area=0,0,5000,5000"),
            std::string::npos);
  EXPECT_NE(def.payload.find("nets=8"), std::string::npos);
  EXPECT_NE(def.payload.find("pins=6"), std::string::npos);
  const CommandResult tech = shell.Run("read_lef", {tlef});
  ASSERT_TRUE(tech.ok) << tech.message;
  EXPECT_NE(tech.payload.find("masters=0"), std::string::npos);
  const CommandResult lib = shell.Run("read_lef", {lef});
  ASSERT_TRUE(lib.ok) << lib.message;
  EXPECT_NE(lib.payload.find("masters=4"), std::string::npos);
  const CommandResult loaded = shell.Run("read_def", {def_path});
  ASSERT_TRUE(loaded.ok) << loaded.message;
  EXPECT_NE(loaded.payload.find("design=optloop"),
            std::string::npos);
  EXPECT_NE(loaded.payload.find("instances=4"),
            std::string::npos);
  EXPECT_NE(loaded.payload.find("nets=8"), std::string::npos);
  const CommandResult floorplan = shell.Run("floorplan", {});
  ASSERT_TRUE(floorplan.ok) << floorplan.message;
  EXPECT_NE(floorplan.payload.find("die_area=0,0,5000,5000"),
            std::string::npos);
  EXPECT_NE(floorplan.payload.find("core_area=0,0,5000,5000"),
            std::string::npos);
  EXPECT_NE(floorplan.payload.find("rows=1"), std::string::npos);
  EXPECT_NE(floorplan.payload.find("io_placed=6"),
            std::string::npos);
  EXPECT_NE(floorplan.payload.find("io_total=6"),
            std::string::npos);
}

#ifdef EOS_MOCK_PDK_DIR
// F0: the same chain on the real demo design and the mock PDK
// from the source tree (paths come from compile definitions in
// tests/unit/CMakeLists.txt). This is the chain the GUI console
// demo runs, and it proves the mock Liberty maps, the mock LEF
// provides every mapped cell and the row site floorplan needs,
// and the written DEF loads and floorplans.
TEST(CoreCommands, BridgeRunsOnMockPdk) {
  TimingTempDir dir;
  Shell shell;
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  const std::string demo_dir = EOS_DEMO_SYNTH_DIR;
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", mock_dir + "/eos_mock.lib"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {demo_dir + "/optloop.v", "optloop"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok);
  const CommandResult mapped =
      shell.Run("synth_map", {"-target", "area"});
  ASSERT_TRUE(mapped.ok) << mapped.message;
  const auto payload_number = [](const CommandResult& result,
                                 const std::string& key) {
    // Keys are space-separated fields; match the leading space so
    // "cells=" never matches inside "genlib_cells=".
    const std::string field = " " + key + "=";
    const std::size_t at = result.payload.find(field);
    EXPECT_NE(at, std::string::npos) << "missing " << key;
    if (at == std::string::npos) return 0;
    return std::stoi(result.payload.substr(at + field.size()));
  };
  const int cells = payload_number(mapped, "cells");
  ASSERT_GT(cells, 0);
  const std::string def_path = dir.Path("optloop.def");
  const CommandResult def =
      shell.Run("write_def",
                {def_path, "-lef", mock_dir + "/eos_mock.lef",
                 "-tlef", mock_dir + "/eos_mock.tlef"});
  ASSERT_TRUE(def.ok) << def.message;
  EXPECT_NE(def.payload.find("design=optloop"), std::string::npos);
  EXPECT_EQ(payload_number(def, "cells"), cells);
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.tlef"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.lef"})
                    .ok);
  const CommandResult loaded = shell.Run("read_def", {def_path});
  ASSERT_TRUE(loaded.ok) << loaded.message;
  EXPECT_NE(loaded.payload.find("design=optloop"),
            std::string::npos);
  EXPECT_EQ(payload_number(loaded, "instances"), cells);
  const CommandResult floorplan = shell.Run("floorplan", {});
  ASSERT_TRUE(floorplan.ok) << floorplan.message;
  EXPECT_GT(payload_number(floorplan, "rows"), 0);
  EXPECT_NE(floorplan.payload.find("die_area="),
            std::string::npos);
}

// ---------------------------------------------------------------------------
// Per-cell edit commands (size_cell, swap_cell, insert_buffer,
// remove_buffer): direct manual edits on the live session
// database through the timing ECO adapters. The fixture is a
// small DEF on the mock library holding every shape the commands
// must handle: a one-load net, a three-load net, a fixture buffer
// with three loads, a clock buffer, a buffer with an unconnected
// output, a buffer with an unconnected input, a buffer driving a
// top-level output port, a port-driven net, a port-loaded net, an
// undriven net, a driver-only net, and a two-driver net. All
// placements sit on the mock site grid (400 by 6400 database
// units), so the -position interpolation snaps to the points the
// tests assert exactly.
const char kEcoDef[] = R"DEF(VERSION 5.8 ;
DIVIDERCHAR "/" ;
BUSBITCHARS "[]" ;
DESIGN eco_top ;
UNITS DISTANCE MICRONS 2000 ;
DIEAREA ( 0 0 ) ( 100000 100000 ) ;
COMPONENTS 36 ;
- u_drv1 EM_AND2_X1 + PLACED ( 0 0 ) N ;
- u_ld1 EM_INV_X1 + PLACED ( 4000 0 ) N ;
- u_ld2 EM_AND2_X1 + PLACED ( 8000 0 ) N ;
- u_src5 EM_AND2_X1 + PLACED ( 11200 0 ) N ;
- u_bfree EM_BUF_X1 + PLACED ( 12000 0 ) N ;
- u_src6 EM_AND2_X1 + PLACED ( 12800 0 ) N ;
- u_clkbuf EM_CLKBUF_X1 + PLACED ( 13600 0 ) N ;
- u_cl1 EM_AND2_X1 + PLACED ( 14400 0 ) N ;
- u_odrv EM_AND2_X1 + PLACED ( 15200 0 ) N ;
- u_nd1 EM_AND2_X1 + PLACED ( 17600 0 ) N ;
- u_md1 EM_AND2_X1 + PLACED ( 18400 0 ) N ;
- u_md2 EM_AND2_X1 + PLACED ( 19200 0 ) N ;
- u_mdl EM_AND2_X1 + PLACED ( 20000 0 ) N ;
- u_drv2 EM_BUF_X1 + PLACED ( 0 6400 ) N ;
- u_m1 EM_AND2_X1 + PLACED ( 2000 6400 ) N ;
- u_m2 EM_AND2_X1 + PLACED ( 4000 6400 ) N ;
- u_m3 EM_INV_X1 + PLACED ( 6000 6400 ) N ;
- u_src3 EM_AND2_X1 + PLACED ( 7200 6400 ) N ;
- u_b3 EM_BUF_X1 + PLACED ( 8000 6400 ) N ;
- u_b3l1 EM_AND2_X1 + PLACED ( 8800 6400 ) N ;
- u_b3l2 EM_AND2_X1 + PLACED ( 9600 6400 ) N ;
- u_b3l3 EM_INV_X1 + PLACED ( 10400 6400 ) N ;
- u_borphan EM_BUF_X1 + PLACED ( 12000 6400 ) N ;
- u_ol1 EM_AND2_X1 + PLACED ( 12800 6400 ) N ;
- u_bport EM_BUF_X1 + PLACED ( 13600 6400 ) N ;
- u_ff EM_DFF_X1 + PLACED ( 16000 6400 ) N ;
- u_ffl EM_AND2_X1 + PLACED ( 16800 6400 ) N ;
- u_drv7 EM_AND2_X1 + PLACED ( 17600 6400 ) N ;
- u_swap EM_AND2_X1 + PLACED ( 20000 6400 ) N ;
- u_swl EM_AND2_X1 + PLACED ( 20800 6400 ) N ;
- u_src2 EM_AND2_X1 + PLACED ( 0 12800 ) N ;
- u_src7 EM_AND2_X1 + PLACED ( 13600 12800 ) N ;
- u_src8 EM_AND2_X1 + PLACED ( 15200 12800 ) N ;
- u_src4 EM_AND2_X1 + PLACED ( 18400 12800 ) N ;
- u_buf4 EM_BUF_X4 + PLACED ( 19200 12800 ) N ;
- u_b4l EM_AND2_X1 + PLACED ( 20000 12800 ) N ;
END COMPONENTS
PINS 4 ;
- clk + NET clk_n + DIRECTION INPUT + USE SIGNAL + PLACED ( 0 50000 ) N ;
- din + NET in_n + DIRECTION INPUT + USE SIGNAL + PLACED ( 0 60000 ) N ;
- dout + NET n_out + DIRECTION OUTPUT + USE SIGNAL + PLACED ( 100000 50000 ) N ;
- dout2 + NET n_bport_out + DIRECTION OUTPUT + USE SIGNAL + PLACED ( 100000 60000 ) N ;
END PINS
NETS 23 ;
- in_n ( PIN din ) ( u_drv1 A1 ) ( u_drv1 A2 ) ( u_ld2 A2 ) ( u_m1 A2 ) ( u_m2 A2 ) ( u_b3l1 A2 ) ( u_b3l2 A2 ) ( u_ol1 A2 ) ( u_src2 A1 ) ( u_src2 A2 ) ( u_src3 A1 ) ( u_src3 A2 ) ( u_src4 A1 ) ( u_src4 A2 ) ( u_src5 A1 ) ( u_src5 A2 ) ( u_src6 A1 ) ( u_src6 A2 ) ( u_src7 A1 ) ( u_src7 A2 ) ( u_src8 A1 ) ( u_src8 A2 ) ( u_nd1 A2 ) ( u_drv7 A1 ) ( u_drv7 A2 ) ( u_md1 A1 ) ( u_md1 A2 ) ( u_md2 A1 ) ( u_md2 A2 ) ( u_mdl A2 ) ( u_swap A1 ) ( u_swap A2 ) ( u_b4l A2 ) ( u_cl1 A2 ) ( u_ffl A2 ) ( u_swl A2 ) ;
- clk_n ( PIN clk ) ( u_ff CK ) ;
- n_one ( u_drv1 ZN ) ( u_ld1 A ) ;
- n_inv ( u_ld1 ZN ) ( u_ld2 A1 ) ;
- n_buf_in ( u_src2 ZN ) ( u_drv2 A ) ;
- n_many ( u_drv2 Z ) ( u_m1 A1 ) ( u_m2 A1 ) ( u_m3 A ) ;
- n_b4in ( u_src4 ZN ) ( u_buf4 A ) ;
- n_b4out ( u_buf4 Z ) ( u_b4l A1 ) ;
- n_b3in ( u_src3 ZN ) ( u_b3 A ) ;
- n_b3out ( u_b3 Z ) ( u_b3l1 A1 ) ( u_b3l2 A1 ) ( u_b3l3 A ) ;
- n_bfree_in ( u_src5 ZN ) ( u_bfree A ) ;
- n_borphan_out ( u_borphan Z ) ( u_ol1 A1 ) ;
- n_clk_in ( u_src6 ZN ) ( u_clkbuf A ) ;
- n_clk_out ( u_clkbuf Z ) ( u_cl1 A1 ) ;
- n_bport_in ( u_src7 ZN ) ( u_bport A ) ;
- n_bport_out ( u_bport Z ) ( PIN dout2 ) ;
- n_out ( u_odrv ZN ) ( PIN dout ) ;
- n_ff_in ( u_src8 ZN ) ( u_ff D ) ;
- n_ff_out ( u_ff Q ) ( u_ffl A1 ) ;
- n_nodrv ( u_nd1 A1 ) ;
- n_noload ( u_drv7 ZN ) ;
- n_mdrv ( u_md1 ZN ) ( u_md2 ZN ) ( u_mdl A1 ) ;
- n_swap_out ( u_swap ZN ) ( u_swl A1 ) ;
END NETS
END DESIGN
)DEF";

void LoadEcoFixture(Shell& shell, TimingTempDir& dir) {
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.tlef"}).ok);
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.lef"}).ok);
  const CommandResult loaded =
      shell.Run("read_def", {dir.Write("eco_top.def", kEcoDef)});
  ASSERT_TRUE(loaded.ok) << loaded.message;
}

bool EcoHasConnection(const std::vector<db::OdbNetConnection>& connections,
                      const std::string& instance, const std::string& pin) {
  for (const db::OdbNetConnection& connection : connections) {
    if (connection.instance == instance && connection.pin == pin) {
      return true;
    }
  }
  return false;
}

TEST(CoreCommands, EcoCommandsFailWithoutADesign) {
  Shell shell;
  const CommandResult size =
      shell.Run("size_cell", {"u_drv2", "EM_BUF_X2"});
  ASSERT_FALSE(size.ok);
  EXPECT_EQ(size.diag, Diag::kUnclosedDesign);
  EXPECT_NE(size.message.find("import_odb"), std::string::npos);
  EXPECT_EQ(shell.Run("swap_cell", {"u_drv2", "EM_BUF_X2"}).diag,
            Diag::kUnclosedDesign);
  EXPECT_EQ(
      shell
          .Run("insert_buffer", {"n_one", "-buffer_cell", "EM_BUF_X1"})
          .diag,
      Diag::kUnclosedDesign);
  EXPECT_EQ(shell.Run("remove_buffer", {"u_b3"}).diag,
            Diag::kUnclosedDesign);
  // LEF loaded but no DEF read: the database holds no top block,
  // which is the same unclosed-design failure.
  TimingTempDir dir;
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.tlef"}).ok);
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.lef"}).ok);
  const CommandResult no_block =
      shell.Run("size_cell", {"u_drv2", "EM_BUF_X2"});
  ASSERT_FALSE(no_block.ok);
  EXPECT_EQ(no_block.diag, Diag::kUnclosedDesign);
}

TEST(CoreCommands, EcoCommandsRejectBadArgumentCounts) {
  TimingTempDir dir;
  Shell shell;
  LoadEcoFixture(shell, dir);
  EXPECT_EQ(shell.Run("size_cell", {"u_drv2"}).diag,
            Diag::kInvalidArgument);
  EXPECT_EQ(
      shell.Run("size_cell", {"u_drv2", "EM_BUF_X2", "extra"}).diag,
      Diag::kInvalidArgument);
  EXPECT_EQ(shell.Run("swap_cell", {"u_swap"}).diag,
            Diag::kInvalidArgument);
  EXPECT_EQ(shell.Run("remove_buffer", {}).diag, Diag::kInvalidArgument);
  EXPECT_EQ(shell.Run("remove_buffer", {"u_b3", "extra"}).diag,
            Diag::kInvalidArgument);
  EXPECT_EQ(shell.Run("insert_buffer", {"n_one", "-bogus", "x"}).diag,
            Diag::kInvalidArgument);
  EXPECT_EQ(shell.Run("insert_buffer", {"n_one", "n_many"}).diag,
            Diag::kInvalidArgument);
}

TEST(CoreCommands, SizeCellResizesWithinTheFamily) {
  TimingTempDir dir;
  Shell shell;
  LoadEcoFixture(shell, dir);
  db::OdbDatabase& database = *shell.ctx.timing.odb;
  // Up, twice, within the buffer family: the instance keeps its
  // name, location, and connections; only the master changes.
  const CommandResult up =
      shell.Run("size_cell", {"u_drv2", "EM_BUF_X2"});
  ASSERT_TRUE(up.ok) << up.message;
  EXPECT_NE(up.payload.find("instance=u_drv2"), std::string::npos);
  EXPECT_NE(up.payload.find("from_master=EM_BUF_X1"),
            std::string::npos);
  EXPECT_NE(up.payload.find("to_master=EM_BUF_X2"), std::string::npos);
  EXPECT_NE(up.payload.find("timing_results=cleared"),
            std::string::npos);
  db::OdbInstanceInfo info;
  ASSERT_TRUE(database.FindInstance("u_drv2", &info));
  EXPECT_EQ(info.master, "EM_BUF_X2");
  EXPECT_EQ(info.x, 0);
  EXPECT_EQ(info.y, 6400);
  EXPECT_EQ(database.InstanceCount(), 36u);
  EXPECT_TRUE(EcoHasConnection(database.NetConnections("n_many"),
                               "u_drv2", "Z"));
  const CommandResult up2 =
      shell.Run("size_cell", {"u_drv2", "EM_BUF_X4"});
  ASSERT_TRUE(up2.ok) << up2.message;
  ASSERT_TRUE(database.FindInstance("u_drv2", &info));
  EXPECT_EQ(info.master, "EM_BUF_X4");
  // Down: the X4 buffer in the fixture sizes back to X1.
  const CommandResult down =
      shell.Run("size_cell", {"u_buf4", "EM_BUF_X1"});
  ASSERT_TRUE(down.ok) << down.message;
  ASSERT_TRUE(database.FindInstance("u_buf4", &info));
  EXPECT_EQ(info.master, "EM_BUF_X1");
}

TEST(CoreCommands, SizeCellResizesTheInverterFamily) {
  TimingTempDir dir;
  Shell shell;
  LoadEcoFixture(shell, dir);
  // A second family, proving the rule is not buffer-specific.
  const CommandResult result =
      shell.Run("size_cell", {"u_ld1", "EM_INV_X2"});
  ASSERT_TRUE(result.ok) << result.message;
  db::OdbInstanceInfo info;
  ASSERT_TRUE(shell.ctx.timing.odb->FindInstance("u_ld1", &info));
  EXPECT_EQ(info.master, "EM_INV_X2");
}

TEST(CoreCommands, SizeCellFailuresChangeNothing) {
  TimingTempDir dir;
  Shell shell;
  LoadEcoFixture(shell, dir);
  db::OdbDatabase& database = *shell.ctx.timing.odb;
  EXPECT_EQ(shell.Run("size_cell", {"nope", "EM_BUF_X2"}).diag,
            Diag::kNotFound);
  EXPECT_EQ(shell.Run("size_cell", {"u_drv2", "EM_BUF_X3"}).diag,
            Diag::kNotFound);
  EXPECT_EQ(shell.Run("size_cell", {"u_drv2", "EM_BUF_X1"}).diag,
            Diag::kInvalidArgument);
  // Cross-family: the gate fires before the adapter, so the
  // message names the family rule.
  const CommandResult cross =
      shell.Run("size_cell", {"u_drv2", "EM_INV_X2"});
  ASSERT_FALSE(cross.ok);
  EXPECT_EQ(cross.diag, Diag::kInvalidArgument);
  EXPECT_NE(cross.message.find("not a size variant"),
            std::string::npos);
  // Single-member family: EM_AND2_X1 has no variants, so even a
  // pin-identical target is refused here (swap_cell allows it;
  // see SwapCellChangesFunctionWithinSamePins).
  EXPECT_EQ(shell.Run("size_cell", {"u_swap", "EM_NAND2_X1"}).diag,
            Diag::kInvalidArgument);
  db::OdbInstanceInfo info;
  ASSERT_TRUE(database.FindInstance("u_drv2", &info));
  EXPECT_EQ(info.master, "EM_BUF_X1");
  ASSERT_TRUE(database.FindInstance("u_swap", &info));
  EXPECT_EQ(info.master, "EM_AND2_X1");
  EXPECT_EQ(database.InstanceCount(), 36u);
  EXPECT_EQ(database.NetCount(), 23u);
}

TEST(CoreCommands, SwapCellChangesFunctionWithinSamePins) {
  TimingTempDir dir;
  Shell shell;
  LoadEcoFixture(shell, dir);
  db::OdbDatabase& database = *shell.ctx.timing.odb;
  // AND2 to NAND2: same pin set, different function, the move
  // size_cell's family rule forbids and swap_cell exists for.
  // Connectivity is preserved pin for pin; the function change
  // is the caller's responsibility, by design.
  const CommandResult result =
      shell.Run("swap_cell", {"u_swap", "EM_NAND2_X1"});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("from_master=EM_AND2_X1"),
            std::string::npos);
  EXPECT_NE(result.payload.find("to_master=EM_NAND2_X1"),
            std::string::npos);
  db::OdbInstanceInfo info;
  ASSERT_TRUE(database.FindInstance("u_swap", &info));
  EXPECT_EQ(info.master, "EM_NAND2_X1");
  EXPECT_TRUE(EcoHasConnection(database.NetConnections("n_swap_out"),
                               "u_swap", "ZN"));
  EXPECT_TRUE(EcoHasConnection(database.NetConnections("in_n"),
                               "u_swap", "A1"));
  // Cross-family with matching pins (buffer to clock buffer):
  // the family rule does not apply to swap_cell.
  const CommandResult cross =
      shell.Run("swap_cell", {"u_drv2", "EM_CLKBUF_X1"});
  ASSERT_TRUE(cross.ok) << cross.message;
  ASSERT_TRUE(database.FindInstance("u_drv2", &info));
  EXPECT_EQ(info.master, "EM_CLKBUF_X1");
}

TEST(CoreCommands, SwapCellFailures) {
  TimingTempDir dir;
  Shell shell;
  LoadEcoFixture(shell, dir);
  EXPECT_EQ(shell.Run("swap_cell", {"nope", "EM_NAND2_X1"}).diag,
            Diag::kNotFound);
  EXPECT_EQ(shell.Run("swap_cell", {"u_swap", "EM_NOPE_X1"}).diag,
            Diag::kNotFound);
  EXPECT_EQ(shell.Run("swap_cell", {"u_swap", "EM_AND2_X1"}).diag,
            Diag::kInvalidArgument);
  // Pin count differs: AND3 carries a third input.
  EXPECT_EQ(shell.Run("swap_cell", {"u_swap", "EM_AND3_X1"}).diag,
            Diag::kInvalidArgument);
  db::OdbInstanceInfo info;
  ASSERT_TRUE(shell.ctx.timing.odb->FindInstance("u_swap", &info));
  EXPECT_EQ(info.master, "EM_AND2_X1");
}

TEST(CoreCommands, InsertBufferSplitsAOneLoadNet) {
  TimingTempDir dir;
  Shell shell;
  LoadEcoFixture(shell, dir);
  db::OdbDatabase& database = *shell.ctx.timing.odb;
  const CommandResult result = shell.Run(
      "insert_buffer", {"n_one", "-buffer_cell", "EM_BUF_X2"});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("net=n_one"), std::string::npos);
  EXPECT_NE(result.payload.find("buffer_instance=n_one_eco_buf"),
            std::string::npos);
  EXPECT_NE(result.payload.find("buffer_master=EM_BUF_X2"),
            std::string::npos);
  EXPECT_NE(result.payload.find("new_net=n_one_eco_buf_net"),
            std::string::npos);
  EXPECT_NE(result.payload.find("loads_moved=1"), std::string::npos);
  EXPECT_NE(result.payload.find("timing_results=cleared"),
            std::string::npos);
  EXPECT_EQ(database.InstanceCount(), 37u);
  EXPECT_EQ(database.NetCount(), 24u);
  const auto original = database.NetConnections("n_one");
  EXPECT_TRUE(EcoHasConnection(original, "u_drv1", "ZN"));
  EXPECT_TRUE(EcoHasConnection(original, "n_one_eco_buf", "A"));
  EXPECT_FALSE(EcoHasConnection(original, "u_ld1", "A"));
  const auto split = database.NetConnections("n_one_eco_buf_net");
  EXPECT_TRUE(EcoHasConnection(split, "n_one_eco_buf", "Z"));
  EXPECT_TRUE(EcoHasConnection(split, "u_ld1", "A"));
  // Default position 0: the buffer sits at the driver's
  // location, (0, 0).
  db::OdbInstanceInfo info;
  ASSERT_TRUE(database.FindInstance("n_one_eco_buf", &info));
  EXPECT_EQ(info.x, 0);
  EXPECT_EQ(info.y, 0);
}

TEST(CoreCommands, InsertBufferMovesEveryLoad) {
  TimingTempDir dir;
  Shell shell;
  LoadEcoFixture(shell, dir);
  db::OdbDatabase& database = *shell.ctx.timing.odb;
  const CommandResult result = shell.Run(
      "insert_buffer", {"n_many", "-buffer_cell", "EM_BUF_X1"});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("loads_moved=3"), std::string::npos);
  const auto original = database.NetConnections("n_many");
  EXPECT_EQ(original.size(), 2u);
  EXPECT_TRUE(EcoHasConnection(original, "n_many_eco_buf", "A"));
  const auto split = database.NetConnections("n_many_eco_buf_net");
  EXPECT_EQ(split.size(), 4u);
  EXPECT_TRUE(EcoHasConnection(split, "u_m1", "A1"));
  EXPECT_TRUE(EcoHasConnection(split, "u_m2", "A1"));
  EXPECT_TRUE(EcoHasConnection(split, "u_m3", "A"));
}

TEST(CoreCommands, InsertBufferPositionParameter) {
  // The driver of n_many sits at (0, 6400); its loads at x 2000,
  // 4000, and 6000 on the same row, so the load centroid is
  // (4000, 6400): position 0.5 lands on (2000, 6400) and
  // position 1 on the centroid itself. Every point is on the
  // mock site grid, so the snap is exact.
  for (const auto& [position, expected_x] :
       std::vector<std::pair<std::string, int>>{
           {"0", 0}, {"0.5", 2000}, {"1", 4000}}) {
    TimingTempDir dir;
    Shell shell;
    LoadEcoFixture(shell, dir);
    const CommandResult result =
        shell.Run("insert_buffer", {"n_many", "-buffer_cell",
                                    "EM_BUF_X1", "-position",
                                    position});
    ASSERT_TRUE(result.ok) << position << ": " << result.message;
    db::OdbInstanceInfo info;
    ASSERT_TRUE(
        shell.ctx.timing.odb->FindInstance("n_many_eco_buf", &info));
    EXPECT_EQ(info.x, expected_x) << position;
    EXPECT_EQ(info.y, 6400) << position;
  }
  // Out of range is kOutOfRange, and nothing is inserted.
  TimingTempDir dir;
  Shell shell;
  LoadEcoFixture(shell, dir);
  for (const char* bad : {"1.5", "-0.5"}) {
    const CommandResult result =
        shell.Run("insert_buffer", {"n_many", "-buffer_cell",
                                    "EM_BUF_X1", "-position", bad});
    ASSERT_FALSE(result.ok) << bad;
    EXPECT_EQ(result.diag, Diag::kOutOfRange) << bad;
  }
  EXPECT_EQ(
      shell.Run("insert_buffer",
                {"n_many", "-buffer_cell", "EM_BUF_X1", "-position",
                 "half"})
          .diag,
      Diag::kInvalidArgument);
  EXPECT_EQ(shell.ctx.timing.odb->InstanceCount(), 36u);
}

TEST(CoreCommands, InsertBufferNamesExplicitAndGenerated) {
  TimingTempDir dir;
  Shell shell;
  LoadEcoFixture(shell, dir);
  db::OdbDatabase& database = *shell.ctx.timing.odb;
  // Explicit names are used verbatim.
  const CommandResult named = shell.Run(
      "insert_buffer",
      {"n_one", "-buffer_cell", "EM_BUF_X1", "-instance_name",
       "my_buf", "-net_name", "my_net"});
  ASSERT_TRUE(named.ok) << named.message;
  EXPECT_NE(named.payload.find("buffer_instance=my_buf"),
            std::string::npos);
  EXPECT_NE(named.payload.find("new_net=my_net"), std::string::npos);
  EXPECT_TRUE(database.HasInstance("my_buf"));
  EXPECT_TRUE(database.HasNet("my_net"));
  // A taken explicit name is an error, never silently suffixed.
  EXPECT_EQ(shell
                .Run("insert_buffer",
                     {"n_inv", "-buffer_cell", "EM_BUF_X1",
                      "-instance_name", "my_buf"})
                .diag,
            Diag::kInvalidArgument);
  EXPECT_EQ(shell
                .Run("insert_buffer",
                     {"n_inv", "-buffer_cell", "EM_BUF_X1",
                      "-net_name", "my_net"})
                .diag,
            Diag::kInvalidArgument);
  // Generated names suffix on collision: buffering n_inv twice
  // (the second insert's only load is the first buffer's input)
  // yields the base name, then the _1 form, for both objects.
  const CommandResult first = shell.Run(
      "insert_buffer", {"n_inv", "-buffer_cell", "EM_BUF_X1"});
  ASSERT_TRUE(first.ok) << first.message;
  const CommandResult second = shell.Run(
      "insert_buffer", {"n_inv", "-buffer_cell", "EM_BUF_X1"});
  ASSERT_TRUE(second.ok) << second.message;
  EXPECT_NE(second.payload.find("buffer_instance=n_inv_eco_buf_1"),
            std::string::npos);
  EXPECT_NE(second.payload.find("new_net=n_inv_eco_buf_net_1"),
            std::string::npos);
  EXPECT_TRUE(database.HasInstance("n_inv_eco_buf"));
  EXPECT_TRUE(database.HasInstance("n_inv_eco_buf_1"));
}

TEST(CoreCommands, InsertBufferClockBufferCell) {
  TimingTempDir dir;
  Shell shell;
  LoadEcoFixture(shell, dir);
  // No clock special case: a clock buffer on a data net is the
  // same edit as any buffer.
  const CommandResult result = shell.Run(
      "insert_buffer", {"n_one", "-buffer_cell", "EM_CLKBUF_X2"});
  ASSERT_TRUE(result.ok) << result.message;
  db::OdbInstanceInfo info;
  ASSERT_TRUE(
      shell.ctx.timing.odb->FindInstance("n_one_eco_buf", &info));
  EXPECT_EQ(info.master, "EM_CLKBUF_X2");
}

TEST(CoreCommands, InsertBufferFailuresChangeNothing) {
  TimingTempDir dir;
  Shell shell;
  LoadEcoFixture(shell, dir);
  db::OdbDatabase& database = *shell.ctx.timing.odb;
  EXPECT_EQ(
      shell.Run("insert_buffer", {"nope", "-buffer_cell", "EM_BUF_X1"})
          .diag,
      Diag::kNotFound);
  EXPECT_EQ(
      shell.Run("insert_buffer", {"n_one", "-buffer_cell", "EM_NOPE"})
          .diag,
      Diag::kNotFound);
  // Masters that are not one input and one output signal pin.
  EXPECT_EQ(shell
                .Run("insert_buffer",
                     {"n_one", "-buffer_cell", "EM_AND2_X1"})
                .diag,
            Diag::kInvalidArgument);
  EXPECT_EQ(shell
                .Run("insert_buffer",
                     {"n_one", "-buffer_cell", "EM_DFF_X1"})
                .diag,
            Diag::kInvalidArgument);
  // -buffer_cell is required (decision D2), and its value too.
  EXPECT_EQ(shell.Run("insert_buffer", {"n_one"}).diag,
            Diag::kInvalidArgument);
  EXPECT_EQ(
      shell.Run("insert_buffer", {"n_one", "-buffer_cell"}).diag,
      Diag::kInvalidArgument);
  // Port boundaries are the adapter's v1 scope limit.
  EXPECT_EQ(
      shell.Run("insert_buffer", {"in_n", "-buffer_cell", "EM_BUF_X1"})
          .diag,
      Diag::kUnsupportedFeature);
  EXPECT_EQ(
      shell.Run("insert_buffer", {"n_out", "-buffer_cell", "EM_BUF_X1"})
          .diag,
      Diag::kUnsupportedFeature);
  // Net shapes with nothing to buffer.
  EXPECT_EQ(shell
                .Run("insert_buffer",
                     {"n_nodrv", "-buffer_cell", "EM_BUF_X1"})
                .diag,
            Diag::kInvalidArgument);
  EXPECT_EQ(shell
                .Run("insert_buffer",
                     {"n_noload", "-buffer_cell", "EM_BUF_X1"})
                .diag,
            Diag::kInvalidArgument);
  EXPECT_EQ(shell
                .Run("insert_buffer",
                     {"n_mdrv", "-buffer_cell", "EM_BUF_X1"})
                .diag,
            Diag::kInvalidArgument);
  EXPECT_EQ(database.InstanceCount(), 36u);
  EXPECT_EQ(database.NetCount(), 23u);
}

TEST(CoreCommands, RemoveBufferRoundTrip) {
  TimingTempDir dir;
  Shell shell;
  LoadEcoFixture(shell, dir);
  db::OdbDatabase& database = *shell.ctx.timing.odb;
  const auto before = database.NetConnections("n_many");
  const CommandResult inserted = shell.Run(
      "insert_buffer", {"n_many", "-buffer_cell", "EM_BUF_X1"});
  ASSERT_TRUE(inserted.ok) << inserted.message;
  const CommandResult removed =
      shell.Run("remove_buffer", {"n_many_eco_buf"});
  ASSERT_TRUE(removed.ok) << removed.message;
  EXPECT_NE(removed.payload.find("instance=n_many_eco_buf"),
            std::string::npos);
  EXPECT_NE(removed.payload.find("master=EM_BUF_X1"),
            std::string::npos);
  EXPECT_NE(removed.payload.find("net_restored=n_many"),
            std::string::npos);
  EXPECT_NE(removed.payload.find("net_removed=n_many_eco_buf_net"),
            std::string::npos);
  EXPECT_NE(removed.payload.find("loads_moved=3"), std::string::npos);
  EXPECT_NE(removed.payload.find("timing_results=cleared"),
            std::string::npos);
  // The pre-insert state is restored exactly.
  EXPECT_EQ(database.InstanceCount(), 36u);
  EXPECT_EQ(database.NetCount(), 23u);
  EXPECT_FALSE(database.HasNet("n_many_eco_buf_net"));
  const auto after = database.NetConnections("n_many");
  ASSERT_EQ(after.size(), before.size());
  for (const db::OdbNetConnection& connection : before) {
    EXPECT_TRUE(
        EcoHasConnection(after, connection.instance, connection.pin));
  }
}

TEST(CoreCommands, RemoveBufferFixtureBufferWithThreeLoads) {
  TimingTempDir dir;
  Shell shell;
  LoadEcoFixture(shell, dir);
  db::OdbDatabase& database = *shell.ctx.timing.odb;
  const CommandResult removed = shell.Run("remove_buffer", {"u_b3"});
  ASSERT_TRUE(removed.ok) << removed.message;
  EXPECT_NE(removed.payload.find("net_restored=n_b3in"),
            std::string::npos);
  EXPECT_NE(removed.payload.find("net_removed=n_b3out"),
            std::string::npos);
  EXPECT_NE(removed.payload.find("loads_moved=3"), std::string::npos);
  EXPECT_FALSE(database.HasInstance("u_b3"));
  EXPECT_FALSE(database.HasNet("n_b3out"));
  const auto restored = database.NetConnections("n_b3in");
  EXPECT_TRUE(EcoHasConnection(restored, "u_src3", "ZN"));
  EXPECT_TRUE(EcoHasConnection(restored, "u_b3l1", "A1"));
  EXPECT_TRUE(EcoHasConnection(restored, "u_b3l2", "A1"));
  EXPECT_TRUE(EcoHasConnection(restored, "u_b3l3", "A"));
}

TEST(CoreCommands, RemoveBufferUnconnectedOutputIsAPureDelete) {
  TimingTempDir dir;
  Shell shell;
  LoadEcoFixture(shell, dir);
  db::OdbDatabase& database = *shell.ctx.timing.odb;
  const CommandResult removed =
      shell.Run("remove_buffer", {"u_bfree"});
  ASSERT_TRUE(removed.ok) << removed.message;
  EXPECT_NE(removed.payload.find("loads_moved=0"), std::string::npos);
  EXPECT_NE(removed.payload.find("net_removed=none"),
            std::string::npos);
  EXPECT_FALSE(database.HasInstance("u_bfree"));
  EXPECT_EQ(database.NetCount(), 23u);
  const auto input_net = database.NetConnections("n_bfree_in");
  EXPECT_EQ(input_net.size(), 1u);
  EXPECT_TRUE(EcoHasConnection(input_net, "u_src5", "ZN"));
}

TEST(CoreCommands, RemoveBufferClockBuffer) {
  TimingTempDir dir;
  Shell shell;
  LoadEcoFixture(shell, dir);
  // Clock buffers are buffers under the shared definition.
  const CommandResult removed =
      shell.Run("remove_buffer", {"u_clkbuf"});
  ASSERT_TRUE(removed.ok) << removed.message;
  db::OdbDatabase& database = *shell.ctx.timing.odb;
  EXPECT_TRUE(EcoHasConnection(database.NetConnections("n_clk_in"),
                               "u_cl1", "A1"));
  EXPECT_FALSE(database.HasNet("n_clk_out"));
}

TEST(CoreCommands, RemoveBufferFailuresChangeNothing) {
  TimingTempDir dir;
  Shell shell;
  LoadEcoFixture(shell, dir);
  db::OdbDatabase& database = *shell.ctx.timing.odb;
  EXPECT_EQ(shell.Run("remove_buffer", {"nope"}).diag, Diag::kNotFound);
  EXPECT_EQ(shell.Run("remove_buffer", {"u_swap"}).diag,
            Diag::kInvalidArgument);
  EXPECT_EQ(shell.Run("remove_buffer", {"u_ff"}).diag,
            Diag::kInvalidArgument);
  // An inverter is buffer-shaped but not a buffer: removing one
  // would drop an inversion, so the identity rule refuses it.
  const CommandResult inverter = shell.Run("remove_buffer", {"u_ld1"});
  ASSERT_FALSE(inverter.ok);
  EXPECT_EQ(inverter.diag, Diag::kInvalidArgument);
  EXPECT_NE(inverter.message.find("not a buffer"), std::string::npos);
  // A load on the output net that is a top-level port is outside
  // the adapters' surface.
  EXPECT_EQ(shell.Run("remove_buffer", {"u_bport"}).diag,
            Diag::kUnsupportedFeature);
  // Unconnected input with loads on the output: refused, and the
  // loads stay connected to the output net.
  EXPECT_EQ(shell.Run("remove_buffer", {"u_borphan"}).diag,
            Diag::kInvalidArgument);
  EXPECT_TRUE(EcoHasConnection(database.NetConnections("n_borphan_out"),
                               "u_ol1", "A1"));
  EXPECT_EQ(database.InstanceCount(), 36u);
  EXPECT_EQ(database.NetCount(), 23u);
}

// A clean buffer chain on the mock library for the timing
// invalidation test: clock, flop, buffer, flop, output.
const char kEcoChainDef[] = R"DEF(VERSION 5.8 ;
DIVIDERCHAR "/" ;
BUSBITCHARS "[]" ;
DESIGN eco_chain ;
UNITS DISTANCE MICRONS 2000 ;
DIEAREA ( 0 0 ) ( 50000 50000 ) ;
COMPONENTS 3 ;
- u_r1 EM_DFF_X1 + PLACED ( 0 0 ) N ;
- u_buf EM_BUF_X1 + PLACED ( 4000 0 ) N ;
- u_r2 EM_DFF_X1 + PLACED ( 8000 0 ) N ;
END COMPONENTS
PINS 3 ;
- clk + NET clk_n + DIRECTION INPUT + USE SIGNAL + PLACED ( 0 5000 ) N ;
- din + NET d_n + DIRECTION INPUT + USE SIGNAL + PLACED ( 0 6000 ) N ;
- dout + NET q_n + DIRECTION OUTPUT + USE SIGNAL + PLACED ( 50000 5000 ) N ;
END PINS
NETS 5 ;
- clk_n ( PIN clk ) ( u_r1 CK ) ( u_r2 CK ) ;
- d_n ( PIN din ) ( u_r1 D ) ;
- n1 ( u_r1 Q ) ( u_buf A ) ;
- n2 ( u_buf Z ) ( u_r2 D ) ;
- q_n ( u_r2 Q ) ( PIN dout ) ;
END NETS
END DESIGN
)DEF";

TEST(CoreCommands, EcoEditClearsTimingResults) {
  TimingTempDir dir;
  Shell shell;
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(
      shell.Run("read_liberty", {"tt", mock_dir + "/eos_mock.lib"}).ok);
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.tlef"}).ok);
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.lef"}).ok);
  ASSERT_TRUE(
      shell.Run("read_def", {dir.Write("chain.def", kEcoChainDef)}).ok);
  ASSERT_TRUE(shell.Run("read_sdc",
                        {dir.Write("chain.sdc",
                                   "create_clock -name clk -period 10 "
                                   "[get_ports clk]\n")})
                    .ok);
  const CommandResult timed = shell.Run("run_timing");
  ASSERT_TRUE(timed.ok) << timed.message;
  ASSERT_FALSE(shell.ctx.timing.last_results.empty());
  ASSERT_TRUE(shell.Run("timing_summary").ok);
  // Stand-ins for a bottleneck capture's stored paths: a
  // successful edit must clear both lists along with the results,
  // so stale paths can never serve a later report.
  shell.ctx.timing.last_bottleneck_setup_paths.push_back(
      analysis::ScenePathReports{});
  shell.ctx.timing.last_bottleneck_hold_paths.push_back(
      analysis::ScenePathReports{});
  const CommandResult sized =
      shell.Run("size_cell", {"u_buf", "EM_BUF_X4"});
  ASSERT_TRUE(sized.ok) << sized.message;
  EXPECT_TRUE(shell.ctx.timing.last_results.empty());
  EXPECT_TRUE(shell.ctx.timing.last_bottleneck_setup_paths.empty());
  EXPECT_TRUE(shell.ctx.timing.last_bottleneck_hold_paths.empty());
  // The session's SDC wired a clk row into the constraint set
  // (the clock-network unit's read_sdc wiring), so with the
  // results cleared timing_summary answers in clocks-only
  // mode: header with scenes=0 and the clock row, no scene
  // rows. That is the observable that the results are gone;
  // before the wiring it was the "no timing results" failure.
  const CommandResult summary = shell.Run("timing_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find("scenes=0"), std::string::npos);
  EXPECT_EQ(summary.payload.find("\nscene="), std::string::npos);
  EXPECT_NE(summary.payload.find("clock name=clk "), std::string::npos);
  const CommandResult bottleneck = shell.Run("report_bottleneck");
  ASSERT_FALSE(bottleneck.ok);
  EXPECT_NE(bottleneck.message.find("no timing results"),
            std::string::npos);
}

#endif

// swap_cell's pin-direction refusal, on a two-cell embedded
// library: CELLP and CELLQ carry the same pin names with the
// directions flipped, a pair the mock library does not contain
// (its same-name pairs agree on direction). The pin set
// comparison, not the family rule, is what refuses this swap.
const char kDirectionLef[] = R"LEF(VERSION 5.8 ;
BUSBITCHARS "[]" ;
DIVIDERCHAR "/" ;
UNITS
  DATABASE MICRONS 1000 ;
END UNITS
MANUFACTURINGGRID 0.005 ;
SITE core
  CLASS CORE ;
  SIZE 0.46 BY 2.72 ;
END core
LAYER metal1
  TYPE ROUTING ;
  DIRECTION HORIZONTAL ;
  PITCH 0.19 ;
  WIDTH 0.065 ;
END metal1
MACRO CELLP
  CLASS CORE ;
  ORIGIN 0 0 ;
  SIZE 0.46 BY 2.72 ;
  SITE core ;
  PIN A
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END A
  PIN Y
    DIRECTION OUTPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END Y
END CELLP
MACRO CELLQ
  CLASS CORE ;
  ORIGIN 0 0 ;
  SIZE 0.46 BY 2.72 ;
  SITE core ;
  PIN A
    DIRECTION OUTPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END A
  PIN Y
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END Y
END CELLQ
END LIBRARY
)LEF";

const char kDirectionDef[] = R"DEF(VERSION 5.8 ;
DIVIDERCHAR "/" ;
BUSBITCHARS "[]" ;
DESIGN top ;
UNITS DISTANCE MICRONS 1000 ;
DIEAREA ( 0 0 ) ( 10000 10000 ) ;
COMPONENTS 1 ;
- u1 CELLP + PLACED ( 1000 1000 ) N ;
END COMPONENTS
PINS 2 ;
- a + NET na + DIRECTION INPUT + USE SIGNAL + PLACED ( 0 5000 ) N ;
- y + NET ny + DIRECTION OUTPUT + USE SIGNAL + PLACED ( 10000 5000 ) N ;
END PINS
NETS 2 ;
- na ( PIN a ) ( u1 A ) ;
- ny ( u1 Y ) ( PIN y ) ;
END NETS
END DESIGN
)DEF";

TEST(CoreCommands, SwapCellRejectsPinDirectionMismatch) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("read_lef", {dir.Write("cells.lef", kDirectionLef)}).ok);
  const CommandResult loaded =
      shell.Run("read_def", {dir.Write("top.def", kDirectionDef)});
  ASSERT_TRUE(loaded.ok) << loaded.message;
  // Same pin names, flipped directions: the swap would strand
  // every connection's direction, so it is refused.
  const CommandResult result = shell.Run("swap_cell", {"u1", "CELLQ"});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidArgument);
  db::OdbInstanceInfo info;
  ASSERT_TRUE(shell.ctx.timing.odb->FindInstance("u1", &info));
  EXPECT_EQ(info.master, "CELLP");
}

TEST(CoreCommands, WriteDefFailsFastWithoutMappedDesign) {
  TimingTempDir dir;
  Shell shell;
  const CommandResult result =
      shell.Run("write_def",
                {dir.Path("out.def"), "-lef",
                 dir.Write("cells.lef", kBridgeLef), "-tlef",
                 dir.Write("tech.lef", kBridgeTlef)});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no mapped design"),
            std::string::npos);
}

TEST(CoreCommands, WriteDefFailsFastWhenCellHasNoLefMacro) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kSynthMapLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("optloop.v", kBridgeOptloop),
                         "optloop"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok);
  ASSERT_TRUE(shell.Run("synth_map", {"-target", "area"}).ok);
  // The LEF below is kBridgeLef without the BUF macro: the
  // mapped netlist needs BUF, so write_def must name it.
  std::string no_buf = kBridgeLef;
  const std::size_t at = no_buf.find("MACRO BUF\n");
  ASSERT_NE(at, std::string::npos);
  const std::size_t end = no_buf.find("END BUF\n", at);
  ASSERT_NE(end, std::string::npos);
  no_buf.erase(at, end + 8 - at);
  const CommandResult result = shell.Run(
      "write_def",
      {dir.Path("out.def"), "-lef", dir.Write("nobuf.lef", no_buf),
       "-tlef", dir.Write("tech.lef", kBridgeTlef)});
  ASSERT_FALSE(result.ok);
  EXPECT_NE(result.message.find("BUF"), std::string::npos);
}

TEST(CoreCommands, ReadDefFailsFastWithoutLef) {
  TimingTempDir dir;
  Shell shell;
  const CommandResult result =
      shell.Run("read_def", {dir.Path("no_such.def")});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kIoError);
  const CommandResult no_tech =
      shell.Run("read_def", {dir.Write("empty.def", "VERSION 5.8 ;\n")});
  ASSERT_FALSE(no_tech.ok);
  EXPECT_EQ(no_tech.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(no_tech.message.find("read_lef"), std::string::npos);
}

TEST(CoreCommands, ReadLefFailsFastAfterDesignLoaded) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kSynthMapLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("optloop.v", kBridgeOptloop),
                         "optloop"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok);
  ASSERT_TRUE(shell.Run("synth_map", {"-target", "area"}).ok);
  const std::string lef = dir.Write("cells.lef", kBridgeLef);
  const std::string tlef = dir.Write("tech.lef", kBridgeTlef);
  const std::string def_path = dir.Path("optloop.def");
  ASSERT_TRUE(shell.Run("write_def", {def_path, "-lef", lef,
                                      "-tlef", tlef})
                    .ok);
  ASSERT_TRUE(shell.Run("read_lef", {tlef}).ok);
  ASSERT_TRUE(shell.Run("read_lef", {lef}).ok);
  ASSERT_TRUE(shell.Run("read_def", {def_path}).ok);
  const CommandResult again = shell.Run("read_lef", {lef});
  ASSERT_FALSE(again.ok);
  EXPECT_EQ(again.diag, Diag::kInvalidState);
  EXPECT_NE(again.message.find("design already loaded"),
            std::string::npos);
  const CommandResult def_again = shell.Run("read_def", {def_path});
  ASSERT_FALSE(def_again.ok);
  EXPECT_EQ(def_again.diag, Diag::kInvalidState);
}

TEST(CoreCommands, WriteDefRejectsBadOptions) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kSynthMapLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("optloop.v", kBridgeOptloop),
                         "optloop"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok);
  ASSERT_TRUE(shell.Run("synth_map", {"-target", "area"}).ok);
  const std::string lef = dir.Write("cells.lef", kBridgeLef);
  const std::string tlef = dir.Write("tech.lef", kBridgeTlef);
  const std::string def_path = dir.Path("out.def");
  const CommandResult unknown = shell.Run(
      "write_def", {def_path, "-lef", lef, "-tlef", tlef, "-bogus"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kInvalidArgument);
  const CommandResult dup_lef = shell.Run(
      "write_def",
      {def_path, "-lef", lef, "-lef", lef, "-tlef", tlef});
  ASSERT_FALSE(dup_lef.ok);
  EXPECT_EQ(dup_lef.diag, Diag::kInvalidArgument);
  const CommandResult no_tlef =
      shell.Run("write_def", {def_path, "-lef", lef});
  ASSERT_FALSE(no_tlef.ok);
  EXPECT_EQ(no_tlef.diag, Diag::kInvalidArgument);
  const CommandResult bad_area = shell.Run(
      "write_def",
      {def_path, "-lef", lef, "-tlef", tlef, "-die_area", "0", "0",
       "wide", "5000"});
  ASSERT_FALSE(bad_area.ok);
  EXPECT_EQ(bad_area.diag, Diag::kInvalidArgument);
  const CommandResult empty_area = shell.Run(
      "write_def",
      {def_path, "-lef", lef, "-tlef", tlef, "-die_area", "0", "0",
       "0", "5000"});
  ASSERT_FALSE(empty_area.ok);
  EXPECT_NE(empty_area.message.find("non-empty"),
            std::string::npos);
}

// Runs the optloop flow through synth_map, then replaces the
// mapped Verilog file synth_map wrote with the given text, so
// write_def reads the fixture through a real session. The
// fixture's top module must be named optloop, the session
// top, and its gates must be cells of kSynthMapLiberty.
static void StageMappedFixture(Shell& shell, TimingTempDir& dir,
                               const std::string& text) {
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kSynthMapLiberty)})
                  .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("optloop.v", kBridgeOptloop),
                         "optloop"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok);
  ASSERT_TRUE(shell.Run("synth_map", {"-target", "area"}).ok);
  std::ofstream out(shell.ctx.synth.mapped_verilog, std::ios::trunc);
  out << text;
  out.flush();
  ASSERT_TRUE(out.good());
}

// The mapped-netlist bridge: one hand-written Yosys-format
// file exercising each measured construct (block comment
// header, ranged declarations, the port-plus-wire double
// declaration, a bit-select gate connection, a part-select
// free alias through assigns, a whole-bus submodule port
// connection, alias assigns in both directions, a per-bit
// concatenation assign, and a third module nothing
// instantiates), checked against the hand-computed
// flattening. In the leaf, q[3] aliases data[3], q[2]
// aliases n[0], q[1] aliases data[1], q[0] is buffered from
// the AND of the two inverted low data bits; at the top the
// leaf's data port is the whole bus d and its q port is the
// whole bus y, so the alias groups take the output port
// names (y[3] is driven by the top's u_b3, y[1] by u_i1,
// y[2] by the leaf's u_inv0).
TEST(CoreCommands, WriteDefYosysFixtureShapes) {
  TimingTempDir dir;
  Shell shell;
  StageMappedFixture(shell, dir, R"V(/* Generated by Yosys 0.70 (fixture) */
module leaf(data, q);
  input [3:0] data;
  wire [3:0] data;
  output [3:0] q;
  wire [3:0] q;
  wire [1:0] n;
  wire c;
  INV u_inv0 (
    .A(data[0]),
    .Y(n[0])
  );
  INV u_inv1 (
    .A(data[1]),
    .Y(n[1])
  );
  AND2 u_and (
    .A(n[0]),
    .B(n[1]),
    .Y(c)
  );
  BUF u_buf (
    .A(c),
    .Y(q[0])
  );
  assign q[3:2] = { data[3], n[0] };
  assign q[1] = data[1];
endmodule
module unused(a, y);
  input a;
  wire a;
  output y;
  wire y;
  INV u_never (
    .A(a),
    .Y(y)
  );
endmodule
module optloop(a, b, y);
  input a;
  wire a;
  input b;
  wire b;
  output [3:0] y;
  wire [3:0] y;
  wire [3:0] d;
  leaf u_leaf (
    .data(d),
    .q(y)
  );
  AND2 u_a0 (
    .A(a),
    .B(b),
    .Y(d[0])
  );
  INV u_i1 (
    .A(a),
    .Y(d[1])
  );
  BUF u_b2 (
    .A(b),
    .Y(d[2])
  );
  BUF u_b3 (
    .A(a),
    .Y(d[3])
  );
endmodule
)V");
  const std::string lef = dir.Write("cells.lef", kBridgeLef);
  const std::string tlef = dir.Write("tech.lef", kBridgeTlef);
  const std::string def_path = dir.Path("optloop.def");
  const CommandResult def =
      shell.Run("write_def", {def_path, "-lef", lef, "-tlef", tlef});
  ASSERT_TRUE(def.ok) << def.message;
  EXPECT_NE(def.payload.find("cells=8"), std::string::npos);
  EXPECT_NE(def.payload.find("types=AND2:2,BUF:3,INV:3"),
            std::string::npos);
  EXPECT_NE(def.payload.find("pins=6"), std::string::npos);
  std::ifstream def_in(def_path);
  std::stringstream def_text;
  def_text << def_in.rdbuf();
  const std::string text = def_text.str();
  EXPECT_NE(text.find("COMPONENTS 8 ;"), std::string::npos);
  EXPECT_NE(text.find("- u_leaf/u_inv0 INV ;"), std::string::npos);
  EXPECT_NE(text.find("- u_leaf/u_and AND2 ;"), std::string::npos);
  EXPECT_EQ(text.find("u_never"), std::string::npos);
  EXPECT_NE(text.find("- d[0] ( u_a0 Y ) ( u_leaf/u_inv0 A ) "
                      "+ USE SIGNAL ;"),
            std::string::npos);
  EXPECT_NE(text.find("- y[1] ( u_i1 Y ) ( u_leaf/u_inv1 A ) "
                      "( PIN y[1] ) + USE SIGNAL ;"),
            std::string::npos);
  EXPECT_NE(text.find("- y[2] ( u_leaf/u_inv0 Y ) "
                      "( u_leaf/u_and A ) ( PIN y[2] ) "
                      "+ USE SIGNAL ;"),
            std::string::npos);
  EXPECT_NE(text.find("- y[3] ( u_b3 Y ) ( PIN y[3] ) "
                      "+ USE SIGNAL ;"),
            std::string::npos);
  ASSERT_TRUE(shell.Run("read_lef", {tlef}).ok);
  ASSERT_TRUE(shell.Run("read_lef", {lef}).ok);
  ASSERT_TRUE(shell.Run("read_def", {def_path}).ok);
  db::OdbInstanceInfo info;
  ASSERT_TRUE(
      shell.ctx.timing.odb->FindInstance("u_leaf/u_and", &info));
  EXPECT_EQ(info.master, "AND2");
}

// A constant assign whose net feeds nothing is dropped with
// its wire: write_def succeeds and the net is absent.
TEST(CoreCommands, WriteDefYosysDeadConstantDropped) {
  TimingTempDir dir;
  Shell shell;
  StageMappedFixture(shell, dir, R"V(module optloop(a, y);
  input a;
  wire a;
  output y;
  wire y;
  wire dead;
  wire [3:0] deadbus;
  BUF u_buf (
    .A(a),
    .Y(y)
  );
  assign dead = 1'b0;
  assign deadbus = 4'h0;
endmodule
)V");
  const std::string def_path = dir.Path("optloop.def");
  const CommandResult def = shell.Run(
      "write_def",
      {def_path, "-lef", dir.Write("cells.lef", kBridgeLef),
       "-tlef", dir.Write("tech.lef", kBridgeTlef)});
  ASSERT_TRUE(def.ok) << def.message;
  EXPECT_NE(def.payload.find("cells=1"), std::string::npos);
  std::ifstream def_in(def_path);
  std::stringstream def_text;
  def_text << def_in.rdbuf();
  EXPECT_EQ(def_text.str().find("dead"), std::string::npos);
}

// A constant assign feeding a gate input pin is a live
// constant: refused, naming the net, with the tie-off text.
TEST(CoreCommands, WriteDefRejectsLiveConstant) {
  TimingTempDir dir;
  Shell shell;
  StageMappedFixture(shell, dir, R"V(module optloop(a, y);
  input a;
  wire a;
  output y;
  wire y;
  wire n;
  AND2 u_and (
    .A(a),
    .B(n),
    .Y(y)
  );
  assign n = 1'b1;
endmodule
)V");
  const CommandResult result = shell.Run(
      "write_def",
      {dir.Path("optloop.def"), "-lef",
       dir.Write("cells.lef", kBridgeLef), "-tlef",
       dir.Write("tech.lef", kBridgeTlef)});
  ASSERT_FALSE(result.ok);
  EXPECT_NE(result.message.find("net 'n'"), std::string::npos);
  EXPECT_NE(result.message.find("tie constants off in the RTL"),
            std::string::npos);
}

// A gate pin tied to a concatenation is refused, naming the
// gate: the bridge takes one scalar net per gate pin.
TEST(CoreCommands, WriteDefRejectsGatePinConcat) {
  TimingTempDir dir;
  Shell shell;
  StageMappedFixture(shell, dir, R"V(module optloop(a, b, y);
  input a;
  wire a;
  input b;
  wire b;
  output y;
  wire y;
  AND2 u_and (
    .A({a, b}),
    .B(a),
    .Y(y)
  );
endmodule
)V");
  const CommandResult result = shell.Run(
      "write_def",
      {dir.Path("optloop.def"), "-lef",
       dir.Write("cells.lef", kBridgeLef), "-tlef",
       dir.Write("tech.lef", kBridgeTlef)});
  ASSERT_FALSE(result.ok);
  EXPECT_NE(result.message.find("gate 'u_and'"), std::string::npos);
  EXPECT_NE(result.message.find("one scalar net per gate pin"),
            std::string::npos);
}

// Two modules instantiating each other are refused, naming
// the cycle: the flattener recurses, so the cycle is caught
// at parse time, not by stack depth.
TEST(CoreCommands, WriteDefRejectsModuleCycle) {
  TimingTempDir dir;
  Shell shell;
  StageMappedFixture(shell, dir, R"V(module moda(x, y);
  input x;
  wire x;
  output y;
  wire y;
  modb u_b (
    .x(x),
    .y(y)
  );
endmodule
module modb(x, y);
  input x;
  wire x;
  output y;
  wire y;
  moda u_a (
    .x(x),
    .y(y)
  );
endmodule
module optloop(a, y);
  input a;
  wire a;
  output y;
  wire y;
  moda u_m (
    .x(a),
    .y(y)
  );
endmodule
)V");
  const CommandResult result = shell.Run(
      "write_def",
      {dir.Path("optloop.def"), "-lef",
       dir.Write("cells.lef", kBridgeLef), "-tlef",
       dir.Write("tech.lef", kBridgeTlef)});
  ASSERT_FALSE(result.ok);
  EXPECT_NE(result.message.find("instantiation cycle"),
            std::string::npos);
  EXPECT_NE(result.message.find("moda"), std::string::npos);
  EXPECT_NE(result.message.find("modb"), std::string::npos);
}

// One wire declared with two different ranges is refused,
// naming the wire: the port-plus-wire double declaration
// merges only when the declarations agree.
TEST(CoreCommands, WriteDefRejectsConflictingDeclaration) {
  TimingTempDir dir;
  Shell shell;
  StageMappedFixture(shell, dir, R"V(module optloop(a, y);
  input a;
  wire a;
  output y;
  wire y;
  wire [3:0] w;
  wire [7:0] w;
  BUF u_buf (
    .A(a),
    .Y(y)
  );
endmodule
)V");
  const CommandResult result = shell.Run(
      "write_def",
      {dir.Path("optloop.def"), "-lef",
       dir.Write("cells.lef", kBridgeLef), "-tlef",
       dir.Write("tech.lef", kBridgeTlef)});
  ASSERT_FALSE(result.ok);
  EXPECT_NE(result.message.find("conflicting declarations of "
                                "net 'w'"),
            std::string::npos);
}

// An instantiation whose type is neither a library cell nor
// a module in the file is refused as an unexpected
// statement, as before the bridge unit.
TEST(CoreCommands, WriteDefRejectsUnknownInstantiation) {
  TimingTempDir dir;
  Shell shell;
  StageMappedFixture(shell, dir, R"V(module optloop(a, y);
  input a;
  wire a;
  output y;
  wire y;
  WIDGET u_w (
    .A(a),
    .Y(y)
  );
endmodule
)V");
  const CommandResult result = shell.Run(
      "write_def",
      {dir.Path("optloop.def"), "-lef",
       dir.Write("cells.lef", kBridgeLef), "-tlef",
       dir.Write("tech.lef", kBridgeTlef)});
  ASSERT_FALSE(result.ok);
  EXPECT_NE(result.message.find("unexpected statement 'WIDGET'"),
            std::string::npos);
}

// A file whose named top module is absent is refused,
// naming the session top the reader rooted at.
TEST(CoreCommands, WriteDefRejectsMissingTop) {
  TimingTempDir dir;
  Shell shell;
  StageMappedFixture(shell, dir, R"V(module other(a, y);
  input a;
  wire a;
  output y;
  wire y;
  BUF u_buf (
    .A(a),
    .Y(y)
  );
endmodule
)V");
  const CommandResult result = shell.Run(
      "write_def",
      {dir.Path("optloop.def"), "-lef",
       dir.Write("cells.lef", kBridgeLef), "-tlef",
       dir.Write("tech.lef", kBridgeTlef)});
  ASSERT_FALSE(result.ok);
  EXPECT_NE(result.message.find("no module named 'optloop'"),
            std::string::npos);
}

TEST(CoreCommands, FloorplanRejectsBadOptions) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kTimingDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);

  const CommandResult unknown = shell.Run("floorplan", {"-bogus"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kInvalidArgument);
  const CommandResult duplicate =
      shell.Run("floorplan", {"-site", "core", "-site", "core"});
  ASSERT_FALSE(duplicate.ok);
  const CommandResult missing =
      shell.Run("floorplan", {"-die_area", "0", "0"});
  ASSERT_FALSE(missing.ok);
  const CommandResult not_a_number = shell.Run(
      "floorplan", {"-die_area", "0", "0", "wide", "10000"});
  ASSERT_FALSE(not_a_number.ok);
  const CommandResult unknown_site =
      shell.Run("floorplan", {"-site", "no_such_site"});
  ASSERT_FALSE(unknown_site.ok);
  EXPECT_NE(unknown_site.message.find("unknown site"), std::string::npos);
}

// P2: eos::place runs global then detailed placement on the
// floorplanned imported design, reports placed/total/hpwl/overlaps,
// and states placed STA unavailability when no timing session is
// configured. It fails fast on an un-floorplanned design, on bad
// options, and on missing session state. The DEF is the same
// PORT-carrying fixture as the floorplan tests.
TEST(CoreCommands, PlaceRunsOnFloorplannedDesign) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());

  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);
  const CommandResult result = shell.Run("place", {});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("placed=2"), std::string::npos);
  EXPECT_NE(result.payload.find("total=2"), std::string::npos);
  EXPECT_NE(result.payload.find("overlaps=0"), std::string::npos);
  EXPECT_NE(result.payload.find("hpwl="), std::string::npos);
  // No timing session is configured, so the payload states
  // unavailability with the reason instead of inventing a slack.
  EXPECT_NE(result.payload.find("sta_slack_ns=unavailable"),
            std::string::npos);
  // A second place in the same session succeeds (the runner clears
  // its STA session before returning).
  const CommandResult again = shell.Run("place", {});
  ASSERT_TRUE(again.ok) << again.message;
}

TEST(CoreCommands, PlaceFailsFastWithoutTechnology) {
  Shell shell;
  const CommandResult result = shell.Run("place", {});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no technology data"), std::string::npos);
}

TEST(CoreCommands, PlaceFailsFastWithoutMappedDesign) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  Shell shell;
  shell.ctx.timing.odb = std::move(database);
  const CommandResult result = shell.Run("place", {});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kUnclosedDesign);
  EXPECT_NE(result.message.find("no mapped design"), std::string::npos);
}

TEST(CoreCommands, PlaceFailsFastOnUnfloorplannedDesign) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  // No floorplan run: the design has no rows.
  const CommandResult result = shell.Run("place", {});
  ASSERT_FALSE(result.ok);
  EXPECT_NE(result.message.find("floorplan"), std::string::npos);
}

TEST(CoreCommands, PlaceRejectsBadOptions) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);

  const CommandResult unknown = shell.Run("place", {"-bogus"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kInvalidArgument);
  const CommandResult duplicate =
      shell.Run("place", {"-timing_driven", "-timing_driven"});
  ASSERT_FALSE(duplicate.ok);
  EXPECT_EQ(duplicate.diag, Diag::kInvalidArgument);
}

TEST(CoreCommands, PlaceTimingDrivenWithoutLibertyFailsFast) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);
  // Timing-driven placement needs a Liberty-loaded STA session;
  // this session has none, so it fails fast instead of silently
  // running untimed placement.
  const CommandResult result = shell.Run("place", {"-timing_driven"});
  ASSERT_FALSE(result.ok);
  EXPECT_NE(result.message.find("Liberty"), std::string::npos);
}

// F4: the place_summary query over the placed imported
// design: the header carries the die and core rectangles and
// the counts from the place record, one "inst" line per placed
// instance with its master size, and no slack line when no
// timing was configured. The HPWL matches the place payload's
// own number, so the query and the engine agree on the source.
TEST(CoreCommands, PlaceSummaryReadsPlacedDesign) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());

  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(shell.Run(
                  "floorplan",
                  {"-die_area", "0", "0", "10000", "10000", "-core_area",
                   "0", "0", "10000", "10000", "-site", "core"})
                  .ok);
  const CommandResult placed = shell.Run("place", {});
  ASSERT_TRUE(placed.ok) << placed.message;
  const CommandResult summary = shell.Run("place_summary", {});
  ASSERT_TRUE(summary.ok) << summary.message;
  // The die is the requested die. The core is the extent the
  // rows cover, not the requested core: 21 sites of 460 DBU
  // wide and 3 rows of 2720 DBU tall, so 9660 by 8160.
  EXPECT_NE(summary.payload.find(
                "placement die=0,0,10000,10000 core=0,0,9660,8160 "
                "placed=2 total=2"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("overlaps=0"), std::string::npos);
  const auto hpwl = [](const std::string& payload) {
    const std::size_t at = payload.find("hpwl=");
    if (at == std::string::npos) return std::string();
    const std::size_t start = at + std::string("hpwl=").size();
    const std::size_t end = payload.find(' ', start);
    return payload.substr(start, end - start);
  };
  ASSERT_FALSE(hpwl(placed.payload).empty());
  EXPECT_NE(summary.payload.find("hpwl=" + hpwl(placed.payload)),
            std::string::npos);
  // One inst line per placed instance, with the master size
  // from the LEF macro (BUFX2 is 0.46 by 2.72 microns, so 460
  // by 2720 database units).
  EXPECT_NE(summary.payload.find("inst name=u1 master=BUFX2"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("inst name=u2 master=BUFX2"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("w=460 h=2720"), std::string::npos);
  // No timing was configured, so the summary carries no slack
  // line instead of inventing one.
  EXPECT_EQ(summary.payload.find("slack "), std::string::npos);
}

// F4: place_summary carries one slack line per scene the place
// run measured post-place slack for, with the same number the
// place payload reported. The fixture path is in1 through two
// 0.3 ns buffers to out1 against a 10 ns virtual clock with
// 1 ns of input and output delay each, so the slack is
// positive; the test asserts the line and its sign, not the
// exact value, so estimated wire delay never makes it brittle.
TEST(CoreCommands, PlaceSummaryReportsPostPlaceSlack) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());

  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(shell.Run(
                  "read_liberty",
                  {"tt", dir.Write("cells.lib", kPlaceLiberty)})
                  .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kPlaceSdc)}).ok);
  ASSERT_TRUE(shell.Run("create_scenario",
                        {"func_tt", "func", "tt", "estimate"})
                  .ok);
  ASSERT_TRUE(shell.Run(
                  "floorplan",
                  {"-die_area", "0", "0", "10000", "10000", "-core_area",
                   "0", "0", "10000", "10000", "-site", "core"})
                  .ok);
  const CommandResult placed = shell.Run("place", {});
  ASSERT_TRUE(placed.ok) << placed.message;
  EXPECT_EQ(placed.payload.find("sta_slack_ns=unavailable"),
            std::string::npos);
  const CommandResult summary = shell.Run("place_summary", {});
  ASSERT_TRUE(summary.ok) << summary.message;
  const std::size_t at =
      summary.payload.find("slack scene=func_tt worst_slack_ns=");
  ASSERT_NE(at, std::string::npos);
  const std::size_t start =
      at + std::string("slack scene=func_tt worst_slack_ns=").size();
  const double slack =
      std::stod(summary.payload.substr(start));
  EXPECT_GT(slack, 0.0);
}

// F4: place_summary fails fast before any place runs, with the
// same preconditions as place itself.
TEST(CoreCommands, PlaceSummaryFailsFastWithoutPlacement) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());

  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);
  const CommandResult result = shell.Run("place_summary", {});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no placement"), std::string::npos);
}

TEST(CoreCommands, PlaceSummaryFailsFastWithoutTechnology) {
  Shell shell;
  const CommandResult result = shell.Run("place_summary", {});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no technology data"), std::string::npos);
}

TEST(CoreCommands, PlaceSummaryFailsFastWithoutMappedDesign) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  Shell shell;
  shell.ctx.timing.odb = std::move(database);
  const CommandResult result = shell.Run("place_summary", {});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kUnclosedDesign);
  EXPECT_NE(result.message.find("no mapped design"), std::string::npos);
}

TEST(CoreCommands, PlaceSummaryRejectsBadOptions) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);
  ASSERT_TRUE(shell.Run("place", {}).ok);

  const CommandResult result = shell.Run("place_summary", {"-bogus"});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidArgument);
}

// P3: eos::cts option parsing and session preconditions. The
// engine run itself is covered by the pd.cts unit tests; these
// tests pin the command layer: unknown and duplicate options,
// the required -clock, and the fail-fast order (technology,
// mapped design, Liberty) before any engine runs.
TEST(CoreCommands, CtsRejectsBadOptions) {
  Shell shell;
  const CommandResult unknown = shell.Run("cts", {"-bogus"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kInvalidArgument);
  EXPECT_NE(unknown.message.find("unknown cts option"),
            std::string::npos);
  const CommandResult duplicate =
      shell.Run("cts", {"-clock", "clk", "-clock", "clk"});
  ASSERT_FALSE(duplicate.ok);
  EXPECT_EQ(duplicate.diag, Diag::kInvalidArgument);
  EXPECT_NE(duplicate.message.find("given twice"), std::string::npos);
  const CommandResult missing_value = shell.Run("cts", {"-clock"});
  ASSERT_FALSE(missing_value.ok);
  EXPECT_EQ(missing_value.diag, Diag::kInvalidArgument);
  const CommandResult no_clock = shell.Run("cts", {});
  ASSERT_FALSE(no_clock.ok);
  EXPECT_EQ(no_clock.diag, Diag::kInvalidArgument);
  EXPECT_NE(no_clock.message.find("needs a clock net"),
            std::string::npos);
}

TEST(CoreCommands, CtsFailsFastWithoutTechnology) {
  Shell shell;
  const CommandResult result = shell.Run("cts", {"-clock", "clk"});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no technology data"), std::string::npos);
}

TEST(CoreCommands, CtsFailsFastWithoutLiberty) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  // No read_liberty in this session, so cts fails fast before
  // any engine runs.
  const CommandResult result = shell.Run("cts", {"-clock", "clk"});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no Liberty loaded"), std::string::npos);
}

// P4/P5: eos::route runs global plus detailed routing on the
// floorplanned and placed imported design, reports
// routed/total/guides/overflow plus the per-layer congestion
// entries, the detailed violation count, and the loop iterations
// against the bound, and states routed STA unavailability when no
// timing session is configured. The engine run itself is covered
// by the pd.route unit tests; these tests pin the command layer:
// the happy path, unknown and duplicate options, non-integer
// layers, and the fail-fast order (technology, mapped design)
// before any engine runs. The DEF is the same PORT-carrying
// fixture as the floorplan tests.
TEST(CoreCommands, RouteRunsOnPlacedDesign) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kRouteLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(
      shell.Run("read_liberty",
                {"tt", dir.Write("cells.lib", kTimingLiberty)}).ok);
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);
  ASSERT_TRUE(shell.Run("place", {}).ok);
  const CommandResult result = shell.Run("route", {});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("routed=3"), std::string::npos);
  EXPECT_NE(result.payload.find("total=3"), std::string::npos);
  EXPECT_NE(result.payload.find("guides="), std::string::npos);
  EXPECT_NE(result.payload.find("overflow=0"), std::string::npos);
  EXPECT_NE(result.payload.find("layer_1="), std::string::npos);
  EXPECT_NE(result.payload.find("layer_2="), std::string::npos);
  EXPECT_NE(result.payload.find("violations="), std::string::npos);
  EXPECT_NE(result.payload.find("detailed_iterations="),
            std::string::npos);
  EXPECT_NE(result.payload.find("detailed_bound=64"), std::string::npos);
  EXPECT_NE(result.payload.find("stopped_at_bound="), std::string::npos);
  EXPECT_NE(result.payload.find("liberty_corner=tt"), std::string::npos);
  // No timing session is configured, so the payload states
  // unavailability with the reason instead of inventing a slack.
  EXPECT_NE(result.payload.find("sta_slack_ns=unavailable"),
            std::string::npos);
  // A second route in the same session succeeds (the runner
  // clears its STA session before returning).
  const CommandResult again = shell.Run("route", {});
  ASSERT_TRUE(again.ok) << again.message;
}

TEST(CoreCommands, RouteRejectsBadOptions) {
  Shell shell;
  const CommandResult unknown = shell.Run("route", {"-bogus"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kInvalidArgument);
  EXPECT_NE(unknown.message.find("unknown route option"),
            std::string::npos);
  const CommandResult duplicate =
      shell.Run("route", {"-min_layer", "1", "-min_layer", "1"});
  ASSERT_FALSE(duplicate.ok);
  EXPECT_EQ(duplicate.diag, Diag::kInvalidArgument);
  EXPECT_NE(duplicate.message.find("given twice"), std::string::npos);
  const CommandResult missing_value = shell.Run("route", {"-max_layer"});
  ASSERT_FALSE(missing_value.ok);
  EXPECT_EQ(missing_value.diag, Diag::kInvalidArgument);
  const CommandResult not_a_number =
      shell.Run("route", {"-min_layer", "wide"});
  ASSERT_FALSE(not_a_number.ok);
  EXPECT_EQ(not_a_number.diag, Diag::kInvalidArgument);
}

TEST(CoreCommands, ExtractParasiticsRejectsBadArguments) {
  // Argument shape is validated before any session state is
  // touched, so these run on an empty context.
  Shell shell;
  const CommandResult no_args = shell.Run("extract_parasitics", {});
  ASSERT_FALSE(no_args.ok);
  EXPECT_EQ(no_args.diag, Diag::kInvalidArgument);
  EXPECT_NE(no_args.message.find("usage"), std::string::npos);
  const CommandResult two_positional =
      shell.Run("extract_parasitics", {"a.spef", "b.spef"});
  ASSERT_FALSE(two_positional.ok);
  EXPECT_EQ(two_positional.diag, Diag::kInvalidArgument);
  const CommandResult unknown =
      shell.Run("extract_parasitics", {"a.spef", "-bogus"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kInvalidArgument);
  EXPECT_NE(unknown.message.find("unknown extract_parasitics option"),
            std::string::npos);
  const CommandResult duplicate = shell.Run(
      "extract_parasitics", {"a.spef", "-model", "m.rules", "-model",
                             "m.rules"});
  ASSERT_FALSE(duplicate.ok);
  EXPECT_EQ(duplicate.diag, Diag::kInvalidArgument);
  EXPECT_NE(duplicate.message.find("given twice"), std::string::npos);
  const CommandResult missing_value =
      shell.Run("extract_parasitics", {"a.spef", "-model"});
  ASSERT_FALSE(missing_value.ok);
  EXPECT_EQ(missing_value.diag, Diag::kInvalidArgument);
  EXPECT_NE(missing_value.message.find("needs a value"),
            std::string::npos);
  const CommandResult missing_model =
      shell.Run("extract_parasitics", {"a.spef"});
  ASSERT_FALSE(missing_model.ok);
  EXPECT_EQ(missing_model.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(missing_model.message.find("-model"), std::string::npos);
}

TEST(CoreCommands, RouteAcceptsDetailedOptions) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kRouteLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(
      shell.Run("read_liberty",
                {"tt", dir.Write("cells.lib", kTimingLiberty)}).ok);
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);
  ASSERT_TRUE(shell.Run("place", {}).ok);
  const CommandResult result = shell.Run(
      "route", {"-max_iterations", "1", "-bottom_layer", "metal1",
                "-top_layer", "metal2"});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("detailed_bound=1"), std::string::npos);
  EXPECT_NE(result.payload.find("detailed_iterations=1"),
            std::string::npos);
  EXPECT_NE(result.payload.find("violations="), std::string::npos);
  // Duplicate and non-integer detailed options fail at the
  // command layer, before any engine runs.
  const CommandResult duplicate = shell.Run(
      "route", {"-max_iterations", "1", "-max_iterations", "2"});
  ASSERT_FALSE(duplicate.ok);
  EXPECT_EQ(duplicate.diag, Diag::kInvalidArgument);
  const CommandResult not_a_number =
      shell.Run("route", {"-max_iterations", "many"});
  ASSERT_FALSE(not_a_number.ok);
  EXPECT_EQ(not_a_number.diag, Diag::kInvalidArgument);
}

TEST(CoreCommands, RouteRejectsZeroIterations) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kRouteLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(
      shell.Run("read_liberty",
                {"tt", dir.Write("cells.lib", kTimingLiberty)}).ok);
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);
  ASSERT_TRUE(shell.Run("place", {}).ok);
  const CommandResult result =
      shell.Run("route", {"-max_iterations", "0"});
  ASSERT_FALSE(result.ok);
}

TEST(CoreCommands, RouteFailsFastWithoutLiberty) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kTimingLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);
  ASSERT_TRUE(shell.Run("place", {}).ok);
  // No read_liberty in this session, so route fails fast before
  // any engine runs.
  const CommandResult result = shell.Run("route", {});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no Liberty loaded"), std::string::npos);
}

TEST(CoreCommands, RouteFailsFastWithoutTechnology) {
  Shell shell;
  const CommandResult result = shell.Run("route", {});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no technology data"), std::string::npos);
}

// S6 backfill: HasDesign mirrors the project's design state.
TEST(CommandContext, HasDesignTracksCreateDesign) {
  Shell shell;
  EXPECT_FALSE(shell.ctx.HasDesign());
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  EXPECT_TRUE(shell.ctx.HasDesign());
}

// P7: eos::finish runs filler insertion on the routed design and
// eos::write_gds streams it out, with the finish-before-write
// ordering enforced at the command layer. The engine run itself is
// covered by the pd.finish unit tests; these tests pin the command
// layer: the happy path, the write-before-finish failure, and the
// argument-shape failures on an empty context.
TEST(CoreCommands, FinishAndWriteGdsRunOnRoutedDesign) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kFinishLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(
      shell.Run("read_liberty",
                {"tt", dir.Write("cells.lib", kTimingLiberty)}).ok);
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);
  ASSERT_TRUE(shell.Run("place", {}).ok);
  ASSERT_TRUE(shell.Run("route", {}).ok);
  // Stream-out before finish fails fast with the finish message.
  const CommandResult early =
      shell.Run("write_gds", {dir.Path("early.gds")});
  ASSERT_FALSE(early.ok);
  EXPECT_NE(early.message.find("finish has not run"),
            std::string::npos);
  const CommandResult finished = shell.Run("finish", {});
  ASSERT_TRUE(finished.ok) << finished.message;
  EXPECT_NE(finished.payload.find("fillers="), std::string::npos);
  EXPECT_NE(finished.payload.find("pdn=false"), std::string::npos);
  const CommandResult written =
      shell.Run("write_gds", {dir.Path("top.gds")});
  ASSERT_TRUE(written.ok) << written.message;
  EXPECT_NE(written.payload.find("gds="), std::string::npos);
  EXPECT_NE(written.payload.find("size="), std::string::npos);
  EXPECT_NE(written.payload.find("instances="), std::string::npos);
  EXPECT_NE(written.payload.find("structures="), std::string::npos);
}

TEST(CoreCommands, FinishRejectsBadOptions) {
  Shell shell;
  const CommandResult unknown = shell.Run("finish", {"-bogus"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kInvalidArgument);
  EXPECT_NE(unknown.message.find("unknown finish option"),
            std::string::npos);
  const CommandResult duplicate = shell.Run("finish", {"-pdn", "-pdn"});
  ASSERT_FALSE(duplicate.ok);
  EXPECT_EQ(duplicate.diag, Diag::kInvalidArgument);
  EXPECT_NE(duplicate.message.find("given twice"), std::string::npos);
  const CommandResult missing_value =
      shell.Run("finish", {"-fill_config"});
  ASSERT_FALSE(missing_value.ok);
  EXPECT_EQ(missing_value.diag, Diag::kInvalidArgument);
  EXPECT_NE(missing_value.message.find("needs a value"),
            std::string::npos);
  const CommandResult positional =
      shell.Run("finish", {"stray"});
  ASSERT_FALSE(positional.ok);
  EXPECT_EQ(positional.diag, Diag::kInvalidArgument);
  EXPECT_NE(positional.message.find("usage"), std::string::npos);
}

TEST(CoreCommands, WriteGdsRejectsBadArguments) {
  Shell shell;
  const CommandResult no_args = shell.Run("write_gds", {});
  ASSERT_FALSE(no_args.ok);
  EXPECT_EQ(no_args.diag, Diag::kInvalidArgument);
  EXPECT_NE(no_args.message.find("usage"), std::string::npos);
  const CommandResult two_positional =
      shell.Run("write_gds", {"a.gds", "b.gds"});
  ASSERT_FALSE(two_positional.ok);
  EXPECT_EQ(two_positional.diag, Diag::kInvalidArgument);
  EXPECT_NE(two_positional.message.find("usage"), std::string::npos);
  const CommandResult unknown =
      shell.Run("write_gds", {"-bogus"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kInvalidArgument);
  EXPECT_NE(unknown.message.find("unknown write_gds option"),
            std::string::npos);
}

TEST(CoreCommands, SynthStatsFailsFastWhenNotElaborated) {
  Shell shell;
  const CommandResult fresh = shell.Run("synth_stats");
  EXPECT_FALSE(fresh.ok);
  EXPECT_EQ(fresh.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(fresh.message.find("no elaborated design: eos::elaborate first"),
            std::string::npos);
  TimingTempDir dir;
  Shell parsed;
  ASSERT_TRUE(parsed
                  .Run("read_verilog",
                       {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"})
                  .ok);
  const CommandResult unelaborated = parsed.Run("synth_stats");
  EXPECT_FALSE(unelaborated.ok);
  EXPECT_EQ(unelaborated.diag, Diag::kInvalidConfiguration);
}

TEST(CoreCommands, SynthStatsRejectsBadArguments) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell
                  .Run("read_verilog",
                       {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult extra = shell.Run("synth_stats", {"optloop"});
  EXPECT_FALSE(extra.ok);
  EXPECT_EQ(extra.diag, Diag::kInvalidArgument);
}

// The stats for the flat optloop, from the live elaborated
// design: six $and gates in two unshared chains of three, no
// sequential cells. The wires count is the live engine's own
// number, pinned from a run of this test, not derived by hand:
// the elaborated design's wire set includes the internal chain
// wires plus the ports.
TEST(CoreCommands, SynthStatsFlatReportsExactPayload) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell
                  .Run("read_verilog",
                       {dir.Write("optloop.v", kSynthOptLoopDemo), "optloop"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult stats = shell.Run("synth_stats");
  ASSERT_TRUE(stats.ok) << stats.message;
  EXPECT_EQ(stats.payload,
            "module=optloop\n"
            "cells=6 wires=10 depth=3 sequential=0\n"
            "type $and 6\n");
}

// After synth_generic the live design is the generic netlist,
// so synth_stats reports the generic result: three $and gates
// at depth 2, the shared product folded away.
TEST(CoreCommands, SynthStatsAfterGenericReportsGenericNetlist) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell
                  .Run("read_verilog",
                       {dir.Write("optloop.v", kSynthOptLoopDemo), "optloop"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok);
  const CommandResult stats = shell.Run("synth_stats");
  ASSERT_TRUE(stats.ok) << stats.message;
  EXPECT_NE(stats.payload.find("module=optloop"), std::string::npos);
  EXPECT_NE(stats.payload.find("cells=3"), std::string::npos);
  EXPECT_NE(stats.payload.find("depth=2"), std::string::npos);
  EXPECT_NE(stats.payload.find("type $and 3"), std::string::npos);
}

// F1: synth_summary fails fast until synth_map ran, even on an
// elaborated and generically optimized design.
TEST(CoreCommands, SynthSummaryFailsFastWhenNotMapped) {
  TimingTempDir dir;
  Shell shell;
  const CommandResult fresh = shell.Run("synth_summary");
  EXPECT_FALSE(fresh.ok);
  EXPECT_EQ(fresh.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(fresh.message.find("no mapped design: eos::synth_map first"),
            std::string::npos);
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcClear));
  ASSERT_TRUE(shell.Run("synth_summary").ok);
  // A fresh shell that stops at elaborate has no mapped record
  // either.
  TimingTempDir dir2;
  Shell elaborated;
  ASSERT_TRUE(elaborated
                  .Run("read_verilog",
                       {dir2.Write("optloop.v", kSynthOptLoopDemo),
                        "optloop"})
                  .ok);
  ASSERT_TRUE(elaborated.Run("elaborate").ok);
  EXPECT_FALSE(elaborated.Run("synth_summary").ok);
}

TEST(CoreCommands, SynthSummaryRejectsBadArguments) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcClear));
  const CommandResult extra = shell.Run("synth_summary", {"optloop"});
  EXPECT_FALSE(extra.ok);
  EXPECT_EQ(extra.diag, Diag::kInvalidArgument);
}

// F1: a mapped-only design reports the mapped record with the
// opt and equiv lines at their placeholders: the loop never ran
// and no proof ran. Slack is asserted numerically, like the
// loop tests: the STA values are float-derived, so the payload
// carries full-precision digits (-0.350000029), not the rounded
// README number.
TEST(CoreCommands, SynthSummaryMappedOnlyReportsPlaceholders) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcClear));
  const CommandResult summary = shell.Run("synth_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  const std::string mapped = shell.ctx.synth.mapped_verilog;
  const std::string liberty = shell.ctx.synth.mapped_liberty;
  EXPECT_NE(summary.payload.find("mapped target=area liberty=" +
                                 liberty + " verilog=" + mapped +
                                 " cells=4 types=AND2:3,BUF:1 "
                                 "judged=true"),
            std::string::npos);
  EXPECT_NEAR(SynthPayloadNumber(summary, "worst_slack_ns"), -0.35,
              1e-4);
  EXPECT_NEAR(SynthPayloadNumber(summary, "tns_ns"), -0.35, 1e-4);
  EXPECT_NE(summary.payload.find(
                "opt run=false winner=none iterations=0 verilog=none "
                "cells=0 types=none worst_slack_ns=none tns_ns=none"),
            std::string::npos);
  EXPECT_NE(summary.payload.find(
                "equiv run=false verdict=none first=none second=none"),
            std::string::npos);
}

// F1: the full demo chain, the numbers demo/synth/README.md
// asserts: mapped 4 cells (AND2:3, BUF:1) at worst slack -0.35
// ns, then loop winner classic at worst slack +0.05 ns with
// equivalence equivalent. Slack is asserted numerically (see
// the mapped-only test); the opt slack is parsed after the opt
// line, since the payload carries two worst_slack_ns keys.
TEST(CoreCommands, SynthSummaryFullChainReportsExactPayload) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcClear));
  const CommandResult loop =
      shell.Run("synth_opt", {"-strategies", "classic"});
  ASSERT_TRUE(loop.ok) << loop.message;
  const std::string mapped = shell.ctx.synth.mapped_verilog;
  const std::string winner = shell.ctx.synth.opt_verilog;
  const CommandResult proof =
      shell.Run("check_equivalence", {mapped, winner});
  ASSERT_TRUE(proof.ok) << proof.message;
  const std::string liberty = shell.ctx.synth.mapped_liberty;
  const CommandResult summary = shell.Run("synth_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find("mapped target=area liberty=" +
                                 liberty + " verilog=" + mapped +
                                 " cells=4 types=AND2:3,BUF:1 "
                                 "judged=true"),
            std::string::npos);
  EXPECT_NEAR(SynthPayloadNumber(summary, "worst_slack_ns"), -0.35,
              1e-4);
  EXPECT_NEAR(SynthPayloadNumber(summary, "tns_ns"), -0.35, 1e-4);
  EXPECT_NE(summary.payload.find("opt run=true winner=classic "
                                 "iterations=1 verilog=" +
                                 winner +
                                 " cells=4 types=AND2:4"),
            std::string::npos);
  const auto payload_number_after =
      [&summary](const std::string& key, const std::string& after) {
        const std::size_t start = summary.payload.find(after);
        EXPECT_NE(start, std::string::npos) << "missing " << after;
        if (start == std::string::npos) return 0.0;
        const std::size_t at =
            summary.payload.find(key + "=", start);
        EXPECT_NE(at, std::string::npos) << "missing " << key;
        if (at == std::string::npos) return 0.0;
        return std::stod(summary.payload.substr(at + key.size() + 1));
      };
  EXPECT_NEAR(payload_number_after("worst_slack_ns", "opt run=true"),
              0.05, 1e-4);
  EXPECT_NEAR(payload_number_after("tns_ns", "opt run=true"), 0.0,
              1e-4);
  EXPECT_NE(summary.payload.find("equiv run=true verdict=equivalent "
                                 "first=" +
                                 mapped + " second=" + winner),
            std::string::npos);
}

// F1: a mapping without timing setup reports the mapped record
// unjudged: the slack fields are none, never an invented zero.
TEST(CoreCommands, SynthSummaryUnjudgedReportsNoSlack) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", kSynthMapLiberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"})
                    .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_map", {"-target", "area"}).ok);
  EXPECT_FALSE(shell.ctx.synth.mapped_timing_judged);
  const CommandResult summary = shell.Run("synth_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find("judged=false"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("worst_slack_ns=none"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("tns_ns=none"), std::string::npos);
}

// Panel rework: synth_issues fails fast like the other synth
// queries when no elaborated design exists.
TEST(CoreCommands, SynthIssuesFailsFastWhenNotElaborated) {
  Shell shell;
  const CommandResult fresh = shell.Run("synth_issues");
  EXPECT_FALSE(fresh.ok);
  EXPECT_EQ(fresh.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(fresh.message.find("no elaborated design: eos::elaborate first"),
            std::string::npos);
  TimingTempDir dir;
  Shell parsed;
  ASSERT_TRUE(parsed
                  .Run("read_verilog",
                       {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"})
                  .ok);
  const CommandResult unelaborated = parsed.Run("synth_issues");
  EXPECT_FALSE(unelaborated.ok);
  EXPECT_EQ(unelaborated.diag, Diag::kInvalidConfiguration);
}

TEST(CoreCommands, SynthIssuesRejectsBadArguments) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell
                  .Run("read_verilog",
                       {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult extra = shell.Run("synth_issues", {"optloop"});
  EXPECT_FALSE(extra.ok);
  EXPECT_EQ(extra.diag, Diag::kInvalidArgument);
}

// The flat optloop is clean: no issues, and the payload names
// what was checked and which netlist the (empty) list
// describes. The checked line is the honest list: the command
// does not claim width coverage it does not implement.
TEST(CoreCommands, SynthIssuesCleanDesignReportsCheckedAndNetlist) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell
                  .Run("read_verilog",
                       {dir.Write("optloop.v", kSynthOptLoopDemo), "optloop"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult issues = shell.Run("synth_issues");
  ASSERT_TRUE(issues.ok) << issues.message;
  EXPECT_EQ(issues.payload,
            "checked=hierarchy resolution, multiple drivers, "
            "undriven nets, combinational loops, inferred "
            "latches, unknown cell types, unconnected ports, "
            "top ports, empty modules\n"
            "netlist=elaborated\n");
}

// After synth_generic the issues describe the generic
// netlist, not the elaborated one: the payload says so.
TEST(CoreCommands, SynthIssuesAfterGenericReportsGenericNetlist) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell
                  .Run("read_verilog",
                       {dir.Write("optloop.v", kSynthOptLoopDemo), "optloop"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok);
  const CommandResult issues = shell.Run("synth_issues");
  ASSERT_TRUE(issues.ok) << issues.message;
  EXPECT_NE(issues.payload.find("netlist=generic"), std::string::npos);
}

// A design instantiating a module that does not exist: the
// elaboration succeeds (the cell is opaque), and synth_issues
// reports the unresolved reference as an error with the
// owning module, the instance path, and the cell name.
TEST(CoreCommands, SynthIssuesUnresolvedReferenceReportsError) {
  static const char* kBroken =
      "module broken_top(input wire a, output wire y);\n"
      "  does_not_exist u_missing(.a(a), .y(y));\n"
      "endmodule\n";
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell
                  .Run("read_verilog",
                       {dir.Write("broken.v", kBroken), "broken_top"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult issues = shell.Run("synth_issues");
  ASSERT_TRUE(issues.ok) << issues.message;
  EXPECT_NE(issues.payload.find("netlist=elaborated"),
            std::string::npos);
  EXPECT_NE(issues.payload.find(
                "issue severity=error code=unresolved_reference "
                "module=broken_top path=broken_top "
                "target=u_missing"),
            std::string::npos);
  EXPECT_NE(issues.payload.find("does_not_exist"),
            std::string::npos);
}

// Panel rework: the engine-log drain feeds the GUI log
// window. After elaborate the context holds the engine's own
// lines for the command (the hierarchy pass reports its
// steps), and a second drain adds nothing new.
TEST(CoreCommands, EngineLogDrainsAfterElaborate) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell
                  .Run("read_verilog",
                       {dir.Write("optloop.v", kSynthOptLoopDemo), "optloop"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  EXPECT_FALSE(shell.ctx.engine_log_lines.empty());
  bool saw_hierarchy = false;
  for (const std::string& line : shell.ctx.engine_log_lines) {
    if (line.find("HIERARCHY") != std::string::npos) saw_hierarchy = true;
  }
  EXPECT_TRUE(saw_hierarchy);
  const std::size_t drained = shell.ctx.engine_log_lines.size();
  ASSERT_TRUE(shell.Run("synth_stats").ok);
  EXPECT_EQ(shell.ctx.engine_log_lines.size(), drained);
}

// PR4 validation: set_wire_rc storage and rejection, repair_timing
// option validation, and the wire-RC fail-fast backstop. None of
// these pins loop-dependent outcomes: the repair cases fail
// before any engine setup (option validation runs before any
// file is opened; RC resolution runs before the engine is
// built), and set_wire_rc never touches the engine.

// Synthetic LEF/DEF/liberty for the fail-fast tests, in the
// same shape as the floorplan fixtures: one site, two routing
// layers, one two-pin macro; two placed instances, two placed
// top-level pins, three nets. The LEF deliberately carries no
// RPERSQ/CPERSQDIST/EDGECAPACITANCE data, so no layer is
// complete and RC resolution must fail fast.
const char kRepairLef[] = R"LEF(VERSION 5.8 ;
BUSBITCHARS "[]" ;
DIVIDERCHAR "/" ;
UNITS
  DATABASE MICRONS 1000 ;
END UNITS
MANUFACTURINGGRID 0.005 ;
SITE core
  CLASS CORE ;
  SIZE 0.46 BY 2.72 ;
END core
LAYER metal1
  TYPE ROUTING ;
  DIRECTION HORIZONTAL ;
  PITCH 0.19 ;
  WIDTH 0.065 ;
END metal1
LAYER metal2
  TYPE ROUTING ;
  DIRECTION VERTICAL ;
  PITCH 0.19 ;
  WIDTH 0.065 ;
END metal2
MACRO BUFX2
  CLASS CORE ;
  ORIGIN 0 0 ;
  SIZE 0.46 BY 2.72 ;
  SITE core ;
  PIN A
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END A
  PIN Y
    DIRECTION OUTPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT 0.35 -0.05 0.45 0.05 ;
    END
  END Y
END BUFX2
END LIBRARY
)LEF";

const char kRepairDef[] = R"DEF(VERSION 5.8 ;
DIVIDERCHAR "/" ;
BUSBITCHARS "[]" ;
DESIGN top ;
UNITS DISTANCE MICRONS 1000 ;
DIEAREA ( 0 0 ) ( 10000 10000 ) ;
COMPONENTS 2 ;
- u1 BUFX2 + PLACED ( 1000 1000 ) N ;
- u2 BUFX2 + PLACED ( 2000 1000 ) N ;
END COMPONENTS
PINS 2 ;
- in1 + NET n_in + DIRECTION INPUT + USE SIGNAL
  + PORT
  + LAYER metal1 ( -50 -50 ) ( 50 50 )
  + PLACED ( 0 5000 ) N ;
- out1 + NET n_out + DIRECTION OUTPUT + USE SIGNAL
  + PORT
  + LAYER metal1 ( -50 -50 ) ( 50 50 )
  + PLACED ( 10000 5000 ) N ;
END PINS
NETS 3 ;
- n_in ( PIN in1 ) ( u1 A ) ;
- n_mid ( u1 Y ) ( u2 A ) ;
- n_out ( u2 Y ) ( PIN out1 ) ;
END NETS
END DESIGN
)DEF";

const char kRepairLiberty[] = R"LIB(library (eos_repair_fixture) {
  delay_model : "table_lookup" ;
  time_unit : "1ns" ;
  voltage_unit : "1v" ;
  capacitive_load_unit (1,pF) ;
  current_unit : "1mA" ;
  pulling_resistance_unit : "1kohm" ;
  leakage_power_unit : "1pW" ;
  nom_process : 1.0 ;
  nom_temperature : 25.0 ;
  nom_voltage : 1.0 ;
  cell (BUFX2) {
    area : 1.0 ;
    pin (A) {
      direction : input ;
      capacitance : 0.001 ;
    }
    pin (Y) {
      direction : output ;
      function : "A" ;
      capacitance : 0.001 ;
      timing () {
        related_pin : "A" ;
        cell_rise (scalar) { values ("0.1") ; }
        cell_fall (scalar) { values ("0.1") ; }
      }
    }
  }
}
)LIB";

TEST(RepairCommands, SetWireRcStoresOverrideAndRejectsBadValues) {
  Shell shell;
  const CommandResult ok =
      shell.Run("set_wire_rc", {"metal1", "1000", "2e-9"});
  ASSERT_TRUE(ok.ok) << ok.message;
  EXPECT_NE(ok.payload.find("layer=metal1"), std::string::npos);
  const auto it = shell.ctx.wire_rc_overrides.find("metal1");
  ASSERT_NE(it, shell.ctx.wire_rc_overrides.end());
  EXPECT_DOUBLE_EQ(it->second.first, 1000.0);
  EXPECT_DOUBLE_EQ(it->second.second, 2e-9);

  const CommandResult wrong_argc =
      shell.Run("set_wire_rc", {"metal1", "1000"});
  ASSERT_FALSE(wrong_argc.ok);
  EXPECT_EQ(wrong_argc.diag, Diag::kInvalidArgument);
  EXPECT_NE(wrong_argc.message.find("usage: eos::set_wire_rc"),
            std::string::npos);

  const CommandResult not_numbers =
      shell.Run("set_wire_rc", {"metal1", "abc", "2e-9"});
  ASSERT_FALSE(not_numbers.ok);
  EXPECT_EQ(not_numbers.diag, Diag::kInvalidArgument);
  EXPECT_NE(not_numbers.message.find("must be numbers"),
            std::string::npos);

  const CommandResult nan_value =
      shell.Run("set_wire_rc", {"metal1", "nan", "2e-9"});
  ASSERT_FALSE(nan_value.ok);
  EXPECT_NE(nan_value.message.find("must be numbers"),
            std::string::npos);

  const CommandResult zero =
      shell.Run("set_wire_rc", {"metal1", "0", "2e-9"});
  ASSERT_FALSE(zero.ok);
  EXPECT_NE(zero.message.find("must be positive"), std::string::npos);

  const CommandResult negative =
      shell.Run("set_wire_rc", {"metal1", "1000", "-2e-9"});
  ASSERT_FALSE(negative.ok);
  EXPECT_NE(negative.message.find("must be positive"),
            std::string::npos);

  // A rejected call leaves the stored override untouched.
  const auto kept = shell.ctx.wire_rc_overrides.find("metal1");
  ASSERT_NE(kept, shell.ctx.wire_rc_overrides.end());
  EXPECT_DOUBLE_EQ(kept->second.first, 1000.0);
}

TEST(RepairCommands, SetWireRcOverrideClearsOnCloseDesign) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("set_wire_rc", {"metal1", "1000", "2e-9"}).ok);
  ASSERT_EQ(shell.ctx.wire_rc_overrides.size(), 1u);
  ASSERT_TRUE(shell.Run("close_design").ok);
  EXPECT_TRUE(shell.ctx.wire_rc_overrides.empty());
}

TEST(RepairCommands, RepairTimingRejectsAmbiguousAndPartialOptions) {
  TimingTempDir dir;
  const std::string def = dir.Write("top.def", "");
  const std::string lib = dir.Write("cells.lib", "");
  const std::string lef = dir.Write("tech.lef", "");
  const std::string sdc = dir.Write("top.sdc", "");
  Shell shell;

  const CommandResult missing_def =
      shell.Run("repair_timing", {"-liberty", lib, "-lef", lef});
  ASSERT_FALSE(missing_def.ok);
  EXPECT_EQ(missing_def.diag, Diag::kInvalidArgument);
  EXPECT_NE(missing_def.message.find("missing required option -def"),
            std::string::npos);

  const CommandResult unknown =
      shell.Run("repair_timing",
                {"-def", def, "-liberty", lib, "-lef", lef, "-bogus"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_NE(unknown.message.find("unknown option"), std::string::npos);

  const CommandResult ambiguous = shell.Run(
      "repair_timing",
      {"-def", def, "-liberty", lib, "-lef", lef, "-sdc", sdc,
       "-clock", "clk", "-period", "1"});
  ASSERT_FALSE(ambiguous.ok);
  EXPECT_NE(ambiguous.message.find("ambiguous"), std::string::npos);

  const CommandResult partial_wire = shell.Run(
      "repair_timing",
      {"-def", def, "-liberty", lib, "-lef", lef, "-wire_r", "1000"});
  ASSERT_FALSE(partial_wire.ok);
  EXPECT_NE(partial_wire.message.find("must be given together"),
            std::string::npos);

  const CommandResult zero_wire = shell.Run(
      "repair_timing",
      {"-def", def, "-liberty", lib, "-lef", lef, "-wire_r", "0",
       "-wire_c", "1e-9"});
  ASSERT_FALSE(zero_wire.ok);
  EXPECT_NE(zero_wire.message.find("must be positive"),
            std::string::npos);

  const CommandResult tie_port_no_tie = shell.Run(
      "repair_timing",
      {"-def", def, "-liberty", lib, "-lef", lef,
       "-tie_port", "LOGIC1/Z"});
  ASSERT_FALSE(tie_port_no_tie.ok);
  EXPECT_NE(tie_port_no_tie.message.find("-tie_port/-separation require -tie"),
            std::string::npos);

  const CommandResult tie_no_port = shell.Run(
      "repair_timing",
      {"-def", def, "-liberty", lib, "-lef", lef, "-tie"});
  ASSERT_FALSE(tie_no_port.ok);
  EXPECT_NE(tie_no_port.message.find("-tie requires at least one -tie_port"),
            std::string::npos);

  const CommandResult end_pin_alone = shell.Run(
      "repair_timing",
      {"-def", def, "-liberty", lib, "-lef", lef, "-hold",
       "-end_pin", "u1/D"});
  ASSERT_FALSE(end_pin_alone.ok);
  EXPECT_NE(end_pin_alone.message.find("must be given together"),
            std::string::npos);
}

TEST(RepairCommands, RepairTimingFailsFastWithoutWireRcData) {
  TimingTempDir dir;
  const std::string lef = dir.Write("tech.lef", kRepairLef);
  const std::string def = dir.Write("top.def", kRepairDef);
  const std::string lib = dir.Write("cells.lib", kRepairLiberty);
  Shell shell;

  // No -wire_layer and no complete tech layer: the default
  // resolution fails before any engine setup.
  const CommandResult no_source = shell.Run(
      "repair_timing",
      {"-def", def, "-liberty", lib, "-lef", lef, "-design"});
  ASSERT_FALSE(no_source.ok) << no_source.payload;
  EXPECT_EQ(no_source.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(no_source.message.find("no wire RC source"),
            std::string::npos);

  // Naming an incomplete layer fails with the layer in the
  // message, still before any engine setup.
  const CommandResult no_layer_data = shell.Run(
      "repair_timing",
      {"-def", def, "-liberty", lib, "-lef", lef, "-design",
       "-wire_layer", "metal1"});
  ASSERT_FALSE(no_layer_data.ok) << no_layer_data.payload;
  EXPECT_EQ(no_layer_data.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(no_layer_data.message.find("no wire RC data for layer metal1"),
            std::string::npos);
}

// ---- SDC command family (Immediate unit 3) -----------------------
// Every new or renamed command gets valid-option and failure-mode
// coverage, not just the happy path.

TEST(SdcCommands, OldCreateClockFormFailsFastNamingBindClock) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  const CommandResult old = shell.Run("create_clock", {"c1", "clk"});
  ASSERT_FALSE(old.ok) << old.payload;
  EXPECT_EQ(old.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(old.message.find("bind_clock"), std::string::npos);
  // The old form created nothing.
  EXPECT_NE(shell.Run("list_constraints").payload.find("constraints=0"),
            std::string::npos);
  // A bare non-flag call that is not the old two-arg form still
  // fails, on the missing period rather than the migration note.
  const CommandResult bare = shell.Run("create_clock", {"clk"});
  ASSERT_FALSE(bare.ok);
  EXPECT_NE(bare.message.find("-period"), std::string::npos);
}

TEST(SdcCommands, CreateClockStoresPeriodWaveformAndName) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk2", "in"}).ok);
  // Period only, single target: the name defaults to the target.
  const CommandResult period_only =
      shell.Run("create_clock", {"-period", "10", "clk"});
  ASSERT_TRUE(period_only.ok) << period_only.message;
  EXPECT_NE(period_only.payload.find("target=clk"), std::string::npos);
  EXPECT_NE(period_only.payload.find("status=bound"), std::string::npos);
  const CommandResult listed = shell.Run("list_constraints");
  EXPECT_NE(listed.payload.find("kind=clock name=clk"),
            std::string::npos);
  EXPECT_NE(listed.payload.find("params=period_ns=10"),
            std::string::npos);
  // Waveform plus an explicit name.
  const CommandResult waved = shell.Run(
      "create_clock",
      {"-period", "10", "-waveform", "0", "5", "-name", "sys", "clk"});
  ASSERT_TRUE(waved.ok) << waved.message;
  EXPECT_NE(waved.payload.find("params=period_ns=10;waveform_rise_ns=0;"
                               "waveform_fall_ns=5"),
            std::string::npos);
  // Several targets need an explicit name and share it.
  const CommandResult multi = shell.Run(
      "create_clock",
      {"-period", "8", "-name", "bus", "clk", "clk2"});
  ASSERT_TRUE(multi.ok) << multi.message;
  EXPECT_EQ(std::count(multi.payload.begin(), multi.payload.end(), '\n'),
            1);
  EXPECT_NE(multi.payload.find("target=clk"), std::string::npos);
  EXPECT_NE(multi.payload.find("target=clk2"), std::string::npos);
  // Payloads carry no name field; the shared name shows in the list.
  const CommandResult multi_listed = shell.Run("list_constraints");
  EXPECT_NE(multi_listed.payload.find("kind=clock name=bus target=clk "),
            std::string::npos);
  EXPECT_NE(multi_listed.payload.find("kind=clock name=bus target=clk2 "),
            std::string::npos);
  // A single-object get_ports wrapper unwraps to the port.
  const CommandResult wrapped = shell.Run(
      "create_clock", {"-period", "4", "[get_ports clk]"});
  ASSERT_TRUE(wrapped.ok) << wrapped.message;
  EXPECT_NE(wrapped.payload.find("target=clk"), std::string::npos);
}

TEST(SdcCommands, CreateClockReplaceByDefaultAndAddKeepsBoth) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(
      shell.Run("create_clock", {"-period", "10", "-name", "sys", "clk"})
          .ok);
  ASSERT_TRUE(
      shell.Run("create_clock", {"-period", "20", "-name", "sys", "clk"})
          .ok);
  const CommandResult replaced = shell.Run("list_constraints");
  EXPECT_EQ(std::count(replaced.payload.begin(), replaced.payload.end(),
                       '\n'),
            0);
  EXPECT_NE(replaced.payload.find("period_ns=20"), std::string::npos);
  EXPECT_EQ(replaced.payload.find("period_ns=10"), std::string::npos);
  // With -add, the redefinition stacks instead of replacing.
  ASSERT_TRUE(shell.Run("create_clock", {"-period", "30", "-name", "sys",
                                         "-add", "clk"})
                  .ok);
  const CommandResult stacked = shell.Run("list_constraints");
  EXPECT_EQ(std::count(stacked.payload.begin(), stacked.payload.end(),
                       '\n'),
            1);
  EXPECT_NE(stacked.payload.find("period_ns=30"), std::string::npos);
  // A construction record sharing the name survives replacement.
  Shell mixed;
  ASSERT_TRUE(mixed.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(mixed.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(mixed.Run("bind_clock", {"sys", "clk"}).ok);
  ASSERT_TRUE(mixed.Run("create_clock", {"-period", "10", "-name", "sys",
                                         "clk"})
                  .ok);
  const CommandResult kept = mixed.Run("list_constraints");
  EXPECT_EQ(std::count(kept.payload.begin(), kept.payload.end(), '\n'), 1);
  EXPECT_NE(kept.payload.find("params=period_ns=10"), std::string::npos);
}

TEST(SdcCommands, CreateClockFailureModes) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk2", "in"}).ok);
  const std::vector<std::vector<std::string>> bad = {
      {"clk"},                                        // no -period
      {"-period", "0", "clk"},                        // not positive
      {"-period", "-5", "clk"},                       // not positive
      {"-period", "abc", "clk"},                      // not a number
      {"-period", "10", "-waveform", "0", "clk"},     // one edge
      {"-period", "10", "-waveform", "0", "5", "7",
       "clk"},  // extra number becomes a positional, multi-target
      {"-period", "10", "-waveform", "5", "5", "clk"},  // rise == fall
      {"-period", "10", "-waveform", "7", "2", "clk"},  // rise > fall
      {"-period", "10", "-waveform", "-1", "5", "clk"},  // negative rise
      {"-period", "10", "-waveform", "0", "11", "clk"},  // fall > period
      {"-period", "10", "clk", "clk2"},               // multi, no -name
      {"-period", "10", "-bogus", "1", "clk"},        // unknown option
      {"-period", "10", "-period", "20", "clk"},      // duplicate option
      {"-period", "10"},                              // no target
      {"-period"},                                    // missing value
      {"-period", "10", "-name", "", "clk"},          // empty name
      {"-period", "10", "[get_ports clk clk2]"},      // multi wrapper
  };
  for (const std::vector<std::string>& args : bad) {
    const CommandResult result = shell.Run("create_clock", args);
    ASSERT_FALSE(result.ok) << "args accepted: " << result.payload;
    EXPECT_EQ(result.diag, Diag::kInvalidArgument);
  }
}

TEST(SdcCommands, CreateGeneratedClockStoresDivisionAndMultiply) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"out", "out"}).ok);
  const CommandResult divided = shell.Run(
      "create_generated_clock",
      {"-source", "clk", "-master_clock", "sys", "-divide_by", "2",
       "out"});
  ASSERT_TRUE(divided.ok) << divided.message;
  EXPECT_NE(divided.payload.find("target=out"), std::string::npos);
  EXPECT_NE(divided.payload.find("source=clk"), std::string::npos);
  EXPECT_NE(divided.payload.find("master_clock=sys"), std::string::npos);
  EXPECT_NE(divided.payload.find("divide_by=2"), std::string::npos);
  const CommandResult multiplied = shell.Run(
      "create_generated_clock",
      {"-source", "clk", "-master_clock", "sys", "-multiply_by", "3",
       "-invert", "-name", "fast", "out"});
  ASSERT_TRUE(multiplied.ok) << multiplied.message;
  EXPECT_NE(multiplied.payload.find("multiply_by=3"), std::string::npos);
  EXPECT_NE(multiplied.payload.find("invert=1"), std::string::npos);
  const CommandResult combinational = shell.Run(
      "create_generated_clock",
      {"-source", "clk", "-combinational", "-name", "comb", "out"});
  ASSERT_TRUE(combinational.ok) << combinational.message;
  EXPECT_NE(combinational.payload.find("combinational=1"),
            std::string::npos);
}

TEST(SdcCommands, CreateGeneratedClockFailureModes) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"out", "out"}).ok);
  const std::vector<std::vector<std::string>> bad = {
      {"-master_clock", "sys", "-divide_by", "2", "out"},  // no -source
      {"-source", "clk", "-divide_by", "2", "out"},  // no master, not comb
      {"-source", "clk", "-master_clock", "sys", "out"},  // no ratio
      {"-source", "clk", "-master_clock", "sys", "-divide_by", "0",
       "out"},
      {"-source", "clk", "-master_clock", "sys", "-multiply_by", "-2",
       "out"},
      {"-source", "clk", "-master_clock", "sys", "-divide_by", "1.5",
       "out"},
      {"-source", "clk", "-master_clock", "sys", "-divide_by", "2"},
      {"-source", "clk", "-combinational", "-divide_by", "2", "-divide_by",
       "4", "out"},  // duplicate option
  };
  for (const std::vector<std::string>& args : bad) {
    const CommandResult result =
        shell.Run("create_generated_clock", args);
    ASSERT_FALSE(result.ok) << "args accepted: " << result.payload;
    EXPECT_EQ(result.diag, Diag::kInvalidArgument);
  }
}

TEST(SdcCommands, ClockGatingCheckStoresSetupHoldAndEdge) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  const CommandResult both = shell.Run(
      "set_clock_gating_check", {"-setup", "0.5", "-hold", "0.2", "clk"});
  ASSERT_TRUE(both.ok) << both.message;
  EXPECT_NE(both.payload.find("setup_ns=0.5"), std::string::npos);
  EXPECT_NE(both.payload.find("hold_ns=0.2"), std::string::npos);
  EXPECT_NE(both.payload.find("edge=both"), std::string::npos);
  const CommandResult high = shell.Run("set_clock_gating_check",
                                       {"-setup", "0.5", "-high", "clk"});
  ASSERT_TRUE(high.ok) << high.message;
  EXPECT_NE(high.payload.find("edge=high"), std::string::npos);
  const std::vector<std::vector<std::string>> bad = {
      {"clk"},                                  // neither setup nor hold
      {"-setup", "0.5", "-high", "-low", "clk"},  // conflicting edges
      {"-setup", "abc", "clk"},                // bad number
      {"-setup", "0.5", "-bogus", "clk"},      // unknown option
      {"-setup", "0.5"},                       // no target
  };
  for (const std::vector<std::string>& args : bad) {
    const CommandResult result = shell.Run("set_clock_gating_check", args);
    ASSERT_FALSE(result.ok) << "args accepted: " << result.payload;
    EXPECT_EQ(result.diag, Diag::kInvalidArgument);
  }
}

TEST(SdcCommands, DataCheckStoresCrossProductWithFromParam) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"a", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"b", "out"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"c", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"d", "out"}).ok);
  const CommandResult single = shell.Run(
      "set_data_check", {"-from", "a", "-to", "b", "-setup", "1"});
  ASSERT_TRUE(single.ok) << single.message;
  EXPECT_NE(single.payload.find("target=b"), std::string::npos);
  EXPECT_NE(single.payload.find("from=a"), std::string::npos);
  EXPECT_NE(single.payload.find("setup_ns=1"), std::string::npos);
  const CommandResult cross = shell.Run(
      "set_data_check",
      {"-from", "a", "-from", "c", "-to", "b", "-to", "d", "-hold",
       "0.25"});
  ASSERT_TRUE(cross.ok) << cross.message;
  EXPECT_EQ(std::count(cross.payload.begin(), cross.payload.end(), '\n'),
            3);
  EXPECT_NE(cross.payload.find("target=d"), std::string::npos);
  EXPECT_NE(cross.payload.find("from=c"), std::string::npos);
  const std::vector<std::vector<std::string>> bad = {
      {"-to", "b", "-setup", "1"},        // no -from
      {"-from", "a", "-setup", "1"},      // no -to
      {"-from", "a", "-to", "b"},         // neither setup nor hold
      {"-from", "a", "-to", "b", "-setup", "1", "stray"},  // positional
  };
  for (const std::vector<std::string>& args : bad) {
    const CommandResult result = shell.Run("set_data_check", args);
    ASSERT_FALSE(result.ok) << "args accepted: " << result.payload;
    EXPECT_EQ(result.diag, Diag::kInvalidArgument);
  }
}

TEST(SdcCommands, MinPulseWidthStoresValueAndEdge) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  const CommandResult both =
      shell.Run("set_min_pulse_width", {"0.3", "clk"});
  ASSERT_TRUE(both.ok) << both.message;
  EXPECT_NE(both.payload.find("value_ns=0.3"), std::string::npos);
  EXPECT_NE(both.payload.find("edge=both"), std::string::npos);
  const CommandResult low =
      shell.Run("set_min_pulse_width", {"0.3", "-low", "clk"});
  ASSERT_TRUE(low.ok) << low.message;
  EXPECT_NE(low.payload.find("edge=low"), std::string::npos);
  const std::vector<std::vector<std::string>> bad = {
      {"clk"},                          // value missing (arity)
      {"0.3"},                          // target missing (arity)
      {"0", "clk"},                     // not positive
      {"-1", "clk"},                    // not positive
      {"abc", "clk"},                   // not a number
      {"0.3", "-high", "-low", "clk"},  // conflicting edges
  };
  for (const std::vector<std::string>& args : bad) {
    const CommandResult result = shell.Run("set_min_pulse_width", args);
    ASSERT_FALSE(result.ok) << "args accepted: " << result.payload;
    EXPECT_EQ(result.diag, Diag::kInvalidArgument);
  }
}

TEST(SdcCommands, SenseStoresTypeAndClockNames) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  const CommandResult positive =
      shell.Run("set_sense", {"-positive", "clk"});
  ASSERT_TRUE(positive.ok) << positive.message;
  EXPECT_NE(positive.payload.find("sense=positive"), std::string::npos);
  const CommandResult stopped = shell.Run(
      "set_sense", {"-stop_propagation", "-clock", "sys", "clk"});
  ASSERT_TRUE(stopped.ok) << stopped.message;
  EXPECT_NE(stopped.payload.find("sense=stop_propagation"),
            std::string::npos);
  EXPECT_NE(stopped.payload.find("sense_clocks=sys"), std::string::npos);
  const std::vector<std::vector<std::string>> bad = {
      {"clk"},                             // no type flag
      {"-positive", "-negative", "clk"},  // two type flags
      {"-positive"},                       // no pin
  };
  for (const std::vector<std::string>& args : bad) {
    const CommandResult result = shell.Run("set_sense", args);
    ASSERT_FALSE(result.ok) << "args accepted: " << result.payload;
    EXPECT_EQ(result.diag, Diag::kInvalidArgument);
  }
}

TEST(SdcCommands, IdealNetworkStoresNoPropagateFlag) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  const CommandResult plain = shell.Run("set_ideal_network", {"clk"});
  ASSERT_TRUE(plain.ok) << plain.message;
  EXPECT_NE(plain.payload.find("target=clk"), std::string::npos);
  EXPECT_EQ(plain.payload.find("params="), std::string::npos);
  const CommandResult held = shell.Run("set_ideal_network",
                                       {"-no_propagate", "clk"});
  ASSERT_TRUE(held.ok) << held.message;
  EXPECT_NE(held.payload.find("no_propagate=1"), std::string::npos);
  const CommandResult none = shell.Run("set_ideal_network", {});
  ASSERT_FALSE(none.ok);
  EXPECT_EQ(none.diag, Diag::kInvalidArgument);
}

TEST(SdcCommands, IdealLatencyAndTransitionStoreValueEdgeDelay) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  const CommandResult latency = shell.Run(
      "set_ideal_latency", {"1.5", "-rise", "-min", "clk"});
  ASSERT_TRUE(latency.ok) << latency.message;
  EXPECT_NE(latency.payload.find("value_ns=1.5"), std::string::npos);
  EXPECT_NE(latency.payload.find("edge=rise"), std::string::npos);
  EXPECT_NE(latency.payload.find("delay=min"), std::string::npos);
  const CommandResult transition = shell.Run(
      "set_ideal_transition", {"0.25", "clk"});
  ASSERT_TRUE(transition.ok) << transition.message;
  EXPECT_NE(transition.payload.find("value_ns=0.25"), std::string::npos);
  EXPECT_NE(transition.payload.find("edge=both"), std::string::npos);
  EXPECT_NE(transition.payload.find("delay=both"), std::string::npos);
  const std::vector<std::vector<std::string>> bad = {
      {"-1", "clk"},   // negative latency
      {"abc", "clk"},  // not a number
      {"1.5"},         // no target
  };
  for (const std::vector<std::string>& args : bad) {
    ASSERT_FALSE(shell.Run("set_ideal_latency", args).ok);
    ASSERT_FALSE(shell.Run("set_ideal_transition", args).ok);
  }
}

TEST(SdcCommands, GroupPathStoresEndpointsAndRedefinitionReplaces) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"a", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"b", "out"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"c", "out"}).ok);
  const CommandResult grouped = shell.Run(
      "group_path",
      {"-name", "grp", "-from", "a", "-to", "b", "-weight", "2",
       "-critical_range", "0.5"});
  ASSERT_TRUE(grouped.ok) << grouped.message;
  EXPECT_NE(grouped.payload.find("target=b"), std::string::npos);
  EXPECT_NE(grouped.payload.find("group=grp"), std::string::npos);
  EXPECT_NE(grouped.payload.find("from=a"), std::string::npos);
  EXPECT_NE(grouped.payload.find("weight=2"), std::string::npos);
  EXPECT_NE(grouped.payload.find("critical_range=0.5"),
            std::string::npos);
  // Redefining the same group replaces its rows.
  const CommandResult redefined = shell.Run(
      "group_path", {"-name", "grp", "-to", "c"});
  ASSERT_TRUE(redefined.ok) << redefined.message;
  EXPECT_NE(redefined.payload.find("target=c"), std::string::npos);
  const CommandResult listed = shell.Run("list_constraints");
  EXPECT_EQ(std::count(listed.payload.begin(), listed.payload.end(),
                       '\n'),
            0);
  EXPECT_NE(listed.payload.find("target=c"), std::string::npos);
  const std::vector<std::vector<std::string>> bad = {
      {"-from", "a", "-to", "b"},                    // no -name
      {"-name", "grp"},                              // no endpoints
      {"-name", "grp", "-to", "b", "-critical_range", "-0.5"},
      {"-name", "grp", "-to", "b", "-weight", "abc"},
      {"-name", "grp", "-to", "b", "stray"},          // positional
  };
  for (const std::vector<std::string>& args : bad) {
    const CommandResult result = shell.Run("group_path", args);
    ASSERT_FALSE(result.ok) << "args accepted: " << result.payload;
    EXPECT_EQ(result.diag, Diag::kInvalidArgument);
  }
}

TEST(SdcCommands, MaxTimeBorrowStoresValue) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  const CommandResult borrowed =
      shell.Run("set_max_time_borrow", {"0.4", "clk"});
  ASSERT_TRUE(borrowed.ok) << borrowed.message;
  EXPECT_NE(borrowed.payload.find("value_ns=0.4"), std::string::npos);
  const std::vector<std::vector<std::string>> bad = {
      {"clk"},         // value missing (arity)
      {"0.4"},         // target missing (arity)
      {"-0.1", "clk"}, // negative borrow
      {"abc", "clk"},  // not a number
  };
  for (const std::vector<std::string>& args : bad) {
    const CommandResult result = shell.Run("set_max_time_borrow", args);
    ASSERT_FALSE(result.ok) << "args accepted: " << result.payload;
    EXPECT_EQ(result.diag, Diag::kInvalidArgument);
  }
}

// ---- write_sdc (Immediate unit 8, review item I5) ------------------
// One file, the session constraint set, explicit get_* collections
// for every target. The tests pin the exact emitted text, the merge
// rules, the skip reporting, the failure modes, -compress, and the
// STA round-trip against the hand-written fixture SDC.

// Reads a whole text file back into a string.
static std::string ReadTextFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream out;
  out << in.rdbuf();
  return out.str();
}

// The standard authoring design: ports clk, clk2, d, q, out; one
// dff instance u1 with pins u1/CK, u1/D, u1/Q on nets.
static void BuildWriteSdcDesign(Shell& shell) {
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk2", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"d", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"q", "out"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"out", "out"}).ok);
  ASSERT_TRUE(shell.Run("create_cell", {"dff"}).ok);
  ASSERT_TRUE(shell.Run("create_instance", {"u1", "dff"}).ok);
  ASSERT_TRUE(shell.Run("create_net", {"clk_net"}).ok);
  ASSERT_TRUE(shell.Run("create_net", {"n1"}).ok);
  ASSERT_TRUE(shell.Run("create_net", {"n2"}).ok);
  ASSERT_TRUE(shell.Run("connect", {"u1", "CK", "clk_net"}).ok);
  ASSERT_TRUE(shell.Run("connect", {"u1", "D", "n1"}).ok);
  ASSERT_TRUE(shell.Run("connect", {"u1", "Q", "n2"}).ok);
}

TEST(WriteSdc, EmptySetWritesHeaderOnly) {
  TimingTempDir dir;
  Shell shell;
  const std::string path = dir.Path("empty.sdc");
  const CommandResult written = shell.Run("write_sdc", {path});
  ASSERT_TRUE(written.ok) << written.message;
  EXPECT_EQ(written.payload, "sdc=" + path + " constraints=0 skipped=0");
  const std::string text = ReadTextFile(path);
  EXPECT_NE(text.find("# EOS write_sdc: single-scenario form"),
            std::string::npos);
  EXPECT_NE(text.find("# scenario: (none)"), std::string::npos);
  EXPECT_NE(text.find("# 0 constraints emitted, 0 rows skipped."),
            std::string::npos);
  EXPECT_EQ(text.find("create_clock"), std::string::npos);
  // A second write is byte-identical: no timestamp is written.
  const std::string again_path = dir.Path("empty2.sdc");
  ASSERT_TRUE(shell.Run("write_sdc", {again_path}).ok);
  EXPECT_EQ(text, ReadTextFile(again_path));
}

TEST(WriteSdc, EmitsAllElevenKinds) {
  TimingTempDir dir;
  Shell shell;
  BuildWriteSdcDesign(shell);
  ASSERT_TRUE(shell.Run("create_clock",
                        {"-period", "10", "-waveform", "0", "5", "-name",
                         "sys", "clk"})
                  .ok);
  ASSERT_TRUE(shell.Run("create_generated_clock",
                        {"-source", "clk", "-master_clock", "sys",
                         "-divide_by", "2", "-name", "div", "out"})
                  .ok);
  ASSERT_TRUE(shell.Run("set_clock_gating_check",
                        {"-setup", "0.1", "-hold", "0.2", "-high", "clk"})
                  .ok);
  ASSERT_TRUE(shell.Run("set_data_check",
                        {"-from", "d", "-to", "q", "-setup", "1"})
                  .ok);
  ASSERT_TRUE(
      shell.Run("set_min_pulse_width", {"0.3", "-low", "u1/CK"}).ok);
  ASSERT_TRUE(shell.Run("set_sense", {"-positive", "-clock", "sys", "clk"})
                  .ok);
  ASSERT_TRUE(shell.Run("set_ideal_network", {"-no_propagate", "clk"}).ok);
  ASSERT_TRUE(shell.Run("set_ideal_latency", {"1.5", "-rise", "-min", "clk"})
                  .ok);
  ASSERT_TRUE(shell.Run("set_ideal_transition", {"0.25", "clk"}).ok);
  ASSERT_TRUE(shell.Run("group_path",
                        {"-name", "grp", "-from", "d", "-through", "u1/CK",
                         "-to", "q", "-weight", "2", "-critical_range",
                         "0.5"})
                  .ok);
  ASSERT_TRUE(shell.Run("set_max_time_borrow", {"0.4", "clk"}).ok);
  const std::string path = dir.Path("all.sdc");
  const CommandResult written = shell.Run("write_sdc", {path});
  ASSERT_TRUE(written.ok) << written.message;
  EXPECT_EQ(written.payload, "sdc=" + path + " constraints=11 skipped=0");
  const std::string text = ReadTextFile(path);
  EXPECT_NE(text.find("create_clock -period 10 -waveform {0 5} -name sys "
                      "[get_ports clk]\n"),
            std::string::npos);
  EXPECT_NE(text.find("create_generated_clock -source [get_ports clk] "
                      "-master_clock sys -divide_by 2 -name div "
                      "[get_ports out]\n"),
            std::string::npos);
  EXPECT_NE(text.find("set_clock_gating_check -setup 0.1 -hold 0.2 -high "
                      "[get_ports clk]\n"),
            std::string::npos);
  EXPECT_NE(text.find("set_data_check -from [get_ports d] -to [get_ports "
                      "q] -setup 1\n"),
            std::string::npos);
  EXPECT_NE(text.find("set_min_pulse_width -low 0.3 [get_pins u1/CK]\n"),
            std::string::npos);
  EXPECT_NE(text.find("set_sense -type clock -positive -clock {sys} "
                      "[get_ports clk]\n"),
            std::string::npos);
  EXPECT_NE(text.find("set_ideal_network -no_propagate [get_ports clk]\n"),
            std::string::npos);
  EXPECT_NE(text.find("set_ideal_latency -rise -min 1.5 [get_ports clk]\n"),
            std::string::npos);
  EXPECT_NE(text.find("set_ideal_transition 0.25 [get_ports clk]\n"),
            std::string::npos);
  EXPECT_NE(text.find("group_path -name grp -from [get_ports d] -through "
                      "[get_pins u1/CK] -to [get_ports q] -weight 2 "
                      "-critical_range 0.5\n"),
            std::string::npos);
  EXPECT_NE(text.find("set_max_time_borrow 0.4 [get_ports clk]\n"),
            std::string::npos);
}

TEST(WriteSdc, ClockMergingAndAdd) {
  TimingTempDir dir;
  Shell shell;
  BuildWriteSdcDesign(shell);
  ASSERT_TRUE(shell.Run("create_clock",
                        {"-period", "10", "-name", "sys", "clk", "clk2"})
                  .ok);
  ASSERT_TRUE(shell.Run("create_clock",
                        {"-period", "20", "-name", "sys", "-add", "clk"})
                  .ok);
  const std::string path = dir.Path("merged.sdc");
  const CommandResult written = shell.Run("write_sdc", {path});
  ASSERT_TRUE(written.ok) << written.message;
  EXPECT_EQ(written.payload, "sdc=" + path + " constraints=3 skipped=0");
  const std::string text = ReadTextFile(path);
  // Same name and parameters merge into one line over both targets.
  EXPECT_NE(text.find("create_clock -period 10 -name sys "
                      "[get_ports {clk clk2}]\n"),
            std::string::npos);
  // The -add row keeps its own line, with -add, in id order after it.
  EXPECT_NE(text.find("create_clock -period 20 -name sys -add "
                      "[get_ports clk]\n"),
            std::string::npos);
  // The unmerged single-target form must not appear.
  EXPECT_EQ(text.find("create_clock -period 10 -name sys [get_ports clk]\n"),
            std::string::npos);
}

TEST(WriteSdc, GroupPathMergesByName) {
  TimingTempDir dir;
  Shell shell;
  BuildWriteSdcDesign(shell);
  ASSERT_TRUE(shell.Run("group_path", {"-name", "grp", "-from", "d", "-to",
                                       "q", "-to", "out"})
                  .ok);
  ASSERT_TRUE(shell.Run("group_path",
                        {"-name", "starts", "-from", "d", "-from", "clk"})
                  .ok);
  const std::string path = dir.Path("groups.sdc");
  const CommandResult written = shell.Run("write_sdc", {path});
  ASSERT_TRUE(written.ok) << written.message;
  EXPECT_EQ(written.payload, "sdc=" + path + " constraints=4 skipped=0");
  const std::string text = ReadTextFile(path);
  EXPECT_NE(text.find("group_path -name grp -from [get_ports d] -to "
                      "[get_ports {q out}]\n"),
            std::string::npos);
  EXPECT_NE(text.find("group_path -name starts -from [get_ports {d clk}]\n"),
            std::string::npos);
}

TEST(WriteSdc, DataCheckWithBothMarginsSplits) {
  TimingTempDir dir;
  Shell shell;
  BuildWriteSdcDesign(shell);
  // Different setup and hold margins: upstream takes one margin
  // with -setup/-hold as flags, so the row emits two lines.
  ASSERT_TRUE(shell.Run("set_data_check", {"-from", "d", "-to", "q",
                                           "-setup", "1", "-hold", "0.5"})
                  .ok);
  // Equal margins emit one line with both flags.
  ASSERT_TRUE(shell.Run("set_data_check", {"-from", "d", "-to", "q",
                                           "-setup", "0.5", "-hold", "0.5"})
                  .ok);
  const std::string path = dir.Path("data-check.sdc");
  const CommandResult written = shell.Run("write_sdc", {path});
  ASSERT_TRUE(written.ok) << written.message;
  EXPECT_EQ(written.payload, "sdc=" + path + " constraints=2 skipped=0");
  const std::string text = ReadTextFile(path);
  EXPECT_NE(text.find("set_data_check -from [get_ports d] -to [get_ports "
                      "q] -setup 1\n"),
            std::string::npos);
  EXPECT_NE(text.find("set_data_check -from [get_ports d] -to [get_ports "
                      "q] -hold 0.5\n"),
            std::string::npos);
  EXPECT_NE(text.find("set_data_check -from [get_ports d] -to [get_ports "
                      "q] -setup -hold 0.5\n"),
            std::string::npos);
}

TEST(WriteSdc, SkipsAreReportedNeverSilent) {
  TimingTempDir dir;
  Shell shell;
  BuildWriteSdcDesign(shell);
  ASSERT_TRUE(shell.Run("bind_clock", {"sys", "clk"}).ok);
  ASSERT_TRUE(shell.Run("create_clock", {"-period", "10", "missing"}).ok);
  ASSERT_TRUE(shell.Run("create_clock", {"-period", "10", "clk_net"}).ok);
  ASSERT_TRUE(shell.Run("add_constraint", {"false_path", "fp1", "clk"}).ok);
  const std::string path = dir.Path("skipped.sdc");
  const CommandResult written = shell.Run("write_sdc", {path});
  ASSERT_TRUE(written.ok) << written.message;
  EXPECT_NE(written.payload.find("constraints=0 skipped=4"),
            std::string::npos);
  EXPECT_NE(written.payload.find("skipped: clock sys clk (construction "
                                 "record, not an SDC clock)"),
            std::string::npos);
  EXPECT_NE(written.payload.find("skipped: clock missing missing "
                                 "(unresolved target)"),
            std::string::npos);
  EXPECT_NE(written.payload.find("skipped: clock clk_net clk_net (clock "
                                 "target is not a port or pin)"),
            std::string::npos);
  EXPECT_NE(written.payload.find("skipped: false_path fp1 clk (no stored "
                                 "parameters)"),
            std::string::npos);
  const std::string text = ReadTextFile(path);
  EXPECT_EQ(text.find("create_clock"), std::string::npos);
  EXPECT_NE(text.find("# Skipped rows (not emitted):"), std::string::npos);
  EXPECT_NE(text.find("#   skipped: clock sys clk (construction record, "
                      "not an SDC clock)"),
            std::string::npos);
}

TEST(WriteSdc, FailureModes) {
  TimingTempDir dir;
  Shell shell;
  BuildWriteSdcDesign(shell);
  const CommandResult unknown =
      shell.Run("write_sdc", {"-bogus", "out.sdc"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kInvalidArgument);
  const CommandResult extra = shell.Run("write_sdc", {"a.sdc", "b.sdc"});
  ASSERT_FALSE(extra.ok);
  EXPECT_EQ(extra.diag, Diag::kInvalidArgument);
  const CommandResult none = shell.Run("write_sdc", {});
  ASSERT_FALSE(none.ok);
  EXPECT_EQ(none.diag, Diag::kInvalidArgument);
  const CommandResult unwritable =
      shell.Run("write_sdc", {"/nonexistent-dir-xyz/out.sdc"});
  ASSERT_FALSE(unwritable.ok);
  EXPECT_EQ(unwritable.diag, Diag::kIoError);
}

TEST(WriteSdc, CompressWritesGzip) {
  TimingTempDir dir;
  Shell shell;
  BuildWriteSdcDesign(shell);
  ASSERT_TRUE(shell.Run("create_clock", {"-period", "10", "clk"}).ok);
  const std::string path = dir.Path("out.sdc.gz");
  const CommandResult written =
      shell.Run("write_sdc", {"-compress", path});
  ASSERT_TRUE(written.ok) << written.message;
  EXPECT_EQ(written.payload, "sdc=" + path + " constraints=1 skipped=0");
  std::ifstream in(path, std::ios::binary);
  ASSERT_TRUE(in.good());
  char magic[2] = {0, 0};
  in.read(magic, 2);
  EXPECT_EQ(static_cast<unsigned char>(magic[0]), 0x1f);
  EXPECT_EQ(static_cast<unsigned char>(magic[1]), 0x8b);
}

TEST(WriteSdc, RoundTripMatchesHandWrittenSdc) {
  TimingTempDir dir;
  Shell author;
  BuildWriteSdcDesign(author);
  ASSERT_TRUE(author.Run("create_clock", {"-period", "10", "clk"}).ok);
  const std::string path = dir.Path("roundtrip.sdc");
  ASSERT_TRUE(author.Run("write_sdc", {path}).ok);
  // A fresh shell reads the emitted file and runs timing on it: the
  // slack must match the hand-written fixture SDC exactly.
  Shell reader;
  ASSERT_TRUE(
      reader.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(reader.Run("read_liberty",
                         {"tt", dir.Write("cells.lib", kTimingLiberty)})
                    .ok);
  ASSERT_TRUE(reader.Run("read_verilog",
                         {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  ASSERT_TRUE(reader.Run("read_sdc", {path}).ok);
  const CommandResult run = reader.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  const auto payload_number = [&run](const std::string& key) {
    const std::size_t at = run.payload.find(key + "=");
    EXPECT_NE(at, std::string::npos) << "missing " << key;
    if (at == std::string::npos) return 0.0;
    return std::stod(run.payload.substr(at + key.size() + 1));
  };
  EXPECT_NEAR(payload_number("worst_slack_ns"), 9.4, 1e-6);
  EXPECT_NEAR(payload_number("worst_hold_slack_ns"), 0.45, 1e-6);
}

TEST(WriteSdc, CompressedRoundTripThroughSta) {
  TimingTempDir dir;
  Shell author;
  BuildWriteSdcDesign(author);
  ASSERT_TRUE(author.Run("create_clock", {"-period", "10", "clk"}).ok);
  const std::string path = dir.Path("timing.sdc.gz");
  ASSERT_TRUE(author.Run("write_sdc", {"-compress", path}).ok);
  Shell reader;
  ASSERT_TRUE(
      reader.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(reader.Run("read_liberty",
                         {"tt", dir.Write("cells.lib", kTimingLiberty)})
                    .ok);
  ASSERT_TRUE(reader.Run("read_verilog",
                         {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  ASSERT_TRUE(reader.Run("read_sdc", {path}).ok);
  const CommandResult run = reader.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  const std::size_t at = run.payload.find("worst_slack_ns=");
  ASSERT_NE(at, std::string::npos);
  EXPECT_NEAR(std::stod(run.payload.substr(at + 15)), 9.4, 1e-6);
}

// ---- check_timing (Immediate unit 4, review item I1) ----------------
// Every valid scenario and failure mode gets coverage: the
// verdict rules, each runnable check, the not-run reporting,
// the include/exclude set algebra, and the option failures.

// The shared check_timing fixture: a clock port, two data
// inputs, and one output.
void BuildCheckDesign(Shell& shell) {
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"a", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"b", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"y", "out"}).ok);
}

TEST(CheckTiming, NoDesignFailsFast) {
  Shell shell;
  const CommandResult result = shell.Run("check_timing");
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kUnclosedDesign);
}

TEST(CheckTiming, EmptyDesignIsIncompleteNotPass) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  const CommandResult result = shell.Run("check_timing");
  ASSERT_TRUE(result.ok) << result.message;
  // Nothing to find, but four default checks cannot run, so the
  // verdict is incomplete, never a clean pass.
  EXPECT_NE(result.payload.find("verdict=incomplete"), std::string::npos);
  EXPECT_NE(result.payload.find("check=no_input_delay status=pass "
                               "findings=0"),
            std::string::npos);
  EXPECT_NE(result.payload.find("check=no_output_delay status=pass "
                               "findings=0"),
            std::string::npos);
  EXPECT_NE(result.payload.find("check=unconstrained_endpoints "
                               "status=pass findings=0"),
            std::string::npos);
  EXPECT_NE(result.payload.find("check=generated_clocks status=pass "
                               "findings=0"),
            std::string::npos);
  EXPECT_NE(result.payload.find(
                "check=loops status=not_run findings=0 reason="),
            std::string::npos);
  EXPECT_NE(result.payload.find("check=no_driving_cell status=not_run"),
            std::string::npos);
  EXPECT_NE(result.payload.find("check=partial_input_delay "
                               "status=not_run"),
            std::string::npos);
  EXPECT_NE(result.payload.find("check=pulse_clock_cell_type "
                               "status=not_run"),
            std::string::npos);
}

TEST(CheckTiming, NoInputDelayFlagsUncoveredPorts) {
  Shell shell;
  BuildCheckDesign(shell);
  ASSERT_TRUE(shell.Run("create_clock", {"-period", "10", "clk"}).ok);
  ASSERT_TRUE(
      shell.Run("add_constraint", {"input_delay", "d_a", "a"}).ok);
  const CommandResult result =
      shell.Run("check_timing", {"-verbose"});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("verdict=fail"), std::string::npos);
  EXPECT_NE(result.payload.find("check=no_input_delay status=fail "
                               "findings=1"),
            std::string::npos);
  EXPECT_NE(result.payload.find("finding=no_input_delay b missing bound "
                               "input_delay"),
            std::string::npos);
  // The clock port is excluded: it needs no input delay.
  EXPECT_EQ(result.payload.find("finding=no_input_delay clk"),
            std::string::npos);
  // The output is missing its output delay and has no covering
  // constraint at all.
  EXPECT_NE(result.payload.find("check=no_output_delay status=fail "
                               "findings=1"),
            std::string::npos);
  EXPECT_NE(result.payload.find("finding=no_output_delay y missing bound "
                               "output_delay"),
            std::string::npos);
  EXPECT_NE(result.payload.find("check=unconstrained_endpoints "
                               "status=fail findings=1"),
            std::string::npos);
  EXPECT_NE(result.payload.find("finding=unconstrained_endpoints y no "
                               "covering constraint"),
            std::string::npos);
}

TEST(CheckTiming, FullCoveragePassesRunnableChecks) {
  Shell shell;
  BuildCheckDesign(shell);
  ASSERT_TRUE(shell.Run("create_clock", {"-period", "10", "clk"}).ok);
  ASSERT_TRUE(
      shell.Run("add_constraint", {"input_delay", "d_a", "a"}).ok);
  ASSERT_TRUE(
      shell.Run("add_constraint", {"input_delay", "d_b", "b"}).ok);
  ASSERT_TRUE(
      shell.Run("add_constraint", {"output_delay", "d_y", "y"}).ok);
  const CommandResult result = shell.Run("check_timing");
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("check=no_input_delay status=pass "
                               "findings=0"),
            std::string::npos);
  EXPECT_NE(result.payload.find("check=no_output_delay status=pass "
                               "findings=0"),
            std::string::npos);
  EXPECT_NE(result.payload.find("check=unconstrained_endpoints "
                               "status=pass findings=0"),
            std::string::npos);
  EXPECT_NE(result.payload.find("check=generated_clocks status=pass "
                               "findings=0"),
            std::string::npos);
  // Still incomplete: the four un-runnable default checks did
  // not run, and that is never a clean pass.
  EXPECT_NE(result.payload.find("verdict=incomplete"), std::string::npos);
}

TEST(CheckTiming, UnconstrainedEndpointsExemptions) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"y1", "out"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"y2", "out"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"y3", "out"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"y4", "out"}).ok);
  ASSERT_TRUE(
      shell.Run("add_constraint", {"max_delay", "m1", "y1"}).ok);
  ASSERT_TRUE(
      shell.Run("add_constraint", {"false_path", "f2", "y2"}).ok);
  ASSERT_TRUE(
      shell.Run("add_constraint", {"output_delay", "d3", "y3"}).ok);
  const CommandResult result =
      shell.Run("check_timing", {"-verbose"});
  ASSERT_TRUE(result.ok) << result.message;
  // y1 has a max delay, so it is not unconstrained, but it is
  // still missing its output delay.
  EXPECT_EQ(result.payload.find("finding=unconstrained_endpoints y1"),
            std::string::npos);
  EXPECT_NE(result.payload.find("finding=no_output_delay y1"),
            std::string::npos);
  // y2 is deliberately false-pathed: an exemption, not a
  // missing requirement.
  EXPECT_EQ(result.payload.find("finding=unconstrained_endpoints y2"),
            std::string::npos);
  // y3 has its output delay: neither check flags it.
  EXPECT_EQ(result.payload.find("finding=no_output_delay y3"),
            std::string::npos);
  EXPECT_EQ(result.payload.find("finding=unconstrained_endpoints y3"),
            std::string::npos);
  // y4 has nothing: both checks flag it.
  EXPECT_NE(result.payload.find("finding=no_output_delay y4"),
            std::string::npos);
  EXPECT_NE(result.payload.find("finding=unconstrained_endpoints y4"),
            std::string::npos);
}

TEST(CheckTiming, GeneratedClockMasterAndSource) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"div", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"div2", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"div3", "in"}).ok);
  ASSERT_TRUE(
      shell.Run("create_clock",
                {"-period", "10", "-name", "sys", "clk"})
          .ok);
  // A well-formed generated clock passes.
  ASSERT_TRUE(shell.Run("create_generated_clock",
                        {"-source", "clk", "-master_clock", "sys",
                         "-divide_by", "2", "div"})
                  .ok);
  const CommandResult clean = shell.Run("check_timing");
  ASSERT_TRUE(clean.ok) << clean.message;
  EXPECT_NE(clean.payload.find("check=generated_clocks status=pass "
                              "findings=0"),
            std::string::npos);
  // An undefined master clock is a finding.
  ASSERT_TRUE(shell.Run("create_generated_clock",
                        {"-source", "clk", "-master_clock", "nope",
                         "-divide_by", "2", "div2"})
                  .ok);
  const CommandResult missing_master =
      shell.Run("check_timing", {"-verbose"});
  ASSERT_TRUE(missing_master.ok) << missing_master.message;
  EXPECT_NE(missing_master.payload.find(
                "check=generated_clocks status=fail findings=1"),
            std::string::npos);
  EXPECT_NE(missing_master.payload.find(
                "finding=generated_clocks div2 master clock nope is "
                "not defined"),
            std::string::npos);
  // A source that names no design object is a finding, and a
  // combinational generated clock needs no master.
  ASSERT_TRUE(shell.Run("create_generated_clock",
                        {"-source", "ghost", "-master_clock", "sys",
                         "-divide_by", "2", "div3"})
                  .ok);
  const CommandResult missing_source =
      shell.Run("check_timing", {"-verbose"});
  ASSERT_TRUE(missing_source.ok) << missing_source.message;
  EXPECT_NE(missing_source.payload.find(
                "finding=generated_clocks div3 source ghost does not "
                "exist in the design"),
            std::string::npos);
}

TEST(CheckTiming, GeneratedClockCombinationalNeedsNoMaster) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"div", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_generated_clock",
                        {"-source", "clk", "-combinational", "div"})
                  .ok);
  const CommandResult result = shell.Run("check_timing");
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("check=generated_clocks status=pass "
                              "findings=0"),
            std::string::npos);
}

TEST(CheckTiming, GeneratedClockUnresolvedTargetIsAFinding) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(
      shell.Run("create_clock",
                {"-period", "10", "-name", "sys", "clk"})
          .ok);
  ASSERT_TRUE(shell.Run("create_generated_clock",
                        {"-source", "clk", "-master_clock", "sys",
                         "-divide_by", "2", "ghost"})
                  .ok);
  const CommandResult result =
      shell.Run("check_timing", {"-verbose"});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("check=generated_clocks status=fail "
                              "findings=1"),
            std::string::npos);
  EXPECT_NE(result.payload.find("finding=generated_clocks ghost target "
                              "ghost is unresolved"),
            std::string::npos);
}

TEST(CheckTiming, MulticyclePathIsOptional) {
  Shell shell;
  BuildCheckDesign(shell);
  ASSERT_TRUE(
      shell.Run("add_constraint", {"multicycle", "mc1", "ghost"}).ok);
  // Optional checks do not run by default.
  const CommandResult plain = shell.Run("check_timing");
  ASSERT_TRUE(plain.ok) << plain.message;
  EXPECT_EQ(plain.payload.find("check=multicycle_path"),
            std::string::npos);
  // Included, the unresolved multicycle row is a finding.
  const CommandResult included = shell.Run(
      "check_timing", {"-include", "multicycle_path", "-verbose"});
  ASSERT_TRUE(included.ok) << included.message;
  EXPECT_NE(included.payload.find("check=multicycle_path status=fail "
                                 "findings=1"),
            std::string::npos);
  EXPECT_NE(included.payload.find(
                "finding=multicycle_path mc1 target ghost is unresolved"),
            std::string::npos);
  // A bound multicycle row passes.
  ASSERT_TRUE(
      shell.Run("add_constraint", {"multicycle", "mc2", "y"}).ok);
  const CommandResult bound = shell.Run(
      "check_timing", {"-include", "multicycle_path"});
  ASSERT_TRUE(bound.ok) << bound.message;
  EXPECT_NE(bound.payload.find("check=multicycle_path status=fail "
                              "findings=1"),
            std::string::npos);
}

TEST(CheckTiming, IncludeExcludeAndFailureModes) {
  Shell shell;
  BuildCheckDesign(shell);
  // Excluding a default check removes it from the output.
  const CommandResult excluded =
      shell.Run("check_timing", {"-exclude", "no_input_delay"});
  ASSERT_TRUE(excluded.ok) << excluded.message;
  EXPECT_EQ(excluded.payload.find("check=no_input_delay"),
            std::string::npos);
  EXPECT_NE(excluded.payload.find("check=no_output_delay"),
            std::string::npos);
  // Including an optional check adds it, in table order after
  // the defaults.
  const CommandResult included = shell.Run(
      "check_timing", {"-include", "multicycle_path"});
  ASSERT_TRUE(included.ok) << included.message;
  EXPECT_NE(included.payload.find("check=multicycle_path status=pass "
                                 "findings=0"),
            std::string::npos);
  const std::vector<std::pair<std::vector<std::string>, Diag>> bad = {
      {{"-include", "no_such_check"}, Diag::kNotFound},  // unknown check
      {{"-exclude", "no_such_check"}, Diag::kNotFound},  // unknown check
      {{"-exclude", "multicycle_path"},
       Diag::kNotFound},  // not in the run
      {{"-exclude", "clock_crossing"},
       Diag::kNotFound},  // not in the run
      {{"-verbose", "-summary"},
       Diag::kInvalidArgument},  // conflicting forms
      {{"stray"}, Diag::kInvalidArgument},  // positional argument
      {{"-exclude", "generated_clocks", "-exclude", "loops",
        "-exclude", "no_driving_cell", "-exclude", "no_input_delay",
        "-exclude", "no_output_delay", "-exclude", "partial_input_delay",
        "-exclude", "pulse_clock_cell_type", "-exclude",
        "unconstrained_endpoints"},
       Diag::kInvalidArgument},  // empty run set
  };
  for (const std::pair<std::vector<std::string>, Diag>& entry : bad) {
    const CommandResult result = shell.Run("check_timing", entry.first);
    ASSERT_FALSE(result.ok) << "args accepted: " << result.payload;
    EXPECT_EQ(result.diag, entry.second);
  }
  // The unknown-check failure names the known checks.
  const CommandResult unknown =
      shell.Run("check_timing", {"-include", "no_such_check"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_NE(unknown.message.find("known checks: "), std::string::npos);
  EXPECT_NE(unknown.message.find("unconstrained_endpoints"),
            std::string::npos);}

// ---- waivers (waiver-model unit) ---------------------------------
// The waiver commands and their report integration: exact
// matching, derived status, and the waived/unwaived split in
// every report that carries violations.

// Sets one waiver with the standard reason and approver, with
// an optional scene.
CommandResult SetWaiver(Shell& shell, const std::string& name,
                        const std::string& kind, const std::string& klass,
                        const std::string& target,
                        const std::string& scene = "") {
  std::vector<std::string> args = {"-kind",    kind,  "-class", klass,
                                   "-target",  target, "-reason", "accepted",
                                   "-approved_by", "mtmoreira", "-name",
                                   name};
  if (!scene.empty()) {
    args.push_back("-scene");
    args.push_back(scene);
  }
  return shell.Run("set_waiver", args);
}

TEST(Waivers, SetWaiverStoresRecordAndValidates) {
  Shell shell;
  // No design: set_waiver needs one, as add_constraint does.
  EXPECT_FALSE(SetWaiver(shell, "w1", "timing", "max_delay", "r2/D").ok);
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  const CommandResult added =
      SetWaiver(shell, "w-r2", "timing", "max_delay", "r2/D", "func_tt");
  ASSERT_TRUE(added.ok) << added.message;
  EXPECT_EQ(added.payload, "waiver=1 name=w-r2 status=unmatched matches=0");
  const CommandResult listed = shell.Run("list_waivers");
  ASSERT_TRUE(listed.ok) << listed.message;
  EXPECT_NE(listed.payload.find(
                "waiver=1 name=w-r2 kind=timing class=max_delay "
                "target=r2/D scene=func_tt status=unmatched matches=0 "
                "reason=accepted approved_by=mtmoreira expires=- "
                "created_revision="),
            std::string::npos);
  // No run has happened, so the timing waiver is unevaluated.
  EXPECT_NE(listed.payload.find("evaluated=none"), std::string::npos);
  const CommandResult covered = shell.Run("waiver_coverage");
  ASSERT_TRUE(covered.ok) << covered.message;
  EXPECT_EQ(covered.payload, "total=1 active=0 unmatched=1 expired=0");
  // A duplicate name fails fast; a change means remove then set.
  const CommandResult dup =
      SetWaiver(shell, "w-r2", "timing", "min_delay", "r2/D");
  EXPECT_FALSE(dup.ok);
  EXPECT_EQ(dup.diag, Diag::kInvalidArgument);
  EXPECT_NE(dup.message.find("duplicate waiver name: w-r2"),
            std::string::npos);
  // Unknown kind, the path kind (not in v1), unknown class for
  // the kind, unknown scene, malformed expiry, empty reason,
  // empty approver, unknown option, and a missing required
  // option all fail fast with the argument code and the reason
  // named.
  const CommandResult bad_kind =
      SetWaiver(shell, "w2", "bogus", "max_delay", "r2/D");
  EXPECT_FALSE(bad_kind.ok);
  EXPECT_EQ(bad_kind.diag, Diag::kInvalidArgument);
  EXPECT_NE(bad_kind.message.find("unknown waiver kind: bogus"),
            std::string::npos);
  const CommandResult path_kind =
      SetWaiver(shell, "w2", "path", "max_delay", "r2/D");
  EXPECT_FALSE(path_kind.ok);
  EXPECT_EQ(path_kind.diag, Diag::kInvalidArgument);
  EXPECT_NE(path_kind.message.find("kind path is not in v1"),
            std::string::npos);
  const CommandResult bad_class =
      SetWaiver(shell, "w2", "timing", "no_such_class", "r2/D");
  EXPECT_FALSE(bad_class.ok);
  EXPECT_EQ(bad_class.diag, Diag::kInvalidArgument);
  EXPECT_NE(bad_class.message.find(
                "unknown waiver class for kind timing: no_such_class"),
            std::string::npos);
  const CommandResult bad_scene =
      SetWaiver(shell, "w2", "check", "max_delay", "b");
  EXPECT_FALSE(bad_scene.ok);
  EXPECT_EQ(bad_scene.diag, Diag::kInvalidArgument);
  EXPECT_NE(bad_scene.message.find("unknown waiver class for kind check"),
            std::string::npos);
  const CommandResult unknown_scene =
      SetWaiver(shell, "w2", "timing", "max_delay", "r2/D",
                "no_such_scene");
  EXPECT_FALSE(unknown_scene.ok);
  EXPECT_EQ(unknown_scene.diag, Diag::kInvalidArgument);
  EXPECT_NE(unknown_scene.message.find("unknown scenario: no_such_scene"),
            std::string::npos);
  const CommandResult bad_expiry = shell.Run(
      "set_waiver",
      {"-kind", "timing", "-class", "max_delay", "-target", "r2/D",
       "-expires", "31-01-2027", "-reason", "accepted", "-approved_by",
       "mtmoreira", "-name", "w2"});
  EXPECT_FALSE(bad_expiry.ok);
  EXPECT_EQ(bad_expiry.diag, Diag::kInvalidArgument);
  EXPECT_NE(bad_expiry.message.find(
                "malformed expiry date, want YYYY-MM-DD: 31-01-2027"),
            std::string::npos);
  const CommandResult no_reason = shell.Run(
      "set_waiver",
      {"-kind", "timing", "-class", "max_delay", "-target", "r2/D",
       "-reason", "", "-approved_by", "mtmoreira", "-name", "w2"});
  EXPECT_FALSE(no_reason.ok);
  EXPECT_EQ(no_reason.diag, Diag::kInvalidArgument);
  EXPECT_NE(no_reason.message.find("a waiver needs a reason"),
            std::string::npos);
  const CommandResult no_approver = shell.Run(
      "set_waiver",
      {"-kind", "timing", "-class", "max_delay", "-target", "r2/D",
       "-reason", "accepted", "-approved_by", "", "-name", "w2"});
  EXPECT_FALSE(no_approver.ok);
  EXPECT_EQ(no_approver.diag, Diag::kInvalidArgument);
  EXPECT_NE(no_approver.message.find("a waiver needs an approver"),
            std::string::npos);
  const CommandResult bad_option = shell.Run(
      "set_waiver",
      {"-kind", "timing", "-class", "max_delay", "-target", "r2/D",
       "-bogus", "1", "-reason", "accepted", "-approved_by",
       "mtmoreira", "-name", "w2"});
  EXPECT_FALSE(bad_option.ok);
  EXPECT_EQ(bad_option.diag, Diag::kInvalidArgument);
  EXPECT_NE(bad_option.message.find("set_waiver: unknown option: -bogus"),
            std::string::npos);
  const CommandResult missing_option = shell.Run(
      "set_waiver",
      {"-kind", "timing", "-class", "max_delay", "-target", "r2/D",
       "-reason", "accepted", "-approved_by", "mtmoreira"});
  EXPECT_FALSE(missing_option.ok);
  EXPECT_EQ(missing_option.diag, Diag::kInvalidArgument);
  EXPECT_NE(missing_option.message.find("set_waiver: option -name is "
                                        "required"),
            std::string::npos);
  // Expiry: a waiver past its date reports expired; one dated
  // far ahead does not. The dates are far past and far future
  // so the test does not depend on the run date.
  ASSERT_TRUE(shell.Run("set_waiver",
                        {"-kind", "timing", "-class", "min_delay",
                         "-target", "r2/D", "-expires", "2000-01-01",
                         "-reason", "accepted", "-approved_by",
                         "mtmoreira", "-name", "w-old"})
                  .ok);
  ASSERT_TRUE(shell.Run("set_waiver",
                        {"-kind", "timing", "-class", "min_delay",
                         "-target", "r2/D", "-expires", "2099-01-01",
                         "-reason", "accepted", "-approved_by",
                         "mtmoreira", "-name", "w-new"})
                  .ok);
  const CommandResult listed2 = shell.Run("list_waivers");
  ASSERT_TRUE(listed2.ok) << listed2.message;
  EXPECT_NE(listed2.payload.find("name=w-old"), std::string::npos);
  EXPECT_NE(listed2.payload.find("status=expired"), std::string::npos);
  EXPECT_NE(listed2.payload.find("expires=2000-01-01"),
            std::string::npos);
  const CommandResult covered2 = shell.Run("waiver_coverage");
  EXPECT_EQ(covered2.payload, "total=3 active=0 unmatched=2 expired=1");
  // remove_waiver: an unknown name fails fast naming the
  // existing names.
  const CommandResult unknown = shell.Run("remove_waiver", {"nope"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kNotFound);
  EXPECT_NE(unknown.message.find("unknown waiver: nope"),
            std::string::npos);
  EXPECT_NE(unknown.message.find("known waivers: w-r2, w-old, w-new"),
            std::string::npos);
  const CommandResult removed = shell.Run("remove_waiver", {"w-r2"});
  ASSERT_TRUE(removed.ok) << removed.message;
  EXPECT_EQ(removed.payload, "removed=w-r2 waivers=2");
  ASSERT_TRUE(shell.Run("remove_waiver", {"w-old"}).ok);
  ASSERT_TRUE(shell.Run("remove_waiver", {"w-new"}).ok);
  EXPECT_EQ(shell.Run("list_waivers").payload, "waivers=0");
  EXPECT_EQ(shell.Run("waiver_coverage").payload,
            "total=0 active=0 unmatched=0 expired=0");
}

TEST(Waivers, CheckNamesAreTheVocabulary) {
  Shell shell;
  BuildCheckDesign(shell);
  // Every check_timing check name is a valid check-waiver class;
  // a bogus name, and a timing class used as a check class, fail.
  static const char* kChecks[] = {
      "generated_clocks", "loops", "no_driving_cell",
      "no_input_delay", "no_output_delay", "partial_input_delay",
      "pulse_clock_cell_type", "unconstrained_endpoints",
      "case_analysis", "clock_crossing", "gated_clock",
      "multiple_clock", "multicycle_path",
  };
  for (std::size_t i = 0; i < sizeof(kChecks) / sizeof(kChecks[0]);
       ++i) {
    const CommandResult added = SetWaiver(
        shell, "w" + std::to_string(i), "check", kChecks[i], "b");
    ASSERT_TRUE(added.ok) << "check " << kChecks[i] << ": "
                          << added.message;
  }
  EXPECT_FALSE(SetWaiver(shell, "w-bogus", "check", "no_such_check", "b")
                   .ok);
  EXPECT_FALSE(SetWaiver(shell, "w-wrong", "check", "max_delay", "b").ok);
  // One waiver is active: the design leaves b without an input
  // delay, so the no_input_delay waiver on b matches. The other
  // twelve match nothing right now.
  EXPECT_EQ(shell.Run("waiver_coverage").payload,
            "total=13 active=1 unmatched=12 expired=0");
}

TEST(Waivers, ReportConstraintWaivesSetupViolation) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  BuildReportConstraintDesign(shell, dir, kTimingLiberty,
                              kTimingSdcTight);
  ASSERT_TRUE(SetWaiver(shell, "w-r2", "timing", "max_delay", "r2/D",
                        "func_tt")
                  .ok);
  const CommandResult report = shell.Run("report_constraint", {});
  ASSERT_TRUE(report.ok) << report.message;
  // The violation is waived: no unwaived violator, the measured
  // worst slack still named, the waived cost carried separately.
  EXPECT_NE(report.payload.find("scene=func_tt violations=0 "
                                "worst_slack_ns=-0.1 waived=1"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt class=max_delay "
                                "violator=- slack=none cost=0 weight=1 "
                                "violations=0 waived=1 waived_cost=0.1"),
            std::string::npos);
  // The waived endpoint stays listed, with its waiver name, and
  // the critical range holds no unwaived violator.
  EXPECT_NE(report.payload.find("Waived violations (max_delay)"),
            std::string::npos);
  EXPECT_NE(report.payload.find("r2/D"), std::string::npos);
  EXPECT_NE(report.payload.find("w-r2"), std::string::npos);
  EXPECT_EQ(report.payload.find("Critical range (max_delay)"),
            std::string::npos);
  EXPECT_NE(report.payload.find("waivers unmatched: none"),
            std::string::npos);
  // report_constraint runs its own analysis: it does not feed
  // the session's last results, so list_waivers still shows the
  // waiver unevaluated.
  EXPECT_NE(shell.Run("list_waivers").payload.find("status=unmatched "
                                                   "matches=0"),
            std::string::npos);
  // The same fixture without the waiver reports unwaived.
  TimingTempDir dir2;
  Shell plain;
  BuildReportConstraintDesign(plain, dir2, kTimingLiberty,
                              kTimingSdcTight);
  const CommandResult plain_report = plain.Run("report_constraint", {});
  ASSERT_TRUE(plain_report.ok) << plain_report.message;
  EXPECT_NE(plain_report.payload.find("scene=func_tt violations=1 "
                                      "worst_slack_ns=-0.1 waived=0"),
            std::string::npos);
  EXPECT_NE(plain_report.payload.find("waivers unmatched: none"),
            std::string::npos);
}

TEST(Waivers, ReportQorWaivesSetupViolation) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  BuildReportConstraintDesign(shell, dir, kTimingLiberty,
                              kTimingSdcTight);
  ASSERT_TRUE(SetWaiver(shell, "w-r2", "timing", "max_delay", "r2/D",
                        "func_tt")
                  .ok);
  const CommandResult report = shell.Run("report_qor", {});
  ASSERT_TRUE(report.ok) << report.message;
  // The group violating-path count drops by one, the waived count
  // rises by one, and the union TNS is the unwaived TNS.
  EXPECT_NE(report.payload.find("scene=func_tt group=clk check=setup "
                                "wns="),
            std::string::npos);
  EXPECT_NE(report.payload.find("tns=0 violating_paths=0 waived=1"),
            std::string::npos);
  EXPECT_NE(report.payload.find("union_tns=0 union_endpoints=0"),
            std::string::npos);
  EXPECT_NE(report.payload.find("union_waived=1"), std::string::npos);
  EXPECT_NE(report.payload.find("hold_union_waived=0"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt drc=max_transition "
                                "violations=0 worst_slack=no limit "
                                "waived=0"),
            std::string::npos);
  EXPECT_NE(report.payload.find("waivers unmatched: none"),
            std::string::npos);
}

TEST(Waivers, ReportAnalysisCoverageWaivesUntestedRow) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  BuildReportConstraintDesign(shell, dir, kTimingLiberty, kTimingSdc);
  ASSERT_TRUE(SetWaiver(shell, "w-cov", "coverage", "setup", "r1/D",
                        "func_tt")
                  .ok);
  const CommandResult report = shell.Run("report_analysis_coverage", {});
  ASSERT_TRUE(report.ok) << report.message;
  // The detail row carries the waiver name, the summary still
  // counts the row as untested, and the type row carries the
  // waived count.
  EXPECT_NE(report.payload.find(
                "scene=func_tt pin=r1/D related=r1/CK type=setup "
                "status=untested reason=no_startpoint_clock "
                "waived=w-cov"),
            std::string::npos);
  EXPECT_NE(report.payload.find(
                "scene=func_tt pin=r2/D related=r2/CK type=setup "
                "status=tested reason=- waived=-"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt type=setup tested=1 "
                                "untested=1 percent=50.0 waived=1"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=func_tt checks=4 tested=2 "
                                "untested=2"),
            std::string::npos);
  EXPECT_NE(report.payload.find("waivers unmatched: none"),
            std::string::npos);
}

TEST(Waivers, CheckTimingWaivedFindingsPass) {
  Shell shell;
  BuildCheckDesign(shell);
  ASSERT_TRUE(shell.Run("create_clock", {"-period", "10", "clk"}).ok);
  ASSERT_TRUE(
      shell.Run("add_constraint", {"input_delay", "d_a", "a"}).ok);
  // The four not_run default checks never pass, so exclude them:
  // the verdict then turns on the runnable checks alone.
  const std::vector<std::string> runnable = {
      "-exclude", "loops", "-exclude", "no_driving_cell",
      "-exclude", "partial_input_delay", "-exclude",
      "pulse_clock_cell_type"};
  const CommandResult control = shell.Run("check_timing", runnable);
  ASSERT_TRUE(control.ok) << control.message;
  EXPECT_NE(control.payload.find("verdict=fail waived=0"),
            std::string::npos);
  ASSERT_TRUE(SetWaiver(shell, "w-in", "check", "no_input_delay", "b")
                  .ok);
  // One waiver down: the other findings still fail the gate.
  std::vector<std::string> one = runnable;
  one.push_back("-verbose");
  const CommandResult partial = shell.Run("check_timing", one);
  ASSERT_TRUE(partial.ok) << partial.message;
  EXPECT_NE(partial.payload.find("verdict=fail waived=1"),
            std::string::npos);
  EXPECT_NE(partial.payload.find("check=no_input_delay status=fail "
                                "findings=1 waived=1"),
            std::string::npos);
  EXPECT_NE(partial.payload.find("check=no_output_delay status=fail "
                                "findings=1 waived=0"),
            std::string::npos);
  ASSERT_TRUE(SetWaiver(shell, "w-out", "check", "no_output_delay", "y")
                  .ok);
  ASSERT_TRUE(SetWaiver(shell, "w-unc", "check",
                        "unconstrained_endpoints", "y")
                  .ok);
  // Every finding waived: the verdict is pass with the waived
  // count named, never a fourth verdict.
  const CommandResult waived = shell.Run("check_timing", one);
  ASSERT_TRUE(waived.ok) << waived.message;
  EXPECT_NE(waived.payload.find("verdict=pass waived=3"),
            std::string::npos);
  // Per-check status stays raw (fail iff findings non-empty);
  // the waived count rides alongside.
  EXPECT_NE(waived.payload.find("check=no_input_delay status=fail "
                                "findings=1 waived=1"),
            std::string::npos);
  EXPECT_NE(waived.payload.find("check=no_output_delay status=fail "
                                "findings=1 waived=1"),
            std::string::npos);
  EXPECT_NE(waived.payload.find("check=unconstrained_endpoints "
                                "status=fail findings=1 waived=1"),
            std::string::npos);
  EXPECT_NE(waived.payload.find("finding=no_input_delay b missing "
                                "bound input_delay waived=w-in"),
            std::string::npos);
  EXPECT_NE(waived.payload.find("finding=no_output_delay y missing "
                                "bound output_delay waived=w-out"),
            std::string::npos);
  EXPECT_NE(waived.payload.find("finding=unconstrained_endpoints y "
                                "no covering constraint waived=w-unc"),
            std::string::npos);
  EXPECT_NE(waived.payload.find("waivers_unmatched=none"),
            std::string::npos);
}

TEST(Waivers, TimingSummaryWaivesPath) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  BuildReportConstraintDesign(shell, dir, kTimingLiberty,
                              kTimingSdcTight);
  const CommandResult run = shell.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  ASSERT_TRUE(SetWaiver(shell, "w-r2", "timing", "max_delay", "r2/D",
                        "func_tt")
                  .ok);
  const CommandResult summary = shell.Run("timing_summary", {});
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find("scene=func_tt class=max_delay "
                                 "violator=- slack=none cost=0 weight=1 "
                                 "violations=0 waived=1"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("path scene=func_tt check=setup "
                                 "endpoint=r2/D"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("waived=w-r2"), std::string::npos);
  EXPECT_NE(summary.payload.find("scene=func_tt waivers_unmatched=none"),
            std::string::npos);
  // Against the last run, the waiver is active with one match.
  const CommandResult listed = shell.Run("list_waivers");
  ASSERT_TRUE(listed.ok) << listed.message;
  EXPECT_NE(listed.payload.find("name=w-r2 kind=timing class=max_delay "
                                "target=r2/D scene=func_tt status=active "
                                "matches=1"),
            std::string::npos);
  EXPECT_NE(listed.payload.find("evaluated=run"), std::string::npos);
  const CommandResult covered = shell.Run("waiver_coverage");
  EXPECT_EQ(covered.payload, "total=1 active=1 unmatched=0 expired=0");
}

TEST(Waivers, ListWaiversNamesUnmatchedTargetInFooter) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  BuildReportConstraintDesign(shell, dir, kTimingLiberty,
                              kTimingSdcTight);
  ASSERT_TRUE(SetWaiver(shell, "w-ghost", "timing", "max_delay",
                        "ghost/D", "func_tt")
                  .ok);
  // A target naming nothing is retained and shows as unmatched.
  const CommandResult listed = shell.Run("list_waivers");
  ASSERT_TRUE(listed.ok) << listed.message;
  EXPECT_NE(listed.payload.find("name=w-ghost kind=timing "
                                "class=max_delay target=ghost/D "
                                "scene=func_tt status=unmatched matches=0"),
            std::string::npos);
  const CommandResult report = shell.Run("report_constraint", {});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=func_tt violations=1 "
                                "worst_slack_ns=-0.1 waived=0"),
            std::string::npos);
  EXPECT_NE(report.payload.find("waivers unmatched: w-ghost"),
            std::string::npos);
}

TEST(Waivers, WriteSdcByteIdentical) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  const std::string before = dir.Path("before.sdc");
  const std::string after = dir.Path("after.sdc");
  ASSERT_TRUE(shell.Run("write_sdc", {before}).ok);
  ASSERT_TRUE(SetWaiver(shell, "w1", "timing", "max_delay", "r2/D").ok);
  ASSERT_TRUE(shell.Run("write_sdc", {after}).ok);
  EXPECT_EQ(ReadTextFile(before), ReadTextFile(after));
}

TEST(Waivers, RestoreRoundTripsWaivers) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  // The tight SDC, so the re-run after restore reproduces the
  // violation and the restored waiver matches it again.
  BuildReportConstraintDesign(shell, dir, kTimingLiberty,
                              kTimingSdcTight);
  ASSERT_TRUE(SetWaiver(shell, "w-r2", "timing", "max_delay", "r2/D",
                        "func_tt")
                  .ok);
  ASSERT_TRUE(SetWaiver(shell, "w-cov", "coverage", "setup", "r1/D",
                        "func_tt")
                  .ok);
  const std::string path = dir.Path("waived.eosproj");
  const CommandResult saved = shell.Run("checkpoint", {path});
  ASSERT_TRUE(saved.ok) << saved.message;
  Shell fresh;
  const CommandResult restored = fresh.Run("restore", {path});
  ASSERT_TRUE(restored.ok) << restored.message;
  EXPECT_NE(restored.payload.find("waivers_restored=2"),
            std::string::npos);
  const CommandResult listed = fresh.Run("list_waivers");
  ASSERT_TRUE(listed.ok) << listed.message;
  EXPECT_NE(listed.payload.find("name=w-r2 kind=timing class=max_delay "
                                "target=r2/D scene=func_tt"),
            std::string::npos);
  EXPECT_NE(listed.payload.find("name=w-cov kind=coverage class=setup "
                                "target=r1/D scene=func_tt"),
            std::string::npos);
  // The restored waivers still match: re-read the timing inputs
  // (restore resets the timing session, as it must) and run
  // timing again, and w-r2 is active with one match.
  ASSERT_TRUE(fresh.Run("read_liberty", {"tt", dir.Path("cells.lib")})
                  .ok);
  ASSERT_TRUE(fresh.Run("read_verilog", {dir.Path("top.v"), "top"}).ok);
  ASSERT_TRUE(fresh.Run("read_sdc", {dir.Path("top.sdc")}).ok);
  ASSERT_TRUE(fresh.Run("run_timing").ok);
  EXPECT_NE(fresh.Run("list_waivers").payload.find("name=w-r2 kind=timing "
                                                   "class=max_delay "
                                                   "target=r2/D "
                                                   "scene=func_tt "
                                                   "status=active "
                                                   "matches=1"),
            std::string::npos);
}

class GuiShowTempDir {
 public:
  GuiShowTempDir()
      : path_(std::filesystem::temp_directory_path() /
              ("eos_registry_gui_show_test_" + std::to_string(counter_++))) {
    std::filesystem::create_directories(path_);
  }
  ~GuiShowTempDir() {
    std::error_code ec;
    std::filesystem::remove_all(path_, ec);
  }
  std::string Path(const std::string& name) const {
    return (path_ / name).string();
  }
  void WriteExecutable(const std::string& name,
                       const std::string& text) const {
    const std::filesystem::path file = path_ / name;
    std::filesystem::create_directories(file.parent_path());
    std::ofstream out(file);
    out << text;
    out.close();
    std::filesystem::permissions(
        file,
        std::filesystem::perms::owner_read |
            std::filesystem::perms::owner_write |
            std::filesystem::perms::owner_exec,
        std::filesystem::perm_options::replace);
  }

 private:
  static inline int counter_ = 0;
  std::filesystem::path path_;
};

TEST(GuiShow, FindBuildLayoutSibling) {
  GuiShowTempDir dir;
  dir.WriteExecutable("build/apps/eos-gui/eos-gui", "#!/bin/sh\nexit 0\n");
  EXPECT_EQ(FindGuiExecutable(dir.Path("build/apps/eos"), ""),
            dir.Path("build/apps/eos-gui/eos-gui"));
}

TEST(GuiShow, FindInstalledLayoutSibling) {
  GuiShowTempDir dir;
  dir.WriteExecutable("bin/eos-gui", "#!/bin/sh\nexit 0\n");
  EXPECT_EQ(FindGuiExecutable(dir.Path("bin"), ""),
            dir.Path("bin/eos-gui"));
}

TEST(GuiShow, FindPathFallback) {
  GuiShowTempDir dir;
  dir.WriteExecutable("elsewhere/eos-gui", "#!/bin/sh\nexit 0\n");
  EXPECT_EQ(FindGuiExecutable(dir.Path("nowhere"), dir.Path("elsewhere")),
            dir.Path("elsewhere/eos-gui"));
}

TEST(GuiShow, FindPrefersSiblingOverPath) {
  GuiShowTempDir dir;
  dir.WriteExecutable("build/apps/eos-gui/eos-gui", "#!/bin/sh\nexit 0\n");
  dir.WriteExecutable("elsewhere/eos-gui", "#!/bin/sh\nexit 0\n");
  EXPECT_EQ(FindGuiExecutable(dir.Path("build/apps/eos"),
                              dir.Path("elsewhere")),
            dir.Path("build/apps/eos-gui/eos-gui"));
}

TEST(GuiShow, FindSkipsNonExecutable) {
  GuiShowTempDir dir;
  const std::filesystem::path file =
      std::filesystem::path(dir.Path("build/apps/eos-gui/eos-gui"));
  std::filesystem::create_directories(file.parent_path());
  std::ofstream out(file);
  out << "not executable\n";
  out.close();
  EXPECT_EQ(FindGuiExecutable(dir.Path("build/apps/eos"), ""), "");
  EXPECT_EQ(FindGuiExecutable(dir.Path("nowhere"), ""), "");
}

TEST(GuiShow, LaunchSucceedsForTrue) {
  std::string error = "unset";
  EXPECT_TRUE(LaunchGuiDetached("/bin/true", &error));
}

TEST(GuiShow, LaunchFailsForBadInterpreter) {
  GuiShowTempDir dir;
  dir.WriteExecutable("broken", "#!/definitely/not/a/real/interpreter\n");
  std::string error;
  EXPECT_FALSE(LaunchGuiDetached(dir.Path("broken"), &error));
  EXPECT_FALSE(error.empty());
}

TEST(GuiShow, LaunchFailsForMissingPath) {
  std::string error;
  EXPECT_FALSE(LaunchGuiDetached("/definitely/not/a/real/path", &error));
  EXPECT_FALSE(error.empty());
}

TEST(GuiShow, DispatchCallsInstalledHandler) {
  Shell shell;
  bool shown = false;
  SetGuiShowHandler([&shown]() { shown = true; });
  const CommandResult result = shell.Run("gui_show");
  SetGuiShowHandler(nullptr);
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_EQ(result.payload, "viewer=shown");
  EXPECT_TRUE(shown);
}

TEST(GuiShow, DispatchRejectsArguments) {
  Shell shell;
  const CommandResult result = shell.Run("gui_show", {"extra"});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
}

TEST(GuiShow, DispatchFailsWhenNoViewerFound) {
  Shell shell;
  SetGuiShowHandler(nullptr);
  GuiShowTempDir dir;
  std::filesystem::create_directories(dir.Path("empty"));
  const char* saved_path = std::getenv("PATH");
  const std::string saved = saved_path == nullptr ? "" : saved_path;
  ::setenv("PATH", dir.Path("empty").c_str(), 1);
  const CommandResult result = shell.Run("gui_show");
  ::setenv("PATH", saved.c_str(), 1);
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kIoError);
  EXPECT_NE(result.message.find("not found"), std::string::npos);
}

// ---- report_clock (Immediate unit 5, review item I2) ----------------
// Every table and failure mode gets coverage: the main table, the
// generated-clock table, the waveform default, derived periods and
// waveforms, unknown masters, construction records, the -skew
// column, and the option failures.


// ---- read_sdc wiring and the clock-network view
// (clock-network unit) ------------------------------------------------
// read_sdc parses the file's clock statements (io/sdc) and
// wires them into the session constraint set with a
// source_file provenance param; clock_network_summary renders
// the per-clock tree for the Clocks tab. Acceptance references
// are the design doc's A1 to A11.

// A row's params joined as "key=value;key=value", for exact
// assertions on what the wiring stored.
static std::string JoinedParams(const eos::db::Constraint& c) {
  std::string out;
  for (const auto& pair : c.params) {
    if (!out.empty()) out += ";";
    out += pair.first + "=" + pair.second;
  }
  return out;
}

// The first stored row of a kind and name, or nullptr.
static const eos::db::Constraint* FindStoredRow(
    const Shell& shell, eos::db::ConstraintKind kind,
    const std::string& name) {
  for (const auto& c : shell.ctx.project.constraints.all()) {
    if (c.kind == kind && c.name == name) return &c;
  }
  return nullptr;
}

// How many clock-family rows (kClock plus kGeneratedClock)
// the set holds.
static std::size_t ClockFamilyRowCount(const Shell& shell) {
  std::size_t count = 0;
  for (const auto& c : shell.ctx.project.constraints.all()) {
    if (c.kind == eos::db::ConstraintKind::kClock ||
        c.kind == eos::db::ConstraintKind::kGeneratedClock) {
      count += 1;
    }
  }
  return count;
}

// A session design the demo SDC binds against: port clk and
// instance u_div with pin q, the demo file's two targets.
static void BuildClockedBoundDesign(Shell& shell) {
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_cell", {"dff"}).ok);
  ASSERT_TRUE(shell.Run("create_instance", {"u_div", "dff"}).ok);
  ASSERT_TRUE(shell.Run("create_net", {"clk_net"}).ok);
  ASSERT_TRUE(shell.Run("create_net", {"q_net"}).ok);
  ASSERT_TRUE(shell.Run("connect", {"u_div", "CK", "clk_net"}).ok);
  ASSERT_TRUE(shell.Run("connect", {"u_div", "q", "q_net"}).ok);
}

#if defined(EOS_CLOCKED_DEMO_DIR) && defined(EOS_MOCK_PDK_DIR)
// A1 + A2 + A3 (payload): the demo sequence in a fresh shell.
// read_sdc wires both clocks with the folded uncertainty, the
// rows store exactly the interactive handlers' params plus
// source_file, and timing_summary answers clocks-only with
// the three doc lines.
TEST(ReadSdc, WiresClockedDemo) {
  const std::string demo_dir = EOS_CLOCKED_DEMO_DIR;
  const std::string sdc = demo_dir + "/clk_top.sdc";
  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_filelist", {demo_dir + "/design.f", "clk_top"})
                  .ok);
  const CommandResult read = shell.Run("read_sdc", {sdc});
  ASSERT_TRUE(read.ok) << read.message;
  EXPECT_EQ(read.payload,
            "sdc=" + sdc + " clocks=1 generated=1 uncertainty=2 "
                           "skipped=0 unwired=0");
  // The stored rows, exactly (design section 2.6).
  ASSERT_EQ(ClockFamilyRowCount(shell), 2u);
  const eos::db::Constraint* clk =
      FindStoredRow(shell, eos::db::ConstraintKind::kClock, "clk");
  ASSERT_NE(clk, nullptr);
  EXPECT_EQ(clk->target_spec, "clk");
  EXPECT_EQ(clk->status, eos::db::BindingStatus::kUnresolved);
  EXPECT_EQ(JoinedParams(*clk),
            "period_ns=5;waveform_rise_ns=0;waveform_fall_ns=2.5;"
            "uncertainty_setup_ns=0.1;"
            "source_file=" +
                sdc);
  const eos::db::Constraint* gen = FindStoredRow(
      shell, eos::db::ConstraintKind::kGeneratedClock, "clk_div");
  ASSERT_NE(gen, nullptr);
  EXPECT_EQ(gen->target_spec, "u_div/q");
  EXPECT_EQ(gen->status, eos::db::BindingStatus::kUnresolved);
  EXPECT_EQ(JoinedParams(*gen),
            "source=clk;master_clock=clk;divide_by=2;"
            "uncertainty_setup_ns=0.1;"
            "source_file=" +
                sdc);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  // A1: the clocks-only timing_summary, exact clock rows.
  const CommandResult summary = shell.Run("timing_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find(
                "clock name=clk generated=0 period=5 rise=0 fall=2.5 "
                "attrs=u skew=0.1 sources={clk}"),
            std::string::npos);
  EXPECT_NE(summary.payload.find(
                "clock name=clk_div generated=1 period=10 rise=0 fall=5 "
                "attrs=Gu skew=0.1 sources={u_div/q}"),
            std::string::npos);
  EXPECT_NE(summary.payload.find(
                "genclock name=clk_div master_clock=clk "
                "modification={divide_by(2)} master_source={clk} "
                "sources={u_div/q}"),
            std::string::npos);
  // A2: report_clock and report_clock -skew show both clocks
  // with the uncertainty in the column and no footer.
  const CommandResult report = shell.Run("report_clock");
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("clk"), std::string::npos);
  EXPECT_NE(report.payload.find("clk_div"), std::string::npos);
  EXPECT_NE(report.payload.find("divide_by(2)"), std::string::npos);
  const CommandResult skewed = shell.Run("report_clock", {"-skew"});
  ASSERT_TRUE(skewed.ok) << skewed.message;
  EXPECT_NE(skewed.payload.find("0.1"), std::string::npos);
  EXPECT_EQ(skewed.payload.find("skew: no clock uncertainty"),
            std::string::npos);
}
#endif  // EOS_CLOCKED_DEMO_DIR && EOS_MOCK_PDK_DIR

// A3: a second read of the same path replaces the file's rows
// (an edited period lands; no stacking).
TEST(ReadSdc, ReplacesOnSecondRead) {
  TimingTempDir dir;
  Shell shell;
  const std::string sdc = dir.Write(
      "clocks.sdc",
      "create_clock -name clk -period 5 -waveform {0 2.5} "
      "[get_ports clk]\n"
      "create_generated_clock -name clk_div -source [get_ports clk] "
      "-divide_by 2 [get_pins u_div/q]\n");
  const CommandResult first = shell.Run("read_sdc", {sdc});
  ASSERT_TRUE(first.ok) << first.message;
  ASSERT_EQ(ClockFamilyRowCount(shell), 2u);
  const CommandResult second = shell.Run("read_sdc", {sdc});
  ASSERT_TRUE(second.ok) << second.message;
  EXPECT_EQ(ClockFamilyRowCount(shell), 2u);
  // Edit the file in place (period 5 to 6) and read again: the
  // replacement carries the new value, still two rows.
  dir.Write("clocks.sdc",
            "create_clock -name clk -period 6 -waveform {0 3} "
            "[get_ports clk]\n"
            "create_generated_clock -name clk_div "
            "-source [get_ports clk] -divide_by 2 "
            "[get_pins u_div/q]\n");
  const CommandResult third = shell.Run("read_sdc", {sdc});
  ASSERT_TRUE(third.ok) << third.message;
  EXPECT_EQ(ClockFamilyRowCount(shell), 2u);
  const eos::db::Constraint* clk =
      FindStoredRow(shell, eos::db::ConstraintKind::kClock, "clk");
  ASSERT_NE(clk, nullptr);
  EXPECT_EQ(clk->Param("period_ns").value_or(""), "6");
}

// Rule 2: an interactive definition of the same name wins over
// the file's; the generated clock still wires and resolves its
// master against the interactive row.
TEST(ReadSdc, SkipsInteractiveDefinition) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(
      shell.Run("create_clock", {"-period", "99", "-name", "clk", "clk"})
          .ok);
  const std::string sdc = dir.Write(
      "clocks.sdc",
      "create_clock -name clk -period 5 [get_ports clk]\n"
      "create_generated_clock -name clk_div -source [get_ports clk] "
      "-divide_by 2 [get_pins u_div/q]\n");
  const CommandResult read = shell.Run("read_sdc", {sdc});
  ASSERT_TRUE(read.ok) << read.message;
  EXPECT_NE(read.payload.find("clocks=0 generated=1"),
            std::string::npos);
  EXPECT_NE(read.payload.find("skipped=1"), std::string::npos);
  const eos::db::Constraint* clk =
      FindStoredRow(shell, eos::db::ConstraintKind::kClock, "clk");
  ASSERT_NE(clk, nullptr);
  EXPECT_EQ(clk->Param("period_ns").value_or(""), "99");
  EXPECT_FALSE(clk->Param("source_file").has_value());
  const eos::db::Constraint* gen = FindStoredRow(
      shell, eos::db::ConstraintKind::kGeneratedClock, "clk_div");
  ASSERT_NE(gen, nullptr);
  EXPECT_EQ(gen->Param("master_clock").value_or(""), "clk");
  EXPECT_EQ(gen->Param("source_file").value_or(""), sdc);
}

// A file with no clock statements wires nothing and every
// consumer stays in its empty state (A9's SDC side).
TEST(ReadSdc, NoClocks) {
  TimingTempDir dir;
  Shell shell;
  const std::string sdc = dir.Write(
      "noclocks.sdc",
      "set_units -time ns\nset_input_delay 1.0 [get_ports d]\n");
  const CommandResult read = shell.Run("read_sdc", {sdc});
  ASSERT_TRUE(read.ok) << read.message;
  EXPECT_EQ(read.payload,
            "sdc=" + sdc +
                " clocks=0 generated=0 uncertainty=0 skipped=0 unwired=0");
  EXPECT_EQ(ClockFamilyRowCount(shell), 0u);
  const CommandResult report = shell.Run("report_clock");
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_EQ(report.payload, "clocks=0");
  const CommandResult summary = shell.Run("timing_summary");
  ASSERT_FALSE(summary.ok);
  EXPECT_EQ(summary.message, "no timing results: run eos::run_timing first");
}

// A generated clock whose source matches no clock target
// stores no master_clock param and is counted masterless.
TEST(ReadSdc, MissingMaster) {
  TimingTempDir dir;
  Shell shell;
  const std::string sdc = dir.Write(
      "masterless.sdc",
      "create_clock -name clk -period 5 [get_ports clk]\n"
      "create_generated_clock -name g2 -source [get_ports other] "
      "-divide_by 2 [get_pins u_x/q]\n");
  const CommandResult read = shell.Run("read_sdc", {sdc});
  ASSERT_TRUE(read.ok) << read.message;
  EXPECT_NE(read.payload.find("masterless=1"), std::string::npos);
  const eos::db::Constraint* gen = FindStoredRow(
      shell, eos::db::ConstraintKind::kGeneratedClock, "g2");
  ASSERT_NE(gen, nullptr);
  EXPECT_FALSE(gen->Param("master_clock").has_value());
  EXPECT_EQ(gen->Param("source").value_or(""), "other");
}

// An unwired statement is reported in the payload with its
// line and reason, and the wireable statements still wire.
TEST(ReadSdc, UnwiredReported) {
  TimingTempDir dir;
  Shell shell;
  const std::string sdc = dir.Write(
      "mixed.sdc",
      "create_clock -name clk -period 5 [get_ports clk]\n"
      "create_generated_clock -name g -source [get_ports clk] "
      "-edges {1 3} [get_pins u/q]\n");
  const CommandResult read = shell.Run("read_sdc", {sdc});
  ASSERT_TRUE(read.ok) << read.message;
  EXPECT_NE(read.payload.find("clocks=1 generated=0"),
            std::string::npos);
  EXPECT_NE(read.payload.find("unwired=1"), std::string::npos);
  EXPECT_NE(read.payload.find("unwired line=2 create_generated_clock: "),
            std::string::npos);
  EXPECT_NE(read.payload.find("-edges"), std::string::npos);
  EXPECT_EQ(ClockFamilyRowCount(shell), 1u);
}

// Uncertainty folds per clock name: a statement naming only
// clk_div lands on clk_div's rows alone; clk reads "none", and
// the report_clock -skew footer stays off because one entry
// carries an uncertainty.
TEST(ReadSdc, UncertaintyNamedClock) {
  TimingTempDir dir;
  Shell shell;
  const std::string sdc = dir.Write(
      "named.sdc",
      "create_clock -name clk -period 5 [get_ports clk]\n"
      "create_generated_clock -name clk_div -source [get_ports clk] "
      "-divide_by 2 [get_pins u_div/q]\n"
      "set_clock_uncertainty -setup 0.1 [get_clocks clk_div]\n");
  const CommandResult read = shell.Run("read_sdc", {sdc});
  ASSERT_TRUE(read.ok) << read.message;
  EXPECT_NE(read.payload.find("uncertainty=1"), std::string::npos);
  const eos::db::Constraint* clk =
      FindStoredRow(shell, eos::db::ConstraintKind::kClock, "clk");
  ASSERT_NE(clk, nullptr);
  EXPECT_FALSE(clk->Param("uncertainty_setup_ns").has_value());
  const eos::db::Constraint* gen = FindStoredRow(
      shell, eos::db::ConstraintKind::kGeneratedClock, "clk_div");
  ASSERT_NE(gen, nullptr);
  EXPECT_EQ(gen->Param("uncertainty_setup_ns").value_or(""), "0.1");
  const CommandResult summary = shell.Run("timing_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find("clock name=clk generated=0 period=5 "
                                 "rise=0 fall=2.5 attrs=u skew=none "
                                 "sources={clk}"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("clock name=clk_div generated=1 "
                                 "period=10 rise=0 fall=5 attrs=Gu "
                                 "skew=0.1 sources={u_div/q}"),
            std::string::npos);
  const CommandResult skewed = shell.Run("report_clock", {"-skew"});
  ASSERT_TRUE(skewed.ok) << skewed.message;
  EXPECT_EQ(skewed.payload.find("skew: no clock uncertainty"),
            std::string::npos);
}

// The wired rows are ordinary rows: with a design open they
// bind, and check_timing's generated-clock check passes on
// them.
TEST(ReadSdc, CheckTimingSeesWiredClocks) {
  TimingTempDir dir;
  Shell shell;
  BuildClockedBoundDesign(shell);
  const std::string sdc = dir.Write(
      "bound.sdc",
      "create_clock -name clk -period 5 -waveform {0 2.5} "
      "[get_ports clk]\n"
      "create_generated_clock -name clk_div -source [get_ports clk] "
      "-divide_by 2 [get_pins u_div/q]\n");
  const CommandResult read = shell.Run("read_sdc", {sdc});
  ASSERT_TRUE(read.ok) << read.message;
  const eos::db::Constraint* clk =
      FindStoredRow(shell, eos::db::ConstraintKind::kClock, "clk");
  ASSERT_NE(clk, nullptr);
  EXPECT_EQ(clk->status, eos::db::BindingStatus::kBound);
  const eos::db::Constraint* gen = FindStoredRow(
      shell, eos::db::ConstraintKind::kGeneratedClock, "clk_div");
  ASSERT_NE(gen, nullptr);
  EXPECT_EQ(gen->status, eos::db::BindingStatus::kBound);
  const CommandResult check = shell.Run("check_timing");
  ASSERT_TRUE(check.ok) << check.message;
  EXPECT_NE(check.payload.find("check=generated_clocks status=pass "
                               "findings=0"),
            std::string::npos);
}

// write_sdc renders the wired (bound) rows back out: the
// round trip carries both clocks with their definitions.
TEST(ReadSdc, WriteSdcRoundTripsWiredClocks) {
  TimingTempDir dir;
  Shell shell;
  BuildClockedBoundDesign(shell);
  const std::string sdc = dir.Write(
      "roundtrip.sdc",
      "create_clock -name clk -period 5 -waveform {0 2.5} "
      "[get_ports clk]\n"
      "create_generated_clock -name clk_div -source [get_ports clk] "
      "-divide_by 2 [get_pins u_div/q]\n");
  ASSERT_TRUE(shell.Run("read_sdc", {sdc}).ok);
  const std::string out_path = dir.Path("written.sdc");
  const CommandResult written = shell.Run("write_sdc", {out_path});
  ASSERT_TRUE(written.ok) << written.message;
  const std::string text = ReadTextFile(out_path);
  EXPECT_NE(text.find("create_clock"), std::string::npos);
  EXPECT_NE(text.find("clk"), std::string::npos);
  EXPECT_NE(text.find("5"), std::string::npos);
  EXPECT_NE(text.find("create_generated_clock"), std::string::npos);
  EXPECT_NE(text.find("clk_div"), std::string::npos);
  EXPECT_NE(text.find("divide_by 2"), std::string::npos);
}

#if defined(EOS_CLOCKED_DEMO_DIR) && defined(EOS_MOCK_PDK_DIR)
// A5 + A6 + A7: the summary at all three stages on the clocked
// design. Counts are the MEASURED ones (design S14): clk has
// 23 sinks, not the designed 21, because u_ctrl's 2-bit FSM
// recodes one-hot at elaboration (4 flops become 6); the
// mapped stage measures the same split per pin (23 and 8 of
// the 31 instantiated flops; the file census of 39 counts
// the orphaned clk_cap module too).
// The clocked demo session up to read_sdc, shared by the
// three stage tests (A5, A6, A7).
static void BuildClockedDemoSession(Shell& shell) {
  const std::string demo_dir = EOS_CLOCKED_DEMO_DIR;
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_liberty", {"tt", mock_dir + "/eos_mock.lib"})
                  .ok);
  ASSERT_TRUE(shell.Run("read_filelist", {demo_dir + "/design.f", "clk_top"})
                  .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {demo_dir + "/clk_top.sdc"}).ok);
}

// U3: synth_files fails fast with no filelist, including a
// read_verilog session, which has one file but no list to group
// by; and it rejects a stray argument.
TEST(CoreCommands, SynthFilesFailsFastWithoutFilelist) {
  Shell shell;
  const CommandResult fresh = shell.Run("synth_files");
  EXPECT_FALSE(fresh.ok);
  EXPECT_EQ(fresh.diag, Diag::kInvalidConfiguration);
  TimingTempDir dir;
  Shell parsed;
  ASSERT_TRUE(parsed
                  .Run("read_verilog",
                       {dir.Write("optdemo.v", kSynthOptDemo), "optdemo"})
                  .ok);
  const CommandResult single = parsed.Run("synth_files");
  EXPECT_FALSE(single.ok);
  EXPECT_EQ(single.diag, Diag::kInvalidConfiguration);
}

TEST(CoreCommands, SynthFilesRejectsBadArguments) {
  Shell shell;
  BuildClockedDemoSession(shell);
  EXPECT_FALSE(shell.Run("synth_files", {"extra"}).ok);
}

// U3: the demo payload lists the filelist, its seven RTL files
// in list order with their declared modules, and the SDC. The
// command runs after read_filelist alone: no elaborate, no
// synth chain.
TEST(CoreCommands, SynthFilesListsDemoFilesWithModules) {
  Shell shell;
  BuildClockedDemoSession(shell);
  const CommandResult files = shell.Run("synth_files");
  ASSERT_TRUE(files.ok) << files.message;
  const std::string demo = EOS_CLOCKED_DEMO_DIR;
  EXPECT_EQ(files.payload,
            "top=clk_top\n"
            "file path=" +
                demo +
                "/design.f kind=filelist modules=\n"
                "file path=" +
                demo +
                "/rtl/clk_top.v kind=rtl modules=clk_top\n"
                "file path=" +
                demo +
                "/rtl/clk_div.v kind=rtl modules=clk_div\n"
                "file path=" +
                demo +
                "/rtl/clk_ctrl.v kind=rtl modules=clk_ctrl\n"
                "file path=" +
                demo +
                "/rtl/clk_bank.v kind=rtl modules=clk_bank\n"
                "file path=" +
                demo +
                "/rtl/clk_acc.v kind=rtl modules=clk_acc\n"
                "file path=" +
                demo +
                "/rtl/clk_cnt.v kind=rtl modules=clk_cnt\n"
                "file path=" +
                demo +
                "/rtl/clk_cap.v kind=rtl modules=clk_cap\n"
                "file path=" +
                demo + "/clk_top.sdc kind=sdc modules=\n");
}

// U3: without read_sdc the payload carries no SDC line, and
// the command still answers after read_filelist alone.
TEST(CoreCommands, SynthFilesWithoutSdcOmitsTheSdcLine) {
  Shell shell;
  const std::string demo = EOS_CLOCKED_DEMO_DIR;
  ASSERT_TRUE(shell.Run("read_filelist", {demo + "/design.f", "clk_top"})
                  .ok);
  const CommandResult files = shell.Run("synth_files");
  ASSERT_TRUE(files.ok) << files.message;
  EXPECT_EQ(files.payload.find("kind=sdc"), std::string::npos);
  EXPECT_NE(files.payload.find("kind=filelist"), std::string::npos);
  EXPECT_NE(files.payload.find("modules=clk_div"), std::string::npos);
}

// A5: constraints stage, rows only.
TEST(ClockNetworkSummary, ConstraintsStage) {
  Shell shell;
  BuildClockedDemoSession(shell);
  const CommandResult constraints = shell.Run("clock_network_summary");
  ASSERT_TRUE(constraints.ok) << constraints.message;
  EXPECT_NE(constraints.payload.find("stage=constraints clocks=2"),
            std::string::npos);
  EXPECT_NE(constraints.payload.find(
                "clock name=clk generated=0 period=5 rise=0 fall=2.5 "
                "skew=0.1 source={clk} sinks=- latency=- master=- "
                "modification=- tree=none"),
            std::string::npos);
  EXPECT_NE(constraints.payload.find(
                "clock name=clk_div generated=1 period=10 rise=0 fall=5 "
                "skew=0.1 source={u_div/q} sinks=- latency=- master=clk "
                "modification={divide_by(2)} tree=none"),
            std::string::npos);
  EXPECT_NE(constraints.payload.find("node clock=clk depth=0 kind=source "
                                     "name={clk} pin=- count=- "
                                     "generates=-"),
            std::string::npos);
}

// A6: elaborated stage, per-leaf sink groups. The counts are
// the facade's sequential-cell counts (design doc 4.2's
// mechanism: Stats(module).sequential_cells), measured on
// the elaborated design as it actually stands: u_ctrl holds
// 2 sequential cells (the FSM cell and the run counter), the
// wide registers hold 1 each, and u_cap does not appear at
// all: elaborate's fsm pass runs opt_clean, which removes
// the u_cap instance from clk_top because its only output
// is unconnected (the demo README notes the output is
// intentionally unconnected). The bit-level counts the
// design doc's A6 names (23 and 16) are the aigmap counts
// recorded in the demo README; they are not what Stats
// reports, and 16 is unreachable at any stage because the
// instance is gone. The mapped stage's per-pin counts
// (next test's subject) are the bit-level truth for the
// instances that exist: 23 on clk, 8 on clk_div.
TEST(ClockNetworkSummary, ElaboratedStage) {
  Shell shell;
  BuildClockedDemoSession(shell);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult elaborated = shell.Run("clock_network_summary");
  ASSERT_TRUE(elaborated.ok) << elaborated.message;
  EXPECT_NE(elaborated.payload.find("stage=elaborated clocks=2"),
            std::string::npos);
  EXPECT_NE(elaborated.payload.find(
                "clock name=clk generated=0 period=5 rise=0 fall=2.5 "
                "skew=0.1 source={clk} sinks=5 latency=- master=- "
                "modification=- tree=leaves"),
            std::string::npos);
  EXPECT_NE(elaborated.payload.find(
                "clock name=clk_div generated=1 period=10 rise=0 fall=5 "
                "skew=0.1 source={u_div/q} sinks=1 latency=- "
                "master=clk modification={divide_by(2)} tree=leaves"),
            std::string::npos);
  EXPECT_NE(elaborated.payload.find(
                "node clock=clk depth=1 kind=divider "
                "name={clk_top/u_div (clk_div)} pin=- count=1 "
                "generates=clk_div"),
            std::string::npos);
  EXPECT_NE(elaborated.payload.find(
                "node clock=clk depth=1 kind=leaf "
                "name={clk_top/u_ctrl (clk_ctrl)} pin=- count=2 "
                "generates=-"),
            std::string::npos);
  EXPECT_NE(elaborated.payload.find(
                "node clock=clk_div depth=0 kind=source "
                "name={u_div/q} pin=- count=- generates=-"),
            std::string::npos);
  // u_cap is not in the elaborated hierarchy (see above),
  // and the divider is not a sink of its own clock: no
  // shared line, no u_cap or u_div leaf under clk_div.
  EXPECT_EQ(elaborated.payload.find("u_cap"), std::string::npos);
  EXPECT_EQ(elaborated.payload.find("shared clock="),
            std::string::npos);
}

// U11: sink-carrying node lines (divider, leaf, and the
// mapped stage's sink pins) carry the per-sink insertion
// latency field, always "-" under the 2026-12-06 ruling (no
// engine in EOS reports a per-sink insertion delay yet);
// source and buffer nodes carry no such field.
TEST(ClockNetworkSummary, NodeLinesCarrySinkLatency) {
  Shell shell;
  BuildClockedDemoSession(shell);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  const CommandResult elaborated = shell.Run("clock_network_summary");
  ASSERT_TRUE(elaborated.ok) << elaborated.message;
  EXPECT_NE(elaborated.payload.find(
                "node clock=clk depth=1 kind=divider "
                "name={clk_top/u_div (clk_div)} pin=- count=1 "
                "generates=clk_div latency=-"),
            std::string::npos);
  EXPECT_NE(elaborated.payload.find(
                "node clock=clk depth=1 kind=leaf "
                "name={clk_top/u_ctrl (clk_ctrl)} pin=- count=2 "
                "generates=- latency=-"),
            std::string::npos);
  // The source node line ends at generates: no latency key.
  EXPECT_NE(elaborated.payload.find(
                "node clock=clk_div depth=0 kind=source "
                "name={u_div/q} pin=- count=- generates=-\n"),
            std::string::npos);
}

// A7 (the real one, replacing the tripwire this test used
// to be): the mapped-netlist bridge unit taught write_def's
// reader the Yosys format PR 141's sequential synth_map
// writes, flattening inside the reader, so the full demo
// sequence now runs through the F0 bridge into read_def and
// the summary walks the mapped stage per pin: tree=pins,
// sinks 23 on clk and 8 on clk_div (u_cap was pruned at
// elaborate, see ElaboratedStage; the 39-flop file census
// counts its orphaned module, the DEF holds the 31
// instantiated flops), the divider sink node flagged
// generates=clk_div, no shared line.
TEST(ClockNetworkSummary, MappedStage) {
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  TimingTempDir dir;
  Shell shell;
  BuildClockedDemoSession(shell);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok);
  const CommandResult mapped =
      shell.Run("synth_map", {"-target", "area"});
  ASSERT_TRUE(mapped.ok) << mapped.message;
  const std::string def_path = dir.Path("clk_top.def");
  const CommandResult def =
      shell.Run("write_def", {def_path, "-lef", mock_dir + "/eos_mock.lef",
                              "-tlef", mock_dir + "/eos_mock.tlef"});
  ASSERT_TRUE(def.ok) << def.message;
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.tlef"}).ok);
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.lef"}).ok);
  ASSERT_TRUE(shell.Run("read_def", {def_path}).ok);
  const CommandResult pins = shell.Run("clock_network_summary");
  ASSERT_TRUE(pins.ok) << pins.message;
  EXPECT_NE(pins.payload.find("stage=mapped clocks=2"),
            std::string::npos);
  EXPECT_NE(pins.payload.find(
                "clock name=clk generated=0 period=5 rise=0 fall=2.5 "
                "skew=0.1 source={clk} sinks=23 latency=- master=- "
                "modification=- tree=pins"),
            std::string::npos);
  EXPECT_NE(pins.payload.find(
                "clock name=clk_div generated=1 period=10 rise=0 "
                "fall=5 skew=0.1 source={u_div/q} sinks=8 latency=- "
                "master=clk modification={divide_by(2)} tree=pins"),
            std::string::npos);
  EXPECT_NE(pins.payload.find(
                "node clock=clk depth=1 kind=sink name={u_div/_17_} "
                "pin=CK count=- generates=clk_div"),
            std::string::npos);
  EXPECT_NE(pins.payload.find(
                "node clock=clk_div depth=0 kind=source "
                "name={u_div/_17_/Q} pin=- count=- generates=-"),
            std::string::npos);
  EXPECT_EQ(pins.payload.find("shared clock="), std::string::npos);
}

// The bridge end to end on the clocked demo (bridge unit
// A1 + A2): write_def's payload is the flattened DEF's
// truth (168 cells, 29 scalar pins, EM_DFFR_X1:31 once the
// uninstantiated clk_cap module is dropped), the DEF holds
// the divider flop under its hierarchy path, and read_def
// loads it into the database. The divider's instance name
// (_17_) is the pinned Yosys 0.70 backend's measured name
// for this sequence; the counts are the load-bearing
// assertions. The delay target bridges end to end too.
TEST(CoreCommands, WriteDefBridgesClockedDemoDesign) {
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  TimingTempDir dir;
  Shell shell;
  BuildClockedDemoSession(shell);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok);
  const CommandResult mapped =
      shell.Run("synth_map", {"-target", "area"});
  ASSERT_TRUE(mapped.ok) << mapped.message;
  const std::string def_path = dir.Path("clk_top.def");
  const CommandResult def =
      shell.Run("write_def", {def_path, "-lef", mock_dir + "/eos_mock.lef",
                              "-tlef", mock_dir + "/eos_mock.tlef"});
  ASSERT_TRUE(def.ok) << def.message;
  EXPECT_NE(def.payload.find("source=mapped design=clk_top"),
            std::string::npos);
  EXPECT_NE(def.payload.find("cells=168"), std::string::npos);
  EXPECT_NE(def.payload.find("EM_DFFR_X1:31"), std::string::npos);
  EXPECT_NE(def.payload.find("pins=29"), std::string::npos);
  std::ifstream def_in(def_path);
  std::stringstream def_text;
  def_text << def_in.rdbuf();
  EXPECT_NE(def_text.str().find("COMPONENTS 168 ;"),
            std::string::npos);
  EXPECT_NE(def_text.str().find("- u_div/_17_ EM_DFFR_X1 ;"),
            std::string::npos);
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.tlef"}).ok);
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.lef"}).ok);
  ASSERT_TRUE(shell.Run("read_def", {def_path}).ok);
  db::OdbInstanceInfo info;
  ASSERT_TRUE(shell.ctx.timing.odb->FindInstance("u_div/_17_", &info));
  EXPECT_EQ(info.master, "EM_DFFR_X1");

  Shell delay_shell;
  BuildClockedDemoSession(delay_shell);
  ASSERT_TRUE(delay_shell.Run("elaborate").ok);
  ASSERT_TRUE(delay_shell.Run("synth_generic").ok);
  ASSERT_TRUE(
      delay_shell.Run("synth_map", {"-target", "delay"}).ok);
  const std::string delay_def = dir.Path("clk_top_delay.def");
  const CommandResult delay_written = delay_shell.Run(
      "write_def", {delay_def, "-lef", mock_dir + "/eos_mock.lef",
                    "-tlef", mock_dir + "/eos_mock.tlef"});
  ASSERT_TRUE(delay_written.ok) << delay_written.message;
  EXPECT_NE(delay_written.payload.find("EM_DFFR_X1:31"),
            std::string::npos);
  ASSERT_TRUE(
      delay_shell.Run("read_lef", {mock_dir + "/eos_mock.tlef"}).ok);
  ASSERT_TRUE(
      delay_shell.Run("read_lef", {mock_dir + "/eos_mock.lef"}).ok);
  ASSERT_TRUE(delay_shell.Run("read_def", {delay_def}).ok);
}

// The clocked demo session through place (the bridge chain
// the MappedStage test runs, then floorplan and place), the
// starting point of the F5 CTS acceptance tests.
static void BuildPlacedClockedDemoSession(Shell& shell,
                                          TimingTempDir& dir) {
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  BuildClockedDemoSession(shell);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok);
  const CommandResult mapped =
      shell.Run("synth_map", {"-target", "area"});
  ASSERT_TRUE(mapped.ok) << mapped.message;
  const std::string def_path = dir.Path("clk_top.def");
  const CommandResult def =
      shell.Run("write_def", {def_path, "-lef", mock_dir + "/eos_mock.lef",
                              "-tlef", mock_dir + "/eos_mock.tlef"});
  ASSERT_TRUE(def.ok) << def.message;
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.tlef"}).ok);
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.lef"}).ok);
  ASSERT_TRUE(shell.Run("read_def", {def_path}).ok);
  ASSERT_TRUE(shell.Run("floorplan").ok);
  const CommandResult place = shell.Run("place");
  ASSERT_TRUE(place.ok) << place.message;
}

// Counts one clock's buffer nodes in a clock_network_summary
// payload.
static int CountBufferNodes(const std::string& payload,
                            const std::string& clock) {
  int count = 0;
  std::istringstream in(payload);
  std::string line;
  const std::string prefix = "node clock=" + clock + " ";
  while (std::getline(in, line)) {
    if (line.rfind(prefix, 0) != 0) continue;
    if (line.find("kind=buffer") != std::string::npos) count += 1;
  }
  return count;
}

// Counts one clock's walked buffer nodes whose instance
// master is a CTS clock buffer (EM_CLKBUF_X1/X2), resolved
// through the facade: the A5 cross-check compares the CTS
// buffers the walk renders against the recorded count, and
// the walk also renders design logic sitting on the clock's
// nets as buffer nodes (on clk_div, the toggle-feedback
// inverter and the divider's D pin), which are not CTS
// buffers.
static int CountCtsBufferNodes(Shell& shell, const std::string& payload,
                               const std::string& clock) {
  int count = 0;
  std::istringstream in(payload);
  std::string line;
  const std::string prefix = "node clock=" + clock + " ";
  while (std::getline(in, line)) {
    if (line.rfind(prefix, 0) != 0) continue;
    if (line.find("kind=buffer") == std::string::npos) continue;
    const std::size_t open = line.find("name={");
    const std::size_t close = line.find('}', open);
    if (open == std::string::npos || close == std::string::npos) {
      continue;
    }
    const std::string instance = line.substr(open + 6, close - open - 6);
    db::OdbInstanceInfo info;
    if (!shell.ctx.timing.odb->FindInstance(instance, &info)) continue;
    if (info.master == "EM_CLKBUF_X1" || info.master == "EM_CLKBUF_X2") {
      count += 1;
    }
  }
  return count;
}

// F5 A1 + A2 + A3 (as re-judged by the ruling of 2026-11-14,
// design section 12): the full chain runs in one session
// through both cts calls; clk reports roots=1, sinks=23,
// buffers=3, subnets=3; div_q reports roots=1, buffers=3,
// subnets=3 and sinks=9, the engine's load-pin count (the 8
// flop clock pins plus the toggle-feedback inverter's input
// pin, a real load on the net; the design's original 8
// counted clock pins only). Both payloads carry the two
// unavailable statements verbatim and the tt corner. The STA
// leg's posture is the SDC pin-resolution unit's A3, which
// supersedes ruling item 2: the session pin map recorded at
// write_def translates clk_top.sdc at the timing service
// boundary, the generated clock's source pin resolves
// against the flat database, and both payloads carry the
// finite scene slack instead of the unavailable statement.
TEST(CoreCommands, CtsRunsClockedDemoEndToEnd) {
  TimingTempDir dir;
  Shell shell;
  BuildPlacedClockedDemoSession(shell, dir);
  const CommandResult clk = shell.Run("cts", {"-clock", "clk"});
  ASSERT_TRUE(clk.ok) << clk.message;
  EXPECT_NE(clk.payload.find("roots=1 buffers=3 sinks=23 subnets=3"),
            std::string::npos);
  EXPECT_NE(clk.payload.find(
                "skew_ns=unavailable (TritonCTS reports no ns skew; "
                "measure via post-CTS STA)"),
            std::string::npos);
  EXPECT_NE(clk.payload.find(
                "insertion_delay_ns=unavailable (TritonCTS insertion "
                "delay is a length, not a time)"),
            std::string::npos);
  EXPECT_NE(clk.payload.find("liberty_corner=tt"), std::string::npos);
  EXPECT_NE(clk.payload.find("scene=func_tt worst_slack_ns="),
            std::string::npos);
  EXPECT_EQ(clk.payload.find("sta_slack_ns=unavailable"),
            std::string::npos);
  const CommandResult div_q = shell.Run("cts", {"-clock", "div_q"});
  ASSERT_TRUE(div_q.ok) << div_q.message;
  EXPECT_NE(div_q.payload.find("roots=1 buffers=3 sinks=9 subnets=3"),
            std::string::npos);
  EXPECT_NE(div_q.payload.find("liberty_corner=tt"),
            std::string::npos);
  EXPECT_NE(div_q.payload.find("scene=func_tt worst_slack_ns="),
            std::string::npos);
  EXPECT_EQ(div_q.payload.find("sta_slack_ns=unavailable"),
            std::string::npos);
}

// F5 A4, the fail-fast half: cts_summary with an empty
// record, in a fresh session and in a placed session that
// has not run CTS.
TEST(CoreCommands, CtsSummaryFailsFastWithoutCts) {
  Shell shell;
  const CommandResult fresh = shell.Run("cts_summary");
  ASSERT_FALSE(fresh.ok);
  EXPECT_EQ(fresh.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(fresh.message.find("no clock tree: eos::cts first"),
            std::string::npos);

  TimingTempDir dir;
  Shell placed;
  BuildPlacedClockedDemoSession(placed, dir);
  const CommandResult result = placed.Run("cts_summary");
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no clock tree: eos::cts first"),
            std::string::npos);
  EXPECT_TRUE(placed.ctx.cts.nets.empty());
}

// F5 A4: after the two runs, cts_summary returns the record
// line by line: both sink counts named per net (sinks counts
// load pins, clock_sinks the flop clock pins among them:
// 23/23 on clk, 9/8 on div_q), and each run's STA outcome as
// the slack line it recorded. The outcome is the SDC
// pin-resolution unit's finite slack (its A3 supersedes
// F5's ruling item 2): the record holds one func_tt slack
// per net and no sta_note.
TEST(CoreCommands, CtsSummaryReportsRecordedRuns) {
  TimingTempDir dir;
  Shell shell;
  BuildPlacedClockedDemoSession(shell, dir);
  ASSERT_TRUE(shell.Run("cts", {"-clock", "clk"}).ok);
  ASSERT_TRUE(shell.Run("cts", {"-clock", "div_q"}).ok);
  ASSERT_EQ(shell.ctx.cts.nets.size(), 2u);
  const CommandResult summary = shell.Run("cts_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  // The summary must reproduce the record line by line. The
  // expected payload takes each net's slack from the record
  // itself, formatted as the summary formats it (the
  // registry's FormatNumber: an ostringstream at precision
  // 10), and pins the record's shape separately.
  const auto slack_line =
      [](const CommandContext::CtsSession::NetResult& entry) {
        std::ostringstream out;
        out << std::setprecision(10) << entry.scene_slacks[0].second;
        return "\nslack scene=" + entry.scene_slacks[0].first +
               " worst_slack_ns=" + out.str();
      };
  for (const CommandContext::CtsSession::NetResult& entry :
       shell.ctx.cts.nets) {
    ASSERT_EQ(entry.scene_slacks.size(), 1u);
    EXPECT_EQ(entry.scene_slacks[0].first, "func_tt");
    EXPECT_TRUE(std::isfinite(entry.scene_slacks[0].second));
    EXPECT_TRUE(entry.sta_note.empty());
  }
  EXPECT_EQ(summary.payload,
            "cts nets=2\n"
            "net name=clk roots=1 buffers=3 sinks=23 clock_sinks=23 "
            "subnets=3 liberty_corner=tt" +
                slack_line(shell.ctx.cts.nets[0]) +
                "\nnet name=div_q roots=1 buffers=3 sinks=9 "
                "clock_sinks=8 subnets=3 liberty_corner=tt" +
                slack_line(shell.ctx.cts.nets[1]));
}

// F5 record semantics, as measured: a re-run on an
// already-buffered net builds no new tree. TritonCTS skips
// the net (pd.cts SecondRunSucceeds documents the skip: it
// uses a fresh design per run), the driver sees zero clock
// roots and fails, and the success-only record update
// leaves the first run's entry untouched: the record and
// the summary still hold exactly the first payload's
// numbers. (The design's section 7 draft of this test
// assumed the re-run succeeds; the engine's measured
// behavior is the failure above, recorded in design
// section 12.)
TEST(CoreCommands, CtsRerunOnBufferedNetKeepsRecord) {
  TimingTempDir dir;
  Shell shell;
  BuildPlacedClockedDemoSession(shell, dir);
  const CommandResult first = shell.Run("cts", {"-clock", "clk"});
  ASSERT_TRUE(first.ok) << first.message;
  const CommandResult second = shell.Run("cts", {"-clock", "clk"});
  ASSERT_FALSE(second.ok);
  EXPECT_EQ(second.diag, Diag::kInvalidState);
  EXPECT_NE(second.message.find("no clock tree was built"),
            std::string::npos);
  ASSERT_EQ(shell.ctx.cts.nets.size(), 1u);
  const CommandContext::CtsSession::NetResult& entry =
      shell.ctx.cts.nets.front();
  EXPECT_EQ(entry.net, "clk");
  EXPECT_EQ(entry.roots, 1);
  EXPECT_EQ(entry.buffers, 3);
  EXPECT_EQ(entry.sinks, 23);
  EXPECT_EQ(entry.clock_sinks, 23);
  EXPECT_EQ(entry.subnets, 3);
  const CommandResult summary = shell.Run("cts_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find(
                "cts nets=1\nnet name=clk roots=1 buffers=3 "
                "sinks=23 clock_sinks=23 subnets=3 "
                "liberty_corner=tt"),
            std::string::npos);
}

// F5 A5, cross-checked, and the walk-fix regression (ruling
// item 3): after both cts runs the mapped walk still shows
// both trees per pin; the walked CTS buffer nodes equal the
// recorded buffers per clock (3 and 3); the divider sink on
// clk's tree still carries generates=clk_div; and clk_div
// resolves its source through the root buffer CTS inserted
// on div_q. Without the walk fix, clk_div reads sinks=-
// tree=none here: the divider's output net's only load is
// the buffer's input pin, which the structural source rule
// did not count as clock-carrying.
TEST(CoreCommands, CtsPostCtsClockViewCrossCheck) {
  TimingTempDir dir;
  Shell shell;
  BuildPlacedClockedDemoSession(shell, dir);
  ASSERT_TRUE(shell.Run("cts", {"-clock", "clk"}).ok);
  ASSERT_TRUE(shell.Run("cts", {"-clock", "div_q"}).ok);
  const CommandResult pins = shell.Run("clock_network_summary");
  ASSERT_TRUE(pins.ok) << pins.message;
  EXPECT_NE(pins.payload.find("stage=mapped clocks=2"),
            std::string::npos);
  EXPECT_NE(pins.payload.find(
                "clock name=clk generated=0 period=5 rise=0 fall=2.5 "
                "skew=0.1 source={clk} sinks=23 latency=- master=- "
                "modification=- tree=pins"),
            std::string::npos);
  EXPECT_NE(pins.payload.find(
                "clock name=clk_div generated=1 period=10 rise=0 "
                "fall=5 skew=0.1 source={u_div/q} sinks=8 latency=- "
                "master=clk modification={divide_by(2)} tree=pins"),
            std::string::npos);
  EXPECT_NE(pins.payload.find(
                "node clock=clk_div depth=0 kind=source "
                "name={u_div/_17_/Q} pin=- count=- generates=-"),
            std::string::npos);
  EXPECT_NE(pins.payload.find(
                "name={u_div/_17_} pin=CK count=- generates=clk_div"),
            std::string::npos);
  EXPECT_EQ(pins.payload.find("shared clock="), std::string::npos);
  EXPECT_EQ(CountCtsBufferNodes(shell, pins.payload, "clk"), 3);
  EXPECT_EQ(CountCtsBufferNodes(shell, pins.payload, "clk_div"), 3);
  EXPECT_EQ(CountBufferNodes(pins.payload, "clk"), 3);
  // clk_div's tree holds 5 buffer nodes in total: the 3 CTS
  // buffers plus the toggle-feedback inverter (u_div/_16_)
  // and the divider's own D pin, design logic on the
  // generated clock's nets.
  EXPECT_EQ(CountBufferNodes(pins.payload, "clk_div"), 5);
}

// The worst_slack_ns value of a payload, as printed (the
// token after the first "worst_slack_ns="): the SDC
// pin-resolution unit's A4 judges agreement between two
// payloads exactly as printed, not after a float round trip.
static std::string PayloadSlackToken(const std::string& payload) {
  const std::string key = "worst_slack_ns=";
  const std::size_t at = payload.find(key);
  if (at == std::string::npos) return "";
  const std::size_t begin = at + key.size();
  std::size_t end = begin;
  while (end < payload.size() && payload[end] != ' ' &&
         payload[end] != '\n') {
    ++end;
  }
  return payload.substr(begin, end - begin);
}

// The same token as a number, for the A2 cross-path agreement
// (a tolerance comparison, unlike A4's exact printed match).
static double PayloadSlack(const std::string& payload) {
  const std::string token = PayloadSlackToken(payload);
  return token.empty() ? 0.0 : std::stod(token);
}

// The SDC pin-resolution unit's A4 (F5's re-judged A6 with
// the finite number restored): run_timing after both cts
// calls succeeds with source=odb, and its reported
// worst_slack_ns equals the second cts payload's reported
// worst_slack_ns exactly as printed: same database state,
// same scenes, same translated SDC, so the two analyses are
// the same computation. (This test replaces F5's
// CtsRunTimingPostureUnchanged, which pinned the shared
// failure the pin map now fixes.)
TEST(CoreCommands, CtsRunTimingAgreesWithCtsSlack) {
  TimingTempDir dir;
  Shell shell;
  BuildPlacedClockedDemoSession(shell, dir);
  ASSERT_TRUE(shell.Run("cts", {"-clock", "clk"}).ok);
  const CommandResult div_q = shell.Run("cts", {"-clock", "div_q"});
  ASSERT_TRUE(div_q.ok) << div_q.message;
  const CommandResult after = shell.Run("run_timing");
  ASSERT_TRUE(after.ok) << after.message;
  EXPECT_NE(after.payload.find("source=odb"), std::string::npos);
  const std::string cts_token = PayloadSlackToken(div_q.payload);
  ASSERT_FALSE(cts_token.empty());
  EXPECT_EQ(PayloadSlackToken(after.payload), cts_token);
}

// F5 A9: CTS does not disturb the place record or the
// timing session's answers. place_summary's header line
// (the recorded counts) is byte-identical after CTS; its
// per-instance lines legitimately grow, because they render
// the live database and CTS inserted buffer instances into
// it. timing_summary (clocks-only on this session: no
// run_timing has succeeded) is byte-identical.
TEST(CoreCommands, CtsLeavesPlaceAndTimingRecordsAlone) {
  TimingTempDir dir;
  Shell shell;
  BuildPlacedClockedDemoSession(shell, dir);
  const CommandResult place_before = shell.Run("place_summary");
  ASSERT_TRUE(place_before.ok) << place_before.message;
  const CommandResult timing_before = shell.Run("timing_summary");
  ASSERT_TRUE(timing_before.ok) << timing_before.message;
  const int placed_count = shell.ctx.place.placed_count;
  const long long hpwl = shell.ctx.place.hpwl_dbu;
  ASSERT_TRUE(shell.Run("cts", {"-clock", "clk"}).ok);
  ASSERT_TRUE(shell.Run("cts", {"-clock", "div_q"}).ok);
  EXPECT_EQ(shell.ctx.place.placed_count, placed_count);
  EXPECT_EQ(shell.ctx.place.hpwl_dbu, hpwl);
  const CommandResult place_after = shell.Run("place_summary");
  ASSERT_TRUE(place_after.ok) << place_after.message;
  EXPECT_EQ(place_after.payload.substr(
                0, place_after.payload.find('\n')),
            place_before.payload.substr(
                0, place_before.payload.find('\n')));
  const CommandResult timing_after = shell.Run("timing_summary");
  ASSERT_TRUE(timing_after.ok) << timing_after.message;
  EXPECT_EQ(timing_after.payload, timing_before.payload);
}

// F5 A8: on demo/synth, after the optloop flow through
// place, cts -clock vclk fails fast: vclk is a virtual
// clock (top.sdc creates it with no source), so no net by
// that name exists and the driver reports it not found.
// No record is stored, and cts_summary still fails fast.
TEST(CoreCommands, CtsOnClocklessOptloopFailsFast) {
  TimingTempDir dir;
  Shell shell;
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  const std::string demo_dir = EOS_DEMO_SYNTH_DIR;
  ASSERT_TRUE(shell.Run("create_scenario",
                        {"func_tt", "func", "tt", "estimate"})
                  .ok);
  ASSERT_TRUE(shell.Run("read_liberty", {"tt", mock_dir + "/eos_mock.lib"})
                  .ok);
  ASSERT_TRUE(shell.Run("read_verilog", {demo_dir + "/optloop.v", "optloop"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok);
  ASSERT_TRUE(shell.Run("synth_map", {"-target", "area"}).ok);
  ASSERT_TRUE(shell.Run("read_sdc", {demo_dir + "/top.sdc"}).ok);
  const std::string def_path = dir.Path("optloop.def");
  ASSERT_TRUE(shell.Run("write_def",
                        {def_path, "-lef", mock_dir + "/eos_mock.lef",
                         "-tlef", mock_dir + "/eos_mock.tlef"})
                  .ok);
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.tlef"}).ok);
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.lef"}).ok);
  ASSERT_TRUE(shell.Run("read_def", {def_path}).ok);
  ASSERT_TRUE(shell.Run("floorplan").ok);
  ASSERT_TRUE(shell.Run("place").ok);
  const CommandResult result = shell.Run("cts", {"-clock", "vclk"});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidState);
  EXPECT_NE(result.message.find("clock net not found"),
            std::string::npos);
  EXPECT_TRUE(shell.ctx.cts.nets.empty());
  const CommandResult summary = shell.Run("cts_summary");
  ASSERT_FALSE(summary.ok);
  EXPECT_EQ(summary.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(summary.message.find("no clock tree: eos::cts first"),
            std::string::npos);
}

// The clocked demo session through route (the F5 chain, then
// one bare route run), the starting point of the F6 route
// acceptance tests.
static void BuildRoutedClockedDemoSession(Shell& shell,
                                          TimingTempDir& dir) {
  BuildPlacedClockedDemoSession(shell, dir);
  ASSERT_TRUE(shell.Run("cts", {"-clock", "clk"}).ok);
  ASSERT_TRUE(shell.Run("cts", {"-clock", "div_q"}).ok);
  const CommandResult route = shell.Run("route", {});
  ASSERT_TRUE(route.ok) << route.message;
}

// The routed clocked demo session plus one extract run with
// the mock rules file (the F7 chain), the starting point of
// the F7 extract acceptance tests that do not need the
// extract payload itself.
static void BuildExtractedClockedDemoSession(Shell& shell,
                                             TimingTempDir& dir) {
  BuildRoutedClockedDemoSession(shell, dir);
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  const CommandResult extract = shell.Run(
      "extract_parasitics",
      {dir.Path("clk_top.spef"), "-model",
       mock_dir + "/eos_mock.rules"});
  ASSERT_TRUE(extract.ok) << extract.message;
}

// The extracted clocked demo session plus one bare finish
// run (the F8 chain), the starting point of the F8 finish
// acceptance tests that do not need the finish payload
// itself.
static void BuildFinishedClockedDemoSession(Shell& shell,
                                            TimingTempDir& dir) {
  BuildExtractedClockedDemoSession(shell, dir);
  const CommandResult finish = shell.Run("finish", {});
  ASSERT_TRUE(finish.ok) << finish.message;
}

// Parses one integer header value out of a route payload's
// first line ("key=<value>" among space-separated terms).
// Returns -1 when the key is absent or the value is not an
// integer; the tests assert on the returned value, so a
// missing key fails loudly instead of passing silently.
static long long RouteHeaderInt(const std::string& payload,
                                const std::string& key) {
  const std::string token = key + "=";
  const std::size_t at = payload.find(token);
  if (at == std::string::npos) return -1;
  const std::size_t begin = at + token.size();
  std::size_t end = begin;
  while (end < payload.size() && payload[end] != ' ' &&
         payload[end] != '\n') {
    ++end;
  }
  if (end == begin) return -1;
  try {
    return std::stoll(payload.substr(begin, end - begin));
  } catch (...) {
    return -1;
  }
}

// Counts the lines of a route_summary payload starting with
// the given tag ("layer ", "wire ", "via ", "unwired ").
static int CountRouteLines(const std::string& payload,
                           const std::string& tag) {
  int count = 0;
  std::istringstream in(payload);
  std::string line;
  while (std::getline(in, line)) {
    if (line.rfind(tag, 0) == 0) ++count;
  }
  return count;
}

// Counts the distinct nets named on the wire lines of a
// route_summary payload.
static int CountWiredNets(const std::string& payload) {
  std::set<std::string> nets;
  std::istringstream in(payload);
  std::string line;
  while (std::getline(in, line)) {
    if (line.rfind("wire net=", 0) != 0) continue;
    const std::size_t begin = std::string("wire net=").size();
    const std::size_t end = line.find(' ', begin);
    if (end == std::string::npos) continue;
    nets.insert(line.substr(begin, end - begin));
  }
  return static_cast<int>(nets.size());
}

// Whether the wire lines of a route_summary payload carry at
// least one segment for the named net.
static bool NetHasWire(const std::string& payload,
                       const std::string& net) {
  return payload.find("wire net=" + net + " ") != std::string::npos;
}

// F6 A1 + A2: the full chain runs in one session through the
// bare route call; routed equals total (the test parses the
// payload's total rather than asserting a figure the design
// invents); guides are above zero; one layer term per routing
// layer in the default range (10 on the mock, em1 through
// em10); detailed iterations stay within the bound of 64; and
// stopped_at_bound is false exactly when violations are zero.
// Overflow and violations are recorded whatever they measure
// (the design judges them as reported, never failed on). The
// payload ends with the finite scene slack (the SDC
// pin-resolution unit supersedes the unavailable statement
// this payload carried through F6, the same supersession as
// place's and both cts payloads').
TEST(CoreCommands, RouteRunsClockedDemoEndToEnd) {
  TimingTempDir dir;
  Shell shell;
  BuildPlacedClockedDemoSession(shell, dir);
  ASSERT_TRUE(shell.Run("cts", {"-clock", "clk"}).ok);
  ASSERT_TRUE(shell.Run("cts", {"-clock", "div_q"}).ok);
  const CommandResult result = shell.Run("route", {});
  ASSERT_TRUE(result.ok) << result.message;
  const long long routed = RouteHeaderInt(result.payload, "routed");
  const long long total = RouteHeaderInt(result.payload, "total");
  ASSERT_GE(routed, 0);
  ASSERT_GE(total, 0);
  EXPECT_EQ(routed, total);
  EXPECT_GT(RouteHeaderInt(result.payload, "guides"), 0);
  EXPECT_NE(result.payload.find("layer_1=em1"), std::string::npos);
  EXPECT_NE(result.payload.find("layer_10=em10"), std::string::npos);
  EXPECT_EQ(RouteHeaderInt(result.payload, "detailed_bound"), 64);
  const long long iterations =
      RouteHeaderInt(result.payload, "detailed_iterations");
  EXPECT_GE(iterations, 1);
  EXPECT_LE(iterations, 64);
  const long long violations =
      RouteHeaderInt(result.payload, "violations");
  ASSERT_GE(violations, 0);
  const bool stopped =
      result.payload.find("stopped_at_bound=true") != std::string::npos;
  EXPECT_EQ(stopped, violations > 0 && iterations >= 64);
  EXPECT_NE(result.payload.find("liberty_corner=tt"), std::string::npos);
  EXPECT_NE(result.payload.find("scene=func_tt worst_slack_ns="),
            std::string::npos);
  EXPECT_EQ(result.payload.find("sta_slack_ns=unavailable"),
            std::string::npos);
}

// F6 A3, the fail-fast half: route_summary with an empty
// record, in a fresh session and in a placed session that
// has run CTS but not route.
TEST(CoreCommands, RouteSummaryFailsFastWithoutRoute) {
  Shell shell;
  const CommandResult fresh = shell.Run("route_summary");
  ASSERT_FALSE(fresh.ok);
  EXPECT_EQ(fresh.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(fresh.message.find("no routing: eos::route first"),
            std::string::npos);

  TimingTempDir dir;
  Shell placed;
  BuildPlacedClockedDemoSession(placed, dir);
  ASSERT_TRUE(placed.Run("cts", {"-clock", "clk"}).ok);
  const CommandResult result = placed.Run("route_summary");
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no routing: eos::route first"),
            std::string::npos);
  EXPECT_FALSE(placed.ctx.route.routed);
}

// F6 A3 + A5: after the run, route_summary returns the
// record line by line (header counts equal to the route
// payload's, one layer line per layer in range with the
// payload's per-layer numbers, the slack line equal to the
// record's finite post-route slack: the SDC pin-resolution
// unit supersedes the unavailable statement the record
// carried through F6), and the geometry cross-check: at
// least one wire segment for every routed net, the clk and
// div_q nets wired, and the unwired net count matching the
// header's routed-versus-total gap.
TEST(CoreCommands, RouteSummaryReportsRecordedRun) {
  TimingTempDir dir;
  Shell shell;
  BuildPlacedClockedDemoSession(shell, dir);
  ASSERT_TRUE(shell.Run("cts", {"-clock", "clk"}).ok);
  ASSERT_TRUE(shell.Run("cts", {"-clock", "div_q"}).ok);
  const CommandResult route = shell.Run("route", {});
  ASSERT_TRUE(route.ok) << route.message;
  ASSERT_TRUE(shell.ctx.route.routed);
  const CommandResult summary = shell.Run("route_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  // The summary must reproduce the record line by line. The
  // record's slack is formatted as the summary formats it
  // (the registry's FormatNumber: an ostringstream at
  // precision 10).
  ASSERT_EQ(shell.ctx.route.scene_slacks.size(), 1u);
  EXPECT_EQ(shell.ctx.route.scene_slacks[0].first, "func_tt");
  EXPECT_TRUE(std::isfinite(shell.ctx.route.scene_slacks[0].second));
  EXPECT_TRUE(shell.ctx.route.sta_note.empty());
  {
    std::ostringstream out;
    out << std::setprecision(10)
        << shell.ctx.route.scene_slacks[0].second;
    EXPECT_NE(summary.payload.find("\nslack scene=func_tt "
                                   "worst_slack_ns=" +
                                   out.str()),
              std::string::npos);
  }
  EXPECT_EQ(RouteHeaderInt(summary.payload, "routed"),
            RouteHeaderInt(route.payload, "routed"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "total"),
            RouteHeaderInt(route.payload, "total"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "guides"),
            RouteHeaderInt(route.payload, "guides"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "overflow"),
            RouteHeaderInt(route.payload, "overflow"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "violations"),
            RouteHeaderInt(route.payload, "violations"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "detailed_iterations"),
            RouteHeaderInt(route.payload, "detailed_iterations"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "detailed_bound"),
            RouteHeaderInt(route.payload, "detailed_bound"));
  EXPECT_NE(summary.payload.find("liberty_corner=tt"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("die="), std::string::npos);
  EXPECT_NE(summary.payload.find("core="), std::string::npos);
  // U6b: the header carries the database units and the site
  // grid the layout canvas snaps rulers to (the mock site
  // em_site is 0.2 by 3.2 um; the mock tech is 2000 DBU/um,
  // so the site is 400 by 6400 DBU).
  EXPECT_EQ(RouteHeaderInt(summary.payload, "dbu_per_micron"), 2000);
  EXPECT_NE(summary.payload.find("site=400,6400"), std::string::npos);
  // One layer line per layer in range (10 on the mock), with
  // the payload's per-layer numbers.
  EXPECT_EQ(CountRouteLines(summary.payload, "layer "), 10);
  for (int layer = 1; layer <= 10; ++layer) {
    const std::string term =
        "layer number=" + std::to_string(layer) + " name=em" +
        std::to_string(layer) + " ";
    EXPECT_NE(summary.payload.find(term), std::string::npos)
        << "missing layer line: " << term;
  }
  // The geometry cross-check (A5): every routed net has at
  // least one segment, clk and div_q are wired, and the
  // unwired count matches the header gap exactly.
  const long long routed = RouteHeaderInt(summary.payload, "routed");
  const long long total = RouteHeaderInt(summary.payload, "total");
  EXPECT_EQ(CountWiredNets(summary.payload), routed);
  EXPECT_TRUE(NetHasWire(summary.payload, "clk"));
  EXPECT_TRUE(NetHasWire(summary.payload, "div_q"));
  EXPECT_EQ(CountRouteLines(summary.payload, "unwired "),
            static_cast<int>(total - routed));
  EXPECT_EQ(summary.payload.find("sta_note"), std::string::npos);
}

// U6b: the small routed fixture with one dangling net
// reports the header units and site grid and the unwired
// line's pin center. The DEF places u3 at (3000,1000),
// but place re-places it; the measured placed Y center
// (cell-local (360,150) from the 0.26..0.46 by 0.05..0.25
// um pin rect) is (4960,5290) DBU.
TEST(CoreCommands, RouteSummaryReportsUnitsSiteAndUnwiredPins) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kFinishLef)).ok());
  ASSERT_TRUE(
      database.ReadDef(dir.Write("top.def", kFloorplanDanglingDef))
          .ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(
      shell.Run("read_liberty",
                {"tt", dir.Write("cells.lib", kTimingLiberty)}).ok);
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);
  ASSERT_TRUE(shell.Run("place", {}).ok);
  const CommandResult route = shell.Run("route", {});
  ASSERT_TRUE(route.ok) << route.message;
  const CommandResult summary = shell.Run("route_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_EQ(RouteHeaderInt(summary.payload, "dbu_per_micron"), 1000);
  EXPECT_NE(summary.payload.find("site=460,2720"), std::string::npos);
  EXPECT_EQ(RouteHeaderInt(summary.payload, "routed"), 3);
  EXPECT_EQ(RouteHeaderInt(summary.payload, "total"), 4);
  EXPECT_EQ(CountRouteLines(summary.payload, "unwired "), 1);
  EXPECT_NE(
      summary.payload.find("unwired net=n_dangling pins=4960,5290"),
      std::string::npos);
}

// F6 record semantics: a second route in the same session
// succeeds (the runner strips prior guides and wires, so a
// re-run genuinely re-routes) and the record and
// route_summary hold the second run's numbers, whatever they
// measure; the test asserts record-equals-second-payload, not
// fixed counts.
TEST(CoreCommands, RouteRerunReplacesRecord) {
  TimingTempDir dir;
  Shell shell;
  BuildRoutedClockedDemoSession(shell, dir);
  const CommandResult first = shell.Run("route", {});
  ASSERT_TRUE(first.ok) << first.message;
  const CommandResult second = shell.Run("route", {});
  ASSERT_TRUE(second.ok) << second.message;
  ASSERT_TRUE(shell.ctx.route.routed);
  const CommandResult summary = shell.Run("route_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_EQ(RouteHeaderInt(summary.payload, "routed"),
            RouteHeaderInt(second.payload, "routed"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "total"),
            RouteHeaderInt(second.payload, "total"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "guides"),
            RouteHeaderInt(second.payload, "guides"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "violations"),
            RouteHeaderInt(second.payload, "violations"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "detailed_iterations"),
            RouteHeaderInt(second.payload, "detailed_iterations"));
}

// F6 A5, the clock view after route: routing moves no
// instance and rebuilds no tree, so clock_network_summary
// still shows both trees per pin with the same sink counts
// and buffer nodes as after CTS.
TEST(CoreCommands, RouteLeavesClockViewUnchanged) {
  TimingTempDir dir;
  Shell shell;
  BuildRoutedClockedDemoSession(shell, dir);
  const CommandResult pins = shell.Run("clock_network_summary");
  ASSERT_TRUE(pins.ok) << pins.message;
  EXPECT_NE(pins.payload.find("stage=mapped clocks=2"),
            std::string::npos);
  EXPECT_NE(pins.payload.find(
                "clock name=clk generated=0 period=5 rise=0 fall=2.5 "
                "skew=0.1 source={clk} sinks=23 latency=- master=- "
                "modification=- tree=pins"),
            std::string::npos);
  EXPECT_NE(pins.payload.find(
                "clock name=clk_div generated=1 period=10 rise=0 "
                "fall=5 skew=0.1 source={u_div/q} sinks=8 latency=- "
                "master=clk modification={divide_by(2)} tree=pins"),
            std::string::npos);
  EXPECT_NE(pins.payload.find(
                "name={u_div/_17_} pin=CK count=- generates=clk_div"),
            std::string::npos);
  EXPECT_EQ(CountCtsBufferNodes(shell, pins.payload, "clk"), 3);
  EXPECT_EQ(CountCtsBufferNodes(shell, pins.payload, "clk_div"), 3);
}

// The SDC pin-resolution unit's A4 at the route stage
// (F6's re-judged A6 with the finite number restored):
// run_timing after route succeeds with source=odb, and its
// reported worst_slack_ns equals the route payload's
// reported worst_slack_ns exactly as printed: same database
// state, same scenes, same translated SDC. (This test
// replaces F6's RouteRunTimingPostureUnchanged, which pinned
// the shared failure the pin map now fixes; its per-test
// ctest entry keeps the F6 isolation, under the same entry
// name.)
TEST(CoreCommands, RouteRunTimingAgreesWithRouteSlack) {
  TimingTempDir dir;
  Shell shell;
  BuildPlacedClockedDemoSession(shell, dir);
  ASSERT_TRUE(shell.Run("cts", {"-clock", "clk"}).ok);
  ASSERT_TRUE(shell.Run("cts", {"-clock", "div_q"}).ok);
  const CommandResult route = shell.Run("route", {});
  ASSERT_TRUE(route.ok) << route.message;
  const CommandResult after = shell.Run("run_timing");
  ASSERT_TRUE(after.ok) << after.message;
  EXPECT_NE(after.payload.find("source=odb"), std::string::npos);
  const std::string route_token = PayloadSlackToken(route.payload);
  ASSERT_FALSE(route_token.empty());
  EXPECT_EQ(PayloadSlackToken(after.payload), route_token);
}

// F7: extract_summary with an empty record fails fast, on a
// fresh session: the record check is the query's only gate.
TEST(CoreCommands, ExtractSummaryFailsFastBeforeExtract) {
  Shell shell;
  const CommandResult result = shell.Run("extract_summary");
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(
      result.message.find("no extraction: eos::extract_parasitics "
                          "first"),
      std::string::npos);
  EXPECT_FALSE(shell.ctx.extract.extracted);
}

// Builds the small routed fixture session of
// FinishAndWriteGdsRunOnRoutedDesign (imported, floorplanned,
// placed, routed; no synth), the fast starting point of the
// non-isolated F8 summary tests.
static void BuildRoutedFixtureSession(Shell& shell,
                                      TimingTempDir& dir) {
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kFinishLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(
      shell.Run("read_liberty",
                {"tt", dir.Write("cells.lib", kTimingLiberty)}).ok);
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);
  ASSERT_TRUE(shell.Run("place", {}).ok);
  ASSERT_TRUE(shell.Run("route", {}).ok);
}

// F8 A2, the fail-fast half: finish_summary with an empty
// record fails with the section 3.4 message, in a fresh
// session and in a routed session that has not finished.
TEST(CoreCommands, FinishSummaryFailsFastBeforeFinish) {
  Shell shell;
  const CommandResult fresh = shell.Run("finish_summary");
  ASSERT_FALSE(fresh.ok);
  EXPECT_EQ(fresh.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(fresh.message.find("no finish: eos::finish first"),
            std::string::npos);
  EXPECT_FALSE(shell.ctx.finish.finished);

  TimingTempDir dir;
  Shell routed;
  BuildRoutedFixtureSession(routed, dir);
  const CommandResult result = routed.Run("finish_summary");
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no finish: eos::finish first"),
            std::string::npos);
  EXPECT_FALSE(routed.ctx.finish.finished);
}

// F8 A2, the fail-fast half: gds_summary with an empty
// record fails with the section 3.5 message, in a fresh
// session and in a finished session that has not exported.
TEST(CoreCommands, GdsSummaryFailsFastBeforeWriteGds) {
  Shell shell;
  const CommandResult fresh = shell.Run("gds_summary");
  ASSERT_FALSE(fresh.ok);
  EXPECT_EQ(fresh.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(fresh.message.find("no gds: eos::write_gds first"),
            std::string::npos);
  EXPECT_FALSE(shell.ctx.gds.written);

  TimingTempDir dir;
  Shell finished;
  BuildRoutedFixtureSession(finished, dir);
  ASSERT_TRUE(finished.Run("finish", {}).ok);
  const CommandResult result = finished.Run("gds_summary");
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no gds: eos::write_gds first"),
            std::string::npos);
  EXPECT_FALSE(finished.ctx.gds.written);
}

// F8 A2 on the small routed fixture: after finish,
// finish_summary's payload is the finish payload's four
// values under the finish lead word, exactly; the finish
// record holds the run's report field for field.
TEST(CoreCommands, FinishSummaryReportsRecordedRun) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kFinishLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(
      shell.Run("read_liberty",
                {"tt", dir.Write("cells.lib", kTimingLiberty)}).ok);
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);
  ASSERT_TRUE(shell.Run("place", {}).ok);
  ASSERT_TRUE(shell.Run("route", {}).ok);
  const CommandResult finish = shell.Run("finish", {});
  ASSERT_TRUE(finish.ok) << finish.message;
  ASSERT_TRUE(shell.ctx.finish.finished);
  EXPECT_EQ(shell.ctx.finish.filler_count,
            static_cast<int>(RouteHeaderInt(finish.payload, "fillers")));
  EXPECT_EQ(shell.ctx.finish.grid_shape_count,
            static_cast<int>(
                RouteHeaderInt(finish.payload, "grid_shapes")));
  EXPECT_EQ(shell.ctx.finish.metal_fill_count,
            static_cast<int>(
                RouteHeaderInt(finish.payload, "metal_fills")));
  EXPECT_FALSE(shell.ctx.finish.with_pdn);
  const CommandResult summary = shell.Run("finish_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_EQ(summary.payload, "finish " + finish.payload);
}

// F8 A8's file leg: with a GDS record in place, deleting
// the exported file outside the session makes gds_summary
// fail, naming the recorded path: never a header-only
// success over a missing file.
TEST(CoreCommands, GdsSummaryFailsFastOnMissingFile) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kFinishLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(
      shell.Run("read_liberty",
                {"tt", dir.Write("cells.lib", kTimingLiberty)}).ok);
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);
  ASSERT_TRUE(shell.Run("place", {}).ok);
  ASSERT_TRUE(shell.Run("route", {}).ok);
  ASSERT_TRUE(shell.Run("finish", {}).ok);
  const std::string gds_path = dir.Path("top.gds");
  ASSERT_TRUE(shell.Run("write_gds", {gds_path}).ok);
  ASSERT_TRUE(shell.ctx.gds.written);
  const CommandResult before = shell.Run("gds_summary");
  ASSERT_TRUE(before.ok) << before.message;
  std::error_code ec;
  ASSERT_TRUE(std::filesystem::remove(gds_path, ec));
  const CommandResult result = shell.Run("gds_summary");
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidState);
  EXPECT_NE(result.message.find("cannot read GDS file " + gds_path),
            std::string::npos);
}

// F8 A8's record leg: a failed finish after a successful
// one leaves both records holding the successful runs. On
// the finish fixture (no supply nets in the DEF), a -pdn
// finish fails fast; the finish record and the GDS record
// keep the earlier successful runs, and both summaries
// still report them.
TEST(CoreCommands, FailedFinishKeepsSuccessfulRecords) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kFinishLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(
      shell.Run("read_liberty",
                {"tt", dir.Write("cells.lib", kTimingLiberty)}).ok);
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);
  ASSERT_TRUE(shell.Run("place", {}).ok);
  ASSERT_TRUE(shell.Run("route", {}).ok);
  const CommandResult finish = shell.Run("finish", {});
  ASSERT_TRUE(finish.ok) << finish.message;
  ASSERT_TRUE(shell.Run("write_gds", {dir.Path("top.gds")}).ok);
  const CommandResult summary_before = shell.Run("finish_summary");
  ASSERT_TRUE(summary_before.ok) << summary_before.message;
  const CommandResult failed = shell.Run("finish", {"-pdn"});
  ASSERT_FALSE(failed.ok);
  ASSERT_TRUE(shell.ctx.finish.finished);
  ASSERT_TRUE(shell.ctx.gds.written);
  const CommandResult summary_after = shell.Run("finish_summary");
  ASSERT_TRUE(summary_after.ok) << summary_after.message;
  EXPECT_EQ(summary_after.payload, summary_before.payload);
  const CommandResult gds_summary = shell.Run("gds_summary");
  ASSERT_TRUE(gds_summary.ok) << gds_summary.message;
}

// F7 A7: on a placed-but-unrouted fixture session (imported,
// floorplanned, placed, no route, no synth),
// extract_parasitics fails with the runner's not-routed
// message and the extract record stays empty, so
// extract_summary still fails fast after it.
TEST(CoreCommands, ExtractFailsFastBeforeRoute) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kRouteLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(
      shell.Run("read_liberty",
                {"tt", dir.Write("cells.lib", kTimingLiberty)}).ok);
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);
  ASSERT_TRUE(shell.Run("place", {}).ok);
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  const CommandResult result = shell.Run(
      "extract_parasitics",
      {dir.Path("out.spef"), "-model", mock_dir + "/eos_mock.rules"});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidState);
  EXPECT_NE(result.message.find("design is not routed"),
            std::string::npos);
  EXPECT_FALSE(shell.ctx.extract.extracted);
  const CommandResult summary = shell.Run("extract_summary");
  ASSERT_FALSE(summary.ok);
  EXPECT_EQ(summary.diag, Diag::kInvalidConfiguration);
}

// F7 A7: on the routed small fixture, a nonexistent model
// path fails with the runner's cannot-read message naming
// the path verbatim (the runner's ladder checks routed
// before model readability, so the honest setup routes
// first, still without synth).
TEST(CoreCommands, ExtractFailsFastWithMissingModel) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kRouteLef)).ok());
  ASSERT_TRUE(database.ReadDef(dir.Write("top.def", kFloorplanDef)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(
      shell.Run("read_liberty",
                {"tt", dir.Write("cells.lib", kTimingLiberty)}).ok);
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);
  ASSERT_TRUE(shell.Run("place", {}).ok);
  ASSERT_TRUE(shell.Run("route", {"-max_iterations", "1",
                                  "-bottom_layer", "metal1",
                                  "-top_layer", "metal2"})
                  .ok);
  const std::string missing = dir.Path("no_such.rules");
  const CommandResult result = shell.Run(
      "extract_parasitics", {dir.Path("out.spef"), "-model", missing});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidState);
  EXPECT_NE(result.message.find("cannot read extraction model file " +
                                missing),
            std::string::npos);
  EXPECT_FALSE(shell.ctx.extract.extracted);
}

// F7 A1 + A2: the full chain runs in one session through the
// bare extract_parasitics call with the mock rules file; the
// payload's nets equal the route payload's routed count
// measured in the same session (the test asserts equality
// with the measured count, not a figure the design
// invents); rsegs and cap_nodes are above zero; cc_segs is
// recorded, not gated; the SPEF file exists and is
// non-empty; and the payload ends with the finite per-scene
// STA leg (the post-PR-146 posture), not an unavailable
// statement.
TEST(CoreCommands, ExtractRunsClockedDemoEndToEnd) {
  TimingTempDir dir;
  Shell shell;
  BuildRoutedClockedDemoSession(shell, dir);
  const long long routed =
      RouteHeaderInt(shell.Run("route_summary").payload, "routed");
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  const std::string spef_path = dir.Path("clk_top.spef");
  const CommandResult result = shell.Run(
      "extract_parasitics",
      {spef_path, "-model", mock_dir + "/eos_mock.rules"});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_EQ(RouteHeaderInt(result.payload, "nets"), routed);
  EXPECT_GT(RouteHeaderInt(result.payload, "rsegs"), 0);
  EXPECT_GT(RouteHeaderInt(result.payload, "cap_nodes"), 0);
  EXPECT_GE(RouteHeaderInt(result.payload, "cc_segs"), 0);
  EXPECT_NE(result.payload.find("spef=" + spef_path),
            std::string::npos);
  EXPECT_NE(result.payload.find("scene=func_tt worst_slack_ns="),
            std::string::npos);
  EXPECT_EQ(result.payload.find("sta_slack_ns=unavailable"),
            std::string::npos);
  std::error_code ec;
  EXPECT_GT(std::filesystem::file_size(spef_path, ec), 0u);
  ASSERT_TRUE(shell.ctx.extract.extracted);
  EXPECT_EQ(shell.ctx.extract.nets_extracted,
            static_cast<int>(routed));
  EXPECT_EQ(shell.ctx.extract.spef_path, spef_path);
  EXPECT_EQ(shell.ctx.extract.model_path,
            mock_dir + "/eos_mock.rules");
}

// F7 A3: after the run, extract_summary's header reports the
// extract payload's counts and both paths exactly, and its
// slack line equals the extract payload's scene slack
// exactly as printed. Before the comparison exists the
// summary carries no compare line.
TEST(CoreCommands, ExtractSummaryReportsRecordedRun) {
  TimingTempDir dir;
  Shell shell;
  BuildRoutedClockedDemoSession(shell, dir);
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  const std::string spef_path = dir.Path("clk_top.spef");
  const CommandResult extract = shell.Run(
      "extract_parasitics",
      {spef_path, "-model", mock_dir + "/eos_mock.rules"});
  ASSERT_TRUE(extract.ok) << extract.message;
  const CommandResult summary = shell.Run("extract_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_EQ(RouteHeaderInt(summary.payload, "nets"),
            RouteHeaderInt(extract.payload, "nets"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "rsegs"),
            RouteHeaderInt(extract.payload, "rsegs"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "cap_nodes"),
            RouteHeaderInt(extract.payload, "cap_nodes"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "cc_segs"),
            RouteHeaderInt(extract.payload, "cc_segs"));
  EXPECT_NE(summary.payload.find("spef=" + spef_path),
            std::string::npos);
  EXPECT_NE(summary.payload.find("model=" + mock_dir +
                                 "/eos_mock.rules"),
            std::string::npos);
  const std::string slack_token = PayloadSlackToken(extract.payload);
  ASSERT_FALSE(slack_token.empty());
  EXPECT_NE(summary.payload.find("\nslack scene=func_tt "
                                 "worst_slack_ns=" +
                                 slack_token),
            std::string::npos);
  EXPECT_EQ(summary.payload.find("\ncompare "), std::string::npos);
  EXPECT_EQ(summary.payload.find("sta_note"), std::string::npos);
}

// F7 A3, the re-run half: a second extract_parasitics in the
// same session succeeds (the runner's measured re-run
// posture) and the record then holds the second run's SPEF
// path, with counts equal to the first run's.
TEST(CoreCommands, ExtractRerunReplacesRecord) {
  TimingTempDir dir;
  Shell shell;
  BuildExtractedClockedDemoSession(shell, dir);
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  const std::string second_path = dir.Path("clk_top_second.spef");
  const CommandResult second = shell.Run(
      "extract_parasitics",
      {second_path, "-model", mock_dir + "/eos_mock.rules"});
  ASSERT_TRUE(second.ok) << second.message;
  ASSERT_TRUE(shell.ctx.extract.extracted);
  EXPECT_EQ(shell.ctx.extract.spef_path, second_path);
  const CommandResult summary = shell.Run("extract_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_EQ(RouteHeaderInt(summary.payload, "nets"),
            RouteHeaderInt(second.payload, "nets"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "rsegs"),
            RouteHeaderInt(second.payload, "rsegs"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "cap_nodes"),
            RouteHeaderInt(second.payload, "cap_nodes"));
  EXPECT_NE(summary.payload.find("spef=" + second_path),
            std::string::npos);
}

// Extract-fix A2 (design section 6): the routed clocked demo's
// wire streams survive extract_parasitics byte for byte, in
// process. The test snapshots every net's raw opcode/data
// stream and flags through the session's own database handle
// after route, runs the bare extract_parasitics call with the
// mock rules file, and asserts: every stream byte-identical,
// isWireOrdered and isDisconnected as recorded, no net gained
// or lost a wire, and the SWire census on processed
// (non-supply) nets zero before and zero after. The extract
// payload's counts are judged within this session: nets is
// the routed net count (185, the route record's), cap_nodes
// equals rsegs (the extractor creates one cap node per
// segment), both segment counts are above zero, and a second
// extract_parasitics run in the same session reproduces the
// first run's counts exactly, with the streams still
// byte-identical after it. The segment counts are NOT pinned
// to F7's absolute values: they follow the routed geometry,
// and route outcomes vary between processes (the F6
// phenomenon). PR 151's first CI run routed differently
// (rsegs=2632, cap_nodes=2632, cc_segs=1946 there against
// 2486/2486/1786 in every local run) and refuted the
// absolute pin; design section 15 records the correction.
// F7's absolute numbers stand where they were measured:
// the standalone demo runs behind A3 and the demo README.
TEST(CoreCommands, ExtractPreservesRoutedWiresEndToEnd) {
  TimingTempDir dir;
  Shell shell;
  BuildRoutedClockedDemoSession(shell, dir);
  ASSERT_TRUE(shell.ctx.timing.odb.has_value());
  odb::dbBlock* block = shell.ctx.timing.odb->RawDatabase()
                            ->getChip()
                            ->getBlock();
  ASSERT_NE(block, nullptr);
  struct WireState {
    bool has_wire = false;
    std::vector<std::pair<unsigned char, int>> stream;
    bool disconnected = false;
    bool wire_ordered = false;
  };
  std::map<std::string, WireState> before;
  std::size_t total_entries = 0;
  int swires_before = 0;
  for (odb::dbNet* net : block->getNets()) {
    WireState state;
    state.disconnected = net->isDisconnected();
    state.wire_ordered = net->isWireOrdered();
    odb::dbWire* wire = net->getWire();
    state.has_wire = wire != nullptr;
    if (wire != nullptr) {
      const unsigned int n = wire->length();
      state.stream.reserve(n);
      for (unsigned int i = 0; i < n; ++i) {
        state.stream.emplace_back(
            wire->getOpcode(static_cast<int>(i)),
            wire->getData(static_cast<int>(i)));
      }
    }
    total_entries += state.stream.size();
    if (!net->getSigType().isSupply()) {
      swires_before += static_cast<int>(net->getSWires().size());
    }
    before[net->getName()] = std::move(state);
  }
  EXPECT_EQ(before.size(), 185u);
  std::cout << "snapshotted nets=" << before.size()
            << " stream entries=" << total_entries
            << " swires before=" << swires_before << "\n";
  EXPECT_EQ(swires_before, 0);
  // The post-run state check, applied after each extraction
  // run below: every stream byte-identical to the snapshot,
  // flags as recorded, no net gained or lost a wire. It
  // refreshes swires_after with the SWire census on
  // processed nets after the run.
  int swires_after = 0;
  auto check_preserved = [&]() {
    swires_after = 0;
    std::size_t seen = 0;
    for (odb::dbNet* net : block->getNets()) {
      const auto it = before.find(net->getName());
      ASSERT_NE(it, before.end()) << "net appeared: " << net->getName();
      ++seen;
      const WireState& want = it->second;
      EXPECT_EQ(net->isDisconnected(), want.disconnected)
          << "net " << net->getName();
      EXPECT_EQ(net->isWireOrdered(), want.wire_ordered)
          << "net " << net->getName();
      odb::dbWire* wire = net->getWire();
      ASSERT_EQ(wire != nullptr, want.has_wire)
          << "net " << net->getName() << " gained or lost a wire";
      if (wire != nullptr) {
        ASSERT_EQ(wire->length(), want.stream.size())
            << "net " << net->getName();
        bool identical = true;
        for (unsigned int i = 0; i < wire->length(); ++i) {
          if (wire->getOpcode(static_cast<int>(i)) !=
                  want.stream[i].first ||
              wire->getData(static_cast<int>(i)) !=
                  want.stream[i].second) {
            identical = false;
            break;
          }
        }
        EXPECT_TRUE(identical)
            << "net " << net->getName() << " wire stream changed";
      }
      if (!net->getSigType().isSupply()) {
        swires_after += static_cast<int>(net->getSWires().size());
      }
    }
    EXPECT_EQ(seen, before.size());
  };
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  const std::string spef_path = dir.Path("clk_top.spef");
  const CommandResult result = shell.Run(
      "extract_parasitics",
      {spef_path, "-model", mock_dir + "/eos_mock.rules"});
  ASSERT_TRUE(result.ok) << result.message;
  // The payload counts, judged within this session (see the
  // header comment): nets is the routed net count, cap_nodes
  // equals rsegs (one cap node per segment), and both
  // segment counts are above zero, so the extraction plainly
  // ran on this session's routed geometry. The absolute
  // counts follow that geometry; they are pinned only
  // against this session's own rerun, below.
  const long long nets = RouteHeaderInt(result.payload, "nets");
  const long long rsegs = RouteHeaderInt(result.payload, "rsegs");
  const long long cap_nodes =
      RouteHeaderInt(result.payload, "cap_nodes");
  const long long cc_segs = RouteHeaderInt(result.payload, "cc_segs");
  std::cout << "extract counts nets=" << nets << " rsegs=" << rsegs
            << " cap_nodes=" << cap_nodes << " cc_segs=" << cc_segs
            << "\n";
  EXPECT_EQ(nets, 185);
  EXPECT_EQ(cap_nodes, rsegs);
  EXPECT_GT(rsegs, 0);
  EXPECT_GT(cc_segs, 0);
  check_preserved();
  std::cout << "swires after=" << swires_after << "\n";
  EXPECT_EQ(swires_after, 0);
  // A second extraction in the same session reproduces the
  // first run's counts exactly (the rerun posture, judged
  // here on the demo session), and the routed streams
  // survive it byte for byte as well.
  const std::string second_path = dir.Path("clk_top_second.spef");
  const CommandResult second = shell.Run(
      "extract_parasitics",
      {second_path, "-model", mock_dir + "/eos_mock.rules"});
  ASSERT_TRUE(second.ok) << second.message;
  EXPECT_EQ(RouteHeaderInt(second.payload, "nets"), nets);
  EXPECT_EQ(RouteHeaderInt(second.payload, "rsegs"), rsegs);
  EXPECT_EQ(RouteHeaderInt(second.payload, "cap_nodes"), cap_nodes);
  EXPECT_EQ(RouteHeaderInt(second.payload, "cc_segs"), cc_segs);
  check_preserved();
  std::cout << "swires after rerun=" << swires_after << "\n";
  EXPECT_EQ(swires_after, 0);
}

// F7 A4: the extract record's func_tt slack equals the route
// record's func_tt slack exactly as printed (both are the
// same estimated analysis of the same routed database in
// the same session; the route unit's agreement, extended
// one stage), and a post-extract run_timing (estimate scene
// only) reproduces it exactly.
TEST(CoreCommands, ExtractRunTimingAgreesWithExtractSlack) {
  TimingTempDir dir;
  Shell shell;
  BuildExtractedClockedDemoSession(shell, dir);
  ASSERT_EQ(shell.ctx.extract.scene_slacks.size(), 1u);
  ASSERT_EQ(shell.ctx.route.scene_slacks.size(), 1u);
  EXPECT_EQ(shell.ctx.extract.scene_slacks[0].first, "func_tt");
  EXPECT_EQ(shell.ctx.extract.scene_slacks[0].second,
            shell.ctx.route.scene_slacks[0].second);
  const CommandResult after = shell.Run("run_timing");
  ASSERT_TRUE(after.ok) << after.message;
  const CommandResult summary = shell.Run("extract_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  const std::string summary_token = PayloadSlackToken(summary.payload);
  ASSERT_FALSE(summary_token.empty());
  EXPECT_EQ(PayloadSlackToken(after.payload), summary_token);
}

// The value of one key on the run_timing scene line for the
// named scene (the line starting "scene=<name> "), as
// printed. Returns "" when the scene line or the key is
// absent; the tests assert on the returned value, so a
// missing key fails loudly.
static std::string SceneLineValue(const std::string& payload,
                                  const std::string& scene,
                                  const std::string& key) {
  const std::string tag = "\nscene=" + scene + " ";
  const std::size_t at = payload.find(tag);
  if (at == std::string::npos) return "";
  const std::size_t line_end = payload.find('\n', at + 1);
  const std::string line =
      payload.substr(at + 1, line_end == std::string::npos
                                 ? std::string::npos
                                 : line_end - at - 1);
  const std::string token = key + "=";
  const std::size_t key_at = line.find(token);
  if (key_at == std::string::npos) return "";
  const std::size_t begin = key_at + token.size();
  std::size_t end = begin;
  while (end < line.size() && line[end] != ' ') ++end;
  return line.substr(begin, end - begin);
}

// The measured prefix of the run_timing scene line for the
// named scene: the whole line up to the report binding (the
// " report=" term). The artifact id in the binding is a
// registry counter that increments per run_timing, not a
// measurement, so the byte-identical leg of A5 judges the
// measured prefix.
static std::string SceneLineMeasuredPrefix(
    const std::string& payload, const std::string& scene) {
  const std::string tag = "\nscene=" + scene + " ";
  const std::size_t at = payload.find(tag);
  if (at == std::string::npos) return "";
  const std::size_t line_end = payload.find('\n', at + 1);
  std::string line =
      payload.substr(at + 1, line_end == std::string::npos
                                 ? std::string::npos
                                 : line_end - at - 1);
  const std::size_t report_at = line.find(" report=");
  if (report_at != std::string::npos) line.erase(report_at);
  return line;
}

// F7 A5, the unit's headline: the full demo tail. The final
// run_timing succeeds with two scene lines (func_tt
// estimate, func_tt_ext extracted); the estimate scene's
// measured line is byte-identical to the post-route
// run_timing's (adding the extracted scenario does not move
// the estimated analysis); the extracted worst slack
// differs from the estimated (identical numbers would mean
// the SPEF was not applied); the extracted run's drained
// engine log carries no SPEF not-found warning; and the
// final extract_summary carries exactly one compare line
// whose four values equal the two scene lines' worst and
// hold slacks exactly as printed.
TEST(CoreCommands, ExtractedStaComparesAgainstEstimated) {
  TimingTempDir dir;
  Shell shell;
  BuildRoutedClockedDemoSession(shell, dir);
  const CommandResult post_route = shell.Run("run_timing");
  ASSERT_TRUE(post_route.ok) << post_route.message;
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  const std::string spef_path = dir.Path("clk_top.spef");
  const CommandResult extract = shell.Run(
      "extract_parasitics",
      {spef_path, "-model", mock_dir + "/eos_mock.rules"});
  ASSERT_TRUE(extract.ok) << extract.message;
  ASSERT_TRUE(shell.Run("create_scenario",
                        {"func_tt_ext", "func", "tt", "extracted"})
                  .ok);
  ASSERT_TRUE(shell.Run("set_spef", {spef_path}).ok);
  const std::size_t log_before = shell.ctx.engine_log_lines.size();
  const CommandResult final_run = shell.Run("run_timing");
  ASSERT_TRUE(final_run.ok) << final_run.message;
  EXPECT_NE(final_run.payload.find("scenes=2"), std::string::npos);
  EXPECT_NE(final_run.payload.find("scene=func_tt mode=func "
                                   "corner=tt parasitics=estimate "),
            std::string::npos);
  EXPECT_NE(final_run.payload.find("scene=func_tt_ext mode=func "
                                   "corner=tt parasitics=extracted "),
            std::string::npos);
  EXPECT_EQ(SceneLineMeasuredPrefix(final_run.payload, "func_tt"),
            SceneLineMeasuredPrefix(post_route.payload, "func_tt"));
  const std::string estimated =
      SceneLineValue(final_run.payload, "func_tt", "worst_slack_ns");
  const std::string extracted = SceneLineValue(
      final_run.payload, "func_tt_ext", "worst_slack_ns");
  ASSERT_FALSE(estimated.empty());
  ASSERT_FALSE(extracted.empty());
  EXPECT_NE(extracted, estimated);
  for (std::size_t i = log_before;
       i < shell.ctx.engine_log_lines.size(); ++i) {
    EXPECT_EQ(shell.ctx.engine_log_lines[i].find("not found."),
              std::string::npos)
        << shell.ctx.engine_log_lines[i];
  }
  const CommandResult summary = shell.Run("extract_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_EQ(CountRouteLines(summary.payload, "compare "), 1);
  EXPECT_NE(summary.payload.find(
                "compare mode=func corner=tt "
                "estimate_scene=func_tt "
                "extracted_scene=func_tt_ext "
                "estimated_worst_slack_ns=" +
                estimated +
                " extracted_worst_slack_ns=" + extracted +
                " estimated_worst_hold_slack_ns=" +
                SceneLineValue(final_run.payload, "func_tt",
                               "worst_hold_slack_ns") +
                " extracted_worst_hold_slack_ns=" +
                SceneLineValue(final_run.payload, "func_tt_ext",
                               "worst_hold_slack_ns")),
            std::string::npos);
}

// F8 A1: the full chain runs in one session through the
// bare finish call on the routed, extracted clocked design
// (the D7 posture: the mock Liberty has no pg pins and the
// design has no power or ground nets, so no PDN is built);
// fillers are above zero (the exact count is the run's,
// asserted against the record, not a figure the design
// invents); grid and metal counts are zero; and the export
// that follows reports a nonzero size with the record
// holding its path, size, and counts field for field.
TEST(CoreCommands, FinishRunsClockedDemoEndToEnd) {
  TimingTempDir dir;
  Shell shell;
  BuildExtractedClockedDemoSession(shell, dir);
  const CommandResult finish = shell.Run("finish", {});
  ASSERT_TRUE(finish.ok) << finish.message;
  const long long fillers = RouteHeaderInt(finish.payload, "fillers");
  ASSERT_GT(fillers, 0);
  EXPECT_EQ(RouteHeaderInt(finish.payload, "grid_shapes"), 0);
  EXPECT_EQ(RouteHeaderInt(finish.payload, "metal_fills"), 0);
  EXPECT_NE(finish.payload.find("pdn=false"), std::string::npos);
  ASSERT_TRUE(shell.ctx.finish.finished);
  EXPECT_EQ(shell.ctx.finish.filler_count,
            static_cast<int>(fillers));
  EXPECT_EQ(shell.ctx.finish.grid_shape_count, 0);
  EXPECT_EQ(shell.ctx.finish.metal_fill_count, 0);
  EXPECT_FALSE(shell.ctx.finish.with_pdn);
  const std::string gds_path = dir.Path("clk_top.gds");
  const CommandResult written = shell.Run("write_gds", {gds_path});
  ASSERT_TRUE(written.ok) << written.message;
  const long long size = RouteHeaderInt(written.payload, "size");
  ASSERT_GT(size, 0);
  ASSERT_TRUE(shell.ctx.gds.written);
  EXPECT_EQ(shell.ctx.gds.path, gds_path);
  EXPECT_EQ(shell.ctx.gds.size_bytes, size);
  EXPECT_EQ(shell.ctx.gds.instance_count,
            static_cast<int>(
                RouteHeaderInt(written.payload, "instances")));
  EXPECT_EQ(shell.ctx.gds.structure_count,
            static_cast<int>(
                RouteHeaderInt(written.payload, "structures")));
  std::error_code ec;
  EXPECT_EQ(std::filesystem::file_size(gds_path, ec),
            static_cast<std::uintmax_t>(size));
}

// F8 A2 + A3: after the runs, finish_summary's payload is
// the finish payload's four values under the finish lead
// word, exactly, and gds_summary's header reports the
// write_gds payload's path, size, instances, and
// structures exactly, with the mock's 2000 DBU per micron
// derived from the file's own UNITS.
TEST(CoreCommands, FinishSummaryReportsRecordedRuns) {
  TimingTempDir dir;
  Shell shell;
  BuildExtractedClockedDemoSession(shell, dir);
  const CommandResult finish = shell.Run("finish", {});
  ASSERT_TRUE(finish.ok) << finish.message;
  const CommandResult finish_summary = shell.Run("finish_summary");
  ASSERT_TRUE(finish_summary.ok) << finish_summary.message;
  EXPECT_EQ(finish_summary.payload, "finish " + finish.payload);
  const std::string gds_path = dir.Path("clk_top.gds");
  const CommandResult written = shell.Run("write_gds", {gds_path});
  ASSERT_TRUE(written.ok) << written.message;
  const CommandResult summary = shell.Run("gds_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find("gds path=" + gds_path + " "),
            std::string::npos);
  EXPECT_EQ(RouteHeaderInt(summary.payload, "size"),
            RouteHeaderInt(written.payload, "size"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "instances"),
            RouteHeaderInt(written.payload, "instances"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "structures"),
            RouteHeaderInt(written.payload, "structures"));
  EXPECT_EQ(RouteHeaderInt(summary.payload, "dbu_per_micron"),
            2000);
  EXPECT_NE(summary.payload.find("library="), std::string::npos);
}

// F8 A3: a second finish reports counts identical to the
// first and the record holds the second run's values; a
// second write_gds to a different path replaces the GDS
// record wholesale, and gds_summary then reports the
// second export.
TEST(CoreCommands, FinishRerunReplacesRecords) {
  TimingTempDir dir;
  Shell shell;
  BuildFinishedClockedDemoSession(shell, dir);
  const CommandResult first_summary = shell.Run("finish_summary");
  ASSERT_TRUE(first_summary.ok) << first_summary.message;
  const CommandResult second = shell.Run("finish", {});
  ASSERT_TRUE(second.ok) << second.message;
  EXPECT_EQ(second.payload,
            first_summary.payload.substr(std::string("finish ").size()));
  const CommandResult second_summary = shell.Run("finish_summary");
  ASSERT_TRUE(second_summary.ok) << second_summary.message;
  EXPECT_EQ(second_summary.payload, first_summary.payload);
  const std::string first_path = dir.Path("first.gds");
  ASSERT_TRUE(shell.Run("write_gds", {first_path}).ok);
  EXPECT_EQ(shell.ctx.gds.path, first_path);
  const std::string second_path = dir.Path("second.gds");
  const CommandResult rewritten = shell.Run("write_gds", {second_path});
  ASSERT_TRUE(rewritten.ok) << rewritten.message;
  ASSERT_TRUE(shell.ctx.gds.written);
  EXPECT_EQ(shell.ctx.gds.path, second_path);
  EXPECT_EQ(shell.ctx.gds.size_bytes,
            RouteHeaderInt(rewritten.payload, "size"));
  const CommandResult summary = shell.Run("gds_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find("gds path=" + second_path + " "),
            std::string::npos);
}

// F8 A4: the finish and export runs leave the earlier
// stages' records untouched: CTS, route, and extract
// summaries and the clock view are byte-identical before
// and after. place_summary is judged on its measured
// shape (as-built refinement, design section 15): its
// counts and slacks come from the place record, but its
// instance rectangles come from the live database (the F4
// handler's stated contract), so after finish the listing
// legitimately gains the filler instances finish placed.
// The place leg therefore requires the header and every
// pre-finish line byte-identical and in order, with the
// only added lines being EM_FILL filler instances whose
// count equals the finish run's filler count.
TEST(CoreCommands, FinishLeavesEarlierRecordsAlone) {
  TimingTempDir dir;
  Shell shell;
  BuildExtractedClockedDemoSession(shell, dir);
  const std::string place_before = shell.Run("place_summary").payload;
  const std::string cts_before = shell.Run("cts_summary").payload;
  const std::string clock_before =
      shell.Run("clock_network_summary").payload;
  const std::string route_before = shell.Run("route_summary").payload;
  const std::string extract_before =
      shell.Run("extract_summary").payload;
  ASSERT_FALSE(place_before.empty());
  ASSERT_FALSE(cts_before.empty());
  ASSERT_FALSE(route_before.empty());
  ASSERT_FALSE(extract_before.empty());
  const CommandResult finish_run = shell.Run("finish", {});
  ASSERT_TRUE(finish_run.ok) << finish_run.message;
  const int fillers = RouteHeaderInt(finish_run.payload, "fillers");
  ASSERT_GT(fillers, 0);
  ASSERT_TRUE(shell.Run("write_gds", {dir.Path("clk_top.gds")}).ok);
  ASSERT_TRUE(shell.Run("finish_summary").ok);
  ASSERT_TRUE(shell.Run("gds_summary").ok);
  EXPECT_EQ(shell.Run("cts_summary").payload, cts_before);
  EXPECT_EQ(shell.Run("clock_network_summary").payload, clock_before);
  EXPECT_EQ(shell.Run("route_summary").payload, route_before);
  EXPECT_EQ(shell.Run("extract_summary").payload, extract_before);
  const std::string place_after = shell.Run("place_summary").payload;
  std::vector<std::string> kept;
  int added_fillers = 0;
  std::istringstream lines(place_after);
  std::string line;
  while (std::getline(lines, line)) {
    if (line.rfind("inst name=", 0) == 0 &&
        line.find(" master=EM_FILL ") != std::string::npos) {
      ++added_fillers;
    } else {
      kept.push_back(line);
    }
  }
  std::string rejoined;
  for (std::size_t i = 0; i < kept.size(); ++i) {
    if (i > 0) rejoined += "\n";
    rejoined += kept[i];
  }
  EXPECT_EQ(rejoined, place_before);
  EXPECT_EQ(added_fillers, fillers);
}

// The centers of one layer's boundary lines in a gds_summary
// payload (boundaries named by the layer token prefix), as
// (cx, cy) pairs in payload order.
static std::vector<std::pair<int, int>> GdsBoundaryCenters(
    const std::string& payload, const std::string& layer_prefix) {
  std::vector<std::pair<int, int>> centers;
  std::istringstream in(payload);
  std::string line;
  while (std::getline(in, line)) {
    if (line.rfind("boundary ", 0) != 0) continue;
    const std::size_t layer_at = line.find("layer=");
    const std::size_t points_at = line.find("points=");
    if (layer_at == std::string::npos ||
        points_at == std::string::npos) {
      continue;
    }
    const std::string layer =
        line.substr(layer_at + 6, line.find(' ', layer_at) -
                                      (layer_at + 6));
    if (layer.rfind(layer_prefix, 0) != 0) continue;
    int min_x = 0, max_x = 0, min_y = 0, max_y = 0;
    bool first = true;
    // Parse the comma list directly: x,y,x,y,...
    const std::string text =
        line.substr(points_at + std::string("points=").size());
    std::size_t begin = 0;
    int index = 0;
    while (begin <= text.size()) {
      const std::size_t comma = text.find(',', begin);
      const std::string part = text.substr(
          begin, comma == std::string::npos ? comma : comma - begin);
      if (part.empty()) break;
      const int value = std::stoi(part);
      if (index % 2 == 0) {
        if (first) {
          min_x = max_x = value;
        } else {
          min_x = std::min(min_x, value);
          max_x = std::max(max_x, value);
        }
      } else {
        if (first) {
          min_y = max_y = value;
          first = false;
        } else {
          min_y = std::min(min_y, value);
          max_y = std::max(max_y, value);
        }
      }
      ++index;
      if (comma == std::string::npos) break;
      begin = comma + 1;
    }
    centers.push_back({(min_x + max_x) / 2, (min_y + max_y) / 2});
  }
  return centers;
}

// F8 A5 + A6: the export read back through the reader
// agrees with the GDS record on every shared field (the
// structure count, the top structure's SREF count against
// instances, the per-layer boundary and path totals against
// gds_summary's layer lines), and every via point the
// routed geometry reports carries a cut-layer boundary
// centered on it in the flattened summary, with no
// cut-layer boundary centered at the origin (no via point
// sits there in this design). A6 is the via fix's verdict
// at demo scale; it fails on the unfixed writer.
TEST(CoreCommands, GdsRoundTripMatchesExportRecord) {
  TimingTempDir dir;
  Shell shell;
  BuildFinishedClockedDemoSession(shell, dir);
  const std::string gds_path = dir.Path("clk_top.gds");
  const CommandResult written = shell.Run("write_gds", {gds_path});
  ASSERT_TRUE(written.ok) << written.message;
  const CommandResult summary = shell.Run("gds_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  const foundation::Result<io::GdsLibrary> library =
      io::ReadGdsFile(gds_path);
  ASSERT_TRUE(library.ok()) << library.status().message();
  EXPECT_EQ(library.value().structures.size(),
            static_cast<std::size_t>(shell.ctx.gds.structure_count));
  EXPECT_EQ(CountRouteLines(summary.payload, "structure "),
            shell.ctx.gds.structure_count);
  EXPECT_EQ(CountRouteLines(summary.payload, "sref "),
            shell.ctx.gds.instance_count);
  // The top structure (the one no SREF names) and its SREF
  // count against the record's instances.
  std::map<std::string, bool> referenced;
  for (const io::GdsStructure& structure :
       library.value().structures) {
    for (const io::GdsSref& sref : structure.srefs) {
      referenced[sref.target] = true;
    }
  }
  int top_srefs = -1;
  long long file_boundaries = 0;
  long long file_paths = 0;
  std::map<std::pair<int, int>, std::pair<long long, long long>>
      file_layers;
  for (const io::GdsStructure& structure :
       library.value().structures) {
    if (!referenced[structure.name]) {
      top_srefs = static_cast<int>(structure.srefs.size());
    }
    file_boundaries +=
        static_cast<long long>(structure.boundaries.size());
    file_paths += static_cast<long long>(structure.paths.size());
    for (const io::GdsBoundary& boundary : structure.boundaries) {
      file_layers[{boundary.layer, boundary.datatype}].first++;
    }
    for (const io::GdsPath& path : structure.paths) {
      file_layers[{path.layer, path.datatype}].second++;
    }
  }
  EXPECT_EQ(top_srefs, shell.ctx.gds.instance_count);
  // The summary's layer lines recount the file's per-layer
  // totals exactly.
  long long summary_boundaries = 0;
  long long summary_paths = 0;
  {
    std::istringstream in(summary.payload);
    std::string line;
    while (std::getline(in, line)) {
      if (line.rfind("layer ", 0) != 0) continue;
      summary_boundaries += RouteHeaderInt(line, "boundaries");
      summary_paths += RouteHeaderInt(line, "paths");
    }
  }
  EXPECT_EQ(summary_boundaries, file_boundaries);
  EXPECT_EQ(summary_paths, file_paths);
  EXPECT_GT(file_boundaries, 0);
  EXPECT_GT(file_paths, 0);
  // A6: every via point carries a cut-layer boundary
  // centered on it; none sits at the origin.
  ASSERT_TRUE(shell.ctx.timing.odb.has_value());
  pd::RouteGeometry geometry;
  ASSERT_TRUE(pd::QueryRouteGeometry(
                  shell.ctx.timing.odb->RawDatabase(), &geometry)
                  .ok());
  ASSERT_FALSE(geometry.vias.empty());
  const std::vector<std::pair<int, int>> cut_centers =
      GdsBoundaryCenters(summary.payload, "via");
  ASSERT_FALSE(cut_centers.empty());
  const std::set<std::pair<int, int>> center_set(cut_centers.begin(),
                                                cut_centers.end());
  int vias_at_origin = 0;
  for (const pd::RouteVia& via : geometry.vias) {
    EXPECT_TRUE(center_set.count({via.x, via.y}) == 1)
        << "no cut-layer boundary centered at via point " << via.x
        << "," << via.y << " (net " << via.net << ")";
    if (via.x == 0 && via.y == 0) ++vias_at_origin;
  }
  int cut_at_origin = 0;
  for (const auto& center : cut_centers) {
    if (center.first == 0 && center.second == 0) ++cut_at_origin;
  }
  EXPECT_EQ(cut_at_origin, vias_at_origin);
}

// F11 A5 (D9): a restore clears the physical-stage and
// verdict records along with the timing and synth sessions
// it already cleared. Before this unit the records survived
// a restore untouched; the summaries hid it by failing fast
// without a database, but the GUI step contracts read the
// records directly, so the records themselves are judged
// here, on the context fields.
TEST(CoreCommands, RestoreClearsStageRecords) {
  TimingTempDir dir;
  // The checkpoint file: a small project saved by a helper
  // shell (the construction of the restore tests above).
  const std::string checkpoint_path = dir.Path("records.eosproj");
  {
    Shell helper;
    ASSERT_TRUE(helper.Run("create_design", {"top"}).ok);
    ASSERT_TRUE(helper.Run("create_port", {"clk", "in"}).ok);
    ASSERT_TRUE(helper.Run("bind_clock", {"c1", "clk"}).ok);
    ASSERT_TRUE(
        helper
            .Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
            .ok);
    ASSERT_TRUE(helper.Run("checkpoint", {checkpoint_path}).ok);
  }
  Shell shell;
  BuildFinishedClockedDemoSession(shell, dir);
  ASSERT_TRUE(shell.Run("write_gds", {dir.Path("clk_top.gds")}).ok);
  // F13: the LVS record is set too, and signoff_summary reads
  // it as the in-tree LVS source.
  const std::string pv_file = dir.Write("pv.md", kSignoffPv);
  const std::string lvs_file = dir.Write("lvs.md", kSignoffLvs);
  ASSERT_TRUE(shell.Run("lvs_run").ok);
  ASSERT_TRUE(shell.ctx.lvs.has_record);
  const CommandResult signoff_before =
      shell.Run("signoff_summary", {"-pv", pv_file, "-lvs", lvs_file});
  ASSERT_TRUE(signoff_before.ok) << signoff_before.message;
  EXPECT_NE(signoff_before.payload.find("lvs_source=intree"),
            std::string::npos);
  // Every stage record is set, and the summaries answer.
  ASSERT_TRUE(shell.ctx.place.placed);
  ASSERT_FALSE(shell.ctx.cts.nets.empty());
  ASSERT_TRUE(shell.ctx.route.routed);
  ASSERT_TRUE(shell.ctx.extract.extracted);
  ASSERT_TRUE(shell.ctx.finish.finished);
  ASSERT_TRUE(shell.ctx.gds.written);
  ASSERT_TRUE(shell.Run("place_summary").ok);
  ASSERT_TRUE(shell.Run("cts_summary").ok);
  ASSERT_TRUE(shell.Run("route_summary").ok);
  const CommandResult restored = shell.Run("restore", {checkpoint_path});
  ASSERT_TRUE(restored.ok) << restored.message;
  // The restore payload's shape is unchanged.
  EXPECT_NE(restored.payload.find("restored=1 design=top "),
            std::string::npos);
  EXPECT_NE(restored.payload.find(" bindings_restored="),
            std::string::npos);
  // Every physical and verdict record is at its default.
  EXPECT_FALSE(shell.ctx.place.placed);
  EXPECT_TRUE(shell.ctx.cts.nets.empty());
  EXPECT_FALSE(shell.ctx.route.routed);
  EXPECT_FALSE(shell.ctx.extract.extracted);
  EXPECT_FALSE(shell.ctx.finish.finished);
  EXPECT_FALSE(shell.ctx.gds.written);
  EXPECT_FALSE(shell.ctx.signoff.has_record);
  EXPECT_FALSE(shell.ctx.drc.has_record);
  EXPECT_FALSE(shell.ctx.lvs.has_record);
  // With the LVS record gone, signoff_summary falls back to
  // the external report as the LVS source.
  const CommandResult signoff_after =
      shell.Run("signoff_summary", {"-pv", pv_file, "-lvs", lvs_file});
  ASSERT_TRUE(signoff_after.ok) << signoff_after.message;
  EXPECT_NE(signoff_after.payload.find("lvs_source=report"),
            std::string::npos);
  // The summaries that check their record first fail fast
  // with their not-run texts; place_summary returns not-ok
  // (its first gate after a restore is the top-block check,
  // its record check second).
  const CommandResult cts_summary = shell.Run("cts_summary");
  ASSERT_FALSE(cts_summary.ok);
  EXPECT_NE(cts_summary.message.find("no clock tree: eos::cts first"),
            std::string::npos);
  const CommandResult route_summary = shell.Run("route_summary");
  ASSERT_FALSE(route_summary.ok);
  EXPECT_NE(route_summary.message.find("no routing: eos::route first"),
            std::string::npos);
  EXPECT_FALSE(shell.Run("place_summary").ok);
}

// F13 LVS engine: lvs_run fails fast with no technology.
TEST(CoreCommands, LvsRunFailsFastWithNoTechnology) {
  Shell shell;
  const CommandResult result = shell.Run("lvs_run", {});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no technology data loaded"),
            std::string::npos);
  EXPECT_FALSE(shell.ctx.lvs.has_record);
}

// F13 LVS engine: lvs_run rejects an unexpected argument.
TEST(CoreCommands, LvsRunRejectsUnexpectedArgument) {
  Shell shell;
  const CommandResult result = shell.Run("lvs_run", {"extra"});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidArgument);
  EXPECT_NE(result.message.find("lvs_run: unexpected argument: extra"),
            std::string::npos);
  EXPECT_FALSE(shell.ctx.lvs.has_record);
}

// F13 LVS engine: lvs_run fails fast with no routed design.
TEST(CoreCommands, LvsRunFailsFastWithNoRoutedDesign) {
  TimingTempDir dir;
  Shell shell;
  ImportDrcDatabase(shell, dir, DrcShape::kNone);
  const CommandResult result = shell.Run("lvs_run", {});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("no routed design"),
            std::string::npos);
  EXPECT_FALSE(shell.ctx.lvs.has_record);
}

// F13 A4 + A5 + A7 (in-suite): lvs_run on the finished
// clocked demo stores the record; signoff_summary consumes
// it and flags it stale after an edit; destroying one routed
// net's wire through the raw database handle makes the
// re-run report opens for that net's pins beyond the first;
// a failed run then leaves the stored record untouched.
// Judging (2026-12-01 ruling): the routed geometry is a
// property of this process's route outcome, so the
// absolute clean verdict is judged on the controlled CLI
// demo leg (the F13 A9 pattern, demo/clocked), and this
// case judges the machinery within-session: the payloads
// and the signoff lines must agree with this session's own
// stored record, and the corruption leg is judged against
// this session's own clean baseline.
TEST(CoreCommands, LvsRunsClockedDemoEndToEnd) {
  TimingTempDir dir;
  const std::string pv_file = dir.Write("pv.md", kSignoffPv);
  const std::string lvs_file = dir.Write("lvs.md", kSignoffLvs);
  Shell shell;
  BuildFinishedClockedDemoSession(shell, dir);
  ASSERT_TRUE(shell.Run("write_gds", {dir.Path("clk_top.gds")}).ok);
  const auto signoff = [&shell, &pv_file, &lvs_file]() {
    return shell.Run("signoff_summary",
                     {"-pv", pv_file, "-lvs", lvs_file});
  };
  // No record yet: the LVS verdict comes from the report.
  const CommandResult before = signoff();
  ASSERT_TRUE(before.ok) << before.message;
  EXPECT_NE(before.payload.find("lvs_source=report"),
            std::string::npos);
  EXPECT_FALSE(shell.ctx.lvs.has_record);

  // The run on the finished database (the demo posture of
  // design section 6, judged here in-suite).
  const CommandResult run = shell.Run("lvs_run");
  ASSERT_TRUE(run.ok) << run.message;
  EXPECT_NE(run.payload.find("lvs source=live-database"),
            std::string::npos);
  EXPECT_NE(run.payload.find("special_nets_skipped=0"),
            std::string::npos);
  ASSERT_TRUE(shell.ctx.lvs.has_record);
  // This session's own verdict, snapshotted by value: the
  // payload must report exactly the stored record's counts,
  // the per-kind counts must sum to the total, and
  // nets_compared cross-checks against the route record's
  // routed count (design section 6's judging rule).
  const pv::LvsRecord clean = shell.ctx.lvs.record;
  EXPECT_NE(run.payload.find(" mismatches=" +
                             std::to_string(clean.TotalMismatches()) +
                             " single_pin_nets="),
            std::string::npos);
  for (const char* kind : {"open", "short", "floating"}) {
    EXPECT_NE(run.payload.find("lvs_check kind=" + std::string(kind) +
                               " mismatches=" +
                               std::to_string(clean.CountKind(kind))),
              std::string::npos);
  }
  EXPECT_EQ(clean.TotalMismatches(),
            clean.CountKind("open") + clean.CountKind("short") +
                clean.CountKind("floating"));
  EXPECT_EQ(clean.nets_compared,
            static_cast<std::size_t>(shell.ctx.route.routed_count));
  EXPECT_GT(clean.pins_compared, 0u);

  // A5: signoff_summary consumes the record: the in-tree
  // counts replace the report's LVS block.
  const CommandResult intree = signoff();
  ASSERT_TRUE(intree.ok) << intree.message;
  EXPECT_NE(intree.payload.find("lvs_source=intree"),
            std::string::npos);
  EXPECT_NE(intree.payload.find(clean.TotalMismatches() == 0
                                    ? "lvs=pass"
                                    : "lvs=fail"),
            std::string::npos);
  EXPECT_NE(intree.payload.find(
                "lvs_mismatches=" +
                std::to_string(clean.TotalMismatches())),
            std::string::npos);
  EXPECT_NE(intree.payload.find("stale=0"), std::string::npos);
  EXPECT_EQ(intree.payload.find("\nlvs path="), std::string::npos);
  EXPECT_EQ(intree.payload.find("\nlvs issue="), std::string::npos);

  // A5: a design edit makes the stored LVS evidence stale,
  // by the record's fingerprint, independent of the reports.
  shell.ctx.synth.verilog_path = dir.Path("two.v");
  shell.ctx.synth.top_cell = "two";
  const CommandResult stale = signoff();
  ASSERT_TRUE(stale.ok) << stale.message;
  EXPECT_NE(stale.payload.find("stale=1"), std::string::npos);
  EXPECT_NE(stale.payload.find("lvs_source=intree"),
            std::string::npos);

  // A4 corruption: destroy one routed net's wire through the
  // RawDatabase handle the context owns (the probe at the
  // pinned headers: dbWire::destroy is public, route.cc:174
  // uses it). The victim is the name-first wired net with at
  // least two instance pins.
  odb::dbDatabase* raw = shell.ctx.timing.odb->RawDatabase();
  ASSERT_NE(raw, nullptr);
  odb::dbBlock* block = raw->getChip()->getBlock();
  ASSERT_NE(block, nullptr);
  std::vector<odb::dbNet*> wired;
  for (odb::dbNet* net : block->getNets()) {
    if (net->getWire() != nullptr && net->getITerms().size() >= 2) {
      wired.push_back(net);
    }
  }
  ASSERT_FALSE(wired.empty());
  std::sort(wired.begin(), wired.end(),
            [](odb::dbNet* a, odb::dbNet* b) {
              return std::string(a->getName()) <
                     std::string(b->getName());
            });
  odb::dbNet* victim = wired.front();
  const std::string victim_name = victim->getName();
  std::size_t victim_pins = victim->getITerms().size();
  for (odb::dbBTerm* bterm : block->getBTerms()) {
    if (bterm->getNet() == victim) {
      ++victim_pins;
    }
  }
  ASSERT_GE(victim_pins, 2u);
  // The clean baseline's mismatches involving the victim
  // (charged to it, or naming it as a short's other net):
  // the corruption replaces exactly those.
  std::size_t clean_victim = 0;
  for (const pv::LvsMismatch& mismatch : clean.mismatches) {
    if (mismatch.net == victim_name ||
        mismatch.other_net == victim_name) {
      ++clean_victim;
    }
  }
  odb::dbWire::destroy(victim->getWire());
  const CommandResult severed = shell.Run("lvs_run");
  ASSERT_TRUE(severed.ok) << severed.message;
  ASSERT_TRUE(shell.ctx.lvs.has_record);
  // Judged against this session's own clean baseline: with
  // its wire destroyed, the victim reports exactly
  // victim_pins - 1 opens and no other kind, and the total
  // moves by exactly the victim's replaced contribution.
  std::size_t severed_victim_opens = 0;
  for (const pv::LvsMismatch& mismatch :
       shell.ctx.lvs.record.mismatches) {
    if (mismatch.net == victim_name) {
      EXPECT_EQ(mismatch.kind, "open");
      ++severed_victim_opens;
    }
  }
  EXPECT_EQ(severed_victim_opens, victim_pins - 1);
  EXPECT_EQ(shell.ctx.lvs.record.TotalMismatches(),
            clean.TotalMismatches() - clean_victim +
                (victim_pins - 1));
  const std::size_t severed_total =
      shell.ctx.lvs.record.TotalMismatches();

  // A4: a failed run leaves the stored record untouched.
  // Destroy every remaining wire, so the engine fails fast
  // with no routed design, and the record still stands.
  for (odb::dbNet* net : block->getNets()) {
    if (net->getWire() != nullptr) {
      odb::dbWire::destroy(net->getWire());
    }
  }
  const CommandResult failed = shell.Run("lvs_run");
  ASSERT_FALSE(failed.ok);
  EXPECT_EQ(failed.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(failed.message.find("no routed design"),
            std::string::npos);
  ASSERT_TRUE(shell.ctx.lvs.has_record);
  EXPECT_EQ(shell.ctx.lvs.record.TotalMismatches(), severed_total);
}

// F6 A7: on demo/synth, after the optloop flow through
// place, bare route succeeds: route needs a placed design
// and a Liberty, not a clock. The mirror image of F5's A8.
TEST(CoreCommands, RouteOnClocklessOptloopSucceeds) {
  TimingTempDir dir;
  Shell shell;
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  const std::string demo_dir = EOS_DEMO_SYNTH_DIR;
  ASSERT_TRUE(shell.Run("create_scenario",
                        {"func_tt", "func", "tt", "estimate"})
                  .ok);
  ASSERT_TRUE(shell.Run("read_liberty", {"tt", mock_dir + "/eos_mock.lib"})
                  .ok);
  ASSERT_TRUE(shell.Run("read_verilog", {demo_dir + "/optloop.v", "optloop"})
                  .ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok);
  ASSERT_TRUE(shell.Run("synth_map", {"-target", "area"}).ok);
  ASSERT_TRUE(shell.Run("read_sdc", {demo_dir + "/top.sdc"}).ok);
  const std::string def_path = dir.Path("optloop.def");
  ASSERT_TRUE(shell.Run("write_def",
                        {def_path, "-lef", mock_dir + "/eos_mock.lef",
                         "-tlef", mock_dir + "/eos_mock.tlef"})
                  .ok);
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.tlef"}).ok);
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.lef"}).ok);
  ASSERT_TRUE(shell.Run("read_def", {def_path}).ok);
  ASSERT_TRUE(shell.Run("floorplan").ok);
  ASSERT_TRUE(shell.Run("place").ok);
  const CommandResult result = shell.Run("route", {});
  ASSERT_TRUE(result.ok) << result.message;
  const long long routed = RouteHeaderInt(result.payload, "routed");
  const long long total = RouteHeaderInt(result.payload, "total");
  ASSERT_GE(routed, 0);
  ASSERT_GE(total, 0);
  EXPECT_EQ(routed, total);
  EXPECT_GT(RouteHeaderInt(result.payload, "guides"), 0);
  EXPECT_NE(result.payload.find("liberty_corner=tt"), std::string::npos);
  const CommandResult summary = shell.Run("route_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_EQ(RouteHeaderInt(summary.payload, "routed"), routed);
  EXPECT_EQ(RouteHeaderInt(summary.payload, "total"), total);
}

// F6 A8: route before place fails with the driver's "not
// placed" message; before floorplan, with "not floorplanned".
// After any failed route, route_summary still fails fast
// with no record.
TEST(CoreCommands, RouteFailsFastBeforePlace) {
  TimingTempDir dir;
  db::OdbDatabase database;
  ASSERT_TRUE(database.ReadLef(dir.Write("cells.lef", kRouteLef)).ok());
  // The floorplan fixture's components are PLACED, so the
  // "floorplanned but unplaced" leg needs the same DEF with the
  // components UNPLACED; the pins stay PLACED (pin placement is
  // not instance placement, and the driver's check reads
  // instances only).
  std::string unplaced_def(kFloorplanDef);
  for (const std::string& marker :
       {"- u1 BUFX2 + PLACED", "- u2 BUFX2 + PLACED"}) {
    const std::size_t at = unplaced_def.find(marker);
    ASSERT_NE(at, std::string::npos);
    unplaced_def.replace(at + marker.size() - 6, 6, "UNPLACED");
  }
  ASSERT_TRUE(
      database.ReadDef(dir.Write("top.def", unplaced_def)).ok());
  const std::string db_path = dir.Path("top.odb");
  ASSERT_TRUE(database.WriteDb(db_path).ok());
  Shell shell;
  ASSERT_TRUE(shell.Run("import_odb", {db_path}).ok);
  ASSERT_TRUE(
      shell.Run("read_liberty",
                {"tt", dir.Write("cells.lib", kTimingLiberty)}).ok);
  // Unfloorplanned: no rows yet.
  const CommandResult unplanned = shell.Run("route", {});
  ASSERT_FALSE(unplanned.ok);
  EXPECT_EQ(unplanned.diag, Diag::kInvalidState);
  EXPECT_NE(unplanned.message.find("not floorplanned"),
            std::string::npos);
  // Floorplanned but unplaced: rows exist, no placed instance.
  ASSERT_TRUE(shell.Run("floorplan", {}).ok);
  const CommandResult unplaced = shell.Run("route", {});
  ASSERT_FALSE(unplaced.ok);
  EXPECT_EQ(unplaced.diag, Diag::kInvalidState);
  EXPECT_NE(unplaced.message.find("not placed"), std::string::npos);
  EXPECT_FALSE(shell.ctx.route.routed);
  const CommandResult summary = shell.Run("route_summary");
  ASSERT_FALSE(summary.ok);
  EXPECT_EQ(summary.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(summary.message.find("no routing: eos::route first"),
            std::string::npos);
}

// F6 A9: route does not disturb the place record, the CTS
// record, or the timing session's answers. place_summary's
// header line (the recorded counts) is byte-identical after
// route; cts_summary is byte-identical; timing_summary
// (clocks-only on this session: no run_timing has succeeded)
// is byte-identical.
TEST(CoreCommands, RouteLeavesPlaceAndCtsRecordsAlone) {
  TimingTempDir dir;
  Shell shell;
  BuildPlacedClockedDemoSession(shell, dir);
  ASSERT_TRUE(shell.Run("cts", {"-clock", "clk"}).ok);
  ASSERT_TRUE(shell.Run("cts", {"-clock", "div_q"}).ok);
  const CommandResult place_before = shell.Run("place_summary");
  ASSERT_TRUE(place_before.ok) << place_before.message;
  const CommandResult cts_before = shell.Run("cts_summary");
  ASSERT_TRUE(cts_before.ok) << cts_before.message;
  const CommandResult timing_before = shell.Run("timing_summary");
  ASSERT_TRUE(timing_before.ok) << timing_before.message;
  const int placed_count = shell.ctx.place.placed_count;
  const long long hpwl = shell.ctx.place.hpwl_dbu;
  ASSERT_EQ(shell.ctx.cts.nets.size(), 2u);
  ASSERT_TRUE(shell.Run("route", {}).ok);
  EXPECT_EQ(shell.ctx.place.placed_count, placed_count);
  EXPECT_EQ(shell.ctx.place.hpwl_dbu, hpwl);
  EXPECT_EQ(shell.ctx.cts.nets.size(), 2u);
  ASSERT_TRUE(shell.ctx.route.routed);
  const CommandResult place_after = shell.Run("place_summary");
  ASSERT_TRUE(place_after.ok) << place_after.message;
  EXPECT_EQ(place_after.payload.substr(
                0, place_after.payload.find('\n')),
            place_before.payload.substr(
                0, place_before.payload.find('\n')));
  const CommandResult cts_after = shell.Run("cts_summary");
  ASSERT_TRUE(cts_after.ok) << cts_after.message;
  EXPECT_EQ(cts_after.payload, cts_before.payload);
  const CommandResult timing_after = shell.Run("timing_summary");
  ASSERT_TRUE(timing_after.ok) << timing_after.message;
  EXPECT_EQ(timing_after.payload, timing_before.payload);
}

// The SDC pin-resolution unit's A1 + A2 + A5, the
// end-to-end acceptance: on the clocked demo, the place
// payload carries the finite scene slack (A1); run_timing
// on the ODB path in the same session succeeds with
// source=odb and agrees with run_timing on the netlist path
// over the same session's mapped design within 0.001 ns
// (A2); and report_clock's rows are byte-identical across
// the two paths, the constraint set untouched by the
// translation: the generated row's target_spec is still the
// SDC's own words, {u_div/q} (A5). Values are judged as
// agreements, never constants (design section 8): the
// mapped netlist's instance numbering is the synthesis
// backend's business, and the two paths' agreement is
// pool-state-independent because each path is judged
// against its own session's products.
TEST(CoreCommands, ClockedDemoOdbTimingResolves) {
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  TimingTempDir dir;
  Shell shell;
  BuildClockedDemoSession(shell);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok);
  const CommandResult mapped =
      shell.Run("synth_map", {"-target", "area"});
  ASSERT_TRUE(mapped.ok) << mapped.message;
  const std::string def_path = dir.Path("clk_top.def");
  const CommandResult def =
      shell.Run("write_def", {def_path, "-lef", mock_dir + "/eos_mock.lef",
                              "-tlef", mock_dir + "/eos_mock.tlef"});
  ASSERT_TRUE(def.ok) << def.message;
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.tlef"}).ok);
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.lef"}).ok);
  ASSERT_TRUE(shell.Run("read_def", {def_path}).ok);
  ASSERT_TRUE(shell.Run("floorplan").ok);
  const CommandResult place = shell.Run("place");
  ASSERT_TRUE(place.ok) << place.message;
  EXPECT_NE(place.payload.find("scene=func_tt worst_slack_ns="),
            std::string::npos);
  EXPECT_EQ(place.payload.find("sta_slack_ns=unavailable"),
            std::string::npos);
  const double place_slack = PayloadSlack(place.payload);
  EXPECT_TRUE(std::isfinite(place_slack));

  const CommandResult odb_run = shell.Run("run_timing");
  ASSERT_TRUE(odb_run.ok) << odb_run.message;
  EXPECT_NE(odb_run.payload.find("source=odb"), std::string::npos);
  const double odb_slack = PayloadSlack(odb_run.payload);
  EXPECT_TRUE(std::isfinite(odb_slack));
  EXPECT_NEAR(odb_slack, place_slack, 0.001);

  // The netlist half: a second session over the same demo;
  // synth_map leaves the mapped netlist as the timing
  // session's design, and no read_def ever imports the ODB
  // path, so run_timing takes the netlist form.
  Shell netlist_shell;
  BuildClockedDemoSession(netlist_shell);
  ASSERT_TRUE(netlist_shell.Run("elaborate").ok);
  ASSERT_TRUE(netlist_shell.Run("synth_generic").ok);
  const CommandResult netlist_mapped =
      netlist_shell.Run("synth_map", {"-target", "area"});
  ASSERT_TRUE(netlist_mapped.ok) << netlist_mapped.message;
  const CommandResult netlist_run = netlist_shell.Run("run_timing");
  ASSERT_TRUE(netlist_run.ok) << netlist_run.message;
  EXPECT_NE(netlist_run.payload.find("source=verilog"),
            std::string::npos);
  EXPECT_NEAR(PayloadSlack(netlist_run.payload), odb_slack, 0.001);

  const CommandResult odb_clocks = shell.Run("report_clock");
  ASSERT_TRUE(odb_clocks.ok) << odb_clocks.message;
  const CommandResult netlist_clocks =
      netlist_shell.Run("report_clock");
  ASSERT_TRUE(netlist_clocks.ok) << netlist_clocks.message;
  EXPECT_EQ(odb_clocks.payload, netlist_clocks.payload);
  EXPECT_NE(odb_clocks.payload.find("{u_div/q}"), std::string::npos);
}

// The SDC pin-resolution unit's A8 + the map contract
// (design section 7): a successful write_def on the clocked
// demo records the session pin map beside sdc_path, with
// the literal entry the whole unit exists for, u_div/q
// mapped to the divider's flat pin; every value names an
// instance read_def resolves; the delay target's sequence
// records its own map and times end to end with finite
// slack, like the area one; and a later write_def replaces
// the map rather than merging into it, judged by a
// hierarchy-free design whose map is empty.
TEST(CoreCommands, WriteDefRecordsSdcPinMap) {
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  TimingTempDir dir;
  Shell shell;
  BuildClockedDemoSession(shell);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok);
  ASSERT_TRUE(shell.Run("synth_map", {"-target", "area"}).ok);
  const std::string def_path = dir.Path("clk_top.def");
  const CommandResult def =
      shell.Run("write_def", {def_path, "-lef", mock_dir + "/eos_mock.lef",
                              "-tlef", mock_dir + "/eos_mock.tlef"});
  ASSERT_TRUE(def.ok) << def.message;
  const auto divider = shell.ctx.timing.sdc_pin_map.find("u_div/q");
  ASSERT_NE(divider, shell.ctx.timing.sdc_pin_map.end());
  EXPECT_EQ(divider->second, "u_div/_17_/Q");
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.tlef"}).ok);
  ASSERT_TRUE(shell.Run("read_lef", {mock_dir + "/eos_mock.lef"}).ok);
  ASSERT_TRUE(shell.Run("read_def", {def_path}).ok);
  for (const auto& entry : shell.ctx.timing.sdc_pin_map) {
    const std::size_t slash = entry.second.rfind('/');
    ASSERT_NE(slash, std::string::npos) << entry.second;
    db::OdbInstanceInfo info;
    EXPECT_TRUE(shell.ctx.timing.odb->FindInstance(
        entry.second.substr(0, slash), &info))
        << entry.second;
  }

  // Replaced, not merged (design section 4.3): a later
  // write_def on a hierarchy-free design (demo/synth's
  // optloop: one flat module, no submodule output ports)
  // records that run's map, which is empty. A merge would
  // leave the clocked entries, u_div/q among them, behind.
  const std::string synth_dir = EOS_DEMO_SYNTH_DIR;
  ASSERT_TRUE(shell.Run("read_verilog", {synth_dir + "/optloop.v", "optloop"})
                  .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {synth_dir + "/top.sdc"}).ok);
  ASSERT_TRUE(shell.Run("elaborate").ok);
  ASSERT_TRUE(shell.Run("synth_generic").ok);
  ASSERT_TRUE(shell.Run("synth_map", {"-target", "area"}).ok);
  const std::string opt_def = dir.Path("optloop.def");
  const CommandResult opt_written = shell.Run(
      "write_def", {opt_def, "-lef", mock_dir + "/eos_mock.lef",
                    "-tlef", mock_dir + "/eos_mock.tlef"});
  ASSERT_TRUE(opt_written.ok) << opt_written.message;
  EXPECT_TRUE(shell.ctx.timing.sdc_pin_map.empty());

  // The delay sequence end to end (A8), in a fresh session
  // as the bridge test's delay leg runs it: its write_def
  // records the map, and place and run_timing analyze with
  // finite slack, like the area sequence.
  Shell delay_shell;
  BuildClockedDemoSession(delay_shell);
  ASSERT_TRUE(delay_shell.Run("elaborate").ok);
  ASSERT_TRUE(delay_shell.Run("synth_generic").ok);
  ASSERT_TRUE(delay_shell.Run("synth_map", {"-target", "delay"}).ok);
  const std::string delay_def = dir.Path("clk_top_delay.def");
  const CommandResult delay_written = delay_shell.Run(
      "write_def", {delay_def, "-lef", mock_dir + "/eos_mock.lef",
                    "-tlef", mock_dir + "/eos_mock.tlef"});
  ASSERT_TRUE(delay_written.ok) << delay_written.message;
  EXPECT_NE(delay_shell.ctx.timing.sdc_pin_map.find("u_div/q"),
            delay_shell.ctx.timing.sdc_pin_map.end());
  ASSERT_TRUE(
      delay_shell.Run("read_lef", {mock_dir + "/eos_mock.tlef"}).ok);
  ASSERT_TRUE(delay_shell.Run("read_lef", {mock_dir + "/eos_mock.lef"}).ok);
  ASSERT_TRUE(delay_shell.Run("read_def", {delay_def}).ok);
  ASSERT_TRUE(delay_shell.Run("floorplan").ok);
  const CommandResult place = delay_shell.Run("place");
  ASSERT_TRUE(place.ok) << place.message;
  EXPECT_NE(place.payload.find("scene=func_tt worst_slack_ns="),
            std::string::npos);
  EXPECT_EQ(place.payload.find("sta_slack_ns=unavailable"),
            std::string::npos);
  const CommandResult run = delay_shell.Run("run_timing");
  ASSERT_TRUE(run.ok) << run.message;
  EXPECT_NE(run.payload.find("source=odb"), std::string::npos);
  EXPECT_TRUE(std::isfinite(PayloadSlack(run.payload)));
}

// Yosys ordering unit: the determinism probes of the
// proposal's section 7, kept as permanent regression tests
// (ruling D6 addendum). The vendored Yosys kernel's IdString
// pool is process-global state; before the ordering fix, the
// cell visit order of opt_expr and techmap followed pool
// indices, so a design's generic and mapped Verilog depended
// on what the process had interned before. These tests
// synthesize the clocked demo under varied in-process
// history and require byte-identical output every time
// (modulo the ABC banner timestamps, see
// NormalizeAbcBanner below). They read the netlists back
// from the paths the synth session records
// (ctx.synth.generic_verilog / ctx.synth.mapped_verilog).

// Reads a whole file; an unreadable file yields an empty
// string, which the byte-identity expectations then fail on
// loudly rather than silently.
static std::string ReadWholeFile(const std::string& path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream text;
  text << in.rdbuf();
  return text.str();
}

// The ABC banner ruling (2026-11-28, proposal section 13
// addendum): the combinational bridge's outputs open with
// ABC's banner line, which carries a wall-clock timestamp
// (// Benchmark "<name>" written by ABC on <ctime>). Two
// runs a second apart differ in those bytes with no history
// involved at all, and no comparator or counter mechanism
// can reach them; shipped output keeps the banner. The
// probes therefore normalize the banner's timestamp away
// before comparing and stay byte-exact on every other line.
// The normalization is guarded so it cannot swallow design
// content: a line is rewritten only when it matches the
// banner shape exactly (the banner prefix, the
// " written by ABC on " marker, and a 24-character ctime
// timestamp running to end of line), and the comparison
// asserts both sides normalized away the same number of
// banner lines, so a banner line that moved, vanished, or
// was replaced by design content still fails loudly.
struct BannerNormalized {
  std::string text;
  int banner_lines = 0;
};

static BannerNormalized NormalizeAbcBanner(const std::string& bytes) {
  static const std::string kBannerPrefix = "// Benchmark \"";
  static const std::string kBannerMarker = "\" written by ABC on ";
  BannerNormalized out;
  std::istringstream in(bytes);
  std::string line;
  bool first = true;
  while (std::getline(in, line)) {
    if (!first) out.text += '\n';
    first = false;
    const std::size_t marker = line.find(kBannerMarker);
    if (line.compare(0, kBannerPrefix.size(), kBannerPrefix) == 0 &&
        marker != std::string::npos &&
        line.size() - (marker + kBannerMarker.size()) == 24) {
      line = line.substr(0, marker + kBannerMarker.size()) +
             "<timestamp>";
      ++out.banner_lines;
    }
    out.text += line;
  }
  if (!bytes.empty() && bytes.back() == '\n') out.text += '\n';
  return out;
}

// Byte-identity for one synth output under the banner
// ruling: byte-exact except the ABC banner timestamps, with
// the banner-line counts asserted equal. Returns the number
// of banner lines normalized away, so a call site can assert
// the normalization was actually exercised on outputs that
// carry banners.
static int ExpectSynthOutputIdentical(const std::string& lhs,
                                      const std::string& rhs) {
  const BannerNormalized left = NormalizeAbcBanner(lhs);
  const BannerNormalized right = NormalizeAbcBanner(rhs);
  EXPECT_EQ(left.banner_lines, right.banner_lines);
  EXPECT_EQ(left.text, right.text);
  return left.banner_lines;
}

// The clocked demo through synth_map in a fresh session;
// returns {generic bytes, mapped bytes}.
static std::pair<std::string, std::string> SynthClockedDemo() {
  Shell shell;
  BuildClockedDemoSession(shell);
  EXPECT_TRUE(shell.Run("elaborate").ok);
  const CommandResult generic = shell.Run("synth_generic");
  EXPECT_TRUE(generic.ok) << generic.message;
  const std::string generic_path = shell.ctx.synth.generic_verilog;
  EXPECT_FALSE(generic_path.empty());
  const CommandResult mapped = shell.Run("synth_map", {"-target", "area"});
  EXPECT_TRUE(mapped.ok) << mapped.message;
  const std::string mapped_path = shell.ctx.synth.mapped_verilog;
  EXPECT_FALSE(mapped_path.empty());
  return {ReadWholeFile(generic_path), ReadWholeFile(mapped_path)};
}

// A1 + A6 (proposal section 7): the clocked demo's generic
// and mapped Verilog are byte-identical across three history
// shapes in one process: a bare run, a run after the minimal
// polluting prefix (one read_verilog plus elaborate of an
// unrelated design, the F6 bisection's minimal trigger), and
// a run after a full synthesis of a different design (the
// optloop; the two-designs-in-one-process case, which is
// the GUI session's shape). The other design's own output
// is held to the same standard across the clocked history.
TEST(SynthDeterminism, ClockedSynthByteIdenticalAcrossHistory) {
  const auto baseline = SynthClockedDemo();
  ASSERT_FALSE(baseline.first.empty());
  ASSERT_FALSE(baseline.second.empty());

  // Minimal polluting prefix: the optdemo fixture's
  // read_verilog + elaborate (the shape of
  // CoreCommands.ReadVerilogParsesAndElaborateReportsStats,
  // which alone flipped the clocked generic by 138 lines
  // before the fix).
  {
    TimingTempDir dir;
    Shell shell;
    ASSERT_TRUE(shell.Run("read_verilog",
                          {dir.Write("optdemo.v", kSynthOptDemo),
                           "optdemo"})
                    .ok);
    ASSERT_TRUE(shell.Run("elaborate").ok);
  }
  const auto after_elaborate = SynthClockedDemo();
  ExpectSynthOutputIdentical(after_elaborate.first, baseline.first);
  ExpectSynthOutputIdentical(after_elaborate.second, baseline.second);

  // A full synthesis of a different design in between (A6),
  // then the clocked demo again; and the other design
  // re-synthesized after the clocked history must not move
  // either.
  const std::string demo_dir = EOS_DEMO_SYNTH_DIR;
  const std::string mock_dir = EOS_MOCK_PDK_DIR;
  const auto synth_optloop = [&demo_dir, &mock_dir]() {
    Shell shell;
    EXPECT_TRUE(shell.Run("read_liberty",
                          {"tt", mock_dir + "/eos_mock.lib"})
                    .ok);
    EXPECT_TRUE(
        shell.Run("read_verilog", {demo_dir + "/optloop.v", "optloop"})
            .ok);
    EXPECT_TRUE(shell.Run("elaborate").ok);
    const CommandResult generic = shell.Run("synth_generic");
    EXPECT_TRUE(generic.ok) << generic.message;
    const std::string generic_path = shell.ctx.synth.generic_verilog;
    const CommandResult mapped =
        shell.Run("synth_map", {"-target", "area"});
    EXPECT_TRUE(mapped.ok) << mapped.message;
    return std::pair<std::string, std::string>{
        ReadWholeFile(generic_path),
        ReadWholeFile(shell.ctx.synth.mapped_verilog)};
  };
  const auto optloop_first = synth_optloop();
  ASSERT_FALSE(optloop_first.first.empty());
  ASSERT_FALSE(optloop_first.second.empty());
  const auto after_other_design = SynthClockedDemo();
  ExpectSynthOutputIdentical(after_other_design.first, baseline.first);
  ExpectSynthOutputIdentical(after_other_design.second, baseline.second);
  // The bridge outputs carry one ABC banner each; assert the
  // banner normalization was exercised on them, so a future
  // output shape that drops the banner is a visible change
  // here rather than a silent loss of the guard.
  const auto optloop_second = synth_optloop();
  EXPECT_GT(ExpectSynthOutputIdentical(optloop_second.first,
                                       optloop_first.first),
            0);
  EXPECT_GT(ExpectSynthOutputIdentical(optloop_second.second,
                                       optloop_first.second),
            0);
}

// A2 (proposal section 7): the same clocked synthesis run
// twice back to back in one process (the --gtest_repeat=2
// shape, folded into one test so the comparison is direct):
// run 2's only difference from run 1 is the process-global
// state run 1 left behind, and its output must not move.
TEST(SynthDeterminism, ClockedSynthByteIdenticalOnRepeat) {
  const auto first = SynthClockedDemo();
  const auto second = SynthClockedDemo();
  ASSERT_FALSE(first.first.empty());
  ExpectSynthOutputIdentical(second.first, first.first);
  ExpectSynthOutputIdentical(second.second, first.second);
}
#endif  // EOS_CLOCKED_DEMO_DIR && EOS_MOCK_PDK_DIR

// LEF/DEF fixture texts for the mapped-stage source
// resolution tests: one flop cell with a USE CLOCK pin and
// one clock buffer cell.
const char kClockFixtureLef[] = R"LEF(VERSION 5.8 ;
BUSBITCHARS "[]" ;
DIVIDERCHAR "/" ;
UNITS
  DATABASE MICRONS 1000 ;
END UNITS
MANUFACTURINGGRID 0.005 ;
SITE core
  CLASS CORE ;
  SIZE 0.46 BY 2.72 ;
END core
LAYER metal1
  TYPE ROUTING ;
  DIRECTION HORIZONTAL ;
  PITCH 0.19 ;
  WIDTH 0.065 ;
END metal1
MACRO DFFX1
  CLASS CORE ;
  ORIGIN 0 0 ;
  SIZE 0.92 BY 2.72 ;
  SITE core ;
  PIN D
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END D
  PIN CK
    DIRECTION INPUT ;
    USE CLOCK ;
    PORT
      LAYER metal1 ;
        RECT 0.2 -0.05 0.3 0.05 ;
    END
  END CK
  PIN Q
    DIRECTION OUTPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT 0.8 -0.05 0.9 0.05 ;
    END
  END Q
END DFFX1
MACRO CLKBUF
  CLASS CORE ;
  ORIGIN 0 0 ;
  SIZE 0.46 BY 2.72 ;
  SITE core ;
  PIN A
    DIRECTION INPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT -0.05 -0.05 0.05 0.05 ;
    END
  END A
  PIN Y
    DIRECTION OUTPUT ;
    USE SIGNAL ;
    PORT
      LAYER metal1 ;
        RECT 0.35 -0.05 0.45 0.05 ;
    END
  END Y
END CLKBUF
END LIBRARY
)LEF";

// Loads the fixture LEF and one DEF text into the session's
// ODB database through the read commands.
static void LoadClockFixture(Shell& shell, TimingTempDir& dir,
                             const std::string& def_text) {
  const std::string lef = dir.Write("cells.lef", kClockFixtureLef);
  const std::string def = dir.Write("top.def", def_text);
  ASSERT_TRUE(shell.Run("read_lef", {lef}).ok);
  ASSERT_TRUE(shell.Run("read_def", {def}).ok);
}

// A11: a clock buffer between the source and two flop sinks
// walks as a buffer node at depth 1 with the sinks at depth
// 2, ahead of any CTS.
TEST(ClockNetworkSummary, BufferFixture) {
  TimingTempDir dir;
  Shell shell;
  LoadClockFixture(shell, dir, R"DEF(VERSION 5.8 ;
DIVIDERCHAR "/" ;
BUSBITCHARS "[]" ;
DESIGN top ;
UNITS DISTANCE MICRONS 1000 ;
DIEAREA ( 0 0 ) ( 10000 10000 ) ;
COMPONENTS 4 ;
- u_buf CLKBUF + PLACED ( 1000 1000 ) N ;
- u_src CLKBUF + PLACED ( 1500 1000 ) N ;
- u_f1 DFFX1 + PLACED ( 2000 1000 ) N ;
- u_f2 DFFX1 + PLACED ( 3000 1000 ) N ;
END COMPONENTS
PINS 4 ;
- clk + NET n_in + DIRECTION INPUT + USE SIGNAL + PLACED ( 0 5000 ) N ;
- din + NET n_din + DIRECTION INPUT + USE SIGNAL + PLACED ( 0 6000 ) N ;
- dout1 + NET n_q1 + DIRECTION OUTPUT + USE SIGNAL + PLACED ( 10000 5000 ) N ;
- dout2 + NET n_q2 + DIRECTION OUTPUT + USE SIGNAL + PLACED ( 10000 6000 ) N ;
END PINS
NETS 6 ;
- n_in ( PIN clk ) ( u_buf A ) ;
- n_clk ( u_buf Y ) ( u_f1 CK ) ( u_f2 CK ) ;
- n_din ( PIN din ) ( u_src A ) ;
- n_d ( u_src Y ) ( u_f1 D ) ( u_f2 D ) ;
- n_q1 ( u_f1 Q ) ( PIN dout1 ) ;
- n_q2 ( u_f2 Q ) ( PIN dout2 ) ;
END NETS
END DESIGN
)DEF");
  const std::string sdc = dir.Write(
      "buf.sdc", "create_clock -name clk -period 5 [get_ports clk]\n");
  ASSERT_TRUE(shell.Run("read_sdc", {sdc}).ok);
  const CommandResult summary = shell.Run("clock_network_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find("stage=mapped clocks=1"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("sinks=2"), std::string::npos);
  EXPECT_NE(summary.payload.find(
                "node clock=clk depth=1 kind=buffer name={u_buf} "
                "pin=A count=- generates=-"),
            std::string::npos);
  EXPECT_NE(summary.payload.find(
                "node clock=clk depth=2 kind=sink name={u_f1} "
                "pin=CK count=- generates=-"),
            std::string::npos);
  EXPECT_NE(summary.payload.find(
                "node clock=clk depth=2 kind=sink name={u_f2} "
                "pin=CK count=- generates=-"),
            std::string::npos);
  EXPECT_NE(summary.payload.find("tree=pins"), std::string::npos);
}

// The structural fallback: the SDC names the divider u_div,
// the DEF calls it divider0. Exact and suffix resolution
// fail; exactly one master sink drives a clock load, so it is
// the divider, and the generated clock walks from its Q.
TEST(ClockNetworkSummary, RenamedSource) {
  TimingTempDir dir;
  Shell shell;
  LoadClockFixture(shell, dir, R"DEF(VERSION 5.8 ;
DIVIDERCHAR "/" ;
BUSBITCHARS "[]" ;
DESIGN top ;
UNITS DISTANCE MICRONS 1000 ;
DIEAREA ( 0 0 ) ( 10000 10000 ) ;
COMPONENTS 3 ;
- divider0 DFFX1 + PLACED ( 1000 1000 ) N ;
- u_m0 DFFX1 + PLACED ( 2000 1000 ) N ;
- u_s0 DFFX1 + PLACED ( 3000 1000 ) N ;
END COMPONENTS
PINS 4 ;
- clk + NET n_clk + DIRECTION INPUT + USE SIGNAL + PLACED ( 0 5000 ) N ;
- din + NET n_d + DIRECTION INPUT + USE SIGNAL + PLACED ( 0 6000 ) N ;
- dout + NET n_q + DIRECTION OUTPUT + USE SIGNAL + PLACED ( 10000 5000 ) N ;
- dout2 + NET n_q2 + DIRECTION OUTPUT + USE SIGNAL + PLACED ( 10000 6000 ) N ;
END PINS
NETS 5 ;
- n_clk ( PIN clk ) ( divider0 CK ) ( u_m0 CK ) ;
- n_div ( divider0 Q ) ( u_s0 CK ) ;
- n_d ( PIN din ) ( divider0 D ) ( u_m0 D ) ( u_s0 D ) ;
- n_q ( u_m0 Q ) ( PIN dout ) ;
- n_q2 ( u_s0 Q ) ( PIN dout2 ) ;
END NETS
END DESIGN
)DEF");
  const std::string sdc = dir.Write(
      "renamed.sdc",
      "create_clock -name clk -period 5 [get_ports clk]\n"
      "create_generated_clock -name clk_div -source [get_ports clk] "
      "-divide_by 2 [get_pins u_div/q]\n");
  ASSERT_TRUE(shell.Run("read_sdc", {sdc}).ok);
  const CommandResult summary = shell.Run("clock_network_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find(
                "clock name=clk generated=0 period=5 rise=0 fall=2.5 "
                "skew=none source={clk} sinks=2 latency=- master=- "
                "modification=- tree=pins"),
            std::string::npos);
  EXPECT_NE(summary.payload.find(
                "node clock=clk depth=1 kind=sink name={divider0} "
                "pin=CK count=- generates=clk_div"),
            std::string::npos);
  EXPECT_NE(summary.payload.find(
                "clock name=clk_div generated=1 period=10 rise=0 "
                "fall=5 skew=none source={u_div/q} sinks=1 latency=- "
                "master=clk modification={divide_by(2)} tree=pins"),
            std::string::npos);
  EXPECT_NE(summary.payload.find(
                "node clock=clk_div depth=0 kind=source "
                "name={divider0/Q} pin=- count=- generates=-"),
            std::string::npos);
}

// With no divider among the master's sinks at all, the
// generated clock degrades to tree=none with the not-found
// note; the master's tree is unaffected. Never a guessed tree.
TEST(ClockNetworkSummary, RenamedSourceMissing) {
  TimingTempDir dir;
  Shell shell;
  LoadClockFixture(shell, dir, R"DEF(VERSION 5.8 ;
DIVIDERCHAR "/" ;
BUSBITCHARS "[]" ;
DESIGN top ;
UNITS DISTANCE MICRONS 1000 ;
DIEAREA ( 0 0 ) ( 10000 10000 ) ;
COMPONENTS 2 ;
- u_m0 DFFX1 + PLACED ( 2000 1000 ) N ;
- u_s0 DFFX1 + PLACED ( 3000 1000 ) N ;
END COMPONENTS
PINS 4 ;
- clk + NET n_clk + DIRECTION INPUT + USE SIGNAL + PLACED ( 0 5000 ) N ;
- din + NET n_d + DIRECTION INPUT + USE SIGNAL + PLACED ( 0 6000 ) N ;
- dout + NET n_q + DIRECTION OUTPUT + USE SIGNAL + PLACED ( 10000 5000 ) N ;
- dout2 + NET n_q2 + DIRECTION OUTPUT + USE SIGNAL + PLACED ( 10000 6000 ) N ;
END PINS
NETS 4 ;
- n_clk ( PIN clk ) ( u_m0 CK ) ( u_s0 CK ) ;
- n_d ( PIN din ) ( u_m0 D ) ( u_s0 D ) ;
- n_q ( u_m0 Q ) ( PIN dout ) ;
- n_q2 ( u_s0 Q ) ( PIN dout2 ) ;
END NETS
END DESIGN
)DEF");
  const std::string sdc = dir.Write(
      "renamed.sdc",
      "create_clock -name clk -period 5 [get_ports clk]\n"
      "create_generated_clock -name clk_div -source [get_ports clk] "
      "-divide_by 2 [get_pins u_div/q]\n");
  ASSERT_TRUE(shell.Run("read_sdc", {sdc}).ok);
  const CommandResult summary = shell.Run("clock_network_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find(
                "clock name=clk_div generated=1 period=10 rise=0 "
                "fall=5 skew=none source={u_div/q} sinks=- latency=- "
                "master=clk modification={divide_by(2)} tree=none"),
            std::string::npos);
  EXPECT_NE(summary.payload.find(
                "note text={source u_div/q not found in the mapped "
                "design}"),
            std::string::npos);
  EXPECT_NE(summary.payload.find(
                "clock name=clk generated=0 period=5 rise=0 fall=2.5 "
                "skew=none source={clk} sinks=2 latency=- master=- "
                "modification=- tree=pins"),
            std::string::npos);
}

// A8: the optloop flow's virtual clock: no target, no source,
// no sinks, recognized by its empty target spec.
TEST(ClockNetworkSummary, VirtualClock) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(SynthOptFlowToMapped(shell, dir, kSynthOptSdcClear));
  const CommandResult summary = shell.Run("clock_network_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find(
                "clock name=vclk generated=0 period=1.25 rise=0 "
                "fall=0.625 skew=none source={} sinks=- latency=- "
                "master=- modification=- tree=none"),
            std::string::npos);
  EXPECT_NE(summary.payload.find(
                "note text={vclk is a virtual clock: it has no "
                "source net and no sinks.}"),
            std::string::npos);
  const CommandResult report = shell.Run("report_clock");
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("vclk"), std::string::npos);
  EXPECT_NE(report.payload.find("1.25"), std::string::npos);
}

// A9: a fresh session answers Ok with clocks=0, and
// timing_summary keeps its exact failure.
TEST(ClockNetworkSummary, NoSdc) {
  Shell shell;
  const CommandResult summary = shell.Run("clock_network_summary");
  ASSERT_TRUE(summary.ok) << summary.message;
  EXPECT_NE(summary.payload.find("clocks=0"), std::string::npos);
  EXPECT_NE(summary.payload.find("stage=constraints"),
            std::string::npos);
  const CommandResult timing = shell.Run("timing_summary");
  ASSERT_FALSE(timing.ok);
  EXPECT_EQ(timing.message, "no timing results: run eos::run_timing first");
}


TEST(ReportClock, NoDesignReportsZero) {
  Shell shell;
  const CommandResult result = shell.Run("report_clock");
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_EQ(result.payload, "clocks=0");
}

TEST(ReportClock, EmptyDesignReportsZero) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  const CommandResult result = shell.Run("report_clock");
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_EQ(result.payload, "clocks=0");
}

TEST(ReportClock, SingleClockTable) {
  Shell shell;
  BuildCheckDesign(shell);
  ASSERT_TRUE(shell.Run("create_clock", {"-period", "10", "clk"}).ok);
  const CommandResult result = shell.Run("report_clock");
  ASSERT_TRUE(result.ok) << result.message;
  // The whole payload, pinned exactly: header, separator, one
  // row with the default waveform {0 5}, closing separator.
  // Columns pad to the widest cell with two spaces between.
  EXPECT_EQ(result.payload,
            "Clock  Period  Waveform  Attrs  Sources\n"
            "---------------------------------------\n"
            "clk    10      {0 5}            {clk}  \n"
            "---------------------------------------\n");
  // No generated table and no construction section.
  EXPECT_EQ(result.payload.find("Generated Clock"), std::string::npos);
  EXPECT_EQ(result.payload.find("construction records"),
            std::string::npos);
}

TEST(ReportClock, ExplicitWaveformAndMultipleSources) {
  Shell shell;
  BuildCheckDesign(shell);
  ASSERT_TRUE(shell.Run("create_port", {"clk2", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_clock",
                        {"-period", "10", "-waveform", "2", "5",
                         "-name", "sys", "clk", "clk2"})
                  .ok);
  const CommandResult result = shell.Run("report_clock");
  ASSERT_TRUE(result.ok) << result.message;
  // One row for the shared name, both sources in braces.
  EXPECT_NE(result.payload.find("sys"), std::string::npos);
  EXPECT_NE(result.payload.find("{2 5}"), std::string::npos);
  EXPECT_NE(result.payload.find("{clk clk2}"), std::string::npos);
}

TEST(ReportClock, SameNameStackedPeriodsStaySeparate) {
  Shell shell;
  BuildCheckDesign(shell);
  ASSERT_TRUE(shell.Run("create_port", {"clk2", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_clock",
                        {"-period", "10", "-name", "sys", "clk"})
                  .ok);
  ASSERT_TRUE(shell.Run("create_clock",
                        {"-period", "20", "-name", "sys", "-add",
                         "clk2"})
                  .ok);
  const CommandResult result = shell.Run("report_clock");
  ASSERT_TRUE(result.ok) << result.message;
  // Two rows share the name sys, one per period, never collapsed.
  EXPECT_NE(result.payload.find("10"), std::string::npos);
  EXPECT_NE(result.payload.find("20"), std::string::npos);
  EXPECT_NE(result.payload.find("{clk}"), std::string::npos);
  EXPECT_NE(result.payload.find("{clk2}"), std::string::npos);
}

TEST(ReportClock, GeneratedClockTables) {
  Shell shell;
  BuildCheckDesign(shell);
  ASSERT_TRUE(shell.Run("create_port", {"div", "in"}).ok);
  ASSERT_TRUE(
      shell.Run("create_clock", {"-period", "10", "-name", "sys",
                                 "clk"})
          .ok);
  ASSERT_TRUE(shell.Run("create_generated_clock",
                        {"-source", "clk", "-master_clock", "sys",
                         "-divide_by", "2", "div"})
                  .ok);
  const CommandResult result = shell.Run("report_clock");
  ASSERT_TRUE(result.ok) << result.message;
  // Main table: div is generated, derived period 20 and waveform
  // {0 10}; the legend names the G letter.
  EXPECT_NE(result.payload.find("G - generated_clock"),
            std::string::npos);
  EXPECT_NE(result.payload.find("20"), std::string::npos);
  EXPECT_NE(result.payload.find("{0 10}"), std::string::npos);
  // Generated table: master source clk, generated source {div},
  // master sys, divide_by(2).
  EXPECT_NE(result.payload.find("Generated Clock"), std::string::npos);
  EXPECT_NE(result.payload.find("Master Clock"), std::string::npos);
  EXPECT_NE(result.payload.find("divide_by(2)"), std::string::npos);
  EXPECT_NE(result.payload.find("{div}"), std::string::npos);
}

TEST(ReportClock, GeneratedClockMultiply) {
  Shell shell;
  BuildCheckDesign(shell);
  ASSERT_TRUE(shell.Run("create_port", {"gen", "in"}).ok);
  ASSERT_TRUE(
      shell.Run("create_clock", {"-period", "10", "-name", "sys",
                                 "clk"})
          .ok);
  ASSERT_TRUE(shell.Run("create_generated_clock",
                        {"-source", "clk", "-master_clock", "sys",
                         "-multiply_by", "2", "gen"})
                  .ok);
  const CommandResult result = shell.Run("report_clock");
  ASSERT_TRUE(result.ok) << result.message;
  // Period 10 times 1/2 is 5; waveform {0 5} times 1/2 is {0 2.5}.
  EXPECT_NE(result.payload.find("{0 2.5}"), std::string::npos);
  EXPECT_NE(result.payload.find("multiply_by(2)"), std::string::npos);
}

TEST(ReportClock, GeneratedClockInvert) {
  Shell shell;
  BuildCheckDesign(shell);
  ASSERT_TRUE(shell.Run("create_port", {"gen", "in"}).ok);
  ASSERT_TRUE(
      shell.Run("create_clock", {"-period", "10", "-name", "sys",
                                 "clk"})
          .ok);
  ASSERT_TRUE(shell.Run("create_generated_clock",
                        {"-source", "clk", "-master_clock", "sys",
                         "-divide_by", "1", "-invert", "gen"})
                  .ok);
  const CommandResult result = shell.Run("report_clock");
  ASSERT_TRUE(result.ok) << result.message;
  // Inverting the default waveform {0 5} of period 10 gives
  // {5 10}; the period is unchanged.
  EXPECT_NE(result.payload.find("{5 10}"), std::string::npos);
  EXPECT_NE(result.payload.find("invert"), std::string::npos);
  EXPECT_NE(result.payload.find("divide_by(1)"), std::string::npos);
}

TEST(ReportClock, GeneratedClockChainsThroughMaster) {
  Shell shell;
  BuildCheckDesign(shell);
  ASSERT_TRUE(shell.Run("create_port", {"div2", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"div4", "in"}).ok);
  ASSERT_TRUE(
      shell.Run("create_clock", {"-period", "10", "-name", "sys",
                                 "clk"})
          .ok);
  ASSERT_TRUE(shell.Run("create_generated_clock",
                        {"-source", "clk", "-master_clock", "sys",
                         "-divide_by", "2", "div2"})
                  .ok);
  ASSERT_TRUE(shell.Run("create_generated_clock",
                        {"-source", "div2", "-master_clock", "div2",
                         "-divide_by", "2", "div4"})
                  .ok);
  const CommandResult result = shell.Run("report_clock");
  ASSERT_TRUE(result.ok) << result.message;
  // div2 derives 20 from sys; div4 derives 40 from div2.
  EXPECT_NE(result.payload.find("40"), std::string::npos);
  EXPECT_NE(result.payload.find("{0 20}"), std::string::npos);
}

TEST(ReportClock, GeneratedClockUnknownMasterShowsDash) {
  Shell shell;
  BuildCheckDesign(shell);
  ASSERT_TRUE(shell.Run("create_port", {"div", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_generated_clock",
                        {"-source", "clk", "-master_clock", "ghost",
                         "-divide_by", "2", "div"})
                  .ok);
  const CommandResult result = shell.Run("report_clock");
  ASSERT_TRUE(result.ok) << result.message;
  // The report succeeds: reporting a broken definition is not a
  // failure, check_timing is the gate that flags it. No derived
  // period or waveform appears anywhere in the payload.
  EXPECT_EQ(result.payload.find("20"), std::string::npos);
  EXPECT_EQ(result.payload.find("{0 10}"), std::string::npos);
  // The generated table still lists the definition with its
  // named master.
  EXPECT_NE(result.payload.find("ghost"), std::string::npos);
  EXPECT_NE(result.payload.find("divide_by(2)"), std::string::npos);
}

TEST(ReportClock, GeneratedClockCombinationalNeedsNoMaster) {
  Shell shell;
  BuildCheckDesign(shell);
  ASSERT_TRUE(shell.Run("create_port", {"div", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_generated_clock",
                        {"-source", "clk", "-combinational", "div"})
                  .ok);
  const CommandResult result = shell.Run("report_clock");
  ASSERT_TRUE(result.ok) << result.message;
  // No master means no period source: nothing derives, and no
  // number or waveform appears in the payload at all.
  EXPECT_EQ(result.payload.find("10"), std::string::npos);
  EXPECT_EQ(result.payload.find("{0"), std::string::npos);
  EXPECT_NE(result.payload.find("combinational"), std::string::npos);
}

TEST(ReportClock, SameNameSdcAndGeneratedStaySeparate) {
  Shell shell;
  BuildCheckDesign(shell);
  ASSERT_TRUE(shell.Run("create_port", {"div", "in"}).ok);
  ASSERT_TRUE(
      shell.Run("create_clock", {"-period", "10", "-name", "foo",
                                 "clk"})
          .ok);
  ASSERT_TRUE(shell.Run("create_generated_clock",
                        {"-source", "clk", "-master_clock", "foo",
                         "-divide_by", "2", "-name", "foo", "div"})
                  .ok);
  const CommandResult result = shell.Run("report_clock");
  ASSERT_TRUE(result.ok) << result.message;
  // The SDC row keeps period 10; the generated row derives 20
  // from its own master, not from the SDC row sharing the name.
  EXPECT_NE(result.payload.find("10"), std::string::npos);
  EXPECT_NE(result.payload.find("20"), std::string::npos);
  EXPECT_NE(result.payload.find("{0 10}"), std::string::npos);
}

TEST(ReportClock, UnresolvedClockMarked) {
  Shell shell;
  BuildCheckDesign(shell);
  ASSERT_TRUE(shell.Run("create_clock", {"-period", "10", "ghost"})
                  .ok);
  const CommandResult result = shell.Run("report_clock");
  ASSERT_TRUE(result.ok) << result.message;
  // The unresolved target is marked with the EOS-only u letter,
  // and the legend names it.
  EXPECT_NE(result.payload.find("u - unresolved target (EOS)"),
            std::string::npos);
  EXPECT_NE(result.payload.find("ghost"), std::string::npos);
  EXPECT_NE(result.payload.find("{ghost}"), std::string::npos);
}

TEST(ReportClock, ConstructionRecordListedSeparately) {
  Shell shell;
  BuildCheckDesign(shell);
  ASSERT_TRUE(shell.Run("bind_clock", {"clk_net", "clk"}).ok);
  const CommandResult result = shell.Run("report_clock");
  ASSERT_TRUE(result.ok) << result.message;
  // No period means no main-table row: the whole payload is the
  // construction-records list, pinned exactly.
  EXPECT_EQ(result.payload,
            "Clock construction records (bind_clock, no period):\n"
            "Name     Target\n"
            "---------------\n"
            "clk_net  clk   \n"
            "---------------\n");
}

TEST(ReportClock, SkewColumnReportsNoUncertainty) {
  Shell shell;
  BuildCheckDesign(shell);
  ASSERT_TRUE(shell.Run("create_clock", {"-period", "10", "clk"}).ok);
  const CommandResult skewed = shell.Run("report_clock", {"-skew"});
  ASSERT_TRUE(skewed.ok) << skewed.message;
  EXPECT_NE(skewed.payload.find("Skew"), std::string::npos);
  EXPECT_NE(skewed.payload.find("none"), std::string::npos);
  // The gap is named in the payload, not hidden.
  EXPECT_NE(skewed.payload.find(
                "skew: no clock uncertainty is defined for any "
                "clock (set_clock_uncertainty is not an EOS "
                "command yet)"),
            std::string::npos);
  // Without -skew there is no Skew column and no footer.
  const CommandResult plain = shell.Run("report_clock");
  ASSERT_TRUE(plain.ok) << plain.message;
  EXPECT_EQ(plain.payload.find("Skew"), std::string::npos);
  EXPECT_EQ(plain.payload.find("skew:"), std::string::npos);
}

TEST(ReportClock, UnknownOptionFailsFast) {
  Shell shell;
  BuildCheckDesign(shell);
  const CommandResult result =
      shell.Run("report_clock", {"-nonsense"});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidArgument);
}

TEST(ReportClock, PositionalArgumentFailsFast) {
  Shell shell;
  BuildCheckDesign(shell);
  const CommandResult result = shell.Run("report_clock", {"clk"});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidArgument);
}

TEST(ReportClock, SkewGivenTwiceFailsFast) {
  Shell shell;
  BuildCheckDesign(shell);
  const CommandResult result =
      shell.Run("report_clock", {"-skew", "-skew"});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidArgument);
}

// ---- collections C1-C3 (Immediate unit 11, review items C1-C3) --------

void BuildCollectionDesign(Shell& shell) {
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_cell", {"AND2"}).ok);
  ASSERT_TRUE(shell.Run("create_cell", {"$dff"}).ok);
  ASSERT_TRUE(shell.Run("create_cell", {"$_DFF_PN0_"}).ok);
  ASSERT_TRUE(shell.Run("create_cell", {"BUF_X2"}).ok);
  ASSERT_TRUE(shell.Run("create_instance", {"u_and", "AND2"}).ok);
  ASSERT_TRUE(shell.Run("create_instance", {"u_flop", "$dff"}).ok);
  ASSERT_TRUE(shell.Run("create_instance", {"u_flop2", "$_DFF_PN0_"}).ok);
  ASSERT_TRUE(shell.Run("create_instance", {"u_buf", "BUF_X2"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"a", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"b", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"y", "out"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"io", "inout"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"div", "out"}).ok);
  ASSERT_TRUE(shell.Run("create_net", {"n_and"}).ok);
  ASSERT_TRUE(shell.Run("create_net", {"n_q"}).ok);
  ASSERT_TRUE(shell.Run("create_net", {"clk_net"}).ok);
  ASSERT_TRUE(shell.Run("connect", {"u_and", "A", "n_and"}).ok);
  ASSERT_TRUE(shell.Run("connect", {"u_and", "Y", "n_q"}).ok);
  ASSERT_TRUE(shell.Run("connect", {"u_flop", "D", "n_q"}).ok);
  ASSERT_TRUE(shell.Run("connect", {"u_flop", "Q", "n_and"}).ok);
  ASSERT_TRUE(shell.Run("connect", {"u_flop", "CK", "clk_net"}).ok);
  ASSERT_TRUE(shell.Run("create_clock",
                        {"-period", "10", "-name", "sys", "clk"})
                  .ok);
  ASSERT_TRUE(shell.Run("create_clock",
                        {"-period", "4", "-name", "fast", "a"})
                  .ok);
  ASSERT_TRUE(shell.Run("create_generated_clock",
                        {"-source", "clk", "-master_clock", "sys",
                         "-divide_by", "2", "div"})
                  .ok);
}

// The pin the CoreSetIsComplete test pins: this unit adds twenty
// commands (C1: get_cells, get_nets, get_pins, get_ports,
// get_clocks, all_inputs, all_outputs, all_registers, all_clocks;
// C2: filter_collection, sort_collection, get_attribute,
// set_attribute; C3: add_to_collection, append_to_collection,
// remove_from_collection, compare_collections, index_collection,
// query_objects, foreach_in_collection). get_objects is the
// generic alias and exists already, so it adds no pin.
TEST(Collections, VocabularyCountsAndDeterministicOrder) {
  Shell shell;
  BuildCollectionDesign(shell);

  const CommandResult cells = shell.Run("get_cells");
  ASSERT_TRUE(cells.ok) << cells.message;
  EXPECT_NE(cells.payload.find("collection=eos_coll_1"), std::string::npos);
  EXPECT_NE(cells.payload.find("count=4"), std::string::npos);
  const CommandResult cell_list = shell.Run("list_collection", {"eos_coll_1"});
  ASSERT_TRUE(cell_list.ok);
  EXPECT_EQ(cell_list.payload, "u_and\nu_buf\nu_flop\nu_flop2");

  const CommandResult nets = shell.Run("get_nets");
  ASSERT_TRUE(nets.ok);
  EXPECT_NE(nets.payload.find("count=3"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_2"}).payload,
            "clk_net\nn_and\nn_q");

  const CommandResult pins = shell.Run("get_pins");
  ASSERT_TRUE(pins.ok);
  EXPECT_NE(pins.payload.find("count=5"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_3"}).payload,
            "u_and/A\nu_and/Y\nu_flop/CK\nu_flop/D\nu_flop/Q");

  const CommandResult ports = shell.Run("get_ports");
  ASSERT_TRUE(ports.ok);
  EXPECT_NE(ports.payload.find("count=6"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_4"}).payload,
            "a\nb\nclk\ndiv\nio\ny");

  const CommandResult clocks = shell.Run("get_clocks");
  ASSERT_TRUE(clocks.ok);
  EXPECT_NE(clocks.payload.find("count=3"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_5"}).payload,
            "div\nfast\nsys");

  const CommandResult inputs = shell.Run("all_inputs");
  ASSERT_TRUE(inputs.ok);
  EXPECT_NE(inputs.payload.find("count=3"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_6"}).payload,
            "a\nb\nclk");

  const CommandResult outputs = shell.Run("all_outputs");
  ASSERT_TRUE(outputs.ok);
  EXPECT_NE(outputs.payload.find("count=2"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_7"}).payload,
            "div\ny");

  const CommandResult regs = shell.Run("all_registers");
  ASSERT_TRUE(regs.ok);
  EXPECT_NE(regs.payload.find("count=2"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_8"}).payload,
            "u_flop\nu_flop2");

  const CommandResult all_clocks = shell.Run("all_clocks");
  ASSERT_TRUE(all_clocks.ok);
  EXPECT_NE(all_clocks.payload.find("count=3"), std::string::npos);

  // get_cells means instances; masters come from get_objects cell.
  const CommandResult masters = shell.Run("get_objects", {"cell", "*"});
  ASSERT_TRUE(masters.ok);
  EXPECT_NE(masters.payload.find("count=4"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_10"}).payload,
            "$_DFF_PN0_\n$dff\nAND2\nBUF_X2");

  // get_objects is the generic alias, clock kind included.
  const CommandResult alias = shell.Run("get_objects", {"clock", "s*"});
  ASSERT_TRUE(alias.ok);
  EXPECT_NE(alias.payload.find("count=1"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_11"}).payload, "sys");
}

TEST(Collections, PatternMatchingAndEmptyResultsAreOk) {
  Shell shell;
  BuildCollectionDesign(shell);

  const CommandResult none = shell.Run("get_nets", {"z*"});
  ASSERT_TRUE(none.ok);
  EXPECT_NE(none.payload.find("count=0"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_1"}).payload, "");
  EXPECT_EQ(shell.Run("sizeof_collection", {"eos_coll_1"}).payload,
            "count=0");

  const CommandResult one = shell.Run("get_cells", {"u_flop*"});
  ASSERT_TRUE(one.ok);
  EXPECT_NE(one.payload.find("count=2"), std::string::npos);

  const CommandResult bad_kind = shell.Run("get_objects", {"widget", "*"});
  ASSERT_FALSE(bad_kind.ok);
  EXPECT_EQ(bad_kind.diag, Diag::kNotFound);

  const CommandResult bad_option =
      shell.Run("get_nets", {"-bogus", "n*"});
  ASSERT_FALSE(bad_option.ok);
  EXPECT_EQ(bad_option.diag, Diag::kInvalidConfiguration);

  const CommandResult two_patterns =
      shell.Run("get_nets", {"n*", "clk*"});
  ASSERT_FALSE(two_patterns.ok);
  EXPECT_EQ(two_patterns.diag, Diag::kInvalidConfiguration);
}

TEST(Collections, NoDesignFailsFast) {
  Shell shell;
  EXPECT_EQ(shell.Run("get_cells").diag, Diag::kUnclosedDesign);
  EXPECT_EQ(shell.Run("get_clocks").diag, Diag::kUnclosedDesign);
  EXPECT_EQ(shell.Run("all_registers").diag, Diag::kUnclosedDesign);
  EXPECT_EQ(shell.Run("all_clocks").diag, Diag::kUnclosedDesign);
}

TEST(Collections, FilterLanguage) {
  Shell shell;
  BuildCollectionDesign(shell);

  // n_and and n_q each carry two pins; clk_net carries one.
  const CommandResult fanout = shell.Run(
      "get_nets", {"-filter", "fanout >= 2"});
  ASSERT_TRUE(fanout.ok) << fanout.message;
  EXPECT_NE(fanout.payload.find("count=2"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_1"}).payload,
            "n_and\nn_q");

  // &&, ||, and parentheses compose; =~ is glob matching.
  const CommandResult filtered = shell.Run(
      "filter_collection", {"eos_coll_1", "(name =~ n_* && fanout == 2)"});
  ASSERT_TRUE(filtered.ok) << filtered.message;
  EXPECT_NE(filtered.payload.find("count=2"), std::string::npos);

  const CommandResult or_filter = shell.Run(
      "get_ports", {"-filter", "direction == in || direction == out"});
  ASSERT_TRUE(or_filter.ok) << or_filter.message;
  EXPECT_NE(or_filter.payload.find("count=5"), std::string::npos);

  const CommandResult name_glob = shell.Run(
      "get_cells", {"-filter", "cell =~ *FF*"});
  ASSERT_TRUE(name_glob.ok) << name_glob.message;
  EXPECT_NE(name_glob.payload.find("count=1"), std::string::npos);

  const CommandResult bad_attr = shell.Run(
      "get_nets", {"-filter", "nonsense == 1"});
  ASSERT_FALSE(bad_attr.ok);
  EXPECT_EQ(bad_attr.diag, Diag::kInvalidConfiguration);

  const CommandResult bad_syntax = shell.Run(
      "get_nets", {"-filter", "fanout => 2"});
  ASSERT_FALSE(bad_syntax.ok);
  EXPECT_EQ(bad_syntax.diag, Diag::kInvalidConfiguration);

  const CommandResult bad_number = shell.Run(
      "get_nets", {"-filter", "name > 2"});
  ASSERT_FALSE(bad_number.ok);
  EXPECT_EQ(bad_number.diag, Diag::kInvalidConfiguration);
}

TEST(Collections, Attributes) {
  Shell shell;
  BuildCollectionDesign(shell);

  const CommandResult dir = shell.Run("get_attribute", {"clk", "direction"});
  ASSERT_TRUE(dir.ok);
  EXPECT_EQ(dir.payload, "object=clk attribute=direction value=in");

  const CommandResult cell = shell.Run("get_attribute", {"u_flop", "cell"});
  ASSERT_TRUE(cell.ok);
  EXPECT_EQ(cell.payload, "object=u_flop attribute=cell value=$dff");

  const CommandResult is_reg =
      shell.Run("get_attribute", {"u_flop", "is_register"});
  ASSERT_TRUE(is_reg.ok);
  EXPECT_NE(is_reg.payload.find("value=true"), std::string::npos);
  const CommandResult not_reg =
      shell.Run("get_attribute", {"u_and", "is_register"});
  ASSERT_TRUE(not_reg.ok);
  EXPECT_NE(not_reg.payload.find("value=false"), std::string::npos);

  const CommandResult fanout =
      shell.Run("get_attribute", {"n_and", "fanout"});
  ASSERT_TRUE(fanout.ok);
  EXPECT_NE(fanout.payload.find("value=2"), std::string::npos);

  const CommandResult pin = shell.Run("get_attribute", {"u_flop/CK", "pin"});
  ASSERT_TRUE(pin.ok);
  EXPECT_EQ(pin.payload, "object=u_flop/CK attribute=pin value=CK");
  const CommandResult pin_net =
      shell.Run("get_attribute", {"u_flop/CK", "net"});
  ASSERT_TRUE(pin_net.ok);
  EXPECT_NE(pin_net.payload.find("value=clk_net"), std::string::npos);
  const CommandResult pin_inst =
      shell.Run("get_attribute", {"u_flop/CK", "instance"});
  ASSERT_TRUE(pin_inst.ok);
  EXPECT_NE(pin_inst.payload.find("value=u_flop"), std::string::npos);

  const CommandResult period =
      shell.Run("get_attribute", {"sys", "period"});
  ASSERT_TRUE(period.ok);
  EXPECT_EQ(period.payload, "object=sys attribute=period value=10");

  // "div" names both a port and a clock: a bare name resolves to
  // the design object first (the documented order), so the port
  // answers here and the clock is read through its handle below.
  const CommandResult div_port =
      shell.Run("get_attribute", {"div", "direction"});
  ASSERT_TRUE(div_port.ok);
  EXPECT_EQ(div_port.payload, "object=div attribute=direction value=out");
  const CommandResult source =
      shell.Run("get_attribute", {"sys", "source"});
  ASSERT_TRUE(source.ok);
  EXPECT_NE(source.payload.find("value=clk"), std::string::npos);

  // A singleton handle addresses its member.
  ASSERT_TRUE(shell.Run("get_cells", {"u_flop"}).ok);
  const CommandResult via_handle =
      shell.Run("get_attribute", {"eos_coll_1", "cell"});
  ASSERT_TRUE(via_handle.ok);
  EXPECT_NE(via_handle.payload.find("value=$dff"), std::string::npos);

  // A multi-member handle cannot address one object.
  ASSERT_TRUE(shell.Run("get_cells").ok);
  const CommandResult multi =
      shell.Run("get_attribute", {"eos_coll_2", "cell"});
  ASSERT_FALSE(multi.ok);
  EXPECT_EQ(multi.diag, Diag::kInvalidConfiguration);

  // The div clock's attributes are read through its singleton
  // handle: the bare name "div" is the port.
  ASSERT_TRUE(shell.Run("get_clocks", {"div"}).ok);
  const CommandResult gen_period =
      shell.Run("get_attribute", {"eos_coll_3", "period"});
  ASSERT_TRUE(gen_period.ok);
  EXPECT_EQ(gen_period.payload, "object=div attribute=period value=20");
  const CommandResult gen_wave =
      shell.Run("get_attribute", {"eos_coll_3", "waveform"});
  ASSERT_TRUE(gen_wave.ok);
  EXPECT_EQ(gen_wave.payload, "object=div attribute=waveform value={0 10}");
  const CommandResult is_gen =
      shell.Run("get_attribute", {"eos_coll_3", "is_generated"});
  ASSERT_TRUE(is_gen.ok);
  EXPECT_NE(is_gen.payload.find("value=true"), std::string::npos);
  const CommandResult master =
      shell.Run("get_attribute", {"eos_coll_3", "master_clock"});
  ASSERT_TRUE(master.ok);
  EXPECT_NE(master.payload.find("value=sys"), std::string::npos);

  // Unknown attributes and objects fail fast, naming the class set.
  const CommandResult unknown =
      shell.Run("get_attribute", {"u_and", "period"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(unknown.message.find("cell, is_register"), std::string::npos);
  const CommandResult missing =
      shell.Run("get_attribute", {"nope", "name"});
  ASSERT_FALSE(missing.ok);
  EXPECT_EQ(missing.diag, Diag::kInvalidConfiguration);
}

TEST(Collections, SetAttributeAndLifetime) {
  Shell shell;
  BuildCollectionDesign(shell);

  const CommandResult set =
      shell.Run("set_attribute", {"u_and", "dont_touch", "true"});
  ASSERT_TRUE(set.ok);
  EXPECT_EQ(set.payload,
            "object=u_and attribute=dont_touch value=true");
  const CommandResult get =
      shell.Run("get_attribute", {"u_and", "dont_touch"});
  ASSERT_TRUE(get.ok);
  EXPECT_EQ(get.payload,
            "object=u_and attribute=dont_touch value=true");

  // A filter over the user attribute sees it; untagged objects
  // read the empty string.
  ASSERT_TRUE(shell.Run("get_cells").ok);
  const CommandResult tagged = shell.Run(
      "filter_collection", {"eos_coll_1", "dont_touch == true"});
  ASSERT_TRUE(tagged.ok);
  EXPECT_NE(tagged.payload.find("count=1"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_2"}).payload, "u_and");

  // Intrinsic attributes are read-only.
  const CommandResult read_only =
      shell.Run("set_attribute", {"u_and", "cell", "OTHER"});
  ASSERT_FALSE(read_only.ok);
  EXPECT_EQ(read_only.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(read_only.message.find("read-only"), std::string::npos);

  // Rollback does not clear collections or user attributes: the
  // ledger revision does not delete design objects.
  ASSERT_TRUE(shell.Run("begin_transaction", {"tag"}).ok);
  ASSERT_TRUE(shell.Run("commit_transaction", {"pass"}).ok);
  ASSERT_TRUE(shell.Run("rollback", {"0"}).ok);
  EXPECT_EQ(shell.Run("sizeof_collection", {"eos_coll_1"}).payload,
            "count=4");
  EXPECT_EQ(shell.Run("get_attribute", {"u_and", "dont_touch"}).payload,
            "object=u_and attribute=dont_touch value=true");

  // Restore clears both: the handle is unknown and the tag is gone.
  const std::string path = "registry_test_collections.eosproj";
  std::remove(path.c_str());
  ASSERT_TRUE(shell.Run("checkpoint", {path}).ok);
  ASSERT_TRUE(shell.Run("restore", {path}).ok);
  EXPECT_EQ(shell.Run("sizeof_collection", {"eos_coll_1"}).diag,
            Diag::kInvalidConfiguration);
  const CommandResult gone =
      shell.Run("get_attribute", {"u_and", "dont_touch"});
  ASSERT_FALSE(gone.ok);
  EXPECT_EQ(gone.diag, Diag::kInvalidConfiguration);
  std::remove(path.c_str());
}

TEST(Collections, Algebra) {
  Shell shell;
  BuildCollectionDesign(shell);

  // Two overlapping instance collections: {u_flop, u_flop2} and all.
  const CommandResult first = shell.Run("get_cells", {"u_flop*"});
  ASSERT_TRUE(first.ok) << first.message;
  EXPECT_NE(first.payload.find("count=2"), std::string::npos);
  const CommandResult second = shell.Run("get_cells", {"u_*"});
  ASSERT_TRUE(second.ok) << second.message;
  EXPECT_NE(second.payload.find("count=4"), std::string::npos);

  const CommandResult added =
      shell.Run("add_to_collection", {"eos_coll_1", "eos_coll_2"});
  ASSERT_TRUE(added.ok);
  EXPECT_NE(added.payload.find("count=4"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_3"}).payload,
            "u_and\nu_buf\nu_flop\nu_flop2");
  // The inputs are untouched by add_to_collection.
  EXPECT_EQ(shell.Run("sizeof_collection", {"eos_coll_1"}).payload,
            "count=2");

  const CommandResult different = shell.Run(
      "compare_collections", {"eos_coll_1", "eos_coll_2"});
  ASSERT_TRUE(different.ok);
  EXPECT_EQ(different.payload,
            "equal=0 count1=2 count2=4 common=2 only1=0 only2=2");
  const CommandResult equal = shell.Run(
      "compare_collections", {"eos_coll_3", "eos_coll_2"});
  ASSERT_TRUE(equal.ok);
  EXPECT_EQ(equal.payload,
            "equal=1 count1=4 count2=4 common=4 only1=0 only2=0");

  const CommandResult removed = shell.Run(
      "remove_from_collection", {"eos_coll_2", "eos_coll_1"});
  ASSERT_TRUE(removed.ok);
  EXPECT_NE(removed.payload.find("count=2"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_4"}).payload,
            "u_and\nu_buf");

  const CommandResult kept = shell.Run(
      "remove_from_collection", {"-intersect", "eos_coll_2", "eos_coll_1"});
  ASSERT_TRUE(kept.ok);
  EXPECT_NE(kept.payload.find("count=2"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_5"}).payload,
            "u_flop\nu_flop2");

  const CommandResult appended =
      shell.Run("append_to_collection", {"eos_coll_1", "eos_coll_2"});
  ASSERT_TRUE(appended.ok);
  EXPECT_EQ(appended.payload, "collection=eos_coll_1 count=4");

  const CommandResult first_member =
      shell.Run("index_collection", {"eos_coll_3", "0"});
  ASSERT_TRUE(first_member.ok);
  EXPECT_NE(first_member.payload.find("count=1"), std::string::npos);
  EXPECT_NE(first_member.payload.find("object=u_and"), std::string::npos);
  const CommandResult out_of_range =
      shell.Run("index_collection", {"eos_coll_3", "4"});
  ASSERT_FALSE(out_of_range.ok);
  EXPECT_EQ(out_of_range.diag, Diag::kInvalidConfiguration);

  const CommandResult query =
      shell.Run("query_objects", {"eos_coll_3", "-limit", "2"});
  ASSERT_TRUE(query.ok);
  EXPECT_EQ(query.payload, "u_and\nu_buf\ntruncated=1 shown=2 total=4");
  const CommandResult query_all = shell.Run("query_objects", {"eos_coll_3"});
  ASSERT_TRUE(query_all.ok);
  EXPECT_EQ(query_all.payload, "u_and\nu_buf\nu_flop\nu_flop2");

  const CommandResult unknown =
      shell.Run("add_to_collection", {"eos_coll_3", "eos_coll_99"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kInvalidConfiguration);
}

TEST(Collections, SortByAttribute) {
  Shell shell;
  BuildCollectionDesign(shell);

  ASSERT_TRUE(shell.Run("get_clocks").ok);
  const CommandResult by_period =
      shell.Run("sort_collection", {"eos_coll_1", "period"});
  ASSERT_TRUE(by_period.ok);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_2"}).payload,
            "fast\nsys\ndiv");
  const CommandResult down =
      shell.Run("sort_collection", {"eos_coll_1", "period", "-descending"});
  ASSERT_TRUE(down.ok);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_3"}).payload,
            "div\nsys\nfast");
  const CommandResult by_name =
      shell.Run("sort_collection", {"eos_coll_1", "name"});
  ASSERT_TRUE(by_name.ok);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_4"}).payload,
            "div\nfast\nsys");

  const CommandResult unknown =
      shell.Run("sort_collection", {"eos_coll_1", "nonsense"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kInvalidConfiguration);
}

TEST(Collections, Traversal) {
  Shell shell;
  BuildCollectionDesign(shell);

  const CommandResult cells = shell.Run("get_cells", {"u_*"});
  ASSERT_TRUE(cells.ok);
  EXPECT_NE(cells.payload.find("count=4"), std::string::npos);

  // Pins of the instances.
  const CommandResult pins = shell.Run(
      "get_pins", {"-of_objects", "eos_coll_1"});
  ASSERT_TRUE(pins.ok) << pins.message;
  EXPECT_NE(pins.payload.find("count=5"), std::string::npos);

  // Nets of those pins.
  const CommandResult nets = shell.Run(
      "get_nets", {"-of_objects", "eos_coll_2"});
  ASSERT_TRUE(nets.ok) << nets.message;
  EXPECT_NE(nets.payload.find("count=3"), std::string::npos);

  // Instances with pins on those nets.
  const CommandResult back = shell.Run(
      "get_cells", {"-of_objects", "eos_coll_3"});
  ASSERT_TRUE(back.ok) << back.message;
  EXPECT_NE(back.payload.find("count=2"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_4"}).payload,
            "u_and\nu_flop");

  // Clocks bound to the clock port: sys only. The generated div is
  // bound to its target, the div port, not to its source clk.
  ASSERT_TRUE(shell.Run("get_ports", {"clk"}).ok);
  const CommandResult clocks = shell.Run(
      "get_clocks", {"-of_objects", "eos_coll_5"});
  ASSERT_TRUE(clocks.ok) << clocks.message;
  EXPECT_NE(clocks.payload.find("count=1"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_6"}).payload, "sys");

  // The generated clock traverses from its target port.
  ASSERT_TRUE(shell.Run("get_ports", {"div"}).ok);
  const CommandResult gen = shell.Run(
      "get_clocks", {"-of_objects", "eos_coll_7"});
  ASSERT_TRUE(gen.ok) << gen.message;
  EXPECT_NE(gen.payload.find("count=1"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_8"}).payload, "div");

  // Ports do not traverse, and a clock cannot be a pin source.
  const CommandResult ports_fail = shell.Run(
      "get_ports", {"-of_objects", "eos_coll_1"});
  ASSERT_FALSE(ports_fail.ok);
  EXPECT_EQ(ports_fail.diag, Diag::kInvalidConfiguration);
  const CommandResult clock_source = shell.Run(
      "get_pins", {"-of_objects", "eos_coll_6"});
  ASSERT_FALSE(clock_source.ok);
  EXPECT_EQ(clock_source.diag, Diag::kInvalidConfiguration);
}

TEST(Collections, ForeachWithFakeHost) {
  Shell shell;
  BuildCollectionDesign(shell);
  ASSERT_TRUE(shell.Run("get_cells", {"u_*"}).ok);

  std::vector<std::pair<std::string, std::string>> seen;
  std::vector<std::string> bodies;
  shell.ctx.eval_script = [&seen, &bodies](
      const std::string& var, const std::string& value,
      const std::string& body, std::string& error) {
    seen.emplace_back(var, value);
    bodies.push_back(body);
    return true;
  };
  const CommandResult done = shell.Run(
      "foreach_in_collection", {"eos_coll_1", "cell", "puts $cell"});
  ASSERT_TRUE(done.ok) << done.message;
  EXPECT_EQ(done.payload, "iterations=4");
  ASSERT_EQ(seen.size(), 4u);
  EXPECT_EQ(seen[0].first, "cell");
  EXPECT_EQ(seen[0].second, "u_and");
  EXPECT_EQ(seen[1].second, "u_buf");
  EXPECT_EQ(seen[2].second, "u_flop");
  EXPECT_EQ(seen[3].second, "u_flop2");
  ASSERT_EQ(bodies.size(), 4u);
  EXPECT_EQ(bodies[0], "puts $cell");

  // A body failure fails fast naming the member.
  shell.ctx.eval_script = [](const std::string&, const std::string&,
                             const std::string&, std::string& error) {
    error = "boom";
    return false;
  };
  const CommandResult failed = shell.Run(
      "foreach_in_collection", {"eos_coll_1", "cell", "puts $cell"});
  ASSERT_FALSE(failed.ok);
  EXPECT_NE(failed.message.find("u_and"), std::string::npos);
  EXPECT_NE(failed.message.find("boom"), std::string::npos);

  const CommandResult unknown = shell.Run(
      "foreach_in_collection", {"eos_coll_99", "cell", "puts $cell"});
  ASSERT_FALSE(unknown.ok);
}

TEST(Collections, ForeachWithoutScriptHostFailsFast) {
  Shell shell;
  BuildCollectionDesign(shell);
  ASSERT_TRUE(shell.Run("get_cells").ok);
  // No eval_script installed on this shell: the GUI console shape.
  const CommandResult result = shell.Run(
      "foreach_in_collection", {"eos_coll_1", "cell", "puts $cell"});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(result.message.find("script host"), std::string::npos);
}

TEST(Collections, HandlesAsSdcTargets) {
  Shell shell;
  BuildCollectionDesign(shell);

  // A three-port handle expands to three clock rows sharing the name.
  ASSERT_TRUE(shell.Run("get_ports", {"?"}).ok);
  const CommandResult clocked = shell.Run(
      "create_clock", {"-period", "8", "-name", "bus_clk", "eos_coll_1"});
  ASSERT_TRUE(clocked.ok) << clocked.message;
  EXPECT_NE(clocked.payload.find("target=a"), std::string::npos);
  EXPECT_NE(clocked.payload.find("target=b"), std::string::npos);
  EXPECT_NE(clocked.payload.find("target=y"), std::string::npos);
  const CommandResult bus = shell.Run("get_clocks", {"bus_clk"});
  ASSERT_TRUE(bus.ok);
  EXPECT_NE(bus.payload.find("count=1"), std::string::npos);
  const CommandResult period =
      shell.Run("get_attribute", {"bus_clk", "period"});
  ASSERT_TRUE(period.ok);
  EXPECT_NE(period.payload.find("value=8"), std::string::npos);

  // -source needs exactly one object: a two-member handle fails.
  const CommandResult source = shell.Run(
      "create_generated_clock",
      {"-source", "eos_coll_1", "-master_clock", "sys", "-divide_by", "2",
       "div2"});
  ASSERT_FALSE(source.ok);
  EXPECT_EQ(source.diag, Diag::kInvalidArgument);

  // An unknown handle is not a target at all.
  const CommandResult unknown = shell.Run(
      "create_clock", {"-period", "8", "-name", "nope", "eos_coll_99"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kNotFound);
}

TEST(Collections, BusBracketEscaping) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_net", {"data[0]"}).ok);
  ASSERT_TRUE(shell.Run("create_net", {"data[1]"}).ok);
  ASSERT_TRUE(shell.Run("create_net", {"star*"}).ok);

  // Brackets are literal in patterns: data[0] matches only data[0].
  const CommandResult literal = shell.Run("get_nets", {"data[0]"});
  ASSERT_TRUE(literal.ok);
  EXPECT_NE(literal.payload.find("count=1"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_1"}).payload, "data[0]");

  // A glob star still spans the brackets.
  const CommandResult spanned = shell.Run("get_nets", {"data[*]"});
  ASSERT_TRUE(spanned.ok);
  EXPECT_NE(spanned.payload.find("count=2"), std::string::npos);

  // A backslash escapes the star to a literal star.
  const CommandResult escaped = shell.Run("get_nets", {"star\\*"});
  ASSERT_TRUE(escaped.ok);
  EXPECT_NE(escaped.payload.find("count=1"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_3"}).payload, "star*");
}

// get_timing_paths (Immediate unit 12): the command, its
// options, and the collection operations over path members.
void BuildTimingPathsDesign(Shell& shell, const TimingTempDir& dir,
                            const char* liberty = kTimingLiberty,
                            const char* verilog = kTimingVerilog,
                            const char* sdc = kTimingSdc) {
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(shell.Run("read_liberty",
                        {"tt", dir.Write("cells.lib", liberty)})
                    .ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", verilog), "top"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", sdc)}).ok);
}

// A project design mirroring the timing fixture's pins, so
// traversal over a path collection resolves: r1/Q, u1/A, u1/Y
// and r2/D exist as pins, n1 and n2 as their nets, and clk as a
// clock (the path's group name). The timing session design is a
// separate store, so both designs coexist.
void BuildPathMirrorDesign(Shell& shell) {
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_cell", {"DFF"}).ok);
  ASSERT_TRUE(shell.Run("create_cell", {"BUF"}).ok);
  ASSERT_TRUE(shell.Run("create_instance", {"r1", "DFF"}).ok);
  ASSERT_TRUE(shell.Run("create_instance", {"u1", "BUF"}).ok);
  ASSERT_TRUE(shell.Run("create_instance", {"r2", "DFF"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"d", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"q", "out"}).ok);
  ASSERT_TRUE(shell.Run("create_net", {"n1"}).ok);
  ASSERT_TRUE(shell.Run("create_net", {"n2"}).ok);
  ASSERT_TRUE(shell.Run("connect", {"r1", "Q", "n1"}).ok);
  ASSERT_TRUE(shell.Run("connect", {"u1", "A", "n1"}).ok);
  ASSERT_TRUE(shell.Run("connect", {"u1", "Y", "n2"}).ok);
  ASSERT_TRUE(shell.Run("connect", {"r2", "D", "n2"}).ok);
  ASSERT_TRUE(shell.Run("create_clock",
                        {"-period", "10", "-name", "clk", "clk"})
                  .ok);
}

TEST(GetTimingPaths, ReturnsCollectionWithSceneLineAndDisplayName) {
  TimingTempDir dir;
  Shell shell;
  BuildTimingPathsDesign(shell, dir);
  const CommandResult result = shell.Run("get_timing_paths", {});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("collection=eos_coll_1"),
            std::string::npos);
  EXPECT_NE(result.payload.find("count=1"), std::string::npos);
  EXPECT_NE(result.payload.find("scene=func_tt paths=1"),
            std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_1"}).payload,
            "func_tt:r2/D#1");
  // The path attributes read off the stored report.
  const CommandResult slack =
      shell.Run("get_attribute", {"func_tt:r2/D#1", "slack"});
  ASSERT_TRUE(slack.ok) << slack.message;
  EXPECT_EQ(slack.payload,
            "object=func_tt:r2/D#1 attribute=slack value=9.4");
  const CommandResult startpoint =
      shell.Run("get_attribute", {"func_tt:r2/D#1", "startpoint"});
  ASSERT_TRUE(startpoint.ok) << startpoint.message;
  EXPECT_NE(startpoint.payload.find("value=r1/Q"), std::string::npos);
  const CommandResult group =
      shell.Run("get_attribute", {"func_tt:r2/D#1", "group"});
  ASSERT_TRUE(group.ok) << group.message;
  EXPECT_NE(group.payload.find("value=clk"), std::string::npos);
  const CommandResult points =
      shell.Run("get_attribute", {"func_tt:r2/D#1", "points"});
  ASSERT_TRUE(points.ok) << points.message;
  EXPECT_NE(points.payload.find("value=4"), std::string::npos);
  const CommandResult rank =
      shell.Run("get_attribute", {"func_tt:r2/D#1", "rank"});
  ASSERT_TRUE(rank.ok) << rank.message;
  EXPECT_NE(rank.payload.find("value=1"), std::string::npos);
  // Intrinsic path attributes are read-only.
  const CommandResult read_only =
      shell.Run("set_attribute", {"func_tt:r2/D#1", "slack", "0"});
  ASSERT_FALSE(read_only.ok);
  EXPECT_EQ(read_only.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(read_only.message.find("read-only"), std::string::npos);
}

TEST(GetTimingPaths, DelayTypeMinReturnsHoldPaths) {
  TimingTempDir dir;
  Shell shell;
  BuildTimingPathsDesign(shell, dir);
  const CommandResult result =
      shell.Run("get_timing_paths", {"-delay_type", "min"});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("count=1"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_1"}).payload,
            "func_tt:r2/D#1");
  const CommandResult slack =
      shell.Run("get_attribute", {"func_tt:r2/D#1", "slack"});
  ASSERT_TRUE(slack.ok) << slack.message;
  EXPECT_NE(slack.payload.find("value=0.45"), std::string::npos);
  const CommandResult delay_type =
      shell.Run("get_attribute", {"func_tt:r2/D#1", "delay_type"});
  ASSERT_TRUE(delay_type.ok) << delay_type.message;
  EXPECT_NE(delay_type.payload.find("value=min"), std::string::npos);
}

TEST(GetTimingPaths, FilterSlackLessThanOnTightFixture) {
  TimingTempDir dir;
  Shell shell;
  BuildTimingPathsDesign(shell, dir, kTimingLiberty, kTimingVerilog,
                         kTimingSdcTight);
  // The tight clock violates setup: slack -0.1 ns, so the
  // filter keeps the one path.
  const CommandResult result = shell.Run(
      "get_timing_paths", {"-filter", "slack < 0"});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("count=1"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_1"}).payload,
            "func_tt:r2/D#1");

  // On the clean clock nothing violates, so the same filter
  // yields an empty collection, never an error.
  TimingTempDir clean_dir;
  Shell clean;
  BuildTimingPathsDesign(clean, clean_dir);
  const CommandResult empty = clean.Run(
      "get_timing_paths", {"-filter", "slack < 0"});
  ASSERT_TRUE(empty.ok) << empty.message;
  EXPECT_NE(empty.payload.find("count=0"), std::string::npos);
  EXPECT_EQ(clean.Run("list_collection", {"eos_coll_1"}).payload, "");
}

TEST(GetTimingPaths, ToAndNworstTwoOnTwoPathFixture) {
  TimingTempDir dir;
  Shell shell;
  BuildTimingPathsDesign(shell, dir, kTimingLibertyTwoPath,
                         kTimingVerilogTwoPath, kTimingSdc);
  const CommandResult result = shell.Run(
      "get_timing_paths", {"-to", "r2/D", "-nworst", "2"});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("count=2"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_1"}).payload,
            "func_tt:r2/D#1\nfunc_tt:r2/D#2");
  // Worst first: the slow path through m1/A slacks 9.0 ns.
  const CommandResult slow_slack =
      shell.Run("get_attribute", {"func_tt:r2/D#1", "slack"});
  ASSERT_TRUE(slow_slack.ok) << slow_slack.message;
  EXPECT_NE(slow_slack.payload.find("value=9"), std::string::npos);
}

TEST(GetTimingPaths, GroupSelectionAndUnknownGroup) {
  TimingTempDir dir;
  Shell shell;
  BuildTimingPathsDesign(shell, dir);
  const CommandResult result =
      shell.Run("get_timing_paths", {"-group", "clk"});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("count=1"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_1"}).payload,
            "func_tt:r2/D#1");

  const CommandResult unknown =
      shell.Run("get_timing_paths", {"-group", "nope"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kNotFound);
  EXPECT_NE(unknown.message.find("nope"), std::string::npos);
  EXPECT_NE(unknown.message.find("clk"), std::string::npos);
}

TEST(GetTimingPaths, SceneSelectsOneScenario) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_tt", "func", "tt", "estimate"})
          .ok);
  ASSERT_TRUE(
      shell.Run("create_scenario", {"func_ss", "func", "ss", "estimate"})
          .ok);
  const std::string liberty = dir.Write("cells.lib", kTimingLiberty);
  ASSERT_TRUE(shell.Run("read_liberty", {"tt", liberty}).ok);
  ASSERT_TRUE(shell.Run("read_liberty", {"ss", liberty}).ok);
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kTimingSdc)}).ok);
  const CommandResult one =
      shell.Run("get_timing_paths", {"-scene", "func_ss"});
  ASSERT_TRUE(one.ok) << one.message;
  EXPECT_NE(one.payload.find("count=1"), std::string::npos);
  EXPECT_NE(one.payload.find("scene=func_ss paths=1"),
            std::string::npos);
  EXPECT_EQ(one.payload.find("scene=func_tt"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_1"}).payload,
            "func_ss:r2/D#1");

  const CommandResult both = shell.Run("get_timing_paths", {});
  ASSERT_TRUE(both.ok) << both.message;
  EXPECT_NE(both.payload.find("count=2"), std::string::npos);
  EXPECT_NE(both.payload.find("scene=func_ss paths=1"),
            std::string::npos);
  EXPECT_NE(both.payload.find("scene=func_tt paths=1"),
            std::string::npos);
}

TEST(GetTimingPaths, UnknownSceneEndpointAndFromFailFast) {
  TimingTempDir dir;
  Shell shell;
  // The project design comes first: create_design resets the
  // timing session, so building it after the timing design
  // would wipe the scenarios, Liberty, and SDC.
  // A session clock named "sys" on the clk port, for the
  // -through clock check below.
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(shell.Run("create_clock",
                        {"-period", "10", "-name", "sys", "clk"})
                    .ok);
  BuildTimingPathsDesign(shell, dir);
  const CommandResult scene =
      shell.Run("get_timing_paths", {"-scene", "func_xx"});
  ASSERT_FALSE(scene.ok);
  EXPECT_EQ(scene.diag, Diag::kNotFound);
  EXPECT_NE(scene.message.find("func_xx"), std::string::npos);

  const CommandResult endpoint =
      shell.Run("get_timing_paths", {"-to", "r9/D"});
  ASSERT_FALSE(endpoint.ok);
  EXPECT_EQ(endpoint.diag, Diag::kNotFound);
  EXPECT_NE(endpoint.message.find("r9/D"), std::string::npos);

  const CommandResult from =
      shell.Run("get_timing_paths", {"-from", "nope"});
  ASSERT_FALSE(from.ok);
  EXPECT_EQ(from.diag, Diag::kNotFound);
  EXPECT_NE(from.message.find("nope"), std::string::npos);

  // A clock under -through fails naming it as a clock. The
  // clock must be named differently from any pin: "clk" names
  // the top-level port pin first, so the test clock is "sys".
  const CommandResult through =
      shell.Run("get_timing_paths", {"-through", "sys"});
  ASSERT_FALSE(through.ok);
  EXPECT_EQ(through.diag, Diag::kInvalidArgument);
  EXPECT_NE(through.message.find("sys"), std::string::npos);
  EXPECT_NE(through.message.find("cannot be a -through object"),
            std::string::npos);

  // Bad options fail fast, as with the other commands.
  EXPECT_FALSE(shell.Run("get_timing_paths", {"-bogus"}).ok);
  EXPECT_FALSE(shell.Run("get_timing_paths", {"top"}).ok);
  EXPECT_FALSE(shell.Run("get_timing_paths", {"-nworst", "0"}).ok);
  EXPECT_FALSE(shell.Run("get_timing_paths", {"-max_paths", "0"}).ok);
  EXPECT_FALSE(
      shell.Run("get_timing_paths", {"-delay_type", "ave"}).ok);
}

TEST(GetTimingPaths, EmptyResultIsAnEmptyCollection) {
  // -from names a real object (the primary input d) with no
  // clocked path to any endpoint: an empty collection, never an
  // error.
  TimingTempDir dir;
  Shell shell;
  BuildTimingPathsDesign(shell, dir);
  const CommandResult result =
      shell.Run("get_timing_paths", {"-from", "d"});
  ASSERT_TRUE(result.ok) << result.message;
  EXPECT_NE(result.payload.find("collection=eos_coll_1"),
            std::string::npos);
  EXPECT_NE(result.payload.find("count=0"), std::string::npos);
  EXPECT_EQ(result.payload.find("scene="), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_1"}).payload, "");
}

TEST(GetTimingPaths, CollectionTraversalOverPaths) {
  TimingTempDir dir;
  Shell shell;
  // Mirror first: create_design resets the timing session, so
  // the project design must exist before the timing design
  // is loaded.
  BuildPathMirrorDesign(shell);
  BuildTimingPathsDesign(shell, dir);
  ASSERT_TRUE(shell.Run("get_timing_paths", {}).ok);

  // Every point pin of the path.
  const CommandResult pins = shell.Run(
      "get_pins", {"-of_objects", "eos_coll_1"});
  ASSERT_TRUE(pins.ok) << pins.message;
  EXPECT_NE(pins.payload.find("count=4"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_2"}).payload,
            "r1/Q\nr2/D\nu1/A\nu1/Y");

  // Nets of the path's pins.
  const CommandResult nets = shell.Run(
      "get_nets", {"-of_objects", "eos_coll_1"});
  ASSERT_TRUE(nets.ok) << nets.message;
  EXPECT_NE(nets.payload.find("count=2"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_3"}).payload,
            "n1\nn2");

  // Owning instances of the path's pins.
  const CommandResult cells = shell.Run(
      "get_cells", {"-of_objects", "eos_coll_1"});
  ASSERT_TRUE(cells.ok) << cells.message;
  EXPECT_NE(cells.payload.find("count=3"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_4"}).payload,
            "r1\nr2\nu1");

  // The clock named by the path's group.
  const CommandResult clocks = shell.Run(
      "get_clocks", {"-of_objects", "eos_coll_1"});
  ASSERT_TRUE(clocks.ok) << clocks.message;
  EXPECT_NE(clocks.payload.find("count=1"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_5"}).payload,
            "clk");

  // Ports do not traverse from a path.
  const CommandResult ports_fail = shell.Run(
      "get_ports", {"-of_objects", "eos_coll_1"});
  ASSERT_FALSE(ports_fail.ok);
  EXPECT_EQ(ports_fail.diag, Diag::kInvalidConfiguration);

  // "cell" is not a path attribute.
  const CommandResult unknown_attr =
      shell.Run("get_attribute", {"func_tt:r2/D#1", "cell"});
  ASSERT_FALSE(unknown_attr.ok);
  EXPECT_EQ(unknown_attr.diag, Diag::kInvalidConfiguration);

  // A path is not an SDC target: passing its handle where a
  // design object is needed fails fast naming the reason.
  const CommandResult sdc_fail = shell.Run(
      "create_clock",
      {"-period", "8", "-name", "path_clk", "eos_coll_1"});
  ASSERT_FALSE(sdc_fail.ok);
  EXPECT_EQ(sdc_fail.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(sdc_fail.message.find("no SDC target"), std::string::npos);
}

TEST(GetTimingPaths, CollectionOpsOverPaths) {
  TimingTempDir dir;
  Shell shell;
  // Mirror first: create_design resets the timing session, so
  // the project design must exist before the timing design
  // is loaded.
  BuildPathMirrorDesign(shell);
  BuildTimingPathsDesign(shell, dir, kTimingLibertyTwoPath,
                         kTimingVerilogTwoPath, kTimingSdc);
  ASSERT_TRUE(
      shell.Run("get_timing_paths", {"-to", "r2/D", "-nworst", "2"})
          .ok);

  // Sort by slack, worst first; descending reverses it.
  const CommandResult sorted =
      shell.Run("sort_collection", {"eos_coll_1", "slack"});
  ASSERT_TRUE(sorted.ok) << sorted.message;
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_2"}).payload,
            "func_tt:r2/D#1\nfunc_tt:r2/D#2");
  const CommandResult down = shell.Run(
      "sort_collection", {"eos_coll_1", "slack", "-descending"});
  ASSERT_TRUE(down.ok) << down.message;
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_3"}).payload,
            "func_tt:r2/D#2\nfunc_tt:r2/D#1");

  // Filter by slack keeps only the slow path.
  const CommandResult filtered = shell.Run(
      "filter_collection", {"eos_coll_1", "slack < 9.2"});
  ASSERT_TRUE(filtered.ok) << filtered.message;
  EXPECT_NE(filtered.payload.find("count=1"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_4"}).payload,
            "func_tt:r2/D#1");

  // Index to a singleton, then read its attributes through the
  // handle.
  ASSERT_TRUE(
      shell.Run("index_collection", {"eos_coll_2", "0"}).ok);
  const CommandResult slack =
      shell.Run("get_attribute", {"eos_coll_5", "slack"});
  ASSERT_TRUE(slack.ok) << slack.message;
  EXPECT_NE(slack.payload.find("value=9"), std::string::npos);
  const CommandResult startpoint =
      shell.Run("get_attribute", {"eos_coll_5", "startpoint"});
  ASSERT_TRUE(startpoint.ok) << startpoint.message;
  EXPECT_NE(startpoint.payload.find("value=r1/Q"), std::string::npos);

  // foreach binds the loop variable to the path display name;
  // the attribute is read off that name afterwards.
  std::vector<std::string> seen;
  shell.ctx.eval_script = [&seen](const std::string& var,
                                   const std::string& value,
                                   const std::string& body,
                                   std::string& error) {
    EXPECT_EQ(var, "path");
    seen.push_back(value);
    return true;
  };
  const CommandResult done = shell.Run(
      "foreach_in_collection", {"eos_coll_1", "path", "puts $path"});
  ASSERT_TRUE(done.ok) << done.message;
  EXPECT_EQ(done.payload, "iterations=2");
  ASSERT_EQ(seen.size(), 2u);
  EXPECT_EQ(seen[0], "func_tt:r2/D#1");
  EXPECT_EQ(seen[1], "func_tt:r2/D#2");
  const CommandResult loop_slack =
      shell.Run("get_attribute", {seen[0], "slack"});
  ASSERT_TRUE(loop_slack.ok) << loop_slack.message;
  EXPECT_NE(loop_slack.payload.find("value=9"), std::string::npos);

  // A user attribute round-trips on the path member.
  const CommandResult set = shell.Run(
      "set_attribute", {"func_tt:r2/D#1", "reviewed", "yes"});
  ASSERT_TRUE(set.ok) << set.message;
  EXPECT_EQ(set.payload,
            "object=func_tt:r2/D#1 attribute=reviewed value=yes");
  const CommandResult get = shell.Run(
      "get_attribute", {"func_tt:r2/D#1", "reviewed"});
  ASSERT_TRUE(get.ok) << get.message;
  EXPECT_EQ(get.payload,
            "object=func_tt:r2/D#1 attribute=reviewed value=yes");

  // Restore clears the path collections (and the tag with them).
  const std::string path = "registry_test_timing_paths.eosproj";
  std::remove(path.c_str());
  ASSERT_TRUE(shell.Run("checkpoint", {path}).ok);
  ASSERT_TRUE(shell.Run("restore", {path}).ok);
  EXPECT_EQ(shell.Run("sizeof_collection", {"eos_coll_1"}).diag,
            Diag::kInvalidConfiguration);
  const CommandResult gone = shell.Run(
      "get_attribute", {"func_tt:r2/D#1", "reviewed"});
  ASSERT_FALSE(gone.ok);
  EXPECT_EQ(gone.diag, Diag::kInvalidConfiguration);
  std::remove(path.c_str());
}

TEST(GetTimingPaths, SetupAndHoldMergeKeepsBothDistinct) {
  TimingTempDir dir;
  Shell shell;
  BuildTimingPathsDesign(shell, dir);
  ASSERT_TRUE(shell.Run("get_timing_paths", {}).ok);
  ASSERT_TRUE(
      shell.Run("get_timing_paths", {"-delay_type", "min"}).ok);
  // The two paths share a display name (same scene, endpoint
  // and rank) but differ in kind, so the merge keeps both.
  const CommandResult merged = shell.Run(
      "add_to_collection", {"eos_coll_1", "eos_coll_2"});
  ASSERT_TRUE(merged.ok) << merged.message;
  EXPECT_NE(merged.payload.find("count=2"), std::string::npos);
  EXPECT_EQ(shell.Run("list_collection", {"eos_coll_3"}).payload,
            "func_tt:r2/D#1\nfunc_tt:r2/D#1");
  // Sorted by slack the hold path (0.45 ns) comes first; the
  // singletons prove the two members are the two kinds.
  ASSERT_TRUE(
      shell.Run("sort_collection", {"eos_coll_3", "slack"}).ok);
  ASSERT_TRUE(
      shell.Run("index_collection", {"eos_coll_4", "0"}).ok);
  const CommandResult hold_type =
      shell.Run("get_attribute", {"eos_coll_5", "delay_type"});
  ASSERT_TRUE(hold_type.ok) << hold_type.message;
  EXPECT_NE(hold_type.payload.find("value=min"), std::string::npos);
  const CommandResult hold_slack =
      shell.Run("get_attribute", {"eos_coll_5", "slack"});
  ASSERT_TRUE(hold_slack.ok) << hold_slack.message;
  EXPECT_NE(hold_slack.payload.find("value=0.45"), std::string::npos);
  ASSERT_TRUE(
      shell.Run("index_collection", {"eos_coll_4", "1"}).ok);
  const CommandResult setup_type =
      shell.Run("get_attribute", {"eos_coll_6", "delay_type"});
  ASSERT_TRUE(setup_type.ok) << setup_type.message;
  EXPECT_NE(setup_type.payload.find("value=max"), std::string::npos);
  const CommandResult setup_slack =
      shell.Run("get_attribute", {"eos_coll_6", "slack"});
  ASSERT_TRUE(setup_slack.ok) << setup_slack.message;
  EXPECT_NE(setup_slack.payload.find("value=9.4"), std::string::npos);
}

TEST(ReportBottleneck, ReadsPathsFromCollection) {
  TimingTempDir dir;
  Shell shell;
  // Mirror first: create_design resets the timing session, so
  // the project design must exist before the timing design
  // is loaded.
  BuildPathMirrorDesign(shell);
  BuildTimingPathsDesign(shell, dir, kTimingLiberty, kTimingVerilog,
                         kTimingSdcTight);
  // No run_timing, no capture: without -paths this fails (see
  // RequiresTimingRun). With -paths it ranks from the
  // collection instead.
  ASSERT_TRUE(shell.Run("get_timing_paths", {}).ok);
  const CommandResult report =
      shell.Run("report_bottleneck", {"-paths", "eos_coll_1"});
  ASSERT_TRUE(report.ok) << report.message;
  EXPECT_NE(report.payload.find("scene=all delay_type=max paths=1 "
                                "cells=3 report=bottleneck_report_all"),
            std::string::npos);
  EXPECT_NE(report.payload.find("scene=all rank=1 cell=r1 type=DFF "
                                "paths=1 worst_slack=-0.1"),
            std::string::npos);
  EXPECT_NE(report.payload.find("Ranking from the path collection "
                                "eos_coll_1."),
            std::string::npos);

  // -scene resolves against the collection's scenes.
  const CommandResult scoped = shell.Run(
      "report_bottleneck", {"-paths", "eos_coll_1", "-scene", "func_tt"});
  ASSERT_TRUE(scoped.ok) << scoped.message;
  EXPECT_NE(scoped.payload.find("scene=func_tt"), std::string::npos);
  const CommandResult unknown_scene = shell.Run(
      "report_bottleneck",
      {"-paths", "eos_coll_1", "-scene", "func_xx"});
  ASSERT_FALSE(unknown_scene.ok);
  EXPECT_NE(unknown_scene.message.find("func_xx"), std::string::npos);

  // An unknown handle, or a collection that holds no paths,
  // fails fast.
  const CommandResult unknown_handle =
      shell.Run("report_bottleneck", {"-paths", "eos_coll_99"});
  ASSERT_FALSE(unknown_handle.ok);
  EXPECT_NE(unknown_handle.message.find("eos_coll_99"),
            std::string::npos);
  ASSERT_TRUE(shell.Run("get_cells", {"r1"}).ok);
  const CommandResult wrong_kind = shell.Run(
      "report_bottleneck", {"-paths", "eos_coll_2"});
  ASSERT_FALSE(wrong_kind.ok);
  EXPECT_NE(wrong_kind.message.find("path collection"),
            std::string::npos);
}

// The error taxonomy (error-behavior unit): Diag codes are stable
// strings, DiagFromName reverses them, and FromStatus maps each L0
// ErrorCode 1:1 so Dispatch returns the command's real code.
// Two codes have no command path: kStaleRevision
// (begin_transaction always passes the current revision, so the
// stale path is ledger-unit tested) and kOutOfRange (only the ID
// allocator produces it, foundation/ids). kToolCrash stays
// reserved and unused by any command.
TEST(ErrorTaxonomy, DiagNameStrings) {
  EXPECT_EQ(std::string(DiagName(Diag::kOk)), "ok");
  EXPECT_EQ(std::string(DiagName(Diag::kInvalidCommand)),
            "invalid_command");
  EXPECT_EQ(std::string(DiagName(Diag::kInvalidConfiguration)),
            "invalid_configuration");
  EXPECT_EQ(std::string(DiagName(Diag::kUnsupportedFeature)),
            "unsupported_feature");
  EXPECT_EQ(std::string(DiagName(Diag::kUnclosedDesign)),
            "unclosed_design");
  EXPECT_EQ(std::string(DiagName(Diag::kProofUnknown)),
            "proof_unknown");
  EXPECT_EQ(std::string(DiagName(Diag::kVerifiedPass)),
            "verified_pass");
  EXPECT_EQ(std::string(DiagName(Diag::kToolCrash)), "tool_crash");
  EXPECT_EQ(std::string(DiagName(Diag::kIoError)), "io_error");
  EXPECT_EQ(std::string(DiagName(Diag::kInvalidArgument)),
            "invalid_argument");
  EXPECT_EQ(std::string(DiagName(Diag::kNotFound)), "not_found");
  EXPECT_EQ(std::string(DiagName(Diag::kInvalidState)),
            "invalid_state");
  EXPECT_EQ(std::string(DiagName(Diag::kStaleRevision)),
            "stale_revision");
  EXPECT_EQ(std::string(DiagName(Diag::kOutOfRange)), "out_of_range");
}

TEST(ErrorTaxonomy, DiagFromNameRoundTrips) {
  for (const Diag code :
       {Diag::kOk, Diag::kInvalidCommand, Diag::kInvalidConfiguration,
        Diag::kUnsupportedFeature, Diag::kUnclosedDesign,
        Diag::kProofUnknown, Diag::kVerifiedPass, Diag::kToolCrash,
        Diag::kIoError, Diag::kInvalidArgument, Diag::kNotFound,
        Diag::kInvalidState, Diag::kStaleRevision, Diag::kOutOfRange}) {
    const std::optional<Diag> back = DiagFromName(DiagName(code));
    ASSERT_TRUE(back.has_value()) << DiagName(code);
    EXPECT_EQ(*back, code);
  }
  EXPECT_FALSE(DiagFromName("unknown").has_value());
  EXPECT_FALSE(DiagFromName("").has_value());
  EXPECT_FALSE(DiagFromName("bogus").has_value());
  EXPECT_FALSE(DiagFromName("INVALID_ARGUMENT").has_value());
  EXPECT_FALSE(DiagFromName("invalid-argument").has_value());
}

TEST(ErrorTaxonomy, FromStatusMapsEachCodeThroughDispatch) {
  Shell shell;
  // An unknown name fails with kInvalidCommand naming it.
  const CommandResult unknown = shell.Run("nope");
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kInvalidCommand);
  EXPECT_NE(unknown.message.find("unknown command: eos::nope"),
            std::string::npos);
  // A bad argument count fails with kInvalidArgument and the
  // usage line naming the command.
  const CommandResult bad_count = shell.Run("help", {"a", "b"});
  ASSERT_FALSE(bad_count.ok);
  EXPECT_EQ(bad_count.diag, Diag::kInvalidArgument);
  EXPECT_NE(bad_count.message.find("usage: eos::help"),
            std::string::npos);
  // An unknown waiver name fails with kNotFound naming the
  // existing names (none yet).
  const CommandResult no_waiver = shell.Run("remove_waiver", {"nope"});
  ASSERT_FALSE(no_waiver.ok);
  EXPECT_EQ(no_waiver.diag, Diag::kNotFound);
  EXPECT_NE(no_waiver.message.find("unknown waiver: nope"),
            std::string::npos);
  EXPECT_NE(no_waiver.message.find("(no waivers)"),
            std::string::npos);
  // A second design fails with kInvalidState naming the open one.
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  const CommandResult second = shell.Run("create_design", {"top"});
  ASSERT_FALSE(second.ok);
  EXPECT_EQ(second.diag, Diag::kInvalidState);
  EXPECT_NE(second.message.find("a design is already open: top"),
            std::string::npos);
  // No scenarios yet: a configuration failure.
  Shell timing;
  const CommandResult no_scenarios = timing.Run("run_timing");
  ASSERT_FALSE(no_scenarios.ok);
  EXPECT_EQ(no_scenarios.diag, Diag::kInvalidConfiguration);
  // A scenario but no design source: the unclosed-design
  // diagnostic.
  ASSERT_TRUE(timing.Run(
      "create_scenario", {"func_tt", "func", "tt", "estimate"})
                  .ok);
  const CommandResult no_source = timing.Run("run_timing");
  ASSERT_FALSE(no_source.ok);
  EXPECT_EQ(no_source.diag, Diag::kUnclosedDesign);
  // A missing file fails with kIoError naming the path.
  Shell io;
  const CommandResult missing =
      io.Run("read_verilog", {"/no/such/file.v", "top"});
  ASSERT_FALSE(missing.ok);
  EXPECT_EQ(missing.diag, Diag::kIoError);
  EXPECT_NE(missing.message.find("could not read file: /no/such/file.v"),
            std::string::npos);
  // A sequential design whose shape has no mapped form (the
  // negedge-clock fixture, the $_DFF_N family) fails synth_map
  // with kUnsupportedFeature, naming the shape. (This leg used
  // the sync-reset demo design before the sequential unit;
  // that design maps now, its reset decomposed into a mux
  // cloud at elaboration, so it can no longer produce the
  // code.)
  TimingTempDir dir;
  Shell map;
  const std::string liberty = dir.Write("cells.lib", kSynthMapLiberty);
  ASSERT_TRUE(map.Run("read_verilog",
                      {dir.Write("neg.v", kNegedgeVerilog), "neg_top"})
                  .ok);
  ASSERT_TRUE(map.Run("elaborate").ok);
  const CommandResult sequential =
      map.Run("synth_map", {"-liberty", liberty});
  ASSERT_FALSE(sequential.ok);
  EXPECT_EQ(sequential.diag, Diag::kUnsupportedFeature);
  EXPECT_NE(sequential.message.find("$_DFF_N"), std::string::npos);
}

// The message rules (error-behavior unit): a failure names the
// offending object, the missing input and its supplying command,
// and the recovery when session state was cleared.
TEST(ErrorMessages, NeedDesignNamesTheSupplyingCommand) {
  Shell shell;
  const CommandResult result =
      shell.Run("create_port", {"clk", "in"});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kUnclosedDesign);
  EXPECT_EQ(result.message,
            "no design is open (see eos::create_design)");
}

TEST(ErrorMessages, BuildTimingScenesNamesTheSupplyingCommand) {
  TimingTempDir dir;
  Shell shell;
  // No scenarios yet.
  const CommandResult none = shell.Run("report_timing");
  ASSERT_FALSE(none.ok);
  EXPECT_EQ(none.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(none.message.find("no active scenarios (see "
                              "eos::create_scenario)"),
            std::string::npos);
  // A scenario but no design source.
  ASSERT_TRUE(shell.Run("create_scenario",
                        {"func_tt", "func", "tt", "estimate"})
                    .ok);
  const CommandResult no_source = shell.Run("report_timing");
  ASSERT_FALSE(no_source.ok);
  EXPECT_EQ(no_source.diag, Diag::kUnclosedDesign);
  EXPECT_NE(no_source.message.find("no timing design source: "
                                   "eos::import_odb or eos::read_verilog "
                                   "first"),
            std::string::npos);
  // A source but no SDC.
  ASSERT_TRUE(shell.Run("read_verilog",
                        {dir.Write("top.v", kTimingVerilog), "top"})
                    .ok);
  const CommandResult no_sdc = shell.Run("report_timing");
  ASSERT_FALSE(no_sdc.ok);
  EXPECT_EQ(no_sdc.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(no_sdc.message.find("no SDC: eos::read_sdc first"),
            std::string::npos);
  // SDC but no Liberty for the scene's corner.
  ASSERT_TRUE(shell.Run("read_sdc", {dir.Write("top.sdc", kTimingSdc)})
                    .ok);
  const CommandResult no_liberty = shell.Run("report_timing");
  ASSERT_FALSE(no_liberty.ok);
  EXPECT_EQ(no_liberty.diag, Diag::kInvalidConfiguration);
  EXPECT_NE(no_liberty.message.find(
                "no Liberty for corner tt (scene func_tt): "
                "eos::read_liberty first"),
            std::string::npos);
}

TEST(ErrorMessages, SdcOptionsParseFailuresNameTheCommandAndOption) {
  Shell shell;
  // An unknown option, with the command prefix.
  const CommandResult unknown =
      shell.Run("create_clock", {"-bogus", "1", "clk"});
  ASSERT_FALSE(unknown.ok);
  EXPECT_EQ(unknown.diag, Diag::kInvalidArgument);
  EXPECT_EQ(unknown.message, "create_clock: unknown option: -bogus");
  // An option given twice.
  const CommandResult twice = shell.Run(
      "create_clock", {"-period", "10", "-period", "5", "clk"});
  ASSERT_FALSE(twice.ok);
  EXPECT_EQ(twice.diag, Diag::kInvalidArgument);
  EXPECT_EQ(twice.message,
            "create_clock: option -period given twice");
  // An option with no value.
  const CommandResult missing =
      shell.Run("create_clock", {"-period"});
  ASSERT_FALSE(missing.ok);
  EXPECT_EQ(missing.diag, Diag::kInvalidArgument);
  EXPECT_EQ(missing.message,
            "create_clock: option -period needs 1 value(s)");
  // A value that is not a number, with the value named.
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  const CommandResult not_number =
      shell.Run("create_clock", {"-period", "abc", "clk"});
  ASSERT_FALSE(not_number.ok);
  EXPECT_EQ(not_number.diag, Diag::kInvalidArgument);
  EXPECT_EQ(not_number.message,
            "create_clock: option -period needs a number, got: abc");
}

TEST(ErrorMessages, ExpectCountNamesTheCommand) {
  Shell shell;
  const CommandResult result = shell.Run("create_design", {});
  ASSERT_FALSE(result.ok);
  EXPECT_EQ(result.diag, Diag::kInvalidArgument);
  EXPECT_EQ(result.message, "usage: eos::create_design <name>");
}

TEST(ErrorMessages, ElaborateFailureNamesTheRecovery) {
  // An escaped-identifier top parses (the name as written is
  // "my.top") but is not a plain identifier, so elaboration
  // fails before any pass runs: the session is cleared and the
  // recovery is named.
  TimingTempDir dir;
  Shell shell;
  const std::string path = dir.Write("dotted.v",
                                     "module \\my.top (a, y);\n"
                                     "  input a;\n"
                                     "  output y;\n"
                                     "  assign y = a;\n"
                                     "endmodule\n");
  ASSERT_TRUE(shell.Run("read_verilog", {path, "my.top"}).ok);
  EXPECT_TRUE(shell.ctx.synth.parsed);
  const CommandResult elaborated = shell.Run("elaborate");
  ASSERT_FALSE(elaborated.ok);
  EXPECT_EQ(elaborated.diag, Diag::kInvalidArgument);
  EXPECT_NE(elaborated.message.find(
                "top module name is not a plain identifier: my.top"),
            std::string::npos);
  EXPECT_NE(elaborated.message.find(
                "the synth session was cleared, re-run "
                "eos::read_verilog and eos::elaborate"),
            std::string::npos);
  EXPECT_FALSE(shell.ctx.synth.parsed);
}

TEST(ErrorMessages, LedgerFailuresUseStateCodes) {
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  // Commit and abort with nothing pending.
  const CommandResult no_commit =
      shell.Run("commit_transaction", {"pass"});
  ASSERT_FALSE(no_commit.ok);
  EXPECT_EQ(no_commit.diag, Diag::kInvalidState);
  EXPECT_EQ(no_commit.message, "no transaction is pending");
  const CommandResult no_abort = shell.Run("abort_transaction");
  ASSERT_FALSE(no_abort.ok);
  EXPECT_EQ(no_abort.diag, Diag::kInvalidState);
  EXPECT_EQ(no_abort.message, "no transaction is pending");
  // Begin while one is pending.
  ASSERT_TRUE(shell.Run("begin_transaction", {"place"}).ok);
  const CommandResult twice = shell.Run("begin_transaction", {"again"});
  ASSERT_FALSE(twice.ok);
  EXPECT_EQ(twice.diag, Diag::kInvalidState);
  EXPECT_EQ(twice.message, "a transaction is already pending");
  ASSERT_TRUE(shell.Run("commit_transaction", {"pass"}).ok);
  // A revision that is not a number.
  const CommandResult bad_revision = shell.Run("rollback", {"abc"});
  ASSERT_FALSE(bad_revision.ok);
  EXPECT_EQ(bad_revision.diag, Diag::kInvalidArgument);
  EXPECT_EQ(bad_revision.message, "not a revision: abc");
}

TEST(ErrorMessages, WriteSdcSkippedRowNamesTheReason) {
  TimingTempDir dir;
  Shell shell;
  ASSERT_TRUE(shell.Run("create_design", {"top"}).ok);
  ASSERT_TRUE(shell.Run("create_port", {"clk", "in"}).ok);
  ASSERT_TRUE(shell.Run("bind_clock", {"c1", "clk"}).ok);
  const std::string path = dir.Path("out.sdc");
  const CommandResult written = shell.Run("write_sdc", {path});
  ASSERT_TRUE(written.ok) << written.message;
  EXPECT_EQ(written.payload,
            "sdc=" + path +
                " constraints=0 skipped=1\n"
                "skipped: clock c1 clk (construction record, not an "
                "SDC clock)");
}

}  // namespace
}  // namespace eos::ui
