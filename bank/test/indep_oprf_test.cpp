// Independent tests of bank format 2.2: the optional table chunk OPRF (D-233) and its validation.
// Written from spec/interface/bank-format.md (§5 table chunks, §6 the OPRF column table, §6.1, §7,
// §8 rule 5) and CONTRACTS.md D-233, not from the checker's code. Banks are hand-built with the test
// writer (fixture_writer.hpp), which is independent of buildtool.
//  - Valid rows read back column by column; absent optional columns read their defaults
//    (stageAmount 1, transitionMs -1, the rest 0).
//  - Required columns (id, kindMask) missing -> CORRUPT; unknown extra columns are ignored;
//    a column of the wrong element size or a column id given twice -> CORRUPT.
//  - Row counts 0 / 64 pass, 65 is CORRUPT; kindMask 0 and duplicate ids are CORRUPT and named.
//  - Masks and enum values above the known values (0xFFFFFFFF) are accepted.
//  - The three float columns: ±0, subnormals, the range ends pass; the next float beyond, NaN
//    (every payload, both signs, quiet and signalling) and ±inf are CORRUPT, named by chunk /
//    column / row.
//  - An OPRF of an unknown chunk version is ignored (optional chunk), even with invalid rows.
//  - Truncated, bit-flipped and re-signed mutated OPRF banks never crash the checker or the view
//    (run under the address + undefined sanitizer); ParseBank and CheckBank always agree.
// Float edge values are written as bit patterns (no libm).
#include "snd/test/aligned_alloc.hpp"
#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86)
#include <xmmintrin.h>
#define INDEP_HAVE_MXCSR 1
#endif
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <vector>

#include "fixture_writer.hpp"
#include "snd/bank/bank_view.hpp"
#include "snd/bank/validate.hpp"
#include "snd/base/crc32c.hpp"
#include "snd/format/bank_check.hpp"
#include "snd/test/test.hpp"
#include "snd/types.h"
#include "test_support.hpp"

namespace bf = snd::bank_format;
namespace ck = snd::bank_format::check;
namespace bc = snd::bank::col;

namespace {

constexpr std::uint32_t kOPRF = bf::chunk::OPRF;

// Column ids from bank-format.md §6 (OPRF table).
enum : std::uint16_t {
  kId = 0, kKindMask = 1, kTransportMask = 2, kLayoutMask = 3, kSnapshot = 4, kSpatial = 5, kLatency = 6,
  kLatencyOffset = 7, kStage = 8, kStageAmount = 9, kTransition = 10, kPriority = 11, kFlags = 12
};

float F(std::uint32_t bits) {
  float f;
  std::memcpy(&f, &bits, 4);
  return f;
}
std::uint32_t Bits(float f) {
  std::uint32_t b;
  std::memcpy(&b, &f, 4);
  return b;
}

struct Row {
  std::uint32_t id = 0, kindMask = 0, transportMask = 0, layoutMask = 0, snapshot = 0, spatial = 0, latency = 0;
  float latencyOffsetMs = 0.0f;
  std::uint32_t stage = 0;
  float stageAmount = 1.0f, transitionMs = -1.0f;
  std::uint32_t priority = 0, flags = 0;
};

fixture::Column U32Col(std::uint16_t id, const std::vector<std::uint32_t>& v) {
  fixture::Column c;
  c.id = id;
  c.elemBytes = 4;
  c.data.resize(v.size() * 4u);
  if (!v.empty()) std::memcpy(c.data.data(), v.data(), v.size() * 4u);
  return c;
}
fixture::Column F32Col(std::uint16_t id, const std::vector<float>& v) {
  fixture::Column c;
  c.id = id;
  c.elemBytes = 4;
  c.data.resize(v.size() * 4u);
  if (!v.empty()) std::memcpy(c.data.data(), v.data(), v.size() * 4u);
  return c;
}

// All 13 columns, one entry per row.
std::vector<fixture::Column> AllColumns(const std::vector<Row>& rows) {
  std::vector<std::uint32_t> u[11];
  std::vector<float> f[3];
  for (const Row& r : rows) {
    u[0].push_back(r.id);
    u[1].push_back(r.kindMask);
    u[2].push_back(r.transportMask);
    u[3].push_back(r.layoutMask);
    u[4].push_back(r.snapshot);
    u[5].push_back(r.spatial);
    u[6].push_back(r.latency);
    f[0].push_back(r.latencyOffsetMs);
    u[7].push_back(r.stage);
    f[1].push_back(r.stageAmount);
    f[2].push_back(r.transitionMs);
    u[8].push_back(r.priority);
    u[9].push_back(r.flags);
  }
  return {U32Col(kId, u[0]),        U32Col(kKindMask, u[1]),   U32Col(kTransportMask, u[2]),
          U32Col(kLayoutMask, u[3]), U32Col(kSnapshot, u[4]),  U32Col(kSpatial, u[5]),
          U32Col(kLatency, u[6]),   F32Col(kLatencyOffset, f[0]), U32Col(kStage, u[7]),
          F32Col(kStageAmount, f[1]), F32Col(kTransition, f[2]), U32Col(kPriority, u[8]),
          U32Col(kFlags, u[9])};
}

// n valid rows with distinct ids and every column non-default.
std::vector<Row> ValidRows(std::uint32_t n) {
  std::vector<Row> rows(n);
  for (std::uint32_t i = 0; i < n; ++i) {
    Row& r = rows[i];
    r.id = 0x1000u + i * 7u;
    r.kindMask = 1u << SND_DEVICE_KIND_HEADPHONES;
    r.transportMask = 1u << SND_DEVICE_TRANSPORT_USB;
    r.layoutMask = 1u << SND_SPEAKER_LAYOUT_STEREO;
    r.snapshot = 0xABC0u + i;
    r.spatial = SND_SPATIAL_MODE_BINAURAL;
    r.latency = SND_LATENCY_POLICY_DEVICE_PLUS_OFFSET;
    r.latencyOffsetMs = 40.0f;
    r.stage = SND_OUTPUT_STAGE_TELEVISION;
    r.stageAmount = 0.5f;
    r.transitionMs = 300.0f;
    r.priority = i;
    r.flags = 0;
  }
  return rows;
}

std::vector<std::uint8_t> BankWith(std::vector<fixture::Column> cols, std::uint32_t rows) {
  fixture::Bank b;
  b.Table(kOPRF, rows, std::move(cols));
  return b.Build();
}
std::vector<std::uint8_t> BankWithRows(const std::vector<Row>& rows) {
  return BankWith(AllColumns(rows), static_cast<std::uint32_t>(rows.size()));
}

snd_result Check(const std::vector<std::uint8_t>& b, ck::CheckError* err = nullptr) {
  fixture::Image img(b);
  ck::CheckedBank out;
  ck::CheckError local;
  return ck::CheckBank(img.data(), img.size(), ck::CheckOptions{}, &out, err != nullptr ? err : &local,
                       &snd::base::Crc32cUpdate);
}

// Parses and walks every OPRF column of every row (ASan sees any read past the image).
struct Parsed {
  snd_result result = SND_OK;
  std::uint32_t rows = 0;
  bool present = false;
  std::vector<Row> read;
};
Parsed ParseAndRead(const std::vector<std::uint8_t>& b) {
  fixture::Image img(b);
  snd::bank::BankView view;
  snd::bank::ParseError err;
  snd::bank::ParseOptions o;
  Parsed p;
  p.result = snd::bank::ParseBank(img.data(), img.size(), o, &view, &err);
  if (p.result != SND_OK) return p;
  p.present = view.HasChunk(kOPRF);
  p.rows = view.Rows(kOPRF);
  const auto id = view.Column<bc::OPRF_id>();
  const auto km = view.Column<bc::OPRF_kindMask>();
  const auto tm = view.Column<bc::OPRF_transportMask>();
  const auto lm = view.Column<bc::OPRF_layoutMask>();
  const auto sn = view.Column<bc::OPRF_snapshot>();
  const auto sp = view.Column<bc::OPRF_spatialMode>();
  const auto lp = view.Column<bc::OPRF_latencyPolicy>();
  const auto lo = view.Column<bc::OPRF_latencyOffsetMs>();
  const auto st = view.Column<bc::OPRF_stagePreset>();
  const auto sa = view.Column<bc::OPRF_stageAmount>();
  const auto tr = view.Column<bc::OPRF_transitionMs>();
  const auto pr = view.Column<bc::OPRF_priority>();
  const auto fl = view.Column<bc::OPRF_flags>();
  for (std::uint32_t r = 0; r < p.rows; ++r) {
    Row x;
    x.id = id.Get(r);
    x.kindMask = km.Get(r);
    x.transportMask = tm.Get(r);
    x.layoutMask = lm.Get(r);
    x.snapshot = sn.Get(r);
    x.spatial = sp.Get(r);
    x.latency = lp.Get(r);
    x.latencyOffsetMs = lo.Get(r);
    x.stage = st.Get(r);
    x.stageAmount = sa.Get(r);
    x.transitionMs = tr.Get(r);
    x.priority = pr.Get(r);
    x.flags = fl.Get(r);
    p.read.push_back(x);
  }
  return p;
}

bool SameRow(const Row& a, const Row& b) {
  return a.id == b.id && a.kindMask == b.kindMask && a.transportMask == b.transportMask &&
         a.layoutMask == b.layoutMask && a.snapshot == b.snapshot && a.spatial == b.spatial &&
         a.latency == b.latency && Bits(a.latencyOffsetMs) == Bits(b.latencyOffsetMs) && a.stage == b.stage &&
         Bits(a.stageAmount) == Bits(b.stageAmount) && Bits(a.transitionMs) == Bits(b.transitionMs) &&
         a.priority == b.priority && a.flags == b.flags;
}

// Expects CORRUPT naming OPRF, the column and the row (parse agrees).
void ExpectNamed(const std::vector<std::uint8_t>& b, std::uint32_t column, std::uint32_t row, const char* what) {
  ck::CheckError err;
  const snd_result r = Check(b, &err);
  SND_CHECK_MSG(r == SND_ERR_CORRUPT, "%s: result %d", what, static_cast<int>(r));
  SND_CHECK_MSG(err.chunk == kOPRF, "%s: chunk 0x%08x", what, err.chunk);
  SND_CHECK_MSG(err.column == column, "%s: column %u (expected %u)", what, err.column, column);
  SND_CHECK_MSG(err.row == row, "%s: row %u (expected %u)", what, err.row, row);
  SND_CHECK_MSG(ParseAndRead(b).result == r, "%s: parse disagrees", what);
}

void ExpectOk(const std::vector<std::uint8_t>& b, const char* what) {
  ck::CheckError err;
  const snd_result r = Check(b, &err);
  SND_CHECK_MSG(r == SND_OK, "%s: result %d (%s)", what, static_cast<int>(r), err.message);
  SND_CHECK_MSG(ParseAndRead(b).result == SND_OK, "%s: parse disagrees", what);
}

}  // namespace

// --- layout: the chunk and its columns as documented -------------------------------------------------

SND_TEST(IndepOprf, FormatDeclaresTheDocumentedChunkAndColumns) {
  SND_CHECK_EQ(bf::kFormatMajor, 2);
  SND_CHECK(bf::kFormatMinor >= 2);  // 2.2 added OPRF; 2.3 (D-246) added no chunk
  // OPRF is the last known chunk (appended after ALIS) and a table.
  SND_CHECK_EQ(bf::kChunks[ck::kKnownChunkCount - 1].fourcc, kOPRF);
  SND_CHECK_EQ(bf::kChunks[ck::kKnownChunkCount - 2].fourcc, bf::chunk::ALIS);
  SND_CHECK(bf::kChunks[ck::kKnownChunkCount - 1].kind == bf::ChunkKind::Table);
  SND_CHECK_EQ(ck::KnownColumnCount(kOPRF), 13u);
  SND_CHECK_EQ(static_cast<std::uint32_t>(bf::NameKind::OutputProfile), 8u);
  struct Expect {
    std::uint16_t id;
    bf::ColumnType type;
    bool required;
  };
  const Expect e[13] = {{kId, bf::ColumnType::U32, true},          {kKindMask, bf::ColumnType::U32, true},
                        {kTransportMask, bf::ColumnType::U32, false}, {kLayoutMask, bf::ColumnType::U32, false},
                        {kSnapshot, bf::ColumnType::U32, false},    {kSpatial, bf::ColumnType::U32, false},
                        {kLatency, bf::ColumnType::U32, false},     {kLatencyOffset, bf::ColumnType::F32, false},
                        {kStage, bf::ColumnType::U32, false},       {kStageAmount, bf::ColumnType::F32, false},
                        {kTransition, bf::ColumnType::F32, false},  {kPriority, bf::ColumnType::U32, false},
                        {kFlags, bf::ColumnType::U32, false}};
  for (const Expect& x : e) {
    const bf::ColumnInfo* info = ck::FindColumnInfo(kOPRF, x.id);
    SND_REQUIRE(info != nullptr);
    SND_CHECK(info->type == x.type);
    SND_CHECK_EQ(info->required != 0, x.required);
  }
  SND_CHECK(ck::FindColumnInfo(kOPRF, 13) == nullptr);
  // Typed defaults (§6): stageAmount 1, transitionMs -1, everything else 0.
  SND_CHECK_EQ(Bits(bc::OPRF_stageAmount::kDefault), 0x3F800000u);
  SND_CHECK_EQ(Bits(bc::OPRF_transitionMs::kDefault), 0xBF800000u);
  SND_CHECK_EQ(Bits(bc::OPRF_latencyOffsetMs::kDefault), 0u);
  SND_CHECK_EQ(bc::OPRF_transportMask::kDefault, 0u);
  SND_CHECK_EQ(bc::OPRF_priority::kDefault, 0u);
}

// --- valid chunks ------------------------------------------------------------------------------------

SND_TEST(IndepOprf, EveryColumnReadsBackBitExact) {
  std::vector<Row> rows = ValidRows(5);
  rows[1].latencyOffsetMs = -1000.0f;
  rows[1].stageAmount = 0.0f;
  rows[1].transitionMs = 10000.0f;
  rows[2].latencyOffsetMs = 1000.0f;
  rows[2].stageAmount = 1.0f;
  rows[2].transitionMs = 0.0f;
  rows[3].flags = 0xFFFFFFFFu;  // reserved: readers ignore, the checker does not reject
  rows[4].priority = 0xFFFFFFFFu;
  const std::vector<std::uint8_t> b = BankWithRows(rows);
  ExpectOk(b, "five valid rows");
  const Parsed p = ParseAndRead(b);
  SND_REQUIRE_EQ(p.result, SND_OK);
  SND_CHECK(p.present);
  SND_REQUIRE_EQ(p.rows, 5u);
  for (std::uint32_t r = 0; r < 5; ++r) SND_CHECK_MSG(SameRow(p.read[r], rows[r]), "row %u", r);
}

SND_TEST(IndepOprf, AbsentOptionalColumnsReadTheirDefaults) {
  // Only the two required columns.
  const std::vector<std::uint8_t> b =
      BankWith({U32Col(kId, {11u, 22u}), U32Col(kKindMask, {1u << SND_DEVICE_KIND_HDMI, 0xFFFFFFFFu})}, 2);
  ExpectOk(b, "required columns only");
  const Parsed p = ParseAndRead(b);
  SND_REQUIRE_EQ(p.rows, 2u);
  for (const Row& r : p.read) {
    SND_CHECK_EQ(r.transportMask, 0u);
    SND_CHECK_EQ(r.layoutMask, 0u);
    SND_CHECK_EQ(r.snapshot, 0u);
    SND_CHECK_EQ(r.spatial, 0u);
    SND_CHECK_EQ(r.latency, 0u);
    SND_CHECK_EQ(Bits(r.latencyOffsetMs), 0u);
    SND_CHECK_EQ(r.stage, 0u);
    SND_CHECK_EQ(Bits(r.stageAmount), 0x3F800000u);  // 1
    SND_CHECK_EQ(Bits(r.transitionMs), 0xBF800000u); // -1 = not authored
    SND_CHECK_EQ(r.priority, 0u);
    SND_CHECK_EQ(r.flags, 0u);
  }
  // Each optional column absent alone: the bank passes and that column reads its default.
  for (std::uint16_t c = kTransportMask; c <= kFlags; ++c) {
    std::vector<fixture::Column> cols = AllColumns(ValidRows(3));
    cols.erase(cols.begin() + c);
    const std::vector<std::uint8_t> bc2 = BankWith(cols, 3);
    ExpectOk(bc2, "one optional column absent");
    const Parsed q = ParseAndRead(bc2);
    SND_REQUIRE_EQ(q.rows, 3u);
    const Row& r = q.read[2];
    if (c == kStageAmount) {
      SND_CHECK_EQ(Bits(r.stageAmount), 0x3F800000u);
    } else if (c == kTransition) {
      SND_CHECK_EQ(Bits(r.transitionMs), 0xBF800000u);
    } else if (c == kLatencyOffset) {
      SND_CHECK_EQ(Bits(r.latencyOffsetMs), 0u);
    } else {
      const std::uint32_t got[13] = {r.id,       r.kindMask, r.transportMask, r.layoutMask, r.snapshot,
                                     r.spatial,  r.latency,  0u,              r.stage,      0u,
                                     0u,         r.priority, r.flags};
      SND_CHECK_MSG(got[c] == 0u, "column %u reads %u", c, got[c]);
    }
  }
}

SND_TEST(IndepOprf, RequiredColumnMissingIsCorrupt) {
  for (std::uint16_t c : {kId, kKindMask}) {
    std::vector<fixture::Column> cols = AllColumns(ValidRows(2));
    cols.erase(cols.begin() + c);
    ck::CheckError err;
    const std::vector<std::uint8_t> b = BankWith(cols, 2);
    SND_CHECK_EQ(Check(b, &err), SND_ERR_CORRUPT);
    SND_CHECK_EQ(err.chunk, kOPRF);
    SND_CHECK_EQ(ParseAndRead(b).result, SND_ERR_CORRUPT);
  }
  // Even with zero rows a required column must be present (§5: "必須列が無ければ破損").
  std::vector<fixture::Column> cols = AllColumns({});
  cols.erase(cols.begin() + kKindMask);
  SND_CHECK_EQ(Check(BankWith(cols, 0)), SND_ERR_CORRUPT);
}

SND_TEST(IndepOprf, UnknownExtraColumnsAreIgnored) {
  std::vector<Row> rows = ValidRows(3);
  std::vector<fixture::Column> cols = AllColumns(rows);
  cols.push_back(U32Col(13, {0xFFFFFFFFu, 0u, 7u}));          // a future column
  fixture::Column wide;                                          // of an element size the format does not know
  wide.id = 200;
  wide.elemBytes = 8;
  wide.data.assign(3 * 8, 0xEE);
  cols.push_back(wide);
  const std::vector<std::uint8_t> b = BankWith(cols, 3);
  ExpectOk(b, "unknown extra columns");
  const Parsed p = ParseAndRead(b);
  SND_REQUIRE_EQ(p.rows, 3u);
  for (std::uint32_t r = 0; r < 3; ++r) SND_CHECK(SameRow(p.read[r], rows[r]));
  // Columns in any order (§5 "列の並び順は任意").
  std::vector<fixture::Column> rev = AllColumns(rows);
  std::vector<fixture::Column> reversed(rev.rbegin(), rev.rend());
  const std::vector<std::uint8_t> b2 = BankWith(reversed, 3);
  ExpectOk(b2, "columns reversed");
  const Parsed q = ParseAndRead(b2);
  SND_REQUIRE_EQ(q.rows, 3u);
  for (std::uint32_t r = 0; r < 3; ++r) SND_CHECK(SameRow(q.read[r], rows[r]));
}

SND_TEST(IndepOprf, WrongElementSizeOrRepeatedColumnIsCorrupt) {
  // §5: elemBytes must match the type (U32 / F32 = 4).
  for (std::uint16_t c = 0; c <= kFlags; ++c) {
    for (std::uint16_t elem : {std::uint16_t{1}, std::uint16_t{2}, std::uint16_t{8}, std::uint16_t{0}}) {
      std::vector<fixture::Column> cols = AllColumns(ValidRows(2));
      cols[c].elemBytes = elem;
      cols[c].data.assign(static_cast<std::size_t>(elem) * 2u, 0);
      ck::CheckError err;
      const std::vector<std::uint8_t> b = BankWith(cols, 2);
      SND_CHECK_MSG(Check(b, &err) == SND_ERR_CORRUPT, "column %u elemBytes %u accepted", c, elem);
      SND_CHECK_EQ(err.chunk, kOPRF);
      SND_CHECK_EQ(ParseAndRead(b).result, SND_ERR_CORRUPT);
    }
  }
  // A column id given twice (§5 "同じ列 ID が 2 回出たら破損").
  for (std::uint16_t c = 0; c <= kFlags; ++c) {
    std::vector<fixture::Column> cols = AllColumns(ValidRows(2));
    cols.push_back(cols[c]);
    SND_CHECK_MSG(Check(BankWith(cols, 2)) == SND_ERR_CORRUPT, "column %u twice accepted", c);
  }
  // A column array shorter than rowCount runs past the chunk or into the next column: never OK
  // with the declared row count larger than the data (last column, nothing after it).
  {
    fixture::Bank bank;
    std::vector<fixture::Column> cols = AllColumns(ValidRows(2));
    bank.Table(kOPRF, 0x40000000u, cols);
    SND_CHECK_EQ(Check(bank.Build()), SND_ERR_CORRUPT);
  }
}

SND_TEST(IndepOprf, RowCounts0And64PassAnd65IsCorrupt) {
  {
    const std::vector<std::uint8_t> b = BankWithRows({});
    ExpectOk(b, "0 rows");
    const Parsed p = ParseAndRead(b);
    SND_CHECK_EQ(p.rows, 0u);
  }
  {
    const std::vector<std::uint8_t> b = BankWithRows(ValidRows(64));
    ExpectOk(b, "64 rows");
    SND_CHECK_EQ(ParseAndRead(b).rows, 64u);
  }
  for (std::uint32_t n : {65u, 66u, 1000u}) {
    ck::CheckError err;
    const std::vector<std::uint8_t> b = BankWithRows(ValidRows(n));
    SND_CHECK_MSG(Check(b, &err) == SND_ERR_CORRUPT, "%u rows accepted", n);
    SND_CHECK_EQ(err.chunk, kOPRF);
    SND_CHECK_EQ(ParseAndRead(b).result, SND_ERR_CORRUPT);
  }
  // A bank without OPRF has no profile rows.
  fixture::Bank none;
  none.Table(bf::chunk::ALIS, 0, {U32Col(0, {}), U32Col(1, {})});
  const Parsed p = ParseAndRead(none.Build());
  SND_CHECK_EQ(p.result, SND_OK);
  SND_CHECK(!p.present);
  SND_CHECK_EQ(p.rows, 0u);
}

SND_TEST(IndepOprf, KindMaskZeroIsCorruptAndNamed) {
  for (std::uint32_t at : {0u, 1u, 63u}) {
    std::vector<Row> rows = ValidRows(64);
    rows[at].kindMask = 0;
    ExpectNamed(BankWithRows(rows), kKindMask, at, "kindMask 0");
  }
}

SND_TEST(IndepOprf, DuplicateIdIsCorruptAndNamed) {
  struct Pair {
    std::uint32_t a, b;
  };
  for (const Pair pr : {Pair{0, 1}, Pair{0, 63}, Pair{30, 31}, Pair{5, 40}}) {
    std::vector<Row> rows = ValidRows(64);
    rows[pr.b].id = rows[pr.a].id;
    ck::CheckError err;
    const std::vector<std::uint8_t> b = BankWithRows(rows);
    SND_CHECK_EQ(Check(b, &err), SND_ERR_CORRUPT);
    SND_CHECK_EQ(err.chunk, kOPRF);
    SND_CHECK_EQ(err.column, static_cast<std::uint32_t>(kId));
    // The spec names "the row"; either of the two rows of the pair names the duplicate.
    SND_CHECK_MSG(err.row == pr.a || err.row == pr.b, "row %u for duplicate (%u, %u)", err.row, pr.a, pr.b);
    SND_CHECK_EQ(ParseAndRead(b).result, SND_ERR_CORRUPT);
  }
  // id 0 is an ordinary value (only duplicates are rejected), and so is 0xFFFFFFFF.
  std::vector<Row> rows = ValidRows(3);
  rows[0].id = 0;
  rows[1].id = 0xFFFFFFFFu;
  ExpectOk(BankWithRows(rows), "ids 0 and 0xFFFFFFFF");
}

SND_TEST(IndepOprf, UnknownMaskBitsAndEnumValuesAreAccepted) {
  std::vector<Row> rows = ValidRows(4);
  rows[0].kindMask = 0xFFFFFFFFu;
  rows[0].transportMask = 0xFFFFFFFFu;
  rows[0].layoutMask = 0xFFFFFFFFu;
  rows[1].kindMask = 0x80000000u;  // only a bit no kind has
  rows[1].transportMask = 1u << 31;
  rows[1].layoutMask = 1u << 7;
  rows[2].spatial = 0xFFFFFFFFu;
  rows[2].latency = 0xFFFFFFFFu;
  rows[2].stage = 0xFFFFFFFFu;
  rows[3].spatial = SND_SPATIAL_MODE_BINAURAL + 1u;
  rows[3].latency = SND_LATENCY_POLICY_OFFSET_ONLY + 1u;
  rows[3].stage = SND_OUTPUT_STAGE_TELEVISION + 1u;
  rows[3].snapshot = 0xFFFFFFFFu;  // an id: no row check
  const std::vector<std::uint8_t> b = BankWithRows(rows);
  ExpectOk(b, "unknown bits and values");
  const Parsed p = ParseAndRead(b);
  SND_REQUIRE_EQ(p.rows, 4u);
  for (std::uint32_t r = 0; r < 4; ++r) SND_CHECK(SameRow(p.read[r], rows[r]));
}

// --- float columns -----------------------------------------------------------------------------------

namespace {
struct FloatCase {
  std::uint32_t bits;
  bool ok;
};
void RunFloatCases(std::uint16_t column, const std::vector<FloatCase>& cases) {
  for (const FloatCase& fc : cases) {
    for (std::uint32_t at : {0u, 2u}) {
      std::vector<Row> rows = ValidRows(3);
      float* field = column == kLatencyOffset ? &rows[at].latencyOffsetMs
                     : column == kStageAmount ? &rows[at].stageAmount
                                              : &rows[at].transitionMs;
      *field = F(fc.bits);
      const std::vector<std::uint8_t> b = BankWithRows(rows);
      if (fc.ok) {
        ck::CheckError err;
        const snd_result r = Check(b, &err);
        SND_CHECK_MSG(r == SND_OK, "column %u bits 0x%08x row %u rejected: %s", column, fc.bits, at, err.message);
        const Parsed p = ParseAndRead(b);
        SND_CHECK_EQ(p.result, SND_OK);
        if (p.rows == 3u) SND_CHECK(SameRow(p.read[at], rows[at]));
      } else {
        char what[64];
        std::snprintf(what, sizeof(what), "column %u bits 0x%08x", column, fc.bits);
        ExpectNamed(b, column, at, what);
      }
    }
  }
}
// Shared by every float column: NaN payloads of both signs, quiet and signalling, and infinities.
std::vector<FloatCase> NonFinite() {
  return {{0x7FC00000u, false}, {0xFFC00000u, false}, {0x7F800001u, false}, {0xFF800001u, false},
          {0x7FC12345u, false}, {0x7FFFFFFFu, false}, {0xFFFFFFFFu, false}, {0x7FA00000u, false},
          {0x7F800000u, false}, {0xFF800000u, false}};
}
}  // namespace

SND_TEST(IndepOprf, LatencyOffsetRangeIsMinus1000To1000Inclusive) {
  std::vector<FloatCase> c = {
      {0x00000000u, true},  {0x80000000u, true},  // ±0
      {0x00000001u, true},  {0x80000001u, true},  // ±smallest subnormal
      {0x007FFFFFu, true},  {0x807FFFFFu, true},  // ±largest subnormal
      {0x447A0000u, true},  {0xC47A0000u, true},  // ±1000
      {0x447A0001u, false}, {0xC47A0001u, false}, // the next float beyond ±1000
      {0x447A4000u, false},                        // 1001
      {0x7F7FFFFFu, false}, {0xFF7FFFFFu, false}, // ±FLT_MAX
  };
  for (const FloatCase& n : NonFinite()) c.push_back(n);
  RunFloatCases(kLatencyOffset, c);
}

SND_TEST(IndepOprf, StageAmountRangeIs0To1Inclusive) {
  std::vector<FloatCase> c = {
      {0x00000000u, true},  // 0
      {0x80000000u, true},  // -0 == 0: inside [0, 1]
      {0x00000001u, true},  {0x007FFFFFu, true},  // subnormals
      {0x3F800000u, true},  {0x3F7FFFFFu, true},  // 1 and the float below
      {0x3F800001u, false},                        // the next float above 1
      {0x80000001u, false}, {0x807FFFFFu, false}, // negative subnormals: below 0
      {0xBF800000u, false},                        // -1 (a "not authored" sentinel is not allowed here)
      {0x40000000u, false},
  };
  for (const FloatCase& n : NonFinite()) c.push_back(n);
  RunFloatCases(kStageAmount, c);
}

SND_TEST(IndepOprf, TransitionIsFiniteAndAtMost10000) {
  std::vector<FloatCase> c = {
      {0x00000000u, true},  {0x80000000u, true},  // ±0
      {0x00000001u, true},  {0x80000001u, true},  // subnormals (a negative one = not authored)
      {0xBF800000u, true},                         // -1, the default
      {0xFF7FFFFFu, true},                         // -FLT_MAX: finite and < 0 = not authored
      {0xC61C4000u, true},                         // -10000
      {0x461C4000u, true},                         // 10000
      {0x461C3FFFu, true},                         // just below 10000
      {0x461C4001u, false},                        // the next float above 10000
      {0x7F7FFFFFu, false},                        // FLT_MAX
  };
  for (const FloatCase& n : NonFinite()) c.push_back(n);
  RunFloatCases(kTransition, c);
}

SND_TEST(IndepOprf, FirstViolationIsNamedWhenSeveralRowsAreBad) {
  // Each rule on its own row: whatever the order the checker uses, the reported (column, row)
  // must be one of the violations, never a valid cell.
  std::vector<Row> rows = ValidRows(8);
  rows[2].kindMask = 0;
  rows[5].stageAmount = F(0x7FC00000u);
  rows[7].transitionMs = F(0x7F800000u);
  ck::CheckError err;
  SND_CHECK_EQ(Check(BankWithRows(rows), &err), SND_ERR_CORRUPT);
  SND_CHECK_EQ(err.chunk, kOPRF);
  const bool named = (err.column == kKindMask && err.row == 2) || (err.column == kStageAmount && err.row == 5) ||
                     (err.column == kTransition && err.row == 7);
  SND_CHECK_MSG(named, "named column %u row %u", err.column, err.row);
}

// --- chunk-level -------------------------------------------------------------------------------------

SND_TEST(IndepOprf, UnknownChunkVersionIsIgnoredEvenWithInvalidRows) {
  // D-233: "OPRF は任意のチャンク（知らない版のものは無視）"; §7: an optional chunk of an unknown version
  // is ignored.
  std::vector<Row> rows = ValidRows(70);  // too many rows ...
  rows[3].kindMask = 0;                   // ... and a zero mask: none of it is read
  fixture::Bank bank;
  fixture::Chunk& c = bank.Table(kOPRF, 70, AllColumns(rows));
  c.version = 2;
  const std::vector<std::uint8_t> b = bank.Build();
  ExpectOk(b, "OPRF version 2");
  const Parsed p = ParseAndRead(b);
  SND_CHECK_EQ(p.rows, 0u);
}

SND_TEST(IndepOprf, TwoOprfChunksAreCorrupt) {
  fixture::Bank bank;
  bank.Table(kOPRF, 1, AllColumns(ValidRows(1)));
  bank.Table(kOPRF, 1, AllColumns(ValidRows(1)));
  SND_CHECK_EQ(Check(bank.Build()), SND_ERR_CORRUPT);
}

SND_TEST(IndepOprf, OprfAlongsideOtherChunksAndBeforeThem) {
  // The rich fixture bank plus an OPRF at the end of the chunk table and, separately, at its start
  // (§2: chunk order in the file is free).
  for (bool first : {false, true}) {
    fixture::Bank bank = fixture::RichBank();
    for (std::size_t i = 0; i < bank.chunks.size(); ++i) {  // the shared fixture may carry its own OPRF
      if (bank.chunks[i].fourcc == kOPRF) bank.chunks.erase(bank.chunks.begin() + static_cast<std::ptrdiff_t>(i--));
    }
    fixture::Chunk c;
    c.fourcc = kOPRF;
    c.table = true;
    c.flags = bf::kChunkTable;
    c.rows = 4;
    c.columns = AllColumns(ValidRows(4));
    if (first) {
      bank.chunks.insert(bank.chunks.begin(), c);
    } else {
      bank.chunks.push_back(c);
    }
    const std::vector<std::uint8_t> b = bank.Build();
    ExpectOk(b, first ? "OPRF first" : "OPRF last");
    SND_CHECK_EQ(ParseAndRead(b).rows, 4u);
  }
}

// --- robustness (run under ASan / UBSan) -------------------------------------------------------------

SND_TEST(IndepOprf, TruncationsAndBitFlipsNeverCrashAndAreRejected) {
  const std::vector<std::uint8_t> b = BankWithRows(ValidRows(64));
  std::size_t accepted = 0, disagree = 0;
  for (std::size_t len = 0; len < b.size(); ++len) {
    const std::vector<std::uint8_t> t(b.begin(), b.begin() + static_cast<std::ptrdiff_t>(len));
    const snd_result r = Check(t);
    if (r == SND_OK) ++accepted;
    if (r != ParseAndRead(t).result) ++disagree;
  }
  SND_CHECK_EQ(accepted, 0u);
  SND_CHECK_EQ(disagree, 0u);
  accepted = disagree = 0;
  for (std::size_t i = 0; i < b.size(); ++i) {
    std::vector<std::uint8_t> m = b;
    m[i] ^= static_cast<std::uint8_t>(1u << (i % 8));
    const snd_result r = Check(m);
    if (r == SND_OK) ++accepted;
    if (r != ParseAndRead(m).result) ++disagree;
  }
  SND_CHECK_EQ(accepted, 0u);  // both checksums cover every byte
  SND_CHECK_EQ(disagree, 0u);
}

SND_TEST(IndepOprf, ResignedMutationsOfTheChunkNeverCrash) {
  // Mutate the OPRF chunk bytes (table header, column directory, data), re-sign the bank, and walk
  // every column through the view whenever it parses. Outcome is OK or CORRUPT, never anything else,
  // and an accepted bank satisfies every §8 OPRF rule as read back.
  const std::vector<std::uint8_t> base = BankWithRows(ValidRows(64));
  std::uint64_t chunkTable;
  std::memcpy(&chunkTable, base.data() + 72, 8);
  std::uint64_t chunkOff, chunkBytes;
  std::memcpy(&chunkOff, base.data() + chunkTable + 16, 8);
  std::memcpy(&chunkBytes, base.data() + chunkTable + 24, 8);
  testsupport::Rng rng(0x0F0F2202u);
  std::size_t ok = 0, corrupt = 0, other = 0, ruleBroken = 0;
  const std::uint32_t specials[] = {0u, 1u, 63u, 64u, 65u, 0x7FFFFFFFu, 0x80000000u, 0xFFFFFFFFu,
                                    0x7FC00000u, 0x7F800000u, 0x447A0001u, 0x3F800001u, 0x461C4001u, 13u, 16u};
  for (int iter = 0; iter < 20000; ++iter) {
    std::vector<std::uint8_t> m = base;
    const int edits = 1 + static_cast<int>(rng.Below(3));
    for (int e = 0; e < edits; ++e) {
      // Bias towards the header and the column directory (first 16 + 13 * 16 bytes).
      const std::uint64_t span = rng.Below(4) == 0 ? chunkBytes : 16u + 13u * 16u;
      const std::uint64_t at = chunkOff + (rng.Below(static_cast<std::uint32_t>(span)) & ~std::uint64_t{3});
      if (at + 4 > m.size()) continue;
      const std::uint32_t v = rng.Below(2) == 0 ? specials[rng.Below(sizeof(specials) / sizeof(specials[0]))]
                                                : static_cast<std::uint32_t>(rng.Next());
      std::memcpy(m.data() + at, &v, 4);
    }
    fixture::Bank::Rehash(m);
    const snd_result r = Check(m);
    const Parsed p = ParseAndRead(m);
    if (p.result != r) ++other;
    if (r == SND_OK) {
      ++ok;
      bool broken = p.rows > 64;
      for (std::uint32_t i = 0; i < p.rows && i < p.read.size(); ++i) {
        const Row& x = p.read[i];
        broken = broken || x.kindMask == 0 || !(x.latencyOffsetMs >= -1000.0f && x.latencyOffsetMs <= 1000.0f) ||
                 !(x.stageAmount >= 0.0f && x.stageAmount <= 1.0f) ||
                 !(x.transitionMs <= 10000.0f && x.transitionMs >= -std::numeric_limits<float>::max());
        for (std::uint32_t j = 0; j < i; ++j) broken = broken || p.read[j].id == x.id;
      }
      if (broken) ++ruleBroken;
    } else if (r == SND_ERR_CORRUPT) {
      ++corrupt;
    } else {
      ++other;
    }
  }
  SND_CHECK_EQ(other, 0u);
  SND_CHECK_EQ(ruleBroken, 0u);
  SND_CHECK(ok > 0u);
  SND_CHECK(corrupt > 0u);
}


SND_TEST(IndepOprf, A21BankLoadsWithNoProfileRows) {
  // bank-format.md §7: a 2.1 bank (formatMinor 1, no OPRF) is read by the 2.2 runtime and has no rows;
  // an older minor carrying an OPRF is read too (only the major is checked).
  fixture::Bank old = fixture::RichBank();
  for (std::size_t i = 0; i < old.chunks.size(); ++i) {
    if (old.chunks[i].fourcc == kOPRF) old.chunks.erase(old.chunks.begin() + static_cast<std::ptrdiff_t>(i--));
  }
  old.formatMinor = 1;
  const Parsed p = ParseAndRead(old.Build());
  SND_CHECK_EQ(p.result, SND_OK);
  SND_CHECK(!p.present);
  SND_CHECK_EQ(p.rows, 0u);
  fixture::Bank b;
  b.formatMinor = 0;
  b.Table(kOPRF, 2, AllColumns(ValidRows(2)));
  const Parsed q = ParseAndRead(b.Build());
  SND_CHECK_EQ(q.result, SND_OK);
  SND_CHECK_EQ(q.rows, 2u);
  // A newer minor (2.9) is read as well (§3 "ランタイムより新しくても読める").
  b.formatMinor = 9;
  SND_CHECK_EQ(ParseAndRead(b.Build()).rows, 2u);
}

SND_TEST(IndepOprf, ASingleRowIsCheckedToo) {
  // §8 rule 5 applies to every row, also when the chunk has only one.
  std::vector<Row> one = ValidRows(1);
  one[0].kindMask = 0;
  ExpectNamed(BankWithRows(one), kKindMask, 0, "single row, kindMask 0");
  one = ValidRows(1);
  one[0].stageAmount = F(0x7FC00000u);
  ExpectNamed(BankWithRows(one), kStageAmount, 0, "single row, NaN amount");
  one = ValidRows(1);
  one[0].latencyOffsetMs = F(0x447A0001u);
  ExpectNamed(BankWithRows(one), kLatencyOffset, 0, "single row, offset beyond 1000");
  one = ValidRows(1);
  one[0].transitionMs = F(0x461C4001u);
  ExpectNamed(BankWithRows(one), kTransition, 0, "single row, transition beyond 10000");
}

// The ranges are real-number ranges (bank-format.md §6 OPRF, §8.5): a negative subnormal is below 0, -0 is
// 0. The verdict and the bits read back must not depend on the calling thread's FTZ/DAZ (MXCSR bits 15 and
// 6; the loading job workers run with them on). transitionMs below 0 is "not authored", a valid cell.
SND_TEST(IndepOprf, NegativeSubnormalsAndMinusZeroDoNotDependOnDaz) {
  struct Case {
    std::uint16_t column;
    std::uint32_t bits;
    bool ok;
  };
  const Case cases[] = {
      {kStageAmount, 0x80000001u, false}, {kStageAmount, 0x807FFFFFu, false}, {kStageAmount, 0x80000000u, true},
      {kStageAmount, 0x00000001u, true},  {kStageAmount, 0x007FFFFFu, true},
      {kTransition, 0x80000001u, true},   {kTransition, 0x807FFFFFu, true},   {kTransition, 0x80000000u, true},
      {kTransition, 0x00000001u, true},
      {kLatencyOffset, 0x80000001u, true}, {kLatencyOffset, 0x807FFFFFu, true}, {kLatencyOffset, 0x80000000u, true},
  };
  for (int daz = 0; daz < 2; ++daz) {
#if defined(INDEP_HAVE_MXCSR)
    const unsigned saved = _mm_getcsr();
    if (daz != 0) {
      _mm_setcsr(saved | 0x8040u);
      volatile float sub = F(0x80000001u);
      const bool on = sub == 0.0f;
      SND_CHECK_MSG(on, "DAZ is not on");
      if (!on) {
        _mm_setcsr(saved);
        return;
      }
    }
#else
    if (daz != 0) {
      snd::test::Note("no MXCSR on this CPU: the DAZ half is not run");
      break;
    }
#endif
    for (const Case& c : cases) {
      std::vector<Row> rows = ValidRows(2);
      float* field = c.column == kLatencyOffset ? &rows[1].latencyOffsetMs
                     : c.column == kStageAmount ? &rows[1].stageAmount
                                                : &rows[1].transitionMs;
      *field = F(c.bits);
      const std::vector<std::uint8_t> b = BankWithRows(rows);
      char what[96];
      std::snprintf(what, sizeof(what), "column %u bits 0x%08x DAZ %s", c.column, c.bits, daz != 0 ? "on" : "off");
      if (c.ok) {
        ck::CheckError err;
        SND_CHECK_MSG(Check(b, &err) == SND_OK, "%s rejected: %s", what, err.message);
        const Parsed p = ParseAndRead(b);
        SND_CHECK_MSG(p.result == SND_OK && p.rows == 2u, "%s: parse %d", what, static_cast<int>(p.result));
        if (p.rows == 2u) {
          const Row& x = p.read[1];
          const float got = c.column == kLatencyOffset ? x.latencyOffsetMs : c.column == kStageAmount ? x.stageAmount
                                                                                                        : x.transitionMs;
          SND_CHECK_MSG(Bits(got) == c.bits, "%s read back as 0x%08x", what, Bits(got));  // the cell is not rewritten
        }
      } else {
        ExpectNamed(b, c.column, 1, what);
      }
    }
#if defined(INDEP_HAVE_MXCSR)
    _mm_setcsr(saved);
#endif
  }
}
