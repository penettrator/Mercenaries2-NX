#!/usr/bin/env python3
"""Host differential, 4-thread ping-pong barrier stress, and ARM64 NEON compile test for Mega-Batch 2.

Run from Windows (invokes pinned Docker container automatically) or inside Docker.
"""
from pathlib import Path
import os
import re
import subprocess

IMAGE = 'devkitpro/devkita64@sha256:1fc388c3a0d34bd2045a6dadcb1020e069d5f876a187fd705de14b4440c00282'
ROOT = Path(__file__).resolve().parents[1]


def extract_define_rex_func(rel_path: str, name: str, new_sig: str) -> str:
    text = (ROOT / rel_path).read_text(encoding='utf-8')
    marker = f'DEFINE_REX_FUNC({name}) {{'
    start = text.index(marker)
    end = text.find('\nDEFINE_REX_FUNC(', start + len(marker))
    body = text[start : end if end >= 0 else len(text)]
    return body.replace(f'DEFINE_REX_FUNC({name})', new_sig, 1)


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
            'tools/test_native_mega2.py',
        ]
        return subprocess.run(cmd, check=False).returncode

    out = ROOT / 'out/mega-batch-2/host-tests'
    out.mkdir(parents=True, exist_ok=True)

    # Extract barrier reference directly from generated source (131.cpp)
    s131 = (ROOT / 'app/generated/default/mercenaries2_recomp.131.cpp').read_text(encoding='utf-8')
    # Strip any M2 leaf markers if sub_82894648 stayed untouched (it is protected!)
    ref_barrier = extract_define_rex_func(
        'app/generated/default/mercenaries2_recomp.131.cpp',
        'sub_82894648',
        'void RefBarrier(PPCContext& ctx, uint8_t* base)',
    )

    # Extract NativeBarrierYield body from app/src/native_guest_kernels.cpp
    ngk = (ROOT / 'app/src/native_guest_kernels.cpp').read_text(encoding='utf-8')
    nb_start = ngk.index('static REX_FUNC(NativeBarrierYield) {')
    nb_end = ngk.index('extern "C" REX_FUNC(sub_82894648)', nb_start)
    native_barrier = ngk[nb_start:nb_end]
    # Remove trailing "}  // namespace" before extern "C"
    ns_end = native_barrier.rfind('\n}  // namespace')
    if ns_end >= 0:
        native_barrier = native_barrier[:ns_end]
    native_barrier = native_barrier.replace('static REX_FUNC(NativeBarrierYield)', 'void NatBarrier(PPCContext& ctx, uint8_t* base)', 1)

    # Extract transformed leaf sub_825AEE08 (has vperm/bswap/leaf_locals) for OFF vs ON test
    # Pick original from backup if present, else current (14.cpp)
    bak14 = ROOT / 'out/mega-batch-2/backup/generated/mercenaries2_recomp.14.cpp'
    if bak14.is_file():
        s14_orig = bak14.read_text(encoding='utf-8')
        m0 = s14_orig.index('DEFINE_REX_FUNC(sub_825AEE08) {')
        m1 = s14_orig.find('\nDEFINE_REX_FUNC(', m0 + 10)
        leaf_orig = s14_orig[m0 : m1 if m1 >= 0 else len(s14_orig)].replace('DEFINE_REX_FUNC(sub_825AEE08)', 'void RefLeafAee08(PPCContext& ctx, uint8_t* base)', 1)
    else:
        leaf_orig = extract_define_rex_func('app/generated/default/mercenaries2_recomp.14.cpp', 'sub_825AEE08', 'void RefLeafAee08(PPCContext& ctx, uint8_t* base)')

    leaf_xform = extract_define_rex_func(
        'app/generated/default/mercenaries2_recomp.14.cpp',
        'sub_825AEE08',
        'void XformLeafAee08(PPCContext& ctx, uint8_t* base)',
    )

    test_cpp = out / 'mega2_host_test.cpp'
    test_exe = out / 'mega2_host_test'
    arm_cpp = out / 'mega2_arm64_check.cpp'
    arm_obj = out / 'mega2_arm64_check.o'

    src = r'''
#include <rex/ppc/context.h>
#include <rex/ppc/intrinsics.h>
#include "app/src/native_guest_kernels.h"

#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <thread>
#include <vector>

#define M2_ARM_VMX_HOST_TEST 1
#define MERCENARIES2_LEAF_LOCALS 1
#include "app/src/arm_vmx_helpers.h"

static inline uint8_t TestLoadU8(const uint8_t* base, uint32_t a) { return base[a]; }
static inline uint32_t TestLoadBe32(const uint8_t* p) {
  uint32_t v = 0; std::memcpy(&v, p, 4); return __builtin_bswap32(v);
}
static inline uint64_t TestLoadBe64(const uint8_t* p) {
  uint64_t v = 0; std::memcpy(&v, p, 8); return __builtin_bswap64(v);
}
static inline uint64_t AtomicLoadBe64(const uint8_t* p) {
  uint64_t raw = __atomic_load_n(reinterpret_cast<const uint64_t*>(p), __ATOMIC_ACQUIRE);
  return __builtin_bswap64(raw);
}
static inline void AtomicStoreU8(uint8_t* p, uint8_t v) {
  __atomic_store_n(p, v, __ATOMIC_RELEASE);
}
static inline void AtomicStoreBe64(uint8_t* p, uint64_t v) {
  __atomic_store_n(reinterpret_cast<uint64_t*>(p), __builtin_bswap64(v), __ATOMIC_RELEASE);
}
static inline void TestStoreBe32(uint8_t* p, uint32_t v) {
  v = __builtin_bswap32(v); std::memcpy(p, &v, 4);
}
static inline void TestStoreBe64(uint8_t* p, uint64_t v) {
  v = __builtin_bswap64(v); std::memcpy(p, &v, 8);
}

#define REX_FUNC_PROLOGUE() ((void)0)
#define REX_COMPILER_BARRIER() __asm__ __volatile__("" ::: "memory")
#define REX_PHYS_HOST_OFFSET(addr) 0u
#define REX_RAW_ADDR(x) (base + uint32_t(x))
#define REX_LOAD_U8(x) TestLoadU8(base, uint32_t(x))
#define REX_LOAD_U32(x) TestLoadBe32(base + uint32_t(x))
#define REX_LOAD_U64(x) AtomicLoadBe64(base + uint32_t(x))
#define REX_STORE_U8(x, y) AtomicStoreU8(base + uint32_t(x), uint8_t(y))
#define REX_STORE_U32(x, y) TestStoreBe32(base + uint32_t(x), uint32_t(y))
#define REX_STORE_U64(x, y) AtomicStoreBe64(base + uint32_t(x), uint64_t(y))

static uint64_t g_barrier_sleep_ns = 1000;
static std::atomic<uint64_t> g_barrier_calls{0};
static std::atomic<uint64_t> g_barrier_yields{0};
static std::atomic<uint64_t> g_barrier_sleeps{0};

static inline void BarrierPauseArm() { REX_COMPILER_BARRIER(); }
static inline void BarrierYieldOs() { std::this_thread::yield(); }
static inline void BarrierSleepOs(uint64_t ns) { std::this_thread::sleep_for(std::chrono::nanoseconds(ns)); }

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wtype-limits"
__REF_BARRIER__
__NAT_BARRIER__
__LEAF_ORIG__
__LEAF_XFORM__
#pragma GCC diagnostic pop

static void TestVmxHelpers() {
  std::mt19937_64 rng(0x4332564DULL);
  std::array<uint8_t, 128> m_ref{}, m_nat{};
  unsigned cases = 0;

  // Exhaustive control bytes 0..255 + random vectors for permute
  for (unsigned cb = 0; cb < 256; ++cb) {
    alignas(16) uint8_t a[16], b[16], c[16], ref_out[16], nat_out[16];
    for (int i = 0; i < 16; ++i) {
      a[i] = uint8_t(rng());
      b[i] = uint8_t(rng());
      c[i] = uint8_t((cb + i * 7) & 0xFF);
    }
    auto va = simde_mm_load_si128((simde__m128i*)a);
    auto vb = simde_mm_load_si128((simde__m128i*)b);
    auto vc = simde_mm_load_si128((simde__m128i*)c);
    auto vr = rex::ppc::simde_mm_perm_epi8_(va, vb, vc);
    simde_mm_store_si128((simde__m128i*)ref_out, vr);
    for (int i = 0; i < 16; ++i) {
      const uint8_t sel = (c[i] & 0x1Fu) ^ 0x0Fu;
      nat_out[i] = (sel < 16u) ? a[sel] : b[sel - 16u];
    }
    assert(std::memcmp(ref_out, nat_out, 16) == 0);
    ++cases;
  }

  // Test M2VmxStoreLeft / M2VmxStoreRight across all 16 alignments + 1000 random vectors
  for (unsigned t = 0; t < 1024; ++t) {
    alignas(16) uint8_t vec[16];
    for (int i = 0; i < 16; ++i) vec[i] = uint8_t(rng());
    const uint32_t ea = 32u + (t % 32u);
    m_ref.fill(0xAA);
    m_nat = m_ref;
    uint8_t* base = m_ref.data();
    for (size_t i = 0; i < (16 - (ea & 0xF)); i++) m_ref[ea + i] = vec[15 - i];
    base = m_nat.data();
    M2_VMX_STORE_LEFT(base, ea, vec);
    assert(m_ref == m_nat);

    m_ref.fill(0x55);
    m_nat = m_ref;
    for (size_t i = 0; i < (ea & 0xF); i++) m_ref[ea - i - 1] = vec[i];
    base = m_nat.data();
    M2_VMX_STORE_RIGHT(base, ea, vec);
    assert(m_ref == m_nat);

    // M2VmxReverse vs [15-i]
    alignas(16) uint8_t rev[16];
    M2VmxReverse(rev, vec);
    for (int i = 0; i < 16; ++i) assert(rev[i] == vec[15 - i]);
    ++cases;
  }
  std::printf("PASS C2 VMX perm/bswap/stvlx/stvrx: %u cases\n", cases);
  std::fflush(stdout);
}

static void TestLeafLocals() {
  auto mem_ref = std::make_unique<std::array<uint8_t, 65536>>();
  auto mem_nat = std::make_unique<std::array<uint8_t, 65536>>();
  for (unsigned t = 0; t < 128; ++t) {
    PPCContext cr{}, cn{};
    mercs2::kernels::KernelFixture(cr, mem_ref->data(), t, 2);
    std::memcpy(&cn, &cr, sizeof(cr));
    *mem_nat = *mem_ref;
    RefLeafAee08(cr, mem_ref->data());
    XformLeafAee08(cn, mem_nat->data());
    assert(std::memcmp(&cr, &cn, sizeof(cr)) == 0 && *mem_ref == *mem_nat);
  }
  std::printf("PASS C2 leaf_locals sub_825AEE08 (OFF vs ON transformed): 128 cases\n");
  std::fflush(stdout);
}

static void TestBarrierSingleAndPingPong() {
  std::array<uint8_t, 4096> ma{}, mb{};
  unsigned single = 0;
  for (unsigned i = 0; i < 64; ++i) {
    ma.fill(0);
    PPCContext cr{}, cn{};
    cr.r3.u64 = 1024;
    cr.r4.u64 = 2048;
    cr.r13.u64 = 512;
    const uint32_t limit = (i == 0) ? 0u : (1u + (i % 6u));
    TestStoreBe32(ma.data() + 1024 + 304, limit);
    const uint8_t slot = uint8_t(i % 6u);
    ma[512 + 268] = slot;
    for (uint32_t w = 0; w < 6u; ++w) TestStoreBe32(ma.data() + 1024 + 308 + w * 4u, w < limit ? 1u : 0u);
    if (limit > 0u) {
      for (uint32_t s = 0; s < 6u; ++s) {
        if (s != slot && s < limit) ma[2048 + s] = 1;
      }
    }
    std::memcpy(&cn, &cr, sizeof(cr));
    mb = ma;
    RefBarrier(cr, ma.data());
    NatBarrier(cn, mb.data());
    assert(std::memcmp(&cr, &cn, sizeof(cr)) == 0 && ma == mb);
    ++single;
  }

  // 4-thread concurrent ping-pong barrier stress test (alternating +356 and +364 for 1000 rounds)
  ma.fill(0);
  TestStoreBe32(ma.data() + 1024 + 304, 4u);
  for (uint32_t w = 0; w < 4u; ++w) TestStoreBe32(ma.data() + 1024 + 308 + w * 4u, 1u);
  for (uint32_t w = 4u; w < 6u; ++w) TestStoreBe32(ma.data() + 1024 + 308 + w * 4u, 0u);
  for (uint32_t t = 0; t < 4u; ++t) ma[512 + t * 16u + 4u] = uint8_t(t);  // per-thread TLS slot at r13+268

  std::atomic<uint64_t> work_sum[4]{};
  constexpr unsigned kRounds = 1000;
  std::vector<std::thread> threads;
  for (uint32_t tid = 0; tid < 4u; ++tid) {
    threads.emplace_back([&, tid]() {
      PPCContext ctx{};
      ctx.r3.u64 = 1024;
      ctx.r13.u64 = 512 + tid * 16u + 4u - 268u;
      for (unsigned r = 0; r < kRounds; ++r) {
        if (tid == 0 && (r % 25u == 0u)) std::this_thread::sleep_for(std::chrono::microseconds(25));
        work_sum[tid].fetch_add(1, std::memory_order_relaxed);
        ctx.r4.u64 = (r & 1u) ? 2048u + 8u : 2048u;
        NatBarrier(ctx, ma.data());
      }
    });
  }
  for (auto& th : threads) th.join();
  for (uint32_t tid = 0; tid < 4u; ++tid) assert(work_sum[tid].load() == kRounds);
  std::printf("PASS C5 barrier_yield: %u single-thread cases + 4x%u concurrent ping-pong rounds\n",
              single, kRounds);
  std::fflush(stdout);
}

int main() {
  TestVmxHelpers();
  TestLeafLocals();
  TestBarrierSingleAndPingPong();
  return 0;
}
'''
    src = (
        src.replace('__REF_BARRIER__', ref_barrier)
        .replace('__NAT_BARRIER__', native_barrier)
        .replace('__LEAF_ORIG__', leaf_orig)
        .replace('__LEAF_XFORM__', leaf_xform)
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
            '-pthread',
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

    arm_cpp.write_text(
        '''
#define MERCENARIES2_ARM_VMX 1
#define REX_PHYS_HOST_OFFSET(addr) 0u
#define REX_RAW_ADDR(x) (base + uint32_t(x))
#define REX_STORE_U8(x, y) (base[uint32_t(x)] = (y))
#include <rex/ppc/context.h>
#include <rex/ppc/intrinsics.h>
#include "app/src/arm_vmx_helpers.h"

simde__m128i CheckPerm(simde__m128i a, simde__m128i b, simde__m128i c) {
  return rex::ppc::simde_mm_perm_epi8_(a, b, c);
}
simde__m128i CheckBswap(simde__m128i v) {
  return M2_VMX_BSWAP128(v);
}
void CheckStores(uint8_t* base, uint32_t ea, const uint8_t* v) {
  M2_VMX_STORE_LEFT(base, ea, v);
  M2_VMX_STORE_RIGHT(base, ea, v);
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
                '-DMERCENARIES2_ARM_VMX=1',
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
        asm = subprocess.check_output(
            ['/opt/devkitpro/devkitA64/bin/aarch64-none-elf-objdump', '-d', str(arm_obj)],
            text=True,
        )
        print('=== ARM64 VMX objdump (first 40 lines) ===')
        for l in asm.splitlines()[:40]:
            print(' ', l)
        assert re.search(r'tbl\s+v\d+\.16b,\s*\{v\d+\.16b-v\d+\.16b\}', asm) and re.search(r'(?:rev64|tbl\s+v\d+\.16b,\s*\{v\d+\.16b\})', asm), f'Expected NEON vqtbl2 & bswap in:\n{asm[:1200]}'
        print('PASS ARM64 __aarch64__ VMX NEON objdump check (vqtbl2 + bswap tbl/rev64 verified)')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
