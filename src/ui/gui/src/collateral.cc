// collateral: the GUI's source-collateral model (L6 interface,
// Qt-free).
#include "eos/ui/collateral.h"

#include <algorithm>
#include <string>
#include <vector>

namespace eos::ui {

namespace {

// Splits a line on single spaces: false on a leading, trailing,
// or double space, so a doubled space never parses.
bool SplitWords(const std::string& line, std::vector<std::string>& words) {
  if (line.empty() || line.front() == ' ' || line.back() == ' ') {
    return false;
  }
  std::size_t start = 0;
  while (start < line.size()) {
    const std::size_t space = line.find(' ', start);
    const std::string word =
        line.substr(start, space == std::string::npos
                               ? std::string::npos
                               : space - start);
    if (word.empty()) return false;
    words.push_back(word);
    if (space == std::string::npos) break;
    start = space + 1;
  }
  return true;
}

// Returns the value of a "key=value" token: false when the token
// does not start with the key or its value is empty. A value may
// itself contain '='; everything after the key is the value.
bool KeyValue(const std::string& token, const char* key,
              std::string& value) {
  const std::string prefix = key;
  if (token.rfind(prefix, 0) != 0 ||
      token.size() == prefix.size()) {
    return false;
  }
  value = token.substr(prefix.size());
  return true;
}

// A plain Verilog identifier: a letter or underscore, then
// letters, digits, underscores, or dollars.
bool IsPlainIdentifier(const std::string& name) {
  if (name.empty()) return false;
  const auto is_start = [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
  };
  const auto is_char = [&](char c) {
    return is_start(c) || (c >= '0' && c <= '9') || c == '$';
  };
  if (!is_start(name[0])) return false;
  for (std::size_t i = 1; i < name.size(); ++i) {
    if (!is_char(name[i])) return false;
  }
  return true;
}

bool ParseKind(const std::string& text, CollateralKind& kind) {
  if (text == "rtl") {
    kind = CollateralKind::kRtl;
  } else if (text == "sdc") {
    kind = CollateralKind::kSdc;
  } else if (text == "filelist") {
    kind = CollateralKind::kFilelist;
  } else if (text == "tcl") {
    kind = CollateralKind::kTcl;
  } else {
    return false;
  }
  return true;
}

}  // namespace

const char* CollateralKindLabel(CollateralKind kind) {
  switch (kind) {
    case CollateralKind::kRtl:
      return "RTL";
    case CollateralKind::kSdc:
      return "SDC";
    case CollateralKind::kUpf:
      return "UPF";
    case CollateralKind::kFilelist:
      return "Filelist";
    case CollateralKind::kTcl:
      return "Tcl";
  }
  return "";
}

bool CollateralModel::LoadPayload(const std::string& payload) {
  std::string top;
  std::vector<CollateralFile> files;
  std::size_t start = 0;
  bool first = true;
  while (start < payload.size()) {
    const std::size_t newline = payload.find('\n', start);
    const std::string line =
        payload.substr(start, newline == std::string::npos
                                  ? std::string::npos
                                  : newline - start);
    if (line.empty()) return false;
    if (first) {
      first = false;
      std::string value;
      if (!KeyValue(line, "top=", value) ||
          !IsPlainIdentifier(value)) {
        return false;
      }
      top = value;
    } else {
      std::vector<std::string> words;
      if (!SplitWords(line, words) || words.size() != 4 ||
          words[0] != "file") {
        return false;
      }
      CollateralFile file;
      std::string kind_text;
      std::string modules_text;
      if (!KeyValue(words[1], "path=", file.path) ||
          !KeyValue(words[2], "kind=", kind_text) ||
          !ParseKind(kind_text, file.kind) ||
          words[3].rfind("modules=", 0) != 0) {
        return false;
      }
      // The modules value may be empty (the filelist and the
      // SDC declare no modules): unlike KeyValue, an empty
      // value parses here.
      modules_text = words[3].substr(std::string("modules=").size());
      if (!modules_text.empty()) {
        std::size_t at = 0;
        while (at <= modules_text.size()) {
          const std::size_t comma = modules_text.find(',', at);
          const std::string module = modules_text.substr(
              at, comma == std::string::npos ? std::string::npos
                                             : comma - at);
          if (!IsPlainIdentifier(module) ||
              std::find(file.modules.begin(), file.modules.end(),
                        module) != file.modules.end()) {
            return false;
          }
          file.modules.push_back(module);
          if (comma == std::string::npos) break;
          at = comma + 1;
        }
      }
      for (const CollateralFile& seen : files) {
        if (seen.path == file.path) return false;
      }
      files.push_back(file);
    }
    if (newline == std::string::npos) break;
    start = newline + 1;
  }
  if (first) return false;
  top_ = top;
  files_ = files;
  return true;
}

void CollateralModel::Clear() {
  top_.clear();
  files_.clear();
}

std::vector<const CollateralFile*> CollateralModel::FilesForModule(
    const std::string& module) const {
  std::vector<const CollateralFile*> out;
  for (const CollateralFile& file : files_) {
    if (std::find(file.modules.begin(), file.modules.end(), module) !=
        file.modules.end()) {
      out.push_back(&file);
      continue;
    }
    // Design-level files declare no modules; they belong to the
    // top block only, so a leaf never claims the SDC or the
    // filelist as its own.
    if (file.modules.empty() && module == top_ &&
        (file.kind == CollateralKind::kSdc ||
         file.kind == CollateralKind::kFilelist)) {
      out.push_back(&file);
    }
  }
  return out;
}

int CollateralModel::KindCount(const std::string& module,
                               CollateralKind kind) const {
  if (kind == CollateralKind::kUpf) return 0;
  int count = 0;
  for (const CollateralFile* file : FilesForModule(module)) {
    if (file->kind == kind) ++count;
  }
  return count;
}

std::string CollateralModel::DisabledReason(
    const std::string& module, CollateralKind kind) const {
  if (KindCount(module, kind) > 0) return "";
  const std::string label = CollateralKindLabel(kind);
  if (kind == CollateralKind::kUpf) {
    return "EOS has no UPF collateral";
  }
  for (const CollateralFile& file : files_) {
    if (file.kind == kind) {
      return "no " + label + " collateral for this block";
    }
  }
  return "EOS has no " + label + " collateral";
}

std::vector<CollateralKind> CollateralModel::BadgeKinds(
    const std::string& module) const {
  std::vector<CollateralKind> kinds;
  for (CollateralKind kind :
       {CollateralKind::kSdc, CollateralKind::kFilelist,
        CollateralKind::kTcl}) {
    if (KindCount(module, kind) > 0) kinds.push_back(kind);
  }
  return kinds;
}

}  // namespace eos::ui
