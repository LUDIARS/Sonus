// spec/interface/bank-format.md against the format header (snd/format/bank_format.hpp).
//
// The document is the normative description of the bank bytes; the header's SND_BANK_CHUNKS /
// SND_BANK_COLUMNS lists are what every reader and writer compiles. This test reads the document at
// run time and compares, in both directions:
//   - the §6 chunk table: fourcc, kind (Table / Blob) and flags of every chunk;
//   - every "#### `XXXX`" column table of §6: for every column its id, name, type, required flag
//     (必須 / 任意) and default ("—" = none, allowed only for a required column; "none (0xFFFFFFFF)" =
//     kNone; else a number equal to the header's value).
// A difference names the chunk, the column and both values.
//
// The path of the document comes from CMake (SND_BANK_FORMAT_MD); the environment variable
// SND_BANK_FORMAT_MD overrides it (to run the comparison on another copy of the document).
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "snd/format/bank_format.hpp"
#include "snd/test/test.hpp"

#ifndef SND_BANK_FORMAT_MD
#define SND_BANK_FORMAT_MD "spec/interface/bank-format.md"
#endif

namespace bf = snd::bank_format;

namespace {

std::string DocPath() {
  const char* env = std::getenv("SND_BANK_FORMAT_MD");
  return (env != nullptr && env[0] != '\0') ? std::string(env) : std::string(SND_BANK_FORMAT_MD);
}

std::string Trim(const std::string& s) {
  const std::size_t a = s.find_first_not_of(" \t");
  if (a == std::string::npos) return {};
  const std::size_t b = s.find_last_not_of(" \t\r");
  return s.substr(a, b - a + 1);
}

// Cells of a markdown table row "| a | b | c |" (an escaped "\|" does not occur in these tables).
std::vector<std::string> Cells(const std::string& line) {
  std::vector<std::string> out;
  std::string t = Trim(line);
  if (t.size() < 2 || t.front() != '|' || t.back() != '|') return out;
  t = t.substr(1, t.size() - 2);
  std::size_t start = 0;
  while (true) {
    const std::size_t bar = t.find('|', start);
    out.push_back(Trim(t.substr(start, bar == std::string::npos ? std::string::npos : bar - start)));
    if (bar == std::string::npos) break;
    start = bar + 1;
  }
  return out;
}

// "`EVNT`" -> "EVNT".
std::string Unquote(const std::string& s) {
  if (s.size() >= 2 && s.front() == '`' && s.back() == '`') return s.substr(1, s.size() - 2);
  return s;
}

std::string FourccText(std::uint32_t f) {
  std::string s(4, ' ');
  for (int i = 0; i < 4; ++i) s[static_cast<std::size_t>(i)] = static_cast<char>((f >> (8 * i)) & 0xFFu);
  return s;
}

const char* KindText(bf::ChunkKind k) { return k == bf::ChunkKind::Table ? "Table" : "Blob"; }

const char* TypeText(bf::ColumnType t) {
  switch (t) {
    case bf::ColumnType::U32: return "U32";
    case bf::ColumnType::F32: return "F32";
    case bf::ColumnType::U64: return "U64";
    case bf::ColumnType::I64: return "I64";
  }
  return "?";
}

// Flags cell: "0" or chunk flag names joined by " | "; -1 when a name is unknown.
long FlagsOf(const std::string& cell) {
  if (cell == "0") return 0;
  long v = 0;
  std::stringstream ss(cell);
  std::string part;
  while (std::getline(ss, part, '|')) {
    const std::string p = Trim(part);
    if (p == "kChunkStrippable") {
      v |= bf::kChunkStrippable;
    } else if (p == "kChunkDevOnly") {
      v |= bf::kChunkDevOnly;
    } else if (p == "kChunkApplication") {
      v |= bf::kChunkApplication;
    } else {
      return -1;
    }
  }
  return v;
}

struct DocChunk {
  std::string kind, flags;
  int line;
};
struct DocColumn {
  std::string id, type, required, def;
  int line;
};

struct Doc {
  std::map<std::string, DocChunk> chunks;                          // fourcc -> row of the §6 table
  std::map<std::string, std::map<std::string, DocColumn>> columns;  // fourcc -> name -> row
  std::map<std::string, int> tables;                               // fourcc -> line of its heading
  int duplicates = 0;
};

Doc Read(const std::string& path, bool* ok) {
  Doc d;
  std::ifstream in(path);
  *ok = in.good();
  std::string line;
  int n = 0;
  bool inSection6 = false, inChunkTable = false;
  std::string table;  // fourcc of the current "#### `XXXX`" table
  while (std::getline(in, line)) {
    ++n;
    if (line.rfind("## ", 0) == 0) {
      inSection6 = line.rfind("## 6.", 0) == 0;
      table.clear();
      inChunkTable = false;
      continue;
    }
    if (!inSection6) continue;
    if (line.rfind("### ", 0) == 0) {  // 6.0, 6.1 ...: not a column table
      table.clear();
      inChunkTable = false;
      continue;
    }
    if (line.rfind("#### `", 0) == 0) {
      const std::size_t e = line.find('`', 6);
      table = e == std::string::npos ? std::string() : line.substr(6, e - 6);
      inChunkTable = false;
      if (!table.empty()) {
        if (d.tables.count(table) != 0u) ++d.duplicates;
        d.tables[table] = n;
      }
      continue;
    }
    const std::vector<std::string> c = Cells(line);
    if (c.empty()) continue;
    if (table.empty()) {
      // The chunk table: header "| fourcc | 種類 | フラグ | 内容 |".
      if (c.size() >= 3 && c[0] == "fourcc") {
        inChunkTable = true;
        continue;
      }
      if (!inChunkTable || c[0].rfind("---", 0) == 0 || c.size() < 4) continue;
      const std::string f = Unquote(c[0]);
      if (d.chunks.count(f) != 0u) ++d.duplicates;
      d.chunks[f] = DocChunk{c[1], c[2], n};
      continue;
    }
    // A column table: "| id | 列 | 型 | 必須 | 既定値 | 備考 |".
    if (c.size() < 5 || c[0] == "id" || c[0].rfind("---", 0) == 0) continue;
    if (c[0].find_first_not_of("0123456789") != std::string::npos) continue;
    auto& cols = d.columns[table];
    if (cols.count(c[1]) != 0u) ++d.duplicates;
    cols[c[1]] = DocColumn{c[0], c[2], c[3], c[4], n};
  }
  return d;
}

// The document's default cell as a number; false if it is not one of the documented forms.
bool DefaultOf(const std::string& cell, double* v) {
  if (cell == "none (0xFFFFFFFF)") {
    *v = static_cast<double>(bf::kNone);
    return true;
  }
  if (cell.empty()) return false;
  char* end = nullptr;
  *v = std::strtod(cell.c_str(), &end);
  return end != nullptr && *end == '\0';
}

}  // namespace

SND_TEST(BankFormatDoc, ChunkTableMatchesTheHeader) {
  bool ok = false;
  const std::string path = DocPath();
  const Doc d = Read(path, &ok);
  SND_CHECK_MSG(ok, "cannot read %s", path.c_str());
  SND_REQUIRE(ok);
  SND_CHECK_EQ(d.duplicates, 0);
  std::size_t mismatches = 0;
  for (const bf::ChunkInfo& c : bf::kChunks) {
    const std::string f = FourccText(c.fourcc);
    const auto it = d.chunks.find(f);
    if (it == d.chunks.end()) {
      ++mismatches;
      SND_CHECK_MSG(false, "chunk %s is in the header but not in the §6 chunk table of %s", f.c_str(), path.c_str());
      continue;
    }
    const DocChunk& x = it->second;
    const bool kindOk = x.kind == KindText(c.kind);
    const bool flagsOk = FlagsOf(x.flags) == static_cast<long>(c.requiredFlags);
    mismatches += (kindOk ? 0u : 1u) + (flagsOk ? 0u : 1u);
    SND_CHECK_MSG(kindOk, "chunk %s (line %d): kind '%s' in the document, %s in the header", f.c_str(), x.line,
                  x.kind.c_str(), KindText(c.kind));
    SND_CHECK_MSG(flagsOk, "chunk %s (line %d): flags '%s' in the document, %u in the header", f.c_str(), x.line,
                  x.flags.c_str(), static_cast<unsigned>(c.requiredFlags));
  }
  for (const auto& [f, x] : d.chunks) {
    bool known = false;
    for (const bf::ChunkInfo& c : bf::kChunks) known = known || FourccText(c.fourcc) == f;
    if (!known) ++mismatches;
    SND_CHECK_MSG(known, "chunk '%s' (line %d) of the document is not in SND_BANK_CHUNKS", f.c_str(), x.line);
  }
  SND_CHECK_EQ(d.chunks.size(), std::size(bf::kChunks));
  snd::test::Note("%zu chunks in the header, %zu in the document, %zu mismatches", std::size(bf::kChunks),
                  d.chunks.size(), mismatches);
}

SND_TEST(BankFormatDoc, ColumnTablesMatchTheHeader) {
  bool ok = false;
  const std::string path = DocPath();
  const Doc d = Read(path, &ok);
  SND_CHECK_MSG(ok, "cannot read %s", path.c_str());
  SND_REQUIRE(ok);
  SND_CHECK_EQ(d.duplicates, 0);
  std::size_t mismatches = 0, docColumns = 0;
  for (const auto& [t, cols] : d.columns) docColumns += cols.size();
  for (const bf::ColumnInfo& c : bf::kColumns) {
    const std::string f = FourccText(c.chunk);
    const std::string full = c.name;  // "EVNT.id"
    const std::string name = full.substr(full.find('.') + 1);
    const auto t = d.columns.find(f);
    const DocColumn* x = nullptr;
    if (t != d.columns.end()) {
      const auto it = t->second.find(name);
      if (it != t->second.end()) x = &it->second;
    }
    if (x == nullptr) {
      ++mismatches;
      SND_CHECK_MSG(false, "column %s is in the header but not in the table #### `%s` of %s", full.c_str(), f.c_str(),
                    path.c_str());
      continue;
    }
    const bool idOk = x->id == std::to_string(c.columnId);
    const bool typeOk = x->type == TypeText(c.type);
    const bool reqOk = (x->required == "必須") == c.required && (x->required == "必須" || x->required == "任意");
    bool defOk;
    if (x->def == "—") {
      // No default in the document: only a required column (a reader never fills it in). The header's
      // value of a required column is the writers' value (e.g. ASST.sampleRate 48000), not a default the
      // document has to state; EVNT.priority states it (必須 | 128) and is compared below.
      defOk = c.required;
    } else {
      double v = 0.0;
      defOk = DefaultOf(x->def, &v) && v == c.defaultValue;
    }
    mismatches += (idOk ? 0u : 1u) + (typeOk ? 0u : 1u) + (reqOk ? 0u : 1u) + (defOk ? 0u : 1u);
    SND_CHECK_MSG(idOk, "%s (line %d): id %s in the document, %u in the header", full.c_str(), x->line, x->id.c_str(),
                  static_cast<unsigned>(c.columnId));
    SND_CHECK_MSG(typeOk, "%s (line %d): type %s in the document, %s in the header", full.c_str(), x->line,
                  x->type.c_str(), TypeText(c.type));
    SND_CHECK_MSG(reqOk, "%s (line %d): '%s' in the document, %s in the header", full.c_str(), x->line,
                  x->required.c_str(), c.required ? "required" : "optional");
    SND_CHECK_MSG(defOk, "%s (line %d): default '%s' in the document, %.9g in the header", full.c_str(), x->line,
                  x->def.c_str(), c.defaultValue);
  }
  for (const auto& [f, cols] : d.columns) {
    for (const auto& [name, x] : cols) {
      const std::string full = f + "." + name;
      bool known = false;
      for (const bf::ColumnInfo& c : bf::kColumns) known = known || full == c.name;
      if (!known) ++mismatches;
      SND_CHECK_MSG(known, "column %s (line %d) of the document is not in SND_BANK_COLUMNS", full.c_str(), x.line);
    }
  }
  // Every table chunk of the header has its column table in the document, and only those.
  for (const bf::ChunkInfo& c : bf::kChunks) {
    const bool documented = d.tables.count(FourccText(c.fourcc)) != 0u;
    const bool table = c.kind == bf::ChunkKind::Table;
    if (documented != table) ++mismatches;
    SND_CHECK_MSG(documented == table, "chunk %s: %s, but the document %s a #### column table for it",
                  FourccText(c.fourcc).c_str(), KindText(c.kind), documented ? "has" : "has no");
  }
  SND_CHECK_EQ(docColumns, std::size(bf::kColumns));
  snd::test::Note("%zu columns in the header, %zu in %zu document tables, %zu mismatches", std::size(bf::kColumns),
                  docColumns, d.tables.size(), mismatches);
}
