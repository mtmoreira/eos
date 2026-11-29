// gui: the GUI's shared selection model (L6 interface, Qt-free).
#include "eos/ui/selection.h"

namespace eos::ui {

namespace {

// Replaces the selection's identity fields, keeping the
// revision counter for Publish to advance.
void Assign(Selection* selection, Selection::Kind kind,
            const std::string& path, const std::string& target,
            const std::string& net, int x1, int y1, int x2, int y2) {
  selection->kind = kind;
  selection->path = path;
  selection->target = target;
  selection->net = net;
  selection->x1 = x1;
  selection->y1 = y1;
  selection->x2 = x2;
  selection->y2 = y2;
}

}  // namespace

void SelectionModel::SelectInstance(const std::string& path) {
  Assign(&current_, Selection::Kind::kInstance, path, "", "", 0, 0, 0,
         0);
  ++current_.revision;
}

void SelectionModel::SelectGate(const std::string& path,
                                const std::string& target) {
  Assign(&current_, Selection::Kind::kGate, path, target, "", 0, 0, 0,
         0);
  ++current_.revision;
}

void SelectionModel::SelectNet(const std::string& net) {
  Assign(&current_, Selection::Kind::kNet, "", "", net, 0, 0, 0, 0);
  ++current_.revision;
}

void SelectionModel::SelectPin(const std::string& path,
                               const std::string& pin) {
  Assign(&current_, Selection::Kind::kPin, path, pin, "", 0, 0, 0, 0);
  ++current_.revision;
}

void SelectionModel::SelectRegion(const std::string& net, int x1, int y1,
                                  int x2, int y2) {
  Assign(&current_, Selection::Kind::kIssueRegion, "", "", net, x1, y1,
         x2, y2);
  ++current_.revision;
}

void SelectionModel::Clear() {
  if (current_.Empty()) return;
  const std::uint64_t revision = current_.revision + 1;
  current_ = Selection();
  current_.revision = revision;
}

}  // namespace eos::ui
