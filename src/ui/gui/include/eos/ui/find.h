// gui: the GUI's Find model (L6 interface, Qt-free).
//
// The index behind the Edit > Find dialog (GUI refactor U2,
// design sections 3.1 and 6): every searchable object in the
// session, built from the models the window already holds, so
// Find needs no payload of its own and no pin change. Instances
// come from the hierarchy tree; nets from the diagram level and
// the leaf schematic; pins from the hierarchy nodes' ports and
// the diagram's ports; files from the panels model's source
// record (the design's one Verilog file, or its filelist and
// the list's entries). The index is a pure function of those
// models: SessionView rebuilds it on every refresh, and a
// search is a filter over the built entries, so the dialog can
// re-run a search at any time and always see the current
// design.
//
// Matching is a case-sensitive glob: '*' matches any run of
// characters (including none), '?' matches exactly one. A
// pattern matches an entry when it matches the entry's name;
// instances and files also match against their full path, so
// "top/u_mid/*" finds a subtree and "rtl/*.v" finds sources.
// A search may be scoped to the subtree of one hierarchy path;
// files live outside the hierarchy and never match a scoped
// search. Results keep index order: instances, nets, pins,
// files, each in the order its source model lists them.
#ifndef EOS_UI_FIND_H_
#define EOS_UI_FIND_H_

#include <string>
#include <vector>

#include "eos/ui/diagram.h"
#include "eos/ui/hierarchy.h"
#include "eos/ui/panels.h"
#include "eos/ui/schematic.h"

namespace eos::ui {

// One searchable object. `name` is the name a pattern matches
// first: the instance name (the last component of its path),
// the net name, the pin name, or the file's base name. `path`
// is the hierarchy path that owns the object: the instance
// itself, the level that owns a net, the instance that owns a
// pin; for a file it is the file's full path. `detail` is the
// owning module for instances, nets, and pins, and the file's
// role ("Verilog source", "filelist", "filelist entry") for
// files: display context, never matched.
struct FindEntry {
  enum class Kind { kInstance, kNet, kPin, kFile };
  Kind kind = Kind::kInstance;
  std::string name;
  std::string path;
  std::string detail;
};

// One search over the index: a glob pattern, an optional
// scope (a hierarchy path whose subtree is searched; empty
// searches the whole design), and the kinds to include.
struct FindQuery {
  std::string pattern;
  std::string scope_path;
  bool instances = true;
  bool nets = true;
  bool pins = true;
  bool files = true;
};

class FindModel {
 public:
  // Rebuilds the index from the session's models. The
  // diagram level path names the owner of the diagram's and
  // the schematic's nets and ports (the schematic model holds
  // the leaf level, which is the diagram level when it is a
  // leaf). Identical (kind, name, path) entries collapse: a
  // port the hierarchy and the diagram both list is one pin.
  void Build(const HierarchyModel& hierarchy, const DiagramModel& diagram,
             const std::string& diagram_level,
             const SchematicModel& schematic, const PanelsModel& panels);
  void Clear();

  bool Empty() const { return entries_.empty(); }
  const std::vector<FindEntry>& Entries() const { return entries_; }

  // The entries matching the query, in index order. An empty
  // pattern matches nothing: a blank Find is a prompt to type,
  // not a dump of the whole index.
  std::vector<FindEntry> Search(const FindQuery& query) const;

  // The glob matcher: '*' any run, '?' exactly one character,
  // every other character literal, case-sensitive. An empty
  // pattern matches only an empty text.
  static bool WildcardMatch(const std::string& pattern,
                            const std::string& text);

 private:
  void Add(const FindEntry& entry);
  std::vector<FindEntry> entries_;
};

}  // namespace eos::ui

#endif  // EOS_UI_FIND_H_
