# Thread pool HTTP server

A C++17 HTTP/1.1 server that runs on Windows and Linux. One accept loop hands TCP connections to a fixed number of workers. A bounded queue limits pending work. No web framework or external C++ dependencies.

## Run on Windows

From the repository root in PowerShell with MinGW-w64 GCC on PATH:

```powershell
New-Item -ItemType Directory -Force build | Out-Null
g++ -std=c++17 -O2 -Wall -Wextra -pthread -Isrc src/http.cpp src/socket.cpp src/server.cpp -lws2_32 -o build/server.exe
.\build\server.exe --port 8080 --workers 4 --queue 128 --timeout-ms 5000
```

Open http://127.0.0.1:8080/metrics in a browser. Stop with Ctrl+C. Use port 0 to let the OS choose a port. The startup line prints the selected address.

## Build and test with CMake

Requires CMake 3.16+ and a C++17 compiler. Tests use Python 3.9+ and its standard library. For a server-only build pass `-DBUILD_TESTING=OFF`.

```sh
cmake -S . -B build-cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-cmake --config Release --parallel
ctest --test-dir build-cmake -C Release --output-on-failure
```

On Windows with MinGW, select `-G "MinGW Makefiles"` on the configure command and put mingw32-make on PATH. With Visual Studio use the x64 developer shell. Linux uses poll and POSIX sockets. Windows uses WSAPoll and Winsock.

## Try it

In a second terminal:

```sh
curl -i http://127.0.0.1:8080/health
curl -I http://127.0.0.1:8080/
curl --data-binary "hello server" http://127.0.0.1:8080/echo
curl http://127.0.0.1:8080/metrics
python tools/bench.py --port 8080 -n 1000 -c 16
```

Use curl.exe on Windows PowerShell and python3 on Linux if needed.

| Route | Result |
| --- | --- |
| GET / | Plain text route index |
| GET /health | JSON liveness response |
| GET /metrics | Connection and worker counters as JSON |
| POST /echo | Exact request body as binary data |

HEAD returns the GET headers without the body. Query parameters are ignored. Metrics are sampled independently, so counters can change during a snapshot. Active includes the metrics request itself. Completed counts all processed jobs, including failures. Errors count failed worker operations and HTTP errors. Rejected counts jobs refused at capacity.

## Design

```text
TCP listener → accept loop → bounded FIFO → worker threads → HTTP response
                      │                          │
                      └─ full → 503              └─ socket closes via RAII
```

- **Ownership.** A move-only socket owns each descriptor. The acceptor moves it into a job, the queue passes it to one worker, and scope exit closes it.
- **Synchronization.** Workers sleep on a condition variable. A mutex protects the queue and its closed flag. Parsing and socket I/O happen outside the lock.
- **Backpressure.** The listener tries to send 503 when the queue fills. The kernel listen backlog and application queue are separate. Clients may see a connection reset if they are still sending data when the server closes.
- **Timeouts.** A monotonic deadline starts at acceptance and covers queueing, reads and writes. Trickle traffic cannot indefinitely extend it. Expired requests get a short opportunity to receive 408.
- **Shutdown.** The stop signal ends the accept loop. Queue closure wakes workers, which drain queued work and join before network cleanup.
- **Protocol limits.** Headers are capped at 16 KiB and bodies at 1 MiB. POST requires Content-Length. Duplicate lengths and conflicting framing are rejected. One request per connection, with no chunked encoding, persistent connections, TLS or public binding. This is a loopback learning project. Do not expose it directly to the internet.

## Verification

The C++ unit executable covers header parsing and queue ownership. Python tests start real server processes on ephemeral ports, including a one-worker, one-slot setup to force overload. They exercise fragmented requests, concurrent binary echoes, timeouts, recovery and route behavior. Windows test teardown uses process termination. POSIX teardown checks the server exits cleanly after SIGTERM.

See [benchmark results](BENCHMARK.md) for measured throughput and latency.
