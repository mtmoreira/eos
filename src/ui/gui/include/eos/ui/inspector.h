// gui: the GUI's inspector model (L6 interface, Qt-free).
//
// The dock Inspector's content: the attributes of the shared
// selection (GUI refactor design sections 3.1 and 5). For an
// instance or gate selection the attributes come from the
// hierarchy node the selection names: its module, its ports,
// and its child count. For net, pin, and region selections the
// inspector renders what the selection itself holds; EOS has
// no net-attribute payload yet, so a net's row set is the
// selection's fields, nothing invented. The model is rebuilt
// by SessionView::RefreshInspector from the SelectionModel and
// the HierarchyModel; a selection whose path the tree no
// longer holds renders an explicit stale note instead of the
// old node's attributes.
#ifndef EOS_UI_INSPECTOR_H_
#define EOS_UI_INSPECTOR_H_

#include <string>
#include <vector>

#include "eos/ui/hierarchy.h"
#include "eos/ui/selection.h"

namespace eos::ui {

class InspectorModel {
 public:
  // Rebuilds the model for `selection` against `hierarchy`.
  // An empty selection clears the model.
  void Build(const Selection& selection, const HierarchyModel& hierarchy);
  void Clear();

  bool Empty() const { return rows_.empty(); }

  // The rendered text: a heading line naming the selection,
  // then one "key: value" line per attribute row. The dock
  // renders this verbatim; an empty model renders the empty
  // state's line instead (see Text()).
  std::string Text() const;

  // The one-line summary the status bar shows for the
  // selection: the instance path, or the net/pin/region name,
  // empty when nothing is selected.
  std::string Summary() const { return summary_; }

 private:
  std::vector<std::pair<std::string, std::string>> rows_;
  std::string heading_;
  std::string summary_;
};

}  // namespace eos::ui

#endif  // EOS_UI_INSPECTOR_H_
