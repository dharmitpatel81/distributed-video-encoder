# Phase 1 — My local video encoder notes

**Status:** implemented and validated on sample media. This is a local encoder,
not yet a distributed system. Automated continuity checks passed on the final
chunk-encoded sample; the earlier manual split-and-copy merge was also checked
by listening and watching. These are different checks, not a guarantee for every video.

## My short interview explanation

> In Phase 1, I built a C++20 command-line program that uses FFmpeg to encode
> videos. I started with whole-video encoding, then added resolution selection
> and sequential chunk processing. The program can split video at keyframes,
> encode each chunk, and merge the results in order. I keep the original audio
> continuous and copy it into the final output. I use subprocess exit statuses,
> temporary files, and RAII cleanup to handle failures. I checked the output
> with ffprobe, integration tests, and frame and audio comparisons.

## What problem am I solving?

Encoding a large video can take time. My long-term goal is to share that work
across workers. First, I need a correct local workflow that I can test and understand.

FFmpeg does the media processing. My C++ code organizes the work, validates inputs,
starts processes, checks results, and decides when an output is ready.
I did not write a video compression algorithm myself.

## The workflow in my words

```text
Read arguments → Validate settings and paths
    → Create a private temporary directory
    → If chunk duration is provided:
        Split video → Sort chunks → Encode one by one → Merge video + original audio
    → Otherwise:
        Encode the whole video and copy audio
    → Publish completed output → Clean up temporary files
```

If a step fails, I stop and report an error. I do not publish an unfinished video
at the requested output path.

## Concepts I learned

### Source code, compiler, linker, and CMake

I write C++ source code. The compiler translates it into object files. The linker
combines those with required libraries to produce an executable.

CMake describes and organizes the build; it does not replace the compiler.

```bash
cmake -S . -B build
cmake --build build
```

The first command configures the project in `build/`. The second builds it.
Generated files belong in `build/`, which Git ignores.

### Command-line arguments and validation

`main(int argc, char* argv[])` receives my terminal arguments. `argc` counts them,
including the program name. `argv` stores the argument strings.

For `video-client encode input.mp4`, the command is `argv[1]` and the input path
is `argv[2]`. I check argument counts before reading positions that might not exist.

I use early checks to reject invalid input before running FFmpeg. A missing value,
unsupported setting, or duplicate option should produce a clear message instead
of silently guessing what the user meant.

`std::from_chars` parses chunk duration. I check both the error result and whether
it consumed the entire value, so `10abc` is not accepted as `10`.

### Container, codec, and encoder

| Term | My understanding | Example |
| --- | --- | --- |
| Container | Holds video, audio, and timing information | MP4 |
| Codec | Defines the compressed media format | H.264 video, AAC audio |
| Encoder | Implementation that creates compressed data | FFmpeg's `libx264` |
| Transcoding | Decode media and encode it again | Resize and re-encode video |
| Stream copying | Copy compressed packets without re-encoding | `-c:a copy` |

Renaming a file to `.mp4` does not convert its contents. A file existing also does
not prove it contains valid video; FFmpeg must be able to process it.

### Resolution and aspect ratio

Aspect ratio is the relationship between width and height. I fit video inside a
bounding box instead of stretching every input into the same shape.

| Option | Maximum dimensions |
| --- | --- |
| `360p` (default) | 640×360 |
| `720p` | 1280×720 |
| `1080p` | 1920×1080 |

At 720p, a square video can become 720×720. A widescreen video can become
1280×720. Dimensions are even for the yuv420p pixel format. FFmpeg can adjust
sample aspect ratio to preserve display proportions after rounding.
Upscaling makes dimensions larger; it does not recover missing detail.

### Subprocesses and exit statuses

My C++ program is the parent process. FFmpeg is a child process.

I use `posix_spawnp()` to start FFmpeg with separate arguments, without a shell.
This avoids shell interpretation and lets paths containing spaces work correctly.
The arguments end with a null pointer as required by the POSIX API.

I use `waitpid()` to wait for that child. If waiting is interrupted with `EINTR`,
I try waiting again. Starting FFmpeg successfully does not mean encoding succeeded.
I check whether it exited normally and whether its exit status was zero.
A child terminated by a signal is also a failure.

My CLI returns `0` for success and `1` for failure. Messages explain the result to
a person; exit statuses let scripts react to it. `echo $?` shows the previous
command's exit status.

### RAII and temporary files

RAII means Resource Acquisition Is Initialization. My practical understanding is:
**tie a resource's lifetime to an object's lifetime**.

`TemporaryOutput` owns a private temporary directory created using `mkdtemp()`.
Its destructor removes the directory when the object leaves scope, including
when an exception unwinds the function.

The destructor uses an error-code overload for filesystem cleanup so cleanup
failure does not throw another exception. Copying the owner is disabled so two
objects cannot accidentally act as independent owners of the same directory.

RAII does not guarantee cleanup after a forced process kill or power loss.

### Publishing output safely

I encode into a temporary directory beside the destination. After success, I use
`create_hard_link()` to publish the completed file under the requested name.

The filesystem operation fails if the destination already exists, even if another
process created it after my initial existence check. A normal replacing rename
would not provide that same no-overwrite behavior.

Removing the temporary name does not remove the published file: both names refer
to the same underlying file until cleanup removes the temporary link. This needs
hard-link support and the same filesystem. It is not a power-loss durability guarantee.

### Keyframes and chunk boundaries

Compressed video can use information from other frames. I split at suitable
keyframes so a chunk can begin at a usable decoding boundary.

`--chunk-duration 10` means a target of ten seconds, not an exact-cut promise.
Available keyframes and timestamps determine where the split occurs.

I number chunks and sort them before encoding. Filesystem directory iteration
has no guaranteed order. I then write an explicit ordered concat list.
The manifest uses generated relative filenames, avoiding escaping user paths
inside the manifest format.

### Why I keep audio continuous

My manual experiment split audio and video together. That preserved packet contents
but introduced small timestamp adjustments when I merged the chunks.

In the implementation, I split and encode only video. At the final merge, I copy
the first audio stream directly from the original input. The optional audio mapping
also lets video-only inputs work. This avoids repeatedly resetting audio at joins.
Copied audio still needs to be compatible with the MP4 output container.

## Where the concepts appear in my code

This table describes the Phase 1 implementation. Phase 3 later moved task execution
into `FfmpegWorker` and job lifecycle management into `Coordinator`; see the
[Phase 3 notes](phase-03-coordinator-workers.md) for the current responsibilities.

| Code | Responsibility |
| --- | --- |
| `main()` | Handle help, parse options, call encoding, report exceptions |
| `EncodeOptions` | Store input, output, resolution, encoder, optional duration |
| `parse_options()` | Reject invalid, missing, or duplicate options |
| `parse_resolution()` | Map supported names to bounding dimensions |
| `run_ffmpeg()` | Start the child, wait, and check its outcome |
| `TemporaryOutput` | Own and clean up temporary media and manifests |
| `encode()` | Validate paths, choose workflow, publish completed output |
| `encode_chunks()` | Split, order, encode sequentially, and merge |

Read the actual [C++ code](../src/main.cpp), [CMake configuration](../CMakeLists.txt),
and [integration tests](../tests/test_chunk_encoding.py) alongside these notes.

## What went wrong in the experiment?

I initially requested ten-second segments from a thirty-second generated sample,
but got video durations of 12, 10, and 8 seconds. All 900 decoded video frames were
still present and in the correct order. Unequal chunk lengths did not mean frame loss.

The source had keyframes at ten seconds too, so simply saying “there was no keyframe”
would have been incorrect. Testing `-segment_time_delta 0.016667` produced three
ten-second video chunks for that 30-fps sample. This tolerance handles near-boundary
selection, but I did not establish every detail of the original timestamp behavior.

I did not hardcode that sample-specific tolerance into the general CLI. Chunk duration
remains a target. The split-and-copy merge also had about 21 milliseconds of extra
container duration and a small audio packet duration adjustment. That helped motivate
keeping audio continuous in the final implementation.

## How I verified Phase 1

The repeatable integration suite generates its own temporary media and checks:

- Three chunks from a six-second sample, with all 180 video frames retained.
- Resolution and audio/video duration.
- Audio packet contents, timestamps, and durations against the original.
- Video-only input, paths with spaces, and single-chunk input.
- Default settings and explicit H.264 selection.
- Invalid arguments and existing-output protection.
- Cleanup after invalid media and injected chunk-encoding or merge failures.

```bash
python3 tests/test_chunk_encoding.py
```

The test report says `Ran 1 test` because the class currently has one test method
containing multiple scenarios and assertions. It does not mean only one property
was checked.

Separate one-off checks of `tmp/codec-h264-result.mp4` found 900 video frames,
1280×720 H.264, and thirty-second audio and video streams. Full decoding succeeded.
There were no recorded packet timing gaps or overlaps, and audio packet contents
and timing matched the source. Corresponding-frame comparison gave average SSIM
about 0.99548 after resizing the source. Video is re-encoded lossily, so I expect
close similarity, not identical decoded pixels.

These one-off frame-comparison checks are not all built into the integration test.
Automated results support continuity for the sample; they are not a claim that
someone watched the final output or that every media input is supported.

See [setup and commands](setup.md) for building, encoding, and inspecting files.
Use a fresh output filename when repeating experiments because overwriting is refused.

## Interview questions I should be ready for

**Why use FFmpeg instead of implementing compression?**

My goal is to learn orchestration, concurrency, and distributed systems. FFmpeg
handles media processing while my code manages the workflow and failures.

**Is this already distributed or parallel?**

No. My application processes one chunk at a time on one machine. FFmpeg can use
its own internal threads, but I have not yet implemented concurrent chunk scheduling.

**Why split if processing is still sequential?**

It gives me independent units of work and a testable split/merge workflow before
I add concurrency. I do not claim this version is faster than whole-video encoding.

**How do I prevent partial output?**

I process temporary files, check every child result, and publish only after success.
The owner object cleans up temporary files on handled failures.

**Why is frame count alone insufficient?**

The count can be right while frames are reordered or timestamps are wrong. I also
need order, timing, decoding, and audio checks.

**Does equal duration prove audio/video synchronization?**

No. Streams can have equal durations but different starting offsets. I inspect
start times and packet timing as well as duration.

**What is still limited?**

Only H.264 is supported. Validation mainly covers constant-frame-rate, zero-start
MP4 samples. Variable frame rates, unusual timestamps, and nonzero stream offsets
need more work. Cancellation, crash cleanup, and durable output after power loss
are not implemented. Chunking also uses extra disk space and subprocess overhead.

## My Git workflow

I create a focused feature branch, review changes, test, commit, push, and open a PR.
Squash merging puts one feature commit on `main`. After updating local `main`,
I verify the merged work before deleting the feature branch. Squash commits have
new identities, so Git may refuse `branch -d` even when the content was merged.
I only use force deletion after checking that no unique work will be lost.

## Quick revision checklist

- [ ] Explain container versus codec versus encoder.
- [ ] Trace an argument from `argv` to the FFmpeg argument list.
- [ ] Explain parent/child processes and exit statuses.
- [ ] Explain RAII and its limits.
- [ ] Explain why chunk durations can vary.
- [ ] Explain why chunk order must be explicit.
- [ ] Explain continuous audio and safe output publication.
- [ ] Describe real test evidence and remaining limitations.
- [ ] Explain what Phase 2 adds: concurrent chunk execution with bounded workers.
