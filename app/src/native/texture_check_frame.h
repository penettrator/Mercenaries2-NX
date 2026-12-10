// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "native_hash.h"

namespace mercs2::native {
// A material can miss its scheduled check while it is culled. Use the most
// thorough check crossed since its last lookup, hashing the current bytes.
inline uint64_t TextureCheckFrame(uint64_t frame, uint64_t previous, uint64_t stagger) {
  if (previous >= frame) return frame;
  const uint64_t elapsed = frame - previous;
  const uint64_t full_phase = (frame + stagger) % ChangeDetector::kFullEvery;
  if (elapsed > full_phase) return frame - full_phase;
  const uint64_t sample_phase = (frame + stagger) % ChangeDetector::kTrustedEvery;
  if (elapsed > sample_phase) return frame - sample_phase;
  return frame;
}
}  // namespace mercs2::native
