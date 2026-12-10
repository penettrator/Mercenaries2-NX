#!/usr/bin/env python3
"""Host differential and ARM64 compile verification for Mega-Batch 1 (R1, R2, R3, C3).

Run in the pinned Docker toolchain:
  python3 tools/test_native_mega1.py
Or directly from Windows (invokes the pinned Docker container automatically).
"""
from pathlib import Path
import os
import subprocess
import sys

IMAGE = 'devkitpro/devkita64@sha256:1fc388c3a0d34bd2045a6dadcb1020e069d5f876a187fd705de14b4440c00282'
ROOT = Path(__file__).resolve().parents[1]


def extract_define_rex_func(rel_path: str, name: str, new_sig: str) -> str:
    text = (ROOT / rel_path).read_text(encoding='utf-8')
    marker = f'DEFINE_REX_FUNC({name}) {{'
    start = text.index(marker)
    end = text.find('\nDEFINE_REX_FUNC(', start + len(marker))
    body = text[start : end if end >= 0 else len(text)]
    return body.replace(f'DEFINE_REX_FUNC({name})', new_sig, 1)


def extract_between(rel_path: str, start_pat: str, end_pat: str) -> str:
    text = (ROOT / rel_path).read_text(encoding='utf-8')
    a = text.index(start_pat)
    b = text.index(end_pat, a)
    return text[a:b]


def main() -> int:
    if os.name == 'nt':
        cmd = [
            'docker',
            'run',
            '--rm',
            '-v',
            f'{ROOT}:/work',
            '-w',
            '/work',
            IMAGE,
            'python3',
            'tools/test_native_mega1.py',
        ]
        return subprocess.run(cmd, check=False).returncode

    out = ROOT / 'out/mega-batch-1/host-tests'
    out.mkdir(parents=True, exist_ok=True)

    ref_copy = extract_define_rex_func(
        'app/generated/default/mercenaries2_recomp.128.cpp',
        'sub_82594D28',
        'void RefCopyBlocks64(PPCContext& ctx, uint8_t* base)',
    )
    ref_audio = extract_define_rex_func(
        'app/generated/default/mercenaries2_recomp.4.cpp',
        'sub_82889B08',
        'void RefAudioGainMix(PPCContext& ctx, uint8_t* base)',
    )
    ref_xform = extract_define_rex_func(
        'app/generated/default/mercenaries2_recomp.14.cpp',
        'sub_825AEE08',
        'void RefTransformVec3Mat4DivW(PPCContext& ctx, uint8_t* base)',
    )

    last_tb_struct = extract_between(
        'app/src/native/native_renderer.cpp',
        '  struct LastTextureBinding {',
        '  uint64_t tb_fast_hits = 0',
    )

    test_cpp = out / 'mega1_host_test.cpp'
    test_exe = out / 'mega1_host_test'
    arm_obj = out / 'mega1_arm64_check.o'
    arm_cpp = out / 'mega1_arm64_check.cpp'

    src = r'''
#include <rex/ppc/context.h>
#include <rex/ppc/intrinsics.h>
#define MERCENARIES2_ARM_VMX 0
#include "app/src/arm_vmx_helpers.h"
#include "app/src/native/native_ring_fastpaths.h"
#include "app/src/native_guest_kernels.h"

#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <random>
#include <unordered_map>
#include <vector>

static inline uint64_t TestLoadBe64(const uint8_t* p) {
  uint64_t v = 0;
  std::memcpy(&v, p, sizeof(v));
  return __builtin_bswap64(v);
}
static inline void TestStoreBe32(uint8_t* p, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, sizeof(v));
}
static inline void TestStoreBe64(uint8_t* p, uint64_t v) {
  v = __builtin_bswap64(v);
  std::memcpy(p, &v, sizeof(v));
}
#define REX_FUNC_PROLOGUE() ((void)0)
#define REX_PHYS_HOST_OFFSET(addr) 0u
#define REX_RAW_ADDR(x) (base + (uint32_t)(x))
#define REX_LOAD_U64(x) TestLoadBe64(base + (uint32_t)(x))
#define REX_STORE_U32(x, y) TestStoreBe32(base + (uint32_t)(x), uint32_t(y))
#define REX_STORE_U64(x, y) TestStoreBe64(base + (uint32_t)(x), uint64_t(y))

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wtype-limits"
__REF_COPY__
__REF_AUDIO__
__REF_XFORM__
#pragma GCC diagnostic pop

static uint32_t LoadBe32Host(const uint8_t* p) {
  uint32_t v = 0;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}

static void StoreBe32Host(uint8_t* p, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}

static void StoreF32BeHost(uint8_t* p, float f) {
  uint32_t u = 0;
  std::memcpy(&u, &f, 4);
  StoreBe32Host(p, u);
}

static void TestR1WriteConstantRegisters() {
  std::mt19937_64 rng(0x52314650ULL);
  constexpr uint32_t kRegCount = 0x5000;
  std::vector<uint32_t> reg_ref(kRegCount), reg_fast(kRegCount);
  std::vector<uint8_t> buf(4096 + 64);

  auto run_ref = [&](uint32_t index, uint32_t count, const uint8_t* src) {
    bool vs_float = false, ps_float = false, bool_loop = false;
    uint32_t fetch_slots = 0;
    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t r = index + i;
      const uint32_t v = LoadBe32Host(src + size_t(i) * 4u);
      if (reg_ref[r] == v) continue;
      reg_ref[r] = v;
      if (r < 0x4400u) vs_float = true;
      else if (r < 0x4800u) ps_float = true;
      else if (r < 0x48C0u) fetch_slots |= 1u << ((r - 0x4800u) / 6u);
      else bool_loop = true;
    }
    return std::tuple{vs_float, ps_float, bool_loop, fetch_slots};
  };

  unsigned cases = 0;
  for (unsigned t = 0; t < 10000; ++t) {
    if (t % 250 == 0) {
      for (uint32_t i = 0x4000; i < 0x4928; ++i) {
        const uint32_t init = uint32_t(rng());
        reg_ref[i] = init;
        reg_fast[i] = init;
      }
    }
    uint32_t index = 0x4000u + uint32_t(rng() % (0x4928u - 0x4000u));
    uint32_t max_count = 0x4928u - index;
    uint32_t count = 1u + uint32_t(rng() % std::min<uint32_t>(max_count, 64u));
    if (t < 64) {
      // Boundary transitions around 0x4400, 0x4800, 0x48C0, 0x4928
      static const uint32_t kAnchors[] = {0x4000u, 0x43FCu, 0x43FEu, 0x47FCu, 0x47FEu, 0x48BCu, 0x48BEu, 0x4920u};
      index = kAnchors[t % 8u];
      count = std::min<uint32_t>(0x4928u - index, 1u + (t / 8u) * 3u);
    }
    const uint32_t misalign = uint32_t(rng() % 16u);
    uint8_t* src = buf.data() + misalign;
    for (uint32_t i = 0; i < count; ++i) {
      uint32_t val = (rng() % 3 == 0) ? uint32_t(rng()) : reg_ref[index + i];
      if (t % 7 == 0) val = reg_ref[index + i];  // all-equal block test
      StoreBe32Host(src + size_t(i) * 4u, val);
    }
    auto [rvs, rps, rbl, rfs] = run_ref(index, count, src);
    const auto fast = mercs2::native_fast::WriteConstantRegistersContiguous(
        reg_fast.data(), index, count, src);
    assert(reg_ref == reg_fast);
    assert(fast.vs_float == rvs);
    assert(fast.ps_float == rps);
    assert(fast.bool_loop == rbl);
    assert(fast.fetch_slots == rfs);
    assert(fast.total_words == count);
    if (t % 7 == 0) assert(fast.skipped_words == count);
    ++cases;
  }
  std::printf("PASS R1 WriteConstantRegistersContiguous: %u cases\n", cases);
  std::fflush(stdout);
}

namespace mock_r2r3 {
using VulkanShader = int;
using PipelineLayout = int;
using VkDescriptorSet = uint64_t;
using VkDeviceSize = uint64_t;
namespace xenos {
enum class Endian : uint32_t { kNone = 0, k8in16 = 1, k8in32 = 2, k16in32 = 3 };
}
__LAST_TB_IB_STRUCTS__
}  // namespace mock_r2r3

static void TestR2R3LastBindingAndIndexFastpaths() {
  using namespace mock_r2r3;

  std::mt19937_64 rng(0x52325233ULL);
  uint32_t registers[0x5000] = {};
  uint32_t texture_fetch_since_draw = 0;

  uint64_t frame = 1, submission = 1, set_gen = 1, answers_epoch = 1, views_epoch = 1;
  uint64_t stream_head = 0x10000;
  constexpr uint64_t kStreamSize = 4u * 1024u * 1024u;

  struct CachedIbEntry {
    uint32_t dma_base, bytes;
    xenos::Endian endian;
    bool reset;
    uint32_t reset_index;
    uint64_t frame, pos, offset;
  };
  std::unordered_map<uint64_t, CachedIbEntry> ib_ranges;

  auto slot_mask_for_shaders = [&](int vs, int ps) -> uint32_t {
    uint32_t mask = 0;
    mask |= 1u << ((vs * 3) & 31);
    if (ps) mask |= 1u << (((ps * 5) + 7) & 31);
    return mask;
  };

  auto compute_tb_answer = [&](int vs, int ps, int layout, uint32_t slot_mask) -> std::pair<uint32_t, std::array<uint64_t, 2>> {
    uint64_t h = uint64_t(vs) * 0x9e3779b97f4a7c15ULL ^ (uint64_t(ps) << 17) ^
                 (uint64_t(layout) << 33) ^ (answers_epoch << 7) ^ (views_epoch << 13) ^ set_gen;
    for (uint32_t s = 0; s < 32; ++s) {
      if (slot_mask & (1u << s)) {
        for (uint32_t w = 0; w < 6; ++w) {
          h = (h * 1315423911ULL) ^ registers[0x4800u + s * 6u + w];
        }
      }
    }
    return {slot_mask, {h | 1ULL, (h ^ 0xA5A5A5A5ULL) | 2ULL}};
  };

  unsigned r2_hits = 0, r3_hits = 0;
  for (unsigned step = 0; step < 10000; ++step) {
    // Simulate register writes between draws
    uint32_t num_writes = uint32_t(rng() % 4u);
    for (uint32_t w = 0; w < num_writes; ++w) {
      uint32_t slot = uint32_t(rng() % 32u);
      uint32_t reg = 0x4800u + slot * 6u + uint32_t(rng() % 6u);
      uint32_t val = uint32_t(rng() % 8u);
      if (registers[reg] != val) {
        registers[reg] = val;
        texture_fetch_since_draw |= (1u << slot);
      }
    }
    if (step % 150 == 0) ++frame;
    if (step % 70 == 0) ++submission;
    if (step % 210 == 0) ++set_gen;
    if (step % 170 == 0) ++answers_epoch;
    if (step % 130 == 0) ++views_epoch;

    const int vs = 1 + int(rng() % 3);
    const int ps = int(rng() % 3);
    const int layout = 1 + int(rng() % 2);
    const uint32_t slot_mask = slot_mask_for_shaders(vs, ps);

    // Production R2 check
    const uint32_t written_slots = texture_fetch_since_draw;
    if (written_slots) {
      if (written_slots & last_tb.slot_mask) last_tb.valid = false;
      texture_fetch_since_draw = 0;
    }
    uint32_t got_mask = 0;
    std::array<uint64_t, 2> got_sets{};
    if (last_tb.valid && last_tb.vs == reinterpret_cast<const VulkanShader*>(uintptr_t(vs)) &&
        last_tb.ps == (ps ? reinterpret_cast<const VulkanShader*>(uintptr_t(ps)) : nullptr) &&
        last_tb.layout == reinterpret_cast<const PipelineLayout*>(uintptr_t(layout)) &&
        last_tb.frame == frame && last_tb.submission == submission &&
        last_tb.set_generation == set_gen && last_tb.answers_epoch == answers_epoch &&
        last_tb.views_epoch == views_epoch) {
      ++r2_hits;
      got_mask = last_tb.used_mask;
      got_sets = {last_tb.sets[0], last_tb.sets[1]};
    } else {
      auto ans = compute_tb_answer(vs, ps, layout, slot_mask);
      got_mask = ans.first;
      got_sets = ans.second;
      last_tb.valid = true;
      last_tb.vs = reinterpret_cast<const VulkanShader*>(uintptr_t(vs));
      last_tb.ps = ps ? reinterpret_cast<const VulkanShader*>(uintptr_t(ps)) : nullptr;
      last_tb.layout = reinterpret_cast<const PipelineLayout*>(uintptr_t(layout));
      last_tb.frame = frame;
      last_tb.submission = submission;
      last_tb.set_generation = set_gen;
      last_tb.answers_epoch = answers_epoch;
      last_tb.views_epoch = views_epoch;
      last_tb.slot_mask = slot_mask;
      last_tb.used_mask = got_mask;
      last_tb.sets[0] = got_sets[0];
      last_tb.sets[1] = got_sets[1];
    }
    auto expected = compute_tb_answer(vs, ps, layout, slot_mask);
    assert(got_mask == expected.first && got_sets == expected.second);

    // Production R3 check
    const uint32_t dma_base = 0x80000000u + uint32_t((rng() % 4u) * 0x1000u);
    const uint32_t bytes = 128u + uint32_t((rng() % 3u) * 64u);
    const xenos::Endian endian = xenos::Endian(rng() % 2u);
    const bool reset_enabled = (rng() % 2u) != 0;
    const uint32_t reset_index = reset_enabled ? 0xFFFFu : 0u;
    stream_head += (rng() % 11u == 0) ? (kStreamSize / 2u + 16u) : 64u;

    uint64_t fast_offset = UINT64_MAX;
    if (last_ib.valid && last_ib.dma_base == dma_base && last_ib.bytes == bytes &&
        last_ib.index_endian == endian && last_ib.reset_enabled == reset_enabled &&
        last_ib.reset_index == reset_index && last_ib.frame == frame &&
        last_ib.submission == submission &&
        stream_head - last_ib.stream_pos < kStreamSize / 2u) {
      fast_offset = last_ib.index_offset;
      ++r3_hits;
    } else {
      const uint64_t ib_key = (uint64_t(dma_base) << 32) | bytes;
      auto it = ib_ranges.find(ib_key);
      if (it != ib_ranges.end() && it->second.endian == endian &&
          it->second.reset == reset_enabled && it->second.reset_index == reset_index &&
          it->second.frame == frame && stream_head - it->second.pos < kStreamSize / 2u) {
        fast_offset = it->second.offset;
      } else {
        const uint64_t pos = stream_head;
        stream_head += bytes;
        fast_offset = pos % kStreamSize;
        ib_ranges[ib_key] = {dma_base, bytes, endian, reset_enabled, reset_index, frame, pos, fast_offset};
      }
      last_ib = {true, dma_base, bytes, endian, reset_enabled, reset_index, frame, submission,
                 stream_head - bytes, fast_offset};
    }
    const uint64_t ib_key = (uint64_t(dma_base) << 32) | bytes;
    const auto& gt = ib_ranges.at(ib_key);
    assert(fast_offset == gt.offset);
  }
  assert(r2_hits > 100 && r3_hits > 100);
  std::printf("PASS R2+R3 fastpath equivalence: 10000 sequences (r2_hits=%u, r3_hits=%u)\n", r2_hits, r3_hits);
  std::fflush(stdout);
}

static void TestC3Kernels() {
  auto mem_ref = std::make_unique<std::array<uint8_t, 65536>>();
  auto mem_nat = std::make_unique<std::array<uint8_t, 65536>>();
  unsigned cases = 0;

  // 1) All 128 KernelFixture cases per kernel
  for (unsigned k = 0; k < 3; ++k) {
    for (unsigned t = 0; t < 128; ++t) {
      PPCContext ctx_ref{}, ctx_nat{};
      mercs2::kernels::KernelFixture(ctx_ref, mem_ref->data(), t, k);
      std::memcpy(&ctx_nat, &ctx_ref, sizeof(ctx_ref));
      *mem_nat = *mem_ref;
      if (k == 0) {
        RefCopyBlocks64(ctx_ref, mem_ref->data());
        mercs2::kernels::CopyBlocks64(ctx_nat, mem_nat->data());
      } else if (k == 1) {
        RefAudioGainMix(ctx_ref, mem_ref->data());
        mercs2::kernels::AudioGainMix(ctx_nat, mem_nat->data());
      } else {
        RefTransformVec3Mat4DivW(ctx_ref, mem_ref->data());
        mercs2::kernels::TransformVec3Mat4DivW(ctx_nat, mem_nat->data());
      }
      if (std::memcmp(&ctx_ref, &ctx_nat, sizeof(ctx_ref)) != 0 || *mem_ref != *mem_nat) {
        const auto* pr = reinterpret_cast<const uint8_t*>(&ctx_ref);
        const auto* pn = reinterpret_cast<const uint8_t*>(&ctx_nat);
        for (size_t off = 0; off < sizeof(ctx_ref); ++off) {
          if (pr[off] != pn[off]) {
            std::printf("  ctx diff at byte %zu: ref=%02X nat=%02X\n", off, pr[off], pn[off]);
            break;
          }
        }
        std::printf("FAIL KernelFixture kernel=%u test=%u ctx=%d mem=%d\n",
                    k, t, std::memcmp(&ctx_ref, &ctx_nat, sizeof(ctx_ref)),
                    *mem_ref == *mem_nat ? 0 : 1);
        std::fflush(stdout);
        std::abort();
      }
      ++cases;
    }
  }

  // 2) 2000 extra randomized + boundary cases per kernel (6000 cases)
  std::mt19937_64 rng(0x43334B33ULL);
  for (unsigned k = 0; k < 3; ++k) {
    for (unsigned t = 0; t < 2000; ++t) {
      mem_ref->fill(0x5A);
      PPCContext ctx_ref{};
      ctx_ref.fpscr.InitHost();
      for (unsigned i = 0; i < 32; ++i) {
        uint64_t v = rng();
        std::memcpy(reinterpret_cast<uint8_t*>(&ctx_ref.r0) + i * sizeof(ctx_ref.r0), &v, 8);
      }
      ctx_ref.r1.u64 = 64000;
      if (k == 0) {
        const uint32_t obj = 512u + uint32_t(rng() % 512u);
        const uint32_t idx = uint32_t(rng() % 16u);
        const uint32_t count = uint32_t(rng() % 24u);
        const uint32_t src = 16384u + uint32_t(rng() % 32u);
        for (uint32_t i = 0; i < 4096; ++i) (*mem_ref)[src + i] = uint8_t(rng());
        for (uint32_t i = 0; i < 4096; ++i) (*mem_ref)[obj + i] = uint8_t(rng());
        ctx_ref.r3.u64 = (rng() << 32) | obj;
        ctx_ref.r4.u64 = (rng() << 32) | idx;
        ctx_ref.r5.u64 = (t % 13 == 0 && count >= 2) ? (obj + ((idx + 120u) << 4) + 16u) : ((rng() << 32) | src);
        ctx_ref.r6.u64 = (rng() << 32) | count;
        ctx_ref.r7.u64 = rng();
      } else if (k == 1) {
        const uint32_t nf = uint32_t(rng() % 65u);
        const uint32_t dst = 4096u + uint32_t((rng() % 8u) * 4u);
        const uint32_t src = (t % 11 == 0) ? dst : (16384u + uint32_t((rng() % 8u) * 4u));
        const uint32_t gptr = 2048u + uint32_t((rng() % 4u) * 4u);
        const uint32_t dptr = 2560u + uint32_t((rng() % 4u) * 4u);
        for (uint32_t i = 0; i < 96u; ++i) {
          StoreF32BeHost(mem_ref->data() + (dst & ~0xFu) + i * 4u, float(int32_t(rng() % 2000) - 1000) * 0.01f);
          StoreF32BeHost(mem_ref->data() + (src & ~0xFu) + i * 4u, float(int32_t(rng() % 2000) - 1000) * 0.01f);
        }
        for (uint32_t i = 0; i < 4u; ++i) {
          StoreF32BeHost(mem_ref->data() + (gptr & ~0xFu) + i * 4u, float(int32_t(rng() % 400) - 200) * 0.01f);
          StoreF32BeHost(mem_ref->data() + (dptr & ~0xFu) + i * 4u, float(int32_t(rng() % 100) - 50) * 0.001f);
        }
        ctx_ref.r3.u64 = (rng() << 32) | dst;
        ctx_ref.r4.u64 = (rng() << 32) | src;
        ctx_ref.r5.u64 = (rng() << 32) | gptr;
        ctx_ref.r6.u64 = (rng() << 32) | dptr;
        ctx_ref.r7.u64 = (rng() << 32) | nf;
      } else {
        const uint32_t dst = 4096u + uint32_t(rng() % 32u);
        const uint32_t vptr = 8192u + uint32_t(rng() % 32u);
        const uint32_t mptr = 12288u + uint32_t(rng() % 32u);
        for (uint32_t i = 0; i < 12u; ++i) {
          StoreF32BeHost(mem_ref->data() + vptr + i * 4u, float(int32_t(rng() % 4000) - 2000) * 0.05f);
        }
        for (uint32_t i = 0; i < 24u; ++i) {
          StoreF32BeHost(mem_ref->data() + mptr + i * 4u, float(int32_t(rng() % 4000) - 2000) * 0.025f);
        }
        if (t % 29 == 0) StoreF32BeHost(mem_ref->data() + mptr + 15u * 4u, 0.0f);
        if (t % 37 == 0) StoreF32BeHost(mem_ref->data() + vptr, std::numeric_limits<float>::quiet_NaN());
        ctx_ref.r3.u64 = (rng() << 32) | dst;
        ctx_ref.r4.u64 = (rng() << 32) | vptr;
        ctx_ref.r5.u64 = (rng() << 32) | mptr;
      }
      PPCContext ctx_nat{};
      std::memcpy(&ctx_nat, &ctx_ref, sizeof(ctx_ref));
      *mem_nat = *mem_ref;
      if (k == 0) {
        RefCopyBlocks64(ctx_ref, mem_ref->data());
        mercs2::kernels::CopyBlocks64(ctx_nat, mem_nat->data());
      } else if (k == 1) {
        RefAudioGainMix(ctx_ref, mem_ref->data());
        mercs2::kernels::AudioGainMix(ctx_nat, mem_nat->data());
      } else {
        RefTransformVec3Mat4DivW(ctx_ref, mem_ref->data());
        mercs2::kernels::TransformVec3Mat4DivW(ctx_nat, mem_nat->data());
      }
      if (std::memcmp(&ctx_ref, &ctx_nat, sizeof(ctx_ref)) != 0 || *mem_ref != *mem_nat) {
        const auto* pr = reinterpret_cast<const uint8_t*>(&ctx_ref);
        const auto* pn = reinterpret_cast<const uint8_t*>(&ctx_nat);
        for (size_t off = 0; off < sizeof(ctx_ref); ++off) {
          if (pr[off] != pn[off]) {
            std::printf("  ctx diff at byte %zu: ref=%02X nat=%02X (r3=%016llX r4=%016llX r5=%016llX r6=%016llX r7=%016llX r9=%016llX r10=%016llX r11=%016llX)\n",
                        off, pr[off], pn[off],
                        (unsigned long long)ctx_ref.r3.u64, (unsigned long long)ctx_ref.r4.u64,
                        (unsigned long long)ctx_ref.r5.u64, (unsigned long long)ctx_ref.r6.u64,
                        (unsigned long long)ctx_ref.r7.u64, (unsigned long long)ctx_ref.r9.u64,
                        (unsigned long long)ctx_ref.r10.u64, (unsigned long long)ctx_ref.r11.u64);
            break;
          }
        }
        std::printf("FAIL random kernel=%u test=%u ctx=%d mem=%d\n",
                    k, t, std::memcmp(&ctx_ref, &ctx_nat, sizeof(ctx_ref)),
                    *mem_ref == *mem_nat ? 0 : 1);
        std::fflush(stdout);
        std::abort();
      }
      ++cases;
    }
  }
  std::printf("PASS C3 CopyBlocks64 + AudioGainMix + TransformVec3Mat4DivW: %u cases (full PPCContext + 64KiB memcmp)\n", cases);
}

int main() {
  TestR1WriteConstantRegisters();
  TestR2R3LastBindingAndIndexFastpaths();
  TestC3Kernels();
  return 0;
}
'''
    src = (
        src.replace('__REF_COPY__', ref_copy)
        .replace('__REF_AUDIO__', ref_audio)
        .replace('__REF_XFORM__', ref_xform)
        .replace('__LAST_TB_IB_STRUCTS__', last_tb_struct)
    )
    test_cpp.write_text(src, encoding='utf-8')

    subprocess.run(
        [
            'g++',
            '-std=c++23',
            '-O2',
            '-no-pie',
            '-ffp-contract=off',
            '-Wall',
            '-Wextra',
            '-Werror',
            '-Wno-misleading-indentation',
            '-Wno-ignored-attributes',
            '-fsanitize=address,undefined',
            '-I' + str(ROOT),
            '-I' + str(ROOT / 'reference/masseffect-nx/sdk/include'),
            '-I' + str(ROOT / 'reference/masseffect-nx/sdk/thirdparty/simde'),
            str(test_cpp),
            '-o',
            str(test_exe),
        ],
        check=True,
        timeout=60,
    )
    subprocess.run(
        [str(test_exe)],
        check=True,
        timeout=60,
        env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0:abort_on_error=1'},
    )

    # Verify ARM64 __aarch64__ NEON headers compile cleanly with -Wall -Wextra -Werror
    arm_cpp.write_text(
        '''
#include <rex/ppc/context.h>
#include "app/src/native/native_ring_fastpaths.h"
#include "app/src/native_guest_kernels.h"

void CheckArm64Linkage(uint32_t* regs, uint32_t idx, uint32_t cnt, const uint8_t* src,
                       PPCContext& ctx, uint8_t* base) {
  (void)mercs2::native_fast::WriteConstantRegistersContiguous(regs, idx, cnt, src);
  mercs2::kernels::CopyBlocks64(ctx, base);
  mercs2::kernels::AudioGainMix(ctx, base);
  mercs2::kernels::TransformVec3Mat4DivW(ctx, base);
}
''',
        encoding='utf-8',
    )
    arm_gxx = Path('/opt/devkitpro/devkitA64/bin/aarch64-none-elf-g++')
    if arm_gxx.exists():
        subprocess.run(
            [
                str(arm_gxx),
                '-std=c++23',
                '-O2',
                '-ffp-contract=off',
                '-Wall',
                '-Wextra',
                '-Werror',
                '-mcpu=cortex-a57',
                '-D__SWITCH__',
                '-I/opt/devkitpro/libnx/include',
                '-I' + str(ROOT),
                '-I' + str(ROOT / 'reference/masseffect-nx/sdk/include'),
                '-I' + str(ROOT / 'reference/masseffect-nx/sdk/thirdparty/simde'),
                '-c',
                str(arm_cpp),
                '-o',
                str(arm_obj),
            ],
            check=True,
        )
        print('PASS ARM64 __aarch64__ NEON headers compile (-Wall -Wextra -Werror)')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
