// layout_layers: the layout palette model (L6 interface, Qt-free).
//
// The model the layout palette and canvas read: one row per
// displayable layer, generated from the session's models, never
// hard-coded. BEOL rows come from the route model's routing
// layers (em1..em10 on the mock) with one via row derived per
// adjacent metal pair (via<k> between em<k> and em<k+1>), plus
// any GDS census layer the route model does not already name;
// the via derivation follows the tech's naming (the mock TLEF
// defines via1..via9 in stack order, and the GDS census
// confirms via1 and via2 under those exact names), so the via
// count follows the metal list instead of being enumerated.
// Annotation rows come from the floorplan model (die, core,
// rows, pins) and the placement model (instances); verification
// rows come from the signoff model (one per DRC family, plus
// one lvs row). FEOL, MOL, Top+Package, and System groups have
// no source data in this session and are absent by
// construction: on a real PDK the FEOL group appears when the
// tech carries FEOL layers, which the mock does not. Rows carry
// their own visibility, selectability, lock, color, stipple,
// and opacity; the canvas draws exactly what the rows say.
// Presets are named visibility states; rebuilding the rows
// (on refresh) preserves per-row state and applies the active
// preset to new rows, so a navigation preset survives a
// refresh and a manual toggle makes the state custom.
#ifndef EOS_UI_LAYOUT_LAYERS_H_
#define EOS_UI_LAYOUT_LAYERS_H_

#include <array>
#include <cstddef>
#include <string>
#include <vector>

#include "eos/ui/floorplan.h"
#include "eos/ui/gds.h"
#include "eos/ui/placement.h"
#include "eos/ui/route.h"
#include "eos/ui/signoff.h"

namespace eos::ui {

// One palette row's fill pattern: solid fill, outline only, a
// cross (for cuts and vias), or a hatched fill.
enum class LayoutStipple {
  kSolid,
  kOutline,
  kCross,
  kHatch,
};

// The palette row name for the via between a routing layer
// and the next one up ("em1" -> "via1"): the via takes the
// lower metal's number, per the tech's naming. Empty when
// the layer name ends in no digit, so no via is guessed.
// The model and the canvas both derive the name here, so a
// via's row and its geometry can never disagree.
std::string LayoutViaRowName(const std::string& lower_metal);

// The palette row name for a GDS census layer: the recorded
// name, or "gds<N>" when the layer is unnamed, the display
// name the GDS canvas already used for it.
std::string LayoutGdsRowName(const std::string& layer_name,
                             int gds_layer);

// One layer-purpose palette row: its group and name, its kind
// ("metal", "via", "annotation", or "verification"), and its
// display state. The color is an RGB triple; metals and vias
// take it from the name hash over the diagrams' palette, so a
// layer keeps its color across refreshes. The stack index
// orders rows inside a group, bottom to top.
struct LayoutLayerRow {
  std::string group;
  std::string name;
  std::string kind;
  bool visible = true;
  bool selectable = true;
  bool locked = false;
  std::array<int, 3> color = {255, 255, 255};
  LayoutStipple stipple = LayoutStipple::kSolid;
  double opacity = 1.0;
  int stack_index = 0;
};

class LayoutLayerModel {
 public:
  // Rebuilds the rows from the session's models: BEOL rows
  // from the route layers plus the derived via rows and the
  // GDS census union, annotation rows from the floorplan and
  // placement models when loaded, verification rows from the
  // signoff model when loaded. Rows that survive the rebuild
  // keep their display state; new rows take the active
  // preset's visibility when a preset is set, else the
  // default (visible). An active solo is re-applied when its
  // row survives, else cleared; the entry layer is kept when
  // its row survives, else cleared.
  void Rebuild(const RouteModel& route, const GdsModel& gds,
               const FloorplanModel& floorplan,
               const PlacementModel& placement,
               const SignoffModel& signoff);

  const std::vector<LayoutLayerRow>& Rows() const { return rows_; }

  // Groups present in the model, in canonical order (System,
  // FEOL, MOL, BEOL, Top+Package, Floorplan+Annotation,
  // Verification). A group with no rows never appears.
  std::vector<std::string> GroupNames() const;

  // The rows of one group, in stack order; empty when the
  // group is absent.
  std::vector<const LayoutLayerRow*> RowsInGroup(
      const std::string& group) const;

  // The row for a group and name, or nullptr when absent.
  const LayoutLayerRow* Find(const std::string& group,
                             const std::string& name) const;

  // Per-row display state. Each returns false (nothing
  // changed) when no such row exists; a visibility change
  // clears the active preset to custom, since the state is
  // no longer a named preset. SetOpacity clamps to [0, 1].
  bool SetVisible(const std::string& group, const std::string& name,
                  bool visible);
  bool SetSelectable(const std::string& group, const std::string& name,
                     bool selectable);
  bool SetLocked(const std::string& group, const std::string& name,
                 bool locked);
  bool SetOpacity(const std::string& group, const std::string& name,
                  double opacity);

  // Virtuoso's AV/NV/AS/NS shortcuts over every row.
  // The visibility pair clears the active preset to custom.
  void AllVisible();
  void NoneVisible();
  void AllSelectable();
  void NoneSelectable();

  // Solo: hides every row but the named one, remembering the
  // visibility and the preset to restore. Returns false
  // (nothing changed) when no such row exists. ClearSolo
  // restores the remembered state. A rebuild re-applies an
  // active solo when its row survives.
  bool SetSolo(const std::string& group, const std::string& name);
  void ClearSolo();
  bool SoloActive() const { return solo_active_; }
  const std::string& SoloGroup() const { return solo_group_; }
  const std::string& SoloName() const { return solo_name_; }

  // Applies a named visibility preset to every row: one of
  // "floorplan" (die, core, rows, pins only), "placed" (the
  // floorplan set plus instances), "routed" (everything),
  // "gds" (everything but rows: a GDS export carries no row
  // geometry), "drc" (die, core, BEOL, verification only).
  // Returns false (nothing changed) on an unknown name.
  // The preset name is remembered: a rebuild applies it to
  // new rows, and a direct visibility change clears it.
  bool ApplyPreset(const std::string& name);
  const std::string& Preset() const { return preset_; }

  // The entry layer: the current query layer for the probe
  // tool, shown in the palette footer. Empty when none is
  // set. Returns false when no row carries the name.
  bool SetEntryLayer(const std::string& name);
  void ClearEntryLayer() { entry_layer_.clear(); }
  const std::string& EntryLayer() const { return entry_layer_; }

 private:
  std::vector<LayoutLayerRow> rows_;
  std::string preset_;
  std::string entry_layer_;
  bool solo_active_ = false;
  std::string solo_group_;
  std::string solo_name_;
  std::vector<bool> solo_visibility_;
  std::string solo_preset_;
};

}  // namespace eos::ui

#endif  // EOS_UI_LAYOUT_LAYERS_H_
