// gui: the Reports subwindow (Qt only).
#include "reports_view.h"

#include <QHBoxLayout>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

#include <string>
#include <vector>

#include "eos/session/ledger.h"
#include "eos/session/reports.h"
#include "eos/ui/gui.h"
#include "panel_text.h"

namespace eos::ui {

namespace {

// The on-demand report commands whose results live on
// this tab, in display order: every report command whose
// NavigationForCommand destination is the Reports tab.
// report_timing is not here: its results are rendered by
// the Timing Paths tab, and dispatching it from this tab
// would move the user to that tab on refresh.
const char* kOnDemandCommands[] = {
    "report_clock",
    "report_constraint",
    "report_analysis_coverage",
    "report_qor",
    "report_bottleneck",
};

const char* ProofName(session::ProofStatus proof) {
  switch (proof) {
    case session::ProofStatus::kPass: return "pass";
    case session::ProofStatus::kFail: return "fail";
    case session::ProofStatus::kUnknown: return "unknown";
  }
  return "unknown";
}

// The binding's standing, as the registry reads it live
// from the ledger: a stale report is labeled STALE.
std::string BindingBody(const session::ReportStatus& status,
                        const std::string& name) {
  std::string body = "Report: " + name + "\n";
  if (!status.found) {
    body += "(missing: the binding's ledger artifact is gone)\n";
    return body;
  }
  body += "status: ";
  if (!status.valid) {
    body += "invalid";
  } else if (status.current) {
    body += "current";
  } else {
    body += "STALE";
  }
  body += "\n";
  body += "proof: " + std::string(ProofName(status.proof)) + "\n";
  body += "bound revision: " +
          std::to_string(status.bound_revision) + "\n";
  body += "current revision: " +
          std::to_string(status.current_revision) + "\n";
  if (status.valid && !status.current) {
    body += "This report was bound to an older revision: "
            "its inputs changed since it was registered. "
            "Re-run the report to refresh it.\n";
  }
  return body;
}

}  // namespace

ReportsView::ReportsView(SessionView& view, QWidget* parent)
    : QWidget(parent), view_(view) {
  auto* layout = new QVBoxLayout(this);
  auto* body = new QWidget(this);
  auto* body_layout = new QHBoxLayout(body);
  list_ = new QListWidget(body);
  list_->setObjectName("reports_entry_list");
  body_layout->addWidget(list_, 1);
  auto* right = new QWidget(body);
  auto* right_layout = new QVBoxLayout(right);
  run_button_ = new QPushButton("Run", right);
  run_button_->setObjectName("reports_run_button");
  run_button_->setEnabled(false);
  right_layout->addWidget(run_button_);
  text_ = new QPlainTextEdit(right);
  text_->setObjectName("reports_entry_text");
  text_->setReadOnly(true);
  right_layout->addWidget(text_, 1);
  body_layout->addWidget(right, 2);
  layout->addWidget(body, 1);
  connect(list_, &QListWidget::currentRowChanged, [this](int row) {
    selected_row_ = row;
    ShowSelected();
  });
  connect(run_button_, &QPushButton::clicked,
          [this]() { RunSelected(); });
  Refresh();
}

void ReportsView::Refresh() {
  if (refreshing_) return;
  refreshing_ = true;
  const std::vector<Entry> entries = BuildEntries();
  std::string signature;
  for (const Entry& entry : entries) {
    signature += entry.title;
    signature += "\n";
    signature += entry.body;
    signature += "\n";
  }
  if (signature != signature_) {
    signature_ = signature;
    entries_ = entries;
    RebuildList(entries);
  }
  entries_ = entries;
  if (selected_row_ < 0 && !entries_.empty()) selected_row_ = 0;
  if (selected_row_ >= static_cast<int>(entries_.size())) {
    selected_row_ = static_cast<int>(entries_.size()) - 1;
  }
  ShowSelected();
  refreshing_ = false;
}

void ReportsView::RunReport(const std::string& command) {
  bool known = false;
  for (const char* name : kOnDemandCommands) {
    if (command == name) known = true;
  }
  if (!known) return;
  const CommandResult result = view_.Dispatch(command, {});
  if (result.ok) {
    run_results_[command] = result.payload;
  } else {
    run_results_[command] =
        "report failed: " + result.message + "\n";
  }
  Refresh();
  if (action_callback_) action_callback_();
}

void ReportsView::RunSelected() {
  if (selected_row_ < 0 ||
      selected_row_ >= static_cast<int>(entries_.size())) {
    return;
  }
  const Entry& entry = entries_[selected_row_];
  if (entry.kind != Entry::Kind::kOnDemand) return;
  RunReport(entry.command);
}

int ReportsView::EntryCount() const {
  return static_cast<int>(entries_.size());
}

std::string ReportsView::EntryTitle(int row) const {
  if (row < 0 || row >= static_cast<int>(entries_.size())) return "";
  return entries_[row].title;
}

std::string ReportsView::EntryText(int row) const {
  if (row < 0 || row >= static_cast<int>(entries_.size())) return "";
  return entries_[row].body;
}

void ReportsView::SelectRow(int row) {
  if (row < 0 || row >= static_cast<int>(entries_.size())) return;
  selected_row_ = row;
  list_->setCurrentRow(row);
  ShowSelected();
}

std::string ReportsView::SelectedText() const {
  if (selected_row_ < 0 ||
      selected_row_ >= static_cast<int>(entries_.size())) {
    return "";
  }
  return entries_[selected_row_].body;
}

std::vector<ReportsView::Entry> ReportsView::BuildEntries() const {
  std::vector<Entry> entries;
  // The model entries first, in the PanelsView-era order:
  // the synthesis results, the opt log, the extraction
  // section. The text is the same Render*Text output the
  // transitional hosts showed.
  Entry synthesis;
  synthesis.kind = Entry::Kind::kModel;
  synthesis.title = "Synthesis";
  synthesis.body = RenderResultsText(view_.Panels());
  entries.push_back(synthesis);
  Entry opt_log;
  opt_log.kind = Entry::Kind::kModel;
  opt_log.title = "Opt log";
  opt_log.body = RenderOptLogText(view_.Panels());
  entries.push_back(opt_log);
  Entry extraction;
  extraction.kind = Entry::Kind::kModel;
  extraction.title = "Extraction";
  extraction.body = RenderExtractText(view_.Extract());
  entries.push_back(extraction);
  // The on-demand report commands.
  for (const char* name : kOnDemandCommands) {
    Entry entry;
    entry.kind = Entry::Kind::kOnDemand;
    entry.title = name;
    entry.command = name;
    const auto found = run_results_.find(name);
    if (found == run_results_.end()) {
      entry.body = "(not run yet: press Run to generate this report)\n";
    } else {
      entry.body = found->second;
    }
    entries.push_back(entry);
  }
  // The registry bindings, in registration order.
  const CommandContext& context = view_.context();
  for (const session::ReportBinding& binding :
       context.project.report_bindings) {
    Entry entry;
    entry.kind = Entry::Kind::kBinding;
    entry.title = binding.name;
    entry.binding = binding.name;
    entry.body = BindingBody(
        context.reports.StatusFor(context.project, binding.name),
        binding.name);
    entries.push_back(entry);
  }
  return entries;
}

void ReportsView::RebuildList(const std::vector<Entry>& entries) {
  const std::string selected_title =
      (selected_row_ >= 0 &&
       selected_row_ < static_cast<int>(entries_.size()))
          ? entries_[selected_row_].title
          : "";
  list_->clear();
  for (const Entry& entry : entries) {
    list_->addItem(QString::fromStdString(entry.title));
  }
  selected_row_ = -1;
  for (int row = 0; row < static_cast<int>(entries.size()); ++row) {
    if (entries[row].title == selected_title) selected_row_ = row;
  }
  if (selected_row_ < 0 && !entries.empty()) selected_row_ = 0;
  list_->setCurrentRow(selected_row_);
}

void ReportsView::ShowSelected() {
  if (selected_row_ < 0 ||
      selected_row_ >= static_cast<int>(entries_.size())) {
    text_->setPlainText("");
    run_button_->setEnabled(false);
    return;
  }
  const Entry& entry = entries_[selected_row_];
  text_->setPlainText(QString::fromStdString(entry.body));
  run_button_->setEnabled(entry.kind == Entry::Kind::kOnDemand);
}

}  // namespace eos::ui
