# Phase 3 — My coordinator and worker notes

**Status:** implemented and validated; PR review and merge pending.

## My interview explanation

> I separated managing work from executing it. The coordinator owns job and task
> records, while workers receive assignments and return results. Task states are
> protected by a mutex because workers report concurrently. I kept the existing
> thread pool for execution. After all tasks finish successfully, the coordinator
> finalizes the output in chunk order. Everything still runs on one machine; this
> phase introduces boundaries that can later support network communication.

## Job versus task

A job is the whole encoding request. A task is one chunk, or the whole input when
chunking is disabled. Each task records its index, input and output paths, encoding
settings, state, assigned worker identity, and an error if it fails.

Task IDs combine the job ID and chunk index. Job IDs use the private temporary
directory name. These identifiers remain stable during execution, but do not
promise durable recovery or globally unique IDs across machines.

## Responsibilities

| Component | What it owns or does |
| --- | --- |
| CLI and preparation | Parse arguments, validate paths, split input, construct assignments |
| Coordinator | Own task records, assign work, record progress, gate finalization |
| Worker interface | Accept one assignment and return its task ID and output path |
| FFmpeg worker | Convert assignment settings into subprocess arguments and check completion |
| Worker pool | Run bounded concurrent callbacks and join active workers |
| Finalization callback | Merge ordered video results, copy source audio, and publish output |

The coordinator owns finalization timing, but media-specific merge code stays in
the encoding workflow. This keeps the coordinator testable using a fake worker.
Splitting is currently preparation before coordinator creation, not a tracked task.

## Task and job states

```text
Task: PENDING → ASSIGNED → RUNNING → COMPLETED
                                 ↘ FAILED

Job: PENDING → RUNNING → FINALIZING → COMPLETED
                  ↘ FAILED     ↘ FAILED
```

Assigned means a worker identity has been recorded. Running means execution is
about to enter the worker interface. The coordinator verifies the expected previous
state before each normal transition. Short-lived states may pass quickly in logs.

An empty queue is not enough to finalize. Every task must have an accepted result,
and all active callbacks must have returned. The coordinator builds results from
its indexed records, never from completion order.

## Concurrency and snapshots

A mutex protects task state, worker identities, job state, and errors. Workers run
outside that mutex so encoding can overlap. The finalization callback also runs
outside the mutex. `snapshot()` returns a copy under the lock, so readers cannot
accidentally mutate coordinator records or race while inspecting them.

There are two different locks: the pool lock protects scheduling; the coordinator
lock protects job records. Application code does not hold the scheduling lock while
calling coordinator code or running FFmpeg.

## Failure handling

Worker exceptions mark the task and job failed. A result with a mismatched task ID,
unexpected output path, or missing output file is rejected. Checking file existence
is not a complete media-validity test; the real worker also checks FFmpeg's exit status.

After failure is recorded, no new coordinator assignments are made. Already assigned
work can finish. The worker pool joins active workers before the error leaves the
coordinator. Pending tasks remain pending in a failed job; there are no retries yet.

All tasks completing successfully does not automatically mean job success. Merging
or publication can still fail. Only successful finalization changes the job to
COMPLETED. A coordinator instance cannot be run twice, preventing duplicate finalization.

## Where I read the code

- [coordinator.h](../src/coordinator.h): records, states, interface, snapshots, lifecycle.
- [main.cpp](../src/main.cpp): FFmpeg worker adapter, preparation, finalization callbacks.
- [chunk_workers.h](../src/chunk_workers.h): bounded scheduling and joining.
- [test_coordinator.cpp](../tests/test_coordinator.cpp): fake-worker tests.

## Verification

```bash
cmake --build build
ctest --test-dir build --output-on-failure
python3 tests/test_chunk_encoding.py
```

Coordinator tests check initial IDs/states, worker identity recording, running-state
snapshots, concurrent work, indexed result order, single finalization, task failure,
publication failure, and invalid result rejection. Existing worker-pool tests verify
joining after failures. Media integration tests still exercise actual FFmpeg output,
audio preservation, ordering, and failure cleanup.

The user also ran the CLI on the thirty-second sample. It reported job completion
and exit status `0`. ffprobe confirmed H.264 at 1280×720, 900 video frames, and
thirty-second video and AAC audio streams. These metadata checks complement the
automated tests; they are not a separate subjective playback assessment.

## Limits and tradeoffs

- State is in memory and disappears when the program exits.
- Worker identities are local thread identities, not registered remote workers.
- Job IDs are local execution identifiers, not persistent database keys.
- Assignment/results still contain local paths; network transfer comes later.
- No heartbeats, retries, cancellation, or child timeouts yet.
- Existing media restrictions from Phases 1–2 still apply.

## Questions for revision

- How is a job different from a task?
- Why distinguish ASSIGNED from RUNNING?
- Why does finalization need its own job state?
- Why should a worker not merge the entire job?
- What does the coordinator mutex protect versus the pool mutex?
- Why return snapshots instead of exposing mutable task records?
- What must change before workers can run on other machines?
