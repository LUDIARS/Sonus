// 1.4 stage 2 (D-250): the build reports how much of each bank is recorded waveform data and
// how much is computable (synth parameters and Patch programs).
#include <cstdint>
#include <span>
#include <vector>

#include "mini_project.hpp"
#include "snd/buildtool/build.hpp"
#include "snd/test/test.hpp"

namespace bt = snd::buildtool;
using mini::Project;

namespace {
const bt::BuiltBank* Find(const bt::BuildResult& r, const char* name) {
  for (const auto& b : r.banks)
    if (b.name == name) return &b;
  return nullptr;
}
}  // namespace

SND_TEST(BuildtoolDataSize, BanksReportWaveformAndSynthBytes) {
  Project p("datasize");
  p.Minimal();  // bank Main: asset "a" (480 mono frames), event E
  p.Add("banks/Synth.json", "bank", "Synth");
  p.Add("events/S.json", "event", "S",
        "\"bank\": \"Synth\", \"tracks\": [{\"clips\": [{\"synth\": {\"kind\": \"oscillator\", \"waveform\": \"saw\", "
        "\"frequencyHz\": 110}}, {\"synth\": {\"kind\": \"patch\", \"output\": \"out\", \"nodes\": ["
        "{\"id\": \"n\", \"op\": \"whiteNoise\"}, {\"id\": \"c\", \"op\": \"comb\", \"inputs\": [\"n\"], \"args\": [220, 0.9, 0.5]},"
        "{\"id\": \"out\", \"op\": \"output\", \"inputs\": [\"c\"]}]}}]}]");
  bt::Diagnostics d;
  bt::BuildResult r;
  const bool built = p.Build(&d, &r);
  SND_CHECK_MSG(built, "%s", mini::Dump(d).c_str());
  SND_REQUIRE(built);
  const auto* main = Find(r, "Main");
  const auto* synth = Find(r, "Synth");
  SND_REQUIRE(main && synth);
  // Main: the recorded asset, no synths.
  SND_CHECK_EQ(main->data.assets, 1u);
  SND_CHECK_EQ(main->data.synths, 0u);
  SND_CHECK(main->data.waveformBytes >= 480u * 2u);  // at least the 16-bit frames
  SND_CHECK_EQ(main->data.synthBytes, 0u);
  // Synth: two synth rows and the Patch program, no waveform data.
  SND_CHECK_EQ(synth->data.assets, 0u);
  SND_CHECK_EQ(synth->data.synths, 2u);
  SND_CHECK_EQ(synth->data.waveformBytes, 0u);
  SND_CHECK(synth->data.synthBytes > 0u);
  for (const auto* b : {main, synth})
    SND_CHECK_EQ(b->data.waveformBytes + b->data.synthBytes + b->data.otherBytes, b->bytes);
}

SND_TEST(BuildtoolDataSize, MeasureRefusesWhatIsNotABank) {
  bt::BankDataSize size;
  std::vector<std::uint8_t> junk(256, 0x5a);
  SND_CHECK(!bt::MeasureBankData(junk, &size));
  SND_CHECK(!bt::MeasureBankData({}, &size));
  SND_CHECK(!bt::MeasureBankData(std::span(junk).first(16), &size));
  // A real bank cut short: its chunk table or a chunk lies outside the bytes.
  Project p("datasize-cut");
  p.Minimal();
  std::vector<bt::OutputFile> out;
  auto o = p.Options();
  o.memoryOutput = &out;
  bt::Diagnostics d;
  bt::BuildResult r;
  SND_REQUIRE(bt::Build(o, d, &r));
  SND_REQUIRE(!out.empty());
  const auto& bank = out.front().bytes;
  SND_CHECK(bt::MeasureBankData(bank, &size));
  SND_CHECK(!bt::MeasureBankData(std::span(bank).first(bank.size() - 64), &size));
  SND_CHECK(!bt::MeasureBankData(std::span(bank).first(128), &size));
}
