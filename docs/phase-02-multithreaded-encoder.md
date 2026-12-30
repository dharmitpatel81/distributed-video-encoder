# Phase 2 — My multithreaded encoder notes

**Status:** implemented; review, user verification, and merge pending.

## My interview explanation

> I added a bounded worker pool to encode chunks concurrently. A mutex protects
> the shared queue and failure state, and a condition variable lets workers wait
> without busy polling. Encoding happens outside the lock. I join every worker
> before merging or cleaning up, and build the merge list by chunk index rather
> than completion order.

## What changed from Phase 1?

Phase 1 runs one chunk after another. Phase 2 adds `--threads N`, defaulting to one.
Values above one require chunked encoding. The pool creates at most the requested
number of workers, capped by the number of chunks. Workers start FFmpeg subprocesses;
FFmpeg can still use multiple internal threads of its own.

## How the queue works

`run_chunk_workers()` in [chunk_workers.h](../src/chunk_workers.h) owns the queue,
mutex, condition variable, failure state, and worker lifetimes for one batch.

1. Start a fixed number of workers.
2. Submit chunk indexes while holding the mutex, then close submissions.
3. Notify waiting workers.
4. Each worker takes one index under the mutex and releases it before encoding.
5. Repeat until the closed queue is empty or a failure is recorded.
6. Join all workers, then report any failure to the caller.

Closing the queue means no more tasks will arrive. It does not discard queued tasks.
The worker count is bounded; the queue itself holds all chunk indexes and has no
separate capacity limit or producer backpressure in this implementation.

## Mutex, condition variable, and RAII

A mutex protects shared mutable state from concurrent access. Holding it throughout
encoding would serialize the expensive work, so the critical section is small.
`unique_lock` lets condition-variable waiting release and reacquire the lock.
The predicate checks work availability, closure, or failure after every wakeup.
A notification is not ownership of a task and does not replace checking the predicate.

`std::jthread` joins when destroyed. Worker objects are destroyed before the queue
and synchronization objects they reference. The creation-error path wakes workers
before joining, so partial thread creation does not leave them waiting forever.

## Completion order and safe cleanup

Every chunk has a separate indexed output path. Workers never append to the merge
manifest. After they all finish, the caller writes that manifest in index order.
An empty queue only means tasks were assigned; some workers may still be encoding.
Joining is what makes it safe to merge or delete their temporary files.

Worker exceptions are caught and the first failure is saved in `exception_ptr`.
After a failure is recorded, no further tasks are dequeued. Already assigned tasks
are allowed to finish. The first error is rethrown only after all workers join.
This is failure propagation, not retries or cancellation of running processes.

## How I test it

```bash
cmake --build build
ctest --test-dir build --output-on-failure
python3 tests/test_chunk_encoding.py
```

The C++ worker test uses a rendezvous to prove two tasks overlap, forces task 1 to
complete before task 0, checks the concurrency limit, and injects a task failure.
It verifies that active work finishes before the error returns to the caller.
CTest has a timeout so a synchronization deadlock fails the test.

The media integration suite compares decoded sequential and parallel video frames
and their timing, and exercises requests for more workers than chunks. Phase 1
checks remain in place. An identical output is correctness evidence, not a speed benchmark.

## Limitations and next questions

- Queue memory grows with chunk count; only worker concurrency is bounded.
- FFmpeg internal threads can cause CPU oversubscription.
- A stuck child can keep its worker waiting indefinitely; no timeout is implemented.
- Child progress logs can interleave despite synchronized application messages.
- Variable frame rates and unusual timestamps retain the Phase 1 limitations.
- Network workers, task retries, and performance benchmarking come later.

## Revision questions

- Why must encoding happen outside the mutex?
- Why does an empty queue not mean the job is finished?
- What is the difference between closing submissions and recording failure?
- Why catch exceptions inside each worker?
- Why can completion order differ from playback order?
- Why does increasing the worker count not guarantee a speedup?
