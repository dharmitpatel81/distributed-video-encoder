# Distributed Video Encoder

A C++20 project for learning concurrency and distributed systems by building a
video encoding pipeline. FFmpeg handles media processing; the application manages
inputs, chunk ordering, subprocesses, and output publication.

## Current status

**Phase 4 is in progress. Ping, job registration, status lookup and streaming uploads passed verification in WSL.** The encoder runs locally
and supports sequential or concurrent chunk encoding. Networked workers and
automatic retries are planned; the current application is not yet distributed.

## Features

- Whole-video encoding or optional chunk encoding with bounded concurrency.
- H.264 video with 360p, 720p, or 1080p bounding dimensions, preserving proportions.
- Original audio copying and support for video-only input.
- Input validation, subprocess error handling, and temporary-file cleanup.
- Output publication after success, without overwriting existing files.

## Quick start

On Ubuntu / WSL, install the dependencies:

```bash
sudo apt update
sudo apt install build-essential cmake ffmpeg python3
```

From the repository root, configure and build:

```bash
cmake -S . -B build
cmake --build build
./build/video-client --help
```

Provide an existing input video, replacing `input.mp4` with its path:

```bash
mkdir -p output
./build/video-client encode input.mp4 \
  --codec h264 --resolution 720p --chunk-duration 10 \
  --output output/result.mp4
```

Quote paths containing spaces. The output directory must exist, and the output
filename must end in `.mp4`. Choose a new filename for each run; existing outputs
are never overwritten.

Omit `--chunk-duration` to encode the whole video. Defaults are H.264 and 360p.
Add `--threads 2` with `--chunk-duration` to run up to two chunk encodes at once.
The default worker count is 1; this does not control FFmpeg internal threads.
Chunk duration is a positive whole number of seconds and is a target: available
keyframes determine actual split boundaries.

## Local workflow

```text
Input video → Split video at keyframes → Encode chunks with bounded workers
            → Merge video in order + copy original audio → Publish final output
```

After splitting, an in-process coordinator tracks indexed tasks and assigns them
to local workers. Whole-video encoding uses one task. Task states and worker IDs
appear in progress logs; finalization includes merging and output publication.

Each job uses a private temporary directory. Handled failures stop processing and
trigger cleanup; the requested output is published only after successful processing.

## Testing

After building, run the integration suite:

```bash
ctest --test-dir build --output-on-failure
python3 tests/test_chunk_encoding.py
```

CTest runs the C++ worker-pool and coordinator checks. The Python integration
suite generates temporary sample media and checks output properties, audio
preservation, CLI validation, overwrite protection, and cleanup after injected
encoding and merge failures.

Inspect an output with:

```bash
ffprobe -v error \
  -show_entries stream=codec_type,codec_name,width,height,duration \
  -of json output/result.mp4
```

## Optional gRPC job registry

The localhost coordinator accepts encoding settings and returns a job ID.
Use `video-client upload JOB_ID input.mp4` to stream the input in 64 KiB blocks.
A complete transfer sets the job to READY. Remote encoding is still pending.
Stopping the server discards all jobs and their uploaded files. Local encoding works without gRPC.

```bash
sudo apt install libgrpc++-dev libprotobuf-dev protobuf-compiler protobuf-compiler-grpc pkg-config
cmake -S . -B build -DENABLE_GRPC=ON
cmake --build build -j2
```

Start `./build/video-coordinator` in one terminal, then run
`./build/video-client ping` in another. Expected reply: `pong`.
Run `./build/video-client submit --resolution 720p` and copy the printed ID into
`./build/video-client status <job-id>`. Stop the server with Ctrl+C. Run `ctest --test-dir build --output-on-failure` to
check the connection automatically; this requires permission to open localhost sockets.

See the [Phase 4 notes](docs/phase-04-grpc-communication.md) for deadlines,
port options, validation status, and remaining work.

## Documentation

- [Setup, command options, and verification](docs/setup.md)
- [Architecture, roadmap, and completion criteria](PLAN.md)
- [Phase-wise learning and interview notes](docs/README.md)
- [Phase 1 concepts, decisions, and test findings](docs/phase-01-local-encoder.md)

## Progress

Checked phases have passed their implementation checks; merge status is noted above.

- [x] Define the [architecture and development plan](PLAN.md).
- [x] Document [setup, usage, and verification](docs/setup.md).
- [x] Organize [phase-wise revision and interview notes](docs/README.md).
- [x] Phase 1 — [C++ and FFmpeg local encoder](docs/phase-01-local-encoder.md).
- [x] Phase 2 — [Multithreaded encoder](docs/phase-02-multithreaded-encoder.md).
- [x] Phase 3 — [Coordinator and worker architecture](docs/phase-03-coordinator-workers.md).
- [ ] Phase 4 — [gRPC communication](docs/phase-04-grpc-communication.md).
- [ ] Phase 5 — [Multiple workers](docs/phase-05-multiple-workers.md).
- [ ] Phase 6 — [Task scheduler](docs/phase-06-task-scheduler.md).
- [ ] Phase 7 — [Heartbeats](docs/phase-07-heartbeats.md).
- [ ] Phase 8 — [Worker failure and retries](docs/phase-08-failure-recovery.md).
- [ ] Phase 9 — [Performance benchmarking](docs/phase-09-benchmarking.md).
- [ ] Phase 10 — [Raft consensus](docs/phase-10-raft-consensus.md).

## Known limitations

- H.264 is the only supported output video codec. Copied audio must be compatible
  with MP4.
- Validation mainly covers constant-frame-rate MP4 samples starting at zero.
  Variable frame rates and unusual stream offsets need further validation.
- Resolution settings may upscale smaller inputs without adding detail.
- Output publication requires hard-link support on the destination filesystem.
- Cancellation and power-loss durability are not implemented. Forced termination
  can leave temporary files behind.
- Distributed workers and automatic retries are not implemented yet.
