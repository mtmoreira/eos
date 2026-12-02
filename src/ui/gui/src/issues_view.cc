// gui: the Issues subwindow (Qt only).
#include "issues_view.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <string>
#include <vector>

#include "eos/ui/gui.h"
#include "eos/ui/issues.h"

namespace eos::ui {

namespace {

// The table's columns: severity, origin, code, message,
// object, detail, module, and the per-row Locate button.
const int kSeverityColumn = 0;
const int kOriginColumn = 1;
const int kCodeColumn = 2;
const int kMessageColumn = 3;
const int kObjectColumn = 4;
const int kDetailColumn = 5;
const int kModuleColumn = 6;
const int kLocateColumn = 7;

bool SeverityShown(const ListedIssue& row, bool errors, bool warnings,
                   bool infos) {
  if (row.severity == "error") return errors;
  if (row.severity == "warning") return warnings;
  return infos;
}

// The detail column: the source location for elaboration
// rows, the layer for DRC/LVS rows.
std::string DetailText(const ListedIssue& row) {
  if (row.source == IssueSource::kElaboration) {
    if (row.file.empty()) return "(no location)";
    if (row.line == 0) return row.file;
    return row.file + ":" + std::to_string(row.line);
  }
  return row.layer;
}

std::string RowSignature(const ListedIssue& row) {
  std::string signature = IssueListModel::SourceName(row.source);
  signature += ",";
  signature += row.severity;
  signature += ",";
  signature += row.code;
  signature += ",";
  signature += row.message;
  signature += ",";
  signature += row.object;
  signature += ",";
  signature += row.module;
  signature += ",";
  signature += row.file;
  signature += ",";
  signature += std::to_string(row.line);
  signature += ",";
  signature += row.layer;
  signature += ",";
  signature += row.path;
  signature += ",";
  signature += row.target;
  signature += ",";
  signature += row.net;
  signature += ",";
  signature += std::to_string(row.x1);
  signature += ",";
  signature += std::to_string(row.y1);
  signature += ",";
  signature += std::to_string(row.x2);
  signature += ",";
  signature += std::to_string(row.y2);
  return signature;
}

}  // namespace

IssuesView::IssuesView(SessionView& view, QWidget* parent)
    : QWidget(parent), view_(view) {
  auto* layout = new QVBoxLayout(this);
  header_ = new QLabel(this);
  header_->setWordWrap(true);
  layout->addWidget(header_);
  auto* filters = new QWidget(this);
  auto* filters_layout = new QHBoxLayout(filters);
  filters_layout->addWidget(new QLabel("Show:", filters));
  errors_box_ = new QCheckBox("Errors", filters);
  errors_box_->setChecked(true);
  warnings_box_ = new QCheckBox("Warnings", filters);
  warnings_box_->setChecked(true);
  infos_box_ = new QCheckBox("Info", filters);
  infos_box_->setChecked(true);
  filters_layout->addWidget(errors_box_);
  filters_layout->addWidget(warnings_box_);
  filters_layout->addWidget(infos_box_);
  filters_layout->addStretch();
  layout->addWidget(filters);
  const auto rebuild = [this]() {
    if (!refreshing_) RebuildTable();
  };
  connect(errors_box_, &QCheckBox::toggled, rebuild);
  connect(warnings_box_, &QCheckBox::toggled, rebuild);
  connect(infos_box_, &QCheckBox::toggled, rebuild);
  table_ = new QTableWidget(this);
  table_->setColumnCount(8);
  table_->setHorizontalHeaderLabels(
      {"Severity", "Origin", "Code", "Message", "Object", "Detail",
       "Module", ""});
  table_->setEditTriggers(QTableWidget::NoEditTriggers);
  table_->setSelectionBehavior(QTableWidget::SelectRows);
  table_->setSelectionMode(QTableWidget::SingleSelection);
  layout->addWidget(table_, 1);
  connect(table_, &QTableWidget::cellClicked,
          [this](int row, int column) {
            selected_row_ = row;
            // A row click locates the issue, as the
            // transitional host did; the Locate button in the
            // last column does the same for its own row.
            if (column != kLocateColumn) LocateRow(row);
          });
  Refresh();
}

void IssuesView::Refresh() {
  refreshing_ = true;
  header_->setText(QString::fromStdString(HeaderText()));
  const std::string signature = [&]() {
    std::string signature = view_.IssueList().Rows().empty()
                                ? std::string("empty")
                                : std::string("");
    for (const ListedIssue& row : view_.IssueList().Rows()) {
      signature += "|";
      signature += RowSignature(row);
    }
    signature += errors_box_->isChecked() ? "|errors" : "|no-errors";
    signature += warnings_box_->isChecked() ? "|warnings"
                                            : "|no-warnings";
    signature += infos_box_->isChecked() ? "|infos" : "|no-infos";
    return signature;
  }();
  if (signature != signature_) {
    signature_ = signature;
    RebuildTable();
  }
  refreshing_ = false;
}

int IssuesView::RowCount() const { return table_->rowCount(); }

void IssuesView::SelectRow(int row) {
  if (row < 0 || row >= table_->rowCount()) return;
  selected_row_ = row;
  table_->selectRow(row);
}

void IssuesView::LocateRow(int row) {
  const std::vector<const ListedIssue*> visible = VisibleRows();
  if (row < 0 || row >= static_cast<int>(visible.size())) return;
  selected_row_ = row;
  Locate(*visible[row]);
}

void IssuesView::LocateSelected() { LocateRow(selected_row_); }

std::string IssuesView::HeaderText() const {
  const IssueListModel& list = view_.IssueList();
  const IssuesModel& issues = view_.Issues();
  const SignoffModel& signoff = view_.Signoff();
  if (!issues.Loaded() && !signoff.Loaded()) {
    return "No elaborated design yet. Run eos::elaborate to check "
           "the design.";
  }
  std::string text;
  if (list.Rows().empty()) {
    text = "No issues. ";
  } else {
    text = std::to_string(list.ErrorCount()) + " error" +
           (list.ErrorCount() == 1 ? "" : "s") + ", " +
           std::to_string(list.WarningCount()) + " warning" +
           (list.WarningCount() == 1 ? "" : "s") + ", " +
           std::to_string(list.InfoCount()) + " info. ";
  }
  // The per-source breakdown, only for sources with rows.
  bool first = true;
  const auto add_source = [&](std::size_t count, const char* word) {
    if (count == 0) return;
    if (!first) text += "; ";
    first = false;
    text += word;
    text += ": ";
    text += std::to_string(count);
  };
  add_source(list.ElaborationCount(), "Elaboration");
  add_source(list.DrcCount(), "DRC");
  add_source(list.LvsCount(), "LVS");
  if (!first) text += ". ";
  if (issues.Loaded()) {
    text += "Checked: " + issues.Checked() + " (" + issues.Netlist() +
            " netlist).";
  }
  return text;
}

std::string IssuesView::TabText() const {
  const IssueListModel& list = view_.IssueList();
  const int errors = list.ErrorCount();
  const int warnings = list.WarningCount();
  const int infos = list.InfoCount();
  if (errors == 0 && warnings == 0 && infos == 0) return "Issues";
  std::string text = "Issues (";
  bool first = true;
  auto add = [&](int count, const char* word) {
    if (count == 0) return;
    if (!first) text += ", ";
    first = false;
    text += std::to_string(count);
    text += " ";
    text += word;
    if (count != 1) text += "s";
  };
  add(errors, "error");
  add(warnings, "warning");
  add(infos, "info");
  text += ")";
  return text;
}

void IssuesView::SetSeverityFilter(bool errors, bool warnings,
                                   bool infos) {
  errors_box_->setChecked(errors);
  warnings_box_->setChecked(warnings);
  infos_box_->setChecked(infos);
  RebuildTable();
}

std::vector<const ListedIssue*> IssuesView::VisibleRows() const {
  std::vector<const ListedIssue*> visible;
  for (const ListedIssue& row : view_.IssueList().Rows()) {
    if (!SeverityShown(row, errors_box_->isChecked(),
                       warnings_box_->isChecked(),
                       infos_box_->isChecked())) {
      continue;
    }
    visible.push_back(&row);
  }
  return visible;
}

void IssuesView::RebuildTable() {
  const std::vector<const ListedIssue*> visible = VisibleRows();
  table_->setRowCount(static_cast<int>(visible.size()));
  int row = 0;
  for (const ListedIssue* issue : visible) {
    table_->setItem(
        row, kSeverityColumn,
        new QTableWidgetItem(
            QString::fromStdString(issue->severity)));
    table_->setItem(
        row, kOriginColumn,
        new QTableWidgetItem(QString::fromStdString(
            IssueListModel::SourceName(issue->source))));
    table_->setItem(
        row, kCodeColumn,
        new QTableWidgetItem(QString::fromStdString(issue->code)));
    table_->setItem(
        row, kMessageColumn,
        new QTableWidgetItem(QString::fromStdString(issue->message)));
    table_->setItem(
        row, kObjectColumn,
        new QTableWidgetItem(QString::fromStdString(issue->object)));
    table_->setItem(
        row, kDetailColumn,
        new QTableWidgetItem(
            QString::fromStdString(DetailText(*issue))));
    table_->setItem(
        row, kModuleColumn,
        new QTableWidgetItem(QString::fromStdString(issue->module)));
    auto* locate = new QPushButton("Locate", table_);
    connect(locate, &QPushButton::clicked, [this, row]() {
      LocateRow(row);
    });
    table_->setCellWidget(row, kLocateColumn, locate);
    ++row;
  }
  if (selected_row_ >= table_->rowCount()) selected_row_ = -1;
}

void IssuesView::Locate(const ListedIssue& row) {
  if (row.source == IssueSource::kElaboration) {
    // The PanelsView-era sequence, unchanged: select the
    // instance path and descend the diagram, highlight the
    // gate when the level is a leaf, then the action callback
    // shows the Schematic tab and refreshes.
    if (!view_.LocateInstance(row.path)) return;
    if (view_.DiagramLevelIsLeaf() && on_highlight_gate_) {
      on_highlight_gate_(row.target);
    }
    if (action_callback_) action_callback_();
    return;
  }
  // A DRC/LVS row: publish the violation's region selection
  // (the Layout canvas centers its bounding box on refresh),
  // then the layout callback shows the Layout tab and
  // refreshes. A row without a box cannot locate.
  if (!row.has_bbox) return;
  view_.Selection().SelectRegion(row.net, row.x1, row.y1, row.x2,
                                 row.y2);
  if (layout_callback_) layout_callback_();
}

}  // namespace eos::ui
