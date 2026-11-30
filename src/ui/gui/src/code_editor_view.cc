// gui: the code editor subwindow (Qt only).
#include "code_editor_view.h"

#include <QBoxLayout>
#include <QColor>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QVBoxLayout>

#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "eos/ui/gui.h"
#include "eos/ui/hierarchy.h"

namespace eos::ui {

namespace {

// The toggle position of a kind, in kCollateralKinds order.
int KindIndex(CollateralKind kind) {
  for (int i = 0; i < 5; ++i) {
    if (kCollateralKinds[i] == kind) return i;
  }
  return 0;
}

std::string BaseName(const std::string& path) {
  const std::size_t slash = path.rfind('/');
  if (slash == std::string::npos) return path;
  return path.substr(slash + 1);
}

}  // namespace

// A small keyword highlighter: Verilog keywords for RTL, SDC
// commands for SDC, none for the other kinds (a filelist is a
// path list, Tcl highlighting is a later elaboration). Only
// the keyword face changes; the text itself is the file,
// verbatim.
class CodeHighlighter : public QSyntaxHighlighter {
 public:
  CodeHighlighter(CollateralKind kind, QTextDocument* document)
      : QSyntaxHighlighter(document) {
    if (kind == CollateralKind::kRtl) {
      keywords_ = {"module",     "endmodule", "input",   "output",
                   "inout",      "wire",      "reg",     "logic",
                   "assign",     "always",    "always_ff", "always_comb",
                   "begin",      "end",       "if",      "else",
                   "case",       "endcase",   "for",     "while",
                   "function",   "endfunction", "parameter", "localparam",
                   "generate",   "endgenerate", "posedge", "negedge",
                   "initial",    "genvar",    "integer", "tri"};
    } else if (kind == CollateralKind::kSdc) {
      keywords_ = {"create_clock",
                   "create_generated_clock",
                   "set_input_delay",
                   "set_output_delay",
                   "set_clock_uncertainty",
                   "set_clock_transition",
                   "set_max_delay",
                   "set_min_delay",
                   "set_false_path",
                   "set_multicycle_path",
                   "set_load",
                   "set_driving_cell",
                   "get_ports",
                   "get_pins",
                   "get_clocks",
                   "get_cells",
                   "current_design"};
    }
    format_.setForeground(QColor(0, 0, 139));
    format_.setFontWeight(QFont::Bold);
  }

 protected:
  void highlightBlock(const QString& text) override {
    if (keywords_.empty()) return;
    int i = 0;
    while (i < text.size()) {
      while (i < text.size() && !text[i].isLetterOrNumber() &&
             text[i] != '_') {
        ++i;
      }
      const int start = i;
      while (i < text.size() &&
             (text[i].isLetterOrNumber() || text[i] == '_')) {
        ++i;
      }
      if (start < i &&
          keywords_.count(text.mid(start, i - start).toStdString()) > 0) {
        setFormat(start, i - start, format_);
      }
    }
  }

 private:
  std::set<std::string> keywords_;
  QTextCharFormat format_;
};

CodeEditorView::CodeEditorView(SessionView& view, QWidget* parent)
    : QWidget(parent), view_(view) {
  auto* layout = new QVBoxLayout(this);
  breadcrumb_ = new QLabel(this);
  breadcrumb_->setObjectName("code_editor_breadcrumb");
  layout->addWidget(breadcrumb_);
  auto* toggle_row = new QWidget(this);
  auto* toggle_layout = new QHBoxLayout(toggle_row);
  toggle_layout->setContentsMargins(0, 0, 0, 0);
  for (int i = 0; i < 5; ++i) {
    const CollateralKind kind = kCollateralKinds[i];
    auto* button = new QPushButton(
        QString::fromStdString(CollateralKindLabel(kind)), toggle_row);
    button->setCheckable(true);
    connect(button, &QPushButton::clicked, [this, kind]() {
      SelectKind(kind);
      Refresh();
    });
    toggle_layout->addWidget(button);
    kind_buttons_[i] = button;
  }
  toggle_layout->addStretch();
  layout->addWidget(toggle_row);
  note_ = new QLabel(this);
  note_->setObjectName("code_editor_note");
  note_->setWordWrap(true);
  layout->addWidget(note_);
  chips_row_ = new QWidget(this);
  auto* chips_layout = new QHBoxLayout(chips_row_);
  chips_layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(chips_row_);
  editor_ = new QPlainTextEdit(this);
  editor_->setObjectName("code_editor");
  editor_->setReadOnly(true);
  layout->addWidget(editor_, 1);
}

std::string CodeEditorView::SelectedModule() const {
  const std::string& path = view_.SelectedHierarchyPath();
  if (!path.empty()) {
    const HierarchyNode* node = view_.Hierarchy().Find(path);
    if (node != nullptr) return node->module;
  }
  return view_.Collateral().Top();
}

void CodeEditorView::Refresh() {
  const CollateralModel& collateral = view_.Collateral();
  const std::string module = SelectedModule();
  const std::string& path = view_.SelectedHierarchyPath();
  if (collateral.Empty() || module.empty()) {
    breadcrumb_->setText(
        QString::fromStdString(path.empty() ? "(no design read yet)"
                                            : path));
    note_->setText("no source collateral: read a file list first");
    for (int i = 0; i < 5; ++i) {
      kind_buttons_[i]->setText(
          QString::fromStdString(CollateralKindLabel(kCollateralKinds[i])) +
          " (0)");
      kind_buttons_[i]->setEnabled(false);
      kind_buttons_[i]->setChecked(false);
      kind_buttons_[i]->setToolTip(QString::fromStdString(
          "EOS has no " +
          std::string(CollateralKindLabel(kCollateralKinds[i])) +
          " collateral"));
    }
    file_.clear();
    RebuildChips();
    LoadEditor();
    return;
  }
  // The kind follows the block: keep the current kind when the
  // block has files of it, else fall back to RTL, else to the
  // first available kind in toggle order.
  if (collateral.KindCount(module, kind_) == 0) {
    kind_ = CollateralKind::kRtl;
    if (collateral.KindCount(module, kind_) == 0) {
      for (CollateralKind candidate : kCollateralKinds) {
        if (collateral.KindCount(module, candidate) > 0) {
          kind_ = candidate;
          break;
        }
      }
    }
  }
  RebuildToggle();
  // The file follows the kind: keep it when it is still among
  // the block's files of the kind, else take the first.
  const std::vector<const CollateralFile*> files =
      collateral.FilesForModule(module);
  std::vector<const CollateralFile*> of_kind;
  for (const CollateralFile* file : files) {
    if (file->kind == kind_) of_kind.push_back(file);
  }
  bool kept = false;
  for (const CollateralFile* file : of_kind) {
    if (file->path == file_) kept = true;
  }
  if (!kept) {
    file_ = of_kind.empty() ? std::string() : of_kind.front()->path;
  }
  RebuildChips();
  breadcrumb_->setText(QString::fromStdString(
      path.empty() ? module
                   : (file_.empty() ? path
                                    : path + " : " + BaseName(file_))));
  // The disabled reasons for this block, one line, so a greyed
  // kind's reason is visible without hovering.
  std::string reasons;
  for (CollateralKind kind : kCollateralKinds) {
    const std::string reason = collateral.DisabledReason(module, kind);
    if (!reason.empty()) {
      if (!reasons.empty()) reasons += "; ";
      reasons += std::string(CollateralKindLabel(kind)) + ": " + reason;
    }
  }
  note_->setText(QString::fromStdString(reasons));
  LoadEditor();
}

void CodeEditorView::RebuildToggle() {
  const CollateralModel& collateral = view_.Collateral();
  const std::string module = SelectedModule();
  for (int i = 0; i < 5; ++i) {
    const CollateralKind kind = kCollateralKinds[i];
    const int count = collateral.KindCount(module, kind);
    kind_buttons_[i]->setText(QString::fromStdString(
        std::string(CollateralKindLabel(kind)) + " (" +
        std::to_string(count) + ")"));
    kind_buttons_[i]->setEnabled(count > 0);
    kind_buttons_[i]->setChecked(kind == kind_);
    kind_buttons_[i]->setToolTip(
        QString::fromStdString(collateral.DisabledReason(module, kind)));
  }
}

void CodeEditorView::RebuildChips() {
  auto* chips_layout = qobject_cast<QHBoxLayout*>(chips_row_->layout());
  QLayoutItem* item = nullptr;
  while ((item = chips_layout->takeAt(0)) != nullptr) {
    delete item->widget();
    delete item;
  }
  const CollateralModel& collateral = view_.Collateral();
  const std::string module = SelectedModule();
  for (const CollateralFile* file : collateral.FilesForModule(module)) {
    if (file->kind != kind_) continue;
    auto* chip = new QPushButton(
        QString::fromStdString(BaseName(file->path)), chips_row_);
    chip->setCheckable(true);
    chip->setChecked(file->path == file_);
    const std::string path = file->path;
    connect(chip, &QPushButton::clicked, [this, path]() {
      SelectFile(path);
      Refresh();
    });
    chips_layout->addWidget(chip);
  }
  chips_layout->addStretch();
}

void CodeEditorView::LoadEditor() {
  // The highlighter follows the kind: a new one per load is
  // cheaper than tracking kind changes, and the document is
  // small. The pointer is tracked directly (see the member
  // comment in the header); the document owns the object, so
  // deleting it here also detaches it from the document.
  delete highlighter_;
  highlighter_ = nullptr;
  if (file_.empty()) {
    if (view_.Collateral().Empty()) {
      editor_->setPlainText("(no source collateral: read a file list first)");
    } else {
      editor_->setPlainText("(no collateral for this block)");
    }
    return;
  }
  std::ifstream in(file_);
  if (!in) {
    editor_->setPlainText(
        QString::fromStdString("cannot read " + file_));
    return;
  }
  std::stringstream buffer;
  buffer << in.rdbuf();
  highlighter_ = new CodeHighlighter(kind_, editor_->document());
  editor_->setPlainText(QString::fromStdString(buffer.str()));
}

std::string CodeEditorView::EditorText() const {
  return editor_->toPlainText().toStdString();
}

bool CodeEditorView::KindEnabled(CollateralKind kind) const {
  return kind_buttons_[KindIndex(kind)]->isEnabled();
}

void CodeEditorView::SelectKind(CollateralKind kind) {
  if (view_.Collateral().KindCount(SelectedModule(), kind) == 0) return;
  kind_ = kind;
}

void CodeEditorView::SelectFile(const std::string& path) {
  const CollateralModel& collateral = view_.Collateral();
  for (const CollateralFile* file :
       collateral.FilesForModule(SelectedModule())) {
    if (file->kind == kind_ && file->path == path) {
      file_ = path;
      return;
    }
  }
}

}  // namespace eos::ui
