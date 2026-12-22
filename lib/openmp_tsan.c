// SPDX-License-Identifier: GPL-3.0-or-later
// GCC constructs the shared argument block after the last statement before
// !$omp parallel. Workers can read it before their first Fortran statement,
// so the fork and join annotations have to surround the compiler's call.
#include <omp.h>
#include <sanitizer/tsan_interface.h>

typedef void (*worker_fn)(void *);

struct parallel_region
{
  worker_fn worker;
  void *data;
  int start;
  int finish;
  int barrier[2];
};

struct worker_context
{
  struct parallel_region *region;
  int level;
  unsigned phase;
};

static _Thread_local struct worker_context *current;

extern void __real_GOMP_barrier(void);
extern void __real_GOMP_critical_name_start(void **);
extern void __real_GOMP_critical_name_end(void **);
extern void __real_GOMP_parallel(worker_fn, void *, unsigned, unsigned);

static void run_worker(void *arg)
{
  struct parallel_region *region = arg;
  __tsan_acquire(&region->start);
  struct worker_context context = {region, omp_get_level(), 0};
  struct worker_context *outer = current;
  current = &context;
  region->worker(region->data);
  current = outer;
  __tsan_release(&region->finish);
}

void __wrap_GOMP_parallel(worker_fn worker, void *data, unsigned count, unsigned flags)
{
  struct parallel_region region = {.worker = worker, .data = data};
  __tsan_release(&region.start);
  __real_GOMP_parallel(run_worker, &region, count, flags);
  __tsan_acquire(&region.finish);
}

void __wrap_GOMP_barrier(void)
{
  if (!current || current->level != omp_get_level())
    {
      __real_GOMP_barrier();
      return;
    }

  // A fast worker can reach the next barrier before everyone has acquired
  // this one. Reuse a token only after the intervening barrier completes.
  int *token = &current->region->barrier[current->phase];
  current->phase ^= 1;
  __tsan_release(token);
  __real_GOMP_barrier();
  __tsan_acquire(token);
}

void __wrap_GOMP_critical_name_start(void **lock)
{
  __real_GOMP_critical_name_start(lock);
  __tsan_acquire(lock);
}

void __wrap_GOMP_critical_name_end(void **lock)
{
  __tsan_release(lock);
  __real_GOMP_critical_name_end(lock);
}
