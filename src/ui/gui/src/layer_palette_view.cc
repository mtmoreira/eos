// gui: the layout palette widget (Qt only).
#include "layer_palette_view.h"

#include <QBrush>
#include <QColor>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <cctype>

namespace eos::ui {

namespace {

const char* kPresetNames[] = {"Custom",  "Floorplan", "Placed",
                              "Routed",  "GDS",       "DRC debug"};
const char* kPresetValues[] = {"",       "floorplan", "placed",
                               "routed", "gds",       "drc"};

const char* StippleText(LayoutStipple stipple) {
  switch (stipple) {
    case LayoutStipple::kSolid: return "solid";
    case LayoutStipple::kOutline: return "outline";
    case LayoutStipple::kCross: return "cross";
    case LayoutStipple::kHatch: return "hatch";
  }
  return "solid";
}

bool ContainsCaseInsensitive(const std::string& text,
                             const std::string& needle) {
  if (needle.empty()) return true;
  std::string lower_text = text;
  std::string lower_needle = needle;
  std::transform(lower_text.begin(), lower_text.end(), lower_text.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  std::transform(lower_needle.begin(), lower_needle.end(),
                 lower_needle.begin(),
                 [](unsigned char c) { return std::tolower(c); });
  return lower_text.find(lower_needle) != std::string::npos;
}

}  // namespace

LayerPaletteView::LayerPaletteView(LayoutLayerModel& layers, QWidget* parent)
    : QWidget(parent), layers_(layers) {
  auto* layout = new QVBoxLayout(this);
  auto* toolbar = new QWidget(this);
  auto* toolbar_layout = new QHBoxLayout(toolbar);
  toolbar_layout->setContentsMargins(0, 0, 0, 0);
  filter_ = new QLineEdit(toolbar);
  filter_->setPlaceholderText("Filter layers...");
  toolbar_layout->addWidget(filter_, 1);
  preset_selector_ = new QComboBox(toolbar);
  for (const char* name : kPresetNames) preset_selector_->addItem(name);
  toolbar_layout->addWidget(preset_selector_);
  layout->addWidget(toolbar);
  auto* shortcuts = new QWidget(this);
  auto* shortcuts_layout = new QHBoxLayout(shortcuts);
  shortcuts_layout->setContentsMargins(0, 0, 0, 0);
  auto* all_visible = new QPushButton("AV", shortcuts);
  auto* none_visible = new QPushButton("NV", shortcuts);
  auto* all_selectable = new QPushButton("AS", shortcuts);
  auto* none_selectable = new QPushButton("NS", shortcuts);
  auto* clear_solo = new QPushButton("Clear solo", shortcuts);
  shortcuts_layout->addWidget(all_visible);
  shortcuts_layout->addWidget(none_visible);
  shortcuts_layout->addWidget(all_selectable);
  shortcuts_layout->addWidget(none_selectable);
  shortcuts_layout->addWidget(clear_solo);
  shortcuts_layout->addStretch();
  layout->addWidget(shortcuts);
  tree_ = new QTreeWidget(this);
  tree_->setObjectName("layer_palette_tree");
  tree_->setColumnCount(7);
  tree_->setHeaderLabels({"Vis", "Sel", "Lock", "Color", "Layer",
                          "Stipple", "Solo"});
  tree_->header()->setSectionResizeMode(4, QHeaderView::Stretch);
  tree_->setRootIsDecorated(true);
  layout->addWidget(tree_, 1);
  entry_label_ = new QLabel("Entry layer: (none)", this);
  layout->addWidget(entry_label_);
  connect(filter_, &QLineEdit::textChanged, [this]() { RebuildTree(); });
  connect(preset_selector_,
          QOverload<int>::of(&QComboBox::currentIndexChanged), this,
          &LayerPaletteView::OnPresetChosen);
  connect(tree_, &QTreeWidget::itemChanged, this,
          &LayerPaletteView::OnItemChanged);
  connect(tree_, &QTreeWidget::itemDoubleClicked,
          [this](QTreeWidgetItem* item, int /*column*/) {
            if (item->parent() == nullptr) return;
            const std::string name =
                item->data(4, Qt::UserRole + 1).toString().toStdString();
            if (layers_.SetEntryLayer(name)) {
              entry_label_->setText(QString::fromStdString(
                  "Entry layer: " + layers_.EntryLayer()));
            }
          });
  connect(all_visible, &QPushButton::clicked, [this]() {
    layers_.AllVisible();
    Refresh();
    if (on_change_ != nullptr) on_change_();
  });
  connect(none_visible, &QPushButton::clicked, [this]() {
    layers_.NoneVisible();
    Refresh();
    if (on_change_ != nullptr) on_change_();
  });
  connect(all_selectable, &QPushButton::clicked, [this]() {
    layers_.AllSelectable();
    Refresh();
    if (on_change_ != nullptr) on_change_();
  });
  connect(none_selectable, &QPushButton::clicked, [this]() {
    layers_.NoneSelectable();
    Refresh();
    if (on_change_ != nullptr) on_change_();
  });
  connect(clear_solo, &QPushButton::clicked, [this]() {
    layers_.ClearSolo();
    Refresh();
    if (on_change_ != nullptr) on_change_();
  });
}

void LayerPaletteView::Refresh() { RebuildTree(); }

void LayerPaletteView::SetChangeCallback(std::function<void()> callback) {
  on_change_ = std::move(callback);
}

int LayerPaletteView::RowCount() const {
  int count = 0;
  for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
    count += tree_->topLevelItem(i)->childCount();
  }
  return count;
}

bool LayerPaletteView::RowVisible(const std::string& group,
                                  const std::string& name) const {
  QTreeWidgetItem* item = FindRow(group, name);
  if (item == nullptr) return false;
  return item->checkState(0) == Qt::Checked;
}

std::string LayerPaletteView::CurrentPreset() const {
  const int index = preset_selector_->currentIndex();
  if (index < 0 || index >= 6) return "";
  return kPresetValues[index];
}

std::string LayerPaletteView::EntryLayerText() const {
  return entry_label_->text().toStdString();
}

void LayerPaletteView::SetRowVisible(const std::string& group,
                                     const std::string& name, bool visible) {
  QTreeWidgetItem* item = FindRow(group, name);
  if (item == nullptr) return;
  item->setCheckState(0, visible ? Qt::Checked : Qt::Unchecked);
}

void LayerPaletteView::ApplyPreset(const std::string& name) {
  for (int i = 0; i < 6; ++i) {
    if (name == kPresetValues[i]) {
      preset_selector_->setCurrentIndex(i);
      return;
    }
  }
}

void LayerPaletteView::SetFilter(const std::string& text) {
  filter_->setText(QString::fromStdString(text));
}

void LayerPaletteView::SoloRow(const std::string& group,
                               const std::string& name) {
  QTreeWidgetItem* item = FindRow(group, name);
  if (item == nullptr) return;
  OnSoloClicked(item);
}

void LayerPaletteView::RebuildTree() {
  const QSignalBlocker block(tree_);
  tree_->clear();
  const std::string filter = filter_->text().toStdString();
  for (const std::string& group : layers_.GroupNames()) {
    std::vector<const LayoutLayerRow*> rows = layers_.RowsInGroup(group);
    std::vector<const LayoutLayerRow*> shown;
    for (const LayoutLayerRow* row : rows) {
      if (ContainsCaseInsensitive(row->name, filter)) shown.push_back(row);
    }
    if (shown.empty()) continue;
    auto* group_item = new QTreeWidgetItem(tree_);
    group_item->setText(4, QString::fromStdString(group));
    QFont bold = group_item->font(4);
    bold.setBold(true);
    group_item->setFont(4, bold);
    group_item->setFlags(Qt::ItemIsEnabled);
    group_item->setExpanded(true);
    for (const LayoutLayerRow* row : shown) {
      auto* item = new QTreeWidgetItem(group_item);
      item->setCheckState(0, row->visible ? Qt::Checked : Qt::Unchecked);
      item->setCheckState(1, row->selectable ? Qt::Checked : Qt::Unchecked);
      item->setCheckState(2, row->locked ? Qt::Checked : Qt::Unchecked);
      const QColor color(row->color[0], row->color[1], row->color[2]);
      item->setBackground(3, QBrush(color));
      item->setToolTip(3, QString::fromStdString(
                              "RGB(" + std::to_string(row->color[0]) + ", " +
                              std::to_string(row->color[1]) + ", " +
                              std::to_string(row->color[2]) + ")"));
      item->setText(4, QString::fromStdString(row->name));
      item->setText(5, StippleText(row->stipple));
      item->setData(4, Qt::UserRole,
                    QString::fromStdString(row->group));
      item->setData(4, Qt::UserRole + 1,
                    QString::fromStdString(row->name));
      item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable |
                     Qt::ItemIsUserCheckable);
      auto* solo = new QPushButton("S", tree_);
      solo->setCheckable(true);
      solo->setChecked(layers_.SoloActive() &&
                       layers_.SoloGroup() == row->group &&
                       layers_.SoloName() == row->name);
      tree_->setItemWidget(item, 6, solo);
      connect(solo, &QPushButton::clicked,
              [this, item]() { OnSoloClicked(item); });
    }
  }
  // The combo follows the model: a preset the model holds,
  // else Custom when the state was edited by hand.
  const QSignalBlocker preset_block(preset_selector_);
  preset_selector_->setCurrentIndex(0);
  for (int i = 1; i < 6; ++i) {
    if (layers_.Preset() == kPresetValues[i]) {
      preset_selector_->setCurrentIndex(i);
      break;
    }
  }
  entry_label_->setText(QString::fromStdString(
      "Entry layer: " +
      (layers_.EntryLayer().empty() ? "(none)" : layers_.EntryLayer())));
}

void LayerPaletteView::OnItemChanged(QTreeWidgetItem* item, int column) {
  if (item->parent() == nullptr) return;
  const std::string group =
      item->data(4, Qt::UserRole).toString().toStdString();
  const std::string name =
      item->data(4, Qt::UserRole + 1).toString().toStdString();
  if (column == 0) {
    layers_.SetVisible(group, name, item->checkState(0) == Qt::Checked);
  } else if (column == 1) {
    layers_.SetSelectable(group, name,
                          item->checkState(1) == Qt::Checked);
  } else if (column == 2) {
    layers_.SetLocked(group, name, item->checkState(2) == Qt::Checked);
  } else {
    return;
  }
  // A visibility change clears the model's preset to
  // custom; the combo follows.
  if (column == 0) {
    const QSignalBlocker block(preset_selector_);
    preset_selector_->setCurrentIndex(0);
  }
  if (on_change_ != nullptr) on_change_();
}

void LayerPaletteView::OnSoloClicked(QTreeWidgetItem* item) {
  const std::string group =
      item->data(4, Qt::UserRole).toString().toStdString();
  const std::string name =
      item->data(4, Qt::UserRole + 1).toString().toStdString();
  if (layers_.SoloActive() && item->checkState(0) == Qt::Checked) {
    layers_.ClearSolo();
  } else {
    layers_.SetSolo(group, name);
  }
  Refresh();
  if (on_change_ != nullptr) on_change_();
}

void LayerPaletteView::OnPresetChosen(int index) {
  if (index < 0 || index >= 6) return;
  if (index == 0) {
    // Custom is a display state, not an action: snap the
    // combo back to the preset the model actually holds.
    Refresh();
    return;
  }
  if (layers_.ApplyPreset(kPresetValues[index])) {
    Refresh();
    if (on_change_ != nullptr) on_change_();
  }
}

QTreeWidgetItem* LayerPaletteView::FindRow(const std::string& group,
                                           const std::string& name) const {
  for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
    QTreeWidgetItem* group_item = tree_->topLevelItem(i);
    if (group_item->text(4).toStdString() != group) continue;
    for (int j = 0; j < group_item->childCount(); ++j) {
      QTreeWidgetItem* item = group_item->child(j);
      if (item->text(4).toStdString() == name) return item;
    }
  }
  return nullptr;
}

}  // namespace eos::ui
