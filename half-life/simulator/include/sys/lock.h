#pragma once
#include <pthread.h>
/* newlib's lock: zero-initialised, taken recursively or not by the same type. */
typedef struct { pthread_mutex_t mutex; pthread_t owner; int depth; } _lock_t;
static inline void _lock_acquire_recursive(_lock_t *l)
{
    if (__atomic_load_n(&l->depth, __ATOMIC_ACQUIRE) && pthread_equal(l->owner, pthread_self())) { ++l->depth; return; }
    pthread_mutex_lock(&l->mutex);
    l->owner = pthread_self();
    __atomic_store_n(&l->depth, 1, __ATOMIC_RELEASE);
}
static inline void _lock_release_recursive(_lock_t *l)
{
    if (__atomic_sub_fetch(&l->depth, 1, __ATOMIC_RELEASE) == 0) pthread_mutex_unlock(&l->mutex);
}
static inline void _lock_acquire(_lock_t *l) { pthread_mutex_lock(&l->mutex); }
static inline int _lock_try_acquire(_lock_t *l) { return pthread_mutex_trylock(&l->mutex); }
static inline void _lock_release(_lock_t *l) { pthread_mutex_unlock(&l->mutex); }
