# Distributed Video Encoding System

A C++20 project for learning concurrency, networking, scheduling, and fault tolerance by building a video encoder that splits videos into chunks, encodes them across workers, and merges the results.

## Current status

**Phase 1 started.** The CLI converts one whole video to H.264 at a selectable resolution using FFmpeg and copies the first audio stream when present. Optional sequential chunk encoding is available. Parallel workers and configurable codec settings remain future work.

The first milestone is a `video-client encode` command that uses FFmpeg to split, encode, and merge an MP4 on one machine. The [development plan](PLAN.md) covers the design and completion checks for all ten phases.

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
360p. Options may appear in either order after the input path. Unknown options,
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

To review the code, read `main()` (arguments), `encode()` (conversion workflow),
`run_ffmpeg()` (child process), then `TemporaryOutput` (scope-based cleanup).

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

## Encode in sequential chunks

```bash
./build/video-client encode tmp/split-demo/source.mp4 \
  --resolution 720p --chunk-duration 10 --output tmp/chunked-result.mp4
```

`--chunk-duration` accepts a positive whole number of seconds. Omitting it keeps
whole-video encoding. Splitting copies video at available keyframes, so actual
chunk lengths can differ from the requested target. No fixed 30-fps timestamp
tolerance is applied to arbitrary inputs.

The program sorts numbered chunks, encodes each in sequence, and writes an ordered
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
