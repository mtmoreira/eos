// issue_list: the GUI's unified issues model (L6 interface,
// Qt-free).
#include "eos/ui/issue_list.h"

#include <algorithm>
#include <string>
#include <vector>

namespace eos::ui {

namespace {

// Severity order for the stable sort: errors first, then
// warnings, then info.
int SeverityRank(const std::string& severity) {
  if (severity == "error") return 0;
  if (severity == "warning") return 1;
  return 2;
}

ListedIssue ElaborationRow(const GuiIssue& issue) {
  ListedIssue row;
  row.source = IssueSource::kElaboration;
  row.severity = issue.severity;
  row.code = issue.code;
  row.message = issue.message;
  row.object = IssuesModel::DisplayPath(issue);
  row.module = issue.module;
  row.file = issue.file;
  row.line = issue.line;
  row.has_bbox = false;
  row.path = issue.path;
  row.target = issue.target;
  return row;
}

ListedIssue DrcRow(const SignoffDrcViolation& violation) {
  ListedIssue row;
  row.source = IssueSource::kDrc;
  row.severity = "error";
  row.code = violation.check;
  row.message = violation.detail;
  row.object = violation.net;
  row.layer = violation.layer;
  row.has_bbox = true;
  row.x1 = violation.x1;
  row.y1 = violation.y1;
  row.x2 = violation.x2;
  row.y2 = violation.y2;
  row.net = violation.net;
  return row;
}

ListedIssue LvsRow(const SignoffLvsMismatch& mismatch) {
  ListedIssue row;
  row.source = IssueSource::kLvs;
  row.severity = "error";
  row.code = mismatch.kind;
  std::string message = mismatch.kind + " net=" + mismatch.net;
  if (mismatch.kind == "open") {
    message += " pin=" + mismatch.pin;
  } else if (mismatch.kind == "short") {
    message += " other_net=" + mismatch.other_net;
  }
  if (!mismatch.layer.empty()) message += " layer=" + mismatch.layer;
  row.message = message;
  row.object = mismatch.net;
  row.layer = mismatch.layer;
  row.has_bbox = true;
  row.x1 = mismatch.x1;
  row.y1 = mismatch.y1;
  row.x2 = mismatch.x2;
  row.y2 = mismatch.y2;
  row.net = mismatch.net;
  return row;
}

}  // namespace

void IssueListModel::Build(const IssuesModel& issues,
                           const SignoffModel& signoff) {
  std::vector<ListedIssue> rows;
  for (const GuiIssue& issue : issues.Issues()) {
    rows.push_back(ElaborationRow(issue));
  }
  for (const SignoffDrcViolation& violation :
       signoff.DrcViolationList()) {
    rows.push_back(DrcRow(violation));
  }
  for (const SignoffLvsMismatch& mismatch : signoff.LvsMismatchList()) {
    rows.push_back(LvsRow(mismatch));
  }
  // Stable sort by severity only: each source's internal
  // order (the IssuesModel's severity sort, the payload order
  // of the violations and mismatches) survives, and DRC rows
  // stay ahead of LVS rows among the errors.
  std::stable_sort(rows.begin(), rows.end(),
                   [](const ListedIssue& a, const ListedIssue& b) {
                     return SeverityRank(a.severity) <
                            SeverityRank(b.severity);
                   });
  rows_ = rows;
}

void IssueListModel::Clear() { rows_.clear(); }

std::size_t IssueListModel::ElaborationCount() const {
  std::size_t count = 0;
  for (const ListedIssue& row : rows_) {
    if (row.source == IssueSource::kElaboration) ++count;
  }
  return count;
}

std::size_t IssueListModel::DrcCount() const {
  std::size_t count = 0;
  for (const ListedIssue& row : rows_) {
    if (row.source == IssueSource::kDrc) ++count;
  }
  return count;
}

std::size_t IssueListModel::LvsCount() const {
  std::size_t count = 0;
  for (const ListedIssue& row : rows_) {
    if (row.source == IssueSource::kLvs) ++count;
  }
  return count;
}

int IssueListModel::ErrorCount() const {
  int count = 0;
  for (const ListedIssue& row : rows_) {
    if (row.severity == "error") ++count;
  }
  return count;
}

int IssueListModel::WarningCount() const {
  int count = 0;
  for (const ListedIssue& row : rows_) {
    if (row.severity == "warning") ++count;
  }
  return count;
}

int IssueListModel::InfoCount() const {
  int count = 0;
  for (const ListedIssue& row : rows_) {
    if (row.severity == "info") ++count;
  }
  return count;
}

std::string IssueListModel::SourceName(IssueSource source) {
  if (source == IssueSource::kDrc) return "drc";
  if (source == IssueSource::kLvs) return "lvs";
  return "elaboration";
}

}  // namespace eos::ui
