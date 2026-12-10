// SPDX-License-Identifier: GPL-3.0-or-later
#include "generated/default/mercenaries2_pch.h"
#include "native_guest_kernels.h"
#include <rex/cvar.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <new>
#include <thread>

#if defined(__SWITCH__)
#include <switch.h>
#endif

#ifndef MERCENARIES2_NATIVE_GUEST_KERNELS
#define MERCENARIES2_NATIVE_GUEST_KERNELS 0
#endif

#ifndef MERCENARIES2_BARRIER_YIELD
#define MERCENARIES2_BARRIER_YIELD 0
#endif

REXCVAR_DEFINE_UINT32(mercs2_barrier_sleep_us, 10, "Mercs2",
                      "Backoff sleep in microseconds when sub_82894648 barrier spins beyond 512 "
                      "iterations (0 = cooperative yield only; clamped to <= 100 us)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

#if MERCENARIES2_NATIVE_GUEST_KERNELS
REX_EXTERN(__imp__sub_82889B08);

namespace {
static REX_FUNC(NativeAudioGainMix) __attribute__((noinline));

static REX_FUNC(NativeAudioGainMix) {
  REX_FUNC_PROLOGUE();
  mercs2::kernels::AudioGainMix(ctx, base);
}

// Written only before any guest starts; afterwards immutable.
PPCFunc* kernel1_impl = __imp__sub_82889B08;

struct alignas(64) TestMemory {
  uint8_t data[65536];
};
volatile uint64_t kernel_bench_sink = 0;

uint64_t MeasureAudioGainMix(PPCFunc* fn, PPCContext& c, uint8_t* m) {
  const auto start = std::chrono::steady_clock::now();
  for (unsigned i = 0; i < 4096; ++i) {
    c.r3.u64 = 4096;
    c.r4.u64 = 16384;
    c.r5.u64 = 2048;
    c.r6.u64 = 2560;
    c.r7.u64 = 32;
    fn(c, m);
    kernel_bench_sink = c.r10.u64 ^ c.v62.u64[0];
  }
  return uint64_t(
      std::chrono::duration_cast<std::chrono::nanoseconds>(
          std::chrono::steady_clock::now() - start)
          .count());
}
}  // namespace

extern "C" REX_FUNC(sub_82889B08) { kernel1_impl(ctx, base); }
#endif  // MERCENARIES2_NATIVE_GUEST_KERNELS

#if MERCENARIES2_BARRIER_YIELD
REX_EXTERN(__imp__sub_82894648);

namespace {
PPCFunc* barrier_impl = __imp__sub_82894648;
uint64_t g_barrier_sleep_ns = 10000;
std::atomic<uint64_t> g_barrier_calls{0};
std::atomic<uint64_t> g_barrier_yields{0};
std::atomic<uint64_t> g_barrier_sleeps{0};

inline void BarrierPauseArm() {
#if defined(__aarch64__)
  __asm__ __volatile__("yield" ::: "memory");
#else
  REX_COMPILER_BARRIER();
#endif
}

inline void BarrierYieldOs() {
#if defined(__SWITCH__)
  svcSleepThread(0);
#else
  std::this_thread::yield();
#endif
}

inline void BarrierSleepOs(uint64_t ns) {
#if defined(__SWITCH__)
  svcSleepThread(static_cast<int64_t>(ns));
#else
  std::this_thread::sleep_for(std::chrono::nanoseconds(ns));
#endif
}

static REX_FUNC(NativeBarrierYield) __attribute__((noinline));

static REX_FUNC(NativeBarrierYield) {
  REX_FUNC_PROLOGUE();
  PPCXERRegister xer{};
  PPCCRRegister cr6{};
  ctx.r11.u64 = REX_LOAD_U32(ctx.r3.u32 + 304);
  cr6.compare<int32_t>(ctx.r11.s32, 0, xer);
  if (cr6.eq) return;
  ctx.r11.u64 = REX_LOAD_U8(ctx.r13.u32 + 268);
  ctx.r10.s64 = 1;
  REX_STORE_U8(ctx.r11.u32 + ctx.r4.u32, ctx.r10.u8);
  ctx.r11.s64 = 1;
  ctx.r9.u64 = REX_LOAD_U32(ctx.r3.u32 + 328);
  cr6.compare<uint32_t>(ctx.r9.u32, 0, xer);
  if (cr6.eq) ctx.r11.s64 = 0;
  ctx.r9.u64 = REX_LOAD_U32(ctx.r3.u32 + 324);
  ctx.r8.u64 = __builtin_rotateleft64(ctx.r11.u64, 56) & 0xFF00000000000000ULL;
  ctx.r11.s64 = 1;
  xer.ca = (ctx.r8.s64 < 0) & ((ctx.r8.u64 & 0xFF) != 0);
  ctx.r10.s64 = ctx.r8.s64 >> 8;
  cr6.compare<uint32_t>(ctx.r9.u32, 0, xer);
  if (cr6.eq) ctx.r11.s64 = 0;
  ctx.r11.u64 = __builtin_rotateleft64(ctx.r11.u64, 56) & 0xFF00000000000000ULL;
  ctx.r9.u64 = REX_LOAD_U32(ctx.r3.u32 + 320);
  ctx.r8.u64 = ctx.r11.u64 | ctx.r10.u64;
  cr6.compare<uint32_t>(ctx.r9.u32, 0, xer);
  xer.ca = (ctx.r8.s64 < 0) & ((ctx.r8.u64 & 0xFF) != 0);
  ctx.r10.s64 = ctx.r8.s64 >> 8;
  ctx.r11.s64 = 1;
  if (cr6.eq) ctx.r11.s64 = 0;
  ctx.r11.u64 = __builtin_rotateleft64(ctx.r11.u64, 56) & 0xFF00000000000000ULL;
  ctx.r9.u64 = REX_LOAD_U32(ctx.r3.u32 + 316);
  ctx.r8.u64 = ctx.r11.u64 | ctx.r10.u64;
  cr6.compare<uint32_t>(ctx.r9.u32, 0, xer);
  xer.ca = (ctx.r8.s64 < 0) & ((ctx.r8.u64 & 0xFF) != 0);
  ctx.r10.s64 = ctx.r8.s64 >> 8;
  ctx.r11.s64 = 1;
  if (cr6.eq) ctx.r11.s64 = 0;
  ctx.r11.u64 = __builtin_rotateleft64(ctx.r11.u64, 56) & 0xFF00000000000000ULL;
  ctx.r9.u64 = REX_LOAD_U32(ctx.r3.u32 + 312);
  ctx.r8.u64 = ctx.r11.u64 | ctx.r10.u64;
  cr6.compare<uint32_t>(ctx.r9.u32, 0, xer);
  xer.ca = (ctx.r8.s64 < 0) & ((ctx.r8.u64 & 0xFF) != 0);
  ctx.r10.s64 = ctx.r8.s64 >> 8;
  ctx.r11.s64 = 1;
  if (cr6.eq) ctx.r11.s64 = 0;
  ctx.r11.u64 = __builtin_rotateleft64(ctx.r11.u64, 56) & 0xFF00000000000000ULL;
  ctx.r9.u64 = REX_LOAD_U32(ctx.r3.u32 + 308);
  ctx.r8.u64 = ctx.r11.u64 | ctx.r10.u64;
  cr6.compare<uint32_t>(ctx.r9.u32, 0, xer);
  xer.ca = (ctx.r8.s64 < 0) & ((ctx.r8.u64 & 0xFF) != 0);
  ctx.r9.s64 = ctx.r8.s64 >> 8;
  ctx.r10.s64 = 1;
  if (cr6.eq) ctx.r10.s64 = 0;
  ctx.r11.u64 = REX_LOAD_U64(ctx.r4.u32 + 0);
  ctx.r10.u64 = __builtin_rotateleft64(ctx.r10.u64, 56) & 0xFF00000000000000ULL;
  ctx.r10.u64 = ctx.r10.u64 | ctx.r9.u64;
  g_barrier_calls.fetch_add(1, std::memory_order_relaxed);
  cr6.compare<int64_t>(ctx.r11.s64, 0, xer);
  if (cr6.eq) return;

  uint32_t spins = 0;
  for (;;) {
    REX_COMPILER_BARRIER();
    cr6.compare<int64_t>(ctx.r10.s64, ctx.r11.s64, xer);
    if (cr6.eq) {
      ctx.r11.s64 = 0;
      REX_STORE_U64(ctx.r4.u32 + 0, ctx.r11.u64);
      return;
    }
    if (spins < 64u) {
      BarrierPauseArm();
    } else if (spins < 96u || g_barrier_sleep_ns == 0) {
      g_barrier_yields.fetch_add(1, std::memory_order_relaxed);
      BarrierYieldOs();
    } else {
      g_barrier_sleeps.fetch_add(1, std::memory_order_relaxed);
      BarrierSleepOs(g_barrier_sleep_ns);
    }
    ++spins;
    ctx.r11.u64 = REX_LOAD_U64(ctx.r4.u32 + 0);
    cr6.compare<int64_t>(ctx.r11.s64, 0, xer);
    if (cr6.eq) return;
  }
}
}  // namespace

extern "C" REX_FUNC(sub_82894648) { barrier_impl(ctx, base); }
extern "C" void mercs2_GetBarrierStats(uint64_t* calls, uint64_t* yields, uint64_t* sleeps) {
  *calls = g_barrier_calls.load(std::memory_order_relaxed);
  *yields = g_barrier_yields.load(std::memory_order_relaxed);
  *sleeps = g_barrier_sleeps.load(std::memory_order_relaxed);
}
#else
extern "C" void mercs2_GetBarrierStats(uint64_t* calls, uint64_t* yields, uint64_t* sleeps) {
  *calls = 0;
  *yields = 0;
  *sleeps = 0;
}
#endif  // MERCENARIES2_BARRIER_YIELD

extern "C" void mercs2_InitNativeGuestKernels() {
  struct CsrRestore {
    PPCFPSCRRegister host{};
    uint32_t saved = host.getcsr();
    ~CsrRestore() { host.setcsr(saved); }
  } csr_restore;

#if MERCENARIES2_NATIVE_GUEST_KERNELS
  {
    auto a = std::unique_ptr<TestMemory>(new (std::nothrow) TestMemory);
    auto b = std::unique_ptr<TestMemory>(new (std::nothrow) TestMemory);
    if (!a || !b) {
      REXLOG_WARN("PERF: native_kernels fixture allocation failed; original sub_82889B08 retained");
    } else {
      bool ok = true;
      for (unsigned i = 0; i < 128; ++i) {
        PPCContext ref{}, nat{};
        mercs2::kernels::KernelFixture(ref, a->data, i, 1);
        std::memcpy(&nat, &ref, sizeof(nat));
        std::memcpy(b->data, a->data, sizeof(a->data));
        __imp__sub_82889B08(ref, a->data);
        NativeAudioGainMix(nat, b->data);
        if (std::memcmp(&ref, &nat, sizeof(nat)) != 0 ||
            std::memcmp(a->data, b->data, sizeof(a->data)) != 0) {
          REXLOG_ERROR("PERF: native_kernels selftest FAILED kernel=1(sub_82889B08) case={}; original kept",
                       i);
          ok = false;
          break;
        }
      }
      if (ok) {
        PPCContext ref_b{}, nat_b{};
        mercs2::kernels::KernelFixture(ref_b, a->data, 7, 1);
        std::memcpy(&nat_b, &ref_b, sizeof(ref_b));
        std::memcpy(b->data, a->data, sizeof(a->data));
        uint64_t old_ns = MeasureAudioGainMix(__imp__sub_82889B08, ref_b, a->data);
        uint64_t new_ns = MeasureAudioGainMix(NativeAudioGainMix, nat_b, b->data);
        new_ns += MeasureAudioGainMix(NativeAudioGainMix, nat_b, b->data);
        old_ns += MeasureAudioGainMix(__imp__sub_82889B08, ref_b, a->data);
        kernel1_impl = NativeAudioGainMix;
        REXLOG_WARN("PERF: native_kernels selftest PASS kernel=1(sub_82889B08) cases=128 calls=8192 "
                    "original_ns={} native_ns={}",
                    old_ns, new_ns);
      }
    }
  }
#endif

#if MERCENARIES2_BARRIER_YIELD
  {
    const uint32_t sleep_us = std::min<uint32_t>(REXCVAR_GET(mercs2_barrier_sleep_us), 100u);
    g_barrier_sleep_ns = uint64_t(sleep_us) * 1000ull;

    struct alignas(64) BarrierMem {
      uint8_t data[4096];
    };
    auto ma = std::unique_ptr<BarrierMem>(new (std::nothrow) BarrierMem);
    auto mb = std::unique_ptr<BarrierMem>(new (std::nothrow) BarrierMem);
    if (ma && mb) {
      bool ok = true;
      for (unsigned i = 0; i < 16; ++i) {
        std::memset(ma->data, 0, sizeof(ma->data));
        PPCContext ref{}, nat{};
        ref.r3.u64 = 1024;
        ref.r4.u64 = 2048;
        ref.r13.u64 = 512;
        const uint32_t limit = (i == 0) ? 0u : (1u + (i % 6u));
        const uint32_t be_limit = __builtin_bswap32(limit);
        std::memcpy(ma->data + 1024 + 304, &be_limit, 4);
        const uint8_t slot = uint8_t(i % 6u);
        ma->data[512 + 268] = slot;
        // Enable active slots 0..limit-1
        for (uint32_t w = 0; w < 6u; ++w) {
          const uint32_t on = __builtin_bswap32(w < limit ? 1u : 0u);
          std::memcpy(ma->data + 1024 + 308 + w * 4u, &on, 4);
        }
        // For single-thread deterministic termination: i==0 tests limit==0; i>0 pre-populates all peer active slots.
        if (limit > 0u) {
          for (uint32_t s = 0; s < 6u; ++s) {
            if (s != slot && s < limit) ma->data[2048 + s] = 1;
          }
        }
        std::memcpy(&nat, &ref, sizeof(nat));
        std::memcpy(mb->data, ma->data, sizeof(ma->data));
        __imp__sub_82894648(ref, ma->data);
        NativeBarrierYield(nat, mb->data);
        if (std::memcmp(&ref, &nat, sizeof(nat)) != 0 ||
            std::memcmp(ma->data, mb->data, sizeof(ma->data)) != 0) {
          REXLOG_ERROR("PERF: barrier_yield selftest FAILED case={}; original sub_82894648 kept", i);
          ok = false;
          break;
        }
      }
      if (ok) {
        g_barrier_calls.store(0, std::memory_order_relaxed);
        g_barrier_yields.store(0, std::memory_order_relaxed);
        g_barrier_sleeps.store(0, std::memory_order_relaxed);
        barrier_impl = NativeBarrierYield;
        REXLOG_WARN("PERF: barrier_yield selftest PASS cases=16 sleep_us={}", sleep_us);
      }
    }
  }
#endif
}
