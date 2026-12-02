// yosys: the EOS facade over the imported Yosys synthesis engine
// (L4 engines).
//
// Yosys is adopted as EOS's front end and generic synthesis engine:
// its code lives in this module as EOS's own code (see
// PROVENANCE.md) and builds as the eda_synth_yosys target. This
// header is the only surface other modules may use. It exposes no
// upstream Yosys types: callers hand the engine a Verilog file and
// get back a summary of the modules the front end parsed. The
// upstream design, its pass registry and every upstream object
// stay behind the implementation in src/yosys_facade.cc.
//
// The engine runs in process against the imported code, through
// Yosys's own embedding entry points (yosys_setup, run_pass,
// yosys_shutdown); no external process is ever started. Yosys
// keeps a single global design, so only one YosysEngine may be
// alive at a time; constructing a second while one is alive is
// reported by its operations failing with kInvalidState, and
// engines used strictly one after another work as expected.
//
// Linking rule for every consumer of this module: link
// eda_synth_yosys whole-archive
// ("$<LINK_LIBRARY:WHOLE_ARCHIVE,eda_synth_yosys>"). Yosys
// registers its passes and frontends through global constructors,
// and a plain static-archive pull never includes an object
// nothing references, so without whole-archive no pass is
// registered and every call fails with "No such command".
//
// Two upstream behaviours shape this facade and are recorded here
// because they are load-bearing:
// - A Yosys log_error (a syntax error in the input, an
//   unsupported construct in a pass) terminates the process with
//   _Exit: that is upstream's behaviour for its executable, and
//   there is no library hook that turns it into a return value.
//   Unit S1 resolves this with the documented rule the S0 note
//   allowed: a malformed file aborts the calling process with
//   exit 1, exactly as it aborts the yosys executable, and that
//   abort is not a Status. Everything else is a Status:
//   ParseVerilog fails fast on an unreadable file (kIoError,
//   before Yosys is touched); a command-level rejection (an
//   unknown top in hierarchy, a pass that refuses the design)
//   comes back through the command-error throw scope as
//   kInvalidArgument; and Elaborate validates the top name
//   before any pass runs, so a bad top name never reaches a pass
//   at all. A malformed file is therefore not a tested failure
//   mode in process (testing it would kill the test runner); its
//   evidence is a separate-process run of the eos shell, recorded
//   in the S1 unit report.
// - Yosys's log sinks are installed by its executable's main,
//   which this library does not compile, so the facade installs
//   upstream's non-tty default sink (ConsoleLogSink) at first
//   setup; without it, all Yosys output, including command
//   errors, would be silently discarded.
//
// This header is a stable surface.
#ifndef EOS_SYNTH_YOSYS_H_
#define EOS_SYNTH_YOSYS_H_

#include <string>
#include <vector>

#include "eos/foundation/errors.h"

namespace eos::synth {

using foundation::Result;
using foundation::Status;

// One module of a parsed design, as the front end saw it: its name,
// its ports in declaration order, and how many wires the module
// declares. This is a summary, not the design: S1's elaborate step
// owns the full netlist representation.
struct YosysModuleSummary {
  std::string name;
  std::vector<std::string> ports;
  int wire_count = 0;
};

// The summary of one ParseVerilog call: every module the front end
// parsed, in the order Yosys stores them.
struct YosysDesignSummary {
  std::vector<YosysModuleSummary> modules;
};

// One cell type in a netlist, with how many cells of that type the
// netlist holds. Sorted by type name, so two runs of the same
// design report the same order.
struct YosysCellTypeCount {
  std::string type;
  int count = 0;
};

// The shape of one elaborated module, as the elaboration passes
// left it: its cell and wire counts, the cell count per type, and
// its logic depth. Logic depth is the longest chain of
// combinational cells from a primary input or a sequential output
// to any wire, counted in cells: a primary input and a sequential
// output have depth 0, a combinational cell's output has depth
// one more than the deepest of its inputs, and sequential cells
// (flip-flops, memories, FSMs) break the chain. A design with no
// combinational cell has depth 0. sequential_cells counts the
// cells whose type the facade treats as sequential (the same
// types that break the depth chain); synth_map dispatches on
// the design-wide sum of this count (DesignTotals) to choose
// its combinational or sequential mapping path.
struct YosysNetlistStats {
  std::string module;
  int cell_count = 0;
  int wire_count = 0;
  int logic_depth = 0;
  int sequential_cells = 0;
  // Cell counts by type, summed over all modules, type names
  // unescaped (leaf, EM_DFFR_X1, $dff), sorted by type name.
  std::vector<YosysCellTypeCount> cells_by_type;
};

// One Yosys session. Move-only; the destructor releases only
// the single-engine guard. The Yosys session itself lives for
// the process: pass registration is one-shot per process (a
// shutdown clears the registries and a later setup registers
// nothing), so an engine must never shut Yosys down. Each parse
// still gets a fresh design, by replacing the design object.
class YosysEngine {
 public:
  YosysEngine();
  ~YosysEngine();

  YosysEngine(const YosysEngine&) = delete;
  YosysEngine& operator=(const YosysEngine&) = delete;
  YosysEngine(YosysEngine&&) noexcept;
  YosysEngine& operator=(YosysEngine&&) noexcept;

  // The version string of the imported Yosys (the pin's version
  // and commit, baked in at build time by the module's CMake).
  static std::string Version();

  // Parses one Verilog file with the Yosys Verilog front end and
  // returns the module summary above. The design is fresh for
  // every call: a previous parse on this engine does not leak
  // modules into the next one. The parsed design stays live in
  // the Yosys session after the call returns, so Elaborate can
  // run on it; a later ParseVerilog replaces it. Fails with
  // kIoError when the file cannot be read, and with
  // kInvalidState when the engine does not own the Yosys
  // session. A malformed file aborts the process (see the header
  // note); it is not a Status.
  Result<YosysDesignSummary> ParseVerilog(const std::string& path);

  // Parses several Verilog files into one design, in order, with
  // the given include directories and preprocessor defines
  // applied to every file. This is the engine half of
  // read_filelist: the caller owns the list-file format, resolves
  // each entry, and checks readability first, so this call only
  // validates its own arguments and parses. The design is fresh
  // for the call (a previous parse does not leak modules in),
  // and stays live afterwards, so Elaborate can run on it. Each
  // file is read with one read_verilog pass carrying every -I
  // and -D flag, so a define or an include directory applies to
  // the whole list, not to one file. Fails with kInvalidArgument
  // when the file list is empty, an include directory is empty,
  // or a define token is malformed (its name, before any '=',
  // must be a plain Verilog identifier); with kIoError when a
  // file cannot be read; and with kInvalidState when the engine
  // does not own the Yosys session. A define token or an
  // include directory containing whitespace or ';' is rejected
  // for the same reason a top name must be a plain identifier:
  // the values are interpolated into a Yosys pass command
  // string, which Yosys tokenizes on whitespace and splits on
  // ';', so such a value could smuggle a second command in. A
  // malformed file aborts the process, exactly as for
  // ParseVerilog; a missing `include target is the same class
  // of upstream abort, not a Status.
  Result<YosysDesignSummary> ParseVerilogFiles(
      const std::vector<std::string>& paths,
      const std::vector<std::string>& include_dirs,
      const std::vector<std::string>& defines);

  // Elaborates the parsed design's top module: hierarchy
  // resolution, process lowering, FSM and memory identification.
  // This is the unoptimized netlist: no optimization pass runs
  // here, so a later generic script has something to improve.
  // The top name is validated before any Yosys pass runs (it must
  // be a plain Verilog identifier), so a bad top name is a Status
  // and never a pass command string. Fails with
  // kInvalidArgument when the top module is not among the parsed
  // modules or a pass rejects the design, and with kInvalidState
  // when the engine does not own the Yosys session. The
  // elaborated design stays live in the session, so AigMap and
  // WriteVerilog can run on it.
  Result<YosysNetlistStats> Elaborate(const std::string& top);

  // One elaboration issue: a structured diagnostic about the
  // live design, as the GUI's Issues panel consumes it. severity
  // is "error", "warning", or "info". code names the check that
  // produced it (unresolved_reference, multiple_drivers,
  // undriven_net, combinational_loop, inferred_latch,
  // unknown_cell_type, unconnected_port, top_no_ports,
  // empty_module, blackbox_instantiation, init_attribute).
  // module is the owning module; path is the hierarchy path of
  // that module's instance (the top module's path for a
  // top-level issue); target is the cell or wire name inside
  // the module, empty for a module-level issue. file and line
  // are the source location when the design records one, empty
  // and 0 otherwise.
  struct YosysIssue {
    std::string severity;
    std::string code;
    std::string message;
    std::string module;
    std::string path;
    std::string target;
    std::string file;
    int line = 0;
  };

  // Checks the live design for elaboration problems and returns
  // them ordered by severity (error, warning, info), then by
  // instance path, then by code: unresolved module references
  // and black-box instantiations from a design walk, plus the
  // Yosys check pass's own findings (multiple drivers, undriven
  // nets, combinational loops, inferred latches, unknown cell
  // types), unconnected ports, top ports, and empty modules.
  // Read-only like Hierarchy: it runs the check pass, which
  // only reads the design, and changes no session state. Fails
  // with kInvalidArgument when the top module is not in the
  // live design, and with kInvalidState when the engine does not
  // own the Yosys session. A design with no problems returns an
  // empty list, never a failure.
  Result<std::vector<YosysIssue>> Issues(const std::string& top);

  // Drains the Yosys log output captured since the last drain
  // (or since the first setup) and returns it as one string,
  // lines joined with '\n'. The facade installs a capturing
  // sink at first setup alongside the console sink, so the
  // console still shows the output and this call is the only
  // way to read the captured copy. The capture is bounded
  // (the oldest lines drop past the cap), so a caller that
  // never drains stays bounded too. Static because the capture
  // buffer is process-global: a command drains after its
  // engine scope has closed, and a drain must never construct
  // an engine (which would initialize Yosys) on its own.
  static std::string TakeLog();

  // Recomputes the stats of the design currently live in the
  // session, for the named module, without running any pass.
  // Fails with kInvalidArgument when the module is not in the
  // live design, and with kInvalidState when the engine does not
  // own the Yosys session.
  Result<YosysNetlistStats> Stats(const std::string& top);

  // The design-wide totals of the live design: the cell and
  // sequential-cell counts summed over every module, the
  // deepest per-module logic depth, and the per-type cell
  // counts summed over every module (sorted by type name, the
  // order YosysNetlistStats reports). The per-module counts are
  // the same numbers Stats reports; the sum is the flattened
  // view the synthesis commands need, because a hierarchical
  // design's sequential cells live in its leaf modules, not in
  // the top module (hier_top itself holds only submodule
  // instances). A submodule instance cell counts once in its
  // parent's total, and the cells of the module it instantiates
  // count once in that module's total. Read-only like Stats:
  // it runs no pass. Fails with kInvalidState when the engine
  // does not own the Yosys session.
  struct YosysDesignTotals {
    int cell_count = 0;
    int sequential_cells = 0;
    int logic_depth = 0;
    std::vector<YosysCellTypeCount> cells_by_type;
  };
  Result<YosysDesignTotals> DesignTotals();

  // One node of a design's hierarchy: an instance path, the
  // module it instantiates, its ports in declaration order, and
  // its submodule instances. The root's path is the top module
  // name; a child's path is its parent's path plus "/" plus the
  // instance cell name. A node with no children is a leaf: a
  // module with no submodule instances, or a truncated branch
  // (see Hierarchy's cycle guard).
  struct HierarchyNode {
    std::string path;
    std::string module;
    std::vector<std::string> ports;
    std::vector<HierarchyNode> children;
  };

  // Walks the live design's hierarchy from the named top module,
  // without running any pass (like Stats). A cell whose type
  // names a module of the live design is a submodule instance;
  // every other cell is a primitive and contributes no children.
  // Fails with kInvalidArgument when the top module is not in
  // the live design, and with kInvalidState when the engine does
  // not own the session. Recursion is guarded: a module already
  // on the current path (impossible in legal Verilog, where the
  // hierarchy pass rejects recursion) contributes the node but
  // no deeper children, and depth is capped, so a pathological
  // design cannot recurse without bound. Callers gate on
  // elaboration; the walk itself reads whatever design is live.
  Result<HierarchyNode> Hierarchy(const std::string& top);

  // One port of a block diagram, with its direction: "in",
  // "out", or "inout" (a port flagged both input and output,
  // or neither, reads as "inout").
  struct BlockPort {
    std::string name;
    std::string direction;
  };

  // One block of a module's block diagram: a submodule instance
  // (a cell whose type names a module of the live design), with
  // its ports in declaration order. A primitive cell is never a
  // block; it contributes no diagram content, and its wires
  // surface only where they touch a block.
  struct BlockInstance {
    std::string instance;
    std::string module;
    std::vector<BlockPort> ports;
  };

  // One endpoint of a diagram net on a block: the instance and
  // the port it touches.
  struct BlockNetEndpoint {
    std::string block;
    std::string port;
  };

  // One net of a module's block diagram: a wire, its endpoints
  // on blocks, and the parent ports it touches. A wire with no
  // block endpoint and no parent port is internal glue between
  // primitives and is not reported. Nets are per wire vector,
  // never per bit: a multi-bit connection contributes one
  // endpoint, and width is the wire's bit width, so the block
  // diagram can label a bus with its width (mirroring
  // SchematicNet::width).
  struct BlockNet {
    std::string name;
    std::vector<BlockNetEndpoint> endpoints;
    std::vector<std::string> terminals;
    int width = 1;
  };

  // A module's block diagram: its parent ports in declaration
  // order, its submodule instances sorted by instance name, and
  // its nets sorted by wire name. Blocks and nets are per wire
  // vector, never per bit: a multi-bit connection contributes
  // one endpoint.
  struct BlockDiagramData {
    std::string module;
    std::vector<BlockPort> parent_ports;
    std::vector<BlockInstance> blocks;
    std::vector<BlockNet> nets;
  };

  // Reads one module's block diagram from the live design,
  // without running any pass (like Hierarchy). Fails with
  // kInvalidArgument when the module is not in the live design,
  // and with kInvalidState when the engine does not own the
  // session. Callers gate on elaboration; the walk itself reads
  // whatever design is live.
  Result<BlockDiagramData> BlockDiagram(const std::string& module);

  // One port of a schematic gate, with its direction: "in" for
  // every port the cell does not report as an output, "out"
  // for an output port. Primitive cells have input and output
  // ports only, so no "inout" arises here.
  struct SchematicPort {
    std::string name;
    std::string direction;
  };

  // One gate of a module's schematic: a primitive cell (a cell
  // that is not a submodule instance under the BlockDiagram
  // rule), with its ports sorted by name, so the order never
  // depends on Yosys's cell map order.
  struct SchematicGate {
    std::string instance;
    std::string type;
    std::vector<SchematicPort> ports;
  };

  // One endpoint of a schematic net on a gate: the instance and
  // the port it touches.
  struct SchematicNetEndpoint {
    std::string gate;
    std::string port;
  };

  // One net of a module's schematic: a wire, its endpoints on
  // gates, and the parent ports it touches. A wire with no gate
  // endpoint and no parent port (a wire that only touches
  // submodule instances, in a module that is not a leaf) is not
  // reported, mirroring the block diagram's rule. Nets are per
  // wire vector, never per bit: a multi-bit connection
  // contributes one endpoint, and width is the wire's bit
  // width, so the schematic can label a bus with its width.
  struct SchematicNet {
    std::string name;
    std::vector<SchematicNetEndpoint> endpoints;
    std::vector<std::string> terminals;
    int width = 1;
  };

  // A module's gate-level schematic: its parent ports in
  // declaration order, its primitive cells sorted by instance
  // name, and its nets sorted by wire name. Structural only: no
  // delay, slew, capacitance, or slack is carried, because no
  // Liberty timing exists at this stage.
  struct SchematicData {
    std::string module;
    std::vector<BlockPort> parent_ports;
    std::vector<SchematicGate> gates;
    std::vector<SchematicNet> nets;
  };

  // Reads one module's gate-level schematic from the live
  // design, without running any pass (like Hierarchy and
  // BlockDiagram). Fails with kInvalidArgument when the module
  // is not in the live design, and with kInvalidState when the
  // engine does not own the session. Callers gate on
  // elaboration; the walk itself reads whatever design is live,
  // so it reports the elaborated design's primitives, not a
  // later optimized netlist: after synth_generic replaces the
  // live design, submodule boundaries are gone and a nested
  // leaf module no longer exists to query.
  Result<SchematicData> Schematic(const std::string& module);

  // Maps the live design onto the AIG form ABC reads: techmap
  // first, which converts sequential cells to their simple
  // forms ($dff to $_DFF_P_, so the BLIF backend writes them
  // as .latch lines) using the staged share techmap.v, then
  // aigmap for the combinational cells. Sequential cells stay
  // sequential, only in the simple form. Fails with
  // kInvalidArgument when a pass rejects the design, and with
  // kInvalidState when the engine does not own the session.
  // AigMap is the entry point of every synthesis run (both
  // synth_generic and synth_map call it first), so it first
  // raises the process-global autoidx counter to the
  // canonical grid value (raise-only; see the implementation
  // note): the counter's value would otherwise be baked
  // into the run's $auto$ and $abc$ names and make the
  // output depend on the process's prior history.
  Status AigMap();

  // Maps the live design's fine flip-flops and latches onto
  // the sequential cells of a Liberty library, through the
  // upstream dfflibmap pass. The caller runs AigMap first:
  // dfflibmap works on the fine forms techmap produces, and
  // its own legalization step (dfflegalize, which the pass
  // runs first) converts a flop into a library-expressible
  // form by adding inverters on control pins for unsupported
  // polarity and on the D and Q pins for an unsupported reset
  // value. Legalization would also happily invert a clock or
  // emulate a clock enable, which changes what the design
  // means ahead of CTS, so this method screens the fine shapes
  // before the pass runs and refuses by name every sequential
  // shape outside the mappable set: $_DFF_P_, $_DFF_PP0_,
  // $_DFF_PN0_, $_DFF_PN1_, $_DFF_PP1_, $_DLATCH_P_,
  // $_DLATCH_N_. Refused are all negedge-clock forms, the
  // clock-enable family ($_DFFE_), the synchronous-reset
  // family ($_SDFF), the set/reset and async-load families
  // ($_DFFSR, $_ALDFF), and latches with an asynchronous
  // reset; the refusal is kUnsupported, naming each offending
  // type and its count. After the pass, the method verifies
  // no sequential cell remains unmapped (the same refusal if
  // one does). Fails with kIoError when the Liberty cannot be
  // read, with kInvalidArgument when the pass rejects the
  // design, and with kInvalidState when the engine does not
  // own the session.
  Status DffLibMap(const std::string& liberty_path);

  // The tier 2 shape screen on its own (synth_map sequential
  // design doc, section 3): Ok when every sequential cell in
  // the live design has a mapped form, else kUnsupported
  // naming each refused type and its count. DffLibMap runs the
  // same screen before dfflibmap. synth_map's sequential path
  // (Route B) also runs it before AbcLibertyMap, while the
  // design still holds the fine forms the refusal names: the
  // abc pass works on the shapes it extracts, and a shape
  // absorbed there could no longer be refused under its fine
  // name.
  Status ScreenSequentialShapes();

  // Maps the live design's combinational logic to a Liberty's
  // cells with the upstream abc pass in its sequential
  // configuration, abc -dff -liberty <path> (synth_map
  // sequential design doc, section 2, Route B): each clock
  // domain's fine flops pass through ABC as latches and come
  // back as fine flops with their clock, enable, and reset
  // connections intact, and cells the pass does not extract
  // (latches, and the library cells DffLibMap already placed)
  // stay in place as boundary cells.
  // target is "delay" (the pass's default mapping script) or
  // "area" (the same steps with the mapper's area switch; the
  // pass has no area knob of its own); anything else is
  // kInvalidArgument. kIoError when the Liberty cannot be
  // read.
  Status AbcLibertyMap(const std::string& liberty_path,
                       const std::string& target);

  // Writes the live design as the sequential path's mapped
  // netlist: WriteVerilog, but first clearing the signed flag
  // on every wire. A mapped netlist's wires carry no
  // arithmetic meaning, so the flag is inert for the netlist
  // itself; it is also the one piece of RTL metadata the STA
  // Verilog reader cannot parse (its grammar has no signed
  // wire declaration), so a design with signed RTL signals
  // would otherwise produce a mapped netlist the synth_map
  // judgement and run_timing cannot read back.
  Status WriteMappedVerilog(const std::string& path);

  // Optimizes the live design's combinational logic with ABC
  // in process, through the upstream `abc -dff` pass: the pass
  // extracts the design's flip-flops, runs ABC on the
  // combinational remainder, and re-attaches clock and reset,
  // so the optimized design stays sequential. The caller runs
  // AigMap first: the pass only handles the fine flop cells
  // techmap produces ($_DFF_*), and coarse $adff cells are
  // skipped by its domain seeding, so calling it on the
  // elaborated design directly extracts nothing. The EOS
  // script name maps onto the pass's -script input: default
  // runs strash plus balance, rewrite, refactor, resub,
  // balance; balance and rewrite run strash plus their one
  // step; none runs strash only. The pass is driven in
  // process (YOSYS_LINK_ABC), never by spawning an external
  // yosys-abc executable, so no AbcEngine may be alive while
  // it runs: Abc_RealMain stops the global ABC frame at the
  // end, and a live AbcEngine would hold a dangling cached
  // frame pointer. Fails with kInvalidArgument when the script
  // name is unknown, when the design has no flip-flop for the
  // pass to extract, or when any module holds more than one
  // clock domain (the pass's own domain: one clock signal
  // with its enable and reset signals and their polarities,
  // per module; multi-clock fails fast), and with
  // kInvalidState when the engine does not own the session.
  // Running ABC in process writes an abc.history file into
  // the working directory; this method removes the file it
  // creates, and never touches one that was already there.
  Status AbcDff(const std::string& script);

  // Writes the live design as Verilog to the given path, in the
  // form the Verilog backend produces (simple gates as continuous
  // assignments), without attributes: ABC's Verilog reader
  // rejects Yosys attribute lines, so the bridge form omits
  // them. Fails with kIoError when the file cannot be
  // written, with kInvalidArgument when a pass rejects the
  // design, and with kInvalidState when the engine does not own
  // the session.
  Status WriteVerilog(const std::string& path);

  // Writes the live design as BLIF to the given path, for the
  // named top module (validated as a plain identifier before
  // any pass runs, like Elaborate). This is the bridge to ABC:
  // the Verilog backend renders a sequential cell as a vector
  // always block, and ABC's Verilog reader cannot parse a
  // vector flop (it looks up the whole bus name as one net and
  // reports the output wire undefined), while the BLIF backend
  // bit-blasts buses and writes each flip-flop as a .latch
  // line, which ABC's BLIF reader handles natively. Fails with
  // kIoError when the file cannot be written, with
  // kInvalidArgument when the top is not a plain identifier or
  // a pass rejects the design, and with kInvalidState when the
  // engine does not own the session.
  Status WriteBlif(const std::string& path, const std::string& top);

 private:
  bool owns_ = false;
};

}  // namespace eos::synth

#endif  // EOS_SYNTH_YOSYS_H_
