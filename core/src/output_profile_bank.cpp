// Seam S7: the bank-authored output-profile rows of every registered bank (FINAL §2). WP-07 creates
// it visiting nothing (no bank format carries profiles yet); WP-09 takes this file over and reads
// the OPRF chunk (bank format 2.2) of every registered bank here. Audio thread (UpdateOutputProfile).
#include "core_impl.hpp"
#include "output_profile.hpp"

namespace snd::core {

void ForEachOutputProfileRow(const Impl& im, void (*visit)(void* user, const profile::Candidate&),
                             void* user) noexcept {
  // WP-09 reads OPRF here (Candidate::bankSerial = BankRecord::registerSerial, row = OPRF row).
  static_cast<void>(im);
  static_cast<void>(visit);
  static_cast<void>(user);
}

}  // namespace snd::core
