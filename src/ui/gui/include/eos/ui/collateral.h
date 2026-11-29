// collateral: the GUI's source-collateral model (L6 interface,
// Qt-free).
//
// The model the code editor (GUI refactor U3) reads: the design's
// source files from a synth_files payload, grouped by the module
// each file declares. The model is built only from the live
// session, never from mock data. Parsing is all-or-nothing like
// HierarchyModel: a malformed payload leaves the previous files
// untouched and reports false. A successful load replaces them.
#ifndef EOS_UI_COLLATERAL_H_
#define EOS_UI_COLLATERAL_H_

#include <string>
#include <vector>

namespace eos::ui {

// The kinds of source collateral the editor knows. The toggle
// offers all five; the payload only ever names four (UPF has no
// producer: EOS has no UPF collateral, so the kind stays
// disabled with its reason).
enum class CollateralKind { kRtl, kSdc, kUpf, kFilelist, kTcl };

// One source file, as the synth_files payload names it: its path,
// its kind, and the modules it declares (empty for the filelist
// itself and for the SDC, which declare no modules).
struct CollateralFile {
  std::string path;
  CollateralKind kind;
  std::vector<std::string> modules;
};

// The label a kind renders with in the editor toggle and the
// hierarchy badges: "RTL", "SDC", "UPF", "Filelist", "Tcl".
const char* CollateralKindLabel(CollateralKind kind);

// The toggle order: RTL, SDC, UPF, Filelist, Tcl.
const CollateralKind kCollateralKinds[] = {
    CollateralKind::kRtl, CollateralKind::kSdc, CollateralKind::kUpf,
    CollateralKind::kFilelist, CollateralKind::kTcl};

class CollateralModel {
 public:
  // Parses a synth_files payload: a "top=<module>" line, then one
  // "file path=<p> kind=<k> modules=<m,...>" line per file, in
  // fixed key order (path, kind, modules). Returns false (model
  // unchanged) on any malformed line, missing top line, unknown
  // kind, duplicate path, duplicate module in one file, or a
  // module name that is not a plain identifier. A successful
  // load replaces the previous files.
  bool LoadPayload(const std::string& payload);
  void Clear();

  bool Empty() const { return top_.empty(); }
  const std::string& Top() const { return top_; }
  const std::vector<CollateralFile>& Files() const { return files_; }

  // The files belonging to a module: files declaring it, plus the
  // design-level files (SDC and filelist, which declare no
  // modules) when the module is the top. In payload order.
  std::vector<const CollateralFile*> FilesForModule(
      const std::string& module) const;
  // How many files of a kind a module has (UPF is always zero:
  // EOS has no UPF collateral).
  int KindCount(const std::string& module, CollateralKind kind) const;
  // Why a kind is unavailable for a module, empty when it is
  // available: "EOS has no <Kind> collateral" when the kind
  // appears nowhere in the model, "no <Kind> collateral for this
  // block" when it appears for another block.
  std::string DisabledReason(const std::string& module,
                             CollateralKind kind) const;
  // The non-RTL kinds present for a module, in toggle order
  // (SDC, Filelist, Tcl): the hierarchy badge for the module.
  std::vector<CollateralKind> BadgeKinds(
      const std::string& module) const;

 private:
  std::string top_;
  std::vector<CollateralFile> files_;
};

}  // namespace eos::ui

#endif  // EOS_UI_COLLATERAL_H_
