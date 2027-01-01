# Setup, usage, and verification

Run commands from the repository root.

## Build and run (Ubuntu / WSL)

Install the compiler and build tools:

```bash
sudo apt update
sudo apt install build-essential cmake ffmpeg
```

From the project directory:

```bash
cmake -S . -B build
cmake --build build
./build/video-client --help
```

`src/main.cpp` contains the program. `CMakeLists.txt` describes how to build it.
CMake configures the build in `build/`, then the build command compiles and links
the executable. Generated build files are ignored by Git.


## Encode one video

```bash
./build/video-client encode tmp/sample.mp4 --output tmp/result.mp4
echo $?
```

Use an existing input file and output directory. Quote paths containing spaces.
The output must have a `.mp4` extension. Success returns `0`; invalid arguments,
FFmpeg errors, and publication errors return `1`. FFmpeg progress appears in the
terminal. Audio is copied, so its codec must be compatible with MP4. Video-only
input is supported.

Add `--resolution 360p`, `--resolution 720p`, or `--resolution 1080p` to select
maximum dimensions of 640×360, 1280×720, or 1920×1080 respectively. The default is
360p. Options may appear in any order after the input path. Unknown options,
missing values, and duplicate options are rejected before FFmpeg starts.

```bash
./build/video-client encode tmp/sample.mp4 --resolution 720p --output tmp/result-720p.mp4
```

Scaling preserves display proportions and fits the video inside the selected box,
with even dimensions for the yuv420p pixel format. For example, at 720p a square
video becomes 720×720; a 16:9 video becomes 1280×720. Smaller videos may be upscaled;
this increases dimensions but does not recover missing detail.

The Ubuntu / WSL implementation uses `posix_spawnp()` to start FFmpeg without a
shell and `waitpid()` to inspect its result. A private temporary directory beside
the destination holds the unfinished video. After success, a hard link publishes
the output without replacing an existing file. The destination filesystem must
support hard links. Temporary files are cleaned up on normal completion and
handled errors; forcefully terminating the client can leave temporary files.
This step does not implement power-loss durability or cancellation handling.

To review the current code, read `main()` (arguments), `encode()` and
`encode_chunks()` (preparation and finalization), `Coordinator` in
[coordinator.h](../src/coordinator.h) (job/task lifecycle), `FfmpegWorker`
(task execution), `run_ffmpeg()` (child process), and `TemporaryOutput`
(scope-based cleanup).

## Encode in chunks

```bash
./build/video-client encode tmp/split-demo/source.mp4 \
  --resolution 720p --chunk-duration 10 --output tmp/chunked-result.mp4
```

`--chunk-duration` accepts a positive whole number of seconds. Omitting it keeps
whole-video encoding. Splitting copies video at available keyframes, so actual
chunk lengths can differ from the requested target. No fixed 30-fps timestamp
tolerance is applied to arbitrary inputs.

The program sorts numbered chunks, encodes each with a bounded worker pool (one worker by default), and writes an ordered
concat manifest. The merge copies the original audio once, rather than splitting
and rejoining audio packets. This avoids repeated audio boundary adjustments.
Video-only files are supported. Temporary chunks and manifests are removed on
success or handled failure; only a successful merge is published.

Current validation covers constant-frame-rate, zero-start MP4 samples. Variable
frame rates, unusual timestamps, and audio/video start offsets need further
validation before treating this as a general-purpose production media pipeline.

Run integration checks (requires Python 3, FFmpeg, and a built client):

```bash
python3 tests/test_chunk_encoding.py
```

Tests generate their own temporary media and check chunk count, frame count,
resolution, duration, audio packet/timestamp preservation, video-only input,
argument errors, overwrite protection, and cleanup after injected encode/merge failures.

## Select the video codec

`--codec h264` explicitly selects H.264 through FFmpeg's `libx264` encoder.
H.264 remains the default when the option is omitted and is the only supported
codec in Phase 1. This applies to both whole-video and chunked encoding.
Unsupported names, missing values, and duplicate `--codec` options are rejected
before FFmpeg starts.

```bash
./build/video-client encode tmp/split-demo/source.mp4 \
  --codec h264 --resolution 720p --chunk-duration 10 \
  --output tmp/codec-h264-result.mp4
```

## Parallel chunk encoding

```bash
./build/video-client encode tmp/split-demo/source.mp4 \
  --codec h264 --resolution 720p --chunk-duration 10 --threads 2 \
  --output tmp/parallel-result.mp4
ctest --test-dir build --output-on-failure
```

`--threads` must be a positive whole number. Values greater than one require
`--chunk-duration`. Actual workers are capped by the number of chunks. This limits
concurrent chunk processes, not FFmpeg's internal encoder threads. More workers
can increase CPU and memory pressure; no speedup is promised.

On failure, workers stop taking queued tasks. Tasks already assigned can finish,
and all workers are joined before cleanup. Cancellation of running FFmpeg children
and timeouts are not implemented. FFmpeg progress logs can interleave.

## Coordinator progress

The CLI arguments are unchanged. After splitting, each encoding job gets an
in-memory coordinator. Whole-video encoding uses the same interface with one task.
Logs include job/task IDs, local worker identities, and task transitions:

```text
PENDING → ASSIGNED → RUNNING → COMPLETED
                         ↘ FAILED
```

The coordinator waits for successful task results before finalization. Job progress
reports `FINALIZING` before merge/publication and `COMPLETED` only afterward.
On failure, the job reports `FAILED` and active workers finish before cleanup.
Identifiers remain stable for the lifetime of the job; they are not durable records
or globally unique distributed identities. Splitting happens before task registration.

`ctest --test-dir build --output-on-failure` now runs worker-pool and coordinator tests.

## Optional gRPC connection check

Install `libgrpc++-dev`, `libprotobuf-dev`, `protobuf-compiler`,
`protobuf-compiler-grpc`, and `pkg-config` using apt. Configure and build with:

```bash
cmake -S . -B build -DENABLE_GRPC=ON
cmake --build build -j2
```

Run `./build/video-coordinator` in one terminal and `./build/video-client ping`
in another. Both default to localhost port 50051; `--port 50052` selects another
port. Unary calls have a three-second deadline and the CLI returns `1` on RPC failure.
While the server is running, register a job and query it from another invocation.

```bash
./build/video-client submit --codec h264 --resolution 720p --chunk-duration 10
./build/video-client status JOB_ID
```

Replace JOB_ID with the ID printed by submit. Both commands accept `--port N`.
Submit defaults to H.264, 360p and 10 seconds. The job starts PENDING with zero tasks.

Keep the same coordinator running. Replace JOB_ID with the submitted ID.

```bash
./build/video-client upload JOB_ID tmp/split-demo/source.mp4
./build/video-client status JOB_ID
stat -c %s tmp/split-demo/source.mp4
```

Expect READY with zero tasks and an input byte count matching stat. Paths with
spaces need quotes. Upload accepts `--port N` after the file path and has a
30-minute deadline. Repeat uploads to a READY job fail with gRPC status 9.
After interruption, check status before retrying. Retry from the beginning only
when PENDING. Stopping the server discards jobs and temporary inputs.

With gRPC enabled, CTest also runs in-process job checks and a separate-process CLI integration test.
To return to a local-only configuration, use
`cmake -S . -B build -DENABLE_GRPC=OFF` and rebuild. CMake caches this option.
See [Phase 4 notes](phase-04-grpc-communication.md) for the full walkthrough.
