# Phase 4 — My gRPC communication notes

**Status** — Ping merged in PR #8. I verified job submission and lookup in WSL. I also verified streaming uploads in WSL. Remote execution and downloads remain pending.

## What I am learning

In Phase 3, components communicate through C++ function calls inside one process.
A remote procedure call sends a request to another process and receives a response.
The first step is deliberately small: the client sends Ping and the server replies
with `pong`. This proves connectivity, not that video jobs can run remotely.

## Contract, generated code, and implementation

[coordinator.proto](../proto/coordinator.proto) defines the request, response, and
service. `PingRequest` is empty. `PingResponse` contains a message string. Each of the three unary RPCs uses one request and one response.

The `= 1` beside the response field is its wire identifier, not a default value.
Field numbers should not be reused for different meanings once a protocol is in use.
The package `videoencoder.v1` also namespaces the generated C++ classes.

CMake runs `protoc` and `grpc_cpp_plugin`. Generated message classes and client/server
interfaces live under `build/generated/`; I do not hand-edit or commit these files.
I implement the server handler and call the generated client stub.

```text
video-client ping → generated stub → gRPC → Ping handler
                  ← PingResponse containing pong ←
```

## My code map

| File | Responsibility |
| --- | --- |
| `proto/coordinator.proto` | Shared message and RPC contract |
| `src/rpc/coordinator_server.cpp` | Start the server and register the service |
| `src/rpc/rpc_client.cpp` | Create the stub, set deadlines, and dispatch CLI commands |
| `src/rpc/port.h` | Validate port and construct a loopback endpoint |
| `tests/test_ping.py` | Start separate processes and verify connection behavior |

`video-coordinator` stores job settings in memory. It does not yet host the
Phase 3 encoding coordinator or expose its jobs.

## Why a deadline matters

A separate process can be unavailable or stop responding. The client sets a
three-second unary RPC deadline so it cannot wait indefinitely. An RPC error is printed
with its gRPC status code and message, and the CLI returns `1`.
The call may fail before the deadline, for example when the server is unreachable.
Success prints the reply and returns `0`.

## Local transport and build choice

The demo binds only to `127.0.0.1`, using unencrypted gRPC credentials. There is no
TLS, authentication, or remote host selection yet. This is a local learning step.
The default port is 50051. The server accepts port 0 so integration tests can ask
the OS for an available port. The client requires a concrete nonzero port.

`ENABLE_GRPC` defaults to OFF. The local encoder can still build without networking
dependencies. With it enabled, CMake builds `video-coordinator` and enables the
`video-client ping` command. Without it, Ping reports how to enable the feature.

## Build and try it

```bash
sudo apt update
sudo apt install libgrpc++-dev libprotobuf-dev protobuf-compiler protobuf-compiler-grpc pkg-config
cmake -S . -B build -DENABLE_GRPC=ON
cmake --build build -j2
```

In terminal 1:

```bash
./build/video-coordinator
```

In terminal 2:

```bash
./build/video-client ping
echo $?
```

Expected: `Coordinator 127.0.0.1:50051 replied: pong`, then `0`.
Stop the server with Ctrl+C and run Ping again. Expected: a gRPC error and `1`.
To use a different port, supply `--port 50052` to both programs.

```bash
ctest --test-dir build --output-on-failure
python3 tests/test_chunk_encoding.py
```

The separate-process test checks job submission and lookup too. It waits for a readiness message, makes two requests, rejects invalid
arguments, then stops the server and checks that another request fails. It has a
timeout and cleans up its server process. It requires permission to open local sockets.

## Verification evidence and limits

The gRPC-enabled build compiled with gRPC 1.51.1 and protobuf 3.21.12. The existing
worker and coordinator C++ tests passed. The live Ping test could not bind its
server socket inside the sandbox (`Operation not permitted`); it is not marked as
passed or silently skipped in that environment.

The user subsequently verified the connection in WSL: the running server replied
with `pong` and exit status `0`. After stopping the server with Ctrl+C, Ping
reported gRPC status 14 (`UNAVAILABLE`), connection refused, and exit status `1`.
CTest then passed all three tests: `chunk-workers`, `coordinator`, and `grpc-ping`.
This verifies the Ping milestone, not remote video processing.

## Step 2 — How a job survives the client exiting

I run `video-client submit --resolution 720p`. The client sends settings and exits
after receiving a job ID. A second client process runs `video-client status JOB_ID`.
It can find that job because the coordinator process still owns the data.

In [job_service.h](../src/rpc/job_service.h), I use an unordered map keyed by job
ID. A mutex protects both ID allocation and insertion. I also hold the lock while
copying a status snapshot so other requests can safely access the registry.
A random prefix helps distinguish server sessions. The counter makes IDs unique
within a session. Restarting the server loses the records.

The CLI supplies defaults of h264, 360p and 10 seconds. The service validates
settings independently because another client could bypass my CLI. Invalid
settings or an empty ID return INVALID_ARGUMENT (3). An unknown ID returns
NOT_FOUND (5). PENDING with zero tasks means the job exists and has no video yet.

Each submission creates a new job. If the response times out, I cannot assume the
server did nothing. Retrying could register a duplicate. The registry currently
has no persistence, expiry, or automatic retry handling.

The [in-process test](../tests/test_job_service.cpp) passed using the generated
stub and 12 concurrent submissions. It checked unique IDs, settings, initial
progress and error codes. The separate-process test requires local sockets.

### What I verified in WSL

I submitted H.264 settings with a 720p resolution and a 10-second chunk target.
A new client process retrieved the same settings using the returned ID. The job
was PENDING with zero tasks because I had only submitted settings.

An unknown ID returned gRPC status 5 (NOT_FOUND) and CLI exit status 1.
After restarting the coordinator, the previously valid ID also returned NOT_FOUND.
That showed me the difference between closing a client and restarting the server
that owns the map.

All four CTest checks passed in WSL. The grpc-ping test now covers submission and
lookup across processes too. I checked restart behavior manually.

## Step 3 — Streaming an input

I submit settings first and give the returned job ID to the upload command.
The client sends one metadata message containing the ID and file size. It then
sends binary blocks of up to 64 KiB. The protobuf `oneof` lets each message carry
either metadata or data. After the last block, I finish writing and wait for one
job status response. This is a client-streaming RPC.

A transfer block is just bytes. A ten-second video chunk needs a suitable decoding
boundary. I can transfer an MP4 without splitting or decoding its video.

The [client](../src/rpc/upload.h) reuses a buffer and sends only the bytes actually
read. The [service](../src/rpc/job_service.h) claims PENDING → UPLOADING under a
mutex. Releasing it before reading the stream lets other jobs make progress.
A competing upload gets FAILED_PRECONDITION (9).

I write to an anonymous temporary file. On success I check the declared size,
flush and rewind the file, then attach it to the job and set READY under the lock.
On failure the file closes and a scope guard restores PENDING. A failed response
can race with a completed upload, so I check status before trying again.

READY means the declared bytes arrived. I still need media validation and worker
execution. The server retains one open temporary file per ready job until shutdown.
There is no quota, expiry, resume support or persistence yet. The 30-minute upload
deadline is a client limit. Application blocks are bounded but total storage grows
with uploaded data.

See [upload commands](setup.md#optional-grpc-connection-check). The in-process
test covers malformed streams, interruption, competing uploads, retries and a
byte-for-byte comparison including a short final block. The separate-process test
also exercises the CLI and requires localhost sockets.

### How I checked the upload

I submitted a job and saw PENDING with zero input bytes. After uploading my sample,
I ran the status command in a separate process. The job was READY and reported
3,354,710 bytes, matching the file size from `stat`. The client handled 51 full
64 KiB blocks and one final block of 12,374 bytes. The task count stayed at zero
because the coordinator has yet to split the video for encoding.

Matching sizes alone cannot prove the contents match. The in-process test compared
every stored byte with its generated input. It also covered interruption, retry and
competing uploads. The separate-process test verified that a second upload to a
READY job returns FAILED_PRECONDITION (9). All four CTest checks passed in WSL.

## My interview explanation

> I started with Ping to check connectivity. Then I added two unary RPCs to
> register job settings and read progress by ID. The server owns the registry,
> so different clients can look up the same job. I added client-side streaming
> to upload files with bounded buffering. The server exposes a complete input
> only after checking the size. Remote execution is still pending.

## Remaining Phase 4 work

- [x] Verify live Ping in WSL.
- [x] Implement SubmitJob and GetJobStatus with validation.
- [x] Verify separate-process job commands in WSL.
- [ ] Define worker task RPCs and error behavior.
- [ ] Connect the server to coordinator state.
- [x] Implement client-to-coordinator uploads in bounded messages.
- [x] Verify separate-process uploads in WSL.
- [ ] Stream worker inputs, worker results and final downloads.
- [ ] Run a separate worker without shared filesystem access.
- [ ] Submit a job and retrieve the final video through the client.

References: [gRPC C++ basics](https://grpc.io/docs/languages/cpp/basics/) and
[gRPC deadlines](https://grpc.io/docs/guides/deadlines/).
