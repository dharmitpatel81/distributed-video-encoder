# Phase 4 — My gRPC communication notes

**Status:** first Ping step implemented, compiled, and verified in WSL.
PR review and merge are pending; the full Phase 4 workflow remains incomplete.
Video submission, streaming, remote workers, and remote job status are not implemented.

## What I am learning

In Phase 3, components communicate through C++ function calls inside one process.
A remote procedure call sends a request to another process and receives a response.
The first step is deliberately small: the client sends Ping and the server replies
with `pong`. This proves connectivity, not that video jobs can run remotely.

## Contract, generated code, and implementation

[coordinator.proto](../proto/coordinator.proto) defines the request, response, and
service. `PingRequest` is empty. `PingResponse` contains a message string. The service
has one unary RPC, which means one request and one response.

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
| `src/rpc/coordinator_server.cpp` | Start server and implement Ping |
| `src/rpc/ping_client.cpp` | Create channel/stub, set deadline, call Ping |
| `src/rpc/port.h` | Validate port and construct a loopback endpoint |
| `tests/test_ping.py` | Start separate processes and verify connection behavior |

`video-coordinator` is currently a connectivity demo. It does not yet host the
Phase 3 encoding coordinator or expose its jobs.

## Why a deadline matters

A separate process can be unavailable or stop responding. The client sets a
three-second RPC deadline so it cannot wait indefinitely. An RPC error is printed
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

The Ping test waits for a readiness message, makes two requests, rejects invalid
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

## My interview explanation

> I defined a protobuf contract and generated C++ gRPC interfaces during the build.
> I implemented a unary Ping service in a separate server executable and a client
> command with a deadline. I kept this opt-in so local encoding does not require
> gRPC. This is the first networking step, not yet distributed video encoding.

## Remaining Phase 4 work

- [x] Verify live Ping in WSL.
- [ ] Define actual job/task RPCs and error behavior.
- [ ] Connect the server to coordinator state.
- [ ] Transfer media in bounded streaming messages.
- [ ] Run a separate worker without shared filesystem access.
- [ ] Submit a job and retrieve the final video through the client.

References: [gRPC C++ basics](https://grpc.io/docs/languages/cpp/basics/) and
[gRPC deadlines](https://grpc.io/docs/guides/deadlines/).
