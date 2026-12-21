# Distributed Video Encoding System

A C++20 project for learning concurrency, networking, scheduling, and fault tolerance by building a video encoder that splits videos into chunks, encodes them across workers, and merges the results.

## Current status

**Planning complete.** Phase 1, the local encoder, is next. Implementation has yet to start.

The first milestone is a `video-client encode` command that uses FFmpeg to split, encode, and merge an MP4 on one machine. The [development plan](PLAN.md) covers the design and completion checks for all ten phases.

## Progress

- [x] Define the architecture and development plan
- [ ] Phase 1 — C++ and FFmpeg local encoder
- [ ] Phase 2 — Multithreaded encoder
- [ ] Phase 3 — Coordinator and worker architecture
- [ ] Phase 4 — gRPC communication
- [ ] Phase 5 — Multiple workers
- [ ] Phase 6 — Task scheduler
- [ ] Phase 7 — Heartbeats
- [ ] Phase 8 — Worker failure and retries
- [ ] Phase 9 — Performance benchmarking
- [ ] Phase 10 — Raft consensus

Update **Current status** when work moves to a new phase. Check off each phase once its completion check in the development plan passes.
