// Domain: score music. Bit coder of the score data: adaptive binary arithmetic coding with
// context mixing. The encoder and the decoder run the same predictor over the same bytes.
//
// Integer arithmetic only, so data built on one machine decodes on every other. Speed does
// not matter (at most a few hundred kilobytes are coded, at load time); size does: a song has to fit
// in 10 KB. Every byte is coded as 8 binary decisions. Each decision is predicted by kInputs
// adaptive models, each seeing the bits so far under another context (the field, the previous
// values of the same field, the place in the bar, a repeat of earlier music ...), and the
// predictions are combined by a small online-trained mixer per field.
#ifndef SND_MUSIC_SCORE_CODER_HPP
#define SND_MUSIC_SCORE_CODER_HPP

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace snd::music::score {

// What a byte means; selects the contexts and the mixer weights.
enum class Field : std::uint8_t {
  Header = 0, Text, Delta, DeltaHigh, Key, Velocity, Length, LengthHigh, ControlKind, ControlValue, ControlHigh, kCount
};

class Predictor {
 public:
  static constexpr std::uint32_t kContexts = 8;
  static constexpr std::uint32_t kInputs = kContexts + 1u;  // + the repeat model
  static constexpr std::uint32_t kTableBits = 15;
  static constexpr std::uint32_t kHistory = 1u << 16;
  static constexpr std::uint32_t kRepeatSlots = 1u << 12;
  static constexpr std::uint32_t kFields = static_cast<std::uint32_t>(Field::kCount);

  void Reset() noexcept {
    for (auto& t : table_) {
      for (std::uint32_t& c : t) c = kFresh;
    }
    for (std::uint32_t& c : repeat_) c = kFresh;
    for (auto& f : weights_) {
      for (std::int32_t& w : f) w = (1 << 16) * 3 / 10;
    }
    std::memset(history_, 0, sizeof history_);
    std::memset(heads_, 0, sizeof heads_);
    std::memset(last_, 0, sizeof last_);
    size_ = 0;
    match_ = 0;
    matchLength_ = 0;
    InitStretch();
  }

  // Before each byte. `aux`: extra knowledge both sides have (the place in the bar).
  void Begin(Field field, std::uint32_t aux) noexcept {
    field_ = static_cast<std::uint32_t>(field);
    partial_ = 1;
    const std::uint32_t f = field_ + 1u;
    const std::uint32_t a = last_[field_][0], b = last_[field_][1], c = last_[field_][2];
    const std::uint32_t h1 = Past(1), h2 = Past(2), h3 = Past(3), h4 = Past(4);
    base_[0] = Hash(f, 0, 0, 0);
    base_[1] = Hash(f, 1, a, 0);
    base_[2] = Hash(f, 2, a | (b << 8), 0);
    base_[3] = Hash(f, 3, a | (b << 8) | (c << 16), 0);
    base_[4] = Hash(f, 4, h1 | (h2 << 8), 0);
    base_[5] = Hash(f, 5, h1 | (h2 << 8) | (h3 << 16) | (h4 << 24), 0);
    base_[6] = Hash(f, 6, aux, 0);
    base_[7] = Hash(f, 7, aux, a | (h1 << 8));
    expected_ = matchLength_ > 0u ? 0x100u | history_[match_ & (kHistory - 1u)] : 0u;
  }

  // Probability of a 1 in 16 bits, never 0 or 65536.
  std::uint32_t P() noexcept {
    std::int64_t sum = 0;
    for (std::uint32_t i = 0; i < kContexts; ++i) {
      cell_[i] = &table_[i][(base_[i] + partial_ * 0x9E3779B1u) >> (32u - kTableBits)];
      input_[i] = Input(*cell_[i]);
    }
    cell_[kContexts] = nullptr;
    input_[kContexts] = 0;
    if (expected_ != 0u) {
      const std::uint32_t bitsDone = BitsDone();
      if ((expected_ >> (8u - bitsDone)) == partial_) {
        const std::uint32_t bit = (expected_ >> (7u - bitsDone)) & 1u;
        const std::uint32_t len = matchLength_ < 31u ? matchLength_ : 31u;
        expectedBit_ = bit;
        cell_[kContexts] = &repeat_[len * kFields + field_];  // P(the repeat goes on)
        const std::int32_t in = Input(*cell_[kContexts]);
        input_[kContexts] = bit != 0u ? in : -in;
      }
    }
    for (std::uint32_t i = 0; i < kInputs; ++i) sum += std::int64_t{input_[i]} * weights_[field_][i];
    mixed_ = Squash(static_cast<std::int32_t>(sum >> 16));
    std::uint32_t p = static_cast<std::uint32_t>(mixed_) << 4;
    if (p < 48u) p = 48u;
    if (p > 65488u) p = 65488u;
    return p;
  }

  void Update(std::uint32_t bit) noexcept {
    const std::int32_t error = (static_cast<std::int32_t>(bit) << 12) - mixed_;
    for (std::uint32_t i = 0; i < kInputs; ++i) {
      weights_[field_][i] += (input_[i] * error * kRate + (1 << 15)) >> 16;
      if (cell_[i] != nullptr) Learn(cell_[i], i == kContexts ? (bit == expectedBit_ ? 1u : 0u) : bit);
    }
    partial_ = (partial_ << 1) | bit;
  }

  void End() noexcept {
    const std::uint32_t byte = partial_ & 0xFFu;
    last_[field_][2] = last_[field_][1];
    last_[field_][1] = last_[field_][0];
    last_[field_][0] = static_cast<std::uint8_t>(byte);
    if (matchLength_ > 0u && history_[match_ & (kHistory - 1u)] == byte) {
      ++match_;
      if (matchLength_ < 0xFFFFu) ++matchLength_;
    } else {
      matchLength_ = 0;
    }
    history_[size_ & (kHistory - 1u)] = static_cast<std::uint8_t>(byte);
    ++size_;
    if (size_ >= kRepeatMin) {
      std::uint32_t h = 0;
      for (std::uint32_t i = 1; i <= kRepeatMin; ++i) h = (h + Past(i) + 1u) * 0x2F0B4C47u;
      std::uint32_t& head = heads_[h >> 20];
      if (matchLength_ == 0u && head != 0u) {
        match_ = head;
        std::uint32_t n = 0;
        while (n < 31u && n < head && Past(n + 1u) == history_[(head - 1u - n) & (kHistory - 1u)]) ++n;
        matchLength_ = n;
      }
      head = size_;
    }
  }

 private:
  static constexpr std::uint32_t kRepeatMin = 5;
  static constexpr std::uint32_t kFresh = 1u << 31;  // probability 1/2 in the high 22 bits, count 0
  static constexpr std::uint32_t kCountLimit = 60;
  static constexpr std::int32_t kRate = 14;

  static std::uint32_t Hash(std::uint32_t f, std::uint32_t n, std::uint32_t a, std::uint32_t b) noexcept {
    std::uint32_t h = (f * 16u + n) * 0x9E3779B1u;
    h = (h ^ a) * 0x85EBCA6Bu;
    h ^= h >> 15;
    h = (h ^ b) * 0xC2B2AE35u;
    return h ^ (h >> 13);
  }
  std::uint32_t Past(std::uint32_t n) const noexcept {
    return size_ >= n ? history_[(size_ - n) & (kHistory - 1u)] : 0u;
  }
  std::uint32_t BitsDone() const noexcept {
    std::uint32_t n = 0;
    while ((partial_ >> (n + 1u)) != 0u) ++n;
    return n;
  }
  // Counts seen so far say how far to trust a cell: a fresh one says nothing.
  std::int32_t Input(std::uint32_t cell) const noexcept {
    static constexpr std::int32_t kTrust[8] = {0, 14, 20, 24, 27, 29, 31, 32};
    const std::uint32_t n = cell & 1023u;
    return stretch_[cell >> 20] * kTrust[n < 7u ? n : 7u] / 24;
  }
  static void Learn(std::uint32_t* cell, std::uint32_t bit) noexcept {
    const std::uint32_t n = *cell & 1023u;
    const std::int32_t p = static_cast<std::int32_t>(*cell >> 10);  // 22 bits
    const std::int32_t target = bit != 0u ? (1 << 22) - 1 : 0;
    const std::int32_t step = (target - p) * 2 / static_cast<std::int32_t>(2u * n + 3u);
    *cell = (static_cast<std::uint32_t>(p + step) << 10) | (n < kCountLimit ? n + 1u : n);
  }
  // 4096 / (1 + exp(-x / 256)), interpolated from 33 points.
  static std::int32_t Squash(std::int32_t x) noexcept {
    static constexpr std::int32_t kT[33] = {1,    2,    3,    6,    10,   16,   27,   45,   73,   120,  194,
                                            310,  488,  747,  1101, 1546, 2047, 2549, 2994, 3348, 3607, 3785,
                                            3901, 3975, 4024, 4050, 4068, 4079, 4085, 4089, 4092, 4093, 4094};
    if (x > 2047) return 4095;
    if (x < -2047) return 1;
    const std::int32_t w = x & 127;
    const std::int32_t i = (x >> 7) + 16;
    return (kT[i] * (128 - w) + kT[i + 1] * w + 64) >> 7;
  }
  void InitStretch() noexcept {  // the inverse of Squash
    std::int32_t next = 0;
    for (std::int32_t x = -2047; x <= 2047; ++x) {
      const std::int32_t v = Squash(x);
      while (next <= v) stretch_[next++] = static_cast<std::int16_t>(x);
    }
    while (next < 4096) stretch_[next++] = 2047;
  }

  std::uint32_t table_[kContexts][1u << kTableBits];
  std::uint32_t repeat_[32u * kFields];
  std::int32_t weights_[kFields][kInputs];
  std::int16_t stretch_[4096];
  std::uint8_t history_[kHistory];
  std::uint32_t heads_[kRepeatSlots];
  std::uint8_t last_[kFields][3];
  std::uint32_t base_[kContexts];
  std::uint32_t* cell_[kInputs];
  std::int32_t input_[kInputs];
  std::uint32_t size_, match_, matchLength_, expected_, expectedBit_, field_, partial_;
  std::int32_t mixed_;
};

// Encodes into out[0 .. capacity); size() goes on counting past the capacity.
class Encoder {
 public:
  static constexpr bool kDecodes = false;
  Encoder(Predictor* p, std::uint8_t* out, std::size_t capacity) noexcept : p_(p), out_(out), capacity_(capacity) {
    p_->Reset();
  }
  bool ok() const noexcept { return true; }
  void Byte(Field field, std::uint32_t aux, std::uint8_t& value) noexcept {
    p_->Begin(field, aux);
    for (std::uint32_t k = 0; k < 8u; ++k) {
      const std::uint32_t bit = (static_cast<std::uint32_t>(value) >> (7u - k)) & 1u;
      const std::uint32_t mid = Split(low_, high_, p_->P());
      if (bit != 0u) high_ = mid;
      else low_ = mid + 1u;
      p_->Update(bit);
      while (((low_ ^ high_) >> 24) == 0u) {
        Put(static_cast<std::uint8_t>(high_ >> 24));
        low_ <<= 8;
        high_ = (high_ << 8) | 255u;
      }
    }
    p_->End();
  }
  // The decoder reads zeros past the end, so the shortest value in [low, high] is enough.
  void Finish() noexcept {
    for (std::uint32_t keep = 0; keep <= 4u; ++keep) {
      const std::uint32_t mask = keep == 0u ? 0u : keep == 4u ? 0xFFFFFFFFu : ~(0xFFFFFFFFu >> (8u * keep));
      const std::uint32_t v = high_ & mask;
      if (v < low_) continue;
      for (std::uint32_t i = 0; i < keep; ++i) Put(static_cast<std::uint8_t>(v >> (24u - 8u * i)));
      return;
    }
  }
  std::size_t size() const noexcept { return size_; }

  static std::uint32_t Split(std::uint32_t low, std::uint32_t high, std::uint32_t p16) noexcept {
    return low + static_cast<std::uint32_t>((std::uint64_t{high - low} * p16) >> 16);
  }

 private:
  void Put(std::uint8_t b) noexcept {
    if (size_ < capacity_) out_[size_] = b;
    ++size_;
  }
  Predictor* p_;
  std::uint8_t* out_;
  std::size_t capacity_;
  std::size_t size_ = 0;
  std::uint32_t low_ = 0, high_ = 0xFFFFFFFFu;
};

class Decoder {
 public:
  static constexpr bool kDecodes = true;
  Decoder(Predictor* p, const std::uint8_t* in, std::size_t bytes) noexcept : p_(p), in_(in), bytes_(bytes) {
    p_->Reset();
    for (int i = 0; i < 4; ++i) code_ = (code_ << 8) | Next();
  }
  // False once much more was read than there is: damaged data.
  bool ok() const noexcept { return at_ <= bytes_ + 8u; }
  void Byte(Field field, std::uint32_t aux, std::uint8_t& value) noexcept {
    p_->Begin(field, aux);
    std::uint32_t v = 0;
    for (std::uint32_t k = 0; k < 8u; ++k) {
      const std::uint32_t mid = Encoder::Split(low_, high_, p_->P());
      const std::uint32_t bit = code_ <= mid ? 1u : 0u;
      if (bit != 0u) high_ = mid;
      else low_ = mid + 1u;
      p_->Update(bit);
      v = (v << 1) | bit;
      while (((low_ ^ high_) >> 24) == 0u) {
        low_ <<= 8;
        high_ = (high_ << 8) | 255u;
        code_ = (code_ << 8) | Next();
      }
    }
    p_->End();
    value = static_cast<std::uint8_t>(v);
  }

 private:
  std::uint32_t Next() noexcept {
    const std::uint32_t b = at_ < bytes_ ? in_[at_] : 0u;
    ++at_;
    return b;
  }
  Predictor* p_;
  const std::uint8_t* in_;
  std::size_t bytes_;
  std::size_t at_ = 0;
  std::uint32_t low_ = 0, high_ = 0xFFFFFFFFu, code_ = 0;
};

}  // namespace snd::music::score

#endif  // SND_MUSIC_SCORE_CODER_HPP
