// issue_list: the GUI's unified issues model (L6 interface,
// Qt-free).
//
// The model the Issues subwindow reads (GUI refactor U7,
// design section 3.6): one merged, severity-ordered list over
// the three issue sources the session holds: elaboration
// diagnostics (IssuesModel), located DRC violations
// (SignoffModel), and located LVS mismatches (SignoffModel).
// Each row keeps its source, its object reference, and its
// bounding box where one exists, so the view can locate it:
// elaboration rows navigate the hierarchy (the PanelsView-era
// behavior), DRC/LVS rows publish a region selection for the
// Layout tab. The merge is a pure function of the two models:
// no payload, no dispatch, so it cannot fail, and a rebuild
// replaces the rows whole.
#ifndef EOS_UI_ISSUE_LIST_H_
#define EOS_UI_ISSUE_LIST_H_

#include <cstddef>
#include <string>
#include <vector>

#include "eos/ui/issues.h"
#include "eos/ui/signoff.h"

namespace eos::ui {

// Which source a merged row came from.
enum class IssueSource { kElaboration, kDrc, kLvs };

// One row of the merged list.
struct ListedIssue {
  IssueSource source = IssueSource::kElaboration;
  // "error", "warning", or "info". DRC violations and LVS
  // mismatches are always "error": each is a failed check.
  std::string severity;
  // Elaboration: the diagnostic code. DRC: the check that
  // fired. LVS: the mismatch kind ("open", "short",
  // "floating").
  std::string code;
  // Elaboration: the diagnostic text. DRC: the violation
  // detail. LVS: a one-line summary (kind, net, pin or other
  // net, layer).
  std::string message;
  // What the row is about: elaboration rows carry the
  // issue's display path (hierarchy path plus "/target" when
  // it names a cell or wire); DRC/LVS rows carry the net.
  std::string object;
  // Elaboration only: the owning module, source file, and
  // line; empty and 0 for DRC/LVS rows.
  std::string module;
  std::string file;
  int line = 0;
  // DRC/LVS only: the layer; empty for elaboration rows.
  std::string layer;
  // The bounding box in DBU, and whether the row has one:
  // DRC violations and LVS mismatches always do;
  // elaboration rows never do.
  bool has_bbox = false;
  int x1 = 0;
  int y1 = 0;
  int x2 = 0;
  int y2 = 0;
  // Locate references. Elaboration rows carry the hierarchy
  // path and the target cell or wire. DRC/LVS rows carry the
  // net (also in `object`) and no path or target.
  std::string path;
  std::string target;
  std::string net;
};

class IssueListModel {
 public:
  // Rebuilds the merged list from the two source models:
  // elaboration rows first, then DRC violations, then LVS
  // mismatches, stable-sorted by severity (error, warning,
  // info) so each source's internal order survives. An
  // unloaded source contributes no rows. A rebuild replaces
  // the previous rows whole.
  void Build(const IssuesModel& issues, const SignoffModel& signoff);
  void Clear();

  const std::vector<ListedIssue>& Rows() const { return rows_; }
  std::size_t ElaborationCount() const;
  std::size_t DrcCount() const;
  std::size_t LvsCount() const;
  int ErrorCount() const;
  int WarningCount() const;
  int InfoCount() const;
  // The source name as the view renders it: "elaboration",
  // "drc", or "lvs".
  static std::string SourceName(IssueSource source);

 private:
  std::vector<ListedIssue> rows_;
};

}  // namespace eos::ui

#endif  // EOS_UI_ISSUE_LIST_H_
