# Loopback benchmark

Measured on Windows x64 with MinGW-w64 GCC 16.2.0, C++17 and -O2. Both processes ran on the same computer. The server used four workers, a queue of 128 and a five-second timeout.

```sh
python tools/bench.py --port 8080 -n 1000 -c 16
```

The script warms up with one request per client, then measures 1,000 requests to GET /health using a new TCP connection for each. It validates the status and body. Latency runs from starting a request to reading its response, excluding time waiting for a client thread. Each percentile uses the nearest rank.

| Clients | Run | Successful | Requests/s | p50 ms | p95 ms | p99 ms |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 1 | 1,000 | 93.1 | 14.81 | 16.41 | 23.53 |
| 16 | 1 | 1,000 | 4,453.2 | 3.23 | 5.66 | 7.02 |
| 16 | 2 | 1,000 | 3,866.4 | 3.59 | 7.18 | 8.61 |
| 16 | 3 | 1,000 | 4,651.0 | 3.09 | 5.25 | 6.82 |

Median throughput across the three 16-client runs was **4,453 requests/s**. All 4,000 measured requests succeeded. The short runs include Python client overhead, connection setup and local scheduling. The one-client run changes client concurrency while keeping server worker count fixed. These results do not establish a worker-count speedup or production capacity.
