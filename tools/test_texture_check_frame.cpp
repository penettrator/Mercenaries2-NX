// SPDX-License-Identifier: GPL-3.0-or-later
#define XXH_INLINE_ALL
#include "../app/src/native/texture_check_frame.h"

#include <array>
#include <cassert>

using mercs2::native::ChangeDetector;
using mercs2::native::TextureCheckFrame;

void TestCombinedCache(uint64_t base_phase, uint64_t mip_phase, bool change_mips) {
  const std::array<uint64_t, 2> phases{base_phase, mip_phase};
  const size_t changed = change_mips ? 1 : 0;
  std::array<std::array<uint8_t, 4096>, 2> data{};
  std::array<ChangeDetector, 2> detectors;
  std::array<uint64_t, 2> hashes{};
  uint64_t bytes = 0;
  uint64_t previous = 64;
  uint64_t valid_until = 0;
  for (uint64_t frame = 1; frame <= previous; ++frame) {
    for (size_t i = 0; i < detectors.size(); ++i) {
      hashes[i] = detectors[i].Check(data[i].data(), data[i].size(), frame, phases[i], bytes);
    }
  }
  valid_until = std::min(detectors[0].TrustedUntil(previous, phases[0]),
                         detectors[1].TrustedUntil(previous, phases[1]));
  const auto original = hashes;
  data[changed][100] = 1;
  const auto updated = XXH3_64bits(data[changed].data(), data[changed].size());
  assert(updated != original[changed]);
  uint64_t full_check = previous + 1;
  while ((full_check + phases[changed]) % ChangeDetector::kFullEvery != 0) ++full_check;
  for (uint64_t frame = 65; frame < 110; frame += 2) {
    if (frame > valid_until) {
      for (size_t i = 0; i < detectors.size(); ++i) {
        const auto check = TextureCheckFrame(frame, previous, phases[i]);
        hashes[i] = detectors[i].Check(data[i].data(), data[i].size(), check, phases[i], bytes);
      }
      valid_until = std::min(detectors[0].TrustedUntil(frame, phases[0]),
                             detectors[1].TrustedUntil(frame, phases[1]));
      previous = frame;
    }
    assert(hashes[1 - changed] == original[1 - changed]);
    assert(hashes[changed] == (frame < full_check ? original[changed] : updated));
  }
}

int main() {
  for (uint64_t stagger = 0; stagger < 16; ++stagger) {
    for (uint64_t previous = 0; previous < 32; ++previous) {
      for (uint64_t elapsed = 1; elapsed <= 40; ++elapsed) {
        const auto frame = previous + elapsed;
        uint64_t expected = frame;
        for (auto f = previous + 1; f <= frame; ++f) {
          if ((f + stagger) % 8 == 0) expected = f;
        }
        for (auto f = previous + 1; f <= frame; ++f) {
          if ((f + stagger) % 16 == 0) expected = f;
        }
        assert(TextureCheckFrame(frame, previous, stagger) == expected);
      }
    }
    assert(TextureCheckFrame(1, UINT64_MAX, stagger) == 1);
  }
  std::array<uint8_t, 4096> data{};
  ChangeDetector legacy;
  uint64_t bytes = 0;
  for (uint64_t frame = 1; frame <= 64; ++frame) {
    legacy.Check(data.data(), data.size(), frame, 0, bytes);
  }
  auto fixed = legacy;
  const auto original = legacy.last_hash();
  data[100] = 1;  // outside all eight sampled regions
  const auto updated = XXH3_64bits(data.data(), data.size());
  assert(updated != original);
  uint64_t previous = 64;
  for (uint64_t frame = 65; frame < 160; frame += 2) {
    assert(legacy.Check(data.data(), data.size(), frame, 0, bytes) == original);
    if (frame <= fixed.TrustedUntil(previous, 0)) continue;
    const auto check = TextureCheckFrame(frame, previous, 0);
    auto answer = fixed.Check(data.data(), data.size(), check, 0, bytes);
    assert(answer == (frame < 81 ? original : updated));
    previous = frame;
  }
  for (uint64_t base_phase = 0; base_phase < ChangeDetector::kFullEvery; ++base_phase) {
    for (uint64_t mip_phase = 0; mip_phase < ChangeDetector::kFullEvery; ++mip_phase) {
      TestCombinedCache(base_phase, mip_phase, false);
      TestCombinedCache(base_phase, mip_phase, true);
    }
  }
}
