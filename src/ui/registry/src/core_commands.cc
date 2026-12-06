// registry: the core command set (L6 interface).
//
// Every handler follows the same discipline: validate the argument
// shape first (unsupported options are rejected, never ignored), then
// the session state (an unclosed design is its own diagnostic), then
// run the operation and map its Status onto the diagnostic taxonomy.
#include "eos/ui/registry.h"

#include "eos/analysis/sta.h"
#include "eos/pd/cts.h"
#include "eos/pd/finish.h"
#include "eos/pd/floorplan.h"
#include "eos/pd/place.h"
#include "eos/pd/route.h"
#include "eos/pv/drc.h"
#include "eos/pv/extract.h"
#include "eos/pv/signoff.h"
#include "eos/db/odb.h"
#include "eos/db/waivers.h"
#include "eos/eco/timing_eco.h"
#include "eos/io/gds.h"
#include "eos/io/sdc.h"
#include "odb/db.h"
#include "eos/session/flow.h"
#include "eos/synth/abc.h"
#include "eos/synth/yosys.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <charconv>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <unistd.h>
#include <zlib.h>


namespace eos::ui {
namespace {

using foundation::ErrorCode;
using foundation::ObjectKind;
using foundation::Result;

CommandResult FromStatus(const foundation::Status& status) {
  Diag diag = Diag::kInvalidConfiguration;
  switch (status.code()) {
    case ErrorCode::kOk: diag = Diag::kOk; break;
    case ErrorCode::kInvalidArgument: diag = Diag::kInvalidArgument; break;
    case ErrorCode::kNotFound: diag = Diag::kNotFound; break;
    case ErrorCode::kInvalidState: diag = Diag::kInvalidState; break;
    case ErrorCode::kStaleRevision: diag = Diag::kStaleRevision; break;
    case ErrorCode::kOutOfRange: diag = Diag::kOutOfRange; break;
    case ErrorCode::kIoError: diag = Diag::kIoError; break;
    case ErrorCode::kUnsupported: diag = Diag::kUnsupportedFeature; break;
    case ErrorCode::kInvalidConfiguration:
      diag = Diag::kInvalidConfiguration;
      break;
  }
  return CommandResult::Fail(diag, status.message());
}

// R9/R10: an engine failure names the command that ran it, and a
// failure that clears session state names the recovery.
CommandResult FromStatusContext(const foundation::Status& status,
                                const std::string& prefix,
                                const std::string& suffix = "") {
  const CommandResult failed = FromStatus(status);
  return CommandResult::Fail(failed.diag, prefix + failed.message + suffix);
}

const char kSynthClearedRecovery[] =
    "; the synth session was cleared, re-run eos::read_verilog and "
    "eos::elaborate";

std::optional<CommandResult> NeedDesign(const CommandContext& ctx) {
  if (!ctx.HasDesign()) {
    return CommandResult::Fail(Diag::kUnclosedDesign,
                               "no design is open (see eos::create_design)");
  }
  return std::nullopt;
}

// Nine sites shared one byte-identical guard and message; one helper
// with one wording keeps them that way.
std::optional<CommandResult> NeedTopBlock(const CommandContext& ctx) {
  if (!ctx.timing.odb->has_top_block()) {
    return CommandResult::Fail(
        Diag::kUnclosedDesign,
        "no mapped design: the imported database holds no top block");
  }
  return std::nullopt;
}

// The design fingerprint (Plan Section 12 export-freshness
// rule): the synth record, the timing record, and the live
// database identity (top block, counts, and the placement hash
// over instance name, master, and coordinates, name-sorted).
// Returns the hash and sets *had_design when the session holds
// any design input at all. Empty when the session holds no
// design at all. A floorplan-only or routing-only change moves
// no instance, so it does not flip the fingerprint in v1; a
// place or a new mapping does. Shared by signoff_summary,
// drc_run, and lvs_run: each stores the fingerprint it ran
// against, and signoff_summary flags the stored verdicts
// stale when the current fingerprint differs.
std::string DesignFingerprint(const CommandContext& ctx,
                              bool* had_design) {
  std::string input;
  const auto add_part = [&input](const std::string& part) {
    if (part.empty()) return;
    if (!input.empty()) input += '|';
    input += part;
  };
  add_part(ctx.synth.verilog_path);
  add_part(ctx.synth.top_cell);
  add_part(ctx.synth.mapped_liberty);
  add_part(ctx.synth.mapped_verilog);
  add_part(ctx.synth.opt_verilog);
  add_part(ctx.synth.equiv_verdict);
  add_part(ctx.timing.verilog_path);
  add_part(ctx.timing.top_cell);
  add_part(ctx.timing.sdc_path);
  add_part(ctx.timing.spef_path);
  for (const auto& entry : ctx.timing.sdc_pin_map) {
    add_part("pin_map:" + entry.first + "=" + entry.second);
  }
  for (const auto& entry : ctx.timing.liberty_by_corner) {
    add_part(entry.first + "=" + entry.second);
  }
  if (ctx.timing.odb.has_value()) {
    const db::OdbDatabase& odb = *ctx.timing.odb;
    add_part("odb:" + odb.TopBlockName());
    add_part("instances:" + std::to_string(odb.InstanceCount()));
    add_part("nets:" + std::to_string(odb.NetCount()));
    std::vector<db::OdbInstanceInfo> instances = odb.Instances();
    std::sort(instances.begin(), instances.end(),
              [](const db::OdbInstanceInfo& a,
                 const db::OdbInstanceInfo& b) {
                return a.name < b.name;
              });
    std::string placement;
    for (const db::OdbInstanceInfo& inst : instances) {
      placement += inst.name + "," + inst.master + "," +
                   std::to_string(inst.x) + "," +
                   std::to_string(inst.y) + ";";
    }
    add_part("placement:" + pv::FingerprintHash(placement));
  }
  if (had_design != nullptr) {
    *had_design = !input.empty();
  }
  return pv::FingerprintHash(input.empty() ? "none" : input);
}

std::optional<CommandResult> ExpectCount(
    const std::vector<std::string>& args, std::size_t count,
    const std::string& usage) {
  if (args.size() != count) {
    return CommandResult::Fail(Diag::kInvalidArgument,
                               "usage: eos::" + usage);
  }
  return std::nullopt;
}

// CPU seconds since a std::clock reading, for the compile-CPU
// record (Immediate unit 9): the process CPU time the synthesis
// commands took, not wall time.
double CpuSecondsSince(std::clock_t start) {
  return static_cast<double>(std::clock() - start) /
         static_cast<double>(CLOCKS_PER_SEC);
}

// Collateral reads fail fast: a path that cannot be opened is an
// error here, not a deferred surprise at run_timing time. The
// commands below only recorded the path string, so a missing file
// reported success and the failure surfaced one command later.
std::optional<CommandResult> CheckReadable(const std::string& path) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec)) {
    return CommandResult::Fail(Diag::kIoError,
                               "could not read file: " + path);
  }
  std::ifstream in(path);
  if (!in) {
    return CommandResult::Fail(Diag::kIoError,
                               "could not read file: " + path);
  }
  return std::nullopt;
}

bool ParseU64(const std::string& token, std::uint64_t& out) {
  const char* first = token.data();
  const char* last = first + token.size();
  const auto result = std::from_chars(first, last, out);
  return result.ec == std::errc() && result.ptr == last;
}

// Glob match for eos::help patterns: '*' matches any run of
// characters, '?' matches exactly one character. Case-sensitive,
// like the exact command lookup.
bool GlobMatches(const std::string& pattern, const std::string& name) {
  std::size_t p = 0;
  std::size_t n = 0;
  std::size_t star_p = std::string::npos;
  std::size_t star_n = 0;
  while (n < name.size()) {
    if (p < pattern.size() &&
        (pattern[p] == '?' || pattern[p] == name[n])) {
      ++p;
      ++n;
    } else if (p < pattern.size() && pattern[p] == '*') {
      star_p = p++;
      star_n = n;
    } else if (star_p != std::string::npos) {
      p = star_p + 1;
      n = ++star_n;
    } else {
      return false;
    }
  }
  while (p < pattern.size() && pattern[p] == '*') ++p;
  return p == pattern.size();
}

// Database-unit coordinates may be negative (a die area need not
// start at the origin), so floorplan areas parse as signed ints,
// unlike the unsigned counts ParseU64 serves elsewhere.
bool ParseCoord(const std::string& token, int& out) {
  const char* first = token.data();
  const char* last = first + token.size();
  const auto result = std::from_chars(first, last, out);
  return result.ec == std::errc() && result.ptr == last;
}

std::optional<session::ProofStatus> ParseProof(const std::string& word) {
  if (word == "pass") return session::ProofStatus::kPass;
  if (word == "fail") return session::ProofStatus::kFail;
  if (word == "unknown") return session::ProofStatus::kUnknown;
  return std::nullopt;
}

const char* ProofWord(session::ProofStatus proof) {
  switch (proof) {
    case session::ProofStatus::kPass: return "pass";
    case session::ProofStatus::kFail: return "fail";
    case session::ProofStatus::kUnknown: return "unknown";
  }
  return "unknown";
}

const char* StatusWord(db::BindingStatus status) {
  switch (status) {
    case db::BindingStatus::kBound: return "bound";
    case db::BindingStatus::kUnresolved: return "unresolved";
    case db::BindingStatus::kEmpty: return "empty";
  }
  return "unresolved";
}

const char* ConstraintKindWord(db::ConstraintKind kind) {
  switch (kind) {
    case db::ConstraintKind::kClock: return "clock";
    case db::ConstraintKind::kInputDelay: return "input_delay";
    case db::ConstraintKind::kOutputDelay: return "output_delay";
    case db::ConstraintKind::kFalsePath: return "false_path";
    case db::ConstraintKind::kMulticyclePath: return "multicycle";
    case db::ConstraintKind::kMaxDelay: return "max_delay";
    case db::ConstraintKind::kMinDelay: return "min_delay";
    case db::ConstraintKind::kCaseAnalysis: return "case_analysis";
    case db::ConstraintKind::kClockGatingCheck: return "clock_gating_check";
    case db::ConstraintKind::kDataCheck: return "data_check";
    case db::ConstraintKind::kMinPulseWidth: return "min_pulse_width";
    case db::ConstraintKind::kSense: return "sense";
    case db::ConstraintKind::kIdealNetwork: return "ideal_network";
    case db::ConstraintKind::kIdealLatency: return "ideal_latency";
    case db::ConstraintKind::kIdealTransition: return "ideal_transition";
    case db::ConstraintKind::kGroupPath: return "group_path";
    case db::ConstraintKind::kMaxTimeBorrow: return "max_time_borrow";
    case db::ConstraintKind::kGeneratedClock: return "generated_clock";
  }
  return "clock";
}

std::optional<db::ConstraintKind> ParseConstraintKind(
    const std::string& word) {
  if (word == "clock") return db::ConstraintKind::kClock;
  if (word == "input_delay") return db::ConstraintKind::kInputDelay;
  if (word == "output_delay") return db::ConstraintKind::kOutputDelay;
  if (word == "false_path") return db::ConstraintKind::kFalsePath;
  if (word == "multicycle") return db::ConstraintKind::kMulticyclePath;
  if (word == "max_delay") return db::ConstraintKind::kMaxDelay;
  if (word == "min_delay") return db::ConstraintKind::kMinDelay;
  if (word == "case_analysis") return db::ConstraintKind::kCaseAnalysis;
  if (word == "clock_gating_check") {
    return db::ConstraintKind::kClockGatingCheck;
  }
  if (word == "data_check") return db::ConstraintKind::kDataCheck;
  if (word == "min_pulse_width") return db::ConstraintKind::kMinPulseWidth;
  if (word == "sense") return db::ConstraintKind::kSense;
  if (word == "ideal_network") return db::ConstraintKind::kIdealNetwork;
  if (word == "ideal_latency") return db::ConstraintKind::kIdealLatency;
  if (word == "ideal_transition") {
    return db::ConstraintKind::kIdealTransition;
  }
  if (word == "group_path") return db::ConstraintKind::kGroupPath;
  if (word == "max_time_borrow") return db::ConstraintKind::kMaxTimeBorrow;
  if (word == "generated_clock") return db::ConstraintKind::kGeneratedClock;
  return std::nullopt;
}

std::optional<ObjectKind> ParseObjectKind(const std::string& word) {
  if (word == "cell") return ObjectKind::kCell;
  if (word == "instance") return ObjectKind::kInstance;
  if (word == "net") return ObjectKind::kNet;
  if (word == "port") return ObjectKind::kPort;
  if (word == "pin") return ObjectKind::kPin;
  return std::nullopt;
}

// Anchored glob: '*' matches any run (including empty), '?' exactly
// one character, '\' escapes the next character.
bool GlobMatch(const std::string& pattern, const std::string& name) {
  std::size_t p = 0;
  std::size_t n = 0;
  std::size_t star_p = std::string::npos;
  std::size_t star_n = 0;
  while (n < name.size()) {
    if (p < pattern.size() && pattern[p] == '*') {
      star_p = p++;
      star_n = n;
      continue;
    }
    bool matched = false;
    if (p < pattern.size()) {
      if (pattern[p] == '\\' && p + 1 < pattern.size()) {
        matched = pattern[p + 1] == name[n];
        if (matched) p += 2;
      } else if (pattern[p] == '?') {
        matched = true;
        p += 1;
      } else {
        matched = pattern[p] == name[n];
        if (matched) p += 1;
      }
    }
    if (matched) {
      n += 1;
      continue;
    }
    if (star_p != std::string::npos) {
      p = star_p + 1;
      n = ++star_n;
      continue;
    }
    return false;
  }
  while (p < pattern.size() && pattern[p] == '*') {
    p += 1;
  }
  return p == pattern.size();
}

// Enumerates a design's objects of one kind by walking the per-kind
// ID space (IDs are dense per kind, and the design is append-only).
std::vector<ObjectId> EnumerateKind(const db::Design& design,
                                    ObjectKind kind) {
  std::vector<ObjectId> out;
  const std::uint32_t next = design.allocator().next_index(kind);
  for (std::uint32_t i = 1; i < next; ++i) {
    const ObjectId id = ObjectId::Make(kind, i);
    if (design.Exists(id)) {
      out.push_back(id);
    }
  }
  return out;
}

std::string IdStr(ObjectId id) { return std::to_string(id.raw()); }

void ResetProject(CommandContext& ctx) {
  ctx.project.Reset();
  ctx.collections.clear();
  ctx.next_collection = 1;
  ctx.user_attributes.clear();
  ctx.timing = CommandContext::TimingSession();
  ctx.synth = CommandContext::SynthSession();
  ctx.place = CommandContext::PlaceSession();
  ctx.cts = CommandContext::CtsSession();
  ctx.route = CommandContext::RouteSession();
  ctx.extract = CommandContext::ExtractSession();
  ctx.finish = CommandContext::FinishSession();
  ctx.gds = CommandContext::GdsSession();
  ctx.eco = CommandContext::EcoSession();
  ctx.signoff = CommandContext::SignoffSession();
  ctx.drc = CommandContext::DrcSession();
  ctx.lvs = CommandContext::LvsSession();
  ctx.wire_rc_overrides.clear();
  ctx.engine_log_lines.clear();
}

// Drains the engine's captured log output into the context's
// engine_log_lines, so the GUI log window can show it on its
// next refresh. The drain is the registry's only contact with
// the capture buffer: a command that touches the engine calls
// this once when it finishes, success or failure, so the log
// window shows the engine's own lines for the command just
// run, in order. The field is capped at 2000 lines, the oldest
// dropping, matching the facade's cap. The drain is static, so
// it is safe to call after the command's engine scope has
// closed; it constructs no engine and never initializes Yosys
// on its own.
void AppendEngineLog(CommandContext& ctx) {
  const std::string drained = synth::YosysEngine::TakeLog();
  if (drained.empty()) return;
  std::size_t start = 0;
  while (start < drained.size()) {
    const std::size_t newline = drained.find('\n', start);
    const std::string line =
        newline == std::string::npos
            ? drained.substr(start)
            : drained.substr(start, newline - start);
    if (!line.empty()) {
      ctx.engine_log_lines.push_back(line);
      while (ctx.engine_log_lines.size() > 2000) {
        ctx.engine_log_lines.erase(ctx.engine_log_lines.begin());
      }
    }
    if (newline == std::string::npos) break;
    start = newline + 1;
  }
}

// A scratch path for a synthesis bridge file: the elaborated
// netlist Yosys hands ABC (BLIF), and the optimized netlist ABC
// hands back (Verilog). The optimized file is session state
// (the synth session records its path); the bridge file is
// deleted by its caller once ABC has read it. The process id is
// part of the name: a bare per-process counter collides across
// processes sharing /tmp, so two shells (or a test binary and a
// shell) would otherwise read each other's bridge files.
std::string SynthTempPath(const std::string& stem,
                          const std::string& extension) {
  static std::atomic<unsigned long> counter{0};
  return (std::filesystem::temp_directory_path() /
          ("eos_synth_" + stem + "_" +
           std::to_string(static_cast<long long>(::getpid())) + "_" +
           std::to_string(counter.fetch_add(1)) + extension))
      .string();
}

// Counts the mapped cells of one ABC mapped Verilog file: each
// gate line starts with its cell name, so a line whose first
// token is a genlib cell counts once for that cell. Shared by
// synth_map and synth_opt so the two commands never disagree
// about what a mapped netlist holds.
void ScanMappedCells(const std::string& path,
                     const std::set<std::string>& cell_set,
                     std::map<std::string, int>* by_type, int* total) {
  by_type->clear();
  *total = 0;
  std::ifstream in(path);
  std::string line;
  while (std::getline(in, line)) {
    const std::size_t first = line.find_first_not_of(" \t");
    if (first == std::string::npos) continue;
    const std::size_t end = line.find_first_of(" \t", first);
    const std::string token =
        line.substr(first, end == std::string::npos ? std::string::npos
                                                    : end - first);
    if (cell_set.count(token) == 0) continue;
    ++(*by_type)[token];
    ++(*total);
  }
}

std::string CellTypesText(const std::map<std::string, int>& by_type) {
  std::string types;
  for (const auto& entry : by_type) {
    if (!types.empty()) types += ",";
    types += entry.first + ":" + std::to_string(entry.second);
  }
  return types;
}

// Mapped-netlist reader and DEF writer (unit F0, synth-to-PD
// bridge; the Yosys format and the in-reader flattening are
// the mapped-netlist bridge unit ahead of F5).
//
// The bridge turns the mapped Verilog synth_map wrote into a
// DEF file the ODB facade can read back, so a design
// synthesized in-session can reach floorplan without an ORFS
// run. Two writer formats are accepted, because synth_map has
// two mapping paths. The combinational path writes ABC's
// mapped Verilog format (see ioWriteVerilog.c in the imported
// ABC tree): flat, one module, // comments, one gate per line.
// The sequential path (PR 141) writes Yosys's Verilog backend
// format: a /* */ header comment, one module per leaf with the
// top last, ranged declarations with each port declared twice
// (once as a port, once as a wire), multi-line named-port
// instantiations, bit-select and part-select connections, and
// assign statements (aliases, per-bit concatenations, and
// constants). The reader parses every module in the file and
// flattens rooted at the session top into the flat netlist
// below: a submodule instance contributes its gates under
// hierarchy-path instance names (u_acc/_659_), its port bits
// map onto the parent nets its connection expressions name,
// and its internal wires become path-prefixed nets (u_acc/w).
// Modules the top never instantiates are ignored: the backend
// dumps every module in the design, so presence in the file is
// not membership in the design. Assigns resolve per scalar bit
// as net aliases; each alias group takes one canonical name (a
// top port's name first, then the name written at a connection,
// then the first assign left side that formed the group). A
// constant assign records the bit's value instead of an alias:
// a constant net feeding a gate pin or a top output is refused
// (tie constants off in the RTL), and a constant feeding
// nothing is dropped with its wire. No tie cells are ever
// invented here: inserting cells is a mapping decision, not a
// reading one. The reader stays deliberately narrow within
// this grammar and fails fast naming the line of anything
// else, so a netlist from another writer can never be misread
// as a mapped design. Known limits, stated here rather than
// hidden: ABC drops feedthrough outputs from the module port
// list (a design whose output is driven straight by an input
// loses that pin here), and a gate line carrying a twin node's
// second output surfaces as a duplicate pin and is rejected at
// the LEF check. A gate must have exactly one output pin in
// the LEF, so multi-output cells are rejected the same way.
struct MappedGate {
  std::string cell;
  std::string instance;
  // (pin, net) in written order; which pin is the output is
  // decided by the LEF check, not by position.
  std::vector<std::pair<std::string, std::string>> pins;
};

struct MappedNetlist {
  std::string top;
  std::vector<std::string> inputs;
  std::vector<std::string> outputs;
  // Internal nets, in wire-declaration order.
  std::vector<std::string> wires;
  std::vector<MappedGate> gates;
  // Submodule output port bits to their flat nets (SDC
  // pin-resolution unit): the key in SDC spelling
  // (<instance path>/<port>, or <instance path>/<port>[<bit>]
  // for a ranged port), the value the canonical flat net name.
  // The flattener records it (it knows both spellings); the
  // driver completion beside WriteMappedDef turns nets into
  // driver pins. Empty for a flat input, which has no module
  // instances by construction.
  std::map<std::string, std::string> port_pin_nets;
};

struct VerilogToken {
  std::string text;
  int line = 1;
};

Result<std::vector<VerilogToken>> TokenizeVerilog(
    const std::string& text, const std::string& path) {
  std::vector<VerilogToken> tokens;
  std::size_t i = 0;
  int line = 1;
  auto fail = [&](const std::string& message) {
    return Status::Error(
        ErrorCode::kInvalidArgument,
        "mapped Verilog " + path + " line " + std::to_string(line) +
            ": " + message);
  };
  while (i < text.size()) {
    const char c = text[i];
    if (c == '\n') {
      ++line;
      ++i;
      continue;
    }
    if (c == ' ' || c == '\t' || c == '\r') {
      ++i;
      continue;
    }
    if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') {
      while (i < text.size() && text[i] != '\n') ++i;
      continue;
    }
    if (c == '/' && i + 1 < text.size() && text[i + 1] == '*') {
      // Block comment (the Yosys backend's file header is
      // one). Newlines inside it still count, so the line
      // numbers in error messages stay true.
      const int start_line = line;
      i += 2;
      bool closed = false;
      while (i < text.size()) {
        if (text[i] == '*' && i + 1 < text.size() &&
            text[i + 1] == '/') {
          i += 2;
          closed = true;
          break;
        }
        if (text[i] == '\n') ++line;
        ++i;
      }
      if (!closed) {
        return Status::Error(
            ErrorCode::kInvalidArgument,
            "mapped Verilog " + path + " line " +
                std::to_string(start_line) +
                ": unterminated block comment");
      }
      continue;
    }
    if (c == '\\') {
      // Verilog escaped identifier: a backslash plus every
      // character up to whitespace. ABC writes exactly this form
      // for names holding characters outside [A-Za-z0-9_], and
      // for names starting with a digit; the raw name is the
      // token text.
      const std::size_t start = i + 1;
      std::size_t end = start;
      while (end < text.size() && text[end] != ' ' &&
             text[end] != '\t' && text[end] != '\r' &&
             text[end] != '\n') {
        ++end;
      }
      if (end == start) return fail("stray backslash");
      tokens.push_back({text.substr(start, end - start), line});
      i = end;
      continue;
    }
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' ||
        c == '$') {
      const std::size_t start = i;
      while (i < text.size() &&
             ((text[i] >= 'a' && text[i] <= 'z') ||
              (text[i] >= 'A' && text[i] <= 'Z') ||
              (text[i] >= '0' && text[i] <= '9') || text[i] == '_' ||
              text[i] == '$')) {
        ++i;
      }
      tokens.push_back({text.substr(start, i - start), line});
      continue;
    }
    if (c >= '0' && c <= '9') {
      const std::size_t start = i;
      while (i < text.size() &&
             ((text[i] >= '0' && text[i] <= '9') || text[i] == '\'' ||
              (text[i] >= 'a' && text[i] <= 'z') ||
              (text[i] >= 'A' && text[i] <= 'Z'))) {
        ++i;
      }
      tokens.push_back({text.substr(start, i - start), line});
      continue;
    }
    if (c == '(' || c == ')' || c == ',' || c == ';' || c == '.' ||
        c == '=' || c == '[' || c == ']' || c == '{' || c == '}' ||
        c == ':') {
      tokens.push_back({std::string(1, c), line});
      ++i;
      continue;
    }
    return fail(std::string("unexpected character '") + c + "'");
  }
  return tokens;
}

// One scalar bit of a declared net in one module: the
// declaration's base name and the bit's index within the
// declared range (0 for a scalar name).
struct BridgeBitRef {
  std::string name;
  int index = 0;
};

// One bit of a connection expression: either a net bit of the
// enclosing module or one constant bit.
struct BridgeExprBit {
  bool constant = false;
  bool value = false;
  BridgeBitRef net;
};

// A connection expression as its bits in written order (most
// significant first: the order Verilog pairs the two sides of
// an assign and the bits of a bus connection).
using BridgeExpr = std::vector<BridgeExprBit>;

// A connection expression as written, before the module's
// declarations are all known: a name with an optional select,
// a sized constant, or a concatenation of expressions.
struct BridgeExprNode {
  enum class Kind { kName, kConstant, kConcat };
  Kind kind = Kind::kName;
  std::string name;
  int select = 0;  // 0 none, 1 bit-select, 2 part-select.
  int a = 0;
  int b = 0;
  std::vector<bool> const_bits;  // kConstant, written order.
  std::vector<BridgeExprNode> parts;  // kConcat.
};

struct BridgeDecl {
  int direction = 0;  // -1 input, 1 output, 0 wire only.
  bool ranged = false;
  int first = 0;   // Range bounds as written; a scalar name
  int second = 0;  // has ranged false and first == second == 0.
};

struct BridgeRawInstance {
  bool is_module = false;
  std::string type;
  std::string instance;
  int line = 0;
  std::vector<std::pair<std::string, BridgeExprNode>> pins;
};

struct BridgeRawAssign {
  BridgeExprNode lhs;
  BridgeExprNode rhs;
  int line = 0;
};

struct BridgeInstance {
  bool is_module = false;
  std::string type;
  std::string instance;
  int line = 0;
  std::vector<std::pair<std::string, BridgeExpr>> pins;
};

struct BridgeAssign {
  BridgeExpr lhs;  // Net bits only; the parser refuses more.
  BridgeExpr rhs;
  int line = 0;
};

struct BridgeModule {
  std::string name;
  std::map<std::string, BridgeDecl> decls;
  std::vector<std::string> decl_order;
  std::vector<BridgeRawInstance> raw_instances;
  std::vector<BridgeRawAssign> raw_assigns;
  // Filled by the expansion pass once every declaration of
  // the module is known.
  std::vector<BridgeInstance> instances;
  std::vector<BridgeAssign> assigns;
};

// The bit indices of one declaration in written order (the
// order a whole-bus connection or assign pairs them).
std::vector<int> BridgeDeclBits(const BridgeDecl& decl) {
  std::vector<int> bits;
  if (!decl.ranged) {
    bits.push_back(0);
    return bits;
  }
  const int step = decl.first <= decl.second ? 1 : -1;
  for (int i = decl.first;; i += step) {
    bits.push_back(i);
    if (i == decl.second) break;
  }
  return bits;
}

bool BridgeDeclHasBit(const BridgeDecl& decl, int index) {
  if (!decl.ranged) return index == 0;
  const int lo = std::min(decl.first, decl.second);
  const int hi = std::max(decl.first, decl.second);
  return index >= lo && index <= hi;
}

// Parses the modules of one mapped Verilog file (either
// writer format), validates every net reference against its
// module's declarations, expands every connection expression
// to scalar bits, and refuses instantiation cycles. The
// flattener below consumes the result.
class BridgeParser {
 public:
  BridgeParser(const std::vector<VerilogToken>& tokens,
               const std::string& path,
               const std::set<std::string>& cell_set)
      : tokens_(tokens), path_(path), cell_set_(cell_set) {
    // A statement whose first token names a module anywhere
    // in the file is a submodule instantiation, so collect
    // the module names before parsing any body: the top
    // module is written last, and a cycle's first module
    // names one not yet parsed.
    for (std::size_t i = 0; i + 1 < tokens_.size(); ++i) {
      if (tokens_[i].text == "module") {
        module_names_.insert(tokens_[i + 1].text);
      }
    }
  }

  Result<std::map<std::string, BridgeModule>> Parse() {
    std::map<std::string, BridgeModule> modules;
    while (!AtEnd()) {
      if (Peek().text != "module") {
        return FailAt(Peek(), "expected 'module', found '" +
                                  Peek().text + "'");
      }
      BridgeModule module;
      if (auto bad = ParseModule(&module)) return *bad;
      const std::string name = module.name;
      if (!modules.emplace(name, std::move(module)).second) {
        return Status::Error(ErrorCode::kInvalidArgument,
                             "mapped Verilog " + path_ +
                                 ": duplicate module '" + name + "'");
      }
    }
    if (modules.empty()) {
      return Status::Error(ErrorCode::kInvalidArgument,
                           "mapped Verilog " + path_ + ": no modules");
    }
    for (auto& entry : modules) {
      if (auto bad = ExpandModule(&entry.second)) return *bad;
    }
    if (auto bad = CheckCycles(modules)) return *bad;
    return modules;
  }

 private:
  bool AtEnd() const { return pos_ >= tokens_.size(); }
  const VerilogToken& Peek() const { return tokens_[pos_]; }

  Status FailAt(const VerilogToken& token,
                const std::string& message) const {
    return Status::Error(ErrorCode::kInvalidArgument,
                         "mapped Verilog " + path_ + " line " +
                             std::to_string(token.line) + ": " +
                             message);
  }

  std::optional<Status> Expect(const std::string& text) {
    if (AtEnd() || Peek().text != text) {
      const std::string got =
          AtEnd() ? std::string("end of file") : Peek().text;
      const int line = AtEnd() ? 0 : Peek().line;
      return Status::Error(
          ErrorCode::kInvalidArgument,
          "mapped Verilog " + path_ +
              (line > 0 ? " line " + std::to_string(line) : "") +
              ": expected '" + text + "', found '" + got + "'");
    }
    ++pos_;
    return std::nullopt;
  }

  // An index or constant size: a token of decimal digits.
  std::optional<Status> ParseIndex(const VerilogToken& token,
                                   int* out) {
    if (token.text.empty()) {
      return FailAt(token, "expected a number");
    }
    for (const char c : token.text) {
      if (c < '0' || c > '9') {
        return FailAt(token, "expected a number, found '" +
                                 token.text + "'");
      }
    }
    try {
      *out = std::stoi(token.text);
    } catch (const std::exception&) {
      return FailAt(token, "number out of range: '" + token.text +
                               "'");
    }
    return std::nullopt;
  }

  // A sized constant token (8'h00, 1'b0, 1024'h...): expands
  // to its bits in written order, truncated or zero-extended
  // on the left to the stated size, as Verilog reads it.
  std::optional<Status> ParseConstant(const VerilogToken& token,
                                      BridgeExprNode* out) {
    const std::string& text = token.text;
    const std::size_t tick = text.find('\'');
    if (tick == std::string::npos || tick + 2 >= text.size()) {
      return FailAt(token, "malformed constant '" + text + "'");
    }
    int size = 0;
    if (auto bad = ParseIndex(
            VerilogToken{text.substr(0, tick), token.line}, &size)) {
      return *bad;
    }
    if (size <= 0) {
      return FailAt(token, "constant '" + text + "' has no size");
    }
    const char base = text[tick + 1];
    const std::string digits = text.substr(tick + 2);
    std::vector<bool> bits;
    if (base == 'b' || base == 'B') {
      for (const char c : digits) {
        if (c == '0' || c == '1') {
          bits.push_back(c == '1');
        } else if (c == '_') {
          continue;
        } else {
          return FailAt(token, "constant '" + text +
                                   "' holds a non-binary digit");
        }
      }
    } else if (base == 'h' || base == 'H') {
      for (const char c : digits) {
        if (c == '_') continue;
        int value = 0;
        if (c >= '0' && c <= '9') {
          value = c - '0';
        } else if (c >= 'a' && c <= 'f') {
          value = c - 'a' + 10;
        } else if (c >= 'A' && c <= 'F') {
          value = c - 'A' + 10;
        } else {
          return FailAt(token, "constant '" + text +
                                   "' holds a non-hex digit");
        }
        for (int k = 3; k >= 0; --k) {
          bits.push_back(((value >> k) & 1) != 0);
        }
      }
    } else if (base == 'o' || base == 'O') {
      for (const char c : digits) {
        if (c == '_') continue;
        if (c < '0' || c > '7') {
          return FailAt(token, "constant '" + text +
                                   "' holds a non-octal digit");
        }
        const int value = c - '0';
        for (int k = 2; k >= 0; --k) {
          bits.push_back(((value >> k) & 1) != 0);
        }
      }
    } else if (base == 'd' || base == 'D') {
      long long value = 0;
      bool any = false;
      for (const char c : digits) {
        if (c == '_') continue;
        if (c < '0' || c > '9') {
          return FailAt(token, "constant '" + text +
                                   "' holds a non-decimal digit");
        }
        value = value * 10 + (c - '0');
        any = true;
        if (value > (1LL << 40)) {
          return FailAt(token, "constant '" + text + "' is too large");
        }
      }
      if (!any) {
        return FailAt(token, "malformed constant '" + text + "'");
      }
      for (int k = 39; k >= 0; --k) {
        bits.push_back(((value >> k) & 1LL) != 0);
      }
    } else {
      return FailAt(token, "constant '" + text +
                               "' has an unsupported base '" +
                               std::string(1, base) + "'");
    }
    if (bits.empty()) {
      return FailAt(token, "malformed constant '" + text + "'");
    }
    if (static_cast<int>(bits.size()) > size) {
      bits.erase(bits.begin(),
                 bits.begin() + (bits.size() - size));
    }
    while (static_cast<int>(bits.size()) < size) {
      bits.insert(bits.begin(), false);
    }
    out->kind = BridgeExprNode::Kind::kConstant;
    out->const_bits = bits;
    return std::nullopt;
  }

  std::optional<Status> ParseExpr(BridgeExprNode* out) {
    if (AtEnd()) {
      return Status::Error(ErrorCode::kInvalidArgument,
                           "mapped Verilog " + path_ +
                               ": unterminated expression");
    }
    const VerilogToken& token = Peek();
    if (token.text == "{") {
      ++pos_;
      out->kind = BridgeExprNode::Kind::kConcat;
      while (true) {
        BridgeExprNode part;
        if (auto bad = ParseExpr(&part)) return *bad;
        out->parts.push_back(std::move(part));
        if (AtEnd()) {
          return Status::Error(ErrorCode::kInvalidArgument,
                               "mapped Verilog " + path_ +
                                   ": unterminated concatenation");
        }
        if (Peek().text == ",") {
          ++pos_;
          continue;
        }
        if (Peek().text == "}") {
          ++pos_;
          return std::nullopt;
        }
        return FailAt(Peek(), "expected ',' or '}' in concatenation");
      }
    }
    if (token.text.find('\'') != std::string::npos) {
      ++pos_;
      return ParseConstant(token, out);
    }
    if (token.text == "(" || token.text == ")" || token.text == "," ||
        token.text == ";" || token.text == "." || token.text == "=" ||
        token.text == "[" || token.text == "]" || token.text == "}" ||
        token.text == ":") {
      return FailAt(token, "expected a net name, a constant, or "
                           "'{' in a connection");
    }
    out->kind = BridgeExprNode::Kind::kName;
    out->name = token.text;
    ++pos_;
    if (!AtEnd() && Peek().text == "[") {
      ++pos_;
      if (AtEnd()) {
        return Status::Error(ErrorCode::kInvalidArgument,
                             "mapped Verilog " + path_ +
                                 ": unterminated select");
      }
      if (auto bad = ParseIndex(Peek(), &out->a)) return *bad;
      ++pos_;
      if (!AtEnd() && Peek().text == ":") {
        ++pos_;
        if (AtEnd()) {
          return Status::Error(ErrorCode::kInvalidArgument,
                               "mapped Verilog " + path_ +
                                   ": unterminated select");
        }
        if (auto bad = ParseIndex(Peek(), &out->b)) return *bad;
        ++pos_;
        out->select = 2;
      } else {
        out->select = 1;
      }
      if (auto bad = Expect("]")) return *bad;
    }
    return std::nullopt;
  }

  std::optional<Status> ParseDeclaration(BridgeModule* module) {
    const VerilogToken& kind_token = Peek();
    const int direction = kind_token.text == "input"    ? -1
                          : kind_token.text == "output" ? 1
                                                        : 0;
    ++pos_;
    bool ranged = false;
    int first = 0;
    int second = 0;
    if (!AtEnd() && Peek().text == "[") {
      ++pos_;
      if (AtEnd()) {
        return Status::Error(ErrorCode::kInvalidArgument,
                             "mapped Verilog " + path_ +
                                 ": unterminated range");
      }
      if (auto bad = ParseIndex(Peek(), &first)) return *bad;
      ++pos_;
      if (auto bad = Expect(":")) return *bad;
      if (AtEnd()) {
        return Status::Error(ErrorCode::kInvalidArgument,
                             "mapped Verilog " + path_ +
                                 ": unterminated range");
      }
      if (auto bad = ParseIndex(Peek(), &second)) return *bad;
      ++pos_;
      if (auto bad = Expect("]")) return *bad;
      ranged = true;
    }
    while (true) {
      if (AtEnd()) {
        return Status::Error(ErrorCode::kInvalidArgument,
                             "mapped Verilog " + path_ +
                                 ": unterminated declaration");
      }
      const VerilogToken& name_token = Peek();
      const std::string name = name_token.text;
      ++pos_;
      auto found = module->decls.find(name);
      if (found == module->decls.end()) {
        BridgeDecl decl;
        decl.direction = direction;
        decl.ranged = ranged;
        decl.first = first;
        decl.second = second;
        module->decls[name] = decl;
        module->decl_order.push_back(name);
      } else {
        // The Yosys backend declares every port twice, once
        // as a port and once as a wire; the merged record
        // keeps the direction and the range. Anything that
        // disagrees is a conflict, named here.
        BridgeDecl& decl = found->second;
        if (decl.ranged != ranged || decl.first != first ||
            decl.second != second) {
          return FailAt(name_token,
                        "conflicting declarations of net '" + name +
                            "'");
        }
        if (decl.direction != 0 && direction != 0 &&
            decl.direction != direction) {
          return FailAt(name_token, "net '" + name +
                                        "' is declared as both "
                                        "input and output");
        }
        if (decl.direction == 0) decl.direction = direction;
      }
      if (AtEnd()) {
        return Status::Error(ErrorCode::kInvalidArgument,
                             "mapped Verilog " + path_ +
                                 ": unterminated declaration");
      }
      if (Peek().text == ";") {
        ++pos_;
        return std::nullopt;
      }
      if (Peek().text != ",") {
        return FailAt(Peek(), "expected ',' or ';' in declaration");
      }
      ++pos_;
    }
  }

  std::optional<Status> ParseInstance(BridgeModule* module,
                                      std::set<std::string>* instances) {
    const VerilogToken& type_token = Peek();
    BridgeRawInstance instance;
    instance.is_module =
        cell_set_.count(type_token.text) == 0 &&
        module_names_.count(type_token.text) != 0;
    instance.type = type_token.text;
    instance.line = type_token.line;
    ++pos_;
    if (AtEnd()) {
      return Status::Error(ErrorCode::kInvalidArgument,
                           "mapped Verilog " + path_ + ": instance '" +
                               instance.type + "' has no name");
    }
    instance.instance = Peek().text;
    ++pos_;
    if (!instances->insert(instance.instance).second) {
      return Status::Error(
          ErrorCode::kInvalidArgument,
          "mapped Verilog " + path_ + ": duplicate instance '" +
              instance.instance + "' in module '" + module->name +
              "'");
    }
    if (auto bad = Expect("(")) return *bad;
    while (true) {
      if (AtEnd() || Peek().text != ".") {
        return Status::Error(
            ErrorCode::kInvalidArgument,
            "mapped Verilog " + path_ + ": instance '" +
                instance.instance +
                "' expects a '.pin(net)' connection");
      }
      ++pos_;
      if (AtEnd()) {
        return Status::Error(ErrorCode::kInvalidArgument,
                             "mapped Verilog " + path_ + ": instance '" +
                                 instance.instance +
                                 "' has an unterminated pin");
      }
      const std::string pin = Peek().text;
      ++pos_;
      if (auto bad = Expect("(")) return *bad;
      BridgeExprNode expr;
      if (!AtEnd() && Peek().text == ")") {
        // An unconnected pin: an empty expression, which the
        // width checks refuse for gates and ports alike.
        expr.kind = BridgeExprNode::Kind::kConcat;
      } else {
        if (auto bad = ParseExpr(&expr)) return *bad;
      }
      if (auto bad = Expect(")")) return *bad;
      instance.pins.push_back({pin, std::move(expr)});
      if (AtEnd()) {
        return Status::Error(ErrorCode::kInvalidArgument,
                             "mapped Verilog " + path_ + ": instance '" +
                                 instance.instance + "' is unterminated");
      }
      if (Peek().text == ",") {
        ++pos_;
        continue;
      }
      if (Peek().text == ")") {
        ++pos_;
        break;
      }
      return FailAt(Peek(), "expected ',' or ')' in instance '" +
                                instance.instance + "'");
    }
    if (auto bad = Expect(";")) return *bad;
    module->raw_instances.push_back(std::move(instance));
    return std::nullopt;
  }

  std::optional<Status> ParseAssign(BridgeModule* module) {
    const VerilogToken& assign_token = Peek();
    ++pos_;
    if (AtEnd()) {
      return Status::Error(ErrorCode::kInvalidArgument,
                           "mapped Verilog " + path_ +
                               ": unterminated assign");
    }
    const VerilogToken& lhs = Peek();
    // ABC's writer emits `assign po_username<N> = <net>;` for
    // every driven output; the name is never declared, and the
    // net is the real output net. Skip those lines.
    if (lhs.text.rfind("po_username", 0) == 0) {
      ++pos_;
      if (auto bad = Expect("=")) return *bad;
      if (AtEnd()) {
        return Status::Error(ErrorCode::kInvalidArgument,
                             "mapped Verilog " + path_ +
                                 ": unterminated assign");
      }
      ++pos_;
      if (auto bad = Expect(";")) return *bad;
      return std::nullopt;
    }
    BridgeRawAssign assign;
    assign.line = assign_token.line;
    if (auto bad = ParseExpr(&assign.lhs)) return *bad;
    if (assign.lhs.kind == BridgeExprNode::Kind::kConstant) {
      return FailAt(lhs, "unsupported assign left side: the "
                         "bridge takes net aliases and constants "
                         "only");
    }
    if (auto bad = Expect("=")) return *bad;
    if (auto bad = ParseExpr(&assign.rhs)) return *bad;
    if (auto bad = Expect(";")) return *bad;
    module->raw_assigns.push_back(std::move(assign));
    return std::nullopt;
  }

  std::optional<Status> ParseModule(BridgeModule* module) {
    ++pos_;  // 'module', checked by the caller.
    if (AtEnd()) {
      return Status::Error(ErrorCode::kInvalidArgument,
                           "mapped Verilog " + path_ +
                               ": module has no name");
    }
    module->name = Peek().text;
    ++pos_;
    if (auto bad = Expect("(")) return *bad;
    // The header port list: names only; the declarations in
    // the body are the record the reader trusts.
    if (!AtEnd() && Peek().text == ")") {
      ++pos_;
    } else {
      while (true) {
        if (AtEnd()) {
          return Status::Error(ErrorCode::kInvalidArgument,
                               "mapped Verilog " + path_ +
                                   ": unterminated module header");
        }
        ++pos_;  // One port name.
        if (AtEnd()) {
          return Status::Error(ErrorCode::kInvalidArgument,
                               "mapped Verilog " + path_ +
                                   ": unterminated module header");
        }
        if (Peek().text == ")") {
          ++pos_;
          break;
        }
        if (Peek().text != ",") {
          return FailAt(Peek(), "expected ',' or ')' in module header");
        }
        ++pos_;
      }
    }
    if (auto bad = Expect(";")) return *bad;
    std::set<std::string> instances;
    while (true) {
      if (AtEnd()) {
        return Status::Error(ErrorCode::kInvalidArgument,
                             "mapped Verilog " + path_ +
                                 ": no endmodule");
      }
      const VerilogToken& token = Peek();
      if (token.text == "endmodule") {
        ++pos_;
        return std::nullopt;
      }
      if (token.text == "input" || token.text == "output" ||
          token.text == "wire") {
        if (auto bad = ParseDeclaration(module)) return *bad;
        continue;
      }
      if (token.text == "assign") {
        if (auto bad = ParseAssign(module)) return *bad;
        continue;
      }
      if (cell_set_.count(token.text) != 0 ||
          module_names_.count(token.text) != 0) {
        if (auto bad = ParseInstance(module, &instances)) {
          return *bad;
        }
        continue;
      }
      return FailAt(token, "unexpected statement '" + token.text +
                               "': not a mapped netlist statement");
    }
  }

  // Expands one expression against the module's declarations,
  // validating every net reference. Context names the
  // statement in error messages.
  std::optional<Status> ExpandExpr(const BridgeModule& module,
                                   const BridgeExprNode& node,
                                   const std::string& context,
                                   int line, BridgeExpr* out) {
    if (node.kind == BridgeExprNode::Kind::kConstant) {
      for (const bool bit : node.const_bits) {
        BridgeExprBit expr_bit;
        expr_bit.constant = true;
        expr_bit.value = bit;
        out->push_back(expr_bit);
      }
      return std::nullopt;
    }
    if (node.kind == BridgeExprNode::Kind::kConcat) {
      for (const BridgeExprNode& part : node.parts) {
        if (auto bad = ExpandExpr(module, part, context, line, out)) {
          return *bad;
        }
      }
      return std::nullopt;
    }
    const auto found = module.decls.find(node.name);
    if (found == module.decls.end()) {
      return Status::Error(ErrorCode::kInvalidArgument,
                           "mapped Verilog " + path_ + " line " +
                               std::to_string(line) + ": " + context +
                               " connects undeclared net '" + node.name +
                               "'");
    }
    const BridgeDecl& decl = found->second;
    std::vector<int> indices;
    if (node.select == 0) {
      indices = BridgeDeclBits(decl);
    } else if (node.select == 1) {
      if (!BridgeDeclHasBit(decl, node.a)) {
        return Status::Error(
            ErrorCode::kInvalidArgument,
            "mapped Verilog " + path_ + " line " +
                std::to_string(line) + ": " + context +
                " selects bit " + std::to_string(node.a) +
                " of net '" + node.name +
                "', which does not declare it");
      }
      indices.push_back(node.a);
    } else {
      if (!BridgeDeclHasBit(decl, node.a) ||
          !BridgeDeclHasBit(decl, node.b)) {
        return Status::Error(
            ErrorCode::kInvalidArgument,
            "mapped Verilog " + path_ + " line " +
                std::to_string(line) + ": " + context +
                " selects bits " + std::to_string(node.a) + ":" +
                std::to_string(node.b) + " of net '" + node.name +
                "', which does not declare them");
      }
      const int step = node.a <= node.b ? 1 : -1;
      for (int i = node.a;; i += step) {
        indices.push_back(i);
        if (i == node.b) break;
      }
    }
    for (const int index : indices) {
      BridgeExprBit expr_bit;
      expr_bit.net.name = node.name;
      expr_bit.net.index = index;
      out->push_back(expr_bit);
    }
    return std::nullopt;
  }

  std::optional<Status> ExpandModule(BridgeModule* module) {
    for (const BridgeRawInstance& raw : module->raw_instances) {
      BridgeInstance instance;
      instance.is_module = raw.is_module;
      instance.type = raw.type;
      instance.instance = raw.instance;
      instance.line = raw.line;
      const std::string context =
          (raw.is_module ? "instance '" : "gate '") + raw.instance +
          "'";
      for (const auto& pin : raw.pins) {
        BridgeExpr expr;
        if (auto bad = ExpandExpr(*module, pin.second, context,
                                  raw.line, &expr)) {
          return *bad;
        }
        instance.pins.push_back({pin.first, std::move(expr)});
      }
      module->instances.push_back(std::move(instance));
    }
    for (const BridgeRawAssign& raw : module->raw_assigns) {
      BridgeAssign assign;
      assign.line = raw.line;
      if (auto bad = ExpandExpr(*module, raw.lhs, "assign", raw.line,
                                &assign.lhs)) {
        return *bad;
      }
      // The left side may be a name, a select, or a
      // concatenation of those (the backend writes all
      // three); every expanded bit must be a net bit.
      for (const BridgeExprBit& bit : assign.lhs) {
        if (bit.constant) {
          return Status::Error(
              ErrorCode::kInvalidArgument,
              "mapped Verilog " + path_ + " line " +
                  std::to_string(raw.line) +
                  ": assign left side holds a constant: the "
                  "bridge takes net aliases and constants only");
        }
      }
      if (auto bad = ExpandExpr(*module, raw.rhs, "assign", raw.line,
                                &assign.rhs)) {
        return *bad;
      }
      if (assign.lhs.size() != assign.rhs.size()) {
        return Status::Error(
            ErrorCode::kInvalidArgument,
            "mapped Verilog " + path_ + " line " +
                std::to_string(raw.line) +
                ": assign left side has " +
                std::to_string(assign.lhs.size()) +
                " bits, right side has " +
                std::to_string(assign.rhs.size()));
      }
      module->assigns.push_back(std::move(assign));
    }
    return std::nullopt;
  }

  // The flattener recurses into submodule instances, so a
  // module that instantiates itself, directly or through a
  // cycle, is refused here, naming the cycle.
  std::optional<Status> CheckCycles(
      const std::map<std::string, BridgeModule>& modules) {
    std::map<std::string, int> state;  // 0 unseen, 1 on stack, 2 done.
    for (const auto& entry : modules) {
      if (state[entry.first] != 0) continue;
      // Iterative DFS; the stack is the current module path.
      std::vector<std::string> stack{entry.first};
      std::vector<std::size_t> next_child{0};
      state[entry.first] = 1;
      while (!stack.empty()) {
        const BridgeModule& module = modules.at(stack.back());
        std::size_t& cursor = next_child.back();
        bool descended = false;
        while (cursor < module.instances.size()) {
          const BridgeInstance& instance =
              module.instances[cursor++];
          if (!instance.is_module) continue;
          const std::string& child = instance.type;
          if (state[child] == 1) {
            std::string cycle;
            bool in_cycle = false;
            for (const std::string& step : stack) {
              if (step == child) in_cycle = true;
              if (in_cycle) {
                if (!cycle.empty()) cycle += " -> ";
                cycle += step;
              }
            }
            cycle += " -> " + child;
            return Status::Error(
                ErrorCode::kInvalidArgument,
                "mapped Verilog " + path_ +
                    ": module instantiation cycle: " + cycle);
          }
          if (state[child] == 0) {
            state[child] = 1;
            stack.push_back(child);
            next_child.push_back(0);
            descended = true;
            break;
          }
        }
        if (!descended && cursor >= module.instances.size()) {
          state[stack.back()] = 2;
          stack.pop_back();
          next_child.pop_back();
        }
      }
    }
    return std::nullopt;
  }

  const std::vector<VerilogToken>& tokens_;
  const std::string& path_;
  const std::set<std::string>& cell_set_;
  std::set<std::string> module_names_;
  std::size_t pos_ = 0;
};

// Flattens the parsed modules rooted at the session top into
// the flat netlist WriteMappedDef consumes. See the bridge
// header comment for the naming and constant rules.
class BridgeFlattener {
 public:
  BridgeFlattener(const std::map<std::string, BridgeModule>& modules,
                  const std::string& path)
      : modules_(modules), path_(path) {}

  Result<MappedNetlist> Flatten(const std::string& top_name) {
    const BridgeModule& top = modules_.at(top_name);
    const std::map<std::pair<std::string, int>, int> no_ports;
    if (auto bad = FlattenModule(top, "", no_ports, true)) {
      return *bad;
    }
    return BuildNetlist(top, top_name);
  }

 private:
  struct FlatNode {
    std::string rendered;
    int depth = 0;
    int seq = 0;
    bool is_top_port = false;
    bool connected = false;
    int assign_seq = -1;
  };

  struct FlatGate {
    std::string cell;
    std::string instance;
    std::vector<std::pair<std::string, int>> pins;  // Pin to node.
  };

  struct ConstantMark {
    bool value = false;
    std::string name;  // The assign left side that set it.
    int line = 0;
  };

  int Find(int id) {
    int root = id;
    while (parent_[root] != root) root = parent_[root];
    while (parent_[id] != root) {
      const int next = parent_[id];
      parent_[id] = root;
      id = next;
    }
    return root;
  }

  void Union(int a, int b) {
    a = Find(a);
    b = Find(b);
    if (a != b) parent_[b] = a;
  }

  int NodeFor(const std::string& path, const std::string& name,
              bool ranged, int bit, bool is_top_port) {
    const std::string key =
        path + '\x1f' + name + '\x1f' + std::to_string(bit);
    const auto found = node_ids_.find(key);
    if (found != node_ids_.end()) return found->second;
    FlatNode node;
    node.rendered = (path.empty() ? std::string() : path + "/") +
                    (ranged ? name + "[" + std::to_string(bit) + "]"
                            : name);
    node.depth = 0;
    for (const char c : path) {
      if (c == '/') ++node.depth;
    }
    if (!path.empty()) ++node.depth;
    node.seq = static_cast<int>(nodes_.size());
    node.is_top_port = is_top_port;
    const int id = static_cast<int>(nodes_.size());
    nodes_.push_back(std::move(node));
    parent_.push_back(id);
    node_ids_[key] = id;
    return id;
  }

  // A fresh unnamed node carrying one constant bit.
  int ConstantNode(bool value, const std::string& name, int line) {
    const int id = static_cast<int>(nodes_.size());
    FlatNode node;
    node.seq = id;
    nodes_.push_back(std::move(node));
    parent_.push_back(id);
    ConstantMark mark;
    mark.value = value;
    mark.name = name;
    mark.line = line;
    constants_[id] = mark;
    return id;
  }

  // Resolves one net bit of a module instance to its flat
  // node: a child module's port bit is the parent node its
  // connection mapped it to; anything else is a node of this
  // instance, created on first use.
  std::optional<Status> ResolveBit(
      const BridgeModule& module, const std::string& path,
      const std::map<std::pair<std::string, int>, int>& port_map,
      bool is_top, const BridgeBitRef& ref, int line, int* out) {
    const BridgeDecl& decl = module.decls.at(ref.name);
    if (!is_top && decl.direction != 0) {
      const auto found = port_map.find({ref.name, ref.index});
      if (found == port_map.end()) {
        return Status::Error(
            ErrorCode::kInvalidArgument,
            "mapped Verilog " + path_ + " line " +
                std::to_string(line) + ": port '" +
                (decl.ranged
                     ? ref.name + "[" + std::to_string(ref.index) + "]"
                     : ref.name) +
                "' of module '" + module.name +
                "' is used but not connected by instance '" + path +
                "'");
      }
      *out = found->second;
      return std::nullopt;
    }
    *out = NodeFor(path, ref.name, decl.ranged, ref.index,
                   is_top && decl.direction != 0);
    return std::nullopt;
  }

  std::optional<Status> FlattenModule(
      const BridgeModule& module, const std::string& path,
      const std::map<std::pair<std::string, int>, int>& port_map,
      bool is_top) {
    // Every declared net of this instance gets its nodes in
    // declaration order, so flattened wire order follows the
    // file. A child module's ports get no nodes: they are the
    // parent's nets.
    for (const std::string& name : module.decl_order) {
      const BridgeDecl& decl = module.decls.at(name);
      if (!is_top && decl.direction != 0) continue;
      for (const int bit : BridgeDeclBits(decl)) {
        NodeFor(path, name, decl.ranged, bit,
                is_top && decl.direction != 0);
      }
    }
    for (const BridgeAssign& assign : module.assigns) {
      const int seq = assign_counter_++;
      std::vector<int> lhs_ids;
      for (const BridgeExprBit& bit : assign.lhs) {
        int id = 0;
        if (auto bad = ResolveBit(module, path, port_map, is_top,
                                  bit.net, assign.line, &id)) {
          return *bad;
        }
        lhs_ids.push_back(id);
      }
      for (std::size_t k = 0; k < assign.rhs.size(); ++k) {
        const BridgeExprBit& bit = assign.rhs[k];
        const int lhs = lhs_ids[k];
        if (nodes_[lhs].assign_seq < 0) {
          nodes_[lhs].assign_seq = seq;
        }
        if (bit.constant) {
          constants_[lhs] = ConstantMark{
              bit.value, nodes_[lhs].rendered, assign.line};
          continue;
        }
        int rhs = 0;
        if (auto bad = ResolveBit(module, path, port_map, is_top,
                                  bit.net, assign.line, &rhs)) {
          return *bad;
        }
        Union(lhs, rhs);
      }
    }
    for (const BridgeInstance& instance : module.instances) {
      const std::string instance_path =
          path.empty() ? instance.instance
                       : path + "/" + instance.instance;
      if (!instance.is_module) {
        FlatGate gate;
        gate.cell = instance.type;
        gate.instance = instance_path;
        for (const auto& pin : instance.pins) {
          const BridgeExpr& expr = pin.second;
          if (expr.size() != 1) {
            return Status::Error(
                ErrorCode::kInvalidArgument,
                "mapped Verilog " + path_ + " line " +
                    std::to_string(instance.line) + ": gate '" +
                    instance_path + "' pin '" + pin.first +
                    "' connects " + std::to_string(expr.size()) +
                    " nets: the bridge takes one scalar net per "
                    "gate pin");
          }
          const BridgeExprBit& bit = expr.front();
          if (bit.constant) {
            return Status::Error(
                ErrorCode::kInvalidArgument,
                "mapped Verilog " + path_ + " line " +
                    std::to_string(instance.line) + ": gate '" +
                    instance_path + "' pin '" + pin.first +
                    "' is tied to a constant: the bridge takes "
                    "gate netlists only, tie constants off in "
                    "the RTL");
          }
          int id = 0;
          if (auto bad = ResolveBit(module, path, port_map, is_top,
                                    bit.net, instance.line, &id)) {
            return *bad;
          }
          nodes_[id].connected = true;
          gate.pins.push_back({pin.first, id});
        }
        gates_.push_back(std::move(gate));
        continue;
      }
      const BridgeModule& child = modules_.at(instance.type);
      std::map<std::pair<std::string, int>, int> child_ports;
      for (const auto& pin : instance.pins) {
        const auto decl_found = child.decls.find(pin.first);
        if (decl_found == child.decls.end() ||
            decl_found->second.direction == 0) {
          return Status::Error(
              ErrorCode::kInvalidArgument,
              "mapped Verilog " + path_ + " line " +
                  std::to_string(instance.line) + ": instance '" +
                  instance_path + "' connects '" + pin.first +
                  "', which module '" + instance.type +
                  "' does not declare as a port");
        }
        const BridgeDecl& child_decl = decl_found->second;
        const std::vector<int> child_bits = BridgeDeclBits(child_decl);
        if (pin.second.size() != child_bits.size()) {
          return Status::Error(
              ErrorCode::kInvalidArgument,
              "mapped Verilog " + path_ + " line " +
                  std::to_string(instance.line) + ": instance '" +
                  instance_path + "' port '" + pin.first +
                  "' connects " +
                  std::to_string(pin.second.size()) +
                  " nets to a " + std::to_string(child_bits.size()) +
                  "-bit port");
        }
        for (std::size_t k = 0; k < child_bits.size(); ++k) {
          const BridgeExprBit& bit = pin.second[k];
          int id = 0;
          if (bit.constant) {
            id = ConstantNode(bit.value, "", instance.line);
          } else {
            if (auto bad = ResolveBit(module, path, port_map, is_top,
                                      bit.net, instance.line, &id)) {
              return *bad;
            }
            nodes_[id].connected = true;
          }
          child_ports[{pin.first, child_bits[k]}] = id;
          if (child_decl.direction == 1) {
            // An output port bit: record its hierarchical key
            // (SDC spelling) against the parent-side node, for
            // the SDC pin map (SDC pin-resolution unit). Input
            // port bits get no record: after flattening they
            // are a net and its loads, never one pin.
            port_bit_nodes_.push_back(
                {instance_path + "/" + pin.first +
                     (child_decl.ranged
                          ? "[" + std::to_string(child_bits[k]) + "]"
                          : ""),
                 id});
          }
        }
      }
      if (auto bad = FlattenModule(child, instance_path, child_ports,
                                   false)) {
        return *bad;
      }
    }
    return std::nullopt;
  }

  Result<MappedNetlist> BuildNetlist(const BridgeModule& top,
                                     const std::string& top_name) {
    // Alias groups, and each group's constant value if any
    // member bit was assigned one.
    std::map<int, std::vector<int>> groups;
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
      groups[Find(static_cast<int>(i))].push_back(
          static_cast<int>(i));
    }
    std::map<int, ConstantMark> group_constant;
    for (const auto& entry : groups) {
      std::optional<ConstantMark> mark;
      for (const int member : entry.second) {
        const auto found = constants_.find(member);
        if (found == constants_.end()) continue;
        if (mark.has_value() && mark->value != found->second.value) {
          return Status::Error(
              ErrorCode::kInvalidArgument,
              "mapped Verilog " + path_ + ": net '" +
                  (mark->name.empty() ? found->second.name
                                      : mark->name) +
                  "' is tied to conflicting constants");
        }
        if (!mark.has_value()) mark = found->second;
      }
      if (mark.has_value()) group_constant[entry.first] = *mark;
    }
    auto constant_error = [&](const ConstantMark& mark,
                              const std::string& fallback) {
      return Status::Error(
          ErrorCode::kInvalidArgument,
          "mapped Verilog " + path_ + " line " +
              std::to_string(mark.line) + ": net '" +
              (mark.name.empty() ? fallback : mark.name) +
              "' is tied to a constant: the bridge takes gate "
              "netlists only, tie constants off in the RTL");
    };
    // A constant that feeds a gate pin or a top output is a
    // live constant: refused. A constant feeding nothing is
    // dropped with its group below.
    std::set<int> referenced;
    for (const FlatGate& gate : gates_) {
      for (const auto& pin : gate.pins) {
        const int root = Find(pin.second);
        referenced.insert(root);
        const auto found = group_constant.find(root);
        if (found != group_constant.end()) {
          return constant_error(found->second,
                                nodes_[pin.second].rendered);
        }
      }
    }
    // Canonical name per group: a top port's name first, then
    // the name written at a connection, then the first assign
    // left side that formed the group; ties break toward the
    // shallower path, then declaration order.
    std::map<int, std::string> canonical;
    std::map<int, int> canonical_seq;
    for (const auto& entry : groups) {
      const FlatNode* best = nullptr;
      int best_key = 0;
      for (const int member : entry.second) {
        const FlatNode& node = nodes_[member];
        const int key = node.is_top_port ? 0
                        : node.connected ? 1
                        : node.assign_seq >= 0 ? 2
                                               : 3;
        if (best == nullptr || key < best_key ||
            (key == best_key &&
             (node.depth < best->depth ||
              (node.depth == best->depth && node.seq < best->seq)))) {
          best = &node;
          best_key = key;
        }
      }
      canonical[entry.first] = best->rendered;
      canonical_seq[entry.first] = best->seq;
    }
    MappedNetlist netlist;
    netlist.top = top_name;
    for (const std::string& name : top.decl_order) {
      const BridgeDecl& decl = top.decls.at(name);
      if (decl.direction == 0) continue;
      for (const int bit : BridgeDeclBits(decl)) {
        const int id = node_ids_.at(
            std::string() + '\x1f' + name + '\x1f' +
            std::to_string(bit));
        const int root = Find(id);
        if (decl.direction > 0) {
          const auto found = group_constant.find(root);
          if (found != group_constant.end()) {
            return constant_error(found->second, nodes_[id].rendered);
          }
          netlist.outputs.push_back(canonical[root]);
        } else {
          netlist.inputs.push_back(canonical[root]);
        }
      }
    }
    for (const FlatGate& gate : gates_) {
      MappedGate out;
      out.cell = gate.cell;
      out.instance = gate.instance;
      for (const auto& pin : gate.pins) {
        out.pins.push_back({pin.first, canonical[Find(pin.second)]});
      }
      netlist.gates.push_back(std::move(out));
    }
    std::vector<std::pair<int, std::string>> wires;
    for (const auto& entry : groups) {
      if (group_constant.count(entry.first) != 0) continue;
      if (referenced.count(entry.first) == 0) continue;
      bool is_port_group = false;
      for (const int member : entry.second) {
        if (nodes_[member].is_top_port) {
          is_port_group = true;
          break;
        }
      }
      if (is_port_group) continue;
      wires.push_back(
          {canonical_seq[entry.first], canonical[entry.first]});
    }
    std::sort(wires.begin(), wires.end());
    for (const auto& wire : wires) netlist.wires.push_back(wire.second);
    // The SDC pin map's net half: each recorded output port
    // bit's flat net is its group's canonical name (SDC
    // pin-resolution unit). The driver completion happens
    // beside WriteMappedDef, where the LEF lives.
    for (const auto& recorded : port_bit_nodes_) {
      netlist.port_pin_nets[recorded.first] =
          canonical[Find(recorded.second)];
    }
    if (netlist.inputs.empty() && netlist.outputs.empty() &&
        netlist.gates.empty()) {
      return Status::Error(ErrorCode::kInvalidArgument,
                           "mapped Verilog " + path_ +
                               ": empty netlist");
    }
    return netlist;
  }

  const std::map<std::string, BridgeModule>& modules_;
  const std::string& path_;
  std::vector<FlatNode> nodes_;
  std::vector<int> parent_;
  std::map<std::string, int> node_ids_;
  std::map<int, ConstantMark> constants_;
  std::vector<FlatGate> gates_;
  // (hierarchical key, node id) for every submodule output
  // port bit, in flatten order (SDC pin-resolution unit).
  std::vector<std::pair<std::string, int>> port_bit_nodes_;
  int assign_counter_ = 0;
};

// Reads one mapped Verilog file (ABC format or Yosys format)
// and flattens it rooted at the session top into the flat
// netlist WriteMappedDef consumes. cell_set is the genlib
// cell list from the mapping run: a statement whose first
// token is a genlib cell is a gate instantiation, one naming
// a module in the file is a submodule instantiation, and any
// other statement shape is an error.
Result<MappedNetlist> ParseMappedVerilog(
    const std::string& path, const std::set<std::string>& cell_set,
    const std::string& top_name) {
  std::ifstream in(path);
  if (!in) {
    return Status::Error(ErrorCode::kIoError,
                         "could not read file: " + path);
  }
  std::stringstream buffer;
  buffer << in.rdbuf();
  if (in.bad()) {
    return Status::Error(ErrorCode::kIoError,
                         "could not read file: " + path);
  }
  const Result<std::vector<VerilogToken>> tokenized =
      TokenizeVerilog(buffer.str(), path);
  if (!tokenized.ok()) return tokenized.status();
  BridgeParser parser(tokenized.value(), path, cell_set);
  const Result<std::map<std::string, BridgeModule>> modules =
      parser.Parse();
  if (!modules.ok()) return modules.status();
  if (modules.value().count(top_name) == 0) {
    return Status::Error(ErrorCode::kInvalidArgument,
                         "mapped Verilog " + path +
                             ": no module named '" + top_name +
                             "' in the file");
  }
  BridgeFlattener flattener(modules.value(), path);
  return flattener.Flatten(top_name);
}

// One LEF macro: its size in microns and its signal pins with
// directions. Parsed line by line: LEF is line-oriented enough
// for generated libraries, and a line parser fails on structure
// it does not recognize instead of guessing.
struct LefMacro {
  std::string name;
  double width_um = 0;
  double height_um = 0;
  // Pin name to true when the pin is an output.
  std::map<std::string, bool> pins;
};

struct LefData {
  std::map<std::string, LefMacro> macros;
  // First PORT layer seen in any macro pin, for DEF pin geometry.
  std::string pin_layer;
};

std::string TrimLine(const std::string& line) {
  const std::size_t first = line.find_first_not_of(" \t\r");
  if (first == std::string::npos) return "";
  const std::size_t last = line.find_last_not_of(" \t\r");
  return line.substr(first, last - first + 1);
}

std::vector<std::string> SplitLine(const std::string& line) {
  std::vector<std::string> words;
  std::stringstream stream(line);
  std::string word;
  while (stream >> word) words.push_back(word);
  return words;
}

bool ParseDoubleToken(const std::string& token, double* out) {
  try {
    std::size_t used = 0;
    *out = std::stod(token, &used);
    return used == token.size();
  } catch (const std::exception&) {
    return false;
  }
}

Result<LefData> ParseLefMacros(const std::string& path) {
  std::ifstream in(path);
  if (!in) {
    return Status::Error(ErrorCode::kIoError,
                         "could not read file: " + path);
  }
  LefData data;
  std::string line;
  int line_no = 0;
  bool in_macro = false;
  bool in_pin = false;
  bool in_port = false;
  LefMacro macro;
  std::string pin_name;
  bool pin_is_output = false;
  bool pin_direction_seen = false;
  auto fail = [&](const std::string& message) {
    return Status::Error(ErrorCode::kInvalidArgument,
                         "LEF " + path + " line " +
                             std::to_string(line_no) + ": " + message);
  };
  while (std::getline(in, line)) {
    ++line_no;
    const std::size_t hash = line.find('#');
    if (hash != std::string::npos) line = line.substr(0, hash);
    const std::string trimmed = TrimLine(line);
    if (trimmed.empty()) continue;
    const std::vector<std::string> words = SplitLine(trimmed);
    if (words.empty()) continue;
    if (!in_macro) {
      if (words[0] == "MACRO") {
        if (words.size() < 2) return fail("MACRO has no name");
        in_macro = true;
        macro = LefMacro();
        macro.name = words[1];
      }
      continue;
    }
    if (!in_pin) {
      if (words[0] == "END" && words.size() >= 2 &&
          words[1] == macro.name) {
        if (macro.width_um <= 0 || macro.height_um <= 0) {
          return fail("macro '" + macro.name +
                      "' has no positive SIZE");
        }
        if (!data.macros.emplace(macro.name, macro).second) {
          return fail("duplicate macro '" + macro.name + "'");
        }
        in_macro = false;
        continue;
      }
      if (words[0] == "SIZE" && words.size() >= 4 &&
          words[2] == "BY") {
        if (!ParseDoubleToken(words[1], &macro.width_um) ||
            !ParseDoubleToken(words[3], &macro.height_um)) {
          return fail("macro '" + macro.name +
                      "' has a non-numeric SIZE");
        }
        continue;
      }
      if (words[0] == "PIN") {
        if (words.size() < 2) return fail("PIN has no name");
        in_pin = true;
        pin_name = words[1];
        pin_is_output = false;
        pin_direction_seen = false;
        in_port = false;
        continue;
      }
      continue;
    }
    if (words[0] == "END" && words.size() >= 2 &&
        words[1] == pin_name) {
      if (!pin_direction_seen) {
        return fail("pin '" + pin_name + "' in macro '" + macro.name +
                    "' has no DIRECTION");
      }
      macro.pins[pin_name] = pin_is_output;
      in_pin = false;
      in_port = false;
      continue;
    }
    if (words[0] == "DIRECTION" && words.size() >= 2) {
      if (words[1] == "INPUT") {
        pin_is_output = false;
        pin_direction_seen = true;
      } else if (words[1] == "OUTPUT") {
        pin_is_output = true;
        pin_direction_seen = true;
      } else if (words[1] == "INOUT") {
        return fail("pin '" + pin_name + "' in macro '" + macro.name +
                    "' is INOUT, the bridge takes input and output "
                    "pins only");
      }
      continue;
    }
    if (words[0] == "PORT") {
      in_port = true;
      continue;
    }
    if (in_port && words[0] == "LAYER" && words.size() >= 2) {
      if (data.pin_layer.empty()) data.pin_layer = words[1];
      continue;
    }
    if (in_port && words[0] == "END") {
      in_port = false;
      continue;
    }
  }
  if (in.bad()) {
    return Status::Error(ErrorCode::kIoError,
                         "could not read file: " + path);
  }
  if (in_macro) {
    return Status::Error(ErrorCode::kInvalidArgument,
                         "LEF " + path + ": unterminated macro '" +
                             macro.name + "'");
  }
  if (data.macros.empty()) {
    return Status::Error(ErrorCode::kInvalidArgument,
                         "LEF " + path + ": no macros");
  }
  return data;
}

// Database units per micron from a tech LEF's UNITS section.
Result<int> ParseLefDbu(const std::string& path) {
  std::ifstream in(path);
  if (!in) {
    return Status::Error(ErrorCode::kIoError,
                         "could not read file: " + path);
  }
  std::string line;
  int line_no = 0;
  bool in_units = false;
  while (std::getline(in, line)) {
    ++line_no;
    const std::size_t hash = line.find('#');
    if (hash != std::string::npos) line = line.substr(0, hash);
    const std::vector<std::string> words =
        SplitLine(TrimLine(line));
    if (words.empty()) continue;
    if (words[0] == "UNITS") {
      in_units = true;
      continue;
    }
    if (in_units && words[0] == "END") {
      in_units = false;
      continue;
    }
    if (in_units && words[0] == "DATABASE" && words.size() >= 4 &&
        words[1] == "MICRONS") {
      int dbu = 0;
      const std::string& token = words[2];
      const char* first = token.data();
      const char* last = first + token.size();
      const auto parsed = std::from_chars(first, last, dbu);
      if (parsed.ec != std::errc() || parsed.ptr != last || dbu <= 0) {
        return Status::Error(
            ErrorCode::kInvalidArgument,
            "tech LEF " + path + " line " + std::to_string(line_no) +
                ": DATABASE MICRONS is not a positive integer");
      }
      return dbu;
    }
  }
  if (in.bad()) {
    return Status::Error(ErrorCode::kIoError,
                         "could not read file: " + path);
  }
  return Status::Error(ErrorCode::kInvalidArgument,
                       "tech LEF " + path +
                           ": no DATABASE MICRONS in UNITS");
}

// Reads the manufacturing grid from a tech LEF, in database
// units: MANUFACTURINGGRID is in microns, so the value is
// scaled by the file's DATABASE MICRONS and rounded. A tech
// without the statement returns 1 (no snapping): the DEF
// writer stays usable for flows that never route, and the
// snap below activates exactly when the tech declares a grid.
Result<int> ParseLefManufacturingGrid(const std::string& path,
                                      int dbu_per_micron) {
  std::ifstream in(path);
  if (!in) {
    return Status::Error(ErrorCode::kIoError,
                         "could not read file: " + path);
  }
  std::string line;
  int line_no = 0;
  while (std::getline(in, line)) {
    ++line_no;
    const std::size_t hash = line.find('#');
    if (hash != std::string::npos) line = line.substr(0, hash);
    const std::vector<std::string> words =
        SplitLine(TrimLine(line));
    if (words.empty() || words[0] != "MANUFACTURINGGRID" ||
        words.size() < 2) {
      continue;
    }
    double grid_um = 0;
    if (!ParseDoubleToken(words[1], &grid_um) || grid_um <= 0) {
      return Status::Error(
          ErrorCode::kInvalidArgument,
          "tech LEF " + path + " line " + std::to_string(line_no) +
              ": MANUFACTURINGGRID is not a positive number");
    }
    const int grid_dbu =
        std::max(1, static_cast<int>(std::llround(
                        grid_um * dbu_per_micron)));
    return grid_dbu;
  }
  if (in.bad()) {
    return Status::Error(ErrorCode::kIoError,
                         "could not read file: " + path);
  }
  return 1;
}

// Writes the mapped netlist as DEF. The die area is a square at
// 60 percent utilization over the summed macro areas, snapped up
// to whole microns, unless the caller gives an explicit area.
// Instances are unplaced: floorplan and place own placement.
// Input pins sit on the left die edge, output pins on the right,
// spread evenly; each carries a small PORT rectangle on the
// LEF's first pin layer, because odb creates a placed BPin only
// from port geometry. Pin centers snap to the manufacturing
// grid (see the snap below): the router fails the run on an
// off-grid pin shape, and the even spread by integer division
// lands off-grid whenever the division does not come out even.
// Nets list the driver connection first, then the loads in gate
// order, so the file reads the same way every run.
struct DefWriteResult {
  std::array<int, 4> die_area = {0, 0, 0, 0};
  int nets = 0;
};

// Completes the bridge's port-bit-to-net record into the SDC
// pin map (SDC pin-resolution design, section 4.2): each entry
// whose flat net has a driver gate maps to that gate's single
// output pin, <driver instance>/<output pin>. The scan mirrors
// WriteMappedDef's LEF one-output scan below; in the write_def
// flow that rule has already been enforced on the same inputs,
// so a gate this scan cannot interpret simply contributes no
// driver. Entries whose net has no driver (a feedthrough from
// a top-level input, a bit the backend left undriven) are
// omitted: there is no flat pin to name.
analysis::SdcPinMap BridgeSdcPinMap(const MappedNetlist& netlist,
                                    const LefData& lef) {
  std::map<std::string, std::string> net_driver;
  std::map<std::string, std::string> gate_output_pin;
  for (const MappedGate& gate : netlist.gates) {
    const auto found = lef.macros.find(gate.cell);
    if (found == lef.macros.end()) continue;
    std::string output_net;
    std::string output_pin;
    int output_pins = 0;
    for (const auto& pin : gate.pins) {
      const auto pin_found = found->second.pins.find(pin.first);
      if (pin_found != found->second.pins.end() && pin_found->second) {
        ++output_pins;
        output_net = pin.second;
        output_pin = pin.first;
      }
    }
    if (output_pins != 1) continue;
    gate_output_pin[gate.instance] = output_pin;
    net_driver.emplace(output_net, gate.instance);
  }
  analysis::SdcPinMap map;
  for (const auto& entry : netlist.port_pin_nets) {
    const auto driver = net_driver.find(entry.second);
    if (driver == net_driver.end()) continue;
    map[entry.first] =
        driver->second + "/" + gate_output_pin[driver->second];
  }
  return map;
}

Result<DefWriteResult> WriteMappedDef(
    const std::string& path, const MappedNetlist& netlist,
    const LefData& lef, int dbu_per_micron,
    int manufacturing_grid_dbu,
    const std::optional<std::array<int, 4>>& die_area_override) {
  auto fail = [&](const std::string& message) {
    return Status::Error(ErrorCode::kInvalidArgument, message);
  };
  if (lef.pin_layer.empty()) {
    return fail("LEF has no pin PORT layer for DEF pin geometry");
  }
  // Semantic checks against the LEF: every gate cell exists, every
  // pin exists, each pin appears at most once per gate, and each
  // gate has exactly one output pin. The output pin of each gate
  // is its driver, which the net checks below use.
  std::map<std::string, std::string> net_driver;
  std::map<std::string, std::string> gate_output_net;
  std::map<std::string, std::string> gate_output_pin;
  for (const MappedGate& gate : netlist.gates) {
    const auto found = lef.macros.find(gate.cell);
    if (found == lef.macros.end()) {
      return fail("mapped cell '" + gate.cell + "' (instance '" +
                  gate.instance +
                  "') has no macro in the LEF: map with a Liberty "
                  "whose cells the LEF provides");
    }
    const LefMacro& macro = found->second;
    std::set<std::string> seen_pins;
    std::string output_net;
    std::string output_pin;
    int output_pins = 0;
    for (const auto& pin : gate.pins) {
      if (!seen_pins.insert(pin.first).second) {
        return fail("gate '" + gate.instance + "' connects pin '" +
                    pin.first + "' twice");
      }
      const auto pin_found = macro.pins.find(pin.first);
      if (pin_found == macro.pins.end()) {
        return fail("gate '" + gate.instance + "' of cell '" +
                    gate.cell + "' has no pin '" + pin.first +
                    "' in the LEF");
      }
      if (pin_found->second) {
        ++output_pins;
        output_net = pin.second;
        output_pin = pin.first;
      }
    }
    if (output_pins != 1) {
      return fail("gate '" + gate.instance + "' of cell '" +
                  gate.cell + "' has " + std::to_string(output_pins) +
                  " output pins, the bridge takes one");
    }
    gate_output_net[gate.instance] = output_net;
    gate_output_pin[gate.instance] = output_pin;
    const auto driver = net_driver.find(output_net);
    if (driver != net_driver.end()) {
      return fail("net '" + output_net + "' is driven by gates '" +
                  driver->second + "' and '" + gate.instance + "'");
    }
    net_driver[output_net] = gate.instance;
  }
  std::set<std::string> input_set(netlist.inputs.begin(),
                                  netlist.inputs.end());
  std::set<std::string> output_set(netlist.outputs.begin(),
                                   netlist.outputs.end());
  for (const std::string& port : netlist.outputs) {
    if (input_set.count(port) != 0) continue;
    if (net_driver.count(port) == 0) {
      return fail("output port '" + port +
                  "' is driven by no gate: a feedthrough output is "
                  "dropped by ABC's Verilog writer and has no DEF "
                  "pin here");
    }
  }
  for (const std::string& net : netlist.wires) {
    if (net_driver.count(net) == 0) {
      return fail("internal net '" + net +
                  "' is driven by no gate");
    }
  }
  double total_um2 = 0;
  for (const MappedGate& gate : netlist.gates) {
    const LefMacro& macro = lef.macros.at(gate.cell);
    total_um2 += macro.width_um * macro.height_um;
  }
  std::array<int, 4> die = {0, 0, 0, 0};
  if (die_area_override.has_value()) {
    die = *die_area_override;
    if (die[2] <= die[0] || die[3] <= die[1] || die[0] < 0 ||
        die[1] < 0) {
      return fail("-die_area must be a non-empty rectangle with "
                  "non-negative origin");
    }
  } else {
    const double side_um =
        std::ceil(std::sqrt(total_um2 / 0.6));
    const int side_dbu = static_cast<int>(side_um) * dbu_per_micron;
    die = {0, 0, side_dbu, side_dbu};
  }
  const int half_rect = std::max(1, dbu_per_micron / 20);
  // Pin centers snap to the manufacturing grid: the bridge
  // spreads pins evenly down the die edge by integer division
  // (die height over pin count plus one), which lands
  // off-grid whenever the division does not come out even,
  // and the detailed router fails the run on an off-grid pin
  // shape (DRT-0416). The snap rounds each center to the
  // nearest grid multiple; the rect half-size snaps down to a
  // grid multiple too, so every rect corner is on-grid. The
  // pin stays on its die edge (only the along-edge coordinate
  // moves, by less than half a grid step either way). A grid
  // of 1 leaves every coordinate untouched.
  const int grid = std::max(1, manufacturing_grid_dbu);
  const int half_rect_snapped =
      std::max(grid, (half_rect / grid) * grid);
  const auto snap = [&](int value) {
    const int rounded = (value + grid / 2) / grid * grid;
    return rounded;
  };
  std::ofstream out(path);
  if (!out) {
    return Status::Error(ErrorCode::kIoError,
                         "could not write file: " + path);
  }
  out << "VERSION 5.8 ;\n";
  out << "DIVIDERCHAR \"/\" ;\n";
  out << "BUSBITCHARS \"[]\" ;\n";
  out << "DESIGN " << netlist.top << " ;\n";
  out << "UNITS DISTANCE MICRONS " << dbu_per_micron << " ;\n";
  out << "DIEAREA ( " << die[0] << " " << die[1] << " ) ( " << die[2]
      << " " << die[3] << " ) ;\n";
  out << "\nCOMPONENTS " << netlist.gates.size() << " ;\n";
  for (const MappedGate& gate : netlist.gates) {
    out << "- " << gate.instance << " " << gate.cell << " ;\n";
  }
  out << "END COMPONENTS\n";
  const auto pin_y = [&](std::size_t index, std::size_t count) {
    const int raw =
        static_cast<int>((static_cast<long long>(index + 1) *
                          (die[3] - die[1])) /
                         static_cast<long long>(count + 1)) +
        die[1];
    return snap(raw);
  };
  out << "\nPINS "
      << (netlist.inputs.size() + netlist.outputs.size()) << " ;\n";
  for (std::size_t i = 0; i < netlist.inputs.size(); ++i) {
    const std::string& name = netlist.inputs[i];
    out << "- " << name << " + NET " << name
        << " + DIRECTION INPUT + USE SIGNAL\n";
    out << "  + PORT\n";
    out << "  + LAYER " << lef.pin_layer << " ( " << -half_rect_snapped
        << " " << -half_rect_snapped << " ) ( " << half_rect_snapped
        << " " << half_rect_snapped << " )\n";
    out << "  + PLACED ( " << die[0] << " "
        << pin_y(i, netlist.inputs.size()) << " ) N ;\n";
  }
  for (std::size_t i = 0; i < netlist.outputs.size(); ++i) {
    const std::string& name = netlist.outputs[i];
    out << "- " << name << " + NET " << name
        << " + DIRECTION OUTPUT + USE SIGNAL\n";
    out << "  + PORT\n";
    out << "  + LAYER " << lef.pin_layer << " ( " << -half_rect_snapped
        << " " << -half_rect_snapped << " ) ( " << half_rect_snapped
        << " " << half_rect_snapped << " )\n";
    out << "  + PLACED ( " << die[2] << " "
        << pin_y(i, netlist.outputs.size()) << " ) N ;\n";
  }
  out << "END PINS\n";
  // Nets in first-use order: inputs, then internal nets in
  // wire-declaration order, then outputs. Each net lists its
  // driver connection first, then loads in gate order.
  std::vector<std::string> nets;
  nets.insert(nets.end(), netlist.inputs.begin(),
              netlist.inputs.end());
  nets.insert(nets.end(), netlist.wires.begin(), netlist.wires.end());
  nets.insert(nets.end(), netlist.outputs.begin(),
              netlist.outputs.end());
  std::map<std::string, std::vector<std::string>> loads;
  for (const MappedGate& gate : netlist.gates) {
    for (const auto& pin : gate.pins) {
      if (gate_output_net[gate.instance] == pin.second) continue;
      loads[pin.second].push_back("( " + gate.instance + " " +
                                  pin.first + " )");
    }
  }
  out << "\nNETS " << nets.size() << " ;\n";
  for (const std::string& net : nets) {
    out << "- " << net;
    if (input_set.count(net) != 0) {
      out << " ( PIN " << net << " )";
    } else {
      const std::string& driver = net_driver[net];
      out << " ( " << driver << " " << gate_output_pin[driver]
          << " )";
    }
    for (const std::string& load : loads[net]) {
      out << " " << load;
    }
    if (output_set.count(net) != 0) {
      out << " ( PIN " << net << " )";
    }
    out << " + USE SIGNAL ;\n";
  }
  out << "END NETS\n";
  out << "\nEND DESIGN\n";
  out.flush();
  if (!out) {
    return Status::Error(ErrorCode::kIoError,
                         "could not write file: " + path);
  }
  DefWriteResult result;
  result.die_area = die;
  result.nets = static_cast<int>(nets.size());
  return result;
}

// File-list format (synthesis unit S4): one source entry per
// line. Blank lines are ignored, and a line whose first
// non-blank characters are '#' or '//' is a comment. An entry
// is resolved against the list file's directory unless it is
// absolute; a list given with no directory (a bare filename)
// resolves its entries against the working directory, which
// is where the list itself lives. The format is deliberately
// narrow: no inline comments, no wildcards, no nesting, so a
// list always means exactly the entries it names, in order.
// This is EOS-owned input handling, not upstream's
// read_verilog_file_list: that pass takes no -I or -D flags
// and aborts the process (exit 1) on a missing list file,
// while this command fails fast with a Status naming the
// list and the entry. File scope, not a registration-local
// lambda: command handlers outlive the registration function,
// so anything they capture must outlive it too.
struct FilelistEntry {
  std::string as_written;
  std::string resolved;
};

std::string TrimFilelistLine(const std::string& text) {
  const std::size_t first = text.find_first_not_of(" \t\r");
  if (first == std::string::npos) return std::string();
  const std::size_t last = text.find_last_not_of(" \t\r");
  return text.substr(first, last - first + 1);
}

// A -D token is NAME or NAME=VALUE, where NAME is a plain
// Verilog identifier, and neither a define token nor an
// include directory may contain whitespace or ';': both are
// interpolated into a Yosys pass command string, which Yosys
// tokenizes on whitespace and splits on ';' (the same rule
// that makes a top name a plain identifier in the facade).
// The registry validates these before the engine runs, so a
// bad flag is a pre-engine rejection that leaves the session
// untouched; the facade validates again as a public surface.
bool IsFilelistCommandToken(const std::string& token) {
  for (const char c : token) {
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ';') {
      return false;
    }
  }
  return true;
}

bool IsFilelistDefine(const std::string& define) {
  if (define.empty() || !IsFilelistCommandToken(define)) return false;
  const std::size_t equal = define.find('=');
  const std::string name =
      equal == std::string::npos ? define : define.substr(0, equal);
  if (name.empty()) return false;
  const auto is_alpha = [](char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
  };
  const auto is_digit = [](char c) { return c >= '0' && c <= '9'; };
  if (!is_alpha(name[0])) return false;
  for (std::size_t i = 1; i < name.size(); ++i) {
    if (!is_alpha(name[i]) && !is_digit(name[i])) return false;
  }
  return true;
}

// Reads one list file into entries. Returns an error string on
// failure, empty on success; an empty list is not an error
// here, the caller reports it with the list's name.
std::string ReadFilelistEntries(const std::string& list_path,
                                std::vector<FilelistEntry>* entries) {
  std::ifstream in(list_path);
  if (!in.good()) return "could not read file: " + list_path;
  const std::filesystem::path base =
      std::filesystem::path(list_path).parent_path();
  std::string line;
  while (std::getline(in, line)) {
    const std::string entry = TrimFilelistLine(line);
    if (entry.empty()) continue;
    if (entry[0] == '#') continue;
    if (entry.size() >= 2 && entry[0] == '/' && entry[1] == '/') {
      continue;
    }
    std::filesystem::path resolved(entry);
    if (!resolved.is_absolute()) resolved = base / resolved;
    entries->push_back(FilelistEntry{entry, resolved.string()});
  }
  return std::string();
}

std::string SynthStatsText(const synth::YosysNetlistStats& stats) {
  std::string types;
  for (const synth::YosysCellTypeCount& entry : stats.cells_by_type) {
    if (!types.empty()) types += ",";
    types += entry.type + ":" + std::to_string(entry.count);
  }
  return "module=" + stats.module +
         " cells=" + std::to_string(stats.cell_count) +
         " wires=" + std::to_string(stats.wire_count) +
         " depth=" + std::to_string(stats.logic_depth) +
         " types=" + types;
}

// Strips Verilog comments (// to end of line, /* ... */ spans)
// from source text, so a module scan never reports a module
// named in a comment. String literals are not stripped: a
// `module` keyword inside a string is a false positive the scan
// accepts, documented here rather than hidden.
std::string StripVerilogComments(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  for (std::size_t i = 0; i < text.size();) {
    if (text[i] == '/' && i + 1 < text.size() && text[i + 1] == '/') {
      while (i < text.size() && text[i] != '\n') ++i;
    } else if (text[i] == '/' && i + 1 < text.size() &&
               text[i + 1] == '*') {
      i += 2;
      while (i + 1 < text.size() &&
             !(text[i] == '*' && text[i + 1] == '/')) {
        ++i;
      }
      if (i + 1 < text.size()) i += 2;
    } else {
      out += text[i++];
    }
  }
  return out;
}

bool IsVerilogIdentStart(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool IsVerilogIdentChar(char c) {
  return IsVerilogIdentStart(c) || (c >= '0' && c <= '9') || c == '$';
}

// Scans Verilog source for module declarations: `module` at a
// word boundary followed by a plain identifier. Returns the
// declared names in order, deduplicated. `macromodule` and
// `endmodule` never match: the keyword's first letter has no
// word boundary there.
std::vector<std::string> ScanDeclaredModules(const std::string& text) {
  std::vector<std::string> modules;
  const std::string keyword = "module";
  for (std::size_t i = 0; i + keyword.size() <= text.size(); ++i) {
    if (text.compare(i, keyword.size(), keyword) != 0) continue;
    if (i > 0 && IsVerilogIdentChar(text[i - 1])) continue;
    std::size_t j = i + keyword.size();
    if (j < text.size() && IsVerilogIdentChar(text[j])) continue;
    while (j < text.size() &&
           (text[j] == ' ' || text[j] == '\t' || text[j] == '\n' ||
            text[j] == '\r')) {
      ++j;
    }
    if (j >= text.size() || !IsVerilogIdentStart(text[j])) continue;
    const std::size_t start = j;
    while (j < text.size() && IsVerilogIdentChar(text[j])) ++j;
    const std::string name = text.substr(start, j - start);
    if (std::find(modules.begin(), modules.end(), name) ==
        modules.end()) {
      modules.push_back(name);
    }
  }
  return modules;
}

// The collateral kind of a filelist entry, by extension:
// .v/.sv/.vh are RTL, .sdc is an SDC, .tcl is Tcl, .f is a
// nested file list. Anything else has no kind the editor
// knows: the producer omits it (fail soft per file) rather
// than guessing. The extension match is case-insensitive.
std::optional<std::string> CollateralKindByExtension(
    const std::string& path) {
  std::string extension =
      std::filesystem::path(path).extension().string();
  for (char& c : extension) {
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  if (extension == ".v" || extension == ".sv" || extension == ".vh") {
    return std::string("rtl");
  }
  if (extension == ".sdc") return std::string("sdc");
  if (extension == ".tcl") return std::string("tcl");
  if (extension == ".f") return std::string("filelist");
  return std::nullopt;
}

// Renders the synth_files payload in the same key=value line
// style as HierarchyText, so the GUI model parses it with the
// same rules: a "top=<module>" line, then one "file" line per
// collateral file in a fixed field order
// (path, kind, modules), the modules comma-joined with an empty
// value when the file declares none. Order is fixed: the
// filelist itself, its entries in list order, then the SDC when
// one was read. Paths are the session's recorded spellings.
// Only RTL entries are scanned for modules; a file that cannot
// be read at scan time is listed with no modules.
std::string SynthFilesText(const CommandContext& ctx) {
  std::string out = "top=" + ctx.synth.top_cell + "\n";
  out += "file path=" + ctx.synth.filelist_path +
         " kind=filelist modules=\n";
  for (const std::string& file : ctx.synth.filelist_files) {
    const std::optional<std::string> kind =
        CollateralKindByExtension(file);
    if (!kind.has_value()) continue;
    std::string modules;
    if (*kind == "rtl") {
      std::ifstream in(file);
      if (in) {
        std::stringstream buffer;
        buffer << in.rdbuf();
        for (const std::string& module : ScanDeclaredModules(
                 StripVerilogComments(buffer.str()))) {
          if (!modules.empty()) modules += ",";
          modules += module;
        }
      }
    }
    out += "file path=" + file + " kind=" + *kind +
           " modules=" + modules + "\n";
  }
  if (!ctx.timing.sdc_path.empty()) {
    out += "file path=" + ctx.timing.sdc_path + " kind=sdc modules=\n";
  }
  return out;
}

// Renders one hierarchy node per line, pre-order, so a consumer
// rebuilds the tree from paths alone: a node's parent is its path
// up to the last "/". Port names cannot contain commas or spaces
// (plain Verilog identifiers), so the comma list is unambiguous,
// and an empty list renders as an empty value, never omitted.
void HierarchyTextLines(const synth::YosysEngine::HierarchyNode& node,
                        std::string& out) {
  std::string ports;
  for (const std::string& port : node.ports) {
    if (!ports.empty()) ports += ",";
    ports += port;
  }
  out += "node path=" + node.path + " module=" + node.module +
         " ports=" + ports + "\n";
  for (const synth::YosysEngine::HierarchyNode& child : node.children) {
    HierarchyTextLines(child, out);
  }
}

std::string HierarchyText(const synth::YosysEngine::HierarchyNode& root) {
  std::string out = "top=" + root.module + "\n";
  HierarchyTextLines(root, out);
  return out;
}

// Renders one netlist stats record in the same key=value line
// style as HierarchyText, so the GUI model parses it with the
// same rules: a "module=<module>" line, a
// "cells=<n> wires=<n> depth=<n> sequential=<n>" line, then one
// "type <name> <count>" line per cell type, in the facade's
// name-sorted order. A design with no cells renders no type
// lines, never an omitted stats line.
std::string StatsText(const synth::YosysNetlistStats& stats) {
  std::string out = "module=" + stats.module + "\n";
  out += "cells=" + std::to_string(stats.cell_count) +
         " wires=" + std::to_string(stats.wire_count) +
         " depth=" + std::to_string(stats.logic_depth) +
         " sequential=" + std::to_string(stats.sequential_cells) + "\n";
  for (const auto& type : stats.cells_by_type) {
    out += "type " + type.type + " " + std::to_string(type.count) + "\n";
  }
  return out;
}

// Renders one gate-level schematic in the same key=value line
// style as BlockDiagramText, so the GUI model parses it with the
// same rules: names are plain Verilog identifiers, so comma
// lists are unambiguous, and an empty list renders as an empty
// value, never omitted. Each net line also carries width=<n>,
// the wire's bit width, so the schematic can label a bus.
std::string SchematicText(
    const synth::YosysEngine::SchematicData& schematic) {
  std::string out = "module=" + schematic.module + "\n";
  for (const auto& port : schematic.parent_ports) {
    out += "parent port=" + port.name + " direction=" + port.direction +
           "\n";
  }
  for (const auto& gate : schematic.gates) {
    std::string ports;
    for (const auto& port : gate.ports) {
      if (!ports.empty()) ports += ",";
      ports += port.name + ":" + port.direction;
    }
    out += "gate instance=" + gate.instance + " type=" + gate.type +
           " ports=" + ports + "\n";
  }
  for (const auto& net : schematic.nets) {
    std::string gates;
    for (const auto& endpoint : net.endpoints) {
      if (!gates.empty()) gates += ",";
      gates += endpoint.gate + ":" + endpoint.port;
    }
    std::string terminals;
    for (const auto& terminal : net.terminals) {
      if (!terminals.empty()) terminals += ",";
      terminals += terminal;
    }
    out += "net name=" + net.name + " gates=" + gates +
           " terminals=" + terminals +
           " width=" + std::to_string(net.width) + "\n";
  }
  return out;
}

// The clock nets of one block diagram, resolved from the
// session's constraint set (GUI refactor U4): a net is a clock
// when a create_clock or create_generated_clock row targets
// it. A target naming a port or net directly (the stored
// target spec is the object name; get_* wrappers were
// normalized away when the row was stored) names the net of
// that name. A target of the form instance/pin names the net
// holding that endpoint, which is how a generated clock on a
// divider's output pin names its net. Deeper hierarchical
// targets do not resolve at this level and are skipped: the
// diagram marks only what it can prove.
std::set<std::string> ClockNetNames(
    const synth::YosysEngine::BlockDiagramData& diagram,
    const db::ConstraintSet& constraints) {
  std::set<std::string> clocks;
  for (const db::Constraint& row : constraints.all()) {
    if (row.kind != db::ConstraintKind::kClock &&
        row.kind != db::ConstraintKind::kGeneratedClock) {
      continue;
    }
    const std::string& target = row.target_spec;
    if (target.empty()) continue;
    const std::size_t slash = target.rfind('/');
    if (slash == std::string::npos) {
      clocks.insert(target);
      continue;
    }
    const std::string instance = target.substr(0, slash);
    const std::string pin = target.substr(slash + 1);
    for (const auto& net : diagram.nets) {
      for (const auto& endpoint : net.endpoints) {
        if (endpoint.block == instance && endpoint.port == pin) {
          clocks.insert(net.name);
        }
      }
    }
  }
  return clocks;
}

// Renders one block diagram in the same key=value line style as
// HierarchyText, so the GUI model parses it with the same rules:
// names are plain Verilog identifiers, so comma lists are
// unambiguous, and an empty list renders as an empty value,
// never omitted. Each net line also carries width=<n>, the
// wire's bit width, and a clock net (see ClockNetNames) carries
// kind=clock, so the block diagram can label a bus and style a
// clock (GUI refactor U4).
std::string BlockDiagramText(
    const synth::YosysEngine::BlockDiagramData& diagram,
    const db::ConstraintSet& constraints) {
  const std::set<std::string> clocks =
      ClockNetNames(diagram, constraints);
  std::string out = "module=" + diagram.module + "\n";
  for (const auto& port : diagram.parent_ports) {
    out += "parent port=" + port.name + " direction=" + port.direction +
           "\n";
  }
  for (const auto& block : diagram.blocks) {
    std::string ports;
    for (const auto& port : block.ports) {
      if (!ports.empty()) ports += ",";
      ports += port.name + ":" + port.direction;
    }
    out += "block instance=" + block.instance + " module=" + block.module +
           " ports=" + ports + "\n";
  }
  for (const auto& net : diagram.nets) {
    std::string blocks;
    for (const auto& endpoint : net.endpoints) {
      if (!blocks.empty()) blocks += ",";
      blocks += endpoint.block + ":" + endpoint.port;
    }
    std::string terminals;
    for (const auto& terminal : net.terminals) {
      if (!terminals.empty()) terminals += ",";
      terminals += terminal;
    }
    out += "net name=" + net.name + " blocks=" + blocks +
           " terminals=" + terminals +
           " width=" + std::to_string(net.width);
    if (clocks.count(net.name) != 0) out += " kind=clock";
    out += "\n";
  }
  return out;
}

// Renders the elaboration issues in the same key=value line
// style as the other GUI payloads, so the GUI model parses it
// with the same rules. The first line names what was checked,
// so the empty state can state it; the second line names the
// netlist the issues describe (elaborated or generic, from
// whether synth_generic has run), because after synth_generic
// the live design is the generic netlist, not the elaborated
// one. Each issue is one line in a fixed field order with the
// message last, so the message runs to end of line and may
// contain spaces: "issue severity=<s> code=<c> module=<m>
// path=<p> target=<t> file=<f> line=<n> message=<free text>".
// An empty target or file renders as an empty value, never
// omitted; a line of 0 means the design records no source
// location for the issue. The issues arrive severity ordered
// from the facade, and the renderer preserves that order.
std::string IssuesText(
    const std::vector<synth::YosysEngine::YosysIssue>& issues,
    const std::string& netlist) {
  std::string out =
      "checked=hierarchy resolution, multiple drivers, undriven "
      "nets, combinational loops, inferred latches, unknown cell "
      "types, unconnected ports, top ports, empty modules\n";
  out += "netlist=" + netlist + "\n";
  for (const auto& issue : issues) {
    out += "issue severity=" + issue.severity + " code=" + issue.code +
           " module=" + issue.module + " path=" + issue.path +
           " target=" + issue.target + " file=" + issue.file +
           " line=" + std::to_string(issue.line) +
           " message=" + issue.message + "\n";
  }
  return out;
}

// Metric values print at full useful precision: enough significant
// digits that a picosecond-scale slack survives the payload.
std::string FormatNumber(double value) {
  std::ostringstream out;
  out << std::setprecision(10) << value;
  return out.str();
}

// Renders the mapped synthesis record (full-flow GUI unit F1) in
// the same key=value line style as StatsText, so the GUI model
// parses it with the same rules. Three lines, fixed key order per
// line, "none" for absent values, FormatNumber for doubles. The
// mapped line is the synth_map record; the opt line is the loop
// record, all placeholders when the loop never ran; the equiv
// line is the most recent check_equivalence proof, all
// placeholders when no proof ran. The caller fails fast when no
// mapped design exists, so the mapped line never reports "none"
// for its target or its cells.
std::string SynthSummaryText(
    const CommandContext::SynthSession& synth) {
  std::string out =
      "mapped target=" + synth.mapped_target +
      " liberty=" + synth.mapped_liberty +
      " verilog=" + synth.mapped_verilog +
      " cells=" + std::to_string(synth.mapped_cells) +
      " types=" +
      (synth.mapped_types.empty() ? "none" : synth.mapped_types) +
      " judged=" + (synth.mapped_timing_judged ? "true" : "false") +
      " worst_slack_ns=" +
      (synth.mapped_timing_judged
           ? FormatNumber(synth.mapped_worst_slack_ns)
           : "none") +
      " tns_ns=" +
      (synth.mapped_timing_judged
           ? FormatNumber(synth.mapped_total_negative_slack_ns)
           : "none") +
      "\n";
  out += std::string("opt run=") + (synth.opt_run ? "true" : "false");
  if (synth.opt_run) {
    out += " winner=" +
           (synth.opt_winner.empty() ? "none" : synth.opt_winner) +
           " iterations=" + std::to_string(synth.opt_iterations) +
           " verilog=" + synth.opt_verilog +
           " cells=" + std::to_string(synth.opt_cells) +
           " types=" +
           (synth.opt_types.empty() ? "none" : synth.opt_types) +
           " worst_slack_ns=" +
           FormatNumber(synth.opt_worst_slack_ns) +
           " tns_ns=" + FormatNumber(synth.opt_total_negative_slack_ns);
  } else {
    out += " winner=none iterations=0 verilog=none cells=0 types=none"
           " worst_slack_ns=none tns_ns=none";
  }
  out += "\n";
  out += std::string("equiv run=") +
         (synth.equiv_run ? "true" : "false");
  if (synth.equiv_run) {
    out += " verdict=" + synth.equiv_verdict +
           " first=" + synth.equiv_first +
           " second=" + synth.equiv_second;
  } else {
    out += " verdict=none first=none second=none";
  }
  out += "\n";
  return out;
}

std::string MetricText(const analysis::TimingMetricMap& metrics,
                       const std::string& name) {
  const auto it = metrics.find(name);
  return it == metrics.end() ? "none" : FormatNumber(it->second.value);
}

// --- synth_opt (unit S3): the every-path optimization loop. ---

// The loop's comparison tolerance: slacks are float-derived
// upstream values, so a difference at or below this is equality,
// never an improvement and never a regression.
constexpr double kOptEpsNs = 1e-9;

bool ParseOptDouble(const std::string& token, double& out) {
  try {
    std::size_t used = 0;
    const double value = std::stod(token, &used);
    if (used != token.size() || !std::isfinite(value)) return false;
    out = value;
    return true;
  } catch (...) {
    return false;
  }
}

bool ParseOptStrategy(const std::string& name,
                      synth::OptStrategy* out) {
  if (name == "classic") {
    *out = synth::OptStrategy::kClassic;
  } else if (name == "choice") {
    *out = synth::OptStrategy::kChoice;
  } else if (name == "abc9") {
    *out = synth::OptStrategy::kAbc9;
  } else if (name == "retime") {
    *out = synth::OptStrategy::kRetime;
  } else if (name == "delay") {
    *out = synth::OptStrategy::kDelay;
  } else if (name == "area") {
    *out = synth::OptStrategy::kArea;
  } else {
    return false;
  }
  return true;
}

const char* OptStrategyName(synth::OptStrategy strategy) {
  switch (strategy) {
    case synth::OptStrategy::kClassic: return "classic";
    case synth::OptStrategy::kChoice: return "choice";
    case synth::OptStrategy::kAbc9: return "abc9";
    case synth::OptStrategy::kRetime: return "retime";
    case synth::OptStrategy::kDelay: return "delay";
    case synth::OptStrategy::kArea: return "area";
  }
  return "unknown";
}

// One STA evaluation of one candidate netlist inside the loop's
// single resident StaEngine: the Liberty is loaded once by the
// caller, and every evaluation after the first clears the
// previous design out of the same session before loading its
// own netlist, so no evaluation pays for a fresh STA session.
struct OptEval {
  bool ok = false;
  std::string error;
  double worst_slack = 0.0;
  double total_negative = 0.0;
  double worst_hold = 0.0;
  double total_negative_hold = 0.0;
  int electrical_violations = 0;
  // Setup endpoint slacks in the facade's worst-first order.
  std::vector<analysis::EndpointSlack> endpoints;
};

OptEval EvaluateOptCandidate(analysis::StaEngine& sta,
                             const std::string& verilog,
                             const std::string& top,
                             const std::string& sdc, bool first) {
  OptEval eval;
  const auto fail = [&eval](const foundation::Status& status) {
    eval.error = status.message();
    return eval;
  };
  if (!first) {
    const foundation::Status cleared = sta.ClearDesign();
    if (!cleared.ok()) return fail(cleared);
  }
  foundation::Status status = sta.ReadVerilog(verilog);
  if (!status.ok()) return fail(status);
  status = sta.LinkDesign(top);
  if (!status.ok()) return fail(status);
  status = sta.ReadSdc(sdc);
  if (!status.ok()) return fail(status);
  const auto slack = [&eval](foundation::Result<double> result,
                             double* out) {
    if (!result.ok()) {
      eval.error = result.status().message();
      return false;
    }
    *out = result.value();
    return true;
  };
  if (!slack(sta.WorstSlackNs(), &eval.worst_slack)) return eval;
  if (!slack(sta.TotalNegativeSlackNs(), &eval.total_negative)) {
    return eval;
  }
  if (!slack(sta.WorstHoldSlackNs(), &eval.worst_hold)) return eval;
  if (!slack(sta.TotalNegativeHoldSlackNs(),
             &eval.total_negative_hold)) {
    return eval;
  }
  foundation::Result<std::vector<analysis::EndpointSlack>> endpoints =
      sta.EndpointsBySlack(analysis::CheckKind::kSetup);
  if (!endpoints.ok()) return fail(endpoints.status());
  eval.endpoints = endpoints.value();
  const auto electrical =
      [&eval](foundation::Result<analysis::ElectricalCheck> check) {
        if (!check.ok()) {
          eval.error = check.status().message();
          return false;
        }
        eval.electrical_violations +=
            static_cast<int>(check.value().violation_count);
        return true;
      };
  if (!electrical(sta.MaxTransitionCheck())) return eval;
  if (!electrical(sta.MaxCapacitanceCheck())) return eval;
  if (!electrical(sta.MaxFanoutCheck())) return eval;
  eval.ok = true;
  return eval;
}

// The plan's lexicographic cost: worst setup slack, then total
// negative setup slack, then worst hold slack, then total
// negative hold slack, then the electrical violation count.
// Returns +1 when a is better than b, -1 when worse, 0 when
// equal within the loop tolerance.
int CompareOptCost(const OptEval& a, const OptEval& b) {
  const auto cmp = [](double a_value, double b_value,
                      bool higher_better) {
    if (a_value > b_value + kOptEpsNs) return higher_better ? 1 : -1;
    if (b_value > a_value + kOptEpsNs) return higher_better ? -1 : 1;
    return 0;
  };
  if (int c = cmp(a.worst_slack, b.worst_slack, true)) return c;
  if (int c = cmp(a.total_negative, b.total_negative, true)) return c;
  if (int c = cmp(a.worst_hold, b.worst_hold, true)) return c;
  if (int c = cmp(a.total_negative_hold, b.total_negative_hold,
                 true)) {
    return c;
  }
  return cmp(static_cast<double>(a.electrical_violations),
             static_cast<double>(b.electrical_violations), false);
}

// A candidate must not regress any working-set endpoint, even
// when its global cost improves: fixing one path at another's
// expense is a rollback, not a commit. A working-set endpoint
// the candidate no longer reports counts as a regression, since
// its slack can no longer be shown.
bool OptRegressesWorkingSet(const OptEval& candidate,
                            const OptEval& incumbent,
                            const std::vector<std::string>& pins) {
  std::map<std::string, double> candidate_by_pin;
  for (const analysis::EndpointSlack& endpoint : candidate.endpoints) {
    candidate_by_pin[endpoint.pin] = endpoint.slack_ns;
  }
  std::map<std::string, double> incumbent_by_pin;
  for (const analysis::EndpointSlack& endpoint : incumbent.endpoints) {
    incumbent_by_pin[endpoint.pin] = endpoint.slack_ns;
  }
  for (const std::string& pin : pins) {
    const auto found = candidate_by_pin.find(pin);
    const auto was = incumbent_by_pin.find(pin);
    if (found == candidate_by_pin.end() ||
        was == incumbent_by_pin.end() ||
        found->second < was->second - kOptEpsNs) {
      return true;
    }
  }
  return false;
}

std::string OptEndpointListText(
    const std::vector<std::pair<std::string, double>>& entries) {
  if (entries.empty()) return "none";
  std::string text;
  for (const auto& entry : entries) {
    if (!text.empty()) text += ",";
    text += entry.first + ":" + FormatNumber(entry.second);
  }
  return text;
}

std::string OptNameListText(const std::vector<std::string>& names) {
  if (names.empty()) return "none";
  std::string text;
  for (const std::string& name : names) {
    if (!text.empty()) text += ",";
    text += name;
  }
  return text;
}

// Builds the scene list for the active scenarios from the timing
// session: one SceneAnalysis per active scenario, with that
// scenario's corner Liberty and, for extracted parasitics, the
// session SPEF. Shared by run_timing and report_timing so the two
// commands never disagree about what a scene is. Returns the
// failure result when the session cannot run timing at all, and
// sets from_odb for the caller's service call choice.
std::optional<CommandResult> BuildTimingScenes(
    CommandContext& ctx, bool& from_odb,
    std::vector<analysis::SceneAnalysis>& scenes,
    bool caller_supplies_design = false) {
  const std::vector<const db::Scenario*> active =
      ctx.project.scenarios.ActiveScenarios();
  if (active.empty()) {
    return CommandResult::Fail(
        Diag::kInvalidConfiguration,
        "no active scenarios (see eos::create_scenario)");
  }
  from_odb =
      ctx.timing.odb.has_value() && ctx.timing.odb->has_top_block();
  const bool from_verilog = !ctx.timing.verilog_path.empty();
  // The design-source gate guards commands that analyze
  // whatever design the timing session holds. A caller that
  // supplies the design itself (synth_map, judging its mapped
  // netlist) has a design by construction; without the
  // exemption, a design loaded by read_filelist, which records
  // no timing source, could never be judged at all.
  if (!caller_supplies_design && !from_odb && !from_verilog) {
    return CommandResult::Fail(
        Diag::kUnclosedDesign,
        "no timing design source: eos::import_odb or "
        "eos::read_verilog first");
  }
  if (ctx.timing.sdc_path.empty()) {
    return CommandResult::Fail(Diag::kInvalidConfiguration,
                               "no SDC: eos::read_sdc first");
  }
  for (const db::Scenario* scenario : active) {
    analysis::SceneAnalysis scene;
    scene.scenario = *scenario;
    const auto liberty =
        ctx.timing.liberty_by_corner.find(scenario->corner);
    if (liberty == ctx.timing.liberty_by_corner.end()) {
      return CommandResult::Fail(
          Diag::kInvalidConfiguration,
          "no Liberty for corner " + scenario->corner +
              " (scene " + scenario->name +
              "): eos::read_liberty first");
    }
    scene.liberty_path = liberty->second;
    if (scenario->parasitics == db::ParasiticsLevel::kExtracted) {
      if (ctx.timing.spef_path.empty()) {
        return CommandResult::Fail(
            Diag::kInvalidConfiguration,
            "scene " + scenario->name +
                " is at extracted parasitics but no SPEF is "
                "set: eos::set_spef first");
      }
      scene.spef_path = ctx.timing.spef_path;
    }
    scenes.push_back(std::move(scene));
  }
  return std::nullopt;
}

// Parses "-key value" option pairs for report_timing. Unknown keys,
// positional arguments and missing values fail; nothing is silently
// ignored, per the registry's discipline.
std::optional<CommandResult> ParseReportOptions(
    const std::vector<std::string>& args,
    std::map<std::string, std::string>& options) {
  static const char* kKnown[] = {"delay_type", "max_paths", "to",
                                 "slack_lesser_than", "columns", "path_type",
                                 "digits", "file", "scene"};
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string& token = args[i];
    if (token.size() < 2 || token[0] != '-') {
      return CommandResult::Fail(
          Diag::kInvalidArgument,
          "report_timing takes -key value options, got: " + token);
    }
    const std::string key = token.substr(1);
    bool known = false;
    for (const char* candidate : kKnown) {
      if (key == candidate) known = true;
    }
    if (!known) {
      return CommandResult::Fail(Diag::kInvalidArgument,
                                 "unknown report_timing option: -" + key);
    }
    if (i + 1 >= args.size()) {
      return CommandResult::Fail(Diag::kInvalidArgument,
                                 "option -" + key + " needs a value");
    }
    if (options.count(key) != 0) {
      return CommandResult::Fail(Diag::kInvalidArgument,
                                 "option -" + key + " given twice");
    }
    options[key] = args[++i];
  }
  return std::nullopt;
}

std::string FormatFixed(double value, int digits) {
  std::ostringstream out;
  out << std::fixed << std::setprecision(digits) << value;
  return out.str();
}

// One report_timing column: its option name and its header title,
// in the default column order (the Tempus-style column model:
// the user picks the set and the order with -columns).
struct ReportColumn {
  const char* name;
  const char* title;
};

const ReportColumn kReportColumns[] = {
    {"point", "Point"}, {"cell", "Cell"}, {"edge", "Edge"},
    {"fanout", "Fanout"}, {"cap", "Cap"}, {"slew", "Slew"},
    {"incr", "Incr"}, {"arrival", "Arrival"},
};

// The report_timing usage line, shared by the command registration
// and its -help output so the two can never drift apart.
const char* kReportTimingUsage =
    "report_timing [-delay_type max|min] [-max_paths N] [-to "
    "<endpoint>] [-slack_lesser_than X] [-columns <list>] "
    "[-path_type end|summary|full] [-digits N] [-file <path>] "
    "[-scene <name>]";

std::string ColumnValue(const ReportColumn& column,
                        const analysis::PathPoint& point, int digits) {
  const std::string name = column.name;
  if (name == "point") return point.pin;
  if (name == "cell") return point.cell;
  if (name == "edge") return point.edge;
  if (name == "fanout") {
    return std::to_string(static_cast<long long>(point.fanout));
  }
  if (name == "cap") {
    return point.cap_pf < 0 ? "-" : FormatFixed(point.cap_pf, digits);
  }
  if (name == "slew") return FormatFixed(point.slew_ns, digits);
  if (name == "incr") return FormatFixed(point.incr_ns, digits);
  return FormatFixed(point.arrival_ns, digits);
}

// Renders one path: the header block (startpoint, endpoint,
// arrival, required, slack) plus, for the full path type, the
// point table in the requested columns. Times in nanoseconds,
// capacitance in picofarads.
std::string RenderPathReport(const analysis::PathReport& report,
                             const std::vector<ReportColumn>& columns,
                             const std::string& path_type, int digits) {
  std::string out;
  if (path_type == "end") {
    out += "Endpoint: " + report.endpoint + "  slack (" +
           (report.slack_ns < 0 ? "VIOLATED" : "MET") +
           "): " + FormatFixed(report.slack_ns, digits) + "\n";
    return out;
  }
  out += "Startpoint: " + report.startpoint + "\n";
  out += "Endpoint: " + report.endpoint + "\n";
  out += "data arrival time: " + FormatFixed(report.arrival_ns, digits) +
         "\n";
  out += "data required time: " + FormatFixed(report.required_ns, digits) +
         "\n";
  out += "slack (" + std::string(report.slack_ns < 0 ? "VIOLATED" : "MET") +
         "): " + FormatFixed(report.slack_ns, digits) + "\n";
  if (path_type == "full") {
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> header;
    for (const ReportColumn& column : columns) header.push_back(column.title);
    rows.push_back(header);
    for (const analysis::PathPoint& point : report.points) {
      std::vector<std::string> row;
      for (const ReportColumn& column : columns) {
        row.push_back(ColumnValue(column, point, digits));
      }
      rows.push_back(std::move(row));
    }
    std::vector<std::size_t> widths(columns.size(), 0);
    for (const auto& row : rows) {
      for (std::size_t c = 0; c < row.size(); ++c) {
        widths[c] = std::max(widths[c], row[c].size());
      }
    }
    for (const auto& row : rows) {
      for (std::size_t c = 0; c < row.size(); ++c) {
        if (c != 0) out += "  ";
        out += row[c];
        out += std::string(widths[c] - row[c].size(), ' ');
      }
      out += "\n";
    }
  }
  return out;
}

// The closure loop's candidate knowledge (Phase 2 unit 2.5):
// the sizing families and buffer masters of the database's
// library. The derivation itself lives with the ECO adapters
// (eos::eco::SizingFamilies and eos::eco::BufferMasters in
// src/eco/timing-eco), so the closure here and the manual
// per-cell edit commands share one definition by construction
// rather than by copy; this wrapper keeps the closure call site
// in the shape the L5 service consumes.
void DeriveClosureCandidates(
    const db::OdbDatabase& database,
    std::vector<std::vector<std::string>>* families,
    std::vector<std::string>* buffer_masters) {
  *families = eco::SizingFamilies(database);
  *buffer_masters = eco::BufferMasters(database);
}

// ---- SDC command family (Immediate unit 3) -------------------------
// Shared parsing for the SDC commands. Flags are exact tokens; a
// value is the next token unless it exactly matches a known flag,
// so negative numbers like -0.5 parse as values while a missing
// value before the next flag is an error. Unknown dash-led tokens
// are reported, never ignored, matching the core discipline above.

bool ParseDouble(const std::string& token, double& out) {
  const char* first = token.data();
  const char* last = first + token.size();
  const auto result = std::from_chars(first, last, out);
  return result.ec == std::errc() && result.ptr == last &&
         std::isfinite(out);
}

bool ParseInt(const std::string& token, long& out) {
  const char* first = token.data();
  const char* last = first + token.size();
  const auto result = std::from_chars(first, last, out);
  return result.ec == std::errc() && result.ptr == last;
}

// Formats a double for storage and display: std::to_string's six
// decimals with trailing zeros trimmed, so 10.5 stores as "10.5"
// and 0.853 as "0.853". Values with at most six decimals round-trip
// through ParseDouble exactly, which covers SDC magnitudes.
std::string FormatNum(double value) {
  std::string text = std::to_string(value);
  while (!text.empty() && text.back() == '0') text.pop_back();
  if (!text.empty() && text.back() == '.') text.pop_back();
  return text;
}

struct SdcFlagSpec {
  std::string name;
  int values;       // 0 = boolean, 1 = single value, 2 = pair
  bool repeatable;  // list flags accumulate across occurrences
};

class SdcOptions {
 public:
  // Parses args against specs. On success returns nullopt and the
  // parsed form is readable through Has/Value/Values/Positionals.
  // On failure returns the diagnostic to fail with.
  static std::optional<CommandResult> Parse(
      const std::vector<std::string>& args,
      const std::vector<SdcFlagSpec>& specs, const std::string& cmd,
      SdcOptions& out) {
    std::map<std::string, const SdcFlagSpec*> by_name;
    for (const SdcFlagSpec& spec : specs) by_name[spec.name] = &spec;
    const auto fail = [&cmd](const std::string& message) {
      return CommandResult::Fail(Diag::kInvalidArgument,
                                 cmd + ": " + message);
    };
    std::size_t i = 0;
    while (i < args.size()) {
      const std::string& tok = args[i];
      auto it = by_name.find(tok);
      if (it == by_name.end()) {
        if (!tok.empty() && tok[0] == '-') {
          return fail("unknown option: " + tok);
        }
        out.positionals_.push_back(tok);
        ++i;
        continue;
      }
      const SdcFlagSpec* spec = it->second;
      if (!spec->repeatable && out.seen_.count(spec->name) != 0) {
        return fail("option " + spec->name + " given twice");
      }
      out.seen_.insert(spec->name);
      if (spec->values == 0) {
        out.flags_.insert(spec->name);
        ++i;
        continue;
      }
      for (int k = 0; k < spec->values; ++k) {
        if (i + 1 + k >= args.size() ||
            by_name.count(args[i + 1 + k]) != 0) {
          return fail("option " + spec->name + " needs " +
                      std::to_string(spec->values) + " value(s)");
        }
        out.values_[spec->name].push_back(args[i + 1 + k]);
      }
      i += 1 + static_cast<std::size_t>(spec->values);
    }
    return std::nullopt;
  }

  bool Has(const std::string& flag) const {
    return flags_.count(flag) != 0;
  }
  bool Seen(const std::string& flag) const {
    return seen_.count(flag) != 0;
  }
  std::optional<std::string> Value(const std::string& flag) const {
    auto it = values_.find(flag);
    if (it == values_.end() || it->second.empty()) return std::nullopt;
    return it->second.front();
  }
  std::vector<std::string> Values(const std::string& flag) const {
    auto it = values_.find(flag);
    if (it == values_.end()) return {};
    return it->second;
  }
  const std::vector<std::string>& Positionals() const {
    return positionals_;
  }

 private:
  std::set<std::string> seen_;
  std::set<std::string> flags_;
  std::map<std::string, std::vector<std::string>> values_;
  std::vector<std::string> positionals_;
};

// Parses one option value as a double, failing with a message that
// names the option.
std::optional<CommandResult> ParseOptDouble(
    const SdcOptions& opts, const std::string& flag, const std::string& cmd,
    double& out) {
  const std::optional<std::string> text = opts.Value(flag);
  if (!text.has_value()) return std::nullopt;
  if (!ParseDouble(*text, out)) {
    return CommandResult::Fail(
        Diag::kInvalidArgument,
        cmd + ": option " + flag + " needs a number, got: " + *text);
  }
  return std::nullopt;
}

// Trims surrounding whitespace.
std::string TrimStr(const std::string& s) {
  const std::size_t first = s.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return "";
  const std::size_t last = s.find_last_not_of(" \t\r\n");
  return s.substr(first, last - first + 1);
}

// Forward declaration: defined with the collections helpers below.
// Expands one collection member to its SDC-addressable names.
bool MemberTargetNames(const CommandContext& ctx,
                       const CollectionMember& member,
                       std::vector<std::string>& out, std::string& error);

// Normalizes one target address to the object name the constraint
// store resolves: a bare name, a pin path "<instance>/<pin>", or a
// single-object get_ports/get_pins/get_nets/get_cells wrapper passed
// as one quoted argument. A wrapper naming several objects fails:
// one stored target per wrapper, so each binding stays honest.
std::optional<CommandResult> NormalizeTarget(const std::string& raw,
                                             const std::string& cmd,
                                             std::string& out) {
  std::string s = TrimStr(raw);
  if (s.size() >= 2 && s.front() == '[' && s.back() == ']') {
    s = TrimStr(s.substr(1, s.size() - 2));
  }
  static const char* kGets[] = {"get_ports ", "get_pins ", "get_nets ",
                                "get_cells "};
  for (const char* get : kGets) {
    const std::string prefix(get);
    if (s.rfind(prefix, 0) == 0) {
      s = TrimStr(s.substr(prefix.size()));
      break;
    }
  }
  if (s.empty()) {
    return CommandResult::Fail(Diag::kInvalidArgument,
                               cmd + ": empty target");
  }
  if (s.find_first_of(" \t{}") != std::string::npos) {
    return CommandResult::Fail(
        Diag::kInvalidArgument,
        cmd + ": one object per target; a list names several objects, "
              "pass them as separate arguments");
  }
  out = s;
  return std::nullopt;
}

// True when the token has the shape of a collection handle
// (eos_coll_ followed by digits). The handle namespace is
// reserved: such a token is never a plain design-object name, so
// an unminted one fails fast instead of silently becoming an
// unresolved target.
bool IsCollectionHandleShape(const std::string& s) {
  static const std::string kPrefix = "eos_coll_";
  if (s.rfind(kPrefix, 0) != 0 || s.size() == kPrefix.size()) {
    return false;
  }
  for (std::size_t i = kPrefix.size(); i < s.size(); ++i) {
    if (!std::isdigit(static_cast<unsigned char>(s[i]))) return false;
  }
  return true;
}

// Expands one raw token into target names. A token that is exactly
// a collection handle expands to its members' SDC-addressable
// names (design object names; for clock members, every target of
// the clock). Anything else normalizes to one name as before.
// This is the one place handle expansion lives, so every SDC
// command that takes targets accepts handles.
std::optional<CommandResult> ExpandTargetToken(
    const std::string& raw, const std::string& cmd,
    const CommandContext& ctx, std::vector<std::string>& out) {
  const std::string s = TrimStr(raw);
  const auto hit = ctx.collections.find(s);
  if (hit != ctx.collections.end()) {
    for (const CollectionMember& member : hit->second) {
      std::string error;
      if (!MemberTargetNames(ctx, member, out, error)) {
        return CommandResult::Fail(Diag::kInvalidConfiguration,
                                   cmd + ": collection " + s + ": " + error);
      }
    }
    return std::nullopt;
  }
  if (IsCollectionHandleShape(s)) {
    return CommandResult::Fail(Diag::kNotFound,
                               cmd + ": unknown collection: " + s);
  }
  std::string target;
  if (auto bad = NormalizeTarget(raw, cmd, target)) return bad;
  out.push_back(target);
  return std::nullopt;
}

// Normalizes every positional into target names, failing on the
// first bad one. Collection handles expand to their members.
std::optional<CommandResult> NormalizeTargets(
    const std::vector<std::string>& raw, const std::string& cmd,
    const CommandContext& ctx, std::vector<std::string>& out) {
  for (const std::string& token : raw) {
    if (auto bad = ExpandTargetToken(token, cmd, ctx, out)) return bad;
  }
  return std::nullopt;
}

// Stores one constraint per target, all sharing kind, names, and
// params, and renders one payload line per constraint in the
// established "constraint=<id> status=<word> target=<target>"
// shape, with bound objects and stored params appended.
std::string StoreTargets(
    CommandContext& ctx, db::ConstraintKind kind,
    const std::vector<std::string>& targets,
    const std::vector<std::string>& names,
    const std::vector<std::pair<std::string, std::string>>& params) {
  std::string payload;
  for (std::size_t i = 0; i < targets.size(); ++i) {
    const db::ConstraintId id = ctx.project.constraints.Add(
        kind, names[i], targets[i], *ctx.project.design, params);
    const db::Constraint* c = ctx.project.constraints.Find(id);
    if (!payload.empty()) payload += "\n";
    payload += "constraint=" + std::to_string(id) +
               " status=" + StatusWord(c->status) +
               " target=" + targets[i];
    if (c->status == db::BindingStatus::kBound) {
      payload += " object=" + IdStr(c->bound_object);
    }
    if (!params.empty()) {
      payload += " params=";
      for (std::size_t k = 0; k < params.size(); ++k) {
        if (k != 0) payload += ";";
        payload += params[k].first + "=" + params[k].second;
      }
    }
  }
  return payload;
}

// Drops every stored constraint of one kind carrying one name.
// Used by the clock commands' replace-by-default semantics and by
// group_path, where the name is the group's identity.
void ReplaceNamed(CommandContext& ctx, db::ConstraintKind kind,
                  const std::string& name) {
  std::vector<db::ConstraintId> dead;
  for (const db::Constraint& c : ctx.project.constraints.all()) {
    if (c.kind == kind && c.name == name) dead.push_back(c.id);
  }
  for (db::ConstraintId id : dead) ctx.project.constraints.Remove(id);
}

// ---- write_sdc (Immediate unit 8, review item I5) --------------------
// The writer emits the session constraint set as one SDC file, the
// single-scenario form: one file, the active scenario's view. It is
// a FROM-SCRATCH writer over ctx.project.constraints, not an exposure
// of the engine's WriteSdc.cc: the engine writer runs on file-origin
// constraints and drops positive set_clock_gating_check rows and the
// ideal commands (docs/read-sdc-audit.md section 8), while this one
// emits every row the session can express. File-origin constraints
// that were never authored in the session stay in their source file;
// that boundary is stated in docs/write-sdc.md, not hidden.
//   - One SDC command per stored row, in constraint-id order,
//     except clocks and group_path, which merge by name (upstream
//     replace semantics: a second create_clock or group_path with
//     the same name replaces the first unless -add is given).
//   - Targets render as explicit get_* collections for their bound
//     kind, so no wildcard or -of_objects form survives into the
//     file. A row whose target cannot be rendered is skipped and
//     reported, never guessed.
//   - No timestamp is written, so repeated writes are
//     byte-identical (repeatable-reports discipline, unit 1).

// One bound target rendered as an explicit SDC object expression.
struct WriteSdcTarget {
  std::string expr;  // e.g. [get_ports clk]
  std::string name;  // the bare object name
  ObjectKind kind = ObjectKind::kNone;
};

// A name that cannot be addressed unambiguously in SDC: glob
// characters stay active inside a get_* pattern even when quoted,
// and list-structure characters would split the argument. Such a
// row is skipped, never guessed.
bool WriteSdcNameIsAddressable(const std::string& name) {
  return name.find_first_of("*?[]{}$;\"\\ \t") == std::string::npos;
}

// Resolves one stored name to its design object, in the store's
// resolution order (ports, then nets, then instances, then pin
// paths), and renders it as an explicit get_* expression. Returns
// nullopt when the name resolves to nothing or cannot be addressed.
std::optional<WriteSdcTarget> WriteSdcResolveName(
    const db::Design& design, const std::string& name) {
  if (!WriteSdcNameIsAddressable(name)) return std::nullopt;
  WriteSdcTarget out;
  out.name = name;
  ObjectId id = design.Find(ObjectKind::kPort, name);
  if (!id.is_null()) {
    out.kind = ObjectKind::kPort;
    out.expr = "[get_ports " + name + "]";
    return out;
  }
  id = design.Find(ObjectKind::kNet, name);
  if (!id.is_null()) {
    out.kind = ObjectKind::kNet;
    out.expr = "[get_nets " + name + "]";
    return out;
  }
  id = design.Find(ObjectKind::kInstance, name);
  if (!id.is_null()) {
    out.kind = ObjectKind::kInstance;
    out.expr = "[get_cells " + name + "]";
    return out;
  }
  id = design.Find(ObjectKind::kPin, name);
  if (!id.is_null()) {
    out.kind = ObjectKind::kPin;
    out.expr = "[get_pins " + name + "]";
    return out;
  }
  return std::nullopt;
}

// Renders one stored row's target from its bound object id, so a
// name shared by two kinds still addresses the object the row bound
// to. Returns nullopt with the reason in `why` when the row cannot
// be emitted as an unambiguous object.
std::optional<WriteSdcTarget> WriteSdcTargetOf(const db::Design& design,
                                               const db::Constraint& c,
                                               std::string& why) {
  if (c.status == db::BindingStatus::kEmpty) {
    why = "empty target";
    return std::nullopt;
  }
  if (c.status != db::BindingStatus::kBound) {
    why = "unresolved target";
    return std::nullopt;
  }
  const ObjectId id = c.bound_object;
  WriteSdcTarget out;
  if (const db::PortRecord* port = design.FindPort(id)) {
    out.kind = ObjectKind::kPort;
    out.name = port->name;
    out.expr = "[get_ports " + port->name + "]";
  } else if (const db::PinRecord* pin = design.FindPin(id)) {
    out.kind = ObjectKind::kPin;
    out.name = pin->name;
    out.expr = "[get_pins " + pin->name + "]";
  } else if (const db::NetRecord* net = design.FindNet(id)) {
    out.kind = ObjectKind::kNet;
    out.name = net->name;
    out.expr = "[get_nets " + net->name + "]";
  } else if (const db::InstanceRecord* inst = design.FindInstance(id)) {
    out.kind = ObjectKind::kInstance;
    out.name = inst->name;
    out.expr = "[get_cells " + inst->name + "]";
  } else {
    why = "bound object has no readable kind";
    return std::nullopt;
  }
  if (!WriteSdcNameIsAddressable(out.name)) {
    why = "name cannot be addressed unambiguously";
    return std::nullopt;
  }
  return out;
}

// Renders several targets as one SDC object argument. One object:
// its collection. Several of one kind: one get_* call over a braced
// name list. Several of mixed kinds: a bare braced name list, which
// the upstream resolvers expand per name (a repeated option key
// overwrites upstream, so a flag per kind is not expressible).
std::string WriteSdcObjectList(
    const std::vector<WriteSdcTarget>& targets) {
  if (targets.empty()) return "";
  if (targets.size() == 1) return targets[0].expr;
  bool same_kind = true;
  for (std::size_t i = 1; i < targets.size(); ++i) {
    if (targets[i].kind != targets[0].kind) same_kind = false;
  }
  if (same_kind) {
    const char* getter = targets[0].kind == ObjectKind::kPort
                             ? "get_ports"
                             : (targets[0].kind == ObjectKind::kPin
                                    ? "get_pins"
                                    : (targets[0].kind == ObjectKind::kNet
                                           ? "get_nets"
                                           : "get_cells"));
    std::string out = "[" + std::string(getter) + " {";
    for (std::size_t i = 0; i < targets.size(); ++i) {
      if (i != 0) out += " ";
      out += targets[i].name;
    }
    out += "}]";
    return out;
  }
  std::string out = "{";
  for (std::size_t i = 0; i < targets.size(); ++i) {
    if (i != 0) out += " ";
    out += targets[i].name;
  }
  out += "}";
  return out;
}

// Splits a space-joined parameter list (group_path -from/-through,
// set_sense -clock) back into names.
std::vector<std::string> WriteSdcSplitList(const std::string& joined) {
  std::vector<std::string> out;
  std::istringstream in(joined);
  std::string item;
  while (in >> item) out.push_back(item);
  return out;
}

// The parameter signature: rows group together for merging only
// when kind, name, and the full ordered parameter list match.
std::string WriteSdcParamsSig(const db::Constraint& c) {
  std::string sig;
  for (const auto& pair : c.params) {
    if (!sig.empty()) sig += ";";
    sig += pair.first + "=" + pair.second;
  }
  return sig;
}

// One emitted SDC line, tagged with the first constraint id it
// carries so lines sort back into constraint order after the
// per-kind passes.
struct WriteSdcLine {
  std::size_t first_id = 0;
  std::string text;
};

// One skipped row, with the reason named.
struct WriteSdcSkip {
  std::size_t id = 0;
  std::string kind;
  std::string name;
  std::string target;
  std::string reason;
};

struct WriteSdcPlan {
  std::vector<WriteSdcLine> lines;
  std::vector<WriteSdcSkip> skipped;
  // Rows carried into the file (total rows minus skipped rows).
  std::size_t emitted = 0;
};

// One clock group: rows sharing kind, name, and parameters, merged
// into one create_clock / create_generated_clock line.
struct WriteSdcClockGroup {
  db::ConstraintKind kind = db::ConstraintKind::kClock;
  std::string name;
  std::vector<std::pair<std::string, std::string>> params;
  std::optional<WriteSdcTarget> source;
  std::vector<WriteSdcTarget> targets;
  std::size_t first_id = 0;
  bool add = false;
};

// One group_path group: rows sharing the group name, merged into
// one group_path line. The from/through lists and the endpoint role
// come from the first row's parameters.
struct WriteSdcPathGroup {
  std::vector<std::pair<std::string, std::string>> params;
  std::vector<WriteSdcTarget> targets;
  std::size_t first_id = 0;
};

// Renders one clock group as a single SDC line.
std::string WriteSdcClockLine(const WriteSdcClockGroup& group) {
  const auto param = [&group](const std::string& key) {
    for (const auto& pair : group.params) {
      if (pair.first == key) return pair.second;
    }
    return std::string();
  };
  std::string line;
  if (group.kind == db::ConstraintKind::kClock) {
    line = "create_clock -period " + param("period_ns");
    if (!param("waveform_rise_ns").empty() &&
        !param("waveform_fall_ns").empty()) {
      line += " -waveform {" + param("waveform_rise_ns") + " " +
              param("waveform_fall_ns") + "}";
    }
  } else {
    line = "create_generated_clock -source " + group.source->expr;
    if (!param("master_clock").empty()) {
      line += " -master_clock " + param("master_clock");
    }
    if (!param("divide_by").empty()) {
      line += " -divide_by " + param("divide_by");
    }
    if (!param("multiply_by").empty()) {
      line += " -multiply_by " + param("multiply_by");
    }
    if (param("invert") == "1") line += " -invert";
    if (param("combinational") == "1") line += " -combinational";
  }
  const bool need_name =
      group.add || group.targets.size() > 1 ||
      group.name != group.targets[0].name;
  if (need_name) line += " -name " + group.name;
  if (group.add) line += " -add";
  line += " " + WriteSdcObjectList(group.targets);
  return line;
}

// Plans the file: which rows emit, which lines they form, and which
// rows skip with what reason. The design may be null (no design
// open): then every row skips as "no design is open".
WriteSdcPlan WriteSdcPlanFor(const db::Design* design,
                             const db::ConstraintSet& constraints) {
  WriteSdcPlan plan;
  const std::vector<db::Constraint>& rows = constraints.all();
  auto skip = [&plan](const db::Constraint& c, const std::string& reason) {
    plan.skipped.push_back(WriteSdcSkip{
        c.id, ConstraintKindWord(c.kind), c.name, c.target_spec, reason});
  };
  if (design == nullptr) {
    for (const db::Constraint& c : rows) {
      skip(c, "no design is open");
    }
    return plan;
  }
  // Clocks and generated clocks merge by (kind, name, parameters).
  std::map<std::string, WriteSdcClockGroup> clock_groups;
  std::set<std::string> clock_names_seen;
  // group_path merges by name.
  std::map<std::string, WriteSdcPathGroup> path_groups;
  for (const db::Constraint& c : rows) {
    if (c.kind != db::ConstraintKind::kClock &&
        c.kind != db::ConstraintKind::kGeneratedClock &&
        c.kind != db::ConstraintKind::kGroupPath) {
      continue;
    }
    if (c.kind == db::ConstraintKind::kClock &&
        !c.Param("period_ns").has_value()) {
      skip(c, "construction record, not an SDC clock");
      continue;
    }
    std::string why;
    std::optional<WriteSdcTarget> target =
        WriteSdcTargetOf(*design, c, why);
    if (!target.has_value()) {
      skip(c, why);
      continue;
    }
    if (c.kind == db::ConstraintKind::kGroupPath) {
      WriteSdcPathGroup& group = path_groups[c.name];
      if (group.targets.empty()) {
        group.params = c.params;
        group.first_id = c.id;
      }
      group.targets.push_back(*target);
      continue;
    }
    // Clock targets are ports or pins only; upstream create_clock
    // takes pins and ports, never a net or a cell.
    if (target->kind != ObjectKind::kPort &&
        target->kind != ObjectKind::kPin) {
      skip(c, "clock target is not a port or pin");
      continue;
    }
    std::optional<WriteSdcTarget> source;
    if (c.kind == db::ConstraintKind::kGeneratedClock) {
      const std::optional<std::string> src = c.Param("source");
      if (!src.has_value()) {
        skip(c, "generated clock has no source");
        continue;
      }
      source = WriteSdcResolveName(*design, *src);
      if (!source.has_value()) {
        skip(c, "unresolvable source");
        continue;
      }
      if (source->kind != ObjectKind::kPort &&
          source->kind != ObjectKind::kPin) {
        skip(c, "source is not a pin or port");
        continue;
      }
    }
    const std::string key = std::string(ConstraintKindWord(c.kind)) + "|" +
                            c.name + "|" + WriteSdcParamsSig(c);
    auto it = clock_groups.find(key);
    if (it == clock_groups.end()) {
      WriteSdcClockGroup group;
      group.kind = c.kind;
      group.name = c.name;
      group.params = c.params;
      group.source = source;
      group.first_id = c.id;
      group.add = clock_names_seen.count(c.name) != 0;
      clock_names_seen.insert(c.name);
      group.targets.push_back(*target);
      clock_groups.emplace(key, std::move(group));
    } else {
      it->second.targets.push_back(*target);
    }
  }
  // Render the clock groups in first-row order.
  std::vector<const WriteSdcClockGroup*> ordered_clocks;
  for (const auto& pair : clock_groups) {
    ordered_clocks.push_back(&pair.second);
  }
  std::sort(ordered_clocks.begin(), ordered_clocks.end(),
            [](const WriteSdcClockGroup* a, const WriteSdcClockGroup* b) {
              return a->first_id < b->first_id;
            });
  for (const WriteSdcClockGroup* group : ordered_clocks) {
    plan.lines.push_back(
        WriteSdcLine{group->first_id, WriteSdcClockLine(*group)});
  }
  // Render the group_path groups in first-row order.
  std::vector<const WriteSdcPathGroup*> ordered_paths;
  for (const auto& pair : path_groups) {
    ordered_paths.push_back(&pair.second);
  }
  std::sort(ordered_paths.begin(), ordered_paths.end(),
            [](const WriteSdcPathGroup* a, const WriteSdcPathGroup* b) {
              return a->first_id < b->first_id;
            });
  for (const WriteSdcPathGroup* group : ordered_paths) {
    const auto param = [&group](const std::string& key) {
      for (const auto& pair : group->params) {
        if (pair.first == key) return pair.second;
      }
      return std::string();
    };
    // The endpoint role: stored since unit 8; older rows derive it
    // from the lists (targets equal the from list, the through list,
    // or neither, in which case they are the -to list).
    std::string role = param("endpoint");
    if (role.empty()) {
      const std::vector<std::string> from_names =
          WriteSdcSplitList(param("from"));
      const std::vector<std::string> through_names =
          WriteSdcSplitList(param("through"));
      const std::set<std::string> target_names = [&group] {
        std::set<std::string> names;
        for (const WriteSdcTarget& t : group->targets) {
          names.insert(t.name);
        }
        return names;
      }();
      const auto same_set = [](const std::vector<std::string>& list,
                               const std::set<std::string>& set) {
        if (list.size() != set.size()) return false;
        for (const std::string& item : list) {
          if (set.count(item) == 0) return false;
        }
        return true;
      };
      role = same_set(from_names, target_names)
                 ? "from"
                 : (same_set(through_names, target_names) ? "through"
                                                          : "to");
    }
    // Resolve the recorded lists; a name that no longer resolves
    // skips the whole group rather than emitting a line the reader
    // would fail on.
    const auto resolve_list =
        [&design](const std::string& joined,
                  std::vector<WriteSdcTarget>& out, std::string& bad) {
          for (const std::string& name : WriteSdcSplitList(joined)) {
            std::optional<WriteSdcTarget> resolved =
                WriteSdcResolveName(*design, name);
            if (!resolved.has_value()) {
              bad = name;
              return false;
            }
            out.push_back(*resolved);
          }
          return true;
        };
    std::vector<WriteSdcTarget> from_targets;
    std::vector<WriteSdcTarget> through_targets;
    std::string bad;
    bool ok = true;
    if (role != "from" && !param("from").empty()) {
      ok = resolve_list(param("from"), from_targets, bad);
    }
    if (ok && role != "through" && !param("through").empty()) {
      ok = resolve_list(param("through"), through_targets, bad);
    }
    if (!ok) {
      for (const db::Constraint& c : rows) {
        if (c.kind == db::ConstraintKind::kGroupPath &&
            c.name == param("group")) {
          skip(c, "unresolvable object " + bad);
        }
      }
      continue;
    }
    std::string line = "group_path -name " + param("group");
    if (role == "from") {
      line += " -from " + WriteSdcObjectList(group->targets);
    } else if (!from_targets.empty()) {
      line += " -from " + WriteSdcObjectList(from_targets);
    }
    if (role == "through") {
      line += " -through " + WriteSdcObjectList(group->targets);
    } else if (!through_targets.empty()) {
      line += " -through " + WriteSdcObjectList(through_targets);
    }
    if (role == "to") {
      line += " -to " + WriteSdcObjectList(group->targets);
    }
    if (!param("weight").empty()) {
      line += " -weight " + param("weight");
    }
    if (!param("critical_range").empty()) {
      line += " -critical_range " + param("critical_range");
    }
    plan.lines.push_back(WriteSdcLine{group->first_id, line});
  }
  // Every other emittable kind: one line per row, in id order.
  for (const db::Constraint& c : rows) {
    const auto param = [&c](const std::string& key) {
      return c.Param(key);
    };
    switch (c.kind) {
      case db::ConstraintKind::kClock:
      case db::ConstraintKind::kGeneratedClock:
      case db::ConstraintKind::kGroupPath:
        break;
      case db::ConstraintKind::kClockGatingCheck: {
        if (!param("setup_ns").has_value() &&
            !param("hold_ns").has_value()) {
          skip(c, "no stored parameters");
          break;
        }
        std::string why;
        std::optional<WriteSdcTarget> target =
            WriteSdcTargetOf(*design, c, why);
        if (!target.has_value()) {
          skip(c, why);
          break;
        }
        std::string line = "set_clock_gating_check";
        if (param("setup_ns").has_value()) {
          line += " -setup " + *param("setup_ns");
        }
        if (param("hold_ns").has_value()) {
          line += " -hold " + *param("hold_ns");
        }
        const std::string edge = param("edge").value_or("both");
        if (edge == "high") {
          line += " -high";
        } else if (edge == "low") {
          line += " -low";
        }
        line += " " + target->expr;
        plan.lines.push_back(WriteSdcLine{c.id, line});
        break;
      }
      case db::ConstraintKind::kDataCheck: {
        if (!param("from").has_value() ||
            (!param("setup_ns").has_value() &&
             !param("hold_ns").has_value())) {
          skip(c, "no stored parameters");
          break;
        }
        std::string why;
        std::optional<WriteSdcTarget> target =
            WriteSdcTargetOf(*design, c, why);
        if (!target.has_value()) {
          skip(c, why);
          break;
        }
        std::optional<WriteSdcTarget> from =
            WriteSdcResolveName(*design, *param("from"));
        if (!from.has_value()) {
          skip(c, "unresolvable from");
          break;
        }
        // Upstream takes one margin with -setup/-hold as flags, so
        // a row with both margins at different values emits two
        // lines; equal values emit one line with both flags.
        const bool has_setup = param("setup_ns").has_value();
        const bool has_hold = param("hold_ns").has_value();
        const bool split = has_setup && has_hold &&
                           *param("setup_ns") != *param("hold_ns");
        const auto emit = [&](bool setup_flag, bool hold_flag,
                              const std::string& margin) {
          std::string line = "set_data_check -from " + from->expr +
                             " -to " + target->expr;
          if (setup_flag) line += " -setup";
          if (hold_flag) line += " -hold";
          line += " " + margin;
          plan.lines.push_back(WriteSdcLine{c.id, line});
        };
        if (split) {
          emit(true, false, *param("setup_ns"));
          emit(false, true, *param("hold_ns"));
        } else if (has_setup) {
          emit(true, has_hold, *param("setup_ns"));
        } else {
          emit(false, true, *param("hold_ns"));
        }
        break;
      }
      case db::ConstraintKind::kMinPulseWidth: {
        if (!param("value_ns").has_value()) {
          skip(c, "no stored parameters");
          break;
        }
        std::string why;
        std::optional<WriteSdcTarget> target =
            WriteSdcTargetOf(*design, c, why);
        if (!target.has_value()) {
          skip(c, why);
          break;
        }
        std::string line = "set_min_pulse_width";
        const std::string edge = param("edge").value_or("both");
        if (edge == "high") {
          line += " -high";
        } else if (edge == "low") {
          line += " -low";
        }
        line += " " + *param("value_ns") + " " + target->expr;
        plan.lines.push_back(WriteSdcLine{c.id, line});
        break;
      }
      case db::ConstraintKind::kSense: {
        if (!param("sense").has_value()) {
          skip(c, "no stored parameters");
          break;
        }
        std::string why;
        std::optional<WriteSdcTarget> target =
            WriteSdcTargetOf(*design, c, why);
        if (!target.has_value()) {
          skip(c, why);
          break;
        }
        // Clock names are recorded, not bound: they must name a
        // clock row in this set, or the reader would warn and apply
        // the sense to no clock.
        std::vector<std::string> clocks;
        if (param("sense_clocks").has_value()) {
          clocks = WriteSdcSplitList(*param("sense_clocks"));
        }
        bool unknown_clock = false;
        for (const std::string& clock : clocks) {
          bool found = false;
          for (const db::Constraint& other : rows) {
            if ((other.kind == db::ConstraintKind::kClock ||
                 other.kind == db::ConstraintKind::kGeneratedClock) &&
                other.name == clock) {
              found = true;
              break;
            }
          }
          if (!found) {
            skip(c, "unknown clock " + clock);
            unknown_clock = true;
            break;
          }
        }
        if (unknown_clock) break;
        std::string line = "set_sense -type clock";
        const std::string sense = *param("sense");
        if (sense == "positive") {
          line += " -positive";
        } else if (sense == "negative") {
          line += " -negative";
        } else {
          line += " -stop_propagation";
        }
        if (!clocks.empty()) {
          line += " -clock {";
          for (std::size_t i = 0; i < clocks.size(); ++i) {
            if (i != 0) line += " ";
            line += clocks[i];
          }
          line += "}";
        }
        line += " " + target->expr;
        plan.lines.push_back(WriteSdcLine{c.id, line});
        break;
      }
      case db::ConstraintKind::kIdealNetwork: {
        std::string why;
        std::optional<WriteSdcTarget> target =
            WriteSdcTargetOf(*design, c, why);
        if (!target.has_value()) {
          skip(c, why);
          break;
        }
        std::string line = "set_ideal_network";
        if (param("no_propagate").value_or("") == "1") {
          line += " -no_propagate";
        }
        line += " " + target->expr;
        plan.lines.push_back(WriteSdcLine{c.id, line});
        break;
      }
      case db::ConstraintKind::kIdealLatency:
      case db::ConstraintKind::kIdealTransition: {
        if (!param("value_ns").has_value()) {
          skip(c, "no stored parameters");
          break;
        }
        std::string why;
        std::optional<WriteSdcTarget> target =
            WriteSdcTargetOf(*design, c, why);
        if (!target.has_value()) {
          skip(c, why);
          break;
        }
        std::string line =
            c.kind == db::ConstraintKind::kIdealLatency
                ? "set_ideal_latency"
                : "set_ideal_transition";
        const std::string edge = param("edge").value_or("both");
        if (edge == "rise") {
          line += " -rise";
        } else if (edge == "fall") {
          line += " -fall";
        }
        const std::string delay = param("delay").value_or("both");
        if (delay == "min") {
          line += " -min";
        } else if (delay == "max") {
          line += " -max";
        }
        line += " " + *param("value_ns") + " " + target->expr;
        plan.lines.push_back(WriteSdcLine{c.id, line});
        break;
      }
      case db::ConstraintKind::kMaxTimeBorrow: {
        if (!param("value_ns").has_value()) {
          skip(c, "no stored parameters");
          break;
        }
        std::string why;
        std::optional<WriteSdcTarget> target =
            WriteSdcTargetOf(*design, c, why);
        if (!target.has_value()) {
          skip(c, why);
          break;
        }
        plan.lines.push_back(WriteSdcLine{
            c.id, "set_max_time_borrow " + *param("value_ns") + " " +
                      target->expr});
        break;
      }
      default:
        // Kinds no command stores parameters for (input/output
        // delay, false path, multicycle, max/min delay, case
        // analysis): the row carries no semantics to emit, and
        // fabricating a command from a name and a target would be
        // a lie.
        skip(c, "no stored parameters");
        break;
    }
  }
  std::sort(plan.lines.begin(), plan.lines.end(),
            [](const WriteSdcLine& a, const WriteSdcLine& b) {
              return a.first_id < b.first_id;
            });
  std::sort(plan.skipped.begin(), plan.skipped.end(),
            [](const WriteSdcSkip& a, const WriteSdcSkip& b) {
              return a.id < b.id;
            });
  plan.emitted = rows.size() - plan.skipped.size();
  return plan;
}

// Renders the planned file text: header, one command per line, and
// the skip list as a footer so the file alone documents what it
// omits. No timestamp: repeated writes are byte-identical.
std::string WriteSdcRender(
    const WriteSdcPlan& plan,
    const std::vector<const db::Scenario*>& scenarios) {
  std::string text =
      "# EOS write_sdc: single-scenario form (Immediate unit 8, review "
      "item I5)\n";
  text += "# scenario: ";
  if (scenarios.empty()) {
    text += "(none)\n";
  } else {
    for (std::size_t i = 0; i < scenarios.size(); ++i) {
      if (i != 0) text += ", ";
      text += scenarios[i]->name;
    }
    text += "\n";
  }
  text += "# The constraint set is shared by all scenarios in this "
          "increment, so\n";
  text += "# this one file carries every scenario's constraints. No "
          "per-scenario\n";
  text += "# state exists to lose in a merge; per-scenario files "
          "follow the\n";
  text += "# MMMC view model (not built yet). No timestamp is written, "
          "so\n";
  text += "# repeated writes are byte-identical.\n";
  text += "# " + std::to_string(plan.emitted) + " constraints emitted, " +
          std::to_string(plan.skipped.size()) + " rows skipped.\n";
  if (!plan.lines.empty()) {
    text += "\n";
    for (const WriteSdcLine& line : plan.lines) {
      text += line.text + "\n";
    }
  }
  if (!plan.skipped.empty()) {
    text += "\n# Skipped rows (not emitted):\n";
    for (const WriteSdcSkip& skip : plan.skipped) {
      text += "#   skipped: " + skip.kind + " " + skip.name + " " +
              skip.target + " (" + skip.reason + ")\n";
    }
  }
  return text;
}

// Writes the text to path, gzipped when compress is set. Returns
// false with the reason in `why` when the file cannot be written.
bool WriteSdcWriteFile(const std::string& path, const std::string& text,
                       bool compress, std::string& why) {
  if (!compress) {
    std::ofstream out(path, std::ios::binary);
    if (!out) {
      why = "could not write file: " + path;
      return false;
    }
    out << text;
    out.flush();
    if (!out) {
      why = "could not write file: " + path;
      return false;
    }
    return true;
  }
  gzFile gz = gzopen(path.c_str(), "wb");
  if (gz == nullptr) {
    why = "could not write file: " + path;
    return false;
  }
  const int written =
      gzwrite(gz, text.data(), static_cast<unsigned int>(text.size()));
  const int closed = gzclose(gz);
  if (written < 0 ||
      static_cast<std::size_t>(written) != text.size() ||
      closed != Z_OK) {
    why = "could not write file: " + path;
    return false;
  }
  return true;
}

// ---- waivers (waiver-model unit) -------------------------------------
// The reporting-disposition helpers every waived report shares.
// A waiver never changes what the engine checks: these helpers
// only match already-computed violations against the project's
// waiver set, at report time. Matching is exact on kind, class,
// target, and scene; a waiver whose scene is empty matches every
// scene. The "today" every helper takes is the system date in
// UTC, read once per command.

// The waiver matching one violation, or null when none does.
const db::Waiver* WaiverFor(const db::WaiverSet& waivers,
                            db::WaiverKind kind, const std::string& klass,
                            const std::string& target,
                            const std::string& scene,
                            const std::string& today) {
  return waivers.Match(
      db::WaiverViolation{kind, klass, target, scene}, today);
}

// One endpoint-slack violation split into its unwaived and
// waived halves. waived_names maps each waived pin to the waiver
// that covers it, in violator order.
void SplitTimingViolators(
    const db::WaiverSet& waivers, const std::string& klass,
    const std::vector<analysis::EndpointSlack>& violators,
    const std::string& scene, const std::string& today,
    std::vector<analysis::EndpointSlack>& unwaived,
    std::vector<std::pair<analysis::EndpointSlack, std::string>>&
        waived) {
  for (const analysis::EndpointSlack& endpoint : violators) {
    const db::Waiver* waiver = WaiverFor(
        waivers, db::WaiverKind::kTiming, klass, endpoint.pin, scene,
        today);
    if (waiver == nullptr) {
      unwaived.push_back(endpoint);
    } else {
      waived.push_back({endpoint, waiver->name});
    }
  }
}

// The same split for an electrical (DRC) violator list.
void SplitDrcViolators(
    const db::WaiverSet& waivers, const std::string& klass,
    const std::vector<analysis::ElectricalViolation>& violators,
    const std::string& scene, const std::string& today,
    std::vector<analysis::ElectricalViolation>& unwaived,
    std::vector<std::pair<analysis::ElectricalViolation, std::string>>&
        waived) {
  for (const analysis::ElectricalViolation& violation : violators) {
    const db::Waiver* waiver = WaiverFor(
        waivers, db::WaiverKind::kTiming, klass, violation.pin, scene,
        today);
    if (waiver == nullptr) {
      unwaived.push_back(violation);
    } else {
      waived.push_back({violation, waiver->name});
    }
  }
}

// The footer a waived report carries: the names of the waivers of
// the given kind that matched nothing in this report and are not
// expired, in creation order, or "none". matched holds the names
// that did match, collected while the report split its
// violations. A waiver that matched nothing is not an error: it
// names a violation that is not present right now, and the footer
// says so instead of dropping it silently.
std::string WaiverUnmatchedNames(const db::WaiverSet& waivers,
                                 db::WaiverKind kind,
                                 const std::set<std::string>& matched,
                                 const std::string& today) {
  std::string out;
  for (const db::Waiver& waiver : waivers.all()) {
    if (waiver.kind != kind) continue;
    if (matched.count(waiver.name) != 0) continue;
    if (db::WaiverSet::StatusOf(waiver, 0, today) ==
        db::WaiverStatus::kExpired) {
      continue;
    }
    if (!out.empty()) out += ", ";
    out += waiver.name;
  }
  return out.empty() ? "none" : out;
}

// ---- check_timing (Immediate unit 4, review item I1) -----------------
// The constraint-completeness gate: the check the guides put
// before trusting any violation report. It runs FROM-SCRATCH over
// the session constraint set and the session design, and it is
// the EOS replacement for the internal OpenSTA CheckTiming, not
// a duplicate of it: OpenSTA's CheckTiming stays internal and
// unexposed, and this command never calls it. That matters
// because the two check different things: OpenSTA's checks the
// SDC file under a full STA session, while this one checks the
// constraints the user authored with eos:: commands, with no
// Liberty and no STA run required, so the gate can run before
// run_timing, where the guides put it.
//
// A check reports one of three statuses, and the summary never
// hides which one it is:
//   pass     the check ran and found nothing.
//   fail     the check ran and lists its findings.
//   not_run  the session model cannot express the check, and the
//            reason names the missing piece. A not_run check is
//            never counted as passing.
// The verdict follows the same honesty rule (review item H1: a
// clean verdict on an unchecked constraint set is forbidden):
//   pass       every selected check ran and passed.
//   fail       at least one selected check failed.
//   incomplete no check failed, but at least one selected check
//            did not run.
// The command returns Ok with the verdict in the payload in all
// three cases, like report_timing returns Ok with negative
// slack: the verdict is the gate, and a script that must stop
// on a failed gate tests verdict=. Findings never make the
// command fail, so the per-check payload stays available to
// scripts. Out of scope by the plan: check_constraints rule
// checking with waivers, and check_design.

// One check's outcome: pass, fail, or not_run, with its
// findings in sorted order. A not_run outcome carries the
// reason; a pass or fail outcome leaves it empty.
struct CheckTimingOutcome {
  std::string name;
  std::string status;
  std::vector<std::string> findings;
  std::string reason;
};

// One check_timing check: its name, whether it is in the
// PrimeTime default set, its runner (null when the session
// model cannot express it), and the reason it cannot run
// (empty when it can). The table order is the output order:
// the default set in PrimeTime order, then the optional set
// alphabetically.
struct CheckTimingCheck {
  const char* name;
  bool is_default;
  CheckTimingOutcome (*run)(const db::Design&,
                            const db::ConstraintSet&);
  const char* not_run_reason;
};

// Whether a bound constraint of the given kind targets this
// object. Only bound rows cover: an unresolved row names an
// object that does not exist, so it covers nothing.
bool CheckTimingCovered(const db::ConstraintSet& constraints, ObjectId object,
                        db::ConstraintKind kind) {
  for (const db::Constraint& c : constraints.all()) {
    if (c.status == db::BindingStatus::kBound &&
        c.bound_object == object && c.kind == kind) {
      return true;
    }
  }
  return false;
}

// Whether the named object exists in the design, as a port,
// net, instance, or pin.
bool CheckTimingObjectExists(const db::Design& design,
                             const std::string& name) {
  static const ObjectKind kKinds[] = {ObjectKind::kPort, ObjectKind::kNet,
                                      ObjectKind::kInstance,
                                      ObjectKind::kPin};
  for (ObjectKind kind : kKinds) {
    if (!design.Find(kind, name).is_null()) return true;
  }
  return false;
}

// The ports that are clock ports: targets of a bound clock or
// generated-clock row. A clock port needs no input delay.
std::set<std::uint32_t> CheckTimingClockPorts(
    const db::ConstraintSet& constraints) {
  std::set<std::uint32_t> ports;
  for (const db::Constraint& c : constraints.all()) {
    if (c.status != db::BindingStatus::kBound) continue;
    if (c.kind == db::ConstraintKind::kClock ||
        c.kind == db::ConstraintKind::kGeneratedClock) {
      ports.insert(c.bound_object.raw());
    }
  }
  return ports;
}

// Every top port that takes data in (input or inout, following
// OpenSTA's isAnyInput) and is not a clock port, without a bound
// input-delay constraint.
CheckTimingOutcome CheckTimingNoInputDelay(
    const db::Design& design, const db::ConstraintSet& constraints) {
  CheckTimingOutcome outcome;
  outcome.name = "no_input_delay";
  const std::set<std::uint32_t> clocks = CheckTimingClockPorts(constraints);
  for (const ObjectId id : EnumerateKind(design, ObjectKind::kPort)) {
    const db::PortRecord* port = design.FindPort(id);
    if (port == nullptr) continue;
    if (port->direction != db::Direction::kInput &&
        port->direction != db::Direction::kInout) {
      continue;
    }
    if (clocks.count(id.raw()) != 0) continue;
    if (CheckTimingCovered(constraints, id,
                           db::ConstraintKind::kInputDelay)) {
      continue;
    }
    outcome.findings.push_back(port->name + " missing bound input_delay");
  }
  std::sort(outcome.findings.begin(), outcome.findings.end());
  outcome.status = outcome.findings.empty() ? "pass" : "fail";
  return outcome;
}

// Every top port that drives data out (output or inout,
// following OpenSTA's isAnyOutput) without a bound
// output-delay constraint.
CheckTimingOutcome CheckTimingNoOutputDelay(
    const db::Design& design, const db::ConstraintSet& constraints) {
  CheckTimingOutcome outcome;
  outcome.name = "no_output_delay";
  for (const ObjectId id : EnumerateKind(design, ObjectKind::kPort)) {
    const db::PortRecord* port = design.FindPort(id);
    if (port == nullptr) continue;
    if (port->direction != db::Direction::kOutput &&
        port->direction != db::Direction::kInout) {
      continue;
    }
    if (CheckTimingCovered(constraints, id,
                           db::ConstraintKind::kOutputDelay)) {
      continue;
    }
    outcome.findings.push_back(port->name + " missing bound output_delay");
  }
  std::sort(outcome.findings.begin(), outcome.findings.end());
  outcome.status = outcome.findings.empty() ? "pass" : "fail";
  return outcome;
}

// Every top output port with no timing requirement on it at
// all: no bound output delay, max delay, or multicycle path.
// A false path counts as a deliberate exemption, not a missing
// requirement: the user stated the endpoint has no timing, so
// it is not reported as unconstrained.
CheckTimingOutcome CheckTimingUnconstrainedEndpoints(
    const db::Design& design, const db::ConstraintSet& constraints) {
  CheckTimingOutcome outcome;
  outcome.name = "unconstrained_endpoints";
  for (const ObjectId id : EnumerateKind(design, ObjectKind::kPort)) {
    const db::PortRecord* port = design.FindPort(id);
    if (port == nullptr) continue;
    if (port->direction != db::Direction::kOutput &&
        port->direction != db::Direction::kInout) {
      continue;
    }
    if (CheckTimingCovered(constraints, id,
                           db::ConstraintKind::kOutputDelay) ||
        CheckTimingCovered(constraints, id,
                           db::ConstraintKind::kMaxDelay) ||
        CheckTimingCovered(constraints, id,
                           db::ConstraintKind::kMulticyclePath) ||
        CheckTimingCovered(constraints, id,
                           db::ConstraintKind::kFalsePath)) {
      continue;
    }
    outcome.findings.push_back(port->name + " no covering constraint");
  }
  std::sort(outcome.findings.begin(), outcome.findings.end());
  outcome.status = outcome.findings.empty() ? "pass" : "fail";
  return outcome;
}

// Every generated clock whose definition is broken: a master
// clock that names no bound SDC clock row, a source pin that
// names no design object, or a target that never bound. The
// master must be a real SDC clock row (period_ns present,
// bound): a construction record (bind_clock) names a clock net
// but carries no period, so it cannot be a master.
CheckTimingOutcome CheckTimingGeneratedClocks(
    const db::Design& design, const db::ConstraintSet& constraints) {
  CheckTimingOutcome outcome;
  outcome.name = "generated_clocks";
  for (const db::Constraint& c : constraints.all()) {
    if (c.kind != db::ConstraintKind::kGeneratedClock) continue;
    if (c.status != db::BindingStatus::kBound) {
      outcome.findings.push_back(c.name + " target " + c.target_spec +
                                 " is unresolved");
      continue;
    }
    const std::optional<std::string> master = c.Param("master_clock");
    const bool combinational =
        c.Param("combinational").has_value() &&
        *c.Param("combinational") == "1";
    if (!combinational && master.has_value()) {
      bool defined = false;
      for (const db::Constraint& m : constraints.all()) {
        if (m.kind == db::ConstraintKind::kClock &&
            m.status == db::BindingStatus::kBound && m.name == *master &&
            m.Param("period_ns").has_value()) {
          defined = true;
          break;
        }
      }
      if (!defined) {
        outcome.findings.push_back(c.name + " master clock " + *master +
                                   " is not defined");
      }
    }
    const std::optional<std::string> source = c.Param("source");
    if (source.has_value() && !CheckTimingObjectExists(design, *source)) {
      outcome.findings.push_back(c.name + " source " + *source +
                                 " does not exist in the design");
    }
  }
  std::sort(outcome.findings.begin(), outcome.findings.end());
  outcome.status = outcome.findings.empty() ? "pass" : "fail";
  return outcome;
}

// Every multicycle-path row that never bound. Multicycle rows
// carry no setup or hold values in the session model, so an
// unbound target is the only checkable finding.
CheckTimingOutcome CheckTimingMulticyclePath(
    const db::Design& design, const db::ConstraintSet& constraints) {
  (void)design;
  CheckTimingOutcome outcome;
  outcome.name = "multicycle_path";
  for (const db::Constraint& c : constraints.all()) {
    if (c.kind != db::ConstraintKind::kMulticyclePath) continue;
    if (c.status == db::BindingStatus::kBound) continue;
    outcome.findings.push_back(c.name + " target " + c.target_spec +
                               " is unresolved");
  }
  std::sort(outcome.findings.begin(), outcome.findings.end());
  outcome.status = outcome.findings.empty() ? "pass" : "fail";
  return outcome;
}

const CheckTimingCheck kCheckTimingChecks[] = {
    {"generated_clocks", true, &CheckTimingGeneratedClocks, ""},
    {"loops", true, nullptr,
     "the design model carries no pin directions, so combinational "
     "cycles cannot be traced"},
    {"no_driving_cell", true, nullptr,
     "the session model has no driving-cell constraint"},
    {"no_input_delay", true, &CheckTimingNoInputDelay, ""},
    {"no_output_delay", true, &CheckTimingNoOutputDelay, ""},
    {"partial_input_delay", true, nullptr,
     "input-delay rows carry no clock association"},
    {"pulse_clock_cell_type", true, nullptr,
     "the session model has no clock cell types"},
    {"unconstrained_endpoints", true, &CheckTimingUnconstrainedEndpoints, ""},
    {"case_analysis", false, nullptr,
     "case-analysis rows carry no value"},
    {"clock_crossing", false, nullptr,
     "the design model has no clock domains"},
    {"gated_clock", false, nullptr,
     "the design model has no clock-gating structure"},
    {"multiple_clock", false, nullptr,
     "the design model has no sequential elements"},
    {"multicycle_path", false, &CheckTimingMulticyclePath, ""},
};

const CheckTimingCheck* FindCheckTimingCheck(const std::string& name) {
  for (const CheckTimingCheck& check : kCheckTimingChecks) {
    if (name == check.name) return &check;
  }
  return nullptr;
}

// The known check names, comma separated, for failure messages.
std::string CheckTimingKnownChecks() {
  std::string out;
  for (const CheckTimingCheck& check : kCheckTimingChecks) {
    if (!out.empty()) out += ", ";
    out += check.name;
  }
  return out;
}

CheckTimingOutcome CheckTimingNotRun(const CheckTimingCheck& check) {
  CheckTimingOutcome outcome;
  outcome.name = check.name;
  outcome.status = "not_run";
  outcome.reason = check.not_run_reason;
  return outcome;
}

// ---- waiver evaluation (waiver-model unit) -----------------------
// What list_waivers and waiver_coverage report: each waiver's
// match count against the current violations, whether its kind's
// inputs were evaluated at all, and its derived status. The
// violation inputs are the same ones the reports use, rebuilt
// here so the two commands never depend on a report having run:
// timing violations come from the most recent run_timing (none
// when no run has happened), check violations come from running
// the check runners fresh over the current design and
// constraints (pure, cheap, deterministic), and coverage
// violations come from running AnalyzeCoverage fresh, but only
// when at least one coverage waiver exists, because that is a
// full analysis per scene. A kind whose inputs did not run
// reports evaluated=false and matches=0, never an error.

// The object a check_timing finding is about: the first token
// of the finding string. Every runner writes "<object>
// <reason...>", so the object is the port, pin, or constraint
// name the finding names, and a check waiver's target matches
// exactly that.
std::string CheckTimingFindingObject(const std::string& finding) {
  const std::size_t space = finding.find(' ');
  return space == std::string::npos ? finding
                                    : finding.substr(0, space);
}

// One waiver's evaluation, in the set's creation order.
struct WaiverEvaluation {
  std::size_t matches = 0;
  bool evaluated = false;
  db::WaiverStatus status = db::WaiverStatus::kUnmatched;
};

struct WaiverEvaluations {
  std::vector<WaiverEvaluation> per_waiver;
  std::size_t active = 0;
  std::size_t unmatched = 0;
  std::size_t expired = 0;
};

WaiverEvaluations EvaluateWaivers(CommandContext& ctx) {
  const std::string today = db::TodayUtc();
  const db::WaiverSet& waivers = ctx.project.waivers;
  std::vector<db::WaiverViolation> violations;
  const bool timing_evaluated = !ctx.timing.last_results.empty();
  if (timing_evaluated) {
    for (const analysis::SceneResult& result : ctx.timing.last_results) {
      const std::string& scene = result.scenario.name;
      for (const analysis::EndpointSlack& endpoint :
           result.setup_violating_endpoints) {
        violations.push_back(db::WaiverViolation{
            db::WaiverKind::kTiming, "max_delay", endpoint.pin, scene});
      }
      for (const analysis::EndpointSlack& endpoint :
           result.hold_violating_endpoints) {
        violations.push_back(db::WaiverViolation{
            db::WaiverKind::kTiming, "min_delay", endpoint.pin, scene});
      }
      const auto drc_violations =
          [&](const char* klass,
              const std::vector<analysis::ElectricalViolation>& list) {
            for (const analysis::ElectricalViolation& violation : list) {
              violations.push_back(db::WaiverViolation{
                  db::WaiverKind::kTiming, klass, violation.pin, scene});
            }
          };
      drc_violations("max_transition", result.max_transition_violators);
      drc_violations("max_capacitance", result.max_capacitance_violators);
      drc_violations("max_fanout", result.max_fanout_violators);
    }
  }
  const bool check_evaluated = ctx.HasDesign();
  if (check_evaluated) {
    for (const CheckTimingCheck& check : kCheckTimingChecks) {
      if (check.run == nullptr) continue;
      const CheckTimingOutcome outcome =
          check.run(*ctx.project.design, ctx.project.constraints);
      for (const std::string& finding : outcome.findings) {
        violations.push_back(db::WaiverViolation{
            db::WaiverKind::kCheck, check.name,
            CheckTimingFindingObject(finding), ""});
      }
    }
  }
  bool coverage_evaluated = false;
  const bool has_coverage =
      std::any_of(waivers.all().begin(), waivers.all().end(),
                  [](const db::Waiver& waiver) {
                    return waiver.kind == db::WaiverKind::kCoverage;
                  });
  if (has_coverage) {
    bool from_odb = false;
    std::vector<analysis::SceneAnalysis> scenes;
    if (!BuildTimingScenes(ctx, from_odb, scenes)) {
      analysis::TimingService service;
      const Result<std::vector<analysis::CoverageResult>> analyzed =
          from_odb
              ? service.AnalyzeCoverage(*ctx.timing.odb, ctx.timing.sdc_path,
                                        scenes, ctx.timing.sdc_pin_map)
              : service.AnalyzeCoverage(
                    analysis::VerilogDesign{ctx.timing.verilog_path,
                                            ctx.timing.top_cell,
                                            ctx.timing.sdc_path},
                    scenes);
      if (analyzed.ok()) {
        coverage_evaluated = true;
        for (const analysis::CoverageResult& result : analyzed.value()) {
          for (const analysis::CoveragePin& pin : result.pins) {
            if (pin.tested) continue;
            violations.push_back(db::WaiverViolation{
                db::WaiverKind::kCoverage, pin.check_type, pin.pin,
                result.scenario.name});
          }
        }
      }
    }
  }
  WaiverEvaluations out;
  for (const db::Waiver& waiver : waivers.all()) {
    WaiverEvaluation evaluation;
    evaluation.evaluated =
        waiver.kind == db::WaiverKind::kTiming
            ? timing_evaluated
            : (waiver.kind == db::WaiverKind::kCheck
                   ? check_evaluated
                   : coverage_evaluated);
    evaluation.matches = waivers.MatchesFor(waiver, violations, today);
    evaluation.status =
        db::WaiverSet::StatusOf(waiver, evaluation.matches, today);
    switch (evaluation.status) {
      case db::WaiverStatus::kActive: ++out.active; break;
      case db::WaiverStatus::kUnmatched: ++out.unmatched; break;
      case db::WaiverStatus::kExpired: ++out.expired; break;
    }
    out.per_waiver.push_back(evaluation);
  }
  return out;
}

// ---- report_clock (Immediate unit 5, review item I2) ----------------
// The clock inventory, PrimeTime-adjacent: the Clock, Period,
// Waveform, Attrs, Sources table plus the generated-clock table
// (Timing Constraints U-2022.12 ch. 2, PrimeTime T-2022.03 ch. 7).
// It runs FROM-SCRATCH over the session constraint set: SDC clocks
// are kClock rows carrying period_ns, generated clocks are
// kGeneratedClock rows, and construction records (bind_clock) are
// kClock rows without a period. Nothing here reads the SDC file
// recorded by read_sdc: that path stores the file path only, so
// clocks defined in an SDC file do not appear until a later unit
// wires file constraints into the session (see
// docs/sdc-commands.md). The report never invents a number: a
// period or waveform that cannot be derived from stored data
// renders as "-", and the -skew column reports the stored clock
// uncertainty: "none" unless read_sdc wired a
// set_clock_uncertainty value onto the clock's rows (there is
// still no interactive set_clock_uncertainty command). Does NOT
// include report_clock_timing (clock-network summary and
// skew); that is a separate item.

// One clock entry in the report_clock main table: stored rows that
// render identically (same name, same kind, same effective period
// and waveform), with their sources merged. Rows that differ in
// any displayed value stay separate rows, so a name stacked with
// -add under two periods is never collapsed into one number.
struct ReportClockEntry {
  std::string name;
  bool generated = false;
  bool unresolved = false;  // any row in the group never bound
  std::vector<std::string> sources;  // target specs, insertion order
  std::optional<double> period_ns;
  std::optional<double> rise_ns;
  std::optional<double> fall_ns;
  // The setup uncertainty stored on the group's rows
  // (uncertainty_setup_ns, wired by read_sdc from
  // set_clock_uncertainty), or nullopt when no row carries
  // one: rendered "none".
  std::optional<double> uncertainty_setup_ns;
};

// One row of the generated-clock table: a generated-clock
// definition with its master and its waveform modification.
// Generated sources merge within a group; the master source is
// looked up from the master clock's own rows.
struct ReportGeneratedEntry {
  std::string name;
  std::string master_clock;  // empty for a combinational clock
  std::string master_source;  // "-" when the master is not defined
  std::vector<std::string> sources;  // generated targets, insertion order
  std::string modification;  // divide_by(n), multiply_by(n), invert,
                             // combinational, in that order
};

// The effective period and waveform of a clock by name.
struct ReportClockTiming {
  double period_ns = 0;
  double rise_ns = 0;
  double fall_ns = 0;
};

// The effective waveform of an SDC clock row: the stored waveform
// when given, else the SDC default {0 period/2}. The default is
// SDC semantics, not an invented value: create_clock without
// -waveform defines a clock whose first edge is at 0 and whose
// second edge is at half the period.
bool ReportClockWaveform(const db::Constraint& clock, double period_ns,
                         double& rise_ns, double& fall_ns) {
  const std::optional<std::string> rise = clock.Param("waveform_rise_ns");
  const std::optional<std::string> fall = clock.Param("waveform_fall_ns");
  if (!rise.has_value() && !fall.has_value()) {
    rise_ns = 0.0;
    fall_ns = period_ns / 2.0;
    return true;
  }
  if (!rise.has_value() || !fall.has_value()) return false;
  return ParseDouble(*rise, rise_ns) && ParseDouble(*fall, fall_ns);
}

std::optional<ReportClockTiming> ReportClockGeneratedTiming(
    const db::ConstraintSet& constraints, const db::Constraint& c,
    std::set<db::ConstraintId>& seen);

// The effective period and waveform of a clock by name: the stored
// values for an SDC clock, the derived values for a generated
// clock. Returns nullopt when the clock is not defined, its
// master is not defined, or its waveform cannot be represented
// as one {rise fall} pair. `seen` holds the generated rows
// already on the derivation path, by constraint id: a cycle
// yields unknown, never a loop. An SDC row wins over a generated
// row sharing the name: the direct definition governs. The
// cycle set is by id, not by name, because one name can carry
// both an SDC row and a generated row: a generated clock whose
// master shares its name derives from the SDC row, which is a
// different row and not a cycle.
std::optional<ReportClockTiming> ReportClockTimingOf(
    const db::ConstraintSet& constraints, const std::string& name,
    std::set<db::ConstraintId>& seen) {
  for (const db::Constraint& c : constraints.all()) {
    if (c.kind != db::ConstraintKind::kClock || c.name != name) continue;
    const std::optional<std::string> period = c.Param("period_ns");
    if (!period.has_value()) continue;
    double period_ns = 0.0;
    if (!ParseDouble(*period, period_ns)) return std::nullopt;
    ReportClockTiming timing;
    timing.period_ns = period_ns;
    if (!ReportClockWaveform(c, period_ns, timing.rise_ns,
                             timing.fall_ns)) {
      return std::nullopt;
    }
    return timing;
  }
  for (const db::Constraint& c : constraints.all()) {
    if (c.kind != db::ConstraintKind::kGeneratedClock || c.name != name) {
      continue;
    }
    return ReportClockGeneratedTiming(constraints, c, seen);
  }
  return std::nullopt;
}

// The effective period and waveform of one generated-clock row,
// derived from its own master and waveform modification. The
// period scales by divide_by over multiply_by (1 when absent);
// a combinational clock keeps the master period. The waveform
// scales by the same factor. Inversion moves the high interval
// [rise, fall) to [fall, rise + period), which is one {rise
// fall} pair only when the master rise is 0 and the master fall
// is below the period, which the default waveform satisfies.
std::optional<ReportClockTiming> ReportClockGeneratedTiming(
    const db::ConstraintSet& constraints, const db::Constraint& c,
    std::set<db::ConstraintId>& seen) {
  // A generated row deriving from itself is a cycle: unknown,
  // never a loop. The check is by constraint id, so a master
  // that shares this row's name but is a different row (an SDC
  // row, or another generated row) still resolves.
  if (seen.count(c.id) != 0) return std::nullopt;
  seen.insert(c.id);
  const std::optional<std::string> master = c.Param("master_clock");
  if (!master.has_value()) return std::nullopt;
  const std::optional<ReportClockTiming> master_timing =
      ReportClockTimingOf(constraints, *master, seen);
  if (!master_timing.has_value()) return std::nullopt;
  double factor = 1.0;
  const std::optional<std::string> divide = c.Param("divide_by");
  const std::optional<std::string> multiply = c.Param("multiply_by");
  long divide_by = 0;
  long multiply_by = 0;
  if (divide.has_value() && !ParseInt(*divide, divide_by)) {
    return std::nullopt;
  }
  if (multiply.has_value() && !ParseInt(*multiply, multiply_by)) {
    return std::nullopt;
  }
  if (divide_by != 0) factor *= static_cast<double>(divide_by);
  if (multiply_by != 0) factor /= static_cast<double>(multiply_by);
  ReportClockTiming timing;
  timing.period_ns = master_timing->period_ns * factor;
  timing.rise_ns = master_timing->rise_ns * factor;
  timing.fall_ns = master_timing->fall_ns * factor;
  if (c.Param("invert").has_value()) {
    if (timing.rise_ns != 0.0 || timing.fall_ns >= timing.period_ns) {
      return std::nullopt;
    }
    const double rise = timing.fall_ns;
    timing.fall_ns = timing.period_ns;
    timing.rise_ns = rise;
  }
  return timing;
}

// The source objects of a clock by name: the target specs of its
// stored rows, joined with spaces, or "-" when no row names it.
std::string ReportClockSourcesOf(const db::ConstraintSet& constraints,
                                 const std::string& name) {
  std::string out;
  for (const db::Constraint& c : constraints.all()) {
    if (c.name != name) continue;
    if (c.kind != db::ConstraintKind::kClock &&
        c.kind != db::ConstraintKind::kGeneratedClock) {
      continue;
    }
    if (!out.empty()) out += " ";
    out += c.target_spec;
  }
  return out.empty() ? "-" : out;
}

// Appends a target to a source list once, keeping first-seen order.
void ReportClockAddSource(std::vector<std::string>& sources,
                          const std::string& target) {
  if (std::find(sources.begin(), sources.end(), target) ==
      sources.end()) {
    sources.push_back(target);
  }
}

// The main-table entries, grouped so rows that render identically
// merge and rows that differ stay separate, sorted by name with an
// SDC entry before a generated entry sharing the name.
std::vector<ReportClockEntry> ReportClockEntries(
    const db::ConstraintSet& constraints) {
  std::vector<ReportClockEntry> entries;
  const auto find_entry = [&entries](const std::string& name,
                                     bool generated,
                                     std::optional<double> period_ns,
                                     std::optional<double> rise_ns,
                                     std::optional<double> fall_ns) {
    for (ReportClockEntry& entry : entries) {
      if (entry.name == name && entry.generated == generated &&
          entry.period_ns == period_ns && entry.rise_ns == rise_ns &&
          entry.fall_ns == fall_ns) {
        return &entry;
      }
    }
    return static_cast<ReportClockEntry*>(nullptr);
  };
  for (const db::Constraint& c : constraints.all()) {
    if (c.kind == db::ConstraintKind::kClock) {
      const std::optional<std::string> period = c.Param("period_ns");
      if (!period.has_value()) continue;  // construction record
      double period_ns = 0.0;
      if (!ParseDouble(*period, period_ns)) continue;
      double rise_ns = 0.0;
      double fall_ns = 0.0;
      if (!ReportClockWaveform(c, period_ns, rise_ns, fall_ns)) continue;
      ReportClockEntry* entry = find_entry(
          c.name, false, period_ns, rise_ns, fall_ns);
      if (entry == nullptr) {
        entries.push_back(ReportClockEntry());
        entry = &entries.back();
        entry->name = c.name;
        entry->generated = false;
        entry->period_ns = period_ns;
        entry->rise_ns = rise_ns;
        entry->fall_ns = fall_ns;
      }
      if (c.status != db::BindingStatus::kBound) entry->unresolved = true;
      if (!entry->uncertainty_setup_ns.has_value()) {
        if (const std::optional<std::string> uncertainty =
                c.Param("uncertainty_setup_ns")) {
          double value = 0.0;
          if (ParseDouble(*uncertainty, value)) {
            entry->uncertainty_setup_ns = value;
          }
        }
      }
      ReportClockAddSource(entry->sources, c.target_spec);
    } else if (c.kind == db::ConstraintKind::kGeneratedClock) {
      // Derive from this row's own definition, not from the name:
      // a name carrying both an SDC row and a generated row
      // derives the generated entry from its master.
      std::set<db::ConstraintId> seen;
      const std::optional<ReportClockTiming> timing =
          ReportClockGeneratedTiming(constraints, c, seen);
      std::optional<double> period_ns;
      std::optional<double> rise_ns;
      std::optional<double> fall_ns;
      if (timing.has_value()) {
        period_ns = timing->period_ns;
        rise_ns = timing->rise_ns;
        fall_ns = timing->fall_ns;
      }
      ReportClockEntry* entry =
          find_entry(c.name, true, period_ns, rise_ns, fall_ns);
      if (entry == nullptr) {
        entries.push_back(ReportClockEntry());
        entry = &entries.back();
        entry->name = c.name;
        entry->generated = true;
        entry->period_ns = period_ns;
        entry->rise_ns = rise_ns;
        entry->fall_ns = fall_ns;
      }
      if (c.status != db::BindingStatus::kBound) entry->unresolved = true;
      if (!entry->uncertainty_setup_ns.has_value()) {
        if (const std::optional<std::string> uncertainty =
                c.Param("uncertainty_setup_ns")) {
          double value = 0.0;
          if (ParseDouble(*uncertainty, value)) {
            entry->uncertainty_setup_ns = value;
          }
        }
      }
      ReportClockAddSource(entry->sources, c.target_spec);
    }
  }
  std::sort(entries.begin(), entries.end(),
            [](const ReportClockEntry& a, const ReportClockEntry& b) {
              if (a.name != b.name) return a.name < b.name;
              return !a.generated && b.generated;
            });
  return entries;
}

// The waveform modification of one generated-clock row, in the
// fixed order divide_by, multiply_by, invert, combinational.
std::string ReportClockModification(const db::Constraint& c) {
  std::string out;
  const std::optional<std::string> divide = c.Param("divide_by");
  if (divide.has_value()) out += "divide_by(" + *divide + ")";
  const std::optional<std::string> multiply = c.Param("multiply_by");
  if (multiply.has_value()) {
    if (!out.empty()) out += " ";
    out += "multiply_by(" + *multiply + ")";
  }
  if (c.Param("invert").has_value()) {
    if (!out.empty()) out += " ";
    out += "invert";
  }
  if (c.Param("combinational").has_value()) {
    if (!out.empty()) out += " ";
    out += "combinational";
  }
  return out;
}

// The generated-clock table entries, grouped so identical rows
// merge and rows that differ stay separate, sorted by name.
std::vector<ReportGeneratedEntry> ReportGeneratedEntries(
    const db::ConstraintSet& constraints) {
  std::vector<ReportGeneratedEntry> entries;
  for (const db::Constraint& c : constraints.all()) {
    if (c.kind != db::ConstraintKind::kGeneratedClock) continue;
    const std::string master =
        c.Param("master_clock").value_or("");
    const std::string modification = ReportClockModification(c);
    ReportGeneratedEntry* entry = nullptr;
    for (ReportGeneratedEntry& candidate : entries) {
      if (candidate.name == c.name &&
          candidate.master_clock == master &&
          candidate.modification == modification) {
        entry = &candidate;
        break;
      }
    }
    if (entry == nullptr) {
      entries.push_back(ReportGeneratedEntry());
      entry = &entries.back();
      entry->name = c.name;
      entry->master_clock = master;
      entry->master_source =
          master.empty() ? "-"
                         : ReportClockSourcesOf(constraints, master);
      entry->modification = modification;
    }
    ReportClockAddSource(entry->sources, c.target_spec);
  }
  std::sort(entries.begin(), entries.end(),
            [](const ReportGeneratedEntry& a,
               const ReportGeneratedEntry& b) {
              if (a.name != b.name) return a.name < b.name;
              return a.master_clock < b.master_clock;
            });
  return entries;
}

// Renders one table: a header row, a dash line, the data rows,
// and a closing dash line. Columns pad to the widest cell, two
// spaces between columns, left aligned, following the
// report_timing table shape.
std::string ReportClockRenderTable(
    std::vector<std::vector<std::string>> rows) {
  if (rows.empty()) return "";
  const std::size_t cols = rows[0].size();
  std::vector<std::size_t> widths(cols, 0);
  for (const auto& row : rows) {
    for (std::size_t i = 0; i < row.size(); ++i) {
      widths[i] = std::max(widths[i], row[i].size());
    }
  }
  std::size_t width = 0;
  for (std::size_t i = 0; i < cols; ++i) width += widths[i];
  width += 2 * (cols - 1);
  std::string out;
  for (std::size_t r = 0; r < rows.size(); ++r) {
    for (std::size_t i = 0; i < cols; ++i) {
      if (i != 0) out += "  ";
      out += rows[r][i];
      out += std::string(widths[i] - rows[r][i].size(), ' ');
    }
    out += "\n";
    if (r == 0) out += std::string(width, '-') + "\n";
  }
  out += std::string(width, '-') + "\n";
  return out;
}

// Joins sources into the vendor "{a b}" form.
std::string ReportClockBrace(const std::vector<std::string>& sources) {
  std::string out = "{";
  for (std::size_t i = 0; i < sources.size(); ++i) {
    if (i != 0) out += " ";
    out += sources[i];
  }
  out += "}";
  return out;
}

  // Selects the scenes for a check-specific report and runs
  // the analysis for them: BuildTimingScenes plus the -scene
  // filter, then one AnalyzeCheckReports call. Returns the
  // failing CommandResult on any error, or nullopt with scenes
  // and analyzed filled in.
  std::optional<CommandResult> AnalyzeCheckReportsScenes(
      CommandContext& ctx, const char* command,
      const SdcOptions& opts,
      std::vector<analysis::SceneAnalysis>& scenes,
      std::vector<analysis::CheckReportsResult>& analyzed) {
    bool from_odb = false;
    if (auto bad = BuildTimingScenes(ctx, from_odb, scenes)) {
      return bad;
    }
    if (opts.Seen("-scene")) {
      const std::string wanted = *opts.Value("-scene");
      std::vector<analysis::SceneAnalysis> selected;
      for (const analysis::SceneAnalysis& scene : scenes) {
        if (scene.scenario.name == wanted) {
          selected.push_back(scene);
        }
      }
      if (selected.empty()) {
        return CommandResult::Fail(
            Diag::kNotFound,
            std::string(command) + ": unknown scenario: " + wanted);
      }
      scenes = std::move(selected);
    }
    analysis::TimingService service;
    const Result<std::vector<analysis::CheckReportsResult>> result =
        from_odb
            ? service.AnalyzeCheckReports(*ctx.timing.odb,
                                          ctx.timing.sdc_path, scenes,
                                          ctx.timing.sdc_pin_map)
            : service.AnalyzeCheckReports(
                  analysis::VerilogDesign{ctx.timing.verilog_path,
                                          ctx.timing.top_cell,
                                          ctx.timing.sdc_path},
                  scenes);
    if (!result.ok()) return FromStatus(result.status());
    analyzed = std::move(result).value();
    return std::nullopt;
  }

  // Parses -delay_type for the check-specific reports that take
  // it: max selects the setup (max) kind, min the hold (min)
  // kind, and absence selects both. Returns nullopt for both.
  std::optional<CommandResult> ParseCheckDelayType(
      const SdcOptions& opts, const char* command,
      std::optional<analysis::CheckKind>& kind) {
    kind = std::nullopt;
    if (!opts.Seen("-delay_type")) return std::nullopt;
    const std::string delay_type = *opts.Value("-delay_type");
    if (delay_type == "max") {
      kind = analysis::CheckKind::kSetup;
    } else if (delay_type == "min") {
      kind = analysis::CheckKind::kHold;
    } else {
      return CommandResult::Fail(
          Diag::kInvalidArgument,
          std::string(command) +
              ": -delay_type must be max or min, got: " + delay_type);
    }
    return std::nullopt;
  }

  // Writes a check-specific report's text to -file when the
  // option was given. Returns the failing CommandResult when
  // the file cannot be written, or nullopt.
  std::optional<CommandResult> WriteCheckReportFile(
      const SdcOptions& opts, const std::string& text) {
    if (!opts.Seen("-file")) return std::nullopt;
    const std::string file = *opts.Value("-file");
    std::ofstream out(file);
    if (!out) {
      return CommandResult::Fail(Diag::kIoError,
                                 "could not write file: " + file);
    }
    out << text;
    out.close();
    if (!out) {
      return CommandResult::Fail(Diag::kIoError,
                                 "could not write file: " + file);
    }
    return std::nullopt;
  }

// ---- collections C1-C3 (Immediate unit 11, review items C1-C3) ------
// The collection contract (docs/collections.md): handles over
// design objects and clocks, a -filter language, a documented
// per-class attribute set, algebra, and lifetime rules across
// restore, rollback, and abort. C4 (path collections as report
// inputs) is deliberately not built here.

// Clock names in the session: SDC clocks (kClock rows carrying
// period_ns) and generated clocks (kGeneratedClock rows), deduped,
// sorted. Construction records (bind_clock: kClock without a
// period) are not clocks.
std::vector<std::string> CollectionClockNames(const CommandContext& ctx) {
  std::set<std::string> names;
  for (const db::Constraint& c : ctx.project.constraints.all()) {
    if (c.kind == db::ConstraintKind::kGeneratedClock) {
      names.insert(c.name);
    } else if (c.kind == db::ConstraintKind::kClock &&
               c.Param("period_ns").has_value()) {
      names.insert(c.name);
    }
  }
  return std::vector<std::string>(names.begin(), names.end());
}

bool CollectionClockExists(const CommandContext& ctx,
                           const std::string& name) {
  for (const std::string& known : CollectionClockNames(ctx)) {
    if (known == name) return true;
  }
  return false;
}

// The display name of a collection member: the design name, or the
// clock name, or the path's scene:endpoint#rank. "<deleted>" when
// the member no longer resolves. A path member owns its data, so
// it always resolves.
std::string CollectionDisplayName(const CommandContext& ctx,
                                  const CollectionMember& member) {
  if (member.IsPath()) return member.path->DisplayName();
  if (member.IsClock()) {
    return CollectionClockExists(ctx, member.clock)
               ? member.clock
               : std::string("<deleted>");
  }
  if (!ctx.HasDesign()) return std::string("<deleted>");
  const std::string name = ctx.project.design->NameOf(member.object);
  return name.empty() ? std::string("<deleted>") : name;
}

std::string CollectionMemberKey(const CollectionMember& member) {
  if (member.IsPath()) return member.path->Key();
  if (member.IsClock()) return "clock:" + member.clock;
  return "obj:" + std::to_string(member.object.raw());
}

// Deterministic order: display name, clocks after design objects
// on a name tie, then raw id. Path members with the same display
// name (a setup and a hold path over one endpoint, merged by
// algebra) order by their member key, so the key's kind keeps
// them distinct instead of collapsing to one. Every collection is
// stored in this order, so index, compare, and iteration mean the
// same thing every run. Duplicates are removed.
void SortCollectionMembers(const CommandContext& ctx,
                           std::vector<CollectionMember>& members) {
  std::sort(members.begin(), members.end(),
            [&ctx](const CollectionMember& a, const CollectionMember& b) {
              const std::string an = CollectionDisplayName(ctx, a);
              const std::string bn = CollectionDisplayName(ctx, b);
              if (an != bn) return an < bn;
              if (a.IsClock() != b.IsClock()) return !a.IsClock();
              if (a.IsPath() && b.IsPath()) {
                return CollectionMemberKey(a) < CollectionMemberKey(b);
              }
              if (a.IsPath() != b.IsPath()) return !a.IsPath();
              return a.object.raw() < b.object.raw();
            });
  members.erase(std::unique(members.begin(), members.end()),
                members.end());
}

// Mints a handle for a member list: sorts, dedups, stores, and
// returns the handle. Handles are never reused within a context.
std::string MintCollection(CommandContext& ctx,
                           std::vector<CollectionMember> members) {
  SortCollectionMembers(ctx, members);
  const std::string handle =
      "eos_coll_" + std::to_string(ctx.next_collection++);
  ctx.collections[handle] = std::move(members);
  return handle;
}

// Mints a handle keeping the caller's order: dedups, keeping the
// first occurrence, but does not re-sort by name. sort_collection
// and filter_collection use this so an attribute sort (or a prior
// sort feeding a filter) survives the mint; every other minter
// uses MintCollection and its deterministic name order.
std::string MintCollectionOrdered(CommandContext& ctx,
                                  std::vector<CollectionMember> members) {
  std::vector<CollectionMember> kept;
  for (const CollectionMember& member : members) {
    if (std::find(kept.begin(), kept.end(), member) == kept.end()) {
      kept.push_back(member);
    }
  }
  const std::string handle =
      "eos_coll_" + std::to_string(ctx.next_collection++);
  ctx.collections[handle] = std::move(kept);
  return handle;
}

// The "collection=<handle> count=<n>" payload for a minted handle.
std::string CollectionPayload(const CommandContext& ctx,
                              const std::string& handle) {
  const auto it = ctx.collections.find(handle);
  const std::size_t count =
      it == ctx.collections.end() ? 0 : it->second.size();
  return "collection=" + handle + " count=" + std::to_string(count);
}

// Whether a cell name denotes a sequential cell (Yosys types):
// the generic $dff/$adff/$dlatch/$sr families and the tech-mapped
// $_DFF_/$_DLATCH_/$_SR_ families. Exact names for the generic
// cells, prefixes for the mapped ones. Liberty DFF cells named by
// hand are not classified; see docs/collections.md.
bool IsSequentialCellName(const std::string& name) {
  static const char* kExact[] = {"$dff",  "$adff",   "$aldff", "$sdff",
                                 "$dffe", "$adffe",  "$aldffe", "$sdffe",
                                 "$dffsr", "$adffsr", "$dlatch", "$dlatchsr",
                                 "$sr"};
  for (const char* cell : kExact) {
    if (name == cell) return true;
  }
  static const char* kPrefix[] = {"$_DFF_", "$_DLATCH_", "$_SR_"};
  for (const char* prefix : kPrefix) {
    if (name.rfind(prefix, 0) == 0) return true;
  }
  return false;
}

const char* CollectionObjectClass(const CollectionMember& member) {
  if (member.IsPath()) return "path";
  if (member.IsClock()) return "clock";
  switch (member.object.kind()) {
    case ObjectKind::kCell: return "cell";
    case ObjectKind::kInstance: return "instance";
    case ObjectKind::kNet: return "net";
    case ObjectKind::kPort: return "port";
    case ObjectKind::kPin: return "pin";
    default: return "object";
  }
}

// The documented per-class attribute set, in the order the
// unknown-attribute error lists it.
std::vector<std::string> CollectionClassAttributes(const char* cls) {
  const std::string kind(cls);
  std::vector<std::string> attrs = {"name", "full_name", "object_class"};
  if (kind == "cell") {
    attrs.push_back("is_macro");
  } else if (kind == "instance") {
    attrs.push_back("cell");
    attrs.push_back("is_register");
  } else if (kind == "net") {
    attrs.push_back("fanout");
  } else if (kind == "port") {
    attrs.push_back("direction");
  } else if (kind == "pin") {
    attrs.push_back("instance");
    attrs.push_back("pin");
    attrs.push_back("net");
  } else if (kind == "clock") {
    attrs.push_back("period");
    attrs.push_back("waveform");
    attrs.push_back("is_generated");
    attrs.push_back("source");
    attrs.push_back("master_clock");
  } else if (kind == "path") {
    attrs.push_back("endpoint");
    attrs.push_back("startpoint");
    attrs.push_back("slack");
    attrs.push_back("arrival");
    attrs.push_back("required");
    attrs.push_back("delay_type");
    attrs.push_back("scene");
    attrs.push_back("group");
    attrs.push_back("points");
    attrs.push_back("rank");
  }
  return attrs;
}

std::string CollectionJoinAttributes(
    const std::vector<std::string>& attrs) {
  std::string out;
  for (const std::string& attr : attrs) {
    if (!out.empty()) out += ", ";
    out += attr;
  }
  return out;
}

// Reads one intrinsic attribute. Returns nullopt when the attribute
// does not exist for the member's class; an empty string is a real
// value (an underivable period, a clock with no master), not a
// missing attribute. Clock periods and waveforms reuse
// ReportClockTimingOf, so there is exactly one derivation.
std::optional<std::string> CollectionIntrinsicAttribute(
    const CommandContext& ctx, const CollectionMember& member,
    const std::string& attribute) {
  const char* cls = CollectionObjectClass(member);
  const std::string kind(cls);
  if (attribute == "name" || attribute == "full_name") {
    return CollectionDisplayName(ctx, member);
  }
  if (attribute == "object_class") return std::string(cls);
  if (member.IsPath()) {
    // Intrinsic path attributes read the stored report and
    // selection record: no design or constraint lookup. The
    // numbers format like every other numeric attribute, so the
    // filter grammar's numeric compare applies.
    const PathMember& path = *member.path;
    if (attribute == "endpoint") return path.report.endpoint;
    if (attribute == "startpoint") return path.report.startpoint;
    if (attribute == "slack") return FormatNum(path.report.slack_ns);
    if (attribute == "arrival") return FormatNum(path.report.arrival_ns);
    if (attribute == "required") {
      return FormatNum(path.report.required_ns);
    }
    if (attribute == "delay_type") return path.kind;
    if (attribute == "scene") return path.scene;
    if (attribute == "group") return path.group;
    if (attribute == "points") {
      return std::to_string(path.report.points.size());
    }
    if (attribute == "rank") return std::to_string(path.rank);
    return std::nullopt;
  }
  if (member.IsClock()) {
    if (kind != "clock") return std::nullopt;
    if (attribute == "period" || attribute == "waveform") {
      std::set<db::ConstraintId> seen;
      const std::optional<ReportClockTiming> timing =
          ReportClockTimingOf(ctx.project.constraints, member.clock, seen);
      if (!timing.has_value()) return std::string("");
      if (attribute == "period") return FormatNum(timing->period_ns);
      return "{" + FormatNum(timing->rise_ns) + " " +
             FormatNum(timing->fall_ns) + "}";
    }
    if (attribute == "is_generated") {
      for (const db::Constraint& c : ctx.project.constraints.all()) {
        if (c.name == member.clock &&
            c.kind == db::ConstraintKind::kGeneratedClock) {
          return std::string("true");
        }
      }
      return std::string("false");
    }
    if (attribute == "source") {
      return ReportClockSourcesOf(ctx.project.constraints, member.clock);
    }
    if (attribute == "master_clock") {
      for (const db::Constraint& c : ctx.project.constraints.all()) {
        if (c.name == member.clock &&
            c.kind == db::ConstraintKind::kGeneratedClock) {
          const std::optional<std::string> master =
              c.Param("master_clock");
          return master.has_value() ? *master : std::string("");
        }
      }
      return std::string("");
    }
    return std::nullopt;
  }
  if (!ctx.HasDesign()) return std::nullopt;
  const db::Design& design = *ctx.project.design;
  const ObjectId id = member.object;
  if (kind == "cell") {
    const db::CellRecord* cell = design.FindCell(id);
    if (cell == nullptr) return std::nullopt;
    if (attribute == "is_macro") return cell->is_macro ? "true" : "false";
    return std::nullopt;
  }
  if (kind == "instance") {
    const db::InstanceRecord* inst = design.FindInstance(id);
    if (inst == nullptr) return std::nullopt;
    if (attribute == "cell") {
      const db::CellRecord* cell = design.FindCell(inst->cell);
      return cell == nullptr ? std::string("") : cell->name;
    }
    if (attribute == "is_register") {
      const db::CellRecord* cell = design.FindCell(inst->cell);
      return cell != nullptr && IsSequentialCellName(cell->name) ? "true"
                                                                : "false";
    }
    return std::nullopt;
  }
  if (kind == "net") {
    if (design.FindNet(id) == nullptr) return std::nullopt;
    if (attribute == "fanout") {
      std::size_t count = 0;
      for (const ObjectId pin : EnumerateKind(design, ObjectKind::kPin)) {
        const db::PinRecord* record = design.FindPin(pin);
        if (record != nullptr && record->net == id) ++count;
      }
      return std::to_string(count);
    }
    return std::nullopt;
  }
  if (kind == "port") {
    const db::PortRecord* port = design.FindPort(id);
    if (port == nullptr) return std::nullopt;
    if (attribute == "direction") {
      switch (port->direction) {
        case db::Direction::kInput: return std::string("in");
        case db::Direction::kOutput: return std::string("out");
        case db::Direction::kInout: return std::string("inout");
      }
    }
    return std::nullopt;
  }
  if (kind == "pin") {
    const db::PinRecord* pin = design.FindPin(id);
    if (pin == nullptr) return std::nullopt;
    if (attribute == "instance") return design.NameOf(pin->instance);
    if (attribute == "pin") return pin->pin_name;
    if (attribute == "net") {
      return pin->net.is_null() ? std::string("")
                                : design.NameOf(pin->net);
    }
    return std::nullopt;
  }
  return std::nullopt;
}

// Reads one attribute for filter and sort evaluation: a user
// attribute when set, else the intrinsic value, else the empty
// string. Filters over optional user attributes compare against
// the empty string instead of failing, so `dont_touch == ""`
// matches objects never tagged.
std::string CollectionFilterValue(const CommandContext& ctx,
                                  const CollectionMember& member,
                                  const std::string& attribute) {
  const auto uit = ctx.user_attributes.find(CollectionMemberKey(member));
  if (uit != ctx.user_attributes.end()) {
    const auto ait = uit->second.find(attribute);
    if (ait != uit->second.end()) return ait->second;
  }
  const std::optional<std::string> intrinsic =
      CollectionIntrinsicAttribute(ctx, member, attribute);
  return intrinsic.has_value() ? *intrinsic : std::string("");
}

// Whether an attribute name is known anywhere: intrinsic to some
// class, or set as a user attribute on some member. Filters and
// sorts fail fast on a name known nowhere, so a typo fails
// instead of matching nothing.
bool CollectionKnownAttribute(const CommandContext& ctx,
                              const std::string& attribute) {
  static const char* kClasses[] = {"cell", "instance", "net",
                                   "port", "pin",  "clock", "path"};
  for (const char* cls : kClasses) {
    for (const std::string& known : CollectionClassAttributes(cls)) {
      if (known == attribute) return true;
    }
  }
  for (const auto& pair : ctx.user_attributes) {
    if (pair.second.count(attribute) != 0) return true;
  }
  return false;
}

// ---- the -filter language (C2) --------------------------------------
// Grammar: or := and ("||" and)*; and := term ("&&" term)*;
// term := "(" or ")" | attribute op value; op is ==, !=, <, <=, >,
// >=, =~, !~. Values are bare tokens or double-quoted strings.
// Numeric compare when both sides parse as doubles, else string
// compare for ==, !=, =~, !~; ordering ops on non-numbers fail.
struct FilterNode {
  enum class Kind { kAnd, kOr, kCompare } kind = Kind::kCompare;
  std::string attribute;
  std::string op;
  std::string value;
  std::vector<std::unique_ptr<FilterNode>> children;
};

struct FilterParser {
  std::string text;
  std::size_t pos = 0;
  std::string error;

  explicit FilterParser(const std::string& expr) : text(expr) {}

  void SkipSpace() {
    while (pos < text.size() &&
           (text[pos] == ' ' || text[pos] == '\t')) {
      ++pos;
    }
  }

  bool Take(const char* word) {
    SkipSpace();
    const std::size_t len = std::string(word).size();
    if (text.compare(pos, len, word) != 0) return false;
    pos += len;
    return true;
  }

  std::optional<std::string> TakeToken() {
    SkipSpace();
    if (pos >= text.size()) return std::nullopt;
    if (text[pos] == '"') {
      ++pos;
      std::string out;
      while (pos < text.size() && text[pos] != '"') {
        if (text[pos] == '\\' && pos + 1 < text.size()) {
          ++pos;
        }
        out += text[pos++];
      }
      if (pos >= text.size()) {
        error = "unterminated quoted string in filter: " + text;
        return std::nullopt;
      }
      ++pos;
      return out;
    }
    const std::size_t start = pos;
    while (pos < text.size()) {
      const char c = text[pos];
      if (c == ' ' || c == '\t' || c == '(' || c == ')' || c == '"' ||
          c == '<' || c == '>' || c == '=' || c == '!') {
        break;
      }
      if (c == '&' || c == '|') break;
      ++pos;
    }
    if (pos == start) {
      error = "expected a value in filter: " + text;
      return std::nullopt;
    }
    return text.substr(start, pos - start);
  }

  std::unique_ptr<FilterNode> ParseOr() {
    std::unique_ptr<FilterNode> left = ParseAnd();
    if (left == nullptr) return nullptr;
    while (true) {
      if (!Take("||")) return left;
      std::unique_ptr<FilterNode> right = ParseAnd();
      if (right == nullptr) return nullptr;
      std::unique_ptr<FilterNode> node(new FilterNode());
      node->kind = FilterNode::Kind::kOr;
      node->children.push_back(std::move(left));
      node->children.push_back(std::move(right));
      left = std::move(node);
    }
  }

  std::unique_ptr<FilterNode> ParseAnd() {
    std::unique_ptr<FilterNode> left = ParseTerm();
    if (left == nullptr) return nullptr;
    while (true) {
      if (!Take("&&")) return left;
      std::unique_ptr<FilterNode> right = ParseTerm();
      if (right == nullptr) return nullptr;
      std::unique_ptr<FilterNode> node(new FilterNode());
      node->kind = FilterNode::Kind::kAnd;
      node->children.push_back(std::move(left));
      node->children.push_back(std::move(right));
      left = std::move(node);
    }
  }

  std::unique_ptr<FilterNode> ParseTerm() {
    SkipSpace();
    if (pos < text.size() && text[pos] == '(') {
      ++pos;
      std::unique_ptr<FilterNode> inner = ParseOr();
      if (inner == nullptr) return nullptr;
      SkipSpace();
      if (pos >= text.size() || text[pos] != ')') {
        error = "missing closing parenthesis in filter: " + text;
        return nullptr;
      }
      ++pos;
      return inner;
    }
    const std::optional<std::string> attribute = TakeToken();
    if (!attribute.has_value()) return nullptr;
    SkipSpace();
    static const char* kOps[] = {"==", "!=", "<=", ">=", "=~", "!~",
                                 "<",  ">"};
    std::string op;
    for (const char* candidate : kOps) {
      if (Take(candidate)) {
        op = candidate;
        break;
      }
    }
    if (op.empty()) {
      error = "expected an operator after '" + *attribute +
              "' in filter: " + text;
      return nullptr;
    }
    const std::optional<std::string> value = TakeToken();
    if (!value.has_value()) return nullptr;
    std::unique_ptr<FilterNode> node(new FilterNode());
    node->kind = FilterNode::Kind::kCompare;
    node->attribute = *attribute;
    node->op = op;
    node->value = *value;
    return node;
  }
};

std::unique_ptr<FilterNode> ParseFilter(const std::string& expr,
                                        std::string& error) {
  FilterParser parser(expr);
  std::unique_ptr<FilterNode> root = parser.ParseOr();
  if (root == nullptr) {
    error = parser.error.empty() ? "cannot parse filter: " + expr
                                 : parser.error;
    return nullptr;
  }
  parser.SkipSpace();
  if (parser.pos != expr.size()) {
    error = "unexpected text after filter: " + expr;
    return nullptr;
  }
  return root;
}

void CollectFilterAttributes(const FilterNode& node,
                             std::set<std::string>& attrs) {
  if (node.kind == FilterNode::Kind::kCompare) {
    attrs.insert(node.attribute);
    return;
  }
  for (const auto& child : node.children) {
    CollectFilterAttributes(*child, attrs);
  }
}

// Evaluates one filter node for one member. Returns false with
// error set when an ordering comparison meets non-numbers; a plain
// non-match returns false with error clear.
bool EvalFilterNode(const FilterNode& node, const CommandContext& ctx,
                    const CollectionMember& member, std::string& error) {
  if (node.kind == FilterNode::Kind::kAnd) {
    for (const auto& child : node.children) {
      if (!EvalFilterNode(*child, ctx, member, error)) return false;
      if (!error.empty()) return false;
    }
    return true;
  }
  if (node.kind == FilterNode::Kind::kOr) {
    for (const auto& child : node.children) {
      std::string child_error;
      if (EvalFilterNode(*child, ctx, member, child_error)) return true;
      if (!child_error.empty()) {
        error = child_error;
        return false;
      }
    }
    return false;
  }
  const std::string actual =
      CollectionFilterValue(ctx, member, node.attribute);
  double actual_num = 0.0;
  double value_num = 0.0;
  const bool numeric = ParseDouble(actual, actual_num) &&
                       ParseDouble(node.value, value_num);
  if (node.op == "==") return actual == node.value;
  if (node.op == "!=") return actual != node.value;
  if (node.op == "=~") return GlobMatch(node.value, actual);
  if (node.op == "!~") return !GlobMatch(node.value, actual);
  if (!numeric) {
    error = "cannot compare '" + node.attribute + "' as numbers: '" +
            actual + "' vs '" + node.value + "'";
    return false;
  }
  if (node.op == "<") return actual_num < value_num;
  if (node.op == "<=") return actual_num <= value_num;
  if (node.op == ">") return actual_num > value_num;
  if (node.op == ">=") return actual_num >= value_num;
  error = "unknown filter operator: " + node.op;
  return false;
}

// Applies a parsed filter to a member list, keeping matches in
// stored order. Returns the failing result when evaluation fails.
std::optional<CommandResult> ApplyFilter(
    const CommandContext& ctx, const FilterNode& filter,
    std::vector<CollectionMember>& members) {
  std::vector<CollectionMember> kept;
  for (const CollectionMember& member : members) {
    std::string error;
    if (!EvalFilterNode(filter, ctx, member, error)) {
      if (!error.empty()) {
        return CommandResult::Fail(Diag::kInvalidConfiguration, error);
      }
      continue;
    }
    kept.push_back(member);
  }
  members = std::move(kept);
  return std::nullopt;
}

// ---- get_* option parsing (C1/C2) -----------------------------------
// Parses [pattern] plus -filter <expr> and -of_objects <handle> in
// any order. Unknown flags and extra positionals fail fast. The
// -filter value is one argument: in Tcl it is braced, in the GUI
// console double-quoted.
struct GetQueryOptions {
  std::string pattern = "*";
  std::optional<std::string> filter;
  std::optional<std::string> of_objects;
};

std::optional<CommandResult> ParseGetQuery(
    const std::vector<std::string>& args, const std::string& cmd,
    GetQueryOptions& out) {
  const std::string usage = cmd +
                            " [-filter <expr>] [-of_objects <collection>] "
                            "[pattern]";
  bool saw_pattern = false;
  for (std::size_t i = 0; i < args.size(); ++i) {
    const std::string& arg = args[i];
    if (arg == "-filter" || arg == "-of_objects") {
      if (i + 1 >= args.size()) {
        return CommandResult::Fail(
            Diag::kInvalidConfiguration,
            "usage: eos::" + usage + " (" + arg + " needs a value)");
      }
      if (arg == "-filter") {
        if (out.filter.has_value()) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "usage: eos::" + usage + " (-filter given twice)");
        }
        out.filter = args[++i];
      } else {
        if (out.of_objects.has_value()) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "usage: eos::" + usage + " (-of_objects given twice)");
        }
        out.of_objects = args[++i];
      }
      continue;
    }
    if (!arg.empty() && arg[0] == '-') {
      return CommandResult::Fail(Diag::kInvalidConfiguration,
                                 "usage: eos::" + usage +
                                     " (unknown option: " + arg + ")");
    }
    if (saw_pattern) {
      return CommandResult::Fail(Diag::kInvalidConfiguration,
                                 "usage: eos::" + usage +
                                     " (one pattern only)");
    }
    saw_pattern = true;
    out.pattern = arg;
  }
  return std::nullopt;
}

// ---- traversal (C2) ---------------------------------------------------
// Expands one -of_objects source member into target members.
// get_pins: from instances (their pins), nets (pins on them), pins
// (themselves). get_nets: from pins (their nets), instances (nets
// of their pins), nets (themselves). get_cells: from pins (owning
// instances), nets (instances with pins on them), instances
// (themselves). get_clocks: from ports, nets, pins (clocks bound
// to those objects). Any other source kind fails fast naming it.
bool TraverseOne(const CommandContext& ctx, const CollectionMember& source,
                 const std::string& target, std::vector<CollectionMember>& out,
                 std::string& error) {
  if (!ctx.HasDesign()) {
    error = "no design is open (see eos::create_design)";
    return false;
  }
  const db::Design& design = *ctx.project.design;
  const char* source_class = CollectionObjectClass(source);
  if (source.IsPath()) {
    // Paths are valid sources: the traversal reads the stored
    // report's point pins against the design. A point pin the
    // design does not hold fails naming the path and the pin,
    // rather than silently dropping a point.
    const PathMember& path = *source.path;
    const auto point_pin = [&design, &path](
                               const analysis::PathPoint& point,
                               ObjectId& pin, std::string& error) {
      pin = design.Find(ObjectKind::kPin, point.pin);
      if (pin.is_null()) {
        error = "path " + path.DisplayName() + " has point pin " +
                point.pin + " not present in the design";
        return false;
      }
      return true;
    };
    if (target == "pin") {
      for (const analysis::PathPoint& point : path.report.points) {
        ObjectId pin;
        if (!point_pin(point, pin, error)) return false;
        out.push_back(CollectionMember::Design(pin));
      }
      return true;
    }
    if (target == "net") {
      for (const analysis::PathPoint& point : path.report.points) {
        ObjectId pin;
        if (!point_pin(point, pin, error)) return false;
        const db::PinRecord* record = design.FindPin(pin);
        if (record != nullptr && !record->net.is_null()) {
          out.push_back(CollectionMember::Design(record->net));
        }
      }
      return true;
    }
    if (target == "instance") {
      for (const analysis::PathPoint& point : path.report.points) {
        ObjectId pin;
        if (!point_pin(point, pin, error)) return false;
        const db::PinRecord* record = design.FindPin(pin);
        if (record != nullptr) {
          out.push_back(CollectionMember::Design(record->instance));
        }
      }
      return true;
    }
    if (target == "clock") {
      // The clock named by the path's group, when the group name
      // is a clock; a group_path name or an empty group
      // contributes nothing.
      if (!path.group.empty()) {
        for (const std::string& name : CollectionClockNames(ctx)) {
          if (name == path.group) {
            out.push_back(CollectionMember::Clock(name));
            break;
          }
        }
      }
      return true;
    }
    if (target == "port") {
      error = "cannot traverse from a path to ports: ports have no "
              "fanin or fanout in the flat model";
      return false;
    }
    error = "unknown traversal target: " + target;
    return false;
  }
  if (target == "clock") {
    if (source.IsClock() || std::string(source_class) == "instance" ||
        std::string(source_class) == "cell") {
      error = std::string("cannot traverse from ") + source_class +
              " to clocks: clocks bind to ports, nets, and pins";
      return false;
    }
    for (const std::string& name : CollectionClockNames(ctx)) {
      for (const db::Constraint& c : ctx.project.constraints.all()) {
        if (c.name != name) continue;
        if (c.kind != db::ConstraintKind::kClock &&
            c.kind != db::ConstraintKind::kGeneratedClock) {
          continue;
        }
        if (c.bound_object == source.object) {
          out.push_back(CollectionMember::Clock(name));
          break;
        }
      }
    }
    return true;
  }
  if (source.IsClock()) {
    error = "cannot traverse from a clock to " + target +
            "s: traverse from the clock's bound object instead";
    return false;
  }
  const ObjectId id = source.object;
  if (target == "pin") {
    if (std::string(source_class) == "pin") {
      out.push_back(source);
      return true;
    }
    if (std::string(source_class) == "instance") {
      for (const ObjectId pin : EnumerateKind(design, ObjectKind::kPin)) {
        const db::PinRecord* record = design.FindPin(pin);
        if (record != nullptr && record->instance == id) {
          out.push_back(CollectionMember::Design(pin));
        }
      }
      return true;
    }
    if (std::string(source_class) == "net") {
      for (const ObjectId pin : EnumerateKind(design, ObjectKind::kPin)) {
        const db::PinRecord* record = design.FindPin(pin);
        if (record != nullptr && record->net == id) {
          out.push_back(CollectionMember::Design(pin));
        }
      }
      return true;
    }
    error = std::string("cannot traverse from ") + source_class +
            " to pins: pins belong to instances and nets";
    return false;
  }
  if (target == "net") {
    if (std::string(source_class) == "net") {
      out.push_back(source);
      return true;
    }
    if (std::string(source_class) == "pin") {
      const db::PinRecord* record = design.FindPin(id);
      if (record != nullptr && !record->net.is_null()) {
        out.push_back(CollectionMember::Design(record->net));
      }
      return true;
    }
    if (std::string(source_class) == "instance") {
      for (const ObjectId pin : EnumerateKind(design, ObjectKind::kPin)) {
        const db::PinRecord* record = design.FindPin(pin);
        if (record != nullptr && record->instance == id &&
            !record->net.is_null()) {
          out.push_back(CollectionMember::Design(record->net));
        }
      }
      return true;
    }
    error = std::string("cannot traverse from ") + source_class +
            " to nets: nets connect through pins";
    return false;
  }
  if (target == "instance") {
    if (std::string(source_class) == "instance") {
      out.push_back(source);
      return true;
    }
    if (std::string(source_class) == "pin") {
      const db::PinRecord* record = design.FindPin(id);
      if (record != nullptr) {
        out.push_back(CollectionMember::Design(record->instance));
      }
      return true;
    }
    if (std::string(source_class) == "net") {
      for (const ObjectId pin : EnumerateKind(design, ObjectKind::kPin)) {
        const db::PinRecord* record = design.FindPin(pin);
        if (record != nullptr && record->net == id) {
          out.push_back(CollectionMember::Design(record->instance));
        }
      }
      return true;
    }
    error = std::string("cannot traverse from ") + source_class +
            " to instances";
    return false;
  }
  error = "unknown traversal target: " + target;
  return false;
}

// Applies -of_objects to a source handle: every member must
// traverse, or the whole call fails naming the member.
std::optional<CommandResult> ApplyOfObjects(
    const CommandContext& ctx, const std::string& cmd,
    const std::string& handle, const std::string& target,
    std::vector<CollectionMember>& out) {
  const auto it = ctx.collections.find(handle);
  if (it == ctx.collections.end()) {
    return CommandResult::Fail(Diag::kInvalidConfiguration,
                               "unknown collection: " + handle);
  }
  for (const CollectionMember& source : it->second) {
    std::string error;
    if (!TraverseOne(ctx, source, target, out, error)) {
      return CommandResult::Fail(
          Diag::kInvalidConfiguration,
          cmd + ": -of_objects member " +
              CollectionDisplayName(ctx, source) + ": " + error);
    }
  }
  return std::nullopt;
}

// Applies a parsed -filter and a glob pattern to a member list,
// in that order. Returns the failing result when the filter is
// unknown or fails to evaluate.
std::optional<CommandResult> ApplyPatternAndFilter(
    const CommandContext& ctx, const GetQueryOptions& opts,
    std::vector<CollectionMember>& members) {
  std::vector<CollectionMember> kept;
  for (const CollectionMember& member : members) {
    if (GlobMatch(opts.pattern, CollectionDisplayName(ctx, member))) {
      kept.push_back(member);
    }
  }
  members = std::move(kept);
  if (!opts.filter.has_value()) return std::nullopt;
  std::string error;
  std::unique_ptr<FilterNode> filter = ParseFilter(*opts.filter, error);
  if (filter == nullptr) {
    return CommandResult::Fail(Diag::kInvalidConfiguration, error);
  }
  std::set<std::string> attrs;
  CollectFilterAttributes(*filter, attrs);
  for (const std::string& attr : attrs) {
    if (!CollectionKnownAttribute(ctx, attr)) {
      return CommandResult::Fail(Diag::kInvalidConfiguration,
                                 "unknown attribute in filter: " + attr);
    }
  }
  return ApplyFilter(ctx, *filter, members);
}

// Resolves an attribute target: a collection handle (which must
// hold exactly one member) or a design object name (ports, then
// nets, then instances, then pin paths, the constraint-store
// order) or a clock name. Returns nullopt with error text when
// nothing resolves.
std::optional<CollectionMember> ResolveAttributeTarget(
    const CommandContext& ctx, const std::string& token,
    std::string& error) {
  const auto hit = ctx.collections.find(token);
  if (hit != ctx.collections.end()) {
    if (hit->second.size() != 1) {
      error = "collection " + token + " holds " +
              std::to_string(hit->second.size()) +
              " members; an attribute needs exactly one object";
      return std::nullopt;
    }
    return hit->second.front();
  }
  // A path display name (scene:endpoint#rank) resolves by
  // scanning the session's collections for a member with that
  // name. The '#' after a scene prefix is what marks it as a
  // path, so a design object can never be shadowed by one.
  const std::size_t hash = token.find('#');
  const std::size_t colon = token.find(':');
  if (hash != std::string::npos && colon != std::string::npos &&
      colon < hash) {
    for (const auto& pair : ctx.collections) {
      for (const CollectionMember& member : pair.second) {
        if (member.IsPath() &&
            CollectionDisplayName(ctx, member) == token) {
          return member;
        }
      }
    }
  }
  if (ctx.HasDesign()) {
    const db::Design& design = *ctx.project.design;
    ObjectId id = design.Find(ObjectKind::kPort, token);
    if (!id.is_null()) return CollectionMember::Design(id);
    id = design.Find(ObjectKind::kNet, token);
    if (!id.is_null()) return CollectionMember::Design(id);
    id = design.Find(ObjectKind::kInstance, token);
    if (!id.is_null()) return CollectionMember::Design(id);
    id = design.Find(ObjectKind::kPin, token);
    if (!id.is_null()) return CollectionMember::Design(id);
    id = design.Find(ObjectKind::kCell, token);
    if (!id.is_null()) return CollectionMember::Design(id);
  }
  if (CollectionClockExists(ctx, token)) {
    return CollectionMember::Clock(token);
  }
  error = "no such object or clock: " + token;
  return std::nullopt;
}

// The SDC-addressable names of one collection member: the design
// object name, or for a clock member every target of the clock.
// Returns false with error when the member is deleted or a clock
// has no target to address.
bool MemberTargetNames(const CommandContext& ctx,
                       const CollectionMember& member,
                       std::vector<std::string>& out, std::string& error) {
  if (member.IsPath()) {
    // Paths have no SDC target: a path handle passed where an
    // SDC command takes targets must fail, not silently expand
    // to endpoint names. This is the one place where a path
    // member is deliberately not a first-class collection
    // member.
    error = "path " + member.path->DisplayName() +
            " has no SDC target: a timing path is not a design "
            "object or clock";
    return false;
  }
  if (member.IsClock()) {
    bool any = false;
    for (const db::Constraint& c : ctx.project.constraints.all()) {
      if (c.name != member.clock) continue;
      if (c.kind != db::ConstraintKind::kClock &&
          c.kind != db::ConstraintKind::kGeneratedClock) {
        continue;
      }
      any = true;
      if (!c.target_spec.empty()) out.push_back(c.target_spec);
    }
    if (!any) {
      error = "clock " + member.clock + " no longer exists";
      return false;
    }
    if (out.empty()) {
      error = "clock " + member.clock + " has no target to address";
      return false;
    }
    return true;
  }
  const std::string name = CollectionDisplayName(ctx, member);
  if (name == "<deleted>") {
    error = "collection holds a deleted object";
    return false;
  }
  out.push_back(name);
  return true;
}

// True when the session constraint set holds any clock row: an
// SDC clock row (kClock with period_ns), a generated clock, or
// a kClock row without period_ns (a bind_clock construction
// record). timing_summary's clocks-only mode and the GUI's
// RefreshTiming gate both key on exactly this set (clock-
// network design section 2.7).
bool SessionHasClockRows(const CommandContext& ctx) {
  for (const db::Constraint& c : ctx.project.constraints.all()) {
    if (c.kind == db::ConstraintKind::kClock ||
        c.kind == db::ConstraintKind::kGeneratedClock) {
      return true;
    }
  }
  return false;
}

// The clock rows of a timing_summary payload: the SDC clock
// entries, the generated-clock entries, and the bind records,
// in that order, each row prefixed with a newline. Shared by
// the full payload (after run_timing) and the clocks-only mode
// (no timing results yet), so the two can never drift. Skew
// reads the setup uncertainty read_sdc wired onto the rows,
// "none" when no statement set one.
std::string TimingSummaryClockRows(const db::ConstraintSet& constraints) {
  std::string rows;
  const std::vector<ReportClockEntry> clocks =
      ReportClockEntries(constraints);
  for (const ReportClockEntry& entry : clocks) {
    std::string attrs;
    if (entry.generated) attrs += "G";
    if (entry.unresolved) attrs += "u";
    rows += "\nclock name=" + entry.name +
            " generated=" + (entry.generated ? "1" : "0") +
            " period=" +
            (entry.period_ns.has_value() ? FormatNum(*entry.period_ns)
                                         : std::string("-")) +
            " rise=" +
            (entry.rise_ns.has_value() ? FormatNum(*entry.rise_ns)
                                       : std::string("-")) +
            " fall=" +
            (entry.fall_ns.has_value() ? FormatNum(*entry.fall_ns)
                                       : std::string("-")) +
            " attrs=" + attrs +
            " skew=" +
            (entry.uncertainty_setup_ns.has_value()
                 ? FormatNum(*entry.uncertainty_setup_ns)
                 : std::string("none")) +
            " sources=" + ReportClockBrace(entry.sources);
  }
  const std::vector<ReportGeneratedEntry> generated =
      ReportGeneratedEntries(constraints);
  for (const ReportGeneratedEntry& entry : generated) {
    // The brace groups carry the source lists and the
    // modification: both may contain spaces, so they ride
    // as one brace-valued token each.
    rows += "\ngenclock name=" + entry.name +
            " master_clock=" +
            (entry.master_clock.empty() ? std::string("-")
                                        : entry.master_clock) +
            " modification=" +
            (entry.modification.empty()
                 ? std::string("-")
                 : "{" + entry.modification + "}") +
            " master_source={" + entry.master_source + "}" +
            " sources=" + ReportClockBrace(entry.sources);
  }
  for (const db::Constraint& c : constraints.all()) {
    if (c.kind != db::ConstraintKind::kClock ||
        c.Param("period_ns").has_value()) {
      continue;
    }
    rows += "\nbindclock name=" + c.name + " target={" + c.target_spec + "}";
  }
  return rows;
}

// ----------------------------------------------------------------
// read_sdc wiring (clock-network design section 2.3): the file's
// clock statements become ordinary rows in the session
// constraint set, stored with the interactive handlers' exact
// param names plus a source_file provenance param, last. The
// rules, in order: replacement (a re-read drops the file's
// previous rows), name collisions (an interactive definition
// wins over the file's), master resolution, and uncertainty
// folding. Wiring never creates a session design and never
// binds against an engine: with a design open the rows go
// through ConstraintSet::Add, without one through AddUnresolved,
// and RebindAll gives them their chance later.

struct SdcWireCounts {
  int clocks = 0;       // create_clock definitions wired
  int generated = 0;    // create_generated_clock definitions wired
  int uncertainty = 0;  // stored rows that received an uncertainty
  int skipped = 0;      // definitions skipped (interactive wins)
  int masterless = 0;   // generated definitions stored masterless
  // Wiring-stage unwired entries (the parser's carry line 0:
  // the parser's records do not carry def line numbers).
  std::vector<io::SdcUnwired> unwired;
};

using SdcParams = std::vector<std::pair<std::string, std::string>>;

// The stored name for a file definition: the -name when the
// file gave one, else the normalized single target. The parser
// records the single target as written in the name field when
// no -name was given, which the comparison detects.
std::string FileClockName(const std::string& parsed_name,
                          const std::vector<std::string>& raw_targets,
                          const std::vector<std::string>& targets) {
  if (raw_targets.size() == 1 && parsed_name == raw_targets.front() &&
      !targets.empty()) {
    return targets.front();
  }
  return parsed_name;
}

// True when a row of this kind and name exists with no
// source_file provenance: an interactive definition, which wins
// a name collision over the file's definition.
bool HasInteractiveRow(const db::ConstraintSet& set,
                       db::ConstraintKind kind, const std::string& name) {
  for (const db::Constraint& c : set.all()) {
    if (c.kind == kind && c.name == name &&
        !c.Param("source_file").has_value()) {
      return true;
    }
  }
  return false;
}

// Stores one wired row: bound through the existing Add path
// when a session design is open, unresolved otherwise.
void StoreWiredRow(CommandContext& ctx, db::ConstraintKind kind,
                   const std::string& name, const std::string& target,
                   SdcParams params) {
  if (ctx.HasDesign()) {
    ctx.project.constraints.Add(kind, name, target, *ctx.project.design,
                                std::move(params));
  } else {
    ctx.project.constraints.AddUnresolved(kind, name, target,
                                          std::move(params));
  }
}

// What one uncertainty statement targets: every clock (an
// [all_clocks] target or no target at all), or a set of clock
// names (bare or through [get_clocks ...]).
struct UncertaintyTargets {
  bool all = false;
  std::set<std::string> names;
};

// Classifies an uncertainty statement's targets. Returns an
// unwired reason when a target is not a clock reference at all.
std::optional<std::string> ClassifyUncertaintyTargets(
    const io::SdcUncertaintyDef& def, UncertaintyTargets& out) {
  if (def.targets.empty()) {
    out.all = true;
    return std::nullopt;
  }
  for (const std::string& target : def.targets) {
    if (target == "[all_clocks]") {
      out.all = true;
      continue;
    }
    if (target.rfind("[get_clocks", 0) == 0) {
      // The bracket text minus its wrapper, words after the
      // command word are clock names.
      std::string inner = target.substr(1, target.size() - 2);
      std::istringstream words(inner);
      std::string word;
      bool first = true;
      while (words >> word) {
        if (first) {
          first = false;
          continue;
        }
        if (!word.empty() && word.front() != '-') out.names.insert(word);
      }
      continue;
    }
    if (!target.empty() && target.front() == '[') {
      return "uncertainty target is not a clock reference: " + target;
    }
    out.names.insert(target);
  }
  return std::nullopt;
}

// The folded uncertainty for one clock name: statements in
// file order, last statement wins per setup and per hold
// separately.
struct FoldedUncertainty {
  std::optional<double> setup;
  std::optional<double> hold;
};

// Wires one parsed SDC file into the session set and reports
// the counts the read_sdc payload carries.
SdcWireCounts WireSdcClocks(CommandContext& ctx,
                            const io::SdcClockFile& file,
                            const std::string& path) {
  SdcWireCounts counts;
  db::ConstraintSet& set = ctx.project.constraints;

  // Rule 1, replacement: every stored row whose provenance is
  // this file goes away first, whatever kind it is.
  {
    std::vector<db::ConstraintId> doomed;
    for (const db::Constraint& c : set.all()) {
      if (c.Param("source_file").value_or("") == path) {
        doomed.push_back(c.id);
      }
    }
    for (const db::ConstraintId id : doomed) set.Remove(id);
  }

  // Prepare the definitions: normalize targets with the
  // registry's own normalization and derive the stored names.
  struct PreparedClock {
    const io::SdcClockDef* def;
    std::string name;
    std::vector<std::string> targets;
  };
  struct PreparedGenerated {
    const io::SdcGeneratedClockDef* def;
    std::string name;
    std::vector<std::string> targets;
    std::string source;
  };
  std::vector<PreparedClock> clocks;
  std::set<std::string> defined_names;
  for (const io::SdcClockDef& def : file.clocks) {
    std::vector<std::string> targets;
    if (auto bad = NormalizeTargets(def.targets, "read_sdc", ctx, targets)) {
      counts.unwired.push_back(
          io::SdcUnwired{0, "create_clock", bad->message});
      defined_names.insert(def.name);
      continue;
    }
    PreparedClock prepared;
    prepared.def = &def;
    prepared.name = FileClockName(def.name, def.targets, targets);
    prepared.targets = std::move(targets);
    defined_names.insert(prepared.name);
    clocks.push_back(std::move(prepared));
  }
  std::vector<PreparedGenerated> generated;
  for (const io::SdcGeneratedClockDef& def : file.generated) {
    std::vector<std::string> targets;
    if (auto bad = NormalizeTargets(def.targets, "read_sdc", ctx, targets)) {
      counts.unwired.push_back(
          io::SdcUnwired{0, "create_generated_clock", bad->message});
      defined_names.insert(def.name);
      continue;
    }
    std::vector<std::string> source_targets;
    if (def.source.empty() ||
        NormalizeTargets({def.source}, "read_sdc", ctx, source_targets)
                .has_value() ||
        source_targets.size() != 1) {
      counts.unwired.push_back(io::SdcUnwired{
          0, "create_generated_clock",
          "generated clock " + def.name + " has no single -source to wire"});
      defined_names.insert(def.name);
      continue;
    }
    PreparedGenerated prepared;
    prepared.def = &def;
    prepared.name = FileClockName(def.name, def.targets, targets);
    prepared.targets = std::move(targets);
    prepared.source = source_targets.front();
    defined_names.insert(prepared.name);
    generated.push_back(std::move(prepared));
  }

  // Rule 5, uncertainty folding, computed before any row is
  // stored: the params ride on the rows themselves.
  std::vector<UncertaintyTargets> classified;
  for (const io::SdcUncertaintyDef& def : file.uncertainties) {
    UncertaintyTargets targets;
    if (auto reason = ClassifyUncertaintyTargets(def, targets)) {
      counts.unwired.push_back(
          io::SdcUnwired{0, "set_clock_uncertainty", *reason});
      classified.push_back(UncertaintyTargets());
      continue;
    }
    if (!targets.all && !targets.names.empty()) {
      bool any_defined = false;
      for (const std::string& name : targets.names) {
        if (defined_names.count(name) != 0) any_defined = true;
      }
      if (!any_defined) {
        // The statement names only clocks this file does not
        // define: there is no param-update API to reach rows
        // stored earlier, so it is reported, not folded.
        counts.unwired.push_back(io::SdcUnwired{
            0, "set_clock_uncertainty",
            "names a clock the file does not define"});
        classified.push_back(UncertaintyTargets());
        continue;
      }
    }
    classified.push_back(std::move(targets));
  }
  const auto folded_for = [&](const std::string& name) {
    FoldedUncertainty folded;
    for (std::size_t i = 0; i < file.uncertainties.size(); ++i) {
      const UncertaintyTargets& targets = classified[i];
      if (!targets.all && targets.names.count(name) == 0) continue;
      const io::SdcUncertaintyDef& def = file.uncertainties[i];
      if (def.has_setup) folded.setup = def.setup_ns;
      if (def.has_hold) folded.hold = def.hold_ns;
    }
    return folded;
  };
  const auto append_uncertainty = [&](const std::string& name,
                                      SdcParams& params) {
    const FoldedUncertainty folded = folded_for(name);
    if (folded.setup.has_value()) {
      params.push_back({"uncertainty_setup_ns", FormatNum(*folded.setup)});
    }
    if (folded.hold.has_value()) {
      params.push_back({"uncertainty_hold_ns", FormatNum(*folded.hold)});
    }
    return folded.setup.has_value() || folded.hold.has_value();
  };

  // Clocks first, so generated-clock master resolution below
  // sees this file's own clocks already stored.
  for (const PreparedClock& prepared : clocks) {
    const io::SdcClockDef& def = *prepared.def;
    // Rule 2: an interactive definition of the same name wins.
    if (HasInteractiveRow(set, db::ConstraintKind::kClock, prepared.name)) {
      counts.skipped += 1;
      continue;
    }
    SdcParams base;
    base.push_back({"period_ns", FormatNum(def.period_ns)});
    if (def.has_waveform) {
      base.push_back({"waveform_rise_ns", FormatNum(def.waveform_rise_ns)});
      base.push_back({"waveform_fall_ns", FormatNum(def.waveform_fall_ns)});
    }
    const bool has_uncertainty = append_uncertainty(prepared.name, base);
    base.push_back({"source_file", path});
    if (prepared.targets.empty()) {
      // A targetless create_clock is a virtual clock: one row,
      // empty target spec.
      StoreWiredRow(ctx, db::ConstraintKind::kClock, prepared.name, "",
                    base);
      if (has_uncertainty) counts.uncertainty += 1;
    } else {
      for (const std::string& target : prepared.targets) {
        StoreWiredRow(ctx, db::ConstraintKind::kClock, prepared.name,
                      target, base);
        if (has_uncertainty) counts.uncertainty += 1;
      }
    }
    counts.clocks += 1;
  }
  for (const PreparedGenerated& prepared : generated) {
    const io::SdcGeneratedClockDef& def = *prepared.def;
    if (HasInteractiveRow(set, db::ConstraintKind::kGeneratedClock,
                          prepared.name)) {
      counts.skipped += 1;
      continue;
    }
    SdcParams base;
    base.push_back({"source", prepared.source});
    // Rule 4, master resolution: the -master_clock value as
    // written, else the clock row whose target is this clock's
    // source, else no master param at all (counted masterless).
    std::optional<std::string> master;
    if (def.has_master_clock) {
      master = def.master_clock;
    } else {
      for (const db::Constraint& c : set.all()) {
        if (c.kind == db::ConstraintKind::kClock &&
            c.target_spec == prepared.source) {
          master = c.name;
          break;
        }
      }
    }
    if (master.has_value()) {
      base.push_back({"master_clock", *master});
    } else {
      counts.masterless += 1;
    }
    if (def.divide_by != 0) {
      base.push_back({"divide_by", std::to_string(def.divide_by)});
    }
    if (def.multiply_by != 0) {
      base.push_back({"multiply_by", std::to_string(def.multiply_by)});
    }
    if (def.invert) base.push_back({"invert", "1"});
    if (def.combinational) base.push_back({"combinational", "1"});
    const bool has_uncertainty = append_uncertainty(prepared.name, base);
    base.push_back({"source_file", path});
    if (prepared.targets.empty()) {
      StoreWiredRow(ctx, db::ConstraintKind::kGeneratedClock, prepared.name,
                    "", base);
      if (has_uncertainty) counts.uncertainty += 1;
    } else {
      for (const std::string& target : prepared.targets) {
        StoreWiredRow(ctx, db::ConstraintKind::kGeneratedClock,
                      prepared.name, target, base);
        if (has_uncertainty) counts.uncertainty += 1;
      }
    }
    counts.generated += 1;
  }
  return counts;
}

// ----------------------------------------------------------------
// clock_network_summary (clock-network design sections 3 and
// 4): the per-clock tree of the design the session holds, in
// three stages. Constraints: the stored rows only. Elaborated:
// per-leaf sink groups walked over the Yosys facade's hierarchy,
// block diagrams, and per-module sequential counts. Mapped:
// a per-pin walk over the ODB facade, classifying each load by
// its master's pins. Latency is "-" at every stage: per-sink
// latency exists only after CTS, from post-CTS STA, and this
// view never presents structure as latency.

struct ClockNodeLine {
  int depth = 0;
  std::string kind;  // source, leaf, divider, buffer, sink
  std::string name;
  std::string pin;              // mapped stage only; "" renders "-"
  std::optional<long> count;    // leaf groups: sequential cells
  std::string generates;        // divider/sink: the generated clock
};

struct ClockTreeResult {
  std::string tree = "none";  // none, leaves, pins
  std::optional<long> sinks;
  std::vector<ClockNodeLine> nodes;
  std::vector<std::string> notes;
  // Sink identities for the shared computation: instance paths
  // at the elaborated stage, instance names at the mapped one.
  std::set<std::string> sink_ids;
  // Mapped stage: every net the walk visited, so the
  // structural source resolution can tell a generated output
  // net from one of the master's own nets.
  std::set<std::string> walked_nets;
};

// The depth of an instance path: the top module is depth 0,
// its children depth 1, and so on.
int PathDepth(const std::string& path) {
  return static_cast<int>(std::count(path.begin(), path.end(), '/'));
}

std::string ParentPath(const std::string& path) {
  const std::size_t slash = path.rfind('/');
  return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

std::string LeafName(const std::string& path) {
  const std::size_t slash = path.rfind('/');
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

// Splits an instance/pin target at its last slash. Returns
// false when the target has no slash.
bool SplitTargetPin(const std::string& target, std::string& instance,
                    std::string& pin) {
  const std::size_t slash = target.rfind('/');
  if (slash == std::string::npos) return false;
  instance = target.substr(0, slash);
  pin = target.substr(slash + 1);
  return true;
}

// Cached facade access for one elaborated walk: block diagrams
// and sequential counts are per module, fetched once.
struct ElabTraversal {
  synth::YosysEngine& engine;
  std::map<std::string, synth::YosysEngine::BlockDiagramData> diagrams;
  std::map<std::string, int> sequential;

  const synth::YosysEngine::BlockDiagramData* Diagram(
      const std::string& module) {
    const auto it = diagrams.find(module);
    if (it != diagrams.end()) return &it->second;
    foundation::Result<synth::YosysEngine::BlockDiagramData> result =
        engine.BlockDiagram(module);
    if (!result.ok()) return nullptr;
    const auto inserted = diagrams.emplace(module, result.value());
    return &inserted.first->second;
  }

  int Sequential(const std::string& module) {
    const auto it = sequential.find(module);
    if (it != sequential.end()) return it->second;
    int count = 0;
    const foundation::Result<synth::YosysNetlistStats> result =
        engine.Stats(module);
    if (result.ok()) count = result.value().sequential_cells;
    sequential[module] = count;
    return count;
  }
};

// One owned net inside one module instance, the worklist unit
// of the elaborated walk.
struct OwnedNet {
  std::string path;    // instance path of the owning module
  std::string module;  // the module at that path
  std::string net;     // net name inside the module
};

// Walks clock ownership from the seed nets: a net is owned when
// the clock enters it, and ownership propagates into a child
// block when an owned net touches its port (the net inside the
// child module whose terminals include that port is owned). A
// leaf instance on an owned net is a sink group whose count is
// its module's sequential cells, counted per instance.
ClockTreeResult WalkElaborated(ElabTraversal& trav,
                               const std::vector<OwnedNet>& seeds,
                               const std::string& source_text,
                               const std::map<std::string, std::string>&
                                   dividers) {
  ClockTreeResult out;
  ClockNodeLine source;
  source.depth = 0;
  source.kind = "source";
  source.name = source_text;
  out.nodes.push_back(source);
  std::set<std::pair<std::string, std::string>> visited;
  std::vector<OwnedNet> work = seeds;
  std::set<std::string> emitted;
  long total = 0;
  while (!work.empty()) {
    const OwnedNet owned = work.back();
    work.pop_back();
    if (!visited.insert({owned.path, owned.net}).second) continue;
    const synth::YosysEngine::BlockDiagramData* diagram =
        trav.Diagram(owned.module);
    if (diagram == nullptr) continue;
    const synth::YosysEngine::BlockNet* net = nullptr;
    for (const synth::YosysEngine::BlockNet& candidate : diagram->nets) {
      if (candidate.name == owned.net) {
        net = &candidate;
        break;
      }
    }
    if (net == nullptr) continue;
    for (const synth::YosysEngine::BlockNetEndpoint& endpoint :
         net->endpoints) {
      const synth::YosysEngine::BlockInstance* block = nullptr;
      for (const synth::YosysEngine::BlockInstance& candidate :
           diagram->blocks) {
        if (candidate.instance == endpoint.block) {
          block = &candidate;
          break;
        }
      }
      if (block == nullptr) continue;
      // A block whose touched port is an output drives this
      // net: it is the clock's source side, never a sink of
      // the clock on this net (the generated clock's divider
      // is the case that matters), and ownership does not
      // flow into a block through its output port.
      bool drives = false;
      for (const synth::YosysEngine::BlockPort& port : block->ports) {
        if (port.name == endpoint.port) drives = port.direction == "out";
      }
      if (drives) continue;
      const std::string child_path = owned.path + "/" + block->instance;
      const synth::YosysEngine::BlockDiagramData* child =
          trav.Diagram(block->module);
      if (child == nullptr) continue;
      if (child->blocks.empty()) {
        // A leaf instance on an owned net: a sink group.
        if (!emitted.insert(child_path).second) continue;
        const int count = trav.Sequential(block->module);
        ClockNodeLine node;
        node.depth = PathDepth(child_path);
        const auto divider = dividers.find(child_path);
        node.kind = divider == dividers.end() ? "leaf" : "divider";
        node.name = child_path + " (" + block->module + ")";
        node.count = count;
        if (divider != dividers.end()) node.generates = divider->second;
        out.nodes.push_back(node);
        out.sink_ids.insert(child_path);
        total += count;
        continue;
      }
      // Propagate: the net inside the child whose terminals
      // include the touched port is owned.
      for (const synth::YosysEngine::BlockNet& inner : child->nets) {
        for (const std::string& terminal : inner.terminals) {
          if (terminal == endpoint.port) {
            work.push_back(OwnedNet{child_path, block->module, inner.name});
            break;
          }
        }
      }
    }
  }
  if (!out.sink_ids.empty()) {
    out.tree = "leaves";
    out.sinks = total;
  }
  return out;
}

// Finds the net inside a module whose terminals include a
// port: the seed for a clock entering through that port.
std::optional<std::string> NetTouchingTerminal(
    const synth::YosysEngine::BlockDiagramData& diagram,
    const std::string& port) {
  for (const synth::YosysEngine::BlockNet& net : diagram.nets) {
    for (const std::string& terminal : net.terminals) {
      if (terminal == port) return net.name;
    }
  }
  return std::nullopt;
}

// Finds the net inside a module touched by an endpoint
// (instance, port): the seed for a clock leaving an instance.
std::optional<std::string> NetTouchingEndpoint(
    const synth::YosysEngine::BlockDiagramData& diagram,
    const std::string& instance, const std::string& port) {
  for (const synth::YosysEngine::BlockNet& net : diagram.nets) {
    for (const synth::YosysEngine::BlockNetEndpoint& endpoint :
         net.endpoints) {
      if (endpoint.block == instance && endpoint.port == port) {
        return net.name;
      }
    }
  }
  return std::nullopt;
}

// Cached master-pin access for one mapped walk.
struct MappedTraversal {
  const db::OdbDatabase& odb;
  std::map<std::string, std::vector<db::OdbMasterPin>> pins;

  const std::vector<db::OdbMasterPin>& Pins(const std::string& master) {
    const auto it = pins.find(master);
    if (it != pins.end()) return it->second;
    const auto inserted = pins.emplace(master, odb.MasterPins(master));
    return inserted.first->second;
  }

  const db::OdbMasterPin* FindPin(const std::string& master,
                                  const std::string& pin) {
    for (const db::OdbMasterPin& candidate : Pins(master)) {
      if (candidate.name == pin) return &candidate;
    }
    return nullptr;
  }

  bool MasterHasOutput(const std::string& master) {
    for (const db::OdbMasterPin& pin : Pins(master)) {
      if (pin.is_output) return true;
    }
    return false;
  }
};

// The per-pin mapped walk: breadth first from the source net.
// A load whose master pin is a clock pin is a sink; a load on
// an input pin of an instance with an output pin is a buffer,
// and the walk continues into each of its output nets; a load
// that is neither is counted for the note, never absorbed.
ClockTreeResult WalkMapped(MappedTraversal& trav,
                           const std::string& source_net,
                           const std::string& source_text,
                           const std::map<std::string, std::string>&
                               generates_for) {
  ClockTreeResult out;
  ClockNodeLine source;
  source.depth = 0;
  source.kind = "source";
  source.name = source_text;
  out.nodes.push_back(source);
  std::set<std::string> visited;
  std::vector<std::pair<std::string, int>> work;
  work.push_back({source_net, 0});
  long sinks = 0;
  long data_loads = 0;
  while (!work.empty()) {
    const auto [net_name, depth] = work.back();
    work.pop_back();
    if (!visited.insert(net_name).second) continue;
    out.walked_nets.insert(net_name);
    for (const db::OdbNetConnection& conn :
         trav.odb.NetConnections(net_name)) {
      if (conn.is_port) continue;  // port loads are skipped
      if (conn.is_driver) continue;
      db::OdbInstanceInfo info;
      if (!trav.odb.FindInstance(conn.instance, &info)) continue;
      const db::OdbMasterPin* pin = trav.FindPin(info.master, conn.pin);
      ClockNodeLine node;
      node.depth = depth + 1;
      node.name = conn.instance;
      node.pin = conn.pin;
      if (pin != nullptr && pin->is_clock) {
        node.kind = "sink";
        const auto generates = generates_for.find(conn.instance);
        if (generates != generates_for.end()) {
          node.generates = generates->second;
        }
        out.nodes.push_back(node);
        out.sink_ids.insert(conn.instance);
        sinks += 1;
        continue;
      }
      if (pin != nullptr && pin->is_input &&
          trav.MasterHasOutput(info.master)) {
        node.kind = "buffer";
        out.nodes.push_back(node);
        for (const db::OdbMasterPin& out_pin : trav.Pins(info.master)) {
          if (!out_pin.is_output) continue;
          const std::optional<std::string> next =
              trav.odb.NetForPin(conn.instance, out_pin.name);
          if (next.has_value()) work.push_back({*next, depth + 1});
        }
        continue;
      }
      data_loads += 1;
    }
  }
  if (sinks > 0) {
    out.tree = "pins";
    out.sinks = sinks;
  }
  if (data_loads > 0) {
    out.notes.push_back(std::to_string(data_loads) +
                        " load(s) on this clock's nets are not clock "
                        "pins or buffers and are not shown as sinks");
  }
  return out;
}

// Whether a net carries the clock onward: some load is a
// clock pin, or some load is a buffer (an input pin on an
// instance with an output pin, the walk's own buffer shape)
// whose output nets carry the clock onward. The second case
// is the post-CTS shape: once CTS inserts a root buffer on
// a generated clock's net, the divider's output net's only
// load is that buffer's input pin, and a rule that counts
// only clock pins resolves no source for the generated
// clock at all. A clock buffer's input pin is therefore
// clock-carrying when the buffer passes the clock on to
// clock pins. The visited set keeps buffer cycles from
// looping.
bool NetCarriesClock(MappedTraversal& trav, const std::string& net_name,
                     std::set<std::string>& visited) {
  if (!visited.insert(net_name).second) return false;
  for (const db::OdbNetConnection& conn :
       trav.odb.NetConnections(net_name)) {
    if (conn.is_port || conn.is_driver) continue;
    db::OdbInstanceInfo load;
    if (!trav.odb.FindInstance(conn.instance, &load)) continue;
    const db::OdbMasterPin* load_pin = trav.FindPin(load.master, conn.pin);
    if (load_pin == nullptr) continue;
    if (load_pin->is_clock) return true;
    if (load_pin->is_input && trav.MasterHasOutput(load.master)) {
      for (const db::OdbMasterPin& out_pin : trav.Pins(load.master)) {
        if (!out_pin.is_output) continue;
        const std::optional<std::string> next =
            trav.odb.NetForPin(conn.instance, out_pin.name);
        if (next.has_value() && NetCarriesClock(trav, *next, visited)) {
          return true;
        }
      }
    }
  }
  return false;
}

// The three stage notes: what the panel prints under the
// clocks, naming what the stage cannot show.
std::string ClockNetworkStageNote(const std::string& stage) {
  if (stage == "constraints") {
    return "sink counts appear after elaborate; per-pin trees after "
           "synth_map. Latency comes from post-CTS STA and is not "
           "shown by this view.";
  }
  return "latency comes from post-CTS STA and is not shown by this "
         "view.";
}

// Assembles the clock_network_summary payload for the session:
// header, one clock block per report_clock entry, shared
// lines, and the notes.
std::string ClockNetworkPayload(CommandContext& ctx) {
  const db::ConstraintSet& constraints = ctx.project.constraints;
  const std::vector<ReportClockEntry> entries =
      ReportClockEntries(constraints);
  const std::vector<ReportGeneratedEntry> generated_entries =
      ReportGeneratedEntries(constraints);

  // Stage, in order: mapped when the ODB facade holds a
  // database with a top block; elaborated when the synth
  // session holds the elaborated design unreplaced; else
  // constraints.
  const bool have_odb = ctx.timing.odb.has_value() &&
                        ctx.timing.odb->RawDatabase() != nullptr &&
                        ctx.timing.odb->has_top_block();
  std::string stage = "constraints";
  if (have_odb) {
    stage = "mapped";
  } else if (ctx.synth.elaborated && !ctx.synth.generic_optimized &&
             !ctx.synth.mapped) {
    stage = "elaborated";
  }

  std::string payload = "stage=" + stage + " clocks=" +
                        std::to_string(entries.size());
  std::vector<std::string> notes;
  if (entries.empty()) {
    payload += "\nnote text={" + ClockNetworkStageNote(stage) + "}";
    return payload;
  }

  // Generated clock facts by name: master and modification for
  // the clock lines, and the master of each generated clock.
  std::map<std::string, const ReportGeneratedEntry*> generated_by_name;
  for (const ReportGeneratedEntry& entry : generated_entries) {
    generated_by_name.emplace(entry.name, &entry);
  }

  std::vector<ClockTreeResult> trees(entries.size());

  if (stage == "elaborated") {
    synth::YosysEngine engine;
    ElabTraversal trav{engine};
    const foundation::Result<synth::YosysEngine::HierarchyNode> hierarchy =
        engine.Hierarchy(ctx.synth.top_cell);
    std::map<std::string, std::string> path_module;
    std::vector<std::string> top_ports;
    if (hierarchy.ok()) {
      std::vector<const synth::YosysEngine::HierarchyNode*> stack;
      stack.push_back(&hierarchy.value());
      while (!stack.empty()) {
        const synth::YosysEngine::HierarchyNode* node = stack.back();
        stack.pop_back();
        path_module[node->path] = node->module;
        for (const synth::YosysEngine::HierarchyNode& child :
             node->children) {
          stack.push_back(&child);
        }
      }
      top_ports = hierarchy.value().ports;
    }
    const std::string top_path =
        hierarchy.ok() ? hierarchy.value().path : ctx.synth.top_cell;
    const std::string top_module =
        hierarchy.ok() ? hierarchy.value().module : ctx.synth.top_cell;
    // Dividers per master clock: the generated clock's target
    // instance path, full (the walk compares full paths).
    std::map<std::string, std::map<std::string, std::string>> dividers_of;
    for (const ReportGeneratedEntry& gen : generated_entries) {
      if (gen.master_clock.empty()) continue;
      for (const std::string& target : gen.sources) {
        std::string instance;
        std::string pin;
        if (!SplitTargetPin(target, instance, pin)) continue;
        const std::string full =
            instance.rfind(top_path, 0) == 0
                ? instance
                : (instance.empty() ? top_path
                                    : top_path + "/" + instance);
        dividers_of[gen.master_clock][full] = gen.name;
      }
    }
    for (std::size_t i = 0; i < entries.size(); ++i) {
      const ReportClockEntry& entry = entries[i];
      ClockTreeResult& tree = trees[i];
      if (entry.sources.size() == 1 && entry.sources.front().empty()) {
        continue;  // virtual: tree=none, note added below
      }
      std::vector<OwnedNet> seeds;
      std::string source_text;
      if (!entry.generated) {
        source_text = entry.sources.front();
        const synth::YosysEngine::BlockDiagramData* top_diagram =
            trav.Diagram(top_module);
        if (top_diagram != nullptr) {
          if (std::find(top_ports.begin(), top_ports.end(), source_text) !=
              top_ports.end()) {
            if (const std::optional<std::string> net =
                    NetTouchingTerminal(*top_diagram, source_text)) {
              seeds.push_back(OwnedNet{top_path, top_module, *net});
            }
          } else {
            std::string instance;
            std::string pin;
            if (SplitTargetPin(source_text, instance, pin)) {
              const std::string full = top_path + "/" + instance;
              const auto module_it = path_module.find(full);
              if (module_it != path_module.end()) {
                const synth::YosysEngine::BlockDiagramData* inside =
                    trav.Diagram(module_it->second);
                if (inside != nullptr) {
                  if (const std::optional<std::string> net =
                          NetTouchingTerminal(*inside, pin)) {
                    seeds.push_back(OwnedNet{full, module_it->second, *net});
                  }
                }
              }
              if (const std::optional<std::string> net =
                      NetTouchingEndpoint(*top_diagram, instance, pin)) {
                seeds.push_back(OwnedNet{top_path, top_module, *net});
              }
            }
          }
        }
      } else {
        // A generated clock's source is its target, an
        // instance pin: the nets inside the source instance
        // and in its parent that the pin touches.
        const ReportGeneratedEntry* gen = nullptr;
        const auto gen_it = generated_by_name.find(entry.name);
        if (gen_it != generated_by_name.end()) gen = gen_it->second;
        const std::string target =
            gen != nullptr && !gen->sources.empty() ? gen->sources.front()
                                                    : entry.sources.front();
        source_text = target;
        std::string instance;
        std::string pin;
        if (SplitTargetPin(target, instance, pin)) {
          const std::string full =
              instance.rfind(top_path, 0) == 0
                  ? instance
                  : top_path + "/" + instance;
          const auto module_it = path_module.find(full);
          if (module_it != path_module.end()) {
            const synth::YosysEngine::BlockDiagramData* inside =
                trav.Diagram(module_it->second);
            if (inside != nullptr) {
              if (const std::optional<std::string> net =
                      NetTouchingTerminal(*inside, pin)) {
                seeds.push_back(OwnedNet{full, module_it->second, *net});
              }
            }
            const std::string parent = ParentPath(full);
            const auto parent_it = path_module.find(parent);
            if (parent_it != path_module.end()) {
              const synth::YosysEngine::BlockDiagramData* parent_diagram =
                  trav.Diagram(parent_it->second);
              if (parent_diagram != nullptr) {
                if (const std::optional<std::string> net =
                        NetTouchingEndpoint(*parent_diagram,
                                            LeafName(full), pin)) {
                  seeds.push_back(
                      OwnedNet{parent, parent_it->second, *net});
                }
              }
            }
          }
        }
      }
      const auto dividers_it = dividers_of.find(entry.name);
      static const std::map<std::string, std::string> kNoDividers;
      tree = WalkElaborated(trav, seeds, source_text,
                            dividers_it == dividers_of.end()
                                ? kNoDividers
                                : dividers_it->second);
    }
  }

  if (stage == "mapped") {
    MappedTraversal trav{*ctx.timing.odb};
    // Generated source instances, resolved exactly or by
    // unique suffix first: the master's sink flag and the
    // structural fallback both key on them.
    std::map<std::string, std::string> gen_source_instance;
    std::map<std::string, std::string> gen_source_net;
    std::map<std::string, std::string> gen_source_text;
    std::map<std::string, std::string> gen_target;
    for (const ReportGeneratedEntry& gen : generated_entries) {
      if (gen.sources.empty()) continue;
      const std::string target = gen.sources.front();
      gen_target[gen.name] = target;
      std::string instance;
      std::string pin;
      if (!SplitTargetPin(target, instance, pin)) continue;
      if (const std::optional<std::string> net =
              trav.odb.NetForPin(instance, pin)) {
        gen_source_instance[gen.name] = instance;
        gen_source_net[gen.name] = *net;
        gen_source_text[gen.name] = target;
        continue;
      }
      std::string suffix_match;
      int matches = 0;
      for (const db::OdbInstanceInfo& inst : trav.odb.Instances()) {
        if (inst.name == instance ||
            (inst.name.size() > instance.size() &&
             inst.name.compare(inst.name.size() - instance.size() - 1,
                               std::string::npos,
                               "/" + instance) == 0)) {
          suffix_match = inst.name;
          matches += 1;
        }
      }
      if (matches == 1) {
        if (const std::optional<std::string> net =
                trav.odb.NetForPin(suffix_match, pin)) {
          gen_source_instance[gen.name] = suffix_match;
          gen_source_net[gen.name] = *net;
          gen_source_text[gen.name] = target;
        }
      }
    }
    // Walk the plain clocks first, flagging divider sinks.
    for (std::size_t i = 0; i < entries.size(); ++i) {
      const ReportClockEntry& entry = entries[i];
      if (entry.generated) continue;
      ClockTreeResult& tree = trees[i];
      if (entry.sources.size() == 1 && entry.sources.front().empty()) {
        continue;
      }
      std::map<std::string, std::string> generates_for;
      for (const ReportGeneratedEntry& gen : generated_entries) {
        if (gen.master_clock != entry.name) continue;
        const auto source_it = gen_source_instance.find(gen.name);
        if (source_it != gen_source_instance.end()) {
          generates_for[source_it->second] = gen.name;
        }
      }
      std::optional<std::string> source_net;
      std::string source_text;
      for (const std::string& spec : entry.sources) {
        source_text = spec;
        if (const std::optional<std::string> net =
                trav.odb.NetForPin("", spec)) {
          source_net = net;
          break;
        }
        std::string instance;
        std::string pin;
        if (SplitTargetPin(spec, instance, pin)) {
          if (const std::optional<std::string> net =
                  trav.odb.NetForPin(instance, pin)) {
            source_net = net;
            break;
          }
        }
        if (trav.odb.HasNet(spec)) {
          source_net = spec;
          break;
        }
      }
      if (!source_net.has_value()) {
        tree.notes.push_back("source " + source_text +
                             " not found in the mapped design");
        continue;
      }
      tree = WalkMapped(trav, *source_net, source_text, generates_for);
    }
    // Then the generated clocks: exact/suffix sources walk
    // directly; the rest fall back to the structural rule over
    // the master's sinks, and failing that stay tree=none with
    // the not-found note, never a guessed tree.
    for (std::size_t i = 0; i < entries.size(); ++i) {
      const ReportClockEntry& entry = entries[i];
      if (!entry.generated) continue;
      ClockTreeResult& tree = trees[i];
      const auto net_it = gen_source_net.find(entry.name);
      if (net_it != gen_source_net.end()) {
        tree = WalkMapped(trav, net_it->second,
                          gen_source_text[entry.name], {});
        continue;
      }
      const ReportGeneratedEntry* gen = nullptr;
      const auto gen_it = generated_by_name.find(entry.name);
      if (gen_it != generated_by_name.end()) gen = gen_it->second;
      bool resolved = false;
      if (gen != nullptr && !gen->master_clock.empty()) {
        // The master's sink instances: exactly one may have an
        // output net other than the master's own nets carrying
        // the clock onward (NetCarriesClock: a clock-pin load,
        // or a clock buffer whose outputs reach clock pins,
        // which is the shape CTS leaves on the divider's net).
        std::set<std::string> master_sinks;
        std::set<std::string> master_nets;
        for (std::size_t m = 0; m < entries.size(); ++m) {
          if (entries[m].name != gen->master_clock) continue;
          master_sinks = trees[m].sink_ids;
          master_nets = trees[m].walked_nets;
        }
        std::string divider;
        std::string divider_net;
        std::string divider_pin;
        int candidates = 0;
        for (const std::string& sink : master_sinks) {
          db::OdbInstanceInfo info;
          if (!trav.odb.FindInstance(sink, &info)) continue;
          for (const db::OdbMasterPin& out_pin :
               trav.Pins(info.master)) {
            if (!out_pin.is_output) continue;
            const std::optional<std::string> out_net =
                trav.odb.NetForPin(sink, out_pin.name);
            if (!out_net.has_value()) continue;
            if (master_nets.count(*out_net) != 0) continue;
            std::set<std::string> visited;
            const bool carries_clock =
                NetCarriesClock(trav, *out_net, visited);
            if (carries_clock) {
              divider = sink;
              divider_net = *out_net;
              divider_pin = out_pin.name;
              candidates += 1;
            }
          }
        }
        if (candidates == 1) {
          gen_source_instance[entry.name] = divider;
          tree = WalkMapped(trav, divider_net,
                            divider + "/" + divider_pin, {});
          resolved = true;
          // Flag the divider on the master's tree, now that
          // its identity is proven.
          for (std::size_t m = 0; m < entries.size(); ++m) {
            if (entries[m].name != gen->master_clock) continue;
            for (ClockNodeLine& node : trees[m].nodes) {
              if (node.kind == "sink" && node.name == divider) {
                node.generates = entry.name;
              }
            }
          }
        }
      }
      if (!resolved) {
        const auto target_it = gen_target.find(entry.name);
        tree.notes.push_back(
            "source " +
            (target_it == gen_target.end() ? entry.sources.front()
                                           : target_it->second) +
            " not found in the mapped design");
      }
    }
  }

  if (stage == "constraints") {
    for (std::size_t i = 0; i < entries.size(); ++i) {
      ClockTreeResult& tree = trees[i];
      for (const std::string& spec : entries[i].sources) {
        if (spec.empty()) continue;
        ClockNodeLine node;
        node.depth = 0;
        node.kind = "source";
        node.name = spec;
        tree.nodes.push_back(node);
      }
    }
  }

  // Serialize.
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const ReportClockEntry& entry = entries[i];
    const ClockTreeResult& tree = trees[i];
    std::string master = "-";
    std::string modification = "-";
    if (entry.generated) {
      const auto gen_it = generated_by_name.find(entry.name);
      if (gen_it != generated_by_name.end()) {
        if (!gen_it->second->master_clock.empty()) {
          master = gen_it->second->master_clock;
        }
        if (!gen_it->second->modification.empty()) {
          modification = gen_it->second->modification;
        }
      }
    }
    payload += "\nclock name=" + entry.name +
               " generated=" + (entry.generated ? "1" : "0") +
               " period=" +
               (entry.period_ns.has_value() ? FormatNum(*entry.period_ns)
                                            : std::string("-")) +
               " rise=" +
               (entry.rise_ns.has_value() ? FormatNum(*entry.rise_ns)
                                          : std::string("-")) +
               " fall=" +
               (entry.fall_ns.has_value() ? FormatNum(*entry.fall_ns)
                                          : std::string("-")) +
               " skew=" +
               (entry.uncertainty_setup_ns.has_value()
                    ? FormatNum(*entry.uncertainty_setup_ns)
                    : std::string("none")) +
               " source=" + ReportClockBrace(entry.sources) +
               " sinks=" +
               (tree.sinks.has_value() ? std::to_string(*tree.sinks)
                                       : std::string("-")) +
               " latency=- master=" + master + " modification=" +
               (modification == "-"
                    ? std::string("-")
                    : "{" + modification + "}") +
               " tree=" + tree.tree;
    for (const ClockNodeLine& node : tree.nodes) {
      payload += "\nnode clock=" + entry.name +
                 " depth=" + std::to_string(node.depth) +
                 " kind=" + node.kind + " name={" + node.name + "}" +
                 " pin=" + (node.pin.empty() ? std::string("-") : node.pin) +
                 " count=" +
                 (node.count.has_value() ? std::to_string(*node.count)
                                         : std::string("-")) +
                 " generates=" +
                 (node.generates.empty() ? std::string("-")
                                         : node.generates);
      // The per-sink insertion latency (GUI refactor U11):
      // sink-carrying nodes (a mapped-stage sink pin, an
      // elaborated-stage leaf or divider sink group) carry
      // the field, always "-" today. Per-sink latency is a
      // post-CTS STA result no engine in EOS reports yet
      // (TritonCTS carries no nanosecond insertion delay and
      // the STA facade has no clock-pin arrival query), so
      // the field ships unavailable, matching the clock
      // line's latency=- convention; the ruling is recorded
      // in the GUI refactor design's 2026-12-06 addendum.
      if (node.kind == "sink" || node.kind == "leaf" ||
          node.kind == "divider") {
        payload += " latency=-";
      }
    }
    for (const std::string& note : tree.notes) notes.push_back(note);
    if (entry.sources.size() == 1 && entry.sources.front().empty()) {
      notes.push_back(entry.name +
                      " is a virtual clock: it has no source net and "
                      "no sinks.");
    }
  }
  for (std::size_t i = 0; i < entries.size(); ++i) {
    for (std::size_t j = i + 1; j < entries.size(); ++j) {
      long shared = 0;
      for (const std::string& id : trees[i].sink_ids) {
        if (trees[j].sink_ids.count(id) != 0) shared += 1;
      }
      if (shared > 0) {
        payload += "\nshared clock=" + entries[i].name +
                   " other=" + entries[j].name +
                   " count=" + std::to_string(shared);
      }
    }
  }
  for (const std::string& note : notes) {
    payload += "\nnote text={" + note + "}";
  }
  if (stage == "constraints" && ctx.synth.mapped) {
    payload += "\nnote text={the live design was replaced by synth_map; "
               "showing the constraint rows only.}";
  } else if (stage == "constraints" && ctx.synth.generic_optimized) {
    payload += "\nnote text={the live design was replaced by "
               "synth_generic; showing the constraint rows only.}";
  }
  payload += "\nnote text={" + ClockNetworkStageNote(stage) + "}";
  return payload;
}

}  // namespace

void RegisterCoreCommands(CommandRegistry& registry) {
  auto add = [&registry](const std::string& name, const std::string& usage,
                         CommandHandler handler) {
    // Registration of the built-in set cannot fail unless this file
    // names a command twice; that is a build-time bug, caught by the
    // registry unit test that counts the set.
    (void)registry.Register(name, usage, std::move(handler));
  };

  add("create_design", "create_design <name>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 1, "create_design <name>")) {
          return *bad;
        }
        if (ctx.HasDesign()) {
          return CommandResult::Fail(
              Diag::kInvalidState,
              "a design is already open: " + ctx.project.design->name() +
                  " (eos::close_design first)");
        }
        ResetProject(ctx);
        ctx.project.design.emplace(args[0]);
        return CommandResult::Ok("design=" + args[0] + " revision=0");
      });

  add("close_design", "close_design",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "close_design")) return *bad;
        if (auto bad = NeedDesign(ctx)) return *bad;
        ResetProject(ctx);
        return CommandResult::Ok("closed=1");
      });

  add("current_design", "current_design",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "current_design")) return *bad;
        if (auto bad = NeedDesign(ctx)) return *bad;
        std::size_t objects = 0;
        for (const ObjectKind kind :
             {ObjectKind::kCell, ObjectKind::kInstance, ObjectKind::kNet,
              ObjectKind::kPort, ObjectKind::kTerm, ObjectKind::kPin}) {
          objects += ctx.project.design->Count(kind);
        }
        return CommandResult::Ok(
            "design=" + ctx.project.design->name() + " revision=" +
            std::to_string(ctx.project.ledger.current_revision()) +
            " objects=" + std::to_string(objects));
      });

  add("create_cell", "create_cell <name> [-macro]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (args.empty() || args.size() > 2) {
          return CommandResult::Fail(Diag::kInvalidArgument,
                                     "usage: eos::create_cell <name> "
                                     "[-macro]");
        }
        bool macro = false;
        if (args.size() == 2) {
          if (args[1] != "-macro") {
            return CommandResult::Fail(Diag::kInvalidArgument,
                                       "unsupported option: " + args[1]);
          }
          macro = true;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        const Result<ObjectId> id =
            ctx.project.design->CreateCell(args[0], macro);
        if (!id.ok()) return FromStatus(id.status());
        return CommandResult::Ok("id=" + IdStr(id.value()) +
                                 " name=" + args[0]);
      });

  add("create_instance", "create_instance <name> <cell>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 2,
                                   "create_instance <name> <cell>")) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        const ObjectId cell =
            ctx.project.design->Find(ObjectKind::kCell, args[1]);
        if (cell.is_null()) {
          return CommandResult::Fail(Diag::kNotFound,
                                     "unknown cell: " + args[1]);
        }
        const Result<ObjectId> id =
            ctx.project.design->CreateInstance(args[0], cell);
        if (!id.ok()) return FromStatus(id.status());
        return CommandResult::Ok("id=" + IdStr(id.value()) +
                                 " name=" + args[0]);
      });

  add("create_net", "create_net <name>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 1, "create_net <name>")) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        const Result<ObjectId> id = ctx.project.design->CreateNet(args[0]);
        if (!id.ok()) return FromStatus(id.status());
        return CommandResult::Ok("id=" + IdStr(id.value()) +
                                 " name=" + args[0]);
      });

  add("create_port", "create_port <name> <in|out|inout>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad =
                ExpectCount(args, 2, "create_port <name> <in|out|inout>")) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        db::Direction direction;
        if (args[1] == "in") {
          direction = db::Direction::kInput;
        } else if (args[1] == "out") {
          direction = db::Direction::kOutput;
        } else if (args[1] == "inout") {
          direction = db::Direction::kInout;
        } else {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "direction must be in, out or inout, got: " + args[1]);
        }
        const Result<ObjectId> id =
            ctx.project.design->CreatePort(args[0], direction);
        if (!id.ok()) return FromStatus(id.status());
        return CommandResult::Ok("id=" + IdStr(id.value()) +
                                 " name=" + args[0]);
      });

  add("connect", "connect <instance> <pin> <net>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad =
                ExpectCount(args, 3, "connect <instance> <pin> <net>")) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        const ObjectId instance =
            ctx.project.design->Find(ObjectKind::kInstance, args[0]);
        if (instance.is_null()) {
          return CommandResult::Fail(Diag::kNotFound,
                                     "unknown instance: " + args[0]);
        }
        const ObjectId net = ctx.project.design->Find(ObjectKind::kNet, args[2]);
        if (net.is_null()) {
          return CommandResult::Fail(Diag::kNotFound,
                                     "unknown net: " + args[2]);
        }
        const Result<ObjectId> id =
            ctx.project.design->Connect(instance, args[1], net);
        if (!id.ok()) return FromStatus(id.status());
        return CommandResult::Ok("id=" + IdStr(id.value()) + " name=" +
                                 args[0] + "/" + args[1]);
      });

  add("create_scenario",
      "create_scenario <name> <mode> <corner> <estimate|extracted>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 4,
                                   "create_scenario <name> <mode> "
                                   "<corner> <estimate|extracted>")) {
          return *bad;
        }
        db::ParasiticsLevel level;
        if (args[3] == "estimate") {
          level = db::ParasiticsLevel::kEstimate;
        } else if (args[3] == "extracted") {
          level = db::ParasiticsLevel::kExtracted;
        } else {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "parasitics level must be estimate or extracted, got: " +
                  args[3]);
        }
        const Result<db::ScenarioId> id =
            ctx.project.scenarios.Create(args[0], args[1], args[2], level);
        if (!id.ok()) return FromStatus(id.status());
        return CommandResult::Ok("scenario=" + args[0] +
                                 " id=" + std::to_string(id.value()));
      });

  add("list_scenarios", "list_scenarios",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "list_scenarios")) return *bad;
        std::string out;
        for (const db::Scenario& s : ctx.project.scenarios.all()) {
          if (!out.empty()) out += "\n";
          out += "scenario " + s.name + " mode=" + s.mode +
                 " corner=" + s.corner + " parasitics=" +
                 std::string(s.parasitics == db::ParasiticsLevel::kEstimate
                                 ? "estimate"
                                 : "extracted") +
                 (s.active ? " active=1" : " active=0");
        }
        if (out.empty()) out = "scenarios=0";
        return CommandResult::Ok(out);
      });

  // The design-construction clock record. It binds a clock name to
  // a design target and carries no timing semantics: no period, no
  // waveform. It used to be called create_clock; that name is now
  // the SDC command below, so scripts using the old form must move
  // to bind_clock (see docs/sdc-commands.md).
  add("bind_clock", "bind_clock <name> <target>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad =
                ExpectCount(args, 2, "bind_clock <name> <target>")) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        const db::ConstraintId id = ctx.project.constraints.Add(
            db::ConstraintKind::kClock, args[0], args[1], *ctx.project.design);
        const db::Constraint* c = ctx.project.constraints.Find(id);
        std::string payload = "constraint=" + std::to_string(id) +
                              " status=" + StatusWord(c->status) +
                              " target=" + args[1];
        if (c->status == db::BindingStatus::kBound) {
          payload += " object=" + IdStr(c->bound_object);
        }
        return CommandResult::Ok(payload);
      });

  add("add_constraint", "add_constraint <kind> <name> <target>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(
                args, 3, "add_constraint <kind> <name> <target>")) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        const auto kind = ParseConstraintKind(args[0]);
        if (!kind.has_value()) {
          return CommandResult::Fail(Diag::kNotFound,
                                     "unknown constraint kind: " + args[0]);
        }
        const db::ConstraintId id =
            ctx.project.constraints.Add(*kind, args[1], args[2], *ctx.project.design);
        const db::Constraint* c = ctx.project.constraints.Find(id);
        return CommandResult::Ok("constraint=" + std::to_string(id) +
                                 " status=" + StatusWord(c->status) +
                                 " target=" + args[2]);
      });

  add("constraint_coverage", "constraint_coverage",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "constraint_coverage")) {
          return *bad;
        }
        const db::CoverageReport report = ctx.project.constraints.Coverage();
        return CommandResult::Ok(
            "total=" + std::to_string(report.total) +
            " bound=" + std::to_string(report.bound) +
            " unresolved=" + std::to_string(report.unresolved) +
            " empty=" + std::to_string(report.empty) +
            (report.complete() ? " complete=1" : " complete=0"));
      });

  add("list_constraints", "list_constraints",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "list_constraints")) {
          return *bad;
        }
        std::string out;
        for (const db::Constraint& c : ctx.project.constraints.all()) {
          if (!out.empty()) out += "\n";
          out += "constraint " + std::to_string(c.id) + " kind=" +
                 ConstraintKindWord(c.kind) + " name=" + c.name +
                 " target=" + c.target_spec +
                 " status=" + StatusWord(c.status);
          if (c.status == db::BindingStatus::kBound) {
            out += " object=" + IdStr(c.bound_object);
          }
          if (!c.params.empty()) {
            out += " params=";
            for (std::size_t k = 0; k < c.params.size(); ++k) {
              if (k != 0) out += ";";
              out += c.params[k].first + "=" + c.params[k].second;
            }
          }
        }
        if (out.empty()) out = "constraints=0";
        return CommandResult::Ok(out);
      });

  // ---- waivers (waiver-model unit) ---------------------------------
  // The waiver commands: set_waiver records a named approval for
  // a named violation, list_waivers shows the set with its derived
  // status, remove_waiver drops one by name, waiver_coverage
  // counts the set by status. A waiver is a reporting disposition
  // only: nothing here changes what the engine checks, and
  // matching is exact on kind, class, target, and scene, with no
  // wildcards in v1. See docs/waiver-model.md.
  add("set_waiver",
      "set_waiver -kind <timing|check|coverage> -class <class> "
      "-target <endpoint|pin> [-scene <name>] "
      "[-expires <YYYY-MM-DD>] -reason <text> -approved_by <name> "
      "-name <name>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-kind", 1, false},
                 {"-class", 1, false},
                 {"-target", 1, false},
                 {"-scene", 1, false},
                 {"-expires", 1, false},
                 {"-reason", 1, false},
                 {"-approved_by", 1, false},
                 {"-name", 1, false}},
                "set_waiver", opts)) {
          return *bad;
        }
        if (!opts.Positionals().empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_waiver: unexpected positional argument: " +
                  opts.Positionals()[0]);
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        for (const char* required :
             {"-kind", "-class", "-target", "-reason", "-approved_by",
              "-name"}) {
          if (!opts.Seen(required)) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                std::string("set_waiver: option ") + required +
                    " is required");
          }
        }
        const std::string kind_word = *opts.Value("-kind");
        if (kind_word == "path") {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_waiver: path waivers arrive after get_timing_paths "
              "lands (kind path is not in v1)");
        }
        const std::optional<db::WaiverKind> kind =
            db::ParseWaiverKind(kind_word);
        if (!kind.has_value()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_waiver: unknown waiver kind: " + kind_word +
                  " (timing, check, coverage)");
        }
        std::vector<std::string> known_scenes;
        for (const db::Scenario& scenario :
             ctx.project.scenarios.all()) {
          known_scenes.push_back(scenario.name);
        }
        const Result<db::WaiverId> added = ctx.project.waivers.Add(
            *kind, *opts.Value("-name"), *opts.Value("-class"),
            *opts.Value("-target"),
            opts.Seen("-scene") ? *opts.Value("-scene") : "",
            *opts.Value("-reason"), *opts.Value("-approved_by"),
            opts.Seen("-expires") ? *opts.Value("-expires") : "",
            ctx.project.ledger.current_revision(), known_scenes);
        if (!added.ok()) return FromStatus(added.status());
        return CommandResult::Ok(
            "waiver=" + std::to_string(added.value()) +
            " name=" + *opts.Value("-name") +
            " status=unmatched matches=0");
      });

  add("list_waivers", "list_waivers",
      [](CommandContext& ctx,
         const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "list_waivers")) {
          return *bad;
        }
        if (ctx.project.waivers.all().empty()) {
          return CommandResult::Ok("waivers=0");
        }
        const WaiverEvaluations evaluated = EvaluateWaivers(ctx);
        std::string out;
        for (std::size_t i = 0; i < ctx.project.waivers.all().size();
             ++i) {
          const db::Waiver& waiver = ctx.project.waivers.all()[i];
          const WaiverEvaluation& evaluation = evaluated.per_waiver[i];
          if (!out.empty()) out += "\n";
          out += "waiver=" + std::to_string(waiver.id) +
                 " name=" + waiver.name +
                 " kind=" + db::WaiverKindWord(waiver.kind) +
                 " class=" + waiver.klass + " target=" + waiver.target +
                 " scene=" + (waiver.scene.empty() ? "all" : waiver.scene) +
                 " status=" + db::WaiverStatusWord(evaluation.status) +
                 " matches=" + std::to_string(evaluation.matches) +
                 " reason=" + waiver.reason +
                 " approved_by=" + waiver.approved_by +
                 " expires=" +
                 (waiver.expires.empty() ? "-" : waiver.expires) +
                 " created_revision=" +
                 std::to_string(waiver.created_revision) +
                 " evaluated=" + (evaluation.evaluated ? "run" : "none");
        }
        return CommandResult::Ok(out);
      });

  add("remove_waiver", "remove_waiver <name>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad =
                ExpectCount(args, 1, "remove_waiver <name>")) {
          return *bad;
        }
        if (!ctx.project.waivers.Remove(args[0])) {
          std::string known;
          for (const db::Waiver& waiver :
               ctx.project.waivers.all()) {
            if (!known.empty()) known += ", ";
            known += waiver.name;
          }
          return CommandResult::Fail(
              Diag::kNotFound,
              "remove_waiver: unknown waiver: " + args[0] +
                  (known.empty() ? " (no waivers)"
                                 : " (known waivers: " + known + ")"));
        }
        return CommandResult::Ok(
            "removed=" + args[0] +
            " waivers=" +
            std::to_string(ctx.project.waivers.all().size()));
      });

  add("waiver_coverage", "waiver_coverage",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "waiver_coverage")) {
          return *bad;
        }
        const WaiverEvaluations evaluated = EvaluateWaivers(ctx);
        return CommandResult::Ok(
            "total=" +
            std::to_string(ctx.project.waivers.all().size()) +
            " active=" + std::to_string(evaluated.active) +
            " unmatched=" + std::to_string(evaluated.unmatched) +
            " expired=" + std::to_string(evaluated.expired));
      });

  // ---- SDC command family (Immediate unit 3) -----------------------
  // Each command stores real constraints in the session's constraint
  // set, with its semantics as parameters, so list_constraints,
  // constraint_coverage, checkpoints, and later check commands see
  // them. Nothing here is an accept-and-ignore stub: a semantic the
  // session model cannot represent fails fast with the gap named.
  // Boundary, stated plainly: run_timing still reads its SDC from
  // the file recorded by read_sdc; these registry constraints are
  // session state, not STA input, until a later unit wires session
  // constraints into the timing service (see docs/sdc-commands.md).

  add("create_clock",
      "create_clock -period <ns> [-waveform <rise> <fall>] "
      "[-name <name>] [-add] <target>...",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-period", 1, false},
                 {"-waveform", 2, false},
                 {"-name", 1, false},
                 {"-add", 0, false}},
                "create_clock", opts)) {
          return *bad;
        }
        // The old construction form carried no flags and exactly
        // two positionals. It no longer parses as anything else, so
        // name the migration instead of reporting a bare arity error.
        if (!opts.Seen("-period") && !opts.Seen("-waveform") &&
            !opts.Seen("-name") && !opts.Seen("-add") &&
            opts.Positionals().size() == 2) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "create_clock is now the SDC command; the "
              "design-construction record moved to bind_clock "
              "<name> <target>");
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        if (!opts.Seen("-period")) {
          return CommandResult::Fail(Diag::kInvalidArgument,
                                     "create_clock: option -period is "
                                     "required");
        }
        double period = 0.0;
        if (auto bad = ParseOptDouble(opts, "-period", "create_clock",
                                      period)) {
          return *bad;
        }
        if (period <= 0.0) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "create_clock: -period must be positive, got: " +
                  FormatNum(period));
        }
        std::vector<std::pair<std::string, std::string>> params;
        params.emplace_back("period_ns", FormatNum(period));
        if (opts.Seen("-waveform")) {
          const std::vector<std::string> wave = opts.Values("-waveform");
          double rise = 0.0;
          double fall = 0.0;
          if (!ParseDouble(wave[0], rise) ||
              !ParseDouble(wave[1], fall)) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "create_clock: -waveform needs two numbers, got: " +
                    wave[0] + " " + wave[1]);
          }
          if (rise < 0.0 || fall < 0.0 || rise >= fall ||
              fall > period) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "create_clock: -waveform needs 0 <= rise < fall <= "
                "period, got: " +
                    FormatNum(rise) + " " + FormatNum(fall) +
                    " with period " + FormatNum(period));
          }
          params.emplace_back("waveform_rise_ns", FormatNum(rise));
          params.emplace_back("waveform_fall_ns", FormatNum(fall));
        }
        std::vector<std::string> targets;
        if (auto bad = NormalizeTargets(opts.Positionals(), "create_clock", ctx,
                                        targets)) {
          return *bad;
        }
        if (targets.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "create_clock: at least one target is required");
        }
        std::string name;
        if (opts.Value("-name").has_value()) {
          name = *opts.Value("-name");
        } else if (targets.size() == 1) {
          name = targets[0];
        } else {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "create_clock: -name is required for several targets");
        }
        if (name.empty()) {
          return CommandResult::Fail(Diag::kInvalidArgument,
                                     "create_clock: -name must not be "
                                     "empty");
        }
        // Replace-by-default, scoped to SDC clock rows: construction
        // records (bind_clock) sharing the name are untouched.
        if (!opts.Has("-add")) {
          std::vector<db::ConstraintId> dead;
          for (const db::Constraint& c :
               ctx.project.constraints.all()) {
            if (c.kind == db::ConstraintKind::kClock &&
                c.name == name &&
                c.Param("period_ns").has_value()) {
              dead.push_back(c.id);
            }
          }
          for (db::ConstraintId id : dead) {
            ctx.project.constraints.Remove(id);
          }
        }
        return CommandResult::Ok(StoreTargets(
            ctx, db::ConstraintKind::kClock, targets,
            std::vector<std::string>(targets.size(), name), params));
      });

  add("create_generated_clock",
      "create_generated_clock -source <pin> [-master_clock <name>] "
      "[-divide_by <n>] [-multiply_by <n>] [-invert] [-add] "
      "[-combinational] [-name <name>] <target>...",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-source", 1, false},
                 {"-master_clock", 1, false},
                 {"-divide_by", 1, false},
                 {"-multiply_by", 1, false},
                 {"-invert", 0, false},
                 {"-add", 0, false},
                 {"-combinational", 0, false},
                 {"-name", 1, false}},
                "create_generated_clock", opts)) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        if (!opts.Seen("-source")) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "create_generated_clock: option -source is required");
        }
        std::vector<std::string> sources;
        if (auto bad = ExpandTargetToken(*opts.Value("-source"),
                                         "create_generated_clock", ctx,
                                         sources)) {
          return *bad;
        }
        if (sources.size() != 1) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "create_generated_clock: -source needs exactly one "
              "object, the collection holds " +
                  std::to_string(sources.size()));
        }
        const std::string source = sources.front();
        const bool combinational = opts.Has("-combinational");
        if (!combinational && !opts.Seen("-master_clock")) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "create_generated_clock: -master_clock or "
              "-combinational is required");
        }
        long divide_by = 0;
        long multiply_by = 0;
        if (opts.Seen("-divide_by")) {
          if (!ParseInt(*opts.Value("-divide_by"), divide_by) ||
              divide_by <= 0) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "create_generated_clock: -divide_by needs a positive "
                "integer, got: " +
                    *opts.Value("-divide_by"));
          }
        }
        if (opts.Seen("-multiply_by")) {
          if (!ParseInt(*opts.Value("-multiply_by"), multiply_by) ||
              multiply_by <= 0) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "create_generated_clock: -multiply_by needs a "
                "positive integer, got: " +
                    *opts.Value("-multiply_by"));
          }
        }
        if (!combinational && divide_by == 0 && multiply_by == 0) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "create_generated_clock: at least one of -divide_by, "
              "-multiply_by is required (without -combinational)");
        }
        std::vector<std::string> targets;
        if (auto bad = NormalizeTargets(opts.Positionals(),
                                        "create_generated_clock", ctx,
                                        targets)) {
          return *bad;
        }
        if (targets.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "create_generated_clock: at least one target is "
              "required");
        }
        std::string name;
        if (opts.Value("-name").has_value()) {
          name = *opts.Value("-name");
        } else if (targets.size() == 1) {
          name = targets[0];
        } else {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "create_generated_clock: -name is required for "
              "several targets");
        }
        if (name.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "create_generated_clock: -name must not be empty");
        }
        std::vector<std::pair<std::string, std::string>> params;
        params.emplace_back("source", source);
        if (opts.Seen("-master_clock")) {
          params.emplace_back("master_clock",
                              *opts.Value("-master_clock"));
        }
        if (divide_by != 0) {
          params.emplace_back("divide_by", std::to_string(divide_by));
        }
        if (multiply_by != 0) {
          params.emplace_back("multiply_by",
                              std::to_string(multiply_by));
        }
        if (opts.Has("-invert")) params.emplace_back("invert", "1");
        if (combinational) params.emplace_back("combinational", "1");
        if (!opts.Has("-add")) {
          ReplaceNamed(ctx, db::ConstraintKind::kGeneratedClock, name);
        }
        return CommandResult::Ok(StoreTargets(
            ctx, db::ConstraintKind::kGeneratedClock, targets,
            std::vector<std::string>(targets.size(), name), params));
      });

  add("set_clock_gating_check",
      "set_clock_gating_check [-setup <ns>] [-hold <ns>] "
      "[-high | -low] <target>...",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-setup", 1, false},
                 {"-hold", 1, false},
                 {"-high", 0, false},
                 {"-low", 0, false}},
                "set_clock_gating_check", opts)) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        if (!opts.Seen("-setup") && !opts.Seen("-hold")) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_clock_gating_check: at least one of -setup, "
              "-hold is required");
        }
        if (opts.Has("-high") && opts.Has("-low")) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_clock_gating_check: -high and -low conflict");
        }
        std::vector<std::pair<std::string, std::string>> params;
        double value = 0.0;
        if (opts.Seen("-setup")) {
          if (auto bad = ParseOptDouble(opts, "-setup",
                                        "set_clock_gating_check",
                                        value)) {
            return *bad;
          }
          params.emplace_back("setup_ns", FormatNum(value));
        }
        if (opts.Seen("-hold")) {
          if (auto bad = ParseOptDouble(opts, "-hold",
                                        "set_clock_gating_check",
                                        value)) {
            return *bad;
          }
          params.emplace_back("hold_ns", FormatNum(value));
        }
        params.emplace_back(
            "edge",
            opts.Has("-high") ? "high" : (opts.Has("-low") ? "low" : "both"));
        std::vector<std::string> targets;
        if (auto bad = NormalizeTargets(opts.Positionals(),
                                        "set_clock_gating_check", ctx,
                                        targets)) {
          return *bad;
        }
        if (targets.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_clock_gating_check: at least one target is "
              "required");
        }
        std::vector<std::string> names;
        for (const std::string& t : targets) {
          names.push_back("clock_gating_check_" + t);
        }
        return CommandResult::Ok(StoreTargets(
            ctx, db::ConstraintKind::kClockGatingCheck, targets, names,
            params));
      });

  add("set_data_check",
      "set_data_check -from <obj> [-from <obj>...] -to <obj> "
      "[-to <obj>...] [-setup <ns>] [-hold <ns>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-from", 1, true},
                 {"-to", 1, true},
                 {"-setup", 1, false},
                 {"-hold", 1, false}},
                "set_data_check", opts)) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        if (!opts.Seen("-from") || !opts.Seen("-to")) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_data_check: -from and -to are both required");
        }
        if (!opts.Seen("-setup") && !opts.Seen("-hold")) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_data_check: at least one of -setup, -hold is "
              "required");
        }
        if (!opts.Positionals().empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_data_check: unexpected positional argument: " +
                  opts.Positionals()[0]);
        }
        std::vector<std::pair<std::string, std::string>> base;
        double value = 0.0;
        if (opts.Seen("-setup")) {
          if (auto bad = ParseOptDouble(opts, "-setup", "set_data_check",
                                        value)) {
            return *bad;
          }
          base.emplace_back("setup_ns", FormatNum(value));
        }
        if (opts.Seen("-hold")) {
          if (auto bad = ParseOptDouble(opts, "-hold", "set_data_check",
                                        value)) {
            return *bad;
          }
          base.emplace_back("hold_ns", FormatNum(value));
        }
        std::vector<std::string> froms;
        std::vector<std::string> tos;
        if (auto bad = NormalizeTargets(opts.Values("-from"),
                                        "set_data_check", ctx, froms)) {
          return *bad;
        }
        if (auto bad = NormalizeTargets(opts.Values("-to"),
                                        "set_data_check", ctx, tos)) {
          return *bad;
        }
        // One row per (from, to) pair, bound to the constrained
        // endpoint. The from endpoint is recorded, not bound, in
        // this increment; a later unit can bind it.
        std::string payload;
        for (const std::string& to : tos) {
          for (const std::string& from : froms) {
            std::vector<std::pair<std::string, std::string>> params =
                base;
            params.emplace_back("from", from);
            const db::ConstraintId id = ctx.project.constraints.Add(
                db::ConstraintKind::kDataCheck,
                "data_check_" + from + "_to_" + to, to,
                *ctx.project.design, params);
            const db::Constraint* c =
                ctx.project.constraints.Find(id);
            if (!payload.empty()) payload += "\n";
            payload += "constraint=" + std::to_string(id) +
                       " status=" + StatusWord(c->status) +
                       " target=" + to;
            if (c->status == db::BindingStatus::kBound) {
              payload += " object=" + IdStr(c->bound_object);
            }
            payload += " params=";
            for (std::size_t k = 0; k < params.size(); ++k) {
              if (k != 0) payload += ";";
              payload += params[k].first + "=" + params[k].second;
            }
          }
        }
        return CommandResult::Ok(payload);
      });

  add("set_min_pulse_width",
      "set_min_pulse_width <ns> [-high | -low] <target>...",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-high", 0, false}, {"-low", 0, false}},
                "set_min_pulse_width", opts)) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        if (opts.Has("-high") && opts.Has("-low")) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_min_pulse_width: -high and -low conflict");
        }
        if (opts.Positionals().size() < 2) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "usage: eos::set_min_pulse_width <ns> [-high | -low] "
              "<target>...");
        }
        double value = 0.0;
        if (!ParseDouble(opts.Positionals()[0], value)) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_min_pulse_width: width needs a number, got: " +
                  opts.Positionals()[0]);
        }
        if (value <= 0.0) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_min_pulse_width: width must be positive, got: " +
                  FormatNum(value));
        }
        std::vector<std::string> raw_targets(
            opts.Positionals().begin() + 1, opts.Positionals().end());
        std::vector<std::string> targets;
        if (auto bad = NormalizeTargets(raw_targets, "set_min_pulse_width", ctx,
                                        targets)) {
          return *bad;
        }
        std::vector<std::pair<std::string, std::string>> params;
        params.emplace_back("value_ns", FormatNum(value));
        params.emplace_back(
            "edge",
            opts.Has("-high") ? "high" : (opts.Has("-low") ? "low" : "both"));
        std::vector<std::string> names;
        for (const std::string& t : targets) {
          names.push_back("min_pulse_width_" + t);
        }
        return CommandResult::Ok(StoreTargets(
            ctx, db::ConstraintKind::kMinPulseWidth, targets, names,
            params));
      });

  add("set_sense",
      "set_sense (-positive | -negative | -stop_propagation) "
      "[-clock <name>...] <pin>...",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-positive", 0, false},
                 {"-negative", 0, false},
                 {"-stop_propagation", 0, false},
                 {"-clock", 1, true}},
                "set_sense", opts)) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        const int types = (opts.Has("-positive") ? 1 : 0) +
                          (opts.Has("-negative") ? 1 : 0) +
                          (opts.Has("-stop_propagation") ? 1 : 0);
        if (types != 1) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_sense: exactly one of -positive, -negative, "
              "-stop_propagation is required");
        }
        std::vector<std::string> targets;
        if (auto bad = NormalizeTargets(opts.Positionals(), "set_sense", ctx,
                                        targets)) {
          return *bad;
        }
        if (targets.empty()) {
          return CommandResult::Fail(Diag::kInvalidArgument,
                                     "set_sense: at least one pin is "
                                     "required");
        }
        std::vector<std::pair<std::string, std::string>> params;
        params.emplace_back("sense",
                            opts.Has("-positive")
                                ? "positive"
                                : (opts.Has("-negative")
                                       ? "negative"
                                       : "stop_propagation"));
        // Clock names are recorded, not bound, in this increment.
        if (opts.Seen("-clock")) {
          std::string clocks;
          for (const std::string& clock : opts.Values("-clock")) {
            if (!clocks.empty()) clocks += " ";
            clocks += clock;
          }
          params.emplace_back("sense_clocks", clocks);
        }
        std::vector<std::string> names;
        for (const std::string& t : targets) {
          names.push_back("sense_" + t);
        }
        return CommandResult::Ok(StoreTargets(
            ctx, db::ConstraintKind::kSense, targets, names, params));
      });

  add("set_ideal_network", "set_ideal_network [-no_propagate] <target>...",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(args, {{"-no_propagate", 0, false}},
                                         "set_ideal_network", opts)) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        std::vector<std::string> targets;
        if (auto bad = NormalizeTargets(opts.Positionals(),
                                        "set_ideal_network", ctx, targets)) {
          return *bad;
        }
        if (targets.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_ideal_network: at least one target is required");
        }
        std::vector<std::pair<std::string, std::string>> params;
        if (opts.Has("-no_propagate")) {
          params.emplace_back("no_propagate", "1");
        }
        std::vector<std::string> names;
        for (const std::string& t : targets) {
          names.push_back("ideal_network_" + t);
        }
        return CommandResult::Ok(StoreTargets(
            ctx, db::ConstraintKind::kIdealNetwork, targets, names,
            params));
      });

  add("set_ideal_latency",
      "set_ideal_latency <ns> [-rise | -fall] [-min | -max] "
      "<target>...",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-rise", 0, false},
                 {"-fall", 0, false},
                 {"-min", 0, false},
                 {"-max", 0, false}},
                "set_ideal_latency", opts)) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        if (opts.Positionals().size() < 2) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "usage: eos::set_ideal_latency <ns> [-rise | -fall] "
              "[-min | -max] <target>...");
        }
        double value = 0.0;
        if (!ParseDouble(opts.Positionals()[0], value)) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_ideal_latency: latency needs a number, got: " +
                  opts.Positionals()[0]);
        }
        if (value < 0.0) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_ideal_latency: latency must not be negative, "
              "got: " +
                  FormatNum(value));
        }
        std::vector<std::string> raw_targets(
            opts.Positionals().begin() + 1, opts.Positionals().end());
        std::vector<std::string> targets;
        if (auto bad = NormalizeTargets(raw_targets, "set_ideal_latency", ctx,
                                        targets)) {
          return *bad;
        }
        std::vector<std::pair<std::string, std::string>> params;
        params.emplace_back("value_ns", FormatNum(value));
        params.emplace_back(
            "edge",
            opts.Has("-rise") && !opts.Has("-fall")
                ? "rise"
                : (!opts.Has("-rise") && opts.Has("-fall") ? "fall"
                                                            : "both"));
        params.emplace_back(
            "delay",
            opts.Has("-min") && !opts.Has("-max")
                ? "min"
                : (!opts.Has("-min") && opts.Has("-max") ? "max" : "both"));
        std::vector<std::string> names;
        for (const std::string& t : targets) {
          names.push_back("ideal_latency_" + t);
        }
        return CommandResult::Ok(StoreTargets(
            ctx, db::ConstraintKind::kIdealLatency, targets, names,
            params));
      });

  add("set_ideal_transition",
      "set_ideal_transition <ns> [-rise | -fall] [-min | -max] "
      "<target>...",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-rise", 0, false},
                 {"-fall", 0, false},
                 {"-min", 0, false},
                 {"-max", 0, false}},
                "set_ideal_transition", opts)) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        if (opts.Positionals().size() < 2) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "usage: eos::set_ideal_transition <ns> [-rise | -fall] "
              "[-min | -max] <target>...");
        }
        double value = 0.0;
        if (!ParseDouble(opts.Positionals()[0], value)) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_ideal_transition: transition needs a number, "
              "got: " +
                  opts.Positionals()[0]);
        }
        if (value < 0.0) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_ideal_transition: transition must not be "
              "negative, got: " +
                  FormatNum(value));
        }
        std::vector<std::string> raw_targets(
            opts.Positionals().begin() + 1, opts.Positionals().end());
        std::vector<std::string> targets;
        if (auto bad = NormalizeTargets(raw_targets, "set_ideal_transition", ctx,
                                        targets)) {
          return *bad;
        }
        std::vector<std::pair<std::string, std::string>> params;
        params.emplace_back("value_ns", FormatNum(value));
        params.emplace_back(
            "edge",
            opts.Has("-rise") && !opts.Has("-fall")
                ? "rise"
                : (!opts.Has("-rise") && opts.Has("-fall") ? "fall"
                                                            : "both"));
        params.emplace_back(
            "delay",
            opts.Has("-min") && !opts.Has("-max")
                ? "min"
                : (!opts.Has("-min") && opts.Has("-max") ? "max" : "both"));
        std::vector<std::string> names;
        for (const std::string& t : targets) {
          names.push_back("ideal_transition_" + t);
        }
        return CommandResult::Ok(StoreTargets(
            ctx, db::ConstraintKind::kIdealTransition, targets, names,
            params));
      });

  add("group_path",
      "group_path -name <group> [-from <obj>...] [-to <obj>...] "
      "[-through <obj>...] [-weight <w>] [-critical_range <ns>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-name", 1, false},
                 {"-from", 1, true},
                 {"-to", 1, true},
                 {"-through", 1, true},
                 {"-weight", 1, false},
                 {"-critical_range", 1, false}},
                "group_path", opts)) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        if (!opts.Seen("-name") || opts.Value("-name")->empty()) {
          return CommandResult::Fail(Diag::kInvalidArgument,
                                     "group_path: option -name is "
                                     "required");
        }
        if (!opts.Seen("-from") && !opts.Seen("-to") &&
            !opts.Seen("-through")) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "group_path: at least one of -from, -to, -through is "
              "required");
        }
        if (!opts.Positionals().empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "group_path: unexpected positional argument: " +
                  opts.Positionals()[0]);
        }
        double weight = 0.0;
        double critical_range = 0.0;
        if (opts.Seen("-weight")) {
          if (auto bad = ParseOptDouble(opts, "-weight", "group_path",
                                        weight)) {
            return *bad;
          }
        }
        if (opts.Seen("-critical_range")) {
          if (auto bad = ParseOptDouble(opts, "-critical_range",
                                        "group_path", critical_range)) {
            return *bad;
          }
          if (critical_range < 0.0) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "group_path: -critical_range must not be negative, "
                "got: " +
                    FormatNum(critical_range));
          }
        }
        std::vector<std::string> froms;
        std::vector<std::string> tos;
        std::vector<std::string> throughs;
        if (auto bad = NormalizeTargets(opts.Values("-from"), "group_path", ctx,
                                        froms)) {
          return *bad;
        }
        if (auto bad = NormalizeTargets(opts.Values("-to"), "group_path", ctx,
                                        tos)) {
          return *bad;
        }
        if (auto bad = NormalizeTargets(opts.Values("-through"),
                                        "group_path", ctx, throughs)) {
          return *bad;
        }
        const auto join = [](const std::vector<std::string>& items) {
          std::string out;
          for (const std::string& item : items) {
            if (!out.empty()) out += " ";
            out += item;
          }
          return out;
        };
        std::vector<std::pair<std::string, std::string>> params;
        params.emplace_back("group", *opts.Value("-name"));
        // The endpoint role is stored so write_sdc can rebuild the
        // group_path line: the rows' targets are the -to, -through,
        // or -from list, and the role is not always recoverable from
        // the lists alone (a -from list can equal the -to list).
        params.emplace_back(
            "endpoint",
            !tos.empty()
                ? "to"
                : (!throughs.empty() ? "through" : "from"));
        if (!froms.empty()) params.emplace_back("from", join(froms));
        if (!throughs.empty()) {
          params.emplace_back("through", join(throughs));
        }
        if (opts.Seen("-weight")) {
          params.emplace_back("weight", FormatNum(weight));
        }
        if (opts.Seen("-critical_range")) {
          params.emplace_back("critical_range", FormatNum(critical_range));
        }
        // Rows bind to the endpoints: -to first, else -through,
        // else -from. The other lists are recorded, not bound.
        const std::vector<std::string>& endpoints =
            !tos.empty() ? tos : (!throughs.empty() ? throughs : froms);
        const std::string group = *opts.Value("-name");
        ReplaceNamed(ctx, db::ConstraintKind::kGroupPath, group);
        return CommandResult::Ok(StoreTargets(
            ctx, db::ConstraintKind::kGroupPath, endpoints,
            std::vector<std::string>(endpoints.size(), group), params));
      });

  add("set_max_time_borrow", "set_max_time_borrow <ns> <target>...",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(args, {}, "set_max_time_borrow",
                                         opts)) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        if (opts.Positionals().size() < 2) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "usage: eos::set_max_time_borrow <ns> <target>...");
        }
        double value = 0.0;
        if (!ParseDouble(opts.Positionals()[0], value)) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_max_time_borrow: borrow needs a number, got: " +
                  opts.Positionals()[0]);
        }
        if (value < 0.0) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_max_time_borrow: borrow must not be negative, "
              "got: " +
                  FormatNum(value));
        }
        std::vector<std::string> raw_targets(
            opts.Positionals().begin() + 1, opts.Positionals().end());
        std::vector<std::string> targets;
        if (auto bad = NormalizeTargets(raw_targets, "set_max_time_borrow", ctx,
                                        targets)) {
          return *bad;
        }
        std::vector<std::pair<std::string, std::string>> params;
        params.emplace_back("value_ns", FormatNum(value));
        std::vector<std::string> names;
        for (const std::string& t : targets) {
          names.push_back("max_time_borrow_" + t);
        }
        return CommandResult::Ok(StoreTargets(
            ctx, db::ConstraintKind::kMaxTimeBorrow, targets, names,
            params));
      });

  // write_sdc [-compress] <path>
  //
  // Immediate unit 8, review item I5: the single-scenario form.
  // Emits the session constraint set as one SDC file: one line per
  // stored row (clocks and group_path merge by name, upstream
  // replace semantics), explicit get_* collections for every target,
  // no wildcards, no -of_objects. Needs no Liberty and no STA run:
  // it reads ctx.project.constraints, like check_timing. Never
  // mutates session state. A row the file cannot express is skipped
  // and reported, in the payload and in the file's own footer, never
  // dropped silently. With no design open every row skips as "no
  // design is open" and the file is the header plus the skip list.
  add("write_sdc",
      "write_sdc [-compress] <path>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args, {{"-compress", 0, false}}, "write_sdc", opts)) {
          return *bad;
        }
        if (opts.Positionals().size() != 1) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "write_sdc: expected exactly one output path; usage: "
              "write_sdc [-compress] <path>");
        }
        const std::string path = opts.Positionals()[0];
        const db::Design* design = ctx.project.design.has_value()
                                        ? &*ctx.project.design
                                        : nullptr;
        const WriteSdcPlan plan =
            WriteSdcPlanFor(design, ctx.project.constraints);
        std::vector<const db::Scenario*> scenarios;
        for (const db::Scenario* s :
             ctx.project.scenarios.ActiveScenarios()) {
          scenarios.push_back(s);
        }
        const std::string text = WriteSdcRender(plan, scenarios);
        std::string why;
        if (!WriteSdcWriteFile(path, text, opts.Has("-compress"), why)) {
          return CommandResult::Fail(Diag::kIoError, why);
        }
        std::string payload = "sdc=" + path +
                              " constraints=" +
                              std::to_string(plan.emitted) +
                              " skipped=" +
                              std::to_string(plan.skipped.size());
        for (const WriteSdcSkip& skip : plan.skipped) {
          payload += "\nskipped: " + skip.kind + " " + skip.name + " " +
                     skip.target + " (" + skip.reason + ")";
        }
        return CommandResult::Ok(payload);
      });

  add("rebind_constraints", "rebind_constraints",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "rebind_constraints")) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        ctx.project.constraints.RebindAll(*ctx.project.design);
        const db::CoverageReport report = ctx.project.constraints.Coverage();
        return CommandResult::Ok(
            "total=" + std::to_string(report.total) +
            " bound=" + std::to_string(report.bound) +
            " unresolved=" + std::to_string(report.unresolved) +
            " empty=" + std::to_string(report.empty) +
            (report.complete() ? " complete=1" : " complete=0"));
      });

  // ---- check_timing (Immediate unit 4, review item I1) -------------
  // The constraint-completeness gate over the session constraint
  // set and the session design. The default set runs unless
  // -exclude removes a check; -include adds optional checks.
  // -verbose adds one finding line per finding; -summary
  // selects the summary form, which is also the default, and
  // conflicts with -verbose. The payload is the summary form:
  // verdict= first, then one check= line per selected check in
  // table order, plus finding= lines under -verbose. The
  // command needs an open design but no Liberty and no STA run:
  // the gate runs before run_timing, where the guides put it.
  // It reads stored binding status, so run rebind_constraints
  // first when the design changed after the constraints were
  // authored. It never mutates session state.
  add("check_timing",
      "check_timing [-include <check>]... [-exclude <check>]... "
      "[-verbose] [-summary]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-include", 1, true},
                 {"-exclude", 1, true},
                 {"-verbose", 0, false},
                 {"-summary", 0, false}},
                "check_timing", opts)) {
          return *bad;
        }
        if (!opts.Positionals().empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "check_timing: unexpected positional argument: " +
                  opts.Positionals()[0]);
        }
        if (opts.Has("-verbose") && opts.Has("-summary")) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "check_timing: -verbose and -summary conflict");
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        // Values() returns by value: bind the vectors first, so the
        // set constructors take both iterators from the same object.
        const std::vector<std::string> include_values =
            opts.Values("-include");
        const std::vector<std::string> exclude_values =
            opts.Values("-exclude");
        const std::set<std::string> included(include_values.begin(),
                                             include_values.end());
        const std::set<std::string> excluded(exclude_values.begin(),
                                             exclude_values.end());
        for (const std::string& name : included) {
          if (FindCheckTimingCheck(name) == nullptr) {
            return CommandResult::Fail(
                Diag::kNotFound,
                "check_timing: unknown check: " + name +
                    " (known checks: " + CheckTimingKnownChecks() + ")");
          }
        }
        for (const std::string& name : excluded) {
          const CheckTimingCheck* check = FindCheckTimingCheck(name);
          if (check == nullptr) {
            return CommandResult::Fail(
                Diag::kNotFound,
                "check_timing: unknown check: " + name +
                    " (known checks: " + CheckTimingKnownChecks() + ")");
          }
          if (!check->is_default && included.count(name) == 0) {
            return CommandResult::Fail(
                Diag::kNotFound,
                "check_timing: -exclude names a check that is not in "
                "the run: " +
                    name + " (include it first)");
          }
        }
        std::vector<const CheckTimingCheck*> run;
        for (const CheckTimingCheck& check : kCheckTimingChecks) {
          const bool selected =
              (check.is_default || included.count(check.name) != 0) &&
              excluded.count(check.name) == 0;
          if (selected) run.push_back(&check);
        }
        if (run.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "check_timing: no checks selected");
        }
        std::vector<CheckTimingOutcome> outcomes;
        for (const CheckTimingCheck* check : run) {
          if (check->run == nullptr) {
            outcomes.push_back(CheckTimingNotRun(*check));
          } else {
            outcomes.push_back(
                check->run(*ctx.project.design, ctx.project.constraints));
          }
        }
        // Waivers (waiver-model unit): a finding a check waiver
        // covers is still listed, marked with its waiver name,
        // and no longer fails the gate. The verdict follows
        // option (b): pass with the waived count named when every
        // finding is waived. Per-check status stays raw (fail
        // iff findings non-empty); findings= stays the total
        // count; waived= is the covered count.
        const std::string today = db::TodayUtc();
        std::vector<std::size_t> waived_counts(outcomes.size(), 0);
        std::vector<std::vector<std::string>> waived_names(
            outcomes.size());
        std::set<std::string> matched_waivers;
        std::size_t total_waived = 0;
        for (std::size_t i = 0; i < outcomes.size(); ++i) {
          for (const std::string& finding : outcomes[i].findings) {
            const db::Waiver* waiver = WaiverFor(
                ctx.project.waivers, db::WaiverKind::kCheck,
                outcomes[i].name, CheckTimingFindingObject(finding),
                "", today);
            if (waiver == nullptr) {
              waived_names[i].push_back("-");
            } else {
              ++waived_counts[i];
              ++total_waived;
              waived_names[i].push_back(waiver->name);
              matched_waivers.insert(waiver->name);
            }
          }
        }
        bool any_fail = false;
        bool any_not_run = false;
        for (std::size_t i = 0; i < outcomes.size(); ++i) {
          if (outcomes[i].status == "fail" &&
              waived_counts[i] < outcomes[i].findings.size()) {
            any_fail = true;
          }
          if (outcomes[i].status == "not_run") any_not_run = true;
        }
        const std::string verdict =
            any_fail ? "fail" : (any_not_run ? "incomplete" : "pass");
        std::string payload = "verdict=" + verdict +
                              " waived=" + std::to_string(total_waived);
        for (std::size_t i = 0; i < outcomes.size(); ++i) {
          const CheckTimingOutcome& outcome = outcomes[i];
          payload += "\ncheck=" + outcome.name +
                     " status=" + outcome.status + " findings=" +
                     std::to_string(outcome.findings.size());
          if (outcome.status == "not_run") {
            payload += " reason=" + outcome.reason;
          }
          payload += " waived=" + std::to_string(waived_counts[i]);
          if (opts.Has("-verbose")) {
            for (std::size_t k = 0; k < outcome.findings.size(); ++k) {
              payload += "\nfinding=" + outcome.name + " " +
                         outcome.findings[k] +
                         " waived=" + waived_names[i][k];
            }
          }
        }
        payload += "\nwaivers_unmatched=" +
                   WaiverUnmatchedNames(ctx.project.waivers,
                                        db::WaiverKind::kCheck,
                                        matched_waivers, today);
        return CommandResult::Ok(payload);
      });

  // ---- report_clock (Immediate unit 5, review item I2) -------------
  // The clock inventory over the session constraint set: the
  // Clock, Period, Waveform, Attrs, Sources table plus the
  // generated-clock table (Timing Constraints U-2022.12 ch. 2).
  // -skew adds a Skew column reporting the stored clock
  // uncertainty: read_sdc wires set_clock_uncertainty values
  // onto the clock rows, and clocks without one read "none";
  // while no clock carries one, a footer names the gap instead
  // of hiding it. Construction records
  // (bind_clock) carry no period, so they are listed separately
  // after the tables instead of in them. The command needs no
  // design beyond the constraint set and never mutates session
  // state.
  add("report_clock", "report_clock [-skew]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args, {{"-skew", 0, false}}, "report_clock", opts)) {
          return *bad;
        }
        if (!opts.Positionals().empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "report_clock: unexpected positional argument: " +
                  opts.Positionals()[0]);
        }
        const bool skew = opts.Has("-skew");
        const std::vector<ReportClockEntry> entries =
            ReportClockEntries(ctx.project.constraints);
        const std::vector<ReportGeneratedEntry> generated =
            ReportGeneratedEntries(ctx.project.constraints);
        std::vector<const db::Constraint*> records;
        for (const db::Constraint& c : ctx.project.constraints.all()) {
          if (c.kind == db::ConstraintKind::kClock &&
              !c.Param("period_ns").has_value()) {
            records.push_back(&c);
          }
        }
        if (entries.empty() && records.empty()) {
          return CommandResult::Ok("clocks=0");
        }
        std::string payload;
        // The attribute legend lists only the letters this report
        // uses. G is the vendor letter for a generated clock; u
        // is EOS-only for a clock whose target never bound. The
        // vendor letters p, d, and f never appear: EOS has no
        // propagated_clock, dont_touch_network, or fix_hold
        // command.
        const bool any_generated =
            std::any_of(entries.begin(), entries.end(),
                        [](const ReportClockEntry& e) {
                          return e.generated;
                        });
        const bool any_unresolved =
            std::any_of(entries.begin(), entries.end(),
                        [](const ReportClockEntry& e) {
                          return e.unresolved;
                        });
        if (any_generated || any_unresolved) {
          payload += "Attributes:\n";
          if (any_generated) payload += "     G - generated_clock\n";
          if (any_unresolved) {
            payload += "     u - unresolved target (EOS)\n";
          }
          payload += "\n";
        }
        if (!entries.empty()) {
          std::vector<std::vector<std::string>> rows;
          std::vector<std::string> header = {"Clock", "Period",
                                             "Waveform", "Attrs",
                                             "Sources"};
          if (skew) header.push_back("Skew");
          rows.push_back(header);
          for (const ReportClockEntry& entry : entries) {
            std::vector<std::string> row;
            row.push_back(entry.name);
            row.push_back(entry.period_ns.has_value()
                              ? FormatNum(*entry.period_ns)
                              : "-");
            row.push_back(entry.rise_ns.has_value() &&
                                  entry.fall_ns.has_value()
                              ? "{" + FormatNum(*entry.rise_ns) + " " +
                                    FormatNum(*entry.fall_ns) + "}"
                              : "-");
            std::string attrs;
            if (entry.generated) attrs += "G";
            if (entry.unresolved) attrs += "u";
            row.push_back(attrs);
            row.push_back(ReportClockBrace(entry.sources));
            if (skew) {
              row.push_back(entry.uncertainty_setup_ns.has_value()
                                ? FormatNum(*entry.uncertainty_setup_ns)
                                : "none");
            }
            rows.push_back(std::move(row));
          }
          payload += ReportClockRenderTable(std::move(rows));
        }
        if (!generated.empty()) {
          if (!payload.empty()) payload += "\n";
          std::vector<std::vector<std::string>> rows;
          rows.push_back({"Generated Clock", "Master Source",
                          "Generated Source", "Master Clock",
                          "Waveform Modification"});
          for (const ReportGeneratedEntry& entry : generated) {
            rows.push_back({entry.name, entry.master_source,
                            ReportClockBrace(entry.sources),
                            entry.master_clock.empty()
                                ? "-"
                                : entry.master_clock,
                            entry.modification});
          }
          payload += ReportClockRenderTable(std::move(rows));
        }
        if (!records.empty()) {
          if (!payload.empty()) payload += "\n";
          payload += "Clock construction records (bind_clock, no "
                     "period):\n";
          std::sort(records.begin(), records.end(),
                    [](const db::Constraint* a, const db::Constraint* b) {
                      if (a->name != b->name) return a->name < b->name;
                      return a->target_spec < b->target_spec;
                    });
          std::vector<std::vector<std::string>> rows;
          rows.push_back({"Name", "Target"});
          for (const db::Constraint* c : records) {
            rows.push_back({c->name, c->target_spec});
          }
          payload += ReportClockRenderTable(std::move(rows));
        }
        if (skew && !entries.empty()) {
          // The footer prints only while no entry carries an
          // uncertainty: once one does, the column speaks for
          // itself and "none" marks the clocks without one.
          bool any_uncertainty = false;
          for (const ReportClockEntry& entry : entries) {
            if (entry.uncertainty_setup_ns.has_value()) {
              any_uncertainty = true;
              break;
            }
          }
          if (!any_uncertainty) {
            payload += "skew: no clock uncertainty is defined for any "
                       "clock (set_clock_uncertainty is not an EOS "
                       "command yet)\n";
          }
        }
        return CommandResult::Ok(payload);
      });

  add("get_objects",
      "get_objects <cell|instance|net|port|pin|clock> <pattern>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(
                args, 2,
                "get_objects <cell|instance|net|port|pin|clock> "
                "<pattern>")) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        std::vector<CollectionMember> members;
        if (args[0] == "clock") {
          for (const std::string& name : CollectionClockNames(ctx)) {
            if (GlobMatch(args[1], name)) {
              members.push_back(CollectionMember::Clock(name));
            }
          }
        } else {
          const auto kind = ParseObjectKind(args[0]);
          if (!kind.has_value()) {
            return CommandResult::Fail(Diag::kNotFound,
                                       "unknown object kind: " + args[0]);
          }
          for (const ObjectId id :
               EnumerateKind(*ctx.project.design, *kind)) {
            if (GlobMatch(args[1], ctx.project.design->NameOf(id))) {
              members.push_back(CollectionMember::Design(id));
            }
          }
        }
        return CommandResult::Ok(CollectionPayload(
            ctx, MintCollection(ctx, std::move(members))));
      });

  add("sizeof_collection", "sizeof_collection <collection>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad =
                ExpectCount(args, 1, "sizeof_collection <collection>")) {
          return *bad;
        }
        const auto it = ctx.collections.find(args[0]);
        if (it == ctx.collections.end()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "unknown collection: " + args[0]);
        }
        return CommandResult::Ok("count=" +
                                 std::to_string(it->second.size()));
      });

  add("list_collection", "list_collection <collection>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad =
                ExpectCount(args, 1, "list_collection <collection>")) {
          return *bad;
        }
        const auto it = ctx.collections.find(args[0]);
        if (it == ctx.collections.end()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "unknown collection: " + args[0]);
        }
        std::string out;
        for (const CollectionMember& member : it->second) {
          if (!out.empty()) out += "\n";
          out += CollectionDisplayName(ctx, member);
        }
        return CommandResult::Ok(out);
      });

  // ---- collections C1: vocabulary -------------------------------------
  // get_cells returns instances (PrimeTime semantics, and the
  // meaning the SDC layer already uses when it renders an instance
  // as [get_cells <name>]). Library-cell masters are queried with
  // get_objects cell. All get_* commands take an optional glob
  // pattern (default "*"), -filter <expr>, and -of_objects
  // <collection> for traversal.
  add("get_cells",
      "get_cells [-filter <expr>] [-of_objects <collection>] [pattern]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        GetQueryOptions opts;
        if (auto bad = ParseGetQuery(args, "get_cells", opts)) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        std::vector<CollectionMember> members;
        if (opts.of_objects.has_value()) {
          if (auto bad = ApplyOfObjects(ctx, "get_cells",
                                        *opts.of_objects, "instance",
                                        members)) {
            return *bad;
          }
        } else {
          for (const ObjectId id : EnumerateKind(
                   *ctx.project.design, ObjectKind::kInstance)) {
            members.push_back(CollectionMember::Design(id));
          }
        }
        if (auto bad = ApplyPatternAndFilter(ctx, opts, members)) {
          return *bad;
        }
        return CommandResult::Ok(CollectionPayload(
            ctx, MintCollection(ctx, std::move(members))));
      });

  add("get_nets",
      "get_nets [-filter <expr>] [-of_objects <collection>] [pattern]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        GetQueryOptions opts;
        if (auto bad = ParseGetQuery(args, "get_nets", opts)) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        std::vector<CollectionMember> members;
        if (opts.of_objects.has_value()) {
          if (auto bad = ApplyOfObjects(ctx, "get_nets",
                                        *opts.of_objects, "net", members)) {
            return *bad;
          }
        } else {
          for (const ObjectId id : EnumerateKind(*ctx.project.design,
                                                  ObjectKind::kNet)) {
            members.push_back(CollectionMember::Design(id));
          }
        }
        if (auto bad = ApplyPatternAndFilter(ctx, opts, members)) {
          return *bad;
        }
        return CommandResult::Ok(CollectionPayload(
            ctx, MintCollection(ctx, std::move(members))));
      });

  add("get_pins",
      "get_pins [-filter <expr>] [-of_objects <collection>] [pattern]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        GetQueryOptions opts;
        if (auto bad = ParseGetQuery(args, "get_pins", opts)) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        std::vector<CollectionMember> members;
        if (opts.of_objects.has_value()) {
          if (auto bad = ApplyOfObjects(ctx, "get_pins",
                                        *opts.of_objects, "pin", members)) {
            return *bad;
          }
        } else {
          for (const ObjectId id : EnumerateKind(*ctx.project.design,
                                                  ObjectKind::kPin)) {
            members.push_back(CollectionMember::Design(id));
          }
        }
        if (auto bad = ApplyPatternAndFilter(ctx, opts, members)) {
          return *bad;
        }
        return CommandResult::Ok(CollectionPayload(
            ctx, MintCollection(ctx, std::move(members))));
      });

  add("get_ports",
      "get_ports [-filter <expr>] [pattern]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        GetQueryOptions opts;
        if (auto bad = ParseGetQuery(args, "get_ports", opts)) {
          return *bad;
        }
        if (opts.of_objects.has_value()) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "get_ports does not traverse -of_objects: ports have no "
              "fanin or fanout in the flat model");
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        std::vector<CollectionMember> members;
        for (const ObjectId id : EnumerateKind(*ctx.project.design,
                                                ObjectKind::kPort)) {
          members.push_back(CollectionMember::Design(id));
        }
        if (auto bad = ApplyPatternAndFilter(ctx, opts, members)) {
          return *bad;
        }
        return CommandResult::Ok(CollectionPayload(
            ctx, MintCollection(ctx, std::move(members))));
      });

  add("get_clocks",
      "get_clocks [-filter <expr>] [-of_objects <collection>] [pattern]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        GetQueryOptions opts;
        if (auto bad = ParseGetQuery(args, "get_clocks", opts)) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        std::vector<CollectionMember> members;
        if (opts.of_objects.has_value()) {
          if (auto bad = ApplyOfObjects(ctx, "get_clocks",
                                        *opts.of_objects, "clock",
                                        members)) {
            return *bad;
          }
        } else {
          for (const std::string& name : CollectionClockNames(ctx)) {
            members.push_back(CollectionMember::Clock(name));
          }
        }
        if (auto bad = ApplyPatternAndFilter(ctx, opts, members)) {
          return *bad;
        }
        return CommandResult::Ok(CollectionPayload(
            ctx, MintCollection(ctx, std::move(members))));
      });

  add("all_inputs", "all_inputs",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "all_inputs")) return *bad;
        if (auto bad = NeedDesign(ctx)) return *bad;
        std::vector<CollectionMember> members;
        for (const ObjectId id : EnumerateKind(*ctx.project.design,
                                                ObjectKind::kPort)) {
          const db::PortRecord* port = ctx.project.design->FindPort(id);
          if (port != nullptr &&
              port->direction == db::Direction::kInput) {
            members.push_back(CollectionMember::Design(id));
          }
        }
        return CommandResult::Ok(CollectionPayload(
            ctx, MintCollection(ctx, std::move(members))));
      });

  add("all_outputs", "all_outputs",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "all_outputs")) return *bad;
        if (auto bad = NeedDesign(ctx)) return *bad;
        std::vector<CollectionMember> members;
        for (const ObjectId id : EnumerateKind(*ctx.project.design,
                                                ObjectKind::kPort)) {
          const db::PortRecord* port = ctx.project.design->FindPort(id);
          if (port != nullptr &&
              port->direction == db::Direction::kOutput) {
            members.push_back(CollectionMember::Design(id));
          }
        }
        return CommandResult::Ok(CollectionPayload(
            ctx, MintCollection(ctx, std::move(members))));
      });

  add("all_registers", "all_registers",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "all_registers")) return *bad;
        if (auto bad = NeedDesign(ctx)) return *bad;
        std::vector<CollectionMember> members;
        for (const ObjectId id : EnumerateKind(
                 *ctx.project.design, ObjectKind::kInstance)) {
          const db::InstanceRecord* inst =
              ctx.project.design->FindInstance(id);
          if (inst == nullptr) continue;
          const db::CellRecord* cell =
              ctx.project.design->FindCell(inst->cell);
          if (cell != nullptr && IsSequentialCellName(cell->name)) {
            members.push_back(CollectionMember::Design(id));
          }
        }
        return CommandResult::Ok(CollectionPayload(
            ctx, MintCollection(ctx, std::move(members))));
      });

  add("all_clocks", "all_clocks",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "all_clocks")) return *bad;
        if (auto bad = NeedDesign(ctx)) return *bad;
        std::vector<CollectionMember> members;
        for (const std::string& name : CollectionClockNames(ctx)) {
          members.push_back(CollectionMember::Clock(name));
        }
        return CommandResult::Ok(CollectionPayload(
            ctx, MintCollection(ctx, std::move(members))));
      });

  // ---- collections C2: filter and attributes --------------------------
  add("filter_collection", "filter_collection <collection> <expr>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (args.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "usage: eos::filter_collection <collection> <expr>");
        }
        const auto it = ctx.collections.find(args[0]);
        if (it == ctx.collections.end()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "unknown collection: " + args[0]);
        }
        // The expression is the rest of the line, so a console
        // caller may write it unquoted and a Tcl caller braced.
        std::string expr;
        for (std::size_t i = 1; i < args.size(); ++i) {
          if (!expr.empty()) expr += " ";
          expr += args[i];
        }
        std::string error;
        std::unique_ptr<FilterNode> filter = ParseFilter(expr, error);
        if (filter == nullptr) {
          return CommandResult::Fail(Diag::kInvalidConfiguration, error);
        }
        std::set<std::string> attrs;
        CollectFilterAttributes(*filter, attrs);
        for (const std::string& attr : attrs) {
          if (!CollectionKnownAttribute(ctx, attr)) {
            return CommandResult::Fail(
                Diag::kInvalidConfiguration,
                "unknown attribute in filter: " + attr);
          }
        }
        std::vector<CollectionMember> members = it->second;
        if (auto bad = ApplyFilter(ctx, *filter, members)) return *bad;
        return CommandResult::Ok(CollectionPayload(
            ctx, MintCollectionOrdered(ctx, std::move(members))));
      });

  add("sort_collection",
      "sort_collection <collection> <attribute> [-descending]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (args.size() < 2 || args.size() > 3) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "usage: eos::sort_collection <collection> <attribute> "
              "[-descending]");
        }
        bool descending = false;
        if (args.size() == 3) {
          if (args[2] != "-descending") {
            return CommandResult::Fail(
                Diag::kInvalidConfiguration,
                "usage: eos::sort_collection <collection> <attribute> "
                "[-descending] (unknown option: " +
                    args[2] + ")");
          }
          descending = true;
        }
        const auto it = ctx.collections.find(args[0]);
        if (it == ctx.collections.end()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "unknown collection: " + args[0]);
        }
        if (!CollectionKnownAttribute(ctx, args[1])) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "unknown attribute: " + args[1]);
        }
        std::vector<CollectionMember> members = it->second;
        bool numeric = true;
        for (const CollectionMember& member : members) {
          double ignored = 0.0;
          if (!ParseDouble(
                  CollectionFilterValue(ctx, member, args[1]), ignored)) {
            numeric = false;
            break;
          }
        }
        const std::string attribute = args[1];
        std::stable_sort(members.begin(), members.end(),
                         [&ctx, &attribute, numeric](
                             const CollectionMember& a,
                             const CollectionMember& b) {
                           const std::string av =
                               CollectionFilterValue(ctx, a, attribute);
                           const std::string bv =
                               CollectionFilterValue(ctx, b, attribute);
                           if (numeric) {
                             double an = 0.0;
                             double bn = 0.0;
                             ParseDouble(av, an);
                             ParseDouble(bv, bn);
                             return an < bn;
                           }
                           return av < bv;
                         });
        if (descending) {
          // Reverse the comparison, not the list, so ties keep
          // their stored order instead of flipping with it.
          std::stable_sort(members.begin(), members.end(),
                           [&ctx, &attribute, numeric](
                               const CollectionMember& a,
                               const CollectionMember& b) {
                             const std::string av =
                                 CollectionFilterValue(ctx, a, attribute);
                             const std::string bv =
                                 CollectionFilterValue(ctx, b, attribute);
                             if (numeric) {
                               double an = 0.0;
                               double bn = 0.0;
                               ParseDouble(av, an);
                               ParseDouble(bv, bn);
                               return an > bn;
                             }
                             return av > bv;
                           });
        }
        return CommandResult::Ok(CollectionPayload(
            ctx, MintCollectionOrdered(ctx, std::move(members))));
      });

  add("get_attribute", "get_attribute <object> <attribute>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(
                args, 2, "get_attribute <object> <attribute>")) {
          return *bad;
        }
        std::string error;
        const std::optional<CollectionMember> member =
            ResolveAttributeTarget(ctx, args[0], error);
        if (!member.has_value()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration, error);
        }
        if (CollectionDisplayName(ctx, *member) == "<deleted>") {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "object no longer exists: " + args[0]);
        }
        const auto uit =
            ctx.user_attributes.find(CollectionMemberKey(*member));
        if (uit != ctx.user_attributes.end()) {
          const auto ait = uit->second.find(args[1]);
          if (ait != uit->second.end()) {
            return CommandResult::Ok(
                "object=" + CollectionDisplayName(ctx, *member) +
                " attribute=" + args[1] + " value=" + ait->second);
          }
        }
        const std::optional<std::string> value =
            CollectionIntrinsicAttribute(ctx, *member, args[1]);
        if (!value.has_value()) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "unknown attribute '" + args[1] + "' for class " +
                  CollectionObjectClass(*member) + " (attributes: " +
                  CollectionJoinAttributes(CollectionClassAttributes(
                      CollectionObjectClass(*member))) +
                  ")");
        }
        return CommandResult::Ok(
            "object=" + CollectionDisplayName(ctx, *member) +
            " attribute=" + args[1] + " value=" + *value);
      });

  add("set_attribute", "set_attribute <object> <attribute> <value>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(
                args, 3, "set_attribute <object> <attribute> <value>")) {
          return *bad;
        }
        std::string error;
        const std::optional<CollectionMember> member =
            ResolveAttributeTarget(ctx, args[0], error);
        if (!member.has_value()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration, error);
        }
        if (CollectionDisplayName(ctx, *member) == "<deleted>") {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "object no longer exists: " + args[0]);
        }
        if (CollectionIntrinsicAttribute(ctx, *member, args[1])
                .has_value()) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "attribute '" + args[1] + "' is read-only for class " +
                  CollectionObjectClass(*member));
        }
        ctx.user_attributes[CollectionMemberKey(*member)][args[1]] =
            args[2];
        return CommandResult::Ok(
            "object=" + CollectionDisplayName(ctx, *member) +
            " attribute=" + args[1] + " value=" + args[2]);
      });

  // ---- collections C3: algebra and lifetime ----------------------------
  add("add_to_collection",
      "add_to_collection <collection> <collection>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(
                args, 2, "add_to_collection <collection> <collection>")) {
          return *bad;
        }
        const auto first = ctx.collections.find(args[0]);
        const auto second = ctx.collections.find(args[1]);
        if (first == ctx.collections.end()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "unknown collection: " + args[0]);
        }
        if (second == ctx.collections.end()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "unknown collection: " + args[1]);
        }
        std::vector<CollectionMember> members = first->second;
        std::set<std::string> seen;
        for (const CollectionMember& member : members) {
          seen.insert(CollectionMemberKey(member));
        }
        for (const CollectionMember& member : second->second) {
          if (seen.insert(CollectionMemberKey(member)).second) {
            members.push_back(member);
          }
        }
        return CommandResult::Ok(CollectionPayload(
            ctx, MintCollection(ctx, std::move(members))));
      });

  add("append_to_collection",
      "append_to_collection <collection> <collection>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(
                args, 2,
                "append_to_collection <collection> <collection>")) {
          return *bad;
        }
        const auto first = ctx.collections.find(args[0]);
        const auto second = ctx.collections.find(args[1]);
        if (first == ctx.collections.end()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "unknown collection: " + args[0]);
        }
        if (second == ctx.collections.end()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "unknown collection: " + args[1]);
        }
        std::vector<CollectionMember> members = first->second;
        std::set<std::string> seen;
        for (const CollectionMember& member : members) {
          seen.insert(CollectionMemberKey(member));
        }
        for (const CollectionMember& member : second->second) {
          if (seen.insert(CollectionMemberKey(member)).second) {
            members.push_back(member);
          }
        }
        SortCollectionMembers(ctx, members);
        first->second = std::move(members);
        return CommandResult::Ok(
            "collection=" + args[0] +
            " count=" + std::to_string(first->second.size()));
      });

  add("remove_from_collection",
      "remove_from_collection [-intersect] <collection> <collection>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        bool intersect = false;
        std::vector<std::string> handles;
        for (const std::string& arg : args) {
          if (arg == "-intersect") {
            if (intersect) {
              return CommandResult::Fail(
                  Diag::kInvalidConfiguration,
                  "usage: eos::remove_from_collection [-intersect] "
                  "<collection> <collection> (-intersect given twice)");
            }
            intersect = true;
            continue;
          }
          if (!arg.empty() && arg[0] == '-') {
            return CommandResult::Fail(
                Diag::kInvalidConfiguration,
                "usage: eos::remove_from_collection [-intersect] "
                "<collection> <collection> (unknown option: " +
                    arg + ")");
          }
          handles.push_back(arg);
        }
        if (handles.size() != 2) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "usage: eos::remove_from_collection [-intersect] "
              "<collection> <collection>");
        }
        const auto first = ctx.collections.find(handles[0]);
        const auto second = ctx.collections.find(handles[1]);
        if (first == ctx.collections.end()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "unknown collection: " + handles[0]);
        }
        if (second == ctx.collections.end()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "unknown collection: " + handles[1]);
        }
        std::set<std::string> remove;
        for (const CollectionMember& member : second->second) {
          remove.insert(CollectionMemberKey(member));
        }
        std::vector<CollectionMember> members;
        for (const CollectionMember& member : first->second) {
          const bool in_second =
              remove.count(CollectionMemberKey(member)) != 0;
          if (in_second == intersect) members.push_back(member);
        }
        return CommandResult::Ok(CollectionPayload(
            ctx, MintCollection(ctx, std::move(members))));
      });

  add("compare_collections",
      "compare_collections <collection> <collection>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(
                args, 2,
                "compare_collections <collection> <collection>")) {
          return *bad;
        }
        const auto first = ctx.collections.find(args[0]);
        const auto second = ctx.collections.find(args[1]);
        if (first == ctx.collections.end()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "unknown collection: " + args[0]);
        }
        if (second == ctx.collections.end()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "unknown collection: " + args[1]);
        }
        std::set<std::string> keys_first;
        std::set<std::string> keys_second;
        for (const CollectionMember& member : first->second) {
          keys_first.insert(CollectionMemberKey(member));
        }
        for (const CollectionMember& member : second->second) {
          keys_second.insert(CollectionMemberKey(member));
        }
        std::size_t common = 0;
        for (const std::string& key : keys_first) {
          if (keys_second.count(key) != 0) ++common;
        }
        const bool equal = keys_first == keys_second;
        return CommandResult::Ok(
            "equal=" + std::string(equal ? "1" : "0") +
            " count1=" + std::to_string(first->second.size()) +
            " count2=" + std::to_string(second->second.size()) +
            " common=" + std::to_string(common) +
            " only1=" + std::to_string(keys_first.size() - common) +
            " only2=" + std::to_string(keys_second.size() - common));
      });

  add("index_collection", "index_collection <collection> <index>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(
                args, 2, "index_collection <collection> <index>")) {
          return *bad;
        }
        const auto it = ctx.collections.find(args[0]);
        if (it == ctx.collections.end()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "unknown collection: " + args[0]);
        }
        std::uint64_t index = 0;
        if (!ParseU64(args[1], index)) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "not an index: " + args[1]);
        }
        if (index >= it->second.size()) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "index " + args[1] + " out of range for collection " +
                  args[0] + " with " +
                  std::to_string(it->second.size()) + " members");
        }
        const CollectionMember member = it->second[static_cast<std::size_t>(index)];
        const std::string name = CollectionDisplayName(ctx, member);
        return CommandResult::Ok(
            CollectionPayload(ctx, MintCollection(ctx, {member})) +
            " object=" + name);
      });

  add("query_objects", "query_objects <collection> [-limit <n>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (args.empty() || args.size() > 3) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "usage: eos::query_objects <collection> [-limit <n>]");
        }
        const auto it = ctx.collections.find(args[0]);
        if (it == ctx.collections.end()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "unknown collection: " + args[0]);
        }
        std::uint64_t limit = it->second.size();
        bool limited = false;
        if (args.size() == 3) {
          if (args[1] != "-limit") {
            return CommandResult::Fail(
                Diag::kInvalidConfiguration,
                "usage: eos::query_objects <collection> [-limit <n>] "
                "(unknown option: " +
                    args[1] + ")");
          }
          if (!ParseU64(args[2], limit)) {
            return CommandResult::Fail(Diag::kInvalidConfiguration,
                                       "not a limit: " + args[2]);
          }
          limited = true;
        } else if (args.size() == 2) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "usage: eos::query_objects <collection> [-limit <n>] "
              "(unknown option: " +
                  args[1] + ")");
        }
        std::string out;
        std::size_t shown = 0;
        for (const CollectionMember& member : it->second) {
          if (shown >= limit) break;
          if (!out.empty()) out += "\n";
          out += CollectionDisplayName(ctx, member);
          ++shown;
        }
        if (limited && it->second.size() > limit) {
          if (!out.empty()) out += "\n";
          out += "truncated=1 shown=" + std::to_string(shown) +
                 " total=" + std::to_string(it->second.size());
        }
        return CommandResult::Ok(out);
      });

  add("foreach_in_collection",
      "foreach_in_collection <collection> <var> <body>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(
                args, 3,
                "foreach_in_collection <collection> <var> <body>")) {
          return *bad;
        }
        const auto it = ctx.collections.find(args[0]);
        if (it == ctx.collections.end()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "unknown collection: " + args[0]);
        }
        if (args[1].empty() ||
            args[1].find_first_of(" \t\r\n") != std::string::npos) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "not a variable name: " + args[1]);
        }
        if (args[2].empty()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "empty body");
        }
        if (!ctx.eval_script) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "foreach_in_collection needs a script host (the Tcl "
              "shell): the GUI console runs one registry command per "
              "line and cannot evaluate a script body");
        }
        const std::vector<CollectionMember> members = it->second;
        for (const CollectionMember& member : members) {
          const std::string name = CollectionDisplayName(ctx, member);
          std::string error;
          if (!ctx.eval_script(args[1], name, args[2], error)) {
            return CommandResult::Fail(
                Diag::kInvalidConfiguration,
                "foreach_in_collection failed on " + name + ": " + error);
          }
        }
        return CommandResult::Ok("iterations=" +
                                 std::to_string(members.size()));
      });

  add("begin_transaction", "begin_transaction <label>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (args.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "usage: eos::begin_transaction <label>");
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        std::string label = args[0];
        for (std::size_t i = 1; i < args.size(); ++i) {
          label += " " + args[i];
        }
        session::TransactionSpec spec;
        spec.input_revision = ctx.project.ledger.current_revision();
        spec.label = label;
        spec.tool_build = "eos-phase1";
        const foundation::Status status = ctx.project.ledger.BeginTransaction(spec);
        if (!status.ok()) return FromStatus(status);
        return CommandResult::Ok(
            "pending=1 revision=" +
            std::to_string(ctx.project.ledger.current_revision()));
      });

  add("commit_transaction", "commit_transaction [pass|fail|unknown]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (args.size() > 1) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "usage: eos::commit_transaction [pass|fail|unknown]");
        }
        session::ProofStatus proof = session::ProofStatus::kUnknown;
        if (args.size() == 1) {
          const auto parsed = ParseProof(args[0]);
          if (!parsed.has_value()) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "proof must be pass, fail or unknown, got: " + args[0]);
          }
          proof = *parsed;
        }
        const Result<session::Revision> committed =
            ctx.project.ledger.CommitPending(proof);
        if (!committed.ok()) return FromStatus(committed.status());
        return CommandResult::Ok("revision=" +
                                 std::to_string(committed.value()));
      });

  add("abort_transaction", "abort_transaction",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "abort_transaction")) {
          return *bad;
        }
        const foundation::Status status = ctx.project.ledger.AbortPending();
        if (!status.ok()) return FromStatus(status);
        return CommandResult::Ok(
            "aborted=1 revision=" +
            std::to_string(ctx.project.ledger.current_revision()));
      });

  add("rollback", "rollback <revision>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 1, "rollback <revision>")) {
          return *bad;
        }
        std::uint64_t target = 0;
        if (!ParseU64(args[0], target)) {
          return CommandResult::Fail(Diag::kInvalidArgument,
                                     "not a revision: " + args[0]);
        }
        const foundation::Status status = ctx.project.ledger.RollbackTo(target);
        if (!status.ok()) return FromStatus(status);
        return CommandResult::Ok("revision=" + std::to_string(target));
      });

  add("current_revision", "current_revision",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "current_revision")) {
          return *bad;
        }
        return CommandResult::Ok(
            "revision=" + std::to_string(ctx.project.ledger.current_revision()));
      });

  add("register_report",
      "register_report <name> [pass|fail|unknown] [timing_model]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (args.empty() || args.size() > 3) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "usage: eos::register_report <name> [pass|fail|unknown] "
              "[timing_model]");
        }
        session::ProofStatus proof = session::ProofStatus::kUnknown;
        if (args.size() >= 2) {
          const auto parsed = ParseProof(args[1]);
          if (!parsed.has_value()) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "proof must be pass, fail or unknown, got: " + args[1]);
          }
          proof = *parsed;
        }
        const std::string timing_model =
            args.size() == 3 ? args[2] : "NLDM";
        const Result<session::ArtifactId> id = ctx.reports.RegisterReport(
            ctx.project, args[0], proof, timing_model);
        if (!id.ok()) return FromStatus(id.status());
        return CommandResult::Ok(
            "artifact=" + std::to_string(id.value()) + " revision=" +
            std::to_string(ctx.project.ledger.current_revision()));
      });

  add("report_status", "report_status <artifact>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 1, "report_status <artifact>")) {
          return *bad;
        }
        std::uint64_t id = 0;
        if (!ParseU64(args[0], id)) {
          return CommandResult::Fail(Diag::kInvalidArgument,
                                     "not an artifact id: " + args[0]);
        }
        const session::ArtifactRecord* record = ctx.project.ledger.FindArtifact(id);
        if (record == nullptr) {
          return CommandResult::Fail(Diag::kNotFound,
                                     "unknown artifact: " + args[0]);
        }
        return CommandResult::Ok(
            "artifact=" + std::to_string(id) +
            (ctx.project.ledger.ArtifactValid(id) ? " valid=1" : " valid=0") +
            (ctx.project.ledger.ArtifactCurrent(id) ? " current=1" : " current=0") +
            " proof=" + ProofWord(record->proof) + " bound_revision=" +
            std::to_string(record->bound_revision));
      });

  add("export_check", "export_check <report>...",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (args.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "usage: eos::export_check <report>...");
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        const session::ExportVerdict verdict =
            ctx.reports.Evaluate(ctx.project, args);
        if (verdict.allowed()) {
          CommandResult result;
          result.ok = true;
          result.diag = Diag::kVerifiedPass;
          result.payload =
              "export=pass required=" + std::to_string(args.size());
          return result;
        }
        std::string listing;
        for (const session::ExportBlocker& blocker : verdict.blockers) {
          if (!listing.empty()) listing += "\n";
          listing += "blocker=";
          listing += session::BlockerKindName(blocker.kind);
          if (!blocker.report.empty()) {
            listing += " report=" + blocker.report;
          }
          listing += " detail=\"" + blocker.detail + "\"";
        }
        CommandResult result;
        result.ok = false;
        result.diag = Diag::kProofUnknown;
        result.message = listing;
        result.payload = listing;
        return result;
      });

  add("checkpoint", "checkpoint <path>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 1, "checkpoint <path>")) {
          return *bad;
        }
        if (auto bad = NeedDesign(ctx)) return *bad;
        const foundation::Status status = ctx.project.SaveProject(args[0]);
        if (!status.ok()) return FromStatus(status);
        return CommandResult::Ok("checkpoint=" + args[0]);
      });

  add("restore", "restore <path>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 1, "restore <path>")) {
          return *bad;
        }
        // Project load is all-or-nothing: a bad file leaves the
        // current project exactly as it was.
        const Result<session::ProjectRestoreInfo> info =
            ctx.project.LoadProject(args[0]);
        if (!info.ok()) return FromStatus(info.status());
        // Collections named objects of the previous project state;
        // they do not survive a restore. User attributes name the
        // same objects and go with them. Report bindings are project
        // state: the restored project carries the bindings its file
        // held, linked to its ledger, with any binding whose
        // artifact the ledger lacks already dropped and counted.
        ctx.collections.clear();
        ctx.next_collection = 1;
        ctx.user_attributes.clear();
        ctx.timing = CommandContext::TimingSession();
        ctx.synth = CommandContext::SynthSession();
        // The physical-stage and verdict sessions go too
        // (full-flow GUI unit F11): a restore replaces the
        // design, so records of stages run on the previous
        // design state must not survive it, the same posture
        // ResetProject leaves create_design and close_design
        // in. The summaries already behave as if they were
        // gone (they fail fast until the stages re-run); the
        // step contracts read the records directly, so the
        // records themselves are reset here.
        ctx.place = CommandContext::PlaceSession();
        ctx.cts = CommandContext::CtsSession();
        ctx.route = CommandContext::RouteSession();
        ctx.extract = CommandContext::ExtractSession();
        ctx.finish = CommandContext::FinishSession();
        ctx.gds = CommandContext::GdsSession();
        ctx.eco = CommandContext::EcoSession();
        ctx.signoff = CommandContext::SignoffSession();
        ctx.drc = CommandContext::DrcSession();
        ctx.lvs = CommandContext::LvsSession();
        return CommandResult::Ok(
            "restored=1 design=" + ctx.project.design->name() +
            " revision=" +
            std::to_string(ctx.project.ledger.current_revision()) +
            " unresolved=" +
            std::to_string(
                info.value().checkpoint.constraints_marked_unresolved) +
            " bindings_restored=" +
            std::to_string(info.value().bindings_restored) +
            " bindings_dropped=" +
            std::to_string(info.value().bindings_dropped) +
            " waivers_restored=" +
            std::to_string(info.value().waivers_restored));
      });

  add("import_odb", "import_odb <path>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 1, "import_odb <path>")) {
          return *bad;
        }
        db::OdbDatabase database;
        const foundation::Status status = database.ReadDb(args[0]);
        if (!status.ok()) return FromStatus(status);
        CommandResult result = CommandResult::Ok(
            "design=" + database.TopBlockName() +
            " instances=" + std::to_string(database.InstanceCount()) +
            " nets=" + std::to_string(database.NetCount()) +
            " masters=" + std::to_string(database.MasterCount()));
        ctx.timing.odb = std::move(database);
        return result;
      });

  // read_lef and read_def (unit F0, the synth-to-PD bridge):
  // the LEF/DEF half of the DEF round trip. read_lef adds one
  // LEF file to the session database, creating it on the first
  // call; read_def loads the DEF write_def wrote (or any DEF
  // whose masters the loaded LEFs provide) into that database,
  // creating the chip and top block. Together with write_def
  // they carry a synthesized design into floorplan in one
  // session, which import_odb alone cannot do: it only reopens
  // a database produced elsewhere. A second design load is a
  // configuration failure, not a silent replace.
  add("read_lef", "read_lef <path>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 1, "read_lef <path>")) {
          return *bad;
        }
        if (auto bad = CheckReadable(args[0])) return *bad;
        if (ctx.timing.odb.has_value() &&
            ctx.timing.odb->has_top_block()) {
          return CommandResult::Fail(
              Diag::kInvalidState,
              "design already loaded: eos::read_def or "
              "eos::import_odb already loaded a design");
        }
        if (!ctx.timing.odb.has_value()) {
          ctx.timing.odb.emplace();
        }
        const foundation::Status status =
            ctx.timing.odb->ReadLef(args[0]);
        if (!status.ok()) return FromStatus(status);
        return CommandResult::Ok(
            "path=" + args[0] +
            " masters=" +
            std::to_string(ctx.timing.odb->MasterCount()));
      });

  add("read_def", "read_def <path>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 1, "read_def <path>")) {
          return *bad;
        }
        if (auto bad = CheckReadable(args[0])) return *bad;
        if (!ctx.timing.odb.has_value() ||
            ctx.timing.odb->MasterCount() == 0) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no technology data loaded: eos::read_lef first");
        }
        if (ctx.timing.odb->has_top_block()) {
          return CommandResult::Fail(
              Diag::kInvalidState,
              "design already loaded: eos::read_def or "
              "eos::import_odb already loaded a design");
        }
        const foundation::Status status =
            ctx.timing.odb->ReadDef(args[0]);
        if (!status.ok()) return FromStatus(status);
        return CommandResult::Ok(
            "path=" + args[0] +
            " design=" + ctx.timing.odb->TopBlockName() +
            " instances=" +
            std::to_string(ctx.timing.odb->InstanceCount()) +
            " nets=" + std::to_string(ctx.timing.odb->NetCount()) +
            " masters=" +
            std::to_string(ctx.timing.odb->MasterCount()));
      });

  add("floorplan",
      "floorplan [-die_area <lx> <ly> <ux> <uy>] "
      "[-core_area <lx> <ly> <ux> <uy>] [-site <name>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        pd::FloorplanOptions options;
        bool die_seen = false;
        bool core_seen = false;
        bool site_seen = false;
        for (std::size_t i = 0; i < args.size();) {
          const std::string& flag = args[i];
          bool is_area = false;
          std::array<int, 4>* area = nullptr;
          bool* seen = nullptr;
          if (flag == "-die_area") {
            is_area = true;
            area = &options.die_area;
            seen = &die_seen;
          } else if (flag == "-core_area") {
            is_area = true;
            area = &options.core_area;
            seen = &core_seen;
          }
          if (is_area) {
            if (*seen) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option " + flag + " given twice");
            }
            if (i + 4 >= args.size()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option " + flag + " needs four coordinates");
            }
            for (int k = 0; k < 4; ++k) {
              if (!ParseCoord(args[i + 1 + k], (*area)[k])) {
                return CommandResult::Fail(
                    Diag::kInvalidArgument,
                    "option " + flag + " coordinate is not an integer: " +
                        args[i + 1 + k]);
              }
            }
            *seen = true;
            if (flag == "-die_area") {
              options.has_die_area = true;
            } else {
              options.has_core_area = true;
            }
            i += 5;
            continue;
          }
          if (flag == "-site") {
            if (site_seen) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -site given twice");
            }
            if (i + 1 >= args.size()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -site needs a value");
            }
            site_seen = true;
            options.site = args[i + 1];
            i += 2;
            continue;
          }
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "unknown floorplan option: " + flag);
        }
        if (!ctx.timing.odb.has_value() ||
            ctx.timing.odb->RawDatabase() == nullptr ||
            ctx.timing.odb->RawDatabase()->getTech() == nullptr) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no technology data loaded: eos::import_odb first");
        }
        if (auto bad = NeedTopBlock(ctx)) return *bad;
        pd::FloorplanReport report;
        const foundation::Status status = pd::RunFloorplan(
            ctx.timing.odb->RawDatabase(), options, &report);
        if (!status.ok()) return FromStatus(status);
        auto area_text = [](const std::array<int, 4>& area) {
          return std::to_string(area[0]) + "," + std::to_string(area[1]) +
                 "," + std::to_string(area[2]) + "," +
                 std::to_string(area[3]);
        };
        return CommandResult::Ok(
            "die_area=" + area_text(report.die_area) +
            " core_area=" + area_text(report.core_area) +
            " rows=" + std::to_string(report.row_count) +
            " track_grids=" + std::to_string(report.track_grid_count) +
            " io_placed=" + std::to_string(report.io_placed_count) +
            " io_total=" + std::to_string(report.io_total_count));
      });

  // ---- floorplan_summary (full-flow GUI unit F3) -------------------
  // The structured floorplan query the GUI floorplan canvas
  // reads: the die and core rectangles, one rectangle per row,
  // and one entry per IO pin, plus the counts the floorplan
  // payload reports. It is a query, not a report: it runs no
  // engine, writes no file, and changes no session state. The
  // geometry comes from the live database through the L4 query
  // (QueryFloorplanGeometry), never from the floorplan payload
  // text: the payload carries counts only, never rectangles.
  // It fails fast with the floorplan command's own
  // preconditions, and with "no floorplan" when the database
  // holds no rows, which means floorplan never ran.
  add("floorplan_summary", "floorplan_summary",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "floorplan_summary")) {
          return *bad;
        }
        if (!ctx.timing.odb.has_value() ||
            ctx.timing.odb->RawDatabase() == nullptr ||
            ctx.timing.odb->RawDatabase()->getTech() == nullptr) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no technology data loaded: eos::import_odb first");
        }
        if (auto bad = NeedTopBlock(ctx)) return *bad;
        pd::FloorplanGeometry geometry;
        const foundation::Status status =
            pd::QueryFloorplanGeometry(ctx.timing.odb->RawDatabase(),
                                       &geometry);
        if (!status.ok()) return FromStatus(status);
        auto area_text = [](const std::array<int, 4>& area) {
          return std::to_string(area[0]) + "," + std::to_string(area[1]) +
                 "," + std::to_string(area[2]) + "," +
                 std::to_string(area[3]);
        };
        std::size_t io_placed = 0;
        for (const pd::FloorplanIoPin& pin : geometry.io_pins) {
          if (pin.placed) ++io_placed;
        }
        std::string payload =
            "floorplan die=" + area_text(geometry.die_area) +
            " core=" + area_text(geometry.core_area) +
            " rows=" + std::to_string(geometry.rows.size()) +
            " track_grids=" +
            std::to_string(geometry.track_grid_count) +
            " io_placed=" + std::to_string(io_placed) +
            " io_total=" + std::to_string(geometry.io_pins.size());
        for (const std::array<int, 4>& row : geometry.rows) {
          payload += "\nrow rect=" + area_text(row);
        }
        for (const pd::FloorplanIoPin& pin : geometry.io_pins) {
          payload += "\npin name=" + pin.name + " dir=" + pin.direction +
                     " placed=" + (pin.placed ? "1" : "0") +
                     " rect=" + area_text(pin.rect);
        }
        return CommandResult::Ok(payload);
      });

  // ---- signoff_summary (full-flow GUI unit F13) --------------------
  // The structured signoff query the GUI Signoff panel reads:
  // the DRC, LVS, and antenna verdicts, one DRC row per rule
  // family, one LVS row per comparison path, one row per named
  // discrepancy, and the successor residual, plus the design
  // fingerprint and the stale flag. The antenna verdict comes
  // from the external PV evidence reports
  // (docs/gcd-pv-results.md and docs/gcd-lvs-magic.md by
  // default); the DRC verdicts come from the in-tree record a
  // drc_run stored, when one exists, else from the external
  // report, and the LVS verdict likewise from the in-tree
  // record an lvs_run stored, else from the external report.
  // It is a query, not a report: it writes no file,
  // runs no engine, and needs no design in the session: the
  // panel renders the recorded gcd verdicts until a design is
  // loaded. It fails fast with the path named when a report
  // cannot be read or does not parse, never with a silent empty
  // panel.
  add("signoff_summary",
      "signoff_summary [-pv <path>] [-lvs <path>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions options;
        if (auto bad = SdcOptions::Parse(
                args, {{"-pv", 1, false}, {"-lvs", 1, false}},
                "signoff_summary", options)) {
          return *bad;
        }
        if (!options.Positionals().empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "signoff_summary: unexpected positional argument: " +
                  options.Positionals().front());
        }
        const std::string pv_path =
            options.Value("-pv").value_or("docs/gcd-pv-results.md");
        const std::string lvs_path =
            options.Value("-lvs").value_or("docs/gcd-lvs-magic.md");
        for (const std::string& report_path : {pv_path, lvs_path}) {
          if (report_path.find(' ') != std::string::npos) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "signoff_summary: report path contains a space: " +
                    report_path);
          }
        }
        const auto read_report = [](const std::string& path,
                                    std::string* text)
            -> std::optional<CommandResult> {
          if (auto bad = CheckReadable(path)) return bad;
          std::ifstream in(path);
          std::stringstream buffer;
          buffer << in.rdbuf();
          *text = buffer.str();
          return std::nullopt;
        };
        std::string pv_text;
        std::string lvs_text;
        if (auto bad = read_report(pv_path, &pv_text)) return *bad;
        if (auto bad = read_report(lvs_path, &lvs_text)) return *bad;
        pv::SignoffRecord record;
        record.pv_report = pv_path;
        record.lvs_report = lvs_path;
        std::string error;
        if (!pv::ParsePvText(pv_text, pv_path, &record, &error)) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     error);
        }
        if (!pv::ParseLvsText(lvs_text, lvs_path, &record, &error)) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     error);
        }
        bool had_design = false;
        const std::string fingerprint =
            DesignFingerprint(ctx, &had_design);
        // Stale evidence: the stored baseline is the fingerprint
        // and the report hashes from the last run. The first run
        // baselines. A changed report (the checks were re-run)
        // re-baselines. A baseline taken with no design adopts
        // the design when one loads, instead of flagging it
        // stale. Otherwise a changed design with unchanged
        // reports is stale until the checks are re-run. When a
        // drc_run record exists, the DRC evidence is stale when
        // the current fingerprint differs from the fingerprint
        // the run was taken against, independent of the report
        // re-baseline below: re-reading the reports does not
        // refresh the in-tree DRC verdicts.
        bool stale = false;
        const bool drc_intree = ctx.drc.has_record;
        if (drc_intree && fingerprint != ctx.drc.fingerprint) {
          stale = true;
        }
        // The same rule for the LVS record, independent of
        // the DRC record and of the report re-baseline below:
        // re-reading the reports does not refresh the in-tree
        // LVS verdict.
        const bool lvs_intree = ctx.lvs.has_record;
        if (lvs_intree && fingerprint != ctx.lvs.fingerprint) {
          stale = true;
        }
        CommandContext::SignoffSession& stored = ctx.signoff;
        if (!stored.has_record || stored.pv_path != pv_path ||
            stored.lvs_path != lvs_path ||
            stored.pv_hash != pv::FingerprintHash(pv_text) ||
            stored.lvs_hash != pv::FingerprintHash(lvs_text)) {
          stored.has_record = true;
          stored.had_design = had_design;
          stored.fingerprint = fingerprint;
          stored.pv_path = pv_path;
          stored.lvs_path = lvs_path;
          stored.pv_hash = pv::FingerprintHash(pv_text);
          stored.lvs_hash = pv::FingerprintHash(lvs_text);
        } else if (!stored.had_design && had_design) {
          stored.fingerprint = fingerprint;
          stored.had_design = true;
        } else if (fingerprint != stored.fingerprint) {
          stale = true;
        }
        const auto verdict = [](pv::SignoffVerdict value) {
          return value == pv::SignoffVerdict::kPass ? "pass" : "fail";
        };
        // The DRC source: the in-tree record when a drc_run
        // has stored one, else the external report. The LVS
        // source is the same shape: the in-tree record when an
        // lvs_run has stored one, else the external report.
        // The antenna verdict always comes from the reports.
        // The in-tree DRC families are the checks themselves
        // (one category each), and the violations carry their
        // locations.
        pv::SignoffVerdict drc_verdict = record.drc;
        std::size_t drc_categories = record.drc_categories;
        std::size_t drc_violations = record.drc_violations;
        if (drc_intree) {
          drc_verdict = ctx.drc.record.TotalViolations() == 0
                            ? pv::SignoffVerdict::kPass
                            : pv::SignoffVerdict::kFail;
          drc_categories = ctx.drc.record.checks.size();
          drc_violations = ctx.drc.record.TotalViolations();
        }
        pv::SignoffVerdict lvs_verdict = record.lvs;
        if (lvs_intree) {
          lvs_verdict = ctx.lvs.record.TotalMismatches() == 0
                            ? pv::SignoffVerdict::kPass
                            : pv::SignoffVerdict::kFail;
        }
        std::string payload =
            "signoff drc=" + std::string(verdict(drc_verdict)) +
            " lvs=" + verdict(lvs_verdict) +
            " antenna=" + verdict(record.antenna) +
            " stale=" + std::string(stale ? "1" : "0") +
            " drc_source=" +
            std::string(drc_intree ? "intree" : "report") +
            " drc_categories=" +
            std::to_string(drc_categories) +
            " drc_violations=" +
            std::to_string(drc_violations) +
            " lvs_source=" +
            std::string(lvs_intree ? "intree" : "report") +
            (lvs_intree
                 ? " lvs_nets_compared=" +
                       std::to_string(ctx.lvs.record.nets_compared) +
                       " lvs_pins_compared=" +
                       std::to_string(ctx.lvs.record.pins_compared) +
                       " lvs_mismatches=" +
                       std::to_string(ctx.lvs.record.TotalMismatches())
                 : "") +
            " antenna_net_violations=" +
            std::to_string(record.antenna_net_violations) +
            " antenna_pin_violations=" +
            std::to_string(record.antenna_pin_violations) +
            " pv_report=" + pv_path + " lvs_report=" + lvs_path +
            " fingerprint=" + fingerprint;
        if (drc_intree) {
          for (const pv::DrcCheckResult& check :
               ctx.drc.record.checks) {
            payload += "\ndrc family=" + check.check +
                       " categories=1 violations=" +
                       std::to_string(check.violations.size());
          }
          for (const pv::DrcCheckResult& check :
               ctx.drc.record.checks) {
            for (const pv::DrcViolation& violation :
                 check.violations) {
              payload += "\ndrc_violation check=" + violation.check +
                         " layer=" + violation.layer +
                         " net=" + violation.net +
                         " detail=" + violation.detail +
                         " bbox=" + std::to_string(violation.x1) +
                         "," + std::to_string(violation.y1) + "," +
                         std::to_string(violation.x2) + "," +
                         std::to_string(violation.y2);
            }
          }
        } else {
          for (const pv::SignoffDrcFamily& family :
               record.drc_families) {
            payload += "\ndrc family=" + family.family +
                       " categories=" +
                       std::to_string(family.categories) +
                       " violations=" +
                       std::to_string(family.violations);
          }
        }
        if (lvs_intree) {
          // The in-tree record replaces the report's LVS
          // block: the three per-kind counts and one located
          // line per mismatch, in record order.
          for (const char* kind : {"open", "short", "floating"}) {
            payload += "\nlvs_check kind=" + std::string(kind) +
                       " mismatches=" +
                       std::to_string(ctx.lvs.record.CountKind(kind));
          }
          for (const pv::LvsMismatch& mismatch :
               ctx.lvs.record.mismatches) {
            payload += "\nlvs_mismatch kind=" + mismatch.kind +
                       " net=" + mismatch.net;
            if (mismatch.kind == "open") {
              payload += " pin=" + mismatch.pin;
            } else if (mismatch.kind == "short") {
              payload += " other_net=" + mismatch.other_net +
                         " layer=" + mismatch.layer;
            } else {
              payload += " layer=" + mismatch.layer;
            }
            payload += " bbox=" + std::to_string(mismatch.x1) +
                       "," + std::to_string(mismatch.y1) + "," +
                       std::to_string(mismatch.x2) + "," +
                       std::to_string(mismatch.y2);
          }
        } else {
          for (const pv::SignoffLvsPath& lvs_path_record :
               record.lvs_paths) {
            payload += "\nlvs path=" + lvs_path_record.path +
                       " classes_compared=" +
                       std::to_string(
                           lvs_path_record.classes_compared) +
                       " classes_equivalent=" +
                       std::to_string(
                           lvs_path_record.classes_equivalent);
            if (lvs_path_record.has_fingers) {
              payload += " fingers_extracted=" +
                         std::to_string(
                             lvs_path_record.fingers_extracted) +
                         " fingers_reference=" +
                         std::to_string(
                             lvs_path_record.fingers_reference);
            }
            payload +=
                " verdict=" + std::string(verdict(lvs_path_record.verdict));
          }
          for (const pv::SignoffLvsIssue& issue : record.lvs_issues) {
            payload += "\nlvs issue=" + issue.issue +
                       " cell=" + issue.cell + " kind=" + issue.kind +
                       " path=" + issue.path;
          }
          if (record.lvs_residual.has_value()) {
            const pv::SignoffLvsResidual& residual =
                *record.lvs_residual;
            payload += "\nlvs_residual cell=" + residual.cell +
                       " transistors=" +
                       std::to_string(residual.transistors) +
                       " instances=" +
                       std::to_string(residual.instances) +
                       " cause=" + residual.cause + " path=magic";
          }
        }
        return CommandResult::Ok(payload);
      });

  // drc_run (F13 DRC engine): runs the LEF-driven in-tree DRC
  // on the live ODB and stores the verdict in the session, so
  // signoff_summary and the Signoff panel can report it. No
  // options in v1. Fails fast with the offending state named
  // when there is no technology, no top block, or no routed
  // design. Only a successful run updates the stored record;
  // a failed run leaves the previous record untouched, exactly
  // like a failed run_timing leaves last_results. The payload
  // is the structured query form: one drc_check line per check
  // (name, layer, rule value in DBU, violation count) and one
  // drc_violation line per located violation.
  add("drc_run", "drc_run",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (!args.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "drc_run: unexpected argument: " + args.front());
        }
        if (!ctx.timing.odb.has_value() ||
            ctx.timing.odb->RawDatabase() == nullptr ||
            ctx.timing.odb->RawDatabase()->getTech() == nullptr) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no technology data loaded: eos::import_odb first");
        }
        if (auto bad = NeedTopBlock(ctx)) return *bad;
        pv::DrcRecord record;
        std::string error;
        if (!pv::RunDrc(ctx.timing.odb->RawDatabase(), &record,
                        &error)) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     error);
        }
        ctx.drc.has_record = true;
        ctx.drc.record = record;
        ctx.drc.fingerprint = DesignFingerprint(ctx, nullptr);
        std::string payload =
            "drc source=live-database total_violations=" +
            std::to_string(record.TotalViolations());
        for (const pv::DrcCheckResult& check : record.checks) {
          payload += "\ndrc_check check=" + check.check +
                     " layer=" + check.layer +
                     " rule=" + std::to_string(check.rule_value) +
                     " violations=" +
                     std::to_string(check.violations.size());
        }
        for (const pv::DrcCheckResult& check : record.checks) {
          for (const pv::DrcViolation& violation :
               check.violations) {
            payload += "\ndrc_violation check=" + violation.check +
                       " layer=" + violation.layer +
                       " net=" + violation.net +
                       " detail=" + violation.detail +
                       " bbox=" + std::to_string(violation.x1) +
                       "," + std::to_string(violation.y1) + "," +
                       std::to_string(violation.x2) + "," +
                       std::to_string(violation.y2);
          }
        }
        return CommandResult::Ok(payload);
      });

  // lvs_run (F13 connectivity LVS engine): runs the in-tree
  // connectivity LVS on the live ODB and stores the verdict
  // in the session, so signoff_summary and the Signoff panel
  // can report it. No options in v1. Fails fast with the
  // offending state named when there is no technology, no top
  // block, no routed design, or no logical netlist. Only a
  // successful run updates the stored record; a failed run
  // leaves the previous record untouched, exactly like
  // drc_run. The payload is the structured query form: one
  // header line, the three lvs_check lines (always printed,
  // clean or not: zero per kind on a clean design, never a
  // bare PASS), and one lvs_mismatch line per located
  // mismatch.
  add("lvs_run", "lvs_run",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (!args.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "lvs_run: unexpected argument: " + args.front());
        }
        if (!ctx.timing.odb.has_value() ||
            ctx.timing.odb->RawDatabase() == nullptr ||
            ctx.timing.odb->RawDatabase()->getTech() == nullptr) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no technology data loaded: eos::import_odb first");
        }
        if (auto bad = NeedTopBlock(ctx)) return *bad;
        pv::LvsRecord record;
        std::string error;
        if (!pv::RunConnectivityLvs(ctx.timing.odb->RawDatabase(),
                                    &record, &error)) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     error);
        }
        ctx.lvs.has_record = true;
        ctx.lvs.record = record;
        ctx.lvs.fingerprint = DesignFingerprint(ctx, nullptr);
        std::string payload =
            "lvs source=live-database nets_compared=" +
            std::to_string(record.nets_compared) +
            " pins_compared=" + std::to_string(record.pins_compared) +
            " mismatches=" +
            std::to_string(record.TotalMismatches()) +
            " single_pin_nets=" +
            std::to_string(record.single_pin_nets) +
            " special_nets_skipped=" +
            std::to_string(record.special_nets_skipped);
        for (const char* kind : {"open", "short", "floating"}) {
          payload += "\nlvs_check kind=" + std::string(kind) +
                     " mismatches=" +
                     std::to_string(record.CountKind(kind));
        }
        for (const pv::LvsMismatch& mismatch : record.mismatches) {
          payload += "\nlvs_mismatch kind=" + mismatch.kind +
                     " net=" + mismatch.net;
          if (mismatch.kind == "open") {
            payload += " pin=" + mismatch.pin;
          } else if (mismatch.kind == "short") {
            payload += " other_net=" + mismatch.other_net +
                       " layer=" + mismatch.layer;
          } else {
            payload += " layer=" + mismatch.layer;
          }
          payload += " bbox=" + std::to_string(mismatch.x1) + "," +
                     std::to_string(mismatch.y1) + "," +
                     std::to_string(mismatch.x2) + "," +
                     std::to_string(mismatch.y2);
        }
        return CommandResult::Ok(payload);
      });

  add("place", "place [-timing_driven]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        pd::PlaceOptions options;
        bool timing_seen = false;
        for (const std::string& flag : args) {
          if (flag == "-timing_driven") {
            if (timing_seen) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -timing_driven given twice");
            }
            timing_seen = true;
            options.timing_driven = true;
            continue;
          }
          return CommandResult::Fail(Diag::kInvalidArgument,
                                     "unknown place option: " + flag);
        }
        if (!ctx.timing.odb.has_value() ||
            ctx.timing.odb->RawDatabase() == nullptr ||
            ctx.timing.odb->RawDatabase()->getTech() == nullptr) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no technology data loaded: eos::import_odb first");
        }
        if (auto bad = NeedTopBlock(ctx)) return *bad;
        pd::PlaceReport report;
        const foundation::Status status = pd::RunPlace(
            ctx.timing.odb->RawDatabase(), options, &report);
        if (!status.ok()) return FromStatus(status);
        std::string payload =
            "placed=" + std::to_string(report.instance_placed_count) +
            " total=" + std::to_string(report.instance_total_count) +
            " hpwl=" + std::to_string(report.hpwl_dbu) +
            " overlaps=" + std::to_string(report.overlap_count);
        // Placed STA: the session timing service on the placed
        // database, with estimated parasitics (the same path the
        // synthesis loop uses). Placement itself succeeds whether
        // or not the session is configured for timing; when it is
        // not, the payload says so with the reason instead of
        // inventing a number. The timing-service path writes the
        // placed database out as a Verilog netlist, so its
        // estimated parasitics are topology-based and do not yet
        // use placed coordinates; P6 extraction (SPEF) changes
        // that. The per-scene slacks are collected here into
        // scene_slacks as well, so the place record stored below
        // carries the same numbers the payload reports (the
        // place_summary query reads the record, never this
        // payload text).
        bool from_odb = false;
        std::vector<analysis::SceneAnalysis> scenes;
        std::vector<std::pair<std::string, double>> scene_slacks;
        if (auto bad = BuildTimingScenes(ctx, from_odb, scenes)) {
          payload += " sta_slack_ns=unavailable (" + bad->message + ")";
        } else if (!from_odb) {
          payload += " sta_slack_ns=unavailable (timing source is "
                     "Verilog, not the placed database)";
        } else {
          analysis::TimingService service;
          const Result<std::vector<analysis::SceneResult>> analyzed =
              service.Analyze(*ctx.timing.odb, ctx.timing.sdc_path,
                              scenes, ctx.timing.sdc_pin_map);
          if (!analyzed.ok()) {
            payload += " sta_slack_ns=unavailable (" +
                       analyzed.status().message() + ")";
          } else {
            for (const analysis::SceneResult& result :
                 analyzed.value()) {
              payload += " scene=" + result.scenario.name +
                         " worst_slack_ns=" +
                         MetricText(result.metrics, "worst_slack_ns");
              const auto slack =
                  result.metrics.find("worst_slack_ns");
              if (slack != result.metrics.end()) {
                scene_slacks.push_back(
                    {result.scenario.name, slack->second.value});
              }
            }
          }
        }
        // The place record (full-flow GUI unit F4): the numbers
        // the place_summary query reports. Only a successful
        // run stores it; a failed run leaves the previous
        // record untouched, like run_timing and last_results.
        ctx.place.placed = true;
        ctx.place.placed_count = report.instance_placed_count;
        ctx.place.total_count = report.instance_total_count;
        ctx.place.hpwl_dbu = report.hpwl_dbu;
        ctx.place.overlap_count = report.overlap_count;
        ctx.place.timing_driven = report.timing_driven;
        ctx.place.scene_slacks = std::move(scene_slacks);
        return CommandResult::Ok(payload);
      });

  // ---- place_summary (full-flow GUI unit F4) -------------------
  // The structured placement query the GUI placement canvas
  // reads: the die and core rectangles, the placed and total
  // instance counts, HPWL, and overlap count from the last
  // successful place run, one line per placed instance
  // rectangle, and one line per scene the place run measured
  // post-place slack for. It is a query, not a report: it runs
  // no engine, writes no file, and changes no session state.
  // The counts and slacks come from the session place record
  // (stored by eos::place), never from the place payload text,
  // so the query and the payload can never disagree. The
  // rectangles come from the live database through the facade
  // Instances(), which carries each master's width and height,
  // and the die and core rectangles from the same floorplan
  // geometry query F3 uses. It fails fast with the place
  // command's own preconditions, and with "no placement" when
  // no place run has succeeded in this session.
  add("place_summary", "place_summary",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "place_summary")) {
          return *bad;
        }
        if (!ctx.timing.odb.has_value() ||
            ctx.timing.odb->RawDatabase() == nullptr ||
            ctx.timing.odb->RawDatabase()->getTech() == nullptr) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no technology data loaded: eos::import_odb first");
        }
        if (auto bad = NeedTopBlock(ctx)) return *bad;
        if (!ctx.place.placed) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no placement: eos::place first");
        }
        pd::FloorplanGeometry geometry;
        const foundation::Status status =
            pd::QueryFloorplanGeometry(ctx.timing.odb->RawDatabase(),
                                       &geometry);
        if (!status.ok()) return FromStatus(status);
        auto area_text = [](const std::array<int, 4>& area) {
          return std::to_string(area[0]) + "," + std::to_string(area[1]) +
                 "," + std::to_string(area[2]) + "," +
                 std::to_string(area[3]);
        };
        std::string payload =
            "placement die=" + area_text(geometry.die_area) +
            " core=" + area_text(geometry.core_area) +
            " placed=" + std::to_string(ctx.place.placed_count) +
            " total=" + std::to_string(ctx.place.total_count) +
            " hpwl=" + std::to_string(ctx.place.hpwl_dbu) +
            " overlaps=" + std::to_string(ctx.place.overlap_count);
        for (const db::OdbInstanceInfo& inst :
             ctx.timing.odb->Instances()) {
          payload += "\ninst name=" + inst.name +
                     " master=" + inst.master +
                     " x=" + std::to_string(inst.x) +
                     " y=" + std::to_string(inst.y) +
                     " w=" + std::to_string(inst.width) +
                     " h=" + std::to_string(inst.height);
        }
        for (const auto& slack : ctx.place.scene_slacks) {
          payload += "\nslack scene=" + slack.first +
                     " worst_slack_ns=" + FormatNumber(slack.second);
        }
        return CommandResult::Ok(payload);
      });

  // The clock-network view's query (clock-network design
  // section 3): the per-clock tree of the design the session
  // holds, as the GUI's Clocks tab consumes it. It never fails
  // for a missing database or a missing design: the stage line
  // says what the session holds, and with no clocks defined
  // the payload is the header alone plus the stage note.
  add("clock_network_summary", "clock_network_summary",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "clock_network_summary")) {
          return *bad;
        }
        return CommandResult::Ok(ClockNetworkPayload(ctx));
      });

  add("cts",
      "cts -clock <net> [-buffer <cell>...] [-root_buffer <cell>] "
      "[-sink_buffer <cell>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        pd::CtsOptions options;
        bool clock_seen = false;
        bool root_seen = false;
        bool sink_seen = false;
        for (size_t i = 0; i < args.size(); ++i) {
          const std::string& flag = args[i];
          auto need_value = [&](const std::string& name)
              -> std::optional<CommandResult> {
            if (i + 1 >= args.size()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option " + name + " needs a value");
            }
            return std::nullopt;
          };
          if (flag == "-clock") {
            if (clock_seen) {
              return CommandResult::Fail(Diag::kInvalidArgument,
                                         "option -clock given twice");
            }
            if (auto bad = need_value(flag)) return *bad;
            clock_seen = true;
            options.clock_nets.push_back(args[++i]);
            continue;
          }
          if (flag == "-buffer") {
            if (auto bad = need_value(flag)) return *bad;
            options.buffer_list.push_back(args[++i]);
            continue;
          }
          if (flag == "-root_buffer") {
            if (root_seen) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -root_buffer given twice");
            }
            if (auto bad = need_value(flag)) return *bad;
            root_seen = true;
            options.root_buffer = args[++i];
            continue;
          }
          if (flag == "-sink_buffer") {
            if (sink_seen) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -sink_buffer given twice");
            }
            if (auto bad = need_value(flag)) return *bad;
            sink_seen = true;
            options.sink_buffer = args[++i];
            continue;
          }
          return CommandResult::Fail(Diag::kInvalidArgument,
                                     "unknown cts option: " + flag);
        }
        if (!clock_seen) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "cts needs a clock net: cts -clock <net>");
        }
        if (!ctx.timing.odb.has_value() ||
            ctx.timing.odb->RawDatabase() == nullptr ||
            ctx.timing.odb->RawDatabase()->getTech() == nullptr) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no technology data loaded: eos::import_odb first");
        }
        if (auto bad = NeedTopBlock(ctx)) return *bad;
        if (ctx.timing.liberty_by_corner.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no Liberty loaded: eos::read_liberty first");
        }
        // One Liberty library feeds the CTS characterization; prefer
        // the tt corner when present, else the first corner in map
        // order. The chosen corner is named in the payload.
        std::string liberty_corner;
        auto liberty_it = ctx.timing.liberty_by_corner.find("tt");
        if (liberty_it == ctx.timing.liberty_by_corner.end()) {
          liberty_it = ctx.timing.liberty_by_corner.begin();
        }
        liberty_corner = liberty_it->first;
        options.liberty_path = liberty_it->second;
        pd::CtsReport report;
        const foundation::Status status = pd::RunCts(
            ctx.timing.odb->RawDatabase(), options, &report);
        if (!status.ok()) return FromStatus(status);
        std::string payload =
            "roots=" + std::to_string(report.clock_root_count) +
            " buffers=" + std::to_string(report.buffers_inserted) +
            " sinks=" + std::to_string(report.sink_count) +
            " subnets=" + std::to_string(report.clock_subnet_count) +
            " skew_ns=unavailable (TritonCTS reports no ns skew; "
            "measure via post-CTS STA)"
            " insertion_delay_ns=unavailable (TritonCTS insertion "
            "delay is a length, not a time)"
            " liberty_corner=" +
            liberty_corner;
        // Post-CTS STA: the session timing service on the CTS
        // database, with estimated parasitics (the same path the
        // synthesis loop uses). CTS itself succeeds whether or not
        // the session is configured for timing; when it is not,
        // the payload says so with the reason instead of
        // inventing a number. The per-scene slacks are collected
        // here into scene_slacks as well, so the CTS record
        // stored below carries the same numbers the payload
        // reports; when the STA leg cannot analyze, sta_note
        // carries the payload's unavailable statement verbatim
        // instead (the place record has no such field because
        // place_summary prints no slack lines at all in that
        // case, while the CTS record's contract is that
        // cts_summary agrees with the payload).
        bool from_odb = false;
        std::vector<analysis::SceneAnalysis> scenes;
        std::vector<std::pair<std::string, double>> scene_slacks;
        std::string sta_note;
        if (auto bad = BuildTimingScenes(ctx, from_odb, scenes)) {
          sta_note = "sta_slack_ns=unavailable (" + bad->message + ")";
          payload += " " + sta_note;
        } else if (!from_odb) {
          sta_note =
              "sta_slack_ns=unavailable (timing source is "
              "Verilog, not the CTS database)";
          payload += " " + sta_note;
        } else {
          analysis::TimingService service;
          const Result<std::vector<analysis::SceneResult>> analyzed =
              service.Analyze(*ctx.timing.odb, ctx.timing.sdc_path,
                              scenes, ctx.timing.sdc_pin_map);
          if (!analyzed.ok()) {
            sta_note = "sta_slack_ns=unavailable (" +
                       analyzed.status().message() + ")";
            payload += " " + sta_note;
          } else {
            for (const analysis::SceneResult& result :
                 analyzed.value()) {
              payload += " scene=" + result.scenario.name +
                         " worst_slack_ns=" +
                         MetricText(result.metrics, "worst_slack_ns");
              const auto slack =
                  result.metrics.find("worst_slack_ns");
              if (slack != result.metrics.end()) {
                scene_slacks.push_back(
                    {result.scenario.name, slack->second.value});
              }
            }
          }
        }
        // The CTS record (full-flow GUI unit F5): the numbers
        // the cts_summary query reports. Only a successful run
        // stores it; a failed run leaves the previous record
        // untouched, like run_timing and last_results. The
        // entry for this net is replaced by the latest run;
        // entries keep first-run order. clock_sinks is walked
        // on the database the run just built, with the clock
        // view's own walk, so the record and the view can be
        // cross-checked against each other: it counts the
        // flop clock pins among the net's loads, where the
        // engine's sinks counts every load pin.
        CommandContext::CtsSession::NetResult entry;
        entry.net = options.clock_nets.front();
        entry.roots = report.clock_root_count;
        entry.buffers = report.buffers_inserted;
        entry.sinks = report.sink_count;
        entry.subnets = report.clock_subnet_count;
        entry.liberty_corner = liberty_corner;
        entry.scene_slacks = std::move(scene_slacks);
        entry.sta_note = std::move(sta_note);
        {
          MappedTraversal trav{*ctx.timing.odb};
          const ClockTreeResult walked =
              WalkMapped(trav, entry.net, entry.net, {});
          entry.clock_sinks =
              walked.sinks.has_value()
                  ? static_cast<int>(*walked.sinks)
                  : entry.sinks;
        }
        bool replaced = false;
        for (CommandContext::CtsSession::NetResult& existing :
             ctx.cts.nets) {
          if (existing.net == entry.net) {
            existing = std::move(entry);
            replaced = true;
            break;
          }
        }
        if (!replaced) ctx.cts.nets.push_back(std::move(entry));
        return CommandResult::Ok(payload);
      });

  // ---- cts_summary (full-flow GUI unit F5) -------------------
  // The structured CTS query the GUI's Clocks tab reads: the
  // session CTS record, one net line per recorded run with
  // the engine's counts (sinks counts every load pin on the
  // net; clock_sinks counts the flop clock pins among them,
  // the clock view's sink count for the net), each followed
  // by the run's post-CTS slack lines, or by its sta_note
  // line when the run's STA leg could not analyze (the cts
  // payload's unavailable statement, verbatim). It is a
  // query, not a report: it runs no engine, writes no file,
  // and changes no session state. Its whole content is the
  // record, and ResetProject clears the record with the
  // design, so it does not require the database; with an
  // empty record it fails fast, mirroring place_summary's
  // "no placement" posture.
  add("cts_summary", "cts_summary",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "cts_summary")) {
          return *bad;
        }
        if (ctx.cts.nets.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no clock tree: eos::cts first");
        }
        std::string payload =
            "cts nets=" + std::to_string(ctx.cts.nets.size());
        for (const CommandContext::CtsSession::NetResult& net :
             ctx.cts.nets) {
          payload += "\nnet name=" + net.net +
                     " roots=" + std::to_string(net.roots) +
                     " buffers=" + std::to_string(net.buffers) +
                     " sinks=" + std::to_string(net.sinks) +
                     " clock_sinks=" + std::to_string(net.clock_sinks) +
                     " subnets=" + std::to_string(net.subnets) +
                     " liberty_corner=" + net.liberty_corner;
          for (const auto& slack : net.scene_slacks) {
            payload += "\nslack scene=" + slack.first +
                       " worst_slack_ns=" + FormatNumber(slack.second);
          }
          if (!net.sta_note.empty()) {
            payload += "\nsta_note " + net.sta_note;
          }
        }
        return CommandResult::Ok(payload);
      });

  add("route",
      "route [-min_layer <n>] [-max_layer <n>] "
      "[-max_iterations <n>] [-bottom_layer <name>] "
      "[-top_layer <name>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        pd::RouteOptions options;
        bool min_seen = false;
        bool max_seen = false;
        bool iter_seen = false;
        bool bottom_seen = false;
        bool top_seen = false;
        for (size_t i = 0; i < args.size(); ++i) {
          const std::string& flag = args[i];
          int* slot = nullptr;
          bool* seen = nullptr;
          std::string* name_slot = nullptr;
          if (flag == "-min_layer") {
            slot = &options.min_routing_layer;
            seen = &min_seen;
          } else if (flag == "-max_layer") {
            slot = &options.max_routing_layer;
            seen = &max_seen;
          } else if (flag == "-max_iterations") {
            slot = &options.max_detailed_iterations;
            seen = &iter_seen;
          } else if (flag == "-bottom_layer") {
            name_slot = &options.bottom_routing_layer;
            seen = &bottom_seen;
          } else if (flag == "-top_layer") {
            name_slot = &options.top_routing_layer;
            seen = &top_seen;
          } else {
            return CommandResult::Fail(Diag::kInvalidArgument,
                                       "unknown route option: " + flag);
          }
          if (*seen) {
            return CommandResult::Fail(Diag::kInvalidArgument,
                                       "option " + flag + " given twice");
          }
          if (i + 1 >= args.size()) {
            return CommandResult::Fail(Diag::kInvalidArgument,
                                       "option " + flag + " needs a value");
          }
          if (name_slot != nullptr) {
            *name_slot = args[i + 1];
          } else if (!ParseCoord(args[i + 1], *slot)) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "option " + flag + " value is not an integer: " +
                    args[i + 1]);
          }
          *seen = true;
          ++i;
        }
        if (!ctx.timing.odb.has_value() ||
            ctx.timing.odb->RawDatabase() == nullptr ||
            ctx.timing.odb->RawDatabase()->getTech() == nullptr) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no technology data loaded: eos::import_odb first");
        }
        if (auto bad = NeedTopBlock(ctx)) return *bad;
        if (ctx.timing.liberty_by_corner.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no Liberty loaded: eos::read_liberty first");
        }
        // One Liberty library feeds the engine's clock-net
        // detection; prefer the tt corner when present, else the
        // first corner in map order. The chosen corner is named in
        // the payload.
        std::string liberty_corner;
        auto liberty_it = ctx.timing.liberty_by_corner.find("tt");
        if (liberty_it == ctx.timing.liberty_by_corner.end()) {
          liberty_it = ctx.timing.liberty_by_corner.begin();
        }
        liberty_corner = liberty_it->first;
        options.liberty_path = liberty_it->second;
        pd::RouteReport report;
        const foundation::Status status = pd::RunRoute(
            ctx.timing.odb->RawDatabase(), options, &report);
        if (!status.ok()) return FromStatus(status);
        std::string payload =
            "routed=" + std::to_string(report.net_routed_count) +
            " total=" + std::to_string(report.net_total_count) +
            " guides=" + std::to_string(report.guide_count) +
            " overflow=" + std::to_string(report.total_overflow) +
            " violations=" + std::to_string(report.violation_count) +
            " detailed_iterations=" +
            std::to_string(report.detailed_iterations_used) +
            " detailed_bound=" +
            std::to_string(report.detailed_iteration_bound) +
            " stopped_at_bound=" +
            std::string(report.detailed_stopped_at_bound ? "true"
                                                         : "false");
        for (const pd::LayerCongestion& layer : report.per_layer) {
          payload += " layer_" + std::to_string(layer.layer) + "=" +
                     layer.name +
                     " capacity=" + std::to_string(layer.capacity) +
                     " usage=" + std::to_string(layer.usage) +
                     " overflow=" + std::to_string(layer.overflow);
        }
        payload += " liberty_corner=" + liberty_corner;
        // Routed STA: the session timing service on the routed
        // database, with estimated parasitics (the same path the
        // synthesis loop uses). Routing itself succeeds whether or
        // not the session is configured for timing; when it is
        // not, the payload says so with the reason instead of
        // inventing a number. The per-scene slacks are collected
        // here into scene_slacks as well, so the route record
        // stored below carries the same numbers the payload
        // reports; when the STA leg cannot analyze, sta_note
        // carries the payload's unavailable statement verbatim
        // instead (the place record has no such field because
        // place_summary prints no slack lines at all in that
        // case, while the route record's contract is that
        // route_summary agrees with the payload).
        bool from_odb = false;
        std::vector<analysis::SceneAnalysis> scenes;
        std::vector<std::pair<std::string, double>> scene_slacks;
        std::string sta_note;
        if (auto bad = BuildTimingScenes(ctx, from_odb, scenes)) {
          sta_note = "sta_slack_ns=unavailable (" + bad->message + ")";
          payload += " " + sta_note;
        } else if (!from_odb) {
          sta_note =
              "sta_slack_ns=unavailable (timing source is "
              "Verilog, not the routed database)";
          payload += " " + sta_note;
        } else {
          analysis::TimingService service;
          const Result<std::vector<analysis::SceneResult>> analyzed =
              service.Analyze(*ctx.timing.odb, ctx.timing.sdc_path,
                              scenes, ctx.timing.sdc_pin_map);
          if (!analyzed.ok()) {
            sta_note = "sta_slack_ns=unavailable (" +
                       analyzed.status().message() + ")";
            payload += " " + sta_note;
          } else {
            for (const analysis::SceneResult& result :
                 analyzed.value()) {
              payload += " scene=" + result.scenario.name +
                         " worst_slack_ns=" +
                         MetricText(result.metrics, "worst_slack_ns");
              const auto slack =
                  result.metrics.find("worst_slack_ns");
              if (slack != result.metrics.end()) {
                scene_slacks.push_back(
                    {result.scenario.name, slack->second.value});
              }
            }
          }
        }
        // The route record (full-flow GUI unit F6): the numbers
        // the route_summary query reports. Only a successful run
        // stores it; a failed run leaves the previous record
        // untouched, like run_timing and last_results. A later
        // successful run replaces the record: a re-run genuinely
        // re-routes, so the record holds the latest run's
        // numbers.
        CommandContext::RouteSession entry;
        entry.routed = true;
        entry.routed_count = report.net_routed_count;
        entry.total_count = report.net_total_count;
        entry.guide_count = report.guide_count;
        entry.total_overflow = report.total_overflow;
        entry.violation_count = report.violation_count;
        entry.detailed_iterations = report.detailed_iterations_used;
        entry.detailed_bound = report.detailed_iteration_bound;
        entry.stopped_at_bound = report.detailed_stopped_at_bound;
        for (const pd::LayerCongestion& layer : report.per_layer) {
          CommandContext::RouteSession::LayerResult layer_entry;
          layer_entry.number = layer.layer;
          layer_entry.name = layer.name;
          layer_entry.capacity = layer.capacity;
          layer_entry.usage = layer.usage;
          layer_entry.overflow = layer.overflow;
          entry.layers.push_back(std::move(layer_entry));
        }
        entry.liberty_corner = liberty_corner;
        entry.scene_slacks = std::move(scene_slacks);
        entry.sta_note = std::move(sta_note);
        ctx.route = std::move(entry);
        return CommandResult::Ok(payload);
      });

  // ---- route_summary (full-flow GUI unit F6) -----------------
  // The structured route query the GUI's routing canvas reads:
  // the session route record (the engine's counts, the
  // per-layer congestion sums, the Liberty corner, the run's
  // post-route STA outcome) plus the live routed geometry
  // (one wire line per routed path segment, one via line per
  // via, one unwired line per signal net with no wire) and
  // the die and core rectangles in the header. The U6b
  // extension adds the header's dbu_per_micron (database units
  // per micron, from the technology) and site (the placement
  // site's width and height in database units, from the first
  // row's site), and each unwired line's pins (the net's pin
  // centers in database units, for the canvas's flight lines).
  // It is a query,
  // not a report: it runs no engine, writes no file, and
  // changes no session state. The counts come from the stored
  // record and the geometry from the live database at query
  // time, so a later route run's geometry is what the query
  // reports, while the counts come from the stored record,
  // exactly the split place_summary makes between its record
  // counts and its live instance rectangles. With an empty
  // record it fails fast, mirroring place_summary's "no
  // placement" posture; the record check comes first, so a
  // fresh session reports "no routing" rather than a missing
  // database.
  add("route_summary", "route_summary",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "route_summary")) {
          return *bad;
        }
        if (!ctx.route.routed) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no routing: eos::route first");
        }
        if (!ctx.timing.odb.has_value() ||
            ctx.timing.odb->RawDatabase() == nullptr ||
            ctx.timing.odb->RawDatabase()->getTech() == nullptr) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no technology data loaded: eos::import_odb first");
        }
        if (auto bad = NeedTopBlock(ctx)) return *bad;
        pd::FloorplanGeometry floorplan;
        const foundation::Status floorplan_status =
            pd::QueryFloorplanGeometry(ctx.timing.odb->RawDatabase(),
                                       &floorplan);
        if (!floorplan_status.ok()) return FromStatus(floorplan_status);
        pd::RouteGeometry geometry;
        const foundation::Status geometry_status =
            pd::QueryRouteGeometry(ctx.timing.odb->RawDatabase(),
                                   &geometry);
        if (!geometry_status.ok()) return FromStatus(geometry_status);
        auto area_text = [](const std::array<int, 4>& area) {
          return std::to_string(area[0]) + "," + std::to_string(area[1]) +
                 "," + std::to_string(area[2]) + "," +
                 std::to_string(area[3]);
        };
        const CommandContext::RouteSession& record = ctx.route;
        std::string payload =
            "route routed=" + std::to_string(record.routed_count) +
            " total=" + std::to_string(record.total_count) +
            " guides=" + std::to_string(record.guide_count) +
            " overflow=" + std::to_string(record.total_overflow) +
            " violations=" + std::to_string(record.violation_count) +
            " detailed_iterations=" +
            std::to_string(record.detailed_iterations) +
            " detailed_bound=" + std::to_string(record.detailed_bound) +
            " stopped_at_bound=" +
            std::string(record.stopped_at_bound ? "true" : "false") +
            " liberty_corner=" + record.liberty_corner +
            " die=" + area_text(floorplan.die_area) +
            " core=" + area_text(floorplan.core_area);
        // U6b: the layout canvas's scale and snap grid. The
        // floorplan payload carries neither (its model holds
        // rows and pins only), so the route payload — the
        // canvas's primary source — carries them: the units
        // from the technology, the site from the first row.
        // Either is omitted when its source has nothing to
        // report; the model treats both as unknown then.
        odb::dbDatabase* db = ctx.timing.odb->RawDatabase();
        odb::dbTech* tech = db->getTech();
        const int dbu_per_micron = tech->getDbUnitsPerMicron();
        if (dbu_per_micron > 0) {
          payload += " dbu_per_micron=" +
                     FormatNumber(
                         static_cast<double>(dbu_per_micron));
        }
        odb::dbBlock* block =
            db->getChip() ? db->getChip()->getBlock() : nullptr;
        odb::dbSite* site = nullptr;
        if (block != nullptr) {
          for (odb::dbRow* row : block->getRows()) {
            site = row->getSite();
            break;
          }
        }
        if (site != nullptr) {
          payload += " site=" + std::to_string(site->getWidth()) +
                     "," + std::to_string(site->getHeight());
        }
        for (const CommandContext::RouteSession::LayerResult& layer :
             record.layers) {
          payload += "\nlayer number=" + std::to_string(layer.number) +
                     " name=" + layer.name +
                     " capacity=" + std::to_string(layer.capacity) +
                     " usage=" + std::to_string(layer.usage) +
                     " overflow=" + std::to_string(layer.overflow);
        }
        for (const pd::RouteWireSegment& segment : geometry.segments) {
          std::string points;
          for (const auto& point : segment.points) {
            if (!points.empty()) points += ",";
            points += std::to_string(point.first) + "," +
                      std::to_string(point.second);
          }
          payload += "\nwire net=" + segment.net +
                     " layer=" + segment.layer +
                     " width=" + std::to_string(segment.width) +
                     " points=" + points;
        }
        for (const pd::RouteVia& via : geometry.vias) {
          payload += "\nvia net=" + via.net +
                     " layers=" + via.lower_layer + "-" +
                     via.upper_layer +
                     " x=" + std::to_string(via.x) +
                     " y=" + std::to_string(via.y);
        }
        for (const std::string& net : geometry.unwired_nets) {
          // U6b: the pin centers of an unwired net, for the
          // canvas's flight lines. Instance terminals read
          // the placed instance's transformed pin box; block
          // terminals read the placed pin's box. A terminal
          // with no placed geometry is skipped, so a net with
          // no located terminal keeps the bare line.
          std::string pins;
          if (block != nullptr) {
            odb::dbNet* db_net = block->findNet(net.c_str());
            if (db_net != nullptr) {
              auto add_point = [&pins](const odb::Rect& box) {
                if (box.xMax() <= box.xMin() ||
                    box.yMax() <= box.yMin()) {
                  return;
                }
                if (!pins.empty()) pins += ",";
                pins += std::to_string((box.xMin() + box.xMax()) / 2) +
                        "," +
                        std::to_string((box.yMin() + box.yMax()) / 2);
              };
              for (odb::dbITerm* iterm : db_net->getITerms()) {
                if (!iterm->getInst()->isPlaced()) continue;
                add_point(iterm->getBBox());
              }
              for (odb::dbBTerm* bterm : db_net->getBTerms()) {
                if (!bterm->getFirstPinPlacementStatus().isPlaced()) {
                  continue;
                }
                add_point(bterm->getBBox());
              }
            }
          }
          payload += "\nunwired net=" + net;
          if (!pins.empty()) payload += " pins=" + pins;
        }
        for (const auto& slack : record.scene_slacks) {
          payload += "\nslack scene=" + slack.first +
                     " worst_slack_ns=" + FormatNumber(slack.second);
        }
        if (!record.sta_note.empty()) {
          payload += "\nsta_note " + record.sta_note;
        }
        return CommandResult::Ok(payload);
      });

  add("extract_parasitics",
      "extract_parasitics <spef_path> [-model <path>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        // Argument shape first, mirroring the route command: exactly
        // one positional (the SPEF path) plus at most one -model
        // value. Unknown options, a duplicate -model, a missing
        // value, and a second positional all fail here, before any
        // session state is touched, so the registry-level tests can
        // exercise them on an empty context.
        std::string spef_path;
        std::string model_path;
        bool model_seen = false;
        for (size_t i = 0; i < args.size(); ++i) {
          const std::string& flag = args[i];
          if (flag == "-model") {
            if (model_seen) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -model given twice");
            }
            if (i + 1 >= args.size()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -model needs a value");
            }
            model_seen = true;
            model_path = args[++i];
            continue;
          }
          if (!flag.empty() && flag[0] == '-') {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "unknown extract_parasitics option: " + flag);
          }
          if (!spef_path.empty()) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "usage: eos::extract_parasitics <spef_path> "
                "[-model <path>]");
          }
          spef_path = flag;
        }
        if (spef_path.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "usage: eos::extract_parasitics <spef_path> "
              "[-model <path>]");
        }
        if (!model_seen) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no extraction model file: pass -model <rules file>");
        }
        if (!ctx.timing.odb.has_value() ||
            ctx.timing.odb->RawDatabase() == nullptr ||
            ctx.timing.odb->RawDatabase()->getTech() == nullptr) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no technology data loaded: eos::import_odb first");
        }
        if (auto bad = NeedTopBlock(ctx)) return *bad;
        pv::ExtractOptions options;
        options.spef_path = spef_path;
        options.model_path = model_path;
        pv::ExtractReport report;
        const foundation::Status status = pv::ExtractParasitics(
            ctx.timing.odb->RawDatabase(), options, &report);
        if (!status.ok()) return FromStatus(status);
        std::string payload =
            "nets=" + std::to_string(report.nets_extracted) +
            " rsegs=" + std::to_string(report.rseg_count) +
            " cap_nodes=" + std::to_string(report.cap_node_count) +
            " cc_segs=" + std::to_string(report.cc_seg_count) +
            " spef=" + report.spef_path;
        // Estimated STA on the routed database, the same way the
        // route command reports it: extraction itself succeeds
        // whether or not the session is configured for timing;
        // when it is not, the payload says so with the reason
        // instead of inventing a number. The extracted-STA
        // comparison is demonstrated by the unit tests, not faked
        // into this payload. The per-scene slacks are collected
        // here into scene_slacks as well, so the extract record
        // stored below carries the same numbers the payload
        // reports; when the STA leg cannot analyze, sta_note
        // carries the payload's unavailable statement verbatim
        // instead (the route handler's pattern).
        bool from_odb = false;
        std::vector<analysis::SceneAnalysis> scenes;
        std::vector<std::pair<std::string, double>> scene_slacks;
        std::string sta_note;
        if (auto bad = BuildTimingScenes(ctx, from_odb, scenes)) {
          sta_note = "sta_slack_ns=unavailable (" + bad->message + ")";
          payload += " " + sta_note;
        } else if (!from_odb) {
          sta_note =
              "sta_slack_ns=unavailable (timing source is "
              "Verilog, not the routed database)";
          payload += " " + sta_note;
        } else {
          analysis::TimingService service;
          const Result<std::vector<analysis::SceneResult>> analyzed =
              service.Analyze(*ctx.timing.odb, ctx.timing.sdc_path,
                              scenes, ctx.timing.sdc_pin_map);
          if (!analyzed.ok()) {
            sta_note = "sta_slack_ns=unavailable (" +
                       analyzed.status().message() + ")";
            payload += " " + sta_note;
          } else {
            for (const analysis::SceneResult& result :
                 analyzed.value()) {
              payload += " scene=" + result.scenario.name +
                         " worst_slack_ns=" +
                         MetricText(result.metrics, "worst_slack_ns");
              const auto slack =
                  result.metrics.find("worst_slack_ns");
              if (slack != result.metrics.end()) {
                scene_slacks.push_back(
                    {result.scenario.name, slack->second.value});
              }
            }
          }
        }
        // The extract record (full-flow GUI unit F7): the numbers
        // the extract_summary query reports. Only a successful
        // run stores it; a failed run leaves the previous record
        // untouched, like run_timing and last_results. A later
        // successful run replaces the record: a re-run genuinely
        // re-extracts, so the record holds the latest run's
        // numbers.
        CommandContext::ExtractSession entry;
        entry.extracted = true;
        entry.nets_extracted = report.nets_extracted;
        entry.rseg_count = report.rseg_count;
        entry.cap_node_count = report.cap_node_count;
        entry.cc_seg_count = report.cc_seg_count;
        entry.spef_path = report.spef_path;
        entry.model_path = model_path;
        entry.scene_slacks = std::move(scene_slacks);
        entry.sta_note = std::move(sta_note);
        ctx.extract = std::move(entry);
        return CommandResult::Ok(payload);
      });

  // ---- extract_summary (full-flow GUI unit F7) ---------------
  // The structured extract query the GUI's Timing tab reads:
  // the session extract record (the engine's counts, the SPEF
  // and model paths, the run's post-route estimated STA
  // outcome) plus the estimated-versus-extracted comparison
  // paired from the timing session's last_results at query
  // time. It is a query, not a report: it runs no engine,
  // writes no file, and changes no session state. The
  // comparison reads the structured results of the most
  // recent run_timing, never payload text, and the record
  // holds no copy of it. Like cts_summary, the query reads
  // only the record, so it does not require the database;
  // with an empty record it fails fast, mirroring
  // route_summary's "no routing" posture.
  add("extract_summary", "extract_summary",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "extract_summary")) {
          return *bad;
        }
        if (!ctx.extract.extracted) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no extraction: eos::extract_parasitics first");
        }
        const CommandContext::ExtractSession& record = ctx.extract;
        std::string payload =
            "extract nets=" + std::to_string(record.nets_extracted) +
            " rsegs=" + std::to_string(record.rseg_count) +
            " cap_nodes=" + std::to_string(record.cap_node_count) +
            " cc_segs=" + std::to_string(record.cc_seg_count) +
            " spef=" + record.spef_path +
            " model=" + record.model_path;
        for (const auto& slack : record.scene_slacks) {
          payload += "\nslack scene=" + slack.first +
                     " worst_slack_ns=" + FormatNumber(slack.second);
        }
        if (!record.sta_note.empty()) {
          payload += "\nsta_note " + record.sta_note;
        }
        // The comparison: one line per (mode, corner) pair the
        // last run_timing holds at both parasitics levels, in
        // the order the estimate scenes appear. A pair whose
        // either side lacks a worst or hold slack is skipped
        // (Analyze always sets both; the rule keeps the
        // payload grammar total).
        const std::vector<analysis::SceneResult>& results =
            ctx.timing.last_results;
        for (const analysis::SceneResult& estimate : results) {
          if (estimate.scenario.parasitics !=
              db::ParasiticsLevel::kEstimate) {
            continue;
          }
          const analysis::SceneResult* extracted = nullptr;
          for (const analysis::SceneResult& candidate : results) {
            if (candidate.scenario.parasitics ==
                    db::ParasiticsLevel::kExtracted &&
                candidate.scenario.mode == estimate.scenario.mode &&
                candidate.scenario.corner ==
                    estimate.scenario.corner) {
              extracted = &candidate;
              break;
            }
          }
          if (extracted == nullptr) continue;
          const auto est_slack =
              estimate.metrics.find("worst_slack_ns");
          const auto est_hold =
              estimate.metrics.find("worst_hold_slack_ns");
          const auto ext_slack =
              extracted->metrics.find("worst_slack_ns");
          const auto ext_hold =
              extracted->metrics.find("worst_hold_slack_ns");
          if (est_slack == estimate.metrics.end() ||
              est_hold == estimate.metrics.end() ||
              ext_slack == extracted->metrics.end() ||
              ext_hold == extracted->metrics.end()) {
            continue;
          }
          payload += "\ncompare mode=" + estimate.scenario.mode +
                     " corner=" + estimate.scenario.corner +
                     " estimate_scene=" + estimate.scenario.name +
                     " extracted_scene=" + extracted->scenario.name +
                     " estimated_worst_slack_ns=" +
                     FormatNumber(est_slack->second.value) +
                     " extracted_worst_slack_ns=" +
                     FormatNumber(ext_slack->second.value) +
                     " estimated_worst_hold_slack_ns=" +
                     FormatNumber(est_hold->second.value) +
                     " extracted_worst_hold_slack_ns=" +
                     FormatNumber(ext_hold->second.value);
        }
        return CommandResult::Ok(payload);
      });

  // ---- finish_summary (full-flow GUI unit F8) ----------------
  // The structured finish query the GUI's Signoff tab and
  // GDS canvas read: the session finish record alone, the
  // finish payload's four values under a finish lead word.
  // It is a query, not a report: it runs no engine, writes
  // no file, and changes no session state. Like
  // extract_summary, the query reads only the record, so it
  // does not require the database; with an empty record it
  // fails fast, mirroring route_summary's posture.
  add("finish_summary", "finish_summary",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "finish_summary")) {
          return *bad;
        }
        if (!ctx.finish.finished) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no finish: eos::finish first");
        }
        const CommandContext::FinishSession& record = ctx.finish;
        return CommandResult::Ok(
            "finish fillers=" + std::to_string(record.filler_count) +
            " grid_shapes=" +
            std::to_string(record.grid_shape_count) +
            " metal_fills=" +
            std::to_string(record.metal_fill_count) +
            " pdn=" +
            std::string(record.with_pdn ? "true" : "false"));
      });

  // ---- eco_summary (full-flow GUI unit F9) -------------------
  // The structured ECO query the GUI's Timing tab reads: the
  // session ECO record alone, the completed close_timing run's
  // outcome in the grammar of section 3.2 of the F9 design. It
  // is a query, not a report: it runs no engine, writes no
  // file, and changes no session state. Like finish_summary,
  // the query reads only the record, so it does not require
  // the database; with an empty record it fails fast,
  // mirroring the family's fail-fast wording.
  add("eco_summary", "eco_summary",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "eco_summary")) {
          return *bad;
        }
        if (!ctx.eco.ran) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no timing closure: eos::close_timing first");
        }
        const CommandContext::EcoSession& record = ctx.eco;
        const auto value = [](const std::optional<double>& metric) {
          return metric.has_value() ? FormatNumber(*metric)
                                    : std::string("none");
        };
        std::string payload =
            "eco closed=" + std::string(record.closed ? "1" : "0") +
            " iterations=" + std::to_string(record.steps.size()) +
            " candidates_tried=" +
            std::to_string(record.candidates_tried) +
            " candidates_rejected=" +
            std::to_string(record.candidates_rejected) +
            " candidates_skipped_stale=" +
            std::to_string(record.candidates_skipped_stale) +
            " candidates_skipped_memory=" +
            std::to_string(record.candidates_skipped_memory) +
            " max_iterations=" +
            std::to_string(record.max_iterations);
        for (const CommandContext::EcoSession::SceneLine& scene :
             record.scenes) {
          payload += "\nscene name=" + scene.name +
                     " initial_worst_slack_ns=" +
                     value(scene.initial_worst_slack_ns) +
                     " initial_worst_hold_slack_ns=" +
                     value(scene.initial_worst_hold_slack_ns) +
                     " worst_slack_ns=" + value(scene.worst_slack_ns) +
                     " total_negative_slack_ns=" +
                     value(scene.total_negative_slack_ns) +
                     " worst_hold_slack_ns=" +
                     value(scene.worst_hold_slack_ns) +
                     " total_negative_hold_slack_ns=" +
                     value(scene.total_negative_hold_slack_ns);
        }
        for (const std::string& step : record.steps) {
          payload += "\nstep " + step;
        }
        payload += "\nstop_reason " + record.stop_reason;
        payload += "\nnote " + record.parasitics_note;
        return CommandResult::Ok(payload);
      });

  // ---- gds_summary (full-flow GUI unit F8) -------------------
  // The structured GDS query the GUI's GDS canvas reads:
  // the session GDS record plus the recorded file, read
  // through the GDS reader at query time and flattened one
  // level (the only depth the writer's files have). The
  // header reports the record's own values, never a
  // recomputed claim about the live design; the structure
  // lines then recount the file, and a file whose recount
  // disagrees with the record (replaced outside the
  // session) fails the query instead of rendering as the
  // recorded export. A file that cannot be read at all
  // fails naming the path: never a header-only success.
  // The session technology is read only to name layers
  // (the writer's GdsLayer rule inverted); geometry never
  // depends on it.
  add("gds_summary", "gds_summary",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "gds_summary")) {
          return *bad;
        }
        if (!ctx.gds.written) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no gds: eos::write_gds first");
        }
        const CommandContext::GdsSession& record = ctx.gds;
        const foundation::Result<io::GdsLibrary> read =
            io::ReadGdsFile(record.path);
        if (!read.ok()) {
          return CommandResult::Fail(
              Diag::kInvalidState,
              "cannot read GDS file " + record.path + ": " +
                  read.status().message());
        }
        const io::GdsLibrary& library = read.value();
        if (static_cast<long long>(library.structures.size()) !=
            record.structure_count) {
          return CommandResult::Fail(
              Diag::kInvalidState,
              "GDS file " + record.path +
                  " no longer matches the export record: it "
                  "holds " +
                  std::to_string(library.structures.size()) +
                  " structures, the record says " +
                  std::to_string(record.structure_count));
        }
        // Structure lookup by name, and the set of names any
        // SREF references: an unreferenced structure is a
        // top. The writer's files have exactly one; the
        // first top in file order is the flattened one.
        std::map<std::string, const io::GdsStructure*> by_name;
        std::set<std::string> referenced;
        for (const io::GdsStructure& structure :
             library.structures) {
          by_name[structure.name] = &structure;
          for (const io::GdsSref& sref : structure.srefs) {
            referenced.insert(sref.target);
          }
        }
        const io::GdsStructure* top = nullptr;
        for (const io::GdsStructure& structure :
             library.structures) {
          if (referenced.find(structure.name) ==
              referenced.end()) {
            top = &structure;
            break;
          }
        }
        if (top == nullptr) {
          return CommandResult::Fail(
              Diag::kInvalidState,
              "GDS file " + record.path +
                  " no longer matches the export record: it "
                  "has no top structure");
        }
        if (static_cast<long long>(top->srefs.size()) !=
            record.instance_count) {
          return CommandResult::Fail(
              Diag::kInvalidState,
              "GDS file " + record.path +
                  " no longer matches the export record: its "
                  "top structure holds " +
                  std::to_string(top->srefs.size()) +
                  " SREFs, the record says " +
                  std::to_string(record.instance_count) +
                  " instances");
        }
        // Layer naming: the writer's GdsLayer rule inverted
        // against the session technology (the layer whose
        // number equals the GDS number, else the layer at
        // that 1-based position), or "-" when the session
        // holds no technology or no such layer.
        std::map<int, std::string> name_by_number;
        std::map<int, std::string> name_by_position;
        if (ctx.timing.odb.has_value() &&
            ctx.timing.odb->RawDatabase() != nullptr &&
            ctx.timing.odb->RawDatabase()->getTech() != nullptr) {
          odb::dbTech* tech =
              ctx.timing.odb->RawDatabase()->getTech();
          int position = 0;
          for (odb::dbTechLayer* layer : tech->getLayers()) {
            ++position;
            name_by_position[position] = layer->getName();
            const int number = layer->getNumber();
            if (number > 0 &&
                name_by_number.find(number) ==
                    name_by_number.end()) {
              name_by_number[number] = layer->getName();
            }
          }
        }
        const auto layer_name = [&name_by_number,
                                 &name_by_position](int number) {
          const auto by_number = name_by_number.find(number);
          if (by_number != name_by_number.end()) {
            return by_number->second;
          }
          const auto by_position = name_by_position.find(number);
          if (by_position != name_by_position.end()) {
            return by_position->second;
          }
          return std::string("-");
        };
        // The per-(layer, datatype) census over the whole
        // file, in ascending order (std::map iteration).
        std::map<std::pair<int, int>,
                 std::pair<long long, long long>>
            census;
        for (const io::GdsStructure& structure :
             library.structures) {
          for (const io::GdsBoundary& boundary :
               structure.boundaries) {
            census[{boundary.layer, boundary.datatype}].first++;
          }
          for (const io::GdsPath& path : structure.paths) {
            census[{path.layer, path.datatype}].second++;
          }
        }
        const double dbu_per_micron =
            library.dbu_in_user_units > 0.0
                ? 1.0 / library.dbu_in_user_units
                : 0.0;
        std::string payload =
            "gds path=" + record.path +
            " size=" + std::to_string(record.size_bytes) +
            " instances=" +
            std::to_string(record.instance_count) +
            " structures=" +
            std::to_string(record.structure_count) +
            " library=" + library.name +
            " dbu_per_micron=" + FormatNumber(dbu_per_micron);
        for (const io::GdsStructure& structure :
             library.structures) {
          payload += "\nstructure name=" + structure.name +
                     " top=" +
                     (referenced.find(structure.name) ==
                              referenced.end()
                          ? "1"
                          : "0") +
                     " boundaries=" +
                     std::to_string(structure.boundaries.size()) +
                     " paths=" +
                     std::to_string(structure.paths.size()) +
                     " srefs=" +
                     std::to_string(structure.srefs.size());
        }
        for (const auto& entry : census) {
          payload += "\nlayer gds=" +
                     std::to_string(entry.first.first) +
                     " name=" + layer_name(entry.first.first) +
                     " datatype=" +
                     std::to_string(entry.first.second) +
                     " boundaries=" +
                     std::to_string(entry.second.first) +
                     " paths=" + std::to_string(entry.second.second);
        }
        // The flattened geometry: the top's own boundaries
        // first, then one transformed copy of each target's
        // boundaries per SREF, in SREF order; then the top's
        // own paths. (The reader's model groups a structure's
        // elements by kind, so the cross-kind element order
        // of the file is not preserved; within each kind the
        // order is the file's.) A point transforms as the
        // stream format defines: reflect about the x-axis,
        // then rotate, then translate. Rotation is exact
        // integer math for multiples of 90 degrees; an SREF
        // at another angle is not flattened (its boundaries
        // are not emitted) but still appears as an sref line
        // below, so the census stays complete.
        const auto flattenable = [](const io::GdsSref& sref) {
          if (!sref.has_angle) return true;
          const double quarter = sref.angle_deg / 90.0;
          return std::fabs(quarter - std::round(quarter)) < 1e-9;
        };
        const auto transform = [](const io::GdsSref& sref,
                                  io::GdsPoint point) {
          long long x = point.x;
          long long y = point.y;
          if (sref.reflect) y = -y;
          if (sref.has_angle) {
            long long turns = static_cast<long long>(
                std::llround(sref.angle_deg / 90.0));
            turns = ((turns % 4) + 4) % 4;
            for (long long i = 0; i < turns; ++i) {
              const long long next_x = -y;
              y = x;
              x = next_x;
            }
          }
          return io::GdsPoint{static_cast<int>(x + sref.x),
                              static_cast<int>(y + sref.y)};
        };
        const auto points_text =
            [](const std::vector<io::GdsPoint>& points) {
              std::string text;
              for (std::size_t i = 0; i < points.size(); ++i) {
                if (i > 0) text += ",";
                text += std::to_string(points[i].x) + "," +
                        std::to_string(points[i].y);
              }
              return text;
            };
        const auto boundary_line =
            [&layer_name, &points_text](
                const std::string& structure,
                const io::GdsBoundary& boundary,
                const std::vector<io::GdsPoint>& points) {
              return "\nboundary structure=" + structure +
                     " layer=" + layer_name(boundary.layer) +
                     " gds_layer=" +
                     std::to_string(boundary.layer) +
                     " datatype=" +
                     std::to_string(boundary.datatype) +
                     " points=" + points_text(points);
            };
        for (const io::GdsBoundary& boundary : top->boundaries) {
          payload += boundary_line(top->name, boundary,
                                   boundary.points);
        }
        for (const io::GdsSref& sref : top->srefs) {
          if (!flattenable(sref)) continue;
          const auto target = by_name.find(sref.target);
          if (target == by_name.end()) continue;
          for (const io::GdsBoundary& boundary :
               target->second->boundaries) {
            std::vector<io::GdsPoint> points;
            for (const io::GdsPoint& point : boundary.points) {
              points.push_back(transform(sref, point));
            }
            payload += boundary_line(target->second->name,
                                     boundary, points);
          }
        }
        for (const io::GdsPath& path : top->paths) {
          payload += "\npath structure=" + top->name +
                     " layer=" + layer_name(path.layer) +
                     " gds_layer=" + std::to_string(path.layer) +
                     " datatype=" + std::to_string(path.datatype) +
                     " width=" +
                     (path.has_width ? std::to_string(path.width)
                                     : std::string("none")) +
                     " points=" + points_text(path.points);
        }
        for (const io::GdsSref& sref : top->srefs) {
          payload += "\nsref structure=" + top->name +
                     " target=" + sref.target +
                     " x=" + std::to_string(sref.x) +
                     " y=" + std::to_string(sref.y) +
                     " reflect=" +
                     std::string(sref.reflect ? "1" : "0") +
                     " angle=" +
                     (sref.has_angle
                          ? FormatNumber(sref.angle_deg)
                          : std::string("none"));
        }
        return CommandResult::Ok(payload);
      });

  add("finish", "finish [-pdn] [-fill_config <path>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        // Argument shape first, mirroring extract_parasitics: -pdn
        // is a bare flag, -fill_config takes one value, duplicates
        // and unknown options fail here, before any session state
        // is touched, so the registry-level tests can exercise
        // them on an empty context.
        pd::FinishOptions options;
        bool pdn_seen = false;
        bool fill_config_seen = false;
        for (size_t i = 0; i < args.size(); ++i) {
          const std::string& flag = args[i];
          if (flag == "-pdn") {
            if (pdn_seen) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -pdn given twice");
            }
            pdn_seen = true;
            options.with_pdn = true;
            continue;
          }
          if (flag == "-fill_config") {
            if (fill_config_seen) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -fill_config given twice");
            }
            if (i + 1 >= args.size()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -fill_config needs a value");
            }
            fill_config_seen = true;
            options.fill_config_path = args[++i];
            continue;
          }
          if (!flag.empty() && flag[0] == '-') {
            return CommandResult::Fail(Diag::kInvalidArgument,
                                       "unknown finish option: " + flag);
          }
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "usage: eos::finish [-pdn] [-fill_config <path>]");
        }
        if (!ctx.timing.odb.has_value() ||
            ctx.timing.odb->RawDatabase() == nullptr ||
            ctx.timing.odb->RawDatabase()->getTech() == nullptr) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no technology data loaded: eos::import_odb first");
        }
        if (auto bad = NeedTopBlock(ctx)) return *bad;
        pd::FinishReport report;
        const foundation::Status status = pd::RunFinish(
            ctx.timing.odb->RawDatabase(), options, &report);
        if (!status.ok()) return FromStatus(status);
        // F8: the finish record takes the successful run's
        // report, field for field, replacing any earlier
        // record. A failed run above leaves the record
        // untouched.
        ctx.finish.finished = true;
        ctx.finish.filler_count = report.filler_count;
        ctx.finish.grid_shape_count = report.grid_shape_count;
        ctx.finish.metal_fill_count = report.metal_fill_count;
        ctx.finish.with_pdn = report.with_pdn;
        return CommandResult::Ok(
            "fillers=" + std::to_string(report.filler_count) +
            " grid_shapes=" + std::to_string(report.grid_shape_count) +
            " metal_fills=" + std::to_string(report.metal_fill_count) +
            " pdn=" + std::string(report.with_pdn ? "true" : "false"));
      });

  add("write_gds", "write_gds <path>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        // Exactly one positional, mirroring extract_parasitics:
        // unknown options, a second positional, and a missing path
        // fail here, before any session state is touched.
        std::string path;
        for (const std::string& flag : args) {
          if (!flag.empty() && flag[0] == '-') {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "unknown write_gds option: " + flag);
          }
          if (!path.empty()) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "usage: eos::write_gds <path>");
          }
          path = flag;
        }
        if (path.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument, "usage: eos::write_gds <path>");
        }
        if (!ctx.timing.odb.has_value() ||
            ctx.timing.odb->RawDatabase() == nullptr ||
            ctx.timing.odb->RawDatabase()->getTech() == nullptr) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no technology data loaded: eos::import_odb first");
        }
        if (auto bad = NeedTopBlock(ctx)) return *bad;
        pd::WriteGdsOptions options;
        options.path = path;
        pd::WriteGdsReport report;
        const foundation::Status status = pd::WriteGds(
            ctx.timing.odb->RawDatabase(), options, &report);
        if (!status.ok()) return FromStatus(status);
        // F8: the GDS record takes the successful export's
        // report, field for field, replacing any earlier
        // record (including one naming a different path).
        // A failed export above leaves the record untouched.
        ctx.gds.written = true;
        ctx.gds.path = report.path;
        ctx.gds.size_bytes = report.size_bytes;
        ctx.gds.instance_count = report.instance_count;
        ctx.gds.structure_count = report.structure_count;
        return CommandResult::Ok(
            "gds=" + report.path +
            " size=" + std::to_string(report.size_bytes) +
            " instances=" + std::to_string(report.instance_count) +
            " structures=" + std::to_string(report.structure_count));
      });

  add("read_liberty", "read_liberty <corner> <path>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad =
                ExpectCount(args, 2, "read_liberty <corner> <path>")) {
          return *bad;
        }
        if (auto bad = CheckReadable(args[1])) return *bad;
        ctx.timing.liberty_by_corner[args[0]] = args[1];
        return CommandResult::Ok("corner=" + args[0] +
                                 " liberty=" + args[1]);
      });

  add("read_filelist",
      "read_filelist <path> <top> [-I <dir>...] [-D <define>...]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        // The plan's Section 1b signature shows only the list
        // path and the flags; the top is positional here,
        // mirroring read_verilog, because elaborate needs a top
        // and the S4 acceptance (reproduce a single-file
        // elaboration exactly) is unstatable without one. A top
        // is never inferred from the list: inferring it would
        // make two lists with the same entries but different
        // intended tops elaborate differently by accident.
        if (args.size() < 2) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "usage: eos::read_filelist <path> <top> "
              "[-I <dir>...] [-D <define>...]");
        }
        const std::string& list_path = args[0];
        const std::string& top = args[1];
        std::vector<std::string> include_dirs;
        std::vector<std::string> defines;
        for (std::size_t i = 2; i < args.size(); ++i) {
          const std::string& arg = args[i];
          std::string flag;
          if (arg == "-I" || arg == "-D") {
            flag = arg;
            if (i + 1 >= args.size()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option " + arg + " needs a value");
            }
            if (arg == "-I") {
              include_dirs.push_back(args[++i]);
            } else {
              defines.push_back(args[++i]);
            }
          } else if (arg.size() > 2 && arg.compare(0, 2, "-I") == 0) {
            flag = "-I";
            include_dirs.push_back(arg.substr(2));
          } else if (arg.size() > 2 && arg.compare(0, 2, "-D") == 0) {
            flag = "-D";
            defines.push_back(arg.substr(2));
          } else {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "unknown read_filelist option: " + arg);
          }
          // -I and -D repeat by design (a list takes several
          // of each), so there is no duplicate-option rejection
          // for them, unlike synth_generic's single -script.
          // An empty value is a rejection, not a silent skip,
          // and so is a value the engine could not safely
          // carry in a pass command string.
          const std::string& value =
              flag == "-I" ? include_dirs.back() : defines.back();
          if (value.empty()) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "option " + flag + " needs a non-empty value");
          }
          if (flag == "-I" && !IsFilelistCommandToken(value)) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "invalid read_filelist include directory: " + value);
          }
          if (flag == "-D" && !IsFilelistDefine(value)) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "invalid read_filelist define: " + value);
          }
        }
        if (auto bad = CheckReadable(list_path)) return *bad;
        std::vector<FilelistEntry> entries;
        const std::string list_error =
            ReadFilelistEntries(list_path, &entries);
        if (!list_error.empty()) {
          return CommandResult::Fail(Diag::kIoError, list_error);
        }
        if (entries.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "file list '" + list_path + "' names no source files");
        }
        // Fail fast, before Yosys is touched: every entry must
        // read, and the failure names the list and the entry
        // as written, not just the resolved path.
        std::vector<std::string> files;
        for (const FilelistEntry& entry : entries) {
          if (auto bad = CheckReadable(entry.resolved)) {
            return CommandResult::Fail(
                Diag::kIoError,
                "file list '" + list_path + "' entry '" +
                    entry.as_written + "' cannot be read: " +
                    entry.resolved);
          }
          files.push_back(entry.resolved);
        }
        synth::YosysEngine engine;
        const foundation::Result<synth::YosysDesignSummary> parsed =
            engine.ParseVerilogFiles(files, include_dirs, defines);
        if (!parsed.ok()) {
          // Every failure that reaches this point touched the
          // engine (bad flags were rejected above, before any
          // engine ran): a failed parse replaces the live
          // design or leaves it partial, so the session no
          // longer holds the design it claims: clear it, the
          // same rationale as a failed elaboration.
          ctx.synth = CommandContext::SynthSession();
          AppendEngineLog(ctx);
          return FromStatus(parsed.status());
        }
        std::string modules;
        bool found = false;
        for (const synth::YosysModuleSummary& module :
             parsed.value().modules) {
          if (!modules.empty()) modules += ",";
          modules += module.name;
          if (module.name == top) found = true;
        }
        if (!found) {
          // The parse replaced the live design, so the old
          // session's claim is stale even though the parse
          // itself succeeded: clear it and record nothing.
          ctx.synth = CommandContext::SynthSession();
          AppendEngineLog(ctx);
          return CommandResult::Fail(
              Diag::kNotFound,
              "top module '" + top + "' not found in file list " +
                  list_path + " (modules: " + modules + ")");
        }
        ctx.synth = CommandContext::SynthSession();
        ctx.synth.parsed = true;
        ctx.synth.top_cell = top;
        ctx.synth.filelist_path = list_path;
        ctx.synth.filelist_files = files;
        std::string entries_text;
        for (const FilelistEntry& entry : entries) {
          if (!entries_text.empty()) entries_text += ",";
          entries_text += entry.as_written;
        }
        std::string includes_text;
        for (const std::string& dir : include_dirs) {
          if (!includes_text.empty()) includes_text += ",";
          includes_text += dir;
        }
        std::string defines_text;
        for (const std::string& define : defines) {
          if (!defines_text.empty()) defines_text += ",";
          defines_text += define;
        }
        AppendEngineLog(ctx);
        return CommandResult::Ok("filelist=" + list_path +
                                 " files=" +
                                 std::to_string(entries.size()) +
                                 " entries=" + entries_text +
                                 " top=" + top +
                                 " modules=" + modules +
                                 " includes=" + includes_text +
                                 " defines=" + defines_text);
      });

  add("read_verilog", "read_verilog <path> <top>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad =
                ExpectCount(args, 2, "read_verilog <path> <top>")) {
          return *bad;
        }
        if (auto bad = CheckReadable(args[0])) return *bad;
        // Changed semantics in synthesis unit S1: the file is
        // really parsed by the Yosys front end, not only
        // recorded. The path and top are still recorded for the
        // timing commands, which read the file themselves, so
        // run_timing and report_timing are unchanged. A file the
        // front end rejects at command level, or a top that is
        // not among the parsed modules, records nothing.
        // A malformed file is the documented exception: Yosys
        // aborts the calling process with exit 1, exactly as the
        // yosys executable does; it is not a command result.
        synth::YosysEngine engine;
        const foundation::Result<synth::YosysDesignSummary> parsed =
            engine.ParseVerilog(args[0]);
        if (!parsed.ok()) {
          AppendEngineLog(ctx);
          return FromStatus(parsed.status());
        }
        std::string modules;
        bool found = false;
        for (const synth::YosysModuleSummary& module :
             parsed.value().modules) {
          if (!modules.empty()) modules += ",";
          modules += module.name;
          if (module.name == args[1]) found = true;
        }
        if (!found) {
          AppendEngineLog(ctx);
          return CommandResult::Fail(
              Diag::kNotFound,
              "top module '" + args[1] + "' not found in " + args[0] +
                  " (modules: " + modules + ")");
        }
        ctx.timing.verilog_path = args[0];
        ctx.timing.top_cell = args[1];
        ctx.synth = CommandContext::SynthSession();
        ctx.synth.parsed = true;
        ctx.synth.verilog_path = args[0];
        ctx.synth.top_cell = args[1];
        AppendEngineLog(ctx);
        return CommandResult::Ok("verilog=" + args[0] + " top=" + args[1] +
                                 " modules=" + modules);
      });

  add("elaborate", "elaborate",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "elaborate")) return *bad;
        if (!ctx.synth.parsed) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no parsed design: eos::read_verilog first");
        }
        synth::YosysEngine engine;
        const foundation::Result<synth::YosysNetlistStats> stats =
            engine.Elaborate(ctx.synth.top_cell);
        if (!stats.ok()) {
          // A failed elaboration may have mutated the live
          // design, so the session no longer holds the parsed
          // design it claims: clear the synth state and let the
          // caller re-run read_verilog. The timing recording is
          // untouched; it names a file, not the live design.
          ctx.synth = CommandContext::SynthSession();
          AppendEngineLog(ctx);
          return FromStatusContext(stats.status(), "elaborate: ",
                                   kSynthClearedRecovery);
        }
        ctx.synth.elaborated = true;
        ctx.synth.elaborated_cells = stats.value().cell_count;
        ctx.synth.elaborated_wires = stats.value().wire_count;
        ctx.synth.elaborated_depth = stats.value().logic_depth;
        ctx.synth.generic_optimized = false;
        ctx.synth.generic_script.clear();
        ctx.synth.generic_verilog.clear();
        AppendEngineLog(ctx);
        return CommandResult::Ok(SynthStatsText(stats.value()));
      });

  // Reports the live elaborated design's hierarchy for the session
  // top, as the hierarchy browser (GUI unit U2) consumes it. The
  // command is read-only: it runs no pass and changes no session
  // state, so it is safe to call on every browser refresh. It
  // fails fast when no elaborated design exists, mirroring
  // elaborate's own precondition style.
  add("synth_hierarchy", "synth_hierarchy",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "synth_hierarchy")) {
          return *bad;
        }
        if (!ctx.synth.elaborated) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no elaborated design: eos::elaborate first");
        }
        synth::YosysEngine engine;
        const foundation::Result<synth::YosysEngine::HierarchyNode>
            hierarchy = engine.Hierarchy(ctx.synth.top_cell);
        if (!hierarchy.ok()) {
          return FromStatus(hierarchy.status());
        }
        return CommandResult::Ok(HierarchyText(hierarchy.value()));
      });

  // Reports the design's source collateral for the code editor
  // (GUI refactor U3): one line per file the session's filelist
  // named, with its kind and the modules it declares, plus the
  // filelist itself and the SDC when read_sdc ran. Read-only
  // like synth_hierarchy: it runs no pass and changes no
  // session state, so it is safe to call on every editor
  // refresh, and it works after read_filelist alone (no
  // elaborate, no synth chain). It fails fast when no filelist
  // was loaded or the argument count is wrong; a single
  // unreadable file is listed with no modules (fail soft per
  // file) rather than failing the whole payload.
  add("synth_files", "synth_files",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "synth_files")) {
          return *bad;
        }
        if (ctx.synth.filelist_path.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no file list: eos::read_filelist first");
        }
        return CommandResult::Ok(SynthFilesText(ctx));
      });

  // Reports one module's block diagram for the live elaborated
  // design, as the block diagram widget (GUI unit U3) consumes
  // it. Read-only like synth_hierarchy: it runs no pass and
  // changes no session state. It fails fast when no elaborated
  // design exists, when the argument count is wrong, or when
  // the module is not a plain identifier or not in the live
  // design.
  add("synth_blocks", "synth_blocks <module>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 1, "synth_blocks <module>")) {
          return *bad;
        }
        if (!ctx.synth.elaborated) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no elaborated design: eos::elaborate first");
        }
        synth::YosysEngine engine;
        const foundation::Result<synth::YosysEngine::BlockDiagramData>
            diagram = engine.BlockDiagram(args[0]);
        if (!diagram.ok()) {
          return FromStatus(diagram.status());
        }
        return CommandResult::Ok(
            BlockDiagramText(diagram.value(), ctx.project.constraints));
      });

  // Reports one module's gate-level schematic for the live
  // elaborated design, as the schematic widget (GUI unit U4)
  // consumes it. Read-only like synth_hierarchy and
  // synth_blocks: it runs no pass and changes no session state.
  // It fails fast when no elaborated design exists, when the
  // argument count is wrong, or when the module is not a plain
  // identifier or not in the live design. The schematic reads
  // the elaborated design, not the post-generic netlist:
  // synth_generic replaces the live design with a flattened
  // optimized netlist, so a nested leaf module no longer
  // exists to query after it runs.
  add("synth_schematic", "synth_schematic <module>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 1, "synth_schematic <module>")) {
          return *bad;
        }
        if (!ctx.synth.elaborated) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no elaborated design: eos::elaborate first");
        }
        synth::YosysEngine engine;
        const foundation::Result<synth::YosysEngine::SchematicData>
            schematic = engine.Schematic(args[0]);
        if (!schematic.ok()) {
          return FromStatus(schematic.status());
        }
        return CommandResult::Ok(SchematicText(schematic.value()));
      });

  // Reports the live design's netlist stats for the session's
  // top module, as the right panels (GUI unit U5) consume them.
  // Read-only like synth_hierarchy: it runs no pass and
  // changes no session state. It fails fast when no elaborated
  // design exists or when the argument count is wrong. After
  // synth_generic the live design is the generic netlist, so
  // the stats describe the generic result; before it runs they
  // describe the elaborated design.
  add("synth_stats", "synth_stats",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "synth_stats")) {
          return *bad;
        }
        if (!ctx.synth.elaborated) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no elaborated design: eos::elaborate first");
        }
        synth::YosysEngine engine;
        const foundation::Result<synth::YosysNetlistStats> stats =
            engine.Stats(ctx.synth.top_cell);
        if (!stats.ok()) {
          return FromStatus(stats.status());
        }
        return CommandResult::Ok(StatsText(stats.value()));
      });

  // Reports the live design's elaboration issues for the
  // session's top module, as the GUI issues panel (panel
  // rework) consumes it. Read-only like synth_hierarchy: it
  // runs the check pass, which only reads the design, and
  // changes no session state. It fails fast when no elaborated
  // design exists. The payload names the netlist the issues
  // describe: after synth_generic the live design is the
  // generic netlist, so the issues describe that, not the
  // elaborated one. The check pass's own log lines reach the
  // engine-log drain like any other engine output, so the log
  // window shows the raw check lines alongside the issues.
  add("synth_issues", "synth_issues",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "synth_issues")) {
          return *bad;
        }
        if (!ctx.synth.elaborated) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no elaborated design: eos::elaborate first");
        }
        synth::YosysEngine engine;
        const foundation::Result<
            std::vector<synth::YosysEngine::YosysIssue>>
            issues = engine.Issues(ctx.synth.top_cell);
        AppendEngineLog(ctx);
        if (!issues.ok()) {
          return FromStatus(issues.status());
        }
        return CommandResult::Ok(IssuesText(
            issues.value(),
            ctx.synth.generic_optimized ? "generic" : "elaborated"));
      });

  // Reports the mapped synthesis record for the session, as the
  // GUI Synthesis view (full-flow GUI unit F1) consumes it.
  // Read-only like synth_stats: it runs no pass and changes no
  // session state. It fails fast when no mapped design exists,
  // so the view is present only once synth_map ran; the loop
  // and equivalence sections report their placeholders until
  // synth_opt and check_equivalence run. No text is scraped
  // anywhere here: every number comes from the session record
  // the commands already maintain.
  add("synth_summary", "synth_summary",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "synth_summary")) {
          return *bad;
        }
        if (!ctx.synth.mapped) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no mapped design: eos::synth_map first");
        }
        return CommandResult::Ok(SynthSummaryText(ctx.synth));
      });

  add("synth_generic", "synth_generic [-script <name>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        std::string script = "default";
        bool script_seen = false;
        for (std::size_t i = 0; i < args.size(); ++i) {
          if (args[i] != "-script") {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "unknown synth_generic option: " + args[i]);
          }
          if (i + 1 >= args.size()) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "option -script needs a value");
          }
          if (script_seen) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "option -script given twice");
          }
          script_seen = true;
          script = args[++i];
        }
        if (script != "default" && script != "balance" &&
            script != "rewrite" && script != "none") {
          return CommandResult::Fail(
              Diag::kNotFound,
              "unknown generic script: " + script);
        }
        if (!ctx.synth.parsed || !ctx.synth.elaborated) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no elaborated design: eos::elaborate first");
        }
        const int elaborated_cells = ctx.synth.elaborated_cells;
        const int elaborated_wires = ctx.synth.elaborated_wires;
        const int elaborated_depth = ctx.synth.elaborated_depth;
        const std::string bridge = SynthTempPath("bridge", ".blif");
        const std::string optimized = SynthTempPath("generic", ".v");
        // The bridge runs Yosys first, then ABC, then Yosys
        // again, each engine constructed and released in turn:
        // both engines guard a process singleton, so they must
        // never be alive at the same time. The Yosys design is
        // mutated by aigmap before ABC runs, so any failure
        // after that point clears the synth state: the live
        // design is no longer the elaborated one, and the
        // recovery is read_verilog followed by elaborate. The
        // bridge is BLIF, not Verilog: see WriteBlif for why
        // ABC cannot read Yosys's sequential Verilog form.
        const auto fail_after_mutation =
            [&ctx](const foundation::Status& status) {
              AppendEngineLog(ctx);
              ctx.synth = CommandContext::SynthSession();
              return FromStatusContext(status, "synth_generic: ",
                                       kSynthClearedRecovery);
            };
        // Dispatch on the design-wide sequential count of the
        // elaborated design: sequential cells live in leaf
        // modules, so the top module's own count would miss
        // them. A sequential design takes the in-process
        // `abc -dff` path; a combinational design keeps the
        // existing BLIF bridge untouched. The pre-gate runs
        // before any mutation: the -dff pass no-ops silently
        // on a design with no builtin flop, so an unresolved
        // reference must fail here, naming the missing module,
        // rather than report a success it did not earn. A
        // combinational design with an unresolved reference
        // keeps the bridge's own failure: ABC has no model for
        // the opaque cell, so synth_generic still fails with
        // "Cannot find the model for subcircuit ...".
        int sequential_cells = 0;
        {
          synth::YosysEngine yosys;
          const foundation::Result<synth::YosysEngine::YosysDesignTotals> totals =
              yosys.DesignTotals();
          if (!totals.ok())
            return FromStatusContext(totals.status(), "synth_generic: ");
          sequential_cells = totals.value().sequential_cells;
          if (sequential_cells > 0) {
            const foundation::Result<
                std::vector<synth::YosysEngine::YosysIssue>>
                issues = yosys.Issues(ctx.synth.top_cell);
            if (!issues.ok())
              return FromStatusContext(issues.status(), "synth_generic: ");
            for (const synth::YosysEngine::YosysIssue& issue :
                 issues.value()) {
              if (issue.code == "unresolved_reference") {
                return CommandResult::Fail(
                    Diag::kInvalidConfiguration,
                    "elaboration issue: " + issue.message);
              }
            }
          }
        }
        int generic_before_and = 0;
        int generic_before_levels = 0;
        int generic_after_and = 0;
        int generic_after_levels = 0;
        {
          synth::YosysEngine yosys;
          const foundation::Status mapped = yosys.AigMap();
          if (!mapped.ok()) return fail_after_mutation(mapped);
          if (sequential_cells == 0) {
            const foundation::Status written =
                yosys.WriteBlif(bridge, ctx.synth.top_cell);
            if (!written.ok()) return fail_after_mutation(written);
          } else {
            // The before/after numbers come from the live
            // design's cell counts, not ABC print_stats: the
            // -dff pass leaves the optimized design in the
            // session, so the counts are read before and after
            // it runs.
            const foundation::Result<synth::YosysEngine::YosysDesignTotals> before =
                yosys.DesignTotals();
            if (!before.ok()) return fail_after_mutation(before.status());
            generic_before_and = before.value().cell_count;
            generic_before_levels = before.value().logic_depth;
          }
        }
        if (sequential_cells == 0) {
          synth::AbcGenericResult generic;
          {
            synth::AbcEngine abc;
            const foundation::Result<synth::AbcGenericResult> result =
                abc.OptimizeGeneric(bridge, script, optimized);
            std::error_code ec;
            std::filesystem::remove(bridge, ec);
            if (!result.ok()) return fail_after_mutation(result.status());
            generic = result.value();
          }
          generic_before_and = generic.before.and_count;
          generic_before_levels = generic.before.levels;
          generic_after_and = generic.after.and_count;
          generic_after_levels = generic.after.levels;
        } else {
          // The sequential path drives ABC in process through
          // the upstream `abc -dff` pass (YosysEngine::AbcDff):
          // the pass extracts the flip-flops, runs ABC on the
          // combinational remainder, and re-attaches clock and
          // reset, so the optimized design stays sequential and
          // WriteVerilog writes it out directly. No AbcEngine
          // is alive while the pass runs: Abc_RealMain stops
          // the global ABC frame at the end.
          synth::YosysEngine yosys;
          const foundation::Status dff = yosys.AbcDff(script);
          if (!dff.ok()) return fail_after_mutation(dff);
          const foundation::Result<synth::YosysEngine::YosysDesignTotals> after =
              yosys.DesignTotals();
          if (!after.ok()) return fail_after_mutation(after.status());
          generic_after_and = after.value().cell_count;
          generic_after_levels = after.value().logic_depth;
          const foundation::Status written =
              yosys.WriteVerilog(optimized);
          if (!written.ok()) return fail_after_mutation(written);
        }
        synth::YosysNetlistStats post;
        {
          synth::YosysEngine yosys;
          const foundation::Result<synth::YosysDesignSummary> parsed =
              yosys.ParseVerilog(optimized);
          if (!parsed.ok()) return fail_after_mutation(parsed.status());
          bool found = false;
          for (const synth::YosysModuleSummary& module :
               parsed.value().modules) {
            if (module.name == ctx.synth.top_cell) found = true;
          }
          if (!found) {
            return fail_after_mutation(foundation::Status::Error(
                foundation::ErrorCode::kInvalidArgument,
                "optimized netlist has no top module: " +
                    ctx.synth.top_cell));
          }
          const foundation::Result<synth::YosysNetlistStats> stats =
              yosys.Elaborate(ctx.synth.top_cell);
          if (!stats.ok()) return fail_after_mutation(stats.status());
          post = stats.value();
        }
        ctx.synth.elaborated = true;
        ctx.synth.elaborated_cells = post.cell_count;
        ctx.synth.elaborated_wires = post.wire_count;
        ctx.synth.elaborated_depth = post.logic_depth;
        ctx.synth.generic_optimized = true;
        ctx.synth.generic_script = script;
        ctx.synth.generic_before_and = generic_before_and;
        ctx.synth.generic_before_levels = generic_before_levels;
        ctx.synth.generic_after_and = generic_after_and;
        ctx.synth.generic_after_levels = generic_after_levels;
        ctx.synth.generic_verilog = optimized;
        AppendEngineLog(ctx);
        return CommandResult::Ok(
            "script=" + script +
            " elaborated_cells=" + std::to_string(elaborated_cells) +
            " elaborated_wires=" + std::to_string(elaborated_wires) +
            " elaborated_depth=" + std::to_string(elaborated_depth) +
            " before_and=" + std::to_string(generic_before_and) +
            " before_levels=" + std::to_string(generic_before_levels) +
            " after_and=" + std::to_string(generic_after_and) +
            " after_levels=" + std::to_string(generic_after_levels) +
            " cells=" + std::to_string(post.cell_count) +
            " wires=" + std::to_string(post.wire_count) +
            " depth=" + std::to_string(post.logic_depth) +
            " verilog=" + optimized);
      });

  // Technology mapping (synthesis unit S2): the elaborated
  // design, mapped onto the cells of a Liberty library through
  // the Liberty-to-genlib conversion, and judged by STA when
  // the timing session can build scenes. The Liberty comes
  // from -liberty, else the sole recorded Liberty, else the
  // Liberty shared by every active scenario's corner; anything
  // else fails naming the ambiguity, before any engine runs.
  // The bridge runs Yosys first, then ABC, then nothing else,
  // each engine constructed and released in turn (both guard
  // a process singleton). The Yosys design is mutated by
  // aigmap before ABC runs, so any failure after that point
  // clears the synth state, exactly as synth_generic does.
  // The STA judgement runs on the mapped netlist without
  // registering a report binding (that is run_timing's job);
  // on success the timing session is pointed at the mapped
  // netlist, so the next run_timing is the end-to-end STA on
  // the mapped design.
  //
  // Sequential designs take a second path behind the same
  // command (synth_map sequential unit): the dispatch is the
  // design-wide sequential census, the same totals
  // synth_generic dispatches on, because a hierarchical
  // design's flops live in its leaf modules and a top-only
  // count misses them. Behind the dispatch, the mapping runs
  // inside Yosys (Route B of the design doc): dfflibmap
  // (YosysEngine::DffLibMap) turns the flops and latches into
  // library cells, and the abc pass in its sequential
  // configuration (abc -dff -liberty, through
  // YosysEngine::AbcLibertyMap) then maps the combinational
  // cloud, legalization inverters included, with the library
  // flops carried as boundary cells; the mapped Verilog is
  // written directly, with no BLIF bridge. (The
  // doc's Route A, carrying mapped flops across this bridge
  // as black boxes, was settled against by its step 0 probe:
  // ABC's strash drops a black box and promotes its output to
  // a primary input.) Refusals are two-tier: shapes the
  // census alone condemns ($mem, $fsm, $sr) fail before any
  // mutation with the session untouched, and fine shapes with
  // no mapped form fail at the shape screen, after mutation,
  // with the session cleared.
  add("synth_map", "synth_map [-target delay|area] [-liberty <path>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        const std::clock_t map_start = std::clock();
        std::string target = "delay";
        bool target_seen = false;
        std::string liberty;
        bool liberty_seen = false;
        for (std::size_t i = 0; i < args.size(); ++i) {
          if (args[i] == "-target") {
            if (i + 1 >= args.size()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -target needs a value");
            }
            if (target_seen) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -target given twice");
            }
            target_seen = true;
            target = args[++i];
            if (target != "delay" && target != "area") {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "unknown mapping target: " + target);
            }
          } else if (args[i] == "-liberty") {
            if (i + 1 >= args.size()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -liberty needs a value");
            }
            if (liberty_seen) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -liberty given twice");
            }
            if (auto bad = CheckReadable(args[i + 1])) return *bad;
            liberty_seen = true;
            liberty = args[++i];
          } else {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "unknown synth_map option: " + args[i]);
          }
        }
        if (!ctx.synth.parsed || !ctx.synth.elaborated) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no elaborated design: eos::elaborate first");
        }
        std::string liberty_path = liberty;
        if (liberty_path.empty()) {
          if (ctx.timing.liberty_by_corner.size() == 1) {
            liberty_path = ctx.timing.liberty_by_corner.begin()->second;
          } else {
            const std::vector<const db::Scenario*> active =
                ctx.project.scenarios.ActiveScenarios();
            std::string shared;
            bool shared_ok = !active.empty();
            for (const db::Scenario* scenario : active) {
              const auto found =
                  ctx.timing.liberty_by_corner.find(scenario->corner);
              if (found == ctx.timing.liberty_by_corner.end()) {
                shared_ok = false;
                break;
              }
              if (shared.empty()) {
                shared = found->second;
              } else if (shared != found->second) {
                shared_ok = false;
                break;
              }
            }
            if (shared_ok) liberty_path = shared;
          }
        }
        if (liberty_path.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no Liberty for mapping: eos::synth_map -liberty "
              "<path> or eos::read_liberty first");
        }
        const auto fail_after_mutation =
            [&ctx](const foundation::Status& status) {
              AppendEngineLog(ctx);
              ctx.synth = CommandContext::SynthSession();
              return FromStatus(status);
            };
        // Dispatch on the design-wide sequential census, taken
        // before any mutation (synth_map sequential design doc,
        // sections 2 and 3). synth_generic dispatches on the
        // same totals: sequential cells live in leaf modules,
        // so the top module's own count would miss them (the
        // old Stats(top) guard did, and a hierarchical
        // sequential design slipped through it and died inside
        // ABC). A census failure means the session claims an
        // elaborated design the live engine does not hold;
        // clear it rather than let a later command operate on
        // the disagreement.
        synth::YosysEngine::YosysDesignTotals totals;
        {
          synth::YosysEngine yosys;
          const foundation::Result<synth::YosysEngine::YosysDesignTotals>
              census = yosys.DesignTotals();
          if (!census.ok()) {
            ctx.synth = CommandContext::SynthSession();
            return FromStatus(census.status());
          }
          totals = census.value();
        }
        // The census counts a cell as sequential by the
        // facade's prefix set, which does not cover the coarse
        // latch and async-load spellings ($dlatch, $adlatch,
        // $aldff): a design whose only sequential cells take
        // those forms would read zero here, take the
        // combinational path, and die inside ABC the way
        // hierarchical designs did. The dispatch therefore
        // also scans the by-type census for those spellings.
        // The facade set is shared with synth_generic's
        // dispatch, so widening it there would change that
        // command too; it is this command's call, made here.
        bool sequential = totals.sequential_cells > 0;
        if (!sequential) {
          for (const synth::YosysCellTypeCount& entry :
               totals.cells_by_type) {
            if (entry.type.rfind("$aldff", 0) == 0 ||
                entry.type.rfind("$adlatch", 0) == 0 ||
                entry.type.rfind("$dlatch", 0) == 0) {
              sequential = true;
              break;
            }
          }
        }
        if (sequential) {
          // Tier 1 refusals, before any mutation, session
          // untouched: the families techmap never normalizes
          // into a mappable fine form ($mem and its $memrd /
          // $memwr kin, $fsm, $sr), named with their counts.
          std::string refused;
          for (const synth::YosysCellTypeCount& entry :
               totals.cells_by_type) {
            const std::string& type = entry.type;
            const bool tier1 = type == "$sr" || type == "$fsm" ||
                               type == "$mem" ||
                               type.rfind("$mem_", 0) == 0 ||
                               type.rfind("$memrd", 0) == 0 ||
                               type.rfind("$memwr", 0) == 0 ||
                               type.rfind("$meminit", 0) == 0;
            if (!tier1) continue;
            if (!refused.empty()) refused += ", ";
            refused += type + " x" + std::to_string(entry.count);
          }
          if (!refused.empty()) {
            return CommandResult::Fail(
                Diag::kUnsupportedFeature,
                "synth_map cannot map this design: it holds " +
                    refused +
                    ", sequential shape(s) with no mapped form "
                    "(memory, FSM, and set/reset latch cells are "
                    "never techmapped into a mappable flop or "
                    "latch); remove the shape from the design, "
                    "or extend the library");
          }
          // The unresolved-reference pre-gate synth_generic
          // runs for sequential designs: without it, a
          // hierarchical design with a missing leaf would
          // surface later as an opaque engine failure instead
          // of this named configuration error, before mutation.
          synth::YosysEngine yosys;
          const foundation::Result<
              std::vector<synth::YosysEngine::YosysIssue>>
              issues = yosys.Issues(ctx.synth.top_cell);
          if (!issues.ok()) {
            ctx.synth = CommandContext::SynthSession();
            return FromStatus(issues.status());
          }
          for (const synth::YosysEngine::YosysIssue& issue :
               issues.value()) {
            if (issue.code == "unresolved_reference") {
              return CommandResult::Fail(
                  Diag::kInvalidConfiguration,
                  "elaboration issue: " + issue.message);
            }
          }
        }
        const std::string bridge = SynthTempPath("map_bridge", ".blif");
        const std::string genlib = SynthTempPath("map_genlib", ".genlib");
        const std::string mapped = SynthTempPath("mapped", ".v");
        {
          synth::YosysEngine yosys;
          const foundation::Status mapped_aig = yosys.AigMap();
          if (!mapped_aig.ok()) return fail_after_mutation(mapped_aig);
          if (sequential) {
            // The sequential path (design doc section 2,
            // Route B). The shape screen runs first, while the
            // design still holds the fine forms its refusals
            // name; its failure is a post-mutation failure and
            // clears the session, the tier 2 posture.
            const foundation::Status screened =
                yosys.ScreenSequentialShapes();
            if (!screened.ok()) return fail_after_mutation(screened);
            // dfflibmap runs before the abc pass, not after
            // it as the doc's Route B lists: dfflegalize
            // inserts its polarity inverters as unmapped
            // $_NOT_ cells, and only the abc pass can turn
            // them into library inverters. Run in the doc's
            // order, they survive to the writer and come out
            // as assign statements, a netlist that is neither
            // fully mapped nor readable by the STA judgement.
            // In this order the library flops and latches
            // cross the abc pass as boundary cells, which the
            // pass carries by construction.
            const foundation::Status dff_mapped =
                yosys.DffLibMap(liberty_path);
            if (!dff_mapped.ok()) {
              return fail_after_mutation(dff_mapped);
            }
            const foundation::Status abc_mapped =
                yosys.AbcLibertyMap(liberty_path, target);
            if (!abc_mapped.ok()) {
              return fail_after_mutation(abc_mapped);
            }
            const foundation::Status written =
                yosys.WriteMappedVerilog(mapped);
            if (!written.ok()) return fail_after_mutation(written);
          } else {
            const foundation::Status written =
                yosys.WriteBlif(bridge, ctx.synth.top_cell);
            if (!written.ok()) return fail_after_mutation(written);
          }
        }
        std::vector<std::string> genlib_cells;
        std::vector<std::string> sequential_cell_names;
        {
          synth::AbcEngine abc;
          const foundation::Result<std::vector<std::string>> converted =
              abc.LibertyToGenlib(liberty_path, genlib);
          if (!converted.ok()) return fail_after_mutation(converted.status());
          genlib_cells = converted.value();
          if (sequential) {
            // The mapping already ran inside Yosys; this scope
            // only gathers the scan set's sequential half: the
            // Liberty's sequential cell names, from the same
            // parse that produced the genlib list. (Under the
            // doc's Route A these names also named the bridge's
            // black-box stubs; the probe settled against that
            // route, and the helper stays as the one place the
            // Liberty's sequential cells are enumerated.)
            const foundation::Result<synth::AbcBlackboxStubs> stubs =
                synth::AbcEngine::BlackboxStubs(liberty_path);
            if (!stubs.ok()) return fail_after_mutation(stubs.status());
            sequential_cell_names = stubs.value().cell_names;
          } else {
            const foundation::Status status = abc.MapTechnology(
                bridge, genlib, mapped,
                target == "area" ? synth::MapTarget::kArea
                                 : synth::MapTarget::kDelay);
            std::error_code ec;
            std::filesystem::remove(bridge, ec);
            if (!status.ok()) return fail_after_mutation(status);
          }
        }
        // Cell counts scanned from ABC's mapped Verilog writer
        // format: each gate line starts with its cell name.
        // The mapped netlist is not re-parsed by Yosys: its
        // Liberty cells are unknown modules there. On the
        // sequential path the scan set also holds the Liberty's
        // sequential cells, so the mapped flops are counted in
        // cells= and types=; genlib_cells= keeps its meaning
        // (the combinational genlib list).
        std::set<std::string> cell_set(genlib_cells.begin(),
                                       genlib_cells.end());
        cell_set.insert(sequential_cell_names.begin(),
                        sequential_cell_names.end());
        std::map<std::string, int> by_type;
        int total_cells = 0;
        ScanMappedCells(mapped, cell_set, &by_type, &total_cells);
        const std::string types = CellTypesText(by_type);
        std::string genlib_list;
        for (const std::string& cell : genlib_cells) {
          if (!genlib_list.empty()) genlib_list += ",";
          genlib_list += cell;
        }
        // The STA judgement: scenes are built exactly as
        // run_timing builds them. No scenes (no scenario, no
        // SDC, no corner Liberty) is not a mapping failure:
        // the mapping stands and the record says so, and the
        // next run_timing supplies the judgement. A scene
        // set that builds but whose analysis fails is a
        // mapping failure: the record cannot be judged, and
        // the mutated live design is cleared with it.
        bool judged = false;
        double worst_slack = 0.0;
        double total_negative = 0.0;
        int electrical_violations = 0;
        std::string timing_lines;
        {
          bool from_odb = false;
          std::vector<analysis::SceneAnalysis> scenes;
          if (auto bad = BuildTimingScenes(ctx, from_odb, scenes,
                                            /*caller_supplies_design=*/
                                            true)) {
            timing_lines = " timing=not_run reason=" + bad->message;
          } else {
            analysis::TimingService service;
            const foundation::Result<std::vector<analysis::SceneResult>>
                analyzed = service.Analyze(
                    analysis::VerilogDesign{mapped, ctx.synth.top_cell,
                                            ctx.timing.sdc_path},
                    scenes);
            if (!analyzed.ok()) {
              return fail_after_mutation(analyzed.status());
            }
            const auto metric = [](const analysis::SceneResult& result,
                                   const std::string& name, double* out) {
              const auto found = result.metrics.find(name);
              if (found == result.metrics.end()) return false;
              *out = found->second.value;
              return true;
            };
            judged = true;
            bool first = true;
            for (const analysis::SceneResult& result : analyzed.value()) {
              double slack = 0.0;
              double tns = 0.0;
              double transition = 0.0;
              double capacitance = 0.0;
              double fanout = 0.0;
              if (!metric(result, "worst_slack_ns", &slack) ||
                  !metric(result, "total_negative_slack_ns", &tns) ||
                  !metric(result, "max_transition_violations",
                          &transition) ||
                  !metric(result, "max_capacitance_violations",
                          &capacitance) ||
                  !metric(result, "max_fanout_violations", &fanout)) {
                return fail_after_mutation(foundation::Status::Error(
                    foundation::ErrorCode::kInvalidState,
                    "STA record is missing a mapping metric for scene " +
                        result.scenario.name));
              }
              if (first || slack < worst_slack) worst_slack = slack;
              total_negative += tns;
              electrical_violations += static_cast<int>(transition) +
                                       static_cast<int>(capacitance) +
                                       static_cast<int>(fanout);
              first = false;
              timing_lines +=
                  "\nscene=" + result.scenario.name +
                  " worst_slack_ns=" + FormatNumber(slack) +
                  " total_negative_slack_ns=" + FormatNumber(tns) +
                  " electrical_violations=" +
                  std::to_string(static_cast<int>(transition) +
                                 static_cast<int>(capacitance) +
                                 static_cast<int>(fanout));
            }
          }
        }
        ctx.synth.mapped = true;
        ctx.synth.mapped_target = target;
        ctx.synth.mapped_liberty = liberty_path;
        ctx.synth.mapped_genlib = genlib;
        ctx.synth.mapped_verilog = mapped;
        ctx.synth.mapped_genlib_cells = genlib_list;
        ctx.synth.mapped_cells = total_cells;
        ctx.synth.mapped_types = types;
        ctx.synth.mapped_timing_judged = judged;
        ctx.synth.mapped_worst_slack_ns = worst_slack;
        ctx.synth.mapped_total_negative_slack_ns = total_negative;
        ctx.synth.mapped_electrical_violations = electrical_violations;
        ctx.synth.mapped_cpu_s = CpuSecondsSince(map_start);
        ctx.timing.verilog_path = mapped;
        ctx.timing.top_cell = ctx.synth.top_cell;
        AppendEngineLog(ctx);
        return CommandResult::Ok(
            "target=" + target + " liberty=" + liberty_path +
            " genlib=" + genlib + " genlib_cells=" + genlib_list +
            " cells=" + std::to_string(total_cells) +
            " types=" + types + " verilog=" + mapped + timing_lines);
      });

  // The every-path optimization loop (synthesis unit S3).
  // Starts from the mapped netlist (or the previous loop's
  // winner on a re-run) and judges every candidate the same
  // way: one resident StaEngine evaluates the incumbent and
  // every strategy candidate in turn, the Liberty loaded once
  // and each candidate loaded into the same session after a
  // clear, so no candidate pays for a fresh STA session. The
  // working set is every setup endpoint within the margin of
  // violation at the baseline (violating endpoints plus
  // endpoints within margin_ns of violating; margin default
  // 0.1 ns, the plan's value). Each iteration tries every
  // strategy, proves each candidate equivalent to the
  // incumbent with ABC cec (a candidate that is not
  // kEquivalent is rejected, never committed), and commits
  // the best candidate that strictly improves the
  // lexicographic cost without regressing any working-set
  // endpoint. The loop ends when every working-set endpoint
  // meets timing, when no strategy improves the incumbent, or
  // at the iteration cap; a run that ends on the cap names
  // exactly which endpoints still violate. The loop judges on
  // the mapping corner (the mapped Liberty) under the session
  // SDC, a single scene, so every comparison is on identical
  // inputs. Cloning is not a strategy here: the strategy list
  // is whole-design ABC strategies, none of which needs a
  // fanout clone, so the plan's cloning work item does not
  // arise. Per-path ECO sizing and buffering stay the ECO
  // engine's existing surface and are not candidates of this
  // loop. On success the timing session is pointed at the
  // winning netlist, so the next run_timing is the STA on the
  // optimized design; the synth_map record is left untouched.
  add("synth_opt",
      "synth_opt [-strategies <list>] [-margin <ns>] "
      "[-max_iterations <n>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        const std::clock_t opt_start = std::clock();
        std::vector<synth::OptStrategy> strategies;
        bool strategies_seen = false;
        double margin = 0.1;
        bool margin_seen = false;
        std::uint64_t max_iterations = 20;
        bool max_iterations_seen = false;
        for (std::size_t i = 0; i < args.size(); ++i) {
          if (args[i] == "-strategies") {
            if (i + 1 >= args.size()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -strategies needs a value");
            }
            if (strategies_seen) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -strategies given twice");
            }
            strategies_seen = true;
            const std::string list = args[++i];
            if (list.empty()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -strategies needs a non-empty list");
            }
            std::set<std::string> seen_names;
            std::size_t start = 0;
            while (start <= list.size()) {
              const std::size_t comma = list.find(',', start);
              const std::string name = list.substr(
                  start, comma == std::string::npos ? std::string::npos
                                                    : comma - start);
              synth::OptStrategy strategy;
              if (name.empty() || !ParseOptStrategy(name, &strategy)) {
                return CommandResult::Fail(
                    Diag::kInvalidArgument,
                    "unknown optimization strategy: " + name);
              }
              if (!seen_names.insert(name).second) {
                return CommandResult::Fail(
                    Diag::kInvalidArgument,
                    "strategy given twice: " + name);
              }
              strategies.push_back(strategy);
              if (comma == std::string::npos) break;
              start = comma + 1;
            }
          } else if (args[i] == "-margin") {
            if (i + 1 >= args.size()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -margin needs a value");
            }
            if (margin_seen) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -margin given twice");
            }
            margin_seen = true;
            if (!ParseOptDouble(args[++i], margin) || margin < 0.0) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -margin needs a non-negative number");
            }
          } else if (args[i] == "-max_iterations") {
            if (i + 1 >= args.size()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -max_iterations needs a value");
            }
            if (max_iterations_seen) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -max_iterations given twice");
            }
            max_iterations_seen = true;
            if (!ParseU64(args[++i], max_iterations) ||
                max_iterations < 1) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -max_iterations needs a positive integer");
            }
          } else {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "unknown synth_opt option: " + args[i]);
          }
        }
        if (!strategies_seen) {
          strategies = {synth::OptStrategy::kClassic,
                        synth::OptStrategy::kChoice,
                        synth::OptStrategy::kAbc9};
        }
        // Every precondition is checked before any engine runs,
        // so a rejected run leaves the session untouched.
        if (!ctx.synth.mapped) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no mapped design: eos::synth_map first");
        }
        if (ctx.timing.sdc_path.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no SDC: eos::read_sdc first");
        }
        if (auto bad = CheckReadable(ctx.timing.sdc_path)) return *bad;
        if (auto bad = CheckReadable(ctx.synth.mapped_liberty)) {
          return *bad;
        }
        if (auto bad = CheckReadable(ctx.synth.mapped_genlib)) {
          return *bad;
        }
        std::string incumbent =
            ctx.synth.opt_verilog.empty()
                ? ctx.synth.mapped_verilog
                : ctx.synth.opt_verilog;
        if (auto bad = CheckReadable(incumbent)) return *bad;
        std::set<std::string> cell_set;
        {
          std::size_t start = 0;
          const std::string& cells = ctx.synth.mapped_genlib_cells;
          while (start <= cells.size()) {
            const std::size_t comma = cells.find(',', start);
            const std::string cell = cells.substr(
                start, comma == std::string::npos ? std::string::npos
                                                  : comma - start);
            if (!cell.empty()) cell_set.insert(cell);
            if (comma == std::string::npos) break;
            start = comma + 1;
          }
        }
        // The resident STA session: Liberty loaded once, then
        // one evaluation per netlist in the same session.
        analysis::StaEngine sta;
        foundation::Status status =
            sta.ReadLiberty(ctx.synth.mapped_liberty);
        if (!status.ok()) return FromStatus(status);
        int sta_evaluations = 0;
        OptEval incumbent_eval = EvaluateOptCandidate(
            sta, incumbent, ctx.synth.top_cell, ctx.timing.sdc_path,
            true);
        if (!incumbent_eval.ok) return FromStatus(foundation::Status::Error(
            foundation::ErrorCode::kIoError, incumbent_eval.error));
        ++sta_evaluations;
        // Unit S7: a new loop run replaces the previous run's
        // per-strategy record, including the empty-working-set
        // path below, which returns without committing.
        ctx.synth.opt_strategy_records.clear();
        std::vector<std::string> working_pins;
        std::vector<std::pair<std::string, double>> working_baseline;
        for (const analysis::EndpointSlack& endpoint :
             incumbent_eval.endpoints) {
          if (endpoint.slack_ns < margin) {
            working_pins.push_back(endpoint.pin);
            working_baseline.emplace_back(endpoint.pin,
                                          endpoint.slack_ns);
          }
        }
        const auto scan_incumbent = [&]() {
          std::map<std::string, int> by_type;
          int total = 0;
          ScanMappedCells(incumbent, cell_set, &by_type, &total);
          return std::pair<std::string, int>(CellTypesText(by_type),
                                             total);
        };
        // An empty working set means nothing to optimize: no
        // strategy runs, and the record says so.
        if (working_pins.empty()) {
          const auto scanned = scan_incumbent();
          ctx.synth.opt_run = true;
          ctx.synth.opt_winner.clear();
          ctx.synth.opt_iterations = 0;
          ctx.synth.opt_verilog = incumbent;
          ctx.synth.opt_types = scanned.first;
          ctx.synth.opt_cells = scanned.second;
          ctx.synth.opt_worst_slack_ns = incumbent_eval.worst_slack;
          ctx.synth.opt_total_negative_slack_ns =
              incumbent_eval.total_negative;
          ctx.synth.opt_cpu_s = CpuSecondsSince(opt_start);
          ctx.synth.opt_still_violating.clear();
          ctx.timing.verilog_path = incumbent;
          return CommandResult::Ok(
              "iterations=0 max_iterations=" +
              std::to_string(max_iterations) +
              " margin_ns=" + FormatNumber(margin) +
              " working_set=none winner=none" +
              " final_worst_slack_ns=" +
              FormatNumber(incumbent_eval.worst_slack) +
              " final_total_negative_slack_ns=" +
              FormatNumber(incumbent_eval.total_negative) +
              " sta_evaluations=" + std::to_string(sta_evaluations) +
              " sta_sessions=1 verilog=" + incumbent +
              " endpoints=none still_violating=none");
        }
        const double baseline_worst_slack = incumbent_eval.worst_slack;
        const double baseline_total_negative =
            incumbent_eval.total_negative;
        std::vector<std::string> committed;
        std::vector<std::string> failed_strategies;
        int equivalence_rejected = 0;
        std::uint64_t iterations = 0;
        std::string incumbent_temp;
        bool cleared = false;
        for (std::uint64_t iteration = 1;
             iteration <= max_iterations; ++iteration) {
          iterations = iteration;
          // The best improving candidate of this iteration, or
          // none: ties keep the earliest strategy in list order.
          bool have_best = false;
          synth::OptStrategy best_strategy =
              synth::OptStrategy::kClassic;
          std::string best_file;
          OptEval best_eval;
          for (synth::OptStrategy strategy : strategies) {
            const std::string candidate = SynthTempPath("opt", ".v");
            foundation::Status abc_status;
            {
              synth::AbcEngine abc;
              abc_status = abc.OptimizeMapped(
                  incumbent, ctx.synth.mapped_genlib, strategy,
                  candidate);
            }
            if (!abc_status.ok()) {
              failed_strategies.push_back(
                  OptStrategyName(strategy));
              std::error_code ec;
              std::filesystem::remove(candidate, ec);
              continue;
            }
            synth::EquivalenceVerdict verdict;
            {
              synth::AbcEngine abc;
              const foundation::Result<synth::EquivalenceVerdict>
                  proof = abc.ProveEquivalent(
                      incumbent, candidate, ctx.synth.mapped_genlib);
              if (!proof.ok()) {
                failed_strategies.push_back(
                    OptStrategyName(strategy));
                std::error_code ec;
                std::filesystem::remove(candidate, ec);
                continue;
              }
              verdict = proof.value();
            }
            if (verdict != synth::EquivalenceVerdict::kEquivalent) {
              ++equivalence_rejected;
              std::error_code ec;
              std::filesystem::remove(candidate, ec);
              continue;
            }
            OptEval candidate_eval = EvaluateOptCandidate(
                sta, candidate, ctx.synth.top_cell,
                ctx.timing.sdc_path, false);
            if (!candidate_eval.ok) {
              failed_strategies.push_back(
                  OptStrategyName(strategy));
              std::error_code ec;
              std::filesystem::remove(candidate, ec);
              continue;
            }
            ++sta_evaluations;
            if (CompareOptCost(candidate_eval, incumbent_eval) <= 0 ||
                OptRegressesWorkingSet(candidate_eval, incumbent_eval,
                                       working_pins)) {
              std::error_code ec;
              std::filesystem::remove(candidate, ec);
              continue;
            }
            if (!have_best ||
                CompareOptCost(candidate_eval, best_eval) > 0) {
              if (have_best) {
                std::error_code ec;
                std::filesystem::remove(best_file, ec);
              }
              have_best = true;
              best_strategy = strategy;
              best_file = candidate;
              best_eval = candidate_eval;
            } else {
              std::error_code ec;
              std::filesystem::remove(candidate, ec);
            }
          }
          if (!have_best) break;
          committed.push_back(OptStrategyName(best_strategy));
          // Unit S7: the commit's own record. The candidate
          // was proven kEquivalent against the incumbent
          // before it could become the best of this
          // iteration, so the proof term records that gate;
          // the STA numbers are this candidate's evaluation
          // in the resident session, and the cell count is
          // scanned from the candidate file itself.
          {
            std::map<std::string, int> commit_types;
            int commit_cells = 0;
            ScanMappedCells(best_file, cell_set, &commit_types,
                            &commit_cells);
            ctx.synth.opt_strategy_records.push_back(
                std::string(OptStrategyName(best_strategy)) + ":" +
                FormatNumber(best_eval.worst_slack) + ":" +
                FormatNumber(best_eval.total_negative) + ":" +
                std::to_string(commit_cells) + ":proof=equivalent");
          }
          if (!incumbent_temp.empty()) {
            std::error_code ec;
            std::filesystem::remove(incumbent_temp, ec);
          }
          incumbent_temp = best_file;
          incumbent = best_file;
          incumbent_eval = best_eval;
          cleared = true;
          for (const std::string& pin : working_pins) {
            bool met = false;
            for (const analysis::EndpointSlack& endpoint :
                 incumbent_eval.endpoints) {
              if (endpoint.pin == pin &&
                  endpoint.slack_ns >= -kOptEpsNs) {
                met = true;
              }
            }
            if (!met) cleared = false;
          }
          if (cleared) break;
        }
        std::vector<std::pair<std::string, double>> final_endpoints;
        std::vector<std::string> still_violating;
        for (const std::string& pin : working_pins) {
          double slack = 0.0;
          bool found = false;
          for (const analysis::EndpointSlack& endpoint :
               incumbent_eval.endpoints) {
            if (endpoint.pin == pin) {
              slack = endpoint.slack_ns;
              found = true;
            }
          }
          if (found) {
            final_endpoints.emplace_back(pin, slack);
            if (slack < -kOptEpsNs) {
              still_violating.push_back(pin + ":" +
                                        FormatNumber(slack));
            }
          }
        }
        const auto scanned = scan_incumbent();
        ctx.synth.opt_run = true;
        ctx.synth.opt_winner =
            committed.empty() ? "" : committed.back();
        ctx.synth.opt_iterations = static_cast<int>(iterations);
        ctx.synth.opt_verilog = incumbent;
        ctx.synth.opt_types = scanned.first;
        ctx.synth.opt_cells = scanned.second;
        ctx.synth.opt_worst_slack_ns = incumbent_eval.worst_slack;
        ctx.synth.opt_total_negative_slack_ns =
            incumbent_eval.total_negative;
        ctx.synth.opt_cpu_s = CpuSecondsSince(opt_start);
        ctx.synth.opt_still_violating = still_violating;
        ctx.timing.verilog_path = incumbent;
        AppendEngineLog(ctx);
        return CommandResult::Ok(
            "iterations=" + std::to_string(iterations) +
            " max_iterations=" + std::to_string(max_iterations) +
            " margin_ns=" + FormatNumber(margin) +
            " baseline_worst_slack_ns=" +
            FormatNumber(baseline_worst_slack) +
            " baseline_total_negative_slack_ns=" +
            FormatNumber(baseline_total_negative) +
            " working_set=" + OptEndpointListText(working_baseline) +
            " committed=" + OptNameListText(committed) +
            " winner=" +
            (committed.empty() ? "none" : committed.back()) +
            " final_worst_slack_ns=" +
            FormatNumber(incumbent_eval.worst_slack) +
            " final_total_negative_slack_ns=" +
            FormatNumber(incumbent_eval.total_negative) +
            " sta_evaluations=" + std::to_string(sta_evaluations) +
            " sta_sessions=1 verilog=" + incumbent +
            " endpoints=" + OptEndpointListText(final_endpoints) +
            " still_violating=" + OptNameListText(still_violating) +
            " equivalence_rejected=" +
            std::to_string(equivalence_rejected) +
            " failed_strategies=" +
            OptNameListText(failed_strategies));
      });

  // --- write_verilog, check_equivalence, synth_report (unit
  // S7): output, equivalence, and qualification. ---
  //
  // write_verilog copies the current netlist to the path the
  // caller names: the loop's winner when the loop ran, the
  // mapped netlist otherwise. It is a copy, not a
  // re-synthesis: the deliverable is byte-identical to the
  // netlist the loop or the mapper produced, and the session
  // records which source it came from. A failed write leaves
  // the previous output record untouched.
  add("write_verilog", "write_verilog <path>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 1, "write_verilog <path>")) {
          return *bad;
        }
        if (!ctx.synth.mapped) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no mapped design: eos::synth_map first");
        }
        const std::string source =
            ctx.synth.opt_run ? ctx.synth.opt_verilog
                              : ctx.synth.mapped_verilog;
        const std::string source_name =
            ctx.synth.opt_run ? "opt" : "mapped";
        if (auto bad = CheckReadable(source)) return *bad;
        const std::string& dest = args[0];
        std::error_code ec;
        const bool same =
            std::filesystem::equivalent(source, dest, ec) && !ec;
        if (!same) {
          std::ifstream in(source, std::ios::binary);
          if (!in) {
            return CommandResult::Fail(
                Diag::kIoError, "could not read file: " + source);
          }
          std::ofstream out(dest, std::ios::binary);
          if (!out) {
            return CommandResult::Fail(
                Diag::kIoError, "could not write file: " + dest);
          }
          out << in.rdbuf();
          out.flush();
          if (!out) {
            return CommandResult::Fail(
                Diag::kIoError, "could not write file: " + dest);
          }
        }
        std::set<std::string> cell_set;
        {
          std::size_t start = 0;
          const std::string& cells = ctx.synth.mapped_genlib_cells;
          while (start <= cells.size()) {
            const std::size_t comma = cells.find(',', start);
            const std::string cell = cells.substr(
                start, comma == std::string::npos ? std::string::npos
                                                  : comma - start);
            if (!cell.empty()) cell_set.insert(cell);
            if (comma == std::string::npos) break;
            start = comma + 1;
          }
        }
        std::map<std::string, int> by_type;
        int total_cells = 0;
        ScanMappedCells(dest, cell_set, &by_type, &total_cells);
        const std::string types = CellTypesText(by_type);
        ctx.synth.output_written = true;
        ctx.synth.output_verilog = dest;
        ctx.synth.output_source = source_name;
        ctx.synth.output_cells = total_cells;
        ctx.synth.output_types = types;
        return CommandResult::Ok(
            "path=" + dest + " source=" + source_name +
            " cells=" + std::to_string(total_cells) +
            " types=" + types);
      });

  // write_def writes the mapped netlist as DEF (unit F0, the
  // synth-to-PD bridge): the mapped Verilog synth_map wrote is
  // parsed by the narrow reader above, checked against the cell
  // LEF, and written out with an unplaced component per gate, a
  // pin per top-level port, and one net per netlist net. The
  // DEF it writes is what read_def loads into the session
  // database; floorplan then runs on that database. The die
  // area is computed from the LEF macro sizes unless -die_area
  // gives one explicitly. The source netlist is the loop winner
  // when an opt run exists, the mapped netlist otherwise, the
  // same choice write_verilog makes.
  add("write_def",
      "write_def <path> -lef <path> -tlef <path> "
      "[-die_area <lx> <ly> <ux> <uy>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        std::string dest;
        std::string lef_path;
        std::string tlef_path;
        bool lef_seen = false;
        bool tlef_seen = false;
        std::optional<std::array<int, 4>> die_area;
        bool die_seen = false;
        for (std::size_t i = 0; i < args.size();) {
          const std::string& flag = args[i];
          if (flag == "-lef" || flag == "-tlef") {
            const bool is_lef = flag == "-lef";
            if ((is_lef && lef_seen) || (!is_lef && tlef_seen)) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option " + flag + " given twice");
            }
            if (i + 1 >= args.size()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option " + flag + " needs a value");
            }
            if (auto bad = CheckReadable(args[i + 1])) return *bad;
            if (is_lef) {
              lef_seen = true;
              lef_path = args[i + 1];
            } else {
              tlef_seen = true;
              tlef_path = args[i + 1];
            }
            i += 2;
            continue;
          }
          if (flag == "-die_area") {
            if (die_seen) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -die_area given twice");
            }
            if (i + 4 >= args.size()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -die_area needs four coordinates");
            }
            std::array<int, 4> area = {0, 0, 0, 0};
            for (int k = 0; k < 4; ++k) {
              if (!ParseCoord(args[i + 1 + k], area[k])) {
                return CommandResult::Fail(
                    Diag::kInvalidArgument,
                    "option -die_area coordinate is not an integer: " +
                        args[i + 1 + k]);
              }
            }
            die_seen = true;
            die_area = area;
            i += 5;
            continue;
          }
          if (flag.empty() || flag[0] == '-') {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "unknown write_def option: " + flag);
          }
          if (!dest.empty()) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "write_def takes one path");
          }
          dest = flag;
          ++i;
        }
        if (dest.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "usage: eos::write_def <path> -lef <path> -tlef <path> "
              "[-die_area <lx> <ly> <ux> <uy>]");
        }
        if (!lef_seen || !tlef_seen) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "write_def needs -lef and -tlef: the cell LEF for "
              "macro sizes and the tech LEF for database units");
        }
        if (!ctx.synth.mapped) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no mapped design: eos::synth_map first");
        }
        const std::string source =
            ctx.synth.opt_run ? ctx.synth.opt_verilog
                              : ctx.synth.mapped_verilog;
        const std::string source_name =
            ctx.synth.opt_run ? "opt" : "mapped";
        if (auto bad = CheckReadable(source)) return *bad;
        std::set<std::string> cell_set;
        {
          std::size_t start = 0;
          const std::string& cells = ctx.synth.mapped_genlib_cells;
          while (start <= cells.size()) {
            const std::size_t comma = cells.find(',', start);
            const std::string cell = cells.substr(
                start, comma == std::string::npos ? std::string::npos
                                                  : comma - start);
            if (!cell.empty()) cell_set.insert(cell);
            if (comma == std::string::npos) break;
            start = comma + 1;
          }
        }
        // The sequential half of the mapping run's cell list:
        // mapped_genlib_cells holds the combinational genlib
        // cells only, so a mapped flop's statement would
        // otherwise read as an unknown statement. synth_map's
        // own scan set is built the same way, from the same
        // enumeration of the mapped Liberty's sequential
        // cells. A liberty that cannot be enumerated leaves
        // the genlib set as it is: the ABC path's files hold
        // no sequential cells, and a sequential mapping run
        // already enumerated this Liberty successfully.
        if (!ctx.synth.mapped_liberty.empty()) {
          const foundation::Result<synth::AbcBlackboxStubs> stubs =
              synth::AbcEngine::BlackboxStubs(ctx.synth.mapped_liberty);
          if (stubs.ok()) {
            cell_set.insert(stubs.value().cell_names.begin(),
                            stubs.value().cell_names.end());
          }
        }
        const Result<MappedNetlist> parsed = ParseMappedVerilog(
            source, cell_set, ctx.synth.top_cell);
        if (!parsed.ok()) return FromStatus(parsed.status());
        const Result<LefData> lef = ParseLefMacros(lef_path);
        if (!lef.ok()) return FromStatus(lef.status());
        const Result<int> dbu = ParseLefDbu(tlef_path);
        if (!dbu.ok()) return FromStatus(dbu.status());
        const Result<int> grid =
            ParseLefManufacturingGrid(tlef_path, dbu.value());
        if (!grid.ok()) return FromStatus(grid.status());
        const Result<DefWriteResult> written = WriteMappedDef(
            dest, parsed.value(), lef.value(), dbu.value(),
            grid.value(), die_area);
        if (!written.ok()) return FromStatus(written.status());
        // The SDC pin map (SDC pin-resolution unit): stored on
        // success only, replacing any previous map wholesale (a
        // new mapping renumbers the flat instances, so a merged
        // map would carry stale spellings). The payload does not
        // change: the map is internal session state, observable
        // through the timing results it enables.
        ctx.timing.sdc_pin_map =
            BridgeSdcPinMap(parsed.value(), lef.value());
        // The payload counts the flattened netlist the DEF
        // was written from, not the file: the two agree on a
        // flat ABC netlist, and on a hierarchical Yosys
        // netlist the payload must describe the DEF (cells
        // in modules the top never instantiates are not in
        // it). ScanMappedCells still serves the synth_map
        // and synth_opt payloads, whose subject is the file.
        std::map<std::string, int> by_type;
        for (const MappedGate& gate : parsed.value().gates) {
          ++by_type[gate.cell];
        }
        const int total_cells =
            static_cast<int>(parsed.value().gates.size());
        const std::string types = CellTypesText(by_type);
        auto area_text = [](const std::array<int, 4>& area) {
          return std::to_string(area[0]) + "," +
                 std::to_string(area[1]) + "," +
                 std::to_string(area[2]) + "," +
                 std::to_string(area[3]);
        };
        return CommandResult::Ok(
            "path=" + dest + " source=" + source_name +
            " design=" + parsed.value().top +
            " cells=" + std::to_string(total_cells) +
            " types=" + types +
            " die_area=" + area_text(written.value().die_area) +
            " nets=" + std::to_string(written.value().nets) +
            " pins=" +
            std::to_string(parsed.value().inputs.size() +
                           parsed.value().outputs.size()));
      });

  // check_equivalence proves two gate-level netlists
  // equivalent with ABC cec, through the same facade the
  // loop uses: an unreadable input is a precondition failure
  // before the prover runs, and a proof that does not
  // conclude (limit hit, name mismatch, unreadable netlist
  // inside the prover) is kUnknown. Only kEquivalent passes:
  // a not-equivalent or unknown proof fails the step, never
  // passes it, and the verdict is recorded in the session
  // either way so synth_report can report it. The diagnostic
  // taxonomy has no not-equivalent code, so both failing
  // verdicts share kProofUnknown with the exact verdict in
  // the message. The genlib defaults to the mapping's
  // conversion; an explicit -genlib overrides it.
  add("check_equivalence",
      "check_equivalence <first> <second> [-genlib <path>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        std::vector<std::string> positionals;
        std::string genlib;
        bool genlib_seen = false;
        for (std::size_t i = 0; i < args.size(); ++i) {
          if (args[i] == "-genlib") {
            if (i + 1 >= args.size()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -genlib needs a value");
            }
            if (genlib_seen) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -genlib given twice");
            }
            genlib_seen = true;
            genlib = args[++i];
            if (genlib.empty()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "option -genlib needs a non-empty value");
            }
          } else if (!args[i].empty() && args[i][0] == '-') {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "unknown check_equivalence option: " + args[i]);
          } else {
            positionals.push_back(args[i]);
          }
        }
        if (positionals.size() != 2) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "usage: eos::check_equivalence <first> <second> "
              "[-genlib <path>]");
        }
        if (genlib.empty()) genlib = ctx.synth.mapped_genlib;
        if (genlib.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no genlib for the proof: eos::check_equivalence "
              "-genlib <path> or eos::synth_map first");
        }
        if (auto bad = CheckReadable(positionals[0])) return *bad;
        if (auto bad = CheckReadable(positionals[1])) return *bad;
        if (auto bad = CheckReadable(genlib)) return *bad;
        synth::AbcEngine abc;
        const foundation::Result<synth::EquivalenceVerdict> proof =
            abc.ProveEquivalent(positionals[0], positionals[1],
                                genlib);
        if (!proof.ok()) {
          AppendEngineLog(ctx);
          return FromStatus(proof.status());
        }
        const char* verdict = "unknown";
        if (proof.value() == synth::EquivalenceVerdict::kEquivalent) {
          verdict = "equivalent";
        } else if (proof.value() ==
                   synth::EquivalenceVerdict::kNotEquivalent) {
          verdict = "not_equivalent";
        }
        ctx.synth.equiv_run = true;
        ctx.synth.equiv_verdict = verdict;
        ctx.synth.equiv_first = positionals[0];
        ctx.synth.equiv_second = positionals[1];
        if (proof.value() != synth::EquivalenceVerdict::kEquivalent) {
          AppendEngineLog(ctx);
          return CommandResult::Fail(
              Diag::kProofUnknown,
              std::string("equivalence proof: ") + verdict + " for " +
                  positionals[0] + " vs " + positionals[1]);
        }
        AppendEngineLog(ctx);
        return CommandResult::Ok(
            std::string("verdict=equivalent first=") +
            positionals[0] + " second=" + positionals[1] +
            " genlib=" + genlib);
      });

  // synth_report is the phase exit report: one payload
  // carrying every stage's record, the per-strategy STA
  // metrics of the loop's commits with their equivalence
  // proofs, the winning strategy, the deliverable, and the
  // most recent equivalence verdict. It never fails for
  // lack of progress: a stage not reached reports "none"
  // for its values, so the report is readable at any point
  // in the flow. The winner is the loop's last commit, and
  // each commit strictly improved the loop's lexicographic
  // cost (worst slack, then total negative slack, then
  // worst hold slack, then total negative hold slack, then
  // electrical violations), so the winner is the
  // lexicographic best of the strategies that ran. No power
  // metric is reported: no synthesis command in this phase
  // measures power on a mapped netlist, so the report
  // records cell count (the area term) per strategy and
  // does not invent a power number.
  add("synth_report", "synth_report",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "synth_report")) {
          return *bad;
        }
        const CommandContext::SynthSession& synth = ctx.synth;
        std::string stages;
        const auto add_stage = [&stages](const char* stage) {
          if (!stages.empty()) stages += ",";
          stages += stage;
        };
        if (synth.parsed) add_stage("parsed");
        if (synth.elaborated) add_stage("elaborated");
        if (synth.generic_optimized) add_stage("generic");
        if (synth.mapped) add_stage("mapped");
        if (synth.opt_run) add_stage("opt");
        if (synth.output_written) add_stage("output");
        if (synth.equiv_run) add_stage("equiv");
        if (stages.empty()) stages = "none";
        std::string payload = "stages=" + stages +
                              " top=" + synth.top_cell;
        payload += " generic_script=" +
                   (synth.generic_script.empty() ? "none"
                                                 : synth.generic_script);
        payload += " generic_before_and=" +
                   std::to_string(synth.generic_before_and) +
                   " generic_before_levels=" +
                   std::to_string(synth.generic_before_levels) +
                   " generic_after_and=" +
                   std::to_string(synth.generic_after_and) +
                   " generic_after_levels=" +
                   std::to_string(synth.generic_after_levels);
        payload += " mapped_target=" +
                   (synth.mapped_target.empty() ? "none"
                                                : synth.mapped_target);
        payload += " mapped_cells=" + std::to_string(synth.mapped_cells) +
                   " mapped_types=" +
                   (synth.mapped_types.empty() ? "none"
                                               : synth.mapped_types);
        payload += std::string(" mapped_timing_judged=") +
                   (synth.mapped_timing_judged ? "true" : "false");
        payload += " mapped_worst_slack_ns=" +
                   (synth.mapped_timing_judged
                        ? FormatNumber(synth.mapped_worst_slack_ns)
                        : "none");
        payload += " mapped_total_negative_slack_ns=" +
                   (synth.mapped_timing_judged
                        ? FormatNumber(
                              synth.mapped_total_negative_slack_ns)
                        : "none");
        payload += " mapped_electrical_violations=" +
                   std::to_string(synth.mapped_electrical_violations);
        payload += std::string(" opt_run=") +
                   (synth.opt_run ? "true" : "false");
        payload += " opt_winner=" +
                   (synth.opt_winner.empty() ? "none" : synth.opt_winner);
        payload += " opt_iterations=" +
                   std::to_string(synth.opt_iterations);
        payload += " opt_cells=" + std::to_string(synth.opt_cells) +
                   " opt_types=" +
                   (synth.opt_types.empty() ? "none" : synth.opt_types);
        payload += " opt_worst_slack_ns=" +
                   (synth.opt_run
                        ? FormatNumber(synth.opt_worst_slack_ns)
                        : "none");
        payload += " opt_total_negative_slack_ns=" +
                   (synth.opt_run
                        ? FormatNumber(
                              synth.opt_total_negative_slack_ns)
                        : "none");
        payload += " opt_still_violating=" +
                   OptNameListText(synth.opt_still_violating);
        payload += " strategies=";
        if (synth.opt_strategy_records.empty()) {
          payload += "none";
        } else {
          for (std::size_t i = 0;
               i < synth.opt_strategy_records.size(); ++i) {
            if (i > 0) payload += ";";
            payload += synth.opt_strategy_records[i];
          }
        }
        payload +=
            " winner_rule=lexicographic:worst_slack_ns,"
            "total_negative_slack_ns,worst_hold_slack_ns,"
            "total_negative_hold_slack_ns,electrical_violations";
        payload += " winner=" +
                   (synth.opt_winner.empty() ? "none" : synth.opt_winner);
        payload += " output=" +
                   (synth.output_verilog.empty() ? "none"
                                                 : synth.output_verilog);
        payload += " output_source=" +
                   (synth.output_source.empty() ? "none"
                                                : synth.output_source);
        payload += " output_cells=" +
                   std::to_string(synth.output_cells);
        payload += " equivalence=" +
                   (synth.equiv_verdict.empty() ? "not_run"
                                                : synth.equiv_verdict);
        const std::string deliverable =
            synth.output_written
                ? synth.output_verilog
                : (synth.opt_run ? synth.opt_verilog
                                 : (synth.mapped ? synth.mapped_verilog
                                                : ""));
        payload += " deliverable=" +
                   (deliverable.empty() ? "none" : deliverable);
        return CommandResult::Ok(payload);
      });

  // Reads an SDC file: the path is recorded for the timing
  // commands, and the file's clock statements are wired into
  // the session constraint set as ordinary rows with a
  // source_file provenance param (clock-network design section
  // 2, the F2 fix: before it, this command recorded only the
  // path and report_clock showed clocks=0 for a file-only
  // session). Re-reading the same path replaces the file's
  // rows rather than stacking them.
  add("read_sdc", "read_sdc <path>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 1, "read_sdc <path>")) {
          return *bad;
        }
        if (auto bad = CheckReadable(args[0])) return *bad;
        ctx.timing.sdc_path = args[0];
        std::ifstream in(args[0]);
        std::stringstream buffer;
        buffer << in.rdbuf();
        const foundation::Result<io::SdcClockFile> parsed =
            io::ParseSdcClocks(buffer.str());
        if (!parsed.ok()) return FromStatus(parsed.status());
        const SdcWireCounts counts =
            WireSdcClocks(ctx, parsed.value(), args[0]);
        std::vector<io::SdcUnwired> unwired = parsed.value().unwired;
        unwired.insert(unwired.end(), counts.unwired.begin(),
                       counts.unwired.end());
        std::string payload = "sdc=" + args[0] +
                              " clocks=" + std::to_string(counts.clocks) +
                              " generated=" +
                              std::to_string(counts.generated) +
                              " uncertainty=" +
                              std::to_string(counts.uncertainty) +
                              " skipped=" + std::to_string(counts.skipped) +
                              " unwired=" + std::to_string(unwired.size());
        if (counts.masterless > 0) {
          payload += " masterless=" + std::to_string(counts.masterless);
        }
        for (const io::SdcUnwired& entry : unwired) {
          payload += "\nunwired line=" + std::to_string(entry.line) + " " +
                     entry.statement + ": " + entry.reason;
        }
        return CommandResult::Ok(payload);
      });

  add("set_spef", "set_spef <path>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 1, "set_spef <path>")) {
          return *bad;
        }
        if (auto bad = CheckReadable(args[0])) return *bad;
        ctx.timing.spef_path = args[0];
        return CommandResult::Ok("spef=" + args[0]);
      });

  add("run_timing", "run_timing",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "run_timing")) return *bad;
        bool from_odb = false;
        std::vector<analysis::SceneAnalysis> scenes;
        if (auto bad = BuildTimingScenes(ctx, from_odb, scenes)) {
          return *bad;
        }
        analysis::TimingService service;
        const Result<std::vector<analysis::SceneResult>> analyzed =
            from_odb
                ? service.Analyze(*ctx.timing.odb, ctx.timing.sdc_path,
                                  scenes, ctx.timing.sdc_pin_map)
                : service.Analyze(
                      analysis::VerilogDesign{ctx.timing.verilog_path,
                                              ctx.timing.top_cell,
                                              ctx.timing.sdc_path},
                      scenes);
        if (!analyzed.ok()) return FromStatus(analyzed.status());
        // One report binding per scene, registered through
        // session/reports at the current ledger revision. The
        // analysis completed, so the report's proof is pass: the
        // metrics are the measured result, whatever their sign.
        std::string payload = std::string("source=") +
                              (from_odb ? "odb" : "verilog") +
                              " scenes=" +
                              std::to_string(analyzed.value().size()) +
                              " revision=" +
                              std::to_string(
                                  ctx.project.ledger.current_revision());
        for (const analysis::SceneResult& result : analyzed.value()) {
          const std::string report = "timing_" + result.scenario.name;
          const Result<session::ArtifactId> artifact =
              ctx.reports.RegisterReport(ctx.project, report,
                                         session::ProofStatus::kPass,
                                         "NLDM");
          if (!artifact.ok()) return FromStatus(artifact.status());
          payload += "\nscene=" + result.scenario.name +
                     " mode=" + result.scenario.mode +
                     " corner=" + result.scenario.corner +
                     " parasitics=" +
                     std::string(result.scenario.parasitics ==
                                         db::ParasiticsLevel::kExtracted
                                     ? "extracted"
                                     : "estimate") +
                     " worst_slack_ns=" +
                     MetricText(result.metrics, "worst_slack_ns") +
                     " total_negative_slack_ns=" +
                     MetricText(result.metrics, "total_negative_slack_ns") +
                     " worst_hold_slack_ns=" +
                     MetricText(result.metrics, "worst_hold_slack_ns") +
                     " total_negative_hold_slack_ns=" +
                     MetricText(result.metrics,
                                "total_negative_hold_slack_ns") +
                     " report=" + report + " artifact=" +
                     std::to_string(artifact.value());
        }
        ctx.timing.last_results = analyzed.value();
        // The bottleneck capture (Immediate unit 9): when the
        // setting is on, this update saves the worst path of
        // every violating endpoint, one per endpoint, setup and
        // hold separately, so report_bottleneck reads saved data
        // instead of re-running timing. When the setting is off
        // the saved lists are cleared, so stale paths can never
        // serve a later report. The saved paths are the design
        // as of this update, exactly as last_results is.
        ctx.timing.last_capture_enabled = ctx.timing.bottleneck_capture;
        ctx.timing.last_bottleneck_setup_paths.clear();
        ctx.timing.last_bottleneck_hold_paths.clear();
        if (ctx.timing.bottleneck_capture) {
          const auto capture = [&](analysis::CheckKind kind,
                                   std::vector<analysis::ScenePathReports>&
                                       stored)
              -> std::optional<CommandResult> {
            std::size_t worst_count = 0;
            for (const analysis::SceneResult& result : analyzed.value()) {
              const std::vector<analysis::EndpointSlack>& violators =
                  kind == analysis::CheckKind::kSetup
                      ? result.setup_violating_endpoints
                      : result.hold_violating_endpoints;
              worst_count = std::max(worst_count, violators.size());
            }
            if (worst_count == 0) return std::nullopt;
            analysis::PathReportRequest request;
            request.kind = kind;
            request.max_paths = worst_count;
            request.slack_lesser_than = 0.0;
            const Result<std::vector<analysis::ScenePathReports>>
                captured =
                    from_odb
                        ? service.ReportPaths(*ctx.timing.odb,
                                              ctx.timing.sdc_path, scenes,
                                              request,
                                              ctx.timing.sdc_pin_map)
                        : service.ReportPaths(
                              analysis::VerilogDesign{ctx.timing.verilog_path,
                                                      ctx.timing.top_cell,
                                                      ctx.timing.sdc_path},
                              scenes, request);
            if (!captured.ok()) return FromStatus(captured.status());
            stored = captured.value();
            return std::nullopt;
          };
          if (auto bad = capture(analysis::CheckKind::kSetup,
                                 ctx.timing.last_bottleneck_setup_paths)) {
            return *bad;
          }
          if (auto bad = capture(analysis::CheckKind::kHold,
                                 ctx.timing.last_bottleneck_hold_paths)) {
            return *bad;
          }
        }
        return CommandResult::Ok(payload);
      });

  // Signoff-style timing path report, on the Tempus column model
  // over the PrimeTime selection vocabulary. The command runs the
  // analysis itself for the selected scenes (it does not reuse a
  // previous run_timing: the session keeps no live engine), then
  // reports the worst paths: -delay_type max (setup, the default)
  // or min (hold); -max_paths across endpoints, worst first; -to
  // for one endpoint's worst path; -slack_lesser_than as a slack
  // ceiling; -columns as a comma-separated column list in the
  // requested order (default: point,cell,edge,fanout,cap,slew,incr,
  // arrival); -path_type end (slack line only), summary (header
  // block, the default is full) or full (header plus point table);
  // -digits for decimals in the table (default 3); -file to write
  // the report to a file and register it; -scene to report one
  // active scenario instead of all of them. Per-endpoint path
  // enumeration is not implemented: -to with -max_paths above 1
  // fails rather than silently reporting one path.
  add("report_timing", kReportTimingUsage,
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        // A help flag anywhere in the arguments prints the usage
        // and succeeds, without running anything: this is the only
        // command that takes -key options, so it is the only one
        // with a flag-level help path. Every command is covered by
        // eos::help instead.
        for (const std::string& arg : args) {
          if (arg == "-help" || arg == "--help" || arg == "-h") {
            return CommandResult::Ok(kReportTimingUsage);
          }
        }
        std::map<std::string, std::string> options;
        if (auto bad = ParseReportOptions(args, options)) return *bad;
        analysis::PathReportRequest request;
        const auto at = [&options](const char* key) {
          return options.find(key);
        };
        if (at("delay_type") != options.end()) {
          if (options["delay_type"] == "max") {
            request.kind = analysis::CheckKind::kSetup;
          } else if (options["delay_type"] == "min") {
            request.kind = analysis::CheckKind::kHold;
          } else {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "delay_type must be max or min, got: " +
                    options["delay_type"]);
          }
        }
        if (at("max_paths") != options.end()) {
          std::uint64_t max_paths = 0;
          if (!ParseU64(options["max_paths"], max_paths) ||
              max_paths == 0) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "max_paths must be a positive integer, got: " +
                    options["max_paths"]);
          }
          request.max_paths = static_cast<std::size_t>(max_paths);
        }
        if (at("to") != options.end()) {
          request.endpoint = options["to"];
          if (at("max_paths") != options.end() &&
              request.max_paths != 1) {
            return CommandResult::Fail(
                Diag::kInvalidConfiguration,
                "-to selects one endpoint's worst path; -max_paths "
                "above 1 needs per-endpoint enumeration, which "
                "report_timing does not implement yet");
          }
        }
        if (at("slack_lesser_than") != options.end()) {
          const std::string& token = options["slack_lesser_than"];
          try {
            std::size_t used = 0;
            const double ceiling = std::stod(token, &used);
            if (used != token.size()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "slack_lesser_than must be a number, got: " + token);
            }
            request.slack_lesser_than = ceiling;
          } catch (const std::exception&) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "slack_lesser_than must be a number, got: " + token);
          }
        }
        std::vector<ReportColumn> columns;
        if (at("columns") != options.end()) {
          std::stringstream list(options["columns"]);
          std::string token;
          while (std::getline(list, token, ',')) {
            bool known = false;
            for (const ReportColumn& candidate : kReportColumns) {
              if (token == candidate.name) {
                columns.push_back(candidate);
                known = true;
              }
            }
            if (!known) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "unknown report_timing column: " + token);
            }
          }
          if (columns.empty()) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "-columns needs at least one column");
          }
        } else {
          for (const ReportColumn& candidate : kReportColumns) {
            columns.push_back(candidate);
          }
        }
        std::string path_type = "full";
        if (at("path_type") != options.end()) {
          path_type = options["path_type"];
          if (path_type != "end" && path_type != "summary" &&
              path_type != "full") {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "path_type must be end, summary or full, got: " +
                    path_type);
          }
        }
        int digits = 3;
        if (at("digits") != options.end()) {
          std::uint64_t parsed = 0;
          if (!ParseU64(options["digits"], parsed)) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "digits must be a non-negative integer, got: " +
                    options["digits"]);
          }
          digits = static_cast<int>(parsed);
        }
        bool from_odb = false;
        std::vector<analysis::SceneAnalysis> scenes;
        if (auto bad = BuildTimingScenes(ctx, from_odb, scenes)) {
          return *bad;
        }
        if (at("scene") != options.end()) {
          std::vector<analysis::SceneAnalysis> selected;
          for (const analysis::SceneAnalysis& scene : scenes) {
            if (scene.scenario.name == options["scene"]) {
              selected.push_back(scene);
            }
          }
          if (selected.empty()) {
            return CommandResult::Fail(
                Diag::kNotFound,
                "unknown scenario: " + options["scene"]);
          }
          scenes = std::move(selected);
        }
        analysis::TimingService service;
        const Result<std::vector<analysis::ScenePathReports>> reported =
            from_odb
                ? service.ReportPaths(*ctx.timing.odb, ctx.timing.sdc_path,
                                      scenes, request,
                                      ctx.timing.sdc_pin_map)
                : service.ReportPaths(
                      analysis::VerilogDesign{ctx.timing.verilog_path,
                                              ctx.timing.top_cell,
                                              ctx.timing.sdc_path},
                      scenes, request);
        if (!reported.ok()) return FromStatus(reported.status());
        std::string payload = std::string("source=") +
                              (from_odb ? "odb" : "verilog") +
                              " delay_type=" +
                              (request.kind == analysis::CheckKind::kHold
                                   ? "min"
                                   : "max") +
                              " scenes=" +
                              std::to_string(reported.value().size()) +
                              " revision=" +
                              std::to_string(
                                  ctx.project.ledger.current_revision());
        std::string text;
        for (const analysis::ScenePathReports& scene :
             reported.value()) {
          const std::string report =
              "timing_report_" + scene.scenario.name;
          const Result<session::ArtifactId> artifact =
              ctx.reports.RegisterReport(ctx.project, report,
                                         session::ProofStatus::kPass,
                                         "NLDM");
          if (!artifact.ok()) return FromStatus(artifact.status());
          payload += "\nscene=" + scene.scenario.name +
                     " paths=" + std::to_string(scene.paths.size()) +
                     " report=" + report + " artifact=" +
                     std::to_string(artifact.value());
          text += "\nScene: " + scene.scenario.name + "\n";
          for (const analysis::PathReport& path : scene.paths) {
            text += RenderPathReport(path, columns, path_type, digits);
            text += "\n";
          }
        }
        if (at("file") != options.end()) {
          const std::string file = options["file"];
          std::ofstream out(file);
          if (!out) {
            return CommandResult::Fail(Diag::kIoError,
                                       "could not write file: " + file);
          }
          out << text;
          out.close();
          if (!out) {
            return CommandResult::Fail(Diag::kIoError,
                                       "could not write file: " + file);
          }
          payload += "\nfile=" + file;
        }
        payload += "\n" + text;
        return CommandResult::Ok(payload);
      });

  // ---- get_timing_paths (Immediate unit 12, review item I8) --------
  // The creation half of C4: returns a collection of timing paths
  // (one member per path, owning its stored PathReport) instead
  // of rendering text tables. The paths are scriptable objects:
  // filter by slack, sort by arrival, traverse to pins, nets,
  // and cells, intersect setup and hold collections. It runs the
  // analysis itself per scene, exactly as report_timing does: it
  // does not reuse ctx.timing.last_results and must not depend on
  // set_bottleneck_capture. One full STA run per scene is the
  // cost of the command; a script that calls it three times pays
  // three analyses. -nworst is the paths per endpoint (the
  // enumeration report_timing lacks, so -to with -max_paths
  // above 1 is allowed here); -from and -through select by
  // startpoint and intermediate object as an AND with -to,
  // -group, and -slack_less_than. An empty result is an empty
  // collection, never an error.
  add("get_timing_paths",
      "get_timing_paths [-delay_type max|min] [-max_paths N] "
      "[-nworst N] [-from <object>] [-through <object>]... "
      "[-to <pin>] [-slack_less_than X] [-group <name>] "
      "[-scene <name>] [-filter <expr>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-delay_type", 1, false},
                 {"-max_paths", 1, false},
                 {"-nworst", 1, false},
                 {"-from", 1, false},
                 {"-through", 1, true},
                 {"-to", 1, false},
                 {"-slack_less_than", 1, false},
                 {"-group", 1, false},
                 {"-scene", 1, false},
                 {"-filter", 1, false},
                 {"-of_objects", 1, false}},
                "get_timing_paths", opts)) {
          return *bad;
        }
        if (!opts.Positionals().empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "get_timing_paths: unexpected positional argument: " +
                  opts.Positionals()[0]);
        }
        if (opts.Seen("-of_objects")) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "get_timing_paths: -of_objects is not supported; "
              "select paths through objects with -through instead");
        }
        analysis::PathReportRequest request;
        if (opts.Seen("-delay_type")) {
          const std::string delay_type = *opts.Value("-delay_type");
          if (delay_type == "max") {
            request.kind = analysis::CheckKind::kSetup;
          } else if (delay_type == "min") {
            request.kind = analysis::CheckKind::kHold;
          } else {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "get_timing_paths: -delay_type must be max or min, "
                "got: " + delay_type);
          }
        }
        if (opts.Seen("-max_paths")) {
          std::uint64_t parsed = 0;
          if (!ParseU64(*opts.Value("-max_paths"), parsed) ||
              parsed == 0) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "get_timing_paths: -max_paths must be a positive "
                "integer, got: " + *opts.Value("-max_paths"));
          }
          request.max_paths = static_cast<std::size_t>(parsed);
        }
        if (opts.Seen("-nworst")) {
          std::uint64_t parsed = 0;
          if (!ParseU64(*opts.Value("-nworst"), parsed) ||
              parsed == 0) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "get_timing_paths: -nworst must be a positive "
                "integer, got: " + *opts.Value("-nworst"));
          }
          request.nworst = static_cast<std::size_t>(parsed);
        }
        double ceiling = 0.0;
        if (auto bad = ParseOptDouble(opts, "-slack_less_than",
                                      "get_timing_paths", ceiling)) {
          return *bad;
        }
        if (opts.Seen("-slack_less_than")) {
          request.slack_lesser_than = ceiling;
        }
        if (opts.Seen("-to")) request.endpoint = *opts.Value("-to");
        if (opts.Seen("-group")) request.group = *opts.Value("-group");
        // Expands one -from/-through value to the names the
        // service resolves: a collection handle expands to its
        // members' display names (pins, nets, instances, and,
        // for -from, clocks); any other value passes through
        // for the facade to resolve against the loaded network.
        // A path member cannot select -from/-through objects,
        // and a clock cannot be a -through object.
        const auto expand = [&ctx](
                                const std::string& value, bool from_side,
                                std::vector<std::string>& out,
                                std::string& error) {
          const auto hit = ctx.collections.find(value);
          if (hit == ctx.collections.end()) {
            if (!from_side && CollectionClockExists(ctx, value)) {
              error = "clock " + value +
                      " cannot be a -through object: -through "
                      "takes pins, nets, and instances";
              return false;
            }
            out.push_back(value);
            return true;
          }
          for (const CollectionMember& member : hit->second) {
            if (member.IsPath()) {
              error = "a path collection cannot select " +
                      std::string(from_side ? "-from" : "-through") +
                      " objects: paths are results, not selectors";
              return false;
            }
            if (member.IsClock() && !from_side) {
              error = "clock " + member.clock +
                      " cannot be a -through object: -through "
                      "takes pins, nets, and instances";
              return false;
            }
            out.push_back(CollectionDisplayName(ctx, member));
          }
          return true;
        };
        if (opts.Seen("-from")) {
          std::string error;
          if (!expand(*opts.Value("-from"), true, request.from,
                      error)) {
            return CommandResult::Fail(Diag::kInvalidArgument,
                                       "get_timing_paths: " + error);
          }
        }
        for (const std::string& value : opts.Values("-through")) {
          std::string error;
          if (!expand(value, false, request.through, error)) {
            return CommandResult::Fail(Diag::kInvalidArgument,
                                       "get_timing_paths: " + error);
          }
        }
        bool from_odb = false;
        std::vector<analysis::SceneAnalysis> scenes;
        if (auto bad = BuildTimingScenes(ctx, from_odb, scenes)) {
          return *bad;
        }
        if (opts.Seen("-scene")) {
          const std::string wanted = *opts.Value("-scene");
          std::vector<analysis::SceneAnalysis> selected;
          for (const analysis::SceneAnalysis& scene : scenes) {
            if (scene.scenario.name == wanted) {
              selected.push_back(scene);
            }
          }
          if (selected.empty()) {
            return CommandResult::Fail(
                Diag::kNotFound,
                "get_timing_paths: unknown scenario: " + wanted);
          }
          scenes = std::move(selected);
        }
        // A -from or -through that expanded to no names selects
        // nothing: an empty collection, never an error, and no
        // analysis to run.
        if ((opts.Seen("-from") && request.from.empty()) ||
            (opts.Seen("-through") && request.through.empty())) {
          return CommandResult::Ok(CollectionPayload(
              ctx, MintCollection(ctx, {})));
        }
        analysis::TimingService service;
        const Result<std::vector<analysis::ScenePathReports>> reported =
            from_odb
                ? service.ReportPaths(*ctx.timing.odb, ctx.timing.sdc_path,
                                      scenes, request,
                                      ctx.timing.sdc_pin_map)
                : service.ReportPaths(
                      analysis::VerilogDesign{ctx.timing.verilog_path,
                                              ctx.timing.top_cell,
                                              ctx.timing.sdc_path},
                      scenes, request);
        if (!reported.ok()) return FromStatus(reported.status());
        std::vector<CollectionMember> members;
        const std::string delay_type =
            request.kind == analysis::CheckKind::kHold ? "min" : "max";
        for (const analysis::ScenePathReports& scene :
             reported.value()) {
          // Rank is 1-based within the endpoint for this scene
          // and kind, 1 the worst; the service returns paths
          // worst first per endpoint.
          std::map<std::string, std::size_t> per_endpoint;
          for (const analysis::PathReport& path : scene.paths) {
            PathMember member;
            member.scene = scene.scenario.name;
            member.kind = delay_type;
            member.endpoint = path.endpoint;
            member.rank = ++per_endpoint[path.endpoint];
            member.group = path.group;
            member.report = path;
            members.push_back(CollectionMember::Path(std::move(member)));
          }
        }
        if (opts.Seen("-filter")) {
          GetQueryOptions query;
          query.filter = opts.Value("-filter");
          if (auto bad = ApplyPatternAndFilter(ctx, query, members)) {
            return *bad;
          }
        }
        const std::string handle =
            MintCollection(ctx, std::move(members));
        std::string payload = CollectionPayload(ctx, handle);
        std::map<std::string, std::size_t> per_scene;
        for (const CollectionMember& member : ctx.collections[handle]) {
          per_scene[member.path->scene]++;
        }
        for (const auto& [scene, count] : per_scene) {
          payload += "\nscene=" + scene +
                     " paths=" + std::to_string(count);
        }
        return CommandResult::Ok(payload);
      });

  // ---- report_constraint (Immediate unit 6, review item I3) ---------
  // The verdict-shaped constraint report, worst-violator tier
  // (Timing Constraints U-2022.12 ch. 2, PrimeTime report_constraint
  // in the singular DC spelling, chosen deliberately over the ICC2
  // plural). One row per constraint class (max_delay/setup,
  // min_delay/hold, max_transition, max_capacitance, max_fanout):
  // the worst violator, its slack, the cost, the weight and the
  // violating-pin count, plus the critical-range table of every
  // violating endpoint or pin per class, worst first. The cost is
  // the exact sum of the violations: -TNS for the timing classes
  // and the sum of -slack over the violating pins for the DRC
  // classes, so a DRC cost is never a worst magnitude wearing a
  // cost label. The weight is 1 for every class: EOS has no
  // constraint-weight command yet, and the gap is named in the
  // report instead of hidden. -verbose adds the full worst path
  // for the worst timing violator of each timing class and expands
  // the DRC critical-range rows to pin, value, limit and slack.
  // -all_violators is the tier 2 form (the full violator list with
  // required and actual path delays per violator) and waits on the
  // I8 path enumeration: passing it fails fast instead of silently
  // reporting the tier 1 form. The DRC classes are evaluated from
  // the timing engine's electrical checks (unit F5), not from EOS
  // constraint rows: there is no max_transition, max_fanout or
  // max_capacitance constraint kind, so a class with no limit at
  // all is reported as "no limit", never as clean. The command
  // runs the analysis itself for the selected scenes (it does not
  // reuse a previous run_timing: the session keeps no live
  // engine), and registers one report binding per scene through
  // session/reports, like run_timing and report_timing.
  add("report_constraint",
      "report_constraint [-verbose] [-all_violators] [-scene <name>] "
      "[-file <path>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-verbose", 0, false},
                 {"-all_violators", 0, false},
                 {"-scene", 1, false},
                 {"-file", 1, false}},
                "report_constraint", opts)) {
          return *bad;
        }
        if (!opts.Positionals().empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "report_constraint: unexpected positional argument: " +
                  opts.Positionals()[0]);
        }
        if (opts.Has("-all_violators")) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "report_constraint: -all_violators is the tier 2 form: "
              "it lists every violator with its required and actual "
              "path delays, and waits on the I8 path enumeration");
        }
        const bool verbose = opts.Has("-verbose");
        bool from_odb = false;
        std::vector<analysis::SceneAnalysis> scenes;
        if (auto bad = BuildTimingScenes(ctx, from_odb, scenes)) {
          return *bad;
        }
        if (opts.Seen("-scene")) {
          const std::string wanted = *opts.Value("-scene");
          std::vector<analysis::SceneAnalysis> selected;
          for (const analysis::SceneAnalysis& scene : scenes) {
            if (scene.scenario.name == wanted) {
              selected.push_back(scene);
            }
          }
          if (selected.empty()) {
            return CommandResult::Fail(
                Diag::kNotFound,
                "unknown scenario: " + wanted);
          }
          scenes = std::move(selected);
        }
        analysis::TimingService service;
        const Result<std::vector<analysis::SceneResult>> analyzed =
            from_odb
                ? service.Analyze(*ctx.timing.odb, ctx.timing.sdc_path,
                                  scenes, ctx.timing.sdc_pin_map)
                : service.Analyze(
                      analysis::VerilogDesign{ctx.timing.verilog_path,
                                              ctx.timing.top_cell,
                                              ctx.timing.sdc_path},
                      scenes);
        if (!analyzed.ok()) return FromStatus(analyzed.status());
        std::vector<ReportColumn> columns;
        for (const ReportColumn& candidate : kReportColumns) {
          columns.push_back(candidate);
        }
        // One class row: the class name, the worst violator's pin
        // ("-" when none violates), the worst slack and the cost
        // as display text, the violating-pin count, and whether
        // the class carries a limit at all (a DRC class with no
        // limit is reported as "no limit", never as clean).
        // Waivers (waiver-model unit): violator, slack, cost, and
        // violations are the UNWAIVED numbers; waived is the count
        // of violations a waiver covers, and waived_cost is their
        // cost, so the totals always show both numbers.
        struct ClassRow {
          std::string name;
          std::string violator;
          std::string slack;
          std::string cost;
          std::size_t violations = 0;
          std::size_t waived = 0;
          std::string waived_cost = "-";
          bool has_limit = true;
        };
        const auto slack_text = [](double slack) {
          return std::isfinite(slack) ? FormatNum(slack)
                                      : std::string("-");
        };
        const auto timing_row =
            [&slack_text](
                const char* name,
                const std::vector<analysis::EndpointSlack>& unwaived,
                const std::vector<
                    std::pair<analysis::EndpointSlack, std::string>>&
                    waived,
                const std::optional<double>& worst_slack,
                const std::optional<double>& total_negative_slack) {
              ClassRow row;
              row.name = name;
              row.violations = unwaived.size();
              row.waived = waived.size();
              row.violator = unwaived.empty() ? "-" : unwaived[0].pin;
              row.slack = !unwaived.empty()
                              ? FormatNum(unwaived[0].slack_ns)
                              : (waived.empty() && worst_slack.has_value()
                                     ? slack_text(*worst_slack)
                                     : std::string("-"));
              // The costs are sums over the violator lists, so an
              // all-waived class costs exactly zero, never a
              // floating-point residue of a subtraction. The
              // metric only says whether a cost exists at all: no
              // total-negative-slack metric means no constrained
              // endpoints, so the cost is "-", as before.
              double waived_sum = 0.0;
              for (const auto& entry : waived) {
                waived_sum += -entry.first.slack_ns;
              }
              double cost = 0.0;
              for (const analysis::EndpointSlack& endpoint : unwaived) {
                cost += -endpoint.slack_ns;
              }
              row.waived_cost =
                  total_negative_slack.has_value()
                      ? FormatNum(waived_sum)
                      : std::string("-");
              row.cost = total_negative_slack.has_value()
                             ? FormatNum(cost)
                             : std::string("-");
              return row;
            };
        const auto drc_row =
            [](const char* name,
               const analysis::ElectricalCheck& check,
               const std::vector<analysis::ElectricalViolation>& unwaived,
               const std::vector<
                   std::pair<analysis::ElectricalViolation, std::string>>&
                   waived) {
              ClassRow row;
              row.name = name;
              row.has_limit = check.has_limit;
              row.violations = unwaived.size();
              row.waived = waived.size();
              if (!check.has_limit) {
                row.violator = "-";
                row.slack = "-";
                row.cost = "-";
                row.waived_cost = "-";
                return row;
              }
              row.violator = unwaived.empty() ? "-" : unwaived[0].pin;
              row.slack = !unwaived.empty()
                              ? FormatNum(unwaived[0].slack)
                              : (waived.empty()
                                     ? FormatNum(check.worst_slack)
                                     : std::string("-"));
              double cost = 0.0;
              for (const analysis::ElectricalViolation& violation :
                   unwaived) {
                cost += -violation.slack;
              }
              row.cost = FormatNum(cost);
              double waived_sum = 0.0;
              for (const auto& entry : waived) {
                waived_sum += -entry.first.slack;
              }
              row.waived_cost = FormatNum(waived_sum);
              return row;
            };
        // One report binding per scene, registered through
        // session/reports at the current ledger revision. The
        // analysis completed, so the report's proof is pass: the
        // class rows are the measured result, whatever their sign.
        std::string payload = std::string("source=") +
                              (from_odb ? "odb" : "verilog") +
                              " scenes=" +
                              std::to_string(analyzed.value().size()) +
                              " revision=" +
                              std::to_string(
                                  ctx.project.ledger.current_revision());
        std::string text;
        const std::string today = db::TodayUtc();
        for (std::size_t i = 0; i < analyzed.value().size(); ++i) {
          const analysis::SceneAnalysis& scene = scenes[i];
          const analysis::SceneResult& result = analyzed.value()[i];
          const std::string& scene_name = result.scenario.name;
          const std::string report =
              "constraint_report_" + scene_name;
          const Result<session::ArtifactId> artifact =
              ctx.reports.RegisterReport(ctx.project, report,
                                         session::ProofStatus::kPass,
                                         "NLDM");
          if (!artifact.ok()) return FromStatus(artifact.status());
          const auto metric = [&result](const char* name) {
            const auto it = result.metrics.find(name);
            return it == result.metrics.end()
                       ? std::optional<double>{}
                       : std::optional<double>{it->second.value};
          };
          const std::optional<double> setup_worst =
              metric("worst_slack_ns");
          const std::optional<double> setup_tns =
              metric("total_negative_slack_ns");
          const std::optional<double> hold_worst =
              metric("worst_hold_slack_ns");
          const std::optional<double> hold_tns =
              metric("total_negative_hold_slack_ns");
          // Waivers (waiver-model unit): split every class's
          // violators into unwaived and waived halves. The rows,
          // the worst violator, the costs, and the critical-range
          // tables all run on the unwaived half; the waived half
          // is listed in its own section, never dropped.
          std::vector<analysis::EndpointSlack> setup_unwaived;
          std::vector<std::pair<analysis::EndpointSlack, std::string>>
              setup_waived;
          SplitTimingViolators(ctx.project.waivers, "max_delay",
                               result.setup_violating_endpoints,
                               scene_name, today, setup_unwaived,
                               setup_waived);
          std::vector<analysis::EndpointSlack> hold_unwaived;
          std::vector<std::pair<analysis::EndpointSlack, std::string>>
              hold_waived;
          SplitTimingViolators(ctx.project.waivers, "min_delay",
                               result.hold_violating_endpoints, scene_name,
                               today, hold_unwaived, hold_waived);
          std::vector<analysis::ElectricalViolation> trans_unwaived;
          std::vector<
              std::pair<analysis::ElectricalViolation, std::string>>
              trans_waived;
          SplitDrcViolators(ctx.project.waivers, "max_transition",
                            result.max_transition_violators, scene_name,
                            today, trans_unwaived, trans_waived);
          std::vector<analysis::ElectricalViolation> cap_unwaived;
          std::vector<
              std::pair<analysis::ElectricalViolation, std::string>>
              cap_waived;
          SplitDrcViolators(ctx.project.waivers, "max_capacitance",
                            result.max_capacitance_violators, scene_name,
                            today, cap_unwaived, cap_waived);
          std::vector<analysis::ElectricalViolation> fanout_unwaived;
          std::vector<
              std::pair<analysis::ElectricalViolation, std::string>>
              fanout_waived;
          SplitDrcViolators(ctx.project.waivers, "max_fanout",
                            result.max_fanout_violators, scene_name, today,
                            fanout_unwaived, fanout_waived);
          std::set<std::string> matched_waivers;
          const auto collect_matched =
              [&matched_waivers](const auto& waived) {
                for (const auto& entry : waived) {
                  matched_waivers.insert(entry.second);
                }
              };
          collect_matched(setup_waived);
          collect_matched(hold_waived);
          collect_matched(trans_waived);
          collect_matched(cap_waived);
          collect_matched(fanout_waived);
          std::vector<ClassRow> rows;
          rows.push_back(timing_row("max_delay", setup_unwaived,
                                    setup_waived, setup_worst, setup_tns));
          rows.push_back(timing_row("min_delay", hold_unwaived,
                                    hold_waived, hold_worst, hold_tns));
          rows.push_back(drc_row("max_transition",
                                 result.max_transition_check,
                                 trans_unwaived, trans_waived));
          rows.push_back(drc_row("max_capacitance",
                                 result.max_capacitance_check, cap_unwaived,
                                 cap_waived));
          rows.push_back(drc_row("max_fanout", result.max_fanout_check,
                                 fanout_unwaived, fanout_waived));
          const std::size_t total_violations =
              setup_unwaived.size() + hold_unwaived.size() +
              trans_unwaived.size() + cap_unwaived.size() +
              fanout_unwaived.size();
          const std::size_t total_waived =
              setup_waived.size() + hold_waived.size() +
              trans_waived.size() + cap_waived.size() +
              fanout_waived.size();
          payload += "\nscene=" + scene_name +
                     " violations=" + std::to_string(total_violations) +
                     " worst_slack_ns=" +
                     (setup_worst.has_value() &&
                              std::isfinite(*setup_worst)
                          ? FormatNum(*setup_worst)
                          : std::string("none")) +
                     " waived=" + std::to_string(total_waived) +
                     " report=" + report + " artifact=" +
                     std::to_string(artifact.value());
          for (const ClassRow& row : rows) {
            payload += "\nscene=" + scene_name +
                       " class=" + row.name +
                       " violator=" + row.violator;
            if (row.has_limit) {
              payload += " slack=" +
                         (row.slack == "-" ? std::string("none")
                                           : row.slack) +
                         " cost=" + row.cost;
            } else {
              payload += " limit=none";
            }
            payload += " weight=1 violations=" +
                       std::to_string(row.violations) +
                       " waived=" + std::to_string(row.waived) +
                       " waived_cost=" + row.waived_cost;
          }
          text += "\nScene: " + result.scenario.name + "\n";
          std::vector<std::vector<std::string>> summary;
          summary.push_back({"Constraint", "Worst Violator", "Slack",
                             "Cost", "Weight", "Violations"});
          for (const ClassRow& row : rows) {
            summary.push_back({row.name, row.violator, row.slack,
                               row.cost, "1",
                               std::to_string(row.violations)});
          }
          text += ReportClockRenderTable(std::move(summary));
          text += "Units: slack and cost in ns for max_delay, "
                  "min_delay and max_transition; in pF for "
                  "max_capacitance; in fanout load for max_fanout. "
                  "Weight is 1 for every class: EOS has no "
                  "constraint-weight command yet.\n";
          for (const ClassRow& row : rows) {
            if (!row.has_limit) {
              text += row.name + ": no limit defined for this design.\n";
            }
          }
          if (setup_worst.has_value() && !std::isfinite(*setup_worst)) {
            text += "max_delay: no constrained endpoints in this "
                    "scene.\n";
          }
          if (hold_worst.has_value() && !std::isfinite(*hold_worst)) {
            text += "min_delay: no constrained endpoints in this "
                    "scene.\n";
          }
          const auto timing_range =
              [&text](const char* name,
                      const std::vector<analysis::EndpointSlack>&
                          violators) {
                if (violators.empty()) return;
                text += "\nCritical range (" + std::string(name) +
                        "): endpoints with slack below 0, worst "
                        "first:\n";
                std::vector<std::vector<std::string>> table;
                table.push_back({"Endpoint", "Slack (ns)"});
                for (const analysis::EndpointSlack& endpoint :
                     violators) {
                  table.push_back(
                      {endpoint.pin, FormatNum(endpoint.slack_ns)});
                }
                text += ReportClockRenderTable(std::move(table));
              };
          timing_range("max_delay", setup_unwaived);
          timing_range("min_delay", hold_unwaived);
          const auto drc_range =
              [&text, verbose](
                  const char* name, const char* unit,
                  const std::vector<analysis::ElectricalViolation>&
                      violators) {
                if (violators.empty()) return;
                text += "\nCritical range (" + std::string(name) +
                        "): pins with slack below 0, worst first:\n";
                std::vector<std::vector<std::string>> table;
                if (verbose) {
                  table.push_back({"Pin",
                                   std::string("Value (") + unit + ")",
                                   std::string("Limit (") + unit + ")",
                                   std::string("Slack (") + unit + ")"});
                  for (const analysis::ElectricalViolation& violation :
                       violators) {
                    table.push_back({violation.pin,
                                     FormatNum(violation.value),
                                     FormatNum(violation.limit),
                                     FormatNum(violation.slack)});
                  }
                } else {
                  table.push_back(
                      {"Pin", std::string("Slack (") + unit + ")"});
                  for (const analysis::ElectricalViolation& violation :
                       violators) {
                    table.push_back(
                        {violation.pin, FormatNum(violation.slack)});
                  }
                }
                text += ReportClockRenderTable(std::move(table));
              };
          drc_range("max_transition", "ns", trans_unwaived);
          drc_range("max_capacitance", "pF", cap_unwaived);
          drc_range("max_fanout", "fanout", fanout_unwaived);
          // The waived violations, one section per class that has
          // any: still listed, with slack and waiver name, never
          // dropped.
          const auto waived_timing =
              [&text](const char* name,
                      const std::vector<std::pair<
                          analysis::EndpointSlack, std::string>>& waived) {
                if (waived.empty()) return;
                text += "\nWaived violations (" + std::string(name) +
                        "): endpoints covered by a waiver:\n";
                std::vector<std::vector<std::string>> table;
                table.push_back({"Endpoint", "Slack (ns)", "Waiver"});
                for (const auto& entry : waived) {
                  table.push_back({entry.first.pin,
                                   FormatNum(entry.first.slack_ns),
                                   entry.second});
                }
                text += ReportClockRenderTable(std::move(table));
              };
          waived_timing("max_delay", setup_waived);
          waived_timing("min_delay", hold_waived);
          const auto waived_drc =
              [&text](const char* name, const char* unit,
                      const std::vector<std::pair<
                          analysis::ElectricalViolation, std::string>>&
                          waived) {
                if (waived.empty()) return;
                text += "\nWaived violations (" + std::string(name) +
                        "): pins covered by a waiver:\n";
                std::vector<std::vector<std::string>> table;
                table.push_back({"Pin", std::string("Slack (") + unit +
                                          ")",
                                 "Waiver"});
                for (const auto& entry : waived) {
                  table.push_back({entry.first.pin,
                                   FormatNum(entry.first.slack),
                                   entry.second});
                }
                text += ReportClockRenderTable(std::move(table));
              };
          waived_drc("max_transition", "ns", trans_waived);
          waived_drc("max_capacitance", "pF", cap_waived);
          waived_drc("max_fanout", "fanout", fanout_waived);
          text += "waivers unmatched: " +
                  WaiverUnmatchedNames(ctx.project.waivers,
                                       db::WaiverKind::kTiming,
                                       matched_waivers, today) +
                  "\n";
          if (verbose) {
            const auto render_worst_path =
                [&](analysis::CheckKind kind,
                    const std::vector<analysis::EndpointSlack>& violators,
                    const char* class_name)
                -> std::optional<CommandResult> {
              if (violators.empty()) return std::nullopt;
              analysis::PathReportRequest request;
              request.kind = kind;
              request.endpoint = violators[0].pin;
              request.max_paths = 1;
              const std::vector<analysis::SceneAnalysis> one_scene{
                  scene};
              const Result<std::vector<analysis::ScenePathReports>>
                  reported =
                      from_odb
                          ? service.ReportPaths(
                                *ctx.timing.odb, ctx.timing.sdc_path,
                                one_scene, request, ctx.timing.sdc_pin_map)
                          : service.ReportPaths(
                                analysis::VerilogDesign{
                                    ctx.timing.verilog_path,
                                    ctx.timing.top_cell,
                                    ctx.timing.sdc_path},
                                one_scene, request);
              if (!reported.ok()) return FromStatus(reported.status());
              if (!reported.value().empty() &&
                  !reported.value()[0].paths.empty()) {
                text += "\nWorst " + std::string(class_name) +
                        " path (" + violators[0].pin + "):\n";
                text += RenderPathReport(reported.value()[0].paths[0],
                                         columns, "full", 3);
              }
              return std::nullopt;
            };
            if (auto bad = render_worst_path(
                    analysis::CheckKind::kSetup,
                    setup_unwaived, "max_delay")) {
              return *bad;
            }
            if (auto bad = render_worst_path(
                    analysis::CheckKind::kHold,
                    hold_unwaived, "min_delay")) {
              return *bad;
            }
          }
        }
        if (opts.Seen("-file")) {
          const std::string file = *opts.Value("-file");
          std::ofstream out(file);
          if (!out) {
            return CommandResult::Fail(Diag::kIoError,
                                       "could not write file: " + file);
          }
          out << text;
          out.close();
          if (!out) {
            return CommandResult::Fail(Diag::kIoError,
                                       "could not write file: " + file);
          }
          payload += "\nfile=" + file;
        }
        payload += "\n" + text;
        return CommandResult::Ok(payload);
      });

  // ---- report_analysis_coverage (Immediate unit 7, review item I4)
  // ------
  // The coverage report: per check type, how many constrained pins
  // the timing engine actually tested and how many it left
  // untested, plus the per-pin detail form (PrimeTime T-2022.03
  // ch. 18/19 shape: tested/untested counts and percents per check
  // type, and the untested reason per pin). The check types EOS
  // can express and the engine evaluates: setup, hold, out_setup,
  // out_hold, recovery, removal, clock_gating_setup,
  // clock_gating_hold, no-change, min_pulse_width. A type EOS
  // cannot express (min_period, max_skew, clock_separation) is
  // never reported as untested: it is named on the "no checks
  // defined" line instead, and the full included/excluded table
  // lives in docs/report-analysis-coverage.md. Tested means a
  // constrained path end (or a min-pulse-width check) exists for
  // the pin; untested reasons are constant_disabled,
  // no_clock, no_startpoint_clock and no_paths, in that
  // precedence. -status_details tested|untested and -check_type
  // filter the detail table; -exclude_untested drops the untested
  // rows from the detail table only, the summary still counts
  // them. The command runs the analysis itself for the selected
  // scenes (it does not reuse a previous run_timing: the session
  // keeps no live engine), and registers one report binding per
  // scene through session/reports, like report_constraint.
  add("report_analysis_coverage",
      "report_analysis_coverage [-status_details tested|untested] "
      "[-check_type <type>] [-exclude_untested] [-scene <name>] "
      "[-file <path>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        static const char* kCheckTypes[] = {
            "setup",           "hold",
            "out_setup",       "out_hold",
            "recovery",        "removal",
            "clock_gating_setup", "clock_gating_hold",
            "no-change",       "min_pulse_width",
        };
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-status_details", 1, false},
                 {"-check_type", 1, false},
                 {"-exclude_untested", 0, false},
                 {"-scene", 1, false},
                 {"-file", 1, false}},
                "report_analysis_coverage", opts)) {
          return *bad;
        }
        if (!opts.Positionals().empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "report_analysis_coverage: unexpected positional "
              "argument: " +
                  opts.Positionals()[0]);
        }
        std::optional<std::string> status_details;
        if (opts.Seen("-status_details")) {
          status_details = *opts.Value("-status_details");
          if (*status_details != "tested" &&
              *status_details != "untested") {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "report_analysis_coverage: -status_details must be "
                "tested or untested, got: " +
                    *status_details);
          }
        }
        std::optional<std::string> check_type;
        if (opts.Seen("-check_type")) {
          check_type = *opts.Value("-check_type");
          bool known = false;
          for (const char* type : kCheckTypes) {
            if (*check_type == type) known = true;
          }
          if (!known) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "report_analysis_coverage: unknown check type: " +
                    *check_type +
                    " (setup, hold, out_setup, out_hold, recovery, "
                    "removal, clock_gating_setup, clock_gating_hold, "
                    "no-change, min_pulse_width)");
          }
        }
        const bool exclude_untested = opts.Has("-exclude_untested");
        bool from_odb = false;
        std::vector<analysis::SceneAnalysis> scenes;
        if (auto bad = BuildTimingScenes(ctx, from_odb, scenes)) {
          return *bad;
        }
        if (opts.Seen("-scene")) {
          const std::string wanted = *opts.Value("-scene");
          std::vector<analysis::SceneAnalysis> selected;
          for (const analysis::SceneAnalysis& scene : scenes) {
            if (scene.scenario.name == wanted) {
              selected.push_back(scene);
            }
          }
          if (selected.empty()) {
            return CommandResult::Fail(
                Diag::kNotFound,
                "unknown scenario: " + wanted);
          }
          scenes = std::move(selected);
        }
        analysis::TimingService service;
        const Result<std::vector<analysis::CoverageResult>> analyzed =
            from_odb
                ? service.AnalyzeCoverage(*ctx.timing.odb,
                                          ctx.timing.sdc_path, scenes,
                                          ctx.timing.sdc_pin_map)
                : service.AnalyzeCoverage(
                      analysis::VerilogDesign{ctx.timing.verilog_path,
                                              ctx.timing.top_cell,
                                              ctx.timing.sdc_path},
                      scenes);
        if (!analyzed.ok()) return FromStatus(analyzed.status());
        // One report binding per scene, registered through
        // session/reports at the current ledger revision. The
        // analysis completed, so the report's proof is pass: the
        // coverage counts are the measured result, whatever their
        // split.
        std::string payload = std::string("source=") +
                              (from_odb ? "odb" : "verilog") +
                              " scenes=" +
                              std::to_string(analyzed.value().size()) +
                              " revision=" +
                              std::to_string(
                                  ctx.project.ledger.current_revision());
        std::string text;
        for (std::size_t i = 0; i < analyzed.value().size(); ++i) {
          const analysis::SceneAnalysis& scene = scenes[i];
          const analysis::CoverageResult& result = analyzed.value()[i];
          const std::string report =
              "coverage_report_" + result.scenario.name;
          const Result<session::ArtifactId> artifact =
              ctx.reports.RegisterReport(ctx.project, report,
                                         session::ProofStatus::kPass,
                                         "NLDM");
          if (!artifact.ok()) return FromStatus(artifact.status());
          // Per-type counts in the fixed type order. The detail
          // rows arrive sorted by (pin, check type), so a row's
          // type index is found by a linear scan of ten names.
          // Waivers (waiver-model unit): an untested row a coverage
          // waiver covers is still untested; the type row carries
          // the waived count, and the detail row carries the
          // waiver name.
          const std::string today = db::TodayUtc();
          struct TypeCounts {
            std::size_t tested = 0;
            std::size_t untested = 0;
            std::size_t waived = 0;
          };
          std::vector<TypeCounts> counts(
              sizeof(kCheckTypes) / sizeof(kCheckTypes[0]));
          std::size_t total_tested = 0;
          std::size_t total_untested = 0;
          std::size_t total_waived = 0;
          std::vector<std::string> pin_waivers(result.pins.size(), "-");
          std::set<std::string> matched_waivers;
          for (std::size_t p = 0; p < result.pins.size(); ++p) {
            const analysis::CoveragePin& pin = result.pins[p];
            for (std::size_t t = 0; t < counts.size(); ++t) {
              if (pin.check_type == kCheckTypes[t]) {
                if (pin.tested) {
                  ++counts[t].tested;
                  ++total_tested;
                } else {
                  ++counts[t].untested;
                  ++total_untested;
                  const db::Waiver* waiver = WaiverFor(
                      ctx.project.waivers, db::WaiverKind::kCoverage,
                      pin.check_type, pin.pin, result.scenario.name,
                      today);
                  if (waiver != nullptr) {
                    ++counts[t].waived;
                    ++total_waived;
                    pin_waivers[p] = waiver->name;
                    matched_waivers.insert(waiver->name);
                  }
                }
                break;
              }
            }
          }
          payload += "\nscene=" + result.scenario.name +
                     " checks=" +
                     std::to_string(result.pins.size()) +
                     " tested=" + std::to_string(total_tested) +
                     " untested=" + std::to_string(total_untested) +
                     " report=" + report + " artifact=" +
                     std::to_string(artifact.value()) +
                     " waived=" + std::to_string(total_waived);
          for (std::size_t t = 0; t < counts.size(); ++t) {
            const std::size_t total =
                counts[t].tested + counts[t].untested;
            if (total == 0) continue;
            const double percent =
                static_cast<double>(counts[t].tested) * 100.0 /
                static_cast<double>(total);
            payload += "\nscene=" + result.scenario.name +
                       " type=" + kCheckTypes[t] +
                       " tested=" + std::to_string(counts[t].tested) +
                       " untested=" +
                       std::to_string(counts[t].untested) +
                       " percent=" + FormatFixed(percent, 1) +
                       " waived=" + std::to_string(counts[t].waived);
          }
          text += "\nScene: " + result.scenario.name + "\n";
          std::vector<std::vector<std::string>> summary;
          summary.push_back({"Check Type", "Tested", "Untested", "Waived",
                             "Tested %"});
          for (std::size_t t = 0; t < counts.size(); ++t) {
            const std::size_t total =
                counts[t].tested + counts[t].untested;
            if (total == 0) continue;
            const double percent =
                static_cast<double>(counts[t].tested) * 100.0 /
                static_cast<double>(total);
            summary.push_back({kCheckTypes[t],
                               std::to_string(counts[t].tested),
                               std::to_string(counts[t].untested),
                               std::to_string(counts[t].waived),
                               FormatFixed(percent, 1)});
          }
          text += ReportClockRenderTable(std::move(summary));
          std::string no_checks;
          for (std::size_t t = 0; t < counts.size(); ++t) {
            if (counts[t].tested + counts[t].untested == 0) {
              if (!no_checks.empty()) no_checks += ", ";
              no_checks += kCheckTypes[t];
            }
          }
          if (!no_checks.empty()) {
            text += "No checks defined: " + no_checks + ".\n";
          }
          // The detail table honors the filters; the summary
          // above still counts every defined check.
          const auto detail_shown =
              [&](const analysis::CoveragePin& pin) {
                if (check_type.has_value() &&
                    pin.check_type != *check_type) {
                  return false;
                }
                if (status_details.has_value() &&
                    ((pin.tested && *status_details != "tested") ||
                     (!pin.tested && *status_details != "untested"))) {
                  return false;
                }
                if (exclude_untested && !pin.tested) return false;
                return true;
              };
          std::vector<std::vector<std::string>> detail;
          detail.push_back({"Constrained Pin", "Related Pin",
                            "Check Type", "Untested Reason", "Waived"});
          for (std::size_t p = 0; p < result.pins.size(); ++p) {
            const analysis::CoveragePin& pin = result.pins[p];
            if (!detail_shown(pin)) continue;
            detail.push_back({pin.pin, pin.related_pin,
                              pin.check_type,
                              pin.tested ? "-"
                                         : pin.untested_reason,
                              pin_waivers[p]});
            payload += "\nscene=" + result.scenario.name +
                       " pin=" + pin.pin +
                       " related=" + pin.related_pin +
                       " type=" + pin.check_type +
                       " status=" + (pin.tested ? "tested" : "untested") +
                       " reason=" +
                       (pin.tested ? "-" : pin.untested_reason) +
                       " waived=" + pin_waivers[p];
          }
          text += ReportClockRenderTable(std::move(detail));
          text += "waivers unmatched: " +
                  WaiverUnmatchedNames(ctx.project.waivers,
                                       db::WaiverKind::kCoverage,
                                       matched_waivers, today) +
                  "\n";
        }
        if (opts.Seen("-file")) {
          const std::string file = *opts.Value("-file");
          std::ofstream out(file);
          if (!out) {
            return CommandResult::Fail(Diag::kIoError,
                                       "could not write file: " + file);
          }
          out << text;
          out.close();
          if (!out) {
            return CommandResult::Fail(Diag::kIoError,
                                       "could not write file: " + file);
          }
          payload += "\nfile=" + file;
        }
        payload += "\n" + text;
        return CommandResult::Ok(payload);
      });

  // ---- set_bottleneck_capture (Immediate unit 9, review item I9)
  // The bottleneck capture setting: PrimeTime's
  // timing_save_pin_arrival_and_slack as an EOS command, because
  // EOS has no variable mechanism. It must be set before the
  // timing update: run_timing saves the violating-endpoint worst
  // paths only while it is on, and report_bottleneck reads the
  // saved paths. Setting it after run_timing has no effect until
  // run_timing runs again.
  add("set_bottleneck_capture", "set_bottleneck_capture on|off",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad =
                ExpectCount(args, 1, "set_bottleneck_capture on|off")) {
          return *bad;
        }
        if (args[0] != "on" && args[0] != "off") {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "set_bottleneck_capture takes on or off, got: " + args[0]);
        }
        ctx.timing.bottleneck_capture = args[0] == "on";
        return CommandResult::Ok(std::string("bottleneck_capture=") +
                                 args[0]);
      });

  // ---- report_qor (Immediate unit 9, review item I9)
  // The quality-of-results report: per-group WNS/TNS and
  // violating-path counts for setup and hold, the cell census and
  // area, the DRC summary, and the compile CPU. TNS is reported
  // both ways and both numbers are shown, because they differ
  // when an endpoint belongs to several groups: the union TNS
  // counts each violating endpoint once (and equals the
  // run_timing total_negative_slack_ns by construction), the
  // every-group TNS counts it once per group it belongs to.
  // Compile CPU is the process CPU time of the synthesis runs in
  // this session (synth_map plus synth_opt); it is n/a when
  // neither has run.
  add("report_qor",
      "report_qor [-scene <name>] [-file <path>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-scene", 1, false}, {"-file", 1, false}},
                "report_qor", opts)) {
          return *bad;
        }
        if (!opts.Positionals().empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "report_qor: unexpected positional argument: " +
                  opts.Positionals()[0]);
        }
        bool from_odb = false;
        std::vector<analysis::SceneAnalysis> scenes;
        if (auto bad = BuildTimingScenes(ctx, from_odb, scenes)) {
          return *bad;
        }
        std::vector<analysis::SceneAnalysis> selected = scenes;
        if (opts.Seen("-scene")) {
          const std::string name = *opts.Value("-scene");
          std::vector<analysis::SceneAnalysis> picked;
          for (const analysis::SceneAnalysis& scene : scenes) {
            if (scene.scenario.name == name) picked.push_back(scene);
          }
          if (picked.empty()) {
            return CommandResult::Fail(
                Diag::kNotFound,
                "report_qor: unknown scenario: " + name);
          }
          selected = std::move(picked);
        }
        analysis::TimingService service;
        const Result<std::vector<analysis::QorResult>> analyzed =
            from_odb
                ? service.AnalyzeQor(*ctx.timing.odb, ctx.timing.sdc_path,
                                     selected, ctx.timing.sdc_pin_map)
                : service.AnalyzeQor(
                      analysis::VerilogDesign{ctx.timing.verilog_path,
                                              ctx.timing.top_cell,
                                              ctx.timing.sdc_path},
                      selected);
        if (!analyzed.ok()) return FromStatus(analyzed.status());
        std::string text;
        std::string payload;
        for (const analysis::QorResult& result : analyzed.value()) {
          const std::string report = "qor_report_" + result.scenario.name;
          const Result<session::ArtifactId> artifact = ctx.reports.RegisterReport(
              ctx.project, report, session::ProofStatus::kPass, "NLDM");
          if (!artifact.ok()) return FromStatus(artifact.status());
          // Per-group WNS/TNS and violating-path count, waiver
          // aware (waiver-model unit): WNS is the worst slack over
          // every UNWAIVED endpoint in the group, TNS the sum of
          // the negative unwaived ones, violating the unwaived
          // count, waived the count of violating endpoints a
          // waiver covers. A waiver only covers a violation: an
          // endpoint with non-negative slack is never waived and
          // stays in the WNS pool. WNS is empty when the group
          // has no unwaived endpoint at all.
          const std::string today = db::TodayUtc();
          const std::string scene_name = result.scenario.name;
          // The waivers that matched a violation in this scene,
          // for the footer.
          std::set<std::string> matched_waivers;
          struct GroupWaivedTns {
            std::optional<double> wns;
            double tns = 0.0;
            std::size_t violating = 0;
            std::size_t waived = 0;
          };
          const auto group_waived_tns =
              [&](const analysis::PathGroupResult& group,
                  const char* klass) {
                GroupWaivedTns out;
                bool first = true;
                for (const analysis::EndpointSlack& endpoint :
                     group.endpoints) {
                  const db::Waiver* waiver = nullptr;
                  if (endpoint.slack_ns < 0.0) {
                    waiver = WaiverFor(ctx.project.waivers,
                                       db::WaiverKind::kTiming, klass,
                                       endpoint.pin, scene_name, today);
                  }
                  if (waiver != nullptr) {
                    ++out.waived;
                    matched_waivers.insert(waiver->name);
                    continue;
                  }
                  if (first || endpoint.slack_ns < *out.wns) {
                    out.wns = endpoint.slack_ns;
                    first = false;
                  }
                  if (endpoint.slack_ns < 0.0) {
                    out.tns += endpoint.slack_ns;
                    ++out.violating;
                  }
                }
                return out;
              };
          // The union TNS counts each violating endpoint once,
          // however many groups it belongs to; the slack is a
          // property of the endpoint, so it is the same in every
          // group, and the minimum guards against any drift.
          // Waived endpoints are excluded from the union the same
          // way, and counted once per pin.
          const auto union_waived_tns =
              [&](const std::vector<analysis::PathGroupResult>& groups,
                  const char* klass) {
                std::map<std::string, double> by_pin;
                std::set<std::string> waived_pins;
                for (const analysis::PathGroupResult& group : groups) {
                  for (const analysis::EndpointSlack& endpoint :
                       group.endpoints) {
                    const db::Waiver* waiver = nullptr;
                    if (endpoint.slack_ns < 0.0) {
                      waiver = WaiverFor(ctx.project.waivers,
                                         db::WaiverKind::kTiming, klass,
                                         endpoint.pin, scene_name, today);
                    }
                    if (waiver != nullptr) {
                      waived_pins.insert(endpoint.pin);
                      matched_waivers.insert(waiver->name);
                      continue;
                    }
                    const auto [it, inserted] = by_pin.try_emplace(
                        endpoint.pin, endpoint.slack_ns);
                    if (!inserted) {
                      it->second =
                          std::min(it->second, endpoint.slack_ns);
                    }
                  }
                }
                double tns = 0.0;
                std::size_t violating = 0;
                for (const auto& entry : by_pin) {
                  const double slack = entry.second;
                  if (slack < 0.0) {
                    tns += slack;
                    ++violating;
                  }
                }
                return std::make_tuple(tns, violating,
                                       waived_pins.size());
              };
          const auto [setup_union_tns, setup_union_violating,
                      setup_union_waived] =
              union_waived_tns(result.setup_groups, "max_delay");
          const auto [hold_union_tns, hold_union_violating,
                      hold_union_waived] =
              union_waived_tns(result.hold_groups, "min_delay");
          double setup_every_tns = 0.0;
          std::size_t setup_every_violating = 0;
          std::size_t setup_every_waived = 0;
          for (const analysis::PathGroupResult& group :
               result.setup_groups) {
            const GroupWaivedTns stats =
                group_waived_tns(group, "max_delay");
            setup_every_tns += stats.tns;
            setup_every_violating += stats.violating;
            setup_every_waived += stats.waived;
          }
          double hold_every_tns = 0.0;
          std::size_t hold_every_violating = 0;
          std::size_t hold_every_waived = 0;
          for (const analysis::PathGroupResult& group :
               result.hold_groups) {
            const GroupWaivedTns stats =
                group_waived_tns(group, "min_delay");
            hold_every_tns += stats.tns;
            hold_every_violating += stats.violating;
            hold_every_waived += stats.waived;
          }
          const double compile_cpu =
              (ctx.synth.mapped_cpu_s >= 0.0 ? ctx.synth.mapped_cpu_s
                                             : 0.0) +
              (ctx.synth.opt_cpu_s >= 0.0 ? ctx.synth.opt_cpu_s : 0.0);
          const bool compile_recorded =
              ctx.synth.mapped_cpu_s >= 0.0 || ctx.synth.opt_cpu_s >= 0.0;
          payload += "\nscene=" + scene_name +
                     " setup_groups=" +
                     std::to_string(result.setup_groups.size()) +
                     " hold_groups=" +
                     std::to_string(result.hold_groups.size()) +
                     " union_tns=" + FormatNum(setup_union_tns) +
                     " union_endpoints=" +
                     std::to_string(setup_union_violating) +
                     " every_group_tns=" + FormatNum(setup_every_tns) +
                     " every_group_endpoints=" +
                     std::to_string(setup_every_violating) +
                     " hold_union_tns=" + FormatNum(hold_union_tns) +
                     " hold_union_endpoints=" +
                     std::to_string(hold_union_violating) +
                     " hold_every_group_tns=" +
                     FormatNum(hold_every_tns) +
                     " hold_every_group_endpoints=" +
                     std::to_string(hold_every_violating) +
                     " cells=" + std::to_string(result.total_cells) +
                     " area=" + FormatNum(result.total_area) +
                     " compile_cpu_s=" +
                     (compile_recorded ? FormatNum(compile_cpu) : "n/a") +
                     " report=" + report +
                     " artifact=" + std::to_string(artifact.value()) +
                     " union_waived=" +
                     std::to_string(setup_union_waived) +
                     " every_group_waived=" +
                     std::to_string(setup_every_waived) +
                     " hold_union_waived=" +
                     std::to_string(hold_union_waived) +
                     " hold_every_group_waived=" +
                     std::to_string(hold_every_waived);
          for (const analysis::PathGroupResult& group :
               result.setup_groups) {
            const GroupWaivedTns stats =
                group_waived_tns(group, "max_delay");
            payload += "\nscene=" + scene_name +
                       " group=" + group.name +
                       " check=setup wns=" +
                       (stats.wns.has_value() ? FormatNum(*stats.wns)
                                              : "none") +
                       " tns=" + FormatNum(stats.tns) +
                       " violating_paths=" +
                       std::to_string(stats.violating) +
                       " waived=" + std::to_string(stats.waived);
          }
          for (const analysis::PathGroupResult& group : result.hold_groups) {
            const GroupWaivedTns stats =
                group_waived_tns(group, "min_delay");
            payload += "\nscene=" + scene_name +
                       " group=" + group.name +
                       " check=hold wns=" +
                       (stats.wns.has_value() ? FormatNum(*stats.wns)
                                              : "none") +
                       " tns=" + FormatNum(stats.tns) +
                       " violating_paths=" +
                       std::to_string(stats.violating) +
                       " waived=" + std::to_string(stats.waived);
          }
          for (const analysis::CellTypeRow& row : result.cells) {
            payload += "\nscene=" + scene_name +
                       " cell=" + row.cell +
                       " count=" + std::to_string(row.count) +
                       " area=" + FormatNum(row.area);
          }
          // The DRC violator split, per check: violations and
          // worst slack are the unwaived numbers; a check with no
          // unwaived violation reports worst_slack=none (a check
          // with no limit at all still reports no limit).
          const auto drc_row = [&](const char* name,
                                   const analysis::ElectricalCheck& check,
                                   const std::vector<
                                       analysis::ElectricalViolation>&
                                       violators) {
            std::vector<analysis::ElectricalViolation> unwaived;
            std::vector<
                std::pair<analysis::ElectricalViolation, std::string>>
                waived;
            SplitDrcViolators(ctx.project.waivers, name, violators,
                              scene_name, today, unwaived, waived);
            for (const auto& entry : waived) {
              matched_waivers.insert(entry.second);
            }
            std::string worst;
            if (!check.has_limit) {
              worst = "no limit";
            } else if (unwaived.empty()) {
              worst = waived.empty()
                          ? FormatNum(check.worst_slack)
                          : "none";
            } else {
              worst = FormatNum(unwaived[0].slack);
            }
            payload += "\nscene=" + scene_name +
                       " drc=" + name +
                       " violations=" +
                       std::to_string(unwaived.size()) +
                       " worst_slack=" + worst +
                       " waived=" + std::to_string(waived.size());
          };
          drc_row("max_transition", result.max_transition_check,
                  result.max_transition_violators);
          drc_row("max_capacitance", result.max_capacitance_check,
                  result.max_capacitance_violators);
          drc_row("max_fanout", result.max_fanout_check,
                  result.max_fanout_violators);
          text += "\nScene: " + scene_name + "\n";
          const auto group_table = [&](const char* title,
                                       const std::vector<
                                           analysis::PathGroupResult>& groups,
                                       const char* klass,
                                       double union_tns_value,
                                       std::size_t union_violating,
                                       std::size_t union_waived,
                                       double every_tns_value,
                                       std::size_t every_violating,
                                       std::size_t every_waived) {
            text += title;
            std::vector<std::vector<std::string>> table;
            table.push_back({"Group", "WNS (ns)", "TNS (ns)",
                             "Violating paths", "Waived"});
            for (const analysis::PathGroupResult& group : groups) {
              const GroupWaivedTns stats =
                  group_waived_tns(group, klass);
              table.push_back({group.name,
                               stats.wns.has_value()
                                   ? FormatNum(*stats.wns)
                                   : "-",
                               FormatNum(stats.tns),
                               std::to_string(stats.violating),
                               std::to_string(stats.waived)});
            }
            if (groups.empty()) {
              table.push_back({"(no path groups)", "-", "-", "-", "-"});
            }
            text += ReportClockRenderTable(std::move(table));
            text += "TNS (union over " +
                    std::to_string(union_violating) +
                    " endpoints): " + FormatNum(union_tns_value) +
                    (union_waived == 0
                         ? ""
                         : " (" + std::to_string(union_waived) +
                               " waived)") +
                    "\n";
            text += "TNS (every group, " +
                    std::to_string(every_violating) +
                    " endpoints): " + FormatNum(every_tns_value) +
                    (every_waived == 0
                         ? ""
                         : " (" + std::to_string(every_waived) +
                               " waived)") +
                    "\n";
          };
          group_table("Path groups (setup):\n", result.setup_groups,
                      "max_delay", setup_union_tns, setup_union_violating,
                      setup_union_waived, setup_every_tns,
                      setup_every_violating, setup_every_waived);
          group_table("Path groups (hold):\n", result.hold_groups,
                      "min_delay", hold_union_tns, hold_union_violating,
                      hold_union_waived, hold_every_tns,
                      hold_every_violating, hold_every_waived);
          text += "Cells: " + std::to_string(result.total_cells) +
                  ", total area " + FormatNum(result.total_area) +
                  " (Liberty area units)\n";
          std::vector<std::vector<std::string>> cells;
          cells.push_back({"Cell Type", "Count", "Area"});
          for (const analysis::CellTypeRow& row : result.cells) {
            cells.push_back({row.cell, std::to_string(row.count),
                             FormatNum(row.area)});
          }
          if (result.cells.empty()) {
            cells.push_back({"(no cells)", "-", "-"});
          }
          text += ReportClockRenderTable(std::move(cells));
          text += "DRC summary:\n";
          std::vector<std::vector<std::string>> drc;
          drc.push_back({"Check", "Violations", "Waived", "Worst Slack"});
          const auto drc_text_row = [&](const char* name,
                                        const analysis::ElectricalCheck&
                                            check,
                                        const std::vector<
                                            analysis::ElectricalViolation>&
                                            violators) {
            std::vector<analysis::ElectricalViolation> unwaived;
            std::vector<
                std::pair<analysis::ElectricalViolation, std::string>>
                waived;
            SplitDrcViolators(ctx.project.waivers, name, violators,
                              scene_name, today, unwaived, waived);
            std::string worst;
            if (!check.has_limit) {
              worst = "no limit";
            } else if (unwaived.empty()) {
              worst = waived.empty()
                          ? FormatNum(check.worst_slack)
                          : "none";
            } else {
              worst = FormatNum(unwaived[0].slack);
            }
            drc.push_back({name, std::to_string(unwaived.size()),
                           std::to_string(waived.size()), worst});
          };
          drc_text_row("max_transition", result.max_transition_check,
                       result.max_transition_violators);
          drc_text_row("max_capacitance", result.max_capacitance_check,
                       result.max_capacitance_violators);
          drc_text_row("max_fanout", result.max_fanout_check,
                       result.max_fanout_violators);
          text += ReportClockRenderTable(std::move(drc));
          text += "waivers unmatched: " +
                  WaiverUnmatchedNames(ctx.project.waivers,
                                       db::WaiverKind::kTiming,
                                       matched_waivers, today) +
                  "\n";
          if (compile_recorded) {
            text += "Compile CPU: " + FormatNum(compile_cpu) +
                    " s (synth_map plus synth_opt)\n";
          } else {
            text += "Compile CPU: n/a (no synthesis run in this "
                    "session)\n";
          }
        }
        if (opts.Seen("-file")) {
          const std::string file = *opts.Value("-file");
          std::ofstream out(file);
          if (!out) {
            return CommandResult::Fail(Diag::kIoError,
                                       "could not write file: " + file);
          }
          out << text;
          out.close();
          if (!out) {
            return CommandResult::Fail(Diag::kIoError,
                                       "could not write file: " + file);
          }
          payload += "\nfile=" + file;
        }
        payload += "\n" + text;
        return CommandResult::Ok(payload);
      });

  // ---- report_bottleneck (Immediate unit 9, review item I9)
  // The bottleneck report: the cell instances ranked by the
  // number of violating worst paths passing through them. It
  // reads the paths the last timing update saved while the
  // capture was on (set_bottleneck_capture on, then run_timing):
  // it never re-runs timing, so the ranking is the design as of
  // that update. A cell counts once per path it lies on, however
  // many of the path's pins touch it; ties rank by worst slack,
  // then instance name. Without -scene the ranking pools the
  // captured paths of every scene.
  add("report_bottleneck",
      "report_bottleneck [-delay_type max|min] [-max_cells <n>] "
      "[-scene <name>] [-file <path>] [-paths <collection>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-delay_type", 1, false},
                 {"-max_cells", 1, false},
                 {"-scene", 1, false},
                 {"-file", 1, false},
                 {"-paths", 1, false}},
                "report_bottleneck", opts)) {
          return *bad;
        }
        if (!opts.Positionals().empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "report_bottleneck: unexpected positional argument: " +
                  opts.Positionals()[0]);
        }
        analysis::CheckKind kind = analysis::CheckKind::kSetup;
        if (opts.Seen("-delay_type")) {
          const std::string delay_type = *opts.Value("-delay_type");
          if (delay_type == "max") {
            kind = analysis::CheckKind::kSetup;
          } else if (delay_type == "min") {
            kind = analysis::CheckKind::kHold;
          } else {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "report_bottleneck: -delay_type must be max or min, "
                "got: " + delay_type);
          }
        }
        std::size_t max_cells = 10;
        if (opts.Seen("-max_cells")) {
          std::uint64_t parsed = 0;
          if (!ParseU64(*opts.Value("-max_cells"), parsed) ||
              parsed == 0) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "report_bottleneck: -max_cells must be a positive "
                "integer, got: " + *opts.Value("-max_cells"));
          }
          max_cells = static_cast<std::size_t>(parsed);
        }
        if (ctx.timing.last_results.empty() && !opts.Seen("-paths")) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no timing results: run eos::run_timing first");
        }
        if (!ctx.timing.last_capture_enabled && !opts.Seen("-paths")) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "bottleneck capture was off at the last timing update: "
              "run eos::set_bottleneck_capture on, then eos::run_timing "
              "again");
        }
        // -paths reads a path collection instead of the capture:
        // without it, the capture precondition above stands
        // unchanged. The ranking below reads `stored` either way.
        // A collection may mix kinds; only the requested kind's
        // paths rank, so a scene with no paths of that kind ranks
        // empty, exactly as a capture list with no paths does.
        std::vector<analysis::ScenePathReports> paths_from_collection;
        std::set<std::string> collection_scenes;
        std::string paths_handle;
        if (opts.Seen("-paths")) {
          paths_handle = *opts.Value("-paths");
          const auto hit = ctx.collections.find(paths_handle);
          if (hit == ctx.collections.end()) {
            return CommandResult::Fail(
                Diag::kNotFound,
                "report_bottleneck: unknown collection: " +
                    paths_handle);
          }
          std::map<std::string, analysis::ScenePathReports> by_scene;
          for (const CollectionMember& member : hit->second) {
            if (!member.IsPath()) {
              return CommandResult::Fail(
                  Diag::kInvalidArgument,
                  "report_bottleneck: -paths needs a path "
                  "collection, but " +
                      paths_handle + " holds " +
                      CollectionDisplayName(ctx, member) + " (" +
                      CollectionObjectClass(member) + ")");
            }
            collection_scenes.insert(member.path->scene);
            if (member.path->kind !=
                (kind == analysis::CheckKind::kHold ? "min" : "max")) {
              continue;
            }
            analysis::ScenePathReports& scene_paths =
                by_scene[member.path->scene];
            scene_paths.scenario.name = member.path->scene;
            scene_paths.paths.push_back(member.path->report);
          }
          for (auto& entry : by_scene) {
            paths_from_collection.push_back(std::move(entry.second));
          }
        }
        // The scene is resolved against the last timing results:
        // a scene that ran with no violations has no stored entry,
        // which ranks as empty, not as missing data. With -paths
        // it resolves against the collection's scenes instead.
        std::string report_scene = "all";
        if (opts.Seen("-scene")) {
          const std::string name = *opts.Value("-scene");
          bool known = false;
          if (opts.Seen("-paths")) {
            known = collection_scenes.count(name) != 0;
          } else {
            known = std::any_of(
                ctx.timing.last_results.begin(),
                ctx.timing.last_results.end(),
                [&](const analysis::SceneResult& result) {
                  return result.scenario.name == name;
                });
          }
          if (!known) {
            return CommandResult::Fail(
                Diag::kNotFound,
                "report_bottleneck: unknown scene: " + name);
          }
          report_scene = name;
        }
        const std::vector<analysis::ScenePathReports>& stored =
            opts.Seen("-paths")
                ? paths_from_collection
                : (kind == analysis::CheckKind::kSetup
                       ? ctx.timing.last_bottleneck_setup_paths
                       : ctx.timing.last_bottleneck_hold_paths);
        struct RankedCell {
          std::string instance;
          std::string cell;
          std::size_t paths = 0;
          double worst_slack = 0.0;
        };
        std::map<std::string, RankedCell> by_instance;
        std::size_t path_count = 0;
        for (const analysis::ScenePathReports& scene_paths : stored) {
          if (report_scene != "all" &&
              scene_paths.scenario.name != report_scene) {
            continue;
          }
          for (const analysis::PathReport& path : scene_paths.paths) {
            ++path_count;
            std::set<std::string> seen;
            for (const analysis::PathPoint& point : path.points) {
              if (point.instance.empty() ||
                  !seen.insert(point.instance).second) {
                continue;
              }
              RankedCell& cell = by_instance[point.instance];
              const bool first = cell.paths == 0;
              cell.instance = point.instance;
              if (cell.cell.empty()) cell.cell = point.cell;
              ++cell.paths;
              cell.worst_slack = first ? path.slack_ns
                                       : std::min(cell.worst_slack,
                                                  path.slack_ns);
            }
          }
        }
        std::vector<RankedCell> ranked;
        for (auto& entry : by_instance) ranked.push_back(entry.second);
        std::sort(ranked.begin(), ranked.end(),
                  [](const RankedCell& a, const RankedCell& b) {
                    if (a.paths != b.paths) return a.paths > b.paths;
                    if (a.worst_slack != b.worst_slack) {
                      return a.worst_slack < b.worst_slack;
                    }
                    return a.instance < b.instance;
                  });
        if (ranked.size() > max_cells) ranked.resize(max_cells);
        const std::string report = "bottleneck_report_" + report_scene;
        const Result<session::ArtifactId> artifact = ctx.reports.RegisterReport(
            ctx.project, report, session::ProofStatus::kPass, "NLDM");
        if (!artifact.ok()) return FromStatus(artifact.status());
        std::string payload =
            "\nscene=" + report_scene +
            " delay_type=" +
            (kind == analysis::CheckKind::kSetup ? "max" : "min") +
            " paths=" + std::to_string(path_count) +
            " cells=" + std::to_string(ranked.size()) +
            " report=" + report +
            " artifact=" + std::to_string(artifact.value());
        std::string text = "\nBottleneck (";
        text += kind == analysis::CheckKind::kSetup ? "setup" : "hold";
        text += ", " + std::to_string(path_count) +
                " violating paths, scene " + report_scene + "):\n";
        if (opts.Seen("-paths")) {
          text += "Ranking from the path collection " + paths_handle +
                  ".\n";
        } else {
          text += "Ranking from the paths saved by the last run_timing "
                  "with bottleneck capture on.\n";
        }
        std::vector<std::vector<std::string>> table;
        table.push_back({"Rank", "Cell Instance", "Cell Type", "Paths",
                         "Worst Slack (ns)"});
        for (std::size_t i = 0; i < ranked.size(); ++i) {
          const RankedCell& cell = ranked[i];
          table.push_back({std::to_string(i + 1), cell.instance, cell.cell,
                           std::to_string(cell.paths),
                           FormatNum(cell.worst_slack)});
          payload += "\nscene=" + report_scene +
                     " rank=" + std::to_string(i + 1) +
                     " cell=" + cell.instance +
                     " type=" + cell.cell +
                     " paths=" + std::to_string(cell.paths) +
                     " worst_slack=" + FormatNum(cell.worst_slack);
        }
        if (ranked.empty()) {
          table.push_back({"-", "(no violating paths captured)", "-", "-",
                           "-"});
        }
        text += ReportClockRenderTable(std::move(table));
        if (opts.Seen("-file")) {
          const std::string file = *opts.Value("-file");
          std::ofstream out(file);
          if (!out) {
            return CommandResult::Fail(Diag::kIoError,
                                       "could not write file: " + file);
          }
          out << text;
          out.close();
          if (!out) {
            return CommandResult::Fail(Diag::kIoError,
                                       "could not write file: " + file);
          }
          payload += "\nfile=" + file;
        }
        payload += "\n" + text;
        return CommandResult::Ok(payload);
      });

  // ---- Check-specific reports (Immediate unit 10, review item
  // T8) ---------------------------------------------------------
  // Five from-scratch reports over the timing session, all run
  // through one TimingService::AnalyzeCheckReports call per
  // scene (one engine session per scene, exactly as report_qor):
  // report_global_timing (the worst path of every path group),
  // report_global_slack (the worst slack of every constrained
  // endpoint pin), report_min_period (the smallest period each
  // clock can close at), report_min_pulse_width (the measured
  // pulse widths against their minimums), and
  // report_clock_gating_check (the setup and hold slacks of
  // every gated-clock enable). Every value is measured by the
  // engine under the SDC file the session read: nothing is
  // invented, and a check the engine did not evaluate is
  // reported as not evaluated, never as a pass. The margins the
  // gating and pulse-width checks are measured against come
  // from that SDC file; EOS-native set_clock_gating_check and
  // set_min_pulse_width rows live in the session constraint set
  // and reach the engine only after write_sdc and a fresh
  // read_sdc, exactly as report_clock documents for clocks.

  // ---- report_global_timing (Immediate unit 10, review item
  // T8) ---------------------------------------------------------
  // The global timing summary: the design-wide worst slack and
  // total negative slack (the union over every constrained
  // endpoint, so they equal the run_timing scalars), then the
  // worst path of every path group for the selected check kinds.
  // The worst path of a group is the worst path to the group's
  // worst endpoint: the startpoint names the launch, the slack
  // is the group's WNS.
  add("report_global_timing",
      "report_global_timing [-delay_type max|min] [-scene <name>] "
      "[-file <path>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-delay_type", 1, false},
                 {"-scene", 1, false},
                 {"-file", 1, false}},
                "report_global_timing", opts)) {
          return *bad;
        }
        if (!opts.Positionals().empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "report_global_timing: unexpected positional argument: " +
                  opts.Positionals()[0]);
        }
        std::optional<analysis::CheckKind> kind;
        if (auto bad = ParseCheckDelayType(opts, "report_global_timing",
                                           kind)) {
          return *bad;
        }
        std::vector<analysis::SceneAnalysis> scenes;
        std::vector<analysis::CheckReportsResult> analyzed;
        if (auto bad = AnalyzeCheckReportsScenes(
                ctx, "report_global_timing", opts, scenes, analyzed)) {
          return *bad;
        }
        const auto union_slack =
            [](const std::vector<analysis::EndpointSlack>& endpoints) {
              std::optional<double> worst;
              double tns = 0.0;
              std::size_t violating = 0;
              for (const analysis::EndpointSlack& endpoint : endpoints) {
                if (!worst.has_value() ||
                    endpoint.slack_ns < *worst) {
                  worst = endpoint.slack_ns;
                }
                if (endpoint.slack_ns < 0.0) {
                  tns += endpoint.slack_ns;
                  ++violating;
                }
              }
              return std::make_tuple(worst, tns, violating);
            };
        const auto slack_text = [](const std::optional<double>& slack) {
          return slack.has_value() ? FormatNum(*slack)
                                   : std::string("-");
        };
        std::string payload =
            std::string("scenes=") + std::to_string(analyzed.size()) +
            " revision=" +
            std::to_string(ctx.project.ledger.current_revision());
        std::string text;
        for (const analysis::CheckReportsResult& result :
             analyzed) {
          const std::string report =
              "global_timing_report_" + result.scenario.name;
          const Result<session::ArtifactId> artifact =
              ctx.reports.RegisterReport(ctx.project, report,
                                         session::ProofStatus::kPass,
                                         "NLDM");
          if (!artifact.ok()) return FromStatus(artifact.status());
          const auto [setup_worst, setup_tns, setup_violating] =
              union_slack(result.setup_endpoints);
          const auto [hold_worst, hold_tns, hold_violating] =
              union_slack(result.hold_endpoints);
          payload += "\nscene=" + result.scenario.name +
                     " setup_wns=" + slack_text(setup_worst) +
                     " setup_tns=" + FormatNum(setup_tns) +
                     " setup_violating=" +
                     std::to_string(setup_violating) +
                     " hold_wns=" + slack_text(hold_worst) +
                     " hold_tns=" + FormatNum(hold_tns) +
                     " hold_violating=" +
                     std::to_string(hold_violating) +
                     " report=" + report +
                     " artifact=" + std::to_string(artifact.value());
          text += "\nGlobal timing (scene " + result.scenario.name +
                  "):\n";
          text += "Setup WNS " + slack_text(setup_worst) + " ns, TNS " +
                  FormatNum(setup_tns) + " ns, " +
                  std::to_string(setup_violating) +
                  " violating endpoints.\n";
          text += "Hold WNS " + slack_text(hold_worst) + " ns, TNS " +
                  FormatNum(hold_tns) + " ns, " +
                  std::to_string(hold_violating) +
                  " violating endpoints.\n";
          const auto render_kind =
              [&](const char* label, analysis::CheckKind wanted,
                  const std::vector<analysis::GroupWorstPath>& paths) {
                if (kind.has_value() && *kind != wanted) return;
                text += std::string("Worst paths (") + label + "):\n";
                std::vector<std::vector<std::string>> table;
                table.push_back({"Group", "WNS (ns)", "Worst endpoint",
                                 "Startpoint", "Slack (ns)"});
                for (const analysis::GroupWorstPath& entry : paths) {
                  table.push_back(
                      {entry.group, FormatNum(entry.path.slack_ns),
                       entry.path.endpoint, entry.path.startpoint,
                       FormatNum(entry.path.slack_ns)});
                  payload += "\nscene=" + result.scenario.name +
                             " group=" + entry.group +
                             " check=" + label +
                             " endpoint=" + entry.path.endpoint +
                             " startpoint=" + entry.path.startpoint +
                             " slack=" + FormatNum(entry.path.slack_ns);
                }
                if (paths.empty()) {
                  table.push_back({"-", "-", "(no constrained endpoints)",
                                   "-", "-"});
                }
                text += ReportClockRenderTable(std::move(table));
              };
          render_kind("setup", analysis::CheckKind::kSetup,
                      result.setup_group_paths);
          render_kind("hold", analysis::CheckKind::kHold,
                      result.hold_group_paths);
        }
        if (auto bad = WriteCheckReportFile(opts, text)) return *bad;
        if (opts.Seen("-file")) {
          payload += "\nfile=" + *opts.Value("-file");
        }
        payload += "\n" + text;
        return CommandResult::Ok(payload);
      });

  // ---- report_global_slack (Immediate unit 10, review item
  // T8) ---------------------------------------------------------
  // The per-pin slack table: every constrained endpoint pin
  // with its worst slack for the selected check kinds, worst
  // first. This is the report that names every pin that
  // violates, not just the worst one per group: an endpoint
  // that meets timing appears too, so a clean design reports
  // its margins rather than an empty table.
  add("report_global_slack",
      "report_global_slack [-delay_type max|min] "
      "[-slack_lesser_than <ns>] [-scene <name>] [-file <path>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-delay_type", 1, false},
                 {"-slack_lesser_than", 1, false},
                 {"-scene", 1, false},
                 {"-file", 1, false}},
                "report_global_slack", opts)) {
          return *bad;
        }
        if (!opts.Positionals().empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "report_global_slack: unexpected positional argument: " +
                  opts.Positionals()[0]);
        }
        std::optional<analysis::CheckKind> kind;
        if (auto bad =
                ParseCheckDelayType(opts, "report_global_slack", kind)) {
          return *bad;
        }
        std::optional<double> ceiling;
        if (opts.Seen("-slack_lesser_than")) {
          double value = 0.0;
          if (auto bad = ParseOptDouble(opts, "-slack_lesser_than",
                                        "report_global_slack", value)) {
            return *bad;
          }
          ceiling = value;
        }
        std::vector<analysis::SceneAnalysis> scenes;
        std::vector<analysis::CheckReportsResult> analyzed;
        if (auto bad = AnalyzeCheckReportsScenes(
                ctx, "report_global_slack", opts, scenes, analyzed)) {
          return *bad;
        }
        std::string payload =
            std::string("scenes=") + std::to_string(analyzed.size()) +
            " revision=" +
            std::to_string(ctx.project.ledger.current_revision());
        std::string text;
        for (const analysis::CheckReportsResult& result :
             analyzed) {
          const std::string report =
              "global_slack_report_" + result.scenario.name;
          const Result<session::ArtifactId> artifact =
              ctx.reports.RegisterReport(ctx.project, report,
                                         session::ProofStatus::kPass,
                                         "NLDM");
          if (!artifact.ok()) return FromStatus(artifact.status());
          payload += "\nscene=" + result.scenario.name +
                     " report=" + report +
                     " artifact=" + std::to_string(artifact.value());
          text += "\nGlobal slack (scene " + result.scenario.name +
                  "):\n";
          const auto render_kind =
              [&](const char* label, analysis::CheckKind wanted,
                  const std::vector<analysis::EndpointSlack>& endpoints) {
                if (kind.has_value() && *kind != wanted) return;
                std::size_t violating = 0;
                for (const analysis::EndpointSlack& endpoint :
                     endpoints) {
                  if (endpoint.slack_ns < 0.0) ++violating;
                }
                text += std::string("Endpoints (") + label + "): " +
                        std::to_string(endpoints.size()) +
                        " endpoints, " + std::to_string(violating) +
                        " violating";
                if (ceiling.has_value()) {
                  text += ", slack below " + FormatNum(*ceiling) + " ns";
                }
                text += ".\n";
                std::vector<std::vector<std::string>> table;
                table.push_back({"Endpoint pin", "Slack (ns)"});
                std::size_t shown = 0;
                for (const analysis::EndpointSlack& endpoint :
                     endpoints) {
                  if (ceiling.has_value() &&
                      endpoint.slack_ns >= *ceiling) {
                    continue;
                  }
                  table.push_back(
                      {endpoint.pin, FormatNum(endpoint.slack_ns)});
                  payload += "\nscene=" + result.scenario.name +
                             " check=" + label +
                             " pin=" + endpoint.pin +
                             " slack=" + FormatNum(endpoint.slack_ns);
                  ++shown;
                }
                if (shown == 0) {
                  table.push_back(
                      {"-", "(no endpoints pass the selection)"});
                }
                text += ReportClockRenderTable(std::move(table));
                payload += "\nscene=" + result.scenario.name +
                           " check=" + label +
                           " endpoints=" + std::to_string(shown) +
                           " violating=" + std::to_string(violating);
              };
          render_kind("setup", analysis::CheckKind::kSetup,
                      result.setup_endpoints);
          render_kind("hold", analysis::CheckKind::kHold,
                      result.hold_endpoints);
        }
        if (auto bad = WriteCheckReportFile(opts, text)) return *bad;
        if (opts.Seen("-file")) {
          payload += "\nfile=" + *opts.Value("-file");
        }
        payload += "\n" + text;
        return CommandResult::Ok(payload);
      });

  // ---- report_min_period (Immediate unit 10, review item T8)
  // ------------------------------------------------------------
  // The minimum period each clock can close at: for every
  // clock, period minus the worst setup slack of the clock's
  // setup group. One row per clock (its worst endpoint) by
  // default; -verbose lists every endpoint of each clock's
  // group. A clock with no setup group (no constrained
  // endpoints) yields no row: the report says so instead of
  // inventing a period. Endpoints reassigned to a named
  // group_path are not in their clock group, so they do not
  // contribute to the clock's minimum period. Setup only:
  // hold slack does not depend on the period.
  add("report_min_period",
      "report_min_period [-verbose] [-scene <name>] [-file <path>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-verbose", 0, false},
                 {"-scene", 1, false},
                 {"-file", 1, false}},
                "report_min_period", opts)) {
          return *bad;
        }
        if (!opts.Positionals().empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "report_min_period: unexpected positional argument: " +
                  opts.Positionals()[0]);
        }
        const bool verbose = opts.Has("-verbose");
        std::vector<analysis::SceneAnalysis> scenes;
        std::vector<analysis::CheckReportsResult> analyzed;
        if (auto bad = AnalyzeCheckReportsScenes(
                ctx, "report_min_period", opts, scenes, analyzed)) {
          return *bad;
        }
        std::string payload =
            std::string("scenes=") + std::to_string(analyzed.size()) +
            " revision=" +
            std::to_string(ctx.project.ledger.current_revision());
        std::string text;
        for (const analysis::CheckReportsResult& result :
             analyzed) {
          const std::string report =
              "min_period_report_" + result.scenario.name;
          const Result<session::ArtifactId> artifact =
              ctx.reports.RegisterReport(ctx.project, report,
                                         session::ProofStatus::kPass,
                                         "NLDM");
          if (!artifact.ok()) return FromStatus(artifact.status());
          std::size_t violating = 0;
          std::optional<double> worst_slack;
          for (const analysis::MinPeriodClockRow& row :
               result.min_period_clocks) {
            if (row.slack_ns < 0.0) ++violating;
            if (!worst_slack.has_value() ||
                row.slack_ns < *worst_slack) {
              worst_slack = row.slack_ns;
            }
          }
          payload += "\nscene=" + result.scenario.name +
                     " checks=" +
                     std::to_string(result.min_period_clocks.size()) +
                     " violating=" + std::to_string(violating) +
                     " worst_slack=" +
                     (worst_slack.has_value() ? FormatNum(*worst_slack)
                                              : std::string("-")) +
                     " report=" + report +
                     " artifact=" + std::to_string(artifact.value());
          text += "\nMinimum period (scene " + result.scenario.name +
                  "): " +
                  std::to_string(result.min_period_clocks.size()) +
                  " checks, " + std::to_string(violating) +
                  " violating";
          if (worst_slack.has_value()) {
            text += ", worst slack " + FormatNum(*worst_slack) + " ns";
          }
          text += ".\n";
          if (result.min_period_clocks.empty()) {
            text += "No min-period checks evaluated: no clock has a "
                    "setup group with constrained endpoints.\n";
          } else if (verbose) {
            std::vector<std::vector<std::string>> table;
            table.push_back({"Pin", "Clock", "Period (ns)",
                             "Min period (ns)", "Slack (ns)"});
            for (const analysis::MinPeriodEndpointRow& row :
                 result.min_period_endpoints) {
              table.push_back({row.pin, row.clock,
                               FormatNum(row.period_ns),
                               FormatNum(row.min_period_ns),
                               FormatNum(row.slack_ns)});
              payload += "\nscene=" + result.scenario.name +
                         " pin=" + row.pin +
                         " clock=" + row.clock +
                         " period=" + FormatNum(row.period_ns) +
                         " min_period=" +
                         FormatNum(row.min_period_ns) +
                         " slack=" + FormatNum(row.slack_ns);
            }
            text += ReportClockRenderTable(std::move(table));
          } else {
            // One row per clock: its worst endpoint. The rows
            // arrive worst slack first, already per clock.
            std::vector<std::vector<std::string>> table;
            table.push_back({"Clock", "Period (ns)",
                             "Min period (ns)", "Slack (ns)",
                             "Worst pin"});
            for (const analysis::MinPeriodClockRow& row :
                 result.min_period_clocks) {
              table.push_back({row.clock,
                               FormatNum(row.period_ns),
                               FormatNum(row.min_period_ns),
                               FormatNum(row.slack_ns), row.worst_pin});
              payload += "\nscene=" + result.scenario.name +
                         " clock=" + row.clock +
                         " period=" + FormatNum(row.period_ns) +
                         " min_period=" +
                         FormatNum(row.min_period_ns) +
                         " slack=" + FormatNum(row.slack_ns) +
                         " worst_pin=" + row.worst_pin;
            }
            text += ReportClockRenderTable(std::move(table));
          }
        }
        if (auto bad = WriteCheckReportFile(opts, text)) return *bad;
        if (opts.Seen("-file")) {
          payload += "\nfile=" + *opts.Value("-file");
        }
        payload += "\n" + text;
        return CommandResult::Ok(payload);
      });

  // ---- report_min_pulse_width (Immediate unit 10, review item
  // T8) ---------------------------------------------------------
  // The minimum-pulse-width checks: every evaluated clock
  // pulse, its measured width against the required minimum,
  // worst slack first. A pin with a minimum-width constraint
  // but no evaluated pulse (no clock path, or no close path)
  // is listed separately as defined but not evaluated, with
  // the coverage reason: a missing row is never presented as
  // a pass.
  add("report_min_pulse_width",
      "report_min_pulse_width [-violators] [-scene <name>] "
      "[-file <path>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-violators", 0, false},
                 {"-scene", 1, false},
                 {"-file", 1, false}},
                "report_min_pulse_width", opts)) {
          return *bad;
        }
        if (!opts.Positionals().empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "report_min_pulse_width: unexpected positional "
              "argument: " + opts.Positionals()[0]);
        }
        const bool violators_only = opts.Has("-violators");
        std::vector<analysis::SceneAnalysis> scenes;
        std::vector<analysis::CheckReportsResult> analyzed;
        if (auto bad = AnalyzeCheckReportsScenes(
                ctx, "report_min_pulse_width", opts, scenes, analyzed)) {
          return *bad;
        }
        std::string payload =
            std::string("scenes=") + std::to_string(analyzed.size()) +
            " revision=" +
            std::to_string(ctx.project.ledger.current_revision());
        std::string text;
        for (const analysis::CheckReportsResult& result :
             analyzed) {
          const std::string report =
              "min_pulse_width_report_" + result.scenario.name;
          const Result<session::ArtifactId> artifact =
              ctx.reports.RegisterReport(ctx.project, report,
                                         session::ProofStatus::kPass,
                                         "NLDM");
          if (!artifact.ok()) return FromStatus(artifact.status());
          std::size_t violating = 0;
          std::optional<double> worst_slack;
          for (const analysis::MinPulseWidthCheck& check :
               result.min_pulse_width_checks) {
            if (check.slack_ns < 0.0) ++violating;
            if (!worst_slack.has_value() ||
                check.slack_ns < *worst_slack) {
              worst_slack = check.slack_ns;
            }
          }
          // Defined but not evaluated: a min-pulse-width
          // coverage row that was never tested, with its
          // reason. Evaluated checks are exactly the tested
          // rows, so this is the complement.
          std::vector<const analysis::CoveragePin*> unevaluated;
          for (const analysis::CoveragePin& row :
               result.coverage_pins) {
            if (row.check_type == "min_pulse_width" && !row.tested) {
              unevaluated.push_back(&row);
            }
          }
          payload += "\nscene=" + result.scenario.name +
                     " checks=" +
                     std::to_string(
                         result.min_pulse_width_checks.size()) +
                     " violating=" + std::to_string(violating) +
                     " worst_slack=" +
                     (worst_slack.has_value() ? FormatNum(*worst_slack)
                                              : std::string("-")) +
                     " unevaluated=" +
                     std::to_string(unevaluated.size()) +
                     " report=" + report +
                     " artifact=" + std::to_string(artifact.value());
          text += "\nMinimum pulse width (scene " +
                  result.scenario.name + "): " +
                  std::to_string(result.min_pulse_width_checks.size()) +
                  " checks, " + std::to_string(violating) +
                  " violating";
          if (worst_slack.has_value()) {
            text += ", worst slack " + FormatNum(*worst_slack) + " ns";
          }
          text += ".\n";
          std::vector<std::vector<std::string>> table;
          table.push_back({"Pin", "Transition", "Width (ns)",
                           "Min width (ns)", "Slack (ns)"});
          std::size_t shown = 0;
          for (const analysis::MinPulseWidthCheck& check :
               result.min_pulse_width_checks) {
            if (violators_only && check.slack_ns >= 0.0) continue;
            table.push_back({check.pin, check.transition,
                             FormatNum(check.width_ns),
                             FormatNum(check.min_width_ns),
                             FormatNum(check.slack_ns)});
            payload += "\nscene=" + result.scenario.name +
                       " pin=" + check.pin +
                       " transition=" + check.transition +
                       " width=" + FormatNum(check.width_ns) +
                       " min_width=" + FormatNum(check.min_width_ns) +
                       " slack=" + FormatNum(check.slack_ns);
            ++shown;
          }
          if (shown == 0) {
            table.push_back({"-", "-", "(no checks pass the selection)",
                             "-", "-"});
          }
          text += ReportClockRenderTable(std::move(table));
          if (!unevaluated.empty()) {
            text += "Defined but not evaluated:\n";
            std::vector<std::vector<std::string>> unevaluated_table;
            unevaluated_table.push_back({"Pin", "Reason"});
            for (const analysis::CoveragePin* row : unevaluated) {
              unevaluated_table.push_back(
                  {row->pin, row->untested_reason});
              payload += "\nscene=" + result.scenario.name +
                         " unevaluated_pin=" + row->pin +
                         " reason=" + row->untested_reason;
            }
            text += ReportClockRenderTable(std::move(unevaluated_table));
          }
        }
        if (auto bad = WriteCheckReportFile(opts, text)) return *bad;
        if (opts.Seen("-file")) {
          payload += "\nfile=" + *opts.Value("-file");
        }
        payload += "\n" + text;
        return CommandResult::Ok(payload);
      });

  // ---- report_clock_gating_check (Immediate unit 10, review
  // item T8) ----------------------------------------------------
  // The clock-gating checks: every gated-clock enable the
  // engine recognizes, with the setup and hold slacks the
  // engine measured for it. The enable pin and its gated clock
  // pin come from the analysis coverage (the coverage row
  // names both); the slacks come from the gated-clock path
  // group, whose endpoint is the enable pin. A defined check
  // the engine never evaluated (no clocked path reaches the
  // enable) is listed with its coverage reason and no slack,
  // never as a pass.
  add("report_clock_gating_check",
      "report_clock_gating_check [-scene <name>] [-file <path>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-scene", 1, false}, {"-file", 1, false}},
                "report_clock_gating_check", opts)) {
          return *bad;
        }
        if (!opts.Positionals().empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "report_clock_gating_check: unexpected positional "
              "argument: " + opts.Positionals()[0]);
        }
        std::vector<analysis::SceneAnalysis> scenes;
        std::vector<analysis::CheckReportsResult> analyzed;
        if (auto bad = AnalyzeCheckReportsScenes(
                ctx, "report_clock_gating_check", opts, scenes,
                analyzed)) {
          return *bad;
        }
        std::string payload =
            std::string("scenes=") + std::to_string(analyzed.size()) +
            " revision=" +
            std::to_string(ctx.project.ledger.current_revision());
        std::string text;
        for (const analysis::CheckReportsResult& result :
             analyzed) {
          const std::string report =
              "clock_gating_check_report_" + result.scenario.name;
          const Result<session::ArtifactId> artifact =
              ctx.reports.RegisterReport(ctx.project, report,
                                         session::ProofStatus::kPass,
                                         "NLDM");
          if (!artifact.ok()) return FromStatus(artifact.status());
          // The defined checks: one coverage row per (enable,
          // kind); the setup and hold rows of one enable share
          // the pin, the gated clock pin, and the tested state.
          struct GatingCheck {
            std::string enable;
            std::string clock = "-";
            bool tested = false;
            std::string reason;
            std::optional<double> setup_slack;
            std::optional<double> hold_slack;
          };
          std::map<std::string, GatingCheck> by_enable;
          for (const analysis::CoveragePin& row :
               result.coverage_pins) {
            if (row.check_type != "clock_gating_setup" &&
                row.check_type != "clock_gating_hold") {
              continue;
            }
            GatingCheck& check = by_enable[row.pin];
            check.enable = row.pin;
            check.clock = row.related_pin;
            check.tested = row.tested;
            if (!row.tested) check.reason = row.untested_reason;
          }
          // The measured slacks: the gated-clock path group,
          // whose endpoint is the enable pin, per check kind.
          const auto add_group_slack =
              [&by_enable](
                  const std::vector<analysis::PathGroupResult>& groups,
                  bool setup) {
                for (const analysis::PathGroupResult& group : groups) {
                  if (group.name != "gated clock") continue;
                  for (const analysis::EndpointSlack& endpoint :
                       group.endpoints) {
                    GatingCheck& check = by_enable[endpoint.pin];
                    check.enable = endpoint.pin;
                    if (setup) {
                      check.setup_slack = endpoint.slack_ns;
                    } else {
                      check.hold_slack = endpoint.slack_ns;
                    }
                  }
                }
              };
          add_group_slack(result.setup_groups, true);
          add_group_slack(result.hold_groups, false);
          std::size_t tested = 0;
          std::size_t violating = 0;
          for (const auto& entry : by_enable) {
            const GatingCheck& check = entry.second;
            if (check.tested) ++tested;
            if ((check.setup_slack.has_value() &&
                 *check.setup_slack < 0.0) ||
                (check.hold_slack.has_value() &&
                 *check.hold_slack < 0.0)) {
              ++violating;
            }
          }
          payload += "\nscene=" + result.scenario.name +
                     " checks=" + std::to_string(by_enable.size()) +
                     " tested=" + std::to_string(tested) +
                     " violating=" + std::to_string(violating) +
                     " report=" + report +
                     " artifact=" + std::to_string(artifact.value());
          text += "\nClock gating checks (scene " +
                  result.scenario.name + "): " +
                  std::to_string(by_enable.size()) + " checks, " +
                  std::to_string(tested) + " evaluated, " +
                  std::to_string(violating) + " violating.\n";
          if (by_enable.empty()) {
            text += "No clock-gating checks defined: no gated-clock "
                    "enable in the design.\n";
          } else {
            std::vector<std::vector<std::string>> table;
            table.push_back({"Enable pin", "Gated clock pin",
                             "Setup slack (ns)", "Hold slack (ns)",
                             "Status"});
            for (const auto& entry : by_enable) {
              const GatingCheck& check = entry.second;
              const std::string setup =
                  check.setup_slack.has_value()
                      ? FormatNum(*check.setup_slack)
                      : std::string("-");
              const std::string hold =
                  check.hold_slack.has_value()
                      ? FormatNum(*check.hold_slack)
                      : std::string("-");
              const std::string status =
                  check.tested ? "tested"
                               : "untested: " + check.reason;
              table.push_back({check.enable, check.clock, setup, hold,
                               status});
              payload += "\nscene=" + result.scenario.name +
                         " enable=" + check.enable +
                         " clock=" + check.clock +
                         " setup_slack=" + setup +
                         " hold_slack=" + hold + " status=" + status;
            }
            text += ReportClockRenderTable(std::move(table));
            // A tested check with no measured slack is
            // unmeasured, not passing: the engine produced no
            // gated-clock path end for this session, so there
            // is no slack to report. Say so plainly instead of
            // letting the dash read as a pass.
            std::size_t unmeasured = 0;
            for (const auto& entry : by_enable) {
              const GatingCheck& check = entry.second;
              if (check.tested &&
                  (!check.setup_slack.has_value() ||
                   !check.hold_slack.has_value())) {
                ++unmeasured;
              }
            }
            if (unmeasured > 0) {
              text += "Note: " + std::to_string(unmeasured) +
                      " tested check(s) have no measured slack: the "
                      "engine produced no gated-clock path end for "
                      "this session.\n";
            }
          }
        }
        if (auto bad = WriteCheckReportFile(opts, text)) return *bad;
        if (opts.Seen("-file")) {
          payload += "\nfile=" + *opts.Value("-file");
        }
        payload += "\n" + text;
        return CommandResult::Ok(payload);
      });

  // ---- timing_summary (full-flow GUI unit F2) --------------------
  // The structured timing query the GUI Timing panel reads: one
  // payload with the per-scene slack summary from the last
  // run_timing, the clock table from the session constraint set,
  // the worst-violator table from the same results, the worst
  // paths across endpoints (worst first) from the timing
  // service, the coverage summary, and the QoR numbers. It is a
  // query, not a report: it runs no report binding, writes no
  // file, and changes no session state. The worst paths come
  // from the TimingService analysis (ReportPaths), never from
  // report_timing text; the coverage and QoR rows come from the
  // same service (AnalyzeCoverage, AnalyzeQor). Like its sibling
  // reports it runs the analysis itself for the selected scenes:
  // the session keeps no live engine, so a query cannot reuse
  // one. That costs one engine session per scene for the paths,
  // one for coverage, and one for QoR, on top of the stored
  // last_results the summary reads; the GUI refreshes the panel
  // only when the timing inputs change, so a plain refresh never
  // pays it twice. The scenes reported are the scenes of the
  // last run_timing: a scenario added after that run is not
  // shown until run_timing runs again. -max_paths caps the
  // worst paths per check per scene (default 5); -scene limits
  // the payload to one scene.
  add("timing_summary", "timing_summary [-max_paths N] [-scene <name>]",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        SdcOptions opts;
        if (auto bad = SdcOptions::Parse(
                args,
                {{"-max_paths", 1, false}, {"-scene", 1, false}},
                "timing_summary", opts)) {
          return *bad;
        }
        if (!opts.Positionals().empty()) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "timing_summary: unexpected positional argument: " +
                  opts.Positionals()[0]);
        }
        std::size_t max_paths = 5;
        if (opts.Seen("-max_paths")) {
          std::uint64_t parsed = 0;
          if (!ParseU64(*opts.Value("-max_paths"), parsed) ||
              parsed == 0) {
            return CommandResult::Fail(
                Diag::kInvalidArgument,
                "timing_summary: -max_paths must be a positive "
                "integer, got: " +
                    *opts.Value("-max_paths"));
          }
          max_paths = static_cast<std::size_t>(parsed);
        }
        if (ctx.timing.last_results.empty()) {
          // Clocks-only mode (clock-network design section
          // 2.7): the constraint set holds clock rows, so the
          // summary is the header plus the clock rows, with no
          // engine session behind it. With no clock rows the
          // failure is the pre-unit behavior, byte-identical.
          if (!SessionHasClockRows(ctx)) {
            return CommandResult::Fail(
                Diag::kInvalidConfiguration,
                "no timing results: run eos::run_timing first");
          }
          if (opts.Seen("-scene")) {
            return CommandResult::Fail(
                Diag::kInvalidConfiguration,
                "timing_summary: scene has no timing results: " +
                    *opts.Value("-scene"));
          }
          // The capture line names whether bottleneck capture
          // was on at the last timing update (GUI refactor U5):
          // the per-point lines below ride only when it was,
          // so the Timing Paths strip can tell "capture off,
          // re-run with it on" apart from "capture on, no
          // points recorded". In clocks-only mode no timing
          // update exists to capture from, so it reads off.
          std::string payload =
              std::string("source=") +
              (ctx.timing.odb.has_value() ? "odb" : "verilog") +
              " scenes=0 revision=" +
              std::to_string(ctx.project.ledger.current_revision()) +
              "\ncapture enabled=0";
          payload += TimingSummaryClockRows(ctx.project.constraints);
          return CommandResult::Ok(payload);
        }
        bool from_odb = false;
        std::vector<analysis::SceneAnalysis> scenes;
        if (auto bad = BuildTimingScenes(ctx, from_odb, scenes)) {
          return *bad;
        }
        // The reported scenes are the last run's scenes, in run
        // order; -scene picks one of them. A scene the last run
        // never covered has no summary to show, so it fails
        // fast instead of reporting analysis rows with no
        // summary row.
        std::vector<const analysis::SceneResult*> reported;
        for (const analysis::SceneResult& result :
             ctx.timing.last_results) {
          if (opts.Seen("-scene") &&
              result.scenario.name != *opts.Value("-scene")) {
            continue;
          }
          reported.push_back(&result);
        }
        if (reported.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              opts.Seen("-scene")
                  ? "timing_summary: scene has no timing results: " +
                        *opts.Value("-scene")
                  : "timing_summary: no timing results");
        }
        const auto scene_selected = [&reported](const std::string& name) {
          for (const analysis::SceneResult* result : reported) {
            if (result->scenario.name == name) return true;
          }
          return false;
        };
        std::vector<analysis::SceneAnalysis> analyzed;
        for (const analysis::SceneAnalysis& scene : scenes) {
          if (scene_selected(scene.scenario.name)) {
            analyzed.push_back(scene);
          }
        }
        analysis::TimingService service;
        const auto paths_for = [&](analysis::CheckKind kind) {
          analysis::PathReportRequest request;
          request.kind = kind;
          request.max_paths = max_paths;
          return from_odb
                     ? service.ReportPaths(*ctx.timing.odb,
                                           ctx.timing.sdc_path, analyzed,
                                           request, ctx.timing.sdc_pin_map)
                     : service.ReportPaths(
                           analysis::VerilogDesign{
                               ctx.timing.verilog_path, ctx.timing.top_cell,
                               ctx.timing.sdc_path},
                           analyzed, request);
        };
        const Result<std::vector<analysis::ScenePathReports>> setup_paths =
            paths_for(analysis::CheckKind::kSetup);
        if (!setup_paths.ok()) return FromStatus(setup_paths.status());
        const Result<std::vector<analysis::ScenePathReports>> hold_paths =
            paths_for(analysis::CheckKind::kHold);
        if (!hold_paths.ok()) return FromStatus(hold_paths.status());
        const Result<std::vector<analysis::CoverageResult>> coverage =
            from_odb
                ? service.AnalyzeCoverage(*ctx.timing.odb,
                                          ctx.timing.sdc_path, analyzed,
                                          ctx.timing.sdc_pin_map)
                : service.AnalyzeCoverage(
                      analysis::VerilogDesign{ctx.timing.verilog_path,
                                              ctx.timing.top_cell,
                                              ctx.timing.sdc_path},
                      analyzed);
        if (!coverage.ok()) return FromStatus(coverage.status());
        const Result<std::vector<analysis::QorResult>> qor =
            from_odb
                ? service.AnalyzeQor(*ctx.timing.odb, ctx.timing.sdc_path,
                                     analyzed, ctx.timing.sdc_pin_map)
                : service.AnalyzeQor(
                      analysis::VerilogDesign{ctx.timing.verilog_path,
                                              ctx.timing.top_cell,
                                              ctx.timing.sdc_path},
                      analyzed);
        if (!qor.ok()) return FromStatus(qor.status());
        const auto find_paths = [](
            const std::vector<analysis::ScenePathReports>& all,
            const std::string& name) {
          for (const analysis::ScenePathReports& scene : all) {
            if (scene.scenario.name == name) return &scene.paths;
          }
          return static_cast<const std::vector<analysis::PathReport>*>(
              nullptr);
        };
        const auto find_coverage = [](
            const std::vector<analysis::CoverageResult>& all,
            const std::string& name) {
          for (const analysis::CoverageResult& scene : all) {
            if (scene.scenario.name == name) return &scene;
          }
          return static_cast<const analysis::CoverageResult*>(nullptr);
        };
        const auto find_qor = [](
            const std::vector<analysis::QorResult>& all,
            const std::string& name) {
          for (const analysis::QorResult& scene : all) {
            if (scene.scenario.name == name) return &scene;
          }
          return static_cast<const analysis::QorResult*>(nullptr);
        };
        std::string payload = std::string("source=") +
                              (from_odb ? "odb" : "verilog") +
                              " scenes=" +
                              std::to_string(reported.size()) +
                              " revision=" +
                              std::to_string(
                                  ctx.project.ledger.current_revision()) +
                              "\ncapture enabled=" +
                              (ctx.timing.last_capture_enabled ? "1" : "0");
        // The clock table, from the session constraint set: the
        // same entries report_clock renders, as machine-readable
        // rows. Shared with the clocks-only mode above so the
        // two payloads can never drift.
        payload += TimingSummaryClockRows(ctx.project.constraints);
        // One class row per constraint class, mirroring
        // report_constraint's worst-violator tier: the worst
        // violator, its slack, the exact cost, weight 1, and
        // the violating-pin count. A DRC class with no limit
        // at all reports limit=none, never clean. Waivers
        // (waiver-model unit): violator, slack, cost, and
        // violations are the unwaived numbers; waived= is the
        // count a waiver covers.
        const auto timing_row = [](
            const char* name,
            const std::vector<analysis::EndpointSlack>& unwaived,
            std::size_t waived_count,
            const std::optional<double>& worst_slack,
            const std::optional<double>& total_negative_slack,
            std::string& out) {
          out += " class=";
          out += name;
          out += " violator=";
          out += unwaived.empty() ? "-" : unwaived[0].pin;
          out += " slack=";
          if (!unwaived.empty()) {
            out += FormatNum(unwaived[0].slack_ns);
          } else if (waived_count == 0 && worst_slack.has_value() &&
                     std::isfinite(*worst_slack)) {
            out += FormatNum(*worst_slack);
          } else {
            out += "none";
          }
          out += " cost=";
          if (total_negative_slack.has_value()) {
            // The cost is the sum over the unwaived violators,
            // so an all-waived class costs exactly zero, never a
            // floating-point residue of a subtraction. The metric
            // only says whether a cost exists at all.
            double cost = 0.0;
            for (const analysis::EndpointSlack& endpoint : unwaived) {
              cost += -endpoint.slack_ns;
            }
            out += FormatNum(cost);
          } else {
            out += "none";
          }
          out += " weight=1 violations=" +
                 std::to_string(unwaived.size()) +
                 " waived=" + std::to_string(waived_count);
        };
        const auto drc_row = [](
            const char* name, const analysis::ElectricalCheck& check,
            const std::vector<analysis::ElectricalViolation>& unwaived,
            std::size_t waived_count,
            std::string& out) {
          out += " class=";
          out += name;
          if (!check.has_limit) {
            out += " violator=- limit=none weight=1 violations=" +
                   std::to_string(unwaived.size()) +
                   " waived=" + std::to_string(waived_count);
            return;
          }
          out += " violator=";
          out += unwaived.empty() ? "-" : unwaived[0].pin;
          out += " slack=";
          if (!unwaived.empty()) {
            out += FormatNum(unwaived[0].slack);
          } else if (waived_count == 0) {
            out += FormatNum(check.worst_slack);
          } else {
            out += "none";
          }
          double cost = 0.0;
          for (const analysis::ElectricalViolation& violation :
               unwaived) {
            cost += -violation.slack;
          }
          out += " cost=" + FormatNum(cost);
          out += " weight=1 violations=" +
                 std::to_string(unwaived.size()) +
                 " waived=" + std::to_string(waived_count);
        };
        // The per-group WNS/TNS helpers mirror report_qor's:
        // WNS is the worst slack over every endpoint in the
        // group, TNS the sum of the negative ones.
        const auto group_tns = [](const analysis::PathGroupResult& group) {
          double wns = 0.0;
          double tns = 0.0;
          std::size_t violating = 0;
          bool first = true;
          for (const analysis::EndpointSlack& endpoint : group.endpoints) {
            if (first || endpoint.slack_ns < wns) {
              wns = endpoint.slack_ns;
              first = false;
            }
            if (endpoint.slack_ns < 0.0) {
              tns += endpoint.slack_ns;
              ++violating;
            }
          }
          return std::make_tuple(wns, tns, violating);
        };
        const auto union_tns =
            [](const std::vector<analysis::PathGroupResult>& groups) {
              std::map<std::string, double> by_pin;
              for (const analysis::PathGroupResult& group : groups) {
                for (const analysis::EndpointSlack& endpoint :
                     group.endpoints) {
                  const auto [it, inserted] = by_pin.try_emplace(
                      endpoint.pin, endpoint.slack_ns);
                  if (!inserted) {
                    it->second = std::min(it->second, endpoint.slack_ns);
                  }
                }
              }
              double tns = 0.0;
              std::size_t violating = 0;
              for (const auto& entry : by_pin) {
                if (entry.second < 0.0) {
                  tns += entry.second;
                  ++violating;
                }
              }
              return std::make_pair(tns, violating);
            };
        static const char* kCoverageTypes[] = {
            "setup",           "hold",
            "out_setup",       "out_hold",
            "recovery",        "removal",
            "clock_gating_setup", "clock_gating_hold",
            "no-change",       "min_pulse_width",
        };
        const std::string today = db::TodayUtc();
        // The per-endpoint slack cap (GUI refactor U11): the
        // endpoint rows below carry at most this many endpoints
        // per scene, worst first, and the endpoints summary
        // line names the cap, so a capped payload never reads
        // as the whole distribution.
        static constexpr std::size_t kEndpointSlackCap = 100;
        for (const analysis::SceneResult* result : reported) {
          const std::string& scene = result->scenario.name;
          // Waivers (waiver-model unit): split every class's
          // violators; the rows carry the unwaived numbers plus
          // the waived count.
          std::vector<analysis::EndpointSlack> setup_unwaived;
          std::vector<std::pair<analysis::EndpointSlack, std::string>>
              setup_waived;
          SplitTimingViolators(ctx.project.waivers, "max_delay",
                               result->setup_violating_endpoints, scene,
                               today, setup_unwaived, setup_waived);
          std::vector<analysis::EndpointSlack> hold_unwaived;
          std::vector<std::pair<analysis::EndpointSlack, std::string>>
              hold_waived;
          SplitTimingViolators(ctx.project.waivers, "min_delay",
                               result->hold_violating_endpoints, scene,
                               today, hold_unwaived, hold_waived);
          std::vector<analysis::ElectricalViolation> trans_unwaived;
          std::vector<
              std::pair<analysis::ElectricalViolation, std::string>>
              trans_waived;
          SplitDrcViolators(ctx.project.waivers, "max_transition",
                            result->max_transition_violators, scene,
                            today, trans_unwaived, trans_waived);
          std::vector<analysis::ElectricalViolation> cap_unwaived;
          std::vector<
              std::pair<analysis::ElectricalViolation, std::string>>
              cap_waived;
          SplitDrcViolators(ctx.project.waivers, "max_capacitance",
                            result->max_capacitance_violators, scene,
                            today, cap_unwaived, cap_waived);
          std::vector<analysis::ElectricalViolation> fanout_unwaived;
          std::vector<
              std::pair<analysis::ElectricalViolation, std::string>>
              fanout_waived;
          SplitDrcViolators(ctx.project.waivers, "max_fanout",
                            result->max_fanout_violators, scene, today,
                            fanout_unwaived, fanout_waived);
          std::set<std::string> matched_waivers;
          const auto collect_matched =
              [&matched_waivers](const auto& waived) {
                for (const auto& entry : waived) {
                  matched_waivers.insert(entry.second);
                }
              };
          collect_matched(setup_waived);
          collect_matched(hold_waived);
          collect_matched(trans_waived);
          collect_matched(cap_waived);
          collect_matched(fanout_waived);
          const auto metric = [&result](const char* name) {
            const auto it = result->metrics.find(name);
            return it == result->metrics.end()
                       ? std::optional<double>{}
                       : std::optional<double>{it->second.value};
          };
          payload += "\nscene=" + scene +
                     " mode=" + result->scenario.mode +
                     " corner=" + result->scenario.corner +
                     " parasitics=" +
                     std::string(result->scenario.parasitics ==
                                         db::ParasiticsLevel::kExtracted
                                     ? "extracted"
                                     : "estimate") +
                     " worst_slack_ns=" +
                     MetricText(result->metrics, "worst_slack_ns") +
                     " total_negative_slack_ns=" +
                     MetricText(result->metrics,
                                "total_negative_slack_ns") +
                     " worst_hold_slack_ns=" +
                     MetricText(result->metrics, "worst_hold_slack_ns") +
                     " total_negative_hold_slack_ns=" +
                     MetricText(result->metrics,
                                "total_negative_hold_slack_ns") +
                     " max_transition_ns=" +
                     MetricText(result->metrics, "max_transition_ns") +
                     " max_transition_violations=" +
                     MetricText(result->metrics,
                                "max_transition_violations") +
                     " max_capacitance_pf=" +
                     MetricText(result->metrics, "max_capacitance_pf") +
                     " max_capacitance_violations=" +
                     MetricText(result->metrics,
                                "max_capacitance_violations") +
                     " max_fanout=" +
                     MetricText(result->metrics, "max_fanout") +
                     " max_fanout_violations=" +
                     MetricText(result->metrics, "max_fanout_violations");
          std::string violators = "\nscene=" + scene;
          timing_row("max_delay", setup_unwaived, setup_waived.size(),
                     metric("worst_slack_ns"),
                     metric("total_negative_slack_ns"), violators);
          payload += violators;
          violators = "\nscene=" + scene;
          timing_row("min_delay", hold_unwaived, hold_waived.size(),
                     metric("worst_hold_slack_ns"),
                     metric("total_negative_hold_slack_ns"), violators);
          payload += violators;
          violators = "\nscene=" + scene;
          drc_row("max_transition", result->max_transition_check,
                  trans_unwaived, trans_waived.size(), violators);
          payload += violators;
          violators = "\nscene=" + scene;
          drc_row("max_capacitance", result->max_capacitance_check,
                  cap_unwaived, cap_waived.size(), violators);
          payload += violators;
          violators = "\nscene=" + scene;
          drc_row("max_fanout", result->max_fanout_check,
                  fanout_unwaived, fanout_waived.size(), violators);
          payload += violators;
          const auto emit_paths = [&](const char* check,
                                      const std::vector<
                                          analysis::ScenePathReports>& all) {
            const std::vector<analysis::PathReport>* paths =
                find_paths(all, scene);
            if (paths == nullptr) return;
            const std::string klass =
                std::string(check) == "setup" ? "max_delay" : "min_delay";
            for (const analysis::PathReport& path : *paths) {
              std::string waived = "-";
              if (path.slack_ns < 0.0) {
                const db::Waiver* waiver = WaiverFor(
                    ctx.project.waivers, db::WaiverKind::kTiming, klass,
                    path.endpoint, scene, today);
                if (waiver != nullptr) {
                  waived = waiver->name;
                  matched_waivers.insert(waiver->name);
                }
              }
              payload += "\npath scene=" + scene + " check=" + check +
                         " endpoint=" + path.endpoint +
                         " startpoint=" + path.startpoint +
                         " slack=" + FormatNum(path.slack_ns) +
                         " arrival=" + FormatNum(path.arrival_ns) +
                         " required=" + FormatNum(path.required_ns) +
                         " waived=" + waived;
              // The per-point lines (GUI refactor U5): when
              // bottleneck capture was on at the last timing
              // update, each path carries its facade points in
              // path order, so the Timing Paths strip can draw
              // the per-stage delays. The points are the
              // payload's own worst paths, which the capture
              // holds too (same facade query, same design), so
              // the worst path's points are the capture's
              // points. Empty instance/cell/edge render as "-",
              // the payload's absent-value token.
              if (ctx.timing.last_capture_enabled) {
                for (std::size_t i = 0; i < path.points.size(); ++i) {
                  const analysis::PathPoint& point = path.points[i];
                  payload += "\npoint scene=" + scene +
                             " check=" + check +
                             " endpoint=" + path.endpoint +
                             " index=" + std::to_string(i) +
                             " pin=" + point.pin +
                             " instance=" +
                             (point.instance.empty()
                                  ? "-"
                                  : point.instance) +
                             " cell=" +
                             (point.cell.empty() ? "-" : point.cell) +
                             " edge=" +
                             (point.edge.empty() ? "-" : point.edge) +
                             " fanout=" + FormatNum(point.fanout) +
                             " cap=" + FormatNum(point.cap_pf) +
                             " slew=" + FormatNum(point.slew_ns) +
                             " incr=" + FormatNum(point.incr_ns) +
                             " arrival=" + FormatNum(point.arrival_ns);
                }
              }
            }
          };
          emit_paths("setup", setup_paths.value());
          emit_paths("hold", hold_paths.value());
          const analysis::CoverageResult* scene_coverage =
              find_coverage(coverage.value(), scene);
          if (scene_coverage != nullptr) {
            std::size_t total_tested = 0;
            std::size_t total_untested = 0;
            for (const analysis::CoveragePin& pin : scene_coverage->pins) {
              if (pin.tested) {
                ++total_tested;
              } else {
                ++total_untested;
              }
            }
            payload += "\ncoverage scene=" + scene +
                       " checks=" +
                       std::to_string(scene_coverage->pins.size()) +
                       " tested=" + std::to_string(total_tested) +
                       " untested=" + std::to_string(total_untested);
            for (const char* type : kCoverageTypes) {
              std::size_t tested = 0;
              std::size_t untested = 0;
              for (const analysis::CoveragePin& pin :
                   scene_coverage->pins) {
                if (pin.check_type != type) continue;
                if (pin.tested) {
                  ++tested;
                } else {
                  ++untested;
                }
              }
              const std::size_t total = tested + untested;
              if (total == 0) continue;
              const double percent =
                  static_cast<double>(tested) * 100.0 /
                  static_cast<double>(total);
              payload += "\ncoverage scene=" + scene + " type=" + type +
                         " tested=" + std::to_string(tested) +
                         " untested=" + std::to_string(untested) +
                         " percent=" + FormatFixed(percent, 1);
            }
          }
          const analysis::QorResult* scene_qor =
              find_qor(qor.value(), scene);
          if (scene_qor != nullptr) {
            const auto [setup_union_tns, setup_union_violating] =
                union_tns(scene_qor->setup_groups);
            const auto [hold_union_tns, hold_union_violating] =
                union_tns(scene_qor->hold_groups);
            double setup_every_tns = 0.0;
            std::size_t setup_every_violating = 0;
            for (const analysis::PathGroupResult& group :
                 scene_qor->setup_groups) {
              const auto [wns, tns, violating] = group_tns(group);
              setup_every_tns += tns;
              setup_every_violating += violating;
            }
            double hold_every_tns = 0.0;
            std::size_t hold_every_violating = 0;
            for (const analysis::PathGroupResult& group :
                 scene_qor->hold_groups) {
              const auto [wns, tns, violating] = group_tns(group);
              hold_every_tns += tns;
              hold_every_violating += violating;
            }
            const double compile_cpu =
                (ctx.synth.mapped_cpu_s >= 0.0 ? ctx.synth.mapped_cpu_s
                                               : 0.0) +
                (ctx.synth.opt_cpu_s >= 0.0 ? ctx.synth.opt_cpu_s : 0.0);
            const bool compile_recorded =
                ctx.synth.mapped_cpu_s >= 0.0 || ctx.synth.opt_cpu_s >= 0.0;
            payload += "\nqor scene=" + scene +
                       " setup_groups=" +
                       std::to_string(scene_qor->setup_groups.size()) +
                       " hold_groups=" +
                       std::to_string(scene_qor->hold_groups.size()) +
                       " union_tns=" + FormatNum(setup_union_tns) +
                       " union_endpoints=" +
                       std::to_string(setup_union_violating) +
                       " every_group_tns=" + FormatNum(setup_every_tns) +
                       " every_group_endpoints=" +
                       std::to_string(setup_every_violating) +
                       " hold_union_tns=" + FormatNum(hold_union_tns) +
                       " hold_union_endpoints=" +
                       std::to_string(hold_union_violating) +
                       " hold_every_group_tns=" +
                       FormatNum(hold_every_tns) +
                       " hold_every_group_endpoints=" +
                       std::to_string(hold_every_violating) +
                       " cells=" + std::to_string(scene_qor->total_cells) +
                       " area=" + FormatNum(scene_qor->total_area) +
                       " compile_cpu_s=" +
                       (compile_recorded ? FormatNum(compile_cpu)
                                         : "n/a");
            for (const analysis::PathGroupResult& group :
                 scene_qor->setup_groups) {
              const auto [wns, tns, violating] = group_tns(group);
              payload += "\nqor scene=" + scene + " group=" + group.name +
                         " check=setup wns=" + FormatNum(wns) +
                         " tns=" + FormatNum(tns) +
                         " violating_paths=" + std::to_string(violating);
            }
            for (const analysis::PathGroupResult& group :
                 scene_qor->hold_groups) {
              const auto [wns, tns, violating] = group_tns(group);
              payload += "\nqor scene=" + scene + " group=" + group.name +
                         " check=hold wns=" + FormatNum(wns) +
                         " tns=" + FormatNum(tns) +
                         " violating_paths=" + std::to_string(violating);
            }
            for (const analysis::CellTypeRow& row : scene_qor->cells) {
              payload += "\nqor scene=" + scene + " cell=" + row.cell +
                         " count=" + std::to_string(row.count) +
                         " area=" + FormatNum(row.area);
            }
            const auto qor_drc = [&](const char* name,
                                     const analysis::ElectricalCheck& check) {
              // "none" is the no-limit value: a worst_slack of
              // "no limit" would be two tokens in this payload.
              payload += "\nqor scene=" + scene + " drc=" + name +
                         " violations=" +
                         std::to_string(check.violation_count) +
                         " worst_slack=" +
                         (check.has_limit ? FormatNum(check.worst_slack)
                                          : "none");
            };
            qor_drc("max_transition", scene_qor->max_transition_check);
            qor_drc("max_capacitance", scene_qor->max_capacitance_check);
            qor_drc("max_fanout", scene_qor->max_fanout_check);
            // The per-endpoint slacks (GUI refactor U11): the
            // setup groups' endpoint union by pin, worst slack
            // per pin (the union_tns by_pin rule), sorted
            // worst-first and capped, so the Analysis window's
            // Timing Closure tab can draw the worst-endpoint
            // slack histogram. The summary line carries the
            // total, the shown count, and the cap.
            std::map<std::string, double> endpoints_by_pin;
            for (const analysis::PathGroupResult& group :
                 scene_qor->setup_groups) {
              for (const analysis::EndpointSlack& endpoint :
                   group.endpoints) {
                const auto [it, inserted] = endpoints_by_pin.try_emplace(
                    endpoint.pin, endpoint.slack_ns);
                if (!inserted) {
                  it->second = std::min(it->second, endpoint.slack_ns);
                }
              }
            }
            std::vector<std::pair<std::string, double>> endpoints(
                endpoints_by_pin.begin(), endpoints_by_pin.end());
            std::stable_sort(
                endpoints.begin(), endpoints.end(),
                [](const std::pair<std::string, double>& a,
                   const std::pair<std::string, double>& b) {
                  return a.second < b.second;
                });
            const std::size_t endpoints_shown =
                std::min(endpoints.size(), kEndpointSlackCap);
            payload += "\nendpoints scene=" + scene +
                       " check=setup total=" +
                       std::to_string(endpoints.size()) +
                       " shown=" + std::to_string(endpoints_shown) +
                       " cap=" + std::to_string(kEndpointSlackCap);
            for (std::size_t i = 0; i < endpoints_shown; ++i) {
              payload += "\nendpoint scene=" + scene +
                         " check=setup pin=" + endpoints[i].first +
                         " slack=" + FormatNum(endpoints[i].second);
            }
          }
          payload += "\nscene=" + scene + " waivers_unmatched=" +
                     WaiverUnmatchedNames(ctx.project.waivers,
                                          db::WaiverKind::kTiming,
                                          matched_waivers, today);
        }
        return CommandResult::Ok(payload);
      });

  add("close_timing", "close_timing <max_iterations>",
      [](CommandContext& ctx, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad =
                ExpectCount(args, 1, "close_timing <max_iterations>")) {
          return *bad;
        }
        std::uint64_t max_iterations = 0;
        if (!ParseU64(args[0], max_iterations) || max_iterations == 0) {
          return CommandResult::Fail(
              Diag::kInvalidArgument,
              "max_iterations must be a positive integer, got: " + args[0]);
        }
        if (!ctx.timing.odb.has_value() ||
            !ctx.timing.odb->has_top_block()) {
          return CommandResult::Fail(
              Diag::kUnclosedDesign,
              "no ODB design: eos::import_odb first (timing closure "
              "edits the physical database; a Verilog source has no "
              "instances to size or buffer)");
        }
        if (ctx.timing.sdc_path.empty()) {
          return CommandResult::Fail(Diag::kInvalidConfiguration,
                                     "no SDC: eos::read_sdc first");
        }
        const std::vector<const db::Scenario*> active =
            ctx.project.scenarios.ActiveScenarios();
        if (active.empty()) {
          return CommandResult::Fail(
              Diag::kInvalidConfiguration,
              "no active scenarios (see eos::create_scenario)");
        }
        std::vector<analysis::SceneAnalysis> scenes;
        for (const db::Scenario* scenario : active) {
          analysis::SceneAnalysis scene;
          scene.scenario = *scenario;
          const auto liberty =
              ctx.timing.liberty_by_corner.find(scenario->corner);
          if (liberty == ctx.timing.liberty_by_corner.end()) {
            return CommandResult::Fail(
                Diag::kInvalidConfiguration,
                "no Liberty for corner " + scenario->corner +
                    " (scene " + scenario->name +
                    "): eos::read_liberty first");
          }
          scene.liberty_path = liberty->second;
          if (scenario->parasitics == db::ParasiticsLevel::kExtracted) {
            scene.spef_path = ctx.timing.spef_path;
          }
          scenes.push_back(std::move(scene));
        }
        session::CloseTimingRequest request;
        request.sdc_path = ctx.timing.sdc_path;
        request.sdc_pin_map = ctx.timing.sdc_pin_map;
        request.scenes = std::move(scenes);
        request.max_iterations =
            static_cast<std::size_t>(max_iterations);
        DeriveClosureCandidates(*ctx.timing.odb, &request.sizing_families,
                                &request.buffer_masters);
        const Result<session::ClosureOutcome> outcome =
            session::RunTimingClosure(ctx.project, *ctx.timing.odb, request);
        if (!outcome.ok()) return FromStatus(outcome.status());
        std::string payload =
            std::string("closed=") + (outcome.value().closed ? "1" : "0") +
            " iterations=" +
            std::to_string(outcome.value().steps.size()) +
            " candidates_tried=" +
            std::to_string(outcome.value().candidates_tried) +
            " candidates_rejected=" +
            std::to_string(outcome.value().candidates_rejected) +
            " revision=" +
            std::to_string(ctx.project.ledger.current_revision()) +
            " report=timing_closure";
        for (std::size_t i = 0; i < outcome.value().final.size(); ++i) {
          const analysis::SceneResult& scene = outcome.value().final[i];
          const analysis::SceneResult& initial = outcome.value().initial[i];
          payload += "\nscene=" + scene.scenario.name +
                     " worst_slack_ns=" +
                     MetricText(scene.metrics, "worst_slack_ns") +
                     " total_negative_slack_ns=" +
                     MetricText(scene.metrics, "total_negative_slack_ns") +
                     " worst_hold_slack_ns=" +
                     MetricText(scene.metrics, "worst_hold_slack_ns") +
                     " total_negative_hold_slack_ns=" +
                     MetricText(scene.metrics,
                                "total_negative_hold_slack_ns") +
                     " initial_worst_slack_ns=" +
                     MetricText(initial.metrics, "worst_slack_ns");
        }
        payload += "\nstop_reason=" + outcome.value().stop_reason;
        // The ECO record (full-flow GUI unit F9): the completed
        // run's outcome, written beside the last_results
        // assignment whether the run closed or not, replacing
        // any previous run's record wholesale. A failed run
        // returned above, before an outcome existed, and left
        // the record untouched.
        {
          CommandContext::EcoSession record;
          record.ran = true;
          record.closed = outcome.value().closed;
          record.max_iterations =
              static_cast<std::size_t>(max_iterations);
          record.candidates_tried = outcome.value().candidates_tried;
          record.candidates_rejected =
              outcome.value().candidates_rejected;
          record.candidates_skipped_stale =
              outcome.value().candidates_skipped_stale;
          record.candidates_skipped_memory =
              outcome.value().candidates_skipped_memory;
          const auto metric =
              [](const analysis::TimingMetricMap& metrics,
                 const std::string& name) -> std::optional<double> {
            const auto it = metrics.find(name);
            if (it == metrics.end()) return std::nullopt;
            return it->second.value;
          };
          for (std::size_t i = 0; i < outcome.value().final.size();
               ++i) {
            const analysis::SceneResult& scene =
                outcome.value().final[i];
            const analysis::SceneResult& initial =
                outcome.value().initial[i];
            CommandContext::EcoSession::SceneLine line;
            line.name = scene.scenario.name;
            line.initial_worst_slack_ns =
                metric(initial.metrics, "worst_slack_ns");
            line.initial_worst_hold_slack_ns =
                metric(initial.metrics, "worst_hold_slack_ns");
            line.worst_slack_ns =
                metric(scene.metrics, "worst_slack_ns");
            line.total_negative_slack_ns =
                metric(scene.metrics, "total_negative_slack_ns");
            line.worst_hold_slack_ns =
                metric(scene.metrics, "worst_hold_slack_ns");
            line.total_negative_hold_slack_ns =
                metric(scene.metrics, "total_negative_hold_slack_ns");
            record.scenes.push_back(std::move(line));
          }
          for (const session::ClosureStep& step :
               outcome.value().steps) {
            record.steps.push_back(step.label);
          }
          record.stop_reason = outcome.value().stop_reason;
          record.parasitics_note = outcome.value().parasitics_note;
          ctx.eco = std::move(record);
        }
        ctx.timing.last_results = outcome.value().final;
        CommandResult result = CommandResult::Ok(payload);
        if (outcome.value().closed) {
          result.diag = Diag::kVerifiedPass;
        }
        return result;
      });

  // Per-command help. With no argument it prints every command's
  // usage line, the same list list_commands prints; with a command
  // name it prints just that command's usage; with a glob pattern
  // ('*' for any run of characters, '?' for one character) it
  // prints the usage line for every matching command, in registry
  // order. The "eos::" namespace prefix is accepted and stripped.
  // This is the discoverability entry point the shell's tab
  // completion points at: list_commands stays as the script-friendly
  // full listing.
  add("help", "help [command|pattern]",
      [&registry](CommandContext&, const std::vector<std::string>& args)
          -> CommandResult {
        if (args.size() > 1) {
          return CommandResult::Fail(Diag::kInvalidArgument,
                                     "usage: eos::help [command|pattern]");
        }
        if (args.empty()) {
          std::string out;
          for (const std::string& name : registry.Names()) {
            if (!out.empty()) out += "\n";
            out += name + " " + registry.Find(name)->usage;
          }
          return CommandResult::Ok(out);
        }
        std::string name = args[0];
        if (name.rfind("eos::", 0) == 0) {
          name = name.substr(5);
        }
        const bool wildcard =
            name.find('*') != std::string::npos ||
            name.find('?') != std::string::npos;
        if (!wildcard) {
          const CommandInfo* info = registry.Find(name);
          if (info == nullptr) {
            return CommandResult::Fail(Diag::kInvalidCommand,
                                       "unknown command: " + args[0]);
          }
          return CommandResult::Ok(info->name + " " + info->usage);
        }
        std::string out;
        for (const std::string& candidate : registry.Names()) {
          if (!GlobMatches(name, candidate)) continue;
          if (!out.empty()) out += "\n";
          out += candidate + " " + registry.Find(candidate)->usage;
        }
        if (out.empty()) {
          return CommandResult::Fail(Diag::kInvalidCommand,
                                     "no commands match: " + args[0]);
        }
        return CommandResult::Ok(out);
      });

  add("list_commands", "list_commands",
      [&registry](CommandContext&, const std::vector<std::string>& args)
          -> CommandResult {
        if (auto bad = ExpectCount(args, 0, "list_commands")) return *bad;
        std::string out;
        for (const std::string& name : registry.Names()) {
          if (!out.empty()) out += "\n";
          out += name + " " + registry.Find(name)->usage;
        }
        return CommandResult::Ok(out);
      });

  RegisterRepairCommands(registry);
  RegisterEcoCommands(registry);
  RegisterGuiShowCommand(registry);
}

}  // namespace eos::ui
