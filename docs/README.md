# Phase-wise learning notes

These notes are written in first person for revision and interview practice. They describe what I actually built and checked. Planned phases are outlines, not completed experience.

## How I use these notes

1. Read the short explanation aloud.
2. Explain the workflow without looking at the code.
3. Review why I made each decision and what can fail.
4. Run the checks and describe what they prove.
5. State limitations honestly instead of claiming production readiness.

[Setup and commands](setup.md) · [Architecture and completion criteria](../PLAN.md)

## Phase index

| Phase | Notes | Status |
| --- | --- | --- |
| 1 | [C++ and FFmpeg local encoder](phase-01-local-encoder.md) | Implemented and validated on sample media |
| 2 | [Multithreaded encoder](phase-02-multithreaded-encoder.md) | Implemented, tested, and merged |
| 3 | [Coordinator and worker architecture](phase-03-coordinator-workers.md) | Implemented, validated, and merged |
| 4 | [gRPC communication](phase-04-grpc-communication.md) | Client uploads verified in WSL. Remote execution and downloads pending. |
| 5 | [Multiple workers](phase-05-multiple-workers.md) | Planned |
| 6 | [Task scheduler](phase-06-task-scheduler.md) | Planned |
| 7 | [Heartbeats](phase-07-heartbeats.md) | Planned |
| 8 | [Worker failure and retries](phase-08-failure-recovery.md) | Planned |
| 9 | [Performance benchmarking](phase-09-benchmarking.md) | Planned |
| 10 | [Raft consensus](phase-10-raft-consensus.md) | Planned |
