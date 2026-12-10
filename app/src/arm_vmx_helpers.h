// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstring>
#include <simde/x86/ssse3.h>

#if defined(__aarch64__) && defined(MERCENARIES2_ARM_VMX) && MERCENARIES2_ARM_VMX
#include <arm_neon.h>

inline simde__m128i M2VmxBswap128(simde__m128i v) {
  const auto p = simde__m128i_to_private(v);
  const uint8x16_t r = vrev64q_u8(p.neon_u8);
  simde__m128i_private out{};
  out.neon_u8 = vextq_u8(r, r, 8);
  return simde__m128i_from_private(out);
}
#define M2_VMX_BSWAP128(v) M2VmxBswap128(v)
#else
#define M2_VMX_BSWAP128(v) \
  simde_mm_shuffle_epi8((v), simde_mm_load_si128((simde__m128i*)VectorMaskL))
#endif

#if (defined(MERCENARIES2_ARM_VMX) && MERCENARIES2_ARM_VMX && defined(__aarch64__)) || \
    defined(M2_ARM_VMX_HOST_TEST)
struct __attribute__((packed, may_alias)) M2U64 {
  uint64_t value;
};
struct __attribute__((packed, may_alias)) M2U32 {
  uint32_t value;
};
struct __attribute__((packed, may_alias)) M2U16 {
  uint16_t value;
};

inline void M2VmxStoreExact(uint8_t* destination, const uint8_t* reversed, uint32_t count) {
  if (count == 16u) {
#if defined(__aarch64__)
    const uint8x16_t data = vld1q_u8(reversed);
    __asm__ volatile("str %q1, [%0]" : : "r"(destination), "w"(data) : "memory");
#else
    std::memcpy(destination, reversed, 16);
#endif
    return;
  }
  if (count >= 8u) {
    uint64_t value = 0;
    std::memcpy(&value, reversed, 8);
    reinterpret_cast<M2U64*>(destination)->value = value;
    destination += 8;
    reversed += 8;
    count -= 8u;
  }
  if (count >= 4u) {
    uint32_t value = 0;
    std::memcpy(&value, reversed, 4);
    reinterpret_cast<M2U32*>(destination)->value = value;
    destination += 4;
    reversed += 4;
    count -= 4u;
  }
  if (count >= 2u) {
    uint16_t value = 0;
    std::memcpy(&value, reversed, 2);
    reinterpret_cast<M2U16*>(destination)->value = value;
    destination += 2;
    reversed += 2;
    count -= 2u;
  }
  if (count != 0u) {
    *destination = *reversed;
  }
}

inline void M2VmxReverse(uint8_t* reversed, const uint8_t* vector) {
#if defined(__aarch64__)
  const uint8x16_t v = vrev64q_u8(vld1q_u8(vector));
  vst1q_u8(reversed, vextq_u8(v, v, 8));
#else
  for (unsigned i = 0; i < 16; ++i) {
    reversed[i] = vector[15u - i];
  }
#endif
}

inline void M2VmxStoreLeft(uint8_t* raw_dst, uint32_t ea, const uint8_t* vector) {
  alignas(16) uint8_t reversed[16];
  M2VmxReverse(reversed, vector);
  M2VmxStoreExact(raw_dst, reversed, 16u - (ea & 0xFu));
}

inline void M2VmxStoreRight(uint8_t* raw_dst_start, uint32_t count, const uint8_t* vector) {
  alignas(16) uint8_t reversed[16];
  M2VmxReverse(reversed, vector);
  M2VmxStoreExact(raw_dst_start, reversed + (16u - count), count);
}

#define M2_VMX_STORE_LEFT(base, address, vector) \
  M2VmxStoreLeft(REX_RAW_ADDR(address), uint32_t(address), (vector))
#define M2_VMX_STORE_RIGHT(base, address, vector)                                         \
  do {                                                                                    \
    const uint32_t m2_cnt_ = uint32_t(address) & 0xFu;                                    \
    if (m2_cnt_) M2VmxStoreRight(REX_RAW_ADDR(uint32_t(address) - m2_cnt_), m2_cnt_, (vector)); \
  } while (0)
#else
#define M2_VMX_STORE_LEFT(base, address, vector)                          \
  do {                                                                    \
    for (size_t i = 0; i < (16 - ((address) & 0xF)); i++)                 \
      REX_STORE_U8((address) + i, (vector)[15 - i]);                      \
  } while (0)
#define M2_VMX_STORE_RIGHT(base, address, vector)                         \
  do {                                                                    \
    for (size_t i = 0; i < ((address) & 0xF); i++)                        \
      REX_STORE_U8((address) - i - 1, (vector)[i]);                       \
  } while (0)
#endif
