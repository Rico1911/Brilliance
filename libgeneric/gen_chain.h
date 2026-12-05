/* gen_chain.h -- chained-launch wait and completion for libgeneric (RadKernelChainFn).
 * Uses `struct r4dchain` as the chained template tag so the mangled kernel symbol carries
 * "r4dchain", matching core/device/aql.cpp's ABI contract (abi/rad_abi.h). */
#pragma once
#include <hip/hip_runtime.h>
#include "rad_abi.h"

struct r4dchain     { static constexpr bool on = true; };
struct GenUnchained { static constexpr bool on = false; };

#if !defined(__HIP__)
__device__ __forceinline__ void gen_chain_wait() {}
__device__ __forceinline__ void gen_chain_wait_vec() {}
__device__ __forceinline__ void gen_chain_done() {}
#else

struct GenChainRec {
    unsigned long long  magic, target;
    unsigned long long* ctr;
    unsigned long long  check;
};

__device__ __forceinline__ const GenChainRec* gen_chain_rec() {
    const GenChainRec* r = (const GenChainRec*)((const char*)__builtin_amdgcn_kernarg_segment_ptr() +
                                                RAD_CHAIN_KARG_OFF);
    const unsigned long long magic = r->magic, target = r->target, check = r->check;
    const unsigned long long* ctr = r->ctr;
    if (magic != RAD_CHAIN_MAGIC ||
        check != (magic ^ target ^ (unsigned long long)(uintptr_t)ctr ^ RAD_CHAIN_CHECK))
        return nullptr;
    return r;
}

#ifndef GEN_CHAIN_FAST
#define GEN_CHAIN_FAST 8
#endif
#ifndef GEN_CHAIN_SLOW
#define GEN_CHAIN_SLOW 16
#endif
#ifndef GEN_CHAIN_TINY
#define GEN_CHAIN_TINY 16
#endif
#ifndef GEN_CHAIN_SMALL
#define GEN_CHAIN_SMALL 64
#endif
#ifndef GEN_CHAIN_MID
#define GEN_CHAIN_MID 4
#endif

__device__ __forceinline__ void gen_chain_acquire(bool scalar = true) {
    __builtin_amdgcn_fence(__ATOMIC_ACQUIRE, "agent");
#if defined(__GFX12__)
    /* Brilliance (from libr4d/r4d_chain.h): the wait. The compiler does not know the asm is an SMEM
     * op, so it inserts no s_wait_kmcnt for it, and the RDNA4 ISA text does not say a later s_load
     * is served behind the invalidate. gfx12 only: s_wait_kmcnt is its counter. */
    if (scalar) asm volatile("s_dcache_inv\n\ts_wait_kmcnt 0x0" ::: "memory");
#else
    if (scalar) asm volatile("s_dcache_inv" ::: "memory");
#endif
}

template <bool Scalar>
__device__ __forceinline__ void gen_chain_wait_impl() {
    const GenChainRec* r = gen_chain_rec();
    if (!r) return;
    if (threadIdx.x == 0 && threadIdx.y == 0 && threadIdx.z == 0) {
        const unsigned long long target = r->target;
        unsigned long long* ctr = r->ctr;
        const unsigned nblk = gridDim.x * gridDim.y * gridDim.z;
        int n = 0;
        while (__hip_atomic_load(ctr, __ATOMIC_RELAXED, __HIP_MEMORY_SCOPE_AGENT) < target) {
            if (n < GEN_CHAIN_FAST) {
                __builtin_amdgcn_s_sleep(1);
                ++n;
            } else if (nblk <= GEN_CHAIN_TINY) {
                __builtin_amdgcn_s_sleep(1);
            } else if (nblk <= GEN_CHAIN_SMALL) {
                __builtin_amdgcn_s_sleep(GEN_CHAIN_MID);
            } else {
                __builtin_amdgcn_s_sleep(GEN_CHAIN_SLOW);
            }
        }
    }
    __syncthreads();
    gen_chain_acquire(Scalar);
}

__device__ __forceinline__ void gen_chain_wait()     { gen_chain_wait_impl<true>(); }
__device__ __forceinline__ void gen_chain_wait_vec() { gen_chain_wait_impl<false>(); }

__device__ __forceinline__ void gen_chain_done() {
    const GenChainRec* r = gen_chain_rec();
    if (!r) return;
    __builtin_amdgcn_fence(__ATOMIC_RELEASE, "agent");
    __syncthreads();
    if (threadIdx.x == 0 && threadIdx.y == 0 && threadIdx.z == 0)
        __hip_atomic_fetch_add(r->ctr, 1ull, __ATOMIC_RELEASE, __HIP_MEMORY_SCOPE_AGENT);
}
#endif  /* __HIP__ */

constexpr long long kGenChainMaxRows = 32;
inline bool gen_chain_rows_ok(long long rows) { return rows <= kGenChainMaxRows; }
