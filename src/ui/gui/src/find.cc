// gui: the Find model. See find.h for the contract.

#include "eos/ui/find.h"

namespace eos::ui {

namespace {

// The last component of a hierarchy path: "top/u_mid/u_add"
// yields "u_add"; a path with no '/' yields itself.
std::string LastComponent(const std::string& path) {
  const std::size_t slash = path.rfind('/');
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

// The base name of a file path: "rtl/mid.v" yields "mid.v".
std::string BaseName(const std::string& path) { return LastComponent(path); }

// Whether `path` is `scope` itself or lives under it.
bool InSubtree(const std::string& path, const std::string& scope) {
  if (scope.empty()) return true;
  if (path == scope) return true;
  return path.size() > scope.size() &&
         path.compare(0, scope.size(), scope) == 0 &&
         path[scope.size()] == '/';
}

// Adds one hierarchy node's instance entry, then its pins,
// then recurses: the caller collects kinds separately, so the
// walk appends to both vectors in pre-order.
void WalkNode(const HierarchyNode& node, std::vector<FindEntry>* instances,
              std::vector<FindEntry>* pins) {
  instances->push_back(FindEntry{FindEntry::Kind::kInstance,
                                 LastComponent(node.path), node.path,
                                 node.module});
  for (const std::string& port : node.ports) {
    pins->push_back(
        FindEntry{FindEntry::Kind::kPin, port, node.path, node.module});
  }
  for (const HierarchyNode& child : node.children) {
    WalkNode(child, instances, pins);
  }
}

}  // namespace

bool FindModel::WildcardMatch(const std::string& pattern,
                              const std::string& text) {
  // Greedy scan with one level of '*' backtracking: star_p and
  // star_t remember the last '*' and how much text it had
  // absorbed, so a later mismatch retries with one more
  // character absorbed.
  std::size_t p = 0;
  std::size_t t = 0;
  std::size_t star_p = std::string::npos;
  std::size_t star_t = 0;
  while (t < text.size()) {
    if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
      ++p;
      ++t;
    } else if (p < pattern.size() && pattern[p] == '*') {
      star_p = p++;
      star_t = t;
    } else if (star_p != std::string::npos) {
      p = star_p + 1;
      t = ++star_t;
    } else {
      return false;
    }
  }
  while (p < pattern.size() && pattern[p] == '*') ++p;
  return p == pattern.size();
}

void FindModel::Add(const FindEntry& entry) {
  // Deduplicate on (kind, name, path): the same port listed by
  // the hierarchy and by the diagram is one pin. The index is
  // session-sized (hundreds of entries), so a scan per add is
  // cheap and keeps the order obvious.
  for (const FindEntry& existing : entries_) {
    if (existing.kind == entry.kind && existing.name == entry.name &&
        existing.path == entry.path) {
      return;
    }
  }
  entries_.push_back(entry);
}

void FindModel::Build(const HierarchyModel& hierarchy,
                      const DiagramModel& diagram,
                      const std::string& diagram_level,
                      const SchematicModel& schematic,
                      const PanelsModel& panels) {
  entries_.clear();
  std::vector<FindEntry> instances;
  std::vector<FindEntry> pins;
  if (const HierarchyNode* root = hierarchy.Root()) {
    WalkNode(*root, &instances, &pins);
  }
  for (const FindEntry& entry : instances) Add(entry);

  // Nets: the diagram level's nets, then the leaf schematic's.
  // Both are owned by the diagram level path; its module names
  // the detail.
  std::string level_module;
  if (const HierarchyNode* level = hierarchy.Find(diagram_level)) {
    level_module = level->module;
  }
  for (const DiagramNet& net : diagram.Nets()) {
    Add(FindEntry{FindEntry::Kind::kNet, net.name, diagram_level,
                  level_module});
  }
  for (const SchematicNet& net : schematic.Nets()) {
    Add(FindEntry{FindEntry::Kind::kNet, net.name, diagram_level,
                  level_module});
  }

  // Pins: the hierarchy nodes' ports (collected by the walk),
  // then the diagram's parent ports (owned by the level) and
  // block ports (owned by the block's instance path), which
  // the walk cannot see for a level the tree holds only as a
  // leaf's parent entry. Duplicates collapse in Add.
  for (const FindEntry& entry : pins) Add(entry);
  for (const DiagramPort& port : diagram.ParentPorts()) {
    Add(FindEntry{FindEntry::Kind::kPin, port.name, diagram_level,
                  level_module});
  }
  for (const DiagramBlock& block : diagram.Blocks()) {
    const std::string owner =
        diagram_level.empty() ? block.instance
                              : diagram_level + "/" + block.instance;
    for (const DiagramPort& port : block.ports) {
      Add(FindEntry{FindEntry::Kind::kPin, port.name, owner, block.module});
    }
  }

  // Files: the panels model's source record. A design read
  // from one file names it; a filelist design names the list
  // and its resolved entries, in list order.
  if (!panels.verilog_path.empty()) {
    Add(FindEntry{FindEntry::Kind::kFile, BaseName(panels.verilog_path),
                  panels.verilog_path, "Verilog source"});
  }
  if (!panels.filelist_path.empty()) {
    Add(FindEntry{FindEntry::Kind::kFile, BaseName(panels.filelist_path),
                  panels.filelist_path, "filelist"});
    for (const std::string& file : panels.filelist_files) {
      Add(FindEntry{FindEntry::Kind::kFile, BaseName(file), file,
                    "filelist entry"});
    }
  }
}

void FindModel::Clear() { entries_.clear(); }

std::vector<FindEntry> FindModel::Search(const FindQuery& query) const {
  std::vector<FindEntry> results;
  if (query.pattern.empty()) return results;
  for (const FindEntry& entry : entries_) {
    switch (entry.kind) {
      case FindEntry::Kind::kInstance:
        if (!query.instances) continue;
        break;
      case FindEntry::Kind::kNet:
        if (!query.nets) continue;
        break;
      case FindEntry::Kind::kPin:
        if (!query.pins) continue;
        break;
      case FindEntry::Kind::kFile:
        if (!query.files) continue;
        break;
    }
    // Files live outside the hierarchy: a scoped search never
    // returns them.
    if (entry.kind == FindEntry::Kind::kFile && !query.scope_path.empty()) {
      continue;
    }
    if (!InSubtree(entry.path, query.scope_path)) continue;
    bool match = WildcardMatch(query.pattern, entry.name);
    if (!match && (entry.kind == FindEntry::Kind::kInstance ||
                   entry.kind == FindEntry::Kind::kFile)) {
      match = WildcardMatch(query.pattern, entry.path);
    }
    if (match) results.push_back(entry);
  }
  return results;
}

}  // namespace eos::ui
