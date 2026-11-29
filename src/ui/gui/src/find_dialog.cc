// gui: the Edit > Find dialog. See find_dialog.h for the
// contract.

#include "find_dialog.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

#include "eos/ui/gui.h"

namespace eos::ui {

namespace {

// The results list's label for one entry: the kind, the name,
// the owning path, and the detail (the owning module, or a
// file's role) when there is one.
QString EntryLabel(const FindEntry& entry) {
  const char* kind = "";
  switch (entry.kind) {
    case FindEntry::Kind::kInstance:
      kind = "Instance";
      break;
    case FindEntry::Kind::kNet:
      kind = "Net";
      break;
    case FindEntry::Kind::kPin:
      kind = "Pin";
      break;
    case FindEntry::Kind::kFile:
      kind = "File";
      break;
  }
  QString label = QString("%1 %2 - %3")
                      .arg(kind, QString::fromStdString(entry.name),
                           QString::fromStdString(entry.path));
  if (!entry.detail.empty()) {
    label += QString(" (%1)").arg(QString::fromStdString(entry.detail));
  }
  return label;
}

}  // namespace

FindDialog::FindDialog(SessionView& view, QWidget* parent)
    : QDialog(parent), view_(view) {
  setObjectName("FindDialog");
  setWindowTitle("Find");
  setModal(false);
  auto* layout = new QVBoxLayout(this);

  pattern_ = new QLineEdit(this);
  pattern_->setPlaceholderText("Wildcard pattern (* and ?), e.g. *u_add*");
  layout->addWidget(pattern_);
  connect(pattern_, &QLineEdit::textChanged, [this]() { RunSearch(); });

  auto* scope_row = new QHBoxLayout();
  scope_all_ = new QRadioButton("Whole design", this);
  scope_all_->setChecked(true);
  scope_subtree_ = new QRadioButton("Subtree of selection", this);
  scope_row->addWidget(scope_all_);
  scope_row->addWidget(scope_subtree_);
  scope_row->addStretch(1);
  layout->addLayout(scope_row);
  connect(scope_all_, &QRadioButton::toggled, [this]() { RunSearch(); });
  connect(scope_subtree_, &QRadioButton::toggled, [this]() { RunSearch(); });

  auto* kind_row = new QHBoxLayout();
  kind_instances_ = new QCheckBox("Instances", this);
  kind_instances_->setChecked(true);
  kind_nets_ = new QCheckBox("Nets", this);
  kind_nets_->setChecked(true);
  kind_pins_ = new QCheckBox("Pins", this);
  kind_pins_->setChecked(true);
  kind_files_ = new QCheckBox("Files", this);
  kind_files_->setChecked(true);
  kind_row->addWidget(kind_instances_);
  kind_row->addWidget(kind_nets_);
  kind_row->addWidget(kind_pins_);
  kind_row->addWidget(kind_files_);
  kind_row->addStretch(1);
  layout->addLayout(kind_row);
  connect(kind_instances_, &QCheckBox::toggled, [this]() { RunSearch(); });
  connect(kind_nets_, &QCheckBox::toggled, [this]() { RunSearch(); });
  connect(kind_pins_, &QCheckBox::toggled, [this]() { RunSearch(); });
  connect(kind_files_, &QCheckBox::toggled, [this]() { RunSearch(); });

  results_list_ = new QListWidget(this);
  layout->addWidget(results_list_, 1);
  connect(results_list_, &QListWidget::itemActivated,
          [this](QListWidgetItem* item) {
            ActivateResult(results_list_->row(item));
          });

  status_ = new QLabel(this);
  layout->addWidget(status_);

  auto* close_button = new QPushButton("Close", this);
  connect(close_button, &QPushButton::clicked, [this]() { hide(); });
  auto* button_row = new QHBoxLayout();
  button_row->addStretch(1);
  button_row->addWidget(close_button);
  layout->addLayout(button_row);

  RunSearch();
}

void FindDialog::SetPattern(const std::string& pattern) {
  pattern_->setText(QString::fromStdString(pattern));
  // Setting the text fires textChanged, which re-runs the
  // search; nothing more to do.
}

void FindDialog::RunSearch() {
  FindQuery query;
  query.pattern = pattern_->text().toStdString();
  if (scope_subtree_->isChecked()) {
    // A subtree search roots at the hierarchy selection. With
    // no selection there is no subtree: the status line says
    // so and the search covers the whole design.
    query.scope_path = view_.SelectedHierarchyPath();
  }
  query.instances = kind_instances_->isChecked();
  query.nets = kind_nets_->isChecked();
  query.pins = kind_pins_->isChecked();
  query.files = kind_files_->isChecked();
  results_ = view_.Find().Search(query);
  results_list_->clear();
  for (const FindEntry& entry : results_) {
    results_list_->addItem(EntryLabel(entry));
  }
  if (query.pattern.empty()) {
    status_->setText("Type a pattern: * matches any run, ? one character.");
  } else if (results_.empty()) {
    status_->setText("No matches.");
  } else if (scope_subtree_->isChecked() && query.scope_path.empty()) {
    status_->setText(
        QString("%1 matches (no selection: whole design searched).")
            .arg(results_.size()));
  } else {
    status_->setText(QString("%1 matches.").arg(results_.size()));
  }
}

void FindDialog::ActivateResult(int index) {
  if (index < 0 || index >= static_cast<int>(results_.size())) return;
  if (on_locate_) on_locate_(results_[index]);
}

}  // namespace eos::ui
