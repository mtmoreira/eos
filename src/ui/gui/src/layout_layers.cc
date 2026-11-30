// gui: the layout palette model (L6 interface, Qt-free).
#include "eos/ui/layout_layers.h"

#include <algorithm>
#include <cctype>
#include <functional>

namespace eos::ui {

namespace {

// The layer palette: distinct colors that read on the dark
// theme background. A layer keeps its color across refreshes:
// the color is the hash of the layer name over this palette,
// the same palette the pre-U6a route and GDS diagrams used,
// so em1 keeps the color it always had.
const std::array<int, 3> kLayerPalette[] = {
    {0, 255, 255}, {255, 255, 0}, {0, 255, 0}, {255, 0, 255},
    {255, 0, 0},   {255, 255, 255}, {255, 165, 0}, {100, 149, 237},
};

std::array<int, 3> LayerColor(const std::string& name) {
  const std::size_t palette_size =
      sizeof(kLayerPalette) / sizeof(kLayerPalette[0]);
  return kLayerPalette[std::hash<std::string>{}(name) % palette_size];
}

const char* kGroupSystem = "System";
const char* kGroupFeol = "FEOL";
const char* kGroupMol = "MOL";
const char* kGroupBeol = "BEOL";
const char* kGroupTopPackage = "Top+Package";
const char* kGroupAnnotation = "Floorplan+Annotation";
const char* kGroupVerification = "Verification";

// Canonical group order for GroupNames().
const char* kGroupOrder[] = {
    kGroupSystem, kGroupFeol, kGroupMol, kGroupBeol,
    kGroupTopPackage, kGroupAnnotation, kGroupVerification,
};

// The trailing digits of a layer name ("em1" -> 1), or -1
// when the name ends in no digit. The via between two
// routing layers is named from the lower metal's number.
int TrailingNumber(const std::string& name) {
  std::size_t end = name.size();
  while (end > 0 && std::isdigit(static_cast<unsigned char>(name[end - 1]))) {
    --end;
  }
  if (end == name.size()) return -1;
  return std::stoi(name.substr(end));
}

}  // namespace

std::string LayoutViaRowName(const std::string& lower_metal) {
  const int number = TrailingNumber(lower_metal);
  if (number < 0) return "";
  return "via" + std::to_string(number);
}

std::string LayoutGdsRowName(const std::string& layer_name,
                             int gds_layer) {
  if (layer_name.empty()) {
    return "gds" + std::to_string(gds_layer);
  }
  return layer_name;
}

// Whether a row is visible under a named preset: the preset
// is a visibility rule over groups and kinds, so a row the
// session does not hold yet takes the same visibility when
// it appears on a rebuild.
bool PresetShows(const std::string& preset, const LayoutLayerRow& row) {
  if (preset == "routed") return true;
  if (preset == "floorplan") {
    return row.group == kGroupAnnotation && row.name != "instances";
  }
  if (preset == "placed") {
    return row.group == kGroupAnnotation;
  }
  if (preset == "gds") {
    return row.name != "rows";
  }
  if (preset == "drc") {
    return (row.group == kGroupAnnotation &&
            (row.name == "die" || row.name == "core")) ||
           row.group == kGroupBeol || row.group == kGroupVerification;
  }
  return true;
}

bool IsKnownPreset(const std::string& preset) {
  return preset == "floorplan" || preset == "placed" ||
         preset == "routed" || preset == "gds" || preset == "drc";
}

void LayoutLayerModel::Rebuild(const RouteModel& route,
                               const GdsModel& gds,
                               const FloorplanModel& floorplan,
                               const PlacementModel& placement,
                               const SignoffModel& signoff) {
  std::vector<LayoutLayerRow> fresh;
  // BEOL metals from the route model's layer list, in range
  // order, with one derived via row between each adjacent
  // pair: via<k> between em<k> and em<k+1> on the mock stack.
  // The via name follows the tech's naming, confirmed by the
  // GDS census (via1, via2); a metal whose name ends in no
  // digit yields no derived via, rather than a guessed name.
  const std::vector<RouteLayer>& metals = route.Layers();
  for (std::size_t i = 0; i < metals.size(); ++i) {
    LayoutLayerRow metal;
    metal.group = kGroupBeol;
    metal.name = metals[i].name;
    metal.kind = "metal";
    metal.color = LayerColor(metal.name);
    metal.stipple = LayoutStipple::kSolid;
    metal.stack_index = static_cast<int>(2 * i);
    fresh.push_back(metal);
    if (i + 1 < metals.size()) {
      const std::string via_name = LayoutViaRowName(metals[i].name);
      if (!via_name.empty()) {
        LayoutLayerRow via;
        via.group = kGroupBeol;
        via.name = via_name;
        via.kind = "via";
        via.color = LayerColor(via.name);
        via.stipple = LayoutStipple::kCross;
        via.stack_index = static_cast<int>(2 * i + 1);
        fresh.push_back(via);
      }
    }
  }
  // GDS census union: a layer the export names that the
  // route model does not already carry (a via the router
  // never listed, a pad layer) still gets a row, ordered by
  // its GDS number. Unnamed census layers read as "gds<N>",
  // the display name the GDS canvas already used for them.
  for (const GdsLayerInfo& layer : gds.LayerInfos()) {
    const std::string name = LayoutGdsRowName(layer.name, layer.gds_layer);
    bool present = false;
    for (const LayoutLayerRow& row : fresh) {
      if (row.group == kGroupBeol && row.name == name) {
        present = true;
        break;
      }
    }
    if (present) continue;
    LayoutLayerRow extra;
    extra.group = kGroupBeol;
    extra.name = name;
    extra.kind =
        name.rfind("via", 0) == 0 ? "via" : "metal";
    extra.color = LayerColor(name);
    extra.stipple = extra.kind == "via" ? LayoutStipple::kCross
                                        : LayoutStipple::kSolid;
    extra.stack_index = 2 * layer.gds_layer;
    fresh.push_back(extra);
  }
  std::sort(fresh.begin(), fresh.end(),
            [](const LayoutLayerRow& a, const LayoutLayerRow& b) {
              if (a.stack_index != b.stack_index) {
                return a.stack_index < b.stack_index;
              }
              return a.name < b.name;
            });
  // Annotation rows from the floorplan and placement models:
  // the die and core outlines, the rows, the IO pins, and the
  // placed instances, in that order.
  if (floorplan.Loaded()) {
    LayoutLayerRow die;
    die.group = kGroupAnnotation;
    die.name = "die";
    die.kind = "annotation";
    die.color = {255, 255, 255};
    die.stipple = LayoutStipple::kOutline;
    die.stack_index = 0;
    fresh.push_back(die);
    LayoutLayerRow core;
    core.group = kGroupAnnotation;
    core.name = "core";
    core.kind = "annotation";
    core.color = {255, 255, 255};
    core.stipple = LayoutStipple::kOutline;
    core.stack_index = 1;
    fresh.push_back(core);
    LayoutLayerRow rows;
    rows.group = kGroupAnnotation;
    rows.name = "rows";
    rows.kind = "annotation";
    rows.color = {128, 128, 128};
    rows.stipple = LayoutStipple::kOutline;
    rows.stack_index = 2;
    fresh.push_back(rows);
    LayoutLayerRow pins;
    pins.group = kGroupAnnotation;
    pins.name = "pins";
    pins.kind = "annotation";
    pins.color = {255, 255, 255};
    pins.stipple = LayoutStipple::kOutline;
    pins.stack_index = 3;
    fresh.push_back(pins);
  }
  if (placement.Loaded()) {
    LayoutLayerRow instances;
    instances.group = kGroupAnnotation;
    instances.name = "instances";
    instances.kind = "annotation";
    instances.color = {160, 160, 160};
    instances.stipple = LayoutStipple::kSolid;
    instances.stack_index = 4;
    fresh.push_back(instances);
  }
  // Verification rows from the signoff model: one per DRC
  // family, in payload order, plus one lvs row when the
  // signoff carries an LVS comparison to mark.
  if (signoff.Loaded()) {
    int index = 0;
    for (const SignoffDrcFamily& family : signoff.DrcFamilies()) {
      LayoutLayerRow row;
      row.group = kGroupVerification;
      row.name = family.family;
      row.kind = "verification";
      row.color = {255, 0, 0};
      row.stipple = LayoutStipple::kSolid;
      row.stack_index = index++;
      fresh.push_back(row);
    }
    if (signoff.LvsSource() == "intree" ||
        !signoff.LvsPaths().empty()) {
      LayoutLayerRow lvs;
      lvs.group = kGroupVerification;
      lvs.name = "lvs";
      lvs.kind = "verification";
      lvs.color = {255, 0, 255};
      lvs.stipple = LayoutStipple::kSolid;
      lvs.stack_index = index++;
      fresh.push_back(lvs);
    }
  }
  // Preserve per-row state across the rebuild: a surviving
  // row keeps its display state, and a new row takes the
  // active preset's visibility when one is set.
  for (LayoutLayerRow& row : fresh) {
    const LayoutLayerRow* old = Find(row.group, row.name);
    if (old != nullptr) {
      row.visible = old->visible;
      row.selectable = old->selectable;
      row.locked = old->locked;
      row.color = old->color;
      row.opacity = old->opacity;
      row.stipple = old->stipple;
    } else if (!preset_.empty()) {
      row.visible = PresetShows(preset_, row);
    }
  }
  rows_ = std::move(fresh);
  if (solo_active_) {
    const LayoutLayerRow* solo = Find(solo_group_, solo_name_);
    if (solo == nullptr) {
      ClearSolo();
    } else {
      for (LayoutLayerRow& row : rows_) {
        row.visible =
            row.group == solo_group_ && row.name == solo_name_;
      }
    }
  }
  if (!entry_layer_.empty()) {
    bool kept = false;
    for (const LayoutLayerRow& row : rows_) {
      if (row.name == entry_layer_) {
        kept = true;
        break;
      }
    }
    if (!kept) entry_layer_.clear();
  }
}

std::vector<std::string> LayoutLayerModel::GroupNames() const {
  std::vector<std::string> groups;
  for (const char* group : kGroupOrder) {
    for (const LayoutLayerRow& row : rows_) {
      if (row.group == group) {
        groups.push_back(group);
        break;
      }
    }
  }
  return groups;
}

std::vector<const LayoutLayerRow*> LayoutLayerModel::RowsInGroup(
    const std::string& group) const {
  std::vector<const LayoutLayerRow*> rows;
  for (const LayoutLayerRow& row : rows_) {
    if (row.group == group) rows.push_back(&row);
  }
  std::sort(rows.begin(), rows.end(),
            [](const LayoutLayerRow* a, const LayoutLayerRow* b) {
              if (a->stack_index != b->stack_index) {
                return a->stack_index < b->stack_index;
              }
              return a->name < b->name;
            });
  return rows;
}

const LayoutLayerRow* LayoutLayerModel::Find(
    const std::string& group, const std::string& name) const {
  for (const LayoutLayerRow& row : rows_) {
    if (row.group == group && row.name == name) return &row;
  }
  return nullptr;
}

bool LayoutLayerModel::SetVisible(const std::string& group,
                                  const std::string& name, bool visible) {
  for (LayoutLayerRow& row : rows_) {
    if (row.group == group && row.name == name) {
      if (row.visible != visible) {
        row.visible = visible;
        preset_.clear();
      }
      return true;
    }
  }
  return false;
}

bool LayoutLayerModel::SetSelectable(const std::string& group,
                                     const std::string& name,
                                     bool selectable) {
  for (LayoutLayerRow& row : rows_) {
    if (row.group == group && row.name == name) {
      row.selectable = selectable;
      return true;
    }
  }
  return false;
}

bool LayoutLayerModel::SetLocked(const std::string& group,
                                 const std::string& name, bool locked) {
  for (LayoutLayerRow& row : rows_) {
    if (row.group == group && row.name == name) {
      row.locked = locked;
      return true;
    }
  }
  return false;
}

bool LayoutLayerModel::SetOpacity(const std::string& group,
                                  const std::string& name,
                                  double opacity) {
  for (LayoutLayerRow& row : rows_) {
    if (row.group == group && row.name == name) {
      row.opacity = std::clamp(opacity, 0.0, 1.0);
      return true;
    }
  }
  return false;
}

void LayoutLayerModel::AllVisible() {
  for (LayoutLayerRow& row : rows_) row.visible = true;
  preset_.clear();
}

void LayoutLayerModel::NoneVisible() {
  for (LayoutLayerRow& row : rows_) row.visible = false;
  preset_.clear();
}

void LayoutLayerModel::AllSelectable() {
  for (LayoutLayerRow& row : rows_) row.selectable = true;
}

void LayoutLayerModel::NoneSelectable() {
  for (LayoutLayerRow& row : rows_) row.selectable = false;
}

bool LayoutLayerModel::SetSolo(const std::string& group,
                               const std::string& name) {
  if (Find(group, name) == nullptr) return false;
  if (!solo_active_) {
    solo_visibility_.clear();
    for (const LayoutLayerRow& row : rows_) {
      solo_visibility_.push_back(row.visible);
    }
    solo_preset_ = preset_;
  }
  solo_active_ = true;
  solo_group_ = group;
  solo_name_ = name;
  preset_.clear();
  for (LayoutLayerRow& row : rows_) {
    row.visible = row.group == group && row.name == name;
  }
  return true;
}

void LayoutLayerModel::ClearSolo() {
  if (!solo_active_) return;
  solo_active_ = false;
  if (solo_visibility_.size() == rows_.size()) {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
      rows_[i].visible = solo_visibility_[i];
    }
  }
  preset_ = solo_preset_;
  solo_visibility_.clear();
  solo_preset_.clear();
  solo_group_.clear();
  solo_name_.clear();
}

bool LayoutLayerModel::ApplyPreset(const std::string& name) {
  if (!IsKnownPreset(name)) return false;
  preset_ = name;
  for (LayoutLayerRow& row : rows_) {
    row.visible = PresetShows(name, row);
  }
  return true;
}

bool LayoutLayerModel::SetEntryLayer(const std::string& name) {
  for (const LayoutLayerRow& row : rows_) {
    if (row.name == name) {
      entry_layer_ = name;
      return true;
    }
  }
  return false;
}

}  // namespace eos::ui
