/* C11 atomics with a fallback for compilers that ship <stdatomic.h> only on newer
 * systems. Apple LLVM 6 (Xcode 6, macOS 10.9) knows _Atomic and the __atomic_*
 * builtins but has no <stdatomic.h>; this header supplies the subset Trak92 uses
 * from those builtins. On compilers that have the standard header, it is used as-is. */
#ifndef CORE_ATOMIC_COMPAT_H
#define CORE_ATOMIC_COMPAT_H

#if defined(__has_include)
#if __has_include(<stdatomic.h>)
#include <stdatomic.h>
#define CORE_HAS_STDATOMIC 1
#endif
#endif

#ifndef CORE_HAS_STDATOMIC
typedef _Atomic(int) atomic_int;
typedef _Atomic(unsigned int) atomic_uint;
typedef _Atomic(unsigned char) atomic_uchar;
typedef _Atomic(long) atomic_long;
typedef _Atomic(unsigned long) atomic_ulong;
typedef _Atomic(long long) atomic_llong;

#ifndef __ATOMIC_RELAXED
#define __ATOMIC_RELAXED 0
#define __ATOMIC_CONSUME 1
#define __ATOMIC_ACQUIRE 2
#define __ATOMIC_RELEASE 3
#define __ATOMIC_ACQ_REL 4
#define __ATOMIC_SEQ_CST 5
#endif

#define memory_order_relaxed __ATOMIC_RELAXED
#define memory_order_consume __ATOMIC_CONSUME
#define memory_order_acquire __ATOMIC_ACQUIRE
#define memory_order_release __ATOMIC_RELEASE
#define memory_order_acq_rel __ATOMIC_ACQ_REL
#define memory_order_seq_cst __ATOMIC_SEQ_CST

/* The value type of an atomic object: __typeof__(*(p)) keeps the const/volatile and
 * _Atomic qualifiers, which the __atomic builtins reject; the comma operator strips
 * them (and keeps pointers and function pointers intact). */
#define CORE_ATOMIC_VALUE(p) __typeof__((0, *(p)))

#define atomic_init(obj, val) __c11_atomic_init((obj), (val))
#define atomic_load(obj) __atomic_load_n((CORE_ATOMIC_VALUE(obj) *)(obj), __ATOMIC_SEQ_CST)
#define atomic_load_explicit(obj, order) __atomic_load_n((CORE_ATOMIC_VALUE(obj) *)(obj), (order))
#define atomic_store(obj, val) __atomic_store_n((CORE_ATOMIC_VALUE(obj) *)(obj), (val), __ATOMIC_SEQ_CST)
#define atomic_store_explicit(obj, val, order) __atomic_store_n((CORE_ATOMIC_VALUE(obj) *)(obj), (val), (order))
#define atomic_exchange(obj, val) __atomic_exchange_n((CORE_ATOMIC_VALUE(obj) *)(obj), (val), __ATOMIC_SEQ_CST)
#define atomic_fetch_add(obj, val) __atomic_fetch_add((CORE_ATOMIC_VALUE(obj) *)(obj), (val), __ATOMIC_SEQ_CST)
#define atomic_fetch_sub(obj, val) __atomic_fetch_sub((CORE_ATOMIC_VALUE(obj) *)(obj), (val), __ATOMIC_SEQ_CST)
#define atomic_compare_exchange_weak(obj, expected, desired) \
    __atomic_compare_exchange_n((CORE_ATOMIC_VALUE(obj) *)(obj), (expected), (desired), 1, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)
#define atomic_compare_exchange_strong(obj, expected, desired) \
    __atomic_compare_exchange_n((CORE_ATOMIC_VALUE(obj) *)(obj), (expected), (desired), 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)
#endif

#endif
