# Distributed Video Encoding System

## Goal

Build a C++20 system that accepts a large video and encoding settings, splits the video into ordered chunks, encodes those chunks across multiple workers, and merges the results into a final video. If a worker crashes, the coordinator should reschedule its unfinished work so the job can still complete.

Use the project to learn C++, concurrency, networking, scheduling, fault tolerance, and performance engineering. Work through the phases in order and use each completion check to verify the milestone before moving on.

## Target architecture

```mermaid
flowchart LR
    Client[video-client] -->|Video and encoding settings| Coordinator
    Coordinator --> Split[Split video into chunks]
    Split --> Queue[Pending tasks]
    Queue --> W1[Worker 1 / FFmpeg]
    Queue --> W2[Worker 2 / FFmpeg]
    Queue --> W3[Worker 3 / FFmpeg]
    W1 --> Merge[Merge results in chunk order]
    W2 --> Merge
    W3 --> Merge
    Merge --> Output[Final video]
```

Use Linux, C++20, and CMake for the application, FFmpeg for media processing, gRPC and Protocol Buffers for communication, Docker for isolated worker environments, and eventually GoogleTest for automated tests. Current tests use CTest to run C++ assertion-based checks and Python `unittest` for media integration; GoogleTest is not integrated yet. Introduce Raft in Phase 10.

## Development phases

### Phase 1 — C++ and FFmpeg local encoder

- Create the CMake project and a `video-client encode` command. Accept an input path, codec, resolution, and output path. Start with MP4 input and output and H.264 video.
- Have the CLI run FFmpeg subprocesses to split the input, encode each chunk sequentially, and merge the results. Assign stable chunk indexes and use them to build the merge list. Treat the requested chunk duration as a target when splitting at source keyframes.
- Preserve audio when present and support video-only input. Check each subprocess exit status and publish the final output only after a successful merge.

```bash
video-client encode input.mp4 --codec h264 --resolution 1080p --output final.mp4
```

**Complete when** a sample with audio produces at least three chunks and the final video plays across chunk boundaries in order. Use `ffprobe` to check the codec, resolution, streams, and duration. Force an encoding failure and verify that the command exits unsuccessfully and publishes no partial output.

### Phase 2 — Multithreaded encoder

- Reuse the chunk encoder in a bounded thread pool. Use a mutex and condition variable for the task queue, and expose a configurable thread count.
- Keep task outputs in distinct paths and collect results by chunk index. Join workers before merging or cleaning up the job's temporary files.

**Complete when** multiple chunks encode concurrently and the output passes the Phase 1 media checks even when chunks finish out of order.

### Phase 3 — Coordinator and worker architecture

- Separate responsibilities within one process first. The coordinator owns jobs, tasks, statuses, and finalization. Workers consume assignments, run FFmpeg, and return results.
- Give each job and task a stable identifier. Track `PENDING → ASSIGNED → RUNNING → COMPLETED`, with `FAILED` for reported errors. Make jobs wait for every required result before merging.

**Complete when** the coordinator accepts a local job, a worker executes the chunks through the worker interface, and the coordinator reports progress through finalization.

### Phase 4 — gRPC communication

- Define protobuf messages for job submission, status and result retrieval, worker registration, task fetch, task start, completion, and failure. Generate the C++ stubs with CMake.
- Run the client, coordinator, and worker as separate processes. Stream video data in bounded messages for submission, chunk download, result upload, and final video retrieval so the services can handle large files without holding the entire video in memory.

**Complete when** a client submits a job and downloads its output through gRPC while a separate worker process performs the encoding without access to the coordinator's filesystem.

### Phase 5 — Multiple workers

- Register each worker with its identity, CPU core count, and available memory. Track which workers are available and allow each worker to handle one task at a time initially.
- Package the worker with FFmpeg in Docker and run several worker instances against the same coordinator.

**Complete when** at least two workers process chunks from the same job concurrently and the coordinator assembles a valid final video.

### Phase 6 — Task scheduler

- Move assignment into a FIFO scheduler that hands pending tasks to available workers. Record each assignment atomically so concurrent task requests cannot claim the same pending task.
- Expose per-job progress and per-task state, including the assigned worker where applicable.

**Complete when** scheduling tests cover FIFO ordering, idle workers, and simultaneous requests for the last available task.

### Phase 7 — Heartbeats

- Add the `Heartbeat` RPC and send heartbeats periodically while workers are idle or encoding. Track last contact using the coordinator's monotonic clock.
- Mark workers unavailable after a configurable timeout and exclude them from new assignments.

**Complete when** a stopped worker becomes unavailable within the configured timeout and a worker encoding a long chunk stays available while it sends heartbeats.

### Phase 8 — Worker failure and retries

- Requeue unfinished tasks when their worker times out or reports a retryable error. Cap retries and mark the job failed when a required task exhausts its attempts.
- Give each assignment an attempt ID, accept results only for the current attempt, and handle repeated completion reports idempotently. Use `FAILED → PENDING` for tasks eligible for retry.
- Finalize a job once, after every task has an accepted result. Guard against stale reports and duplicate merge triggers.

**Complete when** killing a worker mid-encode sends its task to a healthy worker and produces a valid final video. Verify that a late result from the old attempt cannot overwrite the accepted result and a repeatedly failing task reaches a terminal state.

### Phase 9 — Performance benchmarking

- Benchmark 1, 2, 4, and 8 workers with the same inputs and encoding settings. Record worker and FFmpeg thread counts, host and container limits, and network setup. Run repeated trials.
- Measure end-to-end time, per-task queue and encoding time, split and merge time, CPU and memory usage, bytes transferred, worker utilization, and throughput. Report median time and speedup relative to one worker.
- Investigate bottlenecks using the measured stage times and resource usage. Compare candidate settings such as chunk duration and per-worker FFmpeg thread count.

**Complete when** the benchmark can be rerun and the results show where elapsed time goes and how it changes as workers are added.

### Phase 10 — Raft consensus

- Run three coordinator replicas with leader election, a replicated log, and a durable state machine for job, task, assignment, and completion records.
- Make job inputs, chunks, and accepted results accessible to a replacement leader. Commit a result reference only after its media is durable. Resume unfinished work from committed state after failover.
- Teach clients and workers to reconnect to the current leader and retry requests with stable identifiers.

**Complete when** terminating the leader during a job allows the remaining replicas to elect a leader, recover committed progress, and publish one valid output. Verify that a coordinator without a quorum cannot commit new updates.

## Release milestones

| Version | Deliverable | Development phases |
| --- | --- | --- |
| V1 | Local video encoder | 1 |
| V2 | Multithreaded encoder | 2 |
| V3 | Distributed coordinator and workers | 3–5 |
| V4 | Scheduling and heartbeats | 6–7 |
| V5 | Failure recovery and retries | 8 |
| V6 | Performance optimization | 9 |
| V7 | Raft and replicated coordinators | 10 |
| V8 | Resource-aware scheduling using worker capacity | Future |
| V9 | GPU workers | Future |
| V10 | AI inference workloads | Future |

AETHER is the long-term distributed compute platform that can grow out of these milestones.
