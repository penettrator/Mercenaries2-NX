// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace mercs2::kernels {

inline uint32_t Bswap32(uint32_t v) {
#if defined(_MSC_VER)
  return _byteswap_ulong(v);
#else
  return __builtin_bswap32(v);
#endif
}

inline uint64_t Bswap64(uint64_t v) {
#if defined(_MSC_VER)
  return _byteswap_uint64(v);
#else
  return __builtin_bswap64(v);
#endif
}

inline uint32_t LoadU32Be(const uint8_t* p) {
  uint32_t v = 0;
  std::memcpy(&v, p, 4);
  return Bswap32(v);
}

inline uint64_t LoadU64Be(const uint8_t* p) {
  uint64_t v = 0;
  std::memcpy(&v, p, 8);
  return Bswap64(v);
}

inline void StoreU32Be(uint8_t* p, uint32_t v) {
  v = Bswap32(v);
  std::memcpy(p, &v, 4);
}

inline void StoreU64Be(uint8_t* p, uint64_t v) {
  v = Bswap64(v);
  std::memcpy(p, &v, 8);
}

// Reverses 16 bytes (equivalent to PPC lvx128/stvx128 byte-order conversion with VectorMaskL).
#if defined(__aarch64__)
inline uint8x16_t LoadVecBeAligned(const uint8_t* p) {
  const uint8x16_t x = vld1q_u8(p);
  const uint8x16_t r = vrev64q_u8(x);
  return vextq_u8(r, r, 8);
}

inline void StoreVecBeAligned(uint8_t* p, uint8x16_t v) {
  const uint8x16_t r = vrev64q_u8(v);
  vst1q_u8(p, vextq_u8(r, r, 8));
}

inline uint8x16_t PermuteVec(uint8x16_t a, uint8x16_t b, uint8x16_t c) {
  const uint8x16_t idx = veorq_u8(vandq_u8(c, vdupq_n_u8(0x1F)), vdupq_n_u8(0x0F));
  const uint8x16x2_t pair = {{a, b}};
  return vqtbl2q_u8(pair, idx);
}
#endif

template <class VReg>
inline VReg LoadVecBeAlignedFallback(const uint8_t* p) {
  VReg v{};
  for (int i = 0; i < 16; ++i) {
    v.u8[i] = p[15 - i];
  }
  return v;
}

template <class VReg>
inline void StoreVecBeAlignedFallback(uint8_t* p, const VReg& v) {
  for (int i = 0; i < 16; ++i) {
    p[i] = v.u8[15 - i];
  }
}

template <class VReg>
inline VReg LoadVecBeUnaligned(const uint8_t* base, uint32_t addr) {
  VReg v{};
  const uint8_t* p = base + addr;
  for (int i = 0; i < 16; ++i) {
    v.u8[i] = p[15 - i];
  }
  return v;
}

// ---------------------------------------------------------------------------
// Kernel 0: sub_82594D28 (block copy 16/64 bytes + OR flag word at r3+0)
// ---------------------------------------------------------------------------
template <class Context>
inline void CopyBlocks64(Context& ctx, uint8_t* base) {
  StoreU64Be(base + (ctx.r1.u32 - 8u), 0);

  const uint32_t r3_addr = ctx.r3.u32;
  uint64_t r10_val = uint64_t((uint32_t(ctx.r4.s64 + 120) << 4) & 0xFFFFFFF0u) + ctx.r3.u64;
  uint64_t r11_val = ctx.r5.u64;
  uint64_t r9_val = ctx.r6.u64;
  const uint32_t count = ctx.r6.u32;

  ctx.r4.s64 = 16;
  if (count <= 3u) {
    ctx.r8.s64 = 128;
  } else {
    uint32_t iters64 = ((count - 4u) >> 2) + 1u;
    ctx.r5.s64 = 32;
    ctx.r6.s64 = 48;
    ctx.r8.s64 = 0;

    const uint32_t dst_start = uint32_t(r10_val) & ~0xFu;
    const uint32_t src_start = uint32_t(r11_val);
    const uint64_t total_bytes = uint64_t(iters64) * 64u;
    const bool overlap =
        (uint64_t(dst_start) < uint64_t(src_start) + total_bytes) &&
        (uint64_t(src_start) < uint64_t(dst_start) + total_bytes);

    if (!overlap && uint64_t(src_start) + total_bytes <= 0x100000000ULL &&
        uint64_t(dst_start) + total_bytes <= 0x100000000ULL) {
#if defined(__aarch64__)
      uint8_t* d = base + dst_start;
      const uint8_t* s = base + src_start;
      for (uint32_t k = 0; k < iters64; ++k) {
        if (k + 2u < iters64) {
          __builtin_prefetch(s + 128);
          __builtin_prefetch(s + 192);
        }
        const uint8x16_t a0 = vld1q_u8(s + 0);
        const uint8x16_t a1 = vld1q_u8(s + 16);
        const uint8x16_t a2 = vld1q_u8(s + 32);
        const uint8x16_t a3 = vld1q_u8(s + 48);
        vst1q_u8(d + 0, a0);
        vst1q_u8(d + 16, a1);
        vst1q_u8(d + 32, a2);
        vst1q_u8(d + 48, a3);
        s += 64;
        d += 64;
      }
#else
      std::memcpy(base + dst_start, base + src_start, size_t(total_bytes));
#endif
      const uint32_t last_src = uint32_t(r11_val + uint64_t(iters64 - 1u) * 64u);
      ctx.v63 = LoadVecBeUnaligned<decltype(ctx.v63)>(base, last_src + 0u);
      ctx.v62 = LoadVecBeUnaligned<decltype(ctx.v62)>(base, last_src + 16u);
      ctx.v61 = LoadVecBeUnaligned<decltype(ctx.v61)>(base, last_src + 32u);
      ctx.v60 = LoadVecBeUnaligned<decltype(ctx.v60)>(base, last_src + 48u);
      // v59 holds lvlx(last_src + 48) before v60's lvrx merge.
      const uint32_t addr59 = last_src + 48u;
      const uint32_t off59 = addr59 & 0xFu;
      const uint8_t* p59 = base + (addr59 & ~0xFu);
      ctx.v59 = decltype(ctx.v59){};
      for (uint32_t j = 0; j < 16u - off59; ++j) {
        ctx.v59.u8[15u - j] = p59[off59 + j];
      }
    } else {
      for (uint32_t k = 0; k < iters64; ++k) {
        const uint32_t s = uint32_t(r11_val + uint64_t(k) * 64u);
        const uint32_t d = uint32_t(r10_val + uint64_t(k) * 64u);
        auto v3 = LoadVecBeUnaligned<decltype(ctx.v63)>(base, s + 0u);
        auto v2 = LoadVecBeUnaligned<decltype(ctx.v62)>(base, s + 16u);
        auto v1 = LoadVecBeUnaligned<decltype(ctx.v61)>(base, s + 32u);
        auto v0 = LoadVecBeUnaligned<decltype(ctx.v60)>(base, s + 48u);
        if (k + 1u == iters64) {
          ctx.v63 = v3;
          ctx.v62 = v2;
          ctx.v61 = v1;
          ctx.v60 = v0;
          const uint32_t addr59 = s + 48u;
          const uint32_t off59 = addr59 & 0xFu;
          const uint8_t* p59 = base + (addr59 & ~0xFu);
          ctx.v59 = decltype(ctx.v59){};
          for (uint32_t j = 0; j < 16u - off59; ++j) {
            ctx.v59.u8[15u - j] = p59[off59 + j];
          }
        }
        StoreVecBeAlignedFallback(base + ((d + 0u) & ~0xFu), v3);
        StoreVecBeAlignedFallback(base + ((d + 16u) & ~0xFu), v2);
        StoreVecBeAlignedFallback(base + ((d + 32u) & ~0xFu), v1);
        StoreVecBeAlignedFallback(base + ((d + 48u) & ~0xFu), v0);
      }
    }
    r11_val += uint64_t(iters64) * 64u;
    r10_val += uint64_t(iters64) * 64u;
    r9_val = uint64_t(int64_t(r9_val) - int64_t(iters64) * 4);
  }

  const uint32_t rem = uint32_t(r9_val);
  if (rem != 0u) {
    for (uint32_t k = 0; k < rem; ++k) {
      const uint32_t s = uint32_t(r11_val);
      const uint32_t d = uint32_t(r10_val);
      auto v3 = LoadVecBeUnaligned<decltype(ctx.v63)>(base, s);
      if (k + 1u == rem) {
        ctx.v63 = v3;
        const uint32_t addr62 = s + 16u;
        const uint32_t off62 = addr62 & 0xFu;
        ctx.v62 = decltype(ctx.v62){};
        if (off62 != 0u) {
          const uint8_t* p62 = base + (addr62 & ~0xFu);
          for (uint32_t j = 0; j < off62; ++j) {
            ctx.v62.u8[off62 - 1u - j] = p62[j];
          }
        }
      }
      StoreVecBeAlignedFallback(base + (d & ~0xFu), v3);
      r11_val += 16u;
      r10_val += 16u;
    }
    r9_val = uint64_t(int64_t(r9_val) - int64_t(rem));
  }

  ctx.r9.u64 = r9_val;
  ctx.r10.u64 = r10_val;
  const uint64_t flags = LoadU64Be(base + r3_addr) | ctx.r7.u64;
  ctx.r11.u64 = flags;
  StoreU64Be(base + r3_addr, flags);
}

// ---------------------------------------------------------------------------
// Kernel 1: sub_82889B08 (audio gain-ramp mixer: dst += src * gain; gain += delta)
// ---------------------------------------------------------------------------
template <class Context>
inline void AudioGainMix(Context& ctx, uint8_t* base) {
  StoreU64Be(base + (ctx.r1.u32 - 8u), 0);

  const uint32_t pf_blocks = (ctx.r7.u32 >> 5) & 0x1FFFFFFu;
  ctx.r10.u64 = pf_blocks;
  if (pf_blocks != 0u) {
    ctx.r9.u64 = (uint64_t(pf_blocks - 1u) << 7) & 0xFFFFFF80u;
    ctx.r11.u64 = pf_blocks;
  } else {
    ctx.r11.s64 = 0;
  }

  ctx.fpscr.enableFlushMode();

  const uint32_t num_vecs = (ctx.r7.u32 >> 2) & 0x3FFFFFFFu;
#if defined(__aarch64__)
  const float32x4_t d1 = vreinterpretq_f32_u8(LoadVecBeAligned(base + (ctx.r6.u32 & ~0xFu)));
  const float32x4_t g0_in = vreinterpretq_f32_u8(LoadVecBeAligned(base + (ctx.r5.u32 & ~0xFu)));
  const float32x4_t d2 = vaddq_f32(d1, d1);
  float32x4_t g1 = vaddq_f32(g0_in, d1);
  const float32x4_t d3 = vaddq_f32(d2, d1);
  const float32x4_t d4 = vaddq_f32(d2, d2);
  float32x4_t g2 = vaddq_f32(g0_in, d2);
  float32x4_t g3 = vaddq_f32(g0_in, d3);
  float32x4_t g0 = g0_in;

  if (num_vecs == 0u) {
    ctx.r11.s64 = 0;
    vst1q_f32(ctx.v62.f32, d2);
    vst1q_f32(ctx.v61.f32, d3);
    vst1q_f32(ctx.v63.f32, d4);
    vst1q_f32(ctx.v0.f32, g0);
    vst1q_f32(ctx.v12.f32, g1);
    vst1q_f32(ctx.v11.f32, g2);
    vst1q_f32(ctx.v13.f32, g3);
    return;
  }

  const uint32_t iters = ((num_vecs - 1u) >> 2) + 1u;
  const uint64_t r5_diff = ctx.r3.u64 - ctx.r4.u64;
  uint64_t r10_64 = uint64_t(ctx.r3.s64 + 48);
  uint64_t r11_64 = uint64_t(ctx.r4.s64 + 32);

  float32x4_t last_v1{}, last_v2{}, last_v3{}, last_v4{}, last_v5{}, last_v6{},
      last_v7{}, last_v8{}, last_v9{}, last_v10{}, last_v30{}, last_v31{};
  uint64_t last_r6 = 0, last_r7 = 0, last_r8 = 0;

  for (uint32_t k = 0; k < iters; ++k) {
    const uint64_t r8_64 = uint64_t(int64_t(r10_64) - 48);
    const uint64_t r7_64 = uint64_t(int64_t(r10_64) - 32);
    const uint64_t r6_64 = r5_diff + r11_64;
    const uint32_t r8_addr = uint32_t(r8_64);
    const uint32_t r7_addr = uint32_t(r7_64);
    const uint32_t r6_addr = uint32_t(r6_64);
    const uint32_t p10 = uint32_t(r10_64);
    const uint32_t p11 = uint32_t(r11_64);

    if (k + 2u < iters) {
      __builtin_prefetch(base + ((p11 + 128u) & ~0xFu));
      __builtin_prefetch(base + ((r8_addr + 128u) & ~0xFu));
    }

    const float32x4_t s0 = vreinterpretq_f32_u8(LoadVecBeAligned(base + ((p11 - 32u) & ~0xFu)));
    const float32x4_t s1 = vreinterpretq_f32_u8(LoadVecBeAligned(base + ((p11 - 16u) & ~0xFu)));
    const float32x4_t s2 = vreinterpretq_f32_u8(LoadVecBeAligned(base + (p11 & ~0xFu)));
    const float32x4_t s3 = vreinterpretq_f32_u8(LoadVecBeAligned(base + ((p11 + 16u) & ~0xFu)));

    const float32x4_t t0 = vreinterpretq_f32_u8(LoadVecBeAligned(base + (r8_addr & ~0xFu)));
    const float32x4_t t1 = vreinterpretq_f32_u8(LoadVecBeAligned(base + (r7_addr & ~0xFu)));
    const float32x4_t t2 = vreinterpretq_f32_u8(LoadVecBeAligned(base + (r6_addr & ~0xFu)));
    const float32x4_t t3 = vreinterpretq_f32_u8(LoadVecBeAligned(base + (p10 & ~0xFu)));

    // Strictly separate mul + add (no FMA) to stay bit-identical to -ffp-contract=off.
    const float32x4_t o0 = vaddq_f32(vmulq_f32(s0, g0), t0);
    const float32x4_t o1 = vaddq_f32(vmulq_f32(s1, g1), t1);
    const float32x4_t o2 = vaddq_f32(vmulq_f32(s2, g2), t2);
    const float32x4_t o3 = vaddq_f32(vmulq_f32(s3, g3), t3);

    g3 = vaddq_f32(g3, d4);
    g0 = vaddq_f32(g0, d4);
    g1 = vaddq_f32(g1, d4);
    g2 = vaddq_f32(g2, d4);

    if (k + 1u == iters) {
      last_v1 = t2;
      last_v2 = o0;
      last_v3 = t1;
      last_v4 = t0;
      last_v5 = s1;
      last_v6 = o3;
      last_v7 = s0;
      last_v8 = s2;
      last_v9 = s3;
      last_v10 = t3;
      last_v30 = o2;
      last_v31 = o1;
      last_r6 = r6_64;
      last_r7 = r7_64;
      last_r8 = r8_64;
    }

    StoreVecBeAligned(base + (p10 & ~0xFu), vreinterpretq_u8_f32(o3));
    StoreVecBeAligned(base + (r8_addr & ~0xFu), vreinterpretq_u8_f32(o0));
    StoreVecBeAligned(base + (r7_addr & ~0xFu), vreinterpretq_u8_f32(o1));
    StoreVecBeAligned(base + (r6_addr & ~0xFu), vreinterpretq_u8_f32(o2));

    r10_64 += 64u;
    r11_64 += 64u;
  }

  ctx.r3.s64 = -32;
  ctx.r4.s64 = -16;
  ctx.r5.u64 = r5_diff;
  ctx.r6.u64 = last_r6;
  ctx.r7.u64 = last_r7;
  ctx.r8.u64 = last_r8;
  ctx.r9.s64 = 0;
  ctx.r10.u64 = r10_64;
  ctx.r11.u64 = r11_64;

  vst1q_f32(ctx.v0.f32, g0);
  vst1q_f32(ctx.v1.f32, last_v1);
  vst1q_f32(ctx.v2.f32, last_v2);
  vst1q_f32(ctx.v3.f32, last_v3);
  vst1q_f32(ctx.v4.f32, last_v4);
  vst1q_f32(ctx.v5.f32, last_v5);
  vst1q_f32(ctx.v6.f32, last_v6);
  vst1q_f32(ctx.v7.f32, last_v7);
  vst1q_f32(ctx.v8.f32, last_v8);
  vst1q_f32(ctx.v9.f32, last_v9);
  vst1q_f32(ctx.v10.f32, last_v10);
  vst1q_f32(ctx.v11.f32, g2);
  vst1q_f32(ctx.v12.f32, g1);
  vst1q_f32(ctx.v13.f32, g3);
  vst1q_f32(ctx.v61.f32, d3);
  vst1q_f32(ctx.v62.f32, d2);
  vst1q_f32(ctx.v63.f32, d4);
  (void)last_v30;
  (void)last_v31;
#else
  auto d1 = LoadVecBeAlignedFallback<decltype(ctx.v63)>(base + (ctx.r6.u32 & ~0xFu));
  auto g0 = LoadVecBeAlignedFallback<decltype(ctx.v0)>(base + (ctx.r5.u32 & ~0xFu));
  decltype(ctx.v62) d2{}, d3{}, d4{}, g1{}, g2{}, g3{};
  for (int i = 0; i < 4; ++i) {
    d2.f32[i] = d1.f32[i] + d1.f32[i];
    g1.f32[i] = g0.f32[i] + d1.f32[i];
    d3.f32[i] = d2.f32[i] + d1.f32[i];
    d4.f32[i] = d2.f32[i] + d2.f32[i];
    g2.f32[i] = g0.f32[i] + d2.f32[i];
    g3.f32[i] = g0.f32[i] + d3.f32[i];
  }
  ctx.v62 = d2;
  ctx.v61 = d3;
  ctx.v63 = d4;
  ctx.v0 = g0;
  ctx.v12 = g1;
  ctx.v11 = g2;
  ctx.v13 = g3;
  if (num_vecs == 0u) {
    ctx.r11.s64 = 0;
    return;
  }
  const uint32_t iters = ((num_vecs - 1u) >> 2) + 1u;
  const uint64_t r5_diff = ctx.r3.u64 - ctx.r4.u64;
  uint64_t r10_64 = uint64_t(ctx.r3.s64 + 48);
  uint64_t r11_64 = uint64_t(ctx.r4.s64 + 32);
  for (uint32_t k = 0; k < iters; ++k) {
    const uint64_t r8_64 = uint64_t(int64_t(r10_64) - 48);
    const uint64_t r7_64 = uint64_t(int64_t(r10_64) - 32);
    const uint64_t r6_64 = r5_diff + r11_64;
    const uint32_t r8_addr = uint32_t(r8_64);
    const uint32_t r7_addr = uint32_t(r7_64);
    const uint32_t r6_addr = uint32_t(r6_64);
    const uint32_t p10 = uint32_t(r10_64);
    const uint32_t p11 = uint32_t(r11_64);
    auto s0 = LoadVecBeAlignedFallback<decltype(ctx.v7)>(base + ((p11 - 32u) & ~0xFu));
    auto s1 = LoadVecBeAlignedFallback<decltype(ctx.v5)>(base + ((p11 - 16u) & ~0xFu));
    auto s2 = LoadVecBeAlignedFallback<decltype(ctx.v8)>(base + (p11 & ~0xFu));
    auto s3 = LoadVecBeAlignedFallback<decltype(ctx.v9)>(base + ((p11 + 16u) & ~0xFu));
    auto t0 = LoadVecBeAlignedFallback<decltype(ctx.v4)>(base + (r8_addr & ~0xFu));
    auto t1 = LoadVecBeAlignedFallback<decltype(ctx.v3)>(base + (r7_addr & ~0xFu));
    auto t2 = LoadVecBeAlignedFallback<decltype(ctx.v1)>(base + (r6_addr & ~0xFu));
    auto t3 = LoadVecBeAlignedFallback<decltype(ctx.v10)>(base + (p10 & ~0xFu));
    decltype(ctx.v2) o0{}, o1{}, o2{}, o3{};
    for (int i = 0; i < 4; ++i) {
      o0.f32[i] = s0.f32[i] * ctx.v0.f32[i] + t0.f32[i];
      o1.f32[i] = s1.f32[i] * ctx.v12.f32[i] + t1.f32[i];
      o2.f32[i] = s2.f32[i] * ctx.v11.f32[i] + t2.f32[i];
      o3.f32[i] = s3.f32[i] * ctx.v13.f32[i] + t3.f32[i];
      ctx.v13.f32[i] += d4.f32[i];
      ctx.v0.f32[i] += d4.f32[i];
      ctx.v12.f32[i] += d4.f32[i];
      ctx.v11.f32[i] += d4.f32[i];
    }
    ctx.v1 = t2;
    ctx.v2 = o0;
    ctx.v3 = t1;
    ctx.v4 = t0;
    ctx.v5 = s1;
    ctx.v6 = o3;
    ctx.v7 = s0;
    ctx.v8 = s2;
    ctx.v9 = s3;
    ctx.v10 = t3;
    ctx.r6.u64 = r6_64;
    ctx.r7.u64 = r7_64;
    ctx.r8.u64 = r8_64;
    StoreVecBeAlignedFallback(base + (p10 & ~0xFu), o3);
    StoreVecBeAlignedFallback(base + (r8_addr & ~0xFu), o0);
    StoreVecBeAlignedFallback(base + (r7_addr & ~0xFu), o1);
    StoreVecBeAlignedFallback(base + (r6_addr & ~0xFu), o2);
    r10_64 += 64u;
    r11_64 += 64u;
  }
  ctx.r3.s64 = -32;
  ctx.r4.s64 = -16;
  ctx.r5.u64 = r5_diff;
  ctx.r9.s64 = 0;
  ctx.r10.u64 = r10_64;
  ctx.r11.u64 = r11_64;
#endif
}

// ---------------------------------------------------------------------------
// Kernel 2: sub_825AEE08 (vec3 * mat4x4 + perspective divide by W)
// ---------------------------------------------------------------------------
template <class Context>
inline void TransformVec3Mat4DivW(Context& ctx, uint8_t* base) {
  const uint32_t r3_addr = ctx.r3.u32;
  const uint32_t r4_addr = ctx.r4.u32;
  const uint32_t r5_addr = ctx.r5.u32;

  ctx.r7.s64 = 16;
  ctx.r8.s64 = 63;
  ctx.r9.s64 = 48;
  ctx.r10.s64 = 8;
  ctx.r11.s64 = 4;

  ctx.fpscr.enableFlushMode();

#if defined(__aarch64__)
  static const uint8_t kShiftL[16][16] = {
      {0x0F,0x0E,0x0D,0x0C,0x0B,0x0A,0x09,0x08,0x07,0x06,0x05,0x04,0x03,0x02,0x01,0x00},
      {0x10,0x0F,0x0E,0x0D,0x0C,0x0B,0x0A,0x09,0x08,0x07,0x06,0x05,0x04,0x03,0x02,0x01},
      {0x11,0x10,0x0F,0x0E,0x0D,0x0C,0x0B,0x0A,0x09,0x08,0x07,0x06,0x05,0x04,0x03,0x02},
      {0x12,0x11,0x10,0x0F,0x0E,0x0D,0x0C,0x0B,0x0A,0x09,0x08,0x07,0x06,0x05,0x04,0x03},
      {0x13,0x12,0x11,0x10,0x0F,0x0E,0x0D,0x0C,0x0B,0x0A,0x09,0x08,0x07,0x06,0x05,0x04},
      {0x14,0x13,0x12,0x11,0x10,0x0F,0x0E,0x0D,0x0C,0x0B,0x0A,0x09,0x08,0x07,0x06,0x05},
      {0x15,0x14,0x13,0x12,0x11,0x10,0x0F,0x0E,0x0D,0x0C,0x0B,0x0A,0x09,0x08,0x07,0x06},
      {0x16,0x15,0x14,0x13,0x12,0x11,0x10,0x0F,0x0E,0x0D,0x0C,0x0B,0x0A,0x09,0x08,0x07},
      {0x17,0x16,0x15,0x14,0x13,0x12,0x11,0x10,0x0F,0x0E,0x0D,0x0C,0x0B,0x0A,0x09,0x08},
      {0x18,0x17,0x16,0x15,0x14,0x13,0x12,0x11,0x10,0x0F,0x0E,0x0D,0x0C,0x0B,0x0A,0x09},
      {0x19,0x18,0x17,0x16,0x15,0x14,0x13,0x12,0x11,0x10,0x0F,0x0E,0x0D,0x0C,0x0B,0x0A},
      {0x1A,0x19,0x18,0x17,0x16,0x15,0x14,0x13,0x12,0x11,0x10,0x0F,0x0E,0x0D,0x0C,0x0B},
      {0x1B,0x1A,0x19,0x18,0x17,0x16,0x15,0x14,0x13,0x12,0x11,0x10,0x0F,0x0E,0x0D,0x0C},
      {0x1C,0x1B,0x1A,0x19,0x18,0x17,0x16,0x15,0x14,0x13,0x12,0x11,0x10,0x0F,0x0E,0x0D},
      {0x1D,0x1C,0x1B,0x1A,0x19,0x18,0x17,0x16,0x15,0x14,0x13,0x12,0x11,0x10,0x0F,0x0E},
      {0x1E,0x1D,0x1C,0x1B,0x1A,0x19,0x18,0x17,0x16,0x15,0x14,0x13,0x12,0x11,0x10,0x0F},
  };
  const uint8x16_t ctrl4 = vld1q_u8(kShiftL[r4_addr & 0xFu]);
  const uint8x16_t ctrl5 = vld1q_u8(kShiftL[r5_addr & 0xFu]);
  const uint8x16_t r4_a = LoadVecBeAligned(base + (r4_addr & ~0xFu));
  const uint8x16_t r4_b = LoadVecBeAligned(base + ((r4_addr + 11u) & ~0xFu));
  const uint8x16_t vec_u8 = PermuteVec(r4_a, r4_b, ctrl4);
  const float32x4_t vec_f = vreinterpretq_f32_u8(vec_u8);

  const uint8x16_t m_a = LoadVecBeAligned(base + (r5_addr & ~0xFu));
  const uint8x16_t m_b = LoadVecBeAligned(base + ((r5_addr + 16u) & ~0xFu));
  const uint8x16_t m_c = LoadVecBeAligned(base + ((r5_addr + 32u) & ~0xFu));
  const uint8x16_t m_d = LoadVecBeAligned(base + ((r5_addr + 48u) & ~0xFu));
  const uint8x16_t m_e = LoadVecBeAligned(base + ((r5_addr + 63u) & ~0xFu));

  const float32x4_t row0 = vreinterpretq_f32_u8(PermuteVec(m_a, m_b, ctrl5));
  const float32x4_t row1 = vreinterpretq_f32_u8(PermuteVec(m_b, m_c, ctrl5));
  const float32x4_t row2 = vreinterpretq_f32_u8(PermuteVec(m_c, m_d, ctrl5));
  const float32x4_t row3 = vreinterpretq_f32_u8(PermuteVec(m_d, m_e, ctrl5));

  const float32x4_t vx = vdupq_laneq_f32(vec_f, 3);
  const float32x4_t vy = vdupq_laneq_f32(vec_f, 2);
  const float32x4_t vz = vdupq_laneq_f32(vec_f, 1);

  float32x4_t acc = vaddq_f32(vmulq_f32(row2, vz), row3);
  acc = vaddq_f32(vmulq_f32(row1, vy), acc);
  const float32x4_t prod = vaddq_f32(vmulq_f32(row0, vx), acc);

  const float32x4_t w_splat = vdupq_laneq_f32(prod, 0);
  const float32x4_t one = vdupq_n_f32(1.0f);
  const float32x4_t sign_bit = vreinterpretq_f32_u32(vdupq_n_u32(0x80000000u));

  const float32x4_t rcp0 = vdivq_f32(one, w_splat);
  const float32x4_t err0 = vreinterpretq_f32_u32(
      veorq_u32(vreinterpretq_u32_f32(vsubq_f32(vmulq_f32(w_splat, rcp0), one)),
                vreinterpretq_u32_f32(sign_bit)));
  const float32x4_t rcp1 = vaddq_f32(vmulq_f32(rcp0, err0), rcp0);
  const float32x4_t err1 = vreinterpretq_f32_u32(
      veorq_u32(vreinterpretq_u32_f32(vsubq_f32(vmulq_f32(w_splat, rcp1), one)),
                vreinterpretq_u32_f32(sign_bit)));
  const uint32x4_t ok_mask = vceqq_f32(rcp1, rcp1);
  const float32x4_t rcp2 = vaddq_f32(vmulq_f32(rcp1, err1), rcp1);
  const float32x4_t rcp = vbslq_f32(ok_mask, rcp2, rcp0);

  const float32x4_t res = vmulq_f32(prod, rcp);
  const float32x4_t res_x = vdupq_laneq_f32(res, 3);
  const float32x4_t res_y = vdupq_laneq_f32(res, 2);
  const float32x4_t res_z = vdupq_laneq_f32(res, 1);

  StoreU32Be(base + (r3_addr & ~3u), vgetq_lane_u32(vreinterpretq_u32_f32(res_x), 0));
  StoreU32Be(base + ((r3_addr + 4u) & ~3u), vgetq_lane_u32(vreinterpretq_u32_f32(res_y), 0));
  StoreU32Be(base + ((r3_addr + 8u) & ~3u), vgetq_lane_u32(vreinterpretq_u32_f32(res_z), 0));

  vst1q_u8(ctx.v58.u8, m_e);
  vst1q_u8(ctx.v59.u8, vec_u8);
  ctx.v60.f32[0] = 1.0f;
  ctx.v60.f32[1] = 0.0f;
  ctx.v60.f32[2] = 3.0f;
  ctx.v60.f32[3] = 3.0f;
  vst1q_f32(ctx.v61.f32, res_y);
  vst1q_f32(ctx.v62.f32, res_x);
  vst1q_f32(ctx.v63.f32, res_z);
  vst1q_u8(ctx.v7.u8, vreinterpretq_u8_f32(vx));
  vst1q_u8(ctx.v8.u8, vreinterpretq_u8_f32(vy));
  vst1q_u8(ctx.v9.u8, vreinterpretq_u8_f32(rcp0));
  vst1q_f32(ctx.v10.f32, row1);
  vst1q_f32(ctx.v11.f32, w_splat);
  vst1q_u32(ctx.v12.u32, ok_mask);
  vst1q_f32(ctx.v13.f32, err1);
  vst1q_f32(ctx.v0.f32, rcp);
#else
  auto perm = [](const decltype(ctx.v0)& a, const decltype(ctx.v0)& b, const decltype(ctx.v0)& c) {
    decltype(ctx.v0) out{};
    for (int i = 0; i < 16; ++i) {
      const uint8_t sel = c.u8[i];
      const uint8_t idx = uint8_t(15 - (sel & 0xF));
      out.u8[i] = (sel & 0x10) ? b.u8[idx] : a.u8[idx];
    }
    return out;
  };
  auto make_shift = [](uint32_t addr) {
    decltype(ctx.v0) s{};
    const uint8_t off = uint8_t(addr & 0xFu);
    for (int i = 0; i < 16; ++i) s.u8[i] = uint8_t(off + (15 - i));
    return s;
  };
  const auto ctrl4 = make_shift(r4_addr);
  const auto ctrl5 = make_shift(r5_addr);
  const auto r4_a = LoadVecBeAlignedFallback<decltype(ctx.v63)>(base + (r4_addr & ~0xFu));
  const auto r4_b = LoadVecBeAlignedFallback<decltype(ctx.v62)>(base + ((r4_addr + 11u) & ~0xFu));
  const auto vec_u8 = perm(r4_a, r4_b, ctrl4);
  const auto m_a = LoadVecBeAlignedFallback<decltype(ctx.v61)>(base + (r5_addr & ~0xFu));
  const auto m_b = LoadVecBeAlignedFallback<decltype(ctx.v62)>(base + ((r5_addr + 16u) & ~0xFu));
  const auto m_c = LoadVecBeAlignedFallback<decltype(ctx.v63)>(base + ((r5_addr + 32u) & ~0xFu));
  const auto m_d = LoadVecBeAlignedFallback<decltype(ctx.v62)>(base + ((r5_addr + 48u) & ~0xFu));
  const auto m_e = LoadVecBeAlignedFallback<decltype(ctx.v58)>(base + ((r5_addr + 63u) & ~0xFu));
  const auto row0 = perm(m_a, m_b, ctrl5);
  const auto row1 = perm(m_b, m_c, ctrl5);
  const auto row2 = perm(m_c, m_d, ctrl5);
  const auto row3 = perm(m_d, m_e, ctrl5);
  decltype(ctx.v63) prod{};
  for (int i = 0; i < 4; ++i) {
    float a = row2.f32[i] * vec_u8.f32[1] + row3.f32[i];
    a = row1.f32[i] * vec_u8.f32[2] + a;
    prod.f32[i] = row0.f32[i] * vec_u8.f32[3] + a;
  }
  const float w = prod.f32[0];
  const auto neg = [](float x) {
    uint32_t u = 0;
    std::memcpy(&u, &x, 4);
    u ^= 0x80000000u;
    std::memcpy(&x, &u, 4);
    return x;
  };
  const float rcp0 = 1.0f / w;
  const float err0 = neg((w * rcp0) - 1.0f);
  const float rcp1 = rcp0 * err0 + rcp0;
  const float err1 = neg((w * rcp1) - 1.0f);
  const bool ok = (rcp1 == rcp1);
  const float rcp2 = rcp1 * err1 + rcp1;
  const float rcp = ok ? rcp2 : rcp0;
  decltype(ctx.v63) res{};
  for (int i = 0; i < 4; ++i) res.f32[i] = prod.f32[i] * rcp;
  uint32_t ux = 0, uy = 0, uz = 0;
  std::memcpy(&ux, &res.f32[3], 4);
  std::memcpy(&uy, &res.f32[2], 4);
  std::memcpy(&uz, &res.f32[1], 4);
  StoreU32Be(base + (r3_addr & ~3u), ux);
  StoreU32Be(base + ((r3_addr + 4u) & ~3u), uy);
  StoreU32Be(base + ((r3_addr + 8u) & ~3u), uz);
  ctx.v58 = m_e;
  ctx.v59 = vec_u8;
  ctx.v60.f32[0] = 1.0f;
  ctx.v60.f32[1] = 0.0f;
  ctx.v60.f32[2] = 3.0f;
  ctx.v60.f32[3] = 3.0f;
  for (int i = 0; i < 4; ++i) {
    ctx.v61.f32[i] = res.f32[2];
    ctx.v62.f32[i] = res.f32[3];
    ctx.v63.f32[i] = res.f32[1];
    ctx.v7.f32[i] = vec_u8.f32[3];
    ctx.v8.f32[i] = vec_u8.f32[2];
    ctx.v9.f32[i] = rcp0;
    ctx.v10.f32[i] = row1.f32[i];
    ctx.v11.f32[i] = w;
    ctx.v12.u32[i] = ok ? 0xFFFFFFFFu : 0u;
    ctx.v13.f32[i] = err1;
    ctx.v0.f32[i] = rcp;
  }
#endif
}

template <class Context>
inline void KernelFixture(Context& c, uint8_t* m, unsigned test, unsigned kernel) {
  std::memset(m, 0, 65536);
  c = Context{};
  c.fpscr.InitHost();
  uint64_t s = 0x82889B08825AEE08ULL + uint64_t(test) * 97u + kernel * 13u;
  auto rnd = [&]() -> uint64_t {
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return s;
  };
  for (unsigned i = 0; i < 32; ++i) {
    uint64_t v = rnd();
    std::memcpy(reinterpret_cast<uint8_t*>(&c.r0) + i * sizeof(c.r0), &v, 8);
  }
  c.r1.u64 = 64000;
  if (kernel == 0) {
    // sub_82594D28: r3=obj, r4=index, r5=src, r6=count, r7=flag
    const uint32_t obj = 1024u + (uint32_t(rnd()) & 0x3Fu);
    const uint32_t idx = (test % 7u);
    static const uint32_t counts[] = {0, 1, 2, 3, 4, 5, 7, 8, 9, 16, 17};
    const uint32_t count = counts[test % (sizeof(counts) / sizeof(counts[0]))];
    const uint32_t src = 16384u + (test & 0xFu);
    for (uint32_t i = 0; i < 4096; ++i) m[16384u + i] = uint8_t(rnd());
    for (uint32_t i = 0; i < 4096; ++i) m[obj + i] = uint8_t(rnd());
    if (test % 19u == 0u && count >= 4u) {
      // Intentional overlap case
      const uint32_t dst_off = ((idx + 120u) << 4) & 0xFFFFFFF0u;
      c.r5.u64 = obj + dst_off + 16u;
    } else {
      c.r5.u64 = src;
    }
    c.r3.u64 = obj;
    c.r4.u64 = idx;
    c.r6.u64 = count;
    c.r7.u64 = rnd();
  } else if (kernel == 1) {
    // sub_82889B08: r3=dst, r4=src, r5=gain, r6=delta, r7=num_floats
    static const uint32_t nfloats[] = {0, 1, 4, 8, 12, 16, 20, 32, 64};
    const uint32_t nf = nfloats[test % (sizeof(nfloats) / sizeof(nfloats[0]))];
    auto write_f = [&](uint32_t addr, float v) {
      uint32_t u = 0;
      std::memcpy(&u, &v, 4);
      StoreU32Be(m + addr, u);
    };
    const uint32_t dst = 4096u + (test % 3u) * 4u;
    const uint32_t src = (test % 17u == 0u) ? dst : (16384u + (test % 5u) * 4u);
    const uint32_t gptr = 2048u + (test & 0xCu);
    const uint32_t dptr = 2560u + (test & 0xCu);
    for (uint32_t i = 0; i < 64u; ++i) {
      write_f(dst + i * 4u, float(int32_t(rnd() % 1000) - 500) * 0.01f);
      write_f(src + i * 4u, float(int32_t(rnd() % 1000) - 500) * 0.01f);
    }
    for (uint32_t i = 0; i < 4u; ++i) {
      write_f((gptr & ~0xFu) + i * 4u, float(int32_t(rnd() % 200)) * 0.01f);
      write_f((dptr & ~0xFu) + i * 4u, float(int32_t(rnd() % 20) - 10) * 0.001f);
    }
    if (test % 29u == 0u) {
      // Subnormal / edge values
      write_f((gptr & ~0xFu), 1e-40f);
      write_f((dptr & ~0xFu), -0.0f);
    }
    c.r3.u64 = dst;
    c.r4.u64 = src;
    c.r5.u64 = gptr;
    c.r6.u64 = dptr;
    c.r7.u64 = nf;
  } else {
    // sub_825AEE08: r3=dst, r4=vec3, r5=mat4x4
    const uint32_t dst = 4096u + (test & 0xFu);
    const uint32_t vptr = 8192u + (test & 0xFu);
    const uint32_t mptr = 12288u + ((test * 3u) & 0xFu);
    auto write_f = [&](uint32_t addr, float v) {
      uint32_t u = 0;
      std::memcpy(&u, &v, 4);
      StoreU32Be(m + addr, u);
    };
    for (uint32_t i = 0; i < 8u; ++i) {
      write_f(vptr + i * 4u, float(int32_t(rnd() % 2000) - 1000) * 0.1f);
    }
    for (uint32_t i = 0; i < 20u; ++i) {
      write_f(mptr + i * 4u, float(int32_t(rnd() % 2000) - 1000) * 0.05f);
    }
    if (test % 23u == 0u) write_f(mptr + 15u * 4u, 0.0f);  // zero W edge case
    if (test % 31u == 0u) write_f(vptr, std::numeric_limits<float>::quiet_NaN());
    if (test % 37u == 0u) write_f(mptr + 12u * 4u, 1e-40f);
    c.r3.u64 = dst;
    c.r4.u64 = vptr;
    c.r5.u64 = mptr;
  }
}

}  // namespace mercs2::kernels
