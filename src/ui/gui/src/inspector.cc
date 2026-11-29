// gui: the GUI's inspector model (L6 interface, Qt-free).
#include "eos/ui/inspector.h"

namespace eos::ui {

namespace {

std::string JoinPorts(const std::vector<std::string>& ports) {
  std::string out;
  for (const std::string& port : ports) {
    if (!out.empty()) out += ", ";
    out += port;
  }
  return out;
}

// The instance rows shared by the instance and gate kinds:
// the node's module, ports, and children, or the stale note
// when the tree no longer holds the path.
void AddNodeRows(std::vector<std::pair<std::string, std::string>>* rows,
                 const HierarchyModel& hierarchy,
                 const std::string& path) {
  const HierarchyNode* node = hierarchy.Find(path);
  if (node == nullptr) {
    rows->push_back({"path", path + " (not in the current hierarchy)"});
    return;
  }
  rows->push_back({"module", node->module});
  rows->push_back(
      {"ports", node->ports.empty() ? "none" : JoinPorts(node->ports)});
  rows->push_back({"children", std::to_string(node->children.size())});
}

}  // namespace

void InspectorModel::Build(const Selection& selection,
                           const HierarchyModel& hierarchy) {
  rows_.clear();
  heading_.clear();
  summary_.clear();
  switch (selection.kind) {
    case Selection::Kind::kNone:
      return;
    case Selection::Kind::kInstance:
      heading_ = "Instance " + selection.path;
      summary_ = selection.path;
      AddNodeRows(&rows_, hierarchy, selection.path);
      break;
    case Selection::Kind::kGate:
      heading_ = "Gate " + selection.target + " in " + selection.path;
      summary_ = selection.path + "/" + selection.target;
      rows_.push_back({"instance", selection.path});
      rows_.push_back({"gate", selection.target});
      AddNodeRows(&rows_, hierarchy, selection.path);
      break;
    case Selection::Kind::kNet:
      heading_ = "Net " + selection.net;
      summary_ = "net " + selection.net;
      rows_.push_back({"net", selection.net});
      break;
    case Selection::Kind::kPin:
      heading_ = "Pin " + selection.target + " of " + selection.path;
      summary_ = selection.path + "/" + selection.target;
      rows_.push_back({"instance", selection.path});
      rows_.push_back({"pin", selection.target});
      AddNodeRows(&rows_, hierarchy, selection.path);
      break;
    case Selection::Kind::kIssueRegion:
      heading_ = "Region on net " + selection.net;
      summary_ = "region on " + selection.net;
      rows_.push_back({"net", selection.net});
      rows_.push_back({"bbox (DBU)",
                       std::to_string(selection.x1) + "," +
                           std::to_string(selection.y1) + " to " +
                           std::to_string(selection.x2) + "," +
                           std::to_string(selection.y2)});
      break;
  }
}

void InspectorModel::Clear() {
  rows_.clear();
  heading_.clear();
  summary_.clear();
}

std::string InspectorModel::Text() const {
  if (rows_.empty() && heading_.empty()) {
    return "(nothing selected: click a block in the hierarchy, "
           "diagram, or schematic)";
  }
  std::string out = heading_ + "\n";
  for (const auto& row : rows_) {
    out += "  " + row.first + ": " + row.second + "\n";
  }
  return out;
}

}  // namespace eos::ui
