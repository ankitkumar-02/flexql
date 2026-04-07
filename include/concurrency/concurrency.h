#ifndef CONCURRENCY_H
#define CONCURRENCY_H

#include <mutex>

/*
 * Concurrency helpers.
 * The server uses per-table mutexes and a global tables mutex
 * to protect shared data structures from race conditions while
 * handling multiple clients concurrently.
 */

/* RAII scoped lock helper (wraps std::lock_guard) */
template <typename MutexT>
struct ScopedLock {
    std::lock_guard<MutexT> guard;
    explicit ScopedLock(MutexT &m) : guard(m) {}
};

#endif /* CONCURRENCY_H */
