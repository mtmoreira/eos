// gui: the Session subwindow (Qt only).
#include "session_view.h"

#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <string>
#include <vector>

#include "eos/ui/gui.h"
#include "panel_text.h"

namespace eos::ui {

namespace {

// The ECO section's empty state, naming the command that
// fills it, so the tab never looks like a session with no
// ECO work when the run simply has not happened.
const char* kEcoNotRun =
    "(ECO not run yet: run eos::close_timing first)";

}  // namespace

SessionStateView::SessionStateView(SessionView& view, QWidget* parent)
    : QWidget(parent), view_(view) {
  auto* layout = new QVBoxLayout(this);
  auto* project_label = new QLabel("Project", this);
  layout->addWidget(project_label);
  project_text_ = new QPlainTextEdit(this);
  project_text_->setObjectName("session_project_text");
  project_text_->setReadOnly(true);
  project_text_->setMaximumHeight(110);
  layout->addWidget(project_text_);
  auto* records_label = new QLabel("Stage records", this);
  layout->addWidget(records_label);
  records_ = new QTableWidget(this);
  records_->setObjectName("session_records_table");
  records_->setColumnCount(2);
  records_->setHorizontalHeaderLabels({"Record", "State"});
  records_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  records_->setSelectionMode(QAbstractItemView::NoSelection);
  layout->addWidget(records_, 1);
  auto* checkpoint_row = new QWidget(this);
  auto* checkpoint_layout = new QHBoxLayout(checkpoint_row);
  checkpoint_label_ = new QLabel("Checkpoint: none", checkpoint_row);
  checkpoint_label_->setObjectName("session_checkpoint_label");
  checkpoint_layout->addWidget(checkpoint_label_, 1);
  checkpoint_button_ = new QPushButton("Checkpoint...", checkpoint_row);
  checkpoint_button_->setObjectName("session_checkpoint_button");
  checkpoint_layout->addWidget(checkpoint_button_);
  restore_button_ = new QPushButton("Restore...", checkpoint_row);
  restore_button_->setObjectName("session_restore_button");
  checkpoint_layout->addWidget(restore_button_);
  layout->addWidget(checkpoint_row);
  auto* eco_label = new QLabel("ECO (timing closure)", this);
  layout->addWidget(eco_label);
  eco_text_ = new QPlainTextEdit(this);
  eco_text_->setObjectName("session_eco_text");
  eco_text_->setReadOnly(true);
  layout->addWidget(eco_text_, 1);
  connect(checkpoint_button_, &QPushButton::clicked, [this]() {
    bool ok = false;
    const QString path = QInputDialog::getText(
        this, "Checkpoint", "Checkpoint path:", QLineEdit::Normal,
        QString::fromStdString(view_.CheckpointName()), &ok);
    if (!ok || path.isEmpty()) return;
    SaveCheckpoint(path.toStdString());
  });
  connect(restore_button_, &QPushButton::clicked, [this]() {
    bool ok = false;
    const QString path = QInputDialog::getText(
        this, "Restore", "Checkpoint path:", QLineEdit::Normal,
        QString::fromStdString(view_.CheckpointName()), &ok);
    if (!ok || path.isEmpty()) return;
    RestoreCheckpoint(path.toStdString());
  });
  Refresh();
}

void SessionStateView::Refresh() {
  if (refreshing_) return;
  refreshing_ = true;
  const std::string project = BuildProjectText();
  const std::vector<RecordRow> rows = BuildRecords();
  const std::string checkpoint =
      "Checkpoint: " +
      (view_.CheckpointName().empty() ? std::string("none")
                                      : view_.CheckpointName());
  const std::string eco = view_.Eco().Loaded()
                              ? RenderEcoText(view_.Eco())
                              : std::string(kEcoNotRun);
  std::string signature = project;
  for (const RecordRow& row : rows) {
    signature += row.name;
    signature += row.present ? ": recorded\n" : ": not recorded\n";
  }
  signature += checkpoint;
  signature += eco;
  if (signature != signature_) {
    signature_ = signature;
    project_text_->setPlainText(QString::fromStdString(project));
    rows_ = rows;
    RebuildGrid(rows);
    checkpoint_label_->setText(QString::fromStdString(checkpoint));
    eco_text_->setPlainText(QString::fromStdString(eco));
  }
  refreshing_ = false;
}

bool SessionStateView::SaveCheckpoint(const std::string& path) {
  const CommandResult result = view_.Dispatch("checkpoint", {path});
  if (!result.ok) return false;
  Refresh();
  if (action_callback_) action_callback_();
  return true;
}

bool SessionStateView::RestoreCheckpoint(const std::string& path) {
  const CommandResult result = view_.Dispatch("restore", {path});
  if (!result.ok) return false;
  Refresh();
  if (action_callback_) action_callback_();
  return true;
}

std::string SessionStateView::ProjectText() const {
  return project_text_->toPlainText().toStdString();
}

int SessionStateView::RecordCount() const {
  return static_cast<int>(rows_.size());
}

std::string SessionStateView::RecordName(int row) const {
  if (row < 0 || row >= static_cast<int>(rows_.size())) return "";
  return rows_[row].name;
}

std::string SessionStateView::RecordState(int row) const {
  if (row < 0 || row >= static_cast<int>(rows_.size())) return "";
  return rows_[row].present ? "recorded" : "not recorded";
}

std::string SessionStateView::CheckpointText() const {
  return checkpoint_label_->text().toStdString();
}

std::string SessionStateView::EcoText() const {
  return eco_text_->toPlainText().toStdString();
}

std::vector<SessionStateView::RecordRow> SessionStateView::BuildRecords()
    const {
  // The same sources the transitional host read, in the
  // stepper's order: the step contracts for the first four
  // records (there is no model behind them), the models'
  // Loaded states for the rest, and the Signoff record the
  // host showed as its thirteenth row.
  std::vector<RecordRow> rows;
  const auto add = [&rows](const char* name, bool present) {
    rows.push_back(RecordRow{std::string(name), present});
  };
  add("Read", view_.ReadStep() == StepStatus::kDone);
  add("Elaborate", view_.ElaborateStep() == StepStatus::kDone);
  add("Generic synth", view_.GenericStep() == StepStatus::kDone);
  add("Synthesis", view_.SynthesisStep() == StepStatus::kDone);
  add("Floorplan", view_.Floorplan().Loaded());
  add("Place", view_.Placement().Loaded());
  add("CTS", view_.Cts().Loaded());
  add("Route", view_.Route().Loaded());
  add("Extract", view_.Extract().Loaded());
  add("Finish", view_.Finish().Loaded());
  add("GDS export", view_.Gds().Loaded());
  add("ECO", view_.Eco().Loaded());
  add("Signoff", view_.Signoff().Loaded());
  return rows;
}

std::string SessionStateView::BuildProjectText() const {
  const PanelsModel& panels = view_.Panels();
  std::string out;
  out += "Top: ";
  out += panels.parsed ? panels.top : "(none)";
  out += "\nVerilog: ";
  out += panels.parsed ? panels.verilog_path : "(none)";
  out += "\nFilelist: ";
  if (panels.parsed && !panels.filelist_path.empty()) {
    out += panels.filelist_path + " (" +
           std::to_string(panels.filelist_files.size()) + " files)";
  } else {
    out += "(none)";
  }
  out += "\nScenarios: ";
  const auto scenarios =
      view_.context().project.scenarios.ActiveScenarios();
  if (scenarios.empty()) {
    out += "(none)";
  } else {
    bool first = true;
    for (const eos::db::Scenario* scenario : scenarios) {
      if (!first) out += ", ";
      first = false;
      out += scenario->name + " (" + scenario->mode + "/" +
             scenario->corner + "/" +
             (scenario->parasitics == eos::db::ParasiticsLevel::kExtracted
                  ? "extracted"
                  : "estimate") +
             ")";
    }
  }
  out += "\n";
  return out;
}

void SessionStateView::RebuildGrid(const std::vector<RecordRow>& rows) {
  records_->setRowCount(static_cast<int>(rows.size()));
  for (int row = 0; row < static_cast<int>(rows.size()); ++row) {
    records_->setItem(
        row, 0,
        new QTableWidgetItem(QString::fromStdString(rows[row].name)));
    records_->setItem(
        row, 1,
        new QTableWidgetItem(QString::fromStdString(
            rows[row].present ? "recorded" : "not recorded")));
  }
}

}  // namespace eos::ui
