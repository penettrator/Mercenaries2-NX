// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstring>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace mercs2::native_fast {

struct ConstantBlockResult {
  bool vs_float = false;
  bool ps_float = false;
  bool bool_loop = false;
  uint32_t fetch_slots = 0;
  uint64_t total_words = 0;
  uint64_t skipped_words = 0;
};

inline uint32_t LoadBe32(const uint8_t* p) {
  uint32_t v = 0;
  std::memcpy(&v, p, sizeof(v));
#if defined(_MSC_VER)
  return _byteswap_ulong(v);
#else
  return __builtin_bswap32(v);
#endif
}

inline void MarkConstantRegister(uint32_t r, ConstantBlockResult& out) {
  if (r < 0x4400u) {
    out.vs_float = true;
  } else if (r < 0x4800u) {
    out.ps_float = true;
  } else if (r < 0x48C0u) {
    out.fetch_slots |= 1u << ((r - 0x4800u) / 6u);
  } else {
    out.bool_loop = true;
  }
}

// Processes a contiguous block of big-endian shader constant words (0x4000..0x4927)
// without touching unchanged registers or setting dirty flags for identical writes.
inline ConstantBlockResult WriteConstantRegistersContiguous(uint32_t* registers,
                                                            uint32_t index,
                                                            uint32_t count,
                                                            const uint8_t* src) {
  ConstantBlockResult out{};
  out.total_words = count;
  const bool pure_vs = (index >= 0x4000u && index + count <= 0x4400u);
  const bool pure_ps = (index >= 0x4400u && index + count <= 0x4800u);
  const bool pure_bool = (index >= 0x48C0u && index + count <= 0x4928u);

  uint32_t i = 0;
#if defined(__aarch64__)
  for (; i + 4u <= count; i += 4u) {
    const uint32_t r = index + i;
    const uint8x16_t raw = vld1q_u8(src + size_t(i) * 4u);
    const uint32x4_t val = vreinterpretq_u32_u8(vrev32q_u8(raw));
    const uint32x4_t cur = vld1q_u32(registers + r);
    const uint32x4_t eq = vceqq_u32(val, cur);
    if (vminvq_u32(eq) == 0xFFFFFFFFu) {
      out.skipped_words += 4u;
      continue;
    }
    vst1q_u32(registers + r, val);
    if (pure_vs) {
      out.vs_float = true;
    } else if (pure_ps) {
      out.ps_float = true;
    } else if (pure_bool) {
      out.bool_loop = true;
    } else {
      if (vgetq_lane_u32(eq, 0) == 0u) MarkConstantRegister(r + 0u, out);
      if (vgetq_lane_u32(eq, 1) == 0u) MarkConstantRegister(r + 1u, out);
      if (vgetq_lane_u32(eq, 2) == 0u) MarkConstantRegister(r + 2u, out);
      if (vgetq_lane_u32(eq, 3) == 0u) MarkConstantRegister(r + 3u, out);
    }
  }
#else
  for (; i + 4u <= count; i += 4u) {
    const uint32_t r = index + i;
    const uint32_t v0 = LoadBe32(src + size_t(i + 0u) * 4u);
    const uint32_t v1 = LoadBe32(src + size_t(i + 1u) * 4u);
    const uint32_t v2 = LoadBe32(src + size_t(i + 2u) * 4u);
    const uint32_t v3 = LoadBe32(src + size_t(i + 3u) * 4u);
    const bool e0 = (registers[r + 0u] == v0);
    const bool e1 = (registers[r + 1u] == v1);
    const bool e2 = (registers[r + 2u] == v2);
    const bool e3 = (registers[r + 3u] == v3);
    if (e0 && e1 && e2 && e3) {
      out.skipped_words += 4u;
      continue;
    }
    registers[r + 0u] = v0;
    registers[r + 1u] = v1;
    registers[r + 2u] = v2;
    registers[r + 3u] = v3;
    if (pure_vs) {
      out.vs_float = true;
    } else if (pure_ps) {
      out.ps_float = true;
    } else if (pure_bool) {
      out.bool_loop = true;
    } else {
      if (!e0) MarkConstantRegister(r + 0u, out);
      if (!e1) MarkConstantRegister(r + 1u, out);
      if (!e2) MarkConstantRegister(r + 2u, out);
      if (!e3) MarkConstantRegister(r + 3u, out);
    }
  }
#endif
  for (; i < count; ++i) {
    const uint32_t r = index + i;
    const uint32_t v = LoadBe32(src + size_t(i) * 4u);
    if (registers[r] == v) {
      ++out.skipped_words;
      continue;
    }
    registers[r] = v;
    MarkConstantRegister(r, out);
  }
  return out;
}

}  // namespace mercs2::native_fast
